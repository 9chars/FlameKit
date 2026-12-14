// fk_resources.cpp (0.15.703, 2026-12-13; owner 18:39 "full block textures, but why cant you just use graphics in the
// game already?", 18:40 "ok"): FLAMEKIT'S OWN RESOURCES in the game's resource system.
//
// How the game finds its resources (both exes, build 1313305; client addresses, server in brackets): the resource
// system has a table of functions it sets up at start (client 0x1410a5f07 [0x140831417]): +0x7d8 key -> handle
// (0x1410a90a0 [0x1408345c0]: a hash lookup of the 24-byte key {GUID, type, part} in the .kfc's resource list; handle =
// the resource's index + 1, 0 = none), +0x7e0 handle -> key (0x1410a7320 [0x140832830]: out {status u8 (0 found, 0x12
// none), u32, the 32-byte key {GUID, type, part, 8 zero bytes}}), +0x7e8 handle -> data (0x1410a8b90 [0x1408340b0]: out
// {data, size, flags u32 0 + u32 1}; nothing else checks the handle), +0x7f0 release (not set: nothing). Everything that
// takes a resource goes through these three (the template holder 0x14095ea60, the model loader 0x1400e0a80, ...): it
// keeps the handle, never reads the .kfc's list itself (the list's getter 0x14128d760 has 4 callers: these and the
// start).
//
// So FlameKit gives its own resources the same way: handles from kFirst up (far past the game's 92960 [44479]), each with
// its key and its data in FlameKit's memory. The key lookup and resolve hooks are custom_blocks.cpp's (they were there
// first); they ask key() and resolve() first. The handle -> key function is hooked here. A key of FlameKit's family
// (kFamily) that has no resource yet goes to the maker once (fk_cube_template.cpp: the cube looks' models and materials
// are made when a player's game first draws one).
//
// (0.15.698-702 the cube template got its data through a hook on the template holder, kTplHolder: replaced by this.)

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

#include "emf/emf.hpp"
#include "fk_log.hpp"
#include "fk_resources.hpp"
#include "fk_status.hpp"

int fk_blocks_resource_table_place();  // custom_blocks.cpp: the key lookup's place in the resource system (E.rs_request)

