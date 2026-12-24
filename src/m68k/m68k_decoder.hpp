#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace sh::m68k {

enum class Size : uint8_t {
    None = 0,
    Byte = 1,
    Word = 2,
    Long = 4,
};

enum class EaMode : uint8_t {
    None = 0,
    Dn,       // Data register direct
    An,       // Address register direct
    Ind,      // (An)
    PostInc,  // (An)+
    PreDec,   // -(An)
    Disp,     // (d16, An)
    Index,    // (d8, An, Xn.size)
    AbsW,     // (xxx).W
    AbsL,     // (xxx).L
    PcDisp,   // (d16, PC)
    PcIndex,  // (d8, PC, Xn.size)
    Imm,      // #imm
};

struct Ea {
    EaMode mode = EaMode::None;
    uint8_t reg = 0;         // 0..7
    uint8_t idx_reg = 0;     // 0..7
    bool    idx_is_addr = false;
    bool    idx_long = false;
    int32_t disp = 0;        // signed displacement
    uint32_t imm = 0;        // immediate or absolute address
    uint32_t ext_pc = 0;     // PC address of first extension word (for PC-relative)
};

enum class Opcode : uint16_t {
    ILLEGAL = 0,
    LINE_A,
    LINE_F,
    NOP,
    RESET,
    STOP,
    RTE,
    RTS,
    RTR,
    TRAPV,
    TRAP,
    LINK,
    UNLK,
    MOVE_FROM_SR,
    MOVE_TO_CCR,
    MOVE_TO_SR,
    MOVE_TO_USP,
    MOVE_FROM_USP,
    MOVE,
    MOVEA,
    MOVEQ,
    MOVEM_TO_MEM,
    MOVEM_TO_REG,
    MOVEP,
    LEA,
    PEA,
    SWAP,
    EXT,
    EXG,
    CLR,
    NEG,
    NEGX,
    NOT,
    TST,
    TAS,
    NBCD,
    ADD,
    ADDA,
    ADDI,
    ADDQ,
    ADDX,
    SUB,
    SUBA,
    SUBI,
    SUBQ,
    SUBX,
    CMP,
    CMPA,
    CMPI,
    CMPM,
    MULU,
    MULS,
    DIVU,
    DIVS,
    ABCD,
    SBCD,
    AND,
    ANDI,
    ANDI_CCR,
    ANDI_SR,
    OR,
    ORI,
    ORI_CCR,
    ORI_SR,
    EOR,
    EORI,
    EORI_CCR,
    EORI_SR,
    BTST,
    BCHG,
    BCLR,
    BSET,
    CHK,
    ASL,
    ASR,
    LSL,
    LSR,
    ROL,
    ROR,
    ROXL,
    ROXR,
    SCC,
    DBCC,
    BRA,
    BSR,
    BCC,
    JMP,
    JSR,
};

struct M68kInsn {
    uint32_t pc = 0;
    uint16_t raw = 0;
    uint8_t  length = 2;     // total bytes (2..10)
    Opcode   op = Opcode::ILLEGAL;
    Size     size = Size::None;
    uint8_t  cc = 0;         // condition code for Bcc/Scc/DBcc
    uint8_t  reg = 0;        // primary register / shift count / trap vector
    uint8_t  imm8 = 0;       // quick imm, trap vec, movem dir/etc
    uint16_t mask = 0;       // MOVEM register mask
    uint32_t target = 0;     // direct branch/call/jump target
    bool     has_direct_target = false;
    bool     fallthrough = true;
    bool     is_call = false;
    bool     is_return = false;
    bool     is_indirect = false;
    bool     is_mem_shift = false;
    bool     is_reg_count = false; // shift count in Dn (reg)
    bool     is_reg_op = false;    // ADDX/SUBX/ABCD/SBCD/EXG mode
    Ea       src{};
    Ea       dst{};
};

class M68kDecoder {
public:
    static M68kInsn decode(std::span<const uint8_t> mem, uint32_t pc);
    static M68kInsn decode(class M68kBus& bus, uint32_t pc);
    static std::string format(const M68kInsn& insn);
};

} // namespace sh::m68k
