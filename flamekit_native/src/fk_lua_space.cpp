// fk_lua_space.cpp (2026-12-02, EMF replacement: the calls spawn_nodes needs): markers, blocks, enemy orders and paths
// as EMF 0.6.19's docs/modding/lua.md gives them, each through the Backend (EMF 0.6.19's native functions, core_lua.cpp):
//   emf.marker(id, spec) / emf.remove_marker(id) / emf.clear_markers()                          (1.25, EMF v33)
//   emf.send_marker(player or nil, id, spec) / emf.unsend_marker(player or nil, id)             (1.25, EMF v33)
//   emf.block_at(world, x, y, z) / emf.find_wall(world, from, to [, {terrain = true}])          (1.37 / 1.40, EMF v44 / v47)
//   emf.break_blocks(world, x, y, z [, opts], fn)                                                (1.37, EMF v44)
//   emf.enemy_order(world, enemy, target [, opts]) / emf.enemy_order_cancel(id) / emf.enemy_target(world, enemy)  (1.32)
//   emf.path_find(world, from, to [, opts], fn) / emf.path_cancel(id)                            (1.29, EMF v37)
// Before this (0.15.569 test, 20:23) the log said "emf.find_wall is not in FlameKit's Lua host yet" and spawn nodes had
// no markers, no wall checks and no block breaking.
#include <cmath>
#include <cstring>

#include "fk_lua_internal.hpp"

