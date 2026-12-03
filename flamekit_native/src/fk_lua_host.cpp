// fk_lua_host.cpp (2026-12-02, EMF replacement phase 2): FlameKit's own Lua host. What it is and why: fk_lua_host.hpp.
// The rules copied here are EMF 0.6.19's docs/modding/lua.md (sections named in the comments) and the texts in EMF's
// lua.dll 1.40.0. No Windows and no EMF code: the Backend does that.
//
// Lua is compiled as C++ (fk_lua_all.cpp): a Lua error is a C++ exception, so C++ objects in these functions are
// destroyed properly when a script error passes through (the helpers below still keep them out of the error paths).
#include "fk_lua_internal.hpp"

#include <cstdlib>
#include <cstring>

// fk_lua_all.cpp: fopen with a UTF-8 file name (EMF: "File names are UTF-8 text (as emf.dir is)"); plain fopen off Windows
extern "C" FILE* fklua_fopen(const char* name, const char* mode);

namespace fklua {
namespace {

constexpr const char* kTicks = "fklua.on_tick";
constexpr const char* kChanged = "fklua.on_setting_changed";
constexpr const char* kWorlds = "fklua.worlds";
constexpr const char* kWorldMeta = "fklua.world";

bool read_file(const std::string& path, std::string* out) {
    FILE* f = fklua_fopen(path.c_str(), "rb");
    if (!f) return false;
    out->clear();
    char buf[16384];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out->append(buf, n);
    const bool ok = !std::ferror(f);
    std::fclose(f);
    return ok;
}

bool whole(double v) { return std::isfinite(v) && std::floor(v) == v; }

}  // namespace

namespace {

// ---- memory, the 250 ms stop, errors ----------------------------------------------------------------------------------

void* l_alloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    auto* I = static_cast<Host::Impl*>(ud);
    const size_t old = ptr ? osize : 0;
    if (nsize == 0) {
        std::free(ptr);
        I->mem_used -= old;
        return nullptr;
    }
    if (nsize > old && I->mem_used - old + nsize > I->opt.memory_limit) return nullptr;  // "not enough memory"
    void* p = std::realloc(ptr, nsize);
    if (!p) return nullptr;
    I->mem_used = I->mem_used - old + nsize;
    return p;
}

// Every 1000 instructions. Past the limit it raises on every count until the call has ended, so a pcall inside the
// script cannot catch the stop (lua.md: "pcall cannot catch that stop").
void l_hook(lua_State* L, lua_Debug*) {
    Host::Impl* I = Host::Impl::of(L);
    if (!I->in_call) return;
    if (!I->stopping && I->be.now_ms() - I->call_start <= I->opt.call_limit_ms) return;
    I->stopping = true;
    lua_Debug ar;
    char where[256] = "";
    if (lua_getstack(L, 0, &ar) && lua_getinfo(L, "Sl", &ar) && ar.currentline > 0)
        std::snprintf(where, sizeof where, "%s:%d: ", ar.short_src, ar.currentline);
    lua_pushfstring(L, "%s%s%d ms (an endless loop?)", where, kStopText, static_cast<int>(I->opt.call_limit_ms));
    lua_error(L);
}

int l_msgh(lua_State* L) {
    const char* msg = lua_tostring(L, 1);
    if (!msg) msg = luaL_tolstring(L, 1, nullptr);
    luaL_traceback(L, L, msg, 1);
    return 1;
}

// ---- emf.log / print / emf.reply --------------------------------------------------------------------------------------

void join_args(lua_State* L, const char* sep) {  // pushes the arguments as one string
    const int n = lua_gettop(L);
    luaL_Buffer b;
    luaL_buffinit(L, &b);
    for (int i = 1; i <= n; ++i) {
        if (i > 1) luaL_addstring(&b, sep);
        luaL_tolstring(L, i, nullptr);
        luaL_addvalue(&b);
    }
    luaL_pushresult(&b);
}

int l_log(lua_State* L) {
    join_args(L, " ");
    Host::Impl::of(L)->log(lua_tostring(L, -1));
    return 0;
}

int l_print(lua_State* L) {  // lua.md: "emf.log(...) / print(...)": a line in emf_core.log; print keeps Lua's tab
    join_args(L, "\t");
    Host::Impl::of(L)->log(lua_tostring(L, -1));
    return 0;
}

// ---- callbacks --------------------------------------------------------------------------------------------------------

int add_callback(lua_State* L, const char* list) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    lua_getfield(L, LUA_REGISTRYINDEX, list);
    lua_pushvalue(L, 1);
    lua_rawseti(L, -2, static_cast<lua_Integer>(lua_rawlen(L, -2)) + 1);
    return 0;
}
int l_on_tick(lua_State* L) { return add_callback(L, kTicks); }
int l_on_setting_changed(lua_State* L) { return add_callback(L, kChanged); }

