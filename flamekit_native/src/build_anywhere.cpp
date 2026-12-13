// build_anywhere.cpp: Free build and Bigger altar areas, both through the game's build zone list.
//
// FREE BUILD (per player, Experimental tab > Building). Hooked: BuildZoneSystem_addZone. On each rebuild of the build
// zone list, when the game adds its first altar zone, this adds to the same list:
//  - the server only: a zone over each remembered spot (free_build_spots.txt, "x y z" in m per line, written by
//    features/building.lua): a 48 m box, from the server's start, so what was built there is saved and kept like
//    inside an altar's area;
//  - (0.15.475) a 24 m box around each player Free build is on for, only while a building item is selected
//    (free_build_server.txt / free_build_client.txt: one player a line, "<entity id>" or "<entity id> a"; read every 15
//    steps), in the server and in that player's own game. The box sits on a kAimStep grid (a box that moved smoothly
//    made the server resend the whole zone list every step). The positions are read on the world's own step (on_tick) and
//    kept for this code. Until 0.15.462 the box was 112 m around the player, always: on G-Portal that made the server's
//    steps 48 ms instead of 17 ("server overloaded"; the game does much more work for everything inside a build zone).
//    The game draws the border only while the building tool is selected.
// Free build works only outside flame altar areas (owner 2026-11-22 11:06): no box while the player stands inside
// an altar's area (as added, after the bigger size), unless the player's line has "a" (an admin's "Free build inside
// altar areas" in the Building tab, owner 17:29). A remembered spot's area reaches free_build_spot_half.txt m from its
// centre. The server writes its altar areas to altar_areas_server.txt (min xyz, max xyz in m per line) for the Lua,
// which then makes no remembered spot for a piece placed in one.
//
// BIGGER ALTAR AREAS (the world's option, admins only, on by default): an altar zone (list 0, owner kind 0: what
// add_buildzones_server/_client pass for each altar) gets a box g_factor times as wide, high and deep around the same
// centre (altar_size_server.txt / altar_size_client.txt; at most kMaxFactor 1.5: 2x lost outer blocks, 4x froze the
// server). addZone(bzs, u8 list, u8 flag, u8 ownerKind, WorldAABB* {min xyz, max xyz int64, 2^32 per m}, u32 entity,
// u8 wasAbandoned, BaseId*) (called in add_buildzones_server, server exe 0x1400ee750; signature in both exes).
//
// WHAT WE FOUND ABOUT THE GAME (build 1287369; addresses are the exes' own, image base 0x140000000; for anyone who
// wants to reuse this, e.g. in EMF):
//  - The build zone list (BuildZoneSystem, an ECS singleton) decides where building is allowed. Its entries come from
//    BuildZoneSystem_addZone (signature "48 83 EC 78 8B 84 24 A8 00 00 00 4C"; client 0x140e6f2e0, server
//    0x140916310), called by add_buildzones_server/_client with list 0, owner kind 0 for every flame altar. The list
//    is rebuilt over and over (once per world step while we watched), so a zone added from this hook stays only as
//    long as it is added again on every rebuild.
//  - Every change of the list is logged by the server ("[ecs] Build zones changed") and sends every player a
//    BuildingZones message (about 1.1 KB). A zone that moves a little every step floods the network: keep added zones
//    still (here: a 32 m grid).
//  - The hammer's "Needs a Flame Altar nearby" is a NegativeFeedback sequence command (type 0x3771274d, in
//    actor_client_play 0x1402653b0). The cursor's flag words (ClientCursor / ServerCursor primaryFlags,
//    secondaryFlags) carry "outside a building area" bits (1 and 3), but clearing them is not enough: away from an
//    altar the placement is still refused. Only a zone in the list makes building work there.
//  - Saving: the save's base zones are the list-0 zones at save time (server fn 0x140932a30, 0x48-byte entries);
//    terraforming is saved per chunk. Outside those zones the game resets terrain and buildings after about 30 minutes
//    or at a restart. A zone that is in the list from the server's start (before the world loads) keeps what is built
//    in it through restarts; a zone only added later (here: the moving player box) does not. Villagers stay anyway.
//  - The game draws a building area's border only while the building tool (or the pickaxe; not the axe) is selected.
//  - BuildingPlaceEvent (server, 72 bytes): the placed piece's position (float3) and ownerId (the player's entity).
//  - Writing an altar's TriggerShape does not change its build zone. Bigger altar zones: 1.5x kept everything, 2x lost
//    the outer blocks after a restart, 4x froze the server's world step.
//
// (0.15.460, #5) FlameKit's zones go into the list right after the game empties it each step (programs clear_buildzones,
// clear_buildzones_client; EMF hook_program), so Free build no longer needs a flame altar on the map; the old way (from
// the first altar's addZone) is the fallback when those hooks cannot be set (fkbuild clear off switches to it).
//
// (0.15.474) OWNER NUMBERS: every FlameKit zone has an owner entity id of its own, as a flame altar's zone has (the moving
// area: the player; a remembered spot: an id taken from the world's own entity id counter): see reserve_owner. Owner 0
// for all of them made the game count them as changed every step and reload their terrain (the server slowdown).
//
// Console: fkbuild stats | free on|off | altar on|off | clear on|off (debug master switches; free and altar on at start)
//          | size <m>|off (0.15.466, a test on the owner's own server: the moving area's size, see read_test_size).
//
// (0.15.466) SERVER SPEED LOG (speed_tick): one line a minute in emf_core.log ("server speed, minute N"): the steps, the
// average and the slowest step, the process's CPU, each Free build area that was on and the remembered spots; a minute
// whose steps average more than kSlowMs is logged as SLOW. Logging only. (0.15.560: the busiest threads are no longer
// read: listing the machine's threads took 200-356 ms of the world step each minute on G-Portal.) (0.15.467) THE SAMPLER (see sampler_thread): with speed_sampler.txt "on",
// where the world step thread is while the server runs slow; (0.15.468) and every exception raised, counted each minute;
// (0.15.469) and how many terrain chunks the game unpacks each minute (see kUnpack in game_sigs.inc).
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <thread>
#include <tuple>
#include <vector>

#include "core_hits.hpp"
#include "fk_sig.hpp"
#include "fk_switch.hpp"

#include "emf/generated/components.hpp"
#include "emf/emf.hpp"
#include "fk_status.hpp"

namespace gen = emf::gen;

namespace {
constexpr const char* kMod = "flamekit build";
// (0.15.422) the altar factor comes from FlameKit's Lua part: altar_size_server.txt (the server) /
// altar_size_client.txt (a player's own game), "1" = off. Values above kMaxFactor are not used.
constexpr float kMaxFactor = 1.5f;
std::atomic<float> g_factor{1.0f};
std::atomic<bool> g_free_on{true}, g_altar_on{true};
std::atomic<uint64_t> g_altars{0}, g_boxes{0};

// the players Free build is on for, per side (read from the files on the world's own tick thread), and (0.15.453, owner
// 2026-11-22 17:19/17:29 "add the setting for admin free build mode staying on inside other peoples bases") those whose
// Free build works inside altar areas too (an admin's switch in the Building tab: an "a" after the id in the file)
std::mutex g_mx;
std::set<uint32_t> g_free_server, g_free_client, g_alt_server, g_alt_client;

std::wstring lua_file(const wchar_t* name) {  // <this DLL's folder>\..\flamekit\<name>
    HMODULE me = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&lua_file), &me);
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(me, path, MAX_PATH);
    std::wstring s(path);
    s = s.substr(0, s.find_last_of(L"\\/"));
    s = s.substr(0, s.find_last_of(L"\\/"));
    return s + L"\\flamekit\\" + name;
}

// Reads the Lua part's list file `name` (one player a line: "<entity id>" or "<entity id> a", a: Free build also inside
// altar areas) into `out` and `alt`; logged when it changed. (0.15.453) A file that cannot be opened (the Lua part is
// just replacing it) leaves the lists as they are.
void read_list(const wchar_t* name, std::set<uint32_t>& out, std::set<uint32_t>& alt, const char* side) {
    std::set<uint32_t> ids, alts;
    FILE* f = _wfopen(lua_file(name).c_str(), L"rb");
    if (!f) return;
    char line[64];
    while (std::fgets(line, sizeof line, f)) {
        unsigned v = 0;
        char flag = 0;
        const int got = std::sscanf(line, "%u %c", &v, &flag);
        if (got >= 1 && v) {
            ids.insert(v);
            if (got == 2 && flag == 'a') alts.insert(v);
        }
    }
    std::fclose(f);
    std::lock_guard<std::mutex> lk(g_mx);
    if (ids != out || alts != alt) {
        std::string list;
        for (uint32_t id : ids) list += " " + std::to_string(id) + (alts.count(id) ? " (also in altar areas)" : "");
        EMF_LOG(kMod, "free build (%s): on for%s", side, list.empty() ? " nobody" : list.c_str());
        out.swap(ids);
        alt.swap(alts);
    }
}

// Whether entity `id` is in `list`.
bool free_for(std::set<uint32_t>& list, uint32_t id) {
    std::lock_guard<std::mutex> lk(g_mx);
    return list.count(id) != 0;
}

// (0.15.440) Free build's remembered spots: the centres (m) of the 32 m grid cells where pieces were placed with Free
// build (features/building.lua writes free_build_spots.txt). The server adds a build zone over each, every step,
// from its start: what was built there should be kept like inside an altar's area.
// (0.15.453, owner 17:29 "#9 ok fix this") how far a spot's area reaches from its centre comes from the Lua part
// (free_build_spot_half.txt, features/building.lua's SPOT_HALF), so the area and the tab's "nearest spot" always agree;
// kSpotHalfDefault until the file is there.
constexpr double kSpotHalfDefault = 24.0;
std::atomic<double> g_spot_half{kSpotHalfDefault};
std::vector<std::array<int64_t, 3>> g_spots;  // under g_mx
std::string g_spots_text;

// Reads free_build_spot_half.txt and free_build_spots.txt ("x y z" in m per line) into g_spot_half and g_spots (2^32 per
// m); logged when they changed.
void read_spots(const char* side) {
    if (FILE* f = _wfopen(lua_file(L"free_build_spot_half.txt").c_str(), L"rb")) {
        double h = 0;
        if (std::fscanf(f, "%lf", &h) == 1 && h >= 8.0 && h <= 64.0 && h != g_spot_half.load()) {
            g_spot_half = h;
            EMF_LOG(kMod, "free build (%s): a remembered spot's area reaches %.0f m from its centre", side, h);
        }
        std::fclose(f);
    }
    std::string text;
    FILE* f = _wfopen(lua_file(L"free_build_spots.txt").c_str(), L"rb");
    if (!f) return;  // (0.15.453) the Lua part is just replacing it: the spots stay as they are
    {
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
        std::fclose(f);
    }
    std::lock_guard<std::mutex> lk(g_mx);
    if (text == g_spots_text) return;
    g_spots_text = text;
    g_spots.clear();
    const char* p = text.c_str();
    double x, y, z;
    int used = 0;
    while (std::sscanf(p, "%lf %lf %lf%n", &x, &y, &z, &used) == 3) {
        g_spots.push_back({int64_t(x * 4294967296.0), int64_t(y * 4294967296.0), int64_t(z * 4294967296.0)});
        p += used;
    }
    EMF_LOG(kMod, "free build (%s): %zu remembered spot(s)", side, g_spots.size());
}

// (0.15.690, owner 2026-12-13 13:06 "the new server also has to use the NORMAL memory pool size for the world map so users
// without the mod can play on it") A world that players WITHOUT FlameKit can play on: "game" in map_memory.txt (beside
// the Lua part; set up with the server, never changed by FlameKit) keeps the game's own map chunk memory (38 MiB, see
// kPoolBytes) and the game's altar areas (bigger altar areas stay off, see read_factor). No file or any other word: x2.
std::atomic<bool> g_game_map{false};
bool read_game_map() {
    FILE* f = _wfopen(lua_file(L"map_memory.txt").c_str(), L"rb");
    if (!f) return false;
    char word[16] = {};
    const bool game = std::fscanf(f, "%15s", word) == 1 && std::strcmp(word, "game") == 0;
    std::fclose(f);
    return game;
}

// Reads the bigger altar factor from file `name` (1 to kMaxFactor; `missing` when there is no file) into g_factor; logged
// when it changed. (0.15.690) Always 1 on a world kept for players without FlameKit (g_game_map).
void read_factor(const wchar_t* name, const char* side, float missing = 1.0f) {
    float f = missing;  // (0.15.423) no file yet: the server's default is on (kMaxFactor), a player's game waits for the server
    if (FILE* file = _wfopen(lua_file(name).c_str(), L"rb")) {
        f = 1.0f;
        float v = 1.0f;
        if (std::fscanf(file, "%f", &v) == 1 && v >= 1.0f && v <= kMaxFactor) f = v;
        std::fclose(file);
    }
    if (g_game_map.load()) f = 1.0f;
    const float old = g_factor.exchange(f);
    if (old != f) EMF_LOG(kMod, "bigger altar areas (%s): %s", side, f > 1.001f ? (f > 1.49f ? "on, 1.5x" : "on") : "off");
}

// (0.15.566) BIGGER ALTAR AREAS THROUGH THE GAME'S OWN ALTAR SIZE LIST (tested 2026-12-01 with the owner). On build 1313305 stretching
// the box in addZone broke placing blocks: the game now sizes each base's stored build data from the altar's own size
// (BaseIdComponent.buildZoneSize, 160 m), not from the zone, so zone (240 m) and base data (160 m) disagreed. Here the
// game's own list is made bigger instead: BalancingTable.buildzoneSizesPerAltarLevel (float3 per altar level: 0, 40, 80,
// 120, 160, 160 m in 1313305's data), found by its values in the process memory (a thread, from the start until found,
// at most 180 s) and multiplied by the factor (orig * factor, so changing the factor never compounds). While the list
// was found, addZone's box is left as the game makes it. "off ba.altar_table" in fk_switches.txt = the old stretching.
std::atomic<bool> g_voxel_hook{false};  // (0.15.568) the voxel container hook is on (see voxel_create_detour)
std::atomic<int> g_voxel_seen{0};       // (0.15.568) voxel containers made so far (a world loads)
constexpr float kAltarSizes[18] = {0, 0, 0, 40, 40, 40, 80, 80, 80, 120, 120, 120, 160, 160, 160, 160, 160, 160};
std::mutex g_tab_mx;
std::vector<float*> g_tabs;              // the copies found (written only under g_tab_mx)
std::atomic<bool> g_tab_found{false};    // the list was found: addZone does not stretch
std::atomic<bool> g_tab_mode{false};     // the test is on (not switched off)
float g_tab_now = 1.0f;                  // the factor the copies hold (under g_tab_mx)

