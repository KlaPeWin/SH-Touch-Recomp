#include "m68k/m68k_decoder.hpp"
#include "m68k/m68k_interpreter.hpp"
#include "m68k/m68k_state.hpp"
#include "rom/rom_set.hpp"

#ifdef SH_TEST_HARDWARE
#include "hardware/machine.hpp"
#include "pc/pc_input_math.hpp"
#endif

#ifdef SH_HAS_RECOMPILED
#include "recomp_entry.hpp"
#endif

#include <cstring>
#include <iostream>
#include <vector>

using namespace sh::m68k;

namespace {

class FlatBus final : public M68kBus {
public:
    std::vector<uint8_t> rom;
    std::vector<uint8_t> ram; // 64KB @ 0x040000 or 0xC70000
    uint32_t ram_base = 0x040000u;

    explicit FlatBus(size_t ram_sz = 0x10000u) : ram(ram_sz, 0) {}

    uint8_t* ptr(uint32_t addr, bool write) {
        addr &= 0x00FFFFFFu;
        if (addr >= ram_base && addr < ram_base + ram.size()) return &ram[addr - ram_base];
        if (!write && addr < rom.size()) return &rom[addr];
        return nullptr;
    }

    uint8_t read8(uint32_t addr) override {
        auto* p = ptr(addr, false);
        return p ? *p : 0;
    }
    uint16_t read16(uint32_t addr) override {
        return static_cast<uint16_t>((static_cast<uint16_t>(read8(addr)) << 8) | read8(addr + 1));
    }
    uint32_t read32(uint32_t addr) override {
        return (static_cast<uint32_t>(read16(addr)) << 16) | read16(addr + 2);
    }
    void write8(uint32_t addr, uint8_t val) override {
        if (auto* p = ptr(addr, true)) *p = val;
    }
    void write16(uint32_t addr, uint16_t val) override {
        write8(addr, static_cast<uint8_t>(val >> 8));
        write8(addr + 1, static_cast<uint8_t>(val));
    }
    void write32(uint32_t addr, uint32_t val) override {
        write16(addr, static_cast<uint16_t>(val >> 16));
        write16(addr + 2, static_cast<uint16_t>(val));
    }
};

int g_fail = 0;
void expect(bool c, const char* msg) {
    if (!c) { std::cerr << "[FAIL] m68k: " << msg << "\n"; ++g_fail; }
}

void write_words(FlatBus& bus, uint32_t addr, std::initializer_list<uint16_t> words) {
    for (uint16_t w : words) {
        bus.write16(addr, w);
        addr += 2;
    }
}

void test_alu_and_flags() {
    FlatBus bus;
    bus.ram_base = 0x000000;
    bus.ram.assign(0x20000, 0);
    M68kState s{};
    s.sr = 0x2700;
    s.a[7] = 0x008000;

    // 1. ADD overflow + carry + X
    s.d[0] = 0x7FFFFFFFu;
    s.d[1] = 1u;
    uint32_t r = alu::do_add(s, s.d[1], s.d[0], Size::Long);
    expect(r == 0x80000000u && s.flag_n() && !s.flag_z() && s.flag_v() && !s.flag_c() && !s.flag_x(), "ADD.L signed overflow");

    r = alu::do_add(s, 1u, 0xFFFFFFFFu, Size::Long);
    expect(r == 0 && !s.flag_n() && s.flag_z() && !s.flag_v() && s.flag_c() && s.flag_x(), "ADD.L carry + zero");

    // 2. ADDX sticky Z
    s.set_ccr(kFlagZ | kFlagX);
    r = alu::do_addx(s, 0, 0xFFFFFFFFu, Size::Long);
    expect(r == 0 && s.flag_z() && s.flag_c() && s.flag_x(), "ADDX.L sticky Z preserved when result==0");
    r = alu::do_addx(s, 1u, 0, Size::Long);
    expect(r == 2u && !s.flag_z() && !s.flag_c(), "ADDX.L clears Z when result!=0");

    // 3. SUB borrow
    r = alu::do_sub(s, 5, 3, Size::Byte);
    expect(r == 0xFEu && s.flag_n() && !s.flag_z() && !s.flag_v() && s.flag_c() && s.flag_x(), "SUB.B borrow");

    // 4. ABCD / SBCD
    s.set_ccr(kFlagZ);
    uint8_t b = alu::do_abcd(s, 0x19u, 0x28u);
    expect(b == 0x47u && !s.flag_z() && !s.flag_c(), "ABCD 0x28+0x19 == 0x47");
    s.set_ccr(kFlagZ | kFlagX);
    b = alu::do_abcd(s, 0x00u, 0x99u);
    expect(b == 0x00u && s.flag_z() && s.flag_c() && s.flag_x(), "ABCD 0x99+0x00+1 == 0x00 C=1 Z preserved");
    s.set_ccr(kFlagZ);
    b = alu::do_sbcd(s, 0x19u, 0x42u);
    expect(b == 0x23u && !s.flag_z() && !s.flag_c(), "SBCD 0x42-0x19 == 0x23");

    // 5. Shifts & Rotates incl. count==0 and ASL V-flag
    s.set_flag(kFlagX, true);
    r = alu::do_shift(s, Opcode::ROXL, 0x1234u, 0, Size::Word);
    expect(r == 0x1234u && s.flag_c() && s.flag_x() && !s.flag_v(), "ROXL count=0 sets C=X");
    r = alu::do_shift(s, Opcode::LSL, 0x1234u, 0, Size::Word);
    expect(r == 0x1234u && !s.flag_c() && s.flag_x(), "LSL count=0 clears C, keeps X");
    r = alu::do_shift(s, Opcode::ASL, 0x4000u, 2, Size::Word);
    expect(r == 0 && s.flag_v() && s.flag_c() && s.flag_z(), "ASL.W detects mid-shift MSB flip for V");
    r = alu::do_shift(s, Opcode::ASR, 0x80u, 4, Size::Byte);
    expect(r == 0xF8u && s.flag_n() && !s.flag_c(), "ASR.B sign-extends");

    // 6. MULS / MULU / DIVS / DIVU
    r = alu::do_muls(s, 0xFFFEu, 3);
    expect(r == 0xFFFFFFFAu && s.flag_n() && !s.flag_v() && !s.flag_c(), "MULS -2 * 3 == -6");
    s.d[0] = 0x00000017u; // 23
    expect(alu::do_divu(s, bus, 5, s.d[0], 0x100), "DIVU ok");
    expect(s.d[0] == 0x00030004u, "DIVU 23/5 => rem=3, q=4");
    s.d[0] = static_cast<uint32_t>(-23);
    expect(alu::do_divs(s, bus, 5, s.d[0], 0x100), "DIVS ok");
    expect(static_cast<int16_t>(s.d[0] & 0xFFFFu) == -4 && static_cast<int16_t>(s.d[0] >> 16) == -3, "DIVS -23/5 => rem=-3, q=-4");

    // 7. MOVEM pre-decrement + post-increment round-trip
    s.d[0] = 0x11111111u; s.d[3] = 0x33333333u; s.a[2] = 0x00222222u; s.a[7] = 0x008000u;
    // MOVEM.L D0,D3,A2,-(A7) -> reversed mask: D0=bit15, D3=bit12, A2=bit5 -> 0x9020
    write_words(bus, 0x1000, {0x48E7u, 0x9020u, 0x4CDFu, 0x0409u}); // MOVEM.L (A7)+, D0,D3,A2
    s.pc = 0x1000;
    M68kInterpreter::step(s, bus);
    expect(s.a[7] == 0x008000u - 12, "MOVEM.L -(A7) adjusts SP by -12");
    s.d[0] = s.d[3] = s.a[2] = 0;
    M68kInterpreter::step(s, bus);
    expect(s.a[7] == 0x008000u && s.d[0] == 0x11111111u && s.d[3] == 0x33333333u && s.a[2] == 0x00222222u,
           "MOVEM.L round-trip restores D0,D3,A2,A7");

    // 8. Byte-size A7 stack alignment (MOVE.B #$5A, -(A7); MOVE.B (A7)+, D0)
    write_words(bus, 0x1100, {0x1F3Cu, 0x005Au, 0x101Fu});
    s.pc = 0x1100; s.a[7] = 0x008000u;
    M68kInterpreter::step(s, bus);
    expect(s.a[7] == 0x007FFEu && bus.read8(0x007FFEu) == 0x5Au, "MOVE.B -(A7) steps SP by 2");
    M68kInterpreter::step(s, bus);
    expect(s.a[7] == 0x008000u && (s.d[0] & 0xFFu) == 0x5Au, "MOVE.B (A7)+ steps SP by 2");

    // 9. Supervisor <-> User stack swap via SR/RTE & STOP + IRQ wakeup
    bus.write32(42 * 4, 0x002000u); // TRAP #10
    bus.write32(28 * 4, 0x002100u); // IRQ4
    s.ssp = 0x009000u; s.usp = 0x00A000u; s.a[7] = 0x009000u; s.sr = 0x2700u;
    s.set_sr(0x0000u); // Switch to User mode
    expect(!s.supervisor() && s.a[7] == 0x00A000u && s.ssp == 0x009000u, "Switch S=1->0 swaps A7 to USP");
    write_words(bus, 0x1200, {0x4E4Au}); // TRAP #10
    s.pc = 0x1200;
    M68kInterpreter::step(s, bus);
    expect(s.supervisor() && s.pc == 0x002000u && s.usp == 0x00A000u && s.a[7] == 0x009000u - 6, "TRAP #10 swaps to SSP");
    write_words(bus, 0x2000, {0x4E73u}); // RTE
    M68kInterpreter::step(s, bus);
    expect(!s.supervisor() && s.pc == 0x001202u && s.a[7] == 0x00A000u, "RTE restores USP and User mode");

    s.set_sr(0x2700u);
    write_words(bus, 0x1300, {0x4E72u, 0x2000u}); // STOP #$2000
    s.pc = 0x1300;
    M68kInterpreter::step(s, bus);
    expect(s.stopped && s.sr == 0x2000u, "STOP sets SR and halts until IRQ");
    s.assert_irq(4);
    M68kInterpreter::step(s, bus);
    expect(!s.stopped && s.pc == 0x002100u && s.ipl() == 4, "IRQ4 wakes CPU from STOP");

    if (g_fail == 0) std::cout << "[PASS] m68k unit & flag semantics tests\n";
}

#ifdef SH_HAS_RECOMPILED
void diff_test_unit(const char* name, const std::vector<uint8_t>& rom, uint32_t ram_base, size_t ram_sz,
                    void(*recomp_run)(M68kState&, M68kBus&, int32_t), int32_t total_cycles) {
    FlatBus bi(ram_sz), br(ram_sz);
    bi.rom = rom; bi.ram_base = ram_base;
    br.rom = rom; br.ram_base = ram_base;

    M68kState si{}, sr{};
    si.reset(bi);
    sr.reset(br);

    // Run in slices matching frame stepping.
    // Because recompiled basic blocks yield at block/loop boundaries, catch the single-stepping
    // interpreter up to the exact same cycle count after each slice to verify bit-exact state.
    int32_t left = total_cycles;
    bool irq_sent = false;
    while (left > 0) {
        const int32_t step = (left > 2000) ? 2000 : left;
        const int64_t prev_r = sr.cycles;
        recomp_run(sr, br, step);
        const int64_t ran = sr.cycles - prev_r;
        while (si.cycles < prev_r + ran && !si.halted) {
            M68kInterpreter::step(si, bi);
        }
        if (si.pc != sr.pc || si.sr != sr.sr || si.cycles != sr.cycles || bi.ram != br.ram) {
            break;
        }
        if (!irq_sent && left <= total_cycles / 2) {
            irq_sent = true;
            si.assert_irq(4);
            sr.assert_irq(4);
        }
        left -= step;
    }

    bool ok = true;
    if (si.pc != sr.pc || si.sr != sr.sr || si.usp != sr.usp || si.ssp != sr.ssp || si.stopped != sr.stopped) ok = false;
    for (int i = 0; i < 8; ++i) {
        if (si.d[i] != sr.d[i] || si.a[i] != sr.a[i]) ok = false;
    }
    if (bi.ram != br.ram) ok = false;

    if (!ok) {
        std::cerr << "[FAIL] diff_test " << name << ": state mismatch!\n"
                  << "  interp: PC=0x" << std::hex << si.pc << " SR=0x" << si.sr << " cyc=" << std::dec << si.cycles << "\n"
                  << "  recomp: PC=0x" << std::hex << sr.pc << " SR=0x" << sr.sr << " cyc=" << std::dec << sr.cycles << "\n";
        for (int i = 0; i < 8; ++i) {
            if (si.d[i] != sr.d[i]) std::cerr << "  D" << i << ": i=" << std::hex << si.d[i] << " r=" << sr.d[i] << std::dec << "\n";
            if (si.a[i] != sr.a[i]) std::cerr << "  A" << i << ": i=" << std::hex << si.a[i] << " r=" << sr.a[i] << std::dec << "\n";
        }
        if (bi.ram != br.ram) std::cerr << "  RAM differs!\n";
        ++g_fail;
    } else {
        std::cout << "[PASS] diff_test " << name << ": bit-exact match (PC=0x" << std::hex << sr.pc
                  << " SR=0x" << sr.sr << std::dec << " cyc=" << sr.cycles
                  << " fallbacks=" << sr.fallback_count << ")\n";
    }
}
#endif

} // namespace

