#pragma once

#include "hardware/machine.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sh::pc {

// Native Windows Media Foundation custom BGM decoder & gapless stereo mixer.
// Supports MP3, M4A/AAC, FLAC, WAV, and OGG (when system codec is available)
// with zero external DLL dependencies.
class PcBgmPlayer {
public:
    static constexpr int kSlotMain  = 0;
    static constexpr int kSlotBoss  = 1;
    static constexpr int kSlotBonus = 2;
    static constexpr int kSlotCount = 3;

    bool init();
    void shutdown();

    bool load_slot(int slot, const std::string& utf8_path, std::string* err_out = nullptr);
    void clear_slot(int slot);
    bool has_slot(int slot) const;
    uint8_t slots_mask() const;

    void sync_bgm_state(sh::hw::BgmState st, sh::hw::CustomBgmMode mode, bool game_active);
    void reset_position();

    // Mixes active looping custom BGM into interleaved 44.1 kHz stereo int16 PCM buffer
    void mix_into(int16_t* stereo_buf, size_t frames, float gain);

private:
    int resolve_slot(sh::hw::BgmState st, sh::hw::CustomBgmMode mode) const;

    bool mf_ready_ = false;
    bool com_owned_ = false;
    std::array<std::vector<int16_t>, kSlotCount> pcm_slots_{}; // interleaved 44.1 kHz stereo
    int active_slot_ = -1;
    size_t play_frame_ = 0;
    bool playing_ = false;
};

} // namespace sh::pc
