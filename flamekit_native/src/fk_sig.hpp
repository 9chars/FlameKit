// FlameKit's own code signatures (2026-12-01; owner 09:14, plans A-C: "make the mod handle these memory changes in a
// more flexible manner"). Every place FlameKit finds in the game's code is in one table, game_sigs.inc, so the start-up
// report (and tools/gamedata/check_update.py, on a new exe before the game runs) can show each one: found or not, where,
// and the numbers read from it.
//
// Pattern text: hex bytes, "??" any byte, and "[..]" a CAPTURE: bytes that may be anything (they are matched as "??")
// but are READ: the game's own numbers (a field's offset in an engine object, a stack place, a constant). The bytes
// written inside the brackets are their values in build 1287369, kept only for the report ("was"). A capture of 1 byte
// is a signed 8-bit value, of 2 bytes unsigned 16-bit, of 4 bytes signed 32-bit. Several captures may follow each other.
//
// A pattern must match exactly once in the exe's code (.text); none or more than one: "not found", and the features
// that need it stay off (logged, never a guess).
#pragma once
#include <cstdint>
#include <string>

namespace sig {

// Where a signature is used: the player's game, a dedicated server, or both (the report says "not used here" for the others).
enum Scope { kClient = 1, kServer = 2, kBoth = 3 };

enum Id : int {
#define FK_SIG(id, scope, what, pattern, offset, rel) id,
#include "game_sigs.inc"
#undef FK_SIG
    kCount
};

// Scans the exe once (every signature in one pass; about 50 ms) and returns whether `id` was found exactly once.
bool ok(Id id);
// The address the signature gives: the match + its offset (a rel32 there followed to its target if the table says so); 0 if not found.
uintptr_t addr(Id id);
// The i-th captured value (0 if not found).
int64_t cap(Id id, int i);
const char* what(Id id);
// Hooks the function at addr(id) through EMF (emf::hook_address) and remembers the result for the report.
bool hook(Id id, void* detour, void** original);
// Remembers whether a signature's feature was put to use (a patch written, a finder used) for the report.
void note_used(Id id, bool used);
// Which process this is (for the report): a dedicated server or the player's game.
void set_server(bool server);
// (2026-12-03, owner 09:15 "what's the 1 game code place not found?") A place whose pattern did not match but that
// FlameKit found another way (kSimStep: EMF's own hook already sits on its first bytes, so the bytes are EMF's jump; it is
// found through the world step's call to it): counted as found, and the report says how.
void found_elsewhere(Id id, uintptr_t address, const char* how);
// (2026-12-03, the load screen) the places this process (a server or the player's game) looks for, and how many were found.
void counts(int* found, int* here);
// The report's lines for every signature: name, found or not, RVA, captures (value / was 1287369), hooked.
std::string report();

}  // namespace sig