int run_m68k_tests(const sh::rom::RomSet& roms) {
    g_fail = 0;
    std::cout << "=== Phase 2: 68000 Interpreter & Flag Tests ===\n";
    test_alu_and_flags();

#ifdef SH_HAS_RECOMPILED
    std::cout << "=== Phase 2: Differential Tests (Recompiler vs Interpreter) ===\n";
    diff_test_unit("main68k", roms.main_68k, 0x040000u, 0x10000u, sh_recomp::main68k::run_cycles, 50000);
    diff_test_unit("sub68k",  roms.sub_68k,  0xC70000u, 0x10000u, sh_recomp::sub68k::run_cycles,  50000);
#else
    (void)roms;
    std::cout << "[INFO] Recompiled differential tests skipped (SH_USE_RECOMPILED=OFF)\n";
#endif

#ifdef SH_TEST_HARDWARE
    {
        std::cout << "=== Phase 3/4: Savestate Determinism Test ===\n";
        sh::hw::Machine m;
        m.set_use_recompiled(
#ifdef SH_HAS_RECOMPILED
            true
#else
            false
#endif
        );
        expect(m.load_rom(roms), "savestate: load_rom failed");
        for (int f = 0; f < 280; ++f) {
            m.input().coin1 = (f >= 200 && f < 212);
            m.input().start = (f >= 230 && f < 242);
            m.input().fire = false;
            m.input().stick_x = 0x80;
            m.input().stick_y = 0x80;
            m.step_frame();
        }
        const auto state = m.save_state();
        expect(state.size() > 65536, "savestate: unexpectedly small state blob");

        auto run_60 = [&]() {
            for (int f = 0; f < 60; ++f) {
                m.input().coin1 = false;
                m.input().start = false;
                m.input().fire = ((f & 3) < 2);
                m.input().stick_x = static_cast<uint8_t>(0x30 + (f % 32));
                m.input().stick_y = static_cast<uint8_t>(0x70 + (f % 16));
                m.step_frame();
            }
        };
        run_60();
        const auto st1 = m.stats();
        std::vector<uint32_t> fb1(m.framebuffer(), m.framebuffer() + 320 * 224);

        expect(m.load_state(state), "savestate: load_state failed");
        run_60();
        const auto st2 = m.stats();
        std::vector<uint32_t> fb2(m.framebuffer(), m.framebuffer() + 320 * 224);

        const bool exact = (fb1 == fb2) &&
                           (st1.main_pc == st2.main_pc) &&
                           (st1.sub_pc == st2.sub_pc) &&
                           (st1.z80_pc == st2.z80_pc) &&
                           (st1.pcm_active_ticks == st2.pcm_active_ticks) &&
                           (st1.frames == st2.frames);
        expect(exact, "savestate: post-load replay diverged from original run");
        if (exact) {
            std::cout << "[PASS] savestate round-trip: bit-exact (" << state.size()
                      << " bytes, frames=" << st2.frames << ", pcm_ticks=" << st2.pcm_active_ticks << ")\n";
        }
    }

    // Road Widescreen Invariance Test
    {
        std::cout << "=== Stage 1: Road Widescreen Bit-Exact Invariance Test ===\n";
        sh::hw::Machine m;
        m.set_use_recompiled(
#ifdef SH_HAS_RECOMPILED
            true
#else
            false
#endif
        );
        expect(m.load_rom(roms), "road_ws: load_rom failed");
        for (int f = 0; f < 320; ++f) {
            m.input().coin1 = (f >= 120 && f < 132);
            m.input().start = (f >= 150 && f < 162);
            m.input().stick_x = 0x80;
            m.input().stick_y = 0x80;
            m.step_frame();
        }
        sh::video::RoadRenderer road;
        road.set_rom(roms.road);
        std::vector<uint16_t> fb_43(320 * 224, 0);
        std::vector<uint16_t> fb_ws(560 * 224, 0);
        road.draw(m.memory().road_ram.data(), fb_43.data(), false);
        road.draw(m.memory().road_ram.data(), fb_43.data(), true);
        road.draw(m.memory().road_ram.data(), nullptr, 1.0f, fb_ws.data(), 560, 1, false);
        road.draw(m.memory().road_ram.data(), nullptr, 1.0f, fb_ws.data(), 560, 1, true);

        int mismatches = 0;
        int first_y = -1, first_x = -1;
        uint16_t first_a = 0, first_b = 0;
        for (int y = 0; y < 224; ++y) {
            for (int x = 0; x < 320; ++x) {
                const uint16_t a = fb_43[y * 320 + x];
                const uint16_t b = fb_ws[y * 560 + (x + 120)];
                if (a != b) {
                    if (mismatches == 0) {
                        first_y = y; first_x = x; first_a = a; first_b = b;
                    }
                    ++mismatches;
                }
            }
        }
        size_t left_nz = 0, right_nz = 0;
        for (int y = 0; y < 224; ++y) {
            for (int x = 0; x < 120; ++x) if (fb_ws[y * 560 + x] != 0) ++left_nz;
            for (int x = 440; x < 560; ++x) if (fb_ws[y * 560 + x] != 0) ++right_nz;
        }
        expect(mismatches == 0, "road_ws: columns 0..319 differed from 4:3 hardware loop");
        expect(left_nz > 0 && right_nz > 0, "road_ws: widescreen wings were empty");
        if (mismatches == 0 && left_nz > 0 && right_nz > 0) {
            std::cout << "[PASS] road_widescreen_invariance: bit-exact on 320x224 (wings left="
                      << left_nz << " right=" << right_nz << " px)\n";
        } else {
            std::cerr << "[INFO] road_ws mismatches=" << mismatches
                      << " first=(" << first_x << "," << first_y << ") 43=0x"
                      << std::hex << first_a << " ws=0x" << first_b << std::dec << "\n";
        }

        // Verify Sega ROM 1-px edge notch at x=0 (row 210) is healed in widescreen
        std::vector<uint8_t> synth_road(0x1000, 0);
        // Line 0: control = 210 (monotonic ground, ROM enabled), hpos[210] = 0x0600 -> x=0 lands in left wing
        synth_road[0] = 0x00u; synth_road[1] = 210u;
        synth_road[0x200u + 210u * 2u + 0] = 0x06u;
        synth_road[0x200u + 210u * 2u + 1] = 0x00u;
        synth_road[0x600u + 210u * 2u + 0] = 0x00u;
        synth_road[0x600u + 210u * 2u + 1] = 0x2Au; // distinct colors for md=0 vs md=1
        std::vector<uint16_t> fb_edge(560 * 224, 0);
        road.draw(synth_road.data(), nullptr, 1.0f, fb_edge.data(), 560, 1, false);
        int isolated_glitches = 0;
        for (int x = 1; x < 559; ++x) {
            if (fb_edge[x - 1] == fb_edge[x + 1] && fb_edge[x] != fb_edge[x - 1]) {
                ++isolated_glitches;
            }
        }
        expect(isolated_glitches == 0, "road_ws: 1-px ROM edge glitch still visible on row 210");
        if (isolated_glitches == 0) {
            std::cout << "[PASS] road_edge_glitch_fix: row 210 seam clean (0 isolated 1-px glitches)\n";
        }
    }

    // Widescreen Hi-Res + Stage 2 Culling Fix Test
    {
        std::cout << "=== Stage 1+2: Widescreen Hi-Res (1120x448) & Culling Fix Test ===\n";
        sh::hw::Machine m;
        m.set_use_recompiled(
#ifdef SH_HAS_RECOMPILED
            true
#else
            false
#endif
        );
        expect(m.load_rom(roms), "ws_hires: load_rom failed");
        sh::video::VideoConfig cfg;
        cfg.widescreen = true;
        cfg.logical_width = 560;
        cfg.scale = 2;
        m.set_video_config(cfg);
        m.set_widescreen_culling_fix(true);
        expect(m.framebuffer_width() == 1120 && m.framebuffer_height() == 448,
               "ws_hires: unexpected framebuffer dimensions");

        for (int f = 0; f < 420; ++f) {
            m.input().coin1 = (f >= 120 && f < 132);
            m.input().start = (f >= 150 && f < 162);
            m.input().fire = (f >= 240 && ((f & 3) < 2));
            m.input().stick_x = static_cast<uint8_t>(f < 300 ? 0x40 : 0xC0);
            m.input().stick_y = 0x78;
            m.step_frame();
        }
        const auto st = m.stats();
        expect(st.main_fallbacks == 0 && st.sub_fallbacks == 0,
               "ws_hires: unexpected fallback during Stage 1 widescreen gameplay");
        const uint32_t* fb = m.framebuffer();
        size_t left_lit = 0, right_lit = 0;
        for (int y = 0; y < 448; ++y) {
            for (int x = 0; x < 240; ++x) if ((fb[y * 1120 + x] & 0x00FFFFFFu) != 0) ++left_lit;
            for (int x = 880; x < 1120; ++x) if ((fb[y * 1120 + x] & 0x00FFFFFFu) != 0) ++right_lit;
        }
        expect(left_lit > 1000 && right_lit > 1000, "ws_hires: wings appear blank");
        if (st.main_fallbacks == 0 && st.sub_fallbacks == 0 && left_lit > 1000 && right_lit > 1000) {
            std::cout << "[PASS] ws_hires_cull_fix: 1120x448 main_fb=0 sub_fb=0 (left="
                      << left_lit << " right=" << right_lit << " lit px)\n";
        }
    }

    // Frame Interpolation Test (60 -> N Hz)
    {
        std::cout << "=== High Refresh: 60->N Hz Frame Interpolation Test ===\n";
        sh::hw::Machine m;
        m.set_use_recompiled(
#ifdef SH_HAS_RECOMPILED
            true
#else
            false
#endif
        );
        expect(m.load_rom(roms), "interp: load_rom failed");
        sh::video::VideoConfig cfg;
        cfg.widescreen = true;
        cfg.logical_width = 504;
        cfg.scale = 2;
        m.set_video_config(cfg);

        for (int f = 0; f < 340; ++f) {
            m.input().coin1 = (f >= 120 && f < 132);
            m.input().start = (f >= 150 && f < 162);
            m.input().stick_x = 0x38;
            m.input().stick_y = 0x78;
            m.step_frame();
        }
        const size_t px_count = static_cast<size_t>(m.framebuffer_width()) *
                                static_cast<size_t>(m.framebuffer_height());
        std::vector<uint32_t> fb_prev(m.framebuffer(), m.framebuffer() + px_count);

        m.step_frame();
        std::vector<uint32_t> fb_curr(m.framebuffer(), m.framebuffer() + px_count);

        m.render_interpolated(0.5f);
        std::vector<uint32_t> fb_mid(m.framebuffer(), m.framebuffer() + px_count);

        m.render_interpolated(1.0f);
        std::vector<uint32_t> fb_one(m.framebuffer(), m.framebuffer() + px_count);

        size_t diff_prev = 0, diff_curr = 0;
        for (size_t i = 0; i < px_count; ++i) {
            if (fb_mid[i] != fb_prev[i]) ++diff_prev;
            if (fb_mid[i] != fb_curr[i]) ++diff_curr;
        }
        const bool one_exact = (fb_one == fb_curr);
        expect(one_exact, "interp: alpha=1.0 did not match native render()");
        expect(diff_prev > 0 && diff_curr > 0, "interp: alpha=0.5 matched prev or curr identically");
        if (one_exact && diff_prev > 0 && diff_curr > 0) {
            std::cout << "[PASS] frame_interpolation: alpha=0.5 distinct (diff_prev="
                      << diff_prev << " diff_curr=" << diff_curr << "), alpha=1.0 exact\n";
        }
    }

    // Audio Mixer & Custom BGM Interception Test
    {
        std::cout << "=== Audio Mixer & Custom BGM Interception Test ===\n";
        using sh::hw::BgmState;
        using sh::hw::CustomBgmMode;
        using sh::hw::Machine;

        // 1. Verify exact ROM-derived command classification
        for (uint8_t c : {uint8_t(0xAD), uint8_t(0xAE), uint8_t(0xAF), uint8_t(0xB0), uint8_t(0xB1)}) {
            expect(Machine::is_main_theme_cmd(c), "audio_bgm: main theme cmd not recognized");
            expect(Machine::is_bgm_cmd(c), "audio_bgm: main theme cmd missing from is_bgm_cmd");
            expect(!Machine::is_bgm_stop_cmd(c), "audio_bgm: main theme cmd misclassified as stop");
        }
        for (uint8_t c : {uint8_t(0xA4), uint8_t(0xA5), uint8_t(0xA6), uint8_t(0xAA), uint8_t(0xAB), uint8_t(0xB2)}) {
            expect(Machine::is_boss_theme_cmd(c), "audio_bgm: boss theme cmd not recognized");
            expect(Machine::is_bgm_cmd(c), "audio_bgm: boss theme cmd missing from is_bgm_cmd");
            expect(!Machine::is_main_theme_cmd(c), "audio_bgm: boss theme misclassified as main");
            expect(!Machine::is_bonus_theme_cmd(c), "audio_bgm: boss theme misclassified as bonus");
        }
        expect(Machine::is_bonus_theme_cmd(0xB8u), "audio_bgm: bonus theme 0xB8 not recognized");
        expect(Machine::is_bgm_cmd(0xB8u), "audio_bgm: bonus theme 0xB8 missing from is_bgm_cmd");
        for (uint8_t c : {uint8_t(0xA3), uint8_t(0xB7), uint8_t(0xB9)}) {
            expect(!Machine::is_main_theme_cmd(c), "audio_bgm: other BGM misclassified as main theme");
            expect(!Machine::is_boss_theme_cmd(c), "audio_bgm: other BGM misclassified as boss");
            expect(!Machine::is_bonus_theme_cmd(c), "audio_bgm: other BGM misclassified as bonus");
            expect(Machine::is_bgm_cmd(c), "audio_bgm: other BGM cmd missing from is_bgm_cmd");
            expect(!Machine::is_bgm_stop_cmd(c), "audio_bgm: other BGM misclassified as stop");
        }
        for (uint8_t c : {uint8_t(0x00), uint8_t(0x01), uint8_t(0x7F), uint8_t(0xFF)}) {
            expect(Machine::is_bgm_stop_cmd(c), "audio_bgm: stop cmd not recognized");
            expect(!Machine::is_bgm_cmd(c), "audio_bgm: stop cmd misclassified as BGM");
        }
        for (uint8_t c : {uint8_t(0x87), uint8_t(0x89), uint8_t(0xA0), uint8_t(0xA7), uint8_t(0xB5), uint8_t(0xE7)}) {
            expect(!Machine::is_bgm_cmd(c), "audio_bgm: SFX/voice misclassified as BGM");
            expect(!Machine::is_bgm_stop_cmd(c), "audio_bgm: SFX/voice misclassified as stop");
        }

        // 2. Verify per-slot & AllBgm interception preserves SFX & voices
        Machine m;
        expect(m.load_rom(roms), "audio_bgm: load_rom failed");
        auto& cmd_cb = m.memory_mut().on_sound_cmd;
        expect(static_cast<bool>(cmd_cb), "audio_bgm: on_sound_cmd callback missing");

        // Per-slot mode: Main + Boss loaded, Bonus empty
        sh::hw::AudioMixConfig acfg;
        acfg.custom_bgm_mode = CustomBgmMode::MainTheme;
        acfg.custom_bgm_slots_mask = sh::hw::kBgmSlotMain | sh::hw::kBgmSlotBoss;
        m.set_audio_config(acfg);

        cmd_cb(0xADu);
        expect(m.bgm_state() == BgmState::MainTheme, "audio_bgm: 0xAD did not enter MainTheme");
        expect(m.last_z80_latch() == 0x00u, "audio_bgm: Main slot did not mute 0xAD");
        cmd_cb(0x87u); // Voice 1
        expect(m.bgm_state() == BgmState::MainTheme, "audio_bgm: voice 0x87 altered BgmState");
        expect(m.last_z80_latch() == 0x87u, "audio_bgm: voice 0x87 was unexpectedly muted");
        cmd_cb(0xAAu); // Boss
        expect(m.bgm_state() == BgmState::Boss, "audio_bgm: 0xAA did not enter Boss");
        expect(m.last_z80_latch() == 0x00u, "audio_bgm: Boss slot did not mute 0xAA");
        cmd_cb(0xB8u); // Bonus (empty -> stay original)
        expect(m.bgm_state() == BgmState::Bonus, "audio_bgm: 0xB8 did not enter Bonus");
        expect(m.last_z80_latch() == 0xB8u, "audio_bgm: empty Bonus slot unexpectedly muted 0xB8");
        cmd_cb(0xB9u); // Name entry (OtherBgm -> stay original in per-slot mode)
        expect(m.bgm_state() == BgmState::OtherBgm, "audio_bgm: 0xB9 did not enter OtherBgm");
        expect(m.last_z80_latch() == 0xB9u, "audio_bgm: per-slot mode unexpectedly muted 0xB9");

        // Per-slot mode: Bonus only
        acfg.custom_bgm_slots_mask = sh::hw::kBgmSlotBonus;
        m.set_audio_config(acfg);
        cmd_cb(0xB8u);
        expect(m.last_z80_latch() == 0x00u, "audio_bgm: Bonus-only slot did not mute 0xB8");
        cmd_cb(0xADu);
        expect(m.last_z80_latch() == 0xADu, "audio_bgm: Bonus-only slot unexpectedly muted 0xAD");

        cmd_cb(0x00u);
        expect(m.bgm_state() == BgmState::Stopped, "audio_bgm: 0x00 did not stop BGM state");

        // AllBgm fallback: Main slot only mutes Boss, Bonus, and OtherBgm
        acfg.custom_bgm_mode = CustomBgmMode::AllBgm;
        acfg.custom_bgm_slots_mask = sh::hw::kBgmSlotMain;
        m.set_audio_config(acfg);
        cmd_cb(0xAAu);
        expect(m.bgm_state() == BgmState::Boss, "audio_bgm: AllBgm 0xAA state mismatch");
        expect(m.last_z80_latch() == 0x00u, "audio_bgm: AllBgm mode did not mute boss 0xAA");
        cmd_cb(0xB8u);
        expect(m.last_z80_latch() == 0x00u, "audio_bgm: AllBgm mode did not mute bonus 0xB8");
        cmd_cb(0xB9u);
        expect(m.last_z80_latch() == 0x00u, "audio_bgm: AllBgm mode did not mute name entry 0xB9");
        cmd_cb(0xB5u); // Shot SFX
        expect(m.last_z80_latch() == 0xB5u, "audio_bgm: AllBgm mode muted shot SFX 0xB5");

        // Live toggle off -> resumes last BGM command
        acfg.custom_bgm_mode = CustomBgmMode::Off;
        m.set_audio_config(acfg);
        expect(m.last_z80_latch() == 0xB9u, "audio_bgm: disabling custom BGM did not resend last BGM cmd");

        // 3. Verify master=0 produces pure silence & SegaPcm gain scaling
        acfg.master_gain = 0.0f;
        m.set_audio_config(acfg);
        m.step_frame(false);
        bool all_zero = true;
        const int16_t* ab = m.audio_buffer();
        for (size_t i = 0; i < m.audio_frame_count() * 2; ++i) {
            if (ab[i] != 0) { all_zero = false; break; }
        }
        expect(all_zero, "audio_bgm: master_gain=0.0 did not produce pure silence");

        // Direct SegaPcm gain scaling test (deterministic constant ROM)
        std::vector<uint8_t> pcm_rom(256, 0xC0u); // sample = +64
        sh::audio::SegaPcm p1, p2, p0;
        for (auto* p : {&p0, &p1, &p2}) {
            p->set_rom(pcm_rom);
            p->reset();
            p->write(0x42u, 0x40u); // voice 0 lvol
            p->write(0x43u, 0x40u); // voice 0 rvol
            p->write(0x46u, 0x7Fu); // end page far ahead
            p->write(0x47u, 0x10u); // freq
            p->write(0xC4u, 0x00u);
            p->write(0xC5u, 0x00u);
            p->write(0xC6u, 0x00u); // enable voice 0
        }
        int32_t l0 = 0, r0 = 0, l1 = 0, r1 = 0, l2 = 0, r2 = 0;
        p0.mix_sample(l0, r0, 44100u, 0.0f);
        p1.mix_sample(l1, r1, 44100u, 0.5f);
        p2.mix_sample(l2, r2, 44100u, 1.0f);
        expect(l0 == 0 && r0 == 0, "audio_bgm: SegaPcm gain=0.0 was not silent");
        expect(l2 > 0 && r2 > 0, "audio_bgm: SegaPcm gain=1.0 produced zero");
        expect(std::abs(l1 * 2 - l2) <= 2 && std::abs(r1 * 2 - r2) <= 2,
               "audio_bgm: SegaPcm gain=0.5 did not scale linearly");

        // 4. Regression tests: Savestate load must restore BGM state for both legacy & muted saves
        // Case A: Unmuted Stage 1 save after firing shots ($C001 overwritten by SFX), stripped to legacy SHSS v1
        {
            Machine ms;
            ms.set_use_recompiled(
#ifdef SH_HAS_RECOMPILED
                true
#else
                false
#endif
            );
            expect(ms.load_rom(roms), "audio_bgm_ssA: load_rom failed");
            for (int f = 0; f < 340; ++f) {
                ms.input().coin1 = (f >= 120 && f < 132);
                ms.input().start = (f >= 150 && f < 162);
                ms.input().fire = (f >= 260 && ((f & 3) < 2));
                ms.input().stick_x = 0x80;
                ms.input().stick_y = 0x80;
                ms.step_frame(false);
            }
            const auto full_ss = ms.save_state();
            expect(full_ss.size() > 8, "audio_bgm_ssA: save_state too small");
            std::vector<uint8_t> legacy_ss(full_ss.begin(), full_ss.end() - 8);

            sh::hw::AudioMixConfig c_main;
            c_main.custom_bgm_mode = CustomBgmMode::MainTheme;
            c_main.custom_bgm_slots_mask = sh::hw::kBgmSlotMain;
            ms.set_audio_config(c_main);
            ms.reset();
            expect(ms.load_state(legacy_ss), "audio_bgm_ssA: legacy load_state failed");
            expect(ms.bgm_state() == BgmState::MainTheme,
                   "audio_bgm_ssA: legacy unmuted save lost MainTheme after shots");
            expect(ms.last_z80_latch() == 0x00u,
                   "audio_bgm_ssA: legacy load_state did not mute Z80 for Custom BGM");
        }

        // Case B: Save captured while Custom BGM muted Z80 ($C020 == 0), both WITH and WITHOUT BGM1 trailer
        {
            Machine ms;
            ms.set_use_recompiled(
#ifdef SH_HAS_RECOMPILED
                true
#else
                false
#endif
            );
            expect(ms.load_rom(roms), "audio_bgm_ssB: load_rom failed");
            sh::hw::AudioMixConfig c_main;
            c_main.custom_bgm_mode = CustomBgmMode::MainTheme;
            c_main.custom_bgm_slots_mask = sh::hw::kBgmSlotMain;
            ms.set_audio_config(c_main);
            for (int f = 0; f < 340; ++f) {
                ms.input().coin1 = (f >= 120 && f < 132);
                ms.input().start = (f >= 150 && f < 162);
                ms.input().stick_x = 0x80;
                ms.input().stick_y = 0x80;
                ms.step_frame(false);
            }
            const auto muted_ss = ms.save_state();
            std::vector<uint8_t> muted_legacy(muted_ss.begin(), muted_ss.end() - 8);

            ms.reset();
            expect(ms.load_state(muted_ss), "audio_bgm_ssB: full load_state failed");
            expect(ms.bgm_state() == BgmState::MainTheme,
                   "audio_bgm_ssB: BGM1 trailer save did not restore MainTheme");

            ms.reset();
            expect(ms.load_state(muted_legacy), "audio_bgm_ssB: legacy muted load_state failed");
            expect(ms.bgm_state() == BgmState::MainTheme,
                   "audio_bgm_ssB: legacy muted save did not infer MainTheme from in-game flag");

            // Loading a muted save with Custom BGM OFF must re-trigger original arcade BGM
            sh::hw::AudioMixConfig c_off;
            c_off.custom_bgm_mode = CustomBgmMode::Off;
            ms.set_audio_config(c_off);
            ms.reset();
            expect(ms.load_state(muted_ss), "audio_bgm_ssB: load_state with OFF failed");
            expect(Machine::is_main_theme_cmd(ms.last_z80_latch()),
                   "audio_bgm_ssB: loading muted save with Custom BGM OFF did not restart arcade BGM");
        }

        if (g_fail == 0) {
            std::cout << "[PASS] audio_mixer_and_bgm: commands, interception, master mute, PCM gain & savestate BGM exact\n";
        }
    }

    // PC Port Input Math Test (deadzone, expo curve, ADC polarity, Mega-Drive relative integration)
    {
        std::cout << "=== PC Port Input Math Test ===\n";
        expect(sh::pc::apply_deadzone_and_expo(0.05f, 0.10f, 0.25f) == 0.0f, "pc_input: inside deadzone not zero");
        expect(sh::pc::apply_deadzone_and_expo(-0.09f, 0.10f, 0.25f) == 0.0f, "pc_input: neg inside deadzone not zero");
        expect(std::abs(sh::pc::apply_deadzone_and_expo(1.0f, 0.10f, 0.50f) - 1.0f) < 0.001f, "pc_input: full pos not 1.0");
        expect(std::abs(sh::pc::apply_deadzone_and_expo(-1.0f, 0.10f, 0.50f) + 1.0f) < 0.001f, "pc_input: full neg not -1.0");
        const float lin_mid = sh::pc::apply_deadzone_and_expo(0.55f, 0.10f, 0.0f);
        const float exp_mid = sh::pc::apply_deadzone_and_expo(0.55f, 0.10f, 0.60f);
        expect(std::abs(lin_mid - 0.5f) < 0.001f, "pc_input: linear midpoint mismatch");
        expect(exp_mid > 0.0f && exp_mid < lin_mid, "pc_input: expo did not soften midpoint");

        uint8_t ax = 0, ay = 0;
        sh::pc::pilot_to_adc(-1.0f, -1.0f, ax, ay);
        expect(ax == 0xE0u && ay == 0xA0u, "pc_input: top-left ADC polarity mismatch");
        sh::pc::pilot_to_adc(0.0f, 0.0f, ax, ay);
        expect(ax == 0x80u && ay == 0x80u, "pc_input: center ADC polarity mismatch");
        sh::pc::pilot_to_adc(1.0f, 1.0f, ax, ay);
        expect(ax == 0x20u && ay == 0x60u, "pc_input: bottom-right ADC polarity mismatch");

        float px = 0.0f, py = 0.0f;
        sh::pc::step_relative_pilot(px, py, 1.0f, -1.0f, 1.0f, 0.25f);
        expect(px > 0.4f && py < -0.4f, "pc_input: relative move mismatch");
        const float held_x = px, held_y = py;
        sh::pc::step_relative_pilot(px, py, 0.0f, 0.0f, 1.0f, 0.50f);
        expect(px == held_x && py == held_y, "pc_input: relative mode did not hold position on release");
        sh::pc::step_relative_pilot(px, py, 1.0f, -1.0f, 2.0f, 2.0f);
        expect(px == 1.0f && py == -1.0f, "pc_input: relative mode failed to clamp to [-1..1]");

        std::cout << "[PASS] pc_input_math: deadzone, expo, ADC polarity & Mega-Drive relative exact\n";
    }
#endif
    return g_fail;
}
