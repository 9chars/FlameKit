// fk_status.hpp (2026-12-03, owner 08:42: "the FlameKit load screen going into the world ... its not telling me anything
// new like how many hooks it has into the memory, what features it found in memory and what it enabled").
//
// One list of FlameKit's own parts that depend on the game's memory: each part says, where it decides, whether it is on
// and in a few words what it found or why it is off. The load screen (flamekit_native.cpp, LoadScreenLayer) shows the
// list with the counts of the game's code places (fk_sig), the game's data layouts (game_layout) and the hooks
// (fk_hook). The log keeps the long lines; these are the short ones for the screen.
//
// Header only: one list for the whole DLL (inline functions share their static locals).
#pragma once
#include <mutex>
#include <string>
#include <vector>

namespace fkstat {

struct Part {
    std::string name;  // shown as is ("Teleport")
    bool on = false;
    std::string note;  // what it found ("x1.5", "8 host programs") or why it is off ("not found in this game")
    int order = 0;     // first said, first shown
};

inline std::mutex& mx() {
    static std::mutex m;
    return m;
}
inline std::vector<Part>& parts() {
    static std::vector<Part> v;
    return v;
}

// A part's state; the last word counts (a part said "off" at its start and "on" once it is set up shows "on").
inline void set(const char* name, bool on, const std::string& note = std::string()) {
    std::lock_guard<std::mutex> l(mx());
    std::vector<Part>& v = parts();
    for (Part& p : v)
        if (p.name == name) {
            p.on = on;
            p.note = note;
            return;
        }
    v.push_back({name, on, note, static_cast<int>(v.size())});
}

inline std::vector<Part> all() {
    std::lock_guard<std::mutex> l(mx());
    return parts();
}

// Short reasons, the same words everywhere.
inline const char* kSwitchedOff = "switched off (fk_switches.txt)";
inline const char* kNotFound = "not found in this game build";
inline const char* kNotAsExpected = "not as expected in this game build";

}  // namespace fkstat
