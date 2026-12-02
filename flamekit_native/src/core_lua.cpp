// core_lua.cpp (2026-12-02, EMF replacement phase 2, step 2): connects FlameKit's own Lua host (fk_lua_host.*) to the game.
// OFF unless fk_switches.txt (next to this DLL) has the line "on lua_host". Then, in every process (a player's game, a
// dedicated server):
//  - the host loads emf\mods\flamekit (mod.json, main.lua) when this DLL loads;
//  - it gets every world step through emf::api()->on_tick (FlameKit's own tick dispatch when core.ticks is on, else
//    EMF's), with the world handle, its kind and tick from emf::api() (FlameKit's own world access where it has taken
//    over: core_shadow.cpp);
//  - its settings are EMF's settings of the mod "flamekit" (setting_text / setting_set / on_setting_changed), the same
//    ones EMF's Mods tab, EMF.exe and this DLL's emf::setting_* read;
//  - its log lines go into emf_core.log as "[flamekit] ...", as EMF's lua.dll writes them.
// main.lua returns at once when EMF's lua.dll runs it while "on lua_host" is set (it checks emf.host, which only
// FlameKit's host has), so FlameKit's Lua never runs twice.
#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>

#include "emf/emf.hpp"
#include "fk_lua_host.hpp"
#include "fk_switch.hpp"

namespace {
constexpr const char* kLuaMod = "flamekit";  // the Lua part's mod id: its log prefix and its settings

class EmfBackend : public fklua::Backend {
public:
    void log(const std::string& line) override { EMF_LOG(kLuaMod, "%s", line.c_str()); }
    double now_ms() override {
        static const double per_ms = [] {
            LARGE_INTEGER f;
            QueryPerformanceFrequency(&f);
            return static_cast<double>(f.QuadPart) / 1000.0;
        }();
        LARGE_INTEGER c;
        QueryPerformanceCounter(&c);
        return static_cast<double>(c.QuadPart) / per_ms;
    }
    int world_kind(uintptr_t world) override {
        const EmfApi* a = emf::api();
        return a && a->world_kind && world ? a->world_kind(reinterpret_cast<EmfWorld*>(world)) : -1;
    }
    uint32_t world_tick(uintptr_t world) override {
        const EmfApi* a = emf::api();
        return a && a->world_tick && world ? a->world_tick(reinterpret_cast<EmfWorld*>(world)) : 0;
    }
    // as emf::setting_text, but telling "not declared" apart from an empty value (see setting_text in emf_api.h)
    bool setting_text(const std::string& key, std::string* value) override {
        if (!emf::has_v13()) return false;
        char first[128];
        first[1] = 1;
        const uint32_t n = emf::api()->setting_text(kLuaMod, key.c_str(), first, sizeof first);
        if (n == 0) {
            value->clear();
            return first[1] == 0;
        }
        if (n < sizeof first) {
            value->assign(first, n);
            return true;
        }
        std::string big(n + 1, '\0');
        emf::api()->setting_text(kLuaMod, key.c_str(), big.data(), n + 1);
        big.resize(n);
        *value = std::move(big);
        return true;
    }
    bool setting_set(const std::string& key, const std::string& value) override {
        return emf::set_setting(kLuaMod, key.c_str(), value);
    }
};

EmfBackend g_backend;
fklua::Host* g_host = nullptr;  // lives for the whole process (world steps may come until the very end)

std::string utf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
}  // namespace

// Called by flamekit_native's emf_mod_load once emf::init and core_shadow are set up, in every process.
// `flamekit_dir`: <game>\emf\mods\flamekit\ (with the slash). True when the host runs FlameKit's Lua.
bool fk_lua_host_load(const std::wstring& flamekit_dir) {
    if (!fksw::on("lua_host")) {
        EMF_LOG(kLuaMod, "FlameKit's Lua host: off (EMF's lua.dll runs FlameKit; \"on lua_host\" in fk_switches.txt turns it on)");
        return false;
    }
    std::wstring dir = flamekit_dir;
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    fklua::Options o;
    o.mod_dir = utf8(dir);
    g_host = new fklua::Host(g_backend, o);
    if (!g_host->load()) {
        EMF_LOG(kLuaMod, "FlameKit's Lua host: FlameKit's Lua did NOT start (the lines above say why); EMF's lua.dll leaves "
                         "it out while \"on lua_host\" is set, so FlameKit's Lua does not run in this process");
        return false;
    }
    if (emf::has_v13())
        emf::api()->on_setting_changed(kLuaMod, [](EmfWorld*, const char*, const char* key, void*) {
            if (g_host && key) g_host->setting_changed(key);
        }, nullptr);
    emf::api()->on_tick([](EmfWorld* world, void*) {
        if (g_host) g_host->tick(reinterpret_cast<uintptr_t>(world));
    }, nullptr);
    EMF_LOG(kLuaMod, "FlameKit's Lua host: ON, it runs FlameKit's Lua (EMF's lua.dll leaves it out)");
    return true;
}
