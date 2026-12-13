// fk_lua_world.cpp (2026-12-02, EMF replacement phase 2 step 6): the emf calls that look up items and change the world,
// as EMF 0.6.19's docs/modding/lua.md gives them (texts from its lua.dll), each through the Backend (EMF's native
// functions for now):
//   emf.item(name) / emf.item_info(id) / emf.item_name(item [, "game"]) / emf.language()
//   emf.spawn(world, guid, x, y, z [, components] [, {yaw = degrees}]) / emf.destroy(world, id)
//   emf.give(world, player, item, count) / emf.put(world, entity, item, count [, fn] [, {level, rarity}])
//   emf.take(world, entity, item, count [, fn] [, {slot, exact}])
//   emf.tell(world, id, text [, {system = true}]) / emf.time_of_day([world])
//   emf.attribute_add(world, id, attr, delta) / emf.damage(world, attacker, target, amount)
//   emf.hit_rule{...} / emf.hit_rule_remove(id): entity hits through FlameKit's own hook (core_hits.cpp)
// First live test (2026-12-02 14:43-14:47): without these the Auto Junk List showed nothing (no item names) and junk
// was never taken out, and companions were not spawned.
#include <cmath>
#include <cstring>

#include "fk_lua_internal.hpp"

namespace fklua {

// (declared in fk_lua_internal.hpp: also emf.spawn's GUID fields, fk_lua_data.cpp) "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" -> 16 bytes in the game's (Windows) layout: the first three groups reversed
bool parse_guid(const char* s, size_t n, uint8_t out[16]) {
    if (n != 36 || s[8] != '-' || s[13] != '-' || s[18] != '-' || s[23] != '-') return false;
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    uint8_t b[16];
    size_t k = 0;
    for (size_t i = 0; i < n; ++i) {
        if (s[i] == '-') {
            if (i != 8 && i != 13 && i != 18 && i != 23) return false;
            continue;
        }
        const int hi = hex(s[i]), lo = i + 1 < n ? hex(s[i + 1]) : -1;
        if (hi < 0 || lo < 0 || k >= 16) return false;
        b[k++] = static_cast<uint8_t>(hi * 16 + lo);
        ++i;
    }
    if (k != 16) return false;
    const int groups[3][2] = {{0, 4}, {4, 6}, {6, 8}};
    for (const auto& g : groups)
        for (int a = g[0], z = g[1] - 1; a < z; ++a, --z) std::swap(b[a], b[z]);
    std::memcpy(out, b, 16);
    return true;
}

namespace {

Host::Impl* impl(lua_State* L) { return Host::Impl::of(L); }

std::string guid_text(const uint8_t g[16]) {  // the inverse of parse_guid
    uint8_t b[16];
    std::memcpy(b, g, 16);
    const int groups[3][2] = {{0, 4}, {4, 6}, {6, 8}};
    for (const auto& gr : groups)
        for (int a = gr[0], z = gr[1] - 1; a < z; ++a, --z) std::swap(b[a], b[z]);
    static const char* hex = "0123456789abcdef";
    std::string s;
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) s += '-';
        s += hex[b[i] >> 4];
        s += hex[b[i] & 15];
    }
    return s;
}

uint32_t check_entity(lua_State* L, int idx) {
    const lua_Integer v = luaL_checkinteger(L, idx);
    if (v < 0 || v > 0xffffffffll) luaL_argerror(L, idx, "not an entity id");
    return static_cast<uint32_t>(v);
}
double check_metres(lua_State* L, int idx) {
    const double v = luaL_checknumber(L, idx);
    if (!std::isfinite(v)) luaL_argerror(L, idx, "not a number");
    return v;
}

// an item argument: an id (a number) or a debug name (looked up in `world`); "no item named X" for an unknown name
uint32_t check_item(lua_State* L, int idx, uintptr_t world) {
    if (lua_type(L, idx) == LUA_TNUMBER) {
        const lua_Integer v = luaL_checkinteger(L, idx);
        return static_cast<uint32_t>(v);
    }
    const char* name = luaL_checkstring(L, idx);
    const uint32_t id = impl(L)->be.find_item(world, name);
    if (!id) luaL_error(L, "no item named %s", name);
    return id;
}
uint32_t check_count(lua_State* L, int idx) {
    const lua_Integer n = luaL_checkinteger(L, idx);
    if (n < 1 || n > 65535) luaL_error(L, "the count is 1-65535");
    return static_cast<uint32_t>(n);
}

