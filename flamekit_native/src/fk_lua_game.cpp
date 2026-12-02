// fk_lua_game.cpp (2026-12-02, EMF replacement phase 2, step 3): the emf calls of FlameKit's own Lua host that go to the
// game through the Backend (core_lua.cpp fills it with EMF's native functions until FlameKit has its own). Each one as
// EMF 0.6.19's docs/modding/lua.md describes it (the section is named at each), with the error texts of EMF's lua.dll:
//   emf.session, emf.session_token, emf.local_player, emf.request_save
//   emf.command, emf.sender, emf.reply                  (a command's answer; outside a command: a log line)
//   emf.net.channel/send/send_to/send_all/peer          (mod messages, 1.19)
//   emf.on_world_data, save_world_data, player_data, save_player_data   ("Saving data")
//   emf.on_player_joined/left/died                      (1.20)
//   emf.on_hit                                          ("Hits", 1.23; the rules come later)
//   emf.on_chat (1.6), emf.on_key, emf.key_down (1.3)
//   world:name (1.6), world:character_name (1.22), emf.buff_types, emf.buff_type, emf.buffs (1.24)
#include "fk_lua_internal.hpp"

#include <cstring>

namespace fklua {
namespace {

constexpr const char* kCommands = "fklua.commands";   // id -> fn
constexpr const char* kNet = "fklua.net";             // channel name -> {on_server = fn, on_player = fn}
constexpr const char* kWorldData = "fklua.world_data";  // list of {fn = fn, gen = n}
constexpr const char* kJoined = "fklua.on_player_joined";
constexpr const char* kLeft = "fklua.on_player_left";
constexpr const char* kDied = "fklua.on_player_died";
constexpr const char* kHits = "fklua.on_hit";           // list of {fn = fn, kinds = mask}
constexpr const char* kChat = "fklua.on_chat";
constexpr const char* kKeys = "fklua.on_key";           // list of {key = name, fn = fn, kind = -1/0/2, down = bool}

void add_to(lua_State* L, const char* list) {  // the value on the top of the stack goes to the end of the list; popped
    lua_getfield(L, LUA_REGISTRYINDEX, list);
    lua_insert(L, -2);
    lua_rawseti(L, -2, static_cast<lua_Integer>(lua_rawlen(L, -2)) + 1);
    lua_pop(L, 1);
}

void set_int(lua_State* L, const char* k, lua_Integer v) { lua_pushinteger(L, v); lua_setfield(L, -2, k); }
void set_bool(lua_State* L, const char* k, bool v) { lua_pushboolean(L, v); lua_setfield(L, -2, k); }
void set_str(lua_State* L, const char* k, const std::string& v) { lua_pushlstring(L, v.data(), v.size()); lua_setfield(L, -2, k); }

// "0x" + 1..16 hex digits -> true and the number (lua.md "Saving data": "anything else is an error")
bool parse_account(const char* s, size_t n, uint64_t* out) {
    if (n < 3 || n > 18 || s[0] != '0' || (s[1] != 'x' && s[1] != 'X')) return false;
    uint64_t v = 0;
    for (size_t i = 2; i < n; ++i) {
        const char c = s[i];
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return false;
        v = v * 16 + static_cast<uint64_t>(d);
    }
    *out = v;
    return true;
}
uint64_t check_account(lua_State* L, int idx, const char* fn) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, idx, &n);
    uint64_t v = 0;
    if (!parse_account(s, n, &v)) luaL_error(L, "%s: an account is \"0x\" and up to 16 hex digits, not '%s'", fn, s);
    return v;
}

uintptr_t world_arg(lua_State* L, int idx) {  // a world from a callback, or nil (0)
    if (lua_isnoneornil(L, idx)) return 0;
    struct WorldUd { uintptr_t handle; };
    return static_cast<WorldUd*>(luaL_checkudata(L, idx, "fklua.world"))->handle;
}

// ---- session ----------------------------------------------------------------------------------------------------------

int l_session(lua_State* L) {
    lua_pushinteger(L, Host::Impl::of(L)->be.session());
    return 1;
}
int l_session_token(lua_State* L) {
    const std::string t = Host::Impl::of(L)->be.session_token();
    lua_pushlstring(L, t.data(), t.size());
    return 1;
}
int l_local_player(lua_State* L) {
    lua_pushinteger(L, Host::Impl::of(L)->be.local_player());
    return 1;
}
int l_request_save(lua_State* L) {
    lua_pushboolean(L, Host::Impl::of(L)->be.request_save());
    return 1;
}