// ---- settings (lua.md "Settings", reference.md "Settings") ------------------------------------------------------------

// pushes the value of `key`, typed by its kind; false when `key` is not one of the mod's settings (nothing pushed)
bool push_setting(lua_State* L, Host::Impl* I, const char* key) {
    const auto k = I->kinds.find(key);
    if (k == I->kinds.end()) return false;
    std::string text;
    const bool declared = I->be.setting_text(key, &text);  // not declared (yet): false, 0 or "" (lua.md)
    switch (k->second) {
        case Kind::Bool: lua_pushboolean(L, declared && text == "1"); break;
        case Kind::Int: lua_pushinteger(L, declared ? static_cast<lua_Integer>(std::strtoll(text.c_str(), nullptr, 10)) : 0); break;
        case Kind::Float: lua_pushnumber(L, declared ? std::strtod(text.c_str(), nullptr) : 0.0); break;
        case Kind::Text: lua_pushlstring(L, text.data(), text.size()); break;
    }
    return true;
}


int l_setting(lua_State* L) {
    Host::Impl* I = Host::Impl::of(L);
    const char* key = luaL_checkstring(L, 1);
    if (push_setting(L, I, key)) return 1;
    note_missing(I, std::string("emf.setting: \"") + key + "\", which is not one of this mod's settings");
    lua_pushnil(L);
    return 1;
}

// the value as EMF's setting_set takes it (the ini's text: bool 1/0, numbers, text); false: not a value
bool setting_value_text(lua_State* L, int idx, std::string* out) {
    switch (lua_type(L, idx)) {
        case LUA_TBOOLEAN: *out = lua_toboolean(L, idx) ? "1" : "0"; return true;
        case LUA_TNUMBER: {
            char buf[40];
            if (lua_isinteger(L, idx)) std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(lua_tointeger(L, idx)));
            else std::snprintf(buf, sizeof buf, "%.17g", lua_tonumber(L, idx));
            *out = buf;
            return true;
        }
        case LUA_TSTRING: {
            size_t n = 0;
            const char* s = lua_tolstring(L, idx, &n);
            out->assign(s, n);
            return true;
        }
        default: return false;
    }
}

int l_set_setting(lua_State* L) {
    Host::Impl* I = Host::Impl::of(L);
    const char* key = luaL_checkstring(L, 1);
    luaL_checkany(L, 2);
    bool known = false, valid = false, done = false;
    {
        std::string value;
        known = I->kinds.count(key) != 0;
        valid = setting_value_text(L, 2, &value);
        if (known && valid) done = I->be.setting_set(key, value);  // EMF checks and logs a refusal
    }
    if (!valid) return luaL_argerror(L, 2, "a setting's value is true/false, a number or a text");
    if (!known) note_missing(I, std::string("emf.set_setting: \"") + key + "\", which is not one of this mod's settings");
    lua_pushboolean(L, done);
    return 1;
}

// ---- worlds (lua.md "Worlds and components") --------------------------------------------------------------------------

struct WorldUd { uintptr_t handle; };

uintptr_t check_world(lua_State* L) {
    return static_cast<WorldUd*>(luaL_checkudata(L, 1, kWorldMeta))->handle;
}

