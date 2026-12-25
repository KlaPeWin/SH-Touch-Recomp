#pragma once

#include <cstdint>
#include <functional>

namespace sh::m68k {

constexpr uint16_t kFlagC = 0x0001u;
constexpr uint16_t kFlagV = 0x0002u;
constexpr uint16_t kFlagZ = 0x0004u;
constexpr uint16_t kFlagN = 0x0008u;
constexpr uint16_t kFlagX = 0x0010u;
constexpr uint16_t kFlagS = 0x2000u;
constexpr uint16_t kFlagT = 0x8000u;
constexpr uint16_t kSrMask = 0xA71Fu;

class M68kBus {
public:
    virtual ~M68kBus() = default;
    virtual uint8_t  read8(uint32_t addr) = 0;
    virtual uint16_t read16(uint32_t addr) = 0;
    virtual uint32_t read32(uint32_t addr) = 0;
    virtual void write8(uint32_t addr, uint8_t val) = 0;
    virtual void write16(uint32_t addr, uint16_t val) = 0;
    virtual void write32(uint32_t addr, uint32_t val) = 0;
    virtual uint8_t irq_ack(uint8_t level) {
        (void)level;
        return 0; // 0 = autovector (24 + level)
    }
};

struct M68kState {
    uint32_t d[8]{};
    uint32_t a[8]{};
    uint32_t usp = 0;
    uint32_t ssp = 0;
    uint32_t pc = 0;
    uint16_t sr = 0x2700u;
    int64_t  cycles = 0;
    bool     stopped = false;
    bool     halted = false; // Double fault / unrecoverable
    uint8_t  pending_irq = 0;
    uint8_t  last_irq_level = 0;
    bool     nmi_pending = false;

    // Runtime visual setting (not serialized in SHSS savestates so old states stay compatible)
    int16_t  widescreen_margin_px = 0;

    uint64_t fallback_count = 0;
    std::function<void(uint32_t)> on_fallback_pc;

    uint8_t  ccr() const { return static_cast<uint8_t>(sr & 0x1Fu); }
    bool     flag_c() const { return (sr & kFlagC) != 0; }
    bool     flag_v() const { return (sr & kFlagV) != 0; }
    bool     flag_z() const { return (sr & kFlagZ) != 0; }
    bool     flag_n() const { return (sr & kFlagN) != 0; }
    bool     flag_x() const { return (sr & kFlagX) != 0; }
    bool     supervisor() const { return (sr & kFlagS) != 0; }
    uint8_t  ipl() const { return static_cast<uint8_t>((sr >> 8) & 7u); }

    void set_ccr(uint8_t c) {
        sr = static_cast<uint16_t>((sr & 0xFFE0u) | (c & 0x1Fu));
    }

    void set_sr(uint16_t new_sr) {
        new_sr &= kSrMask;
        const bool old_s = (sr & kFlagS) != 0;
        const bool new_s = (new_sr & kFlagS) != 0;
        if (old_s != new_s) {
            if (new_s) {
                usp = a[7];
                a[7] = ssp;
            } else {
                ssp = a[7];
                a[7] = usp;
            }
        }
        sr = new_sr;
    }

    void reset(M68kBus& bus) {
        for (int i = 0; i < 8; ++i) {
            d[i] = 0;
            a[i] = 0;
        }
        usp = 0;
        ssp = bus.read32(0);
        a[7] = ssp;
        pc = bus.read32(4) & 0x00FFFFFFu;
        sr = 0x2700u;
        cycles = 0;
        stopped = false;
        halted = false;
        pending_irq = 0;
        nmi_pending = false;
        fallback_count = 0;
    }

    void set_flag(uint16_t mask, bool v) {
        if (v) sr |= mask;
        else sr &= static_cast<uint16_t>(~mask);
    }

    bool eval_cond(uint8_t cc) const {
        switch (cc & 0x0Fu) {
            case 0x0: return true;                                            // T
            case 0x1: return false;                                           // F
            case 0x2: return !flag_c() && !flag_z();                          // HI
            case 0x3: return flag_c() || flag_z();                            // LS
            case 0x4: return !flag_c();                                       // CC/HS
            case 0x5: return flag_c();                                        // CS/LO
            case 0x6: return !flag_z();                                       // NE
            case 0x7: return flag_z();                                        // EQ
            case 0x8: return !flag_v();                                       // VC
            case 0x9: return flag_v();                                        // VS
            case 0xA: return !flag_n();                                       // PL
            case 0xB: return flag_n();                                        // MI
            case 0xC: return flag_n() == flag_v();                            // GE
            case 0xD: return flag_n() != flag_v();                            // LT
            case 0xE: return !flag_z() && (flag_n() == flag_v());             // GT
            case 0xF: return flag_z() || (flag_n() != flag_v());              // LE
        }
        return false;
    }

    void raise_exception(M68kBus& bus, uint8_t vector, uint32_t saved_pc, uint8_t new_ipl = 0xFF) {
        const uint16_t old_sr = sr;
        if (!supervisor()) {
            usp = a[7];
            a[7] = ssp;
            sr |= kFlagS;
        }
        sr &= static_cast<uint16_t>(~kFlagT);
        if (new_ipl <= 7) {
            sr = static_cast<uint16_t>((sr & 0xF8FFu) | (static_cast<uint16_t>(new_ipl) << 8));
        }
        a[7] -= 4;
        bus.write32(a[7] & 0x00FFFFFFu, saved_pc & 0x00FFFFFFu);
        a[7] -= 2;
        bus.write16(a[7] & 0x00FFFFFFu, old_sr);
        pc = bus.read32(static_cast<uint32_t>(vector) * 4u) & 0x00FFFFFFu;
        stopped = false;
    }

    bool check_interrupts(M68kBus& bus) {
        uint8_t lvl = pending_irq;
        if (lvl == 0) return false;
        if (lvl == 7) {
            if (!nmi_pending) return false;
            nmi_pending = false;
        } else if (lvl <= ipl()) {
            return false;
        }
        uint8_t vec = bus.irq_ack(lvl);
        if (vec == 0) vec = static_cast<uint8_t>(24 + lvl);
        if (pending_irq == lvl) pending_irq = 0;
        raise_exception(bus, vec, pc, lvl);
        cycles += 44;
        return true;
    }

    void assert_irq(uint8_t level) {
        if (level == 7 && pending_irq < 7) {
            nmi_pending = true;
        }
        if (level >= pending_irq) pending_irq = level;
    }
};

} // namespace sh::m68k
