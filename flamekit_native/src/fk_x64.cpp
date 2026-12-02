// fk_x64.cpp: see fk_x64.hpp. Tables follow the Intel SDM opcode maps for 64-bit mode.
#include "fk_x64.hpp"

#include <array>

namespace fkx64 {
namespace {

// Per-opcode flags.
enum : uint16_t {
    K = 1 << 0,    // known (anything without K is refused)
    M = 1 << 1,    // ModRM follows
    I8 = 1 << 2,   // imm8
    I16 = 1 << 3,  // imm16
    IZ = 1 << 4,   // imm32 (imm16 with a 66 prefix)
    IV = 1 << 5,   // imm32, imm64 with REX.W, imm16 with 66 (mov r, imm: B8-BF)
    R8 = 1 << 6,   // rel8 branch
    R32 = 1 << 7,  // rel32 branch
    MO = 1 << 8,   // moffs: 8 bytes (4 with a 67 prefix) (A0-A3)
    G3 = 1 << 9,   // F6/F7: an immediate only when ModRM.reg is 0 or 1
    END = 1 << 10, // ends the flow (ret, int3, jmp, hlt)
};

using Table = std::array<uint16_t, 256>;

void set(Table& t, int from, int to, uint16_t f) {
    for (int i = from; i <= to; ++i) t[i] = f;
}

Table make_one() {  // the 1-byte map
    Table t{};
    for (int b = 0x00; b <= 0x38; b += 8) {  // ADD OR ADC SBB AND SUB XOR CMP: rm,r / r,rm / al,imm8 / eax,imm32
        set(t, b, b + 3, K | M);
        t[b + 4] = K | I8;
        t[b + 5] = K | IZ;
    }
    set(t, 0x50, 0x5F, K);           // push / pop r
    t[0x63] = K | M;                 // movsxd
    t[0x68] = K | IZ;                // push imm32
    t[0x69] = K | M | IZ;            // imul r, rm, imm32
    t[0x6A] = K | I8;                // push imm8
    t[0x6B] = K | M | I8;            // imul r, rm, imm8
    set(t, 0x70, 0x7F, K | R8);      // jcc rel8
    t[0x80] = K | M | I8;
    t[0x81] = K | M | IZ;
    t[0x83] = K | M | I8;
    set(t, 0x84, 0x8F, K | M);       // test xchg mov lea mov-seg pop-rm
    set(t, 0x90, 0x99, K);           // nop / xchg rax / cbw cwd
    t[0x9C] = K;                     // pushf
    t[0x9D] = K;                     // popf
    set(t, 0xA0, 0xA3, K | MO);      // mov al/eax, moffs
    set(t, 0xA4, 0xA7, K);           // movs / cmps
    t[0xA8] = K | I8;                // test al, imm8
    t[0xA9] = K | IZ;                // test eax, imm32
    set(t, 0xAA, 0xAF, K);           // stos lods scas
    set(t, 0xB0, 0xB7, K | I8);      // mov r8, imm8
    set(t, 0xB8, 0xBF, K | IV);      // mov r, imm
    t[0xC0] = K | M | I8;            // shifts, imm8
    t[0xC1] = K | M | I8;
    t[0xC2] = K | I16 | END;         // ret imm16
    t[0xC3] = K | END;               // ret
    t[0xC6] = K | M | I8;            // mov rm8, imm8
    t[0xC7] = K | M | IZ;            // mov rm, imm32
    t[0xC8] = K | I16 | I8;          // enter
    t[0xC9] = K;                     // leave
    t[0xCC] = K | END;               // int3
    t[0xCD] = K | I8;                // int imm8
    set(t, 0xD0, 0xD3, K | M);       // shifts by 1 / cl
    set(t, 0xD8, 0xDF, K | M);       // x87
    set(t, 0xE0, 0xE3, K | R8);      // loop / jrcxz
    t[0xE8] = K | R32;               // call rel32
    t[0xE9] = K | R32 | END;         // jmp rel32
    t[0xEB] = K | R8 | END;          // jmp rel8
    t[0xF4] = K | END;               // hlt
    t[0xF5] = K;                     // cmc
    t[0xF6] = K | M | G3;            // grp3 rm8
    t[0xF7] = K | M | G3;            // grp3 rm
    set(t, 0xF8, 0xFD, K);           // clc stc cli sti cld std
    t[0xFE] = K | M;                 // inc / dec rm8
    t[0xFF] = K | M;                 // inc dec call jmp push (rm)
    return t;
}

Table make_0f() {  // 0F xx
    Table t{};
    set(t, 0x00, 0x03, K | M);
    t[0x05] = K;                     // syscall
    t[0x0B] = K | END;               // ud2
    t[0x0D] = K | M;                 // prefetch
    set(t, 0x10, 0x17, K | M);       // movups movss movlps ...
    set(t, 0x18, 0x1F, K | M);       // prefetch / nop rm (0F 1F)
    set(t, 0x28, 0x2F, K | M);       // movaps cvt* ucomis comis
    t[0x31] = K;                     // rdtsc
    set(t, 0x40, 0x4F, K | M);       // cmovcc
    set(t, 0x50, 0x6F, K | M);       // sse / mmx
    set(t, 0x70, 0x73, K | M | I8);  // pshuf* / shifts imm8
    set(t, 0x74, 0x76, K | M);
    t[0x77] = K;                     // emms
    set(t, 0x7E, 0x7F, K | M);
    set(t, 0x80, 0x8F, K | R32);     // jcc rel32
    set(t, 0x90, 0x9F, K | M);       // setcc
    t[0xA2] = K;                     // cpuid
    t[0xA3] = K | M;                 // bt
    t[0xA4] = K | M | I8;            // shld imm8
    t[0xA5] = K | M;                 // shld cl
    t[0xAB] = K | M;                 // bts
    t[0xAC] = K | M | I8;            // shrd imm8
    t[0xAD] = K | M;                 // shrd cl
    t[0xAE] = K | M;                 // fences / fxsave ...
    t[0xAF] = K | M;                 // imul r, rm
    set(t, 0xB0, 0xB1, K | M);       // cmpxchg
    t[0xB3] = K | M;                 // btr
    set(t, 0xB6, 0xB7, K | M);       // movzx
    t[0xB8] = K | M;                 // popcnt
    t[0xBA] = K | M | I8;            // bt* imm8
    set(t, 0xBB, 0xBF, K | M);       // btc bsf bsr movsx
    set(t, 0xC0, 0xC1, K | M);       // xadd
    t[0xC2] = K | M | I8;            // cmpps
    t[0xC3] = K | M;                 // movnti
    set(t, 0xC4, 0xC6, K | M | I8);  // pinsrw pextrw shufps
    t[0xC7] = K | M;                 // cmpxchg8b/16b
    set(t, 0xC8, 0xCF, K);           // bswap
    set(t, 0xD0, 0xFF, K | M);       // sse2
    t[0xFF] = 0;                     // ud0: refuse
    return t;
}

const Table kOne = make_one();
const Table kTwo = make_0f();

}  // namespace

bool decode(const uint8_t* p, Insn& out) {
    out = Insn{};
    int i = 0;
    bool p66 = false, p67 = false, rex_w = false;
    // legacy prefixes (at most 4 in a row here)
    for (int n = 0; n < 4; ++n) {
        const uint8_t b = p[i];
        if (b == 0x66) p66 = true;
        else if (b == 0x67) p67 = true;
        else if (b == 0xF0 || b == 0xF2 || b == 0xF3 || b == 0x2E || b == 0x3E || b == 0x26 || b == 0x36 || b == 0x64 || b == 0x65) {
        } else break;
        ++i;
    }
    if ((p[i] & 0xF0) == 0x40) {  // REX
        rex_w = (p[i] & 0x08) != 0;
        ++i;
    }
    uint16_t f = 0;
    uint8_t op = p[i++];
    if (op == 0xC4 || op == 0xC5) {  // VEX (AVX): always in 64-bit mode. C5: 2-byte form (map 0F), C4: 3-byte form.
        uint8_t map = 1;
        if (op == 0xC4) {
            map = p[i] & 0x1F;
            i += 2;
        } else {
            i += 1;
        }
        if (map < 1 || map > 3) return false;
        out.map = map;
        op = p[i++];
        if (map == 1 && op == 0x77) f = K;  // vzeroupper / vzeroall
        else if (map == 3) f = K | M | I8;
        else if (map == 1 && ((op >= 0x70 && op <= 0x73) || op == 0xC2 || (op >= 0xC4 && op <= 0xC6))) f = K | M | I8;
        else f = K | M;
    } else if (op == 0x0F) {
        const uint8_t b = p[i++];
        if (b == 0x38) {  // 0F 38 xx: ModRM, no immediate
            out.map = 2;
            op = p[i++];
            f = K | M;
        } else if (b == 0x3A) {  // 0F 3A xx: ModRM + imm8
            out.map = 3;
            op = p[i++];
            f = K | M | I8;
        } else {
            out.map = 1;
            op = b;
            f = kTwo[op];
        }
    } else {
        f = kOne[op];
    }
    out.opcode = op;
    if (!(f & K)) return false;
    if (f & M) {
        const uint8_t m = p[i++];
        out.modrm = true;
        out.modrm_byte = m;
        const uint8_t mod = m >> 6, rm = m & 7, reg = (m >> 3) & 7;
        if (mod != 3 && rm == 4) {  // SIB
            const uint8_t sib = p[i++];
            if (mod == 0 && (sib & 7) == 5) i += 4;  // no base: disp32
        }
        if (mod == 0 && rm == 5) {  // [rip + disp32]
            out.rip_rel = true;
            out.disp_off = static_cast<uint8_t>(i);
            i += 4;
        } else if (mod == 1) {
            i += 1;
        } else if (mod == 2) {
            i += 4;
        }
        if (f & G3) f |= (reg <= 1) ? (op == 0xF6 ? I8 : IZ) : 0;
        if (out.map == 0 && op == 0xFF && (reg == 4 || reg == 5)) out.ends_flow = true;  // jmp rm / jmp far
    }
    if (f & MO) i += p67 ? 4 : 8;
    if (f & I16) i += 2;
    if (f & I8) i += 1;
    if (f & IZ) i += p66 ? 2 : 4;
    if (f & IV) i += rex_w ? 8 : (p66 ? 2 : 4);
    if (f & R8) {
        out.rel_size = 1;
        out.rel_off = static_cast<uint8_t>(i);
        i += 1;
    }
    if (f & R32) {
        out.rel_size = 4;
        out.rel_off = static_cast<uint8_t>(i);
        i += 4;
    }
    if ((f & R32) && p66) return false;  // a 16-bit branch (66 E8/E9): never in real code, refuse
    if (f & END) out.ends_flow = true;
    if (out.map == 0) {
        out.is_call = op == 0xE8;
        out.is_jmp = op == 0xE9 || op == 0xEB;
        out.is_jcc = (op >= 0x70 && op <= 0x7F) || (op >= 0xE0 && op <= 0xE3);
    } else if (out.map == 1) {
        out.is_jcc = op >= 0x80 && op <= 0x8F;
    }
    if (i > 15) return false;
    out.len = static_cast<uint8_t>(i);
    return true;
}

}  // namespace fkx64
