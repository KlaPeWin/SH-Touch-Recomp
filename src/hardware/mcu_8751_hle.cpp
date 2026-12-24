#include "hardware/mcu_8751_hle.hpp"

#include <algorithm>

namespace sh::hw {

void Mcu8751Hle::reset() {
    mux_chan_ = 0;
    adc_irq_pending_ = false;
    last_val_ = 0x80;
}

void Mcu8751Hle::set_mux(uint8_t chan) {
    mux_chan_ = chan & 7u;
}

uint8_t Mcu8751Hle::read_adc(uint8_t stick_x, uint8_t stick_y) const {
    // Verified directly from Main 68k routine at 0x001228 & 0x005AD0 & 0x0135A2:
    // Channel 0 ($040492) = Stick X (clamped 0x20..0xE0, center 0x80)
    // Channel 1 ($040493) = Stick Y (clamped 0x20..0xE0, center 0x80)
    // Channels 2..5 = unused / center calibration
    auto clamp_adc = [](uint8_t v) -> uint8_t {
        return std::clamp<uint8_t>(v, 0x20u, 0xE0u);
    };
    switch (mux_chan_) {
        case 0: return clamp_adc(stick_x);
        case 1: return clamp_adc(stick_y);
        default: return 0x80u;
    }
}

void Mcu8751Hle::start_conversion(uint8_t stick_x, uint8_t stick_y) {
    last_val_ = read_adc(stick_x, stick_y);
    adc_irq_pending_ = true;
}

bool Mcu8751Hle::poll_irq() {
    if (adc_irq_pending_) {
        adc_irq_pending_ = false;
        return true;
    }
    return false;
}

void Mcu8751Hle::save_state(std::vector<uint8_t>& out) const {
    out.push_back(mux_chan_);
    out.push_back(adc_irq_pending_ ? 1u : 0u);
    out.push_back(last_val_);
}

bool Mcu8751Hle::load_state(const uint8_t* data, size_t size, size_t& pos) {
    if (pos + 3 > size) return false;
    mux_chan_ = data[pos++];
    adc_irq_pending_ = (data[pos++] != 0);
    last_val_ = data[pos++];
    return true;
}

} // namespace sh::hw
