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
// (0.15.698-702) 0.15.697's cube was in the world's list but its spawns were refused ("spawn_ex refused: the game
// created no entity", 17:13:35): a spawn takes the template's data by GUID from the RESOURCE SYSTEM (server 0x1406278c0
// calls 0x1405f7590, the template holder; client 0x14095ea60), where FlameKit's GUID was unknown; the holder was hooked
// (kTplHolder). (0.15.703) Replaced: FlameKit's templates are FlameKit's own resources (fk_resources.cpp), which the
// holder finds like the game's. Each world load gives them their new data.
//
// (0.15.703, owner 18:39 "full block textures, but why cant you just use graphics in the game already?", 18:40 "ok")
// THE CUBE LOOKS: one template per building material number (128-254), each drawn with its own model: a copy of the
// cairn block's model (3eabe05b) whose material is a copy of the cairn's material (5357c3e0, effect 1: albedo BC7 at data
// +20, normal at +28, material map at +44) with the building material's own side face albedo and normal (the very
// textures the game draws the block with, from its drawing table: fk_blocks_side_textures). The material map (roughness,
// metal) stays the marble's. A model or material is made when a player's game first asks for it (fk_resources.cpp's
// maker); a server never draws, so it only has the templates. GUIDs (FlameKit's family a9789d6e-e8d5-428b-a001-, then
// {kind, 0, 0, 0, 0, material}): template 01, model 02, material 03, e.g. material 213's template
// a9789d6e-e8d5-428b-a001-0100000000d5. Nothing a material's look needs is given at the spawn any more.
// (0.15.704, owner 19:15 / 19:16 screenshots of 703: the block textures show, but the cairn model's moulded rims stay
// and its sides' textures run sideways; owner 19:20 "go ahead" on a plain box model) The looks' model is now the game's
// own plain box, vfx_placeholder_model_box_1m (c7b1ef26-74b0-4d4a-8010-5141f398fec0: 1 m, centred on its place;
// bounding sphere (0, 0, 0) r 0.867; one effect-1 material, vfx_placeholder_model_material 03af999e), its material
// reference made the look's and its entry's effect and flags the look material's. Each material has two sizes (owner
// 18:00 "I'd want to build in small as 1 m cubes as well"): ...-01 00 000000 <m> the 2 m cube (ScaleComponent 2: the
// model drawn 2 m), ...-01 01 000000 <m> the 1 m cube (0.15.705: ...-01 02 000000 <m> the 0.5 m cube, ScaleComponent
// 0.5, owner 19:34 "blue highlight shows .5 m": the game's smallest block); all centred on their place, their boxes half 0.5 at (0, 0, 0)
// (the 2 m one's box is scaled with the entity if the game scales colliders by ScaleComponent: to be seen in the game).
// The looks' material is a copy of the box's own material (vfx_placeholder_model_material: 64 px albedo, normal and
// material map) with the block's side albedo and normal, named FlameKit_cube_look_<material>.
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
#include "fk_resources.hpp"
#include "fk_sig.hpp"
#include "fk_status.hpp"
#include "game_layout.hpp"

bool fk_blocks_platform_template(int which, const uint8_t** data, uint64_t* size);  // custom_blocks.cpp
bool fk_blocks_side_textures(uint32_t material, const uint8_t** table, size_t* table_size, size_t* albedo, size_t* normal,
                             std::string* why);  // custom_blocks.cpp