// ---- items (lua.md: "inside callbacks only (they need a world)") ----
int l_item(lua_State* L) {  // item(name): its id, or nil
    const char* name = luaL_checkstring(L, 1);
    const uintptr_t w = need_world(L, "emf.item");
    const uint32_t id = impl(L)->be.find_item(w, name);
    if (id) lua_pushinteger(L, id);
    else lua_pushnil(L);
    return 1;
}
int l_item_info(lua_State* L) {  // item_info(id): {id, name, max_stack, guid}, or nil
    const lua_Integer id = luaL_checkinteger(L, 1);
    const uintptr_t w = need_world(L, "emf.item_info");
    ItemInfo info;
    if (!impl(L)->be.item_info(w, static_cast<uint32_t>(id), &info)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 4);
    lua_pushinteger(L, info.id ? info.id : static_cast<uint32_t>(id));
    lua_setfield(L, -2, "id");
    lua_pushlstring(L, info.name.data(), info.name.size());
    lua_setfield(L, -2, "name");
    lua_pushinteger(L, info.max_stack);
    lua_setfield(L, -2, "max_stack");
    const std::string g = guid_text(info.guid);
    lua_pushlstring(L, g.data(), g.size());
    lua_setfield(L, -2, "guid");
    return 1;
}
int l_item_name(lua_State* L) {  // item_name(item [, "game"]): name, true / debug_name, false / nil, false
    bool game = false;
    if (!lua_isnoneornil(L, 2)) {
        const char* opt = lua_tostring(L, 2);
        if (!opt || std::strcmp(opt, "game") != 0) return luaL_error(L, "emf.item_name: the second argument is \"game\" or nothing");
        game = true;
    }
    const uintptr_t w = need_world(L, "emf.item_name");
    Host::Impl* I = impl(L);
    uint32_t id = 0;
    if (lua_type(L, 1) == LUA_TNUMBER) id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    else id = I->be.find_item(w, luaL_checkstring(L, 1));
    ItemInfo info;
    if (!id || !I->be.item_info(w, id, &info)) {
        lua_pushnil(L);
        lua_pushboolean(L, 0);
        return 2;
    }
    std::string name;
    if (I->be.item_name(w, id, game, &name) && !name.empty()) {
        lua_pushlstring(L, name.data(), name.size());
        lua_pushboolean(L, 1);
    } else {
        lua_pushlstring(L, info.name.data(), info.name.size());
        lua_pushboolean(L, 0);
    }
    return 2;
}
int l_materials_on_hand(lua_State* L) {  // (0.15.637) materials_on_hand(): the build menu's FlameKit blocks, or nil
    const std::string line = impl(L)->be.materials_on_hand();
    if (line.empty()) lua_pushnil(L);
    else lua_pushlstring(L, line.data(), line.size());
    return 1;
}
int l_language(lua_State* L) {  // language(): "en_us", ... or nil
    const std::string code = impl(L)->be.language();
    if (code.empty()) lua_pushnil(L);
    else lua_pushlstring(L, code.data(), code.size());
    return 1;
}

// ---- spawn, destroy ----
int l_spawn(lua_State* L) {  // spawn(world, guid, x, y, z [, components] [, {yaw = degrees}]): the id, or nil
    const uintptr_t w = opt_world(L, 1);
    if (!w) luaL_checkudata(L, 1, "fklua.world");
    size_t gl = 0;
    const char* gs = luaL_checklstring(L, 2, &gl);
    uint8_t guid[16];
    if (!parse_guid(gs, gl, guid)) return luaL_error(L, "%s is not a GUID (xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx)", gs);
    const double x = check_metres(L, 3), y = check_metres(L, 4), z = check_metres(L, 5);
    std::vector<SpawnPart> parts;
    int opts = 0;
    if (lua_istable(L, 6)) {
        // the 6th is the components, unless it is the options table ({yaw = ...}) given alone
        lua_getfield(L, 6, "yaw");
        const bool is_opts = !lua_isnil(L, -1) && lua_isnoneornil(L, 7);
        lua_pop(L, 1);
        if (is_opts) opts = 6;
        else spawn_parts(L, 6, &parts);
    }
    if (lua_istable(L, 7)) opts = 7;
    Host::Impl* I = impl(L);
    if (opts) {
        lua_getfield(L, opts, "yaw");
        if (!lua_isnil(L, -1))  // EMF API v47; this host is on EMF's v32 table: spawned unturned, as by an older core
            note_missing(I, "emf.spawn: {yaw = ...} is not used yet in FlameKit's Lua host (spawned unturned, as an older EMF core does)");
        lua_pop(L, 1);
    }
    const uint32_t id = I->be.spawn(w, guid, x, y, z, parts);
    if (id) lua_pushinteger(L, id);
    else lua_pushnil(L);
    return 1;
}
int l_destroy(lua_State* L) {  // destroy(world, id): true / false
    const uintptr_t w = opt_world(L, 1);
    if (!w) luaL_checkudata(L, 1, "fklua.world");
    lua_pushboolean(L, impl(L)->be.destroy(w, check_entity(L, 2)));
    return 1;
}