namespace fkres {

const uint8_t kFamily[10] = {0x6e, 0x9d, 0x78, 0xa9, 0xd5, 0xe8, 0x8b, 0x42, 0xa0, 0x01};

namespace {

constexpr uint32_t kFirst = 0x40000000u;  // FlameKit's first handle
constexpr size_t kMax = 4096;             // at most this many (a fixed array: handles never move)

struct Blob {
    const uint8_t* data;
    uint64_t size;
};
struct Res {
    uint8_t key[32];  // {GUID, type, part 0, 8 zero bytes}, as the game's list
    std::atomic<const Blob*> blob{nullptr};  // (each put makes a new one, never freed: a reader may hold the last)
};
Res g_res[kMax];
std::atomic<size_t> g_n{0};
std::mutex g_mx;            // adding
std::mutex g_make_mx;       // one maker call at a time
std::vector<std::vector<uint8_t>> g_asked;  // keys the maker was asked for (each once)
Maker g_maker = nullptr;

std::atomic<void*> g_system{nullptr};
KeyFn g_key = nullptr;
ResolveFn g_resolve = nullptr;
using HandleKeyFn = void* (*)(void* out, void* system, uint32_t handle);
HandleKeyFn g_handle_key = nullptr;

bool in_family(const uint8_t* guid) { return std::memcmp(guid, kFamily, sizeof kFamily) == 0; }

// The index of a key {GUID, type} (part 0), or -1.
int64_t find(const uint8_t* guid, uint32_t type) {
    const size_t n = g_n.load();
    for (size_t i = 0; i < n; ++i)
        if (std::memcmp(g_res[i].key, guid, 16) == 0 && std::memcmp(g_res[i].key + 16, &type, 4) == 0) return static_cast<int64_t>(i);
    return -1;
}

void* handle_key_detour(void* out, void* system, uint32_t handle) {
    if (handle < kFirst || !out) return g_handle_key(out, system, handle);
    const size_t i = handle - kFirst;
    auto* o = static_cast<uint8_t*>(out);
    std::memset(o, 0, 0x28);
    if (i < g_n.load() && g_res[i].blob.load()) std::memcpy(o + 8, g_res[i].key, 32);
    else o[0] = 0x12;  // (the game's "none")
    return out;
}

}  // namespace

void set_maker(Maker m) { g_maker = m; }

void put(const uint8_t* guid, uint32_t type, const uint8_t* data, uint64_t size) {
    const Blob* b = new Blob{data, size};
    std::lock_guard<std::mutex> l(g_mx);
    int64_t i = find(guid, type);
    if (i < 0) {
        const size_t n = g_n.load();
        if (n >= kMax) {
            static std::atomic<int> said{0};
            if (said.fetch_add(1) < 3) FK_LOG(fklog::kWarn, "own resources: full (%zu): %s type %08x not given", kMax, emf::guid_to_text(guid).c_str(), type);
            return;
        }
        std::memset(g_res[n].key, 0, 32);
        std::memcpy(g_res[n].key, guid, 16);
        std::memcpy(g_res[n].key + 16, &type, 4);
        g_res[n].blob = b;
        g_n = n + 1;  // (after its key and data: a reader sees it whole)
        return;
    }
    g_res[i].blob = b;
}

bool game_data(const uint8_t* guid, uint32_t type, const uint8_t** data, uint64_t* size) {
    void* sys = g_system.load();
    if (!sys || !g_key || !g_resolve) return false;
    alignas(16) uint8_t k[24] = {};
    std::memcpy(k, guid, 16);
    std::memcpy(k + 16, &type, 4);
    alignas(16) uint32_t h[4] = {};
    g_key(h, sys, k);
    if (!h[0]) return false;
    alignas(16) uint64_t o[3] = {};
    g_resolve(o, sys, h[0]);
    if (!o[0] || !o[1]) return false;
    *data = reinterpret_cast<const uint8_t*>(o[0]);
    *size = o[1];
    return true;
}

void attach(void* system, KeyFn key_fn, ResolveFn resolve_fn) {
    if (!system || !key_fn || !resolve_fn || g_system.load()) return;
    g_key = key_fn;
    g_resolve = resolve_fn;
    // the handle -> key function: the one before resolve in the system's table (+0x7e0 in 1313305: resolve's place - 8,
    // checked: the key lookup's place + 8)
    void* hk = nullptr;
    const int at = fk_blocks_resource_table_place();
    if (at > 0) std::memcpy(&hk, static_cast<uint8_t*>(system) + at + 8, sizeof hk);
    const bool ok = hk && emf::hook_address("flamekit: resource system handle to key (own resources)", hk, reinterpret_cast<void*>(&handle_key_detour),
                                            reinterpret_cast<void**>(&g_handle_key));
    if (ok) g_system = system;
    FK_LOG(ok ? fklog::kInfo : fklog::kWarn, "own resources: %s", ok ? "on (handles from 0x40000000)" : "OFF: the handle to key function was not hooked");
    fkstat::set("Own resources", ok, ok ? "" : "the resource system's handle to key function not hooked");
}

bool key(const uint8_t* k, void* out) {
    if (!k || !out || !g_system.load() || !in_family(k)) return false;
    uint32_t type, part;
    std::memcpy(&type, k + 16, 4);
    std::memcpy(&part, k + 20, 4);
    int64_t i = part ? -1 : find(k, type);
    if (i < 0 && !part && g_maker) {
        bool ask = false;
        {
            std::lock_guard<std::mutex> l(g_mx);
            std::vector<uint8_t> v(k, k + 20);
            bool seen = false;
            for (const auto& a : g_asked) seen = seen || a == v;
            if (!seen) {
                g_asked.push_back(v);
                ask = true;
            }
        }
        if (ask) {
            std::lock_guard<std::mutex> l(g_make_mx);
            g_maker(k, type);
        }
        i = find(k, type);
    }
    const uint32_t h = i >= 0 ? kFirst + static_cast<uint32_t>(i) : 0;
    std::memcpy(out, &h, 4);
    if (i < 0) {
        static std::atomic<int> said{0};
        if (said.fetch_add(1) < 20)
            FK_LOG(fklog::kWarn, "own resources: the game asked for %s type %08x part %u: FlameKit has none", emf::guid_to_text(k).c_str(), type, part);
    }
    return true;
}

bool resolve(uint32_t handle, void* out) {
    if (handle < kFirst || !out) return false;
    const size_t i = handle - kFirst;
    auto* o = static_cast<uint64_t*>(out);
    o[0] = o[1] = o[2] = 0;
    if (i >= g_n.load()) return true;
    const Blob* b = g_res[i].blob.load();
    if (!b) return true;
    o[0] = reinterpret_cast<uint64_t>(b->data);
    o[1] = b->size;
    const uint32_t flags[2] = {0, 1};  // (as the game's resolve)
    std::memcpy(&o[2], flags, 8);
    return true;
}

}  // namespace fkres
