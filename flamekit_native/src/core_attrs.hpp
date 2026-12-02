// core_attrs.hpp (2026-12-02, EMF replacement part 2): FlameKit's own emf.attribute_add, through the game's own
// attribute code (EMF's attribute functions are off on game build 1313305). Unlimited Stamina, the mana refill.
#pragma once
#include <cstdint>

namespace fkattrs {

// Finds the game's attribute add (once). False: logged why (then EMF's attribute_add is used, where it works).
bool install();
bool available();
// The game's attribute add on entity `entity`'s attribute `key` (EMF_ATTR ids: health 0x8EB84995, max_health 0xDC8358BE,
// stamina 0x04B6AA8B, max_stamina 0xF443C410, mana 0x6AA2574E, max_mana 0x17536777) by `delta`, in world `world` (an
// EmfWorld*). Only on the world's step thread (the Lua host's on_tick and callbacks). False: not done.
bool add(void* world, uint32_t entity, uint32_t key, int32_t delta);
// The value of entity `entity`'s attribute `key` (its slot from the game's attribute registry). False: not known.
bool get(void* world, uint32_t entity, uint32_t key, int64_t* value);

}  // namespace fkattrs