// ---- commands (lua.md "The emf table": emf.command, emf.sender, emf.reply) ------------------------------------------

bool command_name_ok(const std::string& full) {
    if (full.empty() || full.size() > 32) return false;
    for (char c : full)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-'))
            return false;
    return true;
}

int l_command(lua_State* L) {
    Host::Impl* I = Host::Impl::of(L);
    const char* name = luaL_checkstring(L, 1);
    const char* help = luaL_optstring(L, 2, "");
    luaL_checktype(L, 3, LUA_TFUNCTION);
    bool players = false;
    if (lua_istable(L, 4)) {
        lua_getfield(L, 4, "players");
        players = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
    }
    int id = 0;
    bool ok = false;
    {
        // 1.6: a name that is exactly the mod's id is the command <id> itself
        const std::string full = std::strcmp(name, I->id.c_str()) == 0 ? I->id : I->id + "." + name;
        if (!command_name_ok(full)) {
            char line[300];
            std::snprintf(line, sizeof line, "emf.command: %s (%zu characters) is not added: command names are 1-32 letters, "
                          "digits, _ . or -, counting the \"%s.\" in front", full.c_str(), full.size(), I->id.c_str());
            I->log(line);
        } else {
            id = ++I->next_command;
            lua_getfield(L, LUA_REGISTRYINDEX, kCommands);
            lua_pushvalue(L, 3);
            lua_rawseti(L, -2, id);
            lua_pop(L, 1);
            ok = I->be.command_add(full, help, players, id);
            if (!ok) {  // EMF said why (a name that is taken ...)
                lua_getfield(L, LUA_REGISTRYINDEX, kCommands);
                lua_pushnil(L);
                lua_rawseti(L, -2, id);
                lua_pop(L, 1);
            }
        }
    }
    lua_pushboolean(L, ok);
    return 1;
}

int l_sender(lua_State* L) {
    const CommandSender* s = Host::Impl::of(L)->sender;
    if (!s) {  // nil outside commands
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 4);
    set_bool(L, "chat", s->chat);
    set_int(L, "entity", s->entity);
    set_str(L, "account", account_text(s->account));
    set_bool(L, "admin", s->admin);
    return 1;
}

int l_reply(lua_State* L) {
    const int n = lua_gettop(L);
    luaL_Buffer b;
    luaL_buffinit(L, &b);
    for (int i = 1; i <= n; ++i) {
        if (i > 1) luaL_addstring(&b, " ");
        luaL_tolstring(L, i, nullptr);
        luaL_addvalue(&b);
    }
    luaL_pushresult(&b);
    Host::Impl* I = Host::Impl::of(L);
    if (I->sender) I->be.reply(lua_tostring(L, -1));
    else I->log(lua_tostring(L, -1));  // no command is running: the log keeps it
    return 0;
}

// ---- mod messages (lua.md emf.net.*, 1.19) ----------------------------------------------------------------------------

// the channel definition from the table at idx; an error message (to raise) or "" (c filled)
std::string read_channel(lua_State* L, int idx, NetChannel* c) {
    lua_getfield(L, idx, "version");
    const bool vint = lua_isinteger(L, -1) != 0;
    const lua_Integer v = vint ? lua_tointeger(L, -1) : 0;
    lua_pop(L, 1);
    if (!vint || v < 1 || v > 65535) return "emf.net.channel: version is a whole number 1..65535";
    c->version = static_cast<uint32_t>(v);
    lua_getfield(L, idx, "to");
    const char* to = lua_tostring(L, -1);
    std::string to_s = to ? to : "nil";
    lua_pop(L, 1);
    if (to_s == "server") c->to_server = true;
    else if (to_s == "players") c->to_players = true;
    else if (to_s == "both") c->to_server = c->to_players = true;
    else return "emf.net.channel: to is \"server\", \"players\" or \"both\", not " + to_s;
    lua_getfield(L, idx, "max");
    if (lua_isinteger(L, -1)) c->max_size = static_cast<uint32_t>(lua_tointeger(L, -1));
    lua_pop(L, 1);
    lua_getfield(L, idx, "per_10s");
    if (lua_isinteger(L, -1)) c->per_10s = static_cast<uint32_t>(lua_tointeger(L, -1));
    lua_pop(L, 1);
    return "";
}