int w_tick(lua_State* L) {
    lua_pushinteger(L, Host::Impl::of(L)->be.world_tick(check_world(L)));
    return 1;
}
int w_is_server(lua_State* L) {
    lua_pushboolean(L, Host::Impl::of(L)->be.world_kind(check_world(L)) == 0);
    return 1;
}
int w_is_client(lua_State* L) {
    lua_pushboolean(L, Host::Impl::of(L)->be.world_kind(check_world(L)) == 2);
    return 1;
}
int w_entities(lua_State* L) {  // every entity id (a table)
    const uintptr_t w = check_world(L);
    {
        std::vector<uint32_t> ids;
        Host::Impl::of(L)->be.entities(w, &ids);
        lua_createtable(L, static_cast<int>(ids.size()), 0);
        for (size_t i = 0; i < ids.size(); ++i) {
            lua_pushinteger(L, ids[i]);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
    }
    return 1;
}
int w_missing(lua_State* L) {  // upvalue 1: the method's name
    return luaL_error(L, "world:%s is not in FlameKit's Lua host yet", lua_tostring(L, lua_upvalueindex(1)));
}
int w_index(lua_State* L) {  // upvalue 1: the methods
    lua_pushvalue(L, 2);
    lua_rawget(L, lua_upvalueindex(1));
    if (!lua_isnil(L, -1)) return 1;
    if (lua_type(L, 2) != LUA_TSTRING) return 1;
    const char* name = lua_tostring(L, 2);
    {
        const std::string what = std::string("world:") + name + " is not in FlameKit's Lua host yet";
        note_missing(Host::Impl::of(L), what);
    }
    lua_pushvalue(L, 2);
    lua_pushcclosure(L, w_missing, 1);
    return 1;
}
int w_tostring(lua_State* L) {
    lua_pushfstring(L, "world(%p)", reinterpret_cast<void*>(check_world(L)));
    return 1;
}

// ---- emf: a name the host does not have yet ---------------------------------------------------------------------------

int emf_index(lua_State* L) {
    if (lua_type(L, 2) == LUA_TSTRING) {
        const std::string what = std::string("emf.") + lua_tostring(L, 2) + " is not in FlameKit's Lua host yet";
        note_missing(Host::Impl::of(L), what);
    }
    return 0;  // nil, as in EMF for a name it does not have
}

// ---- the sandbox (lua.md "What happens when a script fails") ----------------------------------------------------------

// load / loadfile with mode "t" whatever the script asks: "Only Lua source runs: precompiled chunks are refused."
int l_load_text(lua_State* L) {  // upvalue 1: the original function, upvalue 2: the position of its mode argument
    const int mode_at = static_cast<int>(lua_tointeger(L, lua_upvalueindex(2)));
    if (lua_gettop(L) < mode_at) lua_settop(L, mode_at);
    lua_pushliteral(L, "t");
    lua_replace(L, mode_at);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    return lua_gettop(L);
}
int l_dofile_text(lua_State* L) {
    const char* name = luaL_optstring(L, 1, nullptr);
    lua_settop(L, 1);
    if (luaL_loadfilex(L, name, "t") != LUA_OK) return lua_error(L);
    lua_call(L, 0, LUA_MULTRET);
    return lua_gettop(L) - 1;
}
void wrap_text_only(lua_State* L, const char* name, int mode_at) {
    lua_getglobal(L, name);
    lua_pushinteger(L, mode_at);
    lua_pushcclosure(L, l_load_text, 2);
    lua_setglobal(L, name);
}

// require: "loads .lua files from the mod's own folder" (dots are folders; a folder's init.lua), Lua source only.
// Returns the error message for the caller to raise, or "" (loader + file name pushed).
std::string load_module(lua_State* L, Host::Impl* I, const char* name, bool* found) {
    std::string rel(name);
    for (char& c : rel) if (c == '.') c = kSep;
    const std::string tries[2] = {rel + ".lua", rel + kSep + "init.lua"};
    std::string none;
    for (const std::string& t : tries) {
        const std::string path = I->opt.mod_dir + kSep + t;
        std::string text;
        if (!read_file(path, &text)) {
            none += "\n\tno file '" + I->chunk_name(t).substr(1) + "'";
            continue;
        }
        *found = true;
        const std::string chunk = I->chunk_name(t);
        if (luaL_loadbufferx(L, text.data(), text.size(), chunk.c_str(), "t") != LUA_OK)
            return std::string("error loading module '") + name + "' from file '" + chunk.substr(1) + "':\n\t" + lua_tostring(L, -1);
        lua_pushstring(L, chunk.c_str() + 1);
        return "";
    }
    *found = false;
    return none;
}
int l_searcher(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    bool found = false;
    bool raise = false;
    {
        const std::string msg = load_module(L, Host::Impl::of(L), name, &found);
        if (!msg.empty()) {
            lua_pushlstring(L, msg.data(), msg.size());
            raise = found;  // found but it did not compile: an error, as Lua's own searcher
        } else {
            return 2;
        }
    }
    if (raise) return lua_error(L);
    return 1;  // the "no file" lines for require's message
}

}  // namespace

