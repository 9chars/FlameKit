// FlameKit's feature switches (2026-12-01; owner 10:07 "we need to build a better process in for trouble-shooting these
// issues in the future"). fk_switches.txt next to flamekit_native.dll: one switch per line, "off <name>" turns that part
// of FlameKit off at the next start ('#' starts a comment). No file: everything on. What is off is logged at start and
// listed in game_report.txt. (2026-12-02) A new part that must stay off until it is tested is turned ON by a line
// "on <name>" instead (fksw::on). Only parts that can be off without danger to a world have a switch (a server's items and
// its key lookup never do: without them its world would lose FlameKit's blocks).
//
// Names (see kSwitchNames in the report):
//   build_anywhere   free build, bigger altar areas, the animal hold (all of build_anywhere.cpp)
//   companions       the companion system's native part
//   loot_news        loose items and containers to the Lua part
//   blocks.recipes   FlameKit's recipes                blocks.pools     FlameKit's build menu material lists
//   blocks.shapes    FlameKit's shape entries          blocks.digging   digging / removing settings
//   blocks.ownbit    removing gives the block itself   blocks.matmap    FlameKit's items in the material -> item map
//   blocks.big       the big shapes (8m, round, ...)   blocks.groundshapes  FlameKit's ground shapes
//   blocks.blueprints  the build menu's shape list     blocks.reach     the 24 m placing reach
//   blocks.tables    sounds and lighting for FlameKit's materials
//   cube_template    FlameKit's flying cube in the world's templates (fk_cube_template.cpp, 0.15.697)
// Off unless "on <name>":
//   lua_host         FlameKit's own Lua host runs emf\mods\flamekit instead of EMF's lua.dll (core_lua.cpp; main.lua
//                    then returns at once when EMF's lua.dll runs it)
#pragma once
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>
#include <string>

namespace fksw {

// (2026-12-02) both lists from one read: [0] the "off" lines, [1] the "on" lines
inline std::set<std::string>* lists() {
    static std::set<std::string> s[2];
    static std::once_flag once;
    std::call_once(once, [] {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&lists), &self);
        wchar_t path[MAX_PATH * 2];
        const DWORD n = self ? GetModuleFileNameW(self, path, MAX_PATH * 2) : 0;
        std::wstring file(path, n);
        file = file.substr(0, file.find_last_of(L"\\/") + 1) + L"fk_switches.txt";
        FILE* f = nullptr;
        if (_wfopen_s(&f, file.c_str(), L"r") != 0 || !f) return;
        char line[256];
        while (fgets(line, sizeof line, f)) {
            if (char* c = std::strchr(line, '#')) *c = 0;
            char word[32] = {}, name[64] = {};
            if (sscanf_s(line, "%31s %63s", word, static_cast<unsigned>(sizeof word), name, static_cast<unsigned>(sizeof name)) == 2 &&
                (std::strcmp(word, "off") == 0 || std::strcmp(word, "on") == 0))
                s[std::strcmp(word, "on") == 0 ? 1 : 0].insert(name);
        }
        fclose(f);
    });
    return s;
}
inline std::set<std::string>& offs() { return lists()[0]; }
// (2026-12-02) parts that are OFF unless the file says "on <name>" (new, untested parts: lua_host)
inline bool on(const char* name) { return lists()[1].count(name) != 0; }
// Whether the part `name` is switched off.
inline bool off(const char* name) { return offs().count(name) != 0; }
// "a, b, c" or "none".
inline std::string list() {
    std::string out;
    for (const std::string& n : offs()) out += (out.empty() ? "" : ", ") + n;
    return out.empty() ? "none" : out;
}

}  // namespace fksw