int l_net_channel(lua_State* L) {
    Host::Impl* I = Host::Impl::of(L);
    const char* name = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    bool raise = false;
    bool ok = false;
    {
        NetChannel c;
        c.name = name;
        const std::string err = read_channel(L, 2, &c);
        if (!err.empty()) {
            lua_pushlstring(L, err.data(), err.size());
            raise = true;
        } else {
            // the functions: bound now, again on every call (lua.md: "A reload binds the new functions")
            lua_getfield(L, LUA_REGISTRYINDEX, kNet);
            lua_createtable(L, 0, 2);
            lua_getfield(L, 2, "on_server");
            lua_setfield(L, -2, "on_server");
            lua_getfield(L, 2, "on_player");
            lua_setfield(L, -2, "on_player");
            lua_setfield(L, -2, name);
            lua_pop(L, 1);
            const auto known = I->channels.find(c.name);
            if (known != I->channels.end()) {
                const Host::Impl::Channel& k = known->second;
                if (k.version != c.version || k.to_server != c.to_server || k.to_players != c.to_players)
                    I->log("emf.net.channel: " + c.name + " changed its version or directions: the game keeps a channel's "
                           "first definition until you restart it");
                ok = true;
            } else if (I->be.net_channel(c)) {
                I->channels[c.name] = Host::Impl::Channel{c.version, c.to_server, c.to_players};
                ok = true;
            }
        }
    }
    if (raise) return lua_error(L);
    lua_pushboolean(L, ok);
    return 1;
}

int l_net_send(lua_State* L) {
    size_t n = 0;
    const char* name = luaL_checkstring(L, 1);
    const char* data = luaL_checklstring(L, 2, &n);
    bool ok;
    {
        ok = Host::Impl::of(L)->be.net_to_server(name, std::string(data, n));
    }
    lua_pushboolean(L, ok);
    return 1;
}
int l_net_send_to(lua_State* L) {
    const uintptr_t w = world_arg(L, 1);
    const lua_Integer player = luaL_checkinteger(L, 2);
    const char* name = luaL_checkstring(L, 3);
    size_t n = 0;
    const char* data = luaL_checklstring(L, 4, &n);
    bool ok;
    {
        ok = Host::Impl::of(L)->be.net_to_player(w, static_cast<uint32_t>(player), name, std::string(data, n));
    }
    lua_pushboolean(L, ok);
    return 1;
}
int l_net_send_all(lua_State* L) {
    const uintptr_t w = world_arg(L, 1);
    const char* name = luaL_checkstring(L, 2);
    size_t n = 0;
    const char* data = luaL_checklstring(L, 3, &n);
    uint32_t count;
    {
        count = Host::Impl::of(L)->be.net_to_players(w, name, std::string(data, n));
    }
    lua_pushinteger(L, count);
    return 1;
}
int l_net_peer(lua_State* L) {  // peer(world, player, name); peer(nil, 0, name): the server's
    const uintptr_t w = world_arg(L, 1);
    const lua_Integer player = luaL_optinteger(L, 2, 0);
    const char* name = luaL_checkstring(L, 3);
    lua_pushinteger(L, Host::Impl::of(L)->be.net_peer(w, static_cast<uint32_t>(player), name));
    return 1;
}

// ---- world and player data (lua.md "Saving data") ---------------------------------------------------------------------

int l_on_world_data(lua_State* L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    lua_createtable(L, 0, 2);
    lua_pushvalue(L, 1);
    lua_setfield(L, -2, "fn");
    lua_pushinteger(L, 0);  // the data generation it has seen: it gets the current text on the next server step
    lua_setfield(L, -2, "gen");
    add_to(L, kWorldData);
    return 0;
}
int l_save_world_data(lua_State* L) {
    size_t n = 0;
    const char* text = luaL_checklstring(L, 1, &n);
    bool ok;
    {
        ok = Host::Impl::of(L)->be.world_data_save(std::string(text, n));
    }
    lua_pushboolean(L, ok);
    return 1;
}
int l_player_data(lua_State* L) {
    const uint64_t account = check_account(L, 1, "emf.player_data");
    bool found = false;
    if (account != 0) {  // the all-zero account: nil
        std::string text;
        found = Host::Impl::of(L)->be.player_data(account, &text);
        if (found) lua_pushlstring(L, text.data(), text.size());
    }
    if (!found) lua_pushnil(L);
    return 1;
}
int l_save_player_data(lua_State* L) {
    const uint64_t account = check_account(L, 1, "emf.save_player_data");
    size_t n = 0;
    const char* text = luaL_checklstring(L, 2, &n);
    bool ok = false;
    if (account != 0) {
        ok = Host::Impl::of(L)->be.player_data_save(account, std::string(text, n));
    }
    lua_pushboolean(L, ok);
    return 1;
}