namespace {

constexpr uint32_t kTypeTemplate = 0x39768775u, kTypeModel = 0x177394c7u, kTypeMaterial = 0xaee1894bu;
constexpr uint32_t kColliderRes = 0x0e420682u, kBox = 0x88154c34u;
constexpr uint32_t kModelResource = 0x192b2ed8u, kScale = 0x2a0c9602u;
// a9789d6e-e8d5-428b-a001-63460855e254, the game's GUID layout (its first three groups little-endian)
constexpr uint8_t kCubeGuid[16] = {0x6e, 0x9d, 0x78, 0xa9, 0xd5, 0xe8, 0x8b, 0x42, 0xa0, 0x01, 0x63, 0x46, 0x08, 0x55, 0xe2, 0x54};
// the cube looks' GUIDs: FlameKit's family, then {kind, size (templates: 0 the 2 m cube, 1 the 1 m one), 0, 0, 0,
// material}
enum Kind : uint8_t { kLookTemplate = 1, kLookModel = 2, kLookMaterial = 3, kPreview = 4 };
constexpr uint32_t kFirstLook = 128, kLastLook = 254;
void look_guid(uint8_t* g, Kind kind, uint32_t material, uint8_t size_ix = 0) {  // size_ix: kLookShape's
    std::memcpy(g, fkres::kFamily, 10);
    std::memset(g + 10, 0, 6);
    g[10] = kind;
    g[11] = size_ix;
    g[15] = static_cast<uint8_t>(material);
}

using LoadAllFn = bool (*)(void* world);
using AddFn = void (*)(void* list, const void* data, const void* key, uint8_t flag);
LoadAllFn g_load_all = nullptr;
AddFn g_add = nullptr;
int g_list_off = 0;  // the template list's place in the world (kTplAdd's capture: 0xe195c0 in 1313305)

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
// its material: env_cairn_huge_Column_Marble (5357c3e0-de97-4041-a946-5c7831b11a87)
constexpr uint8_t kCubeMaterial[16] = {0xe0, 0xc3, 0x57, 0x53, 0x97, 0xde, 0x41, 0x40, 0xa9, 0x46, 0x5c, 0x78, 0x31, 0xb1, 0x1a, 0x87};
constexpr uint32_t kAlbedoAt = 20, kNormalAt = 28;  // the material's images by their data offset
// (0.15.704) the looks' model: vfx_placeholder_model_box_1m (c7b1ef26-74b0-4d4a-8010-5141f398fec0) and its material
// vfx_placeholder_model_material (03af999e-1027-4b72-8f90-25d4efc160b5)
constexpr uint8_t kBoxModel[16] = {0x26, 0xef, 0xb1, 0xc7, 0xb0, 0x74, 0x4a, 0x4d, 0x80, 0x10, 0x51, 0x41, 0xf3, 0x98, 0xfe, 0xc0};
constexpr uint8_t kBoxMaterial[16] = {0x9e, 0x99, 0xaf, 0x03, 0x27, 0x10, 0x72, 0x4b, 0x8f, 0x90, 0x25, 0xd4, 0xef, 0xc1, 0x60, 0xb5};
// A cube's shape: its box (half size, centre height) and its ScaleComponent
struct Shape {
    float half, centre_y, scale;
};
constexpr Shape kCairnShape{1.0f, 1.0f, 1.0f};   // FlameKit's cube: the cairn model stands on its place
constexpr Shape kLook2m{0.5f, 0.0f, 2.0f};       // the 1 m box model drawn twice the size, centred
constexpr Shape kLook1m{0.5f, 0.0f, 1.0f};
constexpr Shape kLookHalf{0.5f, 0.0f, 0.5f};  // (0.15.705, owner 19:34: the game's build highlight is 0.5 m)
constexpr Shape kLookShape[3] = {kLook2m, kLook1m, kLookHalf};  // a look template's GUID byte 11 (its size)
constexpr uint32_t kLookSizes = 3;
// (0.15.715, the ship building's see-through preview, owner 21:04) the game's build cursor outline of a 1 m block
// (vfx_ui_build_block_cursor_outline_1x1x1_other_player, model 79205278-1feb-49d2-8bac-687bae8de8c9: an outline cube,
// bounding sphere (0, 0, 0) r 0.914), drawn 2 m, 1 m and 0.5 m like the looks; its box next to nothing (half 1 mm: a
// preview stops nobody). Templates a9789d6e-e8d5-428b-a001-04<size>00000000.
constexpr uint8_t kOutlineModel[16] = {0x78, 0x52, 0x20, 0x79, 0xeb, 0x1f, 0xd2, 0x49, 0x8b, 0xac, 0x68, 0x7b, 0xae, 0x8d, 0xe8, 0xc9};
constexpr Shape kPreviewShape[3] = {{0.001f, 0.0f, 2.0f}, {0.001f, 0.0f, 1.0f}, {0.001f, 0.0f, 0.5f}};

// The copy: the box and scale made the shape's, its model `model`. "" or why it could not be made.
std::string make_cube(const uint8_t* src, uint64_t size, const uint8_t* model, const Shape& shape, uint8_t** out) {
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
            wr<float>(t + cd + 0x08 + i * 4, i == 1 ? shape.centre_y : 0.0f);  // (0.15.702) the centre: where the model is
            wr<float>(t + cd + 0x50 + i * 4, shape.half);
        }
        box = true;
    }
    if (!box) {
        _aligned_free(t);
        return "its box is not the 2 m platform's (1 x 0.15 x 1 m, one box)";
    }
    // its model
    bool has_model = false;
    for (uint32_t k = 0; k < count; ++k) {
        const int64_t e = base + k * 12;
        if (rd<uint32_t>(t + e) != kModelResource) continue;
        const int64_t at = e + 4 + rd<int32_t>(t + e + 4);
        if (rd<uint32_t>(t + e + 8) != 16 || !inside(at, 16)) break;
        std::memcpy(t + at, model, 16);
        has_model = true;
    }
    if (!has_model) {
        _aligned_free(t);
        return "it has no ModelResource as expected";
    }
    // (0.15.704) its scale
    bool scaled = false;
    for (uint32_t k = 0; k < count; ++k) {
        const int64_t e = base + k * 12;
        if (rd<uint32_t>(t + e) != kScale) continue;
        const int64_t at = e + 4 + rd<int32_t>(t + e + 4);
        if (rd<uint32_t>(t + e + 8) != 4 || !inside(at, 4) || std::fabs(rd<float>(t + at) - 1.0f) > 1e-6f) break;
        wr<float>(t + at, shape.scale);
        scaled = true;
    }
    if (!scaled) {
        _aligned_free(t);
        return "it has no ScaleComponent of 1 as expected";
    }
    *out = t;
    return "";
}

