#include "hardware/machine.hpp"
#include "m68k/m68k_interpreter.hpp"

#ifdef SH_HAS_RECOMPILED
#include "recomp_entry.hpp"
#endif

#include <algorithm>
#include <cstdio>
#include <fstream>

namespace sh::hw {

uint8_t Machine::SoundBus::read(uint16_t addr) {
    if (addr < 0x8000u) {
        return roms ? roms->z80[addr] : 0;
    }
    if (addr >= 0xC000u && addr < 0xD000u) {
        return ram[addr & 0x7FFu];
    }
    if (addr >= 0xD000u && addr < 0xE000u) {
        return ym ? ym->read(static_cast<uint8_t>(addr & 1u)) : 0;
    }
    if (addr >= 0xE000u && addr < 0xF000u) {
        return pcm ? pcm->read(static_cast<uint16_t>(addr & 0xFFu)) : 0;
    }
    return 0xFFu;
}

void Machine::SoundBus::write(uint16_t addr, uint8_t val) {
    if (addr >= 0xC000u && addr < 0xD000u) {
        ram[addr & 0x7FFu] = val;
        return;
    }
    if (addr >= 0xD000u && addr < 0xE000u) {
        if (ym) ym->write(static_cast<uint8_t>(addr & 1u), val);
        return;
    }
    if (addr >= 0xE000u && addr < 0xF000u) {
        if (pcm) pcm->write(static_cast<uint16_t>(addr & 0xFFu), val);
        return;
    }
}

uint8_t Machine::SoundBus::in(uint16_t port) {
    // segahang.cpp: map(0x40, 0x40).mirror(0x3f) -> 0x40..0x7F asserts ACK (/OBF HIGH)
    if ((port & 0xC0u) == 0x40u) {
        if (mem) {
            mem->ppi0[2] |= 0x80u;
            mem->sound_obf_low = false;
        }
        return latch;
    }
    return 0xFFu;
}

void Machine::SoundBus::out(uint16_t port, uint8_t val) {
    (void)port;
    (void)val;
}

bool Machine::is_main_theme_cmd(uint8_t cmd) {
    return cmd >= 0xADu && cmd <= 0xB1u;
}

bool Machine::is_boss_theme_cmd(uint8_t cmd) {
    switch (cmd) {
        case 0xA4u: case 0xA5u: case 0xA6u:
        case 0xAAu: case 0xABu: case 0xB2u:
            return true;
        default:
            return false;
    }
}

bool Machine::is_bonus_theme_cmd(uint8_t cmd) {
    return cmd == 0xB8u;
}

bool Machine::is_bgm_cmd(uint8_t cmd) {
    switch (cmd) {
        case 0xA3u: case 0xA4u: case 0xA5u: case 0xA6u:
        case 0xAAu: case 0xABu:
        case 0xADu: case 0xAEu: case 0xAFu: case 0xB0u: case 0xB1u: case 0xB2u:
        case 0xB7u: case 0xB8u: case 0xB9u:
            return true;
        default:
            return false;
    }
}

bool Machine::is_bgm_stop_cmd(uint8_t cmd) {
    return cmd == 0x00u || cmd == 0xFFu || (cmd >= 0x01u && cmd <= 0x7Fu);
}

bool Machine::should_mute_bgm_state(BgmState st) const {
    const uint8_t mask = audio_cfg_.custom_bgm_slots_mask;
    switch (audio_cfg_.custom_bgm_mode) {
        case CustomBgmMode::Off:
            return false;
        case CustomBgmMode::MainTheme: // Per-slot mode: empty slots keep original arcade music
            switch (st) {
                case BgmState::MainTheme: return (mask & kBgmSlotMain) != 0u;
                case BgmState::Boss:      return (mask & kBgmSlotBoss) != 0u;
                case BgmState::Bonus:     return (mask & kBgmSlotBonus) != 0u;
                default:                  return false;
            }
        case CustomBgmMode::AllBgm:
            switch (st) {
                case BgmState::MainTheme: return (mask & kBgmSlotMain) != 0u;
                case BgmState::Boss:      return (mask & (kBgmSlotBoss | kBgmSlotMain)) != 0u;
                case BgmState::Bonus:     return (mask & (kBgmSlotBonus | kBgmSlotMain)) != 0u;
                case BgmState::OtherBgm:  return (mask & kBgmSlotMain) != 0u;
                case BgmState::Stopped:   return false;
            }
            return false;
    }
    return false;
}

void Machine::update_bgm_state(BgmState next) {
    if (next != bgm_state_) {
        bgm_state_ = next;
        ++bgm_seq_;
    }
}

void Machine::set_audio_config(const AudioMixConfig& cfg) {
    AudioMixConfig clamped = cfg;
    clamped.master_gain = std::clamp(clamped.master_gain, 0.0f, 1.5f);
    clamped.fm_gain     = std::clamp(clamped.fm_gain,     0.0f, 1.5f);
    clamped.ssg_gain    = std::clamp(clamped.ssg_gain,    0.0f, 1.5f);
    clamped.pcm_gain    = std::clamp(clamped.pcm_gain,    0.0f, 1.5f);
    clamped.custom_bgm_slots_mask &= 0x07u;

    const bool routing_changed = (clamped.custom_bgm_mode != audio_cfg_.custom_bgm_mode) ||
                                 (clamped.custom_bgm_slots_mask != audio_cfg_.custom_bgm_slots_mask);
    const bool was_muting = should_mute_bgm_state(bgm_state_);
    audio_cfg_ = clamped;
    const bool now_muting = should_mute_bgm_state(bgm_state_);

    if (roms_ && !mem_.z80_reset_asserted) {
        if (!was_muting && now_muting) {
            sound_bus_.latch = 0x00u;
            z80_.assert_nmi();
        } else if (was_muting && !now_muting && last_bgm_cmd_ != 0u) {
            sound_bus_.latch = last_bgm_cmd_;
            z80_.assert_nmi();
        }
    }
    if (routing_changed) {
        ++bgm_seq_;
    }
}

Machine::Machine() : main_bus_(mem_), sub_bus_(mem_) {
    audio_buf_.resize(kSamplesPerFrame * 2, 0);
    sound_bus_.mem = &mem_;
    sound_bus_.ym = &ym2203_;
    sound_bus_.pcm = &segapcm_;

    ym2203_.set_irq_callback([this](bool asserted) {
        z80_.set_irq(asserted);
    });

    mem_.on_sound_cmd = [this](uint8_t cmd) {
        if (is_main_theme_cmd(cmd)) {
            last_bgm_cmd_ = cmd;
            update_bgm_state(BgmState::MainTheme);
        } else if (is_boss_theme_cmd(cmd)) {
            last_bgm_cmd_ = cmd;
            update_bgm_state(BgmState::Boss);
        } else if (is_bonus_theme_cmd(cmd)) {
            last_bgm_cmd_ = cmd;
            update_bgm_state(BgmState::Bonus);
        } else if (is_bgm_cmd(cmd)) {
            last_bgm_cmd_ = cmd;
            update_bgm_state(BgmState::OtherBgm);
        } else if (is_bgm_stop_cmd(cmd)) {
            last_bgm_cmd_ = 0u;
            update_bgm_state(BgmState::Stopped);
        }

        uint8_t forwarded = cmd;
        if (is_bgm_cmd(cmd) && should_mute_bgm_state(bgm_state_)) {
            forwarded = 0x00u;
        }
        sound_bus_.latch = forwarded;
        z80_.assert_nmi();
    };
    mem_.on_z80_reset = [this](bool asserted) {
        if (asserted) {
            z80_.reset();
            ym2203_.reset();
            segapcm_.reset();
            last_bgm_cmd_ = 0u;
            bgm_state_ = BgmState::Stopped;
            ++bgm_seq_;
        }
    };
    mem_.on_sub_irq4 = [this]() {
        sub_cpu_.assert_irq(4);
    };
    mem_.on_sub_reset = [this](bool asserted) {
        if (asserted) {
            sub_cpu_.reset(sub_bus_);
        }
    };
}

bool Machine::load_rom(const rom::RomSet& roms) {
    if (!roms.valid) return false;
    roms_ = &roms;
    mem_.roms = &roms;
    sound_bus_.roms = &roms;
    segapcm_.set_rom(roms.pcm);
    video_.init(roms);
    reset();
    return true;
}

void Machine::reset() {
    mem_.reset();
    sound_bus_.ram.fill(0);
    sound_bus_.latch = 0x80;

    main_cpu_.reset(main_bus_);
    sub_cpu_.reset(sub_bus_);
    main_fallback_pcs_.clear();
    sub_fallback_pcs_.clear();

    main_cpu_.on_fallback_pc = [this](uint32_t pc) {
        if (main_fallback_pcs_.size() < 4096) main_fallback_pcs_.insert(pc);
    };
    sub_cpu_.on_fallback_pc = [this](uint32_t pc) {
        if (sub_fallback_pcs_.size() < 4096) sub_fallback_pcs_.insert(pc);
    };

    z80_.reset();
    ym2203_.reset();
    segapcm_.reset();
    last_bgm_cmd_ = 0u;
    bgm_state_ = BgmState::Stopped;
    ++bgm_seq_;
    audio_buf_.assign(kSamplesPerFrame * 2, 0);
    audio_frames_generated_ = 0;
    audio_acc_ = 0;
    frame_count_ = 0;
    prev_snapshot_.valid = false;
    sync_widescreen_margin();
}

void Machine::sync_widescreen_margin() {
    if (video_cfg_.widescreen && widescreen_culling_fix_) {
        const int pad = (video_cfg_.logical_width - video::VideoRenderer::kWidth) / 2;
        main_cpu_.widescreen_margin_px = static_cast<int16_t>(std::clamp(pad + 48, 0, 256));
    } else {
        main_cpu_.widescreen_margin_px = 0;
    }
}

void Machine::capture_snapshot() {
    prev_snapshot_.road_ram = mem_.road_ram;
    prev_snapshot_.sprite_ram = mem_.sprite_ram;
    prev_snapshot_.text_ram = mem_.text_ram;
    prev_snapshot_.display_enable = mem_.display_enable;
    prev_snapshot_.screen_flip = mem_.screen_flip;
    prev_snapshot_.tilemap_rowscroll = mem_.tilemap_rowscroll;
    prev_snapshot_.tilemap_colscroll = mem_.tilemap_colscroll;
    prev_snapshot_.valid = (frame_count_ > 0);
}

void Machine::set_video_config(const video::VideoConfig& cfg) {
    video_.set_config(cfg);
    video_cfg_ = video_.config();
    sync_widescreen_margin();
    if (roms_) {
        video_.render(mem_, layers_);
    }
}

void Machine::set_widescreen_culling_fix(bool enable) {
    widescreen_culling_fix_ = enable;
    sync_widescreen_margin();
}

void Machine::render_interpolated(float alpha) {
    if (!roms_) return;
    video_.render_interpolated(prev_snapshot_, mem_, layers_, alpha);
}

void Machine::set_use_recompiled(bool enable) {
    use_recompiled_ = enable;
}

void Machine::step_frame(bool render_video) {
    if (!roms_) return;

    capture_snapshot();
    sync_widescreen_margin();

    constexpr int kScanlines = 262;
    constexpr int32_t kMainCycPerLine = 636;  // ~10 MHz / 60 / 262
    constexpr int32_t kSubCycPerLine  = 636;  // ~10 MHz / 60 / 262
    constexpr int32_t kZ80CycPerLine  = 254;  // ~4 MHz / 60 / 262

    audio_frames_generated_ = 0;

    const int32_t master_q = static_cast<int32_t>(std::clamp(audio_cfg_.master_gain, 0.0f, 1.5f) * 256.0f + 0.5f);
    const float fm_gain = audio_cfg_.fm_gain;
    const float ssg_gain = audio_cfg_.ssg_gain;
    const float pcm_gain = audio_cfg_.pcm_gain;

    auto emit_audio_sample = [&]() {
        int32_t l = 0;
        int32_t r = 0;
        const bool muted = mem_.z80_reset_asserted || mem_.audio_mute;
        if (!muted) {
            const int32_t ym_sample = ym2203_.generate_sample(kSampleRate, fm_gain, ssg_gain);
            l = ym_sample;
            r = ym_sample;
            segapcm_.mix_sample(l, r, kSampleRate, pcm_gain);
            if (master_q == 0) {
                l = 0;
                r = 0;
            } else if (master_q != 256) {
                l = static_cast<int32_t>((static_cast<int64_t>(l) * master_q) / 256);
                r = static_cast<int32_t>((static_cast<int64_t>(r) * master_q) / 256);
            }
        }
        audio_buf_[audio_frames_generated_ * 2 + 0] = static_cast<int16_t>(std::clamp(l, -32768, 32767));
        audio_buf_[audio_frames_generated_ * 2 + 1] = static_cast<int16_t>(std::clamp(r, -32768, 32767));
        ++audio_frames_generated_;
    };

    for (int line = 0; line < kScanlines; ++line) {
        if (line == 224) {
            // Sub 68k receives IRQ4 strictly from Main 0x126C via i8255[1] Port A bit 6
            main_cpu_.assert_irq(4);
        }

        // Run Main 68000
#ifdef SH_HAS_RECOMPILED
        if (use_recompiled_) sh_recomp::main68k::run_cycles(main_cpu_, main_bus_, kMainCycPerLine);
        else m68k::M68kInterpreter::run_cycles(main_cpu_, main_bus_, kMainCycPerLine);
#else
        m68k::M68kInterpreter::run_cycles(main_cpu_, main_bus_, kMainCycPerLine);
#endif

        // Run Sub 68000 (when not held in reset)
        if (!mem_.sub_reset_asserted) {
#ifdef SH_HAS_RECOMPILED
            if (use_recompiled_) sh_recomp::sub68k::run_cycles(sub_cpu_, sub_bus_, kSubCycPerLine);
            else m68k::M68kInterpreter::run_cycles(sub_cpu_, sub_bus_, kSubCycPerLine);
#else
            m68k::M68kInterpreter::run_cycles(sub_cpu_, sub_bus_, kSubCycPerLine);
#endif
        }

        // Keep HLE ADC values mirrored into RAM 0x040492/0x040493 only if vec[26] is unpatched (0xFFFF)
        if (line == 223 && mem_.roms && mem_.roms->read_main_be32(26 * 4) == 0x0000FFFFu) {
            mem_.main_ram[0x0492] = std::clamp<uint8_t>(mem_.input.stick_x, 0x20u, 0xE0u);
            mem_.main_ram[0x0493] = std::clamp<uint8_t>(mem_.input.stick_y, 0x20u, 0xE0u);
            mem_.main_ram[0x0494] = 0x80u;
            mem_.main_ram[0x0495] = 0x80u;
            mem_.main_ram[0x0496] = 0x80u;
            mem_.main_ram[0x0497] = 0x80u;
        }

        // Run Z80 + YM2203 clocks
        if (!mem_.z80_reset_asserted) {
            const int64_t zprev = z80_.cycles;
            z80_.run_cycles(sound_bus_, kZ80CycPerLine);
            const int32_t zdelta = static_cast<int32_t>(z80_.cycles - zprev);
            ym2203_.advance_clocks(zdelta);
        }

        // Generate proportional stereo audio samples
        audio_acc_ += kSamplesPerFrame;
        while (audio_acc_ >= static_cast<uint32_t>(kScanlines) && audio_frames_generated_ < kSamplesPerFrame) {
            audio_acc_ -= static_cast<uint32_t>(kScanlines);
            emit_audio_sample();
        }
    }

    while (audio_frames_generated_ < kSamplesPerFrame) {
        emit_audio_sample();
    }

    if (render_video) {
        video_.render(mem_, layers_);
    }
    ++frame_count_;
}

MachineStats Machine::stats() const {
    MachineStats st;
    st.frames = frame_count_;
    st.main_pc = main_cpu_.pc;
    st.sub_pc = sub_cpu_.pc;
    st.z80_pc = z80_.pc;
    st.main_fallbacks = main_cpu_.fallback_count;
    st.sub_fallbacks = sub_cpu_.fallback_count;
    st.sound_cmds = mem_.sound_cmd_count;
    st.last_sound_cmd = mem_.last_sound_cmd;
    st.pcm_active_ticks = segapcm_.active_voice_ticks();
    st.unique_main_fallback_pcs = main_fallback_pcs_.size();
    st.unique_sub_fallback_pcs = sub_fallback_pcs_.size();
    return st;
}

bool Machine::dump_fallback_pcs(const std::string& main_out, const std::string& sub_out) const {
    if (!main_out.empty()) {
        std::ofstream ofs(main_out);
        if (!ofs) return false;
        for (uint32_t pc : main_fallback_pcs_) {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "0x%06X\n", pc);
            ofs << buf;
        }
    }
    if (!sub_out.empty()) {
        std::ofstream ofs(sub_out);
        if (!ofs) return false;
        for (uint32_t pc : sub_fallback_pcs_) {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "0x%06X\n", pc);
            ofs << buf;
        }
    }
    return true;
}

