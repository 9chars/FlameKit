// FlameKit's own reader of the game's reflection data (see game_types.hpp). Descriptor layout (builds 1273043 ..
// 1313305): +0x00 name slice, +0x10 impact name slice, +0x20 qualified name slice, +0x30 Namespace*, +0x38 inner Type*
// (a struct's base), +0x40 u32 size, +0x44 u16 alignment, +0x48 u32 count (a struct's own fields), +0x4C u32 kind (low
// byte; 0x12 struct), +0x50 u32 FNV-1a-32 of the qualified name, +0x58 Field* (0x30 each: +0x00 name slice, +0x10
// Type*, +0x18 u32 offset). A slice is {const char* data; uint64 length}, NUL right after. The master list is the
// longest {Type** data; uint64 count} in .rdata/.data whose entries are all descriptors, none twice.
#include "game_types.hpp"

#ifdef GT_TEST
#include "gt_test_win.h"  // (tools/gamedata/gt_test: the exe mapped at its own base, on Linux)
#else
#include <windows.h>
#endif

#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace gt {
namespace {
struct Section {
    uintptr_t lo, hi;
    bool scan;  // .rdata / .data
};
uintptr_t g_base = 0, g_end = 0;
Section g_secs[32];
int g_nsec = 0;
const uint64_t* g_list = nullptr;
uint64_t g_count = 0;
std::unordered_map<uint32_t, uintptr_t> g_by_hash;
std::once_flag g_once;
bool g_ok = false;

bool readable(uintptr_t p, size_t n) {
    for (int i = 0; i < g_nsec; ++i)
        if (p >= g_secs[i].lo && p + n <= g_secs[i].hi && p + n >= p) return true;
    return false;
}
uint64_t q(uintptr_t p) { return *reinterpret_cast<const uint64_t*>(p); }
uint32_t u32(uintptr_t p) { return *reinterpret_cast<const uint32_t*>(p); }
uint16_t u16(uintptr_t p) { return *reinterpret_cast<const uint16_t*>(p); }
// a slice {data, length}: its text, or nullptr (len gets the length)
const char* text(uintptr_t p, uint64_t* len) {
    if (!readable(p, 16)) return nullptr;
    const uint64_t d = q(p), n = q(p + 8);
    if (n > 4096 || !readable(d, n + 1) || reinterpret_cast<const char*>(d)[n] != 0) return nullptr;
    *len = n;
    return reinterpret_cast<const char*>(d);
}
bool looks_like_type(uintptr_t t) {
    if (!t || (t & 7) || !readable(t, 0x98)) return false;
    uint64_t a = 0, b = 0;
    if (!text(t, &a) || !a || !text(t + 0x20, &b) || !b) return false;
    const uint16_t al = u16(t + 0x44);
    return (u32(t + 0x4c) & 0xff) != 0 && al && (al & (al - 1)) == 0;
}
uint32_t fnv1a(const char* s) {
    uint32_t h = 0x811c9dc5u;
    for (; *s; ++s) h = (h ^ static_cast<uint8_t>(*s)) * 0x01000193u;
    return h;
}
void find_table() {
    const auto* base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
    if (!base) return;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    g_base = reinterpret_cast<uintptr_t>(base);
    g_end = g_base + nt->OptionalHeader.SizeOfImage;
    const IMAGE_SECTION_HEADER* sh = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections && g_nsec < 32; ++i) {
        char name[9] = {};
        std::memcpy(name, sh[i].Name, 8);
        if (!(sh[i].Characteristics & IMAGE_SCN_MEM_READ) || sh[i].Misc.VirtualSize == 0) continue;
        g_secs[g_nsec++] = {g_base + sh[i].VirtualAddress, g_base + sh[i].VirtualAddress + sh[i].Misc.VirtualSize,
                            std::strcmp(name, ".rdata") == 0 || std::strcmp(name, ".data") == 0};
    }
    uintptr_t best = 0;
    uint64_t best_n = 0;
    for (int s = 0; s < g_nsec; ++s) {
        if (!g_secs[s].scan) continue;
        const uint64_t* w = reinterpret_cast<const uint64_t*>(g_secs[s].lo);
        const size_t n = (g_secs[s].hi - g_secs[s].lo) / 8;
        for (size_t i = 0; i + 1 < n; ++i) {
            const uint64_t p = w[i], c = w[i + 1];
            if (p < g_base || p >= g_end || (p & 7) || c < 1000 || c > 200000 || c <= best_n) continue;
            if (!readable(p, c * 8)) continue;
            const uint64_t* e = reinterpret_cast<const uint64_t*>(p);
            if (!looks_like_type(e[0]) || !looks_like_type(e[c - 1])) continue;
            std::unordered_set<uint64_t> seen;
            seen.reserve(c * 2);
            bool all = true;
            for (uint64_t k = 0; k < c && all; ++k) all = looks_like_type(e[k]) && seen.insert(e[k]).second;
            if (!all) continue;
            best = p;
            best_n = c;
        }
    }
    if (!best) return;
    g_list = reinterpret_cast<const uint64_t*>(best);
    g_count = best_n;
    g_by_hash.reserve(best_n * 2);
    for (uint64_t k = 0; k < best_n; ++k) g_by_hash.emplace(u32(g_list[k] + 0x50), g_list[k]);
    g_ok = true;
}
uintptr_t type_of(const char* qualified) {
    if (!g_ok) return 0;
    const auto it = g_by_hash.find(fnv1a(qualified));
    if (it == g_by_hash.end()) return 0;
    uint64_t n = 0;
    const char* qn = text(it->second + 0x20, &n);
    return qn && std::strlen(qualified) == n && std::memcmp(qn, qualified, n) == 0 ? it->second : 0;
}
// a field of struct t (its bases included) by name: its offset and type, false if none
uintptr_t untypedef(uintptr_t t) {  // a typedef (kind 0x11) to what it names
    for (int k = 0; k < 8 && t && looks_like_type(t) && (u32(t + 0x4c) & 0xff) == 0x11; ++k) t = q(t + 0x38);
    return t;
}
bool field_in(uintptr_t t, const char* name, size_t name_len, uint32_t* off, uintptr_t* ft) {
    t = untypedef(t);
    for (int depth = 0; t && depth < 16; ++depth) {
        if ((u32(t + 0x4c) & 0xff) != 0x12) return false;
        const uint32_t n = u32(t + 0x48);
        const uintptr_t f = q(t + 0x58);
        if (n && f && readable(f, size_t(n) * 0x30))
            for (uint32_t i = 0; i < n; ++i) {
                uint64_t len = 0;
                const char* fn = text(f + 0x30 * i, &len);
                if (fn && len == name_len && std::memcmp(fn, name, len) == 0) {
                    *off = u32(f + 0x30 * i + 0x18);
                    *ft = q(f + 0x30 * i + 0x10);
                    return looks_like_type(*ft);
                }
            }
        t = q(t + 0x38);  // the base (a base's fields are at their own offsets in the derived struct)
        if (t && !looks_like_type(t)) return false;
    }
    return false;
}
std::once_flag g_short_once;
std::unordered_map<std::string, uintptr_t> g_by_short;  // short name -> the one type with it (0: more than one)
void index_short() {
    if (!g_ok) return;
    for (uint64_t k = 0; k < g_count; ++k) {
        uint64_t n = 0;
        const char* nm = text(g_list[k], &n);
        if (!nm) continue;
        auto r = g_by_short.emplace(std::string(nm, n), g_list[k]);
        if (!r.second) r.first->second = 0;
    }
}
bool derives_from(uintptr_t t, const char* const* bases, int nb) {
    for (int depth = 0; t && depth < 24 && looks_like_type(t); ++depth) {
        uint64_t n = 0;
        const char* qn = text(t + 0x20, &n);
        for (int b = 0; qn && b < nb; ++b)
            if (std::strlen(bases[b]) == n && std::memcmp(qn, bases[b], n) == 0) return true;
        if ((u32(t + 0x4c) & 0xff) != 0x12) return false;
        t = q(t + 0x38);
    }
    return false;
}
}  // namespace

