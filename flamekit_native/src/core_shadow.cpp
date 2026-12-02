// (2026-12-02, owner "replace ALL of EMF", 09:05 "follow what you think is the best design ... stable and without
// complexity") PHASE 1 OF REPLACING EMF: FlameKit's own game access, behind the same names.
//
// How: every EMF function FlameKit calls goes through ONE table (emf::api(), EMF's EmfApi). FlameKit now gives emf::init
// its OWN copy of that table (fk_core_own_api); its entries are replaced by FlameKit's own functions one at a time, each
// first in SHADOW MODE: FlameKit computes the answer itself next to EMF's, logs the differences, and only takes over when
// they agree. What is not replaced yet still goes to EMF, so nothing breaks in between. Switches (fk_switches.txt):
// core.api (the own table), core.shadow (the comparisons), core.shadow.singleton / .component / .entities / .local_player, core.worlds (own world update hook).
//
// This file, step 1: the game's WORLDS. FlameKit hooks the game's ECS sim step (signature kSimStep: one call per world
// and tick, (storage, ticked); EMF's ENGINE_MAP 1.1, MIT) and reads the world from it: world = storage - the storage
// offset (captured from getComponent's "lea rdi,[rdx+...]", 0xE195C0 on game build 1313305, 0xE179C0 on 1287369), the
// kind byte at storage+8 (0 server, 1 prediction, 2 client), the tick (u32 at world + the offset WorldUpdate reads,
// 0xE19A9C on 1313305). On EMF's tick the shadow compares EMF's world handle, kind and tick with FlameKit's.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "emf/emf.hpp"
#include "fk_sig.hpp"
#include "fk_switch.hpp"

