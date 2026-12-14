// custom_blocks.cpp: FlameKit's own block items, added in memory while the game runs (0.15.563).
//
// (owner 2026-11-28 16:59 "do it and make sure you fix the risk areas", after "redesign how it works so it doesn't
// break the game") The blocks used to be an EML content mod that rewrote the game's data files; taking it out broke the
// game ("Could not find core resource package"). Now nothing on disk changes: this file adds the items, their names,
// icons, recipes, the build menu entries and the block shapes to the game's own tables in memory, in the server and in
// every player's game. Without FlameKit Native the game simply has no such items. A placed block is stored by its
// voxel material (175, 187: materials the game has and no item places), so a player without FlameKit sees it too.
//
// THE GUIDs BELOW ARE FIXED FOREVER: a save stores items by ItemId = FNV-1a(GUID) and crafted recipes by RecipeId; the
// same GUIDs as the EML version, so the blocks players already have stay theirs.
//
// HOW (game build 1287369; the same code and layouts in enshrouded.exe and enshrouded_server.exe):
//  - Each world builds its registries from the game data in their update functions (one call per step; found by
//    pattern below). This file hooks the four updates and adds its entries right after the game built the tables, in the
//    same call, on the same thread:
//      ItemRegistry (g38_items::ItemRegistry): +0x38 ItemId -> ItemInfo*, +0x140 voxel material id (u8) -> ItemInfo*;
//        ready when +0x320 (loading) is 0 and +0x321 (started) is 1. The new items go in in the very call that finishes
//        loading, so no saved inventory is ever checked without them (the game's validateItemStack would delete a
//        stack of an unknown item: the risk the old notes named).
//      RecipeRegistry: +0x48 RecipeId -> RecipeInfo*, +0xf8 WorkshopId -> {RecipeInfo* [512], u16 count at +0x1000}.
//      VoxelBlueprintMaterialPoolRegistry (the build menu's block list): +0x38 pool id -> VoxelBlueprintMaterialPool*.
//      VoxelBlueprintItemRegistry (each placeable item's shape): +0x38 ItemId -> VoxelBlueprintItem*.
//    Their maps are Keen hash maps: +0x8 bitset, +0x10 capacity (a power of two), +0x28 keys, +0x40 values, +0x50 the
//    count that makes it grow, +0x54 count; u32 keys hash to themselves, u8 keys through a mix; linear probing.
//  - An ItemInfo is a copy of its source block's whole resource (its size from the registry's resource entries,
//    +0xe8 map, entries of 0x30 at +0x128: +0x10 data, +0x18 size), with its own id, GUID, name tag, material and debug
//    name. Recipes, the pool and the shape are copies of the source's entries (offsets inside them are self-relative,
//    so every array they point to is copied along).
//  - In the player's game only: the item names (LocaPoolLookup, EMF's signature), the crafting menu (the FbUiBundle's
//    menu.crafting.recipes tree: the new recipe right after its source's, an array moved next to the bundle), the icons
//    (the UI texture lookup: the City Wall shows Granite's icon; the Red Luminescent Block borrows the icon slot of an
//    item the game no longer uses, and its picture's bytes are swapped for this mod's own as the game reads them from
//    the data file).
// Every table is checked before it is changed (sizes, counts, the source entry where it should be); anything that does
// not check out is left alone and logged ("flamekit blocks" in emf_core.log).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <share.h>
#include <malloc.h>
#include <intrin.h>

#include <algorithm>
#include <map>
#include <array>
#include <utility>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "emf/emf.hpp"
#include "fk_status.hpp"
#include "fk_log.hpp"
#include "block_icons.h"
#include "game_layout.hpp"
#include "fk_resources.hpp"
#include "fk_sig.hpp"
#include "engine_offsets.hpp"
#include "fk_switch.hpp"

extern "C" {
size_t ZSTD_decompress(void* dst, size_t dstCapacity, const void* src, size_t compressedSize);
unsigned ZSTD_isError(size_t code);
}

void write_game_report();  // (the start-up report: near the end)
int fk_list_test_start(std::string* summary);  // list_test.cpp: the list test build only (does nothing in a release)

namespace {
// (2026-12-01) the game data fields FlameKit uses, found by name when FlameKit starts (game_layout.hpp)
const gl::Layout& LY = gl::L;
constexpr const char* kMod = "flamekit blocks";

constexpr int kLastGameBuildingMaterial = 212;  // the game's building materials: 128-212 (2026-11-30)
constexpr uint32_t kIceMaterial = 252;  // (19:05) the Ice Block's own number (255 is not usable: see build_ice_table)
// (2026-11-30 22:32, stage 2) the game's highest building material in this game version (its voxel world table, read
// at start: pick_material_numbers); kLastGameBuildingMaterial is what it was when this was written
int g_last_game = kLastGameBuildingMaterial;
constexpr uint32_t kTypeItemInfo = 0xb5ce8765u, kTypeUiTexture = 0xf9e86997u, kTypeItemRegistry = 0x72ab39b6u,
                   kTypeUiBundle = 0xfef918b8u;

struct Input {
    const char* guid;
    uint32_t count;
};
const Input kRedInputs[] = {{"57f712da-5ad3-4b31-b700-0f5761472b5e", 5},   // Cinder's Cradle Sand (owner 12:34)
                            {"aaaada0e-b056-4950-bead-71abb4a6d82e", 1}};  // Magma Gel
const Input kLavaInputs[] = {{"dea7f8df-4d3c-4577-9744-2a22e34d1ced", 3},  // Cinder Rock (owner 19:11)
                             {"aaaada0e-b056-4950-bead-71abb4a6d82e", 1}};  // Magma Gel
// (owner 2026-11-29 07:54 "Coal needs just x1 Coal, Obsidian just needs x1 Obsidian, and Amber just needs x1 Amber and
// each makes x10 for now"; the amount is the pattern recipe's, Cinder Road Stone's 10)
const Input kCoalInputs[] = {{"75475b1e-e17c-449c-8aef-28df15ae5e76", 1}};      // Coal (Material_T5_Coal)
const Input kObsidianInputs[] = {{"c6283555-6ee3-4e53-91ac-280c316968a5", 1}};  // Obsidian (Material_T5_Obsidian)
const Input kAmberInputs[] = {{"25e6f60d-44a2-4a39-82d0-92391a2a995f", 1}};     // Amber (Material_T2_Amber)
// (owner 2026-11-30 12:18 "the recipe to craft it will be just ice of course") the game's Ice (the ground item you dig)
const Input kIceInputs[] = {{"1e063ee2-9707-4e5f-a919-6b50df247453", 1}};  // Ice (Build_TerrainMaterial_T5_Ice)
// (owner 2026-11-30 17:12 "Amethyst Block -- x3 Amethyst makes 100 block": 100 is the Granite source recipe's amount)
const Input kAmethystBlockInputs[] = {{"d8fe3777-ae68-408c-b242-bee90a915731", 3}};  // Material_T5_Amethyst
// (owner 2026-11-30 17:37 "1x Amethyst and 5x Obsidian")
const Input kAmethystObsidianInputs[] = {{"d8fe3777-ae68-408c-b242-bee90a915731", 1}, {"c6283555-6ee3-4e53-91ac-280c316968a5", 5}};  // Amethyst, Obsidian
// (owner 2026-11-30 20:33 "3x Blackmire Stone + 1x Green Vitriol Dust"; the amount is the Granite source recipe's, 100)
const Input kJadeMarbleInputs[] = {{"cb1c819a-fe73-4e5c-afec-fdb505b401f4", 3},   // Blackmire Stone (Build_TerrainMaterial_T2_Stone_Talltree)
                                   {"71de922f-a46d-4979-bb5c-ec5df0ce415b", 1}};  // Green Vitriol Dust (Material_T6_Green_Vitriol_Dust)
// (owner 2026-11-29 10:53 "the recipes for each should just be 1 resource of the item to make 10 of the resource") the
// item digging the material gives (its terrainConfigs terrainItem), 1 for 10 (the pattern recipe's amount); 11:00 "lets
// also add 3 stone to each of the new materials": and 3 Stone (Build_TerrainMaterial_T1_Stone)
const Input kSaltInputs[] = {{"e62ddb3c-9c6f-4cc7-86db-2ba78065912d", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T1_Salt, Stone
const Input kFlintstoneInputs[] = {{"91d3f063-2bcb-4a35-b257-5b930df563db", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T1_Stone_Flint, Stone
const Input kAmethystInputs[] = {{"d8fe3777-ae68-408c-b242-bee90a915731", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T5_Amethyst, Stone
const Input kClayInputs[] = {{"b52db774-a497-455a-9c17-17d8301b6f03", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T2_Clay, Stone
const Input kCopperInputs[] = {{"c29a5ecb-1c7a-4dd5-84fc-2fff8cdf0ada", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T2_Ore_Copper, Stone
const Input kTinInputs[] = {{"767a4256-c082-4a6e-a6e5-129a44058063", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T3_Ore_Tin, Stone
const Input kIronInputs[] = {{"9a58bec9-ed97-4730-a7e6-a6cd5eec0af0", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T4_Ore_Iron, Stone
const Input kSulfurInputs[] = {{"99bb8b93-9959-474f-8d9c-64c10cb1973d", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T4_Sulfur, Stone
const Input kLapislazuliInputs[] = {{"a3888566-0bea-4a9d-911d-cbc039d1a56b", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T4_Lapislazuli, Stone
const Input kSilverInputs[] = {{"29cfa47f-d501-4aa9-8895-2bff58d3eee9", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T5_Silver_Ore, Stone
const Input kGoldInputs[] = {{"68807927-26ec-4791-b6d5-6d09198159be", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T6_Gold_Ore, Stone
const Input kAquamarineInputs[] = {{"a433ccca-7d3c-45d5-9767-5c2a217e1bbc", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T6_Aquamarine, Stone
const Input kDiamondInputs[] = {{"bb539770-cd01-4d69-be46-b15c5ba70594", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T7_Diamond, Stone
// (owner 2026-12-05 "1 diamond and 3 stone to make it?") the Diamond Block: the same items as the Diamond Rock's
const Input kDiamondBlockInputs[] = {{"bb539770-cd01-4d69-be46-b15c5ba70594", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T7_Diamond, Stone
// (owner 2026-12-05 18:11 "x2 plant fiber and x3 wood") the Marijuana Wallpaper
const Input kMarijuanaWallpaperInputs[] = {{"ff00a9f6-fd7e-4933-9c6b-33c36223cd2b", 2},   // Plant Fibre (Material_T1_Plant_Fibre)
                                           {"3f4093ae-75ed-4e5d-bd0b-784ba83b88f5", 3}};  // Wood Logs (Material_T1_Wood_Logs)
// (owner 2026-12-10 09:17 "Recipe: 2x Red Fabric and 5x gold ore") the Victorian Gold Wallpaper
const Input kVictorianWallpaperInputs[] = {{"a8d8c269-d97b-4ff6-8de2-2433828b4abc", 2},   // Red Fabric (Material_T4_Fabric_Red)
                                           {"68807927-26ec-4791-b6d5-6d09198159be", 5}};  // Gold Ore (Material_T6_Gold_Ore)
// (owner 2026-12-10 10:49 "recipe: Blue Fabric x2, gold ore 1x") the Blue Art Deco Wallpaper
const Input kBlueArtDecoInputs[] = {{"91843e0e-ca35-40dc-80ab-2b88291bb6ef", 2},   // Blue Fabric (Material_T4_Blue_Fabric)
                                    {"68807927-26ec-4791-b6d5-6d09198159be", 1}};  // Gold Ore (Material_T6_Gold_Ore)
// (owner 2026-12-10 11:50 "Recipe: x2 Obsidian, x2 Purified Slime") the Ministry Magic Block (Purified Slime is
// Material_T2_Goo: the Toxic Slime, Material_T1_Toxic_Goo, purified at the Ectoplasm Press)
const Input kMinistryMagicInputs[] = {{"c6283555-6ee3-4e53-91ac-280c316968a5", 2},   // Obsidian (Material_T5_Obsidian)
                                      {"de6d3d47-dad3-4b1b-be03-afd9e382c261", 2}};  // Purified Slime (Material_T2_Goo)
// (owner 2026-12-12 12:49 "Celestium Bars x3, Gold Bar x1, Charcoal x3, Lapislazuli x5", at the Workbench) the Music Orb
const Input kMusicOrbInputs[] = {{"a57cc208-0aeb-4033-a535-0ed2f77dc82d", 3},   // Celestium Bar (Material_T7_Celesthium_Bar)
                                 {"4effdf27-6e85-42c9-b946-b5669bb3c816", 1},   // Gold Bar (Material_T6_Gold_Bar)
                                 {"3e08747a-4074-42d2-ba1d-c8a418d46989", 3},   // Charcoal (Material_T1_Charcoal)
                                 {"a3888566-0bea-4a9d-911d-cbc039d1a56b", 5}};  // Lapis Lazuli (Material_T4_Lapislazuli)
// (0.15.715) the Ship Tool: Wood Logs x3, Resin x2 (a torch's kind of ingredients) until the owner names a recipe
const Input kShipToolInputs[] = {{"3f4093ae-75ed-4e5d-bd0b-784ba83b88f5", 3},   // Wood Logs (Material_T1_Wood_Logs)
                                 {"bbb778fa-2ddb-4615-bf82-51d064a83ba4", 2}};  // Resin (Material_T1_Resin)
const Input kCelesthiumInputs[] = {{"cf6e47f3-9e1b-482e-aaf6-3b041d95db5d", 1}, {"8870fa83-04e6-4b5a-ac2a-ea13205ce469", 3}};  // Material_T7_Celesthium_Ore, Stone

struct OwnMaterialGuid;  // (below: kOwnMaterialGuids)
struct Block {
    const char *guid, *name_guid, *recipe_guid, *debug_name, *name, *clone_of, *material_guid;
    uint8_t material;
    const Input* inputs;  // nullptr: the source recipe's inputs
    int input_count;
    int icon;  // its own picture (kIcons, block_icons.h), or -1: the source's icon
    const char* recipe_like;  // the item whose recipe is the pattern (station, time, unlock, amount); nullptr: clone_of
    // parsed at load
    uint8_t g[16], ng[16], rg[16], sg[16], mg[16], in_g[4][16];
    uint32_t id, name_id, recipe_id, src_id, in_id[4], like_id;
    uint32_t src_size;               // the source item's data size (from the game's data index at start; 0 = unknown)
    std::atomic<bool> item_ok{false};  // in an item list: recipes, menu entries and shapes only after that
    std::atomic<const uint8_t*> src_recipe{nullptr};  // the source recipe (the unlock checks below answer with it)
    // (owner 2026-11-29 07:49 "add "Added by FlameKit" to the end of every description under the "Item Info"") its own
    // description (+0x68, a loca tag): the source item's text with that line after it. The GUID is the item's GUID with
    // two bytes changed (no list of GUIDs to keep); the source's description id is read when the item is made.
    uint8_t dg[16]{};
    uint32_t desc_id = 0;
    mutable std::atomic<uint32_t> src_desc_id{0};
    // (2026-11-30 22:02, owner: make FlameKit's materials work as the game expects) a block of its own material number
    // has its own material GUID (kOwnMaterialGuids): in its item (+0x444) and in the voxel world's table, on the server
    // too, so saves name its voxels by that GUID (the game's loader then finds them by GUID: see world_materials).
    // mg stays the material whose resources the game is given for it (Granite's): see own_material_key.
    uint8_t omg[16]{};
    bool has_omg = false;
    // (2026-11-30 22:32, stage 2) the number in kBlocks is only the one it would like (and the one fk_textures.bin
    // names it by); `material` is the one picked at start (pick_material_numbers)
    uint8_t default_material = 0;
    const OwnMaterialGuid* own = nullptr;  // its row in kOwnMaterialGuids
    uint32_t sound_id = 0;                 // (F1) the material feedback id it gets (from its sound material, at start)
    // (2026-12-11, the Juke Box) a placed object, not a block: no material GUID (nullptr) and no material number. It is
    // made like the blocks (its source item copied with its own id, GUID, name, description, recipe and icon) and
    // places what its source places (the source's template); none of the block steps (materials, shapes, build lists,
    // digging, textures) are for it.
    bool prop() const { return material_guid == nullptr; }
};
Block kBlocks[] = {
    {"a15c1573-f6fe-480a-8bc8-36559e160767", "9bc453d8-0c10-4f5a-998d-22af8dff63f7", "7de822f7-cb42-4f34-aab1-966fd06aaffb",
     "Block_T5_Stone_Granite_CityWall_FK", "Granite City Wall", "896ab2d5-58f7-4711-a313-a0b975a9a5a2",
     "a4c745ae-b452-45f0-82f1-e0a23e88072b", 187, nullptr, 0, -1, nullptr, {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"429f63c5-2e8f-4ba0-becd-646edf4cf8aa", "3cde4eb8-1274-4b5a-8ebe-5e1c8b62f306", "660c49b9-cae4-4e06-abcb-726aef0ce322",
     "Block_T1_GlowDirt_Red_FK", "Red Luminescent Block", "40fcec7b-c55b-453d-b5b6-cefd042ddf77",
     "7a195af2-7b5b-4700-8d91-68b97b56307a", 175, kRedInputs, 2, 0, nullptr, {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (owner 18:31 "can we try to add this as a block and see if its the one I'm looking for?") ground material 34 (texture
    // "blaze floorglow", the fire areas' floor, no item in the game): a ground item like the game's dirt and stone, a
    // copy of Ancient Basalt (material 109). Its recipe (owner 19:11: Cinder Rock x3, Magma Gel x1) follows the game's
    // Cinder Road Stone (Build_TerrainMaterial_T7_Road_Stone_5): the same station, unlock and amount (10), listed after it.
    {"e43537fc-6de7-4024-be99-aa9760573c4f", "ef5a74b6-1595-47c5-9854-8cb988acc7e9", "a29c8a6e-4037-402c-8ee1-cac63cc76283",
     "Build_TerrainMaterial_Lava_FK", "Lava Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "51f87868-c6da-471a-b878-0b7d8629a966", 34, kLavaInputs, 2, 1, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (owner 2026-11-29 07:33 "lets start with #6 Coal, #7 Obsidian, #18 Amber", 07:50 "ground materials to start with",
    // 07:55 "digging them to give back the resources like they normally would") ground items like Lava Rock (copies of
    // Ancient Basalt, Cinder Road Stone's recipe pattern); the game's own digging settings of these materials are left
    // alone, so digging gives Coal, Obsidian and Amber as in the wild. Material GUIDs: VoxelWorldResource.materialGuids.
    {"0452e3c8-3a28-4503-91df-7d5397bcac76", "7f81ab1c-a3f3-4f49-9ec7-7898acebc08f", "b51dbdfd-1115-486e-83d7-83b39d73dc02",
     "Build_TerrainMaterial_Coal_FK", "Coal Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "fa03ae6b-2577-0345-b3c1-052b275eac27", 6, kCoalInputs, 1, 2, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"225042bc-de44-4e45-aa7c-3956ae1ff68c", "93b582c6-059d-461b-9fef-c757db470a5c", "43e866d2-446b-4e95-b867-1f51ea686660",
     "Build_TerrainMaterial_Obsidian_FK", "Obsidian Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "2484fd4e-1db1-cc4d-8e73-1fc1c955091c", 7, kObsidianInputs, 1, 3, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"70feb141-de0c-4d6f-9daf-892db0f3321a", "a8ba973a-91e7-4891-a0e2-c2074d885bd6", "4d253bb4-ff4e-4614-80b3-945f67067aea",
     "Build_TerrainMaterial_Amber_FK", "Amber Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "29d666ca-c3ad-45c6-b3ed-64e7d07da990", 18, kAmberInputs, 1, 4, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (owner 2026-11-29 10:53) 14 more ground items the same way (Basalt, #109, asked about: the game's own Ancient
    // Basalt already places it); icons from each material's own texture (kIcons 6 and up)
    {"d911072b-0ede-409d-a424-2d31e100a1e6", "63c71ea8-e341-4123-bf5a-40d7184cfeaf", "c0709ef5-0211-4d86-831c-127a5ca13f5b",
     "Build_TerrainMaterial_Salt_FK", "Salt Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "aaceeb23-6e2f-4d3f-8359-db6cfc205cdb", 17, kSaltInputs, 2, 6, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"50a3fade-0cad-403f-abde-c38a6a5e5281", "66244c1d-8adb-4c2b-8d02-795427c80472", "41216e98-fc5e-4807-acb3-fecf2602c3ea",
     "Build_TerrainMaterial_Flintstone_FK", "Flintstone Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "7a0b1b61-f162-4797-b8d8-4e70a335ccac", 19, kFlintstoneInputs, 2, 7, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"19cf0454-3ed4-4a90-8ea1-d0553d1bcdb9", "95e17e67-6cdf-4b2b-bfdb-b55e63e9615b", "bd56b032-c63c-42b0-8e2b-04c149d57fe8",
     "Build_TerrainMaterial_Amethyst_FK", "Amethyst Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "0335f80f-91eb-4df7-882e-e10be65bcd66", 24, kAmethystInputs, 2, 8, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"7ee9c31c-4a47-4cfd-af66-e2d4bb1b17ec", "ad349c48-7918-4637-8f03-c4e8916f040a", "a8e3159e-5329-4a73-a735-a6f036869491",
     "Build_TerrainMaterial_Clay_FK", "Clay Soil", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "94e00a80-5cd2-473f-b355-e68cd9467608", 25, kClayInputs, 2, 9, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"2307e5f6-78cc-4bfc-91ed-a6853e93d203", "56f24492-92ff-452e-8801-ecd8427344da", "7d70681d-df7f-409a-bd39-7f1ce458a923",
     "Build_TerrainMaterial_Copper_FK", "Copper Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "182736bf-3fa6-49a6-b988-46acd0caae16", 26, kCopperInputs, 2, 10, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"29bb34a1-9332-4897-bc33-2ce8c88d1e73", "4b136178-d254-46d6-9fbf-29b3c8cdd250", "01f97c79-d2f8-4999-a07c-f279efd47c15",
     "Build_TerrainMaterial_Tin_FK", "Tin Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "2d8998f4-f5c1-47d6-8a2a-3bd849c1baaf", 27, kTinInputs, 2, 11, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"289561e8-d472-41a9-b979-2134f145e23e", "edda81d1-cecb-4abd-afdc-e4b5620f7782", "a118c402-d833-46d6-bc88-359db3f501a1",
     "Build_TerrainMaterial_Iron_FK", "Iron Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "54c4ae38-9696-4876-821f-86e4ecf2f6e9", 29, kIronInputs, 2, 12, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"7fc92cc8-5499-4b2d-8686-c7b5050b5d68", "b96302f5-6305-4489-a27c-4d2eb4d4784c", "39ab5791-d626-4182-ba70-93e2cc1e43f2",
     "Build_TerrainMaterial_Sulfur_FK", "Sulfur Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "b7cbafe3-e66a-44ff-86d7-3103f3aa5a9c", 30, kSulfurInputs, 2, 13, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"9c477c37-f0f5-4d0b-a1d5-fb792583e52c", "c0c35c5b-3619-409f-b0dc-beeb5f0b1cbe", "2a510774-c188-4a08-938e-0bea1e96d07a",
     "Build_TerrainMaterial_Lapislazuli_FK", "Lapislazuli Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "34bd0a3e-ca00-4cc8-a6b3-515d2cd08186", 31, kLapislazuliInputs, 2, 14, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"813e6321-d5a9-4008-b075-6466825f28fa", "445ae147-a52d-46c0-a4dd-ab1db94eb14b", "75c63c90-7ddb-458b-bc8c-75c07eaebbb4",
     "Build_TerrainMaterial_Silver_FK", "Silver Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "e6c83196-f450-48c9-bafd-e2e933da1fc5", 63, kSilverInputs, 2, 15, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"1196adf7-e022-4699-8ff9-2601c93291bc", "4b90418b-69d8-4697-9b2b-9537d19264f3", "17d6a6c0-2a94-4071-968d-af80fb2806f3",
     "Build_TerrainMaterial_Gold_FK", "Gold Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "a70ce49f-4fb7-4827-a463-2156323bec8a", 89, kGoldInputs, 2, 16, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"8a276705-77b8-4c9e-a632-4d75aeee67f1", "4194be74-45c3-4ec8-8d8a-07d65e20f989", "6195412a-4e86-4fd9-adf6-5175ee3b2813",
     "Build_TerrainMaterial_Aquamarine_FK", "Aquamarine Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "beb209f0-86e4-4abc-b692-949f99023d52", 96, kAquamarineInputs, 2, 17, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"47efef09-0f37-46f5-a58a-a9259cbeb8e1", "6c573fab-6c92-488b-bddf-5a5a4ed5fd32", "69598d2e-e325-4a49-aa02-84dfc5d4b08b",
     "Build_TerrainMaterial_Diamond_FK", "Diamond Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "3908bdde-3ac3-40e4-b6f3-225a1094bfd1", 113, kDiamondInputs, 2, 18, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    {"df5e9432-55a8-4cc8-bbf6-de04c7fa587f", "a7f4dbd8-c1ad-4e28-826e-6ddc6829562b", "f2577a88-ff8b-4b41-8887-c9bf6f3f6c0a",
     "Build_TerrainMaterial_Celesthium_FK", "Celesthium Rock", "62e33c3d-041f-4435-b58f-de8c58184cbd",
     "4dbf4255-4ca6-409d-9cbc-1c9b3a1ade3e", 115, kCelesthiumInputs, 2, 19, "5eb0a2b8-b0e6-4b0b-b7c9-8c4642bf6f67", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (2026-11-30 18:47, owner "move them to the end": FlameKit's own material numbers are at the top so the game's new
    // ones, which grow up from 212, reach them last: the Amethyst Block 254, the Amethyst Obsidian Block 253, the Ice
    // Block 252 (it was on 255 at 18:47-19:03: no texture, "the graphics are tweaking out": 255 is never a material);
    // they were 213, 214, 215 before)
    // (owner 2026-11-30 12:15 "I would like to add an ice block (not terrain) based off the ice texture in the game",
    // 12:17 "lets try just C first": coldheights ice1 base; 12:35 "I don't want to reuse an existing one") a building
    // block of its own material number 213 (the game's building materials end at 212; see "material 213" below): a copy
    // of the Granite block (T5, the same region); its material definition (sounds, physics) is Granite's (6dbedd17)
    {"c205282b-1500-456c-aedd-cb7d8121dabb", "b652b352-e702-48f7-a5f7-4902ad2738ab", "b684cd25-59a7-4a22-bf1f-f5b6b67ccb9a",
     "Block_T5_Ice_FK", "Ice Block", "896ab2d5-58f7-4711-a313-a0b975a9a5a2",
     "6dbedd17-03b4-4c00-9083-72e3c4b654a4", kIceMaterial, kIceInputs, 1, 20, nullptr, {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (owner 2026-11-30 16:51 "lets try the Amethyst Geode one", 17:12 "Amethyst Block -- x3 Amethyst makes 100 block")
    // a building block of its own material number 214 with a texture FlameKit made (tools/content/fk_textures): see
    // "FlameKit's own textures" below (new entries in the game's content index; drawn like the unused white material,
    // 134, a plain building material). Like the Ice Block a copy of the Granite block (Granite's material definition:
    // sounds, physics).
    {"3280d0d2-1771-4214-b356-5e5e19cfdb53", "c8970c52-bd5d-435e-bdfa-8d337b36468b", "da8c9f25-a7fc-4f68-aebd-08a7dc49bf8c",
     "Block_T5_Amethyst_FK", "Amethyst Block", "896ab2d5-58f7-4711-a313-a0b975a9a5a2",
     "6dbedd17-03b4-4c00-9083-72e3c4b654a4", 254, kAmethystBlockInputs, 1, 21, nullptr, {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (owner 2026-11-30 17:37 "make the Ember Obsidian one, but make the "Ember" part colored like Amethyst... and call it
    // Amethyst Obsidian Block -- 1x Amethyst and 5x Obsidian") material 215: black glass with glowing amethyst cracks,
    // FlameKit's new textures (fk_textures.bin, "new textures"), drawn like the Red Luminescent Block (175, its glow)
    {"0b6a5e7c-3f2d-4a8e-9c41-7d2e5f8a1b36", "5e1c9d42-8a7b-4f63-b2d0-91c4e7a3f528", "c7d4a2e9-6b1f-4e85-a3c7-2f9b8d6e4a10",
     "Block_T5_Amethyst_Obsidian_FK", "Amethyst Obsidian Block", "896ab2d5-58f7-4711-a313-a0b975a9a5a2",
     "6dbedd17-03b4-4c00-9083-72e3c4b654a4", 253, kAmethystObsidianInputs, 2, 22, nullptr, {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (owner 2026-11-30 20:29 "I think a Jade Marble Block would be a good next one to try", 20:33 "Polished, like the
    // Amethyst") material 251: polished jade-green marble, FlameKit's own textures (jade_marble.py), drawn like the
    // unused white material (134) as the Amethyst Block; a copy of the Granite block (its sounds and physics)
    {"e72c11b2-098e-4e5e-9438-e62535125663", "84afa549-7493-4602-8452-15edb29360ca", "d6ab18fc-3510-4d5a-93dd-2e0ff69a748d",
     "Block_T5_Jade_Marble_FK", "Jade Marble Block", "896ab2d5-58f7-4711-a313-a0b975a9a5a2",
     "6dbedd17-03b4-4c00-9083-72e3c4b654a4", 251, kJadeMarbleInputs, 2, 23, nullptr, {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (owner 2026-12-05 "a sparkling diamond block. one that is clean cut shiney and showing flat cut pieces of diamond";
    // after a flat slab, a glitter slab and a bed of small cut diamonds, 15:44 "can we just have clean clear diamond
    // like crystals?", "no gold flake or other dark artifacts"; 16:08 "the same uniform shape? a clean gemstone look?",
    // 16:27 "depth and dimension ... it cannot be flat", 16:45 "they want it to look more like gems... with depth and
    // dimension, not flat") material 250: a natural pile of cut gems (round brilliants, their pavilion seen through the
    // top) with full depth, 4096 px (16:39 "higher resolution"), FlameKit's own textures (diamond.py); 17:01 "any way to
    // add a bright glow to it? light it up?": drawn like the Red Luminescent Block (175, a glow map) as the Amethyst
    // Obsidian Block, the stones glowing from within; a copy of the Granite block (its sounds and physics)
    {"3cd3a335-b42e-4e06-a157-e70936a11cc0", "0046d546-60f5-4fea-a018-a507000eb27e", "fafdd7f5-d253-47be-aeab-dbfa2d46f57a",
     "Block_T5_Diamond_FK", "Diamond Block", "896ab2d5-58f7-4711-a313-a0b975a9a5a2",
     "6dbedd17-03b4-4c00-9083-72e3c4b654a4", 250, kDiamondBlockInputs, 2, 24, nullptr, {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (owner 2026-12-05 17:50 "a new block styled after the Ornamental Wallpaper ... called Marijuana Wallpaper", 18:11
    // "x2 plant fiber and x3 wood") material 249: its walls pot-leaf wallpaper, its floors chevron parquet, its ceilings
    // beaded planks, a carved wood trim along its outer edges (FlameKit's own textures per set: mjw.py), drawn like the
    // Deepforest Hardwood (176, the settings the game's own wallpaper has); a copy of the Granite block
    {"17177772-5311-4dc7-88a2-ade7ebaa9300", "84e485ea-7d62-45a2-afcd-06ab7e8ce9db", "6514e69d-2b3c-462b-b8d9-53027f2df630",
     // (19:31 owner "can you call it "Cannabis Wallpaper"": the name players see; the debug name and GUIDs stay)
     "Block_T5_Marijuana_Wallpaper_FK", "Cannabis Wallpaper", "896ab2d5-58f7-4711-a313-a0b975a9a5a2",
     "6dbedd17-03b4-4c00-9083-72e3c4b654a4", 249, kMarijuanaWallpaperInputs, 2, 25, nullptr, {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (owner 2026-12-10 09:17 "a new block called "Victorian Gold Wallpaper" ... a deep red rich color combined with ornate
    // golden damask motif repeating pattern ... decorated with wood trim pieces around the block like the Cannabis
    // Wallpaper block, but use different wood block pieces"; 09:28 "yes go ahead" on the previews) material 248: its
    // walls a gold damask on deep red, its floors mahogany boards, its ceilings mahogany panels (vgw.py), drawn like the
    // Deepforest Hardwood (176) as the Cannabis Wallpaper; the trim the Pine's (kOwnDeco 191); a copy of Granite
    {"e3a7b62f-a8c7-4255-a100-67ac5875d8fd", "393d06c9-57e9-4085-8956-b4f4841a4a43", "9fa20bcd-1016-47a5-91b4-478e1be0dcc0",
     "Block_T5_Victorian_Gold_Wallpaper_FK", "Victorian Gold Wallpaper", "896ab2d5-58f7-4711-a313-a0b975a9a5a2",
     "6dbedd17-03b4-4c00-9083-72e3c4b654a4", 248, kVictorianWallpaperInputs, 2, 26, nullptr, {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (owner 2026-12-10 10:49 "another new block: "Blue Art Deco Wallpaper" ... flat deep rich blue background with gold
    // art deco pattern. no shiny or reflective metallic gold required. the block should emit a warm blue light. the
    // fabric should have a silky luxurious velvet finish. palm wood trim decorations for finish"; 10:58 "yes go ahead" on
    // the previews) material 247: its walls gold art deco fans on blue silk velvet, its floors walnut boards, its
    // ceilings walnut panels (adw.py), drawn like the Deepforest Hardwood (176); the trim the Palmwood's (kOwnDeco 152)
    {"ade33565-a33c-4a4d-98c5-e9eda5bacacb", "b3dda907-5682-40fd-a092-5d64a0cafcf6", "9fe20ec3-4273-407e-aca4-32435c17ba9a",
     "Block_T5_Blue_Art_Deco_Wallpaper_FK", "Blue Art Deco Wallpaper", "896ab2d5-58f7-4711-a313-a0b975a9a5a2",
     "6dbedd17-03b4-4c00-9083-72e3c4b654a4", 247, kBlueArtDecoInputs, 2, 27, nullptr, {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (owner 2026-12-10 11:50 "one more block to make: "Ministry Magic Block": Bright Neon Green fades to Black in subway
    // tile style ... Fade should randomly alternate from left to right, top to bottom, and diagonal from bottom left to
    // upper right. Should be high gloss finish and doesn't need any decorative style pieces. Should emit a deep strong
    // warm green glow. The ceiling texture can remain the subway tile style, but the floor should be a square,
    // reflective, dark green polished checkered tile"; 11:57 "the neon green is way too strong and the lines between the
    // tiles need to be white"; 11:58 "make it look like bricks"; 12:01 "lets see it in the game") material 246: its walls
    // and ceilings glazed green-to-black subway tiles in white grout, its floors a dark green polished checker (mmb.py),
    // drawn like the Deepforest Hardwood (176) with its own glow; no trim (no kOwnDeco); a copy of Granite
    {"5a3bc15f-f75b-47de-b854-1129bdb9d364", "5ab23729-e1ce-4b91-88ae-f2c4cf5349e3", "f7dee807-ac98-4d5e-89d7-b89657e7c1e6",
     "Block_T5_Ministry_Magic_FK", "Ministry Magic Block", "896ab2d5-58f7-4711-a313-a0b975a9a5a2",
     "6dbedd17-03b4-4c00-9083-72e3c4b654a4", 246, kMinistryMagicInputs, 2, 28, nullptr, {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (owner 2026-12-11 13:00 "I'd like to try an add a unique item into the game called a "Juke Box". You would be able to
    // pick from different kinds of music ... How near you are to it determines how loud it is, but it could have a volume
    // setting to. Interactive with an E menu?"; 15:09 / 15:44 its look: "#3 -- 17_PrayerBeacon_Small") a placed object (a
    // prop, see Block::prop): a copy of Prop_Decoration_T7_AncientTemple_PrayerBeacon_Small (item 05c73d8e: it places the
    // template Prop_Furniture_AncientTemple_PrayerBeacon_Small_01). Its recipe: the beacon's, until the owner names one.
    // (owner 2026-12-12 08:24, from the object catalog: "lets switch it to "Clutter Globe" Prop_Decoration_T4_Clutter_Globe")
    // its look: a copy of Prop_Decoration_T4_Clutter_Globe (item f2b67905, id 0xb17ee2d3; template ecb8c794: the beacon
    // template's components + Health and DamageSusceptibility: it can be broken; no storage).
    // (0.15.678, owner 2026-12-12 12:41 "we need to fix the crafting recipe and where it can be crafted from"; 12:49 the
    // Workbench, "Celestium Bars x3, Gold Bar x1, Charcoal x3, Lapislazuli x5") its recipe: at the Workbench, in
    // FlameKit's tab (section "Objects"), on the pattern of Granite (Block_T5_Stone_Granite: the station, its time and
    // when it is unlocked, as FlameKit's blocks there), making one (a placed object: make_recipe). Until 0.15.677 it was
    // the Ancient Temple Prayer Beacon's recipe, with the decorations.
    {"6c1f0e2a-9b47-4d3c-8a51-2f7e9d04b6c3", "b8e2d5a1-4c39-4f7b-9e06-1d3a7c58e2f4", "3a7d9e15-62c8-4b04-a9f3-8e1c6b0d2f57",
     "Prop_JukeBox_FK", "Music Orb", "f2b67905-87bf-45f2-a566-8a4ca1831c3a",  // (owner 2026-12-12 10:19 "lets rename Juke Box" to "Music Orb"")
     nullptr, 0, kMusicOrbInputs, 4, -1, "896ab2d5-58f7-4711-a313-a0b975a9a5a2", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
    // (0.15.715, owner 2026-12-13 21:04 "start with B first": flying ships built from FlameKit's cubes, built while
    // holding a ship tool; 21:22 "build and inject our own tool?", 21:24 no game item does nothing when clicked) the Ship
    // Tool: a copied item like the Music Orb (Block::prop: the whole source item with its own id, GUID, name and
    // description), its source the Torch (Tool_Torch01, item cf128197): in hand it is a torch (left click its harmless
    // swing); features/ship.lua places and removes ship cubes while it is held. (0.15.716, owner 21:38 "the swing is
    // pretty annoying when doing the left click", 21:46 "maybe copy the construction hammer for now and use that
    // instead": its source is the Construction Hammer, Tool_Quickbuilder_Hammer, item 2950da8d; the clicks stay.
    // 22:12 probe: with a hammer the game's build mode takes the clicks, none reach the server. 22:14 owner "fine use
    // the screw driver": 0.15.718 its source is Tool_Building_Screwdriver, item 8501d2a1.) Its recipe: Wood Logs x3, Resin x2, at
    // the Workbench in FlameKit's tab ("Objects"), until the owner names one.
    {"2024ddb1-10a3-4fa3-a0f9-100db4b67adf", "19971786-dfb6-44b4-8883-d60f83ade244", "83ecdff9-5425-4b81-8659-4b7afbbb0c6f",
     "Tool_Ship_FK", "Ship Tool", "f3a74b63-68a2-4779-a717-92cadd9aa8b9",
     nullptr, 0, kShipToolInputs, 2, -1, "896ab2d5-58f7-4711-a313-a0b975a9a5a2", {}, {}, {}, {}, {}, {}, 0, 0, 0, 0, {}, 0, 0},
};
constexpr int kBlockCount = sizeof(kBlocks) / sizeof(kBlocks[0]);
// (2026-11-30 22:02) FlameKit's own material GUIDs, one per block of its own material number. PERMANENT: saves name the
// blocks' voxels by these (never change one, never reuse one for another block). The game's saved world blocks each
// carry a number -> GUID table, and its loader (server 0x140830e30) maps a saved number to the current number of its
// GUID (an unknown GUID -> Empty, a zero GUID -> the same number); until 22:02 FlameKit wrote Granite's GUID here on
// the client only (the server's table had zeros), which a hosting client would have saved as Granite.
// (2026-11-30 23:29, material audit, owner "do the fixes") also per material: sound, the game material whose sounds
// and hit effects it gets (by that material's GUID in the world table: its number is found at start); gi, its global
// illumination colours (linear: the average of its albedo texture; emissive only for the glowing one).
struct OwnMaterialGuid {
    const char *debug_name, *guid, *sound;
    float albedo[3], emissive[3];
};
const OwnMaterialGuid kOwnMaterialGuids[] = {
    {"Block_T5_Ice_FK", "f1a3c7e2-5b04-4d8e-9a61-2c7b3e90d4f1", "14b0e422-df69-4494-9ceb-eac821898fad",  // ice (terrain 57)
     {0.162f, 0.275f, 0.349f}, {0, 0, 0}},
    {"Block_T5_Amethyst_FK", "a7d2e915-3c48-4f06-b8e2-6d1f0a4c9b37", "8c90138f-86e5-4243-8368-0a0066e1fa6f",  // polished obsidian (196)
     {0.114f, 0.031f, 0.290f}, {0, 0, 0}},
    {"Block_T5_Amethyst_Obsidian_FK", "c4e8b2a6-9f13-4d57-8a0c-1e6d5b3f7a92", "8c90138f-86e5-4243-8368-0a0066e1fa6f",  // polished obsidian (196)
     {0.025f, 0.014f, 0.046f}, {0.035f, 0.015f, 0.070f}},
    {"Block_T5_Jade_Marble_FK", "e2b6f094-7a3d-4c81-95e7-3f0a8d2c6b14", "9c68004a-c199-44fe-980b-0b229dd2e0dc",  // marble (179)
     {0.018f, 0.128f, 0.062f}, {0, 0, 0}},
    {"Block_T5_Marijuana_Wallpaper_FK", "6d9bfea9-8253-4c66-b216-a967a2c6b516", "772ed27f-78a2-4744-a20a-ebe0a3d486eb",  // deepforest hardwood (176)
     {0.069f, 0.168f, 0.051f}, {0.012f, 0.028f, 0.010f}},  // (19:11 "a light gentle green backlit glow": its glow map's mean)
    {"Block_T5_Diamond_FK", "6f57a158-5e55-426d-8959-6ff35237c639", "8c90138f-86e5-4243-8368-0a0066e1fa6f",  // polished obsidian (196): glassy
     {0.634f, 0.701f, 0.784f}, {0.148f, 0.168f, 0.197f}},  // (17:01 "a bright glow": its glow map's average)
    {"Block_T5_Victorian_Gold_Wallpaper_FK", "d7959370-e99e-4901-89bd-3e034d286dad", "fa014cd0-8d39-4b49-a56f-326381560c28",  // pine (191), as its trim
     // (10:19 owner "could you also make the piece give off a warm reddish golden glow of light?") the light it gives
     // its surroundings: its glow map's linear mean (ember red ground, golden gold); the albedo the velvet wall's mean
     {0.239f, 0.095f, 0.016f}, {0.095f, 0.035f, 0.007f}},
    {"Block_T5_Blue_Art_Deco_Wallpaper_FK", "ec46a0d0-739d-4d46-bed9-ea9de87995fc", "e3af9c35-c0aa-43d9-87a1-e9af5fc1d367",  // palmwood (152), as its trim
     // (10:49 "emit a warm blue light") its glow map's linear mean; (13:43 / 13:44 owner: one clean gold, one even blue)
     // the means again
     {0.095f, 0.078f, 0.125f}, {0.025f, 0.025f, 0.067f}},
    {"Block_T5_Ministry_Magic_FK", "60bd57cc-a75b-440e-8ace-84d9747afa37", "8c90138f-86e5-4243-8368-0a0066e1fa6f",  // polished obsidian (196): glazed tile
     // (11:50 "a deep strong warm green glow") its glow map's linear mean times its glow strength (kOwnGlow 1.5);
     // (12:29 owner "the dark parts need to be darker, maybe less green area and more black area": the means again)
     {0.057f, 0.087f, 0.055f}, {0.003f, 0.036f, 0.002f}},
};
// (2026-12-05, owner 18:33 / 18:44 on the Marijuana Wallpaper: "the edges around the wall paper need distinct firm wood
// edges like wood trim would have. the leave should not fade into the wood trim", "no it doesn't look improved at all")
// Each of a building material's six sets has two blend numbers after its maps (+0x30, +0x34 of its 60 B): how much its
// own height and the noise set break up the change from one set to the next. The Deepforest Hardwood (the template)
// has side 0.05 -0.05 and noise 0.1 0.05: the wall and its edge band run into each other over a wide soft band. Zero
// turns that off: a firm line where the trim begins (the game's own wallpaper has them off). Per block and set.
struct OwnSetBlend {
    const char* debug_name;
    int set;  // 0 side, 1 top, 2 bottom, 3 edge, 4 edgeTop, 5 noise
    float blend[2];
};
const OwnSetBlend kOwnSetBlend[] = {{"Block_T5_Marijuana_Wallpaper_FK", 0, {0.f, 0.f}},
                                    {"Block_T5_Marijuana_Wallpaper_FK", 5, {0.f, 0.f}},
                                    {"Block_T5_Victorian_Gold_Wallpaper_FK", 0, {0.f, 0.f}},  // (2026-12-10) as the Cannabis Wallpaper
                                    {"Block_T5_Victorian_Gold_Wallpaper_FK", 5, {0.f, 0.f}},
                                    {"Block_T5_Blue_Art_Deco_Wallpaper_FK", 0, {0.f, 0.f}},  // (2026-12-10) as the other wallpapers
                                    {"Block_T5_Blue_Art_Deco_Wallpaper_FK", 5, {0.f, 0.f}},
                                    // (2026-12-10) the Ministry Magic Block: its tiles run to the block's edge, no fade
                                    {"Block_T5_Ministry_Magic_FK", 0, {0.f, 0.f}},
                                    {"Block_T5_Ministry_Magic_FK", 5, {0.f, 0.f}}};
// (2026-12-05, owner 19:11 on the Marijuana Wallpaper "give it a light gentle green backlit glow") the strength of a glow
// FlameKit adds to a material whose template has none (its glow map in fk_textures.bin; the glowing game blocks: 2 / 4)
struct OwnGlow {
    const char* debug_name;
    float intensity;
};
const OwnGlow kOwnGlow[] = {{"Block_T5_Marijuana_Wallpaper_FK", 1.0f},
                            {"Block_T5_Victorian_Gold_Wallpaper_FK", 1.0f},  // (2026-12-10) its warm reddish golden glow (vgw_wall_emissive)
                            {"Block_T5_Blue_Art_Deco_Wallpaper_FK", 1.0f},  // (2026-12-10) its warm blue glow (adw_wall_emissive)
                            // (2026-12-10 11:50 "a deep strong warm green glow"; 11:57 "the neon green is way too strong") stronger than the
                            // wallpapers' (1), below the game's glowing blocks' (2)
                            {"Block_T5_Ministry_Magic_FK", 1.5f}};
// (F3) the game materials FlameKit's textures are drawn like (fk_textures.bin names them by their number when the file
// was made): found by GUID at start, in case an update renumbers the game's own materials
struct TemplateMaterial {
    uint32_t file_number;
    const char* guid;
    uint32_t now;
};
TemplateMaterial kTemplates[] = {{134, "97c414c7-9f93-4c4e-868c-cf7cea5ce3d5", 134},   // the unused white building material
                                 {175, "7a195af2-7b5b-4700-8d91-68b97b56307a", 175},   // the Red Luminescent Block's
                                 // (2026-12-05) the Deepforest Hardwood's: its own wall, floor, ceiling and edge sets, the
                                 // settings the game's wallpaper is drawn with (the Marijuana Wallpaper)
                                 {176, "772ed27f-78a2-4744-a20a-ebe0a3d486eb", 176},
                                 // (2026-12-10) the Pine's: its edge objects grow on the Victorian Gold Wallpaper
                                 // (kOwnDeco; found by GUID too, so a renumbering update keeps the right trim)
                                 {191, "fa014cd0-8d39-4b49-a56f-326381560c28", 191},
                                 // (2026-12-10) the Palmwood's: its edge objects grow on the Blue Art Deco Wallpaper
                                 {152, "e3af9c35-c0aa-43d9-87a1-e9af5fc1d367", 152}};
uint32_t template_now(uint32_t file_number) {
    for (const TemplateMaterial& t : kTemplates)
        if (t.file_number == file_number) return t.now;
    return file_number;
}
// the Ice Block's number this time (picked at start: pick_material_numbers), 0 if it has none
uint32_t ice_material() {
    for (const Block& b : kBlocks)
        if (b.has_omg && b.default_material == kIceMaterial) return b.material;
    return 0;
}

// (owner 2026-11-29 08:33 "lets add "FlameKit -- Blocks" and "FlameKit -- Ground Materials""; 08:35 a new tab) The
// station's crafting menu gets a tab of its own, "FlameKit" (after the station's own tabs), with two sections: "Blocks"
// (building materials, 128 and up) and "Ground Materials" (the ground items). Each text's loca tag is answered by the
// text hooks; the tab's icon is a UiTexture GUID of FlameKit's that the texture lookup turns into a borrowed icon slot with
// FlameKit's flame picture (or the game's Blocks tab icon until that slot is found).
struct MenuText {
    const char* guid;
    const char* text;
    uint8_t g[16];
    uint32_t id;
};
MenuText kMenuTexts[] = {{"5f09e159-3874-4e00-91de-caf0e48981c3", "FlameKit", {}, 0},
                         {"4317dd73-ba7a-421b-a0d8-0b6a8306cdf1", "Blocks", {}, 0},
                         {"0b9ec9dd-25f3-48b4-99f6-2e1ac3507ab2", "Ground Materials", {}, 0},
                         // (0.15.660) the game's E prompt on a Juke Box ("E Juke Box", features/jukebox.lua's offer verb:
                         // id 0xf2f937e1 = FNV-1a of this GUID in the game's layout)
                         {"a7c41e3b-5d29-4f86-b1e0-6c93d2f84a17", "Music Orb", {}, 0},  // (2026-12-12 10:19: the E prompt "Music Orb")
                         // (0.15.678) the tab's third section: placed objects (the Music Orb)
                         {"ece8836a-14e3-4659-9358-6466774f8237", "Objects", {}, 0}};
constexpr int kSectionText[3] = {1, 2, 4};  // the tab's sections' texts in kMenuTexts: Blocks, Ground Materials, Objects
constexpr int kMenuTextCount = sizeof(kMenuTexts) / sizeof(kMenuTexts[0]);
const char* const kTabGroupGuid = "3e715ebb-c3b1-4472-b68f-a3c2b36f6d24";
const char* const kTabIconGuid = "fc635f43-dec6-4605-9b95-e425f46c9ebc";
const char* const kSetBlocksGuid = "d1866bb8-c3cb-42da-9371-bebba9812dad";
const char* const kSetGroundGuid = "5f09e159-3874-4e00-91de-caf0e48981c4";
const char* const kSetObjectsGuid = "c6ca7233-3492-406f-9e96-0d4167e12ec4";
// ---- FlameKit ground shapes (owner 2026-11-29 11:21-11:28: "unacceptable" that only 8 FlameKit ground materials fit;
// "might as well if you're going to build new lists of them anyways") ----
// The build menu keeps, for each shape item of ItemRegistry.blueprints (the game's list of shapes, +0x18 of the item
// registry's resource), a box of at most 64 materials: those of the material list its equipment points to (+0x4a4,
// equipment.voxelBlueprintMaterialPool, a GUID; the list's id is its FNV-1a). The game's ground shapes all use
// TerrainMaterials (56 of the game's own). FlameKit's ground materials go in a list of their own (kGroundPool, the same
// equipment slot as TerrainMaterials), and FlameKit copies of the game's 10 ground shapes point to it. The copies are
// added to the item list, the shapes list (VoxelBlueprintItemRegistry) and ItemRegistry.blueprints, after the game's.
// THE GUIDs BELOW ARE FIXED FOREVER (a save keeps the shape a player picked by its item id).
struct ShapeCopy {
    const char *guid, *clone_of, *debug_name;
    uint8_t g[16], sg[16];
    uint32_t id, src_id, src_size;
    std::atomic<bool> item_ok{false};
    // its own name ("<the game's shape name> (FlameKit)") and description (the game's, then "Added by FlameKit"): loca
    // tags from the item's GUID with two bytes changed; the source's tags are read when the copy is made
    uint8_t ng[16]{}, dg[16]{};
    uint32_t name_id = 0, desc_id = 0;
    std::atomic<uint32_t> src_name_id{0}, src_desc_id{0};
};
ShapeCopy kShapes[] = {
    {"1f3ed1e3-3124-4a1f-9e7a-6bb6820c9d21", "967028fe-7714-43bb-af97-b6c0e0e2d4a3", "Blueprint_Terrain_Whitebox_2x2_Ramp_22_FK"},
    {"4d8c43e7-0d5e-4d34-ab83-056ba0284a4a", "b8d67307-2253-4bbc-a090-35cdd1758a16", "Blueprint_Terrain_Whitebox_2x2_Cube_FK"},
    {"053bcf99-a69b-432c-8f72-1f2a27c07f4e", "0c035add-c3a9-4852-8e7b-fddd28bf7578", "Blueprint_Terrain_Whitebox_2x2_Ramp_45_FK"},
    {"a2eed0dc-2178-4502-ba60-cdcc9fe4749a", "b226757b-bd2e-4e0f-a181-671f1ffa067b", "Blueprint_Terrain_Whitebox_4x2_Cube_FK"},
    {"80f76871-2bcd-41fd-972b-7ae9e2d00a8c", "33226340-2b06-44bf-a52c-ab57f1ed1e77", "Blueprint_Terrain_Whitebox_4x4_Ramp_22_FK"},
    {"f741ecf8-25f2-4786-a934-3742f0fa05f8", "90ef3043-8ec4-496d-8737-55b2329baef3", "Blueprint_Terrain_Whitebox_4x4_Ramp_45_FK"},
    {"03ac3a4e-ad5d-49a1-b4d6-b58581ddc493", "08485d74-7866-462e-8697-2027d310f889", "Blueprint_Terrain_Whitebox_3x3_Disc_FK"},
    {"648cfb05-e371-4f85-b34f-46a15a665c63", "1b3bbd16-0300-41ed-8214-0313a0fc807d", "Blueprint_Terrain_05m_FK"},
    {"b19fb910-4e1a-4cc8-a459-6d91006098d2", "4afc8521-7f9d-472e-8d75-bc534fd15ac2", "Blueprint_Terrain_Whitebox_2x2_Blob_Rock_FK"},
    {"bd0e5434-2efd-4f1a-93f4-7405034a0685", "c80d4694-ae85-4817-b333-5fb2cfeae263", "Blueprint_Terrain_Whitebox_1x1m_Cube_FK"},
};
constexpr int kShapeCount = sizeof(kShapes) / sizeof(kShapes[0]);
const char* const kGroundPoolGuid = "33b3b5cc-59a7-4b5f-89f0-7b5ceaeb52de";
constexpr const char* kGroundPoolName = "FlameKitTerrainMaterials";
uint8_t g_ground_pool[16];
uint32_t g_ground_pool_id = 0;
uint8_t g_terrain_pool_ref[16];          // the game's TerrainMaterials reference (the source shapes' +0x4a4)
std::atomic<bool> g_terrain_pool_known{false};
constexpr size_t kPoolMax = 64;  // the game's box per material list (see ensure_pools and HANDOFF "MATERIAL LISTS")
// (owner 2026-11-30 13:59, option 1) FlameKit's building materials list(s), like the ground one: one per equipment slot
// (category) of the game's lists that hold the sources; the GUID is this one with its last byte XOR the slot.
const char* const kBuildingPoolGuid = "20f3ead2-8a70-4997-9670-39720fba72eb";
constexpr const char* kBuildingPoolName = "FlameKitBuildingMaterials";
uint8_t g_building_pool[16];
std::atomic<bool> g_preview_on{false};  // the key lookup and preview model getter hooks are on (the player's game)
// (15:40) the building item the player has selected (NetworkCursor.currentBuildingItemId, read on each world step by
// flamekit_native.cpp): the model getter gives a big shape's own preview model while it is selected
std::atomic<uint32_t> g_cursor_item{0};
// (16:05: the preview is made before NetworkCursor or the player's input have the new pick) the build menu's own
// selection, read every frame the menu code runs (fk_add_rows): its selected row ([row state]) and that row's selected
// shape (row state +8, one index per row); a shape entry (72 bytes) has the item id at +8
std::atomic<uint32_t> g_menu_item{0};
// (2026-12-03, owner 10:29: the other player's 8m wall showed as this player's 8m half circle) When this player's pick
// last changed (the game asks for its preview right then), and a reader of every player's building item (NetworkCursor,
// flamekit_native.cpp): the model getter tells this player's own preview from other players' by them.
std::atomic<uint64_t> g_menu_changed_at{0};
uint32_t (*g_player_item)(uint32_t player) = nullptr;
uint32_t (*g_local_player_id)() = nullptr;
// (owner 2026-11-29 12:35-12:37) The copies are OFF: the game's own shapes already offer FlameKit's ground materials (the
// material picker does not take its materials from the shape's list), so the copies added nothing ("I asked for new
// shapes, not duplicate up existing ones"). The code stays for new shapes (to do #7): kShapeCopies turns it on.
constexpr bool kShapeCopies = false;

const uint8_t kBlocksTabIcon[16] = {0x25, 0xde, 0x98, 0xf6, 0xb8, 0xdc, 0x6a, 0x44, 0x8c, 0x78, 0xad, 0x1c, 0x9b, 0xfd, 0x90, 0xca};
uint8_t g_tab_group[16], g_tab_icon[16], g_set_blocks[16], g_set_ground[16], g_set_objects[16];

bool g_dedicated = false;
std::atomic<bool> g_ok{false};  // the GUIDs parsed and checked

// ---- logging: each distinct line a few times only (the hooks run every step) ----
std::mutex g_said_mx;
std::unordered_set<std::string> g_said;
template <class... A>
void say(fklog::Level level, const char* fmt, A... a) {
    char buf[512];
    snprintf(buf, sizeof buf, fmt, a...);
    {
        std::lock_guard<std::mutex> l(g_said_mx);
        // (2026-12-02 20:40) the cap was 400 lines for everything: on a long game run the icon and texture lines after
        // it were lost (the 20:18 run hit it at 20:28). Now info up to 1500 different lines, warnings always (once each).
        if (!g_said.insert(buf).second) return;
        if (level > fklog::kWarn && g_said.size() > 1500) return;
    }
    EMF_LOG(kMod, "%s", buf);
    FK_LOG(level, "blocks: %s", buf);
}

uint32_t fnv(const uint8_t* p, size_t n) {
    uint32_t h = 0x811c9dc5u;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x1000193u;
    return h;
}

void* alloc(size_t n) { return VirtualAlloc(nullptr, (n + 0xfff) & ~size_t(0xfff), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); }

// Memory that a self-relative 32-bit offset in the game's data at `near` can reach.
// (2026-11-30 15:26) On some server runs there was no free space within 1.5 GB of the game's data (removal list,
// shapes list and the building list all failed after a 2 s search; 13:41 and 14:12 runs were fine, same code): the
// search now uses the whole reach of the offset (2 GB less a margin), and every request is carved out of one shared
// 1 MB block once a block is found, so later requests need no new free space. When nothing is found the memory
// around `near` is logged once (closest free space each way).
namespace {
struct NearBlock { uintptr_t base, size, used; };
std::vector<NearBlock> g_near_blocks;
std::mutex g_near_mx;
constexpr uintptr_t kNearReach = uintptr_t(0x7f000000);  // 2 GB less 16 MB
constexpr uintptr_t kNearBlock = uintptr_t(1) << 20;
}  // namespace

static void* find_near_hole(uintptr_t at, uintptr_t size, int64_t& below_mb, int64_t& above_mb, unsigned& looked) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const uintptr_t gran = si.dwAllocationGranularity;
    const uintptr_t lo = at > kNearReach ? at - kNearReach : gran, hi = at + kNearReach;
    for (int dir = 0; dir < 2; ++dir) {
        uintptr_t p = dir == 0 ? (at & ~(gran - 1)) + gran : (at & ~(gran - 1)) - gran;
        for (;;) {
            MEMORY_BASIC_INFORMATION mi;
            if (!VirtualQuery(reinterpret_cast<void*>(p), &mi, sizeof mi)) break;
            ++looked;
            const uintptr_t rb = reinterpret_cast<uintptr_t>(mi.BaseAddress), re = rb + mi.RegionSize;
            if (mi.State == MEM_FREE) {
                const uintptr_t start = (rb + gran - 1) & ~(gran - 1);
                if (start + size <= re) {
                    const int64_t mb = static_cast<int64_t>(dir == 0 ? (start - at) >> 20 : (at - start) >> 20);
                    int64_t& closest = dir == 0 ? above_mb : below_mb;
                    if (closest < 0) closest = mb;
                    // inside the reach: take it (going down, use the top of the free space, the closest part)
                    uintptr_t take = dir == 0 ? start : ((re - size) & ~(gran - 1));
                    if (take < start) take = start;
                    if (take >= lo && take + size <= hi) {
                        if (void* r = VirtualAlloc(reinterpret_cast<void*>(take), size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)) return r;
                    }
                }
            }
            if (dir == 0) {
                if (re >= hi + (uintptr_t(1) << 32) || re <= p) break;  // looked 4 GB past the reach: enough for the log
                p = re;
            } else {
                if (rb <= gran || rb + kNearReach + (uintptr_t(1) << 32) < at) break;
                p = rb - 1;
            }
            if ((dir == 0 && p >= hi && above_mb >= 0) || (dir == 1 && p < lo && below_mb >= 0)) break;
        }
    }
    return nullptr;
}

// (2026-12-03, owner 08:19 "make sure the delay on server and client startups are not related to the game mod") The
// walk above asks Windows about every memory region one by one (VirtualQuery). While the game unpacks its map on its
// other threads (hundreds of thousands of allocations in the first minute) every one of those questions waits for the
// game's own allocations: on 2026-12-01..03 one walk on the main thread took 160-170 s (local server 20:17, 21:35,
// 22:10, 22:26, 22:32; G-Portal 08:05) between "build menu: ... shown" and "removing / build menu", inside the
// game's program registration ("[ecss] Programs" 2:46 late, "Bad Performance peak 165,685,444 us"). Windows 10 1803+
// (and Server 2019+) finds free space inside an address range itself in one call: VirtualAlloc2 with
// MemExtendedParameterAddressRequirements. Tried first, the closest space above, then the closest below; the walk
// stays only for a Windows without VirtualAlloc2.
namespace {
struct NearAddrReq { void* lowest; void* highest; SIZE_T alignment; };          // MEM_ADDRESS_REQUIREMENTS
struct NearExtParam { DWORD64 type_and_reserved; union { DWORD64 u64; void* ptr; }; };  // MEM_EXTENDED_PARAMETER
using VirtualAlloc2Fn = void*(WINAPI*)(HANDLE, void*, SIZE_T, ULONG, ULONG, NearExtParam*, ULONG);
VirtualAlloc2Fn virtual_alloc2() {
    static const VirtualAlloc2Fn f = [] {
        HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
        return kb ? reinterpret_cast<VirtualAlloc2Fn>(GetProcAddress(kb, "VirtualAlloc2")) : nullptr;
    }();
    return f;
}
// Free space of `size` bytes with its start and end inside [lo, hi): the system's own search (nullptr if none).
void* system_alloc_in(uintptr_t lo, uintptr_t hi, uintptr_t size, bool top_down) {
    VirtualAlloc2Fn va2 = virtual_alloc2();
    if (!va2) return nullptr;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const uintptr_t gran = si.dwAllocationGranularity;
    lo = (lo + gran - 1) & ~(gran - 1);
    hi &= ~(gran - 1);
    if (lo < gran) lo = gran;
    if (hi <= lo || hi - lo < size) return nullptr;
    NearAddrReq req{reinterpret_cast<void*>(lo), reinterpret_cast<void*>(hi - 1), 0};
    NearExtParam p{};
    p.type_and_reserved = 1;  // MemExtendedParameterAddressRequirements
    p.ptr = &req;
    return va2(GetCurrentProcess(), nullptr, size, MEM_COMMIT | MEM_RESERVE | (top_down ? MEM_TOP_DOWN : 0), PAGE_READWRITE, &p, 1);
}
}  // namespace

void* alloc_near(const void* near_addr, size_t n) {
    const uintptr_t at = reinterpret_cast<uintptr_t>(near_addr);
    const uintptr_t need = (static_cast<uintptr_t>(n) + 15) & ~uintptr_t(15);
    std::lock_guard<std::mutex> l(g_near_mx);
    for (NearBlock& b : g_near_blocks) {
        const uintptr_t p = b.base + b.used;
        if (b.used + need <= b.size && p + need <= at + kNearReach && (at < kNearReach || p >= at - kNearReach)) {
            b.used += need;
            return reinterpret_cast<void*>(p);
        }
    }
    const ULONGLONG t0 = GetTickCount64();
    const uintptr_t lo = at > kNearReach ? at - kNearReach : 0, hi = at + kNearReach;
    for (const uintptr_t size : {std::max(kNearBlock, (need + 0xffff) & ~uintptr_t(0xffff)), (need + 0xfff) & ~uintptr_t(0xfff)}) {
        void* r = system_alloc_in(at, hi, size, false);  // above: the lowest free space, the closest
        if (!r) r = system_alloc_in(lo, at, size, true);  // below: the highest, the closest
        if (r) {
            g_near_blocks.push_back({reinterpret_cast<uintptr_t>(r), size, need});
            const uintptr_t ru = reinterpret_cast<uintptr_t>(r);
            say(fklog::kInfo, "near memory: %llu KB %llu MB %s the game's data at %p (the system's search, %llu ms)",
                static_cast<unsigned long long>(size >> 10),
                static_cast<unsigned long long>((ru > at ? ru - at : at - ru) >> 20), ru > at ? "above" : "below", near_addr,
                static_cast<unsigned long long>(GetTickCount64() - t0));
            return r;
        }
    }
    if (virtual_alloc2())
        say(fklog::kWarn, "near memory: the system found no free space within 2 GB of %p (%llu ms): walking the memory regions",
            near_addr, static_cast<unsigned long long>(GetTickCount64() - t0));
    int64_t below = -1, above = -1;
    unsigned looked = 0;
    for (const uintptr_t size : {std::max(kNearBlock, (need + 0xffff) & ~uintptr_t(0xffff)), (need + 0xfff) & ~uintptr_t(0xfff)}) {
        if (void* r = find_near_hole(at, size, below, above, looked)) {
            g_near_blocks.push_back({reinterpret_cast<uintptr_t>(r), size, need});
            say(fklog::kInfo, "near memory: %llu KB at %p for the game's data at %p (walked %u memory regions, %llu ms)",
                static_cast<unsigned long long>(size >> 10), r, near_addr, looked,
                static_cast<unsigned long long>(GetTickCount64() - t0));
            return r;
        }
    }
    MEMORY_BASIC_INFORMATION mi{};
    VirtualQuery(near_addr, &mi, sizeof mi);
    say(fklog::kWarn,
        "near memory: none free within 2 GB of the game's data at %p (%u memory regions looked at; closest free space %lld MB below, "
        "%lld MB above, -1 = none seen; the data is in a block at %p of %llu MB, state 0x%lx type 0x%lx)",
        near_addr, looked, static_cast<long long>(below), static_cast<long long>(above), mi.AllocationBase,
        static_cast<unsigned long long>(mi.RegionSize >> 20), static_cast<unsigned long>(mi.State), static_cast<unsigned long>(mi.Type));
    return nullptr;
}

// A self-relative array or string field {int32 offset from the field, uint32 count}: its data, or nullptr.
const uint8_t* rel(const uint8_t* field) {
    const int32_t off = *reinterpret_cast<const int32_t*>(field);
    return off ? field + off : nullptr;
}
uint32_t rel_n(const uint8_t* field) { return *reinterpret_cast<const uint32_t*>(field + 4); }
bool set_rel(uint8_t* field, const void* data, uint32_t n) {
    const int64_t off = static_cast<const uint8_t*>(data) - field;
    if (off < INT32_MIN || off > INT32_MAX) return false;
    *reinterpret_cast<int32_t*>(field) = static_cast<int32_t>(off);
    *reinterpret_cast<uint32_t*>(field + 4) = n;
    return true;
}

// ---- the engine's own objects: their offsets read from the game's code (engine_offsets.hpp) ----
const eng::Engine& E = eng::E;

// ---- the game's hash maps (see the top) ----
struct KMap {
    uint8_t* m;
    // (its fields from the game's code: Engine; the limit right before the count)
    uint64_t* bits() const { return *reinterpret_cast<uint64_t**>(m + E.km_bits); }
    uint64_t cap() const { return *reinterpret_cast<uint64_t*>(m + E.km_cap); }
    uint8_t* keys() const { return *reinterpret_cast<uint8_t**>(m + E.km_keys); }
    uint8_t* vals() const { return *reinterpret_cast<uint8_t**>(m + E.km_vals); }
    uint32_t& limit() const { return *reinterpret_cast<uint32_t*>(m + E.km_count - 4); }
    uint32_t& count() const { return *reinterpret_cast<uint32_t*>(m + E.km_count); }
    bool sane() const {
        const uint64_t c = cap();
        return c >= 16 && c <= (uint64_t(1) << 24) && (c & (c - 1)) == 0 && bits() && keys() && vals() && count() <= c && limit() <= c;
    }
    bool used(uint64_t s) const { return (bits()[s >> 6] >> (s & 63)) & 1; }
};
uint64_t mix8(uint8_t k) {
    uint32_t h = static_cast<uint32_t>(k) * 0x45d9f3bu;
    h ^= h >> 16;
    h *= 0x45d9f3bu;
    return h ^ (h >> 16);
}
// The slot of `key`, or -1. u8: keys of one byte (hashed), else u32 keys.
int64_t find_key(const KMap& k, uint32_t key, bool u8 = false) {
    const uint64_t mask = k.cap() - 1;
    uint64_t s = (u8 ? mix8(static_cast<uint8_t>(key)) : key) & mask;
    for (uint64_t i = 0; i <= mask; ++i, s = (s + 1) & mask) {
        if (!k.used(s)) return -1;
        const uint32_t have = u8 ? k.keys()[s] : reinterpret_cast<const uint32_t*>(k.keys())[s];
        if (have == key) return static_cast<int64_t>(s);
    }
    return -1;
}
// Adds key -> value (vsize bytes). False when the map is full (the game would grow it: never done here) or has the key.
bool insert_key(const KMap& k, uint32_t key, const void* val, size_t vsize, bool u8 = false) {
    if (k.count() + 1 >= k.limit() || find_key(k, key, u8) >= 0) return false;
    const uint64_t mask = k.cap() - 1;
    uint64_t s = (u8 ? mix8(static_cast<uint8_t>(key)) : key) & mask;
    for (uint64_t i = 0; i <= mask; ++i, s = (s + 1) & mask) {
        if (k.used(s)) continue;
        k.bits()[s >> 6] |= uint64_t(1) << (s & 63);
        if (u8) k.keys()[s] = static_cast<uint8_t>(key);
        else reinterpret_cast<uint32_t*>(k.keys())[s] = key;
        std::memcpy(k.vals() + s * vsize, val, vsize);
        ++k.count();
        return true;
    }
    return false;
}

// The game's own slot finders of four maps (they grow the map when it is full, with the map's own allocator): a key's
// slot, new or existing; >= capacity when it failed. Found as the call in each registry's update (see the top).
using Finder = uint64_t (*)(void* map, const void* key);
Finder g_find_item = nullptr, g_find_mat = nullptr, g_find_recipe = nullptr, g_find_shape = nullptr;
bool game_insert(Finder f, const KMap& k, uint32_t key, const void* val, size_t vsize, bool u8 = false) {
    if (!f) return insert_key(k, key, val, vsize, u8);
    if (find_key(k, key, u8) >= 0) return false;
    const uint8_t key8 = static_cast<uint8_t>(key);
    const uint64_t s = u8 ? f(k.m, &key8) : f(k.m, &key);
    if (s >= k.cap()) return false;
    if (!k.used(s)) {  // as the game's own inserts do
        k.bits()[s >> 6] |= uint64_t(1) << (s & 63);
        ++k.count();
        if (u8) k.keys()[s] = key8;
        else reinterpret_cast<uint32_t*>(k.keys())[s] = key;
    }
    std::memcpy(k.vals() + s * vsize, val, vsize);
    return true;
}

// Runs fn(arg) and catches a crash in it (a game table not laid out as expected): false then.
using Step = void (*)(uint8_t*);
bool guarded(Step fn, uint8_t* arg) {
    __try {
        fn(arg);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
std::atomic<bool> g_broken{false};  // a step crashed once: everything stays as it is from then on
void run_step(const char* what, Step fn, uint8_t* reg) {
    if (!g_ok.load() || g_broken.load() || !reg) return;
    if (!guarded(fn, reg)) {
        g_broken = true;
        say(fklog::kError, "%s: an unexpected layout (a crash was caught): FlameKit's blocks stop changing the game's tables", what);
    }
}

// ---- items ----
// The size of the resource `data` (an ItemInfo) from the item registry's resource entries, 0 if not found.
uint32_t resource_size(uint8_t* reg, const uint8_t* data) {
    KMap gm{reg + E.reg_resmap};
    if (!E.reg || !gm.sane()) return 0;
    for (uint64_t s = 0; s < gm.cap(); ++s) {
        if (!gm.used(s)) continue;
        const uint8_t* e = gm.vals() + s * 0x30;
        if (*reinterpret_cast<const uint8_t* const*>(e + 0x10) == data) return *reinterpret_cast<const uint32_t*>(e + 0x18);
    }
    return 0;
}

// (0.15.563 review) Whether the source item is laid out as this code expects (a game update could move the fields):
// its debugName a text inside its own data that starts with "Block_" or "Build_", and a material (placeVoxelMaterial,
// placeVoxelMaterialId). Nothing is cloned otherwise (a clone with fields in the wrong places could break the game later).
// (2026-12-01) The fields' places come from the game's type data (LY); with any of them unknown, nothing is cloned.
bool source_layout_ok(const uint8_t* src, uint32_t size, bool prop) {
    if (!gl::ok(gl::kItems)) return false;
    const uint8_t* name = rel(src + LY.item_debug_name);
    const uint32_t n = rel_n(src + LY.item_debug_name);
    if (!name || n < 6 || n > 127 || name < src + LY.item_size || name + n > src + size) return false;
    // (a placed object: one of the game's props; 0.15.715 or a tool: the Ship Tool is a copied Torch)
    if (prop) return std::memcmp(name, "Prop_", 5) == 0 || std::memcmp(name, "Tool_", 5) == 0;
    if (std::memcmp(name, "Block_", 6) != 0 && std::memcmp(name, "Build_", 6) != 0) return false;
    static const uint8_t zero[16] = {};
    return src[LY.eq_place_mat_id] != 0 && std::memcmp(src + LY.eq_place_mat, zero, 16) != 0;
}

uint8_t* make_item(const Block& b, const uint8_t* src, uint32_t size) {
    const size_t name_len = std::strlen(b.debug_name), at = (size + 15) & ~size_t(15);
    uint8_t* it = static_cast<uint8_t*>(alloc(at + name_len + 16));
    if (!it) return nullptr;
    std::memcpy(it, src, size);
    *reinterpret_cast<uint32_t*>(it + LY.item_id) = b.id;     // itemId
    std::memcpy(it + LY.item_guid, b.g, 16);                    // objectId
    std::memcpy(it + LY.item_name, b.ng, 16);                   // name (a loca tag: FNV-1a of this GUID)
    b.src_desc_id = fnv(src + LY.item_desc, 16);                // (the source's description: the start of this one's)
    std::memcpy(it + LY.item_desc, b.dg, 16);                   // description: its own (the loca hooks below give its text)
    if (!b.prop()) {  // (a placed object keeps its source's equipment: it places the source's template)
        std::memcpy(it + LY.eq_place_mat, b.has_omg ? b.omg : b.mg, 16);  // equipment.voxelData.placeVoxelMaterial (its own, 22:02)
        it[LY.eq_place_mat_id] = b.material;                        // equipment.voxelData.placeVoxelMaterialId
    }
    std::memcpy(it + at, b.debug_name, name_len + 1);           // debugName (what EMF's "items" and "give" use)
    set_rel(it + LY.item_debug_name, it + at, static_cast<uint32_t>(name_len));
    return it;
}

// ---- FlameKit ground shapes: the items ----
// A shape copy is its source's whole resource with its own id, GUID, debug name and material list
// (equipment.voxelBlueprintMaterialPool).
bool shape_layout_ok(const uint8_t* src, uint32_t size) {
    if (!gl::ok(gl::kItems)) return false;
    const uint8_t* name = rel(src + LY.item_debug_name);
    const uint32_t n = rel_n(src + LY.item_debug_name);
    if (!name || n < 18 || n > 127 || name < src + LY.item_size || name + n > src + size) return false;
    if (std::memcmp(name, "Blueprint_Terrain_", 18) != 0) return false;
    // its material list: the game's TerrainMaterials (any non-empty reference)
    static const uint8_t zero[16] = {};
    return std::memcmp(src + LY.eq_pool, zero, 16) != 0;
}
void ensure_shape_items(uint8_t* reg, const KMap& im) {
    if (!kShapeCopies) return;
    for (ShapeCopy& sc : kShapes) {
        if (find_key(im, sc.id) >= 0) {
            sc.item_ok = true;
            continue;
        }
        const int64_t s = find_key(im, sc.src_id);
        const uint8_t* src = s >= 0 ? *reinterpret_cast<uint8_t**>(im.vals() + s * 8) : nullptr;
        if (!src || *reinterpret_cast<const uint32_t*>(src + LY.item_id) != sc.src_id || std::memcmp(src + LY.item_guid, sc.sg, 16) != 0) {
            say(fklog::kWarn, "%s: its source shape %s is not in the item list as expected: not added", sc.debug_name, sc.clone_of);
            continue;
        }
        uint32_t size = sc.src_size;
        if (size < LY.item_size || size > (1u << 20)) size = resource_size(reg, src);
        if (size < LY.item_size || size > (1u << 20) || !shape_layout_ok(src, size)) {
            say(fklog::kWarn, "%s: its source shape is not laid out as expected (size %u): not added", sc.debug_name, size);
            continue;
        }
        const size_t name_len = std::strlen(sc.debug_name), at = (size + 15) & ~size_t(15);
        uint8_t* it = static_cast<uint8_t*>(alloc(at + name_len + 16));
        if (!it) continue;
        std::memcpy(it, src, size);
        *reinterpret_cast<uint32_t*>(it + LY.item_id) = sc.id;        // itemId
        std::memcpy(it + LY.item_guid, sc.g, 16);                       // objectId
        if (!g_terrain_pool_known.load()) {
            std::memcpy(g_terrain_pool_ref, src + LY.eq_pool, 16);
            g_terrain_pool_known = true;
        }
        std::memcpy(it + LY.eq_pool, g_ground_pool, 16);                // equipment.voxelBlueprintMaterialPool: FlameKit's list
        // tags (ItemTagWeight, 24 B each: tag GUID, sort value {numerator, denominator}): the build menu's row comes from the
        // tag, its place in the row from the value; FlameKit's shapes get 100 more, so they come after the game's
        if (uint8_t* tags = const_cast<uint8_t*>(rel(it + LY.item_tags))) {
            const uint32_t tn = rel_n(it + LY.item_tags);
            if (tags >= it && tags + tn * LY.tag_size <= it + size && tn < 32)
                for (uint32_t t = 0; t < tn; ++t) {
                    uint32_t* v = reinterpret_cast<uint32_t*>(tags + t * LY.tag_size + 16);
                    if (v[1] != 0 && v[1] < 1000) v[0] += 100 * v[1];
                }
        }
        static const uint8_t zero16[16] = {};
        sc.src_name_id = std::memcmp(src + LY.item_name, zero16, 16) ? fnv(src + LY.item_name, 16) : 0;
        sc.src_desc_id = std::memcmp(src + LY.item_desc, zero16, 16) ? fnv(src + LY.item_desc, 16) : 0;
        std::memcpy(it + LY.item_name, sc.ng, 16);                     // name: its own (the loca hooks give its text)
        std::memcpy(it + LY.item_desc, sc.dg, 16);                     // description: its own
        std::memcpy(it + at, sc.debug_name, name_len + 1);             // debugName
        set_rel(it + LY.item_debug_name, it + at, static_cast<uint32_t>(name_len));
        if (!game_insert(g_find_item, im, sc.id, &it, 8)) {
            say(fklog::kWarn, "%s: the shape could not go into the item list: not added", sc.debug_name);
            continue;
        }
        sc.item_ok = true;
        say(fklog::kInfo, "%s (id 0x%08x) added to an item list (FlameKit's ground materials list)", sc.debug_name, sc.id);
    }
}
// ---- FlameKit's big block shapes: 8 m (the 6 m ones were removed on 2026-11-29 19:47, see the rows below) (owner 2026-11-29 13:21-13:25: "these new shapes need to fit in with
// the existing scale and dimensions as the other pieces: 2, 4 so new shapes should fit multiples of these: 6, 8, 10";
// "duplicate all the existing block shapes, but add them in the bigger sizes"; "you'll need to add more menu's to for
// 6m and 8m block sizes") ----
// A building shape is a VoxelBlueprintItem {itemId, size (cells of 0.5 m), data, isDataCompressed}: compressed = one bit
// per cell (x + y * sx + z * sx * sy, lowest bit first), set = filled. Each big shape is a copy of the game's 4 m shape
// of its kind (its item, with its own id, GUID, name, description and row tag) with its own cells, made here. The build
// menu shows them in a row of their own, "8m" (see the menu rows below), which picks shapes by the row tag.
// THE GUIDs BELOW ARE FIXED FOREVER.
// (owner 2026-11-29 13:25 / 18:42) the round shapes after the game's kinds (now 4m and 8m; 2m and 6m removed at 19:47-19:52), at the end of
// the existing rows ("theres no room for more rows? they need to go at the end of the existing rows"): curved walls
// (a quarter and a half circle), flat walls shaped like a quarter and a half circle, a round column, a round floor
// (18:54: the square pillar with a base and a cap taken out again, "its not that useful"); 18:59 "a full sphere, a half
// sphere and a quarter sphere", "they should be hollow, like a shell"; 19:02 "octagon shape might be useful too --
// hollow shell" (an octagon tower wall); 19:18 the sphere and the half sphere taken out ("you can easily build a full
// sphere with the quarter sphere"); 19:25 "we don't need the Curved wall (half) piece. the Octagon Wall could be
// reduced down to just a Quarter size" (a quarter of the octagon, as the quarter curved wall: four make the octagon);
// 20:26 the octagon taken out again ("remove 14 and 21"); 20:31-20:34 half arches: one with a square top ("keep the
// current half archs") and one "that doesn't have a square edge at the top"; 20:45 "lets add the cone roof idea and
// the barrel vault pieces" (a quarter of each: four make the round roof / two the tunnel); 20:48 "lets try your curved
// stair"; 21:08 the square half arch taken out again ("get rid of 17 and 28"); 21:19 a row of their own, "Extra",
// with a diagonal wall, a corner wall and a chimney in 2m, 4m and 8m ("put 2m 4m and 8m sizes all into one row");
// 21:40 the diagonal wall and the chimney taken out ("the only piece that looked right and made sense was the corner");
// 21:44 a T wall, a cross wall and a room (four walls) added, all in the Extra row ("put it all on one row for now");
// 21:58 the T and cross walls taken out ("keep the corner wall shape and the room cubes"); 22:05 "lets add the tunnel
// piece and the frame cube edge pieces"; 22:07 the room becomes a hollow cube ("all sides have a wall, but the inside
// is hollow"); 22:20 "rename "EXTRA" to "CUBES" and move the corner wall piece to a new row -- call the new row
// "EXTRAS"" (tag 7)
// (2026-11-30 08:49 "in the first row -- 1m -- I want to take a copy of the block in slot 5, which is a single cube
// terrain block and we need to make it a longer rectangle 1 row of block high by 4 blocks long, that would go in slot
// 6 and then in slot 7, we need the same thing, but make it 8 blocks long") kRect4, kRect8: copies of the game's
// terrain "Cube 1m" (Blueprint_Terrain_Whitebox_1x1m_Cube), 1 x 1 m and 4 or 8 m long, in the game's 1M row after it
// (kKeepRow: its own row tag stays, sort 6 and 7 (09:59); the row has Block 0.5m 1, Roof 0.5m 2, Terrain 0.5m 3, Wall Blocks
// 1m 4, Cube 1m 4)
// (09:39 "in the 2m row, slot 6, there is a "column" piece. its one cube long, by 4 cubes high. we need to copy
// this piece and put a new one into the "extras" row. the copy will be one cube long by 8 cubes high. this piece can go
// in the very beginning of that row") kThinColumn: the game's Column 2m (1 x 4 x 1 cells) 8 cells high
// (09:59 "add a 0.5 sized block that's 4m long. this block can be put in front of the 2 new blocks ... in front of the
// "Rectangle 4m" block. needs to be able to have preview and rotate") kRectThin: a ground shape 1 x 1 x 8 cells, as the
// Rectangles (sort 5; the Rectangles 6 and 7)
enum BigKind { kFoundation, kWall, kWindow, kDoor, kBeam, kColumn, kCeiling, kStair, kWallRoof, kWallRoofInv,
               kCurveQuarter, kFlatQuarter, kFlatHalf, kRoundColumn, kRoundFloor, kQuarterSphere, kRoundHalfArch, kConeRoof, kBarrelVault, kCurvedStair, kCornerWall, kRoomWalls, kTunnel, kFrame,
               kRect4, kRect8, kThinColumn, kRectThin, kBigKinds };
constexpr int kFirstRound = kCurveQuarter;
constexpr int kKeepRow = -1;
// a ground (terrain) shape: one byte per cell (0xff filled), the source's own ground material list; its preview is its
// equipment.terrainVoxelObject (+0x468, a VoxelModelResource, isTerrain 1, 0xff per filled cell; the Cube 1m's 2 x 2 x
// 2): (owner 09:48 "they only show the preview as one cube") the model getter gives FlameKit's, as for the big shapes)
constexpr bool terrain_kind(int kind) { return kind == kRect4 || kind == kRect8 || kind == kRectThin; }
struct BigShape {
    const char *guid, *clone_of, *debug_name, *label;  // label: the size, after the game's name ("Wall 8m")
    BigKind kind;
    int cells;  // the size in cells (8 = 4 m, 16 = 8 m)
    int row;    // its tag (kRowTagGuid): 1 the 8m row; 3, 5 the round shapes of 4m, 8m; 6 the Cubes row; 7 the Extras row;
                // kKeepRow: its source's row (the 1M row), at kRectSort
    uint8_t g[16], sg[16], ng[16], dg[16];
    uint32_t id, src_id, src_size, name_id, desc_id;
    std::atomic<uint32_t> src_name_id{0}, src_desc_id{0};
    std::atomic<bool> item_ok{false};
    // its aiming preview (the player's game): equipment.voxelObject (+0x354) becomes its own GUID (mg, the item's GUID
    // with two bytes changed); the game's lookups of that GUID are answered with the source's (smg), and the preview
    // model's cells with FlameKit's (model, a VoxelModelResource made here)
    uint8_t mg[16]{}, smg[16]{};
    uint8_t* model = nullptr;
};
// the game's 4 m shapes (the 4M row of the build menu)
#define FK_FOUNDATION_4M "64360778-339e-40bd-a9d6-d1cc847dd524"
#define FK_WALL_4M "fa3f5fc2-ab7a-45bc-b5db-36dcb2fa91f6"
#define FK_WALL_2M "f0bde458-423e-45f7-9695-0aa404e7aadf"  // the 2M row's wall (the round 2m shapes' source)
#define FK_WINDOW_4M "1bd991dc-c7d4-4a55-b653-67fbd9ba0d0a"
#define FK_DOOR_4M "74cf7092-c244-49a4-87bf-7e95641037ba"
#define FK_BEAM_4M "d7db7f93-37cd-477f-acba-c763b23306bd"
#define FK_COLUMN_4M "903833be-1ae9-47a1-93f9-1ae5c9bd8766"
#define FK_CEILING_4M "5b859e75-e6cd-4d44-aa10-898191f6d46c"
#define FK_STAIR_4M "f20cc07b-f140-491b-82be-ccd8a8672c4f"
#define FK_WALLROOF_4M "78d0b023-701f-41e3-9e45-3fda1e0745a7"
#define FK_WALLROOFINV_4M "22a185a9-4180-481a-8168-48091ec99aa6"
#define FK_COLUMN_2M "490d3c99-87c1-490c-b376-2aaf0f8c1ffe"  // the 2M row's Column (Blueprint_Voxel_Block_Column_2m, 1 x 4 x 1)
#define FK_CUBE_1M "c80d4694-ae85-4817-b333-5fb2cfeae263"
#define FK_TERRAIN_CUBE_2M "b8d67307-2253-4bbc-a090-35cdd1758a16"  // the 2M row's terrain 2x2 Cube (the Rectangles' placing)  // the 1M row's terrain Cube 1m (Blueprint_Terrain_Whitebox_1x1m_Cube)
BigShape kBig[] = {
    {"aab908ac-382a-4fea-9522-5874f8ca0b8f", FK_FOUNDATION_4M, "Blueprint_Voxel_Block_Foundation_8m_FK", "8m", kFoundation, 16, 1},
    {"c1c32424-ac0a-4db4-876d-25293f48fe8a", FK_WALL_4M, "Blueprint_Voxel_Block_Wall_Straight_8m_FK", "8m", kWall, 16, 1},
    {"a1d9f5e4-7bdc-44f8-bde5-57849a16c846", FK_WINDOW_4M, "Blueprint_Voxel_Block_Wall_Window_8m_FK", "8m", kWindow, 16, 1},
    {"3e0392b5-938b-4971-8b54-ddba028afdbe", FK_DOOR_4M, "Blueprint_Voxel_Block_Wall_Door_8m_FK", "8m", kDoor, 16, 1},
    {"56aed777-ba1b-4b9e-8b39-351bd7cabb18", FK_BEAM_4M, "Blueprint_Voxel_Block_Wall_Door_8m_large_beam_FK", "8m", kBeam, 16, 1},
    {"ca1fec43-7947-4734-9258-4915c0a89e3c", FK_COLUMN_4M, "Blueprint_Voxel_Block_Column_8m_FK", "8m", kColumn, 16, 1},
    {"53f17688-150f-4b1c-989b-3506f8cced7a", FK_CEILING_4M, "Blueprint_Voxel_Block_Ceiling_8m_FK", "8m", kCeiling, 16, 1},
    {"f968d8b7-0bd2-43ab-8ae7-b29e84d8e3de", FK_STAIR_4M, "Blueprint_Voxel_Block_Stair_Straight_8m_FK", "8m", kStair, 16, 1},
    {"652198e1-d736-4ad4-afce-8cd94284ae3b", FK_WALLROOF_4M, "Blueprint_Voxel_Block_Wall_Roof_8m_FK", "8m", kWallRoof, 16, 1},
    {"dcea4f15-7f87-4460-9869-cea55fe75363", FK_WALLROOFINV_4M, "Blueprint_Voxel_Block_Wall_Roof_Inverted_8m_FK", "8m", kWallRoofInv, 16, 1},
    // the round shapes (copies of the game's 2 m wall for 2m, of its 4 m wall for the others), by size
    {"637c7e98-d6cf-478b-80cd-3b051a863f79", FK_WALL_4M, "Blueprint_Voxel_Round_Wall_Curved_Quarter_4m_FK", "4m", kCurveQuarter, 8, 3},
    {"3712b9fa-3739-4d24-822b-7d15570cf49c", FK_WALL_4M, "Blueprint_Voxel_Round_Wall_Quarter_Circle_4m_FK", "4m", kFlatQuarter, 8, 3},
    {"c13fe6cc-f295-44f6-9dcd-3142b9bf86f2", FK_WALL_4M, "Blueprint_Voxel_Round_Wall_Half_Circle_4m_FK", "4m", kFlatHalf, 8, 3},
    {"155953fa-bffb-4162-b274-4d03e4335ec1", FK_WALL_4M, "Blueprint_Voxel_Round_Column_Round_4m_FK", "4m", kRoundColumn, 8, 3},
    {"0290c902-f1f2-4203-871e-5818f0895d3d", FK_WALL_4M, "Blueprint_Voxel_Round_Floor_Round_4m_FK", "4m", kRoundFloor, 8, 3},
    {"ef56aeaa-5d86-436e-aa44-3f79b225d6d3", FK_WALL_4M, "Blueprint_Voxel_Round_Sphere_Quarter_4m_FK", "4m", kQuarterSphere, 8, 3},
    {"4aad8695-0756-479c-855b-c860b575dd58", FK_WALL_4M, "Blueprint_Voxel_Round_Arch_Half_Round_4m_FK", "4m", kRoundHalfArch, 8, 3},
    {"d6ecf9e2-5281-4e48-a5f7-b2ddf02160f8", FK_WALL_4M, "Blueprint_Voxel_Round_Roof_Cone_Quarter_4m_FK", "4m", kConeRoof, 8, 3},
    {"3da0b7fc-a461-4964-90b4-e47a458e8a9a", FK_WALL_4M, "Blueprint_Voxel_Round_Vault_Barrel_Quarter_4m_FK", "4m", kBarrelVault, 8, 3},
    {"cda65c76-ec22-40c6-aa58-c9dbb4dedb65", FK_WALL_4M, "Blueprint_Voxel_Round_Stair_Curved_Quarter_4m_FK", "4m", kCurvedStair, 8, 3},
    {"58ac7c81-bc04-4c6e-84e6-4b94ed4898f1", FK_WALL_4M, "Blueprint_Voxel_Round_Wall_Curved_Quarter_8m_FK", "8m", kCurveQuarter, 16, 5},
    {"e9f233d1-d24e-45bc-9480-8faf301c902f", FK_WALL_4M, "Blueprint_Voxel_Round_Wall_Quarter_Circle_8m_FK", "8m", kFlatQuarter, 16, 5},
    {"c774edb5-f192-435a-8132-b3264c50dcbd", FK_WALL_4M, "Blueprint_Voxel_Round_Wall_Half_Circle_8m_FK", "8m", kFlatHalf, 16, 5},
    {"ef6ffb0e-2b40-463b-b1d7-07869d2a055f", FK_WALL_4M, "Blueprint_Voxel_Round_Column_Round_8m_FK", "8m", kRoundColumn, 16, 5},
    {"e51f6f81-3856-4889-bfb5-f6e82fd7e0e7", FK_WALL_4M, "Blueprint_Voxel_Round_Floor_Round_8m_FK", "8m", kRoundFloor, 16, 5},
    {"935a8913-bc82-46f1-97ef-706145c0e9b4", FK_WALL_4M, "Blueprint_Voxel_Round_Sphere_Quarter_8m_FK", "8m", kQuarterSphere, 16, 5},
    {"cd9cfe7e-71f9-4374-acfa-52f19722b7fc", FK_WALL_4M, "Blueprint_Voxel_Round_Arch_Half_Round_8m_FK", "8m", kRoundHalfArch, 16, 5},
    {"037d79a4-fc37-4cf3-8681-57b6a164f9d5", FK_WALL_4M, "Blueprint_Voxel_Round_Roof_Cone_Quarter_8m_FK", "8m", kConeRoof, 16, 5},
    {"59a7b72f-4a9c-4061-b68f-f744aabe6d19", FK_WALL_4M, "Blueprint_Voxel_Round_Vault_Barrel_Quarter_8m_FK", "8m", kBarrelVault, 16, 5},
    {"2c4d48b5-4708-401f-be1a-cc4a8f06b8f7", FK_WALL_4M, "Blueprint_Voxel_Round_Stair_Curved_Quarter_8m_FK", "8m", kCurvedStair, 16, 5},
    // the Extra row (tag 6): by kind, each in 2m, 4m, 8m
    {"ce7c12a5-ffd4-44b4-beee-45b43f91b315", FK_WALL_2M, "Blueprint_Voxel_Extra_Wall_Corner_2m_FK", "2m", kCornerWall, 4, 7},
    {"94fba7fa-0246-4614-99fa-21db126ff9ff", FK_WALL_4M, "Blueprint_Voxel_Extra_Wall_Corner_4m_FK", "4m", kCornerWall, 8, 7},
    {"e8cccc79-debb-47bc-83a4-0be584504ec5", FK_WALL_4M, "Blueprint_Voxel_Extra_Wall_Corner_8m_FK", "8m", kCornerWall, 16, 7},
    {"a6fcabbe-c502-4149-b605-fc150aa50a10", FK_WALL_2M, "Blueprint_Voxel_Extra_Walls_Room_2m_FK", "2m", kRoomWalls, 4, 6},
    {"40670474-ac34-4264-80eb-bc165740b000", FK_WALL_4M, "Blueprint_Voxel_Extra_Walls_Room_4m_FK", "4m", kRoomWalls, 8, 6},
    {"9e5846d5-c935-47ef-a8e7-7f5156ada7f9", FK_WALL_4M, "Blueprint_Voxel_Extra_Walls_Room_8m_FK", "8m", kRoomWalls, 16, 6},
    {"9d254817-07b6-4064-aa32-a778a70eb4a3", FK_WALL_2M, "Blueprint_Voxel_Extra_Tunnel_2m_FK", "2m", kTunnel, 4, 6},
    {"69d79472-f4b3-4d3b-8817-b748e4e71ca1", FK_WALL_4M, "Blueprint_Voxel_Extra_Tunnel_4m_FK", "4m", kTunnel, 8, 6},
    {"88d1d763-97e3-463c-8c5b-6f9cc8bae6af", FK_WALL_4M, "Blueprint_Voxel_Extra_Tunnel_8m_FK", "8m", kTunnel, 16, 6},
    {"0c3e9c7f-ff8c-42b4-92d6-d041ecebdd4a", FK_WALL_2M, "Blueprint_Voxel_Extra_Frame_2m_FK", "2m", kFrame, 4, 6},
    {"af4c7a39-17ce-4278-90b4-c4e4e3deda7b", FK_WALL_4M, "Blueprint_Voxel_Extra_Frame_4m_FK", "4m", kFrame, 8, 6},
    {"82202413-d332-412a-9861-d4211216ed68", FK_WALL_4M, "Blueprint_Voxel_Extra_Frame_8m_FK", "8m", kFrame, 16, 6},
    // the Extras row, first: the 2m Column 4 m high (cells: the height)
    {"e45d83d8-75e7-4de4-96be-5e2cb01d1ca3", FK_COLUMN_2M, "Blueprint_Voxel_Extra_Column_Thin_4m_FK", "4m", kThinColumn, 8, 7},
    // the 1M row (the game's): the terrain Cube 1m made 4 and 8 m long (cells: the length)
    {"8e72d76f-8761-4f0f-957f-099defa1cf6e", FK_CUBE_1M, "Blueprint_Terrain_Whitebox_05x4m_Rectangle_FK", "4m", kRectThin, 8, kKeepRow},
    {"cb714ad7-876d-43c2-894d-d3f013d28c41", FK_CUBE_1M, "Blueprint_Terrain_Whitebox_1x4m_Rectangle_FK", "4m", kRect4, 8, kKeepRow},
    {"1307b7d1-164d-4931-a706-09501cce6455", FK_CUBE_1M, "Blueprint_Terrain_Whitebox_1x8m_Rectangle_FK", "8m", kRect8, 16, kKeepRow},
};
constexpr int kBigCount = sizeof(kBig) / sizeof(kBig[0]);
// The rows' tags (an item tag {GUID, sort value}: the menu fills a row with the shapes that have its tag) and labels.
// 2..5: the round shapes of 2m, 4m, 6m, 8m (19:47: in rows of their own; 0 (6m), 2 (2m round) and 4 (6m round) are no longer used)
constexpr int kRowTags = 8;
const char* const kRowTagGuid[kRowTags] = {"27fe9be0-9c3c-4b40-83d5-188578861091", "4c9c12a2-3c5b-4815-8923-2d82434a94cb",
                                           "58abf87a-5cb5-408d-8f91-66e1c3f0c2f4", "9ea013e1-a6cc-4af3-9354-70e7a690e880", "ac146d62-c96d-46a2-8931-b796c6781ccf", "1c7d93d8-03f2-42db-9c8a-c8eb3224d54b",
                                           "2adae02a-7c97-4264-b73d-23407cafebfe", "e0cb8b5d-dace-4526-8337-c75fe9622b22"};
// (owner 19:47 "lets completely get rid of the 6m size row, and add the new curved pieces to their own rows": a row
// longer than about 18 shapes is drawn past the menu's edge without scrolling, and the new pieces at a row's end were
// out of sight) The rows FlameKit adds after the 4M row: 8M, then the round shapes of 2m, 4m and 8m. Their tag (by
// kRowTagGuid index; 0, the 6m row's, and 4, the round 6m shapes', are no longer used) and label.
// (19:52 "completely get rid of any 2m sized pieces cause the resolution is so bad on them": no 2m round row)
constexpr int kAddedRows = 5;
const int kAddedRowTag[kAddedRows] = {1, 3, 5, 6, 7};  // 6: the Cubes row (the Extra row of 21:19), 7: the Extras row
const char* const kRowLabelGuid[kAddedRows] = {"efae71a1-ab8b-4877-933d-51b3b68d7cd2", "6759a904-8871-41e6-b270-f261176ca57b", "06702de7-068a-41e2-ba26-027936b453c9", "1930a322-4742-4aef-93f7-5280a6c47d61", "d692c594-3a20-4d0e-9b57-419874c1d883"};
const char* const kRowLabelText[kAddedRows] = {"8m ", "4m Round ", "8m Round ", "Cubes ", "Extras "};  // as the game's "4m "
uint8_t g_row_tag[kRowTags][16], g_row_label[kAddedRows][16];
uint32_t g_row_label_id[kAddedRows] = {};
// the game's 4M row tag (its items' tag; menu GUID 0x141d8a9b8) and the 4M label's text id ("4m ")
const uint8_t kTag4m[16] = {0x6c, 0x67, 0x3c, 0x9a, 0x8e, 0x00, 0xa4, 0x4a, 0xac, 0xde, 0xaf, 0x2a, 0x9a, 0x98, 0x6b, 0x75};
// the game's 2M row tag (8e92d645-6a00-45d1-9d7c-8dbcd1ea5c4c: the round 2m shapes' source has it)
const uint8_t kTag2m[16] = {0x45, 0xd6, 0x92, 0x8e, 0x00, 0x6a, 0xd1, 0x45, 0x9d, 0x7c, 0x8d, 0xbc, 0xd1, 0xea, 0x5c, 0x4c};

// the game's 1M row tag (9106f01c-48a2-4cb5-9509-77e94668f456) and the Rectangles' places in it (after the Cube 1m, 4)
const uint8_t kTag1m[16] = {0x1c, 0xf0, 0x06, 0x91, 0xa2, 0x48, 0xb5, 0x4c, 0x95, 0x09, 0x77, 0xe9, 0x46, 0x68, 0xf4, 0x56};
constexpr int32_t kRectSort[3] = {5, 6, 7};  // kRectThin, kRect4, kRect8
constexpr uint32_t kLabel4mId = 0x25c0ee1cu;
// the game's BuildingDefaultMaterials reference (the block shapes' +0x4a4; menu GUID 0x141d8a7d8)
const uint8_t kBuildingPoolRef[16] = {0x52, 0x84, 0xb2, 0x81, 0xd2, 0x7d, 0x55, 0x4c, 0xbd, 0xf1, 0xe1, 0xb8, 0x07, 0x02, 0x6e, 0x2e};

// The cells of a big shape (size n cells; walls one cell thick, as the game's): the game's 4 m shape of the kind made
// n cells big, its openings in proportion (the 4 m window: 2 x 3 cells from 2 up; the 4 m door: 4 x 5 from the bottom).
struct Cells {
    uint32_t sx = 0, sy = 0, sz = 0;
    std::vector<uint8_t> bits;
    void make(uint32_t x, uint32_t y, uint32_t z) {
        sx = x; sy = y; sz = z;
        bits.assign((static_cast<size_t>(x) * y * z + 7) / 8, 0);
    }
    void set(uint32_t x, uint32_t y, uint32_t z) {
        const size_t i = x + static_cast<size_t>(y) * sx + static_cast<size_t>(z) * sx * sy;
        bits[i >> 3] |= static_cast<uint8_t>(1u << (i & 7));
    }
};
// The round shapes' cells (walls one cell thick, as the game's; curves are stepped, as the whole game is). The same
// rules as tools/content/fk_blocks/round_icons/shapes.py (their icons).
// A ring one cell thick (an nx x nz grid, centre cx, cz and outer radius r in cells): the cells whose centre is between
// r - 1 and r; where two cells touch only at a corner, the farther of the two cells between them is added (no gaps).
std::vector<uint8_t> ring_cells(int nx, int nz, double cx, double cz, double r) {
    std::vector<uint8_t> on(static_cast<size_t>(nx) * nz, 0);
    auto dist = [&](int x, int z) { return std::hypot(x + 0.5 - cx, z + 0.5 - cz); };
    for (int z = 0; z < nz; ++z)
        for (int x = 0; x < nx; ++x) {
            const double d = dist(x, z);
            if (d >= r - 1 && d < r) on[x + z * nx] = 1;
        }
    for (bool changed = true; changed;) {
        changed = false;
        for (int z = 0; z < nz; ++z)
            for (int x = 0; x < nx; ++x) {
                if (!on[x + z * nx]) continue;
                for (int dz : {-1, 1})
                    for (int dx : {-1, 1}) {
                        const int x2 = x + dx, z2 = z + dz;
                        if (x2 < 0 || z2 < 0 || x2 >= nx || z2 >= nz || !on[x2 + z2 * nx] || on[x2 + z * nx] || on[x + z2 * nx]) continue;
                        if (dist(x2, z) >= dist(x, z2)) on[x2 + z * nx] = 1;
                        else on[x + z2 * nx] = 1;
                        changed = true;
                    }
            }
    }
    return on;
}
bool in_disc(int x, int z, double cx, double cz, double r) { return std::hypot(x + 0.5 - cx, z + 0.5 - cz) <= r; }
// A hollow sphere one cell thick (centre cx, cy, cz and radius r in cells; owner 18:59 "like a shell"): the cells the
// sphere's surface passes through (no holes), in an nx x ny x nz box (the half and quarter spheres: the box cuts it).
void shell_cells(Cells& c, uint32_t nx, uint32_t ny, uint32_t nz, double cx, double cy, double cz, double r) {
    c.make(nx, ny, nz);
    for (uint32_t z = 0; z < nz; ++z)
        for (uint32_t y = 0; y < ny; ++y)
            for (uint32_t x = 0; x < nx; ++x) {
                const double p[3] = {double(x), double(y), double(z)}, q[3] = {cx, cy, cz};
                double near2 = 0, far2 = 0;
                for (int i = 0; i < 3; ++i) {
                    const double n = std::max(p[i], std::min(q[i], p[i] + 1)) - q[i];  // the cell's nearest point
                    const double f = (std::fabs(p[i] - q[i]) > std::fabs(p[i] + 1 - q[i]) ? p[i] : p[i] + 1) - q[i];
                    near2 += n * n;
                    far2 += f * f;
                }
                if (std::sqrt(near2) <= r && r <= std::sqrt(far2)) c.set(x, y, z);
            }
}
void round_cells(Cells& c, BigKind kind, uint32_t N) {
    const int n = static_cast<int>(N);
    switch (kind) {
    case kCurveQuarter: {  // a quarter circle around the corner, radius N, N high
        c.make(N, N, N);
        const std::vector<uint8_t> on = ring_cells(n, n, 0, 0, n);
        for (int z = 0; z < n; ++z)
            for (int x = 0; x < n; ++x)
                if (on[x + z * n])
                    for (uint32_t y = 0; y < N; ++y) c.set(x, y, z);
        break;
    }
    case kFlatQuarter:  // a flat wall: a quarter circle of radius N from its lower left corner
        c.make(N, N, 1);
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
                if (in_disc(x, y, 0, 0, n)) c.set(x, y, 0);
        break;
    case kFlatHalf:  // a flat wall: a half circle N across, N / 2 high
        c.make(N, N / 2, 1);
        for (int y = 0; y < n / 2; ++y)
            for (int x = 0; x < n; ++x)
                if (in_disc(x, y, n / 2.0, 0, n / 2.0)) c.set(x, y, 0);
        break;
    case kRoundColumn: {  // N high, N / 2 across (at least 2 m: a 1 m column cannot be round)
        const int d = std::max(4, n / 2);
        c.make(d, N, d);
        for (int z = 0; z < d; ++z)
            for (int x = 0; x < d; ++x)
                if (in_disc(x, z, d / 2.0, d / 2.0, d / 2.0))
                    for (uint32_t y = 0; y < N; ++y) c.set(x, y, z);
        break;
    }
    case kRoundFloor:  // a round floor N across, one cell thick (as the ceiling)
        c.make(N, 1, N);
        for (int z = 0; z < n; ++z)
            for (int x = 0; x < n; ++x)
                if (in_disc(x, z, n / 2.0, n / 2.0, n / 2.0)) c.set(x, 0, z);
        break;
    case kQuarterSphere:  // half of the dome: N across, N / 2 high and deep, open at the bottom and the back
        shell_cells(c, N, N / 2, N / 2, n / 2.0, 0, 0, n / 2.0 - 0.5);
        break;
    case kRoundHalfArch: {  // half of a round arch: a quarter circle band N / 4 wide around an opening of radius
                            // N - N / 4 in the lower corner (round inside and outside)
        c.make(N, N, 1);
        const double r = n - n / 4;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const double d = std::hypot(x + 0.5, y + 0.5);
                if (d > r && d <= n) c.set(x, y, 0);
            }
        break;
    }
    case kConeRoof: {  // a quarter of a cone roof, a shell one cell thick: its point above the corner, N up; its edge N
                       // from the corner (the cells the cone's surface passes through: no holes)
        c.make(N, N, N);
        for (int z = 0; z < n; ++z)
            for (int x = 0; x < n; ++x) {
                const double dmin = std::hypot(double(x), double(z)), dmax = std::hypot(x + 1.0, z + 1.0);
                if (dmin >= n) continue;
                const double lo = n * (1 - std::min(dmax, double(n)) / n), hi = n * (1 - dmin / n);
                for (int y = static_cast<int>(std::floor(lo)); y < static_cast<int>(std::ceil(hi)); ++y)
                    if (y >= 0 && y < n) c.set(x, y, z);
            }
        break;
    }
    case kBarrelVault: {  // a quarter of a tunnel's ceiling: the quarter curved wall's arc standing up, N long
        c.make(N, N, N);
        const std::vector<uint8_t> on = ring_cells(n, n, 0, 0, n);  // (x, y)
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
                if (on[x + y * n])
                    for (uint32_t z = 0; z < N; ++z) c.set(x, y, z);
        break;
    }
    case kTunnel:  // a square tube along x: floor, ceiling and two walls, open at both ends
    case kFrame: {  // the cube's twelve edges as beams one cell thick
        c.make(N, N, N);
        auto e = [&](uint32_t v) { return v == 0 || v == N - 1 ? 1 : 0; };
        for (uint32_t z = 0; z < N; ++z)
            for (uint32_t y = 0; y < N; ++y)
                for (uint32_t x = 0; x < N; ++x)
                    if (kind == kTunnel ? (e(y) || e(z)) : (e(x) + e(y) + e(z) >= 2)) c.set(x, y, z);
        break;
    }
    case kCornerWall: {  // two walls in an L, N long and N high
        c.make(N, N, N);
        for (int z = 0; z < n; ++z)
            for (int x = 0; x < n; ++x)
                if (x == 0 || z == 0)
                    for (uint32_t y = 0; y < N; ++y) c.set(x, y, z);
        break;
    }
    case kRoomWalls: {  // a hollow cube: all six sides one cell thick, hollow inside (22:07; was four walls)
        c.make(N, N, N);
        for (int z = 0; z < n; ++z)
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x)
                    if (x == 0 || y == 0 || z == 0 || x == n - 1 || y == n - 1 || z == n - 1) c.set(x, y, z);
        break;
    }
    case kCurvedStair:  // a quarter turn of stairs around the corner, from N / 2 to N out: N steps of one cell (the
                        // first at the x axis, the last at the z axis), each on a slab two cells thick
        c.make(N, N, N);
        for (int z = 0; z < n; ++z)
            for (int x = 0; x < n; ++x) {
                const double d = std::hypot(x + 0.5, z + 0.5);
                if (d < n / 2.0 || d >= n) continue;
                const int h = std::min(n, static_cast<int>(std::atan2(z + 0.5, x + 0.5) / (3.14159265358979323846 / 2) * n) + 1);
                for (int y = std::max(0, h - 2); y < h; ++y) c.set(x, y, z);
            }
        break;
    default:
        break;
    }
}
Cells big_cells(BigKind kind, int n) {
    Cells c;
    const uint32_t N = static_cast<uint32_t>(n);
    switch (kind) {
    case kFoundation:  // 4 m: 8 x 4 x 8 (2 m high): the same height
        c.make(N, 4, N);
        for (uint32_t z = 0; z < N; ++z)
            for (uint32_t y = 0; y < 4; ++y)
                for (uint32_t x = 0; x < N; ++x) c.set(x, y, z);
        break;
    case kWall: case kWindow: case kDoor: case kWallRoof: case kWallRoofInv: {
        c.make(N, N, 1);
        // openings: window N/4 wide, 3N/8 high, from N/4 up; door N/2 wide, 5N/8 high (rounded), from the bottom
        const uint32_t ww = N / 4, wh = (3 * N + 4) / 8, wy = N / 4, wx = (N - ww) / 2;
        const uint32_t dw = N / 2, dh = (5 * N + 4) / 8, dx = (N - dw) / 2;
        for (uint32_t y = 0; y < N; ++y)
            for (uint32_t x = 0; x < N; ++x) {
                bool on = true;
                if (kind == kWindow) on = !(x >= wx && x < wx + ww && y >= wy && y < wy + wh);
                if (kind == kDoor) on = !(x >= dx && x < dx + dw && y < dh);
                if (kind == kWallRoof) on = x + y < N - 1;   // 4 m: row y has 7 - y cells from the left
                if (kind == kWallRoofInv) on = x + y > N - 1;
                if (on) c.set(x, y, 0);
            }
        break;
    }
    case kBeam:  // 4 m: 8 x 1 x 1
        c.make(N, 1, 1);
        for (uint32_t x = 0; x < N; ++x) c.set(x, 0, 0);
        break;
    case kColumn:  // 4 m: 2 x 8 x 2 (1 m thick): the same thickness
        c.make(2, N, 2);
        for (uint32_t z = 0; z < 2; ++z)
            for (uint32_t y = 0; y < N; ++y)
                for (uint32_t x = 0; x < 2; ++x) c.set(x, y, z);
        break;
    case kCeiling:  // 4 m: 8 x 1 x 8
        c.make(N, 1, N);
        for (uint32_t z = 0; z < N; ++z)
            for (uint32_t x = 0; x < N; ++x) c.set(x, 0, z);
        break;
    case kStair:  // 4 m: 8 x 8 x 8, the diagonal x = 7 - y on every z (the game makes the steps from it)
        c.make(N, N, N);
        for (uint32_t z = 0; z < N; ++z)
            for (uint32_t y = 0; y < N; ++y) c.set(N - 1 - y, y, z);
        break;
    case kThinColumn:  // the Column 2m (1 x 4 x 1) N cells high
        c.make(1, N, 1);
        for (uint32_t y = 0; y < N; ++y) c.set(0, y, 0);
        break;
    case kRectThin:  // 0.5 m thick, N cells long
        c.make(N, 1, 1);
        for (uint32_t x = 0; x < N; ++x) c.set(x, 0, 0);
        break;
    case kRect4: case kRect8:  // the Cube 1m (2 x 2 x 2) N cells long
        c.make(N, 2, 2);
        for (uint32_t z = 0; z < 2; ++z)
            for (uint32_t y = 0; y < 2; ++y)
                for (uint32_t x = 0; x < N; ++x) c.set(x, y, z);
        break;
    default:
        round_cells(c, kind, N);
        break;
    }
    return c;
}

bool big_layout_ok(const uint8_t* src, uint32_t size, bool terrain) {
    if (!gl::ok(gl::kItems)) return false;
    const uint8_t* name = rel(src + LY.item_debug_name);
    const uint32_t n = rel_n(src + LY.item_debug_name);
    if (!name || n < 16 || n > 127 || name < src + LY.item_size || name + n > src + size) return false;
    if (terrain) {  // a ground shape: its material list is the game's TerrainMaterials (any non-empty reference)
        static const uint8_t zero[16] = {};
        return n >= 18 && std::memcmp(name, "Blueprint_Terrain_", 18) == 0 && std::memcmp(src + LY.eq_pool, zero, 16) != 0;
    }
    if (std::memcmp(name, "Blueprint_Voxel_", 16) != 0) return false;
    return std::memcmp(src + LY.eq_pool, kBuildingPoolRef, 16) == 0;  // a block shape (the game's building list)
}
std::atomic<int> g_collider_bad{0};  // big pieces whose placement boxes could not all be scaled (below)
void ensure_big_items(uint8_t* reg, const KMap& im) {
    for (BigShape& bs : kBig) {
        if (find_key(im, bs.id) >= 0) {
            bs.item_ok = true;
            continue;
        }
        const int64_t s = find_key(im, bs.src_id);
        const uint8_t* src = s >= 0 ? *reinterpret_cast<uint8_t**>(im.vals() + s * 8) : nullptr;
        if (!src || *reinterpret_cast<const uint32_t*>(src + LY.item_id) != bs.src_id || std::memcmp(src + LY.item_guid, bs.sg, 16) != 0) {
            say(fklog::kWarn, "%s: its source shape %s is not in the item list as expected: not added", bs.debug_name, bs.clone_of);
            continue;
        }
        uint32_t size = bs.src_size;
        if (size < LY.item_size || size > (1u << 20)) size = resource_size(reg, src);
        if (size < LY.item_size || size > (1u << 20) || !big_layout_ok(src, size, terrain_kind(bs.kind))) {
            say(fklog::kWarn, "%s: its source shape is not laid out as expected (size %u): not added", bs.debug_name, size);
            continue;
        }
        const size_t name_len = std::strlen(bs.debug_name), at = (size + 15) & ~size_t(15);
        uint8_t* it = static_cast<uint8_t*>(alloc(at + name_len + 16));
        if (!it) continue;
        std::memcpy(it, src, size);
        if (terrain_kind(bs.kind)) {
            // (owner 09:49: the Rectangles did not turn) The Cube 1m is set up as a brush (it repeats while held, no
            // blueprint config, isBuildingVoxel set, its own cursor): its equipment's behaviour comes from the game's
            // terrain 2x2 Cube instead (a normal ground shape that turns): repeatActionWhenPressed, cursorConfig's plain
            // fields (autoCenterPivot up to allowedVoxels: pivot, rotation, actions), cursorVfx, defaultVerticalPlacementOffset,
            // voxelData.isBuildingVoxel, voxelBlueprintConfig. Its tags, name and the rest stay the Cube 1m's.
            static uint8_t cube2_guid[16];
            static const bool parsed = emf::parse_guid(FK_TERRAIN_CUBE_2M, cube2_guid);
            const int64_t c2 = parsed ? find_key(im, fnv(cube2_guid, 16)) : -1;
            const uint8_t* cube2 = c2 >= 0 ? *reinterpret_cast<uint8_t**>(im.vals() + c2 * 8) : nullptr;
            if (cube2 && std::memcmp(cube2 + LY.item_guid, cube2_guid, 16) == 0) {
                it[LY.eq_repeat] = cube2[LY.eq_repeat];
                std::memcpy(it + LY.eq_cursor_plain, cube2 + LY.eq_cursor_plain, LY.eq_cursor_plain_end - LY.eq_cursor_plain);  // (no blob arrays)
                std::memcpy(it + LY.eq_cursor_vfx, cube2 + LY.eq_cursor_vfx, 16);
                std::memcpy(it + LY.eq_vert_offset, cube2 + LY.eq_vert_offset, 4);
                it[LY.eq_is_building] = cube2[LY.eq_is_building];
                std::memcpy(it + LY.eq_blueprint_config, cube2 + LY.eq_blueprint_config, 16);
            } else {
                say(fklog::kWarn, "%s: the game's terrain 2x2 Cube was not found: it places as the Cube 1m (no turning)", bs.debug_name);
            }
        }
        *reinterpret_cast<uint32_t*>(it + LY.item_id) = bs.id;
        std::memcpy(it + LY.item_guid, bs.g, 16);
        static const uint8_t zero16[16] = {};
        bs.src_name_id = std::memcmp(src + LY.item_name, zero16, 16) ? fnv(src + LY.item_name, 16) : 0;
        bs.src_desc_id = std::memcmp(src + LY.item_desc, zero16, 16) ? fnv(src + LY.item_desc, 16) : 0;
        std::memcpy(it + LY.item_name, bs.ng, 16);
        std::memcpy(it + LY.item_desc, bs.dg, 16);
        // the row: its 4M (or 2M) tag becomes its own row tag (the sort value stays: the same order as the 4M row; the
        // round shapes after the game's ten, in their kind's order)
        bool tagged = false;
        if (uint8_t* tags = const_cast<uint8_t*>(rel(it + LY.item_tags))) {
            const uint32_t tn = rel_n(it + LY.item_tags);
            if (tags >= it && tags + tn * LY.tag_size <= it + size && tn < 32)
                for (uint32_t t = 0; t < tn; ++t)
                    if (bs.row == kKeepRow) {  // its source's row, after it
                        if (std::memcmp(tags + t * LY.tag_size, kTag1m, 16) == 0) {
                            const int32_t sort[2] = {kRectSort[bs.kind == kRectThin ? 0 : bs.kind == kRect4 ? 1 : 2], 1};
                            std::memcpy(tags + t * LY.tag_size + 16, sort, 8);
                            tagged = true;
                        }
                    } else if (std::memcmp(tags + t * LY.tag_size, kTag4m, 16) == 0 || std::memcmp(tags + t * LY.tag_size, kTag2m, 16) == 0) {
                        std::memcpy(tags + t * LY.tag_size, g_row_tag[bs.row], 16);
                        if (bs.kind >= kFirstRound) {  // by kind, then by size (the Extra row has three of each)
                            // (2026-11-30 09:25 "move all the "frame" types to the beginning of the row ... frame
                            // cubes, hollow cubes, tunnel cubes") the Cubes row: Frame, Hollow Cube, Tunnel
                            int order = bs.kind - kFirstRound;
                            if (bs.kind == kFrame) order = kRoomWalls - kFirstRound - 1;
                            if (bs.kind == kThinColumn) order = kCornerWall - kFirstRound - 1;  // the Extras row's first
                            const int32_t sort[2] = {(11 + order) * 100 + bs.cells, 1};
                            std::memcpy(tags + t * LY.tag_size + 16, sort, 8);
                        }
                        tagged = true;
                    }
        }
        if (!tagged) {
            say(fklog::kWarn, "%s: its source has no %s row tag: not added", bs.debug_name, bs.row == kKeepRow ? "1M" : "4M or 2M");
            continue;
        }
        // the source's preview model (see the model getter): voxelObject, or a ground shape's terrainVoxelObject
        std::memcpy(bs.smg, it + (terrain_kind(bs.kind) ? LY.eq_terrain_object : LY.eq_voxel_object), 16);
        if (!g_dedicated && g_preview_on.load() && !terrain_kind(bs.kind)) std::memcpy(it + LY.eq_voxel_object, bs.mg, 16);  // (off, see BigShape::mg)
        // (owner 14:16 "the blue outline that shows the size of the block and how it will be placed doesn't resize")
        // equipment.placementAABB and snappingAABB (min and max float3, metres; the 4 m
        // wall's 0..4 x 0..4 x 0..0.5): from 0 to its own size
        {
            const Cells c = big_cells(bs.kind, bs.cells);
            const float box[6] = {0.f, 0.f, 0.f, c.sx * 0.5f, c.sy * 0.5f, c.sz * 0.5f};
            // the source's box (its AABB max): the placement collider below has half of it
            float src_box[3];
            std::memcpy(src_box, it + LY.eq_place_max, 12);
            std::memcpy(it + LY.eq_place_min, box, 12);
            std::memcpy(it + LY.eq_place_max, box + 3, 12);
            std::memcpy(it + LY.eq_snap_min, box, 12);
            std::memcpy(it + LY.eq_snap_max, box + 3, 12);
            // (15:16: the preview stayed 4 m) equipment.placementColliders: the piece's placement collision boxes.
            // (2026-12-03 audit, owner 10:57 "MAKE SURE everything is looking bug free", 11:09 "Why isn't this fixed")
            // Read from the data files (tools/gamedata/colliders.py): placementColliders is an array of
            // ColliderResourceData (56 B each), whose dataArray (+0: int32 offset from the field, uint32 count) holds
            // entries of 12 B {shape type hash, int32 offset from the offset field, size}; a box (type 0x88154c34, 96 B)
            // has its centre at +0x08 (float3), its rotation at +0x14 and its half sizes at +0x50 (float3). The 4 m wall
            // is one box (centre 2, 2, 0.25; half 2, 2, 0.25); the window is 4 boxes round the opening, the door 3, the
            // stair 8 steps, the roofs 7. Before, only a box with exactly the source's half sizes was found and only its
            // half sizes changed: the window, door, stair and roofs kept the 4 m boxes, and the sized ones kept the 4 m
            // CENTRE (an 8m wall's box reached from -2 to 6 m instead of 0 to 8). Now every box is scaled per axis by
            // the piece's size over its source's: centre and half sizes.
            constexpr uint32_t kBoxShape = 0x88154c34u, kColliderData = 56;
            const float scale[3] = {src_box[0] > 0.f ? box[3] / src_box[0] : 1.f, src_box[1] > 0.f ? box[4] / src_box[1] : 1.f,
                                    src_box[2] > 0.f ? box[5] / src_box[2] : 1.f};
            uint8_t* const end = it + size;
            auto inside = [&](const uint8_t* p, size_t n) { return p >= it && p + n <= end; };
            uint8_t* col = const_cast<uint8_t*>(rel(it + LY.eq_colliders));
            const uint32_t ncol = rel_n(it + LY.eq_colliders);
            int boxes = 0, others = 0;
            bool bad = !col || !inside(col, static_cast<size_t>(ncol) * kColliderData) || ncol > 16;
            for (uint32_t c = 0; !bad && c < ncol; ++c) {
                uint8_t* cr = col + c * kColliderData;
                uint8_t* el = const_cast<uint8_t*>(rel(cr));
                const uint32_t nel = rel_n(cr);
                if (!el || nel > 64 || !inside(el, static_cast<size_t>(nel) * 12)) { bad = true; break; }
                for (uint32_t e = 0; e < nel; ++e) {
                    uint8_t* en = el + e * 12;
                    uint32_t type = 0, sz = 0;
                    int32_t off = 0;
                    std::memcpy(&type, en, 4);
                    std::memcpy(&off, en + 4, 4);
                    std::memcpy(&sz, en + 8, 4);
                    uint8_t* d = en + 4 + off;
                    if (type != kBoxShape || sz < 0x5c || !inside(d, 0x5c)) { ++others; continue; }
                    for (int axis = 0; axis < 3; ++axis) {
                        float v;
                        std::memcpy(&v, d + 0x08 + axis * 4, 4);
                        v *= scale[axis];
                        std::memcpy(d + 0x08 + axis * 4, &v, 4);
                        std::memcpy(&v, d + 0x50 + axis * 4, 4);
                        v *= scale[axis];
                        std::memcpy(d + 0x50 + axis * 4, &v, 4);
                    }
                    ++boxes;
                }
            }
            const bool done = !bad && boxes > 0 && others == 0;
            say(done ? fklog::kInfo : fklog::kWarn, "%s: placement collider: %d box(es) scaled x%.2f %.2f %.2f%s", bs.debug_name, boxes, scale[0],
                scale[1], scale[2], bad ? " - the collider data is NOT as expected: not all scaled" : others ? " - some shapes are not boxes: left as they were" : "");
            if (!done) ++g_collider_bad;
        }
        std::memcpy(it + at, bs.debug_name, name_len + 1);
        set_rel(it + LY.item_debug_name, it + at, static_cast<uint32_t>(name_len));
        if (!game_insert(g_find_item, im, bs.id, &it, 8)) {
            say(fklog::kWarn, "%s: the shape could not go into the item list: not added", bs.debug_name);
            continue;
        }
        bs.item_ok = true;
        say(fklog::kInfo, "%s (id 0x%08x) added to an item list (the %s row)", bs.debug_name, bs.id, bs.label);
    }
    {  // (2026-12-03) the load screen: the big pieces, with their placement boxes
        int ok = 0, all = 0;
        for (const BigShape& bs : kBig) ++all, ok += bs.item_ok.load() ? 1 : 0;
        const int bad = g_collider_bad.load();
        fkstat::set("8m, round and cube pieces", ok == all && bad == 0,
                    ok != all ? std::to_string(all - ok) + " not added" : bad ? std::to_string(bad) + " with 4 m placement boxes" : std::string());
    }
}
// Its shape entry (VoxelBlueprintItem): FlameKit's own cells.
bool add_big_shape_entry(const KMap& bm, const BigShape& bs) {
    if (find_key(bm, bs.id) >= 0) return true;
    const Cells c = big_cells(bs.kind, bs.cells);
    if (c.bits.empty()) return false;
    // (its fields by name; the entry is 32 bytes here, its cells right after)
    if (!gl::ok(gl::kShapes) || LY.bpi_bytes > 32) return false;
    const uint32_t n = static_cast<uint32_t>(c.bits.size());
    uint8_t* e = static_cast<uint8_t*>(alloc(32 + n + 16));
    if (!e) return false;
    std::memset(e, 0, 32);
    *reinterpret_cast<uint32_t*>(e + LY.bpi_id) = bs.id;
    const uint32_t size3[3] = {c.sx, c.sy, c.sz};
    std::memcpy(e + LY.bpi_size, size3, 12);
    if (terrain_kind(bs.kind)) {  // a ground shape: one byte per cell (0xff filled), as the game's Cube 1m
        const uint32_t cells = c.sx * c.sy * c.sz;
        uint8_t* t = static_cast<uint8_t*>(alloc(32 + cells + 16));
        if (!t) return false;
        std::memcpy(t, e, 32);
        for (uint32_t i = 0; i < cells; ++i) t[32 + i] = ((c.bits[i >> 3] >> (i & 7)) & 1) ? 0xff : 0x00;
        set_rel(t + LY.bpi_data, t + 32, cells);
        t[LY.bpi_compressed] = 0;  // isDataCompressed: no
        e = t;
    } else {
        std::memcpy(e + 32, c.bits.data(), n);
        set_rel(e + LY.bpi_data, e + 32, n);
        e[LY.bpi_compressed] = 1;  // isDataCompressed: one bit per cell
    }
    const bool ok = game_insert(g_find_shape, bm, bs.id, &e, 8);
    say(ok ? fklog::kInfo : fklog::kWarn, "%s: shape entry %s (%u x %u x %u cells)", bs.debug_name, ok ? "added" : "NOT added", c.sx, c.sy, c.sz);
    return ok;
}

// ItemRegistryResource.blueprints (in the item registry's resource, the game's list of shapes the build menu has): the
// copies go after the game's, in the game's order. Changed in place (a new list near it), once per resource.
std::mutex g_bp_mx;
std::unordered_set<const void*> g_bp_done;
void ensure_blueprint_list(uint8_t* reg) {
    uint8_t* res = *reinterpret_cast<uint8_t**>(reg + E.item_resource);
    if (!res) return;
    {
        std::lock_guard<std::mutex> l(g_bp_mx);
        if (g_bp_done.count(res)) return;
    }
    auto done = [&] {
        std::lock_guard<std::mutex> l(g_bp_mx);
        g_bp_done.insert(res);
    };
    if (!gl::ok(gl::kShapes)) return;
    uint8_t* f = res + LY.registry_blueprints;
    const uint32_t* a = reinterpret_cast<const uint32_t*>(rel(f));
    const uint32_t n = rel_n(f);
    if (!a || n == 0 || n > 4096) {
        say(fklog::kWarn, "shapes: the game's list of shapes is not as expected (%u): FlameKit's ground shapes are not in the build menu", n);
        done();
        return;
    }
    std::vector<uint32_t> list(a, a + n);
    int added = 0;
    auto add_one = [&](bool ok, uint32_t id, uint32_t src_id, const char* name) {
        if (!ok || std::find(list.begin(), list.end(), id) != list.end()) return;
        if (std::find(list.begin(), list.end(), src_id) == list.end()) {
            say(fklog::kWarn, "%s: its source is not in the game's list of shapes: left out", name);
            return;
        }
        list.push_back(id);
        ++added;
    };
    for (ShapeCopy& sc : kShapes) add_one(kShapeCopies && sc.item_ok.load(), sc.id, sc.src_id, sc.debug_name);
    for (BigShape& bs : kBig) add_one(bs.item_ok.load(), bs.id, bs.src_id, bs.debug_name);
    if (!added) {
        done();
        return;
    }
    done();
    uint32_t* arr = static_cast<uint32_t*>(alloc_near(f, list.size() * 4));
    if (!arr) {
        say(fklog::kWarn, "shapes: no memory near the game's list of shapes: FlameKit's ground shapes are not in the build menu");
        return;
    }
    std::memcpy(arr, list.data(), list.size() * 4);
    const int64_t off = reinterpret_cast<uint8_t*>(arr) - f;
    if (off < INT32_MIN || off > INT32_MAX) return;
    uint8_t v[8];
    const int32_t off32 = static_cast<int32_t>(off);
    const uint32_t count = static_cast<uint32_t>(list.size());
    std::memcpy(v, &off32, 4);
    std::memcpy(v + 4, &count, 4);
    const bool ok = emf::api()->write_memory && emf::api()->write_memory(f, v, 8);
    say(ok ? fklog::kInfo : fklog::kWarn, "shapes: the game's list of shapes %s (%u of the game's, %d FlameKit shapes)",
        ok ? "now has FlameKit's" : "could NOT be changed", n, added);
}

// ---- placement reach ----
// (11-29) The Q key pushes a held build shape out only to its equipment.maxDistance (8 m for every block and terrain
// shape; maxHorizontalDistance right after it, also 8). Every item with a building material list (voxelBlueprintMaterialPool,
// the build menu's shapes, FlameKit's own included) and both building hammers (Tool_Quickbuilder_Hammer*, also 8:
// shapes alone at 24 m did not change the Q range) get kReach for both, in memory only.
constexpr float kReach = 24.0f;
bool make_writable(uint8_t* p, size_t n) {
    MEMORY_BASIC_INFORMATION mi{};
    if (!VirtualQuery(p, &mi, sizeof mi) || mi.State != MEM_COMMIT) return false;
    const DWORD pr = mi.Protect & 0xff;
    if (pr == PAGE_READWRITE || pr == PAGE_EXECUTE_READWRITE || pr == PAGE_WRITECOPY || pr == PAGE_EXECUTE_WRITECOPY) return true;
    DWORD old = 0;
    return VirtualProtect(p, n, PAGE_READWRITE, &old) != 0;
}
void ensure_reach(const KMap& im) {
    if (!gl::ok(gl::kItems)) return;
    static const uint8_t zero[16] = {};
    static const uint8_t* last_vals = nullptr;  // the list as last gone through: skipped while it is the same
    static uint32_t last_count = 0;
    if (im.vals() == last_vals && im.count() == last_count) return;
    last_vals = im.vals();
    last_count = im.count();
    int changed = 0;
    for (uint64_t s = 0; s < im.cap(); ++s) {
        if (!im.used(s)) continue;
        uint8_t* it = *reinterpret_cast<uint8_t**>(im.vals() + s * 8);
        if (!it) continue;
        const bool shape = std::memcmp(it + LY.eq_pool, zero, 16) != 0;
        bool hammer = false;  // the building hammers (the item held while building; their 8 m may be what limits Q)
        if (!shape) {
            const char* nm = reinterpret_cast<const char*>(rel(it + LY.item_debug_name));
            static const char kHammer[] = "Tool_Quickbuilder_Hammer";
            hammer = nm && rel_n(it + LY.item_debug_name) >= sizeof kHammer - 1 && std::memcmp(nm, kHammer, sizeof kHammer - 1) == 0;
        }
        if (!shape && !hammer) continue;
        float* d = reinterpret_cast<float*>(it + LY.eq_max_dist);      // maxDistance, maxHorizontalDistance (checked: next to it)
        if (d[0] >= kReach && d[1] >= kReach) continue;
        if (!(d[0] > 0.0f && d[0] < 100.0f && d[1] > 0.0f && d[1] < 100.0f)) continue;  // not the expected values
        if (!make_writable(reinterpret_cast<uint8_t*>(d), 8)) continue;
        if (d[0] < kReach) d[0] = kReach;
        if (d[1] < kReach) d[1] = kReach;
        ++changed;
    }
    if (changed) say(fklog::kInfo, "placement reach: %d build shapes and hammers now reach %.0f m", changed, kReach);
}

// (2026-12-01 07:53, owner: "I think the check is the better idea") SAFETY: saves name FlameKit's blocks by their own
// material GUIDs; if a server loads a save without them in its world table, the game's loader empties those voxels
// and the next save makes it permanent. So a dedicated server that cannot confirm FlameKit's GUIDs are in the world's
// table is STOPPED before the world loads (fail_safe_stop): at start if the key lookup hook is not found, and when the
// item list is in (always after the world table, always before "world loaded" in the 2026-11-30 logs) if the table
// does not have them.
std::atomic<bool> g_world_guids_ok{false};
[[noreturn]] void fail_safe_stop(const char* why) {
    static std::atomic<bool> reported{false};
    if (!reported.exchange(true)) ::write_game_report();  // (the start-up report, written before a safety stop too)
    say(fklog::kError, "SAFETY STOP: FlameKit could not register its materials (%s). The server is stopped to protect the world: "
        "loading it now would empty every FlameKit block of its own material, for good at the next save. Fix FlameKit for this "
        "game version (or start the server without FlameKit only with a backup of the world).", why);
    TerminateProcess(GetCurrentProcess(), 3);
    for (;;) Sleep(1000);
}
std::atomic<int> g_mat_taken{0};  // FlameKit material numbers a game item places (ensure_items)
std::atomic<uint8_t*> g_item_reg{nullptr};  // the game's item registry once loaded (ensure_items): fk_item_name
void find_building_table(const KMap& im);  // (below: material 213)
void patch_material_tables(const KMap& im);  // (below: material audit, sounds and lighting)
void ensure_items(uint8_t* reg) {
    if (!E.reg || reg[E.reg_state] != 0 || reg[E.reg_state + 1] != 1) return;  // still loading
    KMap im{reg + E.reg_items}, mm{reg + E.reg_mats};
    if (!im.sane() || im.count() < 100) return;
    g_item_reg.store(reg, std::memory_order_release);  // (2026-12-03) item names for FlameKit's Lua (fk_item_name)
    if (!gl::ok(gl::kItems)) {  // (2026-12-01) the item fields were not all found by name: nothing is copied
        if (g_dedicated) fail_safe_stop("the game's item fields were not all found in its type data (a game update)");
        say(fklog::kError, "items: the game's item fields were not all found in its type data (a game update): FlameKit's blocks are not added");
        return;
    }
    for (Block& b : kBlocks) {
        if (b.has_omg && !b.material) continue;  // (2026-11-30 stage 2: no free material number this time: left out)
        if (find_key(im, b.id) >= 0) {  // in already
            b.item_ok = true;
            continue;
        }
        const int64_t s = find_key(im, b.src_id);
        const uint8_t* src = s >= 0 ? *reinterpret_cast<uint8_t**>(im.vals() + s * 8) : nullptr;
        if (!src || *reinterpret_cast<const uint32_t*>(src + LY.item_id) != b.src_id || std::memcmp(src + LY.item_guid, b.sg, 16) != 0) {
            say(fklog::kWarn, "%s: its source item %s is not in the item list as expected: not added", b.debug_name, b.clone_of);
            continue;
        }
        uint32_t size = b.src_size;
        if (size < LY.item_size || size > (1u << 20)) size = resource_size(reg, src);
        if (size < LY.item_size || size > (1u << 20)) {
            KMap gm{reg + E.reg_resmap};
            say(fklog::kWarn, "%s: its source item's data size is not known (%u; resource map cap %llu count %u limit %u): not added",
                b.debug_name, size, gm.cap(), gm.count(), gm.limit());
            continue;
        }
        if (!source_layout_ok(src, size, b.prop())) {
            say(fklog::kWarn, "%s: its source item is not laid out as expected (a game update?): not added", b.debug_name);
            continue;
        }
        uint8_t* it = make_item(b, src, size);
        if (!it || !game_insert(g_find_item, im, b.id, &it, 8)) {
            say(fklog::kWarn, "%s: the item could not go into the item list: not added", b.debug_name);
            continue;
        }
        b.item_ok = true;
        if (b.prop()) {  // a placed object: no material, so no material -> item map entry
            say(fklog::kInfo, "%s (id 0x%08x) added to an item list (%u items): a placed object (places its source's template)",
                b.debug_name, b.id, im.count());
            continue;
        }
        // the material -> item map: which item a placed block of this material is (only if no item has it)
        bool mat = false;
        if (mm.sane() && !fksw::off("blocks.matmap")) {
            // check the hash on the source's own material first: its entry is an item placing that material
            const int64_t ss = find_key(mm, src[LY.eq_place_mat_id], true);
            const uint8_t* other = ss >= 0 ? *reinterpret_cast<uint8_t**>(mm.vals() + ss * 8) : nullptr;
            if (other && other[LY.eq_place_mat_id] == src[LY.eq_place_mat_id] &&
                find_key(im, *reinterpret_cast<const uint32_t*>(other + LY.item_id)) >= 0)
                mat = game_insert(g_find_mat, mm, b.material, &it, 8, true);
        }
        // (2026-12-03, owner 10:56 "are you still handling new materials types correctly with the last game update? I know
        // they added new materials") A material number FlameKit uses must have no game item placing it: the material ->
        // item map is the game's own record of that. Taken by a game item (a game update gave that number a block):
        // a warning, and the load screen's "Block materials" part says how many.
        const int64_t taken_at = mm.sane() ? find_key(mm, b.material, true) : -1;
        const uint8_t* taker = taken_at >= 0 ? *reinterpret_cast<uint8_t**>(mm.vals() + taken_at * 8) : nullptr;
        const bool taken = !mat && taker && taker != it && *reinterpret_cast<const uint32_t*>(taker + LY.item_id) != b.id;
        if (taken) ++g_mat_taken;
        say(taken ? fklog::kWarn : fklog::kInfo, "%s (id 0x%08x) added to an item list (%u items), material %u -> item %s", b.debug_name, b.id,
            im.count(), b.material,
            mat ? "added" : taken ? "NOT added: a GAME ITEM places this material number now (a game update?): both share it" :
                                    "NOT added (the map is not as expected)");
    }
    {
        int ours = 0;
        for (const Block& b : kBlocks) ours += b.item_ok.load() ? 1 : 0;
        const int t = g_mat_taken.load();
        fkstat::set("Block materials", t == 0, t ? std::to_string(t) + " now used by game items" : std::to_string(ours) + " checked");
    }
    // (2026-12-01) each can be switched off in fk_switches.txt (fk_switch.hpp)
    if (!fksw::off("blocks.groundshapes")) ensure_shape_items(reg, im);
    if (!fksw::off("blocks.big")) ensure_big_items(reg, im);
    if (!fksw::off("blocks.blueprints")) ensure_blueprint_list(reg);
    if (!fksw::off("blocks.reach")) ensure_reach(im);
    find_building_table(im);
    if (!fksw::off("blocks.tables")) patch_material_tables(im);
    if (g_dedicated && !g_world_guids_ok.load()) {
        bool any = false;  // (only if FlameKit has materials of its own this time)
        for (const Block& b : kBlocks)
            if (b.has_omg && b.material) any = true;
        if (any) fail_safe_stop("its material GUIDs are not in the world's table when the item list came in");
    }  // (2026-11-30 23:29) sounds and lighting for FlameKit's numbers
}

// ---- recipes ----
// (2026-12-01) RecipeInfo's fields, its inputs' (RecipeInputResource) and output's (RecipeItemStackResource) by name (LY)
uint8_t* make_recipe(const Block& b, const uint8_t* src) {
    if (!gl::ok(gl::kRecipes)) return nullptr;
    const uint8_t* in = rel(src + LY.recipe_in);
    const uint8_t* out = rel(src + LY.recipe_out);
    const uint8_t* props = rel(src + LY.recipe_props);
    const uint32_t in_n = rel_n(src + LY.recipe_in), props_n = rel_n(src + LY.recipe_props);
    if (!in || !out || in_n == 0 || in_n > 8 || rel_n(src + LY.recipe_out) < 1 || props_n > 64) return nullptr;
    const uint32_t n = b.inputs ? static_cast<uint32_t>(b.input_count) : in_n;
    const size_t name_len = std::strlen(b.debug_name) + 7;  // "_Recipe"
    const size_t head = LY.recipe_size, in_sz = LY.in_size, out_sz = LY.out_size, prop_sz = LY.prop_size;
    uint8_t* r = static_cast<uint8_t*>(alloc(head + n * in_sz + out_sz + props_n * prop_sz + name_len + 64));
    if (!r) return nullptr;
    std::memcpy(r, src, head);
    uint8_t* p = r + head;
    uint8_t* ins = p;
    for (uint32_t i = 0; i < n; ++i) {
        uint8_t* e = ins + i * in_sz;
        if (!b.inputs) {
            std::memcpy(e, in + i * in_sz, in_sz);
            continue;
        }
        std::memcpy(e, in, in_sz);  // the first input as the pattern, then the owner's ingredient
        std::memcpy(e + LY.in_guid, b.in_g[i], 16);
        *reinterpret_cast<uint32_t*>(e + LY.in_id) = b.in_id[i];
        *reinterpret_cast<uint32_t*>(e + LY.in_count) = b.inputs[i].count;
        std::memset(e + LY.in_category, 0, LY.in_category_size);  // no input category
    }
    p += n * in_sz;
    uint8_t* o = p;
    std::memcpy(o, out, out_sz);
    std::memcpy(o + LY.out_guid, b.g, 16);
    *reinterpret_cast<uint32_t*>(o + LY.out_id) = b.id;  // the same count as the source (100)
    if (b.prop()) *reinterpret_cast<uint32_t*>(o + LY.out_count) = 1;  // (0.15.678) a placed object: one
    p += out_sz;
    uint8_t* pr = p;
    if (props_n) std::memcpy(pr, props, props_n * prop_sz);
    p += props_n * prop_sz;
    char* name = reinterpret_cast<char*>(p);
    snprintf(name, name_len + 1, "%s_Recipe", b.debug_name);
    std::memcpy(r + LY.recipe_guid, b.rg, 16);
    *reinterpret_cast<uint32_t*>(r + LY.recipe_id) = b.recipe_id;
    if (!set_rel(r + LY.recipe_in, ins, n) || !set_rel(r + LY.recipe_out, o, 1) ||
        !set_rel(r + LY.recipe_props, props_n ? pr : r + LY.recipe_props, props_n) ||
        !set_rel(r + LY.recipe_debug_name, name, static_cast<uint32_t>(std::strlen(name))))
        return nullptr;
    if (!props_n) *reinterpret_cast<int32_t*>(r + LY.recipe_props) = 0;
    return r;
}

const uint8_t* source_recipe(const KMap& rm, uint32_t item) {
    if (!gl::ok(gl::kRecipes)) return nullptr;
    for (uint64_t s = 0; s < rm.cap(); ++s) {
        if (!rm.used(s)) continue;
        const uint8_t* r = *reinterpret_cast<uint8_t**>(rm.vals() + s * 8);
        if (!r || rel_n(r + LY.recipe_out) < 1) continue;
        const uint8_t* out = rel(r + LY.recipe_out);
        if (out && *reinterpret_cast<const uint32_t*>(out + LY.out_id) == item) return r;
    }
    return nullptr;
}

void patch_crafting_menu(uint8_t* reg);

void ensure_recipes(uint8_t* reg) {
    if (!E.reg || !*reinterpret_cast<void**>(reg + E.recipe_resource)) return;  // not built yet
    KMap rm{reg + E.reg_recipes}, wm{reg + E.reg_workshops};
    if (!rm.sane() || !wm.sane() || rm.count() < 10) return;
    for (Block& b : kBlocks) {
        if (!b.item_ok.load() || find_key(rm, b.recipe_id) >= 0) continue;
        const uint8_t* src = source_recipe(rm, b.like_id);
        if (!src) {
            say(fklog::kWarn, "%s: no recipe makes its source item: no recipe added", b.debug_name);
            continue;
        }
        b.src_recipe = src;
        uint8_t* r = make_recipe(b, src);
        if (!r || !game_insert(g_find_recipe, rm, b.recipe_id, &r, 8)) {
            say(fklog::kWarn, "%s: the recipe could not be made or the recipe list is full: no recipe", b.debug_name);
            continue;
        }
        const uint32_t ws = *reinterpret_cast<const uint32_t*>(src + LY.recipe_station);
        const int64_t s = find_key(wm, ws);
        bool listed = false;
        if (s >= 0) {
            uint8_t* list = wm.vals() + s * 0x1008;
            uint16_t& n = *reinterpret_cast<uint16_t*>(list + 0x1000);
            if (n < 512) {
                reinterpret_cast<uint8_t**>(list)[n] = r;
                ++n;
                listed = true;
            }
        }
        say(fklog::kInfo, "%s: recipe 0x%08x added (station 0x%08x: %s)", b.debug_name, b.recipe_id, ws, listed ? "listed" : "NOT listed");
    }
    bool all = true;
    for (Block& b : kBlocks) all = all && b.item_ok.load();
    if (!g_dedicated && all) patch_crafting_menu(reg);
}

// The crafting menu (the player's game): FbUiBundle.menu.crafting.recipes (+0xf098) {workshops [WorkshopId],
// trees [{groups [{groupId, icon, label, sets [{label, recipeSetId, entries [RecipeId] (+0x20)}] (+0x30)} 56 B]}]}.
const uint8_t kBundleGuid[16] = {0xf6, 0x4d, 0xe1, 0x46, 0x8f, 0xfb, 0x66, 0x4f, 0x94, 0x63, 0xe2, 0x3b, 0x9e, 0x19, 0xe4, 0x8e};
std::atomic<int> g_menu_state{0};  // 0 to do, 1 done, 2 given up
uint32_t g_menu_handle = 0;
int g_menu_tries = 0;

std::mutex g_menu_mx;
void patch_crafting_menu_locked(uint8_t* reg);
void patch_crafting_menu(uint8_t* reg) {
    if (g_menu_state.load() != 0 || !g_menu_mx.try_lock()) return;  // (a hosted game: two worlds' threads)
    patch_crafting_menu_locked(reg);
    g_menu_mx.unlock();
}
void patch_crafting_menu_locked(uint8_t* reg) {
    if (g_menu_state.load() != 0) return;
    if (!gl::ok(gl::kMenu) || !gl::ok(gl::kRecipes)) {  // (2026-12-01) the menu's fields by name
        g_menu_state = 2;
        say(fklog::kWarn, "crafting menu: its fields were not all found in the game's type data: the new recipes are not in the menu");
        return;
    }
    if (!E.reg || !E.rs) return;
    uint8_t* rs = *reinterpret_cast<uint8_t**>(reg + E.recipe_rs);  // the resource system
    using Request = void* (*)(void* out, void* rs, const void* key);
    using GetData = void* (*)(void* out, void* rs, uint32_t handle);
    Request request = rs ? *reinterpret_cast<Request*>(rs + E.rs_request) : nullptr;
    GetData get = rs ? *reinterpret_cast<GetData*>(rs + E.rs_get) : nullptr;
    if (!request || !get) return;
    if (!g_menu_handle) {
        alignas(16) uint8_t key[32] = {};
        std::memcpy(key, kBundleGuid, 16);
        *reinterpret_cast<uint32_t*>(key + 16) = kTypeUiBundle;
        alignas(16) uint32_t out[8] = {};
        request(out, rs, key);
        g_menu_handle = out[0];
        if (!g_menu_handle) {
            g_menu_state = 2;
            say(fklog::kWarn, "crafting menu: the menu data was not found: the new recipes are not in the menu");
            return;
        }
    }
    alignas(16) uint8_t res[64] = {};
    const uint8_t* r = static_cast<const uint8_t*>(get(res, rs, g_menu_handle));
    const uint8_t* data = r ? *reinterpret_cast<uint8_t* const*>(r) : nullptr;
    const uint32_t size = r ? *reinterpret_cast<const uint32_t*>(r + 0x10) : 0;
    if (!data) {
        if (++g_menu_tries > 2000) {
            g_menu_state = 2;
            say(fklog::kWarn, "crafting menu: the menu data never loaded: the new recipes are not in the menu");
        }
        return;
    }
    g_menu_state = 1;
    if (size != 0 && size < static_cast<uint32_t>(LY.ui_recipes) + 24) {  // (the size is not always given: 0 then; the tree's own counts are checked below)
        say(fklog::kWarn, "crafting menu: the menu data is smaller than expected (%u bytes): not changed", size);
        return;
    }
    // FbUiBundle.menu.crafting.recipes (0xf098 in build 1287369, 0xf670 in 1313305)
    const uint8_t* col = data + LY.ui_recipes;
    const uint8_t* ws = rel(col + LY.coll_workshops);
    const uint8_t* trees = rel(col + LY.coll_trees);
    const uint32_t wn = rel_n(col + LY.coll_workshops), tn = rel_n(col + LY.coll_trees);
    if (!ws || !trees || wn != tn || wn == 0 || wn > 512) {
        say(fklog::kWarn, "crafting menu: the recipe tree is not as expected (%u stations, %u trees): not changed", wn, tn);
        return;
    }
    KMap rm{reg + E.reg_recipes};
    // (owner 2026-11-29 08:33/08:35/08:49) FlameKit's recipes go into a tab of their own, "FlameKit", right after the
    // station's first tab (Essentials): section "Blocks" (building materials), section "Ground Materials" and (0.15.678)
    // section "Objects" (placed objects: the Music Orb); a recipe of another station than the
    // tab's goes after its source as before. The tab: the station's groups array is copied near its field with one more
    // group (each copied group's sets field points to the same sets as before) and the field is pointed at the copy.
    bool in_section[kBlockCount] = {};
    for (uint32_t w = 0; w < wn; ++w) {
        const uint32_t station = reinterpret_cast<const uint32_t*>(ws)[w];
        std::vector<uint32_t> blocks, ground, objects;
        bool mine[kBlockCount] = {};
        for (int i = 0; i < kBlockCount; ++i) {
            const Block& b = kBlocks[i];
            const uint8_t* src = source_recipe(rm, b.like_id);
            if (!src || find_key(rm, b.recipe_id) < 0 || *reinterpret_cast<const uint32_t*>(src + LY.recipe_station) != station) continue;
            (b.prop() ? objects : b.material >= 128 ? blocks : ground).push_back(b.recipe_id);
            mine[i] = true;
        }
        if (blocks.empty() && ground.empty() && objects.empty()) continue;
        uint8_t* field = const_cast<uint8_t*>(trees + w * LY.tree_size + LY.tree_groups);
        const uint8_t* groups = rel(field);
        const uint32_t gn = rel_n(field);
        if (!groups || gn == 0 || gn > 64) continue;
        bool there = false;
        for (uint32_t gi = 0; gi < gn; ++gi)
            if (std::memcmp(groups + gi * LY.group_size + LY.group_id, g_tab_group, 16) == 0) there = true;
        if (there) {
            for (int i = 0; i < kBlockCount; ++i) in_section[i] = in_section[i] || mine[i];
            continue;
        }
        // (owner 09:02: the Blocks section showed as "UNASSORTED") the game shows a tab's first section as its unnamed
        // ("Unassorted") one, so the tab starts with an empty section like the game's own tabs (zero label and set id)
        const uint32_t sn = 1 + (blocks.empty() ? 0 : 1) + (ground.empty() ? 0 : 1) + (objects.empty() ? 0 : 1);
        const size_t G = LY.group_size, S = LY.set_size;
        const size_t bytes = (gn + 1) * G + sn * S + (blocks.size() + ground.size() + objects.size()) * 4;
        uint8_t* ng = static_cast<uint8_t*>(alloc_near(field, bytes));
        if (!ng) {
            say(fklog::kWarn, "crafting menu: no memory near the menu data: no FlameKit tab");
            continue;
        }
        uint8_t* sets = ng + (gn + 1) * G;
        uint32_t* lists = reinterpret_cast<uint32_t*>(sets + sn * S);
        bool fits = true;
        auto point = [&](uint8_t* f, const void* to, uint32_t count) {  // a self-relative {offset, count} field
            const int64_t o = static_cast<const uint8_t*>(to) - f;
            if (o < INT32_MIN || o > INT32_MAX) fits = false;
            *reinterpret_cast<int32_t*>(f) = static_cast<int32_t>(o);
            *reinterpret_cast<uint32_t*>(f + 4) = count;
        };
        // (owner 08:55 "move them under the essentials category") FlameKit's tab right after the station's first tab
        // (Essentials at the workbench), then the rest of its own tabs
        for (uint32_t gi = 0; gi < gn; ++gi) {  // the station's own tabs, as they were
            const uint8_t* from = groups + gi * G;
            uint8_t* d = ng + (gi == 0 ? 0 : gi + 1) * G;
            std::memcpy(d, from, G);
            const uint8_t* fs = rel(from + LY.group_sets);
            if (fs) point(d + LY.group_sets, fs, rel_n(from + LY.group_sets));
        }
        uint8_t* tab = ng + G;  // FlameKit's tab: {groupId, icon (UiTexture: image GUID), label, sets}
        std::memset(tab, 0, G);
        std::memcpy(tab + LY.group_id, g_tab_group, 16);
        std::memcpy(tab + LY.group_icon, g_tab_icon, 16);
        std::memcpy(tab + LY.group_label, kMenuTexts[0].g, 16);
        point(tab + LY.group_sets, sets, sn);
        std::memset(sets, 0, S);  // the empty first section (its entries field: no offset, count 0)
        uint32_t si = 1, li = 0;
        for (int which = 0; which < 3; ++which) {  // its sections: {label, recipeSetId, entries}
            const std::vector<uint32_t>& list = which == 0 ? blocks : which == 1 ? ground : objects;
            if (list.empty()) continue;
            uint8_t* d = sets + si * S;
            std::memset(d, 0, S);
            std::memcpy(d + LY.set_label, kMenuTexts[kSectionText[which]].g, 16);
            std::memcpy(d + LY.set_id, which == 0 ? g_set_blocks : which == 1 ? g_set_ground : g_set_objects, 16);
            std::memcpy(lists + li, list.data(), list.size() * 4);
            point(d + LY.set_entries, lists + li, static_cast<uint32_t>(list.size()));
            li += static_cast<uint32_t>(list.size());
            ++si;
        }
        const int64_t off = ng - field;
        if (!fits || off < INT32_MIN || off > INT32_MAX) {
            say(fklog::kWarn, "crafting menu: the new tab is too far from the menu data: no FlameKit tab");
            continue;
        }
        uint8_t f[8];
        const int32_t off32 = static_cast<int32_t>(off);
        const uint32_t count = gn + 1;
        std::memcpy(f, &off32, 4);
        std::memcpy(f + 4, &count, 4);
        const bool ok = emf::api()->write_memory && emf::api()->write_memory(field, f, 8);
        say(ok ? fklog::kInfo : fklog::kWarn, "crafting menu: tab \"FlameKit\" %s (station 0x%08x, second of %u tabs: %zu blocks, %zu ground materials, %zu objects)",
            ok ? "added" : "could NOT be added", station, gn + 1, blocks.size(), ground.size(), objects.size());
        if (ok)
            for (int i = 0; i < kBlockCount; ++i) in_section[i] = in_section[i] || mine[i];
    }
    for (int bi = 0; bi < kBlockCount; ++bi) {
        Block& b = kBlocks[bi];
        if (in_section[bi]) continue;
        const uint8_t* src = source_recipe(rm, b.like_id);
        if (!src || find_key(rm, b.recipe_id) < 0) continue;
        const uint32_t src_id = *reinterpret_cast<const uint32_t*>(src + LY.recipe_id), station = *reinterpret_cast<const uint32_t*>(src + LY.recipe_station);
        bool placed = false;
        for (uint32_t w = 0; w < wn && !placed; ++w) {
            if (reinterpret_cast<const uint32_t*>(ws)[w] != station) continue;
            const uint8_t* tree = trees + w * LY.tree_size + LY.tree_groups;
            const uint8_t* groups = rel(tree);
            for (uint32_t gi = 0; groups && gi < rel_n(tree) && !placed; ++gi) {
                const uint8_t* grp = groups + gi * LY.group_size;
                const uint8_t* sets = rel(grp + LY.group_sets);
                for (uint32_t si = 0; sets && si < rel_n(grp + LY.group_sets) && !placed; ++si) {
                    uint8_t* field = const_cast<uint8_t*>(sets + si * LY.set_size + LY.set_entries);
                    const uint32_t* e = reinterpret_cast<const uint32_t*>(rel(field));
                    const uint32_t n = rel_n(field);
                    if (!e || n > 4096) continue;
                    int at = -1;
                    bool have = false;
                    for (uint32_t i = 0; i < n; ++i) {
                        if (e[i] == src_id) at = static_cast<int>(i);
                        if (e[i] == b.recipe_id) have = true;
                    }
                    if (at < 0) continue;
                    placed = true;
                    if (have) break;
                    uint32_t* moved = static_cast<uint32_t*>(alloc_near(field, (n + 1) * 4));
                    if (!moved) {
                        say(fklog::kWarn, "crafting menu: no memory near the menu data: %s is not in the menu", b.debug_name);
                        break;
                    }
                    std::memcpy(moved, e, (at + 1) * 4);
                    moved[at + 1] = b.recipe_id;
                    std::memcpy(moved + at + 2, e + at + 1, (n - at - 1) * 4);
                    const int64_t off = reinterpret_cast<uint8_t*>(moved) - field;
                    if (off < INT32_MIN || off > INT32_MAX) break;
                    uint8_t f[8];
                    const int32_t off32 = static_cast<int32_t>(off);
                    const uint32_t count = n + 1;
                    std::memcpy(f, &off32, 4);
                    std::memcpy(f + 4, &count, 4);
                    const bool ok = emf::api()->write_memory && emf::api()->write_memory(field, f, 8);
                    say(ok ? fklog::kInfo : fklog::kWarn, "crafting menu: %s %s after its source (station 0x%08x, group %u, set %u)", b.debug_name,
                        ok ? "listed" : "could NOT be listed", station, gi, si);
                }
            }
        }
        if (!placed) say(fklog::kWarn, "crafting menu: the source recipe of %s is not in the menu: not listed", b.debug_name);
    }
}

// ---- the build menu's block list ----
std::mutex g_done_mx;
std::unordered_set<uint64_t> g_done;  // (registry ^ data pointer) whose pool / shape step is done
bool done_for(uint8_t* reg, int step) {
    const uint64_t k = reinterpret_cast<uint64_t>(reg) ^ (reinterpret_cast<uint64_t>(*reinterpret_cast<void**>(reg + (step == 1 ? E.pool_resource : E.shape_resource))) << 1) ^ step;
    std::lock_guard<std::mutex> l(g_done_mx);
    return g_done.count(k) != 0;
}
void mark_done(uint8_t* reg, int step) {
    const uint64_t k = reinterpret_cast<uint64_t>(reg) ^ (reinterpret_cast<uint64_t>(*reinterpret_cast<void**>(reg + (step == 1 ? E.pool_resource : E.shape_resource))) << 1) ^ step;
    std::lock_guard<std::mutex> l(g_done_mx);
    g_done.insert(k);
}

bool all_items() {
    for (Block& b : kBlocks)
        if (!b.item_ok.load()) return false;
    return true;
}
// (owner 2026-11-30 14:56, option 2) A building shape places only materials of its own list: the build menu keeps a
// record of 64 per list a shape points to (0x1403cca80; 14:52 log: records only for BuildingDefaultMaterials and
// BuildingRoofMaterials) and takes the material from there. FlameKit's building blocks are in a list of their own, so
// while the player has one of them picked (MaterialSelection.blueprintMaterialDefaultItemId, read each world step by
// flamekit_native.cpp) it is put at the end of the game's list (the game's 61 + that one); picking a game block puts
// the game's list back as it was.
// (0.15.637, owner 2026-12-06 09:53 "a lot of bugs with handling items ... look for a bigger problem with your approach")
// While picked, the block was in BOTH lists of its category (FlameKit's and the game's), and everything in the game
// that walks a category's lists met it twice: the materials on hand counted it twice (12-02; "fixed" three times by
// changing the count: skip, keep the larger, skip a repeat). Now the picked block LEAVES FlameKit's list while it is in
// the game's: every block is in exactly one list of its category at all times, so nothing can meet it twice. Order of
// the writes: the game's list loses the old pick, FlameKit's list is made, then the game's list gets the new pick (a
// block may be missing for a moment between two writes, never in both).
uint8_t* g_pick_pool = nullptr;      // the game's list that holds the building sources (BuildingDefaultMaterials)
uint8_t g_pick_orig[8] = {};          // its block list field (+0x8) as the game had it
bool g_pick_saved = false;
uint32_t* g_pick_list = nullptr;      // FlameKit's copy: the game's blocks and room for one
uint32_t g_pick_game_n = 0, g_pick_now = 0;
// FlameKit's own building list in the player's game (add_fk_pool): its materials field, all its blocks, and a second
// array of the same size for "all but the picked one"
uint8_t* g_fk_build_field = nullptr;
const uint32_t* g_fk_build_all = nullptr;
uint32_t* g_fk_build_but = nullptr;
uint32_t g_fk_build_n = 0;
bool write_list_field(uint8_t* field, const void* data, uint32_t n) {
    const int64_t off = static_cast<const uint8_t*>(data) - field;
    if (off < INT32_MIN || off > INT32_MAX) return false;
    uint8_t f[8];
    const int32_t off32 = static_cast<int32_t>(off);
    std::memcpy(f, &off32, 4);
    std::memcpy(f + 4, &n, 4);
    if (std::memcmp(field, f, 8) == 0) return true;
    return emf::api()->write_memory && emf::api()->write_memory(field, f, 8);
}
// (2026-12-10 13:21 / 14:13 owner "my magic ministries block is missing from the build menu again"; HANDOFF "2026-12-10
// 13:25 OPEN" and "14:20") Both times the block was picked when the player left one server and joined another in the
// same game run (12:48 picked on the local server, 13:07 G-Portal; 13:56 picked, 14:06 G-Portal): the game copies the
// block lists for its build menu when a world is entered (0x1403cca80 in the Dec 3 build), and it copied FlameKit's
// list WITHOUT the picked block (that block was in the game's list then). Everything was right again after a restart of
// the game, where nothing is picked when the first world is entered. So the lists are put back as the game has them (no
// block picked) when the game's loading screen into a world starts, and no pick is taken while the world loads: the
// world is entered with every FlameKit block in FlameKit's list, as in a fresh game; the pick comes once it is loaded.
std::mutex g_pick_mx;              // the pick is changed from the world step and from the load screen
bool g_pick_hold = false;          // a world is being entered: no pick (under g_pick_mx)
void apply_pick(uint32_t id);
void pick_building_material(uint32_t id) {
    std::lock_guard<std::mutex> l(g_pick_mx);
    if (g_pick_hold) return;
    apply_pick(id);
}
// The game's loading screen into a world started (flamekit_native.cpp's load screen): the lists as the game has them.
void pick_world_entering() {
    std::lock_guard<std::mutex> l(g_pick_mx);
    g_pick_hold = true;
    if (!g_pick_now) return;
    const uint32_t was = g_pick_now;
    apply_pick(0);
    say(fklog::kInfo, "build menu: a world is being entered: the pick (%08x) taken back, every FlameKit block in FlameKit's list until it is loaded", was);
}
// The world is loaded (its loading screen ended, or the player is in it): picks are taken again.
void pick_world_entered() {
    std::lock_guard<std::mutex> l(g_pick_mx);
    if (!g_pick_hold) return;
    g_pick_hold = false;
    say(fklog::kInfo, "build menu: the world is loaded: the picked building material is taken again");
}
void apply_pick(uint32_t id) {
    if (g_dedicated || !g_pick_pool || id == g_pick_now) return;
    const Block* fk = nullptr;
    for (const Block& b : kBlocks)
        if (b.material >= 128 && b.id == id && b.item_ok.load()) fk = &b;
    if (!gl::ok(gl::kShapes)) return;
    uint8_t* field = g_pick_pool + LY.pool_materials;
    if (!g_pick_saved) {
        std::memcpy(g_pick_orig, field, 8);
        const uint32_t* m = reinterpret_cast<const uint32_t*>(rel(field));
        g_pick_game_n = rel_n(field);
        if (!m || g_pick_game_n == 0 || g_pick_game_n >= kPoolMax) {
            say(fklog::kWarn, "build menu: the game's building list is not as expected (%u blocks): FlameKit's blocks cannot be picked", g_pick_game_n);
            g_pick_pool = nullptr;
            return;
        }
        g_pick_list = static_cast<uint32_t*>(alloc_near(field, (g_pick_game_n + 1) * 4));
        if (!g_pick_list) {
            g_pick_pool = nullptr;
            return;
        }
        std::memcpy(g_pick_list, m, g_pick_game_n * 4);
        g_pick_saved = true;
    }
    g_pick_now = id;
    // 1. the game's list loses the old pick (it is as the game had it)
    bool ok = std::memcmp(field, g_pick_orig, 8) == 0 || (emf::api()->write_memory && emf::api()->write_memory(field, g_pick_orig, 8));
    // 2. FlameKit's list: all its blocks but the new pick
    bool fk_ok = true;
    if (g_fk_build_field && g_fk_build_all && g_fk_build_but) {
        uint32_t n = 0;
        for (uint32_t i = 0; i < g_fk_build_n; ++i)
            if (!fk || g_fk_build_all[i] != id) g_fk_build_but[n++] = g_fk_build_all[i];
        fk_ok = n == g_fk_build_n ? write_list_field(g_fk_build_field, g_fk_build_all, n) : write_list_field(g_fk_build_field, g_fk_build_but, n);
    }
    // 3. the game's list gets the new pick
    if (fk && ok) {
        g_pick_list[g_pick_game_n] = id;
        ok = write_list_field(field, g_pick_list, g_pick_game_n + 1);
    }
    // (0.15.637) every change of the pick is logged (a player's own action: no cap)
    say(ok && fk_ok ? fklog::kInfo : fklog::kWarn, "build menu: building material picked: %s%s%s", fk ? fk->name : "a game block (the game's list as it was)",
        ok ? "" : " (the game's list could NOT be changed)", fk_ok ? "" : " (FlameKit's list could NOT be changed)");
}

// One of FlameKit's own materials lists (a VoxelBlueprintMaterialPool, 24 B: equipmentSlot +0, poolId +4, materials +8
// (a rel field to item ids), debugName +0x10) in the game's list of lists, at most kPoolMax items. The build menu's
// material picker shows what the player has of every list of a slot (category), so FlameKit's blocks show beside the
// game's (HANDOFF "MATERIAL LISTS").
// Where the second array of a FlameKit list starts (from the list's start): after its blocks and its name, 4-aligned.
size_t fk_pool_but_at(size_t n, size_t name_len) { return (32 + n * 4 + name_len + 16 + 3) & ~size_t(3); }
uint8_t* add_fk_pool(const KMap& pm, uint32_t slot, uint32_t pool_id, const char* name, const std::vector<uint32_t>& all, const char* what) {
    if (find_key(pm, pool_id) >= 0 || all.empty() || !gl::ok(gl::kShapes) || LY.pool_debug_name + 8 > 32) return nullptr;
    std::vector<uint32_t> ids(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(std::min(all.size(), kPoolMax)));
    if (all.size() > kPoolMax)
        say(fklog::kWarn, "build menu: FlameKit's %s list is full (the game allows %zu): %zu left out (a further list is needed)", what,
            kPoolMax, all.size() - kPoolMax);
    const size_t name_len = std::strlen(name);
    // (0.15.637) + a second array of the same size after the name: "all but the picked one" (pick_building_material)
    uint8_t* p = static_cast<uint8_t*>(alloc(fk_pool_but_at(ids.size(), name_len) + ids.size() * 4 + 16));
    if (!p) return nullptr;
    std::memset(p, 0, 32);
    p[LY.pool_slot] = static_cast<uint8_t>(slot);  // equipmentSlot (one byte)
    *reinterpret_cast<uint32_t*>(p + LY.pool_id) = pool_id;
    uint8_t* mats = p + 32;
    std::memcpy(mats, ids.data(), ids.size() * 4);
    uint8_t* nm = mats + ids.size() * 4;
    std::memcpy(nm, name, name_len + 1);
    set_rel(p + LY.pool_materials, mats, static_cast<uint32_t>(ids.size()));
    set_rel(p + LY.pool_debug_name, nm, static_cast<uint32_t>(name_len));
    const bool ok = insert_key(pm, pool_id, &p, 8);
    say(ok ? fklog::kInfo : fklog::kWarn, "build menu: FlameKit's %s list \"%s\" (slot %u) %s with %zu blocks", what, name, slot,
        ok ? "added" : "could NOT be added", ids.size());
    return ok ? p : nullptr;
}
// (0.15.637) The game's lookup of "the list of a category" (enshrouded.exe Dec 3 0x140ea99a0) walks the map of lists in
// slot order and takes the FIRST list of that category, and the build menu compares it with the game's own building
// list (0x140d7d7f0, 0x140d48300, 0x140c0edee): FlameKit's building list shares the category, so the game's must come
// first. It does today; a game update that changes the map's size or keys could turn it round. Checked at every start.
void check_category_order(const KMap& pm, uint32_t slot, const uint8_t* game_pool, const uint8_t* fk_pool) {
    const uint8_t* first = nullptr;
    for (uint64_t s = 0; s < pm.cap() && !first; ++s) {
        if (!pm.used(s)) continue;
        const uint8_t* pool = *reinterpret_cast<uint8_t**>(pm.vals() + s * 8);
        if (pool && pool[LY.pool_slot] == static_cast<uint8_t>(slot)) first = pool;
    }
    if (first == game_pool)
        say(fklog::kInfo, "build menu: category %u: the game finds its own building list first (FlameKit's comes after it): as it must be", slot);
    else
        say(fklog::kError, "build menu: category %u: the game finds %s FIRST, not its own building list: the build menu's checks on the "
                           "game's building list fail for every block of it (a game update moved the lists); FlameKit must be fixed for it",
            slot, first == fk_pool ? "FlameKit's building list" : "another list");
}

void ensure_pools(uint8_t* reg) {
    if (!E.reg || !*reinterpret_cast<void**>(reg + E.pool_resource) || !all_items() || done_for(reg, 1)) return;
    if (!gl::ok(gl::kShapes)) return;
    KMap pm{reg + E.reg_pools};
    if (!pm.sane() || pm.count() == 0) return;
    int changed = 0;
    uint32_t ground_slot = 0;
    bool ground_seen = false;
    std::map<uint32_t, std::vector<uint32_t>> building;  // slot -> FlameKit's building blocks whose sources are in a list of it
    for (uint64_t s = 0; s < pm.cap(); ++s) {
        if (!pm.used(s)) continue;
        const uint8_t* pool = *reinterpret_cast<uint8_t**>(pm.vals() + s * 8);
        const uint32_t* m = reinterpret_cast<const uint32_t*>(rel(pool + LY.pool_materials));
        const uint32_t n = rel_n(pool + LY.pool_materials);
        if (!m || n == 0 || n > 4096) continue;
        const std::vector<uint32_t> list(m, m + n);
        // (owner 2026-11-29 11:15 "it keeps crashing on load") The game copies each block list into a record of 64 slots
        // when the player joins (enshrouded.exe 0x1403cca80, "SmallDynamicArray is out of elements 64"): a list never
        // gets more than kPoolMax entries. (owner 2026-11-30 13:59, option 1) None of FlameKit's blocks go into the game's
        // own lists any more: ground ones into FlameKit's ground list, building ones into FlameKit's building list of
        // the same slot (after this loop). The game's lists keep their own entries only.
        for (Block& b : kBlocks) {
            if (!b.item_ok.load() || b.prop()) continue;  // (a placed object is in no block list)
            if (std::find(list.begin(), list.end(), b.src_id) == list.end()) continue;
            const uint32_t slot = *reinterpret_cast<const uint32_t*>(pool);  // equipmentSlot of the game's list
            if (b.material >= 128 && !g_pick_pool) g_pick_pool = const_cast<uint8_t*>(pool);  // (option 2, below)
            if (b.material < 128) {
                ground_slot = slot;
                ground_seen = true;
            } else if (std::find(building[slot].begin(), building[slot].end(), b.id) == building[slot].end()) {
                building[slot].push_back(b.id);
            }
        }
    }
    // (0.15.637) FlameKit's own building list only in the player's game: the server has no build menu, and there
    // FlameKit's building blocks are in the game's building list (below), so a list of their own put each of them in
    // two lists of its category on the server
    for (const auto& [slot, ids] : building) {
        ++changed;
        if (g_dedicated) continue;
        uint8_t g[16];
        std::memcpy(g, g_building_pool, 16);
        g[15] ^= static_cast<uint8_t>(slot);
        uint8_t* p = add_fk_pool(pm, slot, fnv(g, 16), kBuildingPoolName, ids, "building materials");
        if (p && !g_fk_build_field && g_pick_pool && *reinterpret_cast<const uint32_t*>(g_pick_pool) == slot) {
            g_fk_build_field = p + LY.pool_materials;
            g_fk_build_all = reinterpret_cast<const uint32_t*>(rel(g_fk_build_field));
            g_fk_build_n = rel_n(g_fk_build_field);
            g_fk_build_but = reinterpret_cast<uint32_t*>(p + fk_pool_but_at(g_fk_build_n, std::strlen(kBuildingPoolName)));
        }
        if (p && g_pick_pool) check_category_order(pm, slot, g_pick_pool, p);
    }
    if (!changed) say(fklog::kWarn, "build menu: no block list holds the building sources: FlameKit's building materials list is not made");
    // (2026-11-30 15:14, option 2 again "same problem"; the client never saw the Ice Block as the picked material) The
    // SERVER decides the picked material (MaterialSelection is the server's; BuildingStockCycleAction asks for it) and
    // checks it against the shape's own list: on the server FlameKit's building blocks go into the game's building list
    // beside their sources, as before 14:05. The 64-slot records are the client's build menu (0x1403cca80); the server
    // has no such limit as far as known (it had 74 ground entries on 2026-11-29 without trouble).
    if (g_dedicated && g_pick_pool) {
        const uint32_t* m = reinterpret_cast<const uint32_t*>(rel(g_pick_pool + LY.pool_materials));
        const uint32_t n = rel_n(g_pick_pool + LY.pool_materials);
        std::vector<uint32_t> list(m, m + (m ? n : 0));
        for (const Block& b : kBlocks) {
            if (b.material < 128 || !b.item_ok.load() || std::find(list.begin(), list.end(), b.id) != list.end()) continue;
            auto src = std::find(list.begin(), list.end(), b.src_id);
            if (src != list.end()) list.insert(src + 1, b.id);
        }
        uint32_t* arr = list.size() > n ? static_cast<uint32_t*>(alloc_near(g_pick_pool + LY.pool_materials, list.size() * 4)) : nullptr;
        const int64_t off = arr ? reinterpret_cast<uint8_t*>(arr) - (g_pick_pool + LY.pool_materials) : 0;
        bool ok = false;
        if (arr && off >= INT32_MIN && off <= INT32_MAX) {
            std::memcpy(arr, list.data(), list.size() * 4);
            uint8_t f[8];
            const int32_t off32 = static_cast<int32_t>(off);
            const uint32_t count = static_cast<uint32_t>(list.size());
            std::memcpy(f, &off32, 4);
            std::memcpy(f + 4, &count, 4);
            ok = emf::api()->write_memory && emf::api()->write_memory(g_pick_pool + LY.pool_materials, f, 8);
        }
        say(ok ? fklog::kInfo : fklog::kWarn, "build menu (server): the game's building list %s %zu blocks (FlameKit's building blocks in it)",
            ok ? "now has" : "could NOT be changed to", list.size());
    }
    if (ground_seen) {
        std::vector<uint32_t> ids;
        for (const Block& b : kBlocks)
            if (!b.prop() && b.material < 128 && b.item_ok.load()) ids.push_back(b.id);
        add_fk_pool(pm, ground_slot, g_ground_pool_id, kGroundPoolName, ids, "ground materials");
    } else {
        say(fklog::kWarn, "build menu: no block list holds the ground sources: FlameKit's ground materials list is not made");
    }
    mark_done(reg, 1);
}

// A copy of the shape entry (VoxelBlueprintItem, 28 B: itemId, size, data, isDataCompressed) of `src_id` for `id`.
bool clone_shape_entry(const KMap& bm, uint32_t src_id, uint32_t id, const char* what) {
    if (find_key(bm, id) >= 0) return true;
    const int64_t s = find_key(bm, src_id);
    const uint8_t* src = s >= 0 ? *reinterpret_cast<uint8_t**>(bm.vals() + s * 8) : nullptr;
    if (!gl::ok(gl::kShapes) || LY.bpi_bytes > 32) return false;
    if (!src || *reinterpret_cast<const uint32_t*>(src + LY.bpi_id) != src_id) {
        say(fklog::kWarn, "%s: its source has no shape entry: not placeable", what);
        return false;
    }
    const uint8_t* data = rel(src + LY.bpi_data);
    const uint32_t n = rel_n(src + LY.bpi_data);
    if (n > (16u << 20)) return false;
    uint8_t* e = static_cast<uint8_t*>(alloc(32 + n + 16));
    if (!e) return false;
    std::memcpy(e, src, LY.bpi_bytes);
    *reinterpret_cast<uint32_t*>(e + LY.bpi_id) = id;
    if (data && n) std::memcpy(e + 32, data, n);
    set_rel(e + LY.bpi_data, e + 32, n);
    if (!data) *reinterpret_cast<int32_t*>(e + LY.bpi_data) = 0;
    const bool ok = game_insert(g_find_shape, bm, id, &e, 8);
    say(ok ? fklog::kInfo : fklog::kWarn, "%s: shape entry %s", what, ok ? "added" : "NOT added (the shape list did not take it)");
    return ok;
}

void ensure_shapes(uint8_t* reg) {
    if (!E.reg || !*reinterpret_cast<void**>(reg + E.shape_resource) || !all_items() || done_for(reg, 2)) return;
    KMap bm{reg + E.reg_shapes};
    if (!bm.sane() || bm.count() == 0) return;
    // (2026-12-03 audit) only building blocks have shape entries: a ground material is placed with the game's own ground
    // shapes (its source has none either), so there is nothing to copy for it (was 18 "not placeable" warnings)
    for (Block& b : kBlocks)
        if (b.material >= 128) clone_shape_entry(bm, b.src_id, b.id, b.debug_name);
    for (ShapeCopy& sc : kShapes)
        if (sc.item_ok.load()) clone_shape_entry(bm, sc.src_id, sc.id, sc.debug_name);
    for (const BigShape& bs : kBig)
        if (bs.item_ok.load()) add_big_shape_entry(bm, bs);
    mark_done(reg, 2);
}

// ---- digging (owner 18:47 "lets change it in memory so I can dig it like other terrain, it would be cool it if keeps
// the dangerous effect") ----
// TerraformingEfficiencyRegistry: +0x38 its resource, {terrainConfigs [184 B each], buildingConfigs}; the game looks a
// material's entry up there every time (TerrainConfigFind). Ground material 34 (the Lava Rock's) is Unbreakable and gives
// nothing; its entry gets Ancient Basalt's digging (hardness Hard, 10 health points, damaged like basalt) and gives the
// Lava Rock. It stays dangerous with its own effect. The natural lava floors are the same material, so they can be dug
// too.
constexpr uint8_t kLavaMaterial = 34, kBasaltMaterial = 109;
std::mutex g_dig_mx;
std::unordered_set<const void*> g_dig_done;  // resources already changed
uint8_t* terrain_config(uint8_t* data, uint8_t material) {
    // TerraformingEfficiencyRegistryResource.terrainConfigs (TerrainTerraformingConfig, 184 B in 1287369)
    uint8_t* arr = const_cast<uint8_t*>(rel(data + LY.terra_terrain));
    const uint32_t n = rel_n(data + LY.terra_terrain);
    for (uint32_t i = 0; arr && i < n && i < 512; ++i)
        if (arr[i * LY.tcfg_size + LY.tcfg_material] == material) return arr + i * LY.tcfg_size;
    return nullptr;
}
void ensure_digging(uint8_t* reg) {
    if (!gl::ok(gl::kTerra)) {
        say(fklog::kWarn, "digging and removing: their fields were not all found in the game's type data: not changed");
        return;
    }
    if (!E.reg) return;
    uint8_t* data = *reinterpret_cast<uint8_t**>(reg + E.reg_dig);
    if (!data) return;
    {
        std::lock_guard<std::mutex> l(g_dig_mx);
        if (g_dig_done.count(data)) return;
        g_dig_done.insert(data);
    }
    // (owner 2026-11-28 20:20 on G-Portal "the new red block is not showing up": in the bag, placeable from the action bar,
    // but not in the build menu) The build menu lists a building material only if the player passes its knowledgeQuery
    // (buildingConfigs, 180 B each: +0 material - 128, +0x20 KnowledgeQueryData, 12 B). Material 175's is the Blue
    // Luminescent Block's flag (bbed8b2d), 187's the city walls' (538b2f00): a character without that flag never sees the
    // block. FlameKit's block materials (no game item uses them) get the empty query (id 0, as 6 of the game's materials
    // have): shown whenever the player has the block.
    {
        uint8_t* arr = const_cast<uint8_t*>(rel(data + LY.terra_building));
        const uint32_t n = rel_n(data + LY.terra_building);
        const uint32_t B = LY.bcfg_size, KQ = LY.knowledge_size;
        static const uint8_t none[64] = {};
        if (KQ > sizeof none) return;
        std::vector<const Block*> added;
        for (const Block& b : kBlocks) {
            if (b.prop()) continue;  // (a placed object: no material, no build menu entry of this kind)
            if (b.material < 128) {
                // (2026-11-29) a ground material: terrainConfigs (its KnowledgeQueryData, worldKnowledgeQueryData since
                // 1313305); Coal's, Obsidian's and Amber's have the game's discovery flags (8bfda5a0, c944e0e9, 6f0139e1)
                uint8_t* tc = terrain_config(data, b.material);
                const bool ok = tc && emf::api()->write_memory && emf::api()->write_memory(tc + LY.tcfg_knowledge, none, KQ);
                say(ok ? fklog::kInfo : fklog::kWarn, "build menu: %s (ground material %u) %s", b.debug_name, b.material,
                    ok ? "shown to every player who has it (no discovery needed)" : "could NOT be changed: it needs its material's discovery");
                continue;
            }
            uint8_t* cfg = nullptr;
            for (uint32_t i = 0; arr && i < n && i < 256; ++i)
                if (arr[i * B + LY.bcfg_material] == static_cast<uint8_t>(b.material - 128)) cfg = arr + i * B;
            if (!cfg && b.has_omg) {
                added.push_back(&b);  // a material of its own: an entry is added (below)
                continue;
            }
            const bool ok = cfg && emf::api()->write_memory && emf::api()->write_memory(cfg + LY.bcfg_knowledge, none, KQ);
            say(ok ? fklog::kInfo : fklog::kWarn, "build menu: %s (material %u) %s", b.debug_name, b.material,
                ok ? "shown to every player who has it (no discovery needed)" : "could NOT be changed: it needs its material's discovery");
            // (owner 2026-11-29 22:47-22:49 "when I remove the red block, it gives me a different material", "it gives me
            // back Luminous Growth"; other players saw it too) BuildingTerraformingConfig.materialItem (an item GUID) is
            // what removing a block of this material gives: still the game's own for these unused materials. It becomes
            // FlameKit's block.
            if (cfg) {
                const std::string before = emf::guid_to_text(cfg + LY.bcfg_item);
                const bool given = std::memcmp(cfg + LY.bcfg_item, b.g, 16) == 0 ||
                                   (emf::api()->write_memory && emf::api()->write_memory(cfg + LY.bcfg_item, b.g, 16));
                say(given ? fklog::kInfo : fklog::kWarn, "removing: %s (material %u) %s (it was item %s)", b.debug_name, b.material,
                    given ? "gives itself back" : "could NOT be changed: removing it gives another item", before.c_str());
            }
        }
        // (2026-11-30 12:35, material 213) A material of FlameKit's own has no entry: the build menu would not show it
        // (no entry, no knowledgeQuery to pass) and removing it would give nothing. The list (buildingConfigs, a rel field to 180 B
        // entries) is copied next to the resource with one entry more per such material: Granite's (192: hardness,
        // health points, rate) with its number, itself as materialItem and the empty query.
        if (!added.empty() && arr && n > 0 && n < 256) {
            const uint8_t* like = arr;
            for (uint32_t i = 0; i < n; ++i)
                if (arr[i * B + LY.bcfg_material] == 192 - 128) like = arr + i * B;
            const uint32_t total = n + static_cast<uint32_t>(added.size());
            uint8_t* grown = static_cast<uint8_t*>(alloc_near(data, total * B + 16));
            const int64_t d = grown ? grown - (data + LY.terra_building) : 0;
            if (!grown || d < INT32_MIN || d > INT32_MAX) {
                say(fklog::kWarn, "removing: no memory near the removal list: FlameKit's own materials are not in it");
            } else {
                std::memcpy(grown, arr, n * B);
                for (size_t k = 0; k < added.size(); ++k) {
                    uint8_t* e = grown + (n + k) * B;
                    std::memcpy(e, like, B);
                    e[LY.bcfg_material] = static_cast<uint8_t>(added[k]->material - 128);
                    std::memcpy(e + LY.bcfg_item, added[k]->g, 16);
                    std::memset(e + LY.bcfg_knowledge, 0, KQ);
                    if (added[k]->sound_id) std::memcpy(e + LY.bcfg_feedback, &added[k]->sound_id, 4);  // (F1) materialFeedbackId: its sounds
                }
                uint8_t field[8];
                const int32_t r32 = static_cast<int32_t>(d);
                std::memcpy(field, &r32, 4);
                std::memcpy(field + 4, &total, 4);
                const bool ok = emf::api()->write_memory && emf::api()->write_memory(data + LY.terra_building, field, 8);
                for (const Block* b : added)
                    say(ok ? fklog::kInfo : fklog::kWarn, "removing / build menu: %s (material %u, its own) %s", b->debug_name, b->material,
                        ok ? "has an entry now (as Granite's; gives itself back, shown to every player who has it)" : "could NOT get an entry");
            }
        }
    }
    const Block* lava = nullptr;
    for (const Block& b : kBlocks)
        if (b.material == kLavaMaterial) lava = &b;
    uint8_t* e = terrain_config(data, kLavaMaterial);
    const uint8_t* basalt = terrain_config(data, kBasaltMaterial);
    if (!lava || !e || !basalt || basalt[LY.tcfg_hardness] > 5) {
        say(fklog::kWarn, "digging: the ground material entries are not as expected: Lava Rock stays unbreakable");
        return;
    }
    std::vector<uint8_t> v(e, e + LY.tcfg_size);
    std::memcpy(&v[LY.tcfg_item], lava->g, 16);                     // terrainItem: digging gives Lava Rock
    v[LY.tcfg_hardness] = basalt[LY.tcfg_hardness];                  // hardness
    std::memcpy(&v[LY.tcfg_rate], basalt + LY.tcfg_rate, 4);         // terrainPerLootItemExchangeRate
    std::memcpy(&v[LY.tcfg_health], basalt + LY.tcfg_health, 4);     // healthPoints
    v[LY.tcfg_damage] = basalt[LY.tcfg_damage];                      // damageSusceptibility
    const bool ok = emf::api()->write_memory && emf::api()->write_memory(e, v.data(), v.size());
    say(ok ? fklog::kInfo : fklog::kWarn, "digging: ground material %u %s (hardness %u, %d health points, gives Lava Rock, still dangerous)",
        kLavaMaterial, ok ? "can be dug now" : "could NOT be changed", v[LY.tcfg_hardness], *reinterpret_cast<int32_t*>(&v[LY.tcfg_health]));
}

// (2026-11-30 00:19, removal diag: one Red voxel removed, nothing given) What removing building material gives (server
// exe 1287369, 0x1402296f0): if the player's bit for the material is set (0x140949d90: a bitmap of the building
// materials whose knowledgeQuery the player passes), one of the material's own item per voxel (the game's material ->
// item map, where FlameKit's blocks are); otherwise the entry's materialItem, one per entry +0x18 voxels (20 for the
// glow blocks: Luminous Growth). FlameKit's block materials have no knowledgeQuery (so the build menu shows them to
// everyone), so the bit was never set: here it is, for those materials.
using OwnItemBit = uint64_t (*)(void*, uint64_t);
OwnItemBit g_own_bit = nullptr;
uint64_t own_bit_detour(void* reg, uint64_t idx) {
    const uint8_t m = static_cast<uint8_t>(idx);
    for (const Block& b : kBlocks)
        if (b.material >= 128 && m == static_cast<uint8_t>(b.material - 128)) return 1;
    return g_own_bit(reg, idx);
}

// ---- hooks on the four registry updates ----
using Update = void (*)(void*);
Update g_item_update = nullptr, g_recipe_update = nullptr, g_pool_update = nullptr, g_shape_update = nullptr;
void item_update_detour(void* reg) {
    g_item_update(reg);
    run_step("items", ensure_items, static_cast<uint8_t*>(reg));
}
void recipe_update_detour(void* reg) {
    g_recipe_update(reg);
    if (!fksw::off("blocks.recipes")) run_step("recipes", ensure_recipes, static_cast<uint8_t*>(reg));
}
void pool_update_detour(void* reg) {
    g_pool_update(reg);
    if (!fksw::off("blocks.pools")) run_step("build menu", ensure_pools, static_cast<uint8_t*>(reg));
}
using Update2 = void (*)(void*, void*);
Update2 g_dig_update = nullptr;
void dig_update_detour(void* reg, void* a2) {
    g_dig_update(reg, a2);
    if (!fksw::off("blocks.digging")) run_step("digging", ensure_digging, static_cast<uint8_t*>(reg));
}
void shape_update_detour(void* reg) {
    g_shape_update(reg);
    if (!fksw::off("blocks.shapes")) run_step("shapes", ensure_shapes, static_cast<uint8_t*>(reg));
}

// ---- the build menu's shape rows (the player's game) ----
// The build menu fills each row (1M, 2M, 4M, 2M roofs, 4M roofs, Terrain) with this function: every shape of
// ItemRegistry.blueprints whose material list is `pool` (a GUID) and that has the row's tag, then sorted by the tag's
// value (enshrouded.exe 0x140d142f0, called 8 times with fixed GUIDs). For the game's ground list it is called a second
// time with FlameKit's, so FlameKit's ground shapes join the same rows, after the game's.
using ShapeRow = uint64_t (*)(void* out, const uint8_t* pool, const uint8_t* tag);
ShapeRow g_shape_row = nullptr;
uint64_t shape_row_detour(void* out, const uint8_t* pool, const uint8_t* tag) {
    const uint64_t r = g_shape_row(out, pool, tag);
    if (g_ok.load() && !g_broken.load() && pool && g_terrain_pool_known.load() && std::memcmp(pool, g_terrain_pool_ref, 16) == 0) {
        alignas(16) uint8_t fk[16];
        std::memcpy(fk, g_ground_pool, 16);
        g_shape_row(out, fk, tag);
    }
    return r;
}

// ---- the materials on hand (the player's game) ----
// (owner 2026-11-29 12:51: the game crashed when 69 kinds of ground material were put in a magic chest beside him,
// "No allocator set in BaseDynamicArray"; 12:55 "there is no situation were limiting the player to 64 is acceptable")
// For each tool category (blocks, roofs, ground, overgrowth) the game keeps a list of the different materials the player
// has in the bag and the base's magic chests, with the amounts (enshrouded.exe 0x14040ea00-0x14040ee60: every build
// menu material list, its category from its equipment slot; the add at 0x14040c010, 24 B per kind). The list is the
// game's BaseDynamicArray {data, count, capacity, grow function, allocator (low bit: may allocate), 64 entries inline}
// and has no allocator: it can hold 64 kinds, the 65th crashes the game. The game's own ground materials are 56, so
// with FlameKit's a player can go past 64. When such a list is full, FlameKit gives it an allocator (below, the game's
// allocator interface: +0x8 allocate(size, alignment, flags, ...), +0x10 free(pointer, size)); the game's own grow
// function then moves it to a bigger block as it does for its other lists. No limit.
void* fk_list_alloc(void*, size_t size, size_t align, uint64_t, uint64_t) {
    return _aligned_malloc(size ? size : 16, align < 16 ? 16 : align);
}
void fk_list_free(void*, void* p, uint64_t) {
    if (p) _aligned_free(p);
}
struct FkAllocator {
    const void* const* vtable;
};
void fk_list_unused(void*) {}
const void* const kFkAllocatorVtable[] = {reinterpret_cast<const void*>(&fk_list_unused), reinterpret_cast<const void*>(&fk_list_alloc),
                                          reinterpret_cast<const void*>(&fk_list_free), reinterpret_cast<const void*>(&fk_list_unused)};
FkAllocator g_fk_allocator{kFkAllocatorVtable};
// (owner 2026-11-29 13:05: then the build menu crashed the same way picking a ground shape, a second list of the
// same kind in its material picker, enshrouded.exe 0x140d88a00) Every grow function of this kind of list (24 B
// entries, 64 inline; one copy per use in the game, found by its bytes, 10 in build 1287369) gets the allocator when
// the list has none, so none of them can crash at 65.
const uint8_t kGrow24x64[] = {0x40, 0x56, 0x57, 0x41, 0x57, 0x48, 0x83, 0xec, 0x30, 0x4c, 0x8b, 0x79, 0x10, 0x48, 0x8b, 0xf2, 0x48, 0x8b, 0xf9, 0x49, 0x3b, 0xd7, 0x75, 0x0b, 0xb0, 0x01, 0x48, 0x83, 0xc4, 0x30, 0x41, 0x5f, 0x5f, 0x5e, 0xc3, 0x48, 0x89, 0x6c, 0x24, 0x28, 0x4c, 0x89, 0x74, 0x24, 0x20, 0x4d, 0x85, 0xff, 0x74, 0x09, 0xf6, 0x41, 0x20, 0x01, 0x49, 0x8b, 0xd7, 0x74, 0x05, 0xba, 0x40, 0x00, 0x00, 0x00, 0x48, 0x39, 0x71, 0x08, 0x4c, 0x8b, 0xf6, 0x48, 0x8b, 0x29, 0x4c, 0x0f, 0x42, 0x71, 0x08, 0x48, 0x89, 0x5c, 0x24, 0x60, 0x49, 0x83, 0xff, 0x40, 0x77, 0x22, 0x48, 0x3b, 0xf2, 0x77, 0x1d, 0x33, 0xdb, 0x4c, 0x89, 0x71, 0x08, 0x48, 0x85, 0xf6, 0x48, 0x89, 0x71, 0x10, 0x48, 0x8d, 0x41, 0x28, 0x48, 0x0f, 0x45, 0xd8, 0x48, 0x89, 0x19, 0xe9, 0xf4, 0x00, 0x00, 0x00, 0x48, 0x85, 0xf6, 0x75, 0x04, 0x33, 0xdb, 0xeb, 0x75, 0x48, 0x3b, 0xf2, 0x77, 0x06, 0x48, 0x8d, 0x59, 0x28, 0xeb, 0x6a, 0x48, 0x8b, 0x41, 0x20, 0x48, 0x8b, 0xc8, 0x48, 0x83, 0xe1, 0xfe, 0x75, 0x0b, 0x45, 0x84, 0xc0, 0x0f, 0x84, 0xe4, 0x00, 0x00, 0x00, 0xeb, 0x39, 0xa8, 0x01, 0x75, 0x0b, 0x45, 0x84, 0xc0, 0x0f, 0x84, 0xf6, 0x00, 0x00, 0x00, 0xeb, 0x2a, 0x48, 0x8d, 0x14, 0x76, 0x48, 0xc1, 0xe2, 0x03, 0x45, 0x84, 0xc0, 0x41, 0xb8, 0x10, 0x00, 0x00, 0x00, 0x74, 0x1e, 0x4c, 0x8d, 0x4c, 0x24, 0x50, 0xc6, 0x44, 0x24, 0x50, 0x00};
// (owner 2026-12-03 13:56, a tester's game: "he tried to make the Amethyst Block and he crashed again"; his crash dump:
// "No allocator set in BaseDynamicArray", the grow function 0x140304120 of build 1313305 asked for 128 entries) The
// materials last picked or made: six lists of 4-byte item ids, 64 each, one per tool category (enshrouded.exe 1313305
// 0x140412340 / 0x140412d60 put an item in front; the lists never got shorter), so they hold every kind a player ever
// picked or crafted; with FlameKit's blocks a player gets past 64 and the 65th stopped the game.
// 0.15.579 let these lists grow (FlameKit's allocator on their grow functions, like the materials on hand). WRONG:
// (owner 15:05 "a ton of errors 'Save data error. Data could not be overwritten.'") the character save copies the six
// lists into fixed slots of 64 (1313305 0x140e41850, the third step of the client's character save: 0x140e454d0 per
// list, no grow function there) and a longer list fails the whole save ("[client] Failed to save out of memory", error
// 0x27; every failure came seconds after "a 64-entry game list got FlameKit's allocator"). Since 0.15.581 the lists
// keep the game's size: the insert (recent_insert_detour, below) drops the oldest entry when a list is full.
using GrowFn = uint64_t (*)(uint8_t* list, uint64_t capacity, uint64_t flag);
constexpr int kGrowMax = 16;  // (build 1313305: 7)
GrowFn g_grow[kGrowMax] = {};
std::atomic<uint32_t> g_grow_armed{0};
void arm_list(uint8_t* list) {
    if (!list) return;
    uint64_t& allocator = *reinterpret_cast<uint64_t*>(list + 0x20);
    if ((allocator & ~uint64_t(1)) != 0) return;
    allocator = reinterpret_cast<uint64_t>(&g_fk_allocator) | 1;
    if (g_grow_armed.fetch_add(1) < 8) say(fklog::kInfo, "lists: a 64-entry game list got FlameKit's allocator (it can grow now)");
}
template <int N>
uint64_t grow_detour(uint8_t* list, uint64_t capacity, uint64_t flag) {
    if (capacity > 0x40) arm_list(list);
    return g_grow[N](list, capacity, flag);
}
using GrowDetour = uint64_t (*)(uint8_t*, uint64_t, uint64_t);
template <int... I>
constexpr std::array<GrowDetour, sizeof...(I)> grow_detours(std::integer_sequence<int, I...>) {
    return {&grow_detour<I>...};
}
const auto kGrowDetours = grow_detours(std::make_integer_sequence<int, kGrowMax>{});
int hook_grow_functions() {
    auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    int n = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if (std::memcmp(sec->Name, ".text", 5) != 0) continue;
        uint8_t* p = base + sec->VirtualAddress;
        const size_t size = sec->Misc.VirtualSize;
        for (size_t o = 0; o + sizeof kGrow24x64 <= size && n < kGrowMax; o += 16) {  // functions start 16-aligned
            if (p[o] != kGrow24x64[0] || std::memcmp(p + o, kGrow24x64, sizeof kGrow24x64) != 0) continue;
            char name[96];
            snprintf(name, sizeof name, "flamekit: 64-entry list grow %d (blocks)", n);
            if (emf::hook_address(name, p + o, reinterpret_cast<void*>(kGrowDetours[n]), reinterpret_cast<void**>(&g_grow[n]))) ++n;
        }
    }
    return n;
}
// The insert into a list of the materials last picked or made (list, index (0: in front), the item id; returns the
// new entry). Its callers take an item that is already in the list out first, so a full list only gets a NEW kind
// here: then the last entry (the oldest) goes, and the list keeps the 64 entries its save slot holds. A list with an
// allocator (none of the game's) is left as it is.
using RecentInsert = uint32_t* (*)(uint8_t* list, uint64_t index, const uint32_t* item);
RecentInsert g_recent_insert = nullptr;
std::atomic<uint32_t> g_recent_dropped{0};
uint32_t* recent_insert_detour(uint8_t* list, uint64_t index, const uint32_t* item) {
    if (list) {
        uint64_t& count = *reinterpret_cast<uint64_t*>(list + 0x8);
        const uint64_t cap = *reinterpret_cast<const uint64_t*>(list + 0x10);
        const uint64_t allocator = *reinterpret_cast<const uint64_t*>(list + 0x20);
        if (cap > 0 && count >= cap && (allocator & ~uint64_t(1)) == 0 && index < cap) {
            const uint32_t oldest = (*reinterpret_cast<uint32_t**>(list))[count - 1];
            count = cap - 1;
            if (g_recent_dropped.fetch_add(1) < 5)
                say(fklog::kInfo, "build menu: materials last picked or made: a list is full (%llu kinds): the oldest (%08x) makes room for %08x",
                    static_cast<unsigned long long>(cap), oldest, item ? *item : 0u);
        }
    }
    return g_recent_insert(list, index, item);
}

using MatAdd = void (*)(uint8_t* list, const uint32_t* item, uint32_t a3, uint64_t a4, uint8_t a5);
MatAdd g_mat_add = nullptr;
std::atomic<uint32_t> g_mat_grown{0};
// (owner 2026-12-02 18:59 "the doubling up of block quantity when you select them in the build tool"; 19:07 "only the
// new blocks ... the quantity on hand") The game builds each category's materials on hand from the block lists of that
// slot: for every list, for every item in it, the amount the player has (enshrouded.exe 1313305 0x140413ec0-0x140414005:
// the lists from the registry's map, items via their rel field; the add 0x1404111c0 sums an item already in the list,
// entry +0x10 the amount). A FlameKit block is in FlameKit's own list, and the picked one is also put into the game's
// list (the pick, above: the server checks the pick against that list) - so while it is picked it was counted twice.
// (19:16 owner: skipping the second add showed 0: the first add of the build can be one of 0) 0.15.586-0.15.635 kept the
// larger of the two amounts, not their sum: WRONG too (owner 2026-12-06 09:38 "I have 10288 in my bag", the menu said
// 5000): the game adds the bag stack by stack, so the larger of 5000, 5000 and 288 was shown. 0.15.636 skipped an add
// that repeated one of the same rebuild. Since 0.15.637 there is nothing to repair: the picked block leaves FlameKit's
// list while it is in the game's (pick_building_material), so it is in one list only and every add is the game's own.
uint8_t* fk_block_entry(uint8_t* list, uint32_t id) {
    bool fk = false;
    for (const Block& b : kBlocks)
        if (b.id == id) { fk = true; break; }
    if (!fk) return nullptr;
    uint8_t* data = *reinterpret_cast<uint8_t**>(list);
    const uint64_t n = *reinterpret_cast<const uint64_t*>(list + 0x8);
    if (!data || n > 4096) return nullptr;
    for (uint64_t i = 0; i < n; ++i)
        if (*reinterpret_cast<const uint32_t*>(data + i * 24) == id) return data + i * 24;  // 24 B entries: the item id first
    return nullptr;
}
// ---- (0.15.635) diagnostics: what the materials on hand got for FlameKit's blocks ----
// (owner 2026-12-06 09:20: in another player's base his Diamond Block in his bag was not in the build menu, while that
// player's own Diamond Block in his bag was; "I've seen this strange bug appear before". The "bag-only blocks missing"
// of 2026-12-04 was parked because no log line showed anything.) The game's rebuild of the materials on hand
// (enshrouded.exe 0x1404138b0 in the Dec 3 build) adds every item through the add above, from three places, told apart
// by the add's own arguments: the materials last picked (fifth argument 1, amount 0), the player's own inventories slot
// by slot (the item is the inventory's slot itself), and a list of item totals (the item is a copy on the rebuild's
// stack). After each rebuild one line lists, for every FlameKit block that got anything, what each place added (the
// game's own count: the slot check 0x140eb3f80) and the amount the list then holds; only when the line differs from the
// last one, so an unchanged menu writes nothing.
struct OnHandTally {
    uint32_t id;
    int64_t recent, inventories, totals;
    uint8_t* list;
};
thread_local bool t_onhand = false;
thread_local uintptr_t t_onhand_mark = 0;  // an address in the rebuild's caller's frame (the rebuild's own frame is below)
thread_local std::vector<OnHandTally> t_onhand_tally;
std::mutex g_onhand_mx;
std::string g_onhand_last;  // the last line written (under g_onhand_mx)
const Block* fk_block_of(uint32_t id) {
    for (const Block& b : kBlocks)
        if (b.id == id) return &b;
    return nullptr;
}
// A FlameKit block's add during a rebuild: noted by where it came from.
void onhand_note(uint8_t* list, const uint32_t* item, uint8_t a5) {
    if (!t_onhand || !list || !item || !*item || !fk_block_of(*item)) return;
    const int64_t amount = item[2] ? 1 : static_cast<int64_t>(item[1]);  // the game's slot check: a single item, or the count
    const uintptr_t at = reinterpret_cast<uintptr_t>(item);
    OnHandTally* t = nullptr;
    for (OnHandTally& x : t_onhand_tally)
        if (x.id == *item && x.list == list) { t = &x; break; }
    if (!t) {
        t_onhand_tally.push_back({*item, 0, 0, 0, list});
        t = &t_onhand_tally.back();
    }
    if (a5) t->recent += amount;
    else if (at < t_onhand_mark && at + 0x10000 > t_onhand_mark) t->totals += amount;
    else t->inventories += amount;
}
using OnHandRebuild = void (*)(uint8_t* self, void* ctx, uint8_t only_current);
OnHandRebuild g_onhand_rebuild = nullptr;
void onhand_rebuild_detour(uint8_t* self, void* ctx, uint8_t only_current) {
    volatile uint8_t mark = 0;
    t_onhand_mark = reinterpret_cast<uintptr_t>(&mark);
    t_onhand_tally.clear();
    t_onhand = true;
    g_onhand_rebuild(self, ctx, only_current);
    t_onhand = false;
    std::string line;
    for (const OnHandTally& t : t_onhand_tally) {
        const uint8_t* e = fk_block_entry(t.list, t.id);
        const Block* b = fk_block_of(t.id);
        char part[256];
        snprintf(part, sizeof part, "%s%s %08x: inventories %lld, totals list %lld%s; in the list: %s%lld", line.empty() ? "" : "; ",
                 b && b->name ? b->name : "?", t.id, static_cast<long long>(t.inventories), static_cast<long long>(t.totals),
                 t.recent ? ", last picked" : "", e ? "" : "NOT THERE ", e ? static_cast<long long>(*reinterpret_cast<const int64_t*>(e + 0x10)) : 0LL);
        line += part;
    }
    if (line.empty()) line = "no FlameKit block in the player's inventories, the totals list or the last picked";
    std::lock_guard<std::mutex> l(g_onhand_mx);
    if (line == g_onhand_last) return;
    g_onhand_last = line;
    say(fklog::kInfo, "build menu: materials on hand rebuilt%s: %s", only_current ? " (the tool's category)" : "", line.c_str());
}

void mat_add_detour(uint8_t* list, const uint32_t* item, uint32_t a3, uint64_t a4, uint8_t a5) {
    onhand_note(list, item, a5);
    if (list && item) {
        const uint64_t n = *reinterpret_cast<const uint64_t*>(list + 0x8), cap = *reinterpret_cast<const uint64_t*>(list + 0x10);
        uint64_t& allocator = *reinterpret_cast<uint64_t*>(list + 0x20);
        const void* grow = *reinterpret_cast<void* const*>(list + 0x18);
        if (n >= cap && grow && (allocator & ~uint64_t(1)) == 0) {
            allocator = reinterpret_cast<uint64_t>(&g_fk_allocator) | 1;
            const uint32_t k = g_mat_grown.fetch_add(1);
            if (k < 5)
                say(fklog::kInfo, "build menu: a materials on hand list is full (%llu kinds): it can grow now (FlameKit's allocator)",
                    static_cast<unsigned long long>(cap));
        }
    }
    g_mat_add(list, item, a3, a4, a5);
}

// ---- the build menu's own rows: 8m, 4m Round, 8m Round, Cubes, Extras (the player's game) ----
// The build menu (enshrouded.exe 0x140c3f210, built again every frame it is open) fills its rows (1M, 2M, 4M, 2M
// roofs, 4M roofs, terrain) with the row filler (0x140d142f0: the shapes of a material list with a row tag) and keeps
// them in a list of rows {rows, count, capacity, grow} on its stack: row +4 its label's text id, +0x10 its shapes
// {72-byte entries, count}. (2026-12-01) The row size and the list's stack place are read from the game's code
// (game_sigs.inc kMenuRows: 0x68-byte rows at rbp+0x248 in 1287369, rbp+0x258 in 1313305). Right after its last row
// (the inc of the count) a call to FlameKit is patched in (the inc is done by FlameKit's stub): FlameKit's rows go in
// after the 4M row, copies of it with their own label and shapes (the row filler with the building list and the row's tag).
using RowFill = uint64_t (*)(void* out, const uint8_t* pool, const uint8_t* tag);
RowFill g_row_fill = nullptr;
struct RowList {
    uint8_t* data;
    uint64_t count, cap;
    void* grow;
    uint64_t allocator;
};
constexpr size_t kRowEntry = 72, kRowCap = 256;  // (a row: E.menu_row bytes, 0x68 in 1287369 and 1313305)
alignas(16) uint8_t g_row_data[kAddedRows][kRowCap * kRowEntry];
RowList g_row_lists[kAddedRows];
using ListGrow = uint64_t (*)(void* list, int64_t neg_count, uint64_t flag);
std::atomic<bool> g_rows_broken{false};
std::atomic<unsigned long> g_rows_crash{0};
std::atomic<uint32_t> g_rows_said{0};
// (owner 15:10 "I cannot scroll wheel down to the last 2 rows in the list. its skips over them") The menu's row state
// (rdi at the patch place): +0 the selected row, +8 one entry (8 bytes) per row {data, count, capacity, grow, allocator}
// filled once when empty; it had room for 6 rows (no allocator) and the scroll wraps at its count. It gets FlameKit's
// allocator and an entry for each row FlameKit added.
void fix_row_state(uint8_t* st, uint64_t rows) {
    if (!st) return;
    uint8_t* L = st + 8;
    uint64_t& allocator = *reinterpret_cast<uint64_t*>(L + 0x20);
    if ((allocator & ~uint64_t(1)) == 0) allocator = reinterpret_cast<uint64_t>(&g_fk_allocator) | 1;
    uint64_t& count = *reinterpret_cast<uint64_t*>(L + 0x8);
    if (count == 0 || count >= rows || rows > 64) return;  // empty: the game fills it itself (it can grow now)
    if (rows > *reinterpret_cast<uint64_t*>(L + 0x10)) {
        void* grow = *reinterpret_cast<void**>(L + 0x18);
        if (!grow || !(reinterpret_cast<ListGrow>(grow)(L, -static_cast<int64_t>(rows), 1) & 0xff)) return;
    }
    uint64_t* data = *reinterpret_cast<uint64_t**>(L);
    if (!data) return;
    while (count < rows) data[count++] = 0;
}
uint8_t* g_row_state = nullptr;
void read_menu_selection(const uint8_t* rows, uint64_t count) {
    const uint8_t* st = g_row_state;
    if (!st || !rows) return;
    const uint64_t row = *reinterpret_cast<const uint64_t*>(st);
    const uint64_t* cols = *reinterpret_cast<uint64_t* const*>(st + 8);
    const uint64_t ncols = *reinterpret_cast<const uint64_t*>(st + 0x10);
    if (row >= count || !cols || row >= ncols) return;
    const uint64_t col = cols[row];
    const uint8_t* shapes = *reinterpret_cast<uint8_t* const*>(rows + row * static_cast<size_t>(E.menu_row) + 0x10);
    const uint64_t nshapes = *reinterpret_cast<const uint64_t*>(rows + row * static_cast<size_t>(E.menu_row) + 0x18);
    if (!shapes || col >= nshapes) return;
    const uint32_t item = *reinterpret_cast<const uint32_t*>(shapes + col * kRowEntry + 8);
    if (g_menu_item.exchange(item) != item) {
        g_menu_changed_at.store(GetTickCount64(), std::memory_order_relaxed);
        static std::atomic<int> n{0};
        if (n.fetch_add(1) < 20) say(fklog::kInfo, "build menu: selected row %llu shape %llu: item 0x%08x", static_cast<unsigned long long>(row),
                                     static_cast<unsigned long long>(col), item);
    }
}
void add_rows_inner(uint8_t* rbp) {
    // the game's row list {data, count, capacity, grow, allocator}: its count is what the patched inc counts up
    // ([rbp+0x250] in 1287369, [rbp+0x260] in 1313305: read from the instruction, g_rows_count_at)
    uint8_t* L = rbp + E.menu_count_at - 8;
    uint8_t* data = *reinterpret_cast<uint8_t**>(L);
    uint64_t& count = *reinterpret_cast<uint64_t*>(L + 0x8);
    const uint64_t cap = *reinterpret_cast<uint64_t*>(L + 0x10);
    void* grow = *reinterpret_cast<void**>(L + 0x18);
    const bool first = g_rows_said.fetch_add(1) == 0;
    if (first) say(fklog::kInfo, "build menu rows: first call (%llu rows, capacity %llu)", static_cast<unsigned long long>(count),
                    static_cast<unsigned long long>(cap));
    if (!data || count == 0 || count > 64 || !g_row_fill) return;
    int64_t at = -1;
    for (uint64_t i = 0; i < count; ++i) {
        const uint32_t label = *reinterpret_cast<const uint32_t*>(data + i * static_cast<size_t>(E.menu_row) + 4);
        for (int r = 0; r < kAddedRows; ++r)
            if (label == g_row_label_id[r]) return;  // in already
        if (label == kLabel4mId) at = static_cast<int64_t>(i);
    }
    if (at < 0) {
        if (first) {
            char labels[256] = {};
            for (uint64_t i = 0; i < count && i < 12; ++i)
                snprintf(labels + std::strlen(labels), sizeof labels - std::strlen(labels), " %08x",
                         *reinterpret_cast<const uint32_t*>(data + i * static_cast<size_t>(E.menu_row) + 4));
            say(fklog::kWarn, "build menu rows: no 4M row found (labels:%s): FlameKit's rows are not shown", labels);
        }
        return;
    }
    int add = 0;
    for (int r = 0; r < kAddedRows; ++r) {
        g_row_lists[r] = {g_row_data[r], 0, kRowCap, nullptr, 0};
        g_row_fill(&g_row_lists[r], kBuildingPoolRef, g_row_tag[kAddedRowTag[r]]);
        if (g_row_lists[r].data != g_row_data[r] || g_row_lists[r].count > kRowCap) g_row_lists[r].count = 0;  // (never)
        if (g_row_lists[r].count) ++add;
    }
    if (first)
        say(fklog::kInfo, "build menu rows: 4M row is row %lld; the row filler found %llu (8m), %llu (4m round), %llu (8m round), %llu (cubes) and %llu (extras) shapes",
            at, static_cast<unsigned long long>(g_row_lists[0].count), static_cast<unsigned long long>(g_row_lists[1].count),
            static_cast<unsigned long long>(g_row_lists[2].count), static_cast<unsigned long long>(g_row_lists[3].count),
            static_cast<unsigned long long>(g_row_lists[4].count));
    if (!add) return;
    const uint64_t need = count + static_cast<uint64_t>(add);
    if (need > cap) {
        // (14:09: the game's row list has room for 6 rows and no allocator: its grow stopped the game; it was caught)
        // the list gets FlameKit's allocator first, as the 64-entry lists do
        uint64_t& allocator = *reinterpret_cast<uint64_t*>(L + 0x20);
        if ((allocator & ~uint64_t(1)) == 0) allocator = reinterpret_cast<uint64_t>(&g_fk_allocator) | 1;
        if (!grow || !(reinterpret_cast<ListGrow>(grow)(L, -static_cast<int64_t>(need), 0) & 0xff)) return;
        data = *reinterpret_cast<uint8_t**>(L);
        if (!data || *reinterpret_cast<uint64_t*>(L + 0x10) < need) return;
    }
    const uint64_t tail = count - static_cast<uint64_t>(at) - 1;
    std::memmove(data + (at + 1 + add) * static_cast<size_t>(E.menu_row), data + (at + 1) * static_cast<size_t>(E.menu_row), tail * static_cast<size_t>(E.menu_row));
    int k = 0;
    for (int r = 0; r < kAddedRows; ++r) {
        if (!g_row_lists[r].count) continue;
        uint8_t* dst = data + (at + 1 + k) * static_cast<size_t>(E.menu_row);
        std::memcpy(dst, data + at * static_cast<size_t>(E.menu_row), static_cast<size_t>(E.menu_row));
        *reinterpret_cast<uint32_t*>(dst + 4) = g_row_label_id[r];
        *reinterpret_cast<uint8_t**>(dst + 0x10) = g_row_lists[r].data;
        *reinterpret_cast<uint64_t*>(dst + 0x18) = g_row_lists[r].count;
        ++k;
    }
    count = need;
    fix_row_state(g_row_state, need);
    read_menu_selection(data, count);
    if (first)
        say(fklog::kInfo, "build menu: %d rows added after the 4M row (8M, 4m Round, 8m Round, Cubes, Extras)", add);
}
void fk_add_rows(uint8_t* rbp, uint8_t* row_state) {
    g_row_state = row_state;
    if (g_rows_broken.load()) {
        static std::atomic<bool> told{false};
        if (!told.exchange(true))
            say(fklog::kError, "build menu rows: a crash was caught (code 0x%08lx): FlameKit's rows are off", g_rows_crash.load());
        return;
    }
    __try {
        add_rows_inner(rbp);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_rows_broken = true;
        g_rows_crash = GetExceptionCode();
    }
}
// Executable memory within 2 GB of `near` (for the call patched into the menu).
void* alloc_exec_near(const void* near_addr, size_t n) {
    void* p = alloc_near(near_addr, n);
    DWORD old = 0;
    if (p && !VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &old)) return nullptr;
    return p;
}
// (2026-11-29, owner 17:05 "extend this range so you can push the piece out further") Q + mouse wheel pushes the build
// preview away one step per wheel click, and the game's input handler caps the steps at 3: "mov r12d, 3" right after
// it adds the clicks to the player's building distance byte (ClientOnlyPlayerInput +0x1b; +0x5bf of the handler's data).
// Raised here in memory to kPreviewSteps (the counter is one byte: at most 255).
constexpr uint8_t kPreviewSteps = 16;
bool patch_preview_steps() {
    const uintptr_t site = sig::addr(sig::kPreviewSteps);  // (the constant itself: mov r12d, 3)
    if (!site || sig::cap(sig::kPreviewSteps, 0) != 3) {
        say(fklog::kWarn, "build preview distance: the game's 3-step cap was not found (a game update?): left at 3");
        return false;
    }
    uint8_t* imm = reinterpret_cast<uint8_t*>(site);  // the 32-bit constant of mov r12d, 3
    DWORD old = 0;
    if (!VirtualProtect(imm, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    const uint32_t steps = kPreviewSteps;
    std::memcpy(imm, &steps, 4);
    DWORD tmp = 0;
    VirtualProtect(imm, 4, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), imm, 4);
    return true;
}

// (2026-11-29, owner 22:29 "expanding the size the blue preview can handle, because a lot of these bigger pieces can't
// be previewed") The aiming preview of a shape is built from its model (0x1401df330: the cells padded by 7, then meshed)
// in a scratch block of 1 MB ("mov r8d, 0x100000" before 0x1400fdaf0): the cell grids, the vertex list (52 bytes each)
// and the index list come out of it, the lists doubling as they fill. The bigger curved and hollow shapes need more
// than 1 MB, it was thought; raised here in memory. (00:02 log: the builder worked; the real limit was the preview
// holder's 1024 cells, below. This stays: harmless.)
constexpr uint32_t kPreviewScratch = 0x800000;  // 8 MB
bool patch_preview_scratch() {
    const uintptr_t site = sig::addr(sig::kPreviewScratch);  // (the constant itself: mov r8d, 0x100000)
    if (!site || sig::cap(sig::kPreviewScratch, 0) != 0x100000) {
        say(fklog::kWarn, "preview size: the game's 1 MB preview scratch was not found (a game update?): left as it is");
        return false;
    }
    uint8_t* imm = reinterpret_cast<uint8_t*>(site);  // the 32-bit constant of mov r8d, 0x100000
    DWORD old = 0;
    if (!VirtualProtect(imm, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    std::memcpy(imm, &kPreviewScratch, 4);
    DWORD tmp = 0;
    VirtualProtect(imm, 4, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), imm, 4);
    return true;
}

// (2026-11-30 00:02 preview log: the 8m pieces 16 x 16 x 16 cells came back 0 from the second step, every frame; 16 x 4 x 16
// and smaller worked) After the mesh, the preview's cells go into a holder from a pool (client exe 0x140050480 takes one
// with 0x1400570e0, 0x8e8 B each): a list of 2-byte cells (+0x20 pointer, +0x28 count, +0x30 room, +0x38 its grow
// function 0x14004f550, +0x40 its allocator) and a bitmap of the filled cells (+0x848 pointer, +0x850 bits, +0x858 its
// allocator), both inside the holder, room for 1024 cells, no allocator: a model of more cells is refused (x*y*z > the
// room: no preview). Turning the preview (0x140057c60) copies the cells through a list of its own (1024 on the stack, no
// allocator either: more would stop the game). FlameKit gives the holder's lists an allocator of its own (the game's
// interface: +8 allocate, +0x10 free; the game frees through it) and room for the model's cells before they are
// filled; a list without an allocator that has to grow gets FlameKit's too.
uint32_t safe_u32(const uint8_t* p);  // (below)
// (the allocator: g_fk_allocator, above, as for the materials-on-hand lists)
uint32_t safe_u32(const uint8_t* p);  // (below)
using CellsStep = uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
using HolderGet = uint64_t (*)(uint64_t, uint64_t);
CellsStep g_cells_step = nullptr;
HolderGet g_holder_get = nullptr;
ListGrow g_list_grow = nullptr;
thread_local uint64_t t_cells_needed = 0;
std::atomic<int> g_cells_said{0};
uint64_t list_grow_detour(void* list, int64_t want, uint64_t flag) {
    uint64_t* alloc = reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(list) + 0x20);
    if (*alloc == 0) *alloc = reinterpret_cast<uint64_t>(&g_fk_allocator) | 1;  // the low bit: may allocate
    return g_list_grow(list, want, flag);
}
uint64_t holder_get_detour(uint64_t pool, uint64_t out) {
    const uint64_t r = g_holder_get(pool, out);
    uint8_t* h = out ? *reinterpret_cast<uint8_t**>(out + 8) : nullptr;
    const uint64_t need = t_cells_needed;
    if (!h || need <= 0x400 || !E.holder) return r;
    // the cell list {data, count, capacity, grow, allocator} at E.holder_list (+0x20 in 1287369), its bitmap {data,
    // capacity, allocator} at E.holder_bits (+0x848), the bitmap's own room right after it
    const int L = E.holder_list, B = E.holder_bits;
    uint64_t* list_alloc = reinterpret_cast<uint64_t*>(h + L + 0x20);
    if (*list_alloc == 0) *list_alloc = reinterpret_cast<uint64_t>(&g_fk_allocator) | 1;
    const bool list_ok = *reinterpret_cast<uint64_t*>(h + L + 0x10) >= need ||
                         (g_list_grow(h + L, -static_cast<int64_t>(need), 0) & 0xff) != 0;
    bool bits_ok = *reinterpret_cast<uint64_t*>(h + B + 8) >= need;
    if (!bits_ok && *reinterpret_cast<uint8_t**>(h + B) == h + B + 0x18 && *reinterpret_cast<uint64_t*>(h + B + 0x10) == 0) {
        const uint64_t bits = (need + 63) & ~uint64_t(63);
        if (void* m = _aligned_malloc(bits / 8, 16)) {
            std::memset(m, 0, bits / 8);
            *reinterpret_cast<uint64_t*>(h + B + 0x10) = reinterpret_cast<uint64_t>(&g_fk_allocator);
            *reinterpret_cast<void**>(h + B) = m;
            *reinterpret_cast<uint64_t*>(h + B + 8) = bits;
            bits_ok = true;
        }
    }
    if ((!list_ok || !bits_ok) && g_cells_said.fetch_add(1) < 20)
        say(fklog::kWarn, "preview cells: room for %llu cells could not be made (list %s, bitmap %s)",
            static_cast<unsigned long long>(need), list_ok ? "ok" : "NOT", bits_ok ? "ok" : "NOT");
    if (!bits_ok) *reinterpret_cast<uint64_t*>(h + L + 0x10) = std::min<uint64_t>(*reinterpret_cast<uint64_t*>(h + L + 0x10), 0x400);  // refused as before
    return r;
}
uint64_t cells_step_detour(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7, uint64_t a8) {
    const uint64_t before = t_cells_needed;
    t_cells_needed = a3 > 0x10000 ? uint64_t(safe_u32(reinterpret_cast<const uint8_t*>(a3))) * safe_u32(reinterpret_cast<const uint8_t*>(a3) + 4) *
                                        safe_u32(reinterpret_cast<const uint8_t*>(a3) + 8)
                                  : 0;
    const uint64_t r = g_cells_step(a1, a2, a3, a4, a5, a6, a7, a8);
    t_cells_needed = before;
    return r;
}
bool hook_preview_cells() {
    const uintptr_t step = sig::addr(sig::kPreviewStep), get = sig::addr(sig::kPreviewHolder), grow = sig::addr(sig::kPreviewGrow);
    if (!step || !get || !grow || !E.holder) {
        say(fklog::kWarn, "preview cells: the game's preview holder was not found (a game update?): previews stay at 1024 cells");
        return false;
    }
    const bool g = emf::hook_address("flamekit: preview cell list grow (blocks)", reinterpret_cast<void*>(grow),
                                     reinterpret_cast<void*>(&list_grow_detour), reinterpret_cast<void**>(&g_list_grow));
    const bool h = g && emf::hook_address("flamekit: preview holder (blocks)", reinterpret_cast<void*>(get),
                                          reinterpret_cast<void*>(&holder_get_detour), reinterpret_cast<void**>(&g_holder_get));
    const bool s2 = h && emf::hook_address("flamekit: preview cells step (blocks)", reinterpret_cast<void*>(step),
                                           reinterpret_cast<void*>(&cells_step_detour), reinterpret_cast<void**>(&g_cells_step));
    say(s2 ? fklog::kInfo : fklog::kWarn, "preview cells: %s", s2 ? "big pieces get room for all their cells" : "a hook could NOT be set: previews stay at 1024 cells");
    return s2;
}

bool patch_menu_rows() {
    // the inc of the row count after the last row: 48 FF 85 <disp32> (inc qword [rbp+disp]; 0x250 in 1287369, 0x260 in
    // 1313305: the row list's place on the stack moves with the game's builds, so it is read from the instruction)
    const uintptr_t site = E.rows ? sig::addr(sig::kMenuRows) : 0;
    if (!site) {
        say(fklog::kWarn, "build menu rows: the place after the game's last row was not found (or its row size and stack place were not read)");
        return false;
    }
    uint8_t inc[7];
    std::memcpy(inc, reinterpret_cast<const void*>(site), 7);
    static const uint8_t kInc[3] = {0x48, 0xFF, 0x85};
    int32_t disp = 0;
    std::memcpy(&disp, inc + 3, 4);
    if (std::memcmp(inc, kInc, 3) != 0 || disp != E.menu_count_at) {
        say(fklog::kWarn, "build menu rows: the place after the game's last row is not the row count's inc");
        return false;
    }
    say(fklog::kInfo, "build menu rows: rows of 0x%x bytes, the row count at [rbp+0x%x]", static_cast<unsigned>(E.menu_row),
        static_cast<unsigned>(disp));
    uint8_t* stub = static_cast<uint8_t*>(alloc_exec_near(reinterpret_cast<void*>(site), 256));
    if (!stub) {
        say(fklog::kWarn, "build menu rows: no executable memory near the menu code");
        return false;
    }
    std::vector<uint8_t> s;
    auto put = [&](std::initializer_list<uint8_t> b) { s.insert(s.end(), b.begin(), b.end()); };
    s.insert(s.end(), inc, inc + 7);                                    // inc qword [rbp+disp] (the replaced instruction)
    put({0x50, 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53});  // push rax rcx rdx r8 r9 r10 r11
    put({0x48, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00});                    // sub rsp, 0x90
    for (uint8_t m : {0x44, 0x4C, 0x54, 0x5C, 0x64, 0x6C}) put({0xF3, 0x0F, 0x7F, m, 0x24, static_cast<uint8_t>(0x20 + (m - 0x44) * 2)});
    put({0x48, 0x89, 0xE9});                                            // mov rcx, rbp
    put({0x48, 0x89, 0xFA});                                            // mov rdx, rdi (the menu's row state)
    put({0x48, 0xB8});                                                  // mov rax, fk_add_rows
    const uint64_t fn = reinterpret_cast<uint64_t>(&fk_add_rows);
    for (int i = 0; i < 8; ++i) s.push_back(static_cast<uint8_t>(fn >> (i * 8)));
    put({0xFF, 0xD0});                                                  // call rax
    for (uint8_t m : {0x44, 0x4C, 0x54, 0x5C, 0x64, 0x6C}) put({0xF3, 0x0F, 0x6F, m, 0x24, static_cast<uint8_t>(0x20 + (m - 0x44) * 2)});
    put({0x48, 0x81, 0xC4, 0x90, 0x00, 0x00, 0x00});                    // add rsp, 0x90
    put({0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5A, 0x59, 0x58});  // pop r11 r10 r9 r8 rdx rcx rax
    put({0xC3});                                                        // ret
    std::memcpy(stub, s.data(), s.size());
    FlushInstructionCache(GetCurrentProcess(), stub, s.size());
    const int64_t rel = reinterpret_cast<int64_t>(stub) - static_cast<int64_t>(site + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) return false;
    uint8_t call[7] = {0xE8, 0, 0, 0, 0, 0x90, 0x90};
    const int32_t r32 = static_cast<int32_t>(rel);
    std::memcpy(call + 1, &r32, 4);
    // the game's code in memory (never on disk): made writable for these 7 bytes, then back
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(site), sizeof call, PAGE_EXECUTE_READWRITE, &old)) {
        say(fklog::kWarn, "build menu rows: the menu code could not be made writable (%lu)", GetLastError());
        return false;
    }
    std::memcpy(reinterpret_cast<void*>(site), call, sizeof call);
    DWORD tmp = 0;
    VirtualProtect(reinterpret_cast<void*>(site), sizeof call, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(site), sizeof call);
    return true;
}

// ---- preview models (the player's game) ----
// (owner 14:30 "the blue outline shape doesn't match the currently selected block size") The aiming preview is the
// VoxelModelResource named by the item's equipment.voxelObject (+0x354): {size uint3, data (int32 offset from the
// field, count), isTerrain}, then one byte per cell (0x12 filled, 0 empty; the stairs: 0x01 around the diagonal). Each
// big shape names its own GUID there (BigShape::mg). The game's key lookup (0x141080b60: GUID + type -> the resource's
// index) is answered for it with the source's GUID, so everything the game loads for it is the 4 m shape's; the preview
// model getter (0x1402f82d0, out {system, {model, ...}, index}) then gets FlameKit's model instead of the 4 m one, once
// the 4 m one is checked to be laid out as above.
using KeyLookup = void* (*)(void* out, void* system, const uint8_t* key);
KeyLookup g_key_lookup = nullptr, g_key_impl = nullptr;
// (15:05 run: no lookup of the new GUIDs came through the thunk at 0x141080b60) The thunk calls the resource system's
// own lookup (system +0x7d8); other places call that directly. It is hooked too, the first time the thunk runs.
bool remap_key(const uint8_t* key, uint8_t* k) {
    if (!key) return false;
    // (2026-11-30 22:02) a lookup of a FlameKit material GUID (any type) gets the resources of the material it is drawn
    // and played like (mg, Granite's): the GUID only names FlameKit's voxels in the world table and in saves
    for (const Block& b : kBlocks)
        if (b.has_omg && std::memcmp(key, b.omg, 16) == 0) {
            static std::atomic<int> said{0};
            if (said.fetch_add(1) < 30)
                say(fklog::kInfo, "material %u: key lookup for its own material GUID (type %08x) answered with %s", b.material,
                    *reinterpret_cast<const uint32_t*>(key + 16), emf::guid_to_text(b.mg).c_str());
            std::memcpy(k, key, 24);
            std::memcpy(k, b.mg, 16);
            return true;
        }
    for (const BigShape& bs : kBig)
        if (!terrain_kind(bs.kind) && std::memcmp(key, bs.mg, 16) == 0) {
            static std::atomic<int> said{0};
            if (said.fetch_add(1) < 30)
                say(fklog::kInfo, "preview: key lookup for %s (type %08x) answered with the 4 m one", bs.debug_name,
                    *reinterpret_cast<const uint32_t*>(key + 16));
            std::memcpy(k, key, 24);
            std::memcpy(k, bs.smg, 16);
            return true;
        }
    return false;
}
// ---- material 213 (2026-11-30 12:35, owner: the Ice Block's own material number, "I don't want to reuse an existing
// one") ----
// The game's resources are looked up by key (GUID + type: system +0x7d8, a handle) and then resolved (system +0x7e8,
// called by 0x1410806a0: out {pointer, size (8 B), flags}). 12:58 log: on joining a world the game looks up and
// resolves the building drawing table (BuildingMaterialBlendingResource 15506ca1, type bea8708a, 792524 B), the ground
// one, the voxel world (VoxelWorldResource 509feadb, type 75f48072, twice) and the removal settings. A FlameKit block
// of a material past the game's 212 needs: its number in the voxel world's materialGuids (+0x1c, 16 B per number; a
// SolidVoxelMaterial: sounds, physics), written in place as the world is resolved; a drawing entry (the table, a
// bigger copy given instead of the game's: build_ice_table); a removal entry (ensure_digging).
struct Watched {
    std::atomic<uint32_t> type{0}, handle{0};
};
Watched g_watch[32];
std::atomic<int> g_watch_n{0};
constexpr uint32_t kTypeVoxelWorld = 0x75f48072u;
constexpr uint32_t kTypeBuildingParams = 0xf7452b6bu;  // keen::BuildingMaterialParametersResource (the edge objects)
bool watched_type(uint32_t t) { return t == 0xbea8708au || t == kTypeVoxelWorld || t == kTypeBuildingParams; }
uint32_t watched_handle_type(uint32_t h) {
    for (int i = 0; i < g_watch_n.load() && i < 32; ++i)
        if (g_watch[i].handle.load() == h) return g_watch[i].type.load();
    return 0;
}
using Resolve = void* (*)(void* out, void* system, uint32_t handle);
Resolve g_resolve = nullptr;
std::atomic<const uint8_t*> g_bld_mem{nullptr};  // the game's building drawing table in memory (find_building_table)
std::atomic<uint8_t*> g_bld_new{nullptr};        // FlameKit's bigger copy
std::atomic<uint64_t> g_bld_new_size{0};
std::mutex g_bld_mx;
uint8_t* build_ice_table(const uint8_t* b, size_t n, size_t* out_size);  // (below)
uint8_t* build_params_table(const uint8_t* b, size_t n, size_t* out_size);  // (below)
std::atomic<const uint8_t*> g_bmp_mem{nullptr};  // the game's edge object table (BuildingMaterialParametersResource) as resolved
std::atomic<uint8_t*> g_bmp_new{nullptr};        // FlameKit's copy with entries for its own numbers
std::atomic<uint64_t> g_bmp_new_size{0};
void world_materials(uint8_t* w, uint64_t size) {
    // VoxelWorldResource.materialGuids (256 GUIDs; +0x1c in 1287369 and 1313305)
    if (!gl::ok(gl::kWorld)) return;  // (the safety check then stops a dedicated server: g_world_guids_ok stays false)
    const int mg = LY.world_material_guids;
    if (!w || size < static_cast<uint64_t>(mg) + 256 * 16) return;
    static const uint8_t zero[16] = {};
    for (const Block& bl : kBlocks) {
        if (!bl.has_omg || !bl.material) continue;  // (a game material: the game's own entry; 0: left out this time)
        uint8_t* g = w + mg + bl.material * 16;
        const uint8_t* mine = bl.has_omg ? bl.omg : bl.mg;  // (22:02) its own material GUID
        if (std::memcmp(g, mine, 16) == 0) continue;
        if (std::memcmp(g, zero, 16) != 0) {
            say(fklog::kWarn, "material %u: the voxel world already has a material there (%s): %s not added", bl.material,
                emf::guid_to_text(g).c_str(), bl.debug_name);
            continue;
        }
        const bool ok = emf::api()->write_memory && emf::api()->write_memory(g, mine, 16);
        say(ok ? fklog::kInfo : fklog::kWarn, "material %u: %s in the voxel world (%s, material GUID %s)", bl.material,
            ok ? "added" : "could NOT be added", bl.debug_name, emf::guid_to_text(mine).c_str());
    }
    // the real world (it holds the game's materials; the game's small model worlds hold next to none): all of
    // FlameKit's GUIDs in? (the safety check reads this)
    int used = 0;
    for (int n = 0; n < 256; ++n)
        if (std::memcmp(w + mg + n * 16, zero, 16) != 0) ++used;
    if (used < 100) return;
    bool all = true;
    for (const Block& bl : kBlocks)
        if (bl.has_omg && bl.material && std::memcmp(w + mg + bl.material * 16, bl.omg, 16) != 0) all = false;
    if (all && !g_world_guids_ok.exchange(true)) say(fklog::kInfo, "safety: FlameKit's material GUIDs are in the world's table");
}
// (2026-12-13, owner 16:29 "yes go ahead": FlameKit's own flying cube template) How does an entity template travel?
// Logged on both sides: each key lookup of the fly test's two game templates (the 2 m and 8 m moving platforms,
// TemplateResource 0x39768775) with the handle it gave, and each resolve of such a handle with the data's place and size
// (at most 40 lines of each). Read once a test spawn has been made on the server and seen in a player's game.
constexpr uint32_t kTypeTemplate = 0x39768775u;
const uint8_t kProbeTpl[2][16] = {
    {0xd1, 0x71, 0xaf, 0xb3, 0x95, 0x1b, 0x80, 0x4b, 0xb6, 0x5f, 0xed, 0x35, 0xba, 0x3d, 0x66, 0x45},   // b3af71d1-1b95-4b80-b65f-ed35ba3d6645
    {0xc4, 0x45, 0x0b, 0x8e, 0x16, 0x3a, 0x59, 0x43, 0x89, 0xef, 0x06, 0x5a, 0xa1, 0x68, 0x90, 0xbb}};  // 8e0b45c4-3a16-4359-89ef-065aa16890bb
std::atomic<uint32_t> g_probe_handle[2] = {0, 0};
// (0.15.697) the 2 m and 8 m platforms' template data as the world load resolved it (fk_cube_template.cpp copies the
// 2 m one into FlameKit's cube)
std::atomic<const uint8_t*> g_probe_data[2] = {nullptr, nullptr};
std::atomic<uint64_t> g_probe_size[2] = {0, 0};
void* resolve_detour(void* out, void* system, uint32_t handle) {
    if (fkres::resolve(handle, out)) return out;  // (0.15.703) FlameKit's own resources (fk_resources.cpp)
    void* r = g_resolve(out, system, handle);
    if (!out || !handle) return r;
    for (int i = 0; i < 2; ++i)
        if (handle == g_probe_handle[i].load()) {
            g_probe_data[i] = reinterpret_cast<const uint8_t*>(static_cast<const uint64_t*>(out)[0]);
            g_probe_size[i] = static_cast<const uint64_t*>(out)[1];
            static std::atomic<int> said{0};
            if (said.fetch_add(1) < 40) {
                const uint64_t* o = static_cast<const uint64_t*>(out);
                say(fklog::kInfo, "template probe: resolve of the %s platform's handle %08x: data %p, %llu bytes", i ? "8 m" : "2 m", handle,
                    reinterpret_cast<void*>(o[0]), static_cast<unsigned long long>(o[1]));
            }
        }
    uint64_t* o = static_cast<uint64_t*>(out);
    uint8_t* p = reinterpret_cast<uint8_t*>(o[0]);
    if (!p) return r;
    const uint32_t t = watched_handle_type(handle);
    if (t == kTypeVoxelWorld) world_materials(p, o[1]);
    // (2026-12-05) the edge objects: FlameKit's copy, made once from the game's (the game's own resolve gives it again)
    if (t == kTypeBuildingParams && p != g_bmp_new.load()) {
        uint8_t* nb = g_bmp_new.load();
        if (!nb) {
            std::lock_guard<std::mutex> l(g_bld_mx);
            nb = g_bmp_new.load();
            if (!nb) {
                size_t ns = 0;
                nb = build_params_table(p, static_cast<size_t>(o[1]), &ns);
                if (nb) {
                    g_bmp_mem = p;
                    g_bmp_new_size = ns;
                    g_bmp_new = nb;
                }
            }
        }
        if (nb && p == g_bmp_mem.load()) {
            o[0] = reinterpret_cast<uint64_t>(nb);
            o[1] = g_bmp_new_size.load();
        }
    }
    const uint8_t* bm = g_bld_mem.load();
    if (bm && p == bm) {
        uint8_t* nb = g_bld_new.load();
        if (!nb) {
            std::lock_guard<std::mutex> l(g_bld_mx);
            nb = g_bld_new.load();
            if (!nb) {
                size_t ns = 0;
                nb = build_ice_table(bm, static_cast<size_t>(o[1]), &ns);
                if (nb) {
                    g_bld_new_size = ns;
                    g_bld_new = nb;
                }
            }
        }
        if (nb) {
            o[0] = reinterpret_cast<uint64_t>(nb);
            o[1] = g_bld_new_size.load();
            static std::atomic<int> said{0};
            if (said.fetch_add(1) < 5) say(fklog::kInfo, "material 213: the game gets FlameKit's building drawing table (%llu bytes)",
                                           static_cast<unsigned long long>(o[1]));
        }
    }
    return r;
}
void* key_impl_detour(void* out, void* system, const uint8_t* key) {
    if (fkres::key(key, out)) return out;  // (0.15.703) FlameKit's own resources (fk_resources.cpp)
    if (key && *reinterpret_cast<const uint32_t*>(key + 16) == kTypeTemplate) {  // (2026-12-13) the template probe
        for (int i = 0; i < 2; ++i)
            if (std::memcmp(key, kProbeTpl[i], 16) == 0) {
                void* r = g_key_impl(out, system, key);
                const uint32_t h = out ? *static_cast<const uint32_t*>(out) : 0;
                g_probe_handle[i] = h;
                static std::atomic<int> said{0};
                if (said.fetch_add(1) < 40) {
                    // (0.15.696) who looks it up: the call stack as offsets in the game's exe (the world load's template
                    // loading, 0.15.695: both games look the templates up only once, as the world loads, never at a spawn)
                    void* fr[16] = {};
                    const USHORT nf = RtlCaptureStackBackTrace(0, 16, fr, nullptr);
                    const uintptr_t exe = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
                    std::string st;
                    char b[24];
                    for (USHORT f = 0; f < nf; ++f) {
                        const uintptr_t a = reinterpret_cast<uintptr_t>(fr[f]);
                        if (a < exe || a - exe > 0x10000000) continue;  // FlameKit's own frames, EMF's
                        std::snprintf(b, sizeof b, " %llx", static_cast<unsigned long long>(0x140000000ull + (a - exe)));
                        st += b;
                    }
                    say(fklog::kInfo, "template probe: key lookup of the %s platform's template: handle %08x; called from%s", i ? "8 m" : "2 m", h,
                        st.c_str());
                }
                return r;
            }
    }
    if (key && watched_type(*reinterpret_cast<const uint32_t*>(key + 16))) {
        void* r = g_key_impl(out, system, key);
        const uint32_t h = out ? *static_cast<const uint32_t*>(out) : 0, t = *reinterpret_cast<const uint32_t*>(key + 16);
        static std::mutex mx;
        std::lock_guard<std::mutex> l(mx);
        const int n = g_watch_n.load();
        bool seen = false;
        for (int i = 0; i < n && i < 32; ++i) seen = seen || g_watch[i].handle.load() == h;
        if (h && !seen && n < 32) {
            g_watch[n].type = t;
            g_watch[n].handle = h;
            g_watch_n = n + 1;
        }
        return r;
    }
    // (15:35 investigation) every lookup of a preview model or preview object, whatever its GUID
    if (key) {
        const uint32_t type = *reinterpret_cast<const uint32_t*>(key + 16);
        if (type == 0xe53afbafu || type == 0xf7d7d5d0u) {
            static std::atomic<int> n{0};
            if (n.fetch_add(1) < 60) say(fklog::kInfo, "preview: lookup type %08x %s", type, emf::guid_to_text(key).c_str());
        }
    }
    alignas(16) uint8_t k[24];
    if (g_ok.load() && remap_key(key, k)) return g_key_impl(out, system, k);
    return g_key_impl(out, system, key);
}
std::atomic<bool> g_key_impl_tried{false};
void* key_lookup_detour(void* out, void* system, const uint8_t* key) {
    if (system && !g_key_impl_tried.exchange(true)) {
        void* impl = E.rs ? *reinterpret_cast<void**>(static_cast<uint8_t*>(system) + E.rs_request) : nullptr;
        const bool ok = impl && emf::hook_address("flamekit: resource system key lookup (blocks)", impl,
                                                  reinterpret_cast<void*>(&key_impl_detour), reinterpret_cast<void**>(&g_key_impl));
        say(ok ? fklog::kInfo : fklog::kWarn, "preview: the resource system's own key lookup %s", ok ? "hooked" : "NOT hooked");
        {  // (material 213) resolving a handle
            void* res = E.rs ? *reinterpret_cast<void**>(static_cast<uint8_t*>(system) + E.rs_get) : nullptr;
            const bool rok = res && emf::hook_address("flamekit: resource system resolve (blocks)", res,
                                                      reinterpret_cast<void*>(&resolve_detour), reinterpret_cast<void**>(&g_resolve));
            say(rok ? fklog::kInfo : fklog::kWarn, "material 213: the resource system's resolve %s", rok ? "hooked" : "NOT hooked (no own materials)");
            if (ok && rok) fkres::attach(system, g_key_impl, g_resolve);  // (0.15.703) FlameKit's own resources
        }
        if (ok) return g_key_impl ? key_impl_detour(out, system, key) : g_key_lookup(out, system, key);
    }
    if (g_key_impl) return g_key_lookup(out, system, key);  // the thunk calls the hooked lookup
    alignas(16) uint8_t k2[24];
    if (g_ok.load() && remap_key(key, k2)) return g_key_lookup(out, system, k2);
    return g_key_lookup(out, system, key);
}
uint8_t* make_model(const BigShape& bs) {
    const Cells c = big_cells(bs.kind, bs.cells);
    const uint32_t n = c.sx * c.sy * c.sz;
    if (!n || !gl::ok(gl::kShapes)) return nullptr;
    const uint32_t H = LY.model_bytes;  // VoxelModelResource {size, data, isTerrain}, its cells right after it
    uint8_t* m = static_cast<uint8_t*>(alloc(H + n + 16));
    if (!m) return nullptr;
    std::memset(m, 0, H);
    const uint32_t size3[3] = {c.sx, c.sy, c.sz};
    std::memcpy(m + LY.model_size, size3, 12);
    set_rel(m + LY.model_data, m + H, n);
    const bool terrain = terrain_kind(bs.kind);
    m[LY.model_terrain] = terrain ? 1 : 0;  // isTerrain
    for (uint32_t i = 0; i < n; ++i) {
        const bool on = (c.bits[i >> 3] >> (i & 7)) & 1;
        m[H + i] = terrain ? (on ? 0xff : 0x00) : on ? 0x12 : (bs.kind == kStair ? 0x01 : 0x00);
    }
    return m;
}
bool model_safe_check(const uint8_t* src, uint32_t sx, uint32_t sy, uint32_t sz) {
    if (!gl::ok(gl::kShapes)) return false;
    __try {
        const uint8_t* s3 = src + LY.model_size;
        return *reinterpret_cast<const uint32_t*>(s3) == sx && *reinterpret_cast<const uint32_t*>(s3 + 4) == sy &&
               *reinterpret_cast<const uint32_t*>(s3 + 8) == sz &&
               *reinterpret_cast<const int32_t*>(src + LY.model_data) == static_cast<int32_t>(LY.model_bytes) - LY.model_data &&
               *reinterpret_cast<const uint32_t*>(src + LY.model_data + 4) == sx * sy * sz;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// the 4 m model's size, by kind (its VoxelModelResource as in the game's data); the round shapes' sources are the 2 m
// wall (4 x 4 x 1) and the 4 m wall (8 x 8 x 1)
const uint32_t kSrcModelSize[kFirstRound][3] = {{8, 4, 8}, {8, 8, 1}, {8, 8, 1}, {8, 8, 1}, {8, 1, 1}, {2, 8, 2}, {8, 1, 8},
                                                {8, 8, 8}, {8, 8, 1}, {8, 8, 1}};
const uint32_t* src_model_size(const BigShape& bs) {
    static const uint32_t kWall2[3] = {4, 4, 1}, kWall4[3] = {8, 8, 1}, kColumn2[3] = {1, 4, 1}, kCube1[3] = {2, 2, 2};
    if (bs.kind < kFirstRound) return kSrcModelSize[bs.kind];
    if (terrain_kind(bs.kind)) return kCube1;
    if (bs.kind == kThinColumn) return kColumn2;
    return bs.cells == 4 ? kWall2 : kWall4;
}
using ModelGet = void* (*)(uint8_t* out, void* system, const uint8_t* guid);
ModelGet g_model_get1 = nullptr;
std::atomic<int> g_model_said{0};
uint32_t safe_u32(const uint8_t* p) {
    __try {
        return *reinterpret_cast<const uint32_t*>(p);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
// (15:55 investigation) the getter runs when a shape is picked, before the selection reaches NetworkCursor: which of
// the data the caller has at hand names the picked item? The caller's frame (from the return address) is searched:
// every readable pointer in it, the first 0x100 bytes there, for the ids of the big shapes and their 4 m sources.
const char* known_item(uint32_t id) {
    for (const BigShape& bs : kBig) {
        if (id == bs.id) return bs.debug_name;
        if (id == bs.src_id) return "4m source";
    }
    return nullptr;
}
void scan_frame(const uint8_t* frame, int call) {
    char line[480];
    int found = 0;
    for (int q = 0; q < 64 && found < 12; ++q) {
        const uint64_t v = static_cast<uint64_t>(safe_u32(frame + q * 8)) | (static_cast<uint64_t>(safe_u32(frame + q * 8 + 4)) << 32);
        if (const char* k = known_item(static_cast<uint32_t>(v))) {
            snprintf(line, sizeof line, "preview scan #%d: frame +0x%x holds 0x%08x (%s)", call, q * 8, static_cast<uint32_t>(v), k);
            say(fklog::kInfo, "%s", line);
            ++found;
        }
        if (v < 0x10000 || v > 0x7fffffffffffull) continue;
        const uint8_t* p = reinterpret_cast<const uint8_t*>(v);
        for (int o = 0; o < 0x100 && found < 12; o += 4) {
            const uint32_t x = safe_u32(p + o);
            if (const char* k = known_item(x)) {
                snprintf(line, sizeof line, "preview scan #%d: frame +0x%x -> %p +0x%x holds 0x%08x (%s)", call, q * 8, p, o, x, k);
                say(fklog::kInfo, "%s", line);
                ++found;
            }
        }
    }
}
void* model_get1_detour(uint8_t* out, void* system, const uint8_t* guid) {
    if (guid) {
        static std::atomic<int> n{0};
        const int k = n.fetch_add(1);
        if (k < 24) {
            const uint8_t* ra = static_cast<const uint8_t*>(_ReturnAddress());
            const uint8_t* frame = reinterpret_cast<const uint8_t*>(_AddressOfReturnAddress()) + 8;
            const uintptr_t exe = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
            say(fklog::kInfo, "preview: getter #%d %s from exe+0x%llx, selected 0x%08x, menu 0x%08x", k, emf::guid_to_text(guid).c_str(),
                static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(ra) - exe), g_cursor_item.load(), g_menu_item.load());
            (void)frame;
        }
    }
    void* r = g_model_get1(out, system, guid);
    if (!out || !guid || !g_ok.load()) return r;
    // (2026-12-03, owner 10:26-10:29: "what the server is sending to other players for that build preview doesn't
    // actually match", "he had a 8m flat wall piece selected, but I saw the 8m half dome circle") The game asks for a
    // piece's preview model by its 4 m source's GUID, for this player's preview AND for every other player's; the
    // request says nothing about whose (no item id near it: preview scans 10:37-10:39). Every FlameKit 8m wall-like piece
    // is a copy of the 4 m wall, so FlameKit answered another player's wall with this player's half circle. Whose preview
    // a request is for is now worked out from who just changed pieces:
    //   1. this player picked a piece within the last 400 ms (the game asks right after the pick): this player's;
    //   2. another player has a piece of this source that FlameKit has not answered for yet (their NetworkCursor): theirs;
    //   3. this player's piece is of this source: this player's (the preview made again, e.g. back in build mode);
    //   4. none: the game's own model stays.
    // A FlameKit big piece gets its own model; the game's own 4 m piece keeps the game's.
    static const uint8_t zero16[16] = {};
    auto of_source = [&](uint32_t item, const BigShape*& big) {  // item's preview is asked for by this GUID?
        big = nullptr;
        for (const BigShape& bs : kBig) {
            if (std::memcmp(bs.smg, zero16, 16) == 0 || std::memcmp(guid, bs.smg, 16) != 0) continue;
            if (item == bs.id) { big = &bs; return true; }
            if (item == bs.src_id) return true;
        }
        return false;
    };
    const uint32_t menu = g_menu_item.load(std::memory_order_relaxed);
    const uint32_t mine = menu ? menu : g_cursor_item.load(std::memory_order_relaxed);
    const BigShape* my_big = nullptr;
    const bool my_match = mine && of_source(mine, my_big);
    const bool my_pick_now = GetTickCount64() - g_menu_changed_at.load(std::memory_order_relaxed) < 400;
    static uint32_t answered[65] = {};  // per player id: the piece last answered for (0: none, or not building)
    const BigShape* their_big = nullptr;
    uint32_t them = 0, their_item = 0;
    if (g_player_item && g_local_player_id) {
        const uint32_t me = g_local_player_id();
        for (uint32_t p = 1; p <= 64; ++p) {
            if (p == me) continue;
            const uint32_t it = g_player_item(p);
            if (!it) { answered[p] = 0; continue; }
            if (!them && answered[p] != it && of_source(it, their_big)) { them = p; their_item = it; }
        }
    }
    const BigShape* pick = nullptr;
    const char* whose = "the game's own";
    if (my_pick_now && my_match) pick = my_big, whose = "this player's (just picked)";
    else if (them) pick = their_big, answered[them] = their_item, whose = "another player's";
    else if (my_match) pick = my_big, whose = "this player's";
    {
        static std::atomic<int> said{0};
        if (said.fetch_add(1) < 60)
            say(fklog::kInfo, "preview: request %s: %s piece%s%s (player %u's 0x%08x)", emf::guid_to_text(guid).c_str(), whose,
                pick ? ": " : "", pick ? pick->debug_name : "", them, their_item);
    }
    for (BigShape& bs : kBig) {
        if (&bs != pick) continue;
        uint8_t*& model = *reinterpret_cast<uint8_t**>(out + 8);
        if (g_model_said.fetch_add(1) < 30) say(fklog::kInfo, "preview: model getter for %s: %p", bs.debug_name, model);
        if (!model) break;  // not loaded yet
        const uint32_t* sz = src_model_size(bs);
        if (!model_safe_check(model, sz[0], sz[1], sz[2])) {
            if (g_model_said.fetch_add(1) < 3) say(fklog::kWarn, "preview model: the 4 m model of %s is not laid out as expected: kept", bs.debug_name);
            break;
        }
        if (!bs.model) bs.model = make_model(bs);
        if (bs.model) {
            model = bs.model;
            if (g_model_said.fetch_add(1) < 8) say(fklog::kInfo, "preview model: %s shows its own size", bs.debug_name);
        }
        break;
    }
    return r;
}

// ---- recipe unlocks (the player's game) ----
// The crafting menu shows a recipe only if the player's list of unlocked recipes (a map recipe id -> unlocked, kept by
// the game per world, filled from the knowledge system) says so; FlameKit's recipes are not in that list. The game's three
// readers of that list (hidden?, and two more for the menu's marks) take the RecipeInfo; for a FlameKit recipe they get
// its source recipe instead, so it is unlocked exactly when the original is.
using RecipeCheck = uint64_t (*)(const uint8_t* recipe, uint64_t a2, uint64_t a3, uint64_t a4);
RecipeCheck g_unlock1 = nullptr, g_unlock2 = nullptr, g_unlock3 = nullptr;
const uint8_t* as_source(const uint8_t* r) {
    if (!r || !g_ok.load() || !gl::ok(gl::kRecipes)) return r;
    const uint32_t id = *reinterpret_cast<const uint32_t*>(r + LY.recipe_id);
    for (const Block& b : kBlocks)
        if (id == b.recipe_id)
            if (const uint8_t* src = b.src_recipe.load()) return src;
    return r;
}
uint64_t unlock1_detour(const uint8_t* r, uint64_t a2, uint64_t a3, uint64_t a4) { return g_unlock1(as_source(r), a2, a3, a4); }
uint64_t unlock2_detour(const uint8_t* r, uint64_t a2, uint64_t a3, uint64_t a4) { return g_unlock2(as_source(r), a2, a3, a4); }
uint64_t unlock3_detour(const uint8_t* r, uint64_t a2, uint64_t a3, uint64_t a4) { return g_unlock3(as_source(r), a2, a3, a4); }

// ---- names, descriptions and the menu section's heading (the player's game) ----
// (owner 2026-11-29 07:49) Each text FlameKit gives the game: the blocks' names, their descriptions (the source item's
// text, then "Added by FlameKit") and the crafting menu section's heading "FlameKit". Built once, the first time the game
// asks (a description needs the game's own text of its source), then only read.
using LocaLookup = void* (*)(void* out, void* pool, uint32_t id);
LocaLookup g_loca = nullptr, g_loca_en = nullptr, g_loca_tag = nullptr;

constexpr const char* kDescriptionEnd = "Added by FlameKit";
// (2026-12-11) an item's own description in place of its source's (by its debug name, like kOwnGlow): the Juke Box is
// not a prayer beacon. "Added by FlameKit" still goes after it.
struct OwnDesc {
    const char *debug_name, *text;
};
constexpr OwnDesc kOwnDesc[] = {
    {"Prop_JukeBox_FK", "Plays music for everyone nearby. Press E at it to pick a station and set its volume."},
    {"Tool_Ship_FK", "Builds flying ships: hold it on a ship's deck, left click places a cube where you look, right click removes one."},
};

// One text in the form of the game's text entry (LocaTagResource, 24 bytes: id, text {offset from the field, length},
// arguments {offset from the field, count}, generic arguments) with its text right after it.
struct alignas(8) OwnText {
    uint32_t id;
    int32_t text_off;
    uint32_t text_len;
    int32_t args_off;
    uint32_t args_n;
    uint32_t generic;
    char text[2048];
    std::atomic<bool> ready{false};
};
constexpr int kShapeTextBase = kBlockCount * 2 + kMenuTextCount;
constexpr int kBigTextBase = kShapeTextBase + kShapeCount * 2, kRowTextBase = kBigTextBase + kBigCount * 2;
// per block: name, description; the menu's texts; per ground shape copy and per big shape: name, description; the
// build menu's two new row labels
OwnText g_texts[kRowTextBase + kAddedRows];
std::mutex g_text_mx;

// The game's own text entry of `id` (its entry lookup), or nullptr.
const uint8_t* game_entry(void* pool, uint32_t id) {
    if (!g_loca_tag || !id) return nullptr;
    alignas(16) uint8_t o[32] = {};
    g_loca_tag(o, pool, id);
    return o[0] == 0 ? *reinterpret_cast<const uint8_t**>(o + 8) : nullptr;
}

// The game's own text of `id`, asked the same way the game just asked FlameKit (via: 0 the text lookup, 1 the own
// language lookup, 2 the entry lookup; each is given the pool it is given), or "". `entry`: the entry, when via 2.
std::string game_text(int via, void* pool, uint32_t id, const uint8_t** entry) {
    if (!id) return {};
    const char* t = nullptr;
    uint64_t n = 0;
    if (via == 2) {
        const uint8_t* e = game_entry(pool, id);
        if (!e) return {};
        *entry = e;
        const int32_t to = *reinterpret_cast<const int32_t*>(e + 4);
        n = *reinterpret_cast<const uint32_t*>(e + 8);
        t = to ? reinterpret_cast<const char*>(e + 4 + to) : nullptr;
    } else {
        LocaLookup f = via == 0 ? g_loca : g_loca_en;
        if (!f) return {};
        alignas(16) uint8_t o[32] = {};
        f(o, pool, id);
        if (o[0] != 0) return {};
        t = *reinterpret_cast<const char**>(o + 8);
        n = *reinterpret_cast<const uint64_t*>(o + 0x10);
    }
    if (!t || n == 0 || n > 1800) return {};
    return std::string(t, static_cast<size_t>(n));
}

// FlameKit's text for `id`, or nullptr (not one of FlameKit's).
OwnText* own_text(int via, void* pool, uint32_t id) {
    if (!g_ok.load() || !id) return nullptr;
    int slot = -1;
    std::string text;
    const uint8_t* args_of = nullptr;
    for (int i = 0; i < kBlockCount && slot < 0; ++i) {
        const Block& b = kBlocks[i];
        if (id == b.name_id) slot = i * 2;
        else if (id == b.desc_id) slot = i * 2 + 1;
    }
    for (int m = 0; m < kMenuTextCount && slot < 0; ++m)
        if (id == kMenuTexts[m].id) slot = kBlockCount * 2 + m;
    for (int i = 0; i < kShapeCount && slot < 0; ++i) {
        if (id == kShapes[i].name_id) slot = kShapeTextBase + i * 2;
        else if (id == kShapes[i].desc_id) slot = kShapeTextBase + i * 2 + 1;
    }
    for (int i = 0; i < kBigCount && slot < 0; ++i) {
        if (id == kBig[i].name_id) slot = kBigTextBase + i * 2;
        else if (id == kBig[i].desc_id) slot = kBigTextBase + i * 2 + 1;
    }
    for (int r = 0; r < kAddedRows && slot < 0; ++r)
        if (id == g_row_label_id[r]) slot = kRowTextBase + r;
    if (slot < 0) return nullptr;
    OwnText& t = g_texts[slot];
    if (t.ready.load()) return &t;
    std::lock_guard<std::mutex> l(g_text_mx);
    if (t.ready.load()) return &t;
    if (slot >= kRowTextBase) {
        text = kRowLabelText[slot - kRowTextBase];
    } else if (slot >= kBigTextBase) {
        const BigShape& bs = kBig[(slot - kBigTextBase) / 2];
        static const char* const kRoundName[kBigKinds - kFirstRound] = {"Curved Wall (Quarter)",
                                                                         "Quarter Circle Wall", "Half Circle Wall", "Round Column",
                                                                         "Round Floor", "Quarter Sphere", "Round Half Arch", "Cone Roof (Quarter)",
                                                                         "Barrel Vault (Quarter)", "Curved Stair (Quarter)",
                                                                         "Corner Wall", "Hollow Cube", "Tunnel", "Frame", "Rectangle", "Rectangle",
                                                                         "Thin Column", "Thin Rectangle"};
        static const char* const kRoundDesc[kBigKinds - kFirstRound] = {
            "A wall that bends along a quarter circle.",
            "A flat wall shaped like a quarter circle.", "A flat wall shaped like a half circle.", "A round column.",
            "A round floor.", "A hollow quarter sphere (four make a sphere).",
            "Half of a round arch (two make the arch).",
            "A quarter of a cone roof (four make a round tower roof).",
            "A quarter of a tunnel ceiling (two make an arched ceiling).",
            "A quarter turn of stairs (four make a round stair).", "Two walls joined in a corner.",
            "A hollow cube: closed on all sides.", "A square tunnel, open at both ends.", "A cube's edges as beams.",
            "A 1m x 1m block of ground, 4m long.", "A 1m x 1m block of ground, 8m long.",
            "A column half a metre thick, 4m high.", "A 0.5m x 0.5m block of ground, 4m long."};
        if (bs.kind >= kFirstRound) {
            if ((slot - kBigTextBase) % 2 == 0) {
                text = kRoundName[bs.kind - kFirstRound];
                text += " ";
                text += bs.label;
            } else {
                text = kRoundDesc[bs.kind - kFirstRound];
                text += "\n\n";
                text += kDescriptionEnd;
            }
        } else if ((slot - kBigTextBase) % 2 == 0) {
            const uint8_t* ignore = nullptr;
            text = game_text(via, pool, bs.src_name_id.load(), &ignore);
            if (text.empty()) text = "Shape";
            text += " ";
            text += bs.label;
        } else {
            text = game_text(via, pool, bs.src_desc_id.load(), &args_of);
            if (!text.empty()) text += "\n\n";
            text += kDescriptionEnd;
        }
    } else if (slot >= kShapeTextBase) {
        const ShapeCopy& sc = kShapes[(slot - kShapeTextBase) / 2];
        if ((slot - kShapeTextBase) % 2 == 0) {
            const uint8_t* ignore = nullptr;
            text = game_text(via, pool, sc.src_name_id.load(), &ignore);
            text += text.empty() ? "FlameKit Shape" : " (FlameKit)";
        } else {
            text = game_text(via, pool, sc.src_desc_id.load(), &args_of);
            if (!text.empty()) text += "\n\n";
            text += kDescriptionEnd;
        }
    } else if (slot >= kBlockCount * 2) {
        text = kMenuTexts[slot - kBlockCount * 2].text;
    } else if (slot % 2 == 0) {
        text = kBlocks[slot / 2].name;
    } else {
        const Block& b = kBlocks[slot / 2];
        for (const OwnDesc& od : kOwnDesc)
            if (std::strcmp(od.debug_name, b.debug_name) == 0) text = od.text;
        if (text.empty()) text = game_text(via, pool, b.src_desc_id.load(), &args_of);  // (a description may have arguments: they stay the source's)
        if (!text.empty()) text += "\n\n";
        text += kDescriptionEnd;
    }
    const size_t n = std::min(text.size(), sizeof t.text - 1);
    std::memcpy(t.text, text.data(), n);
    t.text[n] = 0;
    t.text_len = static_cast<uint32_t>(n);
    t.text_off = static_cast<int32_t>(reinterpret_cast<uint8_t*>(t.text) - reinterpret_cast<uint8_t*>(&t.text_off));
    t.args_off = 0;
    t.args_n = 0;
    t.generic = 0;
    if (args_of) {
        const int32_t ao = *reinterpret_cast<const int32_t*>(args_of + 0xc);
        const uint32_t an = *reinterpret_cast<const uint32_t*>(args_of + 0x10);
        const int64_t d = (args_of + 0xc + ao) - reinterpret_cast<const uint8_t*>(&t.args_off);
        if (ao && an && an < 64 && d > INT32_MIN && d < INT32_MAX) {
            t.args_off = static_cast<int32_t>(d);
            t.args_n = an;
        }
        t.generic = *reinterpret_cast<const uint32_t*>(args_of + 0x14);
    }
    t.id = id;
    t.ready = true;
    return &t;
}

// (2026-12-03) the text pools the game asks its lookups with (per lookup: 0 the player's language, 1 the game's own
// language), so FlameKit's Lua can ask the same pools for any item's name (fk_item_name); a few distinct ones are kept
constexpr int kPools = 4;
std::atomic<void*> g_pools[2][kPools];
void note_pool(int via, void* pool) {
    if (!pool) return;
    for (int i = 0; i < kPools; ++i) {
        void* have = g_pools[via][i].load(std::memory_order_relaxed);
        if (have == pool) return;
        if (!have) {
            void* expected = nullptr;
            if (g_pools[via][i].compare_exchange_strong(expected, pool) || expected == pool) return;
        }
    }
}

void* loca_detour(void* out, void* pool, uint32_t id) {
    note_pool(0, pool);
    if (OwnText* t = own_text(0, pool, id)) {
        uint8_t* o = static_cast<uint8_t*>(out);
        o[0] = 0;  // no error
        *reinterpret_cast<uint32_t*>(o + 4) = 0;
        *reinterpret_cast<const char**>(o + 8) = t->text;
        *reinterpret_cast<uint64_t*>(o + 0x10) = t->text_len;
        return out;
    }
    return g_loca(out, pool, id);
}

// The game has two more lookups: one for its own language only (LocaPool +0x40) with the same result, and one that
// returns the text's whole entry (LocaTagResource), which the UI uses.
void* loca_en_detour(void* out, void* pool, uint32_t id) {
    note_pool(1, pool);
    if (OwnText* t = own_text(1, pool, id)) {
        uint8_t* o = static_cast<uint8_t*>(out);
        o[0] = 0;
        *reinterpret_cast<uint32_t*>(o + 4) = 0;
        *reinterpret_cast<const char**>(o + 8) = t->text;
        *reinterpret_cast<uint64_t*>(o + 0x10) = t->text_len;
        return out;
    }
    return g_loca_en(out, pool, id);
}
void* loca_tag_detour(void* out, void* pool, uint32_t id) {
    if (OwnText* t = own_text(2, pool, id)) {
        uint8_t* o = static_cast<uint8_t*>(out);
        o[0] = 0;
        *reinterpret_cast<uint32_t*>(o + 4) = 0;
        *reinterpret_cast<OwnText**>(o + 8) = t;
        return out;
    }
    return g_loca_tag(out, pool, id);
}

// ---- item names for FlameKit's Lua (the player's game) ----
// (2026-12-03, owner 12:09 "go ahead and do the fixes": the Loot tab showed "Build_TerrainMaterial_T2_Stone_Talltree")
// EMF's emf.item_name is off on game build 1313305 (it does not know where this build keeps its text pool), so every
// name FlameKit showed was a debug name. An item's name is a loca tag: FNV-1a of the 16 bytes at LY.item_name (the same
// tag the blocks' shape names are read with, own_text), answered by the game's own text lookup with the pool the game
// itself asks it with (note_pool). FlameKit's own blocks go through the detours, so they get their own names too.
// The item's name tag, or 0 (not loaded yet, not an item, no name, or the read failed).
uint32_t item_name_tag(uint32_t id) {
    uint8_t* reg = g_item_reg.load(std::memory_order_acquire);
    if (!reg || !id || !gl::ok(gl::kItems)) return 0;
    __try {
        KMap im{reg + E.reg_items};
        if (!im.sane()) return 0;
        const int64_t s = find_key(im, id);
        if (s < 0) return 0;
        const uint8_t* it = *reinterpret_cast<uint8_t**>(im.vals() + s * 8);
        if (!it || *reinterpret_cast<const uint32_t*>(it + LY.item_id) != id) return 0;
        static const uint8_t zero16[16] = {};
        if (std::memcmp(it + LY.item_name, zero16, 16) == 0) return 0;
        return fnv(it + LY.item_name, 16);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
// The text of loca tag `tag` from one pool (via 0: the player's language, 1: the game's own), or false.
bool pool_text(int via, void* pool, uint32_t tag, const char** text, uint64_t* len) {
    __try {
        alignas(16) uint8_t o[32] = {};
        (via == 0 ? loca_detour : loca_en_detour)(o, pool, tag);
        if (o[0] != 0) return false;
        *text = *reinterpret_cast<const char**>(o + 8);
        *len = *reinterpret_cast<const uint64_t*>(o + 0x10);
        return *text && *len > 0 && *len < 512;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
}  // namespace

// FlameKit's blocks: their item ids and debug names (at most `max`); for the list test build (list_test.cpp).
int fk_block_ids(uint32_t* ids, const char** names, int max) {
    int n = 0;
    for (const Block& b : kBlocks) {
        if (n >= max) break;
        if (!b.id) continue;
        ids[n] = b.id;
        names[n] = b.debug_name;
        ++n;
    }
    return n;
}

// Item `id`'s name as the game shows it (game: in the game's own language, else the player's), or false (a server, not
// loaded yet, an item without a name). Any thread; reads only.
bool fk_item_name(uint32_t id, bool game, std::string* out) {
    const int via = game ? 1 : 0;
    if ((via == 0 ? g_loca : g_loca_en) == nullptr) return false;  // the hooks are not on (a server, or not found)
    const uint32_t tag = item_name_tag(id);
    if (!tag) return false;
    for (int i = 0; i < kPools; ++i) {
        void* pool = g_pools[via][i].load(std::memory_order_relaxed);
        if (!pool) break;
        const char* t = nullptr;
        uint64_t n = 0;
        if (pool_text(via, pool, tag, &t, &n)) {
            out->assign(t, static_cast<size_t>(n));
            static std::atomic<int> said{0};
            if (said.fetch_add(1) < 3) say(fklog::kInfo, "item names: item 0x%08x is \"%s\" (FlameKit's own lookup)", id, out->c_str());
            return true;
        }
    }
    return false;
}
// (0.15.613, owner 2026-12-04 21:13: the minimap still named a Balefire Stronghold "Placeholder Watchtower 01") the text
// of any loca tag as the game shows it to the player: the game's own lookup with the pool it asks it with (as
// fk_item_name), or false (a server, the lookup not hooked, no pool yet, no text). Any thread; reads only.
bool fk_loca_text(uint32_t tag, std::string* out) {
    if (g_loca == nullptr || !tag) return false;
    for (int i = 0; i < kPools; ++i) {
        void* pool = g_pools[0][i].load(std::memory_order_relaxed);
        if (!pool) break;
        const char* t = nullptr;
        uint64_t n = 0;
        if (pool_text(0, pool, tag, &t, &n)) {
            out->assign(t, static_cast<size_t>(n));
            return true;
        }
    }
    return false;
}
namespace {

// ---- icons (the player's game) ----
// A block's own picture (the Red Luminescent Block, the Lava Rock): the icon slot of an item the game keeps in its data
// but no longer lists, one each (found in the data files at start, see find_donor), whose picture bytes are swapped for
// block_icons.h's as they are read. Without a slot the block shows its source's icon.
struct IconData {
    const unsigned char *b512, *b256;
    size_t n512, n256;
};
const IconData kIcons[] = {{kRedIcon512, kRedIcon256, sizeof kRedIcon512, sizeof kRedIcon256},
                           {kLavaIcon512, kLavaIcon256, sizeof kLavaIcon512, sizeof kLavaIcon256},
                           {kCoalIcon512, kCoalIcon256, sizeof kCoalIcon512, sizeof kCoalIcon256},
                           {kObsidianIcon512, kObsidianIcon256, sizeof kObsidianIcon512, sizeof kObsidianIcon256},
                           {kAmberIcon512, kAmberIcon256, sizeof kAmberIcon512, sizeof kAmberIcon256},
                           {kTabIcon512, kTabIcon256, sizeof kTabIcon512, sizeof kTabIcon256},
                           {nullptr, kSaltIcon256, 0, sizeof kSaltIcon256},
                           {nullptr, kFlintstoneIcon256, 0, sizeof kFlintstoneIcon256},
                           {nullptr, kAmethystIcon256, 0, sizeof kAmethystIcon256},
                           {nullptr, kClayIcon256, 0, sizeof kClayIcon256},
                           {nullptr, kCopperIcon256, 0, sizeof kCopperIcon256},
                           {nullptr, kTinIcon256, 0, sizeof kTinIcon256},
                           {nullptr, kIronIcon256, 0, sizeof kIronIcon256},
                           {nullptr, kSulfurIcon256, 0, sizeof kSulfurIcon256},
                           {nullptr, kLapislazuliIcon256, 0, sizeof kLapislazuliIcon256},
                           {nullptr, kSilverIcon256, 0, sizeof kSilverIcon256},
                           {nullptr, kGoldIcon256, 0, sizeof kGoldIcon256},
                           {nullptr, kAquamarineIcon256, 0, sizeof kAquamarineIcon256},
                           {nullptr, kDiamondIcon256, 0, sizeof kDiamondIcon256},
                           {nullptr, kCelesthiumIcon256, 0, sizeof kCelesthiumIcon256},
                           {nullptr, kIceIcon256, 0, sizeof kIceIcon256},  // 20: the Ice Block
                           {nullptr, kAmethystBlockIcon256, 0, sizeof kAmethystBlockIcon256},  // 21: the Amethyst Block
                           {nullptr, kAmethystObsidianIcon256, 0, sizeof kAmethystObsidianIcon256},  // 22: the Amethyst Obsidian Block
                           {nullptr, kJadeMarbleIcon256, 0, sizeof kJadeMarbleIcon256},  // 23: the Jade Marble Block
                           {nullptr, kDiamondBlockIcon256, 0, sizeof kDiamondBlockIcon256},  // 24: the Diamond Block
                           {nullptr, kMarijuanaWallpaperIcon256, 0, sizeof kMarijuanaWallpaperIcon256},  // 25: the Marijuana Wallpaper
                           {nullptr, kVictorianWallpaperIcon256, 0, sizeof kVictorianWallpaperIcon256},  // 26: the Victorian Gold Wallpaper
                           {nullptr, kBlueArtDecoIcon256, 0, sizeof kBlueArtDecoIcon256},  // 27: the Blue Art Deco Wallpaper
                           {nullptr, kMinistryMagicIcon256, 0, sizeof kMinistryMagicIcon256},  // 28: the Ministry Magic Block
                           // the FlameKit ground shapes, in kShapes' order (the game's icon with the FlameKit mark)
                           {nullptr, kShapeRamp22aIcon256, 0, sizeof kShapeRamp22aIcon256},
                           {nullptr, kShapeCube2Icon256, 0, sizeof kShapeCube2Icon256},
                           {nullptr, kShapeRamp45aIcon256, 0, sizeof kShapeRamp45aIcon256},
                           {nullptr, kShapeCube42Icon256, 0, sizeof kShapeCube42Icon256},
                           {nullptr, kShapeRamp22bIcon256, 0, sizeof kShapeRamp22bIcon256},
                           {nullptr, kShapeRamp45bIcon256, 0, sizeof kShapeRamp45bIcon256},
                           {nullptr, kShapeDiscIcon256, 0, sizeof kShapeDiscIcon256},
                           {nullptr, kShapeHalfIcon256, 0, sizeof kShapeHalfIcon256},
                           {nullptr, kShapeBlobIcon256, 0, sizeof kShapeBlobIcon256},
                           {nullptr, kShapeCube1Icon256, 0, sizeof kShapeCube1Icon256},
                           // the big block shapes, one per kind (BigKind order; every size shows the same)
                           {nullptr, kBig0Icon256, 0, sizeof kBig0Icon256},
                           {nullptr, kBig1Icon256, 0, sizeof kBig1Icon256},
                           {nullptr, kBig2Icon256, 0, sizeof kBig2Icon256},
                           {nullptr, kBig3Icon256, 0, sizeof kBig3Icon256},
                           {nullptr, kBig4Icon256, 0, sizeof kBig4Icon256},
                           {nullptr, kBig5Icon256, 0, sizeof kBig5Icon256},
                           {nullptr, kBig6Icon256, 0, sizeof kBig6Icon256},
                           {nullptr, kBig7Icon256, 0, sizeof kBig7Icon256},
                           {nullptr, kBig8Icon256, 0, sizeof kBig8Icon256},
                           {nullptr, kBig9Icon256, 0, sizeof kBig9Icon256},
                           // the round shapes, one per kind (all sizes show the same)
                           {nullptr, kBig10Icon256, 0, sizeof kBig10Icon256},
                           {nullptr, kBig11Icon256, 0, sizeof kBig11Icon256},
                           {nullptr, kBig12Icon256, 0, sizeof kBig12Icon256},
                           {nullptr, kBig13Icon256, 0, sizeof kBig13Icon256},
                           {nullptr, kBig14Icon256, 0, sizeof kBig14Icon256},
                           {nullptr, kBig15Icon256, 0, sizeof kBig15Icon256},
                           {nullptr, kBig16Icon256, 0, sizeof kBig16Icon256},
                           {nullptr, kBig17Icon256, 0, sizeof kBig17Icon256},
                           {nullptr, kBig18Icon256, 0, sizeof kBig18Icon256},
                           {nullptr, kBig19Icon256, 0, sizeof kBig19Icon256},
                           {nullptr, kBig20Icon256, 0, sizeof kBig20Icon256},
                           {nullptr, kBig21Icon256, 0, sizeof kBig21Icon256},
                           {nullptr, kBig22Icon256, 0, sizeof kBig22Icon256},
                           {nullptr, kBig23Icon256, 0, sizeof kBig23Icon256},
                           {nullptr, kBig24Icon256, 0, sizeof kBig24Icon256},
                           {nullptr, kBig25Icon256, 0, sizeof kBig25Icon256},
                           {nullptr, kBig26Icon256, 0, sizeof kBig26Icon256},
                           {nullptr, kBig27Icon256, 0, sizeof kBig27Icon256}};
constexpr int kTabIconIndex = 5;     // kIcons: the workbench tab's flame
constexpr int kShapeIconIndex = 29;  // kIcons: the first FlameKit ground shape's
constexpr int kBigIconIndex = kShapeIconIndex + kShapeCount;  // kIcons: the first big shape kind's
static_assert(sizeof(kIcons) / sizeof(kIcons[0]) == kBigIconIndex + kBigKinds, "one icon per FlameKit ground shape and big kind");
// The borrowed icon slots: one per block (by its index), then the FlameKit tab's (kTabDonor), then one per FlameKit
// ground shape (kShapeDonor + its index).
constexpr int kTabDonor = kBlockCount, kShapeDonor = kBlockCount + 1, kBigDonor = kShapeDonor + kShapeCount,
              kDonorCount = kBigDonor + kBigKinds;
int donor_icon(int i) {
    if (i == kTabDonor) return kTabIconIndex;
    if (i >= kBigDonor) return kBigIconIndex + (i - kBigDonor);
    if (i >= kShapeDonor) return kShapeIconIndex + (i - kShapeDonor);
    return kBlocks[i].icon;
}
const char* donor_name(int i) {
    if (i == kTabDonor) return "the FlameKit tab";
    static const char* const kBigKindNames[kBigKinds] = {"the 8m Foundation", "the 8m Wall", "the 8m Wall Window",
                                                         "the 8m Wall Doorframe", "the 8m beam", "the 8m Column",
                                                         "the 8m Ceiling", "the 8m Stair", "the 8m Wall Roof",
                                                         "the 8m Wall Roof Inverted", "the curved wall (quarter)",
                                                         "the quarter circle wall",
                                                         "the half circle wall", "the round column",
                                                         "the round floor", "the quarter sphere",
                                                         "the round half arch",
                                                         "the cone roof (quarter)", "the barrel vault (quarter)",
                                                         "the curved stair (quarter)", "the corner wall",
                                                         "the hollow cube", "the tunnel", "the frame",
                                                         "the 4m rectangle", "the 8m rectangle", "the thin column",
                                                         "the thin rectangle"};
    if (i >= kBigDonor) return kBigKindNames[i - kBigDonor];
    if (i >= kShapeDonor) return kShapes[i - kShapeDonor].debug_name;
    return kBlocks[i].name;
}
struct Donor {
    uint8_t guid[16];
    uint32_t file = 0;                    // enshrouded_<file>.dat
    uint64_t offset = 0, size = 0;        // its picture there (size 0: this block has no slot)
    const unsigned char* bytes = nullptr;  // ours, `size` bytes
};
Donor g_donors[kDonorCount];
std::atomic<int> g_donor_state{0};  // 0 searching, 1 done (see each donor's size), 2 none at all

using TexLookup = void* (*)(void* mgr, const uint8_t* key, uint32_t flag);
TexLookup g_tex = nullptr;
bool ensure_icon_entry(void* mgr, int bi, const uint8_t* key32);  // (below: FlameKit's own icons)
void ensure_all_icons(void* mgr);  // (below: every icon of FlameKit's in the list at once, owner 21:02)
void* tex_detour(void* mgr, const uint8_t* key, uint32_t flag) {
    ensure_all_icons(mgr);
    if (g_ok.load() && key && *reinterpret_cast<const uint32_t*>(key + 16) == kTypeUiTexture) {
        if (std::memcmp(key, g_tab_icon, 16) == 0) {  // the FlameKit tab's icon: its slot, or the Blocks tab's icon
            alignas(16) uint8_t k[32];
            std::memcpy(k, key, 32);
            const bool own = g_donor_state.load() == 1 && g_donors[kTabDonor].size && ensure_icon_entry(mgr, kTabDonor, k);
            std::memcpy(k, own ? g_donors[kTabDonor].guid : kBlocksTabIcon, 16);
            return g_tex(mgr, k, flag);
        }
        for (int i = 0; i < kBlockCount; ++i) {
            const Block& b = kBlocks[i];
            if (std::memcmp(key, b.g, 16) != 0) continue;
            alignas(16) uint8_t k[32];
            std::memcpy(k, key, 32);
            const bool own = b.icon >= 0 && g_donor_state.load() == 1 && g_donors[i].size && ensure_icon_entry(mgr, i, k);
            std::memcpy(k, own ? g_donors[i].guid : b.sg, 16);
            return g_tex(mgr, k, flag);
        }
        // (owner 2026-11-29 12:04, a crash opening the hammer: "corrupted game ui texture: <a FlameKit shape's GUID>")
        // a shape's icon is the UiTexture with the shape item's own GUID: FlameKit's shapes show their own (the game's
        // with the FlameKit mark, owner 12:10) in a borrowed slot, or their source's until a slot is found
        for (int i = 0; i < kShapeCount; ++i) {
            const ShapeCopy& sc = kShapes[i];
            if (std::memcmp(key, sc.g, 16) != 0) continue;
            alignas(16) uint8_t k[32];
            std::memcpy(k, key, 32);
            const Donor& dn = g_donors[kShapeDonor + i];
            const bool own = g_donor_state.load() == 1 && dn.size && ensure_icon_entry(mgr, kShapeDonor + i, k);
            std::memcpy(k, own ? dn.guid : sc.sg, 16);
            return g_tex(mgr, k, flag);
        }
        // the big shapes: their kind's icon (the game's 4 m icon with the FlameKit mark), or the 4 m icon
        for (const BigShape& bs : kBig) {
            if (std::memcmp(key, bs.g, 16) != 0) continue;
            alignas(16) uint8_t k[32];
            std::memcpy(k, key, 32);
            const Donor& dn = g_donors[kBigDonor + bs.kind];
            const bool own = g_donor_state.load() == 1 && dn.size && ensure_icon_entry(mgr, kBigDonor + bs.kind, k);
            std::memcpy(k, own ? dn.guid : bs.sg, 16);
            return g_tex(mgr, k, flag);
        }
    }
    return g_tex(mgr, key, flag);
}

// File reads: the game reads its data files with overlapped ReadFile and waits with GetQueuedCompletionStatus (its IO
// thread). A read of a place of FlameKit's own (its new texture and icon entries) gets FlameKit's bytes once it has
// completed.
using ReadFileFn = BOOL(WINAPI*)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
using GqcsFn = BOOL(WINAPI*)(HANDLE, LPDWORD, PULONG_PTR, LPOVERLAPPED*, DWORD);
ReadFileFn g_read = nullptr;
GqcsFn g_gqcs = nullptr;
// ---- FlameKit's own textures (2026-11-30, owner 16:51 "lets try the Amethyst Geode one", 17:37 the Amethyst Obsidian
// Block; 17:49 "I DO NOT WANT YOU TO BORROW ANY EXISTING TEXTURE SLOTS") ----
// A texture FlameKit makes gets entries of its own in the game's content index (content_table_detour below), at
// places that do not exist in the files; when the game reads there, read_detour hands it FlameKit's bytes (the same
// swap as the icons'). Each texture is its content (all mips, largest first) and its mip tail (the content's last bytes:
// checked 2026-11-30 against the game's own textures): two entries. The bytes are in fk_textures.bin next to the DLL
// (tools/content/fk_textures/encode.py). (17:25-17:50 the Amethyst Block had borrowed the unused white material's
// texture data instead: the owner does not want that; nothing is borrowed now.)
std::vector<Donor> g_tex_slots;
std::vector<uint8_t> g_tex_blob;
std::atomic<bool> g_tex_ready{false};
std::atomic<uint32_t> g_tex_swapped{0};
// (2026-11-30 17:45, owner 17:37 "make the Ember Obsidian one ... call it Amethyst Obsidian Block") NEW textures: the
// borrowed slots above were the only free ones, so a further texture of FlameKit's own gets entries of its own in the
// game's content index (content_table_detour) at places that do not exist in the files: past 3 GB in
// enshrouded_000.dat (every .dat is under 1.1 GB). A read there is turned into a read of the file's start (a real
// place, so Windows completes it) and gets FlameKit's bytes (read_detour). kVirtualBase marks those places.
constexpr uint64_t kVirtualBase = 0xC0000000ull;
// The places past kVirtualBase: FlameKit's new textures from kVirtualBase up (encode.py lays them out: the blob's
// regions in order, each rounded up to 4 KB), FlameKit's icons from kVirtualBase + kVirtualIcons up (0x80000 each).
// (2026-12-10, owner 11:12 "the graphic are all scrambled on the thumb nail tiles") The icons were at +256 MB, which
// the textures never reached while the blob was at most 256 MB; 0.15.650 let it grow to 282.6 MB and its last regions
// lay over the icons' places: a read of an icon got texture bytes (garbled tiles). The icons are at +512 MB now, above
// the largest blob the loader takes (kTexBlobMax, its regions' rounding included), and the loader refuses a file
// whose places reach them (logged), instead of letting them overlap.
constexpr uint64_t kVirtualIcons = 0x20000000ull;
constexpr size_t kTexFileMax = 192u << 20, kTexBlobMax = 384u << 20;  // (see load_texture_slots)
static_assert(kTexBlobMax + (256u << 12) <= kVirtualIcons, "FlameKit's texture places would reach its icon places");
struct NewContent {
    uint8_t key[16];      // ContentHash: u32 size, 12 bytes
    uint64_t location;    // as in the index: offset (48 bits) | file << 48
};
std::vector<NewContent> g_new_contents;
// A building material drawn with new textures: the template material's drawing data and patch points, its textures
// FlameKit's (content indices into g_new_contents: chain and tail of each map, kOwnFields below).
// (2026-12-05, owner 17:18 "can it still have a high glossy glass like finish too": the Diamond Block drawn like the
// Red Luminescent Block got that glowing dirt's metallic and reflectance) a material's own maps: emissive, albedo,
// roughness, normal, height, ao, metallic, reflectance (each optional: none keeps the template's)
// (2026-12-05, owner 17:50 the Marijuana Wallpaper: "the floor piece and the ceiling pieces will be made of a decorative
// wood grained plank ... the border edges could have a wood or stone trim") and per set: the game draws each building
// material with six sets of maps (side: the walls, top: the floors, bottom: the ceilings, edge and edgeTop: the band
// along its outer edges, noise: its variation), each FlameKit material its own maps per set
constexpr int kOwnSets = 6, kOwnFields = 8;
struct OwnMaterial {
    uint32_t material, tmpl;
    uint32_t content[kOwnSets][kOwnFields][2];  // per set and map its chain and tail (indices into g_new_contents; 0xffffffff none)
};
std::vector<OwnMaterial> g_own_materials;
void load_texture_slots() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&load_texture_slots), &self);
    wchar_t path[MAX_PATH * 2];
    const DWORD pn = self ? GetModuleFileNameW(self, path, MAX_PATH * 2) : 0;
    std::wstring file(path, pn);
    const std::wstring dir = file.substr(0, file.find_last_of(L"\\/") + 1);
    file = dir + L"fk_textures.bin";
    // (2026-12-05, owner 14:48 "the block went down just black") the limits: the file as read and its blob unpacked.
    // Each material adds about 19.6 MB unpacked (BC7/BC5/BC4 at 2048 px with their mip levels); the blob grew past the
    // old 64 MB with the Diamond Block (81 MB) and the load stopped without a word: every FlameKit texture was missing.
    // Room now for about 13 materials; encode.py refuses to write a file past these (its FILE_MAX, BLOB_MAX).
    // (2026-12-10, owner 10:58 on the Blue Art Deco Wallpaper: the blob was full at 250 MB of 256) raised to 192 / 384 MB
    // (with encode.py's FILE_MAX / BLOB_MAX): the blob is held in the player's game only (a server reads no textures),
    // the parts are read up to 16 (240 MB), and the DLL and the textures always come in one update.
    // (kTexFileMax, kTexBlobMax: at kVirtualBase above, with the icons' places)
    std::vector<uint8_t> d;
    auto append = [&](const std::wstring& name) {  // the file's bytes after d; false when it is not there or unreadable
        FILE* f = _wfsopen(name.c_str(), L"rb", _SH_DENYNO);
        if (!f) return false;
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        bool ok = size > 0 && d.size() + static_cast<size_t>(size) <= kTexFileMax;
        if (ok) {
            const size_t at = d.size();
            d.resize(at + static_cast<size_t>(size));
            ok = fread(d.data() + at, 1, static_cast<size_t>(size), f) == static_cast<size_t>(size);
        }
        fclose(f);
        return ok;
    };
    // (2026-12-03, owner 10:10: another player's Amethyst Obsidian Block looked like wood) The textures come with the
    // update now, in parts of at most 15 MB (fk_textures_1.bin, _2, ...: the updater takes no file over 16 MB), put
    // together here in order. fk_textures.bin (one file, copied by hand before 0.15.572) is read when there are no parts.
    int parts = 0;
    for (; parts < 16; ++parts)
        if (!append(dir + L"fk_textures_" + std::to_wstring(parts + 1) + L".bin")) break;
    if (parts == 0 && !append(file)) d.clear();
    say(fklog::kInfo, "texture slots: %d part file(s) read, %zu bytes", parts, d.size());
    auto u = [&](size_t at) { uint32_t v = 0; if (at + 4 <= d.size()) std::memcpy(&v, &d[at], 4); return v; };
    // version 4: "FKTX", 4, regions {dat, offset, size, place in the blob}, contents {key 16 B, dat, offset},
    // materials {material, template, 96 content indices (OwnMaterial.content: set, map, chain / tail)}, blob size, packed
    // size, zstd blob (tools/content/fk_textures/encode.py; version 3 2026-12-05: metallic and reflectance; version 4
    // the same day: per set, the materials 392 B)
    constexpr size_t kMatBytes = 8 + kOwnSets * kOwnFields * 2 * 4;
    const uint32_t count = u(8);
    size_t p = 12 + static_cast<size_t>(count) * 16;
    const uint32_t ncon = u(p), nmat = u(p + 4 + static_cast<size_t>(ncon) * 24);
    const size_t at_con = p + 4, at_mat = at_con + ncon * 24 + 4, hdr = at_mat + nmat * kMatBytes;
    if (d.size() < 20 || std::memcmp(d.data(), "FKTX", 4) != 0 || u(4) != 4 || count == 0 || count > 256 || ncon > 256 || nmat > 64 ||
        d.size() < hdr + 8) {
        fkstat::set("Block textures", false, d.empty() ? "the texture file is missing" : "the texture file is damaged");
        say(fklog::kWarn, "texture slots: fk_textures.bin %s: FlameKit's own textures are missing (their blocks look like other blocks)",
            d.empty() ? "is missing" : "is not as expected");
        return;
    }
    const uint32_t full = u(hdr), packed = u(hdr + 4);
    if (full > kTexBlobMax || hdr + 8 + packed > d.size()) {
        fkstat::set("Block textures", false, full > kTexBlobMax ? "the texture file is too big" : "the texture file is damaged");
        say(fklog::kWarn, "texture slots: fk_textures.bin %s (unpacked %u bytes, at most %zu): FlameKit's own textures are missing",
            full > kTexBlobMax ? "is too big" : "is cut short", full, kTexBlobMax);
        return;
    }
    g_tex_blob.resize(full);
    const size_t got = ZSTD_decompress(g_tex_blob.data(), full, &d[hdr + 8], packed);
    if (ZSTD_isError(got) || got != full) {
        fkstat::set("Block textures", false, "the texture file is damaged");
        say(fklog::kWarn, "texture slots: fk_textures.bin could not be unpacked: FlameKit's own textures are missing");
        g_tex_blob.clear();
        return;
    }
    for (uint32_t i = 0; i < count; ++i) {  // (2026-12-10) no place of a texture where the icons are (kVirtualIcons)
        const uint32_t off = u(16 + i * 16), size = u(20 + i * 16);
        if (off >= kVirtualBase && static_cast<uint64_t>(off) + size > kVirtualBase + kVirtualIcons) {
            fkstat::set("Block textures", false, "the texture file reaches the icons' places");
            say(fklog::kError, "texture slots: fk_textures.bin region %u (0x%x, %u bytes) reaches FlameKit's icon places (0x%llx): "
                "FlameKit's own textures are not loaded (they would garble the icons)", i, off, size,
                static_cast<unsigned long long>(kVirtualBase + kVirtualIcons));
            g_tex_blob.clear();
            return;
        }
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t dat = u(12 + i * 16), off = u(16 + i * 16), size = u(20 + i * 16), at = u(24 + i * 16);
        if (size == 0 || static_cast<uint64_t>(at) + size > full) continue;
        Donor s{};
        s.file = dat;
        s.offset = off;
        s.size = size;
        s.bytes = g_tex_blob.data() + at;
        g_tex_slots.push_back(s);
    }
    for (uint32_t i = 0; i < ncon; ++i) {
        NewContent c{};
        std::memcpy(c.key, &d[at_con + i * 24], 16);
        c.location = static_cast<uint64_t>(u(at_con + i * 24 + 20)) | (static_cast<uint64_t>(u(at_con + i * 24 + 16)) << 48);
        g_new_contents.push_back(c);
    }
    for (uint32_t i = 0; i < nmat; ++i) {
        OwnMaterial m{};
        m.material = u(at_mat + i * kMatBytes);
        m.tmpl = template_now(u(at_mat + i * kMatBytes + 4));  // (F3) the template's number in this game version
        // (2026-11-30 22:32, stage 2) the file names a material by its block's wished-for number (kBlocks): it is drawn
        // on the number picked at start
        bool named = false;
        for (const Block& b : kBlocks)
            if (b.has_omg && b.default_material == m.material) {
                if (b.material != m.material)
                    say(fklog::kInfo, "new textures: %s's textures (file number %u) go on material %u", b.debug_name, m.material, b.material);
                m.material = b.material;
                named = true;
                break;
            }
        bool ok = named && m.material > static_cast<uint32_t>(g_last_game) && m.material < 255 && m.tmpl >= 128 &&
                  m.tmpl <= static_cast<uint32_t>(g_last_game);
        uint32_t* const ci = &m.content[0][0][0];
        for (int k = 0; k < kOwnSets * kOwnFields * 2; ++k) {
            ci[k] = u(at_mat + i * kMatBytes + 8 + k * 4);
            ok = ok && (ci[k] < ncon || ci[k] == 0xffffffffu);  // 0xffffffff: none (the template's own)
        }
        if (ok) g_own_materials.push_back(m);
    }
    g_tex_ready = !g_tex_slots.empty();
    fkstat::set("Block textures", g_tex_ready, g_tex_ready ? std::string() : std::string("no textures in the file"));
    say(fklog::kInfo, "own textures: %zu regions of FlameKit's textures ready (%u bytes), %zu new texture entries, %zu own materials",
        g_tex_slots.size(), full, g_new_contents.size(), g_own_materials.size());
}

// The game's content index (where each piece of data is in the .dat files): kfc.content_table() (0x14125ddd0: the
// kfc package's directory + 0x30) is read only by the content requests (0x141083210, "submit"): {rel buckets +0,
// bucket count +4 (131072; bucket = key bytes 4..7 & (count - 1)), rel keys +8 (16 B, grouped by bucket), count +0xc,
// rel values +0x10 (16 B: u64 offset | file << 48), count +0x14}; a bucket is {first key, key count}. FlameKit gives
// the requests a copy with its new entries in their buckets (built once; nothing of the game's changes).
using ContentTableFn = const uint8_t* (*)(void* kfc);
ContentTableFn g_content_table = nullptr;
std::atomic<const uint8_t*> g_ct_mine{nullptr};
const uint8_t* g_ct_game = nullptr;
std::mutex g_ct_mx;
const uint8_t* build_content_table(const uint8_t* t) {
    auto i32 = [](const uint8_t* q) { int32_t v; std::memcpy(&v, q, 4); return v; };
    auto u32v = [](const uint8_t* q) { uint32_t v; std::memcpy(&v, q, 4); return v; };
    const int32_t rb = i32(t), rk = i32(t + 8), rv = i32(t + 0x10);
    const uint32_t nb = u32v(t + 4), nk = u32v(t + 0xc), nv = u32v(t + 0x14);
    if (!rb || !rk || !rv || nk != nv || nb == 0 || (nb & (nb - 1)) || nb > (1u << 24) || nk > (1u << 24)) return nullptr;
    const uint8_t* B = t + rb;
    const uint8_t* K = t + 8 + rk;
    const uint8_t* V = t + 0x10 + rv;
    uint64_t sum = 0;
    for (uint32_t b = 0; b < nb; ++b) sum += u32v(B + b * 8 + 4);
    if (sum != nk) return nullptr;
    std::vector<const NewContent*> add;
    for (const NewContent& c : g_new_contents) {
        const uint32_t b = u32v(c.key + 4) & (nb - 1), s = u32v(B + b * 8), n = u32v(B + b * 8 + 4);
        bool have = false;
        for (uint32_t i = s; i < s + n && !have; ++i) have = std::memcmp(K + static_cast<size_t>(i) * 16, c.key, 16) == 0;
        if (!have) add.push_back(&c);
    }
    const uint32_t m = static_cast<uint32_t>(add.size()), total = nk + m;
    const size_t at_b = 0x20, at_k = at_b + static_cast<size_t>(nb) * 8, at_v = at_k + static_cast<size_t>(total) * 16,
                 size = at_v + static_cast<size_t>(total) * 16;
    uint8_t* n = static_cast<uint8_t*>(alloc(size));
    if (!n) return nullptr;
    uint32_t cur = 0;
    for (uint32_t b = 0; b < nb; ++b) {
        const uint32_t s = u32v(B + b * 8), c = u32v(B + b * 8 + 4), start = cur;
        std::memcpy(n + at_k + static_cast<size_t>(cur) * 16, K + static_cast<size_t>(s) * 16, static_cast<size_t>(c) * 16);
        std::memcpy(n + at_v + static_cast<size_t>(cur) * 16, V + static_cast<size_t>(s) * 16, static_cast<size_t>(c) * 16);
        cur += c;
        for (const NewContent* a : add) {
            if ((u32v(a->key + 4) & (nb - 1)) != b) continue;
            std::memcpy(n + at_k + static_cast<size_t>(cur) * 16, a->key, 16);
            std::memcpy(n + at_v + static_cast<size_t>(cur) * 16, &a->location, 8);
            ++cur;
        }
        const uint32_t cnt = cur - start;
        std::memcpy(n + at_b + b * 8, &start, 4);
        std::memcpy(n + at_b + b * 8 + 4, &cnt, 4);
    }
    const int32_t ob = static_cast<int32_t>(at_b), ok = static_cast<int32_t>(at_k - 8), ov = static_cast<int32_t>(at_v - 0x10);
    std::memcpy(n + 0, &ob, 4);
    std::memcpy(n + 4, &nb, 4);
    std::memcpy(n + 8, &ok, 4);
    std::memcpy(n + 0xc, &total, 4);
    std::memcpy(n + 0x10, &ov, 4);
    std::memcpy(n + 0x14, &total, 4);
    say(fklog::kInfo, "new textures: the content index copied with %u new entries (%u -> %u)", m, nk, total);
    return n;
}
const uint8_t* build_content_table_guarded(const uint8_t* t) {
    __try {
        return build_content_table(t);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}
std::atomic<uint32_t> g_ct_version{1}, g_ct_built{0};  // g_new_contents' version (icons add theirs later), the copy's
const uint8_t* content_table_detour(void* kfc) {
    const uint8_t* t = g_content_table(kfc);
    if (!t) return t;
    const uint32_t want = g_ct_version.load();
    if (const uint8_t* mine = g_ct_mine.load(); mine && g_ct_built.load() == want) return t == g_ct_game ? mine : t;
    std::lock_guard<std::mutex> l(g_ct_mx);
    if (g_new_contents.empty()) return t;
    if (const uint8_t* mine = g_ct_mine.load(); mine && g_ct_built.load() == want) return t == g_ct_game ? mine : t;
    if (g_ct_game && t != g_ct_game) return t;
    static int failed = 0;
    if (failed > 2) return g_ct_mine.load() && t == g_ct_game ? g_ct_mine.load() : t;
    const uint8_t* mine = build_content_table_guarded(t);  // (the old copy stays: a request may still hold it)
    if (!mine) {
        ++failed;
        say(fklog::kWarn, "new textures: the game's content index is not as expected: FlameKit's new textures are missing");
        return g_ct_mine.load() && t == g_ct_game ? g_ct_mine.load() : t;
    }
    g_ct_game = t;
    g_ct_mine = mine;
    g_ct_built = want;
    return mine;
}
// (2026-11-30 18:20, the player's game crashed: "corrupted streamed texture parameters") The renderer keeps every
// streamed texture it knows (renderer +0xf88: a map content key -> its index, entries +0xfe8 72 B). A resource's textures
// are registered when it is loaded (0x1400b2fb0(renderer, texture record): key +8, sizes, format, mip ranges +0x48); a
// lookup of a key it does not know (0x1400b5580(out, renderer, texture record)) stops the game. FlameKit's textures are
// in its building drawing table copy, which the game gets when it resolves the table, after the loading: never
// registered. So the lookup is hooked: a texture of FlameKit's own is registered first (the game's own function), once
// per renderer.
using StreamLookupFn = void* (*)(void* out, uint8_t* renderer, const uint8_t* tex);
using StreamRegisterFn = void (*)(uint8_t* renderer, const uint8_t* tex);
StreamLookupFn g_stream_lookup = nullptr;
StreamRegisterFn g_stream_register = nullptr;
std::mutex g_stream_mx;
std::vector<std::string> g_stream_done;  // renderer pointer (8 B) + key (16 B), registered
bool own_content_key(const uint8_t* key) {
    std::lock_guard<std::mutex> l(g_ct_mx);
    for (const NewContent& c : g_new_contents)
        if (std::memcmp(c.key, key, 16) == 0) return true;
    return false;
}
// Whether the renderer knows the content key (its map: bits +0xf90, capacity +0xf98, keys +0xfb0 (16 B); slot = key
// bytes 4..7 & (capacity - 1), then the next ones until a free one).
bool renderer_knows(const uint8_t* r, const uint8_t* key) {
    if (!E.renderer) return false;
    const uint8_t* m = r + E.rnd_map;  // (a hash map: E.km_*; at +0xf88 in 1287369 and 1313305)
    const uint64_t cap = *reinterpret_cast<const uint64_t*>(m + E.km_cap);
    const uint64_t* bits = *reinterpret_cast<uint64_t* const*>(m + E.km_bits);
    const uint8_t* keys = *reinterpret_cast<uint8_t* const*>(m + E.km_keys);
    if (!cap || (cap & (cap - 1)) || !bits || !keys || *reinterpret_cast<const uint32_t*>(m + E.km_count) == 0) return false;
    uint64_t i = *reinterpret_cast<const uint32_t*>(key + 4) & (cap - 1);
    for (uint64_t n = 0; n < cap; ++n, i = (i + 1 < cap) ? i + 1 : 0) {
        if (!((bits[i >> 6] >> (i & 63)) & 1)) return false;
        if (std::memcmp(keys + i * 16, key, 16) == 0) return true;
    }
    return false;
}
bool renderer_knows_guarded(const uint8_t* r, const uint8_t* key, bool* ok) {
    __try {
        *ok = true;
        return renderer_knows(r, key);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *ok = false;
        return false;
    }
}
void* stream_lookup_detour(void* out, uint8_t* renderer, const uint8_t* tex) {
    void* caller = _ReturnAddress();
    // (18:20 the second crash, owner: "just do the logging") every lookup of a key the renderer does not know is logged
    // with the texture's sizes, format, whether it is FlameKit's, and the code asking (the exe's address)
    if (renderer && tex && *reinterpret_cast<const uint32_t*>(tex + 8) != 0) {
        bool ok = false;
        const bool knows = renderer_knows_guarded(renderer, tex + 8, &ok);
        if (ok && !knows) {
            const bool own = own_content_key(tex + 8);
            const uintptr_t exe = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
            say(fklog::kWarn, "new textures: the renderer is asked for a texture it does not know: key %s, %ux%u, %u levels, format %u, "
                "FlameKit's %s, asked from 0x%llx",
                emf::guid_to_text(tex + 8).c_str(), *reinterpret_cast<const uint16_t*>(tex), *reinterpret_cast<const uint16_t*>(tex + 2), tex[4], tex[5],
                own ? "yes" : "no", static_cast<unsigned long long>(0x140000000ull + (reinterpret_cast<uintptr_t>(caller) - exe)));
            if (own && g_stream_register) {
                std::lock_guard<std::mutex> l(g_stream_mx);
                g_stream_register(renderer, tex);
                say(fklog::kInfo, "new textures: that texture of FlameKit's registered with the renderer (it %s now)",
                    renderer_knows_guarded(renderer, tex + 8, &ok) ? "knows it" : "still does NOT know it");
            }
        }
    }
    return g_stream_lookup(out, renderer, tex);
}
// (18:33, the third crash, the same message) It comes from 0x1400bc2d0(renderer, ?, rendering data block): when a
// drawing table is taken into use, every texture of the block (textures +0x1c: a rel field to 96 B records, count
// +0x20) is looked up in the renderer's registry, and one it does not know stops the game. The building drawing table
// FlameKit gives the game goes through it: so FlameKit's own textures in the block are registered just before.
using BlockTexturesFn = uint64_t (*)(uint8_t* renderer, void* a2, const uint8_t* block, void* a4);
BlockTexturesFn g_block_textures = nullptr;
uint64_t block_textures_detour(uint8_t* renderer, void* a2, const uint8_t* block, void* a4) {
    if (renderer && block && g_stream_register && !g_new_contents.empty() && gl::ok(gl::kRender)) {
        const int32_t rel = *reinterpret_cast<const int32_t*>(block + LY.rdb_textures);
        const uint32_t n = *reinterpret_cast<const uint32_t*>(block + LY.rdb_textures + 4);
        const uint8_t* t = rel ? block + LY.rdb_textures + rel : nullptr;
        int added = 0, own = 0;
        for (uint32_t i = 0; t && i < n && i < 65536; ++i) {
            const uint8_t* tex = t + static_cast<size_t>(i) * LY.tex_size;
            if (!own_content_key(tex + LY.tex_content)) continue;
            ++own;
            bool ok = false;
            if (renderer_knows_guarded(renderer, tex + LY.tex_content, &ok) || !ok) continue;
            std::lock_guard<std::mutex> l(g_stream_mx);
            g_stream_register(renderer, tex);
            const bool now = renderer_knows_guarded(renderer, tex + LY.tex_content, &ok);
            ++added;
            say(now ? fklog::kInfo : fklog::kWarn, "new textures: texture %u of the drawing table (%ux%u, format %u, key %s) registered with the renderer%s", i,
                *reinterpret_cast<const uint16_t*>(tex), *reinterpret_cast<const uint16_t*>(tex + 2), tex[5], emf::guid_to_text(tex + LY.tex_content).c_str(),
                now ? "" : ": it still does NOT know it");
        }
        if (own) say(fklog::kInfo, "new textures: a drawing table with %d textures of FlameKit's goes into use (%d registered now, %u textures)", own, added, n);
    }
    return g_block_textures(renderer, a2, block, a4);
}
bool hook_stream_lookup() {
    g_stream_register = reinterpret_cast<StreamRegisterFn>(sig::addr(sig::kStreamRegister));
    if (!g_stream_register || !E.renderer) return false;
    const bool block = sig::hook(sig::kBlockTextures, reinterpret_cast<void*>(&block_textures_detour), reinterpret_cast<void**>(&g_block_textures));
    if (!block) return false;
    return sig::hook(sig::kStreamLookup, reinterpret_cast<void*>(&stream_lookup_detour), reinterpret_cast<void**>(&g_stream_lookup));
}
bool hook_content_table() {
    // the call to content_table() in the content requests (0x141083210 + 0x21)
    const uintptr_t at = sig::addr(sig::kContentTable);
    uint8_t* target = reinterpret_cast<uint8_t*>(at);
    static const uint8_t kBody[] = {0x48, 0x8B, 0x41, 0x60, 0x48, 0x83, 0xC0, 0x30, 0xC3};  // mov rax,[rcx+0x60]; add rax,0x30; ret
    if (!target || std::memcmp(target, kBody, sizeof kBody) != 0) return false;
    return emf::hook_address("flamekit: content index (new textures)", target, reinterpret_cast<void*>(&content_table_detour),
                             reinterpret_cast<void**>(&g_content_table));
}

struct Pending {
    OVERLAPPED* ov;
    uint8_t* buf;
    uint64_t off, len;
    const Donor* d[4];
    const char* who[4];
    int n;
};
std::mutex g_pend_mx;
std::vector<Pending> g_pending;
std::atomic<int> g_pending_n{0};
std::atomic<uint32_t> g_swapped{0};
std::atomic<uint64_t> g_bytes_read{0};  // (2026-11-29, the load screen) bytes the game read from its files (completed reads)

bool is_donor_file(HANDLE h, uint32_t file) {
    wchar_t path[MAX_PATH * 2];
    const DWORD n = GetFinalPathNameByHandleW(h, path, MAX_PATH * 2, FILE_NAME_NORMALIZED);
    if (n == 0 || n >= MAX_PATH * 2) return false;
    wchar_t want[32];
    swprintf(want, 32, L"enshrouded_%03u.dat", file);
    const size_t wl = wcslen(want);
    return n >= wl && _wcsicmp(path + n - wl, want) == 0 && (n == wl || path[n - wl - 1] == L'\\');
}
void swap_bytes(const Donor& d, const char* who, uint8_t* buf, uint64_t off, uint64_t len) {
    const uint64_t lo = std::max(off, d.offset), hi = std::min(off + len, d.offset + d.size);
    if (lo >= hi) return;
    std::memcpy(buf + (lo - off), d.bytes + (lo - d.offset), hi - lo);
    if (who) {
        const uint32_t n = g_swapped.fetch_add(1);
        if (n < 8) say(fklog::kInfo, "icon: %s's picture swapped in (%llu bytes, read %u)", who, hi - lo, n + 1);
    } else {
        const uint32_t n = g_tex_swapped.fetch_add(1);
        if (n < 12)
            say(fklog::kInfo, "texture slots: FlameKit's texture swapped in (enshrouded_%03u.dat 0x%llx: %llu bytes, read %u)", d.file,
                static_cast<unsigned long long>(lo), static_cast<unsigned long long>(hi - lo), n + 1);
    }
}
// The borrowed regions (icon slots once found, texture slots) a read of the file range overlaps (the file is checked
// only on an overlap: rare). who: the icon's name, nullptr for a texture slot.
int regions_of(HANDLE h, uint64_t off, uint64_t len, const Donor** d, const char** who) {
    int n = 0;
    if (g_donor_state.load(std::memory_order_relaxed) == 1)
        for (int i = 0; i < kDonorCount && n < 4; ++i) {
            const Donor& x = g_donors[i];
            if (x.size && off < x.offset + x.size && off + len > x.offset && is_donor_file(h, x.file)) {
                d[n] = &x;
                who[n++] = donor_name(i);
            }
        }
    if (g_tex_ready.load(std::memory_order_relaxed))
        for (const Donor& x : g_tex_slots)
            if (n < 4 && off < x.offset + x.size && off + len > x.offset && is_donor_file(h, x.file)) {
                d[n] = &x;
                who[n++] = nullptr;
            }
    return n;
}
std::atomic<uint32_t> g_virtual_reads{0};
BOOL WINAPI read_detour(HANDLE h, LPVOID buf, DWORD len, LPDWORD got, LPOVERLAPPED ov) {
    const bool watch = (g_donor_state.load(std::memory_order_relaxed) == 1 || g_tex_ready.load(std::memory_order_relaxed)) && ov && buf;
    Pending p{ov, static_cast<uint8_t*>(buf), 0, len, {}, {}, 0};
    bool virt = false;
    DWORD old_lo = 0, old_hi = 0;
    if (watch) {
        p.off = ov->Offset | (static_cast<uint64_t>(ov->OffsetHigh) << 32);
        p.n = regions_of(h, p.off, len, p.d, p.who);
        // a place of FlameKit's new textures (past the file's end): Windows reads the file's start instead (a real
        // place, so the read completes as usual), and the bytes are FlameKit's (below). The game's OVERLAPPED gets its
        // own offset back as soon as the read is issued.
        virt = p.n > 0 && p.off >= kVirtualBase;
        if (virt) {
            old_lo = ov->Offset;
            old_hi = ov->OffsetHigh;
            const uint64_t real = (p.off - kVirtualBase) & 0x0fffffffull;
            ov->Offset = static_cast<DWORD>(real);
            ov->OffsetHigh = 0;
            const uint32_t n = g_virtual_reads.fetch_add(1);
            if (n < 6) say(fklog::kInfo, "new textures: the game reads FlameKit's new texture data (enshrouded_%03u.dat 0x%llx, %u bytes)",
                           p.d[0]->file, static_cast<unsigned long long>(p.off), static_cast<unsigned>(len));
        }
    }
    const BOOL r = g_read(h, buf, len, got, ov);
    const DWORD err = GetLastError();
    if (virt) {
        ov->Offset = old_lo;
        ov->OffsetHigh = old_hi;
    }
    if (r && !ov && got) g_bytes_read.fetch_add(*got, std::memory_order_relaxed);  // (an overlapped read: counted when it completes)
    if (watch && p.n > 0) {
        if (r) {
            for (int i = 0; i < p.n; ++i) swap_bytes(*p.d[i], p.who[i], p.buf, p.off, len);  // done already
        } else if (err == ERROR_IO_PENDING) {
            std::lock_guard<std::mutex> l(g_pend_mx);
            g_pending.push_back(p);
            g_pending_n = static_cast<int>(g_pending.size());
        }
    }
    SetLastError(err);
    return r;
}
BOOL WINAPI gqcs_detour(HANDLE port, LPDWORD n, PULONG_PTR key, LPOVERLAPPED* ov, DWORD ms) {
    const BOOL r = g_gqcs(port, n, key, ov, ms);
    if (r && n && ov && *ov) g_bytes_read.fetch_add(*n, std::memory_order_relaxed);
    if (g_pending_n.load(std::memory_order_relaxed) > 0 && ov && *ov) {
        const DWORD err = GetLastError();
        std::lock_guard<std::mutex> l(g_pend_mx);
        for (size_t i = 0; i < g_pending.size(); ++i) {
            const Pending& p = g_pending[i];
            if (p.ov != *ov) continue;
            if (r)
                for (int k = 0; k < p.n; ++k) swap_bytes(*p.d[k], p.who[k], p.buf, p.off, p.len);
            g_pending.erase(g_pending.begin() + static_cast<std::ptrdiff_t>(i));
            g_pending_n = static_cast<int>(g_pending.size());
            break;
        }
        SetLastError(err);
    }
    return r;
}

// ---- the same on Windows 11: the game's IoRing reads (2026-12-03) ----
// (owner 12:58: another player's build menu showed noise and pink for FlameKit's pieces; 12:59 his Amethyst Obsidian
// Block came out black; 13:00 the Jade Marble Block crashed his game when he picked it) Where Windows has IoRing (Windows
// 11; the player's log: "Windows 10.0 build 26200"), the game reads its data files with it; the owner's Windows 10 has
// none ("IORing not available ... Using IOCP"), so read_detour and gqcs_detour above saw every read there and none on
// Windows 11 (his load screen: "0 MB read"): his game got the file's own bytes in place of FlameKit's icons and textures.
// How the game does IoRing (build 1313305): each IO queue has a ring object (ring +8: its API table of IoRing functions
// from GetProcAddress, +0x10 the HIORING, +0x20 the file handles it registered (every data file), +0x38 the read buffers
// it registered, IORING_BUFFER_INFO {Address, Length}); every read goes through the table's BuildIoRingReadFile with
// REGISTERED refs (file by index, buffer by index + offset), every finished read comes out of the table's
// PopIoRingCompletion. The reads are built in several places of the game (kIoRingSubmit, kIoRingSubmit2 and kIoRingRead
// all do it; 0.15.576/577 hooked kIoRingRead only, which the player's game never called), so FlameKit works at the table:
// its own read and pop go into each ring's table (found when a queue first submits: kIoRingSubmit/2 and kIoRingRead are
// hooked only to find the ring objects). FlameKit's read notes a read of a FlameKit place by its user data (a place past
// 3 GB becomes the file's start, as in read_detour); FlameKit's pop puts FlameKit's bytes into the game's buffer when that
// read is finished, before the game sees it. Windows 10 never makes a ring: nothing changes there.
struct RingCqe {  // IORING_CQE
    uint64_t user;
    int32_t result;
    uint64_t info;
};
struct RingRef {  // IORING_HANDLE_REF / IORING_BUFFER_REF: kind 1 = registered (index; a buffer: index and offset)
    uint32_t kind;
    uint32_t pad;
    union {
        uint64_t raw;  // a handle or an address (kind 0)
        struct {
            uint32_t index, offset;
        } reg;
    } u;
};
using RingBuildReadFn = int32_t (*)(void* ring, const RingRef* file, const RingRef* data, uint32_t bytes, uint64_t offset, uint64_t user,
                                    uint32_t flags);
using RingPopFn = int32_t (*)(void* ring, RingCqe* cqe);
using RingFindFn = void* (*)(void* a, void* b, void* c, void* d);  // the queues' submit functions (no stack arguments)
RingBuildReadFn g_ring_build = nullptr;
RingPopFn g_ring_pop = nullptr;
RingFindFn g_ring_submit = nullptr, g_ring_submit2 = nullptr;  // both take (system, batch): 2 arguments
struct RingLayout {
    int table = 8, hioring = 0x10, read = 0x48, pop = 0x38, handles = 0x20, handle_n = 0x28, buffers = 0x38, buffer_n = 0x40, sys_ring = 0x78;
} g_rl;
std::mutex g_ring_mx;
// by the read's user data; several reads with the same user data are taken in the order they were made
std::unordered_map<uint64_t, std::vector<Pending>> g_ring_pending;
std::atomic<int> g_ring_pending_n{0};
std::atomic<uint32_t> g_ring_reads{0}, g_ring_done{0};
// the ring objects FlameKit found, with their HIORING (entries are written before the count grows)
constexpr int kRings = 8;
uint8_t* g_rings[kRings] = {};
void* g_ring_h[kRings] = {};
std::atomic<int> g_ring_n{0};
void ring_pending_count() {
    int n = 0;
    for (const auto& kv : g_ring_pending) n += static_cast<int>(kv.second.size());
    g_ring_pending_n = n;
}

int32_t ring_pop_detour(void* ring, RingCqe* cqe) {
    const int32_t hr = g_ring_pop(ring, cqe);
    if (hr == 0 && cqe) {  // S_OK: one finished read (S_FALSE: none)
        if (cqe->result >= 0) g_bytes_read.fetch_add(cqe->info, std::memory_order_relaxed);
        if (g_ring_pending_n.load(std::memory_order_relaxed) > 0) {
            std::lock_guard<std::mutex> l(g_ring_mx);
            const auto it = g_ring_pending.find(cqe->user);
            if (it != g_ring_pending.end() && !it->second.empty()) {
                const Pending p = it->second.front();
                it->second.erase(it->second.begin());
                if (it->second.empty()) g_ring_pending.erase(it);
                ring_pending_count();
                if (cqe->result >= 0) {
                    const uint64_t got = std::min<uint64_t>(p.len, cqe->info);
                    for (int k = 0; k < p.n; ++k) swap_bytes(*p.d[k], p.who[k], p.buf, p.off, got);
                    const uint32_t n = g_ring_done.fetch_add(1);
                    if (n < 4 || n % 200 == 0)
                        say(fklog::kInfo, "IoRing: FlameKit's bytes put into a finished read (%llu bytes; %u so far)",
                            static_cast<unsigned long long>(got), n + 1);
                } else {
                    say(fklog::kWarn, "IoRing: a read of FlameKit's pictures failed (0x%08x): the game shows something else there",
                        static_cast<unsigned>(cqe->result));
                }
            }
        }
    }
    return hr;
}
// The ring object of HIORING `h`, or nullptr.
uint8_t* ring_of(void* h) {
    const int n = g_ring_n.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
        if (g_ring_h[i] == h) return g_rings[i];
    return nullptr;
}
// The file handle and buffer address a read names (registered refs through the ring object's lists), or false.
bool ring_target(const uint8_t* ring, const RingRef* file, const RingRef* data, HANDLE* h, uint8_t** addr) {
    __try {
        if (file->kind == 0) {
            *h = reinterpret_cast<HANDLE>(file->u.raw);
        } else {
            const HANDLE* handles = *reinterpret_cast<HANDLE* const*>(ring + g_rl.handles);
            const uint32_t hn = *reinterpret_cast<const uint32_t*>(ring + g_rl.handle_n);
            if (!handles || file->u.reg.index >= hn || hn > 4096) return false;
            *h = handles[file->u.reg.index];
        }
        if (data->kind == 0) {
            *addr = reinterpret_cast<uint8_t*>(data->u.raw);
        } else {
            const uint8_t* bufs = *reinterpret_cast<uint8_t* const*>(ring + g_rl.buffers);  // IORING_BUFFER_INFO: 16 bytes
            const uint32_t bn = *reinterpret_cast<const uint32_t*>(ring + g_rl.buffer_n);
            if (!bufs || data->u.reg.index >= bn || bn > 65536) return false;
            uint8_t* const base = *reinterpret_cast<uint8_t* const*>(bufs + static_cast<size_t>(data->u.reg.index) * 16);
            *addr = base ? base + data->u.reg.offset : nullptr;
        }
        return *h && *h != INVALID_HANDLE_VALUE && *addr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
int32_t ring_build_detour(void* hr, const RingRef* file, const RingRef* data, uint32_t bytes, uint64_t offset, uint64_t user,
                          uint32_t flags) {
    const bool watch = g_donor_state.load(std::memory_order_relaxed) == 1 || g_tex_ready.load(std::memory_order_relaxed);
    uint8_t* const ring = watch ? ring_of(hr) : nullptr;
    HANDLE h = nullptr;
    uint8_t* buf = nullptr;
    if (ring && file && data && ring_target(ring, file, data, &h, &buf)) {
        Pending p{nullptr, buf, offset, bytes, {}, {}, 0};
        p.n = regions_of(h, offset, bytes, p.d, p.who);
        if (p.n > 0) {
            uint64_t real = offset;
            if (offset >= kVirtualBase) {  // a place of FlameKit's own: the file's start is read (a real place), the bytes are FlameKit's
                real = (offset - kVirtualBase) & 0x0fffffffull;
                const uint32_t n = g_virtual_reads.fetch_add(1);
                if (n < 6) say(fklog::kInfo, "new textures: the game reads FlameKit's new texture data through IoRing (enshrouded_%03u.dat 0x%llx, %u bytes)",
                               p.d[0]->file, static_cast<unsigned long long>(offset), bytes);
            }
            {
                std::lock_guard<std::mutex> l(g_ring_mx);
                g_ring_pending[user].push_back(p);
                ring_pending_count();
            }
            const uint32_t n = g_ring_reads.fetch_add(1);
            if (n < 4) say(fklog::kInfo, "IoRing: a read of FlameKit's pictures (%u bytes): FlameKit's bytes go in when it is finished", bytes);
            const int32_t r = g_ring_build(hr, file, data, bytes, real, user, flags);
            if (r < 0) {  // refused: it never finishes, nothing waits for it
                std::lock_guard<std::mutex> l(g_ring_mx);
                const auto it = g_ring_pending.find(user);
                if (it != g_ring_pending.end() && !it->second.empty()) {
                    it->second.pop_back();
                    if (it->second.empty()) g_ring_pending.erase(it);
                }
                ring_pending_count();
            }
            return r;
        }
    }
    return g_ring_build(hr, file, data, bytes, offset, user, flags);
}
// The ring object's API table and HIORING (false: the reads failed).
bool ring_fields(const uint8_t* ring, void*** table, void** h) {
    __try {
        *table = *reinterpret_cast<void** const*>(ring + g_rl.table);
        *h = *reinterpret_cast<void* const*>(ring + g_rl.hioring);
        return *table && *h;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// Takes in a ring object, once: FlameKit's read and pop go into its API table (the game calls both through the table).
void ring_found(uint8_t* ring) {
    if (!ring) return;
    const int known = g_ring_n.load(std::memory_order_acquire);
    for (int i = 0; i < known; ++i)
        if (g_rings[i] == ring) return;
    std::lock_guard<std::mutex> l(g_ring_mx);
    const int n = g_ring_n.load();
    for (int i = 0; i < n; ++i)
        if (g_rings[i] == ring) return;
    if (n >= kRings) return;
    void** table = nullptr;
    void* h = nullptr;
    if (!ring_fields(ring, &table, &h)) return;
    void** const read_slot = reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(table) + g_rl.read);
    void** const pop_slot = reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(table) + g_rl.pop);
    void* const read_was = *read_slot;
    void* const pop_was = *pop_slot;
    const bool read_ours = read_was == reinterpret_cast<void*>(&ring_build_detour), pop_ours = pop_was == reinterpret_cast<void*>(&ring_pop_detour);
    if (!read_ours && !g_ring_build) g_ring_build = reinterpret_cast<RingBuildReadFn>(read_was);
    if (!pop_ours && !g_ring_pop) g_ring_pop = reinterpret_cast<RingPopFn>(pop_was);
    if ((!read_ours && reinterpret_cast<void*>(g_ring_build) != read_was) || (!pop_ours && reinterpret_cast<void*>(g_ring_pop) != pop_was) ||
        !g_ring_build || !g_ring_pop) {
        say(fklog::kWarn, "IoRing: a queue's IoRing functions are not the others' (%p, %p): its reads keep the file's bytes", read_was, pop_was);
        return;
    }
    // the ring is listed before its table is changed: a read through FlameKit's function finds it
    g_rings[n] = ring;
    g_ring_h[n] = h;
    g_ring_n.store(n + 1, std::memory_order_release);
    *pop_slot = reinterpret_cast<void*>(&ring_pop_detour);
    *read_slot = reinterpret_cast<void*>(&ring_build_detour);
    say(fklog::kInfo, "IoRing: this game reads its files with IoRing (Windows 11): queue %d's reads and finished reads go through FlameKit now",
        n + 1);
}
// The ring object a system names (+0x78), or nullptr.
uint8_t* ring_of_system(const uint8_t* sys) {
    __try {
        return sys ? *reinterpret_cast<uint8_t* const*>(sys + g_rl.sys_ring) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}
void* ring_submit_detour(void* sys, void* b, void* c, void* d) {
    ring_found(ring_of_system(static_cast<uint8_t*>(sys)));
    return g_ring_submit(sys, b, c, d);
}
void* ring_submit2_detour(void* sys, void* b, void* c, void* d) {
    ring_found(ring_of_system(static_cast<uint8_t*>(sys)));
    return g_ring_submit2(sys, b, c, d);
}
// kIoRingRead (out, ring object, file index, buffer index, buffer offset, bytes, file offset, user data): its ring object;
// everything is passed on as it came (the read itself goes through the table's read, ring_build_detour).
using RingReadFn = void* (*)(void* out, void* ring, uint64_t file, uint64_t buf, uint64_t buf_off, uint64_t bytes, uint64_t offset, uint64_t user);
RingReadFn g_ring_read_fn = nullptr;
void* ring_read_fn_detour(void* out, void* ring, uint64_t file, uint64_t buf, uint64_t buf_off, uint64_t bytes, uint64_t offset, uint64_t user) {
    ring_found(static_cast<uint8_t*>(ring));
    return g_ring_read_fn(out, ring, file, buf, buf_off, bytes, offset, user);
}
// kIoRingPop (out, finished read, ring object): the queue's thread calls it all the time: its ring object.
RingFindFn g_ring_pop_fn = nullptr;
void* ring_pop_fn_detour(void* out, void* done, void* ring, void* d) {
    ring_found(static_cast<uint8_t*>(ring));
    return g_ring_pop_fn(out, done, ring, d);
}
bool hook_ring_reads() {
    if (!sig::ok(sig::kIoRingRead) || !sig::ok(sig::kIoRingFiles) || !sig::ok(sig::kIoRingPop) || !sig::ok(sig::kIoRingSubmit) ||
        !sig::ok(sig::kIoRingSubmit2))
        return false;
    g_rl.hioring = static_cast<int>(sig::cap(sig::kIoRingRead, 0));
    g_rl.table = static_cast<int>(sig::cap(sig::kIoRingRead, 1));
    g_rl.read = static_cast<int>(sig::cap(sig::kIoRingRead, 2));
    g_rl.handles = static_cast<int>(sig::cap(sig::kIoRingFiles, 1));
    g_rl.handle_n = static_cast<int>(sig::cap(sig::kIoRingFiles, 2));
    g_rl.buffers = static_cast<int>(sig::cap(sig::kIoRingFiles, 4));
    g_rl.buffer_n = static_cast<int>(sig::cap(sig::kIoRingFiles, 5));
    g_rl.pop = static_cast<int>(sig::cap(sig::kIoRingPop, 2));
    g_rl.sys_ring = static_cast<int>(sig::cap(sig::kIoRingSubmit, 0));
    // the places agree on the ring object's fields (the API table, the HIORING)
    if (sig::cap(sig::kIoRingPop, 0) != g_rl.table || sig::cap(sig::kIoRingPop, 1) != g_rl.hioring) return false;
    const bool a = sig::hook(sig::kIoRingSubmit, reinterpret_cast<void*>(&ring_submit_detour), reinterpret_cast<void**>(&g_ring_submit));
    const bool b = sig::hook(sig::kIoRingSubmit2, reinterpret_cast<void*>(&ring_submit2_detour), reinterpret_cast<void**>(&g_ring_submit2));
    const bool c = sig::hook(sig::kIoRingRead, reinterpret_cast<void*>(&ring_read_fn_detour), reinterpret_cast<void**>(&g_ring_read_fn));
    const bool d = sig::hook(sig::kIoRingPop, reinterpret_cast<void*>(&ring_pop_fn_detour), reinterpret_cast<void**>(&g_ring_pop_fn));
    say(fklog::kInfo, "hooks (this game): IoRing queues found through: read batch %s, read batch 2 %s, single read %s, finished reads %s",
        a ? "on" : "OFF", b ? "on" : "OFF", c ? "on" : "OFF", d ? "on" : "OFF");
    return a || b || c || d;
}

// Replaces the game exe's import of kernel32's `name` with `fn`; the previous one goes to *old.
bool hook_import(const char* name, void* fn, void** old) {
    auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;
    for (auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
        if (_stricmp(reinterpret_cast<const char*>(base + d->Name), "KERNEL32.dll") != 0) continue;
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + d->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)) continue;
            auto* ibn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(ibn->Name), name) != 0) continue;
            DWORD prot;
            if (!VirtualProtect(&slots->u1.Function, 8, PAGE_READWRITE, &prot)) return false;
            *old = reinterpret_cast<void*>(slots->u1.Function);
            slots->u1.Function = reinterpret_cast<ULONGLONG>(fn);
            VirtualProtect(&slots->u1.Function, 8, prot, &prot);
            return true;
        }
    }
    return false;
}

// ---- the game's data files (enshrouded.kfc: where every resource and picture is; see item_icons.hpp) ----
struct Kfc {
    std::wstring dir_path;
    std::vector<uint8_t> dir, unpacked;
    size_t res_keys = 0, res_values = 0, res_count = 0, con_keys = 0, con_values = 0, con_count = 0;
    struct Chunk {
        uint32_t offset, size, compressed, start, bytes;
    };
    std::vector<Chunk> chunks;
    int unpacked_index = -1;
    static uint32_t u32(const uint8_t* p) {
        uint32_t v;
        std::memcpy(&v, p, 4);
        return v;
    }
    FILE* open(const wchar_t* name) { return _wfsopen((dir_path + name).c_str(), L"rb", _SH_DENYNO); }
    std::wstring base = L"enshrouded";  // enshrouded_server on a dedicated server
    bool load() {
        FILE* f = open((base + L".kfc").c_str());
        if (!f) return false;
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (size >= 256 && size <= (1L << 30)) {
            dir.resize(static_cast<size_t>(size));
            if (fread(dir.data(), 1, dir.size(), f) != dir.size()) dir.clear();
        }
        fclose(f);
        if (dir.empty() || u32(&dir[0]) != 0x3443464B) return false;
        auto place = [&](int i, size_t& at, size_t& count) {
            const size_t field = 16 + static_cast<size_t>(i) * 8;
            at = field + u32(&dir[field]);
            count = u32(&dir[field + 4]);
        };
        size_t n2, chunk_at, chunk_count;
        place(7, con_keys, con_count);
        place(8, con_values, n2);
        if (n2 != con_count || con_keys + con_count * 16 > dir.size() || con_values + con_count * 16 > dir.size()) return false;
        place(10, res_keys, res_count);
        place(11, res_values, n2);
        if (n2 != res_count || res_keys + res_count * 32 > dir.size() || res_values + res_count * 8 > dir.size()) return false;
        place(15, chunk_at, chunk_count);
        if (chunk_count == 0 || chunk_count > 4096 || chunk_at + chunk_count * 20 > dir.size()) return false;
        for (size_t i = 0; i < chunk_count; ++i) {
            const uint8_t* p = &dir[chunk_at + i * 20];
            const Chunk c{u32(p), u32(p + 4), u32(p + 8), u32(p + 12), u32(p + 16)};
            if (c.bytes > (64u << 20) || c.compressed > (64u << 20)) return false;
            chunks.push_back(c);
        }
        return true;
    }
    bool unpack(size_t c) {
        if (unpacked_index == static_cast<int>(c)) return true;
        unpacked_index = -1;
        const Chunk& ch = chunks[c];
        FILE* f = open((base + L".kfc_resources").c_str());
        if (!f) return false;
        std::vector<uint8_t> packed(ch.compressed);
        const bool read = _fseeki64(f, ch.offset, SEEK_SET) == 0 && fread(packed.data(), 1, packed.size(), f) == packed.size();
        fclose(f);
        if (!read) return false;
        unpacked.resize(ch.bytes);
        const size_t got = ZSTD_decompress(unpacked.data(), unpacked.size(), packed.data(), packed.size());
        if (ZSTD_isError(got) || got != ch.bytes) return false;
        unpacked_index = static_cast<int>(c);
        return true;
    }
    bool resource_at(size_t i, std::vector<uint8_t>& out) {
        const uint32_t at = u32(&dir[res_values + i * 8]), bytes = u32(&dir[res_values + i * 8 + 4]);
        if (bytes == 0 || bytes > (16u << 20)) return false;
        out.clear();
        for (size_t c = 0; c < chunks.size() && out.size() < bytes; ++c) {
            const Chunk& ch = chunks[c];
            const uint64_t lo = std::max<uint64_t>(at, ch.start), hi = std::min<uint64_t>(static_cast<uint64_t>(at) + bytes, static_cast<uint64_t>(ch.start) + ch.bytes);
            if (lo >= hi) continue;
            if (!unpack(c)) return false;
            out.insert(out.end(), unpacked.begin() + static_cast<std::ptrdiff_t>(lo - ch.start), unpacked.begin() + static_cast<std::ptrdiff_t>(hi - ch.start));
        }
        return out.size() == bytes;
    }
    const uint8_t* key(size_t i) const { return &dir[res_keys + i * 32]; }
};

struct GuidLess {
    bool operator()(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) const { return a < b; }
};

// (2026-11-30 18:05, owner 17:57 "move everything NO BORROWED GRAPHIC SLOTS NO BORROW ICON SLOTS NOTHING") FlameKit's
// icons are its own: each gets its own UI texture key (a GUID of its own), its own UiTextureResource (56 B: content
// reference +0 {key, category, bundle, sort key}, debugName +0x20, size +0x28, type +0x30, format +0x31, levels +0x32,
// tiled +0x33: a game icon's record of the same size as the pattern, with FlameKit's content key and no name) and its own
// content entry (new textures, a place past 3 GB in enshrouded_000.dat with the icon's bytes). The game's UI texture
// list gets the key when it is first asked for (ensure_icon_entry). Until then a block shows its source's icon.
// (Before 18:05 the icons were put into the icon slots of items the game no longer lists: the owner does not want that.)
uint8_t g_icon_res[kDonorCount][56];
std::atomic<uint32_t> g_icon_virtual_next{0};
void find_donor() {
    wchar_t exe[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring d(exe, n);
    Kfc k;
    k.dir_path = d.substr(0, d.find_last_of(L"\\/") + 1);
    if (!k.load()) {
        g_donor_state = 2;
        say(fklog::kWarn, "icon: the game's data index could not be read: the blocks show their sources' icons");
        return;
    }
    // a game icon record of each size, as the pattern (BC7 sRGB 0x91, 10 levels at 512, 9 at 256), and every UI texture
    // key the game has (FlameKit's must be new)
    std::vector<uint8_t> rec, pat512, pat256;
    std::unordered_set<std::string> keys;
    for (size_t i = 0; i < k.res_count; ++i) {
        if (Kfc::u32(k.key(i) + 16) != kTypeUiTexture) continue;
        keys.insert(std::string(reinterpret_cast<const char*>(k.key(i)), 16));
        if (Kfc::u32(k.key(i) + 20) != 0 || (!pat512.empty() && !pat256.empty())) continue;
        if (!k.resource_at(i, rec) || rec.size() < 0x34 || rec[0x31] != 0x91) continue;  // (on disk 52 B or more)
        rec.resize(56, 0);
        const uint32_t w = Kfc::u32(&rec[0x28]), h = Kfc::u32(&rec[0x2c]);
        if (w == 512 && h == 512 && rec[0x32] == 10 && pat512.empty()) pat512 = rec;
        if (w == 256 && h == 256 && rec[0x32] == 9 && pat256.empty()) pat256 = rec;
    }
    if (pat256.empty()) {
        g_donor_state = 2;
        say(fklog::kWarn, "icon: no game icon record to follow: the blocks show their sources' icons");
        return;
    }
    int made = 0;
    std::vector<NewContent> add;
    for (int bi = 0; bi < kDonorCount; ++bi) {
        if (donor_icon(bi) < 0 || (bi >= kShapeDonor && bi < kBigDonor && !kShapeCopies)) continue;
        const char* const name = donor_name(bi);
        const IconData& ic = kIcons[donor_icon(bi)];
        const bool big = ic.b512 && !pat512.empty();
        const size_t bytes = big ? ic.n512 : ic.n256;
        // its own GUID and content key, from its name (FNV-1a, four ways); never one the game has
        uint8_t g[16], ck[16];
        for (uint32_t salt = 0;; ++salt) {
            for (int w = 0; w < 4; ++w) {
                char tmp[160];
                const int len = snprintf(tmp, sizeof tmp, "FlameKit icon %s %d %u", name, w, salt);
                const uint32_t h = fnv(reinterpret_cast<const uint8_t*>(tmp), static_cast<size_t>(len));
                std::memcpy(g + w * 4, &h, 4);
                const uint32_t h2 = fnv(reinterpret_cast<const uint8_t*>(tmp), static_cast<size_t>(len)) * 0x9E3779B1u + 0x7F4A7C15u * (w + 1);
                std::memcpy(ck + w * 4, &h2, 4);
            }
            if (!keys.count(std::string(reinterpret_cast<const char*>(g), 16))) break;
        }
        const uint32_t sz = static_cast<uint32_t>(bytes);
        std::memcpy(ck, &sz, 4);  // a content key starts with the content's size
        uint8_t* r = g_icon_res[bi];
        std::memcpy(r, big ? pat512.data() : pat256.data(), 56);
        std::memcpy(r, ck, 16);
        std::memset(r + 0x20, 0, 8);  // no name
        Donor& dn = g_donors[bi];
        std::memcpy(dn.guid, g, 16);
        dn.file = 0;
        dn.offset = kVirtualBase + kVirtualIcons + static_cast<uint64_t>(g_icon_virtual_next.fetch_add(1)) * 0x80000ull;
        dn.bytes = big ? ic.b512 : ic.b256;
        dn.size = bytes;
        NewContent c{};
        std::memcpy(c.key, ck, 16);
        c.location = dn.offset;  // file 0
        add.push_back(c);
        ++made;
    }
    {
        std::lock_guard<std::mutex> l(g_ct_mx);
        g_new_contents.insert(g_new_contents.end(), add.begin(), add.end());
    }
    g_ct_version.fetch_add(1);
    g_donor_state = made ? 1 : 2;
    say(made ? fklog::kInfo : fklog::kWarn, "icon: %d icons of FlameKit's own (own keys, own texture entries, nothing borrowed)", made);
}

// The game's UI texture list (the manager +0x3548: a map {bits +8, capacity +0x10, keys +0x28 (32 B), values +0x40 (an
// entry index), count +0x54}; entries +0x3538, 80 B: resource handle +0x2c, its data {pointer, size, flags} +0x30).
// It is filled once from the game's own keys (0x140a56180): find_slot(map, key) (0x140189020), then a new entry
// (0x140a423b0, from a pool with 128 spare). FlameKit's icon keys go in the same way, their entry's data given at once
// (the manager then never resolves a resource for them: 0x140a562e0 uses +0x30 when it is set).
using FindSlotFn = uint64_t (*)(void* map, const void* key);
using NewEntryFn = uint32_t (*)(void* mgr);
FindSlotFn g_find_slot = nullptr;
NewEntryFn g_new_entry = nullptr;
void* g_icons_mgr = nullptr;
bool g_icon_in[kDonorCount] = {};
uint32_t g_icon_entry[kDonorCount] = {}, g_icon_alias[kDonorCount] = {};  // their entries in the list (alias ~0u: none)
std::mutex g_icon_mx;
bool ensure_icon_entry(void* mgr, int bi, const uint8_t* key32) {
    std::lock_guard<std::mutex> l(g_icon_mx);
    if (mgr != g_icons_mgr) {  // (a new manager: nothing of FlameKit's in it yet)
        g_icons_mgr = mgr;
        std::memset(g_icon_in, 0, sizeof g_icon_in);
    }
    if (g_icon_in[bi]) return true;
    if (!g_find_slot || !g_new_entry) return false;
    if (!E.icons) return false;
    uint8_t* m = static_cast<uint8_t*>(mgr);
    if (*reinterpret_cast<uint8_t*>(m + E.ui_icons_state) != 1) return false;  // its own keys not in yet
    uint8_t* map = m + E.ui_icons;
    // one key: {guid, the request's type and +0x14}, its entry given FlameKit's icon record
    auto put = [&](const uint8_t* guid, uint32_t* entry) -> bool {
        alignas(16) uint8_t k[32] = {};
        std::memcpy(k, key32, 24);
        std::memcpy(k, guid, 16);
        const uint64_t cap = *reinterpret_cast<uint64_t*>(map + E.km_cap);
        const uint64_t slot = g_find_slot(map, k);
        if (slot >= cap) return false;
        uint64_t* bits = *reinterpret_cast<uint64_t**>(map + E.km_bits);
        uint8_t* keys = *reinterpret_cast<uint8_t**>(map + E.km_keys);
        uint32_t* vals = *reinterpret_cast<uint32_t**>(map + E.km_vals);
        if (!((bits[slot >> 6] >> (slot & 63)) & 1)) {
            bits[slot >> 6] |= 1ull << (slot & 63);
            ++*reinterpret_cast<uint32_t*>(map + E.km_count);
            std::memcpy(keys + slot * 32, k, 32);
            vals[slot] = g_new_entry(mgr);
        }
        uint8_t* e = *reinterpret_cast<uint8_t**>(m + E.ui_icon_entries) + static_cast<size_t>(vals[slot]) * 80;
        *reinterpret_cast<const uint8_t**>(e + 0x30) = g_icon_res[bi];
        *reinterpret_cast<uint32_t*>(e + 0x38) = 56;
        *reinterpret_cast<uint32_t*>(e + 0x3c) = 0;
        *entry = vals[slot];
        return true;
    };
    uint32_t entry = 0, alias = 0;
    if (!put(g_donors[bi].guid, &entry)) {
        say(fklog::kWarn, "icon: the game's UI texture list has no room: %s shows its source's icon", donor_name(bi));
        return false;
    }
    // (owner 2026-11-30 20:43 "the icons for the bag item tiles are all missing for the FlameKit materials") a block's
    // icon also under the block item's own GUID: a lookup that does not come through tex_detour finds it too
    const bool aliased = bi < kBlockCount && put(kBlocks[bi].g, &alias);
    g_icon_entry[bi] = entry;
    g_icon_alias[bi] = aliased ? alias : ~0u;
    g_icon_in[bi] = true;
    if (aliased)
        say(fklog::kInfo, "icon: %s's own icon is in the game's UI texture list (entries %u, %u under the item's GUID)", donor_name(bi), entry, alias);
    else
        say(fklog::kInfo, "icon: %s's own icon is in the game's UI texture list (entry %u)", donor_name(bi), entry);
    return true;
}
// (owner 2026-11-30 20:43 "the icons for the bag item tiles are all missing for the FlameKit materials"; 21:02 "make the
// fix") Until 21:02 an icon went into the game's UI texture list only when something first asked tex_detour for it:
// the 20:17 run never had the rocks asked for (the bag showed nothing), the 20:54 run had a menu ask for all of them at
// 20:56:46 (the bag showed them). Now all of FlameKit's icons go in at the first UI texture lookup once the game's own
// keys are in (+0x36c0), for each list (manager) the game makes.
// If the game makes its entries anew (their array at +0x3538 changes: the list was emptied or moved), they go in again.
std::atomic<void*> g_all_icons_mgr{nullptr}, g_all_icons_entries{nullptr};
// (owner 2026-12-02 20:37 "the Amethyst Block tile icon is missing in the action bar. Ice block and the other new ones
// are missing as well. missing in the build tool as well"; the OPEN intermittent icon miss since 11-30) An icon's entry
// was given FlameKit's icon record once (+0x30, ensure_icon_entry) and never looked at again. If the game later empties
// an entry's data (when it lets a UI texture go), it resolves the entry by its GUID, which only FlameKit knows: the tile
// stays empty for the rest of the run. So every 250 ms (on the UI texture lookups) each of FlameKit's entries is checked
// and given its record again; the first changes are logged with the entry's bytes (what the game did to it).
std::atomic<uint64_t> g_icons_checked_at{0};
std::atomic<int> g_icons_fixed{0};
void verify_icons(uint8_t* m) {
    const uint64_t now = GetTickCount64();
    uint64_t was = g_icons_checked_at.load(std::memory_order_relaxed);
    if (now - was < 250 || !g_icons_checked_at.compare_exchange_strong(was, now)) return;
    std::lock_guard<std::mutex> l(g_icon_mx);
    if (m != g_icons_mgr) return;
    uint8_t* const ents = *reinterpret_cast<uint8_t**>(m + E.ui_icon_entries);
    if (!ents || ents != g_all_icons_entries.load()) return;  // (made anew or moved: ensure_all_icons puts them in again)
    for (int bi = 0; bi < kDonorCount; ++bi) {
        if (!g_icon_in[bi]) continue;
        for (int which = 0; which < 2; ++which) {
            const uint32_t idx = which ? g_icon_alias[bi] : g_icon_entry[bi];
            if (idx == ~0u) continue;
            uint8_t* e = ents + static_cast<size_t>(idx) * 80;
            const bool same = *reinterpret_cast<const uint8_t* const*>(e + 0x30) == g_icon_res[bi] && *reinterpret_cast<uint32_t*>(e + 0x38) == 56;
            static std::atomic<int> base{0};  // a healthy entry once a minute (up to 10), to compare with a changed one
            static std::atomic<uint64_t> base_at{0};
            if (same && which == 0 && bi < kBlockCount && kBlocks[bi].icon >= 0 && now - base_at.load() >= 60000 && base.load() < 10) {
                base_at = now;
                char hex[80 * 3 + 1];
                for (int i = 0; i < 80; ++i) snprintf(hex + i * 3, 4, "%02x ", e[i]);
                say(fklog::kInfo, "icon: check %d: %s's entry %u as the game holds it: %s", base.fetch_add(1) + 1, donor_name(bi), idx, hex);
            }
            if (same) continue;
            const int n = g_icons_fixed.fetch_add(1);
            if (n < 8) {
                char hex[80 * 3 + 1];
                for (int i = 0; i < 80; ++i) snprintf(hex + i * 3, 4, "%02x ", e[i]);
                say(fklog::kWarn, "icon: %s's entry %u%s was changed by the game (fix %d): given FlameKit's icon again; it was: %s", donor_name(bi), idx,
                    which ? " (under the item's GUID)" : "", n + 1, hex);
            }
            *reinterpret_cast<const uint8_t**>(e + 0x30) = g_icon_res[bi];
            *reinterpret_cast<uint32_t*>(e + 0x38) = 56;
            *reinterpret_cast<uint32_t*>(e + 0x3c) = 0;
        }
    }
}
void ensure_all_icons(void* mgr) {
    if (!mgr || !g_ok.load() || g_donor_state.load() != 1 || !g_find_slot || !g_new_entry || !E.icons) return;
    uint8_t* m = static_cast<uint8_t*>(mgr);
    void* const ents = *reinterpret_cast<void**>(m + E.ui_icon_entries);
    if (g_all_icons_mgr.load() == mgr && g_all_icons_entries.load() == ents) {
        verify_icons(m);
        return;
    }
    if (*reinterpret_cast<uint8_t*>(m + E.ui_icons_state) != 1 || !ents) return;
    const bool again = g_all_icons_mgr.load() == mgr;
    g_all_icons_mgr.store(mgr);
    g_all_icons_entries.store(ents);
    if (again) {
        std::lock_guard<std::mutex> l(g_icon_mx);
        std::memset(g_icon_in, 0, sizeof g_icon_in);
    }
    alignas(16) uint8_t k[32] = {};
    *reinterpret_cast<uint32_t*>(k + 16) = kTypeUiTexture;
    int n = 0;
    for (int bi = 0; bi < kDonorCount; ++bi) {
        if (!g_donors[bi].size) continue;
        if (bi < kBlockCount && kBlocks[bi].icon < 0) continue;
        if (ensure_icon_entry(mgr, bi, k)) ++n;
    }
    g_all_icons_entries.store(*reinterpret_cast<void**>(m + E.ui_icon_entries));  // (ours may have moved them)
    static std::atomic<int> logged{0};
    if (logged.fetch_add(1) < 12)
        say(fklog::kInfo, "icon: all %d of FlameKit's icons are in the game's UI texture list%s", n, again ? " (again: its entries were made anew or moved)" : "");
}
bool find_icon_list_functions() {
    // the game's own filling of the list (0x140a56180 in 1287369): its find_slot call and its new-entry call
    g_find_slot = reinterpret_cast<FindSlotFn>(sig::addr(sig::kIconFindSlot));
    g_new_entry = reinterpret_cast<NewEntryFn>(sig::addr(sig::kIconNewEntry));
    return g_find_slot && g_new_entry && E.icons;
}

// The source items' data sizes, from the game's data index (enshrouded.kfc / enshrouded_server.kfc): a record's size
// is the resource as the game holds it in memory.
// (2026-11-30 12:17-13:05) The Ice Block's look (material 213). Building materials are drawn from
// BuildingMaterialBlendingResource (one in the game, type 0xbea8708a): layerCount +0 (85: 128-212), renderingDataBlock +4
// {debugName, typeSignatureHash, data +0xc (392 B per material 128 + layer, room for all 128), patchPoints +0x14 (16 B:
// type +0 (0 texture, 1 texture feedback), offset +4, size +8, parameterIndex +0xc), textures +0x1c (96 B:
// RenderStreamedTexture: width, height, levels, format, content, mipTailContent, mipChainContentRanges +0x48 (Range32,
// 8 B), debugName +0x50, category +0x58), textureFeedbacks +0x24 (8 B: a list of texture indices)}. Its sets of 60 B per
// material: side, top, bottom, edge, edgeTop, noise (albedo +0xc, metallic +0x10, roughness +0x14, reflectance +0x18,
// normal +0x1c, height +0x20, ao +0x24, feedback +0x28). The ground's ice is in WorldMaterialBlending2Resource (type
// 0xdbfc162c, renderingTextureDataBlock +0x88): "PbrMaterial_env_coldheights_ice1_base_*" (owner's pick C).
// FlameKit's copy (build_ice_table): the game's table, then its patchPoints, textures and textureFeedbacks again with
// more at their ends (the copied textures' and feedbacks' own fields made to point where they pointed before), the ice
// textures (their ranges and names after them), material 213 = layer 85: the data of the unused "white" (134, a plain
// building material) and its 40 patch points, its textures the ice ones (metallic and reflectance: white's), one
// feedback for them; layerCount 86. The game is given the copy when it resolves the table (resolve_detour), so nothing
// in the game's own memory changes. Both tables are read from the data files at start (client only).
struct IceTex {
    bool ready = false;
    uint32_t src_at = 0, bld_at = 0;  // kBlocks[0]'s source item's place, and the building table's
    std::vector<uint8_t> bld, gnd;    // the two resources as in the files
};
IceTex g_ice;
constexpr uint32_t kTypeBuildingBlending = 0xbea8708au, kTypeGroundBlending = 0xdbfc162cu;
void read_ice_textures(Kfc& k) {
    bool got_b = false, got_g = false, got_s = false;
    for (size_t i = 0; i < k.res_count && !(got_b && got_g && got_s); ++i) {
        const uint8_t* key = k.key(i);
        const uint32_t type = Kfc::u32(key + 16), at = Kfc::u32(&k.dir[k.res_values + i * 8]);
        if (!got_b && type == kTypeBuildingBlending && Kfc::u32(key + 20) == 0) {
            got_b = k.resource_at(i, g_ice.bld);
            g_ice.bld_at = at;
        } else if (!got_g && type == kTypeGroundBlending && Kfc::u32(key + 20) == 0) {
            got_g = k.resource_at(i, g_ice.gnd);
        } else if (!got_s && type == kTypeItemInfo && Kfc::u32(key + 20) == 0 && std::memcmp(key, kBlocks[0].sg, 16) == 0) {
            g_ice.src_at = at;
            got_s = true;
        }
    }
    g_ice.ready = got_b && got_g && got_s;
    say(g_ice.ready ? fklog::kInfo : fklog::kWarn, "material 213: the building and ground drawing tables %s (%zu, %zu bytes)",
        g_ice.ready ? "read" : "NOT read: the Ice Block will not show right", g_ice.bld.size(), g_ice.gnd.size());
}
// The resource's rel field at `f` (an i32 offset from the field, then a u32 count) as an offset in `r`, or -1.
int64_t rel_at(const uint8_t* r, size_t size, size_t f, uint32_t* n = nullptr) {
    if (f + 8 > size) return -1;
    int32_t o;
    std::memcpy(&o, r + f, 4);
    if (n) std::memcpy(n, r + f + 4, 4);
    return o ? static_cast<int64_t>(f) + o : -1;
}
void set_rel_at(uint8_t* r, size_t f, size_t to, uint32_t n) {
    const int32_t o = static_cast<int32_t>(static_cast<int64_t>(to) - static_cast<int64_t>(f));
    std::memcpy(r + f, &o, 4);
    std::memcpy(r + f + 4, &n, 4);
}
// The index of the texture called `name` in the RenderDataBlock at `blk` (its textures), or -1.
int64_t tex_named(const uint8_t* r, size_t size, size_t blk, const std::string& name, size_t* at = nullptr) {
    uint32_t n = 0;
    const int64_t tp = rel_at(r, size, blk + LY.rdb_textures, &n);
    if (tp < 0 || tp + static_cast<int64_t>(n) * LY.tex_size > static_cast<int64_t>(size)) return -1;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t len = 0;
        const int64_t np = rel_at(r, size, tp + i * LY.tex_size + LY.tex_name, &len);
        if (np >= 0 && len == name.size() && np + len <= static_cast<int64_t>(size) && std::memcmp(r + np, name.data(), len) == 0) {
            if (at) *at = static_cast<size_t>(tp + i * LY.tex_size);
            return i;
        }
    }
    return -1;
}
uint8_t* build_ice_table(const uint8_t* b, size_t n, size_t* out_size) {
    // (2026-11-30 18:47, owner: "move them to the end") FlameKit's own materials are at the top (the game's own grow up
    // from 212, so it reaches them last): the Amethyst Block 254, the Amethyst Obsidian Block 253, the Ice Block 252.
    // (19:03 owner: the Ice Block on 255 had no texture and "the graphics are tweaking out", 254 and 253 fine: 255 is
    // the game's own marker, never a material. Ice moved to 252.) The table gets materials up to the highest (the ones
    // between are empty).
    // (2026-11-30 22:32, stage 2) the numbers are the ones picked at start: the game's highest, the Ice Block's
    // (2026-12-01) the RenderDataBlock and texture record fields by name (LY); the per-material shader data inside the
    // block (its 60 B faces, kOwnField) is not in the type data and stays as found in build 1287369
    if (!gl::ok(gl::kRender)) {
        say(fklog::kWarn, "new textures: the texture table's fields were not all found in the game's type data: no own textures");
        return nullptr;
    }
    const uint32_t ice_num = ice_material();
    if (!ice_num) {
        say(fklog::kWarn, "material 213: the Ice Block has no material number this time: FlameKit's drawing table not made");
        return nullptr;
    }
    const uint32_t kGameLayers = static_cast<uint32_t>(g_last_game) + 1 - 128, kLayer = ice_num - 128, kWhite = template_now(134) - 128;
    const uint8_t* g = g_ice.gnd.data();
    const size_t gs = g_ice.gnd.size();
    if (n != g_ice.bld.size() || std::memcmp(b, g_ice.bld.data(), n) != 0) {
        say(fklog::kWarn, "material 213: the game's building drawing table is not the one in the data files: kept");
        return nullptr;
    }
    // (2026-11-30 17:45; 17:55 owner "I DO NOT WANT YOU TO BORROW ANY EXISTING TEXTURE SLOTS": the Amethyst Block too)
    // materials with new textures (fk_textures.bin: 214 the Amethyst Block, 215 the Amethyst Obsidian Block): each a
    // layer after 213 (they must follow on), its template's data and patch points, a new texture record per texture it
    // has (emissive, albedo, roughness, normal, height, ao: the template's records with FlameKit's content keys and names;
    // a field FlameKit gives none of, and metallic and reflectance, keep the template's), one feedback for them
    std::vector<const OwnMaterial*> own;
    uint32_t top = kLayer;
    for (const OwnMaterial& m : g_own_materials)
        if (m.material > static_cast<uint32_t>(g_last_game) && m.material < 255 && m.material != ice_num) {
            own.push_back(&m);
            top = std::max(top, m.material - 128);
        }
    const uint32_t layers_new = std::max(top + 1, kGameLayers);
    uint32_t dn = 0, pn = 0, tn = 0, fn = 0;
    const int64_t dp = rel_at(b, n, LY.blend_block + LY.rdb_data, &dn), pp = rel_at(b, n, LY.blend_block + LY.rdb_patches, &pn), tp = rel_at(b, n, LY.blend_block + LY.rdb_textures, &tn),
                  fp = rel_at(b, n, LY.blend_block + LY.rdb_feedbacks, &fn);
    const uint32_t layers = *reinterpret_cast<const uint32_t*>(b);
    if (dp < 0 || pp < 0 || tp < 0 || fp < 0 || layers != kGameLayers || dn < layers_new * 392) {
        say(fklog::kWarn, "material 213: the building drawing table is not laid out as expected (%u materials, data %u B): kept", layers, dn);
        return nullptr;
    }
    // the ice textures in the ground table, and the white material's metallic and reflectance
    const char* const kField[] = {"albedo", "roughness", "normal", "height", "ao"};
    const std::string ice = "PbrMaterial_env_coldheights_ice1_base_", white = "Building__DEPRECATED_building_material_white_baseSide_";
    size_t tg[5];
    uint32_t extra = 0;  // bytes of the ice textures' ranges and names
    for (int f = 0; f < 5; ++f) {
        if (tex_named(g, gs, LY.ground_tex_block, ice + kField[f], &tg[f]) < 0) {
            say(fklog::kWarn, "material 213: the ice texture %s%s was not found", ice.c_str(), kField[f]);
            return nullptr;
        }
        uint32_t m = 0, l = 0;
        rel_at(g, gs, tg[f] + LY.tex_ranges, &m);
        rel_at(g, gs, tg[f] + LY.tex_name, &l);
        extra += m * 8 + l + 1 + 16;
    }
    const int64_t metal = tex_named(b, n, 4, white + "metallic"), refl = tex_named(b, n, 4, white + "reflectance");
    if (metal < 0 || refl < 0) {
        say(fklog::kWarn, "material 213: the white material's textures were not found");
        return nullptr;
    }
    // the patch points of a material (by its layer)
    auto points_of = [&](uint32_t layer) {
        std::vector<uint32_t> v;
        for (uint32_t i = 0; i < pn; ++i) {
            uint32_t off;
            std::memcpy(&off, b + pp + i * 16 + 4, 4);
            if (off >= layer * 392 && off < (layer + 1) * 392) v.push_back(i);
        }
        return v;
    };
    const std::vector<uint32_t> wp = points_of(kWhite);
    if (wp.empty() || wp.size() > 64) return nullptr;
    // the own materials' templates: their patch points and, per set and field, the texture each draws (sets of 60 B:
    // side, top, bottom, edge, edgeTop, noise; fields 0 emissive, 0xc albedo, 0x14 roughness, 0x1c normal, 0x20 height,
    // 0x24 ao, 0x10 metallic, 0x18 reflectance: OwnMaterial's order)
    static const uint32_t kOwnField[kOwnFields] = {0x00, 0x0c, 0x14, 0x1c, 0x20, 0x24, 0x10, 0x18};
    static const char* const kOwnName[kOwnFields] = {"emissive", "albedo", "roughness", "normal", "height", "ao", "metallic", "reflectance"};
    static const char* const kSetName[kOwnSets] = {"side", "top", "bottom", "edge", "edgeTop", "noise"};
    constexpr uint8_t kBc4 = 139;  // (the format of the templates' roughness, height and ao: BC4, what encode.py writes)
    auto field_of = [](uint32_t fo) {  // a set's byte offset -> the field's index, or -1
        for (int k = 0; k < kOwnFields; ++k)
            if (fo % 60 == kOwnField[k]) return k;
        return -1;
    };
    struct OwnPlan {
        std::vector<uint32_t> pts;
        uint32_t tex[kOwnSets][kOwnFields];  // the template's texture there (0xffffffff: it has none)
        bool use[kOwnSets][kOwnFields];      // FlameKit's own texture there (else the template's)
        std::vector<uint32_t> chains;        // FlameKit's textures it draws (their chain content), one new record each
        std::vector<uint32_t> tails;         // and their tails
        std::vector<uint32_t> from;          // the template's record each is made from (its format and settings)
        std::vector<std::string> names;      // "<set>_<field>" of the first place each is drawn
        uint32_t first;                      // the index of its first new record
        // its texture feedback lists (which textures the game streams in for it): copies of the template's, FlameKit's
        // records in the places of the template textures they replace. (2026-12-05 18:22 crash: one list of every
        // texture it draws; the game takes at most 8 per list, 0x1400bdca6 "SmallDynamicArray is out of elements")
        std::vector<uint32_t> fb_src;                         // the template's lists it uses
        std::vector<std::pair<uint32_t, uint32_t>> remap;     // template texture -> FlameKit's record
        uint32_t fb_first;                                    // the index of its first copied list
        // (2026-12-05, owner 19:11 "give it a light gentle green backlit glow") a glow map in a set whose template set has
        // none (the Hardwood has no glow slot): FlameKit adds the slot (a patch point at the set's +0x00), puts the map
        // first in that set's feedback list (7 -> 8, as the glowing materials'), and sets its strength (+0x04, +0x08)
        bool add_em[kOwnSets];
        uint32_t set_fb[kOwnSets];  // the template's feedback list of each set (0xffffffff: none)
    };
    // a glow map's record to copy (its format, BC1 like FlameKit's): the first one in the game's table
    uint32_t emis_src = 0xffffffffu;
    for (uint32_t i = 0; i < pn && emis_src == 0xffffffffu; ++i) {
        uint32_t typ, off, idx;
        std::memcpy(&typ, b + pp + i * 16, 4);
        std::memcpy(&off, b + pp + i * 16 + 4, 4);
        std::memcpy(&idx, b + pp + i * 16 + 12, 4);
        if (typ == 0 && off % 392 < 60 * kOwnSets && off % 392 % 60 == 0 && idx < tn && b[tp + static_cast<size_t>(idx) * LY.tex_size + 5] == 132)
            emis_src = idx;
    }
    std::vector<OwnPlan> plan;
    size_t own_points = 0, own_tex = 0, own_fb = 0, own_fb_entries = 0;
    for (const OwnMaterial* m : own) {
        OwnPlan op{};
        const uint32_t tl = m->tmpl - 128;
        op.pts = points_of(tl);
        bool found[kOwnSets][kOwnFields] = {};
        for (uint32_t i : op.pts) {
            uint32_t off, idx;
            std::memcpy(&off, b + pp + i * 16 + 4, 4);
            std::memcpy(&idx, b + pp + i * 16 + 12, 4);
            const uint32_t fo = off - tl * 392;
            const int k = field_of(fo);
            if (b[pp + i * 16] != 0 || fo >= 60 * kOwnSets || k < 0) continue;
            op.tex[fo / 60][k] = idx;
            found[fo / 60][k] = true;
        }
        // FlameKit's map goes where the template draws that map in that set; a set or map the template has not (the unused
        // white material 134 has no noise set: 2026-12-05 18:17 "has not the textures expected" stopped every FlameKit
        // texture) is nowhere drawn, so left out; nothing at all to draw it in is the error
        bool all = !op.pts.empty() && op.pts.size() <= 64;
        int placed = 0, left = 0;
        for (int s = 0; s < kOwnSets && all; ++s)
            for (int k = 0; k < kOwnFields && all; ++k) {
                const bool mine = m->content[s][k][0] != 0xffffffffu;
                // (a set the template has, its glow slot empty: FlameKit adds it; a set it has not stays out)
                const bool add = k == 0 && mine && !found[s][k] && found[s][1] && emis_src != 0xffffffffu;
                op.use[s][k] = mine && (found[s][k] || add);
                op.add_em[s] = op.add_em[s] || add;
                placed += op.use[s][k];
                left += mine && !found[s][k] && !add;
                all = !found[s][k] || op.tex[s][k] < tn;
                if (!found[s][k]) op.tex[s][k] = add ? emis_src : 0xffffffffu;
            }
        if (!all || !placed) {
            say(fklog::kWarn, "material %u: its template %u has not the textures expected: not drawn", m->material, m->tmpl);
            return nullptr;
        }
        // its metallic and reflectance are drawn in the template's record's format: FlameKit's are BC4 (one channel);
        // a template with another format keeps its own
        for (int s = 0; s < kOwnSets; ++s)
            for (int k = 6; k < kOwnFields; ++k)
                if (op.use[s][k] && b[tp + static_cast<size_t>(op.tex[s][k]) * LY.tex_size + 5] != kBc4) {
                    say(fklog::kWarn, "material %u: its template's %s %s is format %u, not BC4: FlameKit's left out (the template's kept)",
                        m->material, kSetName[s], kOwnName[k], b[tp + static_cast<size_t>(op.tex[s][k]) * LY.tex_size + 5]);
                    op.use[s][k] = false;
                }
        // one new record per FlameKit texture it draws (a texture drawn in several sets, the same record)
        int sets_own = 0;
        for (int s = 0; s < kOwnSets; ++s) {
            bool any = false;
            for (int k = 0; k < kOwnFields; ++k) {
                if (!op.use[s][k]) continue;
                any = true;
                const uint32_t c = m->content[s][k][0];
                if (std::find(op.chains.begin(), op.chains.end(), c) != op.chains.end()) continue;
                op.chains.push_back(c);
                op.tails.push_back(m->content[s][k][1]);
                op.from.push_back(op.tex[s][k]);
                op.names.push_back(std::string(kSetName[s]) + "_" + kOwnName[k]);
            }
            sets_own += any;
        }
        op.first = static_cast<uint32_t>(tn + 5 + own_tex);
        own_tex += op.chains.size();
        // which template texture each new record replaces (for its feedback lists), and the lists it uses
        for (uint32_t i : op.pts) {
            uint32_t off, idx;
            std::memcpy(&off, b + pp + i * 16 + 4, 4);
            std::memcpy(&idx, b + pp + i * 16 + 12, 4);
            const uint32_t fo = off - tl * 392;
            if (b[pp + i * 16] == 1) {
                if (idx >= fn) {
                    say(fklog::kWarn, "material %u: its template's feedback list %u is not in the table: not drawn", m->material, idx);
                    return nullptr;
                }
                if (std::find(op.fb_src.begin(), op.fb_src.end(), idx) == op.fb_src.end()) op.fb_src.push_back(idx);
                if (fo < 60 * kOwnSets && fo % 60 == 0x28) op.set_fb[fo / 60] = idx + 1;  // (+1: 0 is none)
                continue;
            }
            const int k = field_of(fo);
            if (fo >= 60 * kOwnSets || k < 0 || !op.use[fo / 60][k]) continue;
            const uint32_t to = op.first + static_cast<uint32_t>(std::find(op.chains.begin(), op.chains.end(), m->content[fo / 60][k][0]) - op.chains.begin());
            bool have = false;
            for (const auto& r : op.remap) have = have || r.first == idx;
            if (!have) op.remap.emplace_back(idx, to);
        }
        op.fb_first = static_cast<uint32_t>(fn + 1 + own_fb);
        own_fb += op.fb_src.size();
        int added = 0;
        for (int s = 0; s < kOwnSets; ++s) {
            op.set_fb[s] = op.set_fb[s] ? op.set_fb[s] - 1 : 0xffffffffu;
            added += op.add_em[s];
        }
        for (uint32_t f : op.fb_src) {
            uint32_t c = 0;
            rel_at(b, n, fp + static_cast<size_t>(f) * 8, &c);
            bool glow = false;  // this list gets the added glow map first
            for (int s = 0; s < kOwnSets; ++s) glow = glow || (op.add_em[s] && op.set_fb[s] == f);
            if (c + glow > 8) {  // (the game's own limit: no list of the game's has more)
                say(fklog::kWarn, "material %u: its template's feedback list %u has %u textures (+%d): not drawn", m->material, f, c, glow);
                return nullptr;
            }
            own_fb_entries += c + glow;
        }
        if (added) say(fklog::kInfo, "material %u: a glow slot added in %d of its sets (its template %u has none there)", m->material, added, m->tmpl);
        own_points += op.pts.size() + added;
        say(fklog::kInfo, "material %u: %zu textures of its own in %d of its %d sets%s", m->material, op.chains.size(), sets_own, kOwnSets,
            left ? " (some maps in sets its template has not: left out)" : "");
        plan.push_back(std::move(op));
    }
    auto up = [](size_t v) { return (v + 15) & ~size_t(15); };
    const size_t at_p = up(n), at_t = up(at_p + (pn + wp.size() + own_points) * 16), at_f = up(at_t + (tn + 5 + own_tex) * LY.tex_size),
                 at_l = up(at_f + (fn + 1 + own_fb) * 8), at_x = up(at_l + (7 + own_fb_entries) * 4),
                 total = up(at_x + extra + own_tex * (64 + 128));
    uint8_t* nb = static_cast<uint8_t*>(alloc(total));
    if (!nb) return nullptr;
    std::memcpy(nb, b, n);
    // patchPoints: the game's, then material 213's (white's at its place: textures the ice ones, the feedback the new one)
    std::memcpy(nb + at_p, b + pp, pn * 16);
    for (size_t k = 0; k < wp.size(); ++k) {
        uint8_t* e = nb + at_p + (pn + k) * 16;
        std::memcpy(e, b + pp + wp[k] * 16, 16);
        uint32_t off, idx;
        std::memcpy(&off, e + 4, 4);
        off += (kLayer - kWhite) * 392;
        std::memcpy(e + 4, &off, 4);
        if (e[0] == 1) {
            idx = fn;
        } else {
            switch ((off - kLayer * 392) % 60) {
            case 0x0c: idx = tn + 0; break;
            case 0x14: idx = tn + 1; break;
            case 0x1c: idx = tn + 2; break;
            case 0x20: idx = tn + 3; break;
            case 0x24: idx = tn + 4; break;
            case 0x10: idx = static_cast<uint32_t>(metal); break;
            default: idx = static_cast<uint32_t>(refl); break;
            }
        }
        std::memcpy(e + 12, &idx, 4);
    }
    // the own materials': the template's, moved to their places; textures FlameKit's new ones where it has its own, the
    // feedbacks their copies of the template's
    size_t pk = pn + wp.size();
    for (size_t mi = 0; mi < own.size(); ++mi) {
        const OwnPlan& op = plan[mi];
        const uint32_t tl = own[mi]->tmpl - 128, layer = own[mi]->material - 128;
        for (uint32_t i : op.pts) {
            uint8_t* e = nb + at_p + (pk++) * 16;
            std::memcpy(e, b + pp + i * 16, 16);
            uint32_t off, idx;
            std::memcpy(&off, e + 4, 4);
            std::memcpy(&idx, e + 12, 4);
            const uint32_t fo = off - tl * 392;
            off = layer * 392 + fo;
            std::memcpy(e + 4, &off, 4);
            if (e[0] == 1) {
                idx = op.fb_first + static_cast<uint32_t>(std::find(op.fb_src.begin(), op.fb_src.end(), idx) - op.fb_src.begin());
            } else {
                const int k = field_of(fo);
                if (fo < 60 * kOwnSets && k >= 0 && op.use[fo / 60][k]) {
                    const uint32_t c = own[mi]->content[fo / 60][k][0];
                    idx = op.first + static_cast<uint32_t>(std::find(op.chains.begin(), op.chains.end(), c) - op.chains.begin());
                }
            }
            std::memcpy(e + 12, &idx, 4);
        }
        for (int st = 0; st < kOwnSets; ++st) {  // the added glow slots: {type 0 texture, offset, size 4, the record}
            if (!op.add_em[st]) continue;
            const uint32_t c = own[mi]->content[st][0][0];
            const uint32_t pt[4] = {0, layer * 392 + static_cast<uint32_t>(st) * 60, 4,
                                    op.first + static_cast<uint32_t>(std::find(op.chains.begin(), op.chains.end(), c) - op.chains.begin())};
            std::memcpy(nb + at_p + (pk++) * 16, pt, 16);
        }
    }
    set_rel_at(nb, LY.blend_block + LY.rdb_patches, at_p, static_cast<uint32_t>(pk));
    // textures: the game's (their ranges and names still where they were), then the five ice ones, then the own ones
    std::memcpy(nb + at_t, b + tp, tn * LY.tex_size);
    for (uint32_t i = 0; i < tn; ++i)
        for (size_t f : {size_t(LY.tex_ranges), size_t(LY.tex_name)}) {
            uint32_t c = 0;
            const int64_t to = rel_at(b, n, tp + i * LY.tex_size + f, &c);
            if (to >= 0) set_rel_at(nb, at_t + i * LY.tex_size + f, static_cast<size_t>(to), c);
        }
    size_t x = at_x;
    for (int f = 0; f < 5; ++f) {
        uint8_t* e = nb + at_t + (tn + f) * LY.tex_size;
        std::memcpy(e, g + tg[f], LY.tex_size);
        uint32_t m = 0, l = 0;
        const int64_t rg = rel_at(g, gs, tg[f] + LY.tex_ranges, &m), ng = rel_at(g, gs, tg[f] + LY.tex_name, &l);
        if (rg >= 0) std::memcpy(nb + x, g + rg, m * 8);
        set_rel_at(nb, at_t + (tn + f) * LY.tex_size + LY.tex_ranges, x, rg >= 0 ? m : 0);
        if (rg < 0) std::memset(nb + at_t + (tn + f) * LY.tex_size + LY.tex_ranges, 0, 8);
        x = up(x + m * 8);
        if (ng >= 0) std::memcpy(nb + x, g + ng, l);
        nb[x + l] = 0;
        set_rel_at(nb, at_t + (tn + f) * LY.tex_size + LY.tex_name, x, ng >= 0 ? l : 0);
        x = up(x + l + 1);
    }
    for (size_t mi = 0; mi < own.size(); ++mi)
        for (size_t j = 0; j < plan[mi].chains.size(); ++j) {
            const OwnPlan& op = plan[mi];
            const uint32_t at = op.first + static_cast<uint32_t>(j), src = op.from[j];
            uint8_t* e = nb + at_t + static_cast<size_t>(at) * LY.tex_size;
            std::memcpy(e, b + tp + static_cast<size_t>(src) * LY.tex_size, LY.tex_size);
            std::memcpy(e + 8, g_new_contents[op.chains[j]].key, 16);  // the content (all mips)
            std::memcpy(e + 40, g_new_contents[op.tails[j]].key, 16);  // the mip tail
            // (19:22, owner: "a higher resolution graphic") its size from its content's size (square, all mips): when it
            // is not the template's, its side, levels and mip ranges are FlameKit's (the game's rule, checked against
            // every size in the table: one range per mip bigger than the tail, which is 32 px and less for 16-byte
            // blocks, 64 px and less for 8-byte ones; a range is {offset of that mip, bytes from there to the end})
            const uint8_t fmt = e[5];
            const uint32_t bb = (fmt == 131 || fmt == 132 || fmt == 138 || fmt == 139) ? 8 : 16, csize = *reinterpret_cast<const uint32_t*>(e + 8);
            uint32_t side = 0, levels = 0;
            for (uint32_t d = 16; d <= 8192 && !side; d *= 2) {
                uint64_t t = 0;
                uint32_t l = 0;
                for (uint32_t w = d;; w /= 2) {
                    const uint64_t blk = std::max<uint32_t>(1, (w + 3) / 4);
                    t += blk * blk * bb;
                    ++l;
                    if (w == 1) break;
                }
                if (t == csize) { side = d; levels = l; }
            }
            if (side && side != *reinterpret_cast<const uint16_t*>(e + LY.tex_width)) {
                *reinterpret_cast<uint16_t*>(e + LY.tex_width) = static_cast<uint16_t>(side);
                *reinterpret_cast<uint16_t*>(e + LY.tex_height) = static_cast<uint16_t>(side);
                e[LY.tex_levels] = static_cast<uint8_t>(levels);
                const uint32_t tailmax = bb == 16 ? 32 : 64;
                uint32_t cnt = 0, off = 0;
                for (uint32_t w = side; w > tailmax; w /= 2, ++cnt) {
                    const uint32_t r[2] = {off, csize - off};
                    std::memcpy(nb + x + cnt * 8, r, 8);
                    const uint32_t blk = (w + 3) / 4;
                    off += blk * blk * bb;
                }
                set_rel_at(nb, at_t + static_cast<size_t>(at) * LY.tex_size + LY.tex_ranges, x, cnt);
                x = up(x + cnt * 8);
            } else {
                uint32_t c = 0;  // the template's mip ranges (the same size and format)
                const int64_t to = rel_at(b, n, tp + static_cast<size_t>(src) * LY.tex_size + LY.tex_ranges, &c);
                if (to >= 0) set_rel_at(nb, at_t + static_cast<size_t>(at) * LY.tex_size + LY.tex_ranges, static_cast<size_t>(to), c);
            }
            char name[64];
            const int len = snprintf(name, sizeof name, "FlameKit_material%u_%s", own[mi]->material, op.names[j].c_str());
            std::memcpy(nb + x, name, static_cast<size_t>(len) + 1);
            set_rel_at(nb, at_t + static_cast<size_t>(at) * LY.tex_size + LY.tex_name, x, static_cast<uint32_t>(len));
            x = up(x + static_cast<size_t>(len) + 1);
        }
    set_rel_at(nb, LY.blend_block + LY.rdb_textures, at_t, static_cast<uint32_t>(tn + 5 + own_tex));
    // textureFeedbacks: the game's, then one for material 213's textures, then the own materials' copies of their
    // templates' lists (FlameKit's records in the places of the template textures they replace)
    std::memcpy(nb + at_f, b + fp, fn * 8);
    for (uint32_t i = 0; i < fn; ++i) {
        uint32_t c = 0;
        const int64_t to = rel_at(b, n, fp + i * 8, &c);
        if (to >= 0) set_rel_at(nb, at_f + i * 8, static_cast<size_t>(to), c);
    }
    const uint32_t list[7] = {tn, tn + 1, tn + 2, tn + 3, tn + 4, static_cast<uint32_t>(metal), static_cast<uint32_t>(refl)};
    std::memcpy(nb + at_l, list, sizeof list);
    set_rel_at(nb, at_f + fn * 8, at_l, 7);
    size_t at = at_l + 7 * 4;
    for (size_t mi = 0; mi < own.size(); ++mi)
        for (size_t j = 0; j < plan[mi].fb_src.size(); ++j) {
            const OwnPlan& op = plan[mi];
            uint32_t c = 0;
            const int64_t src = rel_at(b, n, fp + static_cast<size_t>(op.fb_src[j]) * 8, &c);
            if (src < 0) c = 0;
            uint32_t w = 0;
            for (int st = 0; st < kOwnSets && w == 0; ++st)  // the added glow map first (as the glowing materials' lists)
                if (op.add_em[st] && op.set_fb[st] == op.fb_src[j]) {
                    const uint32_t g = op.first + static_cast<uint32_t>(std::find(op.chains.begin(), op.chains.end(), own[mi]->content[st][0][0]) - op.chains.begin());
                    std::memcpy(nb + at, &g, 4);
                    w = 1;
                }
            for (uint32_t q = 0; q < c; ++q) {
                uint32_t t = 0;
                std::memcpy(&t, b + src + q * 4, 4);
                for (const auto& r : op.remap)
                    if (r.first == t) t = r.second;
                std::memcpy(nb + at + (w + q) * 4, &t, 4);
            }
            set_rel_at(nb, at_f + (op.fb_first + j) * 8, at, c + w);
            at += (c + w) * 4;
        }
    set_rel_at(nb, LY.blend_block + LY.rdb_feedbacks, at_f, static_cast<uint32_t>(fn + 1 + own_fb));
    // material 213: white's data (texture indices are set from the patch points); the own ones: their template's
    std::memcpy(nb + dp + kLayer * 392, b + dp + kWhite * 392, 392);
    for (size_t mi = 0; mi < own.size(); ++mi) {
        const OwnMaterial* m = own[mi];
        std::memcpy(nb + dp + (m->material - 128) * 392, b + dp + (m->tmpl - 128) * 392, 392);
        for (int st = 0; st < kOwnSets; ++st)
            if (plan[mi].add_em[st]) {  // the added glow's strength (emissiveMapIntensity +0x04, emissiveExposureCorrectionFactor +0x08)
                float v[2] = {1.f, 1.f};
                for (const Block& bl : kBlocks)
                    if (bl.has_omg && bl.material == m->material)
                        for (const OwnGlow& og : kOwnGlow)
                            if (std::strcmp(og.debug_name, bl.debug_name) == 0) v[0] = og.intensity;
                std::memcpy(nb + dp + (m->material - 128) * 392 + st * 60 + 4, v, 8);
            }
        // its own blend settings where it has them (kOwnSetBlend)
        for (const Block& bl : kBlocks)
            if (bl.has_omg && bl.material == m->material)
                for (const OwnSetBlend& o : kOwnSetBlend)
                    if (std::strcmp(o.debug_name, bl.debug_name) == 0) {
                        uint8_t* e = nb + dp + (m->material - 128) * 392 + o.set * 60 + 0x30;
                        std::memcpy(e, o.blend, 8);
                        say(fklog::kInfo, "material %u: set %d's blend %.3g %.3g (its template's %.3g %.3g)", m->material, o.set, o.blend[0],
                            o.blend[1], *reinterpret_cast<const float*>(b + dp + (m->tmpl - 128) * 392 + o.set * 60 + 0x30),
                            *reinterpret_cast<const float*>(b + dp + (m->tmpl - 128) * 392 + o.set * 60 + 0x34));
                    }
    }
    std::memcpy(nb, &layers_new, 4);
    *out_size = total;
    say(fklog::kInfo, "own materials (Ice %u and %zu more): building drawing table copied (%zu -> %zu B): %zu patch points, 5 ice and %zu new textures added, %u materials",
        ice_num, own.size(), n, total, pk - pn, own_tex, layers_new);
    return nb;
}
// (2026-12-05, owner 18:54 / 18:57 on the Marijuana Wallpaper: "the game shows a wood trim around the wall paper edges.
// why can't you do this?", a placed wallpaper block "grows it by itself") The 3D objects the game grows along a building
// material's edges (posts on the side edges, a cornice on the top edges, a base moulding on the bottom ones): keen::
// BuildingMaterialParametersResource.materials (one BuildingMaterialParameters per material 128.., the game's 86 end at
// 213) {mapping, edgeOnlySide, decoObjectRules (rule type, offsets, model indices into decoObjectModels)}. FlameKit's own
// numbers (249-254) had no entry: no edge objects. FlameKit's copy: the game's whole resource, then a longer materials
// array at its end (the entries copied, their rule lists still where they were), FlameKit's numbers an entry each:
// kOwnDeco's blocks their template's (its rules and models: the game's own, not a DLC's), the others empty (as before).
struct OwnDeco {
    const char* debug_name;
    uint32_t template_number;  // a game building material (its number when FlameKit was made: template_now)
};
const OwnDeco kOwnDeco[] = {{"Block_T5_Marijuana_Wallpaper_FK", 176},  // the Deepforest Hardwood's carved posts and cornice
                            // (2026-12-10 owner "use different wood block pieces if possible") the Pine's (Block_T5_Wood_Pine,
                            // 6 rules: posts, top and bottom mouldings; beams only under an overhang). (09:45 owner on the
                            // Fancy Wood's (144) "the one you picked looks rough")
                            {"Block_T5_Victorian_Gold_Wallpaper_FK", 191},
                            // (2026-12-10 owner 10:49 "palm wood trim decorations for finish") the Palmwood's (7 rules:
                            // posts, cornice, base moulding, wall ends, the wall-to-ceiling corner)
                            {"Block_T5_Blue_Art_Deco_Wallpaper_FK", 152}};
uint8_t* build_params_table(const uint8_t* b, size_t n, size_t* out_size) {
    if (!gl::ok(gl::kRender) || LY.bmp_size != 12) return nullptr;
    uint32_t mn = 0;
    const int64_t mp = rel_at(b, n, LY.bmp_materials, &mn);
    if (mp < 0 || mn == 0 || mn > 128 || static_cast<uint64_t>(mp) + mn * LY.bmp_size > n) {
        say(fklog::kWarn, "edge objects: the game's table is not laid out as expected (%u materials): kept", mn);
        return nullptr;
    }
    uint32_t top = 0;
    for (const Block& bl : kBlocks)
        if (bl.has_omg && bl.material >= 128) top = std::max<uint32_t>(top, bl.material - 128u + 1u);
    const uint32_t want = std::max(mn, top);
    auto up = [](size_t v) { return (v + 15) & ~size_t(15); };
    const size_t at = up(n), total = at + static_cast<size_t>(want) * LY.bmp_size;
    uint8_t* nb = static_cast<uint8_t*>(alloc(total));
    if (!nb) return nullptr;
    std::memcpy(nb, b, n);
    std::memset(nb + at, 0, static_cast<size_t>(want) * LY.bmp_size);
    auto copy_entry = [&](uint32_t from, uint32_t to) {  // game entry `from` (index) into the new array at index `to`
        const size_t src = static_cast<size_t>(mp) + static_cast<size_t>(from) * LY.bmp_size, dst = at + static_cast<size_t>(to) * LY.bmp_size;
        std::memcpy(nb + dst, b + src, LY.bmp_size);
        uint32_t c = 0;
        const int64_t rl = rel_at(b, n, src + LY.bmp_rules, &c);
        if (rl >= 0) set_rel_at(nb, dst + LY.bmp_rules, static_cast<size_t>(rl), c);
        else std::memset(nb + dst + LY.bmp_rules, 0, 8);
    };
    for (uint32_t k = 0; k < mn; ++k) copy_entry(k, k);
    for (const OwnDeco& od : kOwnDeco)
        for (const Block& bl : kBlocks)
            if (bl.has_omg && bl.material >= 128 && std::strcmp(bl.debug_name, od.debug_name) == 0) {
                const uint32_t tn = template_now(od.template_number);
                if (tn < 128 || tn - 128 >= mn) {
                    say(fklog::kWarn, "edge objects: %s's template %u is not in the game's table: none", bl.debug_name, tn);
                    continue;
                }
                copy_entry(tn - 128, bl.material - 128u);
                uint32_t c = 0;
                rel_at(nb, total, at + static_cast<size_t>(bl.material - 128u) * LY.bmp_size + LY.bmp_rules, &c);
                say(fklog::kInfo, "edge objects: %s (material %u) grows material %u's (%u rules)", bl.debug_name, bl.material, tn, c);
            }
    set_rel_at(nb, LY.bmp_materials, at, want);
    *out_size = total;
    say(fklog::kInfo, "edge objects: the game gets FlameKit's table (%u materials, was %u; %zu -> %zu bytes)", want, mn, n, total);
    return nb;
}
bool readable(const uint8_t* p, size_t n) {
    for (const uint8_t* q = p; q < p + n;) {
        MEMORY_BASIC_INFORMATION mi{};
        if (!VirtualQuery(q, &mi, sizeof mi) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        q = static_cast<const uint8_t*>(mi.BaseAddress) + mi.RegionSize;
    }
    return true;
}
// Where the game's building drawing table is in memory: the game holds its resources as one image, each at its place in
// the data file (12:51 log: found there, byte for byte), so it is the first block's source item's address minus that
// item's place plus the table's place. resolve_detour gives FlameKit's copy when the game resolves exactly that.
void find_building_table(const KMap& im) {
    static bool done = false;
    if (done || g_dedicated || !g_ice.ready) return;
    done = true;
    const int64_t s = find_key(im, kBlocks[0].src_id);
    const uint8_t* src = s >= 0 ? *reinterpret_cast<uint8_t**>(im.vals() + s * 8) : nullptr;
    if (!src) return;
    const uint8_t* mem = src - g_ice.src_at + g_ice.bld_at;
    const bool found = readable(mem, g_ice.bld.size()) && std::memcmp(mem, g_ice.bld.data(), g_ice.bld.size()) == 0;
    if (found) g_bld_mem = mem;
    say(found ? fklog::kInfo : fklog::kWarn, "material 213: the game's building drawing table %s", found ? "found" : "NOT found: the Ice Block will not show right");
}

// ---- material numbers picked at start (2026-11-30 22:32, owner "do stage 2") ----
// Nothing in the game reserves 249-254: they are only unused in this game version. FlameKit's own-number blocks are
// named in the world and in saves by their own material GUIDs (stage 1), so their numbers can be picked at each start:
// each keeps the number it wishes for (kBlocks) while that one is free, otherwise it takes the highest free number above
// the game's own (the game's voxel world table read from the data files: a zero GUID is free; never 255, the game's
// marker, and never 0-2). Server and client read the same table and pick the same. The game's save loader then puts the
// blocks saved under a GUID wherever that GUID is now (server 0x140830e30).
// (2026-11-30 23:29, material audit) game tables patched in memory for FlameKit's numbers (patch_material_tables):
// the material sound lists (Game38ClientResources / Game38ServerResources: shared.voxelMaterialFeedbackIds[256] at
// +0x290) and the global illumination table (GiVoxelBuildingMaterialResource: data 128 x 180 B, count at +44). Found in
// memory like the drawing table: the game holds its resources as one image at their places in the data file.
struct MemTable {
    uint32_t type;
    uint64_t at = 0;
    std::vector<uint8_t> file;
};
MemTable g_mem_fb[2] = {{0xcfa6f845u}, {0xe835be71u}}, g_mem_gi{0x33ce35abu};
uint64_t g_anchor_at = 0;  // kBlocks[0]'s source item's place
bool pick_material_numbers(Kfc& k) {
    static const uint8_t kWorld[16] = {0xdb, 0xea, 0x9f, 0x50, 0x60, 0x4c, 0x5f, 0x42, 0x9c, 0x7c, 0xde, 0xee, 0xfd, 0x9b, 0x69, 0x20};  // 509feadb-4c60-425f-9c7c-deeefd9b6920
    std::vector<uint8_t> w;
    for (size_t i = 0; i < k.res_count && w.empty(); ++i) {
        const uint8_t* key = k.key(i);
        if (Kfc::u32(key + 16) == kTypeVoxelWorld && Kfc::u32(key + 20) == 0 && std::memcmp(key, kWorld, 16) == 0 && !k.resource_at(i, w)) w.clear();
    }
    if (!gl::ok(gl::kWorld) || w.size() < static_cast<size_t>(LY.world_material_guids) + 256 * 16) {
        say(fklog::kWarn, "material numbers: the game's voxel world table could not be read: the wished-for numbers are kept");
        return false;
    }
    const uint8_t* t = w.data() + LY.world_material_guids;
    static const uint8_t zero[16] = {};
    auto free_at = [&](int n) { return std::memcmp(t + n * 16, zero, 16) == 0; };
    int last = 128;
    for (int n = 128; n < 255; ++n)
        if (!free_at(n)) last = n;
    g_last_game = last;
    if (last != kLastGameBuildingMaterial)
        say(fklog::kInfo, "material numbers: the game's building materials now end at %d (they ended at %d)", last, kLastGameBuildingMaterial);
    bool taken[256] = {};
    for (int n = 0; n < 256; ++n) taken[n] = n <= last || n == 255 || !free_at(n);
    // (2026-11-30 22:40) TEST: fk_test_taken_material.txt next to the DLL lists numbers to treat as the game's (as if an
    // update used them), so moving a material can be tried; delete the file to end the test
    {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&pick_material_numbers), &self);
        wchar_t path[MAX_PATH * 2];
        const DWORD pn = self ? GetModuleFileNameW(self, path, MAX_PATH * 2) : 0;
        std::wstring file(path, pn);
        file = file.substr(0, file.find_last_of(L"\\/") + 1) + L"fk_test_taken_material.txt";
        if (FILE* f = _wfsopen(file.c_str(), L"r", _SH_DENYNO)) {
            int n = 0;
            while (fscanf_s(f, "%d", &n) == 1)
                if (n > last && n < 255) {
                    taken[n] = true;
                    say(fklog::kWarn, "material numbers: TEST: number %d is treated as the game's (fk_test_taken_material.txt)", n);
                }
            fclose(f);
        }
    }
    // first the blocks whose wished-for number is free, then the others (highest free number first)
    for (Block& b : kBlocks)
        if (b.has_omg && !taken[b.default_material]) {
            b.material = b.default_material;
            taken[b.material] = true;
        } else if (b.has_omg) {
            b.material = 0;  // (below)
        }
    int moved = 0, lost = 0;
    for (Block& b : kBlocks) {
        if (!b.has_omg || b.material) continue;
        int pick = 0;
        for (int n = 254; n > last && !pick; --n)
            if (!taken[n]) pick = n;
        if (pick) {
            b.material = static_cast<uint8_t>(pick);
            taken[pick] = true;
            ++moved;
            say(fklog::kWarn, "material numbers: %s wished for %u, which the game uses now: it is material %d (its saved blocks follow its GUID)",
                b.debug_name, b.default_material, pick);
        } else {
            ++lost;
            say(fklog::kError, "material numbers: no free number left for %s: it is left out", b.debug_name);
        }
    }
    std::string list;
    for (const Block& b : kBlocks)
        if (b.has_omg) list += std::string(list.empty() ? "" : ", ") + b.name + " " + std::to_string(b.material);
    say(fklog::kInfo, "material numbers: %s (game's highest %d, %d moved, %d left out)", list.c_str(), last, moved, lost);
    // the places of the tables patched in memory, and each material's sound id (F1)
    for (size_t i = 0; i < k.res_count; ++i) {
        const uint8_t* key = k.key(i);
        if (Kfc::u32(key + 20) != 0) continue;
        const uint32_t type = Kfc::u32(key + 16), at = Kfc::u32(&k.dir[k.res_values + i * 8]);
        if (type == kTypeItemInfo && std::memcmp(key, kBlocks[0].sg, 16) == 0) g_anchor_at = at;
        for (MemTable* m : {&g_mem_fb[0], &g_mem_fb[1], &g_mem_gi})
            if (type == m->type && m->file.empty()) {
                m->at = at;
                if (!k.resource_at(i, m->file)) m->file.clear();
            }
    }
    const size_t FB = static_cast<size_t>(LY.shared_feedback_ids);  // Game38SharedResources.voxelMaterialFeedbackIds (256 u32)
    const std::vector<uint8_t>& fb = g_mem_fb[0].file.size() >= FB + 1024 ? g_mem_fb[0].file : g_mem_fb[1].file;
    for (Block& b : kBlocks) {
        if (!b.own || !b.material) continue;
        uint8_t sg[16];
        if (!emf::parse_guid(b.own->sound, sg)) continue;
        for (int n = 0; n < 255; ++n)
            if (std::memcmp(t + n * 16, sg, 16) == 0) {
                if (fb.size() >= FB + 1024) std::memcpy(&b.sound_id, fb.data() + FB + n * 4, 4);
                say(fklog::kInfo, "sounds: %s sounds like game material %d (feedback id %08x)", b.debug_name, n, b.sound_id);
                break;
            }
    }
    // (F3) the template materials by GUID
    for (TemplateMaterial& tm : kTemplates) {
        uint8_t g[16];
        if (!emf::parse_guid(tm.guid, g)) continue;
        for (int n = 128; n < 255; ++n)
            if (std::memcmp(t + n * 16, g, 16) == 0) {
                if (static_cast<uint32_t>(n) != tm.now)
                    say(fklog::kWarn, "material numbers: template material %u is number %d in this game version", tm.file_number, n);
                tm.now = static_cast<uint32_t>(n);
                break;
            }
    }
    return true;
}
// Writes FlameKit's entries into the sound lists and the global illumination table (once, when the item list is in:
// the source item gives where the game's resource image is).
void patch_material_tables(const KMap& im) {
    static bool done = false;
    if (done || !g_anchor_at || !gl::ok(gl::kWorld)) return;
    const size_t FB = static_cast<size_t>(LY.shared_feedback_ids);
    const int64_t si = find_key(im, kBlocks[0].src_id);
    const uint8_t* src = si >= 0 ? *reinterpret_cast<uint8_t**>(im.vals() + si * 8) : nullptr;
    if (!src) return;
    done = true;
    const uint8_t* base = src - g_anchor_at;
    // (F1) sounds: the material feedback id of each FlameKit number
    for (MemTable& m : g_mem_fb) {
        if (m.file.size() < FB + 1024) continue;
        uint8_t* mem = const_cast<uint8_t*>(base + m.at);
        if (!readable(mem, m.file.size()) || std::memcmp(mem + FB, m.file.data() + FB, 1024) != 0) {
            say(fklog::kWarn, "sounds: the game's material sound list (%08x) was not found in memory: FlameKit's blocks keep no sounds", m.type);
            continue;
        }
        int n = 0;
        for (const Block& b : kBlocks)
            if (b.own && b.material && b.sound_id) {
                uint8_t* slot = mem + FB + b.material * 4;
                if (emf::api()->write_memory && emf::api()->write_memory(slot, &b.sound_id, 4)) ++n;
            }
        say(fklog::kInfo, "sounds: %d FlameKit materials have their sounds (list %08x)", n, m.type);
    }
    // (F2) global illumination (the client's renderer): each FlameKit layer a copy of its template's entry with its
    // own colours, the count raised to cover them
    if (g_mem_gi.file.size() >= static_cast<size_t>(LY.gi_count) + 4 && LY.gim_size <= 512) {
        uint8_t* mem = const_cast<uint8_t*>(base + g_mem_gi.at);
        const size_t fs = g_mem_gi.file.size();
        if (!readable(mem, fs) || std::memcmp(mem, g_mem_gi.file.data(), fs) != 0) {
            say(fklog::kWarn, "lighting: the game's global illumination table was not found in memory: FlameKit's blocks stay black to it");
        } else {
            // dataBlock.data: a rel field {offset, bytes} to GiVoxelBuildingMaterial entries (180 B in 1287369)
            const uint32_t GE = LY.gim_size, D = static_cast<uint32_t>(LY.gi_data);
            const uint32_t d0 = D + Kfc::u32(mem + D), slots = Kfc::u32(mem + D + 4) / GE, count = Kfc::u32(mem + LY.gi_count);
            uint32_t top = count;
            int n = 0;
            for (const Block& b : kBlocks) {
                if (!b.own || !b.material) continue;
                const uint32_t layer = b.material - 128u;
                const bool glows = b.own->emissive[0] + b.own->emissive[1] + b.own->emissive[2] > 0;
                const uint32_t tl = template_now(glows ? 175 : 134) - 128u;
                if (layer >= slots || tl >= slots || d0 + slots * GE > fs) continue;
                uint8_t e[512];
                std::memcpy(e, mem + d0 + tl * GE, GE);
                for (int f : {LY.gim_top, LY.gim_side, LY.gim_bottom}) {  // top, side, bottom: albedo, emissive
                    std::memcpy(e + f + LY.gim_albedo, b.own->albedo, 12);
                    if (glows) std::memcpy(e + f + LY.gim_emissive, b.own->emissive, 12);
                }
                if (emf::api()->write_memory && emf::api()->write_memory(mem + d0 + layer * GE, e, GE)) {
                    ++n;
                    top = std::max(top, layer + 1);
                }
            }
            const bool cok = top == count || (emf::api()->write_memory && emf::api()->write_memory(mem + LY.gi_count, &top, 4));
            say(fklog::kInfo, "lighting: %d FlameKit materials in the global illumination table (count %u -> %u%s)", n, count, top,
                cok ? "" : ", NOT raised");
        }
    }
}
void read_source_sizes() {
    wchar_t exe[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring d(exe, n);
    Kfc k;
    k.dir_path = d.substr(0, d.find_last_of(L"\\/") + 1);
    if (g_dedicated) k.base = L"enshrouded_server";
    if (!k.load()) {
        say(fklog::kWarn, "the game's data index could not be read: the item sizes come from the game's memory");
        return;
    }
    pick_material_numbers(k);
    for (Block& b : kBlocks) {
        for (size_t i = 0; i < k.res_count; ++i) {
            const uint8_t* key = k.key(i);
            if (Kfc::u32(key + 16) == kTypeItemInfo && Kfc::u32(key + 20) == 0 && std::memcmp(key, b.sg, 16) == 0) {
                b.src_size = Kfc::u32(&k.dir[k.res_values + i * 8 + 4]);
                break;
            }
        }
        say(fklog::kInfo, "%s: its source item's data is %u bytes", b.debug_name, b.src_size);
    }
    for (BigShape& bs : kBig) {
        for (size_t i = 0; i < k.res_count; ++i) {
            const uint8_t* key = k.key(i);
            if (Kfc::u32(key + 16) == kTypeItemInfo && Kfc::u32(key + 20) == 0 && std::memcmp(key, bs.sg, 16) == 0) {
                bs.src_size = Kfc::u32(&k.dir[k.res_values + i * 8 + 4]);
                break;
            }
        }
    }
    for (ShapeCopy& sc : kShapes) {
        for (size_t i = 0; i < k.res_count; ++i) {
            const uint8_t* key = k.key(i);
            if (Kfc::u32(key + 16) == kTypeItemInfo && Kfc::u32(key + 20) == 0 && std::memcmp(key, sc.sg, 16) == 0) {
                sc.src_size = Kfc::u32(&k.dir[k.res_values + i * 8 + 4]);
                break;
            }
        }
    }
    if (!g_dedicated) read_ice_textures(k);
}

bool parse_all() {
    for (Block& b : kBlocks) {
        if (!emf::parse_guid(b.guid, b.g) || !emf::parse_guid(b.name_guid, b.ng) || !emf::parse_guid(b.recipe_guid, b.rg) ||
            !emf::parse_guid(b.clone_of, b.sg) || (!b.prop() && !emf::parse_guid(b.material_guid, b.mg)))
            return false;
        b.id = fnv(b.g, 16);
        b.name_id = fnv(b.ng, 16);
        b.recipe_id = fnv(b.rg, 16);
        std::memcpy(b.dg, b.g, 16);
        b.dg[0] ^= 0xd5;
        b.dg[15] ^= 0x3c;
        b.desc_id = fnv(b.dg, 16);
        b.src_id = fnv(b.sg, 16);
        b.like_id = b.src_id;
        b.default_material = b.material;
        for (const OwnMaterialGuid& o : kOwnMaterialGuids)
            if (std::strcmp(o.debug_name, b.debug_name) == 0) {
                b.has_omg = emf::parse_guid(o.guid, b.omg);
                b.own = &o;
            }
        if (b.recipe_like) {
            uint8_t lg[16];
            if (!emf::parse_guid(b.recipe_like, lg)) return false;
            b.like_id = fnv(lg, 16);
        }
        for (int i = 0; i < b.input_count && i < 4; ++i) {
            if (!emf::parse_guid(b.inputs[i].guid, b.in_g[i])) return false;
            b.in_id[i] = fnv(b.in_g[i], 16);
        }
        if (b.id != emf::item_id(b.g)) return false;
    }
    for (MenuText& m : kMenuTexts) {
        if (!emf::parse_guid(m.guid, m.g)) return false;
        m.id = fnv(m.g, 16);
    }
    for (ShapeCopy& sc : kShapes) {
        if (!emf::parse_guid(sc.guid, sc.g) || !emf::parse_guid(sc.clone_of, sc.sg)) return false;
        sc.id = fnv(sc.g, 16);
        sc.src_id = fnv(sc.sg, 16);
        std::memcpy(sc.ng, sc.g, 16);
        sc.ng[0] ^= 0x5a;
        sc.ng[15] ^= 0xa5;
        sc.name_id = fnv(sc.ng, 16);
        std::memcpy(sc.dg, sc.g, 16);
        sc.dg[0] ^= 0xd5;
        sc.dg[15] ^= 0x3c;
        sc.desc_id = fnv(sc.dg, 16);
    }
    if (!emf::parse_guid(kGroundPoolGuid, g_ground_pool) || !emf::parse_guid(kBuildingPoolGuid, g_building_pool)) return false;
    for (BigShape& bs : kBig) {
        if (!emf::parse_guid(bs.guid, bs.g) || !emf::parse_guid(bs.clone_of, bs.sg)) return false;
        bs.id = fnv(bs.g, 16);
        bs.src_id = fnv(bs.sg, 16);
        std::memcpy(bs.ng, bs.g, 16);
        bs.ng[0] ^= 0x5a;
        bs.ng[15] ^= 0xa5;
        bs.name_id = fnv(bs.ng, 16);
        std::memcpy(bs.dg, bs.g, 16);
        bs.dg[0] ^= 0xd5;
        bs.dg[15] ^= 0x3c;
        bs.desc_id = fnv(bs.dg, 16);
        std::memcpy(bs.mg, bs.g, 16);
        bs.mg[0] ^= 0x77;
        bs.mg[15] ^= 0x11;
    }
    for (int r = 0; r < kRowTags; ++r)
        if (!emf::parse_guid(kRowTagGuid[r], g_row_tag[r])) return false;
    for (int r = 0; r < kAddedRows; ++r) {
        if (!emf::parse_guid(kRowLabelGuid[r], g_row_label[r])) return false;
        g_row_label_id[r] = fnv(g_row_label[r], 16);
    }
    g_ground_pool_id = fnv(g_ground_pool, 16);
    if (!emf::parse_guid(kTabGroupGuid, g_tab_group) || !emf::parse_guid(kTabIconGuid, g_tab_icon) ||
        !emf::parse_guid(kSetBlocksGuid, g_set_blocks) || !emf::parse_guid(kSetGroundGuid, g_set_ground) ||
        !emf::parse_guid(kSetObjectsGuid, g_set_objects))
        return false;
    return true;
}
}  // namespace

// (2026-11-29, owner 09:24: FlameKit's loading screen, flamekit_native.cpp LoadScreenLayer) What FlameKit's block part
// has done so far: items in the game's item list (of all), the icons (0 looking, 1 found, 2 none), and how many bytes
// the game has read from its files (the game's own loading).
void fk_blocks_set_cursor_item(unsigned int item_id) { g_cursor_item.store(item_id, std::memory_order_relaxed); }
// (2026-12-03) every player's building item and this player's id, for telling the previews apart (model_get1_detour)
void fk_blocks_set_player_reader(unsigned int (*item_of)(unsigned int player), unsigned int (*local_id)()) {
    g_player_item = item_of;
    g_local_player_id = local_id;
}
void fk_blocks_set_building_material(unsigned int item_id) { pick_building_material(item_id); }
void fk_blocks_world_entering() { pick_world_entering(); }
// (0.15.697) the data of the 2 m (which 0) or 8 m (1) moving platform's template, as the world's load last resolved it
bool fk_blocks_platform_template(int which, const uint8_t** data, uint64_t* size) {
    if (which < 0 || which > 1) return false;
    const uint8_t* d = g_probe_data[which].load();
    const uint64_t n = g_probe_size[which].load();
    if (!d || n < 64) return false;
    *data = d;
    *size = n;
    return true;
}
// (0.15.703) the key lookup's place in the resource system's table of functions (0: not known); fk_resources.cpp hooks
// the handle -> key function after it
int fk_blocks_resource_table_place() { return E.rs ? E.rs_request : 0; }
// (0.15.703, owner 18:39 "full block textures": FlameKit's cube looks, fk_cube_template.cpp) A building material's side
// face textures in the drawing table the game draws (FlameKit's bigger copy once made, else the game's): the table and
// the places of its albedo and normal texture records (LY.tex_size bytes each, RenderStreamedTexture). The material's
// 392 data bytes hold 6 sets of 60 (side first); the patch point {type 0 (texture) +0, data offset +4, size +8, texture
// index +0xc} at a set's +0x0c is its albedo, at +0x1c its normal (build_ice_table). False (why in *why) when the table
// is not known (a dedicated server, or before the world's first drawing) or the material draws none there.
bool fk_blocks_side_textures(uint32_t material, const uint8_t** table, size_t* table_size, size_t* albedo, size_t* normal, std::string* why) {
    const uint8_t* b = g_bld_new.load();
    size_t n = static_cast<size_t>(g_bld_new_size.load());
    if (!b) {
        b = g_bld_mem.load();
        n = g_ice.bld.size();
    }
    if (!b || !n || !gl::ok(gl::kRender)) {
        *why = "the building drawing table is not known yet";
        return false;
    }
    const uint32_t layers = *reinterpret_cast<const uint32_t*>(b);
    if (material < 128 || material - 128 >= layers) {
        *why = "the drawing table has no material " + std::to_string(material) + " (" + std::to_string(layers) + " from 128)";
        return false;
    }
    uint32_t pn = 0, tn = 0;
    const int64_t pp = rel_at(b, n, LY.blend_block + LY.rdb_patches, &pn), tp = rel_at(b, n, LY.blend_block + LY.rdb_textures, &tn);
    if (pp < 0 || tp < 0 || pp + int64_t{pn} * 16 > static_cast<int64_t>(n) || tp + int64_t{tn} * LY.tex_size > static_cast<int64_t>(n)) {
        *why = "the drawing table is not laid out as expected";
        return false;
    }
    const uint32_t base = (material - 128) * 392;
    int64_t got[2] = {-1, -1};
    for (uint32_t i = 0; i < pn; ++i) {
        uint32_t pt[4];
        std::memcpy(pt, b + pp + i * 16, 16);
        if (pt[0] != 0 || pt[3] >= tn) continue;
        if (pt[1] == base + 0x0c) got[0] = tp + int64_t{pt[3]} * LY.tex_size;
        if (pt[1] == base + 0x1c) got[1] = tp + int64_t{pt[3]} * LY.tex_size;
    }
    if (got[0] < 0 || got[1] < 0) {
        *why = std::string("material ") + std::to_string(material) + " draws no side " + (got[0] < 0 ? "albedo" : "normal") + " texture";
        return false;
    }
    *table = b;
    *table_size = n;
    *albedo = static_cast<size_t>(got[0]);
    *normal = static_cast<size_t>(got[1]);
    return true;
}
void fk_blocks_world_entered() { pick_world_entered(); }
// (0.15.637) the item census (features/building.lua "items"): the last "materials on hand rebuilt" line
std::string fk_blocks_materials_on_hand() {
    std::lock_guard<std::mutex> l(g_onhand_mx);
    return g_onhand_last;
}

// (2026-12-02, owner: "Icons for new block and ground items still missing their icon in the junk list") FlameKit's
// window draws an item's tile from the game's data files by the item's GUID; FlameKit's own items are not in them.
// For a FlameKit item: its own picture (block_icons.h, the 256 x 256 BC7 image's first level) and/or the item whose
// picture it uses in the game (its source, for a block without its own). False: not a FlameKit item.
bool fk_blocks_item_picture(unsigned int item_id, const unsigned char** bc7_256, unsigned int* source_item) {
    for (const Block& b : kBlocks) {
        if (b.id != item_id) continue;
        if (bc7_256) *bc7_256 = b.icon >= 0 ? kIcons[b.icon].b256 : nullptr;
        if (source_item) *source_item = b.src_id;
        return true;
    }
    return false;
}

void fk_blocks_status(int* added, int* total, int* icons, unsigned long long* bytes) {
    int n = 0;
    for (const Block& b : kBlocks) n += b.item_ok.load() ? 1 : 0;
    if (added) *added = n;
    if (total) *total = kBlockCount;
    if (icons) *icons = g_donor_state.load();
    if (bytes) *bytes = g_bytes_read.load(std::memory_order_relaxed);
}

// ---- world backup before a new game version (2026-12-01 08:04, owner: "lets build in the world backup before new
// versions load for sure") ----
// On a dedicated server, at start (before the world loads): the game's build (the server exe's link time stamp and
// image size) is compared with the one FlameKit saw last (fk_last_game_version.txt next to this DLL). If it is new or
// unknown, every file of the save folder (enshrouded_server.json "saveDirectory", default ./savegame; files only, not
// its subfolders) is copied to <save folder>_flamekit_backups\<date time>_game_<build>\, and only then the build is
// recorded. If the copy fails the server is stopped (the world is not loaded unprotected); it is tried again next start.
std::string utf8_of(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}
void backup_world_if_new_game_version() {
    const uint8_t* exe = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(exe + reinterpret_cast<const IMAGE_DOS_HEADER*>(exe)->e_lfanew);
    char ver[40];
    snprintf(ver, sizeof ver, "%08lx-%08lx", static_cast<unsigned long>(nt->FileHeader.TimeDateStamp),
             static_cast<unsigned long>(nt->OptionalHeader.SizeOfImage));
    auto dir_of = [](HMODULE m) {
        wchar_t p[MAX_PATH * 2];
        const DWORD n = GetModuleFileNameW(m, p, MAX_PATH * 2);
        std::wstring s(p, n);
        return s.substr(0, s.find_last_of(L"\\/") + 1);
    };
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&backup_world_if_new_game_version), &self);
    const std::wstring game_dir = dir_of(nullptr), seen_file = dir_of(self) + L"fk_last_game_version.txt";
    std::string seen;
    if (FILE* f = _wfsopen(seen_file.c_str(), L"r", _SH_DENYNO)) {
        char line[64] = {};
        if (fgets(line, sizeof line, f)) seen = line;
        fclose(f);
        while (!seen.empty() && (seen.back() == '\n' || seen.back() == '\r' || seen.back() == ' ')) seen.pop_back();
    }
    if (seen == ver) {
        say(fklog::kInfo, "world backup: game build %s as last time: no backup needed", ver);
        return;
    }
    // the save folder
    std::wstring save = game_dir + L"savegame";
    if (FILE* f = _wfsopen((game_dir + L"enshrouded_server.json").c_str(), L"rb", _SH_DENYNO)) {
        std::string j;
        char buf[4096];
        size_t r;
        while ((r = fread(buf, 1, sizeof buf, f)) > 0 && j.size() < (1u << 20)) j.append(buf, r);
        fclose(f);
        const size_t k = j.find("\"saveDirectory\"");
        const size_t q1 = k == std::string::npos ? k : j.find('"', j.find(':', k) + 1);
        const size_t q2 = q1 == std::string::npos ? q1 : j.find('"', q1 + 1);
        if (q2 != std::string::npos) {
            std::string v = j.substr(q1 + 1, q2 - q1 - 1);
            const int n = MultiByteToWideChar(CP_UTF8, 0, v.c_str(), static_cast<int>(v.size()), nullptr, 0);
            std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
            if (n > 0) MultiByteToWideChar(CP_UTF8, 0, v.c_str(), static_cast<int>(v.size()), &w[0], n);
            for (wchar_t& c : w)
                if (c == L'/') c = L'\\';
            while (w.size() >= 2 && w[0] == L'.' && w[1] == L'\\') w.erase(0, 2);
            if (!w.empty()) save = (w.size() > 1 && (w[1] == L':' || (w[0] == L'\\' && w[1] == L'\\'))) ? w : game_dir + w;
        }
    }
    while (!save.empty() && (save.back() == L'\\' || save.back() == L'/')) save.pop_back();
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t stamp[96];
    swprintf(stamp, 96, L"%04u-%02u-%02u_%02u%02u_game_%hs", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, ver);
    const std::wstring root = save + L"_flamekit_backups", dest = root + L"\\" + stamp;
    int files = 0;
    unsigned long long bytes = 0;
    bool ok = true;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((save + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        CreateDirectoryW(root.c_str(), nullptr);
        ok = CreateDirectoryW(dest.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
        do {
            if (!ok || (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (CopyFileW((save + L"\\" + fd.cFileName).c_str(), (dest + L"\\" + fd.cFileName).c_str(), TRUE)) {
                ++files;
                bytes += (static_cast<unsigned long long>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            } else {
                ok = false;
                say(fklog::kError, "world backup: %s could NOT be copied (error %lu)", utf8_of(fd.cFileName).c_str(), GetLastError());
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (!ok) {
        say(fklog::kError, "SAFETY STOP: the game is a new build (%s, last seen %s) and the world backup to %s FAILED. The server is "
            "stopped so the world does not load unprotected; it is tried again at the next start.", ver, seen.empty() ? "none" : seen.c_str(),
            utf8_of(dest).c_str());
        TerminateProcess(GetCurrentProcess(), 4);
        for (;;) Sleep(1000);
    }
    if (FILE* f = _wfsopen(seen_file.c_str(), L"w", _SH_DENYNO)) {
        fprintf(f, "%s\n", ver);
        fclose(f);
    }
    say(fklog::kInfo, "world backup: the game is a new build (%s, last seen %s): %d world files (%.1f MB) copied to %s", ver,
        seen.empty() ? "none" : seen.c_str(), files, bytes / 1048576.0, files ? utf8_of(dest).c_str() : "(no world files yet)");
}

// ---- the start-up report (2026-12-01, plan C; owner 09:10 "clearly see all the areas you're hooking into and able to
// see what changes and when it changes") ----
// Every start writes game_report.txt next to this DLL: the game's build, every place found in its code (game_sigs.inc:
// found or not, where, the numbers read, hooked), the engine offsets and every named game field (game_layout). When the
// game's build differs from the last report's, the differences (where things are left out) go to the end of
// game_changes.log next to it, with the date and both builds: a history of what each game update changed.
std::wstring dll_dir() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&dll_dir), &self);
    wchar_t path[MAX_PATH * 2];
    const DWORD n = self ? GetModuleFileNameW(self, path, MAX_PATH * 2) : 0;
    const std::wstring file(path, n);
    return file.substr(0, file.find_last_of(L"\\/") + 1);
}
std::string game_build_id() {
    const auto* base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    char t[40];
    snprintf(t, sizeof t, "%08lx-%08lx", static_cast<unsigned long>(nt->FileHeader.TimeDateStamp),
             static_cast<unsigned long>(nt->OptionalHeader.SizeOfImage));
    return t;
}
std::vector<std::string> report_lines(const std::string& text) {  // its lines without the addresses (they move every build)
    std::vector<std::string> out;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string l = text.substr(at, end - at);
        const size_t rva = l.find(" rva 0x");
        if (rva != std::string::npos && rva + 17 <= l.size()) l.erase(rva, 17);
        if (!l.empty() && l.rfind("build ", 0) != 0 && l.rfind("written ", 0) != 0) out.push_back(l);
        at = end + 1;
    }
    return out;
}
void write_game_report() {
    const std::wstring dir = dll_dir();
    const std::string build = game_build_id();
    SYSTEMTIME st;
    GetLocalTime(&st);
    char head[256];
    snprintf(head, sizeof head, "build %s\nwritten %04u-%02u-%02u %02u:%02u (%s)\n\n", build.c_str(), st.wYear, st.wMonth, st.wDay, st.wHour,
             st.wMinute, g_dedicated ? "a dedicated server" : "the player's game");
    char eng[1024];
    snprintf(eng, sizeof eng,
             "engine: registries %s (state +0x%x, items +0x%x, resource entries +0x%x, materials +0x%x, recipes +0x%x, workshops +0x%x, "
             "block lists +0x%x, shapes +0x%x, digging +0x%x); hash map {bits +0x%x, capacity +0x%x, keys +0x%x, values +0x%x, count +0x%x}\n"
             "engine: resource system %s (+0x%x / +0x%x), UI texture list %s (+0x%x, state +0x%x, entries +0x%x), renderer map %s (+0x%x), "
             "build menu rows %s (0x%x bytes, count at rbp+0x%x), preview holder %s (list +0x%x, bitmap +0x%x)\n\n",
             E.reg ? "ok" : "NOT known", E.reg_state, E.reg_items, E.reg_resmap, E.reg_mats, E.reg_recipes, E.reg_workshops, E.reg_pools,
             E.reg_shapes, E.reg_dig, E.km_bits, E.km_cap, E.km_keys, E.km_vals, E.km_count, E.rs ? "ok" : "NOT known", E.rs_request, E.rs_get,
             E.icons ? "ok" : "NOT known", E.ui_icons, E.ui_icons_state, E.ui_icon_entries, E.renderer ? "ok" : "NOT known", E.rnd_map,
             E.rows ? "ok" : "NOT known", E.menu_row, E.menu_count_at, E.holder ? "ok" : "NOT known", E.holder_list, E.holder_bits);
    const std::string text = std::string(head) + "switched off (fk_switches.txt): " + fksw::list() + "\n\n== places in the game's code (game_sigs.inc)\n" + sig::report() + "\n" + eng +
                             "== game data fields by name (game_layout)\n" + gl::report();
    const std::wstring path = dir + L"game_report.txt";
    std::string old;
    if (FILE* f = _wfsopen(path.c_str(), L"rb", _SH_DENYNO)) {
        char buf[65536];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) old.append(buf, n);
        fclose(f);
    }
    std::string old_build;
    if (old.rfind("build ", 0) == 0) old_build = old.substr(6, old.find('\n') - 6);
    if (FILE* f = _wfsopen(path.c_str(), L"wb", _SH_DENYNO)) {
        fwrite(text.data(), 1, text.size(), f);
        fclose(f);
    }
    if (!old_build.empty() && old_build != build) {
        const std::vector<std::string> a = report_lines(old), b = report_lines(text);
        const std::unordered_set<std::string> sa(a.begin(), a.end()), sb(b.begin(), b.end());
        std::string diff;
        for (const std::string& l : a)
            if (!sb.count(l)) diff += "  - " + l + "\n";
        for (const std::string& l : b)
            if (!sa.count(l)) diff += "  + " + l + "\n";
        if (FILE* f = _wfsopen((dir + L"game_changes.log").c_str(), L"ab", _SH_DENYNO)) {
            const std::string h = std::string(head).substr(std::string(head).find("written ") + 8);
            fprintf(f, "== %s   game build %s -> %s (%s)\n%s\n", h.substr(0, h.find('\n')).c_str(), old_build.c_str(), build.c_str(),
                    g_dedicated ? "server" : "game", diff.empty() ? "  (nothing FlameKit uses changed)\n" : diff.c_str());
            fclose(f);
        }
        say(fklog::kWarn, "game report: the game is a new build (%s, was %s): what changed is in game_changes.log", build.c_str(), old_build.c_str());
    }
    say(fklog::kInfo, "game report: game_report.txt written (build %s)", build.c_str());
}

bool fk_custom_blocks_load(bool dedicated) {
    g_dedicated = dedicated;
    if (dedicated) backup_world_if_new_game_version();
    // (2026-12-01) the game data fields by name, from the game's own type data (game_layout.hpp). A server without its
    // item or world fields would load the world without FlameKit's blocks (and lose them at the next save): stopped.
    say(fksw::list() == "none" ? fklog::kInfo : fklog::kWarn, "switches (fk_switches.txt): off: %s", fksw::list().c_str());
    gl::init(dedicated);
    sig::set_server(dedicated);
    {  // (2026-12-01, plan A) the engine's offsets from the game's code
        const std::string lines = eng::init(dedicated);
        size_t at = 0;
        while (at < lines.size()) {
            const size_t end = lines.find('\n', at);
            const std::string l = lines.substr(at, end - at);
            say(l.find("NOT known") != std::string::npos ? fklog::kError : fklog::kInfo, "%s", l.c_str());
            at = end == std::string::npos ? lines.size() : end + 1;
        }
    }
    if (dedicated && !E.reg) fail_safe_stop("the game's registries were not found in its code (a game update)");
    if (dedicated && !gl::ok(gl::kItems)) fail_safe_stop("the game's item fields were not all found in its type data (a game update)");
    if (dedicated && !gl::ok(gl::kWorld)) fail_safe_stop("the voxel world's material table was not found in the game's type data (a game update)");
    if (!parse_all()) {
        say(fklog::kError, "the block GUIDs did not parse: FlameKit's blocks are off");
        write_game_report();
        return false;
    }
    read_source_sizes();
    g_find_item = reinterpret_cast<Finder>(sig::addr(sig::kFindItem));
    // (2026-12-01) the material insert reads placeVoxelMaterialId at the place the type data gives (0x454 in 1287369,
    // 0x458 in 1313305): the two must agree, or the insert is not used
    g_find_mat = reinterpret_cast<Finder>(sig::addr(sig::kFindMat));
    if (g_find_mat && (!gl::ok(gl::kItems) || sig::cap(sig::kFindMat, 0) != LY.eq_place_mat_id)) {
        say(fklog::kWarn, "the material map insert reads +0x%llx, the type data says placeVoxelMaterialId is at +0x%x: not used",
            static_cast<unsigned long long>(sig::cap(sig::kFindMat, 0)), LY.eq_place_mat_id);
        g_find_mat = nullptr;
    }
    g_find_recipe = reinterpret_cast<Finder>(sig::addr(sig::kFindRecipe));
    if (g_find_recipe && (!gl::ok(gl::kRecipes) || sig::cap(sig::kFindRecipe, 0) != LY.recipe_id)) g_find_recipe = nullptr;
    g_find_shape = reinterpret_cast<Finder>(sig::addr(sig::kFindShape));
    say(fklog::kInfo, "the game's own map inserts: items %s, materials %s, recipes %s, shapes %s", g_find_item ? "found" : "NOT found",
        g_find_mat ? "found" : "NOT found", g_find_recipe ? "found" : "NOT found", g_find_shape ? "found" : "NOT found");
    const bool items = sig::hook(sig::kItemUpdate,
        reinterpret_cast<void*>(&item_update_detour), reinterpret_cast<void**>(&g_item_update));
    if (!items) {
        // without the item hook nothing else is done: recipes or menu entries for items that do not exist would break things
        fkstat::set("Blocks & materials", false, fkstat::kNotFound);
        say(fklog::kError, "the item registry update was not found: FlameKit's blocks are off (blocks in inventories are removed by the game)");
        write_game_report();
        return false;
    }
    const bool recipes = sig::hook(sig::kRecipeUpdate,
        reinterpret_cast<void*>(&recipe_update_detour), reinterpret_cast<void**>(&g_recipe_update));
    const bool pools = sig::hook(sig::kPoolUpdate,
        reinterpret_cast<void*>(&pool_update_detour), reinterpret_cast<void**>(&g_pool_update));
    const bool shapes = sig::hook(sig::kShapeUpdate,
        reinterpret_cast<void*>(&shape_update_detour), reinterpret_cast<void**>(&g_shape_update));
    const bool dig = sig::hook(sig::kDigUpdate,
        reinterpret_cast<void*>(&dig_update_detour), reinterpret_cast<void**>(&g_dig_update));
    say(fklog::kInfo, "hooks: items on, recipes %s, build menu %s, shapes %s, digging %s", recipes ? "on" : "OFF", pools ? "on" : "OFF",
        shapes ? "on" : "OFF", dig ? "on" : "OFF");
    {
        std::string miss;  // (the load screen) what is not hooked
        const std::pair<bool, const char*> parts[] = {{recipes, "recipes"}, {pools, "build menu"}, {shapes, "shapes"}, {dig, "digging"}};
        for (const auto& pr : parts)
            if (!pr.first) miss += (miss.empty() ? "no " : ", no ") + std::string(pr.second);
        fkstat::set("Blocks & materials", true, miss);
    }
    const bool own = !fksw::off("blocks.ownbit") && sig::hook(sig::kOwnBit,
        reinterpret_cast<void*>(&own_bit_detour), reinterpret_cast<void**>(&g_own_bit));
    say(own ? fklog::kInfo : fklog::kWarn, "removing: FlameKit's building blocks %s", own ? "give themselves back, one per voxel" : "could NOT be changed (a game update?): 20 voxels give one");
    if (dedicated) {
        // (2026-11-30 22:02) the server saves the world: its voxel world table gets FlameKit's own material GUIDs too
        // (world_materials, through the resource resolve hooked from the key lookup), so saves name FlameKit's voxels
        const bool keys = sig::hook(sig::kKeyLookup,
            reinterpret_cast<void*>(&key_lookup_detour), reinterpret_cast<void**>(&g_key_lookup));
        say(keys ? fklog::kInfo : fklog::kWarn, "hooks (this server): resource key lookup %s", keys ? "on (own material GUIDs in the world table)" : "OFF");
        if (!keys) fail_safe_stop("the game's resource key lookup was not found: its code changed");
    }
    if (!dedicated) {
        const bool names = sig::hook(sig::kLoca,
            reinterpret_cast<void*>(&loca_detour), reinterpret_cast<void**>(&g_loca));
        const bool en = sig::hook(sig::kLocaEn,
            reinterpret_cast<void*>(&loca_en_detour), reinterpret_cast<void**>(&g_loca_en));
        const bool tag = sig::hook(sig::kLocaTag,
            reinterpret_cast<void*>(&loca_tag_detour), reinterpret_cast<void**>(&g_loca_tag));
        say(fklog::kInfo, "hooks (this game): names (own language) %s, names (text entries) %s", en ? "on" : "OFF", tag ? "on" : "OFF");
        const bool u1 = sig::hook(sig::kUnlock1,
            reinterpret_cast<void*>(&unlock1_detour), reinterpret_cast<void**>(&g_unlock1));
        const bool u2 = sig::hook(sig::kUnlock2,
            reinterpret_cast<void*>(&unlock2_detour), reinterpret_cast<void**>(&g_unlock2));
        const bool u3 = sig::hook(sig::kUnlock3,
            reinterpret_cast<void*>(&unlock3_detour), reinterpret_cast<void**>(&g_unlock3));
        say(fklog::kInfo, "hooks (this game): recipe unlock checks %s, %s, %s", u1 ? "on" : "OFF", u2 ? "on" : "OFF", u3 ? "on" : "OFF");
        const bool onhand = sig::hook(sig::kMatAdd,
            reinterpret_cast<void*>(&mat_add_detour), reinterpret_cast<void**>(&g_mat_add));
        say(fklog::kInfo, "hooks (this game): materials on hand lists can grow %s", onhand ? "on" : "OFF (more than 64 kinds of one category would crash the game)");
        const bool rebuilt = sig::hook(sig::kOnHandRebuild,
            reinterpret_cast<void*>(&onhand_rebuild_detour), reinterpret_cast<void**>(&g_onhand_rebuild));
        say(rebuilt ? fklog::kInfo : fklog::kWarn, "hooks (this game): materials on hand rebuild watched (\"build menu: materials on hand rebuilt\" lines) %s",
            rebuilt ? "on" : "OFF");
        const int grows = hook_grow_functions();
        say(grows ? fklog::kInfo : fklog::kWarn, "hooks (this game): %d grow functions of 64-entry lists (materials on hand)", grows);
        const bool recent = sig::hook(sig::kRecentInsert,
            reinterpret_cast<void*>(&recent_insert_detour), reinterpret_cast<void**>(&g_recent_insert));
        say(recent ? fklog::kInfo : fklog::kWarn, "hooks (this game): materials last picked or made keep 64 kinds (the oldest goes) %s",
            recent ? "on" : "OFF (a 65th kind of one category stops the game)");
        {
            std::string test;  // (2026-12-03) the list test build only (list_test_config.h FK_LIST_TEST 1); nothing in a release
            if (fk_list_test_start(&test) >= 0) say(fklog::kWarn, "%s", test.c_str());
        }
        g_row_fill = reinterpret_cast<RowFill>(sig::addr(sig::kRowFill));
        const bool keys = sig::hook(sig::kKeyLookup,
            reinterpret_cast<void*>(&key_lookup_detour), reinterpret_cast<void**>(&g_key_lookup));
        const bool mg1 = keys && sig::hook(sig::kModelGet1, reinterpret_cast<void*>(&model_get1_detour), reinterpret_cast<void**>(&g_model_get1));
        // (owner 14:56: with its own voxelObject GUID the 6m/8m shapes found no materials, and the preview did not
        // change: the game resolves that GUID somewhere else too) OFF until that is found: the items keep the 4 m one
        // (15:16: with the new GUID the game never asked for it, and the preview stayed 4 m: the preview is not this) OFF
        g_preview_on = false && keys && mg1;
        // (15:35) the key hooks stay on to log which lookups happen (the items keep the 4 m GUID)
        say(fklog::kInfo, "hooks (this game): resource key lookup %s, preview model getter %s", keys ? "on" : "OFF", mg1 ? "on" : "OFF");
        if (!g_row_fill) say(fklog::kWarn, "build menu rows: the game's row filler was not found");
        const bool big_rows = g_row_fill && patch_menu_rows();
        say(big_rows ? fklog::kInfo : fklog::kWarn, "build menu: FlameKit's rows (8m, 4m Round, 8m Round, Cubes, Extras) %s", big_rows ? "on" : "OFF (the patch place was not found)");
        fkstat::set("Build menu rows", big_rows, big_rows ? std::string() : std::string(fkstat::kNotFound));
        if (patch_preview_steps())
            say(fklog::kInfo, "build preview distance: Q + mouse wheel goes up to %u steps (the game's own cap is 3)", unsigned(kPreviewSteps));
        hook_preview_cells();
        if (patch_preview_scratch())
            say(fklog::kInfo, "preview size: the aiming preview's scratch is %u MB (the game's own is 1 MB)", unsigned(kPreviewScratch >> 20));
        const bool rows = kShapeCopies && sig::hook(sig::kRowFill,
            reinterpret_cast<void*>(&shape_row_detour), reinterpret_cast<void**>(&g_shape_row));
        // (kShapeCopies false since 2026-11-30, owner's option 2: FlameKit's ground materials use the game's own ground shapes)
        if (kShapeCopies)
            say(rows ? fklog::kInfo : fklog::kWarn, "hooks (this game): build menu shape rows %s", rows ? "on" : "OFF (FlameKit's shape copies are not in the menu)");
        const bool icons = sig::hook(sig::kItemIcons,
            reinterpret_cast<void*>(&tex_detour), reinterpret_cast<void**>(&g_tex));
        load_texture_slots();  // (2026-11-30) FlameKit's own textures: before the game reads any
        // (2026-11-30 17:45) FlameKit's new textures and (18:05) its own icons: entries in the game's content index
        const bool hook_ok_content_table = hook_content_table() && hook_stream_lookup();
        say(hook_ok_content_table ? fklog::kInfo : fklog::kWarn, "hooks (this game): content index %s",
            hook_ok_content_table ? "on" : "OFF (FlameKit's own textures and icons are missing)");
        const bool reads = (icons || g_tex_ready.load()) && hook_ok_content_table &&
                           hook_import("ReadFile", reinterpret_cast<void*>(&read_detour), reinterpret_cast<void**>(&g_read)) &&
                           hook_import("GetQueuedCompletionStatus", reinterpret_cast<void*>(&gqcs_detour), reinterpret_cast<void**>(&g_gqcs));
        // (2026-12-03) the same reads on Windows 11 (IoRing): without them FlameKit's pictures are wrong there
        const bool ring = reads && hook_ring_reads();
        say(ring ? fklog::kInfo : fklog::kWarn, "hooks (this game): picture reads through IoRing (Windows 11) %s",
            ring ? "on" : "OFF (on Windows 11 FlameKit's icons and block textures would be wrong)");
        say(fklog::kInfo, "hooks (this game): names %s, icons %s, picture reads %s", names ? "on" : "OFF", icons ? "on" : "OFF", reads ? "on" : "OFF");
        const bool lists = icons && find_icon_list_functions();
        if (icons && !lists) say(fklog::kWarn, "hooks (this game): the UI texture list's functions were not found: the blocks show their sources' icons");
        if (reads && lists && hook_ok_content_table) std::thread([] { fklog::guarded("blocks icon", find_donor); }).detach();
        else g_donor_state = 2;
        if (!reads) g_tex_ready = false;
    }
    g_ok = true;
    write_game_report();
    return true;
}