// ---- give, put, take ----
int l_give(lua_State* L) {  // give(world, player, item, count): the pickup's id, or nil
    const uintptr_t w = opt_world(L, 1);
    if (!w) luaL_checkudata(L, 1, "fklua.world");
    const uint32_t player = check_entity(L, 2);
    const uint32_t item = check_item(L, 3, w);
    const uint32_t count = check_count(L, 4);
    const uint32_t id = impl(L)->be.give(w, player, item, count);
    if (id) lua_pushinteger(L, id);
    else lua_pushnil(L);
    return 1;
}

int rarity_of(lua_State* L, int idx) {  // 0-4 or a name; lua.dll's texts
    if (lua_type(L, idx) == LUA_TSTRING) {
        static const char* const names[] = {"common", "uncommon", "rare", "epic", "legendary"};
        const char* s = lua_tostring(L, idx);
        for (int i = 0; i < 5; ++i)
            if (std::strcmp(s, names[i]) == 0) return i;
        return luaL_error(L, "rarity \"%s\" is not common, uncommon, rare, epic or legendary (or 0-4)", s);
    }
    const lua_Integer r = luaL_checkinteger(L, idx);
    if (r < 0 || r > 4) return luaL_error(L, "rarity %d is not 0-4 (common .. legendary)", static_cast<int>(r));
    return static_cast<int>(r);
}