// Scans one memory range for the list (4-byte steps); SEH because the game frees memory while it loads.
size_t scan_range(const uint8_t* lo, const uint8_t* hi, float** out, size_t room) {
    size_t n = 0;
    __try {
        const uint32_t k40 = 0x42200000u;  // 40.0f
        for (const uint8_t* p = lo; p + sizeof kAltarSizes <= hi && n < room; p += 4) {
            if (*reinterpret_cast<const uint32_t*>(p + 12) != k40) continue;
            if (std::memcmp(p, kAltarSizes, sizeof kAltarSizes) == 0) out[n++] = reinterpret_cast<float*>(const_cast<uint8_t*>(p));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return n;
}

// Finds the list's copies in readable memory that is not a module's (FlameKit's own kAltarSizes is in its module).
std::vector<float*> find_altar_tables(bool mapped_too) {
    std::vector<float*> found;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    auto* a = static_cast<uint8_t*>(si.lpMinimumApplicationAddress);
    MEMORY_BASIC_INFORMATION mbi;
    while (a < static_cast<uint8_t*>(si.lpMaximumApplicationAddress) && VirtualQuery(a, &mbi, sizeof mbi) == sizeof mbi) {
        auto* next = static_cast<uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
        const DWORD pr = mbi.Protect & 0xff;
        const bool readable = pr == PAGE_READWRITE || pr == PAGE_READONLY || pr == PAGE_WRITECOPY ||
                              pr == PAGE_EXECUTE_READWRITE || pr == PAGE_EXECUTE_READ;
        // (2026-12-01 13:05) private memory first: the client's mapped resource file made one round take 156 s
        if (mbi.State == MEM_COMMIT && readable && !(mbi.Protect & PAGE_GUARD) &&
            (mbi.Type == MEM_PRIVATE || (mapped_too && mbi.Type == MEM_MAPPED))) {
            float* hits[8];
            const size_t n = scan_range(static_cast<uint8_t*>(mbi.BaseAddress), next, hits, 8);
            for (size_t i = 0; i < n && found.size() < 8; ++i) found.push_back(hits[i]);
        }
        if (next <= a) break;
        a = next;
    }
    return found;
}

// Writes orig * f into every copy found (VirtualProtect where a copy is read-only); logged when it changes.
void apply_altar_table(float f) {
    std::lock_guard<std::mutex> lk(g_tab_mx);
    if (g_tabs.empty() || f == g_tab_now) return;
    for (float* t : g_tabs) {
        DWORD old = 0;
        const bool prot = VirtualProtect(t, sizeof kAltarSizes, PAGE_READWRITE, &old) != 0;
        for (int i = 0; i < 18; ++i) t[i] = kAltarSizes[i] * f;
        if (prot) VirtualProtect(t, sizeof kAltarSizes, old, &old);
    }
    EMF_LOG(kMod, "bigger altar areas: the game's altar sizes are now x%.2f (level 4: %.0f m) in %zu copies", f,
            double(160.0f * f), g_tabs.size());
    g_tab_now = f;
    {
        char x[32];
        std::snprintf(x, sizeof x, "x%.2g", double(f));
        fkstat::set("Bigger altar areas", f > 1.001f, f > 1.001f ? std::string(x) : std::string("x1 (the world's option)"));
    }
}

void start_altar_table_search() {
    g_tab_mode = !fksw::off("ba.altar_table");
    if (!g_tab_mode.load()) {
        EMF_LOG(kMod, "bigger altar areas: switched off (ba.altar_table): addZone stretches the box as before");
        return;
    }
    // (0.15.566) the list is normally found by the hook on the game's altar size function (altar_size_detour) within a
    // second; this memory search (as tested on 2026-12-01) only starts when that has not happened after 20 s
    // (0.15.568, owner 22:39) in a player's game the size function is only used in a world, so the 20 s count from the
    // first voxel container (a world loading), not from the game's start: no search while the player sits in the menu.
    // Without the container hook (switch ba.pool or no signature) they count from the start as before.
    std::thread([] {
        while (!g_tab_found.load() && g_voxel_hook.load() && g_voxel_seen.load() == 0) Sleep(200);
        for (int i = 0; i < 200 && !g_tab_found.load(); ++i) Sleep(100);
        if (g_tab_found.load()) return;
        EMF_LOG(kMod, "bigger altar areas: the altar size function did not show the list in 20 s: searching the memory");
        const DWORD t0 = GetTickCount();
        for (int round = 0; GetTickCount() - t0 < 180000 && !g_tab_found.load(); ++round) {
            const bool mapped_too = GetTickCount() - t0 > 60000;  // the mapped memory only after 60 s
            std::vector<float*> f = find_altar_tables(mapped_too);
            if (!f.empty()) {
                {
                    std::lock_guard<std::mutex> lk(g_tab_mx);
                    g_tabs = f;
                }
                g_tab_found = true;
                for (float* p : f) {
                    MEMORY_BASIC_INFORMATION m{};
                    VirtualQuery(p, &m, sizeof m);
                    EMF_LOG(kMod, "bigger altar areas: found the game's altar sizes at %p (%s, protect 0x%lx; %u ms, round %d)", p,
                            m.Type == MEM_PRIVATE ? "private" : m.Type == MEM_MAPPED ? "mapped" : "other", m.Protect,
                            unsigned(GetTickCount() - t0), round);
                }
                apply_altar_table(g_altar_on.load() ? g_factor.load() : 1.0f);
                return;
            }
            Sleep(100);
        }
        // (0.15.639, owner 2026-12-06 12:11 "why does it stay bigger alter areas not available in this game???") the search
        // also ends when the size function found the list (altar_size_detour sets g_tab_found): then nothing is missing.
        // 12:01:28 found and x1.50 applied, 12:03:56 this line said NOT found and the tab said "not available".
        if (g_tab_found.load()) return;
        fkstat::set("Bigger altar areas", false, fkstat::kNotFound);
        EMF_LOG(kMod, "bigger altar areas: the game's altar sizes were NOT found in 180 s: altar areas stay the game's size");
    }).detach();
}

// (0.15.566) The game's altar size function getBuildzoneSize(out, ctx, level) (client 0x140eac420, server 0x140944e80 in
// 1313305) reads the list from its balancing data: ctx+0x20 -> +0x1c8 (int32 offset to the float3 entries) and +0x1cc
// (count). On each call the list is checked; one holding the original sizes (new, or loaded again) is enlarged at once, before the
// function reads it. The same list on every PC, without searching the memory.
using AltarSizeFn = void* (*)(void* out, void* ctx, uint64_t level, void* a4);
AltarSizeFn g_altar_size = nullptr;
static float* altar_list_of(void* ctx) {
    __try {
        const uint8_t* bal = *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(ctx) + 0x20);
        if (!bal) return nullptr;
        const uint8_t* rel = bal + 0x1c8;
        const int32_t off = *reinterpret_cast<const int32_t*>(rel);
        const uint32_t count = *reinterpret_cast<const uint32_t*>(bal + 0x1cc);
        if (off == 0 || count < 6) return nullptr;
        return reinterpret_cast<float*>(const_cast<uint8_t*>(rel + off));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}
// (0.15.639, owner 2026-12-06 12:11-12:16: "you screwed up our map", "some missing pieces by Super Bs base", "my mod
// loaded with extended base sizes off ... I restarted the game and it seems to be loading normally again") In a player's
// game the list stays at ONE place for the whole run (0000020008363B9C in both runs of 12-06), and the game puts its
// own sizes back there when another world loads (local server -> G-Portal in one run, 11:16 and 12:11). Until 0.15.638
// only a list at a NEW place was taken, and apply_altar_table skipped it as "already x1.5": the game then drew the
// altar areas at their normal size on a server whose areas are 1.5x - pieces in the outer band looked gone and could
// not be removed (11:27 the 8m piece 14 m from a level-1 altar, reaching past its normal 20 m). Now whenever the list
// holds the game's own sizes again (a new place or the same one), it is taken and made bigger again.
void* altar_size_detour(void* out, void* ctx, uint64_t level, void* a4) {
    if (ctx && g_tab_mode.load()) {
        float* t = altar_list_of(ctx);
        if (t && std::memcmp(t, kAltarSizes, sizeof kAltarSizes) == 0) {  // the game's own sizes: take this list
            std::lock_guard<std::mutex> lk(g_tab_mx);
            if (g_tabs.size() != 1 || g_tabs[0] != t || g_tab_now != 1.0f) {
                const bool again = g_tabs.size() == 1 && g_tabs[0] == t && g_tab_now != 1.0f;
                g_tabs = {t};
                g_tab_now = 1.0f;
                g_tab_found = true;
                if (again)
                    EMF_LOG(kMod, "bigger altar areas: the game put its own altar sizes back at %p (another world loaded): made bigger again", t);
                else
                    EMF_LOG(kMod, "bigger altar areas: the game's altar sizes found through its size function at %p", t);
            }
        }
        if (g_tab_found.load()) apply_altar_table(g_altar_on.load() ? g_factor.load() : 1.0f);
    }
    return g_altar_size(out, ctx, level, a4);
}

// (0.15.566, owner 2026-12-01 "absolutely do #1 and #2") THE MAP'S CHUNK MEMORY. Since game build 1313305 a voxel chunk
// node is 312 bytes (was 216) but its pool, the container's 'Terraforming' memory (container create: client
// 0x1410d7dd0, server 0x14083ea50; param +0x38 = 0x2600000 = 38 MiB), stayed the same: about 35,000 chunk nodes fit,
// then the game silently drops every further chunk (find-or-make-slot: client 0x1410e2a20, gives up = no node). Maps
// with bigger altar areas need more (the owner's: 45,167): random parts of every base went missing, placed blocks
// vanished (measured 2026-12-01 19:33: client 36,864 nodes, server 34,816 nodes and 64,633 dropped at load). FlameKit
// gives the pool kPoolBytes (2x) and counts dropped chunks: fk_pool_status.txt (Lua folder) every 10 s, for the
// Building tab and the admins' warning. (0.15.690) A world kept for players without FlameKit (g_game_map) keeps the
// game's pool; its chunks are still counted.
constexpr uint64_t kPoolGame = 0x2600000, kPoolBytes = 0x4C00000;
constexpr uint64_t kNodesAtGamePool = 34816;   // measured on the server (the client: 36,864) with the game's pool
constexpr uint64_t kBlockBytes = 1024 * 312;   // one block of 1024 nodes
std::atomic<uint64_t> g_pool_bytes{kPoolGame};
using VoxelCreateFn = void* (*)(void*, void*, void*, void*);
VoxelCreateFn g_voxel_create = nullptr;
void* voxel_create_detour(void* p, void* a2, void* a3, void* a4) {
    uint64_t* size = p ? reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(p) + 0x38) : nullptr;
    const uint64_t before = size ? *size : 0;
    if (size && before == kPoolGame && !g_game_map.load()) {
        *size = kPoolBytes;
        g_pool_bytes = kPoolBytes;
    }
    void* r = g_voxel_create(p, a2, a3, a4);
    g_voxel_seen.fetch_add(1);
    EMF_LOG(kMod, "map chunk memory: a voxel container got %llu MiB (the game's: %llu MiB)", (unsigned long long)((size ? *size : 0) >> 20),
            (unsigned long long)(before >> 20));
    return r;
}
using SlotFn = void* (*)(void*, void*, const uint64_t*);
SlotFn g_slot = nullptr;
std::atomic<uint64_t> g_dropped{0};
struct NodeCount { std::atomic<void*> map{nullptr}; std::atomic<uint64_t> nodes{0}; };
NodeCount g_node_counts[8];
void* slot_detour(void* m, void* out, const uint64_t* key) {
    void* r = g_slot(m, out, key);
    if (!out) return r;
    const uint8_t* o = static_cast<const uint8_t*>(out);
    if (*reinterpret_cast<void* const*>(o) == nullptr) {
        const uint64_t n = g_dropped.fetch_add(1) + 1;
        if (n == 1 || n % 10000 == 0)
            EMF_LOG(kMod, "map chunk memory: FULL, the game dropped a map chunk (%llu so far): parts of bases go missing; do not let the world save",
                    (unsigned long long)n);
    } else if (o[8]) {  // a new chunk: remember this map's node count
        const uint64_t nodes = *reinterpret_cast<const uint64_t*>(static_cast<const uint8_t*>(m) + 0x88);
        for (NodeCount& c : g_node_counts) {
            void* cur = c.map.load();
            if (cur == nullptr && c.map.compare_exchange_strong(cur, m)) cur = m;
            if (cur == m) {
                c.nodes = nodes;
                break;
            }
        }
    }
    return r;
}
constexpr uint64_t kNodesPlainClient = 36864;  // a player's game without FlameKit Native (measured 2026-12-01)
void start_pool_status() {
    std::thread([] {
        std::string last;
        uint64_t logged_nodes = 0, logged_at = 0;
        bool warned_plain = false;
        for (;;) {
            Sleep(10000);
            uint64_t nodes = 0;
            for (const NodeCount& c : g_node_counts) nodes = (std::max)(nodes, c.nodes.load());
            const uint64_t pool = g_pool_bytes.load();
            const uint64_t limit = kNodesAtGamePool + (pool > kPoolGame ? (pool - kPoolGame) / kBlockBytes * 1024 : 0);
            // (2026-12-03, owner 08:18 "why wouldn't you add such a critical piece of data to the log?") the map's chunk
            // count goes into emf_core.log too, not only fk_pool_status.txt: when it moves by 500 or more, and every 10
            // minutes; and once a warning when it is over what a player's game WITHOUT FlameKit Native holds
            const uint64_t now = GetTickCount64();
            const uint64_t moved = nodes > logged_nodes ? nodes - logged_nodes : logged_nodes - nodes;
            if (nodes && (moved >= 500 || now - logged_at >= 600000)) {
                logged_nodes = nodes;
                logged_at = now;
                EMF_LOG(kMod, "map chunk memory: %llu map chunks held, room for %llu here (%llu%%), %llu dropped; a game without FlameKit "
                              "Native holds %llu", (unsigned long long)nodes, (unsigned long long)limit,
                        (unsigned long long)(limit ? nodes * 100 / limit : 0), (unsigned long long)g_dropped.load(), (unsigned long long)kNodesPlainClient);
            }
            if (!warned_plain && nodes > kNodesPlainClient) {
                warned_plain = true;
                EMF_LOG(kMod, "map chunk memory: WARNING: this map holds %llu chunks, more than a player's game without FlameKit Native has "
                              "room for (%llu): such players see parts of bases missing or scrambled", (unsigned long long)nodes,
                        (unsigned long long)kNodesPlainClient);
            }
            char line[160];
            std::snprintf(line, sizeof line, "chunks %llu limit %llu dropped %llu pool_mib %llu\n", (unsigned long long)nodes,
                          (unsigned long long)limit, (unsigned long long)g_dropped.load(), (unsigned long long)(pool >> 20));
            if (line == last) continue;
            last = line;
            const std::wstring path = lua_file(L"fk_pool_status.txt");
            if (FILE* f = _wfopen((path + L".tmp").c_str(), L"wb")) {
                std::fputs(line, f);
                std::fclose(f);
                _wremove(path.c_str());
                _wrename((path + L".tmp").c_str(), path.c_str());
            }
        }
    }).detach();
}

using AddZoneFn = uint64_t (*)(void* bzs, uint8_t list, uint8_t flag, uint8_t owner, int64_t* box, uint32_t entity,
                               uint8_t abandoned, void* base_id);
AddZoneFn g_add_zone = nullptr;

// (0.15.563, owner 2026-11-28 15:23 "what about actually fixing the source of the problem?", 15:29 "go and find it")
// THE FREE BUILD FREEZES. Each step the server GATHERS list 0 of the zone list (data bzs+0x10, count +0x18, 0x48-byte
// zones) twice (server exe 1287369: 0x140932a30 and 0x140941d30, every zone not abandoned, as float boxes), hashes it
// (0x14068eca0 / 0x14068fc10) and on a new hash logs "[ecs] Build zones changed" and updates what each player is sent
// (0x1407a4cf0; all from the per-step zone sync in 0x1407bbeb0). The moving Free build area moves every few metres, so
// the hash changed again and again, followed by bursts of "Could not prune enough replication states": the freezes. The
// moving areas FlameKit put in (their owners: the players, per zone list) are taken out of list 0 for those two
// gatherings and put back right after (owner 15:48/15:56/16:29: no freezes). They stay in list 0 for everything else:
// the game's own "inside a building area?" queries (the cursor's 0x14094a860 / 0x14094be60 / 0x14094a8f0 / 0x14094af20
// all walk list 0) and the zone DIFF (clear_buildzones 0x1400f10d0 -> 0x140920380: compares the list with the last one by
// owner (+0x40) and box, records added / moved / removed zones, keeps a copy at +0xd8 and empties the lists), whose
// "added" records are what clear the shroud in a new building area (hidden there too: "Cannot build in Shroud", 16:18).
// The diff hook only forgets each rebuild's moving-area owners (the diff empties the list). Signatures checked unique in
// the server exe; they also match the game's exe.
using ZoneDiffFn = void (*)(void* bzs);
ZoneDiffFn g_zone_diff = nullptr;
std::mutex g_box_owner_mx;
std::unordered_map<void*, std::set<uint32_t>> g_box_owners;  // zone list -> the owners of the moving areas FlameKit added
std::atomic<int> g_zone_said{0};

// (0.15.470, owner 07:30 "can you start figuring out how we can add the missing base data its looking for", 07:41
// "lets start on that.. the problem is a 16 m area won't stay that way as a player builds it bigger") A TEST of the base
// data on the owner's own server: free_build_test_base.txt (the server's FlameKit folder) says what FlameKit passes to
// addZone for its moving area: "none" (or no file: entity 0, no base id, as always), "entity" (the player's own entity
// id, no base id) or "altar" (the entity, base id and abandoned flag of the real flame altar nearest to the player, as
// the game passes them for that altar). Read every 15 steps, logged on change; the server only. The real altars' values
// are taken from the game's own addZone calls (the detour), the first ones logged with their base id.
struct AltarInfo { int64_t cx = 0, cy = 0, cz = 0; uint32_t entity = 0; uint8_t abandoned = 0; uint8_t base_id[16] = {}; };
std::mutex g_altar_info_mx;
std::unordered_map<uint32_t, AltarInfo> g_altar_info;  // altar entity -> what the game passed (under g_altar_info_mx)
enum class TestBase { None, Entity, Altar, Fixed, Owner };
std::atomic<int> g_test_base{int(TestBase::Owner)};  // (0.15.474) the normal way now: owner numbers (see reserve_owner)
// (0.15.474, owner 2026-11-23 08:44 "I'd rather you just go and look at what the game is doing and do that", 08:53
// "figure out how game assigns owner numbers for the flame alters and duplicate that?", 09:10 "if you pick a number
// clearly the game allocates that some place so it doesn't pick that same number again.. figure that out?")
// OWNER NUMBERS, THE GAME'S WAY. Why: each step the game compares its build zones with the last step's by their owner
// entity (0x140920380 in the server exe 1287369: same owner, other box = "changed"; owner gone = "removed"), and the
// terrain stores reload what lies in a changed zone. FlameKit's zones all had owner 0, so each matched the first owner-0
// zone and counted as changed every step: the slowdown (a big moving area: the server's main thread unpacking ~9 M
// terrain chunks a minute instead of ~1.4 M). A flame altar's zone has the altar's own entity id as its owner. The game
// gives out entity ids from one counter of the world's entity storage (createEntity 0x140623ce0: id 0 = "a new one" =
// `lock xadd [storage+0x498], 1`, plus one), so an id taken from that counter the same way is never given to anything
// else in this world. reserve_owner takes ids like that (the storage's place in the world and the counter's place in
// the storage are read from the game's own code: kZoneStorage, kZoneCounter in game_sigs.inc, checked against the world's kind byte at
// storage+8). The moving area's owner: the player's own entity id (unique, and the player's while he is on); each
// remembered spot: an id reserved for it the first time it is added in this world, kept for the session. If the code
// cannot be found or does not check out: owner 0 as before (logged).
std::atomic<int> g_owner_ok{-1};  // -1 not looked yet, 0 not usable (owner 0 as before), 1 usable
std::atomic<uint32_t> g_storage_off{0}, g_counter_off{0};
std::mutex g_spot_owner_mx;
std::unordered_map<uint64_t, uint32_t> g_spot_owner;  // remembered spot (its grid cell key) -> its reserved owner id
void* g_owner_world = nullptr;                         // the world those ids belong to (a new world: new ids)

// Finds the two offsets once (the first server step); then the checks. Logged.
bool owner_setup(emf::World w) {
    int st = g_owner_ok.load();
    if (st >= 0) return st == 1;
    // (2026-12-01) both read through FlameKit's signature table (game_sigs.inc: kZoneStorage, kZoneCounter)
    const uint32_t so = static_cast<uint32_t>(sig::cap(sig::kZoneStorage, 0)), co = static_cast<uint32_t>(sig::cap(sig::kZoneCounter, 0));
    bool ok = so > 0x1000 && so < 0x4000000 && co >= 0x10 && co < 0x10000 && w;
    uint8_t kind = 0xff;
    uint32_t counter = 0;
    if (ok) {
        const uint8_t* storage = reinterpret_cast<const uint8_t*>(w.raw()) + so;
        kind = storage[8];
        counter = *reinterpret_cast<const uint32_t*>(storage + co);
        ok = kind == w.kind() && counter > 0 && counter < 0x40000000u;
    }
    g_storage_off = so;
    g_counter_off = co;
    g_owner_ok = ok ? 1 : 0;
    EMF_LOG(kMod, "free build: owner numbers %s (entity storage at world+0x%x, id counter at +0x%x, world kind %u, next id %u)",
            ok ? "the game's way: FlameKit's zones get owner ids from the game's own id counter"
               : "NOT usable (the game's code was not found or did not check out): FlameKit's zones keep owner 0",
            so, co, kind, counter + 1);
    return ok;
}

// A new entity id from the world's own counter, as createEntity takes one: never given to anything else in this world.
uint32_t reserve_owner(emf::World w) {
    if (!owner_setup(w)) return 0;
    auto* counter = reinterpret_cast<volatile LONG*>(reinterpret_cast<uint8_t*>(w.raw()) + g_storage_off.load() + g_counter_off.load());
    return uint32_t(InterlockedIncrement(counter));
}

// The owner id of remembered spot `c` in world `w` (reserved the first time; the same id every step after).
uint32_t spot_owner(emf::World w, const std::array<int64_t, 3>& c) {
    const uint64_t key = (uint64_t(uint32_t(c[0] >> 32)) << 32) ^ (uint64_t(uint32_t(c[2] >> 32)) << 8) ^ uint64_t(uint32_t(c[1] >> 32));
    std::lock_guard<std::mutex> lk(g_spot_owner_mx);
    if (g_owner_world != w.raw()) {  // another world (a new game or a reload): the old ids mean nothing there
        g_spot_owner.clear();
        g_owner_world = w.raw();
    }
    auto it = g_spot_owner.find(key);
    if (it != g_spot_owner.end()) return it->second;
    const uint32_t id = reserve_owner(w);
    if (id) g_spot_owner[key] = id;
    return id;
}

// (0.15.471, owner 08:40 "I guess" to: does the owner have to be a player?) "id <number>" in free_build_test_base.txt:
// that number as the owner entity (a number that matches nothing, or a real non-player entity such as an NPC)
std::atomic<uint32_t> g_test_owner{0};

// (0.15.463, owner 2026-11-22 21:35-21:46: G-Portal "server overloaded" while in Free build outside an altar area,
// confirmed by switching it off and on: 48 ms steps instead of 17; "112m wide is way to fucking big", "as small as
// possible", "yes" to 16 m) the area is no longer a 112 m box around the player (40 m + half a 32 m grid step each way).
// 0.15.463 put a 16 m box around where the player aims, but on the server the construction cursor's position reads
// 0 0 0 (the box went to the map's corner: "says I need a flame alter near by", owner 21:55). (0.15.464, owner 21:57
// "fix it") a box around the player, only while a building item is selected (NetworkCursor.currentBuildingItemId not
// 0). 0.15.464 made it 24 m without asking (the owner had agreed to 16 m; 22:18 "why the fuck are you constantly
// changing shit you say you're going to do on me?"). (0.15.465, owner 22:19 "do what we agreed to make it. 16 m") 16 m:
// 8 m each way from the middle of the player's 4 m grid cell. It moves in 4 m steps (each move sends every player the
// zone list again, about 1 KB).
// (0.15.475, owner 2026-11-23 10:15 "does 16 m make sense? should it be a bit bigger now that we've fixed it? 24 m?",
// "lets set it to 24 m then"; with the owner numbers (0.15.474) 112 m ran 15 minutes without a slowdown) 24 m: 12 m
// each way.
constexpr double kAimHalf = 12.0;  // m each way from the middle of the player's grid cell (24 m box)
// (0.15.466, owner 22:34 "yes" to a test size) what is used: kAimHalf, unless free_build_test_size.txt says otherwise
std::atomic<double> g_aim_half{kAimHalf};
constexpr double kAimStep = 4.0;   // m: the box moves only when the player crosses a grid line
std::atomic<uint64_t> g_steps{0};     // world steps (on_tick), so the player boxes go in once per step
// (0.15.453, owner 17:19 "#7 go ahead") the positions of the players Free build is on for, read on each world's own
// step (on_tick, the world thread) and used by the box code, which runs inside the game's addZone (its thread is not
// known): no game data is read there. Per side: 1 the server, 0 the player's own game. (0.15.464) Only while the player
// has a building item selected (NetworkCursor.currentBuildingItemId); without one there is no entry, so no box.
struct Pos { int64_t x, y, z; };
std::mutex g_pos_mx;
std::unordered_map<uint64_t, Pos> g_pos;  // (side << 32 | entity) -> position (2^32 per m), under g_pos_mx
std::atomic<int> g_box_said{0};
// (0.15.466) the server's Free build areas this minute, for the speed log: player -> steps with an area, where it was
struct BoxSeen { uint32_t passes = 0; int64_t x = 0, z = 0; };
std::mutex g_seen_mx;
std::unordered_map<uint32_t, BoxSeen> g_seen;  // under g_seen_mx

// (0.15.443, owner 11:04 "the free build mode should not work while inside a flame alter base", 11:06 "if you're
// inside a flame alter area from the game I want the games default behaviors to work. free build mode should only
// happen and work when you're outside of the flame alters boundries") the altar areas of each zone list as the game
// adds them (after the bigger altar areas), kept from the last full rebuild: no player box while the player stands in
// one, and the server's are written to altar_areas_server.txt for the Lua (no remembered spot for a piece in one).
using Box = std::array<int64_t, 6>;
// (0.15.563, owner 16:05 "yes": only the altars of the last full rebuild for the spots' base ids, so an altar that was
// picked up or destroyed is not used any more) cur_info / last_info: the game's own values for each altar it added.
struct Altars { std::vector<Box> cur, last; std::vector<AltarInfo> cur_info, last_info; };
std::mutex g_altar_mx;
std::unordered_map<void*, Altars> g_altar_boxes;  // under g_altar_mx
void altar_add(void* bzs, const int64_t* b) {
    std::lock_guard<std::mutex> lk(g_altar_mx);
    g_altar_boxes[bzs].cur.push_back({b[0], b[1], b[2], b[3], b[4], b[5]});
}
void altar_new_pass(void* bzs) {  // a new rebuild: what was gathered is the list now
    std::lock_guard<std::mutex> lk(g_altar_mx);
    Altars& a = g_altar_boxes[bzs];
    a.last.swap(a.cur);
    a.cur.clear();
    a.last_info.swap(a.cur_info);
    a.cur_info.clear();
}
// The altars (with their base ids) of zone list `bzs`'s last full rebuild.
std::vector<AltarInfo> altar_last_info(void* bzs) {
    std::lock_guard<std::mutex> lk(g_altar_mx);
    auto it = g_altar_boxes.find(bzs);
    return it == g_altar_boxes.end() ? std::vector<AltarInfo>{} : it->second.last_info;
}
// A copy of zone list `bzs`'s altar areas from its last full rebuild.
std::vector<Box> altar_last(void* bzs) {
    std::lock_guard<std::mutex> lk(g_altar_mx);
    auto it = g_altar_boxes.find(bzs);
    return it == g_altar_boxes.end() ? std::vector<Box>{} : it->second.last;
}
// Whether x, y, z (2^32 per m) lies in box b.
bool in_box(const Box& b, int64_t x, int64_t y, int64_t z) {
    return x >= b[0] && x <= b[3] && y >= b[1] && y <= b[4] && z >= b[2] && z <= b[5];
}
std::string g_altars_text;  // what altar_areas_server.txt holds (the tick thread only)
bool g_altars_written = false;  // (0.15.453) written once at least, also when there is no altar (a new map: "" not the old map's)
// Writes zone list `bzs`'s altar areas to altar_areas_server.txt for the Lua (min xyz, max xyz in m per line), when they changed.
void write_altar_areas(void* bzs) {
    std::string text;
    char line[160];
    for (const Box& b : altar_last(bzs)) {
        std::snprintf(line, sizeof line, "%.1f %.1f %.1f %.1f %.1f %.1f\n", double(b[0]) / 4294967296.0, double(b[1]) / 4294967296.0,
                      double(b[2]) / 4294967296.0, double(b[3]) / 4294967296.0, double(b[4]) / 4294967296.0, double(b[5]) / 4294967296.0);
        text += line;
    }
    if (g_altars_written && text == g_altars_text) return;
    // (0.15.453, owner 17:19 "#8 go ahead") a temporary file moved over the old one, so the Lua part never reads half a file
    const std::wstring dest = lua_file(L"altar_areas_server.txt"), tmp = lua_file(L"altar_areas_server.tmp");
    if (FILE* f = _wfopen(tmp.c_str(), L"wb")) {
        const bool ok = text.empty() || std::fwrite(text.data(), 1, text.size(), f) == text.size();
        std::fclose(f);
        if (!ok || !MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            static std::atomic<int> said{0};
            if (said.fetch_add(1) < 3) EMF_LOG(kMod, "free build (server): altar_areas_server.txt could not be written (error %lu)", GetLastError());
            return;
        }
        const bool first = !g_altars_written;
        g_altars_written = true;
        g_altars_text = text;
        size_t n = 0;
        for (char c : text) n += c == '\n';
        EMF_LOG(kMod, "free build (server): %zu altar area(s) written for the Lua%s", n, first ? " (first time)" : "");
    }
}

// (0.15.460, #5) how FlameKit's zones get into the list. true (the default): right after the game empties the list
// (EMF hook_program, post of clear_buildzones / clear_buildzones_client), once per rebuild, with or without a flame
// altar on the map. false (fkbuild clear off, or the program hooks could not be set): the old way, from inside the
// game's addZone call for the first altar of each rebuild (no altar on the map: no Free build).
std::atomic<bool> g_clear_path{true};
// (0.15.563, owner 2026-11-28 13:04 "blocks from my magic chests are NOT showing up in the build menu", found 14:26: with
// the remembered spots' zones out of the list (fkbuild free off) the build menu takes blocks from the magic chests again)
// FlameKit's zones went in FIRST (right after the clear), ahead of the game's altar zones; the game's base storage lookup
// then no longer found the base's magic chests. Now they go in AFTER the game's own zones: post of add_buildzones_server /
// add_buildzones_client (EMF hook_program), so every altar keeps its place in the list. The clear still starts each
// rebuild's altar list. false (those hooks could not be set): FlameKit's zones go in at the clear, as before.
std::atomic<bool> g_after_add{false};
// (0.15.563, owner 14:29 "we just need to fix it") THE MAGIC CHEST FIX: a zone in list 0 with no base id (all zero)
// makes the game's build menu stop taking blocks from the base's magic chests (all of them, everywhere: owner 14:40 with
// "altar" "I do see all the inventory now"). Tested and NOT the cause: FlameKit's zones before the altars (14:35), their
// owner ids (owner 0: 14:36); a base id of FlameKit's own per spot does NOT work either (14:48). So every FlameKit zone
// that stays (a remembered spot) carries the base id and abandoned flag of the NEAREST REAL FLAME ALTAR (the game's own
// values for that altar, from its addZone calls), among the altars of the zone list's last full rebuild (16:05: an altar
// picked up or destroyed is not used any more; tested 16:17); its owner stays its own. No altar: no base id (then there
// is no base and no magic chest to break). A player's moving Free build area keeps none: with a base id each move resent
// the whole base and locked the game up (14:54).
// (0.15.461) Writes which way is in use to free_build_way.txt for the Lua part: "clear" (no altar needed) or "altar"
// (the old way: the Building tab warns on a map without an altar).
void write_way() {
    const char* way = g_clear_path.load() ? "clear\n" : "altar\n";
    if (FILE* f = _wfopen(lua_file(L"free_build_way.txt").c_str(), L"wb")) {
        std::fwrite(way, 1, std::strlen(way), f);
        std::fclose(f);
    }
}
// (0.15.460) the flag the game passes to addZone for an altar (list 0), per zone list, learned from its calls (the
// probe of 0.15.459 saw 0 for list 1 on both sides and 1 for list 2 in the player's game); FlameKit passes the same
// one for its zones. Until an altar was seen (a map without one): kFlagUnknown, then 0 is used.
constexpr int kFlagUnknown = -1;
std::unordered_map<void*, int> g_list0_flag;  // under g_altar_mx
int list0_flag(void* bzs) {
    std::lock_guard<std::mutex> lk(g_altar_mx);
    auto it = g_list0_flag.find(bzs);
    return it == g_list0_flag.end() ? kFlagUnknown : it->second;
}

void add_player_boxes(void* bzs, uint8_t flag, uint32_t altar_entity, bool from_clear = false, bool new_pass = true) {
    // once per rebuild of the zone list: a new world step (on_tick) or (0.15.440) the altar that came first in the
    // last rebuild coming again (while the world loads, before any on_tick, the list is rebuilt too: the remembered
    // spots must be in it then). (0.15.460) Called right after the game emptied the list (from_clear): always a new one.
    struct Pass { uint64_t step = ~0ull; uint32_t first = 0; };
    static std::mutex mx;
    static std::unordered_map<void*, Pass> last;
    const uint64_t now = g_steps.load();
    {
        std::lock_guard<std::mutex> lk(mx);
        Pass& p = last[bzs];
        const bool fresh = from_clear || p.step != now || (p.first != 0 && p.first == altar_entity);
        if (!fresh) return;
        p.step = now;
        p.first = altar_entity;
    }
    if (new_pass) altar_new_pass(bzs);  // (0.15.443) (0.15.563: done at the clear when the zones go in after the altars)
    if (!g_free_on.load()) return;  // fkbuild free off: the altar list only
    const std::vector<Box> altars = altar_last(bzs);
    emf::World ws = emf::server_world(), wc = emf::client_world();
    emf::World w;
    std::vector<uint32_t> ids;
    const char* side = "";
    if (ws && ws.singleton("BuildZoneSystem") == bzs) {
        w = ws;
        side = "server";
        std::vector<std::array<int64_t, 3>> spots;
        {
            std::lock_guard<std::mutex> lk(g_mx);
            ids.assign(g_free_server.begin(), g_free_server.end());
            spots = g_spots;
        }
        const int64_t sh = int64_t(g_spot_half.load() * 4294967296.0);
        const bool owners = TestBase(g_test_base.load()) != TestBase::None;  // (0.15.474) "none": owner 0 as before
        const std::vector<AltarInfo> live = altar_last_info(bzs);  // (0.15.563) altars that still exist
        for (const auto& c : spots) {  // (0.15.440) the remembered spots
            int64_t b[6] = {c[0] - sh, c[1] - sh, c[2] - sh, c[0] + sh, c[1] + sh, c[2] + sh};
            uint8_t no_base[16] = {};
            const uint32_t owner_id = owners ? spot_owner(w, c) : 0;  // (0.15.474) its own owner id
            uint8_t abandoned = 0;
            double best = -1;  // (0.15.563) the nearest real altar's base id and abandoned flag (THE MAGIC CHEST FIX, above)
            for (const AltarInfo& a : live) {
                const double dx = double(a.cx - c[0]), dz = double(a.cz - c[2]), d2 = dx * dx + dz * dz;
                if (best < 0 || d2 < best) {
                    best = d2;
                    abandoned = a.abandoned;
                    memcpy(no_base, a.base_id, 16);
                }
            }
            g_add_zone(bzs, 0, flag, 0, b, owner_id, abandoned, no_base);
            // (owner 2026-11-28 20:10 on G-Portal: no magic chest blocks in the build menu; reproduced on the local server
            // with G-Portal's 38 spots 20:29; spots close to an altar work (20:32, 20:33), spots hundreds of metres away
            // break every base's magic chests) the spots are kept out of the game's two zone gatherings too, like the moving
            // areas (see g_zone_diff): what the players are sent and the bases' storage no longer see them; the game's own
            // "inside a building area?" queries and the zone diff still do, so building in them works.
            if (owner_id != 0 && g_zone_diff) {
                std::lock_guard<std::mutex> lk(g_box_owner_mx);
                g_box_owners[bzs].insert(owner_id);
            }
        }
        static std::atomic<int> spots_said{0};
        if (!spots.empty() && spots_said.fetch_add(1) == 0)
            EMF_LOG(kMod, "free build (server): %zu remembered spot zone(s) %.0f m wide in the zone list", spots.size(), g_spot_half.load() * 2);
    } else if (wc && wc.singleton("BuildZoneSystem") == bzs) {
        w = wc;
        side = "this game";
        const uint32_t me = emf::local_player();
        if (me && free_for(g_free_client, me)) ids.push_back(me);
    } else {
        static std::atomic<int> said{0};
        if (said.fetch_add(1) == 0)
            EMF_LOG(kMod, "free build: the zone list %p is neither world's BuildZoneSystem (server %p, this game %p): no player boxes", bzs,
                    ws ? ws.singleton("BuildZoneSystem") : nullptr, wc ? wc.singleton("BuildZoneSystem") : nullptr);
        return;
    }
    const int64_t step = int64_t(kAimStep * 4294967296.0);
    const double half_m = g_aim_half.load();  // (0.15.466) kAimHalf or the test size
    const int64_t half = int64_t(half_m * 4294967296.0);  // (0.15.464) around the middle of the player's grid cell
    auto cell_mid = [step](int64_t v) {
        int64_t q = v / step;
        if (v % step < 0) --q;  // floor for negative values
        return q * step + step / 2;
    };
    {
        static std::atomic<int> thread_said{0};
        if (thread_said.fetch_add(1) < 2)
            EMF_LOG(kMod, "free build (%s): the zone list is rebuilt on thread %lu", side, GetCurrentThreadId());  // (0.15.453, #7)
    }
    const uint64_t side_bit = uint64_t(w.is_server() ? 1 : 0) << 32;
    std::set<uint32_t> bypass;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        bypass = w.is_server() ? g_alt_server : g_alt_client;
    }
    for (uint32_t id : ids) {
        Pos p{};
        {
            std::lock_guard<std::mutex> lk(g_pos_mx);
            auto it = g_pos.find(side_bit | id);
            if (it == g_pos.end()) continue;  // no building tool out (or not read on a world step yet): no box
            p = it->second;
        }
        bool inside = false;  // (0.15.443) in an altar's area: the game's own rules, no Free build box
        for (const Box& a : altars) if (in_box(a, p.x, p.y, p.z)) { inside = true; break; }
        const bool also = inside && bypass.count(id) != 0;  // (0.15.453) an admin's "also inside altar areas"
        {
            static std::mutex said_mx;
            static std::unordered_map<uint64_t, bool> said;  // (world side, player) -> inside, logged on change
            std::lock_guard<std::mutex> lk(said_mx);
            const uint64_t k = (uint64_t(w.is_server() ? 1 : 0) << 32) | id;
            auto it = said.find(k);
            if (it == said.end() || it->second != inside) {
                said[k] = inside;
                EMF_LOG(kMod, "free build (%s): player %u at %.1f %.1f %.1f is %s an altar area (%zu known)%s", side, id,
                        double(p.x) / 4294967296.0, double(p.y) / 4294967296.0, double(p.z) / 4294967296.0, inside ? "inside" : "outside",
                        altars.size(), inside ? (also ? ": Free build box anyway (admin, also in altar areas)" : ": no Free build box") : "");
            }
        }
        if (inside && !also) continue;
        // (0.15.566, owner 2026-12-01 20:49 "use the old way, but it can't flood the server with too many messages", 21:30
        // "ok lets try that") every move of the area is a "Build zones changed" resend to every player (two each). The area
        // keeps its centre until the player is within kAimMargin m of its edge, and moves at most once every kAimMinMs
        // (standing and building: no moves; gliding: at most about 20 a minute). Tested 21:01: 4 m steps 545 resends in 8
        // minutes; the margin alone 129 in a session, nearly all while travelling.
        int64_t cx = cell_mid(p.x), cy = cell_mid(p.y), cz = cell_mid(p.z);
        {
            constexpr double kAimMargin = 4.0;
            constexpr DWORD kAimMinMs = 3000;
            struct Keep { int64_t x, y, z, half; DWORD at; };
            static std::mutex keep_mx;
            static std::unordered_map<uint64_t, Keep> keep;  // (side, player) -> the area's centre
            const int64_t reach = half - int64_t(kAimMargin * 4294967296.0);
            const DWORD now = GetTickCount();
            std::lock_guard<std::mutex> lk(keep_mx);
            auto it = keep.find(side_bit | id);
            const bool have = it != keep.end() && it->second.half == half;
            const bool inside_keep = have && reach > 0 && std::llabs(p.x - it->second.x) <= reach && std::llabs(p.y - it->second.y) <= reach &&
                              std::llabs(p.z - it->second.z) <= reach;
            if (have && (inside_keep || now - it->second.at < kAimMinMs)) {
                cx = it->second.x;
                cy = it->second.y;
                cz = it->second.z;
            } else {
                keep[side_bit | id] = {cx, cy, cz, half, now};
            }
        }
        int64_t b[6] = {cx - half, cy - half, cz - half, cx + half, cy + half, cz + half};
        uint8_t no_base[16] = {};
        uint32_t z_entity = 0;  // (0.15.470) the base data test (free_build_test_base.txt): none unless asked
        uint8_t z_abandoned = 0;
        const TestBase tb = w.is_server() ? TestBase(g_test_base.load()) : TestBase::Owner;  // (0.15.474) this game: owner = the player
        if (tb == TestBase::Entity || tb == TestBase::Owner) {  // (0.15.474) the moving area's owner: the player
            z_entity = id;
            // (0.15.563) NOT the nearest altar's base id here: tried 14:50, the moving area then made the server resend
            // that whole base each time it moved ("Could not prune enough replication states", the owner's game locked up,
            // 14:54). It keeps no base id; it is only there outside altar areas, while its player builds.
        } else if (tb == TestBase::Fixed) {
            z_entity = g_test_owner.load();
        } else if (tb == TestBase::Altar) {
            std::lock_guard<std::mutex> lk(g_altar_info_mx);
            double best = -1;
            for (const auto& kv : g_altar_info) {
                const double dx = double(kv.second.cx - p.x), dz = double(kv.second.cz - p.z), d2 = dx * dx + dz * dz;
                if (best < 0 || d2 < best) {
                    best = d2;
                    z_entity = kv.second.entity;
                    z_abandoned = kv.second.abandoned;
                    memcpy(no_base, kv.second.base_id, 16);
                }
            }
        }
        g_add_zone(bzs, 0, flag, 0, b, z_entity, z_abandoned, no_base);
        // (0.15.568) the moving area is NOT kept out of the gatherings any more: since game build 1313305 a hidden moving
        // area is refused (tested 2026-12-01 20:24-20:31). Only the remembered spots are (see the spots above).
        g_boxes.fetch_add(1);
        if (w.is_server()) {  // (0.15.466) for the speed log
            std::lock_guard<std::mutex> lk(g_seen_mx);
            BoxSeen& bs = g_seen[id];
            ++bs.passes;
            bs.x = cx;
            bs.z = cz;
        }
        if (g_box_said.fetch_add(1) < 4)
            EMF_LOG(kMod, "free build (%s): a build zone %.0f m wide around player %u at %.1f %.1f %.1f (grid cell centre %.0f %.0f %.0f)", side,
                    half_m * 2, id, double(p.x) / 4294967296.0, double(p.y) / 4294967296.0, double(p.z) / 4294967296.0,
                    double(cx) / 4294967296.0, double(cy) / 4294967296.0, double(cz) / 4294967296.0);
    }
}

