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
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "emf/emf.hpp"
#include "fk_hook.hpp"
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
    g_world_update(world, a2, a3, a4);  // (10:33) note the world AFTER its step: a world counts once it has stepped (EMF's rule)
    if (world && g_storage_off) {
        const uint8_t kind = *(static_cast<const uint8_t*>(world) + g_storage_off + 8);
        if (kind < 3) {
            g_seen[kind].world = reinterpret_cast<uintptr_t>(world);
            g_seen[kind].steps.fetch_add(1);
            g_seen_ms[kind].ms = GetTickCount64();
        }
    }
}
// (10:10) the dedicated server ticks its world through the game's "world step" (kWorldStep, "(world)"), not the world
// update: both are hooked, both note the world the same way.
WorldUpdateFn g_world_step = nullptr;
void world_step_detour(void* world, void* a2, void* a3, void* a4) {
    g_world_step(world, a2, a3, a4);  // (10:33) note the world AFTER its step: a world counts once it has stepped (EMF's rule)
    if (world && g_storage_off) {
        const uint8_t kind = *(static_cast<const uint8_t*>(world) + g_storage_off + 8);
        if (kind < 3) {
            g_seen[kind].world = reinterpret_cast<uintptr_t>(world);
            g_seen[kind].steps.fetch_add(1);
            g_seen_ms[kind].ms = GetTickCount64();
        }
    }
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

std::atomic<uint64_t> g_emf_ticks[3];  // (11:45) EMF's on_tick calls per world kind (step 8 compares FlameKit's sim steps)
void shadow_tick(emf::World w) {
    if (w.kind() < 3) g_emf_ticks[w.kind()].fetch_add(1);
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
    // (10:33) FlameKit notes a world after its step, EMF during it: on a world's FIRST step FlameKit has none yet. Up to 3
    // steps in a row like that are "first step", not a difference.
    static std::atomic<int> first_run[3];
    const bool first = g_own_worlds && !ok && ours == 0 && kind < 3 && first_run[kind].fetch_add(1) < 3;
    if (ours && kind < 3) first_run[kind] = 0;
    if (first) {
        EMF_LOG(kMod, "shadow worlds: kind %u | EMF handle %p tick %u | FlameKit: none yet (its first step) | not counted", kind,
                reinterpret_cast<void*>(emf_handle), emf_tick);
        return;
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

// ---- step 5 (10:30): the world functions and write_memory, in shadow ----
// A small shadow helper: count, log the first ones, every 100000th, and the first 20 differences.
struct Tally {
    std::atomic<uint64_t> same{0}, differ{0};
    bool note(bool ok, uint64_t& n, uint64_t& d) {
        d = ok ? differ.load() : differ.fetch_add(1) + 1;
        n = ok ? same.fetch_add(1) + 1 : same.load();
        return (!ok && d <= 20) || (ok && (n <= 2 || n % 100000 == 0));
    }
};
// server_world / client_world: "the most recently ticking world of a kind" = FlameKit's live world of that kind.
EmfWorld* sh_world_of(uint8_t kind, EmfWorld* emf, Tally& t, const char* what) {
    const uintptr_t ours = live_world(kind);
    const bool ok = reinterpret_cast<uintptr_t>(emf) == ours;
    uint64_t n, d;
    if (t.note(ok, n, d))
        EMF_LOG(kMod, "shadow %s: EMF %p, FlameKit %p: %s (same %llu, differ %llu)", what, static_cast<void*>(emf),
                reinterpret_cast<void*>(ours), ok ? "SAME" : "DIFFERENT", (unsigned long long)n, (unsigned long long)d);
    return emf;
}
EmfWorld* sh_server_world() {
    static Tally t;
    return sh_world_of(0, g_emf.server_world(), t, "server_world");
}
EmfWorld* sh_client_world() {
    static Tally t;
    return sh_world_of(2, g_emf.client_world(), t, "client_world");
}
// world_kind: the byte at storage + 8. world_tick: u32 at world + tick offset (= storage + 0x4DC). ecs_time_ns: the tick
// times the tick length, an int64 at storage + 0x4C0 (the world update multiplies the two: 1313305 0x1406c0421).
constexpr uintptr_t kTickLenInStorage = 0x4C0;
static bool read_kind_tick_time(uintptr_t w, uint8_t& kind, uint32_t& tick, int64_t& t) {
    __try {
        kind = *reinterpret_cast<const uint8_t*>(w + g_storage_off + 8);
        tick = *reinterpret_cast<const uint32_t*>(w + g_tick_off);
        t = static_cast<int64_t>(tick) * *reinterpret_cast<const int64_t*>(w + g_storage_off + kTickLenInStorage);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
uint8_t sh_world_kind(EmfWorld* world) {
    const uint8_t emf = g_emf.world_kind(world);
    uint8_t k = 0xff;
    uint32_t tk = 0;
    int64_t t = 0;
    const bool ok = world ? (read_kind_tick_time(reinterpret_cast<uintptr_t>(world), k, tk, t) && k == emf) : true;
    static Tally ta;
    uint64_t n, d;
    if (ta.note(ok, n, d))
        EMF_LOG(kMod, "shadow world_kind %p: EMF %u, FlameKit %u: %s (same %llu, differ %llu)", static_cast<void*>(world), emf, k,
                ok ? "SAME" : "DIFFERENT", (unsigned long long)n, (unsigned long long)d);
    return emf;
}
uint32_t sh_world_tick(EmfWorld* world) {
    const uint32_t emf = g_emf.world_tick(world);
    uint8_t k = 0;
    uint32_t tk = 0;
    int64_t t = 0;
    const bool ok = world ? (read_kind_tick_time(reinterpret_cast<uintptr_t>(world), k, tk, t) && tk == emf) : emf == 0;
    static Tally ta;
    uint64_t n, d;
    if (ta.note(ok, n, d))
        EMF_LOG(kMod, "shadow world_tick %p: EMF %u, FlameKit %u: %s (same %llu, differ %llu)", static_cast<void*>(world), emf, tk,
                ok ? "SAME" : "DIFFERENT", (unsigned long long)n, (unsigned long long)d);
    return emf;
}
int64_t sh_ecs_time_ns(EmfWorld* world) {
    const int64_t emf = g_emf.ecs_time_ns(world);
    uint8_t k = 0;
    uint32_t tk = 0;
    int64_t t = 0;
    const bool ok = world ? (read_kind_tick_time(reinterpret_cast<uintptr_t>(world), k, tk, t) && t == emf) : emf == 0;
    static Tally ta;
    uint64_t n, d;
    if (ta.note(ok, n, d))
        EMF_LOG(kMod, "shadow ecs_time_ns %p: EMF %lld, FlameKit %lld (tick %u): %s (same %llu, differ %llu)", static_cast<void*>(world),
                (long long)emf, (long long)t, tk, ok ? "SAME" : "DIFFERENT", (unsigned long long)n, (unsigned long long)d);
    return emf;
}
// write_memory (EMF: copy into game DATA; only private memory is unlocked: code, EXE/DLL constants, file views, no-access or
// unmapped memory are refused, nothing written). FlameKit's own rule, checked BEFORE EMF writes (so nothing is written
// twice): every page of [dst, dst+n) must be committed MEM_PRIVATE and not PAGE_NOACCESS/PAGE_GUARD. Afterwards the bytes
// must equal src when EMF said yes.
static bool our_write_allowed(const void* dst, uint64_t n) {
    if (!dst || n == 0) return false;
    uintptr_t a = reinterpret_cast<uintptr_t>(dst);
    const uintptr_t end = a + n;
    if (end < a) return false;
    while (a < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(a), &mbi, sizeof mbi)) return false;
        if (mbi.State != MEM_COMMIT || mbi.Type != MEM_PRIVATE) return false;
        if ((mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || mbi.Protect == 0) return false;
        if (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) return false;
        a = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    }
    return true;
}
bool sh_write_memory(void* dst, const void* src, uint64_t n) {
    const bool ours = our_write_allowed(dst, n);
    const bool emf = g_emf.write_memory(dst, src, n);
    const bool landed = !emf || std::memcmp(dst, src, n) == 0;
    const bool ok = ours == emf && landed;
    static Tally ta;
    uint64_t c, d;
    if (ta.note(ok, c, d))
        EMF_LOG(kMod, "shadow write_memory %p (%llu B): EMF %s, FlameKit %s%s: %s (same %llu, differ %llu)", dst, (unsigned long long)n,
                emf ? "wrote" : "refused", ours ? "allows" : "refuses", landed ? "" : " (bytes NOT as asked)", ok ? "SAME" : "DIFFERENT",
                (unsigned long long)c, (unsigned long long)d);
    return emf;
}

// ---- step 6 (10:50): FlameKit's own hook engine (fk_hook.*, fk_x64.*) ----
// SHADOW: every hook FlameKit asks EMF for (sig::hook and emf::hook_address) is first PLANNED by FlameKit's engine (read
// only: which instructions it would move, or why it would refuse), then EMF installs it as before. The log compares the
// two: FlameKit's plan ok <-> EMF hooked.
// (10:50) TAKEOVER (core.hooks): FlameKit's engine installs the hook itself; only if it refuses does EMF install it.
bool g_hooks_own = false;
// (11:05) each hook request has a number (#1, #2, ... in the order they are asked; logged): "off core.hook.N" in
// fk_switches.txt gives hook N to EMF instead (to find which hook a problem comes from).
std::atomic<int> g_hook_no{0};
bool own_hook_address(const char* name, void* address, void* detour, void** original) {
    const int no = g_hook_no.fetch_add(1) + 1;
    char sw[32];
    std::snprintf(sw, sizeof sw, "core.hook.%d", no);
    if (fksw::off(sw)) {
        const bool emf = g_emf.hook_address(name, address, detour, original);
        EMF_LOG(kMod, "hook #%d '%s' at %p: given to EMF (%s): EMF %s", no, name ? name : "?", address, sw, emf ? "installed it" : "refused");
        return emf;
    }
    fkhook::Plan pl;
    fkhook::plan(address, pl);
    if (fkhook::install(name, address, detour, original)) {
        // (2026-12-03) how long it waited: its memory near the function, the game's threads paused
        const fkhook::Timing tm = fkhook::last_timing();
        EMF_LOG(kMod, "hook #%d '%s' at %p: installed by FlameKit (%u bytes, %u instructions%s%s; memory %u ms, %d threads paused %u ms)", no,
                name ? name : "?", address, pl.steal, pl.count, pl.relocates ? ", relocated" : "", pl.chained ? ", in front of another hook" : "",
                tm.page_ms, tm.threads, tm.freeze_ms);
        return true;
    }
    const bool emf = g_emf.hook_address(name, address, detour, original);
    EMF_LOG(kMod, "hook #%d '%s' at %p: FlameKit's engine REFUSED (%s), EMF %s", no, name ? name : "?", address, pl.ok ? "no memory near it" : pl.why,
            emf ? "installed it" : "refused too");
    return emf;
}
bool sh_hook_address(const char* name, void* address, void* detour, void** original) {
    fkhook::Plan pl;
    const bool ours = fkhook::plan(address, pl);
    const bool emf = g_emf.hook_address(name, address, detour, original);
    const bool ok = ours == emf;
    static Tally ta;
    uint64_t n, d;
    ta.note(ok, n, d);
    EMF_LOG(kMod, "shadow hook '%s' at %p: EMF %s, FlameKit %s (%u bytes, %u instructions%s%s%s%s): %s (same %llu, differ %llu)",
            name ? name : "?", address, emf ? "hooked" : "refused", ours ? "would hook" : "would refuse", pl.steal, pl.count,
            pl.relocates ? ", relocated" : "", pl.chained ? ", in front of another hook" : "", ours ? "" : ": ", ours ? "" : pl.why,
            ok ? "SAME" : "DIFFERENT", (unsigned long long)n, (unsigned long long)d);
    return emf;
}
// SELF-TEST of the real install (core.hook.selftest): FlameKit hooks one of its OWN functions (never the game's), calls
// it, and checks that the detour ran and that the trampoline still runs the original.
volatile int g_probe_calls = 0;
__declspec(noinline) int hook_probe(int a, int b) {
    g_probe_calls = g_probe_calls + 1;  // first: a [rip+disp32] access, so the self-test also moves a relative instruction
    volatile int acc = 0;
    for (int i = 0; i < a; ++i) acc = acc + 7;
    return acc + b;
}
int (*g_probe_orig)(int, int) = nullptr;
int hook_probe_detour(int a, int b) { return g_probe_orig(a, b) + 1000; }
void hook_selftest() {
    int (*volatile call)(int, int) = &hook_probe;
    const int before = call(3, 4);
    fkhook::Plan pl;
    fkhook::plan(reinterpret_cast<void*>(&hook_probe), pl);
    const bool in = fkhook::install("flamekit: hook engine self-test", reinterpret_cast<void*>(&hook_probe),
                                    reinterpret_cast<void*>(&hook_probe_detour), reinterpret_cast<void**>(&g_probe_orig));
    const int after = in ? call(3, 4) : -1;
    const int orig = in ? g_probe_orig(3, 4) : -1;
    const bool pass = in && before == 25 && after == 1025 && orig == 25;
    EMF_LOG(kMod, "hook engine self-test: %s (plan %s, %u bytes, %u instructions%s%s; before %d, hooked %d, original %d)",
            pass ? "PASS" : "FAIL", pl.ok ? "ok" : pl.why, pl.steal, pl.count, pl.relocates ? ", relocated" : "", in ? ", installed" : ", NOT installed",
            before, after, orig);
}

// ---- step 8 (11:45): FlameKit's own place in every simulation step (for its own on_tick / run_on_world) ----
// EMF's on_tick runs "after every simulation step of every world": EMF hooks the sim step. FlameKit hooks it too, IN
// FRONT of EMF's hook (FlameKit's engine moves EMF's jump into its trampoline). The sim step's address comes from the
// game's world step, which calls it: "mov dl,1; lea rcx,[rdi+storage]; call sim_step" (1313305: world step +0x35,
// sim step 0x1406cca30 on the server). SHADOW: after each step FlameKit counts its steps per world kind and compares
// with the number of EMF's on_tick calls of that kind (EMF's run inside the step, so the two must be equal).
SimStepFn g_simstep_chain = nullptr;
std::atomic<uint64_t> g_our_steps[3];
Tally g_step_tally;
// ---- step 9 (11:50): FlameKit's OWN on_tick and run_on_world (core.ticks) ----
// on_tick: the callback runs after every simulation step of every world. run_on_world: once, after the next step of a
// world of that kind (from any thread). Both run from FlameKit's sim step hook, after the step (and after EMF's own
// work in it: while EMF is there, its hook waits for the server world's jobs before returning; WITHOUT EMF (phase 5)
// FlameKit must wait for them itself (the game's waitForWorldJobs) before these callbacks run on the server world).
struct TickCb {
    EmfWorldCallback cb;
    void* user;
};
std::mutex g_tick_mx;
std::vector<TickCb> g_on_tick;               // registered at start; copied out under the lock before calling
std::vector<std::pair<uint8_t, TickCb>> g_run_once;
std::atomic<bool> g_run_once_any{false};
bool g_ticks_own = false;
void own_on_tick(EmfWorldCallback cb, void* user) {
    if (!cb) return;
    std::lock_guard<std::mutex> l(g_tick_mx);
    g_on_tick.push_back({cb, user});
}
void own_run_on_world(uint8_t kind, EmfWorldCallback cb, void* user) {
    if (!cb) return;
    std::lock_guard<std::mutex> l(g_tick_mx);
    g_run_once.push_back({kind, {cb, user}});
    g_run_once_any = true;
}
void dispatch_ticks(EmfWorld* world, uint8_t kind) {
    TickCb fixed[64];
    size_t n = 0;
    std::vector<TickCb> more, once;
    {
        std::lock_guard<std::mutex> l(g_tick_mx);
        for (const TickCb& t : g_on_tick)
            if (n < 64) fixed[n++] = t;
            else more.push_back(t);
        if (g_run_once_any.load()) {
            for (size_t i = 0; i < g_run_once.size();)
                if (g_run_once[i].first == kind) {
                    once.push_back(g_run_once[i].second);
                    g_run_once.erase(g_run_once.begin() + static_cast<ptrdiff_t>(i));
                } else {
                    ++i;
                }
            g_run_once_any = !g_run_once.empty();
        }
    }
    for (size_t i = 0; i < n; ++i) fixed[i].cb(world, fixed[i].user);
    for (const TickCb& t : more) t.cb(world, t.user);
    for (const TickCb& t : once) t.cb(world, t.user);
}
// (11:48) The PREDICTION world (kind 1) re-runs steps in bursts (20 in one ms seen); EMF's on_tick never reports them
// (0 calls of kind 1 in every log, 11:46 client). FlameKit's on_tick and run_on_world leave them out the same way.
uint64_t simstep_own_detour(void* storage, uint64_t ticked) {
    const uint64_t r = g_simstep_chain(storage, ticked);
    const uint8_t kind = storage ? *(static_cast<const uint8_t*>(storage) + 8) : 0xff;
    if (kind == 1) return r;
    if (storage && g_ticks_own && kind < 3) dispatch_ticks(reinterpret_cast<EmfWorld*>(static_cast<uint8_t*>(storage) - g_storage_off), kind);
    if (storage) {
        if (kind < 3) {
            const uint64_t ours = g_our_steps[kind].fetch_add(1) + 1, emf = g_emf_ticks[kind].load();
            const bool ok = ours == emf;
            uint64_t n, d;
            if (g_step_tally.note(ok, n, d))
                EMF_LOG(kMod, "shadow sim steps: kind %u, ticked %u | FlameKit %llu steps, EMF %llu on_tick calls: %s (same %llu, differ %llu)", kind,
                        static_cast<unsigned>(ticked & 0xff), (unsigned long long)ours, (unsigned long long)emf, ok ? "SAME" : "DIFFERENT",
                        (unsigned long long)n, (unsigned long long)d);
        }
    }
    return r;
}
// The sim step's address from the world step's call (nullptr if the bytes are not as expected).
void* find_simstep() {
    const auto* ws = reinterpret_cast<const uint8_t*>(sig::addr(sig::kWorldStep));
    if (!ws || !g_storage_off) return nullptr;
    for (int i = 0; i < 0x80; ++i) {
        if (ws[i] != 0xB2 || ws[i + 1] != 0x01 || ws[i + 2] != 0x48 || ws[i + 3] != 0x8D || ws[i + 4] != 0x8F || ws[i + 9] != 0xE8) continue;
        uint32_t disp;
        int32_t rel;
        std::memcpy(&disp, ws + i + 5, 4);
        std::memcpy(&rel, ws + i + 10, 4);
        if (disp != g_storage_off) return nullptr;
        return const_cast<uint8_t*>(ws + i + 14 + rel);
    }
    return nullptr;
}

// ---- step 11 (12:52): THE BRIDGE TEST. EMF's Lua host (lua.dll) calls EMF's functions through EMF's own function table.
// If that table is the one EMF gave FlameKit (EmfApi*), FlameKit can put its own working functions into it and the Lua
// gets them at once. Test (core.bridge.test): EMF's local_player entry is swapped for a counting copy; FlameKit's own
// code does not call it (it uses FlameKit's table), so every count is a call from someone else (lua.dll, EMF).
const EmfApi* g_emf_table = nullptr;  // EMF's own table (what EMF handed to emf_mod_load)
std::atomic<uint64_t> g_bridge_calls{0};
uint32_t bridge_local_player() {
    const uint64_t n = g_bridge_calls.fetch_add(1) + 1;
    if (n == 1 || n == 10 || n == 1000 || n % 100000 == 0)
        EMF_LOG(kMod, "bridge test: EMF's table entry local_player called %llu times by others (lua.dll / EMF)", (unsigned long long)n);
    return g_emf.local_player();
}
bool bridge_swap(void* const* slot, void* fn) {
    DWORD old = 0;
    void* s = const_cast<void**>(slot);
    if (!VirtualProtect(s, sizeof(void*), PAGE_READWRITE, &old)) return false;
    *static_cast<void**>(s) = fn;
    DWORD tmp = 0;
    VirtualProtect(s, sizeof(void*), old, &tmp);
    return true;
}
}  // namespace

bool fk_own_hook_program(const char* name, EmfProgramCallback pre, EmfProgramCallback post, void* user);  // core_programs.cpp

// The own copy of EMF's table for emf::init (core.api). The copy is what FlameKit's code calls from now on.
const EmfApi* fk_core_own_api(const EmfApi* api) {
    if (!api) return api;
    const size_t n = api->size < sizeof(EmfApi) ? api->size : sizeof(EmfApi);
    std::memcpy(&g_emf, api, n);  // (11:59) always: the shadows call EMF through it, also with core.api off (it faulted)
    g_emf_table = api;
    if (fksw::off("core.api")) return api;
    std::memcpy(&g_own_api, api, n);
    return &g_own_api;
}

// EMF's own table (what EMF handed to emf_mod_load), or nullptr before fk_core_own_api. FlameKit's Lua host registers
// its on_tick there: EMF's spawn / destroy / give / put work only inside EMF's own world callbacks, and FlameKit's own
// on_tick (core.ticks) runs after EMF's step hook (2026-12-02 16:04: companions refused on a join).
const EmfApi* fk_core_emf_api() { return g_emf_table; }

// (owner 2026-12-02 20:13, before the release: the log clean-up) The SHADOW COMPARISONS (FlameKit's answer computed next
// to EMF's for singletons, components, entities, the local player, the world functions, write_memory, the bridge test
// and the hook self-test) agreed millions of times on 1313305 ("SAME", 0 differences). They always handed back EMF's
// answer, so they only cost time (an id set of every entity at each world:entities) and log lines: OFF by default now;
// "on core.shadow.<part>" (or "on core.shadow.all") in fk_switches.txt turns one on again for a new game build.
static bool shadow_on(const char* name) { return fksw::on(name) || fksw::on("core.shadow.all"); }

// After emf::init: the world shadow (core.shadow).
void fk_core_shadow_load() {
    // (11:59) "off core.api" (or "off core.shadow") = none of the EMF replacement's parts at all: no own hooks, no shadows
    if (fksw::off("core.shadow") || emf::api() != &g_own_api) {
        EMF_LOG(kMod, "EMF replacement parts: all OFF (fk_switches.txt)");
        return;
    }
    g_storage_off = static_cast<uintptr_t>(sig::cap(sig::kGetComponent, 0));
    g_tick_off = static_cast<uintptr_t>(sig::cap(sig::kWorldUpdate, 0));
    const bool off_ok = sig::ok(sig::kGetComponent) && sig::ok(sig::kWorldUpdate) && g_storage_off == static_cast<uintptr_t>(sig::cap(sig::kWorldUpdate, 1));
    const bool hooked = off_ok && sig::hook(sig::kSimStep, reinterpret_cast<void*>(&simstep_detour), reinterpret_cast<void**>(&g_simstep));
    // (10:50) hooks asked of EMF from here on: FlameKit's own engine (core.hooks), else the plan shadow (core.shadow.hooks).
    // Set before the world hooks below so those go through it too.
    if (emf::api() == &g_own_api) {
        g_hooks_own = !fksw::off("core.hooks");
        if (g_hooks_own) g_own_api.hook_address = own_hook_address;
        else if (!fksw::off("core.shadow.hooks")) g_own_api.hook_address = sh_hook_address;
    }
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
    // (09:14) with or without the sim step hook. (11:50) Registered with EMF's own on_tick on purpose: it counts EMF's
    // calls for step 8's comparison, also when FlameKit's own on_tick is on.
    if (off_ok && g_emf.on_tick) g_emf.on_tick([](EmfWorld* w, void*) { shadow_tick(emf::World(w)); }, nullptr);
    // (11:45) step 8: FlameKit's own sim step hook, in front of EMF's (core.simstep)
    if (off_ok && !fksw::off("core.simstep")) {
        void* ss = find_simstep();
        // (2026-12-03) the signature does not match while EMF's hook sits on it: found through the world step instead
        if (ss && !sig::ok(sig::kSimStep)) sig::found_elsewhere(sig::kSimStep, reinterpret_cast<uintptr_t>(ss), "through the world step's call (EMF's hook sits on its first bytes)");
        fkhook::Plan pl;
        fkhook::plan(ss, pl);
        const bool in = ss && fkhook::install("flamekit: sim step (own tick)", ss, reinterpret_cast<void*>(&simstep_own_detour),
                                              reinterpret_cast<void**>(&g_simstep_chain));
        EMF_LOG(kMod, "own sim step hook at %p: %s (%u bytes, %u instructions%s%s%s)", ss, in ? "installed" : "NOT installed", pl.steal, pl.count,
                pl.chained ? ", in front of EMF's hook" : "", pl.relocates ? ", relocated" : "", pl.ok ? "" : pl.why);
        // (11:50) step 9: FlameKit's own on_tick / run_on_world (core.ticks), only with its own sim step hook in
        if (in && emf::api() == &g_own_api && !fksw::off("core.ticks")) {
            g_own_api.on_tick = own_on_tick;
            g_own_api.run_on_world = own_run_on_world;
            g_ticks_own = true;
        }
        EMF_LOG(kMod, "on_tick / run_on_world: %s", g_ticks_own ? "FlameKit's own" : "EMF's");
    }
    if (emf::api() != &g_own_api) return;  // the shadows below sit in FlameKit's own table
    // (12:52) step 11: the bridge test (core.bridge.test)
    if (g_emf_table && g_emf.local_player && shadow_on("core.bridge.test")) {
        MEMORY_BASIC_INFORMATION mbi{};
        VirtualQuery(g_emf_table, &mbi, sizeof mbi);
        const bool sw = bridge_swap(reinterpret_cast<void* const*>(&g_emf_table->local_player), reinterpret_cast<void*>(&bridge_local_player));
        EMF_LOG(kMod, "bridge test: EMF's table at %p (memory type 0x%lx, protect 0x%lx): local_player %s", static_cast<const void*>(g_emf_table),
                mbi.Type, mbi.Protect, sw ? "swapped for FlameKit's counting copy" : "NOT swapped");
    }
    // (12:40) step 10: FlameKit's own program hooks (core_programs.cpp; core.programs)
    if (!fksw::off("core.programs")) g_own_api.hook_program = fk_own_hook_program;
    EMF_LOG(kMod, "hook_program: %s", g_own_api.hook_program == fk_own_hook_program ? "FlameKit's own" : "EMF's");
    // (09:20) step 2: singletons and components
    const int64_t c0 = sig::cap(sig::kSingletonMap, 0), c1 = sig::cap(sig::kSingletonMap, 1), c2 = sig::cap(sig::kSingletonMap, 2);
    const bool sm_ok = sig::ok(sig::kSingletonMap) && c0 - 0x10 == c1 - 0x54 && c0 - 0x10 == c2 - 0x08;
    if (sm_ok && shadow_on("core.shadow.singleton")) {
        g_smap = static_cast<uintptr_t>(c0 - 0x10);
        g_own_api.singleton = sh_singleton;
    }
    if (sig::ok(sig::kGetComponent) && shadow_on("core.shadow.component")) {
        g_game_getcomp = reinterpret_cast<GameGetComp>(sig::addr(sig::kGetComponent));
        g_own_api.get_component = sh_get_component;
    }
    // (09:40) step 3: entities (needs the storage offset) and the local player (needs the singleton map)
    if (off_ok && shadow_on("core.shadow.entities")) g_own_api.for_each_entity = sh_for_each_entity;
    if (g_smap && shadow_on("core.shadow.local_player")) g_own_api.local_player = sh_local_player;
    // (10:30) step 5: the world functions (need FlameKit's own worlds and offsets) and write_memory
    const bool step5_worlds = off_ok && g_own_worlds && shadow_on("core.shadow.world_fns");
    if (step5_worlds) {
        g_own_api.server_world = sh_server_world;
        g_own_api.client_world = sh_client_world;
        g_own_api.world_kind = sh_world_kind;
        g_own_api.world_tick = sh_world_tick;
        g_own_api.ecs_time_ns = sh_ecs_time_ns;
    }
    if (shadow_on("core.shadow.write_memory")) g_own_api.write_memory = sh_write_memory;
    // (10:50) step 6: the hook engine. The shadow plans every hook asked of EMF from here on; the self-test hooks one of
    // FlameKit's own functions.
    if (shadow_on("core.hook.selftest")) hook_selftest();
    EMF_LOG(kMod, "shadow world functions %s (tick length storage +0x%llx), write_memory %s", step5_worlds ? "on" : "OFF",
            (unsigned long long)kTickLenInStorage, g_own_api.write_memory == sh_write_memory ? "on" : "OFF");
    EMF_LOG(kMod, "shadow singletons %s (map +0x%llx), components %s, entities %s (map storage +0x%llx), local player %s",
            g_own_api.singleton == sh_singleton ? "on" : "OFF", (unsigned long long)g_smap,
            g_own_api.get_component == sh_get_component ? "on" : "OFF", g_own_api.for_each_entity == sh_for_each_entity ? "on" : "OFF",
            (unsigned long long)kEntityMapInStorage, g_own_api.local_player == sh_local_player ? "on" : "OFF");
}