namespace fklua {
namespace {

Host::Impl* impl(lua_State* L) { return Host::Impl::of(L); }

uintptr_t world_arg(lua_State* L, int idx, const char* what) {
    const uintptr_t w = opt_world(L, idx);
    return w ? w : need_world(L, what);
}
uint32_t entity_arg(lua_State* L, int idx) {
    const lua_Integer v = luaL_checkinteger(L, idx);
    if (v < 0 || v > 0xffffffffll) luaL_argerror(L, idx, "not an entity id");
    return static_cast<uint32_t>(v);
}

// a value of an options table (on the top of the stack) by its type; "<what>: <key> must be ..." otherwise
double opt_number(lua_State* L, const char* what, const char* key) {
    if (lua_type(L, -1) != LUA_TNUMBER) luaL_error(L, "%s: %s must be a number", what, key);
    const double v = lua_tonumber(L, -1);
    if (!std::isfinite(v)) luaL_error(L, "%s: %s must be a number", what, key);
    return v;
}
lua_Integer opt_whole(lua_State* L, const char* what, const char* key, lua_Integer lo, lua_Integer hi) {
    if (lua_type(L, -1) != LUA_TNUMBER || !lua_isinteger(L, -1)) {
        const double d = lua_type(L, -1) == LUA_TNUMBER ? lua_tonumber(L, -1) : 0.5;
        if (lua_type(L, -1) != LUA_TNUMBER || d != std::floor(d)) luaL_error(L, "%s: %s must be a whole number", what, key);
    }
    lua_Integer v = 0;
    if (lua_isinteger(L, -1)) v = lua_tointeger(L, -1);
    else v = static_cast<lua_Integer>(lua_tonumber(L, -1));
    if (v < lo || v > hi) luaL_error(L, "%s: %s must be %I to %I", what, key, lo, hi);
    return v;
}
bool opt_bool(lua_State* L, const char* what, const char* key) {
    if (lua_type(L, -1) != LUA_TBOOLEAN) luaL_error(L, "%s: %s must be true or false", what, key);
    return lua_toboolean(L, -1) != 0;
}

// a position: {x, y, z} or {x = , y = , z = }
void pos_arg(lua_State* L, int idx, const char* what, float out[3]) {
    if (!lua_istable(L, idx)) luaL_error(L, "%s: a position is {x, y, z} or {x = , y = , z = }", what);
    static const char* const kNames[] = {"x", "y", "z"};
    lua_rawgeti(L, idx, 1);
    const bool list = !lua_isnil(L, -1);
    lua_pop(L, 1);
    for (int i = 0; i < 3; ++i) {
        if (list) lua_rawgeti(L, idx, i + 1);
        else lua_getfield(L, idx, kNames[i]);
        if (lua_type(L, -1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, -1)))
            luaL_error(L, "%s: a position is {x, y, z} or {x = , y = , z = } (three numbers)", what);
        out[i] = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
    }
}

// ---- markers ----------------------------------------------------------------------------------------------------------

// spec (lua.md "Markers"): anything else is an error; entity, icon and game_icon whole numbers 0 to 4294967295
void marker_spec(lua_State* L, int idx, bool local, Marker* m, const char* what) {
    luaL_checktype(L, idx, LUA_TTABLE);
    bool world = true, distance = true, has_pos = false;
    m->flags = 0;
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "%s: spec keys are names", what);
        const char* k = lua_tostring(L, -2);
        if (!std::strcmp(k, "x")) { m->x = opt_number(L, what, k); has_pos = true; }
        else if (!std::strcmp(k, "y")) { m->y = opt_number(L, what, k); has_pos = true; }
        else if (!std::strcmp(k, "z")) { m->z = opt_number(L, what, k); has_pos = true; }
        else if (!std::strcmp(k, "entity")) m->entity = static_cast<uint32_t>(opt_whole(L, what, k, 0, 0xffffffffll));
        else if (!std::strcmp(k, "height")) m->height = static_cast<float>(opt_number(L, what, k));
        else if (!std::strcmp(k, "text")) {
            if (lua_type(L, -1) != LUA_TSTRING) luaL_error(L, "%s: text must be text", what);
            size_t n = 0;
            const char* t = lua_tolstring(L, -1, &n);
            m->text.assign(t, n > 64 ? 64 : n);
        } else if (!std::strcmp(k, "colour") || !std::strcmp(k, "color")) m->rgba = static_cast<uint32_t>(opt_whole(L, what, k, 0, 0xffffffffll));
        else if (!std::strcmp(k, "shape")) {
            if (lua_type(L, -1) != LUA_TSTRING) luaL_error(L, "%s: shape must be \"diamond\", \"circle\", \"square\", \"none\" or \"chest\"", what);
            const char* s = lua_tostring(L, -1);
            if (!std::strcmp(s, "diamond")) m->shape = 0;
            else if (!std::strcmp(s, "circle")) m->shape = 1;
            else if (!std::strcmp(s, "square")) m->shape = 2;
            else if (!std::strcmp(s, "none")) m->shape = 3;
            else if (!std::strcmp(s, "chest")) m->shape = 4;  // (0.15.618) the game's chest icon on a disc of the colour
            else luaL_error(L, "%s: shape must be \"diamond\", \"circle\", \"square\", \"none\" or \"chest\"", what);
        } else if (!std::strcmp(k, "icon")) {
            if (!local) luaL_error(L, "%s: icon is only for emf.marker (a picture of this game)", what);
            m->icon = static_cast<uint32_t>(opt_whole(L, what, k, 0, 0xffffffffll));
        } else if (!std::strcmp(k, "world")) world = opt_bool(L, what, k);
        else if (!std::strcmp(k, "distance")) distance = opt_bool(L, what, k);
        else if (!std::strcmp(k, "game_map")) { if (opt_bool(L, what, k)) m->flags |= 0x02u; }
        else if (!std::strcmp(k, "edge_arrow")) { if (opt_bool(L, what, k)) m->flags |= 0x04u; }
        else if (!std::strcmp(k, "minimap")) { if (opt_bool(L, what, k)) m->flags |= 0x10u; }
        else if (!std::strcmp(k, "game_icon")) m->game_icon = static_cast<uint32_t>(opt_whole(L, what, k, 0, 0xffffffffll));
        else if (!std::strcmp(k, "max_distance")) m->max_distance = static_cast<float>(opt_number(L, what, k));
        else if (!std::strcmp(k, "bar")) {
            double b = opt_number(L, what, k);
            m->bar = static_cast<float>(b < 0 ? 0 : b > 1 ? 1 : b);
            m->flags |= 0x20u;
        } else if (!std::strcmp(k, "health")) {  // (0.15.595) a nameplate: a bar with "health / health_max" in it
            m->health = static_cast<uint32_t>(opt_whole(L, what, k, 0, 0xffffffffll));
            m->flags |= 0x40u;
        } else if (!std::strcmp(k, "dot_only")) {  // (0.15.602) a nameplate of only its diamond
            m->dot_only = opt_bool(L, what, k);
            m->flags |= 0x40u;
        } else if (!std::strcmp(k, "no_bar")) {  // (0.15.604) a nameplate of its name and diamond, no bar
            m->no_bar = opt_bool(L, what, k);
            m->flags |= 0x40u;
        } else if (!std::strcmp(k, "level")) {  // (0.15.596) a nameplate's level, written in its bar
            m->level = static_cast<uint32_t>(opt_whole(L, what, k, 0, 0xffffffffll));
            m->flags |= 0x40u;
        } else if (!std::strcmp(k, "health_max")) {
            m->health_max = static_cast<uint32_t>(opt_whole(L, what, k, 0, 0xffffffffll));
            m->flags |= 0x40u;
        } else luaL_error(L, "%s: unknown spec key '%s'", what, k);
        lua_pop(L, 1);
    }
    if (!has_pos && !m->entity) luaL_error(L, "%s: the spec needs x, y, z or entity", what);
    if (world) m->flags |= 0x01u;
    if (distance) m->flags |= 0x08u;
}
std::string marker_id(lua_State* L, int idx) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, idx, &n);
    return std::string(s, n);
}
uint32_t player_or_all(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx)) return 0;
    return entity_arg(L, idx);
}