// (0.15.459, #5 "is there a way to make free build mode not require a flame alter?", owner 19:41 "go ahead": research)
// The game empties the zone list each step in its programs clear_buildzones (server) and clear_buildzones_client (EMF
// 0.6.19's docs/ecs_programs.md #120, #121) and fills it in add_buildzones_server / add_buildzones_client (#55, #54).
// FlameKit's zones go in right after the clear (EMF hook_program, post), so they need no altar's addZone call. (0.15.553,
// owner 2026-11-24 12:33 "clean these up": the 0.15.459 probe's log lines and its two add_buildzones hooks are gone.)
// (0.15.460, #5) right after the game emptied zone list `bzs`: FlameKit's zones go in first, with or without an altar.
void after_clear(void* bzs, const char* side) {
    if (!bzs || !g_clear_path.load()) return;
    const int known = list0_flag(bzs);
    {
        static std::mutex mx;
        static std::unordered_map<void*, int> said;  // zone list -> the flag last logged for it
        std::lock_guard<std::mutex> lk(mx);
        auto it = said.find(bzs);
        if (it == said.end() || it->second != known) {
            said[bzs] = known;
            EMF_LOG(kMod, "free build (%s): FlameKit's zones go in right after the game empties its zone list %p (flag %d%s)", side, bzs,
                    known == kFlagUnknown ? 0 : known, known == kFlagUnknown ? ": no altar seen yet, 0 used" : ", as the game's altars");
        }
    }
    add_player_boxes(bzs, uint8_t(known == kFlagUnknown ? 0 : known), 0, true);
}
// (0.15.563) each zone list's rebuild number: one more at each clear (the game empties the list in one batch)
std::mutex g_rebuild_mx;
std::unordered_map<void*, uint64_t> g_rebuild;
void new_rebuild(void* bzs) {
    std::lock_guard<std::mutex> lk(g_rebuild_mx);
    ++g_rebuild[bzs];
}
uint64_t rebuild_of(void* bzs) {
    std::lock_guard<std::mutex> lk(g_rebuild_mx);
    return g_rebuild[bzs];
}
void probe_clear_server(void*, void*) {
    emf::World ws = emf::server_world();
    if (!ws) return;
    if (g_after_add.load() && g_clear_path.load()) {  // (0.15.563) zones go in after the altars
        new_rebuild(ws.singleton("BuildZoneSystem"));
        altar_new_pass(ws.singleton("BuildZoneSystem"));
    }
    else after_clear(ws.singleton("BuildZoneSystem"), "server");
}
void probe_clear_client(void*, void*) {
    emf::World wc = emf::client_world();
    if (!wc) return;
    if (g_after_add.load() && g_clear_path.load()) {
        new_rebuild(wc.singleton("BuildZoneSystem"));
        altar_new_pass(wc.singleton("BuildZoneSystem"));
    }
    else after_clear(wc.singleton("BuildZoneSystem"), "this game");
}
// (0.15.563) after the game added its own zones (the altars): FlameKit's zones go in at the end of the list.
void after_add(void* bzs, const char* side) {
    if (!bzs || !g_clear_path.load() || !g_after_add.load()) return;
    {  // (0.15.563, owner 15:02 "these freezes happen with free build off") once per rebuild: EMF calls a program's post
        // hook after each of its batches, and add_buildzones runs in a varying number of them, so the 15 spots went in once
        // or twice (the BuildingZones message flapped between 2,575 and 3,295 bytes = 15 zones), each flap a "Build zones
        // changed" and, with base ids, a resend of those bases (the freezes). The clear (one batch) starts each rebuild.
        static std::mutex mx;
        static std::unordered_map<void*, uint64_t> done;  // zone list -> the rebuild its zones went into
        static std::atomic<int> extra_said{0};
        const uint64_t now = rebuild_of(bzs);
        std::lock_guard<std::mutex> lk(mx);
        auto it = done.find(bzs);
        if (it != done.end() && it->second == now) {
            if (extra_said.fetch_add(1) < 3)
                EMF_LOG(kMod, "free build (%s): add_buildzones ran in more than one batch in this rebuild: FlameKit's zones went in once", side);
            return;
        }
        done[bzs] = now;
    }
    const int known = list0_flag(bzs);
    static std::atomic<int> said{0};
    if (said.fetch_add(1) < 2)
        EMF_LOG(kMod, "free build (%s): FlameKit's zones go in after the game's own zones (list %p, flag %d)", side, bzs,
                known == kFlagUnknown ? 0 : known);
    add_player_boxes(bzs, uint8_t(known == kFlagUnknown ? 0 : known), 0, true, false);
}
void probe_add_server(void*, void*) {
    if (emf::World ws = emf::server_world()) after_add(ws.singleton("BuildZoneSystem"), "server");
}
void probe_add_client(void*, void*) {
    if (emf::World wc = emf::client_world()) after_add(wc.singleton("BuildZoneSystem"), "this game");
}

