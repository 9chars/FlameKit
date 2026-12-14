// fk_resources.hpp (0.15.703, 2026-12-13; owner 18:39 "full block textures", 18:40 "ok"): FLAMEKIT'S OWN RESOURCES in
// the game's resource system. See fk_resources.cpp.
#pragma once
#include <cstdint>

namespace fkres {

// The GUIDs of FlameKit's own resources all begin with these 10 bytes (the game's GUID layout): a9789d6e-e8d5-428b-a001-.
extern const uint8_t kFamily[10];

// Called the first time the game asks for a key of FlameKit's family that has no resource yet (guid: 16 bytes, the
// game's layout; type: the resource type hash). It may make the resource with put(). Never called with a lock held.
using Maker = void (*)(const uint8_t* guid, uint32_t type);
void set_maker(Maker m);

// Gives the game a resource: data (size bytes, FlameKit's memory, kept for as long as the game runs) under the key
// {guid, type, part 0}. Called again for the same key, the resource keeps its handle and gets the new data.
void put(const uint8_t* guid, uint32_t type, const uint8_t* data, uint64_t size);

// The game's own resource of a key (its data as the game holds it), for making FlameKit's from it. False when the
// game has none or the resource system is not known yet.
bool game_data(const uint8_t* guid, uint32_t type, const uint8_t** data, uint64_t* size);

// ---- for custom_blocks.cpp, which hooks the resource system's key lookup and resolve ----
using KeyFn = void* (*)(void* out, void* system, const uint8_t* key);
using ResolveFn = void* (*)(void* out, void* system, uint32_t handle);
// Once both are hooked: the game's own functions (unhooked), and the system; hooks the handle -> key function too.
void attach(void* system, KeyFn key_fn, ResolveFn resolve_fn);
// A key lookup (key: {GUID, type, part}): true when it is one of FlameKit's (out: its handle, or 0 if none).
bool key(const uint8_t* key, void* out);
// A resolve: true when the handle is one of FlameKit's (out: {data, size, flags} as the game's).
bool resolve(uint32_t handle, void* out);

}  // namespace fkres