namespace {
constexpr const char* kMod = "flamekit core";

EmfApi g_own_api{};

struct WorldSeen {
    std::atomic<uintptr_t> world{0};
    std::atomic<uint32_t> steps{0};
};
WorldSeen g_seen[3];  // by kind
uintptr_t g_storage_off = 0, g_tick_off = 0;

using SimStepFn = uint64_t (*)(void* storage, uint64_t ticked);
SimStepFn g_simstep = nullptr;
uint64_t simstep_detour(void* storage, uint64_t ticked) {
    if (storage && g_storage_off) {
        const uint8_t kind = *(static_cast<const uint8_t*>(storage) + 8);
        if (kind < 3) {
            g_seen[kind].world = reinterpret_cast<uintptr_t>(storage) - g_storage_off;
            g_seen[kind].steps.fetch_add(1);
        }
    }
    return g_simstep(storage, ticked);
}

// (10:05) step 4: FlameKit finds the worlds ITSELF. The game's world update (kWorldUpdate, "(world)": reads the tick,
// runs the sim step, logs "[ecs%c] Stats"; called indirectly, once per world and frame on the world's own thread; 1313305
// server 0x1406c0400, calls the sim step 0x1406cca30) is not hooked by EMF, so FlameKit hooks it: rcx = the world, kind
// at world + storage + 8. Before the original runs, no jobs of that world run. The time of the last update says whether
// the world is still alive (a world gone to the main menu stops updating).
struct WorldTime {
    std::atomic<uint64_t> ms{0};
};
WorldTime g_seen_ms[3];
using WorldUpdateFn = void (*)(void* world, void* a2, void* a3, void* a4);
WorldUpdateFn g_world_update = nullptr;
void world_update_detour(void* world, void* a2, void* a3, void* a4) {
    if (world && g_storage_off) {
        const uint8_t kind = *(static_cast<const uint8_t*>(world) + g_storage_off + 8);
        if (kind < 3) {
            g_seen[kind].world = reinterpret_cast<uintptr_t>(world);
            g_seen[kind].steps.fetch_add(1);
            g_seen_ms[kind].ms = GetTickCount64();
        }
    }
    g_world_update(world, a2, a3, a4);
}
// (10:10) the dedicated server ticks its world through the game's "world step" (kWorldStep, "(world)"), not the world
// update: both are hooked, both note the world the same way.
WorldUpdateFn g_world_step = nullptr;
void world_step_detour(void* world, void* a2, void* a3, void* a4) {
    if (world && g_storage_off) {
        const uint8_t kind = *(static_cast<const uint8_t*>(world) + g_storage_off + 8);
        if (kind < 3) {
            g_seen[kind].world = reinterpret_cast<uintptr_t>(world);
            g_seen[kind].steps.fetch_add(1);
            g_seen_ms[kind].ms = GetTickCount64();
        }
    }
    g_world_step(world, a2, a3, a4);
}
bool g_own_worlds = false;  // true when the world update and world step hooks are in
// The world of a kind if it updated in the last 2 s, else 0.
uintptr_t live_world(uint8_t kind) {
    if (kind >= 3) return 0;
    if (g_own_worlds && GetTickCount64() - g_seen_ms[kind].ms.load() > 2000) return 0;
    return g_seen[kind].world.load();
}

uint32_t our_tick(uintptr_t world) { return (world && g_tick_off) ? *reinterpret_cast<const uint32_t*>(world + g_tick_off) : 0; }

// (09:14) While EMF runs, EMF's own hook sits on the sim step ("sim step hooked" in its log), so kSimStep is neither
// found nor hookable. The shadow then checks EMF's world handle against FlameKit's offsets: if the handle is the game's
// world, the kind byte at handle + storage + 8 and the tick at handle + tick offset are EMF's kind and tick.
static bool read_world(uintptr_t world, uint8_t& kind, uint32_t& tick) {
    __try {
        kind = *reinterpret_cast<const uint8_t*>(world + g_storage_off + 8);
        tick = *reinterpret_cast<const uint32_t*>(world + g_tick_off);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void shadow_tick(emf::World w) {
    static std::atomic<uint64_t> calls{0}, same{0}, differ{0};
    const uint64_t n = calls.fetch_add(1) + 1;
    const uint8_t kind = w.kind();
    const uintptr_t emf_handle = reinterpret_cast<uintptr_t>(w.raw());
    uintptr_t ours = live_world(kind);
    const uint32_t emf_tick = w.tick();
    uint32_t mine = our_tick(ours);
    bool ok = ours != 0 && ours == emf_handle && emf_tick == mine;
    if (!g_own_worlds && !ours && emf_handle) {  // no sim step hook (EMF holds it): the handle read with FlameKit's offsets
        uint8_t k = 0xff;
        uint32_t t = 0;
        ok = read_world(emf_handle, k, t) && k == kind && t == emf_tick;
        if (ok && kind < 3) g_seen[kind].world = emf_handle;  // (09:40) for local_player's shadow until FlameKit finds worlds itself
        ours = emf_handle;
        mine = t;
    }
    (ok ? same : differ).fetch_add(1);
    static std::atomic<int> said{0};
    if (said.fetch_add(1) < 6 || n % 3600 == 0 || (!ok && differ.load() <= 20))
        EMF_LOG(kMod, "shadow worlds: kind %u | EMF handle %p tick %u | FlameKit world %p tick %u (updates %u) | %s (same %llu, differ %llu)",
                kind, reinterpret_cast<void*>(emf_handle), emf_tick, reinterpret_cast<void*>(ours), mine,
                kind < 3 ? g_seen[kind].steps.load() : 0u, ok ? "SAME" : "DIFFERENT", (unsigned long long)same.load(),
                (unsigned long long)differ.load());
}
// ---- step 2 (09:20): singletons and components, in shadow ----
// SINGLETONS (EMF's ENGINE_MAP 1.2, checked in 1313305's registerSingleton 0x1409e8ef0): a Keen hash map at
// world + M (M = 0x7462F8): +0x08 occupied bitset (u64 words), +0x10 capacity (power of 2), +0x28 u32 keys (FNV-1a 32 of
// the name), +0x40 u16 values (index), +0x54 u32 count, linear probing from hash & (cap-1). The array of entries is at
// world + M - 0x28 (0xE8 bytes each, the object pointer at +0xA8). M comes from the code (kSingletonMap: the capacity,
// count and bitset reads must agree).
uintptr_t g_smap = 0;
EmfApi g_emf{};  // EMF's own functions, for the shadows to call
static uint32_t fnv1a(const char* s) {
    uint32_t h = 0x811c9dc5u;
    for (; *s; ++s) h = (h ^ static_cast<uint8_t>(*s)) * 0x01000193u;
    return h;
}
static void* our_singleton_raw(uintptr_t w, const char* name) {
    const uint32_t h = fnv1a(name);
    const uint64_t* bits = *reinterpret_cast<uint64_t* const*>(w + g_smap + 0x08);
    const uint64_t cap = *reinterpret_cast<const uint64_t*>(w + g_smap + 0x10);
    const uint32_t* keys = *reinterpret_cast<uint32_t* const*>(w + g_smap + 0x28);
    const uint16_t* vals = *reinterpret_cast<uint16_t* const*>(w + g_smap + 0x40);
    if (!bits || !keys || !vals || cap == 0 || (cap & (cap - 1))) return nullptr;
    for (uint64_t i = h & (cap - 1), n = 0; n < cap; ++n, i = (i + 1 == cap) ? 0 : i + 1) {
        if (!((bits[i >> 6] >> (i & 63)) & 1)) return nullptr;
        if (keys[i] == h) {
            const uint8_t* arr = *reinterpret_cast<uint8_t* const*>(w + g_smap - 0x28);
            return arr ? *reinterpret_cast<void* const*>(arr + vals[i] * 0xE8 + 0xA8) : nullptr;
        }
    }
    return nullptr;
}
static bool our_singleton(uintptr_t w, const char* name, void*& out) {
    __try {
        out = our_singleton_raw(w, name);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void* sh_singleton(EmfWorld* world, const char* name) {
    void* emf = g_emf.singleton(world, name);
    static std::atomic<uint64_t> same{0}, differ{0};
    void* ours = nullptr;
    const bool ok = world && name && our_singleton(reinterpret_cast<uintptr_t>(world), name, ours) && ours == emf;
    const uint64_t d = ok ? differ.load() : differ.fetch_add(1) + 1;
    const uint64_t n = ok ? same.fetch_add(1) + 1 : same.load();
    if ((!ok && d <= 20) || (ok && (n == 1 || n % 100000 == 0)))
        EMF_LOG(kMod, "shadow singleton '%s': EMF %p, FlameKit %p: %s (same %llu, differ %llu)", name ? name : "?", emf, ours,
                ok ? "SAME" : "DIFFERENT", (unsigned long long)n, (unsigned long long)d);
    return emf;
}

// COMPONENTS: FlameKit calls the game's own getComponent(out {ptr, size}, world, qualifiedHash, entity) (kGetComponent).
struct CompOut { void* p; uint64_t size; };
using GameGetComp = CompOut* (*)(CompOut*, void*, uint32_t, uint32_t);
GameGetComp g_game_getcomp = nullptr;
static bool our_component(EmfWorld* w, uint32_t hash, uint32_t entity, CompOut& o) {
    __try {
        g_game_getcomp(&o, w, hash, entity);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void* sh_get_component(EmfWorld* world, uint32_t hash, uint32_t entity, uint64_t* size_out) {
    uint64_t emf_size = 0;
    void* emf = g_emf.get_component(world, hash, entity, &emf_size);
    if (size_out) *size_out = emf_size;
    static std::atomic<uint64_t> same{0}, differ{0}, found{0};
    CompOut o{};
    const bool ok = world && our_component(world, hash, entity, o) && o.p == emf && (!emf || o.size == emf_size);
    const uint64_t d = ok ? differ.load() : differ.fetch_add(1) + 1;
    const uint64_t n = ok ? same.fetch_add(1) + 1 : same.load();
    const uint64_t f = (ok && emf) ? found.fetch_add(1) + 1 : found.load();
    if ((!ok && d <= 20) || (ok && (n == 1 || n % 1000000 == 0)) || (ok && emf && (f == 1 || f % 1000000 == 0)))
        EMF_LOG(kMod, "shadow component %08x of %u: EMF %p (%llu B), FlameKit %p (%llu B): %s (same %llu of which found %llu, differ %llu)",
                hash, entity, emf, (unsigned long long)emf_size, o.p, (unsigned long long)o.size, ok ? "SAME" : "DIFFERENT",
                (unsigned long long)n, (unsigned long long)f, (unsigned long long)d);
    return emf;
}

// ---- step 3 (09:40): all entities and the local player, in shadow ----
// ENTITIES (EMF's ENGINE_MAP 1.2): the entity map is a Keen hash map at storage + 0x148 (world + 0xE19708 on 1313305: 11
// uses in both exes, 0xE17B08 on 1287369): +0x08 occupied bitset, +0x10 capacity, +0x28 u32 keys (EntityId), +0x54 count.
// FlameKit walks it and compares the set of ids with EMF's walk (count, sum and a mixed xor: order does not matter).
constexpr uintptr_t kEntityMapInStorage = 0x148;
struct IdSet {
    uint64_t n = 0, sum = 0, mix = 0;
    void add(uint32_t id) {
        uint32_t x = id;
        x = ((x >> 16) ^ x) * 0x45d9f3bu;
        x = ((x >> 16) ^ x) * 0x45d9f3bu;
        x = (x >> 16) ^ x;
        ++n, sum += id, mix ^= (static_cast<uint64_t>(x) << 32) | id;
    }
    bool operator==(const IdSet& o) const { return n == o.n && sum == o.sum && mix == o.mix; }
};
static bool our_entities(uintptr_t w, IdSet& out, uint32_t& counted) {
    __try {
        const uintptr_t m = w + g_storage_off + kEntityMapInStorage;
        const uint64_t* bits = *reinterpret_cast<uint64_t* const*>(m + 0x08);
        const uint64_t cap = *reinterpret_cast<const uint64_t*>(m + 0x10);
        const uint32_t* keys = *reinterpret_cast<uint32_t* const*>(m + 0x28);
        counted = *reinterpret_cast<const uint32_t*>(m + 0x54);
        if (cap == 0) return true;
        if (!bits || !keys || (cap & (cap - 1)) || cap > (1ull << 24)) return false;
        for (uint64_t i = 0; i < cap; ++i)
            if ((bits[i >> 6] >> (i & 63)) & 1) out.add(keys[i]);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
struct EmfWalk {
    EmfEntityCallback cb;
    void* user;
    IdSet seen;
};
void sh_for_each_entity(EmfWorld* world, EmfEntityCallback cb, void* user) {
    IdSet ours;
    uint32_t counted = 0;
    const bool read = world && our_entities(reinterpret_cast<uintptr_t>(world), ours, counted);  // before: the callback may change the world
    EmfWalk walk{cb, user, {}};
    g_emf.for_each_entity(world, [](uint32_t id, void* u) {
        auto* wk = static_cast<EmfWalk*>(u);
        wk->seen.add(id);
        if (wk->cb) wk->cb(id, wk->user);
    }, &walk);
    static std::atomic<uint64_t> same{0}, differ{0}, full{0};
    const bool ok = read && ours == walk.seen && counted == ours.n;
    const uint64_t d = ok ? differ.load() : differ.fetch_add(1) + 1;
    const uint64_t n = ok ? same.fetch_add(1) + 1 : same.load();
    const uint64_t f = (ok && ours.n) ? full.fetch_add(1) + 1 : 0;  // (09:57) the non-empty walks are the real test
    if ((!ok && d <= 20) || (ok && (n <= 3 || n % 100 == 0 || (f && f <= 5))))
        EMF_LOG(kMod, "shadow entities: EMF %llu ids, FlameKit %llu ids (map count %u)%s: %s (same %llu, differ %llu)",
                (unsigned long long)walk.seen.n, (unsigned long long)ours.n, counted, read ? "" : " NOT READ", ok ? "SAME" : "DIFFERENT",
                (unsigned long long)n, (unsigned long long)d);
}

// LOCAL PLAYER (EMF's ENGINE_MAP 1.5): the client world's singleton LocalPlayerData, +0x04 = the player's EntityId. The
// client world comes from the world shadow (EMF's handle, checked with FlameKit's offsets) until FlameKit finds worlds
// itself. No client world (dedicated server): 0.
static bool our_local_player(uint32_t& out) {
    out = 0;
    const uintptr_t cw = live_world(2);
    if (!cw || !g_smap) return true;
    __try {
        const uint8_t* lpd = static_cast<const uint8_t*>(our_singleton_raw(cw, "LocalPlayerData"));
        out = lpd ? *reinterpret_cast<const uint32_t*>(lpd + 4) : 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
uint32_t sh_local_player() {
    const uint32_t emf = g_emf.local_player();
    uint32_t ours = 0;
    const bool ok = our_local_player(ours) && ours == emf;
    static std::atomic<uint64_t> same{0}, differ{0};
    const uint64_t d = ok ? differ.load() : differ.fetch_add(1) + 1;
    const uint64_t n = ok ? same.fetch_add(1) + 1 : same.load();
    if ((!ok && d <= 20) || (ok && (n <= 3 || n % 100000 == 0)))
        EMF_LOG(kMod, "shadow local player: EMF %u, FlameKit %u (client world %p): %s (same %llu, differ %llu)", emf, ours,
                reinterpret_cast<void*>(live_world(2)), ok ? "SAME" : "DIFFERENT", (unsigned long long)n, (unsigned long long)d);
    return emf;
}
}  // namespace

// The own copy of EMF's table for emf::init (core.api). The copy is what FlameKit's code calls from now on.
const EmfApi* fk_core_own_api(const EmfApi* api) {
    if (!api || fksw::off("core.api")) return api;
    const size_t n = api->size < sizeof(EmfApi) ? api->size : sizeof(EmfApi);
    std::memcpy(&g_own_api, api, n);
    std::memcpy(&g_emf, api, n);
    return &g_own_api;
}

// After emf::init: the world shadow (core.shadow).
void fk_core_shadow_load() {
    if (fksw::off("core.shadow")) return;
    g_storage_off = static_cast<uintptr_t>(sig::cap(sig::kGetComponent, 0));
    g_tick_off = static_cast<uintptr_t>(sig::cap(sig::kWorldUpdate, 0));
    const bool off_ok = sig::ok(sig::kGetComponent) && sig::ok(sig::kWorldUpdate) && g_storage_off == static_cast<uintptr_t>(sig::cap(sig::kWorldUpdate, 1));
    const bool hooked = off_ok && sig::hook(sig::kSimStep, reinterpret_cast<void*>(&simstep_detour), reinterpret_cast<void**>(&g_simstep));
    // (10:05) step 4: the world update hook (core.worlds): FlameKit's own way to the worlds
    bool wu = false, ws = false;
    if (off_ok && !fksw::off("core.worlds")) {
        wu = sig::hook(sig::kWorldUpdate, reinterpret_cast<void*>(&world_update_detour), reinterpret_cast<void**>(&g_world_update));
        ws = sig::hook(sig::kWorldStep, reinterpret_cast<void*>(&world_step_detour), reinterpret_cast<void**>(&g_world_step));
    }
    g_own_worlds = wu && ws;
    EMF_LOG(kMod, "own EMF table: %s; shadow worlds: storage +0x%llx, tick +0x%llx (%s), sim step hook %s, world update hook %s, world step hook %s",
            emf::api() == &g_own_api ? "ON" : "off", (unsigned long long)g_storage_off, (unsigned long long)g_tick_off,
            off_ok ? "agree" : "NOT agreeing", hooked ? "installed" : "NOT installed", wu ? "installed" : "NOT installed",
            ws ? "installed" : "NOT installed");
    if (off_ok) emf::on_tick(shadow_tick);  // (09:14) with or without the sim step hook
    if (emf::api() != &g_own_api) return;  // the shadows below sit in FlameKit's own table
    // (09:20) step 2: singletons and components
    const int64_t c0 = sig::cap(sig::kSingletonMap, 0), c1 = sig::cap(sig::kSingletonMap, 1), c2 = sig::cap(sig::kSingletonMap, 2);
    const bool sm_ok = sig::ok(sig::kSingletonMap) && c0 - 0x10 == c1 - 0x54 && c0 - 0x10 == c2 - 0x08;
    if (sm_ok && !fksw::off("core.shadow.singleton")) {
        g_smap = static_cast<uintptr_t>(c0 - 0x10);
        g_own_api.singleton = sh_singleton;
    }
    if (sig::ok(sig::kGetComponent) && !fksw::off("core.shadow.component")) {
        g_game_getcomp = reinterpret_cast<GameGetComp>(sig::addr(sig::kGetComponent));
        g_own_api.get_component = sh_get_component;
    }
    // (09:40) step 3: entities (needs the storage offset) and the local player (needs the singleton map)
    if (off_ok && !fksw::off("core.shadow.entities")) g_own_api.for_each_entity = sh_for_each_entity;
    if (g_smap && !fksw::off("core.shadow.local_player")) g_own_api.local_player = sh_local_player;
    EMF_LOG(kMod, "shadow singletons %s (map +0x%llx), components %s, entities %s (map storage +0x%llx), local player %s",
            g_own_api.singleton == sh_singleton ? "on" : "OFF", (unsigned long long)g_smap,
            g_own_api.get_component == sh_get_component ? "on" : "OFF", g_own_api.for_each_entity == sh_for_each_entity ? "on" : "OFF",
            (unsigned long long)kEntityMapInStorage, g_own_api.local_player == sh_local_player ? "on" : "OFF");
}
