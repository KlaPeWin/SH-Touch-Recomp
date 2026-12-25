#include "hardware/audio/ym2203_wrap.hpp"

#include "ymfm_opn.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace sh::audio {

struct Ym2203Wrap::Impl final : public ymfm::ymfm_interface {
    static constexpr uint32_t kClock = 4000000u; // 4 MHz on Space Harrier board

    ymfm::ym2203 chip;
    std::function<void(bool)> irq_cb;
    std::array<int64_t, 2> timer_remaining{{-1, -1}};
    int64_t busy_remaining = 0;
    uint64_t sample_acc = 0;
    int32_t last_sample = 0;

    Impl() : chip(*this) {
        chip.set_fidelity(ymfm::OPN_FIDELITY_MIN);
    }

    void reset() {
        chip.reset();
        chip.set_fidelity(ymfm::OPN_FIDELITY_MIN);
        timer_remaining = {{-1, -1}};
        busy_remaining = 0;
        sample_acc = 0;
        last_sample = 0;
    }

    void ymfm_sync_mode_write(uint8_t data) override {
        ymfm::ymfm_interface::ymfm_sync_mode_write(data);
    }

    void ymfm_sync_check_interrupts() override {
        ymfm::ymfm_interface::ymfm_sync_check_interrupts();
    }

    void ymfm_set_timer(uint32_t tnum, int32_t duration_in_clocks) override {
        if (tnum < 2) {
            timer_remaining[tnum] = (duration_in_clocks < 0) ? -1 : duration_in_clocks;
        }
    }

    void ymfm_set_busy_end(uint32_t clocks) override {
        busy_remaining = clocks;
    }

    bool ymfm_is_busy() override {
        return busy_remaining > 0;
    }

    void ymfm_update_irq(bool asserted) override {
        if (irq_cb) irq_cb(asserted);
    }

    void advance_clocks(int32_t clocks) {
        if (busy_remaining > 0) {
            busy_remaining -= clocks;
            if (busy_remaining < 0) busy_remaining = 0;
        }
        for (uint32_t t = 0; t < 2; ++t) {
            if (timer_remaining[t] >= 0) {
                timer_remaining[t] -= clocks;
                if (timer_remaining[t] <= 0) {
                    timer_remaining[t] = -1;
                    m_engine->engine_timer_expired(t);
                }
            }
        }
    }

    int32_t generate_sample(uint32_t out_rate, float fm_gain, float ssg_gain) {
        const int32_t fm_q  = static_cast<int32_t>(std::clamp(fm_gain,  0.0f, 2.0f) * 256.0f + 0.5f);
        const int32_t ssg_q = static_cast<int32_t>(std::clamp(ssg_gain, 0.0f, 2.0f) * 256.0f + 0.5f);
        const uint32_t native_rate = chip.sample_rate(kClock);
        sample_acc += native_rate;
        int64_t acc = 0;
        uint32_t count = 0;
        while (sample_acc >= out_rate) {
            sample_acc -= out_rate;
            ymfm::ym2203::output_data out{};
            chip.generate(&out, 1);
            // out.data[0] = FM, out.data[1..3] = SSG A/B/C
            // Match segahang.cpp ratio: FM 0.15, each SSG 0.05 (3:1 FM to SSG per channel)
            const int32_t fm  = out.data[0];
            const int32_t ssg = out.data[1] + out.data[2] + out.data[3];
            const int64_t fm_part  = (static_cast<int64_t>(fm) * 7 * fm_q) / 256;
            const int64_t ssg_part = (static_cast<int64_t>((ssg * 7) / 3) * ssg_q) / 256;
            acc += (fm_part + ssg_part) / 20;
            ++count;
        }
        if (count > 0) {
            last_sample = static_cast<int32_t>(acc / count);
        }
        return last_sample;
    }
};

Ym2203Wrap::Ym2203Wrap() : impl_(std::make_unique<Impl>()) {}
Ym2203Wrap::~Ym2203Wrap() = default;

void Ym2203Wrap::reset() { impl_->reset(); }
uint8_t Ym2203Wrap::read(uint8_t offset) { return impl_->chip.read(offset & 1u); }
void Ym2203Wrap::write(uint8_t offset, uint8_t data) { impl_->chip.write(offset & 1u, data); }
void Ym2203Wrap::advance_clocks(int32_t clocks) { impl_->advance_clocks(clocks); }
int32_t Ym2203Wrap::generate_sample(uint32_t out_rate, float fm_gain, float ssg_gain) {
    return impl_->generate_sample(out_rate, fm_gain, ssg_gain);
}
void Ym2203Wrap::set_irq_callback(std::function<void(bool)> cb) { impl_->irq_cb = std::move(cb); }

std::vector<uint8_t> Ym2203Wrap::save_state() {
    std::vector<uint8_t> chip_buf;
    ymfm::ymfm_saved_state ss(chip_buf, true);
    impl_->chip.save_restore(ss);

    std::vector<uint8_t> out;
    out.reserve(4 + chip_buf.size() + 36);
    auto wr32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    };
    auto wr64 = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    };
    wr32(static_cast<uint32_t>(chip_buf.size()));
    out.insert(out.end(), chip_buf.begin(), chip_buf.end());
    wr64(static_cast<uint64_t>(impl_->timer_remaining[0]));
    wr64(static_cast<uint64_t>(impl_->timer_remaining[1]));
    wr64(static_cast<uint64_t>(impl_->busy_remaining));
    wr64(impl_->sample_acc);
    wr32(static_cast<uint32_t>(impl_->last_sample));
    return out;
}

bool Ym2203Wrap::load_state(const uint8_t* data, size_t size) {
    size_t pos = 0;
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
    uint32_t chip_sz = 0;
    if (!rd32(chip_sz) || pos + chip_sz + 36 > size) return false;

    std::vector<uint8_t> chip_buf(data + pos, data + pos + chip_sz);
    pos += chip_sz;

    uint64_t t0 = 0, t1 = 0, busy = 0, sacc = 0;
    uint32_t last = 0;
    if (!rd64(t0) || !rd64(t1) || !rd64(busy) || !rd64(sacc) || !rd32(last)) return false;

    ymfm::ymfm_saved_state ss(chip_buf, false);
    impl_->chip.save_restore(ss);
    impl_->timer_remaining[0] = static_cast<int64_t>(t0);
    impl_->timer_remaining[1] = static_cast<int64_t>(t1);
    impl_->busy_remaining = static_cast<int64_t>(busy);
    impl_->sample_acc = sacc;
    impl_->last_sample = static_cast<int32_t>(last);
    return true;
}

} // namespace sh::audio
