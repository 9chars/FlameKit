// FlameKit's table of named game fields (see game_layout.hpp).
#include "game_layout.hpp"

#ifdef GT_TEST
#include "gt_test_log.h"  // (tools/gamedata/gt_test: the log as printf, on Linux)
#else
#include "fk_log.hpp"
#endif
#include "game_types.hpp"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>

namespace gl {

Layout L{};

namespace {
struct Entry {
    Group group;
    void* out;         // an int (offset) or a uint32_t (size)
    bool size;         // the type's size (path unused)
    const char* type;  // its qualified name
    const char* path;  // the field's path; alternatives separated by '|' (a field the game renamed)
    int was;           // its value in build 1287369 (only for the log)
};

#define OFF(g, var, type, path, was) {g, &L.var, false, type, path, was}
#define SIZE(g, var, type, was) {g, &L.var, true, type, nullptr, was}

const Entry kEntries[] = {
    // FlameKit's block items and shapes are copies of game items with these fields changed
    SIZE(kItems, item_size, "keen::ItemInfo", 0x828),
    OFF(kItems, item_id, "keen::ItemInfo", "itemId", 0x0),
    OFF(kItems, item_guid, "keen::ItemInfo", "objectId", 0x4),
    OFF(kItems, item_name, "keen::ItemInfo", "name", 0x48),
    OFF(kItems, item_desc, "keen::ItemInfo", "description", 0x68),
    OFF(kItems, eq_repeat, "keen::ItemInfo", "equipment.repeatActionWhenPressed", 0x105),
    OFF(kItems, eq_cursor_plain, "keen::ItemInfo", "equipment.cursorConfig.autoCenterPivot", 0x17c),
    OFF(kItems, eq_cursor_plain_end, "keen::ItemInfo", "equipment.cursorConfig.allowedVoxels", 0x1b8),
    OFF(kItems, eq_cursor_vfx, "keen::ItemInfo", "equipment.cursorVfx", 0x38c),
    OFF(kItems, eq_vert_offset, "keen::ItemInfo", "equipment.defaultVerticalPlacementOffset", 0x3a0),
    OFF(kItems, eq_max_dist, "keen::ItemInfo", "equipment.maxDistance", 0x3ac),
    OFF(kItems, eq_max_hdist, "keen::ItemInfo", "equipment.maxHorizontalDistance", 0x3b0),
    OFF(kItems, eq_place_min, "keen::ItemInfo", "equipment.placementAABBmin", 0x3d0),
    OFF(kItems, eq_place_max, "keen::ItemInfo", "equipment.placementAABBmax", 0x3dc),
    OFF(kItems, eq_snap_min, "keen::ItemInfo", "equipment.snappingAABBmin", 0x3e8),
    OFF(kItems, eq_snap_max, "keen::ItemInfo", "equipment.snappingAABBmax", 0x3f4),
    OFF(kItems, eq_colliders, "keen::ItemInfo", "equipment.placementColliders", 0x400),
    OFF(kItems, eq_is_building, "keen::ItemInfo", "equipment.voxelData.isBuildingVoxel", 0x440),
    OFF(kItems, eq_place_mat, "keen::ItemInfo", "equipment.voxelData.placeVoxelMaterial", 0x444),
    OFF(kItems, eq_place_mat_id, "keen::ItemInfo", "equipment.voxelData.placeVoxelMaterialId", 0x454),
    OFF(kItems, eq_voxel_object, "keen::ItemInfo", "equipment.voxelObject", 0x458),
    OFF(kItems, eq_terrain_object, "keen::ItemInfo", "equipment.terrainVoxelObject", 0x468),
    OFF(kItems, eq_blueprint_config, "keen::ItemInfo", "equipment.voxelBlueprintConfig", 0x494),
    OFF(kItems, eq_pool, "keen::ItemInfo", "equipment.voxelBlueprintMaterialPool", 0x4a4),
    OFF(kItems, item_tags, "keen::ItemInfo", "tags", 0x5e0),
    OFF(kItems, item_debug_name, "keen::ItemInfo", "debugName", 0x820),
    SIZE(kItems, tag_size, "keen::ItemTagWeight", 0x18),
    // FlameKit's recipes are copies of game recipes
    SIZE(kRecipes, recipe_size, "keen::RecipeInfo", 0xa8),
    OFF(kRecipes, recipe_guid, "keen::RecipeInfo", "recipeGuid", 0x0),
    OFF(kRecipes, recipe_id, "keen::RecipeInfo", "recipeId", 0x10),
    OFF(kRecipes, recipe_station, "keen::RecipeInfo", "workshopId", 0x24),
    OFF(kRecipes, recipe_in, "keen::RecipeInfo", "input", 0x28),
    OFF(kRecipes, recipe_out, "keen::RecipeInfo", "output", 0x30),
    OFF(kRecipes, recipe_props, "keen::RecipeInfo", "requiredProps", 0x40),
    OFF(kRecipes, recipe_debug_name, "keen::RecipeInfo", "debugName", 0x78),
    SIZE(kRecipes, in_size, "keen::RecipeInputResource", 0x30),
    OFF(kRecipes, in_guid, "keen::RecipeInputResource", "itemStack.itemRef", 0x0),
    OFF(kRecipes, in_id, "keen::RecipeInputResource", "itemStack.item", 0x10),
    OFF(kRecipes, in_count, "keen::RecipeInputResource", "itemStack.count", 0x14),
    OFF(kRecipes, in_category, "keen::RecipeInputResource", "inputItemCategory", 0x18),
    SIZE(kRecipes, in_category_size, "keen::RecipeInputCategoryResource", 0x18),
    SIZE(kRecipes, out_size, "keen::RecipeItemStackResource", 0x18),
    OFF(kRecipes, out_guid, "keen::RecipeItemStackResource", "itemRef", 0x0),
    OFF(kRecipes, out_id, "keen::RecipeItemStackResource", "item", 0x10),
    OFF(kRecipes, out_count, "keen::RecipeItemStackResource", "count", 0x14),  // (0.15.678: a placed object's recipe makes one)
    SIZE(kRecipes, prop_size, "keen::CraftingPropId", 0x4),
    // the build menu's material lists, the block shapes and their preview models
    OFF(kShapes, pool_slot, "keen::VoxelBlueprintMaterialPool", "equipmentSlot", 0x0),
    OFF(kShapes, pool_id, "keen::VoxelBlueprintMaterialPool", "poolId", 0x4),
    OFF(kShapes, pool_materials, "keen::VoxelBlueprintMaterialPool", "materials", 0x8),
    OFF(kShapes, pool_debug_name, "keen::VoxelBlueprintMaterialPool", "debugName", 0x10),
    SIZE(kShapes, bpi_bytes, "keen::VoxelBlueprintItem", 0x1c),
    OFF(kShapes, bpi_id, "keen::VoxelBlueprintItem", "itemId", 0x0),
    OFF(kShapes, bpi_size, "keen::VoxelBlueprintItem", "size", 0x4),
    OFF(kShapes, bpi_data, "keen::VoxelBlueprintItem", "data", 0x10),
    OFF(kShapes, bpi_compressed, "keen::VoxelBlueprintItem", "isDataCompressed", 0x18),
    OFF(kShapes, registry_blueprints, "keen::ItemRegistryResource", "blueprints", 0x18),
    OFF(kShapes, model_size, "keen::VoxelModelResource", "size", 0x0),
    OFF(kShapes, model_data, "keen::VoxelModelResource", "data", 0xc),
    OFF(kShapes, model_terrain, "keen::VoxelModelResource", "isTerrain", 0x14),
    SIZE(kShapes, model_bytes, "keen::VoxelModelResource", 0x18),
    // digging (ground materials) and removing (building materials)
    OFF(kTerra, terra_terrain, "keen::TerraformingEfficiencyRegistryResource", "terrainConfigs", 0x0),
    OFF(kTerra, terra_building, "keen::TerraformingEfficiencyRegistryResource", "buildingConfigs", 0x8),
    SIZE(kTerra, tcfg_size, "keen::TerrainTerraformingConfig", 0xb8),
    OFF(kTerra, tcfg_material, "keen::TerrainTerraformingConfig", "terrainMaterial", 0x0),
    OFF(kTerra, tcfg_item, "keen::TerrainTerraformingConfig", "terrainItem", 0x4),
    OFF(kTerra, tcfg_hardness, "keen::TerrainTerraformingConfig", "hardness", 0x14),
    OFF(kTerra, tcfg_rate, "keen::TerrainTerraformingConfig", "terrainPerLootItemExchangeRate", 0x18),
    OFF(kTerra, tcfg_health, "keen::TerrainTerraformingConfig", "healthPoints", 0x1c),
    // (1313305 renamed knowledgeQuery to worldKnowledgeQueryData, same place and type)
    OFF(kTerra, tcfg_knowledge, "keen::TerrainTerraformingConfig", "worldKnowledgeQueryData|knowledgeQuery", 0x20),
    OFF(kTerra, tcfg_damage, "keen::TerrainTerraformingConfig", "damageSusceptibility", 0x54),
    SIZE(kTerra, bcfg_size, "keen::BuildingTerraformingConfig", 0xb4),
    OFF(kTerra, bcfg_material, "keen::BuildingTerraformingConfig", "buildingMaterial", 0x0),
    OFF(kTerra, bcfg_item, "keen::BuildingTerraformingConfig", "materialItem", 0x4),
    OFF(kTerra, bcfg_knowledge, "keen::BuildingTerraformingConfig", "worldKnowledgeQueryData|knowledgeQuery", 0x20),
    OFF(kTerra, bcfg_feedback, "keen::BuildingTerraformingConfig", "materialFeedbackId", 0x4c),
    SIZE(kTerra, knowledge_size, "keen::KnowledgeQueryData", 12),
    // the crafting menu's recipe tree (in the UI bundle; 1313305 moved it from 0xf098 to 0xf670)
    OFF(kMenu, ui_recipes, "keen::FbUiBundle", "menu.crafting.recipes", 0xf098),
    SIZE(kMenu, ui_bundle_size, "keen::FbUiBundle", 81976),
    OFF(kMenu, coll_workshops, "keen::FbUiCraftingRecipeCollection", "workshops", 0x0),
    OFF(kMenu, coll_trees, "keen::FbUiCraftingRecipeCollection", "trees", 0x8),
    SIZE(kMenu, tree_size, "keen::FbUiCraftingRecipeTree", 8),
    OFF(kMenu, tree_groups, "keen::FbUiCraftingRecipeTree", "groups", 0x0),
    SIZE(kMenu, group_size, "keen::FbUiCraftingRecipeGroup", 56),
    OFF(kMenu, group_id, "keen::FbUiCraftingRecipeGroup", "groupId", 0x0),
    OFF(kMenu, group_icon, "keen::FbUiCraftingRecipeGroup", "icon", 0x10),
    OFF(kMenu, group_label, "keen::FbUiCraftingRecipeGroup", "label", 0x20),
    OFF(kMenu, group_sets, "keen::FbUiCraftingRecipeGroup", "sets", 0x30),
    SIZE(kMenu, set_size, "keen::FbUiCraftingRecipeSet", 40),
    OFF(kMenu, set_label, "keen::FbUiCraftingRecipeSet", "label", 0x0),
    OFF(kMenu, set_id, "keen::FbUiCraftingRecipeSet", "recipeSetId", 0x10),
    OFF(kMenu, set_entries, "keen::FbUiCraftingRecipeSet", "entries", 0x20),
    // the voxel world's material GUIDs, the material sounds
    OFF(kWorld, world_material_guids, "keen::VoxelWorldResource", "materialGuids", 0x1c),
    OFF(kWorld, shared_feedback_ids, "keen::Game38ClientResources", "shared.voxelMaterialFeedbackIds", 0x290),
    OFF(kWorld, server_feedback_ids, "keen::Game38ServerResources", "shared.voxelMaterialFeedbackIds", 0x290),
    OFF(kWorld, gi_data, "keen::GiVoxelBuildingMaterialResource", "dataBlock.data", 0xc),
    OFF(kWorld, gi_count, "keen::GiVoxelBuildingMaterialResource", "materialCount", 0x2c),
    SIZE(kWorld, gim_size, "keen::GiVoxelBuildingMaterial", 180),
    OFF(kWorld, gim_top, "keen::GiVoxelBuildingMaterial", "top", 0x0),
    OFF(kWorld, gim_side, "keen::GiVoxelBuildingMaterial", "side", 0x3c),
    OFF(kWorld, gim_bottom, "keen::GiVoxelBuildingMaterial", "bottom", 0x78),
    OFF(kWorld, gim_albedo, "keen::GiVoxelMaterial", "albedo", 0x0),
    OFF(kWorld, gim_emissive, "keen::GiVoxelMaterial", "emissive", 0x10),
    // the block texture tables (their files)
    OFF(kRender, blend_layers, "keen::BuildingMaterialBlendingResource", "layerCount", 0x0),
    OFF(kRender, blend_block, "keen::BuildingMaterialBlendingResource", "renderingDataBlock", 0x4),
    OFF(kRender, ground_tex_block, "keen::WorldMaterialBlending2Resource", "renderingTextureDataBlock", 0x88),
    OFF(kRender, rdb_data, "keen::RenderDataBlock", "data", 0xc),
    OFF(kRender, rdb_patches, "keen::RenderDataBlock", "patchPoints", 0x14),
    OFF(kRender, rdb_textures, "keen::RenderDataBlock", "textures", 0x1c),
    OFF(kRender, rdb_feedbacks, "keen::RenderDataBlock", "textureFeedbacks", 0x24),
    SIZE(kRender, tex_size, "keen::RenderDataBlockTextureParameter", 0x60),
    OFF(kRender, bmp_materials, "keen::BuildingMaterialParametersResource", "materials", 0x0),
    OFF(kRender, bmp_rules, "keen::BuildingMaterialParameters", "decoObjectRules", 0x4),
    SIZE(kRender, bmp_size, "keen::BuildingMaterialParameters", 0xc),
    OFF(kRender, tex_width, "keen::RenderDataBlockTextureParameter", "texture.width", 0x0),
    OFF(kRender, tex_height, "keen::RenderDataBlockTextureParameter", "texture.height", 0x2),
    OFF(kRender, tex_levels, "keen::RenderDataBlockTextureParameter", "texture.levelCount", 0x4),
    OFF(kRender, tex_content, "keen::RenderDataBlockTextureParameter", "texture.content", 0x8),
    OFF(kRender, tex_ranges, "keen::RenderDataBlockTextureParameter", "texture.mipChainContentRanges", 0x48),
    OFF(kRender, tex_name, "keen::RenderDataBlockTextureParameter", "texture.debugName", 0x50),
    // the item details FlameKit's panel shows
    OFF(kDetails, item_rarity, "keen::ItemInfo", "rarity", 0x17),
    OFF(kDetails, item_category, "keen::ItemInfo", "category", 0xcc),
    OFF(kDetails, item_category2, "keen::ItemInfo", "ammunitionType", 0xcd),
    OFF(kDetails, item_levels, "keen::ItemInfo", "itemLevelRange", 0x674),
};
#undef OFF
#undef SIZE

bool g_group_ok[kGroupCount] = {};
std::once_flag g_once;
bool g_all = false;
int g_fields_found = 0, g_fields_total = 0;  // (the load screen) fields found by name
bool g_server = false;

void fill() {
    const bool types = gt::init();
    for (bool& b : g_group_ok) b = types;
    std::string moved, missing;
    int found = 0;
    for (const Entry& e : kEntries) {
        int v = -1;
        if (g_server && e.group == kMenu) {  // (a server has no menus; its exe has no UI types)
            g_group_ok[kMenu] = false;
            if (e.size) *static_cast<uint32_t*>(e.out) = 0;
            else *static_cast<int*>(e.out) = -1;
            continue;
        }
        if (types && e.size) {
            const uint32_t s = gt::size_of(e.type);
            v = s ? static_cast<int>(s) : -1;
        } else if (types) {
            const char* p = e.path;
            while (p && *p && v < 0) {  // the alternatives in turn
                const char* bar = std::strchr(p, '|');
                const std::string one = bar ? std::string(p, bar) : std::string(p);
                v = gt::field(e.type, one.c_str());
                p = bar ? bar + 1 : nullptr;
            }
        }
        const char* what = e.size ? "(size)" : e.path;
        if (v < 0) {
            g_group_ok[e.group] = false;
            if (types) missing += std::string("\n  ") + e.type + " " + what;
        } else {
            ++found;
            if (v != e.was) {
                char t[256];
                snprintf(t, sizeof t, "\n  %s %s: 0x%x (was 0x%x)", e.type, what, v, e.was);
                moved += t;
            }
        }
        if (e.size) *static_cast<uint32_t*>(e.out) = v < 0 ? 0 : static_cast<uint32_t>(v);
        else *static_cast<int*>(e.out) = v;
    }
    // the code relies on these relations (checked, not assumed)
    if (g_group_ok[kItems] && (L.eq_cursor_plain_end <= L.eq_cursor_plain || L.eq_max_hdist != L.eq_max_dist + 4 ||
                               L.item_debug_name + 8 > static_cast<int>(L.item_size))) {
        g_group_ok[kItems] = false;
        missing += "\n  keen::ItemInfo: its fields are not in the expected order";
    }
    if (g_group_ok[kWorld] && L.shared_feedback_ids != L.server_feedback_ids) {
        g_group_ok[kWorld] = false;
        missing += "\n  Game38ClientResources / Game38ServerResources: their material sound lists are at different places";
    }
    g_fields_found = found;
    g_fields_total = 0;
    for (const Entry& e : kEntries)
        if (!(g_server && e.group == kMenu)) ++g_fields_total;
    g_all = true;
    for (int g = 0; g < kGroupCount; ++g) g_all = g_all && (g_group_ok[g] || (g_server && g == kMenu));
    if (!types) {
        FK_LOG(fklog::kError, "game layout: the game's type data was not found in its exe: FlameKit's blocks, recipes and item details are OFF");
        return;
    }
    std::string off;
    for (int g = 0; g < kGroupCount; ++g)
        if (!g_group_ok[g] && !(g_server && g == kMenu)) off += std::string(off.empty() ? "" : ", ") + group_name(static_cast<Group>(g));
    FK_LOG(g_all ? fklog::kInfo : fklog::kWarn, "game layout: %u types in the game's type data; %d of %zu fields found by name%s%s",
           gt::count(), found, sizeof kEntries / sizeof kEntries[0], g_server ? " (a server: no menu fields)" : "", moved.empty() ? "; none moved since build 1287369" : "");
    // (one line per few fields: a log line holds 2047 characters)
    for (const std::string* list : {&moved, &missing}) {
        size_t at = 0;
        while (at < list->size()) {
            size_t end = (std::min)(list->size(), at + 1500);
            if (end < list->size()) end = list->rfind('\n', end) > at ? list->rfind('\n', end) : end;
            FK_LOG(list == &moved ? fklog::kInfo : fklog::kWarn, "game layout: %s%s", list == &moved ? "moved since build 1287369:" : "NOT found (their features are OFF):",
                   list->substr(at, end - at).c_str());
            at = end;
        }
    }
    if (!off.empty()) FK_LOG(fklog::kWarn, "game layout: OFF: %s", off.c_str());
}
}  // namespace

bool init(bool server) {
    std::call_once(g_once, [server] {
        g_server = server;
        fill();
    });
    return g_all;
}
void counts(int* found, int* total) {
    init();
    if (found) *found = (std::min)(g_fields_found, g_fields_total);
    if (total) *total = g_fields_total;
}
bool ok(Group g) {
    init();
    return g >= 0 && g < kGroupCount && g_group_ok[g];
}
std::string report() {
    init();
    std::string out;
    char line[400];
    for (int g = 0; g < kGroupCount; ++g) {
        snprintf(line, sizeof line, "group %-22s %s\n", group_name(static_cast<Group>(g)),
                 g_group_ok[g] ? "on" : (g_server && g == kMenu) ? "(not on a server)" : "OFF");
        out += line;
    }
    for (const Entry& e : kEntries) {
        if (g_server && e.group == kMenu) continue;
        const int v = e.size ? static_cast<int>(*static_cast<const uint32_t*>(e.out)) : *static_cast<const int*>(e.out);
        const bool found = e.size ? v > 0 : v >= 0;
        snprintf(line, sizeof line, "%-48s %-52s %s0x%x (1287369: 0x%x)%s\n", e.type, e.size ? "(size)" : e.path, found ? "" : "NOT FOUND ",
                 found ? v : 0, e.was, found && v != e.was ? "  moved" : "");
        out += line;
    }
    return out;
}
const char* group_name(Group g) {
    static const char* const kNames[kGroupCount] = {"items", "recipes", "shapes", "digging and removing", "crafting menu",
                                                    "world materials", "block textures", "item details"};
    return g >= 0 && g < kGroupCount ? kNames[g] : "?";
}

}  // namespace gl