uintptr_t opt_world(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx)) return 0;
    return static_cast<WorldUd*>(luaL_checkudata(L, idx, kWorldMeta))->handle;
}
uintptr_t need_world(lua_State* L, const char* what) {  // lua.dll's text
    Host::Impl* I = Host::Impl::of(L);
    if (!I->cur_world)
        luaL_error(L, "%s needs a world: call it inside a callback (on_tick, an event, a command), not at the top of main.lua", what);
    return I->cur_world;
}

void note_missing(Host::Impl* I, const std::string& what) {
    if (I->missing.emplace(what, true).second) I->log(what);
}

// the one userdata for this world handle (the same object every step: a mod may key a table by it)
void push_world(lua_State* L, uintptr_t world) {
    lua_getfield(L, LUA_REGISTRYINDEX, kWorlds);
    lua_rawgetp(L, -1, reinterpret_cast<void*>(world));
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        auto* ud = static_cast<WorldUd*>(lua_newuserdatauv(L, sizeof(WorldUd), 0));
        ud->handle = world;
        luaL_setmetatable(L, kWorldMeta);
        lua_pushvalue(L, -1);
        lua_rawsetp(L, -3, reinterpret_cast<void*>(world));
    }
    lua_remove(L, -2);
}

bool Host::Impl::call(int nargs, const char* what) {
    const int base = lua_gettop(L) - nargs;  // the function's slot
    lua_pushcfunction(L, l_msgh);
    lua_insert(L, base);
    if (depth++ == 0) {  // a nested call (a Backend call that came straight back) runs inside the outer call's time
        in_call = true;
        stopping = false;
        call_start = be.now_ms();
    }
    const int status = lua_pcall(L, nargs, 0, base);
    bool stopped = false;
    if (--depth == 0) {
        in_call = false;
        stopped = stopping;
        stopping = false;
        ++gen;  // game data views from this call end with it (world:get: "keep ids, not components")
    }
    bool good = status == LUA_OK && !stopped;
    if (!good) {
        std::string msg;
        if (status != LUA_OK) {
            const char* m = lua_tostring(L, -1);
            msg = m ? m : "(an error without a message)";
        } else {  // stopped, but a pcall in the script caught it and the call then ended
            msg = std::string(kStopText) + std::to_string(static_cast<int>(opt.call_limit_ms)) + " ms (an endless loop?)";
        }
        report(what, msg);
    }
    lua_settop(L, base - 1);
    return good;
}

bool Host::Impl::read_mod_json() {
    std::string text;
    const std::string path = opt.mod_dir + kSep + "mod.json";
    if (!read_file(path, &text)) {
        log("FlameKit's Lua host: cannot read mod.json in the mod's folder");
        return false;
    }
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF)
        text.erase(0, 3);
    std::string err;
    if (!json_decode_push(L, text.data(), text.size(), &err) || !lua_istable(L, -1)) {
        log("FlameKit's Lua host: mod.json is not valid JSON: " + err);
        lua_settop(L, 0);
        return false;
    }
    lua_getfield(L, -1, "id");
    if (lua_type(L, -1) == LUA_TSTRING) id = lua_tostring(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, -1, "main");
    main_file = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "main.lua";
    lua_pop(L, 1);
    if (id.empty()) {
        log("FlameKit's Lua host: mod.json has no \"id\"");
        lua_settop(L, 0);
        return false;
    }
    // the kinds of the settings (reference.md "Settings": how each kind reads in Lua)
    lua_getfield(L, -1, "settings");
    if (lua_istable(L, -1)) {
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -1));
        for (lua_Integer i = 1; i <= n; ++i) {
            lua_rawgeti(L, -1, i);
            if (lua_istable(L, -1)) {
                lua_getfield(L, -1, "key");
                lua_getfield(L, -2, "type");
                const std::string key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
                const std::string type = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
                lua_pop(L, 2);
                auto num = [&](const char* field, bool* present) {
                    lua_getfield(L, -1, field);
                    *present = lua_type(L, -1) == LUA_TNUMBER;
                    const double v = *present ? lua_tonumber(L, -1) : 0.0;
                    lua_pop(L, 1);
                    return v;
                };
                Kind kind = Kind::Text;
                if (type == "bool") kind = Kind::Bool;
                else if (type == "int" || type == "choice") kind = Kind::Int;
                else if (type == "float") kind = Kind::Float;
                else if (type == "slider") {  // "a whole number only with a whole step (and whole min, max, default)"
                    bool has_step = false, has_min = false, has_max = false, has_def = false;
                    const double step = num("step", &has_step), mn = num("min", &has_min), mx = num("max", &has_max),
                                 def = num("default", &has_def);
                    kind = has_step && whole(step) && step > 0 && (!has_min || whole(mn)) && (!has_max || whole(mx)) &&
                                   (!has_def || whole(def))
                               ? Kind::Int
                               : Kind::Float;
                }
                if (!key.empty()) kinds[key] = kind;
                if (!key.empty() && (type == "keybind" || type == "key")) key_settings[key] = true;
            }
            lua_pop(L, 1);
        }
    }
    lua_settop(L, 0);
    return true;
}

