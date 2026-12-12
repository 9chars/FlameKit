// Where the game keeps the fields FlameKit reads and writes in its data (2026-12-01; owner 08:39 "Do B.. this mod needs
// to be more flexible against game updates"). Every offset here is looked up BY NAME in the game's own type data
// (game_types.hpp) when FlameKit starts, so a game update that moves fields (1313305 moved most of ItemInfo by 4 bytes)
// is followed without a new FlameKit. The values of build 1287369 are kept next to each name only to log what moved.
//
// A field whose name is not found any more (renamed or removed) leaves its group off: the features that use that group
// do nothing, and on a dedicated server FlameKit stops the server before the world loads (as the safety check does),
// because a world loaded without FlameKit's blocks loses them.
//
// Engine objects that are not game data (the registries, the UI managers, the renderer) are not in the type data; their
// offsets stay fixed in the code and are checked by the code patterns their hooks are found with.
#pragma once
#include <cstdint>
#include <string>

namespace gl {

enum Group {
    kItems,    // keen::ItemInfo and its equipment (FlameKit's block items and shapes)
    kRecipes,  // keen::RecipeInfo (FlameKit's recipes)
    kShapes,   // build menu material lists and block shapes (VoxelBlueprintMaterialPool, VoxelBlueprintItem, VoxelModelResource)
    kTerra,    // digging and removing (TerraformingEfficiencyRegistryResource)
    kMenu,     // the crafting menu (FbUiBundle)
    kWorld,    // the voxel world's material table, sounds (VoxelWorldResource, Game38SharedResources)
    kRender,   // block textures (RenderDataBlock)
    kDetails,  // item details for FlameKit's panel (rarity, category, levels)
    kGroupCount
};

struct Layout {
    // keen::ItemInfo
    uint32_t item_size;
    int item_id, item_guid, item_name, item_desc, item_rarity, item_category, item_category2, item_levels;
    int eq_repeat, eq_cursor_plain, eq_cursor_plain_end, eq_cursor_vfx, eq_vert_offset, eq_is_building, eq_place_mat,
        eq_place_mat_id, eq_voxel_object, eq_terrain_object, eq_blueprint_config, eq_pool, eq_max_dist, eq_max_hdist,
        eq_place_min, eq_place_max, eq_snap_min, eq_snap_max, eq_colliders;
    int item_tags, item_debug_name;
    uint32_t tag_size;
    // keen::RecipeInfo, its inputs (RecipeInputResource) and output (RecipeItemStackResource)
    uint32_t recipe_size;
    int recipe_guid, recipe_id, recipe_station, recipe_in, recipe_out, recipe_props, recipe_debug_name;
    uint32_t in_size, out_size, prop_size;
    int in_guid, in_id, in_count, in_category, out_guid, out_id, out_count;
    uint32_t in_category_size;
    // keen::VoxelBlueprintMaterialPool, VoxelBlueprintItem, VoxelModelResource
    int pool_slot, pool_id, pool_materials, pool_debug_name;
    int bpi_id, bpi_size, bpi_data, bpi_compressed;
    uint32_t bpi_bytes;
    int registry_blueprints;  // keen::ItemRegistryResource
    int model_size, model_data, model_terrain;
    uint32_t model_bytes;
    // keen::TerraformingEfficiencyRegistryResource, TerrainTerraformingConfig, BuildingTerraformingConfig
    int terra_terrain, terra_building;
    uint32_t tcfg_size, bcfg_size;
    int tcfg_material, tcfg_item, tcfg_hardness, tcfg_rate, tcfg_health, tcfg_knowledge, tcfg_damage;
    int bcfg_material, bcfg_item, bcfg_knowledge, bcfg_feedback;
    uint32_t knowledge_size;
    // keen::FbUiBundle .menu.crafting.recipes (FbUiCraftingRecipeCollection), its groups and sets
    int ui_recipes;
    uint32_t ui_bundle_size, group_size, set_size, tree_size;
    int coll_workshops, coll_trees, tree_groups, group_id, group_icon, group_label, group_sets, set_label, set_id, set_entries;
    // keen::VoxelWorldResource, Game38SharedResources
    int world_material_guids, shared_feedback_ids, server_feedback_ids;  // (the code needs these two equal)
    // keen::GiVoxelBuildingMaterialResource (its dataBlock's data: GiVoxelBuildingMaterial entries, top/side/bottom)
    int gi_data, gi_count, gim_top, gim_side, gim_bottom, gim_albedo, gim_emissive;
    uint32_t gim_size;
    // keen::RenderDataBlock, RenderDataBlockTextureParameter
    int blend_layers, blend_block;  // keen::BuildingMaterialBlendingResource
    int ground_tex_block;           // keen::WorldMaterialBlending2Resource
    int rdb_data, rdb_patches, rdb_textures, rdb_feedbacks;
    uint32_t tex_size;
    int tex_width, tex_height, tex_levels, tex_content, tex_ranges, tex_name;
    // keen::BuildingMaterialParametersResource (2026-12-05, the Marijuana Wallpaper's trim): per building material its
    // BuildingMaterialParameters {mapping, edgeOnlySide, decoObjectRules}: the 3D objects the game grows along its edges
    int bmp_materials, bmp_rules;
    uint32_t bmp_size;
};

extern Layout L;

// Fills L from the game's type data (once; logs what it found and what moved). False if any group is off. A dedicated
// server (server true) has no menus: the crafting menu's fields are not looked for there (that group stays off, quietly).
bool init(bool server = false);
bool ok(Group g);
// (2026-12-03, the load screen) the game's fields FlameKit looks for by name in this process, and how many it found.
void counts(int* found, int* total);
const char* group_name(Group g);
// The report's lines: every group (on / OFF) and every field (its value, its 1287369 value, moved / NOT FOUND).
std::string report();

}  // namespace gl
