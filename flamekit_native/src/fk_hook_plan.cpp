// fk_hook_plan.cpp: fkhook::plan() (see fk_hook.hpp). Kept apart from the Windows parts so it can be tested offline
// against the game exes (tools/gamedata: every hooked function of game_sigs.inc).
#include <cstdio>

#include "fk_hook.hpp"
#include "fk_x64.hpp"

namespace fkhook {

bool plan(const void* target, Plan& out) {
    out = Plan{};
    const uint8_t* p = static_cast<const uint8_t*>(target);
    if (!p) {
        std::snprintf(out.why, sizeof out.why, "no address");
        return false;
    }
    int off = 0;
    while (off < kPatchLen) {
        fkx64::Insn in;
        if (!fkx64::decode(p + off, in)) {
            std::snprintf(out.why, sizeof out.why, "unknown instruction at +%d (%02x %02x %02x)", off, p[off], p[off + 1], p[off + 2]);
            return false;
        }
        if (in.rel_size == 1) {
            std::snprintf(out.why, sizeof out.why, "short branch at +%d", off);
            return false;
        }
        if (off == 0 && ((in.map == 0 && in.opcode == 0xE9) || (in.map == 0 && in.opcode == 0xFF && in.rip_rel && in.ends_flow)))
            out.chained = true;
        if (in.rip_rel || in.rel_size) out.relocates = true;
        off += in.len;
        ++out.count;
        if (in.ends_flow) {
            if (off < kPatchLen) {
                std::snprintf(out.why, sizeof out.why, "function ends at +%d, shorter than the %d-byte jump", off, kPatchLen);
                return false;
            }
            out.ends = true;
        }
    }
    out.steal = static_cast<uint8_t>(off);
    out.ok = true;
    return true;
}

}  // namespace fkhook