// A look's model: the game's 1 m box with the look's material (its RenderModelMaterial {material +0, renderEffectId
// +16, materialFlags +17} given the look material's effect and flags: its base material's). "" or why not.
std::string make_model(uint32_t material, const uint8_t* guid) {
    const uint8_t* src = nullptr;
    uint64_t size = 0;
    if (!fkres::game_data(kBoxModel, kTypeModel, &src, &size)) return "the game's 1 m box model was not found";
    if (size < 32 || size > 65536) return "the 1 m box model has an unexpected size (" + std::to_string(size) + " bytes)";
    const uint8_t* cm = nullptr;
    uint64_t cs = 0;
    if (!fkres::game_data(kBoxMaterial, kTypeMaterial, &cm, &cs) || cs < 2) return "the 1 m box's material was not found";
    int64_t at = -1;
    int found = 0;
    for (uint64_t i = 0; i + 18 <= size; ++i)
        if (std::memcmp(src + i, kBoxMaterial, 16) == 0) {
            at = static_cast<int64_t>(i);
            ++found;
        }
    if (found != 1) return "the 1 m box model names its material " + std::to_string(found) + " times (1 expected)";
    auto* m = static_cast<uint8_t*>(_aligned_malloc(static_cast<size_t>(size), 16));
    if (!m) return "no memory";
    std::memcpy(m, src, static_cast<size_t>(size));
    look_guid(m + at, kLookMaterial, material);
    m[at + 16] = cm[0];  // effect
    m[at + 17] = cm[1];  // flags
    fkres::put(guid, kTypeModel, m, size);
    return "";
}

