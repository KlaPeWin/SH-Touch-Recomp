#pragma once

#include "hardware/audio/segapcm.hpp"
#include "hardware/audio/ym2203_wrap.hpp"
#include "hardware/audio/z80_core.hpp"
#include "hardware/input_state.hpp"
#include "hardware/memory_map.hpp"
#include "hardware/video/video_renderer.hpp"
#include "m68k/m68k_state.hpp"
#include "rom/rom_set.hpp"

#include <array>
#include <cstdint>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace sh::hw {

enum class CustomBgmMode : uint8_t {
    Off = 0,
    MainTheme = 1,
    AllBgm = 2
};

enum class BgmState : uint8_t {
    Stopped   = 0,
    MainTheme = 1,
    Boss      = 2,
    Bonus     = 3,
    OtherBgm  = 4
};

static constexpr uint8_t kBgmSlotMain  = 1u << 0;
static constexpr uint8_t kBgmSlotBoss  = 1u << 1;
static constexpr uint8_t kBgmSlotBonus = 1u << 2;

struct AudioMixConfig {
    float master_gain = 1.0f; // 0.0 .. 1.5
    float fm_gain     = 1.0f; // 0.0 .. 1.5
    float ssg_gain    = 1.0f; // 0.0 .. 1.5
    float pcm_gain    = 1.0f; // 0.0 .. 1.5
    CustomBgmMode custom_bgm_mode = CustomBgmMode::Off;
    uint8_t custom_bgm_slots_mask = kBgmSlotMain;
};

struct MachineStats {
    uint64_t frames = 0;
    uint32_t main_pc = 0;
    uint32_t sub_pc = 0;
    uint16_t z80_pc = 0;
    uint64_t main_fallbacks = 0;
    uint64_t sub_fallbacks = 0;
    uint32_t sound_cmds = 0;
    uint8_t  last_sound_cmd = 0x80;
    uint64_t pcm_active_ticks = 0;
    size_t   unique_main_fallback_pcs = 0;
    size_t   unique_sub_fallback_pcs = 0;
};

class Machine {
public:
    static constexpr uint32_t kSampleRate = 44100;
    static constexpr uint32_t kSamplesPerFrame = kSampleRate / 60; // 735 stereo frames @ 60 Hz

    Machine();

    bool load_rom(const rom::RomSet& roms);
    void reset();
    void set_use_recompiled(bool enable);
    bool use_recompiled() const { return use_recompiled_; }

    InputState& input() { return mem_.input; }
    LayerMask& layers() { return layers_; }

    // Execute one 60 Hz arcade frame: optionally renders RGBA framebuffer and generates stereo audio
    void step_frame(bool render_video = true);

    // Runtime display configuration (Hi-Res scale, auto-widescreen width, Stage 2 culling fix)
    void set_video_config(const video::VideoConfig& cfg);
    void set_widescreen_culling_fix(bool enable);
    bool widescreen_culling_fix() const { return widescreen_culling_fix_; }
    const video::VideoConfig& video_config() const { return video_.config(); }
    void render_interpolated(float alpha);

    // Runtime audio mixer & custom BGM interception (not stored in SHSS v1 savestates)
    static bool is_main_theme_cmd(uint8_t cmd);
    static bool is_boss_theme_cmd(uint8_t cmd);
    static bool is_bonus_theme_cmd(uint8_t cmd);
    static bool is_bgm_cmd(uint8_t cmd);
    static bool is_bgm_stop_cmd(uint8_t cmd);

    void set_audio_config(const AudioMixConfig& cfg);
    const AudioMixConfig& audio_config() const { return audio_cfg_; }
    BgmState bgm_state() const { return bgm_state_; }
    uint32_t bgm_state_seq() const { return bgm_seq_; }
    uint8_t last_z80_latch() const { return sound_bus_.latch; }
    bool is_in_game() const { return (mem_.main_ram[0x0408] | mem_.main_ram[0x0409]) != 0u; }

    int framebuffer_width() const { return video_.width(); }
    int framebuffer_height() const { return video_.height(); }
    const uint32_t* framebuffer() const { return video_.framebuffer(); }
    const int16_t* audio_buffer() const { return audio_buf_.data(); }
    size_t audio_frame_count() const { return audio_frames_generated_; }

    MachineStats stats() const;
    bool dump_fallback_pcs(const std::string& main_out, const std::string& sub_out) const;
    std::vector<uint8_t> save_state();
    bool load_state(std::span<const uint8_t> data);
    const BoardMemory& memory() const { return mem_; }
    BoardMemory& memory_mut() { return mem_; }

private:
    struct SoundBus final : public audio::Z80Bus {
        const rom::RomSet* roms = nullptr;
        BoardMemory* mem = nullptr;
        std::array<uint8_t, 0x800> ram{};
        audio::Ym2203Wrap* ym = nullptr;
        audio::SegaPcm* pcm = nullptr;
        uint8_t latch = 0x80;

        uint8_t read(uint16_t addr) override;
        void write(uint16_t addr, uint8_t val) override;
        uint8_t in(uint16_t port) override;
        void out(uint16_t port, uint8_t val) override;
    };

    const rom::RomSet* roms_ = nullptr;
    BoardMemory mem_;
    MainBus main_bus_;
    SubBus sub_bus_;
    m68k::M68kState main_cpu_{};
    m68k::M68kState sub_cpu_{};

    audio::Z80Core z80_{};
    audio::Ym2203Wrap ym2203_{};
    audio::SegaPcm segapcm_{};
    SoundBus sound_bus_{};

    video::VideoRenderer video_{};
    video::VideoConfig video_cfg_{};
    video::VideoSnapshot prev_snapshot_{};
    bool widescreen_culling_fix_ = true;
    LayerMask layers_{};

    void sync_widescreen_margin();
    void capture_snapshot();
    bool should_mute_bgm_state(BgmState st) const;
    void update_bgm_state(BgmState next);

    AudioMixConfig audio_cfg_{};
    BgmState bgm_state_ = BgmState::Stopped;
    uint8_t last_bgm_cmd_ = 0;
    uint32_t bgm_seq_ = 0;

    std::vector<int16_t> audio_buf_;
    size_t audio_frames_generated_ = 0;
    uint32_t audio_acc_ = 0;
    uint64_t frame_count_ = 0;
    bool use_recompiled_ = true;

    std::set<uint32_t> main_fallback_pcs_;
    std::set<uint32_t> sub_fallback_pcs_;
};

} // namespace sh::hw
