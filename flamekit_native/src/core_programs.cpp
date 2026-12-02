// core_programs.cpp (2026-12-02 12:40, phase 1 of replacing EMF): FlameKit's own hook_program.
//
// What it does: wraps a game ECS program's update function by the program's name: pre(ctx, user) before the game's
// update, post(ctx, user) after (ctx = the game's ProgramContext*, as with EMF). Runs on the game's worker threads.
//
// How the program is found: every program's descriptor is fixed data in the exe's .rdata (EMF's ENGINE_MAP, MIT):
// +0x00 name (pointer, length), +0x10 update function. FlameKit scans .rdata once for descriptors whose name is one it
// was asked for (a pointer into .rdata, a length under 64, a function pointer into .text) and hooks the update function
// with its own engine (fk_hook). No world and no hook on the game's registerProgram is needed, so the hook is in before
// any world runs. Checked 12:37 on the 1313305 server: all 9 programs FlameKit hooks are at the addresses EMF hooks.
//
// Like EMF: a name this exe does not have (a client program on the dedicated server) is accepted (true) and logged;
// a second hook on an update function already hooked (programs sharing code) is refused.
//
// Adding a program hook somewhere in FlameKit: emf::api()->hook_program("name", pre, post, user) as before; it comes
// here when "core.programs" is on (fk_switches.txt), else to EMF.
#include <windows.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

#include "emf/emf.hpp"
#include "fk_hook.hpp"

namespace {
constexpr const char* kMod = "flamekit core";

struct Section {
    uintptr_t lo = 0, hi = 0;
};
bool section(const char* want, Section& out) {
    auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++s) {
        char name[9] = {};
        std::memcpy(name, s->Name, 8);
        if (std::strcmp(name, want) != 0) continue;
        out.lo = reinterpret_cast<uintptr_t>(base) + s->VirtualAddress;
        out.hi = out.lo + s->Misc.VirtualSize;
        return true;
    }
    return false;
}

// Every program descriptor in .rdata: name -> update function (built once, on the first hook_program).
std::unordered_map<std::string, uintptr_t> g_updates;
std::once_flag g_scan_once;
void scan_programs() {
    Section rd, tx;
    if (!section(".rdata", rd) || !section(".text", tx)) return;
    for (uintptr_t a = (rd.lo + 7) & ~uintptr_t(7); a + 0x18 <= rd.hi; a += 8) {
        const uint64_t* q = reinterpret_cast<const uint64_t*>(a);
        const uint64_t name = q[0], len = q[1], fn = q[2];
        if (len == 0 || len >= 64 || fn < tx.lo || fn >= tx.hi || name < rd.lo || name + len > rd.hi) continue;
        const char* s = reinterpret_cast<const char*>(name);
        bool ok = true;
        for (uint64_t i = 0; i < len && ok; ++i) ok = (s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '_';
        if (!ok) continue;
        g_updates.emplace(std::string(s, len), static_cast<uintptr_t>(fn));  // the first one of a name counts
    }
}

// One slot per hooked update function: its own detour (a template instance), the original, the callbacks.
using UpdateFn = uint64_t (*)(void*, void*, void*, void*);
struct Slot {
    UpdateFn orig = nullptr;
    EmfProgramCallback pre = nullptr, post = nullptr;
    void* user = nullptr;
};
constexpr int kSlots = 48;
Slot g_slots[kSlots];
int g_used = 0;
std::mutex g_mx;
std::unordered_map<uintptr_t, int> g_hooked;  // update function -> slot

template <int N>
uint64_t program_detour(void* ctx, void* a2, void* a3, void* a4) {
    const Slot& s = g_slots[N];
    if (s.pre) s.pre(ctx, s.user);
    const uint64_t r = s.orig(ctx, a2, a3, a4);
    if (s.post) s.post(ctx, s.user);
    return r;
}
template <int... I>
constexpr auto make_detours(std::integer_sequence<int, I...>) {
    return std::array<void*, sizeof...(I)>{reinterpret_cast<void*>(&program_detour<I>)...};
}
const auto kDetours = make_detours(std::make_integer_sequence<int, kSlots>{});

}  // namespace

// FlameKit's own hook_program (same contract as EMF's).
bool fk_own_hook_program(const char* name, EmfProgramCallback pre, EmfProgramCallback post, void* user) {
    if (!name || (!pre && !post)) return false;
    std::call_once(g_scan_once, scan_programs);
    std::lock_guard<std::mutex> l(g_mx);
    const auto it = g_updates.find(name);
    if (it == g_updates.end()) {
        EMF_LOG(kMod, "program '%s': not among this game's %zu programs: nothing hooked (accepted, as EMF does)", name, g_updates.size());
        return true;
    }
    const uintptr_t fn = it->second;
    if (g_hooked.count(fn)) {
        EMF_LOG(kMod, "program '%s': its update function %p is already hooked (programs sharing code): refused, as EMF does", name,
                reinterpret_cast<void*>(fn));
        return false;
    }
    if (g_used >= kSlots) {
        EMF_LOG(kMod, "program '%s': no free slot (%d): refused", name, kSlots);
        return false;
    }
    const int n = g_used;
    Slot& s = g_slots[n];
    s.pre = pre;
    s.post = post;
    s.user = user;
    char hname[96];
    std::snprintf(hname, sizeof hname, "flamekit: program %s", name);
    if (!fkhook::install(hname, reinterpret_cast<void*>(fn), kDetours[n], reinterpret_cast<void**>(&s.orig))) {
        s = Slot{};
        EMF_LOG(kMod, "program '%s': hook on its update function %p FAILED", name, reinterpret_cast<void*>(fn));
        return false;
    }
    ++g_used;
    g_hooked[fn] = n;
    EMF_LOG(kMod, "program '%s': hooked by FlameKit (update function %p, %s%s)", name, reinterpret_cast<void*>(fn), pre ? "pre" : "",
            post ? (pre ? " + post" : "post") : "");
    return true;
}