// (0.15.563) Takes the moving areas FlameKit put into list 0 of `bzs` out of it (the others close up) and returns them
// (0x48 bytes each), so a game function can run as if they were not there; put_back appends them again.
std::vector<uint8_t> take_boxes(void* bzs, const std::set<uint32_t>& owners) {
    std::vector<uint8_t> out;
    if (!bzs || owners.empty()) return out;
    uint8_t* data = *reinterpret_cast<uint8_t**>(static_cast<uint8_t*>(bzs) + 0x10);
    uint64_t& count = *reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(bzs) + 0x18);
    if (!data || count > 100000) return out;
    uint64_t kept = 0;
    for (uint64_t i = 0; i < count; ++i) {
        uint8_t* z = data + i * 0x48;
        if (owners.count(*reinterpret_cast<uint32_t*>(z + 0x40))) {
            out.insert(out.end(), z, z + 0x48);
            continue;
        }
        if (kept != i) memmove(data + kept * 0x48, z, 0x48);
        ++kept;
    }
    count = kept;
    return out;
}
void put_back(void* bzs, const std::vector<uint8_t>& boxes) {
    if (!bzs || boxes.empty()) return;
    uint8_t* data = *reinterpret_cast<uint8_t**>(static_cast<uint8_t*>(bzs) + 0x10);
    uint64_t& count = *reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(bzs) + 0x18);
    memcpy(data + count * 0x48, boxes.data(), boxes.size());  // the slots they had: the capacity is unchanged
    count += boxes.size() / 0x48;
}
std::set<uint32_t> box_owners(void* bzs, bool forget) {
    std::lock_guard<std::mutex> lk(g_box_owner_mx);
    auto it = g_box_owners.find(bzs);
    if (it == g_box_owners.end()) return {};
    std::set<uint32_t> o = it->second;
    if (forget) it->second.clear();
    return o;
}

// (0.15.563) before the game's diff: FlameKit's moving areas out of list 0 (see g_zone_diff). The diff then empties the
// list, so they are not put back (FlameKit adds them again after add_buildzones).
// (0.15.563, owner 16:18 "Cannot build in Shroud", tested live 16:26-16:29) The moving areas are NOT kept out of the diff
// itself: the diff's "added" records are what clears the shroud in a new building area, so hidden there the player got
// "Cannot build in Shroud". Kept out of the two gatherings only, there are no freezes either (16:29: 6 "Build zones changed"
// in a minute instead of 300 to 500). The diff empties list 0, so the owners of this rebuild's moving areas are forgotten
// here (FlameKit adds the areas again after add_buildzones).
void zone_diff_detour(void* bzs) {
    box_owners(bzs, true);
    g_zone_diff(bzs);
}

// (0.15.563, 15:41: the diff alone did not stop the freezes) Each step the server also gathers list 0's areas
// (0x140932a30: every zone not abandoned, as float boxes; the same list goes into the save), hashes them (0x14068eca0)
// and on a new hash logs "[ecs] Build zones changed" and updates what each player is sent (0x1407a4cf0 before it). The
// moving areas are taken out for that gather and put back right after.
// (0.15.563, 15:50: still "Build zones changed" several times a second while walking, and freezes when a new spot came)
// A second gathering of list 0 (0x140941d30, hashed by 0x14068fc10, the other "Build zones changed") gets the same.
using GatherFn = void* (*)(void* out, void* vec, void* bzs);
GatherFn g_gather = nullptr;
GatherFn g_gather2 = nullptr;
void* gather2_detour(void* out, void* vec, void* bzs) {
    const std::vector<uint8_t> hidden = take_boxes(bzs, box_owners(bzs, false));
    void* r = g_gather2(out, vec, bzs);
    put_back(bzs, hidden);
    return r;
}
std::atomic<uint64_t> g_gather_hidden{0};
void* gather_detour(void* out, void* vec, void* bzs) {
    const std::vector<uint8_t> hidden = take_boxes(bzs, box_owners(bzs, false));
    void* r = g_gather(out, vec, bzs);
    put_back(bzs, hidden);
    if (!hidden.empty() && g_gather_hidden.fetch_add(1) < 2)
        EMF_LOG(kMod, "free build: %zu moving area(s) kept out of the game's zone gathering (list %p)", hidden.size() / 0x48, bzs);
    return r;
}