// A look's material: the 1 m box's own (vfx_placeholder_model_material, 0.15.703: the cairn's) with the building
// material's side albedo and normal, and its own debug name "FlameKit_cube_look_<material>". (0.15.704, owner 19:32
// screenshot: the cairn's material map gave every face the same dark notches; and the 2 m Fired Brick cube's top
// showed the cairn's marble: every look then had the cairn's name.) "" or why not.
std::string make_material(uint32_t material, const uint8_t* guid) {
    const uint8_t* tbl = nullptr;
    size_t tn = 0, rec[2] = {0, 0};
    std::string why;
    if (!fk_blocks_side_textures(material, &tbl, &tn, &rec[0], &rec[1], &why)) return why;
    const uint8_t* src = nullptr;
    uint64_t size = 0;
    if (!fkres::game_data(kBoxMaterial, kTypeMaterial, &src, &size)) return "the 1 m box's material was not found";
    const size_t n = static_cast<size_t>(size);
    auto inside = [](int64_t at, int64_t len, size_t total) { return at >= 0 && len >= 0 && at + len <= static_cast<int64_t>(total); };
    // RenderMaterialResource: images BlobArray<RenderMaterialImage 96 B {dataOffset +0, RenderStreamedTexture +8}> at +0x10
    if (n < 0x28 || n > 65536) return "the 1 m box's material has an unexpected size";
    const int64_t ia = 0x10 + int64_t{rd<int32_t>(src + 0x10)};
    const uint32_t in = rd<uint32_t>(src + 0x14);
    if (in == 0 || in > 16 || !inside(ia, int64_t{in} * 96, n)) return "the 1 m box's material's images are not as expected";
    const int tr = gl::L.tex_ranges, tnm = gl::L.tex_name;  // RenderStreamedTexture's mipChainContentRanges, debugName
    if (tr <= 0 || tnm <= 0 || static_cast<uint32_t>(tnm + 8) > gl::L.tex_size || tnm + 8 > 88) return "the texture record's fields are not known";
    int64_t img[2] = {-1, -1};
    for (uint32_t k = 0; k < in; ++k) {
        const uint32_t d = rd<uint32_t>(src + ia + k * 96);
        if (d == kAlbedoAt) img[0] = ia + k * 96;
        if (d == kNormalAt) img[1] = ia + k * 96;
    }
    if (img[0] < 0 || img[1] < 0) return "the 1 m box's material has no albedo or no normal image where expected";
    // the records' ranges and names, appended after the copy
    size_t extra = 0;
    uint32_t rc[2], nl[2];
    int64_t rp[2], np[2];
    for (int k = 0; k < 2; ++k) {
        const uint8_t* r = tbl + rec[k];
        if (r[5] != src[img[k] + 8 + 5])
            return std::string("its side ") + (k ? "normal" : "albedo") + " texture's format (" + std::to_string(r[5]) + ") is not the 1 m box's (" +
                   std::to_string(src[img[k] + 8 + 5]) + ")";
        rp[k] = static_cast<int64_t>(rec[k]) + tr + rd<int32_t>(r + tr);
        rc[k] = rd<uint32_t>(r + tr + 4);
        np[k] = static_cast<int64_t>(rec[k]) + tnm + rd<int32_t>(r + tnm);
        nl[k] = rd<uint32_t>(r + tnm + 4);
        if (rc[k] > 64 || nl[k] > 512 || !inside(rp[k], int64_t{rc[k]} * 8, tn) || !inside(np[k], nl[k], tn))
            return "its side textures' records are not as expected";
        extra += (rc[k] * 8 + 7) / 8 * 8 + (nl[k] + 1 + 7) / 8 * 8;
    }
    const std::string name = "FlameKit_cube_look_" + std::to_string(material);
    extra += (name.size() + 1 + 7) / 8 * 8;
    const size_t total = (n + 7) / 8 * 8 + extra;
    auto* m = static_cast<uint8_t*>(_aligned_malloc(total, 16));
    if (!m) return "no memory";
    std::memset(m, 0, total);
    std::memcpy(m, src, n);
    size_t at = (n + 7) / 8 * 8;
    for (int k = 0; k < 2; ++k) {
        uint8_t* t = m + img[k] + 8;
        std::memcpy(t, tbl + rec[k], static_cast<size_t>(tr));  // width .. mipTailContent
        std::memcpy(m + at, tbl + rp[k], rc[k] * 8);
        wr<int32_t>(t + tr, static_cast<int32_t>(static_cast<int64_t>(at) - (img[k] + 8 + tr)));
        wr<uint32_t>(t + tr + 4, rc[k]);
        at += (rc[k] * 8 + 7) / 8 * 8;
        std::memcpy(m + at, tbl + np[k], nl[k]);
        wr<int32_t>(t + tnm, static_cast<int32_t>(static_cast<int64_t>(at) - (img[k] + 8 + tnm)));
        wr<uint32_t>(t + tnm + 4, nl[k]);
        at += (nl[k] + 1 + 7) / 8 * 8;
    }
    std::memcpy(m + at, name.data(), name.size());  // RenderMaterialResource.debugName (+0x20)
    wr<int32_t>(m + 0x20, static_cast<int32_t>(at) - 0x20);
    wr<uint32_t>(m + 0x24, static_cast<uint32_t>(name.size()));
    fkres::put(guid, kTypeMaterial, m, total);
    return "";
}