Type find(const char* name) {
    if (!init() || !name || !*name) return 0;
    if (std::strstr(name, "::")) return type_of(name);
    for (const char* ns : {"keen::ecs::", "keen::"}) {
        const std::string full = std::string(ns) + name;
        if (const uintptr_t t = type_of(full.c_str())) return t;
    }
    std::call_once(g_short_once, index_short);
    const auto it = g_by_short.find(name);
    return it == g_by_short.end() ? 0 : it->second;
}
Type by_hash(uint32_t h) {
    if (!init()) return 0;
    const auto it = g_by_hash.find(h);
    return it == g_by_hash.end() ? 0 : it->second;
}
uint8_t kind(Type t) { return looks_like_type(t) ? static_cast<uint8_t>(u32(t + 0x4c) & 0xff) : 0; }
uint32_t size(Type t) { return looks_like_type(t) ? u32(t + 0x40) : 0; }
uint32_t elements(Type t) { return looks_like_type(t) ? u32(t + 0x48) : 0; }
Type inner(Type t) {
    if (!looks_like_type(t)) return 0;
    const uintptr_t i = q(t + 0x38);
    return looks_like_type(i) ? i : 0;
}
uint32_t hash(Type t) { return looks_like_type(t) ? u32(t + 0x50) : 0; }
const char* name(Type t, size_t* len) {
    uint64_t n = 0;
    const char* s = looks_like_type(t) ? text(t, &n) : nullptr;
    if (len) *len = s ? static_cast<size_t>(n) : 0;
    return s;
}
const char* qname(Type t, size_t* len) {
    uint64_t n = 0;
    const char* s = looks_like_type(t) ? text(t + 0x20, &n) : nullptr;
    if (len) *len = s ? static_cast<size_t>(n) : 0;
    return s;
}
Type resolve(Type t) { return untypedef(t); }
bool member(Type t, const char* nm, size_t len, uint32_t* offset, Type* field_type) {
    if (!looks_like_type(t)) return false;
    return field_in(t, nm, len, offset, field_type);
}
uint32_t count_fields(Type t) {
    uint32_t n = 0;
    t = untypedef(t);
    for (int depth = 0; t && depth < 16 && looks_like_type(t) && (u32(t + 0x4c) & 0xff) == 0x12; ++depth) {
        n += u32(t + 0x48);
        t = q(t + 0x38);
    }
    return n;
}
bool field_at(Type t, uint32_t i, const char** nm, size_t* len, uint32_t* offset, Type* field_type) {
    t = untypedef(t);
    uintptr_t chain[16];  // the struct and its bases, the base first
    int depth = 0;
    for (; t && depth < 16 && looks_like_type(t) && (u32(t + 0x4c) & 0xff) == 0x12; ++depth) {
        chain[depth] = t;
        t = q(t + 0x38);
    }
    for (int d = depth - 1; d >= 0; --d) {
        const uint32_t n = u32(chain[d] + 0x48);
        if (i < n) {
            const uintptr_t f = q(chain[d] + 0x58) + 0x30 * uint64_t(i);
            if (!readable(f, 0x30)) return false;
            uint64_t l = 0;
            *nm = text(f, &l);
            *len = static_cast<size_t>(l);
            *offset = u32(f + 0x18);
            *field_type = q(f + 0x10);
            return *nm && looks_like_type(*field_type);
        }
        i -= n;
    }
    return false;
}
// The registry's groups (re_reflection.md): the root that holds the master list {Type** data; count} at +0x00 has its
// groups at +0x30 ({Group* data; count}; a group is 0x20 bytes: name slice, {Type** data; count}). "ecs.component" is
// every component the game knows and "ecs.event" every event, as EMF reads them. Inheritance is NOT enough: many
// components have no base type in the reflection (DynamicLocomotion, DynamicFallDamage on 1313305).
namespace {
std::once_flag g_groups_once;
std::unordered_set<uintptr_t> g_components, g_events;
bool g_groups = false;
void read_list(uintptr_t list, uint64_t n, std::unordered_set<uintptr_t>* out) {
    if (!list || n == 0 || n > 200000 || !readable(list, n * 8)) return;
    for (uint64_t k = 0; k < n; ++k)
        if (looks_like_type(q(list + 8 * k))) out->insert(q(list + 8 * k));
}
void read_groups() {
    if (!g_ok) return;
    for (int s = 0; s < g_nsec && !g_groups; ++s) {
        if (!g_secs[s].scan) continue;
        const uint64_t* w = reinterpret_cast<const uint64_t*>(g_secs[s].lo);
        const size_t n = (g_secs[s].hi - g_secs[s].lo) / 8;
        for (size_t i = 0; i + 8 < n && !g_groups; ++i) {
            if (w[i] != reinterpret_cast<uint64_t>(g_list) || w[i + 1] != g_count) continue;
            const uintptr_t root = reinterpret_cast<uintptr_t>(&w[i]);
            const uint64_t gp = q(root + 0x30), gn = q(root + 0x38);
            if (!gn || gn > 64 || !readable(gp, gn * 0x20)) continue;
            for (uint64_t k = 0; k < gn; ++k) {
                uint64_t len = 0;
                const char* nm = text(gp + 0x20 * k, &len);
                if (!nm) continue;
                const std::string name(nm, len);
                if (name == "ecs.component") read_list(q(gp + 0x20 * k + 0x10), q(gp + 0x20 * k + 0x18), &g_components);
                else if (name == "ecs.event") read_list(q(gp + 0x20 * k + 0x10), q(gp + 0x20 * k + 0x18), &g_events);
            }
            g_groups = !g_components.empty() && !g_events.empty();
            if (!g_groups) {
                g_components.clear();
                g_events.clear();
            }
        }
    }
}
}  // namespace
bool groups() {
    if (!init()) return false;
    std::call_once(g_groups_once, read_groups);
    return g_groups;
}
bool is_component(Type t) {
    t = untypedef(t);
    if (groups()) {
        if (g_components.count(t)) return true;
        // the per-entity half of a split component (DynamicX for component X; EMF's kDynamicComponents): not in the
        // group, no base type, but the ECS stores it under its own hash
        uint64_t n = 0;
        const char* qn = looks_like_type(t) ? text(t + 0x20, &n) : nullptr;
        static const char kPre[] = "keen::ecs::Dynamic";
        const size_t pre = sizeof kPre - 1;
        if (!qn || n <= pre || std::memcmp(qn, kPre, pre) != 0 || (u32(t + 0x4c) & 0xff) != 0x12) return false;
        const std::string whole = "keen::ecs::" + std::string(qn + pre, n - pre);
        const uintptr_t x = type_of(whole.c_str());
        return x && g_components.count(x) != 0;
    }
    static const char* const b[] = {"keen::ecs::Component"};
    return derives_from(t, b, 1);
}
bool is_event(Type t) {
    t = untypedef(t);
    if (groups()) return g_events.count(t) != 0;
    static const char* const b[] = {"keen::ecs::Event", "keen::ecs::GameEvent"};
    return derives_from(t, b, 2);
}

bool init() {
    std::call_once(g_once, find_table);
    return g_ok;
}
bool ok() { return g_ok; }
uint32_t count() { return static_cast<uint32_t>(g_count); }

uint32_t size_of(const char* type) {
    init();
    const uintptr_t t = type_of(type);
    return t ? u32(t + 0x40) : 0;
}

int field(const char* type, const char* path) {
    init();
    uintptr_t t = type_of(type);
    if (!t || !path) return -1;
    uint32_t total = 0;
    const char* p = path;
    while (*p) {
        const char* dot = std::strchr(p, '.');
        const size_t len = dot ? static_cast<size_t>(dot - p) : std::strlen(p);
        uint32_t off = 0;
        uintptr_t ft = 0;
        if (!field_in(t, p, len, &off, &ft)) return -1;
        total += off;
        t = ft;
        if (!dot) break;
        p = dot + 1;
    }
    return static_cast<int>(total);
}
}  // namespace gt