bool Host::Impl::open() {
    L = lua_newstate(l_alloc, this);
    if (!L) return false;
    *static_cast<Impl**>(lua_getextraspace(L)) = this;
    luaL_openlibs(L);
    lua_sethook(L, l_hook, LUA_MASKCOUNT, 1000);

    // the sandbox: gone are os.exit, os.execute, io.popen, package.loadlib and the debug library but debug.traceback
    lua_getglobal(L, "os");
    lua_pushnil(L); lua_setfield(L, -2, "exit");
    lua_pushnil(L); lua_setfield(L, -2, "execute");
    lua_pop(L, 1);
    lua_getglobal(L, "io");
    lua_pushnil(L); lua_setfield(L, -2, "popen");
    lua_pop(L, 1);
    lua_newtable(L);
    lua_getglobal(L, "debug");
    lua_getfield(L, -1, "traceback");
    lua_setfield(L, -3, "traceback");
    lua_pop(L, 1);
    lua_pushvalue(L, -1);
    lua_setglobal(L, "debug");
    lua_getfield(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);
    lua_insert(L, -2);
    lua_setfield(L, -2, "debug");
    lua_pop(L, 1);
    wrap_text_only(L, "load", 3);
    wrap_text_only(L, "loadfile", 2);
    lua_pushcfunction(L, l_dofile_text);
    lua_setglobal(L, "dofile");
    lua_pushcfunction(L, l_print);
    lua_setglobal(L, "print");

    // require: the preload table, then the mod's folder (no C modules)
    lua_getglobal(L, "package");
    lua_pushnil(L); lua_setfield(L, -2, "loadlib");
    lua_pushliteral(L, ""); lua_setfield(L, -2, "cpath");
    {
        const std::string path = opt.mod_dir + kSep + "?.lua;" + opt.mod_dir + kSep + "?" + kSep + "init.lua";
        lua_pushlstring(L, path.data(), path.size());
        lua_setfield(L, -2, "path");
    }
    lua_getfield(L, -1, "searchers");
    lua_rawgeti(L, -1, 1);  // the preload searcher
    lua_newtable(L);
    lua_insert(L, -2);
    lua_rawseti(L, -2, 1);
    lua_pushcfunction(L, l_searcher);
    lua_rawseti(L, -2, 2);
    lua_setfield(L, -3, "searchers");
    lua_pop(L, 2);

    // the host's own lists
    lua_newtable(L); lua_setfield(L, LUA_REGISTRYINDEX, kTicks);
    lua_newtable(L); lua_setfield(L, LUA_REGISTRYINDEX, kChanged);
    lua_newtable(L); lua_setfield(L, LUA_REGISTRYINDEX, kWorlds);

    // world objects
    luaL_newmetatable(L, kWorldMeta);
    lua_newtable(L);
    const luaL_Reg methods[] = {{"tick", w_tick}, {"is_server", w_is_server}, {"is_client", w_is_client},
                               {"entities", w_entities}, {nullptr, nullptr}};
    luaL_setfuncs(L, methods, 0);
    open_world_data(L);  // fk_lua_data.cpp: get, template, position, account
    open_world_game(L);  // fk_lua_game.cpp: name, character_name
    lua_pushcclosure(L, w_index, 1);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, w_tostring);
    lua_setfield(L, -2, "__tostring");
    lua_pushliteral(L, "world");
    lua_setfield(L, -2, "__name");
    lua_pop(L, 1);

    // the emf table
    lua_newtable(L);
    lua_pushlstring(L, id.data(), id.size());
    lua_setfield(L, -2, "id");
    lua_pushlstring(L, opt.mod_dir.data(), opt.mod_dir.size());
    lua_setfield(L, -2, "dir");
    lua_pushliteral(L, "FlameKit");  // only FlameKit's host has it: main.lua tells by it which host runs it (core_lua.cpp)
    lua_setfield(L, -2, "host");
    const luaL_Reg fns[] = {{"log", l_log},
                            {"on_tick", l_on_tick},
                            {"setting", l_setting},
                            {"set_setting", l_set_setting},
                            {"on_setting_changed", l_on_setting_changed},
                            {nullptr, nullptr}};
    luaL_setfuncs(L, fns, 0);
    open_game(L);  // fk_lua_game.cpp: session, commands, emf.net, world and player data, player events, hits
    open_data(L);  // fk_lua_data.cpp: on_event, emits, emit
    open_world_calls(L);  // fk_lua_world.cpp: items, spawn, destroy, give, put, take, tell, time_of_day, ...
    open_space_calls(L);  // fk_lua_space.cpp: markers, block_at, find_wall, break_blocks, enemy orders, paths
    open_json(L);
    lua_setfield(L, -2, "json");
    lua_newtable(L);
    lua_pushcfunction(L, emf_index);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    lua_setglobal(L, "emf");
    return true;
}