int l_marker(lua_State* L) {  // marker(id, spec): true / false (nothing draws here, or refused: logged)
    Marker m;
    m.id = marker_id(L, 1);
    marker_spec(L, 2, true, &m, "emf.marker");
    lua_pushboolean(L, impl(L)->be.marker_set(m));
    return 1;
}
int l_remove_marker(lua_State* L) {
    lua_pushboolean(L, impl(L)->be.marker_remove(marker_id(L, 1)));
    return 1;
}
int l_clear_markers(lua_State* L) {
    lua_pushinteger(L, impl(L)->be.marker_clear());
    return 1;
}
int l_send_marker(lua_State* L) {  // send_marker(player or nil, id, spec): to how many players it went
    Marker m;
    const uint32_t player = player_or_all(L, 1);
    m.id = marker_id(L, 2);
    marker_spec(L, 3, false, &m, "emf.send_marker");
    lua_pushinteger(L, impl(L)->be.marker_send(player, m));
    return 1;
}
int l_unsend_marker(lua_State* L) {
    const uint32_t player = player_or_all(L, 1);
    lua_pushinteger(L, impl(L)->be.marker_unsend(player, marker_id(L, 2)));
    return 1;
}

// ---- blocks -----------------------------------------------------------------------------------------------------------

void push_block(lua_State* L, const BlockInfo& b) {
    lua_createtable(L, 0, 10);
    lua_pushstring(L, b.kind == 2 ? "building" : b.kind == 1 ? "terrain" : "empty");
    lua_setfield(L, -2, "kind");
    lua_pushinteger(L, b.material);
    lua_setfield(L, -2, "material");
    lua_pushinteger(L, b.fill);
    lua_setfield(L, -2, "fill");
    lua_pushinteger(L, b.hardness);
    lua_setfield(L, -2, "hardness");
    lua_pushinteger(L, b.health);
    lua_setfield(L, -2, "health");
    if (b.damage >= 0) {
        lua_pushinteger(L, b.damage);
        lua_setfield(L, -2, "damage");
    }
    lua_pushnumber(L, b.x);
    lua_setfield(L, -2, "x");
    lua_pushnumber(L, b.y);
    lua_setfield(L, -2, "y");
    lua_pushnumber(L, b.z);
    lua_setfield(L, -2, "z");
    if (b.kind != 0 && b.world >= 0) {
        lua_pushboolean(L, b.world == 1);
        lua_setfield(L, -2, "world");
    }
}
int l_block_at(lua_State* L) {  // block_at(world, x, y, z): {kind, ...} or nil
    const uintptr_t w = world_arg(L, 1, "emf.block_at");
    const float x = static_cast<float>(luaL_checknumber(L, 2)), y = static_cast<float>(luaL_checknumber(L, 3)),
                z = static_cast<float>(luaL_checknumber(L, 4));
    BlockInfo b;
    if (!impl(L)->be.block_at(w, x, y, z, &b)) { lua_pushnil(L); return 1; }
    push_block(L, b);
    return 1;
}
int l_find_wall(lua_State* L) {  // find_wall(world, from, to [, {terrain = true}]): the first block on the line, or nil
    const uintptr_t w = world_arg(L, 1, "emf.find_wall");
    float from[3], to[3];
    pos_arg(L, 2, "emf.find_wall", from);
    pos_arg(L, 3, "emf.find_wall", to);
    bool terrain = false;
    if (!lua_isnoneornil(L, 4)) {
        luaL_checktype(L, 4, LUA_TTABLE);
        lua_pushnil(L);
        while (lua_next(L, 4)) {
            const char* k = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "?";
            if (!std::strcmp(k, "terrain")) terrain = opt_bool(L, "emf.find_wall", k);
            else luaL_error(L, "emf.find_wall: unknown option '%s' (terrain)", k);
            lua_pop(L, 1);
        }
    }
    BlockInfo b;
    if (!impl(L)->be.find_wall(w, from, to, terrain, &b)) { lua_pushnil(L); return 1; }
    push_block(L, b);
    return 1;
}
int l_break_blocks(lua_State* L) {  // break_blocks(world, x, y, z [, opts], fn): its id, or nil (the reason is in the log)
    const char* what = "emf.break_blocks";
    const uintptr_t w = world_arg(L, 1, what);
    BreakRequest r;
    r.x = static_cast<float>(luaL_checknumber(L, 2));
    r.y = static_cast<float>(luaL_checknumber(L, 3));
    r.z = static_cast<float>(luaL_checknumber(L, 4));
    int fn = 0;
    if (lua_istable(L, 5)) {
        lua_pushnil(L);
        while (lua_next(L, 5)) {
            const char* k = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "?";
            if (!std::strcmp(k, "radius")) r.radius = static_cast<float>(opt_number(L, what, k));
            else if (!std::strcmp(k, "height")) r.height = static_cast<float>(opt_number(L, what, k));
            else if (!std::strcmp(k, "mode")) {
                const char* m = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
                if (!std::strcmp(m, "break")) r.flags |= 0x1u;
                else if (std::strcmp(m, "damage") != 0) luaL_error(L, "%s: mode must be \"damage\" or \"break\"", what);
            } else if (!std::strcmp(k, "damage")) {
                if (lua_istable(L, -1)) {
                    if (luaL_len(L, -1) != 5) luaL_error(L, "%s: damage is a number or a list of five", what);
                    for (int i = 0; i < 5; ++i) {
                        lua_rawgeti(L, -1, i + 1);
                        r.damage[i] = static_cast<int32_t>(opt_whole(L, what, "damage", 0, 100000));
                        lua_pop(L, 1);
                    }
                } else {
                    const int32_t d = static_cast<int32_t>(opt_whole(L, what, k, 0, 100000));
                    for (int32_t& v : r.damage) v = d;
                }
            } else if (!std::strcmp(k, "drops")) { if (opt_bool(L, what, k)) r.flags |= 0x2u; }
            else if (!std::strcmp(k, "world")) { if (opt_bool(L, what, k)) r.flags |= 0x4u; }
            else if (!std::strcmp(k, "terrain")) { if (opt_bool(L, what, k)) r.flags |= 0x8u; }
            else if (!std::strcmp(k, "materials")) {
                if (!lua_istable(L, -1)) luaL_error(L, "%s: materials must be a list of material ids", what);
                const lua_Integer n = luaL_len(L, -1);
                if (n < 1) luaL_error(L, "%s: materials must list at least one material id", what);
                for (lua_Integer i = 1; i <= n; ++i) {
                    lua_rawgeti(L, -1, i);
                    r.materials.push_back(static_cast<uint8_t>(opt_whole(L, what, "materials", 0, 127)));
                    lua_pop(L, 1);
                }
            } else luaL_error(L, "%s: unknown option '%s' (radius, height, mode, damage, drops, materials, world, terrain)", what, k);
            lua_pop(L, 1);
        }
        if (lua_isfunction(L, 6)) fn = 6;
        else if (!lua_isnoneornil(L, 6)) luaL_argerror(L, 6, "function");
    } else if (lua_isfunction(L, 5)) {
        fn = 5;
    } else if (!lua_isnoneornil(L, 5)) {
        luaL_argerror(L, 5, "options table or function");
    }
    Host::Impl* I = impl(L);
    const uint64_t token = ++I->next_token;
    std::string why;
    const uint32_t id = I->be.break_blocks(w, r, token, &why);
    if (!id) {
        I->log("emf.break_blocks refused: " + why);
        lua_pushnil(L);
        return 1;
    }
    Host::Impl::SpaceWait s;
    s.session = I->be.session();
    if (fn) {
        lua_pushvalue(L, fn);
        s.fn = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    I->breaks[token] = s;
    lua_pushinteger(L, id);
    return 1;
}

// ---- enemy orders -----------------------------------------------------------------------------------------------------

int l_enemy_order(lua_State* L) {  // enemy_order(world, enemy, target [, opts]): its id, or nil and why
    const char* what = "emf.enemy_order";
    const uintptr_t w = world_arg(L, 1, what);
    EnemyOrder o;
    o.enemy = entity_arg(L, 2);
    o.target = entity_arg(L, 3);
    if (!lua_isnoneornil(L, 4)) {
        luaL_checktype(L, 4, LUA_TTABLE);
        lua_pushnil(L);
        while (lua_next(L, 4)) {
            const char* k = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "?";
            if (!std::strcmp(k, "seconds")) o.seconds = static_cast<float>(opt_number(L, what, k));
            else if (!std::strcmp(k, "damage")) o.damage = static_cast<int32_t>(opt_whole(L, what, k, 0, 100000));
            else if (!std::strcmp(k, "allies")) { if (opt_bool(L, what, k)) o.flags |= 0x1u; }
            else luaL_error(L, "%s: unknown option '%s' (seconds, damage, allies)", what, k);
            lua_pop(L, 1);
        }
    }
    std::string why;
    const uint32_t id = impl(L)->be.enemy_order(w, o, &why);
    if (!id) {
        lua_pushnil(L);
        lua_pushstring(L, why.c_str());
        return 2;
    }
    lua_pushinteger(L, id);
    return 1;
}
int l_enemy_order_cancel(lua_State* L) {
    const lua_Integer id = luaL_checkinteger(L, 1);
    lua_pushboolean(L, id > 0 && id <= 0xffffffffll && impl(L)->be.enemy_order_cancel(static_cast<uint32_t>(id)));
    return 1;
}
int l_enemy_target(lua_State* L) {  // enemy_target(world, enemy): what it goes for now, or nil
    const uintptr_t w = world_arg(L, 1, "emf.enemy_target");
    const uint32_t t = impl(L)->be.enemy_target(w, entity_arg(L, 2));
    if (t) lua_pushinteger(L, t);
    else lua_pushnil(L);
    return 1;
}

// ---- paths ------------------------------------------------------------------------------------------------------------

int l_path_find(lua_State* L) {  // path_find(world, from, to [, opts], fn): its id, or nil (the reason is in the log)
    const char* what = "emf.path_find";
    const uintptr_t w = world_arg(L, 1, what);
    PathQuery q;
    pos_arg(L, 2, what, q.from);
    pos_arg(L, 3, what, q.to);
    q.moves = 0x0001u;
    int fn = 0;
    if (lua_istable(L, 4)) {
        lua_pushnil(L);
        while (lua_next(L, 4)) {
            const char* k = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "?";
            if (!std::strcmp(k, "jumps")) { if (opt_bool(L, what, k)) q.moves |= 0x0004u | 0x0008u | 0x0010u; }
            else if (!std::strcmp(k, "doors")) { if (opt_bool(L, what, k)) q.moves |= 0x0020u; }
            else if (!std::strcmp(k, "swim")) { if (opt_bool(L, what, k)) q.moves |= 0x0040u; }
            else if (!std::strcmp(k, "closest")) q.closest = opt_bool(L, what, k);
            else if (!std::strcmp(k, "width") || !std::strcmp(k, "height")) {
                const double v = opt_number(L, what, k);
                if (v < 0 || v > 64) luaL_error(L, "%s: %s must be 0 to 64", what, k);
                (k[0] == 'w' ? q.width : q.height) = static_cast<float>(v);
            } else if (!std::strcmp(k, "max_jump_up")) q.max_jump_up = static_cast<uint8_t>(opt_whole(L, what, k, 0, 255));
            else if (!std::strcmp(k, "max_jump_down")) q.max_jump_down = static_cast<uint8_t>(opt_whole(L, what, k, 0, 255));
            else if (!std::strcmp(k, "nodes")) q.nodes = static_cast<uint32_t>(opt_whole(L, what, k, 0, 20000));
            else if (!std::strcmp(k, "owner")) q.owner = static_cast<uint32_t>(opt_whole(L, what, k, 0, 0xffffffffll));
            else luaL_error(L, "%s: unknown option '%s'", what, k);
            lua_pop(L, 1);
        }
        if (lua_isfunction(L, 5)) fn = 5;
        else if (!lua_isnoneornil(L, 5)) luaL_argerror(L, 5, "function");
    } else if (lua_isfunction(L, 4)) {
        fn = 4;
    } else if (!lua_isnoneornil(L, 4)) {
        luaL_argerror(L, 4, "options table or function");
    }
    Host::Impl* I = impl(L);
    const uint64_t token = ++I->next_token;
    std::string why;
    const uint32_t id = I->be.path_find(w, q, token, &why);
    if (!id) {
        note_missing(I, "emf.path_find refused: " + why);
        lua_pushnil(L);
        return 1;
    }
    Host::Impl::SpaceWait s;
    s.session = I->be.session();
    if (fn) {
        lua_pushvalue(L, fn);
        s.fn = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    I->paths[token] = s;
    lua_pushinteger(L, id);
    return 1;
}
int l_path_cancel(lua_State* L) {
    const lua_Integer id = luaL_checkinteger(L, 1);
    lua_pushboolean(L, id > 0 && id <= 0xffffffffll && impl(L)->be.path_cancel(static_cast<uint32_t>(id)));
    return 1;
}

}  // namespace

void open_space_calls(lua_State* L) {  // emf is on the top of the stack
    const luaL_Reg fns[] = {{"marker", l_marker},
                            {"remove_marker", l_remove_marker},
                            {"clear_markers", l_clear_markers},
                            {"send_marker", l_send_marker},
                            {"unsend_marker", l_unsend_marker},
                            {"block_at", l_block_at},
                            {"find_wall", l_find_wall},
                            {"break_blocks", l_break_blocks},
                            {"enemy_order", l_enemy_order},
                            {"enemy_order_cancel", l_enemy_order_cancel},
                            {"enemy_target", l_enemy_target},
                            {"path_find", l_path_find},
                            {"path_cancel", l_path_cancel},
                            {nullptr, nullptr}};
    luaL_setfuncs(L, fns, 0);
}

// emf.break_blocks' answer: fn(world, {status, damaged, removed, dropped}); nothing after a reload or in another session
void Host::break_done(uintptr_t world, uint64_t token, uint32_t status, uint32_t damaged, uint32_t removed, uint32_t dropped) {
    Impl& I = *impl_;
    if (!I.ok) return;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    WorldScope scope(I, world);
    const auto it = I.breaks.find(token);
    if (it == I.breaks.end()) return;
    const Impl::SpaceWait s = it->second;
    I.breaks.erase(it);
    lua_State* L = I.L;
    if (s.fn == LUA_NOREF) return;
    if (s.session != I.be.session()) {
        luaL_unref(L, LUA_REGISTRYINDEX, s.fn);
        return;
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, s.fn);
    luaL_unref(L, LUA_REGISTRYINDEX, s.fn);
    push_world(L, world);
    lua_createtable(L, 0, 4);
    lua_pushstring(L, status == 0 ? "done" : status == 1 ? "cancelled" : "failed");
    lua_setfield(L, -2, "status");
    lua_pushinteger(L, damaged);
    lua_setfield(L, -2, "damaged");
    lua_pushinteger(L, removed);
    lua_setfield(L, -2, "removed");
    lua_pushinteger(L, dropped);
    lua_setfield(L, -2, "dropped");
    I.call(2, "emf.break_blocks' callback");
}

// emf.path_find's answer: fn(world, {status, reaches, length, count}, points)
void Host::path_done(uintptr_t world, uint64_t token, uint32_t status, bool reaches, float length, const std::vector<PathPoint>& points) {
    Impl& I = *impl_;
    if (!I.ok) return;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    WorldScope scope(I, world);
    const auto it = I.paths.find(token);
    if (it == I.paths.end()) return;
    const Impl::SpaceWait s = it->second;
    I.paths.erase(it);
    lua_State* L = I.L;
    if (s.fn == LUA_NOREF) return;
    if (s.session != I.be.session()) {
        luaL_unref(L, LUA_REGISTRYINDEX, s.fn);
        return;
    }
    static const char* const kStatus[] = {"other", "found", "no_path", "too_long", "no_start", "no_target", "no_memory", "cancelled", "other"};
    lua_rawgeti(L, LUA_REGISTRYINDEX, s.fn);
    luaL_unref(L, LUA_REGISTRYINDEX, s.fn);
    push_world(L, world);
    lua_createtable(L, 0, 4);
    lua_pushstring(L, kStatus[status <= 8 ? status : 0]);
    lua_setfield(L, -2, "status");
    lua_pushboolean(L, reaches);
    lua_setfield(L, -2, "reaches");
    lua_pushnumber(L, length);
    lua_setfield(L, -2, "length");
    lua_pushinteger(L, static_cast<lua_Integer>(points.size()));
    lua_setfield(L, -2, "count");
    lua_createtable(L, static_cast<int>(points.size()), 0);
    for (size_t i = 0; i < points.size(); ++i) {
        const PathPoint& p = points[i];
        lua_createtable(L, 4, 5);  // {x = , y = , z = , move = } (and the same as p[1] .. p[4])
        const double v[4] = {p.x, p.y, p.z, static_cast<double>(p.move)};
        static const char* const kNames[] = {"x", "y", "z", "move"};
        for (int k = 0; k < 4; ++k) {
            if (k == 3) lua_pushinteger(L, p.move);
            else lua_pushnumber(L, v[k]);
            lua_pushvalue(L, -1);
            lua_setfield(L, -3, kNames[k]);
            lua_rawseti(L, -2, k + 1);
        }
        if (p.door) {
            lua_pushinteger(L, p.door);
            lua_setfield(L, -2, "door");
        }
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    I.call(3, "emf.path_find's callback");
}

}  // namespace fklua
