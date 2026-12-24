#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sh::hw {

// High-level simulation of the Sega 315-5163A (8751) MCU & ADC0804 mux on Space Harrier.
// Note: sharrier.zip (classic Rev A) does not include an 8751 dump; this HLE handles
// ADC channel multiplexing and optional vector/state hooks cleanly without ROM patching.
class Mcu8751Hle {
public:
    void reset();
    void set_mux(uint8_t chan);
    void start_conversion(uint8_t stick_x, uint8_t stick_y);
    uint8_t read_adc(uint8_t stick_x, uint8_t stick_y) const;
    bool poll_irq();

    void save_state(std::vector<uint8_t>& out) const;
    bool load_state(const uint8_t* data, size_t size, size_t& pos);

private:
    uint8_t mux_chan_ = 0;
    bool adc_irq_pending_ = false;
    uint8_t last_val_ = 0x80;
};

} // namespace sh::hw