Host::Host(Backend& backend, Options options) : impl_(std::make_unique<Impl>(backend, std::move(options))) {}

Host::~Host() {
    if (impl_->L) lua_close(impl_->L);
}

bool Host::load(const std::string& prelude) {
    Impl& I = *impl_;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    if (I.L) return I.ok;
    // mod.json first, in a state of its own (its id goes into emf.id)
    {
        lua_State* J = luaL_newstate();
        if (!J) return false;
        std::swap(I.L, J);
        const bool read = I.read_mod_json();
        std::swap(I.L, J);
        lua_close(J);
        if (!read) return false;
    }
    if (!I.open()) {
        I.log("FlameKit's Lua host: Lua could not start (no memory)");
        return false;
    }
    if (!prelude.empty()) {
        if (luaL_loadbufferx(I.L, prelude.data(), prelude.size(), "=(prelude)", "t") != LUA_OK) {
            I.log(std::string("FlameKit's Lua host: the prelude: ") + lua_tostring(I.L, -1));
            lua_settop(I.L, 0);
            return false;
        }
        if (!I.call(0, "the prelude")) return false;
    }
    std::string text;
    if (!read_file(I.opt.mod_dir + kSep + I.main_file, &text)) {
        I.log("FlameKit's Lua host: cannot read " + I.main_file);
        return false;
    }
    const std::string chunk = I.chunk_name(I.main_file);
    if (luaL_loadbufferx(I.L, text.data(), text.size(), chunk.c_str(), "t") != LUA_OK) {
        I.log(std::string("FlameKit's Lua host: ") + lua_tostring(I.L, -1));
        lua_settop(I.L, 0);
        return false;
    }
    const double t0 = I.be.now_ms();
    I.ok = I.call(0, I.main_file.c_str());
    char line[160];
    std::snprintf(line, sizeof line, "FlameKit's Lua host: %s %s in %.0f ms (Lua %d.%d, %.1f MB)", I.main_file.c_str(),
                  I.ok ? "ran" : "FAILED", I.be.now_ms() - t0, LUA_VERSION_NUM / 100, LUA_VERSION_NUM % 100,
                  I.mem_used / 1048576.0);
    I.log(line);
    return I.ok;
}

bool Host::loaded() const { return impl_->ok; }
const std::string& Host::id() const { return impl_->id; }
lua_State* Host::state() { return impl_->L; }

void Host::setting_changed(const std::string& key) {
    std::lock_guard<std::mutex> lock(impl_->queue_mu);
    impl_->changed.push_back(key);
}

