// core_attrs.cpp (2026-12-02, EMF replacement part 2): FlameKit's own emf.attribute_add, the way the game itself changes
// an attribute, for game build 1313305 where EMF's attribute functions are off. Owner 16:12: "no I want it fixed and
// working like it worked before. no hacks or quick fixes" - so no writes of the numbers as a stand-in: the game's own code.
//
// What was found (2026-12-02 17:40, tools/re, 1313305 server; HANDOFF "PART 2"):
//  - applyHitToEntity (core_hits.cpp) changes health and stamina with the game's attribute add,
//    add(component*, impact::AttributeRegistry*, int delta, u32 attribute id) (server 0x1401939f0, game 0x1403f46b0;
//    the program impact_hit_conclusion's view holds the registry, its third singleton read: the world's singleton
//    "impact::AttributeRegistry").
//  - The component (keen::ecs::Health / Stamina / Mana, 40 bytes) starts with a header the reflection does not list:
//    +0 u32 its attribute set, +4 u16 the offset of its values (8: the reflected dataStorage), +6 flags (bit 0: set
//    up), then dataStorage (int32 values).
//  - add: find(out, id, registry) (server 0x1409a3170: the registry's map at +0x68; out +0 status (0 found), +8 the
//    entry; entry +0xc u16 = the attribute's slot in the values), values[slot] += delta, then the attributes computed
//    from it are computed again (the maximum, ...) as the game's own formulas say.
// FlameKit calls it from the Lua host (core_lua attribute_add), on the world's step thread, with the entity's component
// as EMF's get_component gives it (the same place world:get reads) and the world's registry. SEH: a fault turns it off.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "core_attrs.hpp"
#include "emf/emf.hpp"
#include "fk_sig.hpp"
#include "fk_switch.hpp"
#include "game_types.hpp"
#include "fk_status.hpp"

namespace fkattrs {
namespace {
constexpr const char* kMod = "flamekit core";

struct FindOut {
    uint8_t status;
    uint8_t pad[7];
    const uint8_t* entry;
};
using AddFn = void (*)(void* component, void* registry, int32_t delta, uint32_t key);
using FindFn = FindOut* (*)(FindOut* out, uint32_t key, void* registry);

AddFn g_add = nullptr;
FindFn g_find = nullptr;
bool g_ok = false;
std::atomic<bool> g_faulted{false};
std::atomic<int> g_logged{0};

struct Kind {
    const char* type;
    uint32_t hash = 0;
    uint32_t values = 0, count = 0;  // dataStorage's offset and element count (int32 each)
};
Kind g_kinds[3] = {{"keen::ecs::Health"}, {"keen::ecs::Stamina"}, {"keen::ecs::Mana"}};

int kind_of(uint32_t key) {
    switch (key) {
        case 0x8EB84995u: case 0xDC8358BEu: return 0;  // health, max_health
        case 0x04B6AA8Bu: case 0xF443C410u: return 1;  // stamina, max_stamina
        case 0x6AA2574Eu: case 0x17536777u: return 2;  // mana, max_mana
        default: return -1;
    }
}

// 0 ok, 1 a fault
int call(void* comp, void* reg, uint32_t key, int32_t delta, const Kind& k, int* slot, int32_t* before, int32_t* after) {
    __try {
        FindOut f{};
        g_find(&f, key, reg);
        if (f.status != 0 || !f.entry) { *slot = -1; return 0; }
        uint16_t s;
        std::memcpy(&s, f.entry + 0xc, 2);
        *slot = s;
        if (s >= k.count) return 0;
        auto* v = static_cast<uint8_t*>(comp) + k.values + 4u * s;
        std::memcpy(before, v, 4);
        g_add(comp, reg, delta, key);
        std::memcpy(after, v, 4);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
}
}  // namespace

bool install() {
    static bool tried = false;
    if (tried) return g_ok;
    tried = true;
    if (fksw::off("core.attrs")) {
        fkstat::set("Attributes (health, stamina...)", false, fkstat::kSwitchedOff);
        EMF_LOG(kMod, "attributes: FlameKit's own attribute_add off (\"off core.attrs\")");
        return false;
    }
    const uintptr_t add = sig::addr(sig::kAttrAdd);
    if (!add) {
        fkstat::set("Attributes (health, stamina...)", false, fkstat::kNotFound);
        EMF_LOG(kMod, "attributes: FlameKit's own attribute_add OFF: the game's attribute add was not found");
        return false;
    }
    // its first call is the find (E8 at +0x28; the find starts "mov [rsp+10h], edx / push rbx / sub rsp, 20h")
    const auto* code = reinterpret_cast<const uint8_t*>(add);
    static const uint8_t kFindStart[] = {0x89, 0x54, 0x24, 0x10, 0x53, 0x48, 0x83, 0xEC, 0x20};
    static const uint8_t kAddStart[] = {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18};
    int32_t rel = 0;
    std::memcpy(&rel, code + 0x29, 4);
    const auto* find = code + 0x2d + rel;
    if (std::memcmp(code, kAddStart, sizeof kAddStart) != 0 || code[0x28] != 0xE8 || std::memcmp(find, kFindStart, sizeof kFindStart) != 0) {
        fkstat::set("Attributes (health, stamina...)", false, fkstat::kNotAsExpected);
        EMF_LOG(kMod, "attributes: FlameKit's own attribute_add OFF: the game's attribute add is not as on 1313305");
        return false;
    }
    for (Kind& k : g_kinds) {
        const gt::Type t = gt::find(k.type);
        uint32_t off = 0;
        gt::Type ft = 0;
        if (!t || !gt::member(t, "dataStorage", 11, &off, &ft)) {
            fkstat::set("Attributes (health, stamina...)", false, fkstat::kNotAsExpected);
            EMF_LOG(kMod, "attributes: FlameKit's own attribute_add OFF: %s has no dataStorage in this game's types", k.type);
            return false;
        }
        ft = gt::resolve(ft);
        if (gt::kind(ft) != gt::kStaticArray || gt::size(gt::resolve(gt::inner(ft))) != 4 || off != 8) {
            fkstat::set("Attributes (health, stamina...)", false, fkstat::kNotAsExpected);
            EMF_LOG(kMod, "attributes: FlameKit's own attribute_add OFF: %s's dataStorage is not int32 values at +8", k.type);
            return false;
        }
        k.hash = gt::hash(t);
        k.values = off;
        k.count = gt::elements(ft);
    }
    g_add = reinterpret_cast<AddFn>(add);
    g_find = reinterpret_cast<FindFn>(const_cast<uint8_t*>(find));
    sig::note_used(sig::kAttrAdd, true);
    g_ok = true;
    fkstat::set("Attributes (health, stamina...)", true);
    EMF_LOG(kMod, "attributes: FlameKit's own attribute_add ON (the game's attribute add at +0x%llx, its find at +0x%llx)",
            static_cast<unsigned long long>(add - reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))),
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(find) - reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))));
    return true;
}

