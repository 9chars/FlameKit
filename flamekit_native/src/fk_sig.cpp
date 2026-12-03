// FlameKit's own code signatures (see fk_sig.hpp).
#include "fk_sig.hpp"

#ifdef GT_TEST
#include "gt_test_win.h"  // (tools/gamedata/gt_test: the exe mapped at its own base, on Linux)
namespace emf { inline bool hook_address(const char*, void*, void*, void**) { return false; } }
#else
#include <windows.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#ifndef GT_TEST
#include "emf/emf.hpp"
#endif

namespace sig {
namespace {

struct Def {
    const char* name;
    int scope;
    const char* what;
    const char* pattern;
    int offset;
    bool rel;
};
const Def kDefs[kCount] = {
#define FK_SIG(id, scope, what, pattern, offset, rel) {#id, scope, what, pattern, offset, rel},
#include "game_sigs.inc"
#undef FK_SIG
};

struct Capture {
    int at, size;
    int64_t was;
};
struct Compiled {
    std::vector<uint8_t> bytes, mask;  // mask 1: must match
    std::vector<Capture> caps;
    int anchor = -1;                   // the first run of 4 fixed bytes, else the longest (2 or 3): the one-pass scan looks for it
    uint32_t anchor_value = 0, anchor_mask = 0;
};
struct State {
    Compiled c;
    int matches = 0;
    uintptr_t at = 0, result = 0;
    int64_t values[8] = {};
    int hooked = -1, used = -1;  // -1 not tried
    uintptr_t elsewhere = 0;     // (2026-12-03) its pattern did not match, but FlameKit found the place another way
    std::string how;
};
State g_state[kCount];
std::once_flag g_once;
uintptr_t g_base = 0;
bool g_server = false;

int hexval(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}
bool compile(const char* p, Compiled& c) {
    int cap_start = -1;
    for (const char* s = p; *s;) {
        if (*s == ' ') { ++s; continue; }
        if (*s == '[') { cap_start = static_cast<int>(c.bytes.size()); ++s; continue; }
        if (*s == ']') {
            if (cap_start < 0) return false;
            Capture k{cap_start, static_cast<int>(c.bytes.size()) - cap_start, 0};
            uint64_t v = 0;
            for (int i = 0; i < k.size; ++i) v |= uint64_t(c.bytes[k.at + i]) << (8 * i);
            k.was = k.size == 1 ? int64_t(int8_t(v)) : k.size == 2 ? int64_t(uint16_t(v)) : int64_t(int32_t(v));
            if (k.size != 1 && k.size != 2 && k.size != 4) return false;
            for (int i = 0; i < k.size; ++i) c.mask[k.at + i] = 0;
            c.caps.push_back(k);
            cap_start = -1;
            ++s;
            continue;
        }
        if (s[0] == '?' && s[1] == '?') {
            c.bytes.push_back(0);
            c.mask.push_back(0);
            s += 2;
            continue;
        }
        const int hi = hexval(s[0]), lo = s[1] ? hexval(s[1]) : -1;
        if (hi < 0 || lo < 0) return false;
        c.bytes.push_back(static_cast<uint8_t>(hi * 16 + lo));
        c.mask.push_back(1);
        s += 2;
    }
    if (cap_start >= 0) return false;
    int best = 0;
    for (size_t i = 0; i < c.bytes.size() && best < 4; ++i) {
        int run = 0;
        while (run < 4 && i + run < c.bytes.size() && c.mask[i + run]) ++run;
        if (run > best && i + 4 <= c.bytes.size() + (4 - run)) {
            best = run;
            c.anchor = static_cast<int>(i);
        }
    }
    if (best < 2) return false;
    for (int k = 0; k < best; ++k) {
        c.anchor_value |= uint32_t(c.bytes[c.anchor + k]) << (8 * k);
        c.anchor_mask |= 0xffu << (8 * k);
    }
    return c.caps.size() <= 8;
}

void scan() {
    const auto* base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
    g_base = reinterpret_cast<uintptr_t>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_SECTION_HEADER* sh = IMAGE_FIRST_SECTION(nt);
    const uint8_t* text = nullptr;
    size_t size = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        if (std::memcmp(sh[i].Name, ".text", 6) == 0) {
            text = base + sh[i].VirtualAddress;
            size = sh[i].Misc.VirtualSize;
        }
    bool good[kCount] = {};
    // the anchors: a 64 K filter on their low 16 bits, then the list of signatures with that anchor
    static uint8_t filter[65536 / 8];
    std::memset(filter, 0, sizeof filter);
    for (int i = 0; i < kCount; ++i) {
        good[i] = compile(kDefs[i].pattern, g_state[i].c);
        if (good[i]) {
            const uint16_t lo = static_cast<uint16_t>(g_state[i].c.anchor_value);
            filter[lo >> 3] |= static_cast<uint8_t>(1 << (lo & 7));
        }
    }
    if (!text) return;
    for (size_t o = 0; o + 4 <= size; ++o) {
        uint32_t w;
        std::memcpy(&w, text + o, 4);
        const uint16_t lo = static_cast<uint16_t>(w);
        if (!(filter[lo >> 3] & (1 << (lo & 7)))) continue;
        for (int i = 0; i < kCount; ++i) {
            if (!good[i]) continue;
            State& s = g_state[i];
            if (s.c.anchor_value != (w & s.c.anchor_mask) || s.matches > 1) continue;
            if (o < static_cast<size_t>(s.c.anchor)) continue;
            const size_t start = o - s.c.anchor;
            if (start + s.c.bytes.size() > size) continue;
            const uint8_t* m = text + start;
            bool eq = true;
            for (size_t k = 0; k < s.c.bytes.size() && eq; ++k) eq = !s.c.mask[k] || m[k] == s.c.bytes[k];
            if (!eq) continue;
            if (++s.matches == 1) s.at = reinterpret_cast<uintptr_t>(m);
        }
    }
    for (int i = 0; i < kCount; ++i) {
        State& s = g_state[i];
        if (s.matches != 1) continue;
        const auto* m = reinterpret_cast<const uint8_t*>(s.at);
        for (size_t k = 0; k < s.c.caps.size(); ++k) {
            const Capture& c = s.c.caps[k];
            uint64_t v = 0;
            std::memcpy(&v, m + c.at, c.size);
            s.values[k] = c.size == 1 ? int64_t(int8_t(v)) : c.size == 2 ? int64_t(uint16_t(v)) : int64_t(int32_t(v));
        }
        s.result = s.at + kDefs[i].offset;
        if (kDefs[i].rel) {
            int32_t r;
            std::memcpy(&r, reinterpret_cast<const void*>(s.result), 4);
            s.result = s.result + 4 + r;
        }
    }
}
const State& st(Id id) {
    std::call_once(g_once, scan);
    return g_state[id];
}
}  // namespace

bool ok(Id id) { return id >= 0 && id < kCount && st(id).matches == 1; }
uintptr_t addr(Id id) { return ok(id) ? st(id).result : 0; }
int64_t cap(Id id, int i) { return ok(id) && i >= 0 && i < static_cast<int>(st(id).c.caps.size()) ? st(id).values[i] : 0; }
const char* what(Id id) { return id >= 0 && id < kCount ? kDefs[id].what : "?"; }

bool hook(Id id, void* detour, void** original) {
    const uintptr_t a = addr(id);
    char name[160];
    snprintf(name, sizeof name, "flamekit: %s", what(id));
    const bool r = a && emf::hook_address(name, reinterpret_cast<void*>(a), detour, original);
    g_state[id].hooked = r ? 1 : 0;
    return r;
}
void note_used(Id id, bool used) {
    if (id >= 0 && id < kCount) g_state[id].used = used ? 1 : 0;
}

void set_server(bool server) { g_server = server; }

void found_elsewhere(Id id, uintptr_t address, const char* how) {
    if (id < 0 || id >= kCount || !address) return;
    std::call_once(g_once, scan);
    g_state[id].elsewhere = address;
    g_state[id].how = how ? how : "";
}

void counts(int* found, int* here) {
    std::call_once(g_once, scan);
    int f = 0, h = 0;
    for (int i = 0; i < kCount; ++i) {
        if (!(kDefs[i].scope & (g_server ? kServer : kClient))) continue;
        ++h;
        if (g_state[i].matches == 1 || g_state[i].elsewhere) ++f;
    }
    if (found) *found = f;
    if (here) *here = h;
}

std::string report() {
    std::call_once(g_once, scan);
    std::string out;
    char line[512];
    for (int i = 0; i < kCount; ++i) {
        const State& s = g_state[i];
        const bool here = (kDefs[i].scope & (g_server ? kServer : kClient)) != 0;
        const char* status = s.matches == 1 ? "found" : !here ? "(not used here)" : s.elsewhere ? "found another way"
                             : s.matches == 0 ? "NOT FOUND" : "AMBIGUOUS (more than one match)";
        snprintf(line, sizeof line, "%-24s %-30s rva 0x%08llx%s%s  %s\n", kDefs[i].name, status,
                 s.matches == 1 ? static_cast<unsigned long long>(s.at - g_base) : 0ull,
                 s.hooked < 0 ? "" : s.hooked ? "  hooked" : "  HOOK FAILED", s.used < 0 ? "" : s.used ? "  in use" : "  NOT in use",
                 kDefs[i].what);
        out += line;
        if (s.elsewhere && s.matches != 1) {
            snprintf(line, sizeof line, "    found another way: rva 0x%08llx, %s\n", static_cast<unsigned long long>(s.elsewhere - g_base), s.how.c_str());
            out += line;
        }
        for (size_t k = 0; k < s.c.caps.size(); ++k) {
            const int64_t v = s.matches == 1 ? s.values[k] : 0;
            snprintf(line, sizeof line, "    capture %zu: %s0x%llx (1287369: 0x%llx)%s\n", k, s.matches == 1 ? "" : "(none) ",
                     static_cast<unsigned long long>(v), static_cast<unsigned long long>(s.c.caps[k].was),
                     s.matches == 1 && v != s.c.caps[k].was ? "  CHANGED" : "");
            out += line;
        }
    }
    return out;
}

}  // namespace sig
