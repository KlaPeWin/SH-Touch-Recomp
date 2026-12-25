#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace sh::audio {

// Sega discrete 8-voice PCM sound generator (Space Harrier sound board 834-5670-01).
// Matches MAME segapcm_discrete_device register map and 64 KB ROM addressing (no bank bits).
class SegaPcm {
public:
    void set_rom(std::span<const uint8_t> pcm_rom);
    void reset();

    uint8_t read(uint16_t offset) const;
    void write(uint16_t offset, uint8_t val);

    // Generate stereo sample at target output rate (native clock 4 MHz / 64 = 62500 Hz)
    void mix_sample(int32_t& out_l, int32_t& out_r, uint32_t out_rate, float pcm_gain = 1.0f);

    uint64_t active_voice_ticks() const { return active_voice_ticks_; }

    void save_state(std::vector<uint8_t>& out) const;
    bool load_state(const uint8_t* data, size_t size, size_t& pos);

private:
    struct Voice {
        uint32_t addr = 0xFFFF00u; // 16.8 fixed point
        uint16_t loop = 0xFFFFu;
        uint8_t end = 0xFFu;
        uint8_t freq = 0xFFu;
        uint8_t lvol = 0xFFu;
        uint8_t rvol = 0xFFu;
        uint8_t ctrl = 0xFFu;      // bit 0: disable, bit 1: loop disable
    };

    std::span<const uint8_t> rom_;
    std::array<uint8_t, 0x100> ram_{};
    std::array<Voice, 8> voices_{};
    uint32_t phase_acc_ = 0;
    int32_t last_l_ = 0;
    int32_t last_r_ = 0;
    uint64_t active_voice_ticks_ = 0;

    void step_chip(int32_t& out_l, int32_t& out_r);
};

} // namespace sh::audio