std::vector<uint8_t> Machine::save_state() {
    std::vector<uint8_t> out;
    out.reserve(140 * 1024);

    auto wr8 = [&](uint8_t v) { out.push_back(v); };
    auto wr16 = [&](uint16_t v) {
        out.push_back(static_cast<uint8_t>(v & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    };
    auto wr32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    };
    auto wr64 = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    };
    auto wr_bool = [&](bool v) { wr8(v ? 1u : 0u); };
    auto wr_bytes = [&](const auto& arr) {
        out.insert(out.end(), arr.begin(), arr.end());
    };
    auto wr_m68k = [&](const m68k::M68kState& c) {
        for (int i = 0; i < 8; ++i) wr32(c.d[i]);
        for (int i = 0; i < 8; ++i) wr32(c.a[i]);
        wr32(c.usp); wr32(c.ssp); wr32(c.pc); wr16(c.sr);
        wr64(static_cast<uint64_t>(c.cycles));
        wr_bool(c.stopped); wr_bool(c.halted);
        wr8(c.pending_irq); wr8(c.last_irq_level); wr_bool(c.nmi_pending);
    };

    // Magic + Version
    wr8('S'); wr8('H'); wr8('S'); wr8('S');
    wr32(1u);

    // Board memory & peripherals
    wr_bytes(mem_.main_ram);
    wr_bytes(mem_.tile_ram);
    wr_bytes(mem_.text_ram);
    wr_bytes(mem_.palette_ram);
    wr_bytes(mem_.shared_ram);
    wr_bytes(mem_.sprite_ram);
    wr_bytes(mem_.road_ram);
    wr_bytes(mem_.ppi0);
    wr_bytes(mem_.ppi1);
    wr_bool(mem_.sub_reset_asserted);
    wr_bool(mem_.z80_reset_asserted);
    wr_bool(mem_.video_enable);
    wr_bool(mem_.display_enable);
    wr_bool(mem_.screen_flip);
    wr_bool(mem_.tilemap_rowscroll);
    wr_bool(mem_.tilemap_colscroll);
    wr_bool(mem_.audio_mute);
    wr_bool(mem_.sound_obf_low);
    wr8(mem_.last_sound_cmd);
    wr32(mem_.sound_cmd_count);
    mem_.mcu.save_state(out);

    // Main & Sub 68k CPUs
    wr_m68k(main_cpu_);
    wr_m68k(sub_cpu_);

    // Sound bus + Z80 CPU
    wr_bytes(sound_bus_.ram);
    wr8(sound_bus_.latch);
    wr16(z80_.pc); wr16(z80_.sp);
    wr8(z80_.a); wr8(z80_.f); wr8(z80_.b); wr8(z80_.c);
    wr8(z80_.d); wr8(z80_.e); wr8(z80_.h); wr8(z80_.l);
    wr8(z80_.a2); wr8(z80_.f2); wr8(z80_.b2); wr8(z80_.c2);
    wr8(z80_.d2); wr8(z80_.e2); wr8(z80_.h2); wr8(z80_.l2);
    wr16(z80_.ix); wr16(z80_.iy);
    wr8(z80_.i_reg); wr8(z80_.r_reg); wr8(z80_.im);
    wr_bool(z80_.iff1); wr_bool(z80_.iff2); wr_bool(z80_.halted);
    wr_bool(z80_.nmi_pending); wr_bool(z80_.irq_line);
    wr64(static_cast<uint64_t>(z80_.cycles));

    // YM2203
    auto ym_blob = ym2203_.save_state();
    wr32(static_cast<uint32_t>(ym_blob.size()));
    out.insert(out.end(), ym_blob.begin(), ym_blob.end());

    // SegaPCM discrete
    segapcm_.save_state(out);

    // Machine timing
    wr32(audio_acc_);
    wr64(frame_count_);

    // Optional BGM1 trailer (backward-compatible with existing SHSS v1 savestates)
    wr8('B'); wr8('G'); wr8('M'); wr8('1');
    wr8(static_cast<uint8_t>(bgm_state_));
    wr8(last_bgm_cmd_);
    wr8(0u);
    wr8(0u);
    return out;
}