// ---- player events (1.20) ---------------------------------------------------------------------------------------------

int add_player_fn(lua_State* L, const char* list) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    lua_pushvalue(L, 1);
    add_to(L, list);
    lua_pushboolean(L, Host::Impl::of(L)->be.players_available());
    return 1;
}
int l_on_player_joined(lua_State* L) { return add_player_fn(L, kJoined); }
int l_on_player_left(lua_State* L) { return add_player_fn(L, kLeft); }
int l_on_player_died(lua_State* L) { return add_player_fn(L, kDied); }

// ---- hits (lua.md "Hits", "Fall, shroud, cold and drowning") ---------------------------------------------------------

constexpr const char* kKindNames[] = {"hit", "fall", "shroud", "cold", "drowning"};

int kind_bit(const char* name) {  // the mask bit of a kind name; "all": every kind; -1 unknown
    if (std::strcmp(name, "all") == 0) return 0x1F;
    for (int i = 0; i < 5; ++i)
        if (std::strcmp(name, kKindNames[i]) == 0) return 1 << i;
    return -1;
}

int l_on_hit(lua_State* L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    int mask = 1;  // without kinds: entity hits only
    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "kinds");
        if (lua_type(L, -1) == LUA_TSTRING) {
            mask = kind_bit(lua_tostring(L, -1));
            if (mask < 0) return luaL_error(L, "emf.on_hit: unknown kind '%s' (hit, fall, shroud, cold, drowning or all)", lua_tostring(L, -1));
        } else if (lua_istable(L, -1)) {
            const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -1));
            if (n == 0) return luaL_error(L, "emf.on_hit: kinds is a name or a list of at least one name");
            mask = 0;
            for (lua_Integer i = 1; i <= n; ++i) {
                lua_rawgeti(L, -1, i);
                const char* k = lua_tostring(L, -1);
                const int bit = k ? kind_bit(k) : -1;
                if (bit < 0) return luaL_error(L, "emf.on_hit: unknown kind '%s' (hit, fall, shroud, cold, drowning or all)", k ? k : "?");
                mask |= bit;
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            return luaL_error(L, "emf.on_hit: kinds is a name or a list of at least one name");
        }
        lua_pop(L, 1);
    }
    lua_createtable(L, 0, 2);
    lua_pushvalue(L, 1);
    lua_setfield(L, -2, "fn");
    lua_pushinteger(L, mask);
    lua_setfield(L, -2, "kinds");
    add_to(L, kHits);
    lua_pushboolean(L, Host::Impl::of(L)->be.hits_available());
    return 1;
}