void Host::tick(uintptr_t world) {
    Impl& I = *impl_;
    if (!I.ok) return;
    const int kind = I.be.world_kind(world);
    if (kind != 0 && kind != 2) return;  // on_tick: "after every world step (server, client)"
    std::unique_lock<std::recursive_mutex> lock(I.mu, std::defer_lock);
    if (kind == 2) {  // a client step leaves the mod out while its server step is busy, at most 30 in a row
        if (!lock.try_lock()) {
            if (I.client_skips.load() < I.opt.client_skips_max) {
                ++I.client_skips;
                return;
            }
            lock.lock();
        }
        I.client_skips = 0;
    } else {
        lock.lock();
    }
    lua_State* L = I.L;
    WorldScope scope(I, world);
    const double t0 = I.be.now_ms();
    if (kind == 0) I.world_data_step(world);  // on_world_data (lua.md "Saving data": on the server world's step)

    std::vector<std::string> keys;
    {
        std::lock_guard<std::mutex> q(I.queue_mu);
        keys.swap(I.changed);
    }
    for (const std::string& key : keys) {
        lua_getfield(L, LUA_REGISTRYINDEX, kChanged);
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -1));
        for (lua_Integer i = 1; i <= n; ++i) {
            lua_rawgeti(L, -1, i);
            lua_pushlstring(L, key.data(), key.size());
            I.call(1, "on_setting_changed");
        }
        lua_pop(L, 1);
    }

    I.keys_step(world, kind);  // on_key: "after the next step" of its world

    lua_getfield(L, LUA_REGISTRYINDEX, kTicks);
    const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -1));  // ones added during this step run from the next
    for (lua_Integer i = 1; i <= n; ++i) {
        lua_rawgeti(L, -1, i);
        push_world(L, world);
        I.call(1, "on_tick");
    }
    lua_settop(L, 0);

    const double took = I.be.now_ms() - t0;
    if (took > I.opt.slow_step_ms && t0 - I.last_slow >= 60000.0) {
        I.last_slow = t0;
        char line[200];
        std::snprintf(line, sizeof line, "slow: %s took %.0f ms in one world step (said at most once a minute)", I.id.c_str(), took);
        I.log(line);
    }
}

bool Host::run(const std::string& code, std::string* error) {
    Impl& I = *impl_;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    if (!I.L) return false;
    if (luaL_loadbufferx(I.L, code.data(), code.size(), "=(test)", "t") != LUA_OK) {
        if (error) *error = lua_tostring(I.L, -1);
        lua_settop(I.L, 0);
        return false;
    }
    // the message handler and the result, without the logging of call()
    lua_pushcfunction(I.L, l_msgh);
    lua_insert(I.L, 1);
    I.depth = 1;
    I.in_call = true;
    I.stopping = false;
    I.call_start = I.be.now_ms();
    const int st = lua_pcall(I.L, 0, 0, 1);
    I.depth = 0;
    ++I.gen;
    I.in_call = false;
    const bool stopped = I.stopping;
    I.stopping = false;
    bool good = st == LUA_OK && !stopped;
    if (!good && error) *error = st != LUA_OK ? lua_tostring(I.L, -1) : std::string(kStopText) + "(caught by a pcall)";
    lua_settop(I.L, 0);
    return good;
}

}  // namespace fklua

// fk_lua_all.cpp calls this as each Lua error is raised (before the throw): the first error of each kind is logged
// once (at most 40 kinds), so what a script's own pcall swallows is seen (errors the host's own call catches are
// reported by it anyway). The 250 ms stop, out-of-memory and
// coroutine yields are left out.
void fklua_note_throw(lua_State* L, int status, bool inner) {
    if (status != LUA_ERRRUN || !inner) return;
    fklua::Host::Impl* I = fklua::Host::Impl::of(L);
    if (!I || I->traced.size() >= 40 || lua_gettop(L) < 1 || lua_type(L, -1) != LUA_TSTRING) return;
    size_t len = 0;
    const char* m = lua_tolstring(L, -1, &len);
    std::string msg(m, len);
    msg = msg.substr(0, msg.find('\n'));
    if (msg.find(fklua::kStopText) != std::string::npos || !I->traced.emplace(msg, true).second) return;
    std::string where;
    lua_Debug ar;
    for (int level = 0, n = 0; n < 4 && lua_getstack(L, level, &ar); ++level) {
        if (!lua_getinfo(L, "Sl", &ar) || ar.currentline <= 0) continue;
        where += (n++ ? " < " : "") + std::string(ar.short_src) + ":" + std::to_string(ar.currentline);
    }
    I->log("a Lua error a pcall caught (each kind shown once): " + msg + (where.empty() ? "" : "  [at " + where + "]"));
}

