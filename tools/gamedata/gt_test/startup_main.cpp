// FlameKit's start-up checks, run offline against a game exe (2026-12-01): the same code the DLL runs at start
// (game_types, game_layout, fk_sig, engine_offsets), with the exe mapped at its image base. Prints what FlameKit would
// log and decide; exit code 0 only if a server would start (no safety stop) and every part for that process is on.
//   startup_test <exe> [server]
#include <sys/mman.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include "gt_test_win.h"
#include "../../../flamekit_native/src/engine_offsets.hpp"
#include "../../../flamekit_native/src/fk_sig.hpp"
#include "../../../flamekit_native/src/game_layout.hpp"
const void* g_test_base = nullptr;
int main(int argc, char** argv) {
    FILE* f = fopen(argv[1], "rb"); std::vector<uint8_t> d; uint8_t b[1 << 16]; size_t r;
    while ((r = fread(b, 1, sizeof b, f)) > 0) d.insert(d.end(), b, b + r); fclose(f);
    auto* dos = (IMAGE_DOS_HEADER*)d.data(); auto* nt = (IMAGE_NT_HEADERS64*)(d.data() + dos->e_lfanew);
    uint64_t base = nt->OptionalHeader.ImageBase, size = nt->OptionalHeader.SizeOfImage;
    void* m = mmap((void*)base, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (m != (void*)base) { printf("mmap failed\n"); return 1; }
    memcpy(m, d.data(), 0x1000);
    auto* sh = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        memcpy((uint8_t*)m + sh[i].VirtualAddress, d.data() + sh[i].PointerToRawData, std::min(sh[i].SizeOfRawData, sh[i].Misc.VirtualSize ? sh[i].Misc.VirtualSize : sh[i].SizeOfRawData));
    g_test_base = m;
    const bool server = argc > 2;
    // the same order as fk_custom_blocks_load
    gl::init(server);
    sig::set_server(server);
    printf("%s", eng::init(server).c_str());
    const eng::Engine& E = eng::E;
    const gl::Layout& L = gl::L;
    int fails = 0;
    auto check = [&](bool okv, const char* what) { printf("%-70s %s\n", what, okv ? "ok" : "FAIL"); if (!okv) ++fails; };
    // the server's safety stops (fk_custom_blocks_load)
    check(E.reg, "registries and hash maps known (else: SAFETY STOP on a server)");
    check(gl::ok(gl::kItems), "item fields known (else: SAFETY STOP on a server)");
    check(gl::ok(gl::kWorld), "world material table known (else: SAFETY STOP on a server)");
    check(E.rs, "resource system known (else: the server's safety check stops it later)");
    // the finders' cross-checks
    check(sig::ok(sig::kFindMat) && sig::cap(sig::kFindMat, 0) == L.eq_place_mat_id, "material map insert agrees with placeVoxelMaterialId");
    check(sig::ok(sig::kFindRecipe) && sig::cap(sig::kFindRecipe, 0) == L.recipe_id, "recipe map insert agrees with recipeId");
    check(sig::ok(sig::kFindItem) && sig::ok(sig::kFindShape), "item and shape map inserts found");
    for (int g = 0; g < gl::kGroupCount; ++g)
        if (!(server && g == gl::kMenu)) check(gl::ok((gl::Group)g), (std::string("field group: ") + gl::group_name((gl::Group)g)).c_str());
    if (!server) {
        check(E.icons, "UI texture list");
        check(E.renderer, "renderer texture map");
        check(E.rows, "build menu rows");
        check(E.holder, "preview holder");
    }
    for (int i = 0; i < sig::kCount; ++i) (void)sig::addr((sig::Id)i);
    std::string rep = sig::report();
    int missing = 0;
    for (size_t at = 0; (at = rep.find("NOT FOUND", at)) != std::string::npos; ++at) ++missing;
    for (size_t at = 0; (at = rep.find("AMBIGUOUS", at)) != std::string::npos; ++at) ++missing;
    check(missing == 0, "every signature used by this process found exactly once");
    printf("engine: state +0x%x items +0x%x resmap +0x%x mats +0x%x recipes +0x%x workshops +0x%x pools +0x%x shapes +0x%x dig +0x%x\n",
           E.reg_state, E.reg_items, E.reg_resmap, E.reg_mats, E.reg_recipes, E.reg_workshops, E.reg_pools, E.reg_shapes, E.reg_dig);
    printf("engine: map {bits +0x%x cap +0x%x keys +0x%x vals +0x%x count +0x%x} rs +0x%x/+0x%x icons +0x%x/+0x%x/+0x%x renderer +0x%x rows 0x%x@0x%x holder +0x%x/+0x%x\n",
           E.km_bits, E.km_cap, E.km_keys, E.km_vals, E.km_count, E.rs_request, E.rs_get, E.ui_icons, E.ui_icons_state, E.ui_icon_entries,
           E.rnd_map, E.menu_row, E.menu_count_at, E.holder_list, E.holder_bits);
    printf("RESULT: %s (%d failed)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