// put / take: (world, entity, item, count [, fn] [, opts]) with fn and opts in either order
int items_call(lua_State* L, bool take) {
    const uintptr_t w = opt_world(L, 1);
    if (!w) luaL_checkudata(L, 1, "fklua.world");
    ItemsRequest r;
    r.entity = check_entity(L, 2);
    r.item = check_item(L, 3, w);
    r.count = check_count(L, 4);
    int fn = 0, opts = 0;
    for (int i = 5; i <= 6; ++i) {
        if (lua_isfunction(L, i) && !fn) fn = i;
        else if (lua_istable(L, i) && !opts) opts = i;
        else if (!lua_isnoneornil(L, i)) luaL_argerror(L, i, "a function or an options table");
    }
    if (opts && !take) {
        lua_getfield(L, opts, "level");
        if (!lua_isnil(L, -1)) {
            const lua_Integer lv = luaL_checkinteger(L, -1);
            if (lv < 0 || lv > 1000) return luaL_error(L, "level %d is not 0-1000", static_cast<int>(lv));
            r.level = static_cast<uint32_t>(lv);
        }
        lua_pop(L, 1);
        lua_getfield(L, opts, "rarity");
        if (!lua_isnil(L, -1)) r.rarity = rarity_of(L, lua_gettop(L));
        lua_pop(L, 1);
    }
    if (opts && take) {
        lua_getfield(L, opts, "slot");
        if (!lua_isnil(L, -1)) r.slot = static_cast<uint64_t>(luaL_checkinteger(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, opts, "exact");
        r.exact = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        if (r.exact && !r.slot) return luaL_error(L, "exact = true needs a slot");
    }
    Host::Impl* I = impl(L);
    const uint64_t token = ++I->next_token;
    Host::Impl::Pending p;
    p.take = take;
    p.entity = r.entity;
    p.item = r.item;
    p.count = r.count;
    p.session = I->be.session();
    if (fn) {
        lua_pushvalue(L, fn);
        p.fn = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    I->pending[token] = p;
    const bool ok = take ? I->be.items_take(w, r, token) : I->be.items_put(w, r, token);
    if (!ok) {  // refused (EMF logged why): no answer comes
        const auto it = I->pending.find(token);
        if (it != I->pending.end()) {
            if (it->second.fn != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, it->second.fn);
            I->pending.erase(it);
        }
    }
    lua_pushboolean(L, ok);
    return 1;
}
int l_put(lua_State* L) { return items_call(L, false); }

// teleport(world, id, x, y, z [, opts] [, fn]) (lua.md 1.7): true when queued, false when refused (the log says why)
int l_teleport(lua_State* L) {
    const uintptr_t w = opt_world(L, 1);
    if (!w) luaL_checkudata(L, 1, "fklua.world");
    TeleportRequest r;
    r.entity = check_entity(L, 2);
    const bool nils = lua_isnoneornil(L, 3) && lua_isnoneornil(L, 4) && lua_isnoneornil(L, 5);
    if (!nils) {
        r.x = luaL_checknumber(L, 3);
        r.y = luaL_checknumber(L, 4);
        r.z = luaL_checknumber(L, 5);
        r.has_pos = true;
    }
    int fn = 0;
    if (lua_istable(L, 6)) {
        lua_pushnil(L);
        while (lua_next(L, 6)) {
            const char* k = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "?";
            if (std::strcmp(k, "ground") == 0) r.ground = lua_toboolean(L, -1) != 0;
            else if (std::strcmp(k, "yaw") == 0) { r.yaw = luaL_checknumber(L, -1); r.has_yaw = true; }
            else if (std::strcmp(k, "spawn_point") == 0) r.spawn_point = check_entity(L, lua_gettop(L));
            else if (std::strcmp(k, "checkpoint") == 0 || std::strcmp(k, "ready") == 0) {
                if (lua_toboolean(L, -1))
                    note_missing(impl(L), std::string("emf.teleport: ") + k + " = true is not in FlameKit yet (the teleport is made without it)");
            } else {
                return luaL_error(L, "emf.teleport: unknown option '%s' (ground, yaw, spawn_point, checkpoint, ready)", k);
            }
            lua_pop(L, 1);
        }
        if (lua_isfunction(L, 7)) fn = 7;
    } else if (lua_isfunction(L, 6)) {
        fn = 6;
    } else if (!lua_isnoneornil(L, 6)) {
        return luaL_argerror(L, 6, "options table or function");
    }
    if (!r.has_pos && !r.spawn_point) return luaL_error(L, "emf.teleport: x, y, z (or opts.spawn_point)");
    Host::Impl* I = impl(L);
    const uint64_t token = ++I->next_token;
    std::string why;
    const bool ok = I->be.teleport(w, r, token, &why);
    if (!ok) {
        char line[300];
        std::snprintf(line, sizeof line, "emf.teleport of %u refused: %s", r.entity, why.c_str());
        I->log(line);
    } else {
        Host::Impl::TeleportWait t;
        t.session = I->be.session();
        if (fn) {
            lua_pushvalue(L, fn);
            t.fn = luaL_ref(L, LUA_REGISTRYINDEX);
        }
        I->teleports[token] = t;
    }
    lua_pushboolean(L, ok);
    return 1;
}
int l_take(lua_State* L) { return items_call(L, true); }

// ---- chat, time ----
int l_tell(lua_State* L) {  // tell(world, id, text [, {system = true}]): true when queued
    const uintptr_t w = opt_world(L, 1);
    if (!w) luaL_checkudata(L, 1, "fklua.world");
    const uint32_t id = check_entity(L, 2);
    size_t n = 0;
    const char* text = luaL_checklstring(L, 3, &n);
    bool system = false;
    if (lua_istable(L, 4)) {
        lua_getfield(L, 4, "system");
        system = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
    }
    lua_pushboolean(L, impl(L)->be.tell(w, id, std::string(text, n), system));
    return 1;
}
int l_time_of_day(lua_State* L) {  // time_of_day([world]): hours (19.5 = 19:30), or nil
    uintptr_t w = opt_world(L, 1);
    if (!w) w = need_world(L, "emf.time_of_day");
    double h = 0;
    if (impl(L)->be.time_of_day(w, &h)) lua_pushnumber(L, h);
    else lua_pushnil(L);
    return 1;
}

// ---- attributes, damage, hit rules ----
int l_attribute_add(lua_State* L) {  // attribute_add(world, id, attr, delta): true / false
    const uintptr_t w = opt_world(L, 1);
    if (!w) luaL_checkudata(L, 1, "fklua.world");
    const uint32_t id = check_entity(L, 2);
    uint32_t attr = 0;
    if (lua_type(L, 3) == LUA_TSTRING) {
        struct A { const char* name; uint32_t id; };
        static const A kIds[] = {{"health", 0x8EB84995u}, {"max_health", 0xDC8358BEu}, {"stamina", 0x04B6AA8Bu},
                                 {"max_stamina", 0xF443C410u}, {"mana", 0x6AA2574Eu}, {"max_mana", 0x17536777u}};
        static const char* const kKnown[] = {"xp_pending", "xp", "xp_required", "level"};
        const char* s = lua_tostring(L, 3);
        for (const A& a : kIds)
            if (std::strcmp(a.name, s) == 0) attr = a.id;
        bool known = attr != 0;
        for (const char* k : kKnown) known = known || std::strcmp(k, s) == 0;
        if (!known)
            return luaL_error(L, "unknown attribute '%s' (health, max_health, stamina, max_stamina, mana, max_mana, xp_pending, xp, "
                                 "xp_required, level, or an attribute id)", s);
        if (!attr) {
            note_missing(impl(L), std::string("emf.attribute_add: '") + s + "' is not in FlameKit's Lua host yet (false)");
            lua_pushboolean(L, 0);
            return 1;
        }
    } else {
        attr = static_cast<uint32_t>(luaL_checkinteger(L, 3));
    }
    const lua_Integer d = luaL_checkinteger(L, 4);
    if (d < INT32_MIN || d > INT32_MAX) return luaL_argerror(L, 4, "out of range");
    lua_pushboolean(L, impl(L)->be.attribute_add(w, id, attr, static_cast<int32_t>(d)));
    return 1;
}
int l_damage(lua_State* L) {  // damage(world, attacker, target, amount): true / false
    const uintptr_t w = opt_world(L, 1);
    if (!w) luaL_checkudata(L, 1, "fklua.world");
    const uint32_t a = check_entity(L, 2), t = check_entity(L, 3);
    const lua_Integer n = luaL_checkinteger(L, 4);
    if (n < 0 || n > INT32_MAX) return luaL_argerror(L, 4, "out of range");
    lua_pushboolean(L, impl(L)->be.damage(w, a, t, static_cast<int32_t>(n)));
    return 1;
}
// who a rule is from / for: an entity id, "players", "creatures" or "objects" (lua.dll's texts)
void rule_who(lua_State* L, int idx, const char* key, int* who, uint32_t* id) {
    if (lua_type(L, idx) == LUA_TNUMBER) {
        if (!lua_isinteger(L, idx) || lua_tointeger(L, idx) <= 0 || lua_tointeger(L, idx) > 0xffffffffll)
            luaL_error(L, "emf.hit_rule: %s = %s is not an entity id", key, lua_tostring(L, idx));
        *who = 1;
        *id = static_cast<uint32_t>(lua_tointeger(L, idx));
        return;
    }
    if (lua_type(L, idx) == LUA_TSTRING) {
        const char* v = lua_tostring(L, idx);
        if (std::strcmp(v, "players") == 0) *who = 2;
        else if (std::strcmp(v, "creatures") == 0) *who = 3;
        else if (std::strcmp(v, "objects") == 0) *who = 4;
        else luaL_error(L, "emf.hit_rule: %s = '%s': use an entity id, 'players', 'creatures' or 'objects'", key, v);
        return;
    }
    luaL_error(L, "emf.hit_rule: %s must be an entity id or 'players', 'creatures' or 'objects'", key);
}
// a name or a list of names into bits (names[i] = bit i; "" = no bit)
uint32_t rule_names(lua_State* L, int idx, const char* key, const char* const* names, int n) {
    auto one = [&](const char* v) -> uint32_t {
        for (int i = 0; i < n; ++i)
            if (names[i][0] && std::strcmp(names[i], v) == 0) return 1u << i;
        return static_cast<uint32_t>(luaL_error(L, "emf.hit_rule: %s has no '%s'", key, v));
    };
    if (lua_type(L, idx) == LUA_TSTRING) return one(lua_tostring(L, idx));
    if (!lua_istable(L, idx)) return static_cast<uint32_t>(luaL_error(L, "emf.hit_rule: %s takes a name or a list of names", key));
    uint32_t bits = 0;
    const lua_Integer len = static_cast<lua_Integer>(lua_rawlen(L, idx));
    if (len == 0) luaL_error(L, "emf.hit_rule: %s takes a list of names", key);
    for (lua_Integer i = 1; i <= len; ++i) {
        lua_rawgeti(L, idx, i);
        if (lua_type(L, -1) != LUA_TSTRING) luaL_error(L, "emf.hit_rule: %s takes names", key);
        bits |= one(lua_tostring(L, -1));
        lua_pop(L, 1);
    }
    return bits;
}
int l_hit_rule(lua_State* L) {  // hit_rule{...}: its id, or nil when refused (the log says why)
    luaL_checktype(L, 1, LUA_TTABLE);
    HitRule r;
    static const char* const kTypes[] = {"cut", "pierce", "blunt", "fire", "ice", "shroud", "lightning", "", "poison", "wood", "stone", "metal", "explosion"};
    static const char* const kAttacks[] = {"melee", "ranged", "magic", "tool", "other", "aoe", "skillshot"};
    static const char* const kKinds[] = {"hit", "fall", "shroud", "cold", "drowning"};
    uint32_t kinds = 1;  // without kinds: entity hits only
    lua_pushnil(L);
    while (lua_next(L, 1)) {
        const int v = lua_gettop(L);
        const char* k = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "?";
        auto flag = [&]() { return lua_toboolean(L, v) != 0; };
        if (std::strcmp(k, "from") == 0) rule_who(L, v, "from", &r.from, &r.from_id);
        else if (std::strcmp(k, "to") == 0) rule_who(L, v, "to", &r.to, &r.to_id);
        else if (std::strcmp(k, "crit") == 0) r.crit = flag();
        else if (std::strcmp(k, "backstab") == 0) r.backstab = flag();
        else if (std::strcmp(k, "weakspot") == 0) r.weakspot = flag();
        else if (std::strcmp(k, "healing") == 0) r.healing = flag();
        else if (std::strcmp(k, "cancel") == 0) r.cancel = flag();
        else if (std::strcmp(k, "types") == 0) r.types = static_cast<uint16_t>(rule_names(L, v, "types", kTypes, 13));
        else if (std::strcmp(k, "attack") == 0) r.attacks = static_cast<uint8_t>(rule_names(L, v, "attack", kAttacks, 7));
        else if (std::strcmp(k, "kinds") == 0) {
            if (lua_type(L, v) == LUA_TSTRING && std::strcmp(lua_tostring(L, v), "all") == 0) kinds = 0x1f;
            else kinds = rule_names(L, v, "kinds", kKinds, 5);
        } else if (std::strcmp(k, "scale") == 0) {
            r.scale = luaL_checknumber(L, v);
            if (!std::isfinite(r.scale) || r.scale < 0) return luaL_error(L, "emf.hit_rule: scale must be 0 or more");
        } else if (std::strcmp(k, "add") == 0) {
            r.add = luaL_checkinteger(L, v);
            if (r.add < INT32_MIN || r.add > INT32_MAX) return luaL_error(L, "emf.hit_rule: add must be -2147483648 to 2147483647");
        } else if (std::strcmp(k, "min_health") == 0) {
            r.min_health = luaL_checkinteger(L, v);
            if (r.min_health < 0 || r.min_health > INT32_MAX) return luaL_error(L, "emf.hit_rule: min_health must be 0 to 2147483647");
        } else {
            return luaL_error(L, "emf.hit_rule: unknown field '%s' (from, to, crit, backstab, weakspot, types, attack, healing, scale, add, "
                                 "min_health, cancel)", k);
        }
        lua_settop(L, v - 1);
    }
    Host::Impl* I = impl(L);
    r.kinds = kinds;
    const uint32_t id = I->be.hit_rule_add(r);
    if (!id) {
        note_missing(I, "emf.hit_rule: refused (nil): FlameKit's hook before hits is not there (see \"hits before they land\" in the log)");
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, id);
    return 1;
}
int l_hit_rule_remove(lua_State* L) {  // hit_rule_remove(id): true for one of the script's rules
    const lua_Integer id = luaL_checkinteger(L, 1);
    lua_pushboolean(L, id > 0 && id <= 0xffffffffll && impl(L)->be.hit_rule_remove(static_cast<uint32_t>(id)));
    return 1;
}

// ---- the E prompt (offers) and the radial wheel ----
uint32_t verb_of(lua_State* L, int idx) {  // a verb's name or a loca id
    if (lua_type(L, idx) == LUA_TNUMBER) return static_cast<uint32_t>(luaL_checkinteger(L, idx));
    struct V { const char* name; uint32_t id; };
    static const V kVerbs[] = {{"Use", 0x26437C13u},     {"Open", 0x0C2E4515u},  {"Talk", 0xD9861C4Bu},   {"Read", 0x631937DCu},
                               {"Sit", 0xDFB7E778u},     {"Sleep", 0xC4E0F1CBu}, {"Pet", 0x6D5B6297u},    {"Touch", 0x18A9222Cu},
                               {"Activate", 0x811C5D9Eu}, {"Press", 0x6F362030u}, {"Enter", 0x785FF179u}, {"Inspect", 0x260798EBu},
                               {"Take", 0x33E582F6u},    {"Collect", 0x9095E8BDu}, {"Rest", 0x62F329EBu}, {"Release", 0xAE94F76Au}};
    const char* s = luaL_checkstring(L, idx);
    for (const V& v : kVerbs)
        if (std::strcmp(v.name, s) == 0) return v.id;
    return static_cast<uint32_t>(luaL_error(L, "emf.offer: unknown verb '%s' (Use, Open, Talk, Read, Sit, Sleep, Pet, Touch, Activate, "
                                               "Press, Enter, Inspect, Take, Collect, Rest, Release or a loca id)", s));
}
int l_offer(lua_State* L) {  // offer(world, id [, opts {verb, text, sequence, range, low_priority, build_mode, takes_e}] [, fn]): true / false
    const uintptr_t w = opt_world(L, 1);
    if (!w) luaL_checkudata(L, 1, "fklua.world");
    const uint32_t id = check_entity(L, 2);
    int opts = 0, fn = 0;
    for (int i = 3; i <= 4; ++i) {
        if (lua_istable(L, i) && !opts) opts = i;
        else if (lua_isfunction(L, i) && !fn) fn = i;
        else if (!lua_isnoneornil(L, i)) luaL_argerror(L, i, "an options table or a function");
    }
    uint32_t verb = 0, range = 0, flags = 0;
    int sequence = 0;
    std::string text;
    if (opts) {
        lua_getfield(L, opts, "verb");
        if (!lua_isnil(L, -1)) verb = verb_of(L, lua_gettop(L));
        lua_pop(L, 1);
        lua_getfield(L, opts, "text");
        if (lua_type(L, -1) == LUA_TSTRING) text = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, opts, "sequence");
        if (lua_type(L, -1) == LUA_TSTRING) {
            const char* q = lua_tostring(L, -1);
            if (std::strcmp(q, "button") == 0) sequence = 1;
            else if (std::strcmp(q, "touch") != 0) return luaL_error(L, "emf.offer: sequence is \"touch\" or \"button\", not \"%s\"", q);
        }
        lua_pop(L, 1);
        lua_getfield(L, opts, "range");
        if (!lua_isnil(L, -1)) {
            const lua_Integer r = luaL_checkinteger(L, -1);
            range = static_cast<uint32_t>(r < 1 ? 1 : r > 255 ? 255 : r);
        }
        lua_pop(L, 1);
        lua_getfield(L, opts, "low_priority");
        if (lua_toboolean(L, -1)) flags |= 1u;
        lua_pop(L, 1);
        lua_getfield(L, opts, "build_mode");
        if (lua_toboolean(L, -1)) flags |= 2u;
        lua_pop(L, 1);
        // (0.15.660, the Juke Box) on something placed from the bag: E is this offer's, not the game's own Pick Up /
        // Dismantle (core_offers.hpp kTakesE)
        lua_getfield(L, opts, "takes_e");
        if (lua_toboolean(L, -1)) flags |= 4u;
        lua_pop(L, 1);
    }
    Host::Impl* I = impl(L);
    const bool ok = I->be.offer(w, id, verb, text, sequence, range, flags);
    if (ok) {
        const auto it = I->offers.find(id);
        if (it != I->offers.end()) luaL_unref(L, LUA_REGISTRYINDEX, it->second);
        int ref = LUA_NOREF;
        if (fn) {
            lua_pushvalue(L, fn);
            ref = luaL_ref(L, LUA_REGISTRYINDEX);
        }
        I->offers[id] = ref;
    }
    lua_pushboolean(L, ok);
    return 1;
}
int l_offer_remove(lua_State* L) {  // offer_remove(world, id): false when it has none of ours
    const uintptr_t w = opt_world(L, 1);
    if (!w) luaL_checkudata(L, 1, "fklua.world");
    const uint32_t id = check_entity(L, 2);
    Host::Impl* I = impl(L);
    const auto it = I->offers.find(id);
    if (it != I->offers.end()) {
        luaL_unref(L, LUA_REGISTRYINDEX, it->second);
        I->offers.erase(it);
    }
    lua_pushboolean(L, I->be.offer_remove(w, id));
    return 1;
}
int l_offered(lua_State* L) {  // offered(world, id)
    const uintptr_t w = opt_world(L, 1);
    if (!w) luaL_checkudata(L, 1, "fklua.world");
    lua_pushboolean(L, impl(L)->be.offered(w, check_entity(L, 2)));
    return 1;
}
int l_wheel(lua_State* L) {  // wheel(title, labels, key, fn): true when it opened; fn(world, choice 1..n or nil)
    const char* title = luaL_optstring(L, 1, "");
    luaL_checktype(L, 2, LUA_TTABLE);
    const char* key = luaL_optstring(L, 3, "");
    luaL_checktype(L, 4, LUA_TFUNCTION);
    std::vector<std::string> labels;
    const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, 2));
    for (lua_Integer i = 1; i <= n; ++i) {
        lua_rawgeti(L, 2, i);
        const char* t = lua_tostring(L, -1);
        labels.emplace_back(t ? t : "");
        lua_pop(L, 1);
    }
    Host::Impl* I = impl(L);
    uint32_t hold = 0;
    if (*key) {
        hold = I->be.key_code(key);
        if (!hold) return luaL_error(L, "emf.wheel: '%s' is not a key (\"G\", \"F7\", ... or \"\" for a click)", key);
    }
    const uint64_t token = ++I->next_token;
    lua_pushvalue(L, 4);
    I->wheels[token] = luaL_ref(L, LUA_REGISTRYINDEX);
    const bool ok = I->be.wheel_open(title, labels, hold, token);
    if (!ok) {
        luaL_unref(L, LUA_REGISTRYINDEX, I->wheels[token]);
        I->wheels.erase(token);
    }
    lua_pushboolean(L, ok);
    return 1;
}

}  // namespace

