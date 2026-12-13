// fk_lua_internal.hpp (2026-12-02): the inside of FlameKit's Lua host, shared by its files (not for the rest of the DLL):
//   fk_lua_host.cpp  the state, the sandbox, require, the 250 ms stop, settings, on_tick, worlds
//   fk_lua_game.cpp  the emf calls that go to the game through the Backend: session, commands, mod messages (emf.net),
//                    world and player data, player events, hits, chat, keys
//   fk_lua_data.cpp  the game's data by field name (world:get, world:template, events): the decoder
//   fk_lua_json.cpp  emf.json
// Lua is compiled as C++ (fk_lua_all.cpp): a Lua error is a C++ exception, so objects with destructors are fine.
#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "fk_lua_host.hpp"

#include "../third_party/lua-5.4.9/lua.h"
#include "../third_party/lua-5.4.9/lauxlib.h"
#include "../third_party/lua-5.4.9/lualib.h"

namespace fklua {

#if defined(_WIN32)
constexpr char kSep = '\\';
#else
constexpr char kSep = '/';
#endif

constexpr const char* kStopText = "the script ran longer than ";

// "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" -> 16 bytes in the game's layout (fk_lua_world.cpp); false: not a GUID text
bool parse_guid(const char* s, size_t n, uint8_t out[16]);

enum class Kind { Bool, Int, Float, Text };

struct Host::Impl {
    Backend& be;
    Options opt;
    lua_State* L = nullptr;
    std::string id, main_file;
    bool ok = false;

    // One Lua call at a time. Recursive: a Backend call made from Lua may (in some EMF paths) hand something straight
    // back to the host on the same thread; the nested call then runs inside the outer one's 250 ms.
    std::recursive_mutex mu;
    std::atomic<int> client_skips{0};
    size_t mem_used = 0;

    // the call running now (the 250 ms stop); depth > 1 inside a nested call
    int depth = 0;
    bool in_call = false;
    bool stopping = false;
    double call_start = 0;

    std::unordered_map<std::string, Kind> kinds;  // the settings in mod.json
    std::unordered_map<std::string, bool> key_settings;  // its keybind settings (on_key, key_down take their names)
    std::mutex queue_mu;
    std::vector<std::string> changed;  // keys EMF reported changed, for the next tick

    // fk_lua_game.cpp
    const CommandSender* sender = nullptr;  // inside a command: who typed it (emf.sender, emf.reply)
    int next_command = 0;
    struct Channel { uint32_t version = 0; bool to_server = false, to_players = false; };
    std::map<std::string, Channel> channels;  // the first definition of each (the game keeps it until a restart)
    // fk_lua_data.cpp
    uint32_t gen = 1;  // the callback generation: data views (world:get) work only during the call that made them
    int next_event = 0;
    std::map<std::string, int> emits;          // "<kind>|<short name>" the mod declared with emf.emits
    uint32_t accounts_session = 0;             // world:account: player entity -> account, from the player events
    std::map<uint32_t, uint64_t> accounts;
    bool data_loaded = false;                 // the world's data came (on_world_data)
    std::string data_text;
    uint64_t data_gen = 0;

    // the world of the callback running now (tick, command, message, event, ...): emf.item, emf.time_of_day and the
    // other calls that "need a world" without taking one use it (lua.md: "inside callbacks only")
    uintptr_t cur_world = 0;
    // fk_lua_world.cpp: emf.put / emf.take waiting for the game's answer (Host::items_done), by token
    struct Pending { int fn = LUA_NOREF; bool take = false; uint32_t entity = 0, item = 0, count = 0, session = 0; };
    std::map<uint64_t, Pending> pending;
    uint64_t next_token = 0;
    struct TeleportWait { int fn = LUA_NOREF; uint32_t session = 0; };
    std::map<uint64_t, TeleportWait> teleports;  // emf.teleport: token -> its fn, until the game's answer
    std::map<uint32_t, int> offers;  // emf.offer: entity -> its fn (one per entity: offering again replaces it)
    std::map<uint64_t, int> wheels;  // emf.wheel: token -> its fn, until the pick
    // fk_lua_space.cpp: emf.break_blocks / emf.path_find waiting for the answer (token -> fn)
    struct SpaceWait { int fn = LUA_NOREF; uint32_t session = 0; };
    std::map<uint64_t, SpaceWait> breaks, paths;
    // errors the scripts raised (fklua_note_throw): the first of each kind is logged once, at most 40
    std::unordered_map<std::string, bool> traced;

