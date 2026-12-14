// fk_cube_template.cpp (0.15.697, 2026-12-13; owner 16:22 "why can't you just make your own cube area instead of
// copying from the game?", 16:29 "yes go ahead"): FLAMEKIT'S OWN FLYING CUBE, an entity template of FlameKit's.
//
// What was found (HANDOFF 2026-12-13): a moving platform (keen::ecs::MovingPlatform) carries what stands on it and moves
// smoothly in every player's game; with VoxelModelResourceComponent + VoxelModelVolatile given at the spawn it is drawn
// as a real building block (owner 16:14, a screenshot). But the game's 2 m platform (Collider_Prototype_MovingPlatform_2m,
// b3af71d1-...) is a brass lattice plate: its model shows under the block, and its solid shape is one box of half size
// 1 x 0.15 x 1 m at y -0.15 (a plate): you walk through the block (owner 16:18). The solid shape is part of the
// template (a blob in its ColliderResourceComponent): a spawn cannot change it, and no movable game template has a 2 m
// box.
//
// How the game keeps its templates (0.15.695/696 probes, both games): as a world loads, one function (kTplLoadAll:
// client 0x1409d2910, server 0x14066b8a0) takes the list of every TemplateResource, looks each up and resolves it and
// hands it to the add-a-template function (kTplAdd: client 0x1409d1ed0, server 0x14066ae60: (world + 0xe195c0, the
// template's data, its 32-byte key {GUID, type 0x39768775, part 0, ...}, 0)). Nothing is looked up at a spawn or when a
// spawned entity reaches a player's game: both use this list. So FlameKit adds its cube to the list, right after the
// game's, in the server AND in every player's game with FlameKit (a game without FlameKit does not know it: never
// spawn it on a server open to players without FlameKit, map_memory.txt "game").
//
// FlameKit's cube (template GUID a9789d6e-e8d5-428b-a001-63460855e254) = a copy of the 2 m platform's template data
// with:
//   - its box: half size 1 x 1 x 1 m, its centre at (0, 1, 0): the model stands on the entity's place (0.15.697-701:
//     (1, 1, 1), where the voxel drawing was, from the place towards +x, +y, +z);
//   - (0.15.700) its model: a game box model instead of the brass lattice (0.15.697-699 took the model's three components
//     out; a spawn that gave them back was refused, 18:02: "spawn_ex refused"; the voxel drawing's textures slide);
//   - the rest as the game's: MovingPlatform, its colliders' setup, DoNotSave, InertialFrame, ...
// The block's look (VoxelModelResourceComponent, VoxelModelVolatile) is still given at each spawn (features/fly_test.lua),
// as its material is chosen there.
//
// (0.15.698) 0.15.697's cube was in the world's list but its spawns were refused ("spawn_ex refused: the game created no
// entity", 17:13:35): a spawn takes the template's data by GUID from the RESOURCE SYSTEM (server 0x1406278c0 calls
// 0x1405f7590, the template holder: (holder {system +0, data +8, size +0x10, handle +0x18}, system, GUID); client
// 0x14095ea60), where FlameKit's GUID is unknown. So the holder is hooked too (kTplHolder, both games): for FlameKit's
// GUID it is filled as for the 2 m platform (its resource, handle and release as the game's) and its data is then
// FlameKit's copy (the same size; only when the platform's data is the one the copy was made from). The entity keeps
// FlameKit's GUID.
//
// Template data layout (1313305; tools/gamedata/tpl_scan.py, mpcoll.py): +0 the name {int32 offset from +0, length};
// +16 the components {int32 offset from +16, count}; each component 12 B {type hash, int32 offset of its data from
// the entry's +4, size}, in name order. ColliderResourceComponent (0e420682) = BlobArray<ColliderResourceData 56 B>
// {int32 offset from itself, count}; ColliderResourceData +0 dataArray = BlobArray<BlobVariant 12 B {type hash, int32
// offset from the variant's +4, size}>; BoxColliderData (88154c34): offset float3 +0x8, halfSize float3 +0x50.

#include <windows.h>
#include <malloc.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "emf/emf.hpp"
#include "fk_log.hpp"
#include "fk_sig.hpp"
#include "fk_status.hpp"

bool fk_blocks_platform_template(int which, const uint8_t** data, uint64_t* size);  // custom_blocks.cpp