uint64_t add_zone_detour(void* bzs, uint8_t list, uint8_t flag, uint8_t owner, int64_t* box, uint32_t entity,
                         uint8_t abandoned, void* base_id) {
    if (box && list == 0 && owner == 0 && entity != 0 && base_id) {  // (0.15.470) a real altar's values, for the base data test
        AltarInfo ai;
        ai.cx = box[0] / 2 + box[3] / 2;
        ai.cy = box[1] / 2 + box[4] / 2;
        ai.cz = box[2] / 2 + box[5] / 2;
        ai.entity = entity;
        ai.abandoned = abandoned;
        memcpy(ai.base_id, base_id, 16);
        {
            std::lock_guard<std::mutex> lk2(g_altar_mx);
            g_altar_boxes[bzs].cur_info.push_back(ai);  // (0.15.563) this rebuild's altars
        }
        std::lock_guard<std::mutex> lk(g_altar_info_mx);
        const bool fresh = g_altar_info.find(entity) == g_altar_info.end();
        g_altar_info[entity] = ai;
        static int said = 0;
        if (fresh && said < 20) {
            ++said;
            const uint8_t* g = ai.base_id;
            EMF_LOG(kMod, "free build: altar zone of entity %u at %.0f %.0f %.0f, abandoned %u, base id %02x%02x%02x%02x-%02x%02x%02x%02x-%02x%02x%02x%02x-%02x%02x%02x%02x",
                    entity, double(ai.cx) / 4294967296.0, double(ai.cy) / 4294967296.0, double(ai.cz) / 4294967296.0, abandoned,
                    g[0], g[1], g[2], g[3], g[4], g[5], g[6], g[7], g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
        }
    }
    if (box && list == 0 && owner == 0) {  // (0.15.460) the flag the game uses for an altar, per zone list (logged when it changes)
        std::lock_guard<std::mutex> lk(g_altar_mx);
        auto it = g_list0_flag.find(bzs);
        if (it == g_list0_flag.end() || it->second != flag) {
            g_list0_flag[bzs] = flag;
            EMF_LOG(kMod, "free build: the game adds altars to zone list %p with flag %u (entity %u)", bzs, flag, entity);
        }
    }
    if (g_tab_mode.load() && box && list == 0 && owner == 0) {  // (0.15.566) the game makes the bigger area itself (its size list): no stretching
        static std::atomic<int> said{0};
        if (said.fetch_add(1) < 20)
            EMF_LOG(kMod, "bigger altar areas: zone of %u as the game made it: %.0f x %.0f x %.0f m (list %s)", entity,
                    double(box[3] - box[0]) / 4294967296.0, double(box[4] - box[1]) / 4294967296.0,
                    double(box[5] - box[2]) / 4294967296.0, g_tab_found.load() ? "found" : "not found yet");
        altar_add(bzs, box);
        return g_add_zone(bzs, list, flag, owner, box, entity, abandoned, base_id);
    }
    // (0.15.443) called with Free build off too: it starts each rebuild's altar list (then adds no boxes). (0.15.460)
    // Only when FlameKit's zones are not added right after the list is emptied (g_clear_path).
    if (box && list == 0 && owner == 0 && !g_clear_path.load()) add_player_boxes(bzs, flag, entity);
    const float factor = g_factor.load();
    if (g_altar_on.load() && factor > 1.001f && box && list == 0 && owner == 0) {
        int64_t big[6];
        for (int i = 0; i < 3; ++i) {
            const int64_t lo = box[i], hi = box[3 + i];
            const int64_t mid = lo / 2 + hi / 2;
            const int64_t half = hi / 2 - lo / 2;
            big[i] = mid - int64_t(double(half) * factor);
            big[3 + i] = mid + int64_t(double(half) * factor);
        }
        g_altars.fetch_add(1);
        if (g_zone_said.fetch_add(1) < 20)
            EMF_LOG(kMod, "bigger altar areas: zone of %u: %.0f x %.0f x %.0f m -> %.0f x %.0f x %.0f m", entity,
                    double(box[3] - box[0]) / 4294967296.0, double(box[4] - box[1]) / 4294967296.0, double(box[5] - box[2]) / 4294967296.0,
                    double(big[3] - big[0]) / 4294967296.0, double(big[4] - big[1]) / 4294967296.0, double(big[5] - big[2]) / 4294967296.0);
        altar_add(bzs, big);  // (0.15.443)
        const uint64_t r = g_add_zone(bzs, list, flag, owner, big, entity, abandoned, base_id);
        static std::atomic<int> back{0};
        if (back.fetch_add(1) < 3) EMF_LOG(kMod, "bigger altar areas: addZone returned for %u", entity);  // (0.15.418) where a freeze is
        return r;
    }
    if (box && list == 0 && owner == 0) altar_add(bzs, box);  // (0.15.443)
    return g_add_zone(bzs, list, flag, owner, box, entity, abandoned, base_id);
}
// (0.15.466, owner 22:33 "im not convinced it was just the size", 22:34 "yes" to "fkbuild size <m>") a test size for the
// moving Free build area on the owner's own server: free_build_test_size.txt (FlameKit's folder, the server's) holds the
// area's width in m (4 to 112); without the file (or another value) it is the normal 16 m (kAimHalf). Written by the
// command "fkbuild size <m>" ("fkbuild size off" removes it) or by hand. Read every 15 steps; logged on change. Only
// the server's area: the player's own game keeps 16 m (what the server does is what is being measured).
constexpr double kTestMinM = 4.0, kTestMaxM = 112.0;
// (0.15.479, owner 2026-11-23 12:01 "prevent players from damaging structures while the raid is active", 12:03 "yes
// research both we need that setting") RAID LOCK: the game's own way. Each player's permissions are one byte, +0x9d of
// his 0xA0-byte entry in the BasicPlayerInfos singleton (entry (id-1), +0 = the player's entity id): server exe 1287369
// getPermissions 0x140163040 and isAdmin 0x140165720 read exactly that; the bits are EMF's EMF_PERM_* (0x01 the game's
// admin, 0x02 access inventories, 0x04 EDIT BASE, 0x08 edit world, 0x10 extend base, 0x20 receive XP). The game's
// building cursor (server_cursor_no_prediction) asks for it, and its base protection turns a hit by a player without the
// build permission into a ProhibitedHit. raid_lock_server.txt (written by features/spawn_nodes.lua): player entity ids,
// one a line; while a player is listed his EDIT BASE bit is cleared, so the game itself refuses his changes to bases;
// when he is no longer listed the bit is set back (only if it was set, and only while the entry is still his). Read
// every 15 server steps; every change logged. A reload or restart of the server gives every player his group's
// permissions again anyway (they are not saved).
constexpr uint8_t kPermEditBase = 0x04;
constexpr size_t kPlayerInfoSize = 0xA0, kPermOffset = 0x9d;
std::unordered_map<uint32_t, uint8_t> g_locked;  // player -> his permission byte before the lock (world thread only)

// The permission byte of player `id` in this world, or nullptr when his entry is not there.
uint8_t* perm_byte(emf::World w, uint32_t id) {
    if (id < 1 || id > 1023) return nullptr;
    auto* infos = static_cast<uint8_t*>(w.singleton("BasicPlayerInfos"));
    if (!infos) return nullptr;
    uint8_t* entry = infos + size_t(id - 1) * kPlayerInfoSize;
    if (*reinterpret_cast<uint32_t*>(entry) != id) return nullptr;
    return entry + kPermOffset;
}

void read_raid_lock(emf::World w) {
    std::set<uint32_t> want;
    if (FILE* f = _wfopen(lua_file(L"raid_lock_server.txt").c_str(), L"r")) {
        unsigned long id = 0;
        while (fscanf(f, "%lu", &id) == 1 && want.size() < 64) want.insert(uint32_t(id));
        fclose(f);
    }
    for (uint32_t id : want) {
        if (g_locked.count(id)) continue;
        uint8_t* b = perm_byte(w, id);
        if (!b) continue;
        g_locked[id] = *b;
        *b = uint8_t(*b & ~kPermEditBase);
        EMF_LOG(kMod, "raid lock: player %u may not change bases now (permissions 0x%02x -> 0x%02x)", id, g_locked[id], *b);
    }
    for (auto it = g_locked.begin(); it != g_locked.end();) {
        if (want.count(it->first)) { ++it; continue; }
        uint8_t* b = perm_byte(w, it->first);
        if (b && (it->second & kPermEditBase)) *b = uint8_t(*b | kPermEditBase);
        EMF_LOG(kMod, "raid lock: player %u may change bases again%s (permissions 0x%02x)", it->first, b ? "" : " (his entry is gone: nothing to set back)",
                b ? *b : 0);
        it = g_locked.erase(it);
    }
}

// (0.15.486, owner 13:02 "certain monster won't take any damage from me?", 13:05 "yeah thats it.. I turned that option off
// and I can kill them again") RAID PROTECTION OF PLACED OBJECTS, here instead of the Lua hit rule {from = "players",
// to = "objects", cancel}: EMF's "objects" class is any entity the game marks Destructible, and some monsters (the
// Undead) are, so that rule made them unkillable during a raid. raid_protect_server.txt (features/spawn_nodes.lua: "1"
// while a protecting group runs or has a monster alive) switches g_protect_objects; protect_hit (EMF's on_hit_before, on
// the game's impact thread) then cancels a player's hit on anything without a faction: placed objects (chests,
// stations, doors) and the world's props. Never a hit on a creature (it has a faction: a monster, an animal, a villager)
// or on a player. Counted, and the count logged every 15 s while it is not 0 (no logging on the impact thread).
// (0.15.551) And a player's hit on a base's pet or animal: see protect_hit.
std::atomic<bool> g_protect_objects{false};
std::atomic<uint32_t> g_protect_cancels{0};
std::atomic<uint32_t> g_protect_last_target{0};
std::atomic<uint32_t> g_protect_last_attacker{0};
bool g_protect_hook = false;

bool has_faction(EmfWorld* w, uint32_t id) {  // a Faction other than Environment, on the entity or its template
    auto* a = emf::api();
    uint64_t size = 0;
    const void* f = a->get_component(w, gen::ecs::Faction::kHash, id, &size);
    if (!f && a->get_template_component) f = a->get_template_component(w, gen::ecs::Faction::kHash, id, &size);
    return f && *static_cast<const uint8_t*>(f) != 0;
}

// (0.15.525, owner 18:32 "at what point did I ever fucking say to make is so monster cannot attack each other", 18:35
// "fix the fuck up you made") A spawn node group's "Monsters spare animals, pets and villagers": until 0.15.524 an
// EMF hit rule {from = monster, to = "creatures", cancel}, and EMF's creatures are every creature, so raid monsters
// could not hurt other monsters either. Now spare_server.txt (features/spawn_nodes.lua: the ids of the living monsters
// of every group with the switch on, one line) and spare_hit below: a listed monster's hit (it is the attacker: the
// shooter of an arrow too) is cancelled only on an animal, a pet or a villager: faction 5 Wildlife, 6 WildBeast,
// 11 PlayerAlly, 12 FarmAnimal, or a tame one (IsTame). Its hits on players and on other monsters land. Counted and
// logged every 15 s while not 0; the list's size logged when it changes.
std::mutex g_spare_mutex;
std::unordered_set<uint32_t> g_spare_ids;
std::atomic<bool> g_spare_any{false};
std::atomic<uint32_t> g_spare_cancels{0};
std::atomic<uint32_t> g_spare_last_attacker{0};
std::atomic<uint32_t> g_spare_last_target{0};
std::atomic<uint32_t> g_spare_last_faction{0};

bool spare_target(EmfWorld* w, const EmfHit* hit) {
    const uint8_t f = hit->target_faction;
    if (f == 5 || f == 6 || f == 11 || f == 12) return true;
    auto* a = emf::api();
    return a->get_component(w, gen::ecs::IsTame::kHash, hit->target, nullptr) != nullptr;
}

void spare_hit(EmfWorld* w, EmfHit* hit) {
    if (!g_spare_any.load(std::memory_order_relaxed)) return;
    if (hit->kind != EMF_HIT_KIND_HIT || hit->cancel || (hit->flags & EMF_HIT_HEALING) || !hit->attacker) return;
    {
        std::lock_guard<std::mutex> lk(g_spare_mutex);
        if (!g_spare_ids.count(hit->attacker)) return;
    }
    if (!spare_target(w, hit)) return;
    hit->cancel = 1;
    g_spare_cancels.fetch_add(1, std::memory_order_relaxed);
    g_spare_last_attacker.store(hit->attacker, std::memory_order_relaxed);
    g_spare_last_target.store(hit->target, std::memory_order_relaxed);
    g_spare_last_faction.store(hit->target_faction, std::memory_order_relaxed);
}

void read_spare() {  // every 15 server steps, with read_raid_protect
    std::string text;
    if (FILE* f = _wfopen(lua_file(L"spare_server.txt").c_str(), L"r")) {
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
        fclose(f);
    }
    static std::string last;
    if (text != last) {
        last = text;
        std::unordered_set<uint32_t> ids;
        const char* p = text.c_str();
        while (*p) {
            char* end = nullptr;
            const unsigned long v = strtoul(p, &end, 10);
            if (end == p) { ++p; continue; }
            if (v) ids.insert(static_cast<uint32_t>(v));
            p = end;
        }
        const size_t count = ids.size();
        {
            std::lock_guard<std::mutex> lk(g_spare_mutex);
            g_spare_ids.swap(ids);
        }
        g_spare_any = count > 0;
        EMF_LOG(kMod, "spare: %zu raid monster(s) listed: their hits on animals, pets and villagers are cancelled, on monsters and players they land%s", count,
                g_protect_hook ? "" : " (NOT in force: no hook before hits here)");
    }
    static uint32_t steps = 0;
    if (++steps % 60 == 0) {  // every 15 s
        const uint32_t n = g_spare_cancels.exchange(0);
        if (n) EMF_LOG(kMod, "spare: %u raid monster hit(s) on animals, pets or villagers cancelled in the last 15 s (last: monster %u on entity %u, faction %u)", n,
                       g_spare_last_attacker.load(), g_spare_last_target.load(), g_spare_last_faction.load());
    }
}

// (0.15.551, owner 2026-11-24 12:12 ""Players cannot damage base structures during raid" should also prevent player
// damage to pets and animals ... to prevent player damage from hurting and killing pets and animals in the base") while
// the protection is on, a player's hit on a base's pet or animal is cancelled too: a tame one (IsTame on the entity: the
// base's tamed animals and pets, whose faction reads Environment) or faction 12 FarmAnimal. Wild animals, villagers,
// monsters and players are not covered by this. Counted apart from the placed objects, logged every 15 s while not 0.
std::atomic<uint32_t> g_protect_pet_cancels{0};
std::atomic<uint32_t> g_protect_pet_last_target{0};
std::atomic<uint32_t> g_protect_pet_last_attacker{0};

void protect_hit(EmfWorld* w, EmfHit* hit, void*) {
    if (!hit) return;
    spare_hit(w, hit);  // (0.15.525)
    if (!g_protect_objects.load(std::memory_order_relaxed)) return;
    if (hit->kind != EMF_HIT_KIND_HIT || hit->cancel || (hit->flags & EMF_HIT_HEALING) || !hit->attacker) return;
    auto* a = emf::api();
    if ((hit->target_faction == 12 || a->get_component(w, gen::ecs::IsTame::kHash, hit->target, nullptr))
        && a->get_component(w, emf::detail::kPlayerStateHash, hit->attacker, nullptr)) {  // (0.15.551) a player's hit on a base's pet or animal
        hit->cancel = 1;
        g_protect_pet_cancels.fetch_add(1, std::memory_order_relaxed);
        g_protect_pet_last_target.store(hit->target, std::memory_order_relaxed);
        g_protect_pet_last_attacker.store(hit->attacker, std::memory_order_relaxed);
        return;
    }
    if (hit->target_faction != 0) return;  // a creature or a player: never
    if (!a->get_component(w, emf::detail::kPlayerStateHash, hit->attacker, nullptr)) return;  // not a player's hit
    if (a->get_component(w, emf::detail::kPlayerStateHash, hit->target, nullptr)) return;
    if (has_faction(w, hit->target) || (hit->part != hit->target && has_faction(w, hit->part))) return;
    hit->cancel = 1;
    g_protect_cancels.fetch_add(1, std::memory_order_relaxed);
    g_protect_last_target.store(hit->target, std::memory_order_relaxed);
    g_protect_last_attacker.store(hit->attacker, std::memory_order_relaxed);
}

// (2026-12-02 20:55) FlameKit's own hook before hits (core_hits.cpp): on game build 1313305 EMF's on_hit_before is off
// ("the ApplyHitToEntity signature is not usable"), so raid protection and the raid monsters' "spare" did nothing since
// the update (the log: "NOT in force"). The same checks (protect_hit) run on FlameKit's hook: the hit as EMF gave it,
// with the target's faction from its Faction (the entity's, else its template's), as EMF's target_faction.
uint8_t faction_of(EmfWorld* w, uint32_t id) {
    auto* a = emf::api();
    uint64_t size = 0;
    const void* f = a->get_component(w, gen::ecs::Faction::kHash, id, &size);
    if (!f && a->get_template_component) f = a->get_template_component(w, gen::ecs::Faction::kHash, id, &size);
    return f ? *static_cast<const uint8_t*>(f) : 0;
}
bool protect_before(const fkhits::HitInfo& h) {
    if (!g_spare_any.load(std::memory_order_relaxed) && !g_protect_objects.load(std::memory_order_relaxed)) return false;
    auto* a = emf::api();
    EmfWorld* w = a && a->server_world ? a->server_world() : nullptr;
    if (!w) return false;
    EmfHit hit{};
    hit.size = sizeof hit;
    hit.attacker = h.attacker;
    hit.source = h.source;
    hit.target = h.target;
    hit.part = h.part ? h.part : h.target;
    hit.amount = -h.health_change;
    hit.flags = h.flags;
    hit.kind = EMF_HIT_KIND_HIT;
    hit.target_faction = faction_of(w, h.target);
    protect_hit(w, &hit, nullptr);
    return hit.cancel != 0;
}

void read_raid_protect() {  // every 15 server steps
    bool on = false;
    if (FILE* f = _wfopen(lua_file(L"raid_protect_server.txt").c_str(), L"r")) {
        int c = fgetc(f);
        on = c == '1';
        fclose(f);
    }
    if (on != g_protect_objects.load()) {
        g_protect_objects = on;
        EMF_LOG(kMod, "raid protection: players' hits on placed objects (anything without a faction) and on pets and animals (tame or farm animals) are %s%s", on ? "cancelled now" : "allowed again",
                g_protect_hook ? "" : " (NOT in force: no hook before hits here)");
    }
    static uint32_t steps = 0;
    if (++steps % 60 == 0) {  // every 15 s
        const uint32_t n = g_protect_cancels.exchange(0);
        if (n) EMF_LOG(kMod, "raid protection: %u player hit(s) on placed objects cancelled in the last 15 s (last: player %u on entity %u)", n,
                       g_protect_last_attacker.load(), g_protect_last_target.load());
        const uint32_t np = g_protect_pet_cancels.exchange(0);  // (0.15.551)
        if (np) EMF_LOG(kMod, "raid protection: %u player hit(s) on pets and animals cancelled in the last 15 s (last: player %u on entity %u)", np,
                        g_protect_pet_last_attacker.load(), g_protect_pet_last_target.load());
    }
}

// (0.15.488, owner 13:32 "when it announces the raid beginning can it say where its near? like I'm in "Melissa's
// Hideaway" base area", 13:37 "or whatever the nearest map marker is..") Two files for the Lua (features/spawn_nodes.lua),
// written every 30 s on the server when they changed:
// - base_names_server.txt: "x y z<TAB>name" per flame altar (an entity with BaseIdComponent); the name is the one a
//   player gave it: its CustomPlayerString key looked up in the server's "CustomPlayerStringsSystem" pool (entries of
//   0x140 bytes from the pointer at +0x1e8, their number at +0x1e0; key +0x10, text pointer +0x18 = the entry's own
//   +0x38, length +0x20: as in the player's game, flamekit_native.cpp read_custom_names). A text is only believed when
//   its FNV-1a 64 is its key (the game's own key for a name), so a wrong layout gives no name, never a wrong one.
// (0.15.490: the map places' file is gone; the place of a raid comes from the minimap of the player who started or
// triggered it, flamekit_native.cpp where_now.txt.)
bool read_mem(uint64_t at, void* into, size_t n) {
    SIZE_T got = 0;
    return at > 0x10000 && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(at), into, n, &got) && got == n;
}
uint64_t fnv64(const char* p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; ++i) { h ^= static_cast<unsigned char>(p[i]); h *= 0x100000001b3ull; }
    return h;
}
void server_names(void* sys, std::unordered_map<uint64_t, std::string>& names, uint32_t& pool_size) {
    const uint64_t b = reinterpret_cast<uint64_t>(sys);
    uint32_t capacity = 0;
    uint64_t pool = 0;
    pool_size = 0;
    if (!b || !read_mem(b + 0x1e0, &capacity, 4) || !read_mem(b + 0x1e8, &pool, 8)) return;
    if (capacity == 0 || capacity > 65536) return;
    pool_size = capacity;
    std::vector<uint8_t> all(static_cast<size_t>(capacity) * 0x140);
    if (!read_mem(pool, all.data(), all.size())) return;
    for (uint32_t i = 0; i < capacity; ++i) {
        const uint8_t* e = &all[static_cast<size_t>(i) * 0x140];
        uint64_t key, text, length;
        std::memcpy(&key, e + 0x10, 8);
        std::memcpy(&text, e + 0x18, 8);
        std::memcpy(&length, e + 0x20, 8);
        if (!key || text != pool + static_cast<uint64_t>(i) * 0x140 + 0x38 || length == 0 || length > 0x100) continue;
        const char* t = reinterpret_cast<const char*>(e + 0x38);
        if (fnv64(t, static_cast<size_t>(length)) != key) continue;
        std::string name(t, static_cast<size_t>(length));
        for (char& c : name) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        names[key] = name;
    }
}
bool write_if_changed(const wchar_t* file, const wchar_t* tmp_file, const std::string& text, std::string& last) {
    if (text == last) return false;
    const std::wstring dest = lua_file(file), tmp = lua_file(tmp_file);
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) return false;
    const bool ok = text.empty() || std::fwrite(text.data(), 1, text.size(), f) == text.size();
    std::fclose(f);
    if (!ok || !MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING)) return false;
    last = text;
    return true;
}
void write_places(emf::World w) {
    static std::string last_bases;
    std::unordered_map<uint64_t, std::string> names;
    uint32_t pool_size = 0;
    if (void* sys = w.singleton("CustomPlayerStringsSystem")) server_names(sys, names, pool_size);
    std::vector<std::string> bases;
    size_t named = 0;
    char line[400];
    w.for_each_entity([&](uint32_t id) {
        const bool base = w.get<gen::ecs::BaseIdComponent>(id) != nullptr;
        if (!base) return;
        const auto* ct = w.get<gen::ecs::CurrentTransform>(id);
        if (!ct) return;
        const double x = double(ct->transform.position.x) / 4294967296.0, y = double(ct->transform.position.y) / 4294967296.0,
                     z = double(ct->transform.position.z) / 4294967296.0;
        if (base) {
            std::string name;
            if (const auto* cps = w.get<gen::ecs::CustomPlayerString>(id)) {
                auto it = names.find(cps->stringId.value);
                if (it != names.end()) name = it->second, ++named;
            }
            std::snprintf(line, sizeof line, "%.1f %.1f %.1f\t%s\n", x, y, z, name.c_str());
            bases.push_back(line);
        }
    });
    std::sort(bases.begin(), bases.end());
    std::string tb;
    for (const auto& l : bases) tb += l;
    if (write_if_changed(L"base_names_server.txt", L"base_names_server.tmp", tb, last_bases))
        EMF_LOG(kMod, "raid places: %zu flame altar(s), %zu with a name (%zu name(s) read from the server's pool of %u)", bases.size(), named,
                names.size(), pool_size);
}

