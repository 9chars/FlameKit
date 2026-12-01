// FlameKit's own reader of the game's reflection data, inside the game (2026-12-01; owner 08:39 "Do B.. this mod needs
// to be more flexible against game updates"). The game describes its data types (items, recipes, materials, ...) in
// static descriptors in its exe; FlameKit reads them at start and asks for a field's offset BY NAME, so a game update
// that moves fields (as 1313305 did: ItemInfo's equipment grew 4 bytes) does not break FlameKit. Written from the
// documented descriptor layout (EMF's re_reflection.md, MIT); no EMF code. Same logic as tools/gamedata/exe_types.py.
#pragma once
#include <cstdint>

namespace gt {
// Finds the type table in this process's exe (once; about 10 ms). False if it is not found (a new layout): every
// lookup then fails and the callers keep their features off.
bool init();
bool ok();
// The offset of a field by its path ("equipment.voxelData.placeVoxelMaterialId") in a type given by its qualified
// name ("keen::ItemInfo"), a base's fields included; -1 if any part is not found.
int field(const char* type, const char* path);
// The size of a type, 0 if not found.
uint32_t size_of(const char* type);
// How many types the table has (for the log).
uint32_t count();
}  // namespace gt