void push_hit(lua_State* L, const Hit& h) {
    static const char* const kTypes[13] = {"cut", "pierce", "blunt", "fire", "ice", "shroud", "lightning", nullptr,
                                           "poison", "wood", "stone", "metal", "explosion"};
    static const char* const kAttacks[7] = {"melee", "ranged", "magic", "tool", "other", "aoe", "skillshot"};
    lua_createtable(L, 0, 32);
    set_int(L, "attacker", h.attacker);
    set_int(L, "source", h.source);
    set_int(L, "target", h.target);
    set_int(L, "part", h.part);
    set_int(L, "amount", h.amount);
    set_int(L, "stamina", h.stamina);
    set_bool(L, "blocked", (h.flags & 0x1u) != 0);
    set_bool(L, "parried", (h.flags & 0x2u) != 0);
    set_bool(L, "crit", (h.flags & 0x8u) != 0);
    set_bool(L, "backstab", (h.flags & 0x20u) != 0);
    set_bool(L, "weakspot", (h.flags & 0x40u) != 0);
    set_bool(L, "killed", (h.flags & 0x2000u) != 0);
    set_bool(L, "healing", (h.flags & 0x4000u) != 0);
    set_bool(L, "instant", (h.flags & 0x01000000u) != 0);
    set_bool(L, "from_mod", h.from_mod);
    lua_newtable(L);
    int n = 0;
    for (int b = 0; b < 13; ++b)
        if (kTypes[b] && (h.damage_types & (1u << b))) {
            lua_pushstring(L, kTypes[b]);
            lua_rawseti(L, -2, ++n);
        }
    lua_setfield(L, -2, "types");
    lua_newtable(L);
    n = 0;
    const char* first = nullptr;
    for (int b = 0; b < 7; ++b)
        if (h.attacks & (1u << b)) {
            if (!first) first = kAttacks[b];
            lua_pushstring(L, kAttacks[b]);
            lua_rawseti(L, -2, ++n);
        }
    lua_setfield(L, -2, "attacks");
    if (first) {
        lua_pushstring(L, first);
        lua_setfield(L, -2, "attack");
    }
    set_int(L, "weapon_item", h.weapon_item);
    set_int(L, "weapon_category", h.weapon_category);
    set_int(L, "program", h.program);
    set_int(L, "impact", h.impact);
    set_int(L, "reaction", h.reaction);
    // an entity hit: health_before always nil (fn runs after it landed)
    if (h.kind != 0 && h.health_before >= 0) set_int(L, "health_before", h.health_before);
    if (h.health_after >= 0) set_int(L, "health_after", h.health_after);
    lua_pushstring(L, h.kind < 5 ? kKindNames[h.kind] : "hit");
    lua_setfield(L, -2, "kind");
    lua_createtable(L, 0, 3);
    lua_pushnumber(L, h.position[0]);
    lua_setfield(L, -2, "x");
    lua_pushnumber(L, h.position[1]);
    lua_setfield(L, -2, "y");
    lua_pushnumber(L, h.position[2]);
    lua_setfield(L, -2, "z");
    lua_setfield(L, -2, "position");
}

// ---- chat (1.6) and keys (1.3) ----------------------------------------------------------------------------------------

int l_on_chat(lua_State* L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    lua_pushvalue(L, 1);
    add_to(L, kChat);
    lua_pushboolean(L, Host::Impl::of(L)->be.chat_available());  // false where players' chat is off
    return 1;
}

int l_on_key(lua_State* L) {  // on_key(key, fn [, "server"/"client"])
    const char* key = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    int kind = -1;  // the server world when this game hosts one, else the client world
    if (!lua_isnoneornil(L, 3)) {
        const char* k = luaL_checkstring(L, 3);
        if (std::strcmp(k, "server") == 0) kind = 0;
        else if (std::strcmp(k, "client") == 0) kind = 2;
        else return luaL_error(L, "the world kind is \"server\" or \"client\", not \"%s\"", k);
    }
    lua_createtable(L, 0, 4);
    lua_pushstring(L, key);
    lua_setfield(L, -2, "key");
    lua_pushvalue(L, 2);
    lua_setfield(L, -2, "fn");
    lua_pushinteger(L, kind);
    lua_setfield(L, -2, "kind");
    add_to(L, kKeys);
    return 0;
}

int l_key_down(lua_State* L) {
    const char* key = luaL_checkstring(L, 1);
    Host::Impl* I = Host::Impl::of(L);
    bool held = false;
    {
        const uint32_t code = I->key_of(key);
        held = code != 0 && I->be.key_held(code);
    }
    lua_pushboolean(L, held);
    return 1;
}

// ---- players' names (1.6, 1.22) ---------------------------------------------------------------------------------------

uintptr_t world_self(lua_State* L) {
    struct WorldUd { uintptr_t handle; };
    return static_cast<WorldUd*>(luaL_checkudata(L, 1, "fklua.world"))->handle;
}
int name_of(lua_State* L, bool character) {
    const uintptr_t w = world_self(L);
    const lua_Integer id = luaL_checkinteger(L, 2);
    bool found = false;
    {
        std::string n;
        Backend& be = Host::Impl::of(L)->be;
        found = character ? be.character_name(w, static_cast<uint32_t>(id), &n) : be.player_name(w, static_cast<uint32_t>(id), &n);
        if (found) lua_pushlstring(L, n.data(), n.size());
    }
    if (!found) lua_pushnil(L);
    return 1;
}
int w_name(lua_State* L) { return name_of(L, false); }
int w_character_name(lua_State* L) { return name_of(L, true); }

// ---- buffs (lua.md "Buffs", 1.24) --------------------------------------------------------------------------------------

constexpr const char* kSlots[5] = {"food", "buff", "debuff", "rested", "terrain"};

