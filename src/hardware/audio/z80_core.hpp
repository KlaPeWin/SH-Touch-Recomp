#pragma once

#include <cstdint>
#include <functional>

namespace sh::audio {

class Z80Bus {
public:
    virtual ~Z80Bus() = default;
    virtual uint8_t read(uint16_t addr) = 0;
    virtual void write(uint16_t addr, uint8_t val) = 0;
    virtual uint8_t in(uint16_t port) = 0;
    virtual void out(uint16_t port, uint8_t val) = 0;
};

class Z80Core {
public:
    void reset();
    void assert_nmi();
    void set_irq(bool asserted);
    int step(Z80Bus& bus);
    void run_cycles(Z80Bus& bus, int32_t budget);

    uint16_t pc = 0;
    uint16_t sp = 0xFFFF;
    uint8_t a = 0, f = 0, b = 0, c = 0, d = 0, e = 0, h = 0, l = 0;
    uint8_t a2 = 0, f2 = 0, b2 = 0, c2 = 0, d2 = 0, e2 = 0, h2 = 0, l2 = 0;
    uint16_t ix = 0, iy = 0;
    uint8_t i_reg = 0, r_reg = 0;
    uint8_t im = 0;
    bool iff1 = false, iff2 = false;
    bool halted = false;
    bool nmi_pending = false;
    bool irq_line = false;
    int64_t cycles = 0;

private:
    uint16_t af() const { return uint16_t((a << 8) | f); }
    uint16_t bc() const { return uint16_t((b << 8) | c); }
    uint16_t de() const { return uint16_t((d << 8) | e); }
    uint16_t hl() const { return uint16_t((h << 8) | l); }
    void set_bc(uint16_t v) { b = uint8_t(v >> 8); c = uint8_t(v); }
    void set_de(uint16_t v) { d = uint8_t(v >> 8); e = uint8_t(v); }
    void set_hl(uint16_t v) { h = uint8_t(v >> 8); l = uint8_t(v); }

    uint8_t read_r8(Z80Bus& bus, uint8_t idx);
    void write_r8(Z80Bus& bus, uint8_t idx, uint8_t val);
    uint16_t read_rp(uint8_t idx) const;
    void write_rp(uint8_t idx, uint16_t val);
    bool cond(uint8_t cc) const;
    void push16(Z80Bus& bus, uint16_t v);
    uint16_t pop16(Z80Bus& bus);
    uint8_t inc8(uint8_t v);
    uint8_t dec8(uint8_t v);
    void add8(uint8_t v, bool carry);
    void sub8(uint8_t v, bool carry, bool store = true);
    void and8(uint8_t v);
    void xor8(uint8_t v);
    void or8(uint8_t v);
    void daa();
    uint8_t shift_op(uint8_t op, uint8_t v);
    void exec_cb(Z80Bus& bus, bool indexed, uint16_t addr);
    void exec_ed(Z80Bus& bus);
    int exec_main(Z80Bus& bus, uint8_t op, int index_mode); // 0=HL, 1=IX, 2=IY
};

} // namespace sh::audio