void open_world_calls(lua_State* L) {  // emf is on the top of the stack
    const luaL_Reg fns[] = {{"item", l_item},
                            {"item_info", l_item_info},
                            {"item_name", l_item_name},
                            {"language", l_language},
                            {"materials_on_hand", l_materials_on_hand},
                            {"spawn", l_spawn},
                            {"destroy", l_destroy},
                            {"give", l_give},
                            {"put", l_put},
                            {"teleport", l_teleport},
                            {"take", l_take},
                            {"tell", l_tell},
                            {"time_of_day", l_time_of_day},
                            {"attribute_add", l_attribute_add},
                            {"damage", l_damage},
                            {"hit_rule", l_hit_rule},
                            {"offer", l_offer},
                            {"offer_remove", l_offer_remove},
                            {"offered", l_offered},
                            {"wheel", l_wheel},
                            {"hit_rule_remove", l_hit_rule_remove},
                            {nullptr, nullptr}};
    luaL_setfuncs(L, fns, 0);
}

// The game's answer to a put or take (on the server world's thread, after its step). The world may have changed since
// (a reload, another world): then nothing is done with it (lua.dll's rule: the old world's save decides). A take
// whose callback fails gives the items back to the entity they came from.
void Host::items_done(uintptr_t world, uint64_t token, uint32_t done, bool shown) {
    Impl& I = *impl_;
    if (!I.ok) return;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    WorldScope scope(I, world);
    const auto it = I.pending.find(token);
    if (it == I.pending.end()) return;
    const Impl::Pending p = it->second;
    I.pending.erase(it);
    lua_State* L = I.L;
    char line[200];
    if (p.session != I.be.session()) {
        if (p.fn != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, p.fn);
        if (p.take) std::snprintf(line, sizeof line, "a take of %u x item %08x from %u ended after the world changed: nothing done with it (the old world's save decides)", done, p.item, p.entity);
        else std::snprintf(line, sizeof line, "a put into %u was answered after the world changed: nothing done with it", p.entity);
        I.log(line);
        return;
    }
    if (p.fn == LUA_NOREF) return;  // no callback: a take's items are gone, as asked
    lua_rawgeti(L, LUA_REGISTRYINDEX, p.fn);
    luaL_unref(L, LUA_REGISTRYINDEX, p.fn);
    push_world(L, world);
    lua_pushinteger(L, done);
    lua_pushboolean(L, shown && !p.take);  // (0.15.657) emf.put's callback: fn(world, added, shown)
    const bool good = I.call(3, p.take ? "emf.take's callback" : "emf.put's callback");
    if (!good && p.take && done) {  // the items it did not hand on go back
        ItemsRequest back;
        back.entity = p.entity;
        back.item = p.item;
        back.count = done;
        const uint64_t t = ++I.next_token;
        Impl::Pending b;
        b.entity = p.entity;
        b.item = p.item;
        b.count = done;
        b.session = p.session;
        I.pending[t] = b;
        const bool ok = I.be.items_put(world, back, t);
        if (!ok) I.pending.erase(t);
        std::snprintf(line, sizeof line, "a take of %u x item %08x from %u failed in its callback: %s into %u", done, p.item, p.entity,
                      ok ? "put back" : "could NOT be put back", p.entity);
        I.log(line);
    }
}