bool available() { return g_ok && !g_faulted.load(); }

bool add(void* world, uint32_t entity, uint32_t key, int32_t delta) {
    if (!available() || !world || !entity || !emf::api() || !emf::api()->singleton || !emf::api()->get_component) return false;
    const int ki = kind_of(key);
    if (ki < 0) return false;
    const Kind& k = g_kinds[ki];
    EmfWorld* w = static_cast<EmfWorld*>(world);
    void* reg = emf::api()->singleton(w, "impact::AttributeRegistry");
    uint64_t size = 0;
    void* comp = emf::api()->get_component(w, k.hash, entity, &size);
    if (!reg || !comp) return false;
    // the header: its values at +8 and set up (as the game's add checks)
    uint16_t at = 0;
    std::memcpy(&at, static_cast<uint8_t*>(comp) + 4, 2);
    const uint8_t flags = static_cast<uint8_t*>(comp)[6];
    if (at != k.values || !(flags & 1) || (size && size != gt::size(gt::find(k.type)))) {
        if (g_logged.fetch_add(1) < 6)
            EMF_LOG(kMod, "attributes: %s of entity %u is not as expected (values at +%u, flags %02x, %llu bytes): not changed", k.type, entity, at,
                    flags, static_cast<unsigned long long>(size));
        return false;
    }
    int slot = -1;
    int32_t before = 0, after = 0;
    static std::atomic<int> traced{0};  // (17:50: the server stopped; which call was last) the first 4 calls, BEFORE they run
    if (traced.fetch_add(1) < 4)
        EMF_LOG(kMod, "attributes: calling the game's add: %s of entity %u, attribute %08x %+d (registry %p, component %p, thread %lu)", k.type,
                entity, key, delta, reg, comp, GetCurrentThreadId());
    if (call(comp, reg, key, delta, k, &slot, &before, &after) != 0) {
        g_faulted = true;
        EMF_LOG(kMod, "attributes: the game's attribute add FAULTED (entity %u, attribute %08x): FlameKit's attribute_add is off until the "
                      "game restarts", entity, key);
        return false;
    }
    if (slot < 0 || slot >= static_cast<int>(k.count)) {
        if (g_logged.fetch_add(1) < 6)
            EMF_LOG(kMod, "attributes: attribute %08x is not in the game's attribute registry (slot %d): not changed", key, slot);
        return false;
    }
    if (g_logged.fetch_add(1) < 6)
        EMF_LOG(kMod, "attributes: %s of entity %u, attribute %08x (slot %d) %+d: %d -> %d (the first 6 are logged)", k.type, entity, key, slot,
                delta, before, after);
    return true;
}

namespace {
int find_slot(void* reg, uint32_t key, int* slot) {  // 0 ok, 1 a fault
    __try {
        FindOut f{};
        g_find(&f, key, reg);
        uint16_t s = 0;
        if (f.status == 0 && f.entry) std::memcpy(&s, f.entry + 0xc, 2);
        *slot = f.status == 0 && f.entry ? s : -1;
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
}
}  // namespace

bool get(void* world, uint32_t entity, uint32_t key, int64_t* value) {
    if (!available() || !world || !entity || !emf::api() || !emf::api()->singleton || !emf::api()->get_component) return false;
    const int ki = kind_of(key);
    if (ki < 0) return false;
    const Kind& k = g_kinds[ki];
    EmfWorld* w = static_cast<EmfWorld*>(world);
    void* reg = emf::api()->singleton(w, "impact::AttributeRegistry");
    const auto* comp = static_cast<const uint8_t*>(emf::api()->get_component(w, k.hash, entity, nullptr));
    if (!reg || !comp) return false;
    uint16_t at = 0;
    std::memcpy(&at, comp + 4, 2);
    if (at != k.values || !(comp[6] & 1)) return false;
    int slot = -1;
    if (find_slot(reg, key, &slot) != 0) {
        g_faulted = true;
        EMF_LOG(kMod, "attributes: the game's attribute find FAULTED (attribute %08x): FlameKit's attributes are off until the game restarts", key);
        return false;
    }
    if (slot < 0 || slot >= static_cast<int>(k.count)) return false;
    static std::atomic<int> said{0};
    if (said.fetch_add(1) < 6) EMF_LOG(kMod, "attributes: attribute %08x is slot %d of %s (the game's registry; the first 6 are logged)", key, slot, k.type);
    int32_t v = 0;
    std::memcpy(&v, comp + k.values + 4u * slot, 4);
    *value = v;
    return true;
}

}  // namespace fkattrs