    struct Seen { double at = -1e18; unsigned skipped = 0; };
    std::unordered_map<std::string, Seen> errors;   // the same error again within a minute: counted, not logged
    std::unordered_map<std::string, bool> missing;  // emf.X / world:X not in this host yet: logged once
    double last_slow = -1e18;

    Impl(Backend& b, Options o) : be(b), opt(std::move(o)) {}

    static Impl* of(lua_State* L) { return *static_cast<Impl**>(lua_getextraspace(L)); }

    std::string chunk_name(const std::string& rel) const {  // "@flamekit/core/kit.lua" (EMF: "hello_lua/main.lua:12")
        std::string n = "@" + id + "/" + rel;
        for (char& c : n) if (c == '\\') c = '/';
        return n;
    }

    void log(const std::string& line) { be.log(line); }

    void report(const char* what, const std::string& msg) {
        const std::string first = msg.substr(0, msg.find('\n'));
        Seen& s = errors[std::string(what) + "|" + first];
        const double now = be.now_ms();
        if (now - s.at < 60000.0) {
            ++s.skipped;
            return;
        }
        std::string line = std::string(what) + ": " + msg;
        if (s.skipped) line += "\n(the same error " + std::to_string(s.skipped) + " more time(s) in the minute before)";
        s.at = now;
        s.skipped = 0;
        log(line);
    }

    // Calls the function under `nargs` arguments on the stack; pops them. False: it failed (logged).
    bool call(int nargs, const char* what);

    bool open();
    bool read_mod_json();
    void world_data_step(uintptr_t world);  // fk_lua_game.cpp: the server step's world data (on_world_data)
    void keys_step(uintptr_t world, int kind);  // fk_lua_game.cpp: on_key presses, after the step of their world
    uint32_t key_of(const std::string& name);   // a keybind setting's key (the player's choice now) or a key name
};

// sets the callback's world for its duration (Impl::cur_world), inside the host's lock
struct WorldScope {
    Host::Impl& I;
    uintptr_t prev;
    WorldScope(Host::Impl& i, uintptr_t w) : I(i), prev(i.cur_world) { I.cur_world = w; }
    ~WorldScope() { I.cur_world = prev; }
};

// fk_lua_host.cpp
void push_world(lua_State* L, uintptr_t world);           // the one userdata of that world handle
uintptr_t opt_world(lua_State* L, int idx);               // a world argument (0 for nil / none); else EMF's error
uintptr_t need_world(lua_State* L, const char* what);     // the callback's world, or "<what> needs a world: ..."
void note_missing(Host::Impl* I, const std::string& what);  // a line in the log, once per text
// fk_lua_game.cpp: puts the game's emf calls into the table on the top of the stack (emf), and the lists they use
void open_game(lua_State* L);
// fk_lua_data.cpp: the data calls into emf (on_event, emits, emit) and the world methods (get, template, position,
// account) into the world methods table on the top of the stack
void open_data(lua_State* L);
void open_world_data(lua_State* L);
void open_world_game(lua_State* L);  // fk_lua_game.cpp: world:name, world:character_name into the world methods
// fk_lua_world.cpp: items (item, item_info, item_name, language), spawn, destroy, give, put, take, tell, time_of_day,
// attribute_add, damage, hit_rule (refused) into emf
void open_world_calls(lua_State* L);
// fk_lua_space.cpp: markers, blocks (block_at, find_wall, break_blocks), enemy orders, paths into emf
void open_space_calls(lua_State* L);
// fk_lua_data.cpp: a spawn's components {Name = {field = value}} at idx as the game's bytes (EMF's rules and texts);
// raises the error
void spawn_parts(lua_State* L, int idx, std::vector<SpawnPart>* out);
// "0x" + 16 hex digits, as EMF gives an account
std::string account_text(uint64_t account);

}  // namespace fklua