// The game moved an entity of emf.teleport (or it failed): fn(moved, x, y, z, info, world); after a reload or in another
// session nothing is called (lua.md 1.7)
void Host::teleport_done(uintptr_t world, uint64_t token, bool moved, double x, double y, double z, double distance, bool off_target,
                         const std::string& reason, uint32_t entity) {
    Impl& I = *impl_;
    if (!I.ok) return;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    WorldScope scope(I, world);
    const auto it = I.teleports.find(token);
    if (it == I.teleports.end()) return;
    const Impl::TeleportWait t = it->second;
    I.teleports.erase(it);
    lua_State* L = I.L;
    if (t.fn == LUA_NOREF) return;
    if (t.session != I.be.session()) {
        luaL_unref(L, LUA_REGISTRYINDEX, t.fn);
        return;
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, t.fn);
    luaL_unref(L, LUA_REGISTRYINDEX, t.fn);
    lua_pushboolean(L, moved);
    lua_pushnumber(L, x);
    lua_pushnumber(L, y);
    lua_pushnumber(L, z);
    lua_createtable(L, 0, 6);
    lua_pushstring(L, moved ? "moved" : "failed");
    lua_setfield(L, -2, "status");
    lua_pushnumber(L, distance);
    lua_setfield(L, -2, "distance");
    lua_pushboolean(L, off_target);
    lua_setfield(L, -2, "off_target");
    lua_pushboolean(L, 0);
    lua_setfield(L, -2, "raw_target");
    lua_pushstring(L, reason.c_str());
    lua_setfield(L, -2, "reason");
    lua_pushinteger(L, entity);
    lua_setfield(L, -2, "entity");
    push_world(L, world);
    I.call(6, "emf.teleport's callback");
}