bool Machine::load_state(std::span<const uint8_t> data) {
    if (!roms_) return false;
    const uint8_t* ptr = data.data();
    const size_t size = data.size();
    size_t pos = 0;

    auto rd8 = [&](uint8_t& v) -> bool {
        if (pos + 1 > size) return false;
        v = ptr[pos++];
        return true;
    };
    auto rd16 = [&](uint16_t& v) -> bool {
        if (pos + 2 > size) return false;
        v = static_cast<uint16_t>(ptr[pos] | (ptr[pos + 1] << 8));
        pos += 2;
        return true;
    };
    auto rd32 = [&](uint32_t& v) -> bool {
        if (pos + 4 > size) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(ptr[pos++]) << (i * 8);
        return true;
    };
    auto rd64 = [&](uint64_t& v) -> bool {
        if (pos + 8 > size) return false;
        v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(ptr[pos++]) << (i * 8);
        return true;
    };
    auto rd_bool = [&](bool& v) -> bool {
        uint8_t b = 0;
        if (!rd8(b)) return false;
        v = (b != 0);
        return true;
    };
    auto rd_bytes = [&](auto& arr) -> bool {
        if (pos + arr.size() > size) return false;
        std::copy_n(ptr + pos, arr.size(), arr.begin());
        pos += arr.size();
        return true;
    };
    auto rd_m68k = [&](m68k::M68kState& c) -> bool {
        for (int i = 0; i < 8; ++i) if (!rd32(c.d[i])) return false;
        for (int i = 0; i < 8; ++i) if (!rd32(c.a[i])) return false;
        uint64_t cyc = 0;
        if (!rd32(c.usp) || !rd32(c.ssp) || !rd32(c.pc) || !rd16(c.sr) || !rd64(cyc)) return false;
        c.cycles = static_cast<int64_t>(cyc);
        if (!rd_bool(c.stopped) || !rd_bool(c.halted) ||
            !rd8(c.pending_irq) || !rd8(c.last_irq_level) || !rd_bool(c.nmi_pending)) return false;
        return true;
    };

    if (size < 8 || ptr[0] != 'S' || ptr[1] != 'H' || ptr[2] != 'S' || ptr[3] != 'S') return false;
    pos = 4;
    uint32_t ver = 0;
    if (!rd32(ver) || ver != 1u) return false;

    if (!rd_bytes(mem_.main_ram) || !rd_bytes(mem_.tile_ram) || !rd_bytes(mem_.text_ram) ||
        !rd_bytes(mem_.palette_ram) || !rd_bytes(mem_.shared_ram) ||
        !rd_bytes(mem_.sprite_ram) || !rd_bytes(mem_.road_ram) ||
        !rd_bytes(mem_.ppi0) || !rd_bytes(mem_.ppi1)) return false;

    if (!rd_bool(mem_.sub_reset_asserted) || !rd_bool(mem_.z80_reset_asserted) ||
        !rd_bool(mem_.video_enable) || !rd_bool(mem_.display_enable) ||
        !rd_bool(mem_.screen_flip) || !rd_bool(mem_.tilemap_rowscroll) ||
        !rd_bool(mem_.tilemap_colscroll) || !rd_bool(mem_.audio_mute) ||
        !rd_bool(mem_.sound_obf_low) || !rd8(mem_.last_sound_cmd) ||
        !rd32(mem_.sound_cmd_count)) return false;
    if (!mem_.mcu.load_state(ptr, size, pos)) return false;

    if (!rd_m68k(main_cpu_) || !rd_m68k(sub_cpu_)) return false;

    if (!rd_bytes(sound_bus_.ram) || !rd8(sound_bus_.latch)) return false;
    uint64_t zcyc = 0;
    if (!rd16(z80_.pc) || !rd16(z80_.sp) ||
        !rd8(z80_.a) || !rd8(z80_.f) || !rd8(z80_.b) || !rd8(z80_.c) ||
        !rd8(z80_.d) || !rd8(z80_.e) || !rd8(z80_.h) || !rd8(z80_.l) ||
        !rd8(z80_.a2) || !rd8(z80_.f2) || !rd8(z80_.b2) || !rd8(z80_.c2) ||
        !rd8(z80_.d2) || !rd8(z80_.e2) || !rd8(z80_.h2) || !rd8(z80_.l2) ||
        !rd16(z80_.ix) || !rd16(z80_.iy) ||
        !rd8(z80_.i_reg) || !rd8(z80_.r_reg) || !rd8(z80_.im) ||
        !rd_bool(z80_.iff1) || !rd_bool(z80_.iff2) || !rd_bool(z80_.halted) ||
        !rd_bool(z80_.nmi_pending) || !rd_bool(z80_.irq_line) || !rd64(zcyc)) return false;
    z80_.cycles = static_cast<int64_t>(zcyc);

    uint32_t ym_sz = 0;
    if (!rd32(ym_sz) || pos + ym_sz > size) return false;
    if (!ym2203_.load_state(ptr + pos, ym_sz)) return false;
    pos += ym_sz;

    if (!segapcm_.load_state(ptr, size, pos)) return false;

    if (!rd32(audio_acc_) || !rd64(frame_count_)) return false;

    // Restore BGM state: prefer optional BGM1 trailer; fall back cleanly for legacy SHSS v1 saves.
    const bool has_bgm_trailer = (pos + 8 <= size &&
                                  ptr[pos + 0] == 'B' && ptr[pos + 1] == 'G' &&
                                  ptr[pos + 2] == 'M' && ptr[pos + 3] == '1');
    if (has_bgm_trailer) {
        const uint8_t st_raw = ptr[pos + 4];
        const uint8_t cmd_raw = ptr[pos + 5];
        pos += 8;
        bgm_state_ = (st_raw <= static_cast<uint8_t>(BgmState::OtherBgm))
                         ? static_cast<BgmState>(st_raw)
                         : BgmState::Stopped;
        last_bgm_cmd_ = cmd_raw;
    } else if (sound_bus_.ram[0x020] != 0u) {
        // Note: Z80 $C001 is overwritten by every SFX; permanent music track ID lives at $C02E.
        uint8_t tid = sound_bus_.ram[0x02E];
        if (tid == 0u) tid = sound_bus_.ram[0x001];
        if (tid >= 0x09u && tid <= 0x0Du) {
            bgm_state_ = BgmState::MainTheme;
            last_bgm_cmd_ = static_cast<uint8_t>(0xADu + (tid - 0x09u));
        } else if (tid == 0x02u) {
            bgm_state_ = BgmState::Boss;
            last_bgm_cmd_ = 0xA4u;
        } else if (tid == 0x03u) {
            bgm_state_ = BgmState::Boss;
            last_bgm_cmd_ = 0xA5u;
        } else if (tid == 0x04u) {
            bgm_state_ = BgmState::Boss;
            last_bgm_cmd_ = 0xA6u;
        } else if (tid == 0x07u) {
            bgm_state_ = BgmState::Boss;
            last_bgm_cmd_ = 0xAAu;
        } else if (tid == 0x08u) {
            bgm_state_ = BgmState::Boss;
            last_bgm_cmd_ = 0xABu;
        } else if (tid == 0x0Eu) {
            bgm_state_ = BgmState::Boss;
            last_bgm_cmd_ = 0xB2u;
        } else if (tid == 0x11u) {
            bgm_state_ = BgmState::Bonus;
            last_bgm_cmd_ = 0xB8u;
        } else if (tid == 0x01u) {
            bgm_state_ = BgmState::OtherBgm;
            last_bgm_cmd_ = 0xA3u;
        } else if (tid == 0x10u) {
            bgm_state_ = BgmState::OtherBgm;
            last_bgm_cmd_ = 0xB7u;
        } else if (tid == 0x12u) {
            bgm_state_ = BgmState::OtherBgm;
            last_bgm_cmd_ = 0xB9u;
        } else {
            bgm_state_ = BgmState::Stopped;
            last_bgm_cmd_ = 0u;
        }
    } else if ((mem_.main_ram[0x0408] | mem_.main_ram[0x0409]) != 0u) {
        // Legacy v0.4/v0.5 save captured while Custom BGM had muted Z80 ($C020 == 0):
        // infer stage music from Main 68k in-game flag $040408 and stage index $124034.
        const uint16_t stage = static_cast<uint16_t>(
            (static_cast<uint16_t>(mem_.shared_ram[0xC034]) << 8) |
             static_cast<uint16_t>(mem_.shared_ram[0xC035]));
        if (stage == 4u || stage == 11u) {
            bgm_state_ = BgmState::Bonus;
            last_bgm_cmd_ = 0xB8u;
        } else {
            bgm_state_ = BgmState::MainTheme;
            last_bgm_cmd_ = 0xADu;
        }
    } else {
        bgm_state_ = BgmState::Stopped;
        last_bgm_cmd_ = 0u;
    }
    ++bgm_seq_;
    if (!mem_.z80_reset_asserted) {
        if (should_mute_bgm_state(bgm_state_)) {
            sound_bus_.latch = 0x00u;
            z80_.assert_nmi();
        } else if (sound_bus_.ram[0x020] == 0u && last_bgm_cmd_ != 0u) {
            sound_bus_.latch = last_bgm_cmd_;
            z80_.assert_nmi();
        }
    }

    audio_buf_.assign(kSamplesPerFrame * 2, 0);
    audio_frames_generated_ = 0;
    prev_snapshot_.valid = false;
    sync_widescreen_margin();
    video_.render(mem_, layers_);
    return true;
}

} // namespace sh::hw
