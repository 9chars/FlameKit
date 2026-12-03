// flamekit_update_test.cpp (2026-12-03): FlameKit's own updater (src/web_update.hpp) at the game start that installs a
// version: the held Lua part goes in place, and what the version no longer has is removed (remove_stale; owner 10:30
// "why do I have 26 old outdated files not being used"), while the player's own files stay.
// Usage: flamekit_update_test <scratch folder>   (exit code 0: all passed)
#include "../src/web_update.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
static int g_failed = 0;
static void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok   " : "FAIL ") << what << "\n";
    if (!ok) ++g_failed;
}
static void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
static std::string line_of(const std::string& path, const std::string& text) {
    const std::vector<uint8_t> b(text.begin(), text.end());
    char l[300];
    snprintf(l, sizeof l, "%u %08x %s\n", static_cast<unsigned>(b.size()), web_update::fnv(b), path.c_str());
    return l;
}
static std::string g_log;
static void logger(const char* t) { g_log += t; g_log += "\n"; }

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const fs::path root = fs::path(argv[1]);
    fs::remove_all(root);
    const fs::path mods = root / "emf" / "mods", hold = root / "emf" / "flamekit_update";
    // what is installed: the current version's parts, two parts the new version dropped, the player's own files
    put(mods / "flamekit/mod.json", "{\"version\": \"1\"}");
    put(mods / "flamekit/main.lua", "old main");
    put(mods / "flamekit/core/server_settings.lua", "dropped in an older version");
    put(mods / "flamekit/icons/07e67b5b.png", "dropped picture");
    put(mods / "flamekit/sounds/raid_siren.wav", "kept sound");
    put(mods / "flamekit/junk_list.json", "the player's list");
    put(mods / "flamekit/settings.txt", "the player's settings");
    put(mods / "flamekit/logs/flamekit_x.log", "a log");
    put(mods / "flamekit/logs/note.lua", "anything under logs stays");
    put(mods / "flamekit_native/flamekit_native.dll", "dll");
    put(mods / "flamekit_native/fk_textures.bin", "the hand-copied textures of before");
    put(mods / "flamekit_native/fk_textures_1.bin", "part 1");
    put(mods / "flamekit_native/fk_switches.txt", "the player's switches");
    // the new version: main.lua and mod.json changed (held), its whole list in all.txt
    const std::string main2 = "new main", json2 = "{\"version\": \"2\"}";
    put(hold / "flamekit/main.lua", main2);
    put(hold / "flamekit/mod.json", json2);
    put(hold / "ready.txt", "2\n" + line_of("flamekit/main.lua", main2) + line_of("flamekit/mod.json", json2));
    std::string all = "2\nflamekit/mod.json\nflamekit/main.lua\nflamekit/sounds/raid_siren.wav\nflamekit_native/flamekit_native.dll\n"
                      "flamekit_native/mod.json\nflamekit_native/fk_textures_1.bin\n";
    for (int i = 0; i < 20; ++i) all += "flamekit/features/f" + std::to_string(i) + ".lua\n";
    put(hold / "all.txt", all);

    const std::wstring m = mods.wstring() + L"\\";
    check(web_update::install_pending(m, logger), "the held version is put in place");
    std::ifstream f(mods / "flamekit/main.lua");
    std::string got((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    check(got == main2, "main.lua is the new one");
    check(!fs::exists(mods / "flamekit/core/server_settings.lua"), "a Lua file the version no longer has: removed");
    check(!fs::exists(mods / "flamekit/icons/07e67b5b.png"), "a picture the version no longer has: removed");
    check(!fs::exists(mods / "flamekit_native/fk_textures.bin"), "the old one-file textures (now in parts): removed");
    check(fs::exists(mods / "flamekit/sounds/raid_siren.wav") && fs::exists(mods / "flamekit_native/fk_textures_1.bin") &&
              fs::exists(mods / "flamekit_native/flamekit_native.dll"),
          "the version's own files stay");
    check(fs::exists(mods / "flamekit/junk_list.json") && fs::exists(mods / "flamekit/settings.txt") &&
              fs::exists(mods / "flamekit_native/fk_switches.txt"),
          "the player's own files stay (.json, .txt)");
    check(fs::exists(mods / "flamekit/logs/flamekit_x.log") && fs::exists(mods / "flamekit/logs/note.lua"), "the logs folder is not touched");
    check(!fs::exists(hold / "all.txt") && !fs::exists(hold / "ready.txt"), "the hold is cleared");
    check(g_log.find("3 old file(s)") != std::string::npos, "the removal is logged with a count (" + g_log + ")");

    // a list that looks wrong (no mod.json): nothing is removed
    put(mods / "flamekit/core/stale.lua", "stale");
    put(hold / "flamekit/main.lua", main2);
    put(hold / "ready.txt", "3\n" + line_of("flamekit/main.lua", main2));
    put(hold / "all.txt", "3\nflamekit/main.lua\n");
    web_update::install_pending(m, logger);
    check(fs::exists(mods / "flamekit/core/stale.lua"), "a short or odd list: nothing removed");

    std::cout << (g_failed ? "FLAMEKIT UPDATE TESTS: FAILED\n" : "FLAMEKIT UPDATE TESTS: ALL PASSED\n");
    return g_failed ? 1 : 0;
}
