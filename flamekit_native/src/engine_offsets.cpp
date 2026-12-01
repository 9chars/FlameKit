// The engine's own objects: their offsets read from the game's code (see engine_offsets.hpp).
#include "engine_offsets.hpp"

#include <cstdint>
#include <cstdio>
#include <string>

#include "fk_sig.hpp"

namespace eng {

Engine E;

namespace {
bool small_off(int64_t v, int64_t hi = 0x100000) { return v > 0 && v < hi; }
// Reads and checks every engine offset (once, at start). The report (sig::report) shows every value.
}  // namespace

std::string init(bool server) {
    std::string log;
    using namespace sig;
    char why[256] = "";
    // the hash map layout: five maps the game's own code reads (items, materials, recipes, shapes, UI textures) must agree
    {
        const int64_t items = cap(kItemRegMaps, 1);
        const int64_t c[5][2] = {{cap(kFindItem, 1) - items, cap(kFindItem, 2) - items}, {cap(kFindMat, 1), cap(kFindMat, 2)},
                                 {cap(kFindRecipe, 1), cap(kFindRecipe, 2)}, {cap(kFindShape, 0), cap(kFindShape, 1)},
                                 {cap(kIconFindSlot, 1), cap(kIconFindSlot, 2)}};
        bool agree = ok(kFindItem) && ok(kFindMat) && ok(kFindRecipe) && ok(kFindShape) && cap(kFindItem, 0) == items;
        for (int i = 1; i < 5 && agree; ++i)
            if (i != 4 || ok(kIconFindSlot)) agree = c[i][0] == c[0][0] && c[i][1] == c[0][1];
        if (agree) {
            E.km_cap = static_cast<int>(c[0][0]);
            E.km_vals = static_cast<int>(c[0][1]);
            if (ok(kIconFindSlot)) {  // the rest of the layout: from the UI texture list's filling
                E.km_bits = static_cast<int>(cap(kIconFindSlot, 3));
                E.km_count = static_cast<int>(cap(kIconFindSlot, 4));
                E.km_keys = static_cast<int>(cap(kIconFindSlot, 5));
            }
        } else {
            std::string missing;
            for (Id i : {kItemRegMaps, kFindItem, kFindMat, kFindRecipe, kFindShape})
                if (!ok(i)) missing += std::string(" ") + what(i) + ";";
            snprintf(why, sizeof why, "the game's hash maps: the map inserts %s%s", missing.empty() ? "do not agree" : "were not found:",
                     missing.c_str());
        }
        // (on a server the UI list is not there: bits, count and keys keep the values every build so far had, 8 / 0x54 /
        // 0x28; they are checked by KMap::sane() on every map read)
        const bool regs = ok(kItemUpdate) && ok(kItemRegMaps) && ok(kRecipeUpdate) && ok(kRecipeMap) && ok(kWorkshopMap) &&
                          ok(kPoolUpdate) && ok(kPoolMap) && ok(kShapeUpdate) && ok(kShapeMap) && ok(kDigUpdate) && ok(kDigData);
        if (agree && regs) {
            E.reg_state = static_cast<int>(cap(kItemUpdate, 0));
            E.item_resource = static_cast<int>(cap(kItemRegMaps, 0));
            E.reg_items = static_cast<int>(items);
            E.reg_resmap = static_cast<int>(cap(kItemRegMaps, 2));
            E.reg_mats = static_cast<int>(cap(kItemRegMaps, 3));
            E.recipe_resource = static_cast<int>(cap(kRecipeUpdate, 0));
            E.recipe_rs = static_cast<int>(cap(kRecipeUpdate, 1));
            E.reg_recipes = static_cast<int>(cap(kRecipeMap, 0));
            E.reg_workshops = static_cast<int>(cap(kWorkshopMap, 0));
            E.pool_resource = static_cast<int>(cap(kPoolUpdate, 0));
            E.reg_pools = static_cast<int>(cap(kPoolMap, 0));
            E.shape_resource = static_cast<int>(cap(kShapeUpdate, 0));
            E.reg_shapes = static_cast<int>(cap(kShapeMap, 0));
            E.reg_dig = static_cast<int>(cap(kDigData, 0));
            E.reg = cap(kItemUpdate, 1) == E.reg_state + 1 && small_off(E.reg_state, 0x10000) &&
                    small_off(E.reg_items, 0x10000) && small_off(E.reg_resmap, 0x10000) && small_off(E.reg_mats, 0x10000) &&
                    small_off(E.reg_recipes, 0x10000) && small_off(E.reg_workshops, 0x10000) && small_off(E.reg_pools, 0x10000) &&
                    small_off(E.reg_shapes, 0x10000) && small_off(E.reg_dig, 0x10000) && E.km_vals > E.km_cap;
            if (!E.reg) snprintf(why, sizeof why, "the registries' offsets read from the game's code are not plausible");
        } else if (agree) {
            std::string missing;
            for (Id i : {kItemUpdate, kItemRegMaps, kRecipeUpdate, kRecipeMap, kWorkshopMap, kPoolUpdate, kPoolMap, kShapeUpdate, kShapeMap,
                         kDigUpdate, kDigData})
                if (!ok(i)) missing += std::string(" ") + what(i) + ";";
            snprintf(why, sizeof why, "the registries' updates were not all found in the game's code:%s", missing.c_str());
        }
    }
    char line[700];
    snprintf(line, sizeof line, "engine: registries and hash maps %s%s%s (items +0x%x, materials +0x%x, map capacity +0x%x, values +0x%x)\n",
             E.reg ? "read from the game's code" : "NOT known", E.reg ? "" : ": ", why, E.reg_items, E.reg_mats, E.km_cap, E.km_vals);
    log += line;
    // the resource system: request (+0x7d8 in 1287369) and the get-data function right after the next slot (+0x10)
    E.rs_request = static_cast<int>(cap(kKeyLookup, 0));
    E.rs_get = E.rs_request + 0x10;
    E.rs = ok(kKeyLookup) && small_off(E.rs_request, 0x10000) && (E.rs_request & 7) == 0;
    // the UI texture list
    E.ui_icons = static_cast<int>(cap(kIconFindSlot, 0));
    E.ui_icons_state = static_cast<int>(cap(kIconState, 0));
    E.ui_icon_entries = static_cast<int>(cap(kIconEntries, 0));
    E.icons = E.reg && ok(kIconFindSlot) && ok(kIconNewEntry) && ok(kIconState) && ok(kIconEntries) && small_off(E.ui_icons) &&
              small_off(E.ui_icons_state) && small_off(E.ui_icon_entries);
    // the renderer's texture map: its four fields must sit as a hash map's do
    {
        const int64_t base = cap(kRendererMap, 2) - E.km_bits;
        E.rnd_map = static_cast<int>(base);
        E.renderer = E.reg && ok(kRendererMap) && ok(kRendererKeys) && small_off(base) && cap(kRendererMap, 1) == base + E.km_cap &&
                     cap(kRendererMap, 0) == base + E.km_count && cap(kRendererKeys, 0) == base + E.km_keys;
    }
    // the build menu's rows: the row size and the row count's stack place
    E.menu_row = static_cast<int>(cap(kMenuRows, 0));
    E.menu_count_at = static_cast<int>(cap(kMenuRows, 1));
    E.rows = ok(kMenuRows) && E.menu_row >= 0x20 && E.menu_row <= 0x7f && small_off(E.menu_count_at, 0x4000) && (E.menu_count_at & 7) == 0;
    // the preview holder's cell list: a list {data, count +8, capacity +0x10, grow +0x18, allocator +0x20} and its bitmap
    // {data, capacity, allocator} right before its own room (+0x860 in 1287369)
    {
        const int64_t l = cap(kPreviewGrow, 0);
        E.holder_list = static_cast<int>(l);
        E.holder_bits = static_cast<int>(cap(kPreviewGrow, 2)) - 0x18;
        E.holder = ok(kPreviewGrow) && ok(kPreviewHolder) && ok(kPreviewStep) && small_off(l, 0x1000) && cap(kPreviewGrow, 1) == l + 0x18 &&
                   cap(kPreviewGrow, 3) == l + 0x20 && cap(kPreviewGrow, 4) == l + 8 && cap(kPreviewGrow, 5) == l + 0x10 &&
                   small_off(E.holder_bits, 0x4000) && cap(kPreviewGrow, 6) == 0x400;
    }
    snprintf(line, sizeof line, "engine: resource system %s%s\n", E.rs ? "ok" : "NOT known", server ? " (a server: no UI parts)" : "");
    log += line;
    if (!server) {
        snprintf(line, sizeof line, "engine: UI texture list %s, renderer map %s, build menu rows %s, preview holder %s\n",
                 E.icons ? "ok" : "NOT known", E.renderer ? "ok" : "NOT known", E.rows ? "ok" : "NOT known", E.holder ? "ok" : "NOT known");
        log += line;
    }
    return log;
}


}  // namespace eng
