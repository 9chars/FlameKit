// The engine's own objects: their offsets read from the game's code (2026-12-01, plan A; see custom_blocks.cpp).
// The registries, the hash maps, the UI texture list, the renderer's texture map, the build menu's rows and the preview
// holder are engine objects, not in the game's type data. Their offsets are read from the instructions that use them
// (game_sigs.inc: the captures) and checked against each other; a part that is missing or does not agree stays OFF.
// Its own file so tools/gamedata/gt_test runs exactly this code against game exes offline.
#pragma once
#include <string>

namespace eng {

struct Engine {
    bool reg = false;      // the registries and the hash map layout (every block feature needs these)
    bool rs = false;       // the resource system's two functions (the crafting menu, the key lookup)
    bool icons = false;    // the UI texture list (FlameKit's own icons)
    bool renderer = false; // the renderer's texture map (FlameKit's own textures)
    bool rows = false;     // the build menu's rows (FlameKit's own rows: 8m, 4m Round, 8m Round, Cubes, Extras)
    bool holder = false;   // the preview holder's cell list (big previews)
    int reg_state = 0, reg_items = 0, reg_resmap = 0, reg_mats = 0, item_resource = 0;  // the item registry
    int recipe_resource = 0, recipe_rs = 0, reg_recipes = 0, reg_workshops = 0;         // the recipe registry
    int pool_resource = 0, reg_pools = 0, shape_resource = 0, reg_shapes = 0, reg_dig = 0;
    int km_bits = 8, km_cap = 0x10, km_keys = 0x28, km_vals = 0x40, km_count = 0x54;     // a hash map's fields
    int rs_request = 0, rs_get = 0;
    int ui_icons = 0, ui_icons_state = 0, ui_icon_entries = 0;
    int rnd_map = 0;
    int menu_row = 0, menu_count_at = 0;
    int holder_list = 0, holder_bits = 0;
};

extern Engine E;
// Reads and checks every engine offset (once). `server`: a dedicated server (no UI parts). Returns the log lines.
std::string init(bool server);

}  // namespace eng
