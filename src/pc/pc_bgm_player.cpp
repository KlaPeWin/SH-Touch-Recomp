#include "pc/pc_bgm_player.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace sh::pc {

namespace {

std::wstring utf8_to_wide_mf(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

template <typename T>
void safe_release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

void resample_to_44100_stereo(const std::vector<int16_t>& src,
                              uint32_t src_rate,
                              uint32_t src_ch,
                              std::vector<int16_t>& dst) {
    dst.clear();
    if (src.empty() || src_ch == 0 || src_rate == 0) return;
    const size_t src_frames = src.size() / src_ch;
    if (src_frames == 0) return;

    if (src_rate == sh::hw::Machine::kSampleRate && src_ch == 2) {
        dst = src;
        return;
    }

    const double ratio = static_cast<double>(src_rate) / static_cast<double>(sh::hw::Machine::kSampleRate);
    const size_t dst_frames = static_cast<size_t>(std::max<double>(1.0, std::floor(static_cast<double>(src_frames) / ratio)));
    dst.resize(dst_frames * 2);

    auto get_lr = [&](size_t f, float& l, float& r) {
        const size_t idx = std::min(f, src_frames - 1) * src_ch;
        l = static_cast<float>(src[idx]);
        r = (src_ch >= 2) ? static_cast<float>(src[idx + 1]) : l;
    };

    for (size_t i = 0; i < dst_frames; ++i) {
        const double pos = static_cast<double>(i) * ratio;
        const size_t f0 = static_cast<size_t>(pos);
        const size_t f1 = std::min(f0 + 1, src_frames - 1);
        const float t = static_cast<float>(pos - static_cast<double>(f0));
        float l0 = 0.0f, r0 = 0.0f, l1 = 0.0f, r1 = 0.0f;
        get_lr(f0, l0, r0);
        get_lr(f1, l1, r1);
        const float l = l0 + (l1 - l0) * t;
        const float r = r0 + (r1 - r0) * t;
        dst[i * 2 + 0] = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(l)), -32768, 32767));
        dst[i * 2 + 1] = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(r)), -32768, 32767));
    }
}

} // namespace

bool PcBgmPlayer::init() {
    if (mf_ready_) return true;
    const HRESULT com_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(com_hr)) {
        com_owned_ = true;
    } else if (com_hr != RPC_E_CHANGED_MODE) {
        return false;
    }
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET))) {
        if (com_owned_) {
            CoUninitialize();
            com_owned_ = false;
        }
        return false;
    }
    mf_ready_ = true;
    return true;
}

void PcBgmPlayer::shutdown() {
    for (auto& s : pcm_slots_) s.clear();
    active_slot_ = -1;
    play_frame_ = 0;
    playing_ = false;
    if (mf_ready_) {
        MFShutdown();
        mf_ready_ = false;
    }
    if (com_owned_) {
        CoUninitialize();
        com_owned_ = false;
    }
}

bool PcBgmPlayer::load_slot(int slot, const std::string& utf8_path, std::string* err_out) {
    if (slot < 0 || slot >= kSlotCount) {
        if (err_out) *err_out = "Invalid BGM slot";
        return false;
    }
    if (!mf_ready_ && !init()) {
        if (err_out) *err_out = "Media Foundation init failed";
        return false;
    }
    if (utf8_path.empty()) {
        clear_slot(slot);
        return true;
    }

    const std::wstring wpath = utf8_to_wide_mf(utf8_path);
    IMFSourceReader* reader = nullptr;
    HRESULT hr = MFCreateSourceReaderFromURL(wpath.c_str(), nullptr, &reader);
    if (FAILED(hr) || !reader) {
        if (err_out) *err_out = "Cannot open audio file";
        return false;
    }

    // Request decoded 16-bit PCM stereo @ 44.1 kHz
    IMFMediaType* req_type = nullptr;
    MFCreateMediaType(&req_type);
    req_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    req_type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    req_type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    req_type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    req_type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, sh::hw::Machine::kSampleRate);
    hr = reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, req_type);
    if (FAILED(hr)) {
        // Fallback: let decoder choose its native rate/channels and resample in software
        safe_release(req_type);
        MFCreateMediaType(&req_type);
        req_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        req_type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        req_type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        hr = reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, req_type);
    }
    safe_release(req_type);
    if (FAILED(hr)) {
        safe_release(reader);
        if (err_out) *err_out = "Unsupported audio codec";
        return false;
    }

    IMFMediaType* cur_type = nullptr;
    uint32_t out_rate = sh::hw::Machine::kSampleRate;
    uint32_t out_ch = 2;
    uint32_t out_bits = 16;
    if (SUCCEEDED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), &cur_type)) && cur_type) {
        cur_type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &out_rate);
        cur_type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &out_ch);
        cur_type->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &out_bits);
        safe_release(cur_type);
    }
    if (out_bits != 16 || out_ch == 0 || out_rate == 0) {
        safe_release(reader);
        if (err_out) *err_out = "Decoded format not 16-bit PCM";
        return false;
    }

    // Cap decode size to ~180 MB (~17 min stereo 44.1 kHz) to prevent runaway memory
    constexpr size_t kMaxSamples = 90u * 1024u * 1024u;
    std::vector<int16_t> raw;
    raw.reserve(44100u * 2u * 30u);

    while (raw.size() < kMaxSamples) {
        DWORD stream_idx = 0;
        DWORD flags = 0;
        LONGLONG ts = 0;
        IMFSample* sample = nullptr;
        hr = reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0,
                                &stream_idx, &flags, &ts, &sample);
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
            safe_release(sample);
            break;
        }
        if (sample) {
            IMFMediaBuffer* buf = nullptr;
            if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) && buf) {
                BYTE* data = nullptr;
                DWORD cur_len = 0;
                if (SUCCEEDED(buf->Lock(&data, nullptr, &cur_len)) && data && cur_len >= 2) {
                    const size_t n_samp = cur_len / sizeof(int16_t);
                    const size_t take = std::min(n_samp, kMaxSamples - raw.size());
                    const size_t old_sz = raw.size();
                    raw.resize(old_sz + take);
                    std::memcpy(raw.data() + old_sz, data, take * sizeof(int16_t));
                    buf->Unlock();
                }
                safe_release(buf);
            }
            safe_release(sample);
        }
    }
    safe_release(reader);

    if (raw.empty()) {
        if (err_out) *err_out = "Audio file contained no playable PCM";
        return false;
    }

    std::vector<int16_t> final_pcm;
    resample_to_44100_stereo(raw, out_rate, out_ch, final_pcm);
    pcm_slots_[static_cast<size_t>(slot)] = std::move(final_pcm);
    if (active_slot_ == slot) {
        play_frame_ = 0;
    }
    return true;
}

