#include "hardware/audio/segapcm.hpp"

#include <algorithm>

namespace sh::audio {

void SegaPcm::set_rom(std::span<const uint8_t> pcm_rom) {
    rom_ = pcm_rom;
}

void SegaPcm::reset() {
    ram_.fill(0xFFu);
    for (auto& v : voices_) {
        v = Voice{};
    }
    phase_acc_ = 0;
    last_l_ = last_r_ = 0;
    active_voice_ticks_ = 0;
}

uint8_t SegaPcm::read(uint16_t offset) const {
    const uint8_t off = static_cast<uint8_t>(offset & 0xFFu);
    if ((off & 0xC0u) == 0x40u) {
        const auto& v = voices_[(off >> 3) & 7u];
        switch (off & 7u) {
            case 2: return v.lvol;
            case 3: return v.rvol;
            case 4: return static_cast<uint8_t>(v.loop & 0xFFu);
            case 5: return static_cast<uint8_t>((v.loop >> 8) & 0xFFu);
            case 6: return v.end;
            case 7: return v.freq;
            default: break;
        }
    } else if ((off & 0xC0u) == 0xC0u) {
        const auto& v = voices_[(off >> 3) & 7u];
        switch (off & 7u) {
            case 4: return static_cast<uint8_t>((v.addr >> 8) & 0xFFu);
            case 5: return static_cast<uint8_t>((v.addr >> 16) & 0xFFu);
            case 6: return v.ctrl;
            default: break;
        }
    }
    return ram_[off];
}

void SegaPcm::write(uint16_t offset, uint8_t val) {
    const uint8_t off = static_cast<uint8_t>(offset & 0xFFu);
    ram_[off] = val;
    if ((off & 0xC0u) == 0x40u) {
        auto& v = voices_[(off >> 3) & 7u];
        switch (off & 7u) {
            case 2: v.lvol = val; break;
            case 3: v.rvol = val; break;
            case 4: v.loop = static_cast<uint16_t>((v.loop & 0xFF00u) | val); break;
            case 5: v.loop = static_cast<uint16_t>((v.loop & 0x00FFu) | (uint16_t(val) << 8)); break;
            case 6: v.end = val; break;
            case 7: v.freq = val; break;
            default: break;
        }
    } else if ((off & 0xC0u) == 0xC0u) {
        auto& v = voices_[(off >> 3) & 7u];
        switch (off & 7u) {
            case 4: v.addr = (v.addr & 0xFF00FFu) | (uint32_t(val) << 8); break;
            case 5: v.addr = (v.addr & 0x00FFFFu) | (uint32_t(val) << 16); break;
            case 6: v.ctrl = val; break;
            default: break;
        }
    }
}

void SegaPcm::step_chip(int32_t& out_l, int32_t& out_r) {
    if (rom_.empty()) {
        out_l = out_r = 0;
        return;
    }
    const uint32_t rom_mask = static_cast<uint32_t>(rom_.size() - 1u);
    int32_t sum_l = 0;
    int32_t sum_r = 0;

    for (auto& voice : voices_) {
        if ((voice.ctrl & 1u) == 0) {
            // Exact equality wrap check per segapcm_base_device::voice_t::tick()
            if (((voice.addr >> 16) & 0xFFu) == ((voice.end + 1u) & 0xFFu)) {
                if (voice.ctrl & 2u) {
                    voice.ctrl |= 1u;
                    continue;
                }
                voice.addr = static_cast<uint32_t>(voice.loop) << 8;
            }
            const uint32_t rom_addr = (voice.addr >> 8) & rom_mask; // discrete: bank == 0
            const int32_t s = static_cast<int32_t>(rom_[rom_addr]) - 0x80;
            sum_l += s * static_cast<int32_t>(voice.lvol & 0x7Fu);
            sum_r += s * static_cast<int32_t>(voice.rvol & 0x7Fu);
            voice.addr = (voice.addr + voice.freq) & 0xFFFFFFu;
            ++active_voice_ticks_;
        } else {
            voice.addr &= 0xFFFF00u;
        }
    }

    // MAME outputs put_int(ch, i, sum, 32768), which leaves sum directly in signed 16-bit full scale
    out_l = sum_l;
    out_r = sum_r;
}

void SegaPcm::mix_sample(int32_t& out_l, int32_t& out_r, uint32_t out_rate, float pcm_gain) {
    // segapcm_device<8>::CLOCK_DIVIDER = 8 * 8 = 64 -> 4 MHz / 64 = 62500 Hz
    constexpr uint32_t kChipRate = 62500u;
    phase_acc_ += kChipRate;

    int64_t acc_l = 0;
    int64_t acc_r = 0;
    uint32_t steps = 0;
    while (phase_acc_ >= out_rate) {
        phase_acc_ -= out_rate;
        int32_t sl = 0, sr = 0;
        step_chip(sl, sr);
        acc_l += sl;
        acc_r += sr;
        ++steps;
    }

    int32_t sample_l = last_l_;
    int32_t sample_r = last_r_;
    if (steps > 0) {
        sample_l = static_cast<int32_t>(acc_l / steps);
        sample_r = static_cast<int32_t>(acc_r / steps);
        last_l_ = sample_l;
        last_r_ = sample_r;
    }

    // Mix ratio matches segahang.cpp (PCM 0.40 vs YM2203 FM 0.15) with headroom
    const int32_t pcm_q = static_cast<int32_t>(std::clamp(pcm_gain, 0.0f, 2.0f) * 256.0f + 0.5f);
    if (pcm_q > 0) {
        out_l += static_cast<int32_t>((static_cast<int64_t>(sample_l) * 9 * pcm_q) / 2560);
        out_r += static_cast<int32_t>((static_cast<int64_t>(sample_r) * 9 * pcm_q) / 2560);
    }
}

void SegaPcm::save_state(std::vector<uint8_t>& out) const {
    auto wr32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    };
    auto wr64 = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    };
    out.insert(out.end(), ram_.begin(), ram_.end());
    for (const auto& v : voices_) {
        wr32(v.addr);
        out.push_back(static_cast<uint8_t>(v.loop & 0xFFu));
        out.push_back(static_cast<uint8_t>((v.loop >> 8) & 0xFFu));
        out.push_back(v.end);
        out.push_back(v.freq);
        out.push_back(v.lvol);
        out.push_back(v.rvol);
        out.push_back(v.ctrl);
    }
    wr32(phase_acc_);
    wr32(static_cast<uint32_t>(last_l_));
    wr32(static_cast<uint32_t>(last_r_));
    wr64(active_voice_ticks_);
}