void read_test_base() {  // (0.15.470) see g_test_base
    char w[16] = {};
    unsigned long fixed = 0;
    if (FILE* f = _wfopen(lua_file(L"free_build_test_base.txt").c_str(), L"r")) {
        if (fscanf(f, "%15s", w) != 1) w[0] = 0;
        if (strcmp(w, "id") == 0 && fscanf(f, "%lu", &fixed) != 1) fixed = 0;
        fclose(f);
    }
    const TestBase tb = strcmp(w, "entity") == 0 ? TestBase::Entity
                        : strcmp(w, "altar") == 0 ? TestBase::Altar
                        : (strcmp(w, "id") == 0 && fixed) ? TestBase::Fixed
                        : strcmp(w, "none") == 0 ? TestBase::None
                                                 : TestBase::Owner;  // (0.15.474) no file: the normal way, owner numbers
    if (int(tb) != g_test_base.load() || (tb == TestBase::Fixed && fixed != g_test_owner.load())) {
        g_test_owner = uint32_t(fixed);
        g_test_base = int(tb);
        EMF_LOG(kMod, "free build (server): TEST base data from free_build_test_base.txt: %s (%lu)",
                tb == TestBase::Entity ? "the player's own entity id, no base id"
                : tb == TestBase::Altar ? "the nearest real flame altar's entity, base id and abandoned flag"
                : tb == TestBase::Fixed ? "a fixed owner entity id, no base id"
                : tb == TestBase::Owner ? "normal (owner numbers: the player for the moving area, a reserved id per remembered spot)"
                                        : "none (entity 0 for every FlameKit zone, the old way)", fixed);
    }
}

void read_test_size() {
    double m = 0;
    if (FILE* f = _wfopen(lua_file(L"free_build_test_size.txt").c_str(), L"r")) {
        if (fscanf(f, "%lf", &m) != 1) m = 0;
        fclose(f);
    }
    const double half = (m >= kTestMinM && m <= kTestMaxM) ? m / 2 : kAimHalf;
    if (half != g_aim_half.load()) {
        g_aim_half = half;
        if (half == kAimHalf) EMF_LOG(kMod, "free build (server): the Free build area is the normal %.0f m again (no test size)", kAimHalf * 2);
        else EMF_LOG(kMod, "free build (server): TEST size from free_build_test_size.txt: the Free build area is %.0f m (normal %.0f m)", half * 2, kAimHalf * 2);
    }
}

// ---- (0.15.466) the server speed log (see the header) ----
constexpr double kSlowMs = 20.0;      // a minute whose steps average more than this is SLOW (normal: 16.7 ms, 60 a second)
constexpr double kMinuteS = 60.0;     // one line per this many seconds
uint64_t ft(const FILETIME& f) { return (uint64_t(f.dwHighDateTime) << 32) | f.dwLowDateTime; }


uint64_t process_cpu() {
    FILETIME c, e, k, u;
    return GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u) ? ft(k) + ft(u) : 0;
}

// ---- (0.15.467, owner 00:22 "doesnt sound like you know how to identify the problem", "yes" to a sampler) ----
// THE SAMPLER: where the world step thread spends its time while the server runs slow. Only when the server's FlameKit
// folder has speed_sampler.txt saying "on" (Claude sets it on the owner's own test server; never on G-Portal), and only
// in the minute after a SLOW minute (and on while the minutes stay SLOW). About kSamplesPerMin times a minute a thread of
// its own pauses the world step thread (SuspendThread), reads where it is and walks its call chain (RtlVirtualUnwind, up
// to kFrames calls, guarded by __try: nothing is allocated or logged while it is paused; a few microseconds), then lets
// it go. At the minute's end the functions it was in most (and those most often in its call chain) are logged as
// "module 0xADDRESS" (the game's own code at its usual base 0x140000000, so the addresses match EMF's notes).
constexpr int kFrames = 16;
constexpr uint32_t kSamplesPerMin = 1000;
std::atomic<bool> g_sampling{false};
std::atomic<uint32_t> g_sample_tid{0};
std::mutex g_sample_mx;
std::unordered_map<uint64_t, uint32_t> g_leaf, g_chain;  // function start -> samples (under g_sample_mx)
uint32_t g_samples = 0, g_sample_fail = 0;               // under g_sample_mx

// One sample of thread `h` (paused by the caller): the start of each function in its call chain, innermost first.
// Plain C (no objects with destructors) so __try can guard it. Returns how many were found (0: none read).
int walk_stack(HANDLE h, uint64_t* starts) {
    alignas(16) CONTEXT c;
    memset(&c, 0, sizeof(c));
    c.ContextFlags = CONTEXT_FULL;
    if (!GetThreadContext(h, &c)) return 0;
    int n = 0;
    __try {
        for (int i = 0; i < kFrames && c.Rip; ++i) {
            DWORD64 base = 0;
            PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
            starts[n++] = f ? base + f->BeginAddress : c.Rip;
            if (!f) {  // a leaf without unwind data: its return address is on top of the stack
                if (c.Rsp & 7) break;
                c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp);
                c.Rsp += 8;
            } else {
                PVOID handler_data = nullptr;
                DWORD64 frame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &handler_data, &frame, nullptr);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return n;
}

void sampler_thread() {
    const DWORD wait_ms = 60000 / kSamplesPerMin;
    for (;;) {
        if (!g_sampling.load() || !g_sample_tid.load()) {
            Sleep(250);
            continue;
        }
        uint64_t starts[kFrames] = {};
        int n = 0;
        if (HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, g_sample_tid.load())) {
            if (SuspendThread(h) != DWORD(-1)) {
                n = walk_stack(h, starts);
                ResumeThread(h);
            }
            CloseHandle(h);
        }
        {
            std::lock_guard<std::mutex> lk(g_sample_mx);
            if (n == 0) {
                ++g_sample_fail;
            } else {
                ++g_samples;
                ++g_leaf[starts[0]];
                for (int i = 0; i < n; ++i) {  // each function once per sample
                    bool seen = false;
                    for (int j = 0; j < i; ++j) seen = seen || starts[j] == starts[i];
                    if (!seen) ++g_chain[starts[i]];
                }
            }
        }
        Sleep(wait_ms);
    }
}

// (0.15.468) The exported function of module `m` at or before `rva`, as "Name+0xoff" ("" when it has no exports).
std::string export_near(HMODULE m, uint32_t rva) {
    const auto* base = reinterpret_cast<const uint8_t*>(m);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir.VirtualAddress || !dir.Size) return "";
    const auto* ed = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base + dir.VirtualAddress);
    const auto* fns = reinterpret_cast<const uint32_t*>(base + ed->AddressOfFunctions);
    const auto* names = reinterpret_cast<const uint32_t*>(base + ed->AddressOfNames);
    const auto* ords = reinterpret_cast<const uint16_t*>(base + ed->AddressOfNameOrdinals);
    uint32_t best = 0;
    const char* best_name = nullptr;
    for (uint32_t i = 0; i < ed->NumberOfNames; ++i) {
        const uint32_t f = fns[ords[i]];
        if (f <= rva && f >= best) {
            best = f;
            best_name = reinterpret_cast<const char*>(base + names[i]);
        }
    }
    if (!best_name) return "";
    char b[120];
    snprintf(b, sizeof(b), "%s+0x%x", best_name, rva - best);
    return b;
}

// "module 0xADDRESS": the game's own code at its usual base (from its PE header), other modules as module+offset.
std::string where(uint64_t a) {
    HMODULE m = nullptr;
    char buf[160];
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(a), &m) || !m) {
        snprintf(buf, sizeof(buf), "0x%llx (no module)", (unsigned long long)a);
        return buf;
    }
    wchar_t wpath[MAX_PATH] = {};
    GetModuleFileNameW(m, wpath, MAX_PATH);
    std::wstring wp(wpath);
    wp = wp.substr(wp.find_last_of(L"\\/") + 1);
    char name[96] = {};
    WideCharToMultiByte(CP_UTF8, 0, wp.c_str(), -1, name, sizeof(name) - 1, nullptr, nullptr);
    const uint64_t rva = a - uint64_t(m);
    // (0.15.468) the game at its usual base 0x140000000 (Windows writes the real base into the loaded header, so the
    // header cannot tell it); other modules by their nearest exported name (ntdll's RtlAllocateHeap and the like)
    if (m == GetModuleHandleW(nullptr)) {
        snprintf(buf, sizeof(buf), "%s 0x%llx", name, (unsigned long long)(0x140000000ull + rva));
        return buf;
    }
    const std::string ex = export_near(m, uint32_t(rva));
    if (!ex.empty()) snprintf(buf, sizeof(buf), "%s!%s", name, ex.c_str());
    else snprintf(buf, sizeof(buf), "%s+0x%llx", name, (unsigned long long)rva);
    return buf;
}

std::string top_list(const std::unordered_map<uint64_t, uint32_t>& m, uint32_t total, size_t count) {
    std::vector<std::pair<uint64_t, uint32_t>> v(m.begin(), m.end());
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::string out;
    char b[200];
    for (size_t i = 0; i < v.size() && i < count; ++i) {
        snprintf(b, sizeof(b), "%s%s %.0f%%", out.empty() ? "" : "; ", where(v[i].first).c_str(), total ? v[i].second * 100.0 / total : 0.0);
        out += b;
    }
    return out.empty() ? "none" : out;
}

// (0.15.468, owner 07:10 "its probably running into an exception over and over or something like that") THE EXCEPTION
// COUNTER: with the sampler on, a vectored handler counts every exception raised in the process (it only counts: the
// search goes on as before), by where it was raised and its code, kept in a fixed table without locks (an exception
// can come while any lock is held). Logged once a minute with the speed line: how many, how many on the world step
// thread, and the most frequent places.
struct ExcSlot { std::atomic<uint64_t> addr{0}; std::atomic<uint32_t> code{0}; std::atomic<uint32_t> count{0}; };
constexpr size_t kExcSlots = 64;
ExcSlot g_exc[kExcSlots];
std::atomic<uint32_t> g_exc_total{0}, g_exc_world{0}, g_exc_lost{0};
std::atomic<bool> g_exc_on{false};