void push_buff_type(lua_State* L, const BuffType& t) {
    lua_createtable(L, 0, 10);
    set_int(L, "id", t.id);
    lua_pushstring(L, t.slot < 5 ? kSlots[t.slot] : "buff");
    lua_setfield(L, -2, "slot");
    if (t.has_text) {
        set_str(L, "name", t.name);
        set_str(L, "description", t.description);
    }
    set_bool(L, "hidden", (t.flags & 0x01u) != 0);
    set_bool(L, "saved", (t.flags & 0x02u) != 0);
    set_bool(L, "ends_on_death", (t.flags & 0x04u) != 0);
    lua_pushnumber(L, static_cast<double>(t.default_ns) / 1e9);
    lua_setfield(L, -2, "seconds");
    lua_pushstring(L, t.apply == 0 ? "once" : t.apply == 1 ? "reset" : "replace");
    lua_setfield(L, -2, "apply");
    set_int(L, "follow_up", t.follow_up);
}

int slot_arg(lua_State* L, int idx) {  // -1: every slot
    if (lua_isnoneornil(L, idx)) return -1;
    const char* s = luaL_checkstring(L, idx);
    for (int i = 0; i < 5; ++i)
        if (std::strcmp(s, kSlots[i]) == 0) return i;
    return luaL_error(L, "the slot is \"food\", \"buff\", \"debuff\", \"rested\" or \"terrain\", not \"%s\"", s);
}

int l_buff_types(lua_State* L) {  // buff_types(world [, slot])
    const uintptr_t w = world_arg(L, 1);
    const int slot = slot_arg(L, 2);
    {
        std::vector<BuffType> all;
        Host::Impl::of(L)->be.buff_types(w, &all);
        lua_createtable(L, static_cast<int>(all.size()), 0);
        lua_Integer n = 0;
        for (const BuffType& t : all) {
            if (slot >= 0 && t.slot != slot) continue;
            push_buff_type(L, t);
            lua_rawseti(L, -2, ++n);
        }
    }
    return 1;
}
int l_buff_type(lua_State* L) {  // buff_type(world, id): a type table or nil
    const uintptr_t w = world_arg(L, 1);
    const lua_Integer id = luaL_checkinteger(L, 2);
    bool found = false;
    {
        BuffType t;
        found = Host::Impl::of(L)->be.buff_type(w, static_cast<uint32_t>(id), &t);
        if (found) push_buff_type(L, t);
    }
    if (!found) lua_pushnil(L);
    return 1;
}
int l_buffs(lua_State* L) {  // buffs(world, entity): the active buffs, in slot order
    const uintptr_t w = world_arg(L, 1);
    const lua_Integer e = luaL_checkinteger(L, 2);
    {
        std::vector<Buff> list;
        Host::Impl::of(L)->be.buffs(w, static_cast<uint32_t>(e), &list);
        lua_createtable(L, static_cast<int>(list.size()), 0);
        lua_Integer n = 0;
        for (const Buff& b : list) {
            lua_createtable(L, 0, 8);
            set_int(L, "type", b.type);
            if (b.has_name) set_str(L, "name", b.name);
            lua_pushstring(L, b.slot < 5 ? kSlots[b.slot] : "buff");
            lua_setfield(L, -2, "slot");
            set_int(L, "entity", b.entity);
            set_int(L, "level", b.level);
            if (b.total_ns >= 0) {
                lua_pushnumber(L, static_cast<double>(b.total_ns) / 1e9);
                lua_setfield(L, -2, "seconds");
            }
            if (b.remaining_ns >= 0) {
                lua_pushnumber(L, static_cast<double>(b.remaining_ns) / 1e9);
                lua_setfield(L, -2, "seconds_left");
            }
            set_bool(L, "cleansed", b.cleansed);
            lua_rawseti(L, -2, ++n);
        }
    }
    return 1;
}

}  // namespace

void open_world_game(lua_State* L) {
    const luaL_Reg fns[] = {{"name", w_name}, {"character_name", w_character_name}, {nullptr, nullptr}};
    luaL_setfuncs(L, fns, 0);
}

uint32_t Host::Impl::key_of(const std::string& name) {
    if (key_settings.count(name)) {  // one of the mod's keybind settings: the player's choice, as it is now
        std::string text;
        if (!be.setting_text(name, &text) || text.empty()) return 0;  // "" = no key
        return be.key_code(text);
    }
    return be.key_code(name);
}

