// fk_hook: FlameKit's own hook engine (2026-12-02, phase 1 of replacing EMF; owner 10:37: "designed in a way where it
// can be easily modified and added to in the future").
//
// What a hook is: the first instructions of a game function are moved into a small "trampoline" and replaced by a jump
// to FlameKit's detour. The detour calls the trampoline to run the original function.
//
// Parts (one job each):
//   fk_x64.*  : the instruction decoder (how long an instruction is, what in it is relative to its address).
//   plan()    : decides what to move, or refuses with a reason (nothing is changed).
//   install() : builds the trampoline and patches the function, with every other thread of the game paused.
//   report()  : one line per hook, for game_report.txt / the log.
//
// Adding a hook somewhere in FlameKit: sig::hook(sig::kX, detour, &original) (a signature from game_sigs.inc), or
// fkhook::install("name", address, detour, &original) for an address found another way.
//
// Memory: each hook gets its own 4 KB page within 2 GB of the function (so relative addresses still fit; Windows finds it:
// VirtualAlloc2 with an address range), written while
// read-write and then switched to read+execute. No page is ever writable and executable at once.
#pragma once
#include <cstdint>
#include <string>

namespace fkhook {

constexpr int kPatchLen = 5;  // jmp rel32 at the function's start

struct Plan {
    bool ok = false;
    uint8_t steal = 0;      // bytes moved (>= kPatchLen, whole instructions)
    uint8_t count = 0;      // instructions moved
    bool relocates = false; // some moved instruction is relative to its address (fixed up when moved)
    bool chained = false;   // the function already starts with a jump (another hook): FlameKit's goes in front of it
    bool ends = false;      // the moved code ends the flow (a jump): the trampoline needs no jump back
    char why[96] = {};      // the reason when !ok
};

// Decides how to hook the function at target. Reads only.
bool plan(const void* target, Plan& out);

// Hooks target. original receives the trampoline (call it to run the original). False (logged, nothing changed) when
// plan() refuses or memory cannot be had.
bool install(const char* name, void* target, void* detour, void** original);

// How long the last install() took in its two waits (2026-12-03): finding its page near the function and pausing the
// game's other threads.
struct Timing { uint32_t page_ms = 0, freeze_ms = 0; int threads = 0; };
Timing last_timing();

// How many hooks FlameKit's own engine has put into the game (the load screen).
int count();

// One line per hook installed through install().
std::string report();

}  // namespace fkhook