bool SegaPcm::load_state(const uint8_t* data, size_t size, size_t& pos) {
    auto rd32 = [&](uint32_t& v) -> bool {
        if (pos + 4 > size) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(data[pos++]) << (i * 8);
        return true;
    };
    auto rd64 = [&](uint64_t& v) -> bool {
        if (pos + 8 > size) return false;
        v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(data[pos++]) << (i * 8);
        return true;
    };
    if (pos + ram_.size() + voices_.size() * 11 + 20 > size) return false;
    std::copy_n(data + pos, ram_.size(), ram_.begin());
    pos += ram_.size();
    for (auto& v : voices_) {
        if (!rd32(v.addr)) return false;
        const uint16_t lo = data[pos++];
        const uint16_t hi = data[pos++];
        v.loop = static_cast<uint16_t>(lo | (hi << 8));
        v.end  = data[pos++];
        v.freq = data[pos++];
        v.lvol = data[pos++];
        v.rvol = data[pos++];
        v.ctrl = data[pos++];
    }
    uint32_t ll = 0, lr = 0;
    if (!rd32(phase_acc_) || !rd32(ll) || !rd32(lr) || !rd64(active_voice_ticks_)) return false;
    last_l_ = static_cast<int32_t>(ll);
    last_r_ = static_cast<int32_t>(lr);
    return true;
}

} // namespace sh::audio