void Host::Impl::keys_step(uintptr_t world, int kind) {
    lua_getfield(L, LUA_REGISTRYINDEX, kKeys);
    const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -1));
    if (n == 0) {
        lua_pop(L, 1);
        return;
    }
    const int auto_kind = be.hosts_server() ? 0 : 2;
    for (lua_Integer i = 1; i <= n; ++i) {
        lua_rawgeti(L, -1, i);
        lua_getfield(L, -1, "kind");
        int want = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        if (want < 0) want = auto_kind;
        if (want == kind) {
            lua_getfield(L, -1, "key");
            bool held = false;
            {
                const std::string key = lua_tostring(L, -1) ? lua_tostring(L, -1) : "";
                const uint32_t code = key_of(key);
                held = code != 0 && be.key_held(code);
            }
            lua_pop(L, 1);
            lua_getfield(L, -1, "down");
            const bool was = lua_toboolean(L, -1) != 0;
            lua_pop(L, 1);
            lua_pushboolean(L, held);
            lua_setfield(L, -2, "down");
            if (held && !was) {  // once per press
                lua_getfield(L, -1, "fn");
                push_world(L, world);
                call(1, "on_key");
            }
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

void Host::chat(uintptr_t world, uint64_t account, uint32_t entity, const std::string& text) {
    Impl& I = *impl_;
    if (!I.ok) return;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    WorldScope scope(I, world);
    lua_State* L = I.L;
    lua_getfield(L, LUA_REGISTRYINDEX, kChat);
    const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -1));
    for (lua_Integer i = 1; i <= n; ++i) {  // fn(world, account, entity, text)
        lua_rawgeti(L, -1, i);
        push_world(L, world);
        const std::string a = account_text(account);
        lua_pushlstring(L, a.data(), a.size());
        lua_pushinteger(L, entity);
        lua_pushlstring(L, text.data(), text.size());
        I.call(4, "on_chat");
    }
    lua_pop(L, 1);
}

std::string account_text(uint64_t account) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "0x%016llx", static_cast<unsigned long long>(account));
    return buf;
}

void open_game(lua_State* L) {  // emf is on the top of the stack
    for (const char* list : {kCommands, kNet, kWorldData, kJoined, kLeft, kDied, kHits, kChat, kKeys}) {
        lua_newtable(L);
        lua_setfield(L, LUA_REGISTRYINDEX, list);
    }
    const luaL_Reg fns[] = {{"session", l_session},
                            {"session_token", l_session_token},
                            {"local_player", l_local_player},
                            {"request_save", l_request_save},
                            {"command", l_command},
                            {"sender", l_sender},
                            {"reply", l_reply},
                            {"on_world_data", l_on_world_data},
                            {"save_world_data", l_save_world_data},
                            {"player_data", l_player_data},
                            {"save_player_data", l_save_player_data},
                            {"on_player_joined", l_on_player_joined},
                            {"on_player_left", l_on_player_left},
                            {"on_player_died", l_on_player_died},
                            {"on_hit", l_on_hit},
                            {"on_chat", l_on_chat},
                            {"on_key", l_on_key},
                            {"key_down", l_key_down},
                            {"buff_types", l_buff_types},
                            {"buff_type", l_buff_type},
                            {"buffs", l_buffs},
                            {nullptr, nullptr}};
    luaL_setfuncs(L, fns, 0);
    const luaL_Reg net[] = {{"channel", l_net_channel},
                            {"send", l_net_send},
                            {"send_to", l_net_send_to},
                            {"send_all", l_net_send_all},
                            {"peer", l_net_peer},
                            {nullptr, nullptr}};
    lua_newtable(L);
    luaL_setfuncs(L, net, 0);
    lua_setfield(L, -2, "net");
}