LONG CALLBACK exc_counter(PEXCEPTION_POINTERS ep) {
    if (!g_exc_on.load(std::memory_order_relaxed) || !ep || !ep->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;
    g_exc_total.fetch_add(1, std::memory_order_relaxed);
    if (GetCurrentThreadId() == g_sample_tid.load(std::memory_order_relaxed)) g_exc_world.fetch_add(1, std::memory_order_relaxed);
    const uint64_t a = uint64_t(ep->ExceptionRecord->ExceptionAddress);
    size_t i = size_t((a >> 4) * 0x9E3779B97F4A7C15ull >> 58) % kExcSlots;
    for (size_t n = 0; n < kExcSlots; ++n, i = (i + 1) % kExcSlots) {
        uint64_t cur = g_exc[i].addr.load(std::memory_order_relaxed);
        if (cur == 0 && g_exc[i].addr.compare_exchange_strong(cur, a)) {
            g_exc[i].code = ep->ExceptionRecord->ExceptionCode;
            cur = a;
        }
        if (cur == a) {
            g_exc[i].count.fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_SEARCH;
        }
    }
    g_exc_lost.fetch_add(1, std::memory_order_relaxed);
    return EXCEPTION_CONTINUE_SEARCH;
}

// The minute's exceptions as one log line (and the counts back to 0).
void exc_report(uint32_t minute, bool slow) {
    const uint32_t total = g_exc_total.exchange(0), world = g_exc_world.exchange(0), lost = g_exc_lost.exchange(0);
    std::vector<std::tuple<uint32_t, uint64_t, uint32_t>> v;  // count, address, code
    for (auto& e : g_exc) {
        const uint32_t c = e.count.exchange(0);
        if (c) v.emplace_back(c, e.addr.load(), e.code.load());
    }
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return std::get<0>(a) > std::get<0>(b); });
    std::string top;
    char b[220];
    for (size_t i = 0; i < v.size() && i < 8; ++i) {
        snprintf(b, sizeof(b), "%s%u x code 0x%08x at %s", top.empty() ? "" : "; ", std::get<0>(v[i]), std::get<2>(v[i]),
                 where(std::get<1>(v[i])).c_str());
        top += b;
    }
    EMF_LOG(kMod, "server speed, minute %u%s: exceptions: %u (%u on the world step thread)%s%s%s", minute, slow ? " SLOW" : "",
            total, world, lost ? ", some not placed" : "", top.empty() ? "" : ": ", top.c_str());
}

// (0.15.469, owner 07:24 "build it") THE CHUNK COUNTER: how often the game unpacks terrain (terraforming) chunk data.
// The sampler found the slow work in the server's two terraforming voxel data stores (made at 0x1407ab3ba / 0x1407ab415
// by 0x140834510, budgets 38 MB and 20 MB), which unpack chunks with the game's decompressor 0x1408514b0
// (enshrouded_server.exe build 1287369; its 40 first bytes, unique in the server exe: kUnpack in game_sigs.inc). Its arguments:
// (result*, destination slice*, source slice*), a slice's length at +8. Hooked only on a dedicated server whose
// speed_sampler.txt says "on" when it starts; the detour only counts (calls, packed and unpacked bytes, the world step
// thread apart) and calls the game's own function. Logged each minute with the sampler's lines.
using UnpackFn = void* (*)(void*, void*, void*);
UnpackFn g_unpack = nullptr;
std::atomic<uint64_t> g_unpack_world{0}, g_unpack_other{0}, g_unpack_in{0}, g_unpack_out{0};

void* unpack_detour(void* result, void* dst, void* src) {
    if (GetCurrentThreadId() == g_sample_tid.load(std::memory_order_relaxed)) g_unpack_world.fetch_add(1, std::memory_order_relaxed);
    else g_unpack_other.fetch_add(1, std::memory_order_relaxed);
    if (src) g_unpack_in.fetch_add(*reinterpret_cast<const uint64_t*>(static_cast<const char*>(src) + 8), std::memory_order_relaxed);
    if (dst) g_unpack_out.fetch_add(*reinterpret_cast<const uint64_t*>(static_cast<const char*>(dst) + 8), std::memory_order_relaxed);
    return g_unpack(result, dst, src);
}

bool sampler_file_on() {
    bool on = false;
    if (FILE* f = _wfopen(lua_file(L"speed_sampler.txt").c_str(), L"r")) {
        char w[8] = {};
        on = fscanf(f, "%7s", w) == 1 && strcmp(w, "on") == 0;
        fclose(f);
    }
    return on;
}

// At each minute's end (world thread): the report of the minute just sampled, and whether to sample the next one.
void sampler_minute(uint32_t minute, bool slow, uint32_t world_tid) {
    const bool on = sampler_file_on();
    static bool started = false, said_on = false;
    if (on && !said_on) EMF_LOG(kMod, "server speed: the sampler is on (speed_sampler.txt): it samples the minute after a SLOW one");
    said_on = on;
    if (on && !started) {
        std::thread(sampler_thread).detach();
        AddVectoredExceptionHandler(1, exc_counter);  // (0.15.468) first in line: it only counts
        started = true;
    }
    if (g_exc_on.load()) exc_report(minute, slow);  // (0.15.468) the minute that just ended
    if (g_unpack) {  // (0.15.469) the chunk counter, every minute
        const uint64_t w = g_unpack_world.exchange(0), o = g_unpack_other.exchange(0), in = g_unpack_in.exchange(0), out = g_unpack_out.exchange(0);
        EMF_LOG(kMod, "server speed, minute %u%s: terrain chunks unpacked: %llu on the world step thread, %llu on other threads; %.1f MB packed -> %.1f MB",
                minute, slow ? " SLOW" : "", (unsigned long long)w, (unsigned long long)o, in / 1048576.0, out / 1048576.0);
    }
    g_exc_on = on;
    if (g_sampling.load()) {  // the minute just ended was sampled
        std::unordered_map<uint64_t, uint32_t> leaf, chain;
        uint32_t samples = 0, fail = 0;
        {
            std::lock_guard<std::mutex> lk(g_sample_mx);
            leaf.swap(g_leaf);
            chain.swap(g_chain);
            samples = g_samples;
            fail = g_sample_fail;
            g_samples = g_sample_fail = 0;
        }
        EMF_LOG(kMod, "server speed, minute %u%s: sampler: %u samples of the world step thread (%u not read); where it was: %s", minute,
                slow ? " SLOW" : "", samples, fail, top_list(leaf, samples, 12).c_str());
        EMF_LOG(kMod, "server speed, minute %u%s: sampler: most often in its call chain: %s", minute, slow ? " SLOW" : "",
                top_list(chain, samples, 20).c_str());
    }
    g_sample_tid = world_tid;
    g_sampling = on && slow && minute > 1;  // the first minute is the world coming up with nobody on (always slow)
}

// Called on each server world step (its own thread). Counts the steps and their length; once a minute writes the line.
void speed_tick() {
    static LARGE_INTEGER freq{}, last{}, minute_start{};
    static bool started = false;
    static uint32_t steps = 0, minute = 0;
    static double slowest = 0;
    static uint64_t proc_last = 0;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!started) {  // the first step: only the starting values (the threads' time so far is not this minute's)
        QueryPerformanceFrequency(&freq);
        last = minute_start = now;
        proc_last = process_cpu();
        started = true;
        EMF_LOG(kMod, "server speed: logged once a minute from now (SLOW: steps averaging more than %.0f ms; normal 16.7 ms)", kSlowMs);
        return;
    }
    const double ms = double(now.QuadPart - last.QuadPart) * 1000.0 / double(freq.QuadPart);
    last = now;
    ++steps;
    if (ms > slowest) slowest = ms;
    const double span = double(now.QuadPart - minute_start.QuadPart) / double(freq.QuadPart);
    if (span < kMinuteS) return;
    ++minute;
    const double avg = steps ? span * 1000.0 / steps : 0;
    const uint64_t pc = process_cpu();
    const double cores = double(pc - proc_last) / (span * 1e7);
    proc_last = pc;
    std::string areas;
    {
        std::lock_guard<std::mutex> lk(g_seen_mx);
        char b[160];
        for (const auto& kv : g_seen) {
            snprintf(b, sizeof(b), "%splayer %u: %.0f m in %u zone list rebuild(s), last at %.0f %.0f", areas.empty() ? "" : "; ",
                     kv.first, g_aim_half.load() * 2, kv.second.passes, double(kv.second.x) / 4294967296.0, double(kv.second.z) / 4294967296.0);
            areas += b;
        }
        g_seen.clear();
    }
    size_t spots = 0;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        spots = g_spots.size();
    }
    const bool slow = avg > kSlowMs;
    EMF_LOG(kMod, "server speed, minute %u%s: %u steps, average %.1f ms, slowest %.0f ms, process CPU %.2f cores; Free build areas: %s; remembered spots %zu (%.0f m)",
            minute, slow ? " SLOW" : "", steps, avg, slowest, cores, areas.empty() ? "none" : areas.c_str(), spots, g_spot_half.load() * 2);
    // (0.15.560, owner 2026-11-27 16:45 "go ahead and remove that": players on G-Portal report gliding and other features
    // working intermittently) the busiest threads are no longer read: thread_cpu's CreateToolhelp32Snapshot listed every
    // thread of the whole machine, on the world step thread, once a minute: on G-Portal's shared host 200-356 ms each
    // minute ("slow: flamekit_native.dll took ~200 ms in one world step", every minute since 0.15.466). Logging only.
    const uint32_t world_thread = GetCurrentThreadId();
    sampler_minute(minute, slow, world_thread);  // (0.15.467)
    minute_start = now;
    steps = 0;
    slowest = 0;
}

}  // namespace

// called by flamekit_native's emf_mod_load in every process (a dedicated server, a player's game)
// (0.15.537, owner 2026-11-23 22:10 "yes" to the test build) the hooks of THE ANIMAL HOLD (see g_raid_hold). (0.15.553,
// owner 2026-11-24 12:33 "clean these up": the console switch "flamekit.tamepath", its counts and the test log lines are
// gone; the hold during raids is unchanged.) The 22:00 probe (removed too):
// ~22 tamed animals in the base (IsTame + Wildlife, faction Environment, no creature AI; console 22:08) keep failing
// their short walk searches at the 500-step limit, and raid requests wait 54-89 s unsearched. While held,
// the game's own create (0x1405fb550, kind 5) and update (0x1405fc120, kind 6) of a path
// request return their own failure answer (id 0 / false, as when the command buffer is full; the pathfinding program
// 0x140203ab0 then keeps id 0 and asks again later; the update's answer is not read) when the request's owner
// (settings +0x0) is a tamed animal. The animals then stand still. Nothing else changes; nothing is saved.
using PathCreateFn = uint32_t* (*)(void*, uint32_t*, const uint32_t*, uint64_t);
using PathUpdateFn = bool (*)(void*, uint32_t, const uint32_t*, uint64_t);
PathCreateFn g_path_create = nullptr;
PathUpdateFn g_path_update = nullptr;
// ======================================================================================================================
// (0.15.538, owner 2026-11-23 22:28 "before a raid starts it has to stop all the animals", 22:29 "build that into the
// system and note it heavily") THE ANIMAL HOLD, automatic: g_raid_hold is set while Spawn Nodes says a raid is active
// (features/spawn_nodes.lua hold_write / hold_tick -> animal_hold_server.txt "1 <time>", rewritten every 5 s; "0"
// when the raid is over). Read by read_animal_hold every 15 server steps. While held, every tamed animal's path
// request create/update gets the game's own failure answer (path_create_detour / path_update_detour below), so the
// animals stand still and the raid monsters get the game's path search to themselves.
// WHY (measured, HANDOFF 2026-11-23 22:00-22:21): the base's tamed animals ask for short walks that keep failing at
// the game's 500-step search limit and restart every ~0.5 s; the game's one shared path search then left raid
// monsters unsearched for 54-89 s. With the animals held: every raid request searched at once, paths in 0-4 s.
// SAFETY: a "1" whose file was not rewritten for kHoldStaleS seconds counts as "0" (Spawn Nodes stopped or failed:
// the animals are never left standing by a dead script); nothing is saved, a restart starts with the animals free.
// Logged: "animal hold: ..." on every change.
// ======================================================================================================================
// ======================================================================================================================
// (0.15.562, owner 2026-11-28 07:47 "yes do #1") THE WAKE: on a DEDICATED server, FlameKit Native brings FlameKit's
// script back when EMF paused it ("the script ran longer than 250 ms ... paused until one of its files changes", or its
// memory limit; G-Portal 2026-11-24/27 needed an upload or a restart each time). core/kit.lua writes
// alive_server.txt every ~5 s while the script runs (the heartbeat). wake_tick (every 15 s of server steps): once the
// world has run kWakeGraceS, a heartbeat older than kWakeStaleS (or none) means the script stopped: FlameKit Native
// rewrites flamekit\core\wake_mark.lua (a file of the mod: EMF loads the mod again when one changes) and adds
// "lua.reload" to emf\commands.txt (EMF runs it as the server owner: it looks at the files at once). At most one wake per
// kWakeGapS and kWakeMaxHour an hour (a script that pauses again at once is not reloaded without end). Logged:
// "wake: ..." each time. Only on a dedicated server (a player's own game never).
// ======================================================================================================================
std::atomic<bool> g_dedicated{false};
constexpr int64_t kWakeGraceS = 90, kWakeStaleS = 30, kWakeGapS = 120;
constexpr int kWakeMaxHour = 10;
std::wstring emf_file(const wchar_t* name) {  // <this DLL's folder>\..\..\<name> (the emf folder)
    std::wstring s = lua_file(L"");                // <emf>\mods\flamekit\ ...
    s = s.substr(0, s.find_last_of(L"\\/"));     // <emf>\mods\flamekit
    s = s.substr(0, s.find_last_of(L"\\/"));     // <emf>\mods
    s = s.substr(0, s.find_last_of(L"\\/"));     // <emf>
    return s + L"\\" + name;
}
int64_t unix_now() {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    return ((int64_t(now.dwHighDateTime) << 32 | now.dwLowDateTime) - 116444736000000000LL) / 10000000;
}
int64_t file_age_s(const std::wstring& path) {  // -1: no such file
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) return -1;
    const int64_t t = ((int64_t(fa.ftLastWriteTime.dwHighDateTime) << 32 | fa.ftLastWriteTime.dwLowDateTime) - 116444736000000000LL) / 10000000;
    return unix_now() - t;
}
void wake_tick() {
    if (!g_dedicated.load()) return;
    static int64_t started = 0, last_wake = 0, hour_start = 0;
    static int hour_n = 0;
    const int64_t now = unix_now();
    if (!started) started = now;
    if (now - started < kWakeGraceS) return;
    const int64_t age = file_age_s(lua_file(L"alive_server.txt"));
    const bool stale = age < 0 || age > kWakeStaleS;
    if (!stale || (last_wake && now - last_wake < kWakeGapS)) return;
    if (now - hour_start >= 3600) hour_start = now, hour_n = 0;
    if (hour_n >= kWakeMaxHour) {
        static int64_t said = 0;
        if (now - said >= 600) {
            said = now;
            EMF_LOG(kMod, "wake: FlameKit's script is stopped (no heartbeat for %lld s) but %d wakes this hour already: not again before the hour is over", (long long)age, hour_n);
        }
        return;
    }
    last_wake = now;
    ++hour_n;
    bool mark = false, cmd = false;
    if (FILE* f = _wfopen(lua_file(L"core\\wake_mark.lua").c_str(), L"w")) {
        fprintf(f, "-- core/wake_mark.lua: FlameKit Native rewrites this file to wake FlameKit after EMF paused it (see core/wake.lua).\n-- woken at %lld\nreturn true\n", (long long)now);
        mark = fclose(f) == 0;
    }
    if (FILE* f = _wfopen(emf_file(L"commands.txt").c_str(), L"a")) {
        fputs("lua.reload\n", f);
        cmd = fclose(f) == 0;
    }
    EMF_LOG(kMod, "wake: FlameKit's script gave no heartbeat for %s: woken (%s core\\wake_mark.lua, %s lua.reload in emf\\commands.txt; %d this hour)",
            age < 0 ? "ever (no alive_server.txt)" : (std::to_string(age) + " s").c_str(), mark ? "rewrote" : "could NOT write", cmd ? "put" : "could NOT put", hour_n);
}