namespace {

constexpr uint32_t kTypeTemplate = 0x39768775u;
constexpr uint32_t kColliderRes = 0x0e420682u, kBox = 0x88154c34u;
constexpr uint32_t kModelResource = 0x192b2ed8u;
// a9789d6e-e8d5-428b-a001-63460855e254, the game's GUID layout (its first three groups little-endian)
constexpr uint8_t kCubeGuid[16] = {0x6e, 0x9d, 0x78, 0xa9, 0xd5, 0xe8, 0x8b, 0x42, 0xa0, 0x01, 0x63, 0x46, 0x08, 0x55, 0xe2, 0x54};

using LoadAllFn = bool (*)(void* world);
using AddFn = void (*)(void* list, const void* data, const void* key, uint8_t flag);
LoadAllFn g_load_all = nullptr;
using HolderFn = void* (*)(void* holder, void* system, const uint8_t* guid);
HolderFn g_holder = nullptr;
// b3af71d1-1b95-4b80-b65f-ed35ba3d6645 (Collider_Prototype_MovingPlatform_2m), the game's layout
constexpr uint8_t kPlatform2m[16] = {0xd1, 0x71, 0xaf, 0xb3, 0x95, 0x1b, 0x80, 0x4b, 0xb6, 0x5f, 0xed, 0x35, 0xba, 0x3d, 0x66, 0x45};
std::atomic<uint8_t*> g_cube_now{nullptr};  // the copy of this world's load
std::atomic<const uint8_t*> g_cube_src{nullptr};  // the 2 m platform's data it was copied from
AddFn g_add = nullptr;
int g_list_off = 0;  // the template list's place in the world (kTplAdd's capture: 0xe195c0 in 1313305)

std::mutex g_mx;
std::vector<uint8_t*> g_copies;  // every copy made (each world load makes one; never freed: a list may still use it)

template <typename T>
T rd(const uint8_t* p) {
    T v;
    std::memcpy(&v, p, sizeof v);
    return v;
}
template <typename T>
void wr(uint8_t* p, T v) {
    std::memcpy(p, &v, sizeof v);
}

// (0.15.702) the model FlameKit's cube shows: Prop_HugeCairn_Column_Block's (3eabe05b-36ce-403c-91f2-4d8aa20d85f1, a
// 2 m stone block; its prop's box: half 1, 1, 1 at (0, 1, 0), so the model stands on the entity's place, centred).
// 0.15.700 had Prop_Collision_1x1x1's (7d903b36): owner 18:16/18:23 screenshots: a red X (an editor marker); a spawn's
// own ModelResource changes nothing (the template's model is drawn).
constexpr uint8_t kCubeModel[16] = {0x5b, 0xe0, 0xab, 0x3e, 0xce, 0x36, 0x3c, 0x40, 0x91, 0xf2, 0x4d, 0x8a, 0xa2, 0x0d, 0x85, 0xf1};
// The copy: the box made a 2 m cube, its model a game box model. "" or why it could not be made.
std::string make_cube(const uint8_t* src, uint64_t size, uint8_t** out) {
    if (size < 64 || size > (1u << 20)) return "its size is unexpected (" + std::to_string(size) + " bytes)";
    auto* t = static_cast<uint8_t*>(_aligned_malloc(static_cast<size_t>(size), 16));
    if (!t) return "no memory";
    std::memcpy(t, src, static_cast<size_t>(size));
    auto inside = [&](int64_t at, int64_t n) { return at >= 0 && n >= 0 && at + n <= static_cast<int64_t>(size); };
    const int64_t base = 16 + static_cast<int64_t>(rd<int32_t>(t + 16));
    const uint32_t count = rd<uint32_t>(t + 20);
    if (count == 0 || count > 400 || !inside(base, static_cast<int64_t>(count) * 12)) {
        _aligned_free(t);
        return "its component list is not as expected";
    }
    // the box
    bool box = false;
    for (uint32_t k = 0; k < count && !box; ++k) {
        const int64_t e = base + k * 12;
        if (rd<uint32_t>(t + e) != kColliderRes) continue;
        const int64_t at = e + 4 + rd<int32_t>(t + e + 4);
        if (!inside(at, 8)) break;
        const int64_t arr = at + rd<int32_t>(t + at);
        if (rd<uint32_t>(t + at + 4) != 1 || !inside(arr, 56)) break;
        const int64_t va = arr + rd<int32_t>(t + arr);
        if (rd<uint32_t>(t + arr + 4) != 1 || !inside(va, 12)) break;
        const int64_t cd = va + 4 + rd<int32_t>(t + va + 4);
        if (rd<uint32_t>(t + va) != kBox || !inside(cd, 0x5c)) break;
        const float hx = rd<float>(t + cd + 0x50), hy = rd<float>(t + cd + 0x54), hz = rd<float>(t + cd + 0x58);
        if (std::fabs(hx - 1.0f) > 0.01f || std::fabs(hy - 0.15f) > 0.01f || std::fabs(hz - 1.0f) > 0.01f) break;
        for (int i = 0; i < 3; ++i) {
            wr<float>(t + cd + 0x08 + i * 4, i == 1 ? 1.0f : 0.0f);  // (0.15.702) the centre: 1 m up, as the model stands
            wr<float>(t + cd + 0x50 + i * 4, 1.0f);                   // half size: 2 m
        }
        box = true;
    }
    if (!box) {
        _aligned_free(t);
        return "its box is not the 2 m platform's (1 x 0.15 x 1 m, one box)";
    }
    // its model
    bool model = false;
    for (uint32_t k = 0; k < count; ++k) {
        const int64_t e = base + k * 12;
        if (rd<uint32_t>(t + e) != kModelResource) continue;
        const int64_t at = e + 4 + rd<int32_t>(t + e + 4);
        if (rd<uint32_t>(t + e + 8) != 16 || !inside(at, 16)) break;
        std::memcpy(t + at, kCubeModel, 16);
        model = true;
    }
    if (!model) {
        _aligned_free(t);
        return "it has no ModelResource as expected";
    }
    *out = t;
    return "";
}

bool load_all_detour(void* world) {
    const bool r = g_load_all(world);
    if (!world || !g_add) return r;
    const uint8_t* src = nullptr;
    uint64_t size = 0;
    if (!fk_blocks_platform_template(0, &src, &size)) {
        FK_LOG(fklog::kWarn, "cube template: the 2 m platform's template was not seen in this load: FlameKit's cube not added");
        fkstat::set("Flying cube", false, "the 2 m platform's template not seen");
        return r;
    }
    uint8_t* cube = nullptr;
    const std::string why = make_cube(src, size, &cube);
    if (!why.empty()) {
        FK_LOG(fklog::kWarn, "cube template: FlameKit's cube NOT added: the 2 m platform's template: %s", why.c_str());
        fkstat::set("Flying cube", false, why);
        return r;
    }
    {
        std::lock_guard<std::mutex> l(g_mx);
        g_copies.push_back(cube);
    }
    g_cube_src = src;
    g_cube_now = cube;
    alignas(16) uint8_t key[32] = {};
    std::memcpy(key, kCubeGuid, 16);
    std::memcpy(key + 16, &kTypeTemplate, 4);
    g_add(static_cast<uint8_t*>(world) + g_list_off, cube, key, 0);
    FK_LOG(fklog::kInfo, "cube template: FlameKit's cube (a9789d6e-e8d5-428b-a001-63460855e254) added to the world's templates "
                         "(a copy of the 2 m platform's %llu bytes: a 2 m box, the cairn block's model)", static_cast<unsigned long long>(size));
    fkstat::set("Flying cube", true, "in the world's templates");
    return r;
}

// (0.15.698) the template holder: FlameKit's GUID gets the 2 m platform's resource with FlameKit's data
void* holder_detour(void* holder, void* system, const uint8_t* guid) {
    if (!guid || std::memcmp(guid, kCubeGuid, 16) != 0) return g_holder(holder, system, guid);
    alignas(16) uint8_t k[16];
    std::memcpy(k, kPlatform2m, 16);
    void* r = g_holder(holder, system, k);
    uint8_t* cube = g_cube_now.load();
    auto* h = static_cast<uint8_t*>(holder);
    void* data = nullptr;
    if (h) std::memcpy(&data, h + 8, 8);
    const bool ours = h && data && cube && data == g_cube_src.load();  // the same resource as at the load: same layout
    if (ours) std::memcpy(h + 8, &cube, 8);
    static std::atomic<int> said{0};
    if (said.fetch_add(1) < 20)
        FK_LOG(ours ? fklog::kInfo : fklog::kWarn, "cube template: FlameKit's cube asked for: %s", ours ? "its own data given" :
               (!cube ? "no copy made yet (the game's 2 m platform given)" : "the 2 m platform's data not as at the load (the platform given)"));
    return r;
}

}  // namespace