// E pressed on an entity with this mod's offer: fn(world, player, entity) (server world's thread)
void Host::offer_used(uintptr_t world, uint32_t player, uint32_t entity) {
    Impl& I = *impl_;
    if (!I.ok) return;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    WorldScope scope(I, world);
    const auto it = I.offers.find(entity);
    if (it == I.offers.end() || it->second == LUA_NOREF) return;
    lua_State* L = I.L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, it->second);
    push_world(L, world);
    lua_pushinteger(L, player);
    lua_pushinteger(L, entity);
    I.call(3, "emf.offer's callback");
}

// a wheel closed: fn(world, choice) with choice 1..n, or nil when cancelled
void Host::wheel_done(uintptr_t world, uint64_t token, int choice) {
    Impl& I = *impl_;
    if (!I.ok) return;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    WorldScope scope(I, world);
    const auto it = I.wheels.find(token);
    if (it == I.wheels.end()) return;
    const int ref = it->second;
    I.wheels.erase(it);
    lua_State* L = I.L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    luaL_unref(L, LUA_REGISTRYINDEX, ref);
    push_world(L, world);
    if (choice >= 0) lua_pushinteger(L, choice + 1);
    else lua_pushnil(L);
    I.call(2, "emf.wheel's callback");
}

}  // namespace fklua