// fk_resources.cpp asks for a key of FlameKit's family it has nothing for: a cube look's model or material
void maker(const uint8_t* guid, uint32_t type) {
    const bool look = guid[11] == 0 && guid[12] == 0 && guid[13] == 0 && guid[14] == 0 && guid[15] >= kFirstLook && guid[15] <= kLastLook;
    const uint32_t material = guid[15];
    std::string why = "it is not one of FlameKit's";
    const char* what = "resource";
    if (look && guid[10] == kLookModel && type == kTypeModel) {
        what = "model";
        why = make_model(material, guid);
    } else if (look && guid[10] == kLookMaterial && type == kTypeMaterial) {
        what = "material";
        why = make_material(material, guid);
    }
    if (why.empty()) FK_LOG(fklog::kInfo, "cube looks: material %u's %s made (%s)", material, what, emf::guid_to_text(guid).c_str());
    else FK_LOG(fklog::kWarn, "cube looks: %s %s (type %08x) NOT made: %s", what, emf::guid_to_text(guid).c_str(), type, why.c_str());
}

bool load_all_detour(void* world) {
    const bool r = g_load_all(world);
    if (!world || !g_add) return r;
    const uint8_t* src = nullptr;
    uint64_t size = 0;
    if (!fk_blocks_platform_template(0, &src, &size)) {
        FK_LOG(fklog::kWarn, "cube template: the 2 m platform's template was not seen in this load: FlameKit's cubes not added");
        fkstat::set("Flying cube", false, "the 2 m platform's template not seen");
        return r;
    }
    // FlameKit's cube (the cairn block's look) and per building material a 2 m and a 1 m cube
    int added = 0;
    std::string why;
    for (uint32_t k = 0; k < 1 + kLookSizes * (kLastLook + 1 - kFirstLook); ++k) {
        const uint32_t m = k ? kFirstLook + (k - 1) / kLookSizes : 0;
        const uint8_t size_ix = k ? static_cast<uint8_t>((k - 1) % kLookSizes) : 0;
        alignas(16) uint8_t g[16], model[16];
        if (!k) {
            std::memcpy(g, kCubeGuid, 16);
            std::memcpy(model, kCubeModel, 16);
        } else {
            look_guid(g, kLookTemplate, m, size_ix);
            look_guid(model, kLookModel, m);
        }
        uint8_t* cube = nullptr;
        why = make_cube(src, size, model, !k ? kCairnShape : kLookShape[size_ix], &cube);
        if (!why.empty()) break;
        fkres::put(g, kTypeTemplate, cube, size);
        alignas(16) uint8_t key[32] = {};
        std::memcpy(key, g, 16);
        std::memcpy(key + 16, &kTypeTemplate, 4);
        g_add(static_cast<uint8_t*>(world) + g_list_off, cube, key, 0);
        ++added;
    }
    for (uint8_t sz = 0; sz < kLookSizes && why.empty(); ++sz) {  // (0.15.715) the ship building's previews
        alignas(16) uint8_t g[16];
        look_guid(g, kPreview, 0, sz);
        uint8_t* cube = nullptr;
        why = make_cube(src, size, kOutlineModel, kPreviewShape[sz], &cube);
        if (!why.empty()) break;
        fkres::put(g, kTypeTemplate, cube, size);
        alignas(16) uint8_t key[32] = {};
        std::memcpy(key, g, 16);
        std::memcpy(key + 16, &kTypeTemplate, 4);
        g_add(static_cast<uint8_t*>(world) + g_list_off, cube, key, 0);
    }
    if (!why.empty()) {
        FK_LOG(fklog::kWarn, "cube template: FlameKit's cubes NOT added: the 2 m platform's template: %s", why.c_str());
        fkstat::set("Flying cube", false, why);
        return r;
    }
    FK_LOG(fklog::kInfo, "cube template: FlameKit's cube (a9789d6e-e8d5-428b-a001-63460855e254) and its %d looks (a9789d6e-e8d5-428b-a001-01<size 00 2 m, 01 1 m, 02 0.5 m>000000<material>, "
                         "2 m, 1 m and 0.5 m) and the 3 previews (a9789d6e-e8d5-428b-a001-04<size>00000000) added to the world's templates (copies of the 2 m platform's %llu bytes)",
           added - 1, static_cast<unsigned long long>(size));
    fkstat::set("Flying cube", true, "in the world's templates");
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
    if (ok) fkres::set_maker(&maker);
    FK_LOG(ok ? fklog::kInfo : fklog::kWarn, "cube template: world load hook %s (template list at world +0x%x)", ok ? "on" : "NOT on",
           static_cast<unsigned>(g_list_off));
    fkstat::set("Flying cube", false, ok ? "waiting for a world" : std::string(fkstat::kNotFound));
    return ok;
}
