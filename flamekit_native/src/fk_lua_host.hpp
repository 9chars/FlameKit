// fk_lua_host.hpp (2026-12-02, EMF replacement phase 2): FlameKit's OWN Lua host, to run FlameKit's Lua (emf\mods\flamekit)
// instead of EMF's lua.dll. Lua 5.4.9 is compiled into flamekit_native.dll (fk_lua_all.c).
//
// It gives the Lua EMF's names, with the rules of EMF 0.6.19's docs/modding/lua.md (so feature code does not change):
// the `emf` table (id, dir, host = "FlameKit" (not in EMF's), log/print, reply, json, setting, set_setting, on_setting_changed, on_tick so far), `world`
// objects for the callbacks, `require` from the mod's folder (Lua source only), the sandbox (no os.exit/os.execute/
// io.popen/package.loadlib, debug = {traceback}), the 256 MB memory cap, the 250 ms stop that pcall cannot catch, and
// the client step that leaves the mod out while its server step is busy (at most 30 in a row).
//
// Everything that touches the game or EMF goes through a Backend (below). The DLL fills it with FlameKit's own game
// access (core_shadow.cpp) or, for a part not FlameKit's own yet, with EMF's native function (the EmfApi table: same
// store, so EMF's Mods tab and FlameKit Native's emf::setting_* reads see the same settings). This file, fk_lua_host.cpp
// and fk_lua_json.cpp have NO Windows and NO EMF code, so the host is tested offline (tests/lua_host_test.cpp).
//
// Differences from EMF's lua.dll, on purpose (owner 2026-12-02 09:34: "Leave out hot reload and loading other mods"):
//  - one mod (FlameKit), loaded once; no reloading when its files change;
//  - an error or a 250 ms stop ends THAT call (logged with its stack) and the mod keeps running. EMF pauses the whole
//    mod until a file changes; without a reload that would be until the next start.
#pragma once

#include <cstdint>
#include <memory>
#include <string>

struct lua_State;

namespace fklua {

// What the host needs from the rest of FlameKit Native. Called with the host's lock held (one Lua call at a time).
class Backend {
public:
    virtual ~Backend() = default;
    // one line for emf_core.log; the DLL writes it as "[flamekit] <line>", as EMF's lua.dll does
    virtual void log(const std::string& line) = 0;
    // the answer to a console / chat command (emf.reply); until FlameKit has its own console: the log
    virtual void reply(const std::string& line) { log(line); }
    // milliseconds from any fixed point (the 250 ms stop, slow-step lines)
    virtual double now_ms() = 0;
    // a world handle's kind (0 server, 1 prediction, 2 client; -1 unknown) and tick (core_shadow.cpp knows both)
    virtual int world_kind(uintptr_t world) = 0;
    virtual uint32_t world_tick(uintptr_t world) = 0;
    // the mod's settings, in the store EMF keeps (<game>\emf\config\<id>.ini): the value as text (false: not declared)
    // and a change with EMF's checks (false: refused, EMF logs why). A change is reported back with
    // Host::setting_changed (EMF's on_setting_changed).
    virtual bool setting_text(const std::string& key, std::string* value) = 0;
    virtual bool setting_set(const std::string& key, const std::string& value) = 0;
};

struct Options {
    std::string mod_dir;           // the mod's folder, as emf.dir gives it (<game>\emf\mods\flamekit, no slash at the end)
    double call_limit_ms = 250.0;  // EMF: "A call that runs longer than 250 ms (an endless loop) is stopped"
    size_t memory_limit = size_t(256) << 20;  // EMF: "A Lua mod may use up to 256 MB of memory"
    double slow_step_ms = 50.0;    // one world step of all on_tick callbacks over this: logged at most once a minute
    int client_skips_max = 30;     // EMF: a client step leaves the mod out while its server step is busy, at most 30 in a row
};

class Host {
public:
    Host(Backend& backend, Options options);
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    // Reads mod.json (id, main, settings), opens Lua, runs `prelude` (tests only; empty in the game), then the mod's
    // main file. False: logged why; the host stays empty (tick does nothing).
    bool load(const std::string& prelude = std::string());
    bool loaded() const;
    const std::string& id() const;

    // Every step of a world (server, client): the setting changes reported since the last step, then every on_tick
    // callback with that world. Any thread; one Lua call at a time.
    void tick(uintptr_t world);

    // EMF's on_setting_changed for this mod: queued, given to the Lua (emf.on_setting_changed) at the next tick.
    void setting_changed(const std::string& key);

    // Tests: run a chunk in the mod's state; false and `error` when it fails.
    bool run(const std::string& code, std::string* error = nullptr);
    lua_State* state();  // tests only

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

// fk_lua_json.cpp: emf.json (encode, decode, null), and the decoder for mod.json
void open_json(lua_State* L);  // pushes the emf.json table
// Decodes `text`; pushes the value (true) or nothing and sets `error` (false). Never raises (but out of memory).
bool json_decode_push(lua_State* L, const char* text, size_t len, std::string* error);

}  // namespace fklua
