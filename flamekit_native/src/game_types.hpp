// FlameKit's own reader of the game's reflection data, inside the game (2026-12-01; owner 08:39 "Do B.. this mod needs
// to be more flexible against game updates"). The game describes its data types (items, recipes, materials, ...) in
// static descriptors in its exe; FlameKit reads them at start and asks for a field's offset BY NAME, so a game update
// that moves fields (as 1313305 did: ItemInfo's equipment grew 4 bytes) does not break FlameKit. Written from the
// documented descriptor layout (EMF's re_reflection.md, MIT); no EMF code. Same logic as tools/gamedata/exe_types.py.
#pragma once
#include <cstddef>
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

// (2026-12-02, EMF replacement phase 2: the Lua host's decoder, fk_lua_data.cpp) the descriptors themselves.
// A Type is a descriptor's address (0 = none); every reader checks it is one first.
using Type = uintptr_t;
enum Kind : uint8_t {
    kBool = 0x01, kU8, kS8, kU16, kS16, kU32, kS32, kU64, kS64, kF32, kF64, kEnum, kBits8, kBits16, kBits32, kBits64,
    kTypedef = 0x11, kStruct, kStaticArray, kDsArray, kDsString, kDsOptional, kDsVariant, kBlobArray, kBlobString,
    kBlobOptional, kBlobVariant, kObjectReference, kGuid = 0x1D
};
// By qualified name ("keen::ecs::Faction"), or a short one ("Faction": keen::ecs:: first, then keen::, then the one
// type of any namespace with that name). 0 if none.
Type find(const char* name);
Type by_hash(uint32_t hash);  // by the hash the ECS uses (FNV-1a-32 of the qualified name)
uint8_t kind(Type t);         // the low byte of the kind word
uint32_t size(Type t);
uint32_t elements(Type t);    // a static array's element count (the descriptor's count)
Type inner(Type t);           // a struct's base, an array's element, an enum's integer, a typedef's target
uint32_t hash(Type t);
const char* name(Type t, size_t* len);   // the short name ("Faction")
const char* qname(Type t, size_t* len);  // the qualified name
Type resolve(Type t);         // through typedefs
// A field of a struct by name (its bases included): offset and type. False if none.
bool member(Type t, const char* name, size_t len, uint32_t* offset, Type* field_type);
// The fields of a struct in memory order, its bases' first: index i of count_fields (false past the end)
uint32_t count_fields(Type t);
bool field_at(Type t, uint32_t i, const char** name, size_t* len, uint32_t* offset, Type* field_type);
// Whether t is (derived from) keen::ecs::Component / an event (keen::ecs::Event or GameEvent)
bool is_component(Type t);
bool is_event(Type t);
bool groups();  // whether the registry's "ecs.component" / "ecs.event" groups were found (else: by inheritance)
}  // namespace gt