// Hooks the world load's template list (both games). False when a signature is missing (the cube is then not there:
// fly_test falls back to the game's 2 m platform).
bool fk_cube_template_load() {
    g_list_off = static_cast<int>(sig::cap(sig::kTplAdd, 0));
    g_add = reinterpret_cast<AddFn>(sig::addr(sig::kTplAdd));
    const bool ok = g_add && g_list_off > 0 &&
                    sig::hook(sig::kTplLoadAll, reinterpret_cast<void*>(&load_all_detour), reinterpret_cast<void**>(&g_load_all));
    sig::note_used(sig::kTplAdd, ok);
    const bool hk = ok && sig::hook(sig::kTplHolder, reinterpret_cast<void*>(&holder_detour), reinterpret_cast<void**>(&g_holder));
    FK_LOG(hk ? fklog::kInfo : fklog::kWarn, "cube template: template holder hook %s", hk ? "on" : "NOT on (FlameKit's cube cannot be spawned)");
    FK_LOG(ok ? fklog::kInfo : fklog::kWarn, "cube template: world load hook %s (template list at world +0x%x)", ok ? "on" : "NOT on",
           static_cast<unsigned>(g_list_off));
    fkstat::set("Flying cube", false, ok ? "waiting for a world" : std::string(fkstat::kNotFound));
    return ok;
}
