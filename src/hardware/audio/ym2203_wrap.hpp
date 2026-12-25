#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace sh::audio {

// Clean wrapper around BSD-3 ymfm YM2203 (OPN: 3 FM channels + 3 SSG channels + timers)
class Ym2203Wrap {
public:
    Ym2203Wrap();
    ~Ym2203Wrap();

    void reset();
    uint8_t read(uint8_t offset);
    void write(uint8_t offset, uint8_t data);

    // Advance by Z80/OPN clock cycles (Space Harrier YM2203 clock = 4 MHz)
    void advance_clocks(int32_t clocks);
    // Generate one sample at 44100 Hz with independent FM/SSG gain scaling (0.0..2.0)
    int32_t generate_sample(uint32_t out_rate, float fm_gain = 1.0f, float ssg_gain = 1.0f);

    void set_irq_callback(std::function<void(bool)> cb);

    std::vector<uint8_t> save_state();
    bool load_state(const uint8_t* data, size_t size);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sh::audio