void PcBgmPlayer::clear_slot(int slot) {
    if (slot < 0 || slot >= kSlotCount) return;
    pcm_slots_[static_cast<size_t>(slot)].clear();
    if (active_slot_ == slot) {
        active_slot_ = -1;
        play_frame_ = 0;
        playing_ = false;
    }
}

bool PcBgmPlayer::has_slot(int slot) const {
    if (slot < 0 || slot >= kSlotCount) return false;
    return !pcm_slots_[static_cast<size_t>(slot)].empty();
}

uint8_t PcBgmPlayer::slots_mask() const {
    uint8_t m = 0u;
    if (has_slot(kSlotMain))  m |= sh::hw::kBgmSlotMain;
    if (has_slot(kSlotBoss))  m |= sh::hw::kBgmSlotBoss;
    if (has_slot(kSlotBonus)) m |= sh::hw::kBgmSlotBonus;
    return m;
}

int PcBgmPlayer::resolve_slot(sh::hw::BgmState st, sh::hw::CustomBgmMode mode) const {
    using sh::hw::BgmState;
    using sh::hw::CustomBgmMode;
    switch (mode) {
        case CustomBgmMode::Off:
            return -1;
        case CustomBgmMode::MainTheme: // Per-slot mode
            if (st == BgmState::MainTheme && has_slot(kSlotMain))  return kSlotMain;
            if (st == BgmState::Boss      && has_slot(kSlotBoss))  return kSlotBoss;
            if (st == BgmState::Bonus     && has_slot(kSlotBonus)) return kSlotBonus;
            return -1;
        case CustomBgmMode::AllBgm:
            if (st == BgmState::MainTheme) return has_slot(kSlotMain) ? kSlotMain : -1;
            if (st == BgmState::Boss)      return has_slot(kSlotBoss) ? kSlotBoss : (has_slot(kSlotMain) ? kSlotMain : -1);
            if (st == BgmState::Bonus)     return has_slot(kSlotBonus) ? kSlotBonus : (has_slot(kSlotMain) ? kSlotMain : -1);
            if (st == BgmState::OtherBgm)  return has_slot(kSlotMain) ? kSlotMain : -1;
            return -1;
    }
    return -1;
}

void PcBgmPlayer::sync_bgm_state(sh::hw::BgmState st, sh::hw::CustomBgmMode mode, bool game_active) {
    if (!game_active) {
        playing_ = false;
        return;
    }
    const int target = resolve_slot(st, mode);
    if (target < 0) {
        playing_ = false;
        play_frame_ = 0;
        active_slot_ = -1;
        return;
    }
    if (target != active_slot_) {
        active_slot_ = target;
        play_frame_ = 0;
    }
    playing_ = true;
}

void PcBgmPlayer::reset_position() {
    play_frame_ = 0;
}

void PcBgmPlayer::mix_into(int16_t* stereo_buf, size_t frames, float gain) {
    if (!playing_ || active_slot_ < 0 || active_slot_ >= kSlotCount || !stereo_buf || frames == 0) {
        return;
    }
    const auto& pcm = pcm_slots_[static_cast<size_t>(active_slot_)];
    const size_t total_frames = pcm.size() / 2;
    if (total_frames == 0) return;

    const int32_t g_q = static_cast<int32_t>(std::clamp(gain, 0.0f, 1.5f) * 256.0f + 0.5f);
    if (g_q <= 0) {
        play_frame_ = (play_frame_ + frames) % total_frames;
        return;
    }
    for (size_t i = 0; i < frames; ++i) {
        const size_t s_idx = play_frame_ * 2;
        const int32_t bl = (static_cast<int32_t>(pcm[s_idx + 0]) * g_q) / 256;
        const int32_t br = (static_cast<int32_t>(pcm[s_idx + 1]) * g_q) / 256;
        stereo_buf[i * 2 + 0] = static_cast<int16_t>(std::clamp(static_cast<int32_t>(stereo_buf[i * 2 + 0]) + bl, -32768, 32767));
        stereo_buf[i * 2 + 1] = static_cast<int16_t>(std::clamp(static_cast<int32_t>(stereo_buf[i * 2 + 1]) + br, -32768, 32767));
        if (++play_frame_ >= total_frames) {
            play_frame_ = 0;
        }
    }
}

} // namespace sh::pc
