// fk_x64: FlameKit's own x64 instruction decoder (2026-12-02, phase 1 of replacing EMF: the own hook engine).
//
// It answers only what a hook needs to know about one instruction: how long it is, and whether it points somewhere
// relative to itself (RIP-relative memory, a relative call/jump) so it can be moved. It does NOT need to know what the
// instruction does.
//
// Adding an instruction the decoder does not know yet: find its opcode in the tables in fk_x64.cpp (one table per opcode
// map: 1-byte, 0F, 0F38, 0F3A) and set its flags there. Unknown opcodes make decode() return false, and a hook on such
// code is refused (logged) instead of guessed: that keeps it safe.
#pragma once
#include <cstdint>

namespace fkx64 {

struct Insn {
    uint8_t len = 0;        // total length in bytes
    uint8_t opcode = 0;     // the last opcode byte
    uint8_t map = 0;        // 0: 1-byte map, 1: 0F, 2: 0F38, 3: 0F3A
    bool modrm = false;     // has a ModRM byte
    uint8_t modrm_byte = 0;
    bool rip_rel = false;   // memory operand [rip+disp32]
    uint8_t disp_off = 0;   // where disp32 starts (rip_rel)
    uint8_t rel_size = 0;   // a relative branch target: 1 or 4 bytes (0: none)
    uint8_t rel_off = 0;    // where it starts
    bool is_call = false;   // E8
    bool is_jmp = false;    // E9 / EB (unconditional)
    bool is_jcc = false;    // 70-7F / 0F 80-8F / E0-E3 (conditional)
    bool ends_flow = false; // ret, int3, jmp: the function's code does not simply continue after it
};

// Decodes the instruction at p (at most 15 bytes are read). False: not an instruction this decoder knows.
bool decode(const uint8_t* p, Insn& out);

}  // namespace fkx64