void Host::Impl::world_data_step(uintptr_t world) {
    {
        std::string text;
        if (be.world_data_poll(&text)) {  // a world loaded: its data (every fn gets it once)
            data_text = std::move(text);
            data_loaded = true;
            ++data_gen;
        }
    }
    if (!data_loaded) return;
    lua_getfield(L, LUA_REGISTRYINDEX, kWorldData);
    const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -1));
    for (lua_Integer i = 1; i <= n; ++i) {
        lua_rawgeti(L, -1, i);
        lua_getfield(L, -1, "gen");
        const lua_Integer seen = lua_tointeger(L, -1);
        lua_pop(L, 1);
        if (seen < static_cast<lua_Integer>(data_gen)) {
            lua_pushinteger(L, static_cast<lua_Integer>(data_gen));
            lua_setfield(L, -2, "gen");
            lua_getfield(L, -1, "fn");
            push_world(L, world);
            lua_pushlstring(L, data_text.data(), data_text.size());
            call(2, "on_world_data");
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

void Host::command(int id, uintptr_t world, const std::vector<std::string>& args, const CommandSender& who) {
    Impl& I = *impl_;
    if (!I.ok) return;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    WorldScope scope(I, world);
    lua_State* L = I.L;
    lua_getfield(L, LUA_REGISTRYINDEX, kCommands);
    lua_rawgeti(L, -1, id);
    lua_remove(L, -2);
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        return;
    }
    push_world(L, world);
    lua_createtable(L, static_cast<int>(args.size()), 0);
    for (size_t i = 0; i < args.size(); ++i) {
        lua_pushlstring(L, args[i].data(), args[i].size());
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    const CommandSender* before = I.sender;
    I.sender = &who;
    I.call(2, "command");
    I.sender = before;
}

void Host::net_message(const std::string& channel, bool server_side, uintptr_t world, const NetFrom& from, const std::string& data) {
    Impl& I = *impl_;
    if (!I.ok) return;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    WorldScope scope(I, world);
    lua_State* L = I.L;
    lua_getfield(L, LUA_REGISTRYINDEX, kNet);
    lua_getfield(L, -1, channel.c_str());
    if (!lua_istable(L, -1)) {
        lua_pop(L, 2);
        return;
    }
    lua_getfield(L, -1, server_side ? "on_server" : "on_player");
    lua_replace(L, -3);
    lua_pop(L, 1);
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        return;
    }
    push_world(L, world);
    lua_createtable(L, 0, 5);
    set_int(L, "player", from.player);
    set_str(L, "account", account_text(from.account));
    set_bool(L, "admin", from.admin);
    set_bool(L, "is_local", from.local);
    set_int(L, "version", from.version);
    lua_pushlstring(L, data.data(), data.size());
    const std::string what = "emf.net " + channel;
    I.call(3, what.c_str());
}

void Host::player_event(uintptr_t world, const PlayerEvent& e) {
    Impl& I = *impl_;
    if (!I.ok) return;
    const char* list = e.kind == PlayerEvent::Joined ? kJoined : e.kind == PlayerEvent::Left ? kLeft : e.kind == PlayerEvent::Died ? kDied : nullptr;
    if (!list) return;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    WorldScope scope(I, world);
    // world:account (fk_lua_data.cpp): the player entities' accounts, from these events, per session
    if (I.accounts_session != I.be.session()) {
        I.accounts.clear();
        I.accounts_session = I.be.session();
    }
    if (e.kind == PlayerEvent::Joined) I.accounts[e.player] = e.account;
    else if (e.kind == PlayerEvent::Left) I.accounts.erase(e.player);
    lua_State* L = I.L;
    lua_getfield(L, LUA_REGISTRYINDEX, list);
    const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -1));
    for (lua_Integer i = 1; i <= n; ++i) {
        lua_rawgeti(L, -1, i);
        push_world(L, world);
        lua_createtable(L, 0, 5);  // p = {player, account, name, host, killer}
        set_int(L, "player", e.player);
        set_str(L, "account", account_text(e.account));
        set_str(L, "name", e.name);
        set_bool(L, "host", e.host);
        if (e.kind == PlayerEvent::Died) set_int(L, "killer", e.killer);
        I.call(2, e.kind == PlayerEvent::Joined ? "on_player_joined" : e.kind == PlayerEvent::Left ? "on_player_left" : "on_player_died");
    }
    lua_pop(L, 1);
}

void Host::hit(uintptr_t world, const Hit& h) {
    Impl& I = *impl_;
    if (!I.ok) return;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    WorldScope scope(I, world);
    lua_State* L = I.L;
    const lua_Integer bit = lua_Integer{1} << (h.kind < 5 ? h.kind : 0);
    lua_getfield(L, LUA_REGISTRYINDEX, kHits);
    const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -1));
    for (lua_Integer i = 1; i <= n; ++i) {
        lua_rawgeti(L, -1, i);
        lua_getfield(L, -1, "kinds");
        const lua_Integer mask = lua_tointeger(L, -1);
        lua_pop(L, 1);
        if (mask & bit) {
            lua_getfield(L, -1, "fn");
            push_world(L, world);
            push_hit(L, h);  // a table of its own for each fn
            I.call(2, "on_hit");
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

}  // namespace fklua