std::atomic<bool> g_raid_hold{false};
constexpr int64_t kHoldStaleS = 30;
bool holding() { return g_raid_hold.load(std::memory_order_relaxed); }
void read_animal_hold() {
    const std::wstring file = lua_file(L"animal_hold_server.txt");
    bool want = false;
    const char* why = "Spawn Nodes says no raid is active";
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (FILE* f = _wfopen(file.c_str(), L"r")) {
        const int c = fgetc(f);
        fclose(f);
        if (c == '1') {
            want = true;
            why = "Spawn Nodes says a raid is active";
            if (GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &fa)) {
                FILETIME now{};
                GetSystemTimeAsFileTime(&now);
                const auto t = [](const FILETIME& x) { return (int64_t(x.dwHighDateTime) << 32) | x.dwLowDateTime; };
                const int64_t age_s = (t(now) - t(fa.ftLastWriteTime)) / 10000000;
                if (age_s > kHoldStaleS) {
                    want = false;
                    why = "the raid's hold file was not rewritten for 30 s (Spawn Nodes stopped?): let go to be safe";
                }
            }
        }
    }
    if (want != g_raid_hold.load()) {
        g_raid_hold = want;
        EMF_LOG(kMod, "animal hold: %s (%s)", want ? "ON: tamed animals' path searches are held, they stand still" : "off: the animals walk again", why);
    }
}
constexpr uint32_t kTameBits = 1u << 21;  // entity ids below 2M
std::atomic<uint64_t> g_tame[kTameBits / 64];
bool is_tame_bit(uint32_t id) {
    return id < kTameBits && (g_tame[id >> 6].load(std::memory_order_relaxed) >> (id & 63) & 1);
}
uint32_t* path_create_detour(void* ctx, uint32_t* out, const uint32_t* settings, uint64_t r9) {
    if (holding() && settings && is_tame_bit(settings[0])) {
        *out = 0;
        return out;
    }
    return g_path_create(ctx, out, settings, r9);
}
bool path_update_detour(void* ctx, uint32_t id, const uint32_t* settings, uint64_t r9) {
    if (holding() && settings && is_tame_bit(settings[0])) return false;
    return g_path_update(ctx, id, settings, r9);
}
// on the server world's steps: every 5 s while held, the tamed animals (IsTame + the Wildlife template) into the bits
void tame_tick(emf::World w) {
    static uint32_t steps = 0;
    static bool was = false;
    ++steps;
    const bool hold = holding();  // (0.15.538) the raid
    if (hold != was) {
        was = hold;
        if (!hold) for (auto& b : g_tame) b.store(0);
        steps = 0;
    }
    if (!hold) return;
    if (steps % 300 == 1) {
        auto* a = emf::api();
        std::vector<uint32_t> ids;
        w.for_each_entity([&](uint32_t id) {
            uint64_t sz = 0;
            if (a->get_component(w.raw(), gen::ecs::IsTame::kHash, id, &sz) &&
                a->get_template_component && a->get_template_component(w.raw(), gen::ecs::Wildlife::kHash, id, &sz))
                ids.push_back(id);
        });
        for (auto& b : g_tame) b.store(0);
        for (uint32_t id : ids)
            if (id < kTameBits) g_tame[id >> 6].fetch_or(uint64_t(1) << (id & 63));
    }
}

bool fk_build_anywhere_load(bool dedicated) {
    g_dedicated = dedicated;  // (0.15.562) the wake runs only on a dedicated server
    // (0.15.423) the factor is read now, before the world loads (the game decides what to keep then)
    if (dedicated) read_spots("server, at start");  // (0.15.440) before the world loads
    g_game_map = read_game_map();  // (0.15.690) before the factor and the pool
    if (g_game_map.load()) EMF_LOG(kMod, "map_memory.txt says game: the game's own map memory and altar areas (players without FlameKit can play here)");
    if (dedicated) read_factor(L"altar_size_server.txt", "server, at start", kMaxFactor);
    else read_factor(L"altar_size_client.txt", "this game, at start");
    if (!fksw::off("ba.pool")) {  // (0.15.566) the map's chunk memory (see kPoolBytes)
        const bool vc = sig::hook(sig::kVoxelCreate, reinterpret_cast<void*>(&voxel_create_detour), reinterpret_cast<void**>(&g_voxel_create));
        const bool sl = sig::hook(sig::kChunkSlot, reinterpret_cast<void*>(&slot_detour), reinterpret_cast<void**>(&g_slot));
        const bool game = g_game_map.load();
        fkstat::set("Map memory", vc, !vc ? std::string(fkstat::kNotFound) : game ? std::string("38 MiB, the game's (map_memory.txt)") : std::string("76 MiB"));
        EMF_LOG(kMod, "map chunk memory: bigger pool %s, dropped-chunk watch %s",
                !vc ? "NOT on (the game's 38 MiB)" : game ? "off (map_memory.txt: the game's 38 MiB)" : "on", sl ? "on" : "NOT on");
        if (sl) start_pool_status();
        g_voxel_hook = vc;  // (0.15.568) before the altar size search starts (it waits for a world)
    }
    start_altar_table_search();  // (0.15.566) the game's own altar size list (see kAltarSizes)
    {
        const bool as = g_tab_mode.load() && sig::hook(sig::kAltarSize, reinterpret_cast<void*>(&altar_size_detour), reinterpret_cast<void**>(&g_altar_size));
        EMF_LOG(kMod, "bigger altar areas: hook on the game's altar size function %s", as ? "installed" : "NOT installed (the memory search finds the list)");
    }
    // (2026-12-01) each part can be switched off in fk_switches.txt: ba.addzone, ba.zones, ba.paths, ba.unpack, ba.programs,
    // ba.protect, ba.tick
    const bool al = !fksw::off("ba.addzone") && sig::hook(sig::kAddZone,
                                      reinterpret_cast<void*>(&add_zone_detour), reinterpret_cast<void**>(&g_add_zone));
    EMF_LOG(kMod, "free build and bigger altar areas (up to x%.1f, the world's option): hook on addZone %s", kMaxFactor,
            al ? "installed" : "NOT installed");
    {  // (0.15.563) the game's zone diff (see g_zone_diff)
        // (0.15.566) since game build 1313305 a moving Free build area kept out of what the server sends is refused
        // (tested 2026-12-01 20:24-20:31), so the moving area is no longer hidden; it moves less often instead (kAimMargin,
        // kAimMinMs). (0.15.568, owner 22:45-22:59: with the hooks off, G-Portal's 48 remembered spots made every base's
        // magic chest blocks count 0 again, reproduced locally; gone after "Forget all spots") the hooks are back for the
        // REMEMBERED SPOTS only, as in 0.15.564.
        const bool zd = !fksw::off("ba.zones") && sig::hook(sig::kZoneDiff,
            reinterpret_cast<void*>(&zone_diff_detour), reinterpret_cast<void**>(&g_zone_diff));
        if (!zd) g_zone_diff = nullptr;
        const bool ga = zd && sig::hook(sig::kGather,
            reinterpret_cast<void*>(&gather_detour), reinterpret_cast<void**>(&g_gather));
        if (!ga) g_gather = nullptr;
        const bool gb = zd && sig::hook(sig::kGather2,
            reinterpret_cast<void*>(&gather2_detour), reinterpret_cast<void**>(&g_gather2));
        if (!gb) g_gather2 = nullptr;
        fkstat::set("Free build", ga && gb, ga && gb ? std::string() : std::string("could not be hooked"));
        EMF_LOG(kMod, "free build: hooks on the zone gatherings: %s, %s", ga ? "installed" : "NOT installed", gb ? "installed" : "NOT installed");
        EMF_LOG(kMod, "free build: hook on the zone diff %s", zd ? "installed (it forgets each rebuild's moving areas)"
                                                                 : "NOT installed (the remembered spots are not kept out of the gatherings)");
    }
    if (dedicated) {  // (0.15.537) the animal hold's hooks (see g_raid_hold)
        const bool c = !fksw::off("ba.paths") && sig::hook(sig::kPathCreate, reinterpret_cast<void*>(&path_create_detour),
                                         reinterpret_cast<void**>(&g_path_create));
        const bool u = c && sig::hook(sig::kPathUpdate, reinterpret_cast<void*>(&path_update_detour),
                                              reinterpret_cast<void**>(&g_path_update));
        EMF_LOG(kMod, "animal hold: hooks on path create %s, update %s", c ? "installed" : "NOT installed", u ? "installed" : "NOT installed");
    }
    if (dedicated && sampler_file_on()) {  // (0.15.469) the chunk counter: test servers only
        const bool u = !fksw::off("ba.unpack") && sig::hook(sig::kUnpack, reinterpret_cast<void*>(&unpack_detour),
                                         reinterpret_cast<void**>(&g_unpack));
        if (!u) g_unpack = nullptr;
        EMF_LOG(kMod, "server speed: the terrain chunk counter is %s", u ? "on" : "NOT on (the game's function was not found)");
    }
    if (emf::api()->hook_program && !fksw::off("ba.programs")) {  // (0.15.460) FlameKit's zones right after the game empties its zone list
        const bool a = emf::api()->hook_program("clear_buildzones", nullptr, probe_clear_server, nullptr);
        const bool b = emf::api()->hook_program("clear_buildzones_client", nullptr, probe_clear_client, nullptr);
        g_clear_path = a && b;  // (0.15.460) both needed, else the old way
        if (g_clear_path.load()) {  // (0.15.563) FlameKit's zones after the game's own (see g_after_add)
            const bool c = emf::api()->hook_program("add_buildzones_server", nullptr, probe_add_server, nullptr);
            const bool d = emf::api()->hook_program("add_buildzones_client", nullptr, probe_add_client, nullptr);
            g_after_add = c && d;
            EMF_LOG(kMod, "free build: hooks after add_buildzones_server %s, add_buildzones_client %s: FlameKit's zones go in %s",
                    c ? "installed" : "NOT installed", d ? "installed" : "NOT installed",
                    g_after_add.load() ? "after the game's own zones" : "right after the clear (as before)");
        }
    } else {
        g_clear_path = false;
    }
    EMF_LOG(kMod, "free build: FlameKit's zones are added %s", g_clear_path.load() ? "right after the game empties its zone list (no altar needed)"
                                                                                  : "with the first altar of each rebuild (the old way: an altar is needed)");
    write_way();  // (0.15.461)
    // (0.15.486) EMF's on_hit_before; (2026-12-02) FlameKit's own hook first (EMF's is off on game build 1313305)
    const char* protect_by = "";
    if (!fksw::off("ba.protect")) {
        if (fkhits::add_before(&protect_before)) {
            g_protect_hook = true;
            protect_by = " (FlameKit's own hook before hits)";
        } else if (emf::api()->on_hit_before && emf::api()->on_hit_before(protect_hit, nullptr)) {
            g_protect_hook = true;
            protect_by = " (EMF's on_hit_before)";
        }
    }
    fkstat::set("Raid protection", g_protect_hook, g_protect_hook ? std::string() : std::string("needs Hit rules"));
    EMF_LOG(kMod, "raid protection and spare: hook before hits %s%s", g_protect_hook ? "on" : "NOT on (neither FlameKit's own nor EMF's on_hit_before is available)",
            protect_by);
    if (!fksw::off("ba.tick")) emf::on_tick([](emf::World w) {  // the lists of players and the factor, every 15 steps of each world
        g_steps.fetch_add(1);  // the player boxes: once per step
        static uint32_t steps_server = 0, steps_client = 0;
        // (0.15.453, #7) the positions of the players Free build is on for, every step, here on the world's own thread
        {
            const bool server = w.is_server();
            std::vector<uint32_t> ids;
            {
                std::lock_guard<std::mutex> lk(g_mx);
                if (server) ids.assign(g_free_server.begin(), g_free_server.end());
                else if (w.is_client()) {
                    const uint32_t me = emf::local_player();
                    if (me && g_free_client.count(me)) ids.push_back(me);
                }
            }
            const uint64_t side_bit = uint64_t(server ? 1 : 0) << 32;
            std::lock_guard<std::mutex> lk(g_pos_mx);
            for (auto it = g_pos.begin(); it != g_pos.end();) {  // players no longer on the list
                if ((it->first >> 32) == (side_bit >> 32) && std::find(ids.begin(), ids.end(), uint32_t(it->first)) == ids.end()) it = g_pos.erase(it);
                else ++it;
            }
            for (uint32_t id : ids) {
                // (0.15.464) the player's position while a building item is selected; nothing (no box) otherwise
                bool aiming = false;
                Pos aim{};
                const auto* nc = w.get<gen::ecs::NetworkCursor>(id);
                if (nc && nc->currentBuildingItemId.value != 0) {
                    if (auto* ct = w.get<gen::ecs::CurrentTransform>(id)) {
                        const auto& p = ct->transform.position;
                        aim = Pos{p.x, p.y, p.z};
                        aiming = true;
                    }
                }
                {
                    static std::unordered_map<uint64_t, bool> said;  // (side, player) -> a building item selected, logged on change
                    static std::mutex said_mx;
                    std::lock_guard<std::mutex> slk(said_mx);
                    auto it = said.find(side_bit | id);
                    if (it == said.end() || it->second != aiming) {
                        said[side_bit | id] = aiming;
                        if (aiming)
                            EMF_LOG(kMod, "free build (%s): player %u has a building item selected: a %.0f m Free build area around them",
                                    server ? "server" : "this game", id, g_aim_half.load() * 2);
                        else
                            EMF_LOG(kMod, "free build (%s): player %u has no building item selected: no Free build area",
                                    server ? "server" : "this game", id);
                    }
                }
                if (aiming) g_pos[side_bit | id] = aim;
                else g_pos.erase(side_bit | id);
            }
        }
        if (w.is_server()) {
            speed_tick();  // (0.15.466)
            tame_tick(w);  // (0.15.537) the tamed animals for the animal hold
            if (steps_server++ % 15 == 0) {
                read_test_size();  // (0.15.466)
                read_raid_lock(w);  // (0.15.479)
                read_animal_hold();  // (0.15.538) THE ANIMAL HOLD during raids (Spawn Nodes)
                static uint32_t wake_n = 0;
                if (wake_n++ % 60 == 30) wake_tick();  // (0.15.562) THE WAKE: every 15 s (60 x 15 steps)
                read_raid_protect();  // (0.15.486)
                read_spare();  // (0.15.525)
                static uint32_t places_n = 0;
                if (places_n++ % 120 == 2) write_places(w);  // (0.15.488) every 30 s (120 x 15 steps), the first 0.5 s after the start
                read_test_base();  // (0.15.470)
                read_list(L"free_build_server.txt", g_free_server, g_alt_server, "server");
                read_spots("server");
                read_factor(L"altar_size_server.txt", "server", kMaxFactor);
                apply_altar_table(g_altar_on.load() ? g_factor.load() : 1.0f);  // (0.15.566)
                if (void* bzs = w.singleton("BuildZoneSystem")) write_altar_areas(bzs);  // (0.15.443)
            }
        } else if (w.is_client()) {
            if (steps_client++ % 15 == 0) {
                read_list(L"free_build_client.txt", g_free_client, g_alt_client, "this game");
                if (!emf::server_world()) read_factor(L"altar_size_client.txt", "this game");  // a hosting game: the server's file counts
                apply_altar_table(g_altar_on.load() ? g_factor.load() : 1.0f);  // (0.15.566)
            }
        }
    });
    emf::add_command("fkbuild", " stats | free on|off | altar on|off | clear on|off | size <m>|off: Free build and the bigger altar areas (debug)",
                     [](emf::World, const std::vector<std::string>& args) {
        std::string all;  // (0.15.416) the words however EMF splits them
        for (const auto& x : args) all += " " + x;
        all += " ";
        if (all.find(" free on ") != std::string::npos) g_free_on = true;
        if (all.find(" free off ") != std::string::npos) g_free_on = false;
        if (all.find(" altar on ") != std::string::npos) g_altar_on = true;
        if (all.find(" altar off ") != std::string::npos) g_altar_on = false;
        if (all.find(" clear on ") != std::string::npos) g_clear_path = true;    // (0.15.460)
        if (all.find(" clear off ") != std::string::npos) g_clear_path = false;
        write_way();  // (0.15.461)
        {  // (0.15.466) the test size: written to free_build_test_size.txt, read by read_test_size on the server's steps
            const size_t at = all.find(" size ");
            if (at != std::string::npos) {
                const std::string v = all.substr(at + 6);
                const std::wstring file = lua_file(L"free_build_test_size.txt");
                const double m = atof(v.c_str());
                if (v.rfind("off", 0) == 0 || m == kAimHalf * 2) {
                    DeleteFileW(file.c_str());
                    EMF_REPLY("free build test size off: the area goes back to the normal %.0f m within a second", kAimHalf * 2);
                } else if (m >= kTestMinM && m <= kTestMaxM) {
                    if (FILE* f = _wfopen(file.c_str(), L"w")) {
                        fprintf(f, "%.0f\n", m);
                        fclose(f);
                    }
                    EMF_REPLY("free build test size: the server's area becomes %.0f m within a second (normal %.0f m; 'fkbuild size off' to go back)", m, kAimHalf * 2);
                } else {
                    EMF_REPLY("free build test size: give %.0f to %.0f m, or off", kTestMinM, kTestMaxM);
                }
            }
        }
        EMF_LOG(kMod, "fkbuild:%s", all.c_str());
        size_t ns = 0, nc = 0;
        {
            std::lock_guard<std::mutex> lk(g_mx);
            ns = g_free_server.size();
            nc = g_free_client.size();
        }
        EMF_REPLY("free build %s (server list %zu, this game %zu; %llu player box(es) added; zones added %s); bigger altar areas %s (%llu zone(s) made bigger)",
                  g_free_on.load() ? "on" : "off", ns, nc, (unsigned long long)g_boxes.load(),
                  g_clear_path.load() ? "after the list is emptied" : "with the first altar", g_altar_on.load() ? "on" : "off",
                  (unsigned long long)g_altars.load());
    });
    return al;
}
