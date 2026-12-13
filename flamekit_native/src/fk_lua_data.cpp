// fk_lua_data.cpp (2026-12-02, EMF replacement phase 2, step 4): the game's data for FlameKit's Lua by field name, read
// and written through the game's OWN reflection (game_types.cpp: the type descriptors in the exe). EMF's lua.dll uses
// layouts built into it (its generated headers of one game build), which is why a game update broke it (PlayerInput
// 1472 -> 1480 bytes on 1313305); these follow the running game's own types.
//
// As EMF 0.6.19's lua.md says ("Worlds and components", "Engine events"), with the error texts of its lua.dll:
//   world:get(component, id)      a view of the component's data: fields by their real names, nested structs, arrays
//                                 (# and [1..n]); assigning a field writes the game's data, range-checked; reading or
//                                 writing a name the type does not have is an error. Valid only during the callback
//                                 that got it ("keep ids, not components").
//   world:template(component, id) the same for the template half, read-only
//   world:position(id)            CurrentTransform's position in metres (the game: 1 m = 2^32)
//   world:account(id)             the account of a player entity, from the player events (server world only)
//   emf.on_event(name, fn [,kind]) fn(world, event): the event as a table of its fields (nested tables); an unknown
//                                 name read from it is an error (rawget reads without the check)
//   emf.emits(names [,kind]), emf.emit(kind, name, fields): the mod's own events, sent at the next step of that world
//   emf.health(world, id), emf.attribute(world, id, attr): the game's replicated values (see below)
// Ids, times and hashes (EntityId, Time, HashKey32, HashKey64) read and write as plain numbers; a typedef reads as what
// it names; an unsigned 64-bit value at or above 2^63 reads as a float.
#include "fk_lua_internal.hpp"

#include <cfloat>
#include <cstring>
#include <map>

#include "game_types.hpp"

namespace fklua {
namespace {

constexpr const char* kRefMeta = "fklua.data";      // a view of game data (struct or array)
constexpr const char* kEvents = "fklua.on_event";   // id -> fn
constexpr const char* kStructMetas = "fklua.struct_metas";  // type -> metatable for event tables
constexpr const char* kEventTypes = "fklua.event_types";    // id -> the event's type (an integer)

struct Ref {
    uint8_t* p;
    gt::Type t;     // a struct or a static array (typedefs resolved)
    uint32_t gen;
    uint8_t ro;     // template data
};

std::string type_name(gt::Type t) {
    size_t n = 0;
    const char* s = gt::name(t, &n);
    return s ? std::string(s, n) : std::string("?");
}

// ids, times and hashes: one-field structs read as their field
bool plain_struct(gt::Type t) {
    static gt::Type plain[4] = {0, 0, 0, 0};
    static bool looked = false;
    if (!looked) {
        looked = true;
        plain[0] = gt::find("keen::ecs::EntityId");
        plain[1] = gt::find("keen::Time");
        plain[2] = gt::find("keen::HashKey32");
        plain[3] = gt::find("keen::HashKey64");
    }
    for (gt::Type x : plain)
        if (x && x == t) return true;
    return false;
}
// the one field of a plain struct
bool plain_field(gt::Type t, uint32_t* off, gt::Type* ft) {
    const char* n;
    size_t len;
    return gt::count_fields(t) == 1 && gt::field_at(t, 0, &n, &len, off, ft);
}

int64_t read_signed(const uint8_t* p, uint32_t size) {
    switch (size) {
        case 1: { int8_t v; std::memcpy(&v, p, 1); return v; }
        case 2: { int16_t v; std::memcpy(&v, p, 2); return v; }
        case 4: { int32_t v; std::memcpy(&v, p, 4); return v; }
        default: { int64_t v; std::memcpy(&v, p, 8); return v; }
    }
}
uint64_t read_unsigned(const uint8_t* p, uint32_t size) {
    uint64_t v = 0;
    std::memcpy(&v, p, size > 8 ? 8 : size);  // little-endian
    return v;
}
void push_u64(lua_State* L, uint64_t v) {
    if (v < (uint64_t(1) << 63)) lua_pushinteger(L, static_cast<lua_Integer>(v));
    else lua_pushnumber(L, static_cast<lua_Number>(v));
}
// (0.15.594) as EMF's lua.dll wrote it and as FlameKit's GUID lists are (core/monster_names.lua, made with EMF): the
// game keeps a GUID in Windows' layout, its first three groups little-endian, so they are turned round for the text
// (fk_lua_world.cpp guid_text does the same). Since 0.15.569 (FlameKit's own Lua host) they came out byte by byte, and
// no template GUID matched FlameKit's lists: no monster had a name (found 2026-12-04 17:31 with the monster bars probe).
void push_guid(lua_State* L, const uint8_t* b) {
    char s[40];
    std::snprintf(s, sizeof s, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[3], b[2], b[1], b[0], b[5],
                  b[4], b[7], b[6], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    lua_pushstring(L, s);
}

Host::Impl* impl(lua_State* L) { return Host::Impl::of(L); }

// the type's short name as a C string (the descriptor keeps it NUL-terminated): for errors, which must not have a C++
// object alive when they are raised
const char* cname(gt::Type t) {
    size_t n = 0;
    const char* s = gt::name(t, &n);
    return s ? s : "?";
}

void push_ref(lua_State* L, uint8_t* p, gt::Type t, bool ro) {
    auto* r = static_cast<Ref*>(lua_newuserdatauv(L, sizeof(Ref), 0));
    r->p = p;
    r->t = t;
    r->gen = impl(L)->gen;
    r->ro = ro ? 1 : 0;
    luaL_setmetatable(L, kRefMeta);
}

// pushes a value of type t at p: a number, boolean, text, or a view (struct, array). Returns false (nothing pushed)
// for a kind a script cannot read yet.
bool push_value(lua_State* L, uint8_t* p, gt::Type t, bool ro) {
    t = gt::resolve(t);
    const uint8_t k = gt::kind(t);
    switch (k) {
        case gt::kBool: lua_pushboolean(L, *p != 0); return true;
        case gt::kU8: case gt::kU16: case gt::kU32: lua_pushinteger(L, static_cast<lua_Integer>(read_unsigned(p, gt::size(t)))); return true;
        case gt::kS8: case gt::kS16: case gt::kS32: case gt::kS64: lua_pushinteger(L, static_cast<lua_Integer>(read_signed(p, gt::size(t)))); return true;
        case gt::kU64: push_u64(L, read_unsigned(p, 8)); return true;
        case gt::kF32: { float v; std::memcpy(&v, p, 4); lua_pushnumber(L, v); return true; }
        case gt::kF64: { double v; std::memcpy(&v, p, 8); lua_pushnumber(L, v); return true; }
        case gt::kEnum: {
            const uint8_t ik = gt::kind(gt::resolve(gt::inner(t)));
            const bool sgn = ik == gt::kS8 || ik == gt::kS16 || ik == gt::kS32 || ik == gt::kS64;
            if (sgn) lua_pushinteger(L, static_cast<lua_Integer>(read_signed(p, gt::size(t))));
            else push_u64(L, read_unsigned(p, gt::size(t)));
            return true;
        }
        case gt::kBits8: case gt::kBits16: case gt::kBits32: case gt::kBits64: push_u64(L, read_unsigned(p, gt::size(t))); return true;
        case gt::kGuid: case gt::kObjectReference: push_guid(L, p); return true;
        case gt::kStruct: {
            if (plain_struct(t)) {
                uint32_t off = 0;
                gt::Type ft = 0;
                return plain_field(t, &off, &ft) && push_value(L, p + off, ft, ro);
            }
            push_ref(L, p, t, ro);
            return true;
        }
        case gt::kStaticArray: push_ref(L, p, t, ro); return true;
        default: return false;  // dynamic arrays, strings, optionals, variants, blobs: not yet
    }
}

// ---- writing a value: EMF's checks and texts --------------------------------------------------------------------------

// writes the Lua value at idx into p as type t; an error text or "" (written)
std::string write_value(lua_State* L, int idx, uint8_t* p, gt::Type t) {
    t = gt::resolve(t);
    const uint8_t k = gt::kind(t);
    const uint32_t size = gt::size(t);
    if (k == gt::kBool) {
        if (!lua_isboolean(L, idx)) return "needs true or false";
        *p = lua_toboolean(L, idx) ? 1 : 0;
        return "";
    }
    if (k == gt::kF32 || k == gt::kF64) {
        if (lua_type(L, idx) != LUA_TNUMBER) return "needs a number";
        const double v = lua_tonumber(L, idx);
        if (!std::isfinite(v)) return "needs a finite number (not NaN or infinity)";
        if (k == gt::kF32) {
            if (std::fabs(v) > FLT_MAX) return "too big for a 32-bit float";
            const float f = static_cast<float>(v);
            std::memcpy(p, &f, 4);
        } else {
            std::memcpy(p, &v, 8);
        }
        return "";
    }
    // (2026-12-13, the block-look cube research) a GUID or an ObjectReference (a resource named by its GUID, e.g.
    // VoxelModelResourceComponent.model) from its text, as reads give it
    if (k == gt::kGuid || k == gt::kObjectReference) {
        size_t n = 0;
        const char* s = lua_type(L, idx) == LUA_TSTRING ? lua_tolstring(L, idx, &n) : nullptr;
        uint8_t g[16];
        if (!s || !parse_guid(s, n, g)) return "needs a GUID text (xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx)";
        if (size != 16) return " field cannot be written from a script";
        std::memcpy(p, g, 16);
        return "";
    }
    if (k == gt::kStruct && plain_struct(t)) {
        uint32_t off = 0;
        gt::Type ft = 0;
        if (!plain_field(t, &off, &ft)) return " field cannot be written from a script";
        return write_value(L, idx, p + off, ft);
    }
    bool sgn = false;
    uint32_t bytes = size;
    switch (k) {
        case gt::kU8: case gt::kU16: case gt::kU32: case gt::kU64: case gt::kBits8: case gt::kBits16: case gt::kBits32: case gt::kBits64: break;
        case gt::kS8: case gt::kS16: case gt::kS32: case gt::kS64: sgn = true; break;
        case gt::kEnum: {
            const uint8_t ik = gt::kind(gt::resolve(gt::inner(t)));
            sgn = ik == gt::kS8 || ik == gt::kS16 || ik == gt::kS32 || ik == gt::kS64;
            break;
        }
        case gt::kStruct: return "is a struct: write its fields";
        case gt::kStaticArray: return "is an array: write its elements";
        default: return " field cannot be written from a script";
    }
    static const char* const kRangeU[9] = {"", "0 to 255", "0 to 65535", "", "0 to 4294967295", "", "", "", "0 to 2^64 - 1"};
    static const char* const kRangeS[9] = {"", "-128 to 127", "-32768 to 32767", "", "a 32-bit integer", "", "", "", "a 64-bit integer"};
    if (bytes != 1 && bytes != 2 && bytes != 4 && bytes != 8) return " field cannot be written from a script";
    const std::string range = sgn ? kRangeS[bytes] : kRangeU[bytes];
    if (lua_type(L, idx) != LUA_TNUMBER) return "needs a whole number (" + range + ")";
    if (lua_isinteger(L, idx)) {
        const lua_Integer v = lua_tointeger(L, idx);
        if (sgn) {
            const int64_t lo = bytes == 8 ? INT64_MIN : -(int64_t(1) << (bytes * 8 - 1)), hi = bytes == 8 ? INT64_MAX : (int64_t(1) << (bytes * 8 - 1)) - 1;
            if (v < lo || v > hi) return "out of range (" + range + ")";
        } else {
            if (v < 0 || (bytes < 8 && static_cast<uint64_t>(v) > (uint64_t(1) << (bytes * 8)) - 1)) return "out of range (" + range + ")";
        }
        std::memcpy(p, &v, bytes);  // little-endian: the low bytes
        return "";
    }
    const double d = lua_tonumber(L, idx);  // a float: whole and in range (a u64 above 2^63 comes as one)
    if (!std::isfinite(d) || std::floor(d) != d) return "needs a whole number (" + range + ")";
    if (!sgn && bytes == 8) {
        if (d < 0 || d >= 18446744073709551616.0) return "out of range (" + range + ")";
        const uint64_t v = static_cast<uint64_t>(d);
        std::memcpy(p, &v, 8);
        return "";
    }
    if (d < -9223372036854775808.0 || d >= 9223372036854775808.0) return "out of range (" + range + ")";
    lua_pushinteger(L, static_cast<lua_Integer>(d));
    std::string e = write_value(L, lua_gettop(L), p, t);
    lua_pop(L, 1);
    return e;
}

// ---- the views (struct, array) ----------------------------------------------------------------------------------------

Ref* check_ref(lua_State* L) {
    Ref* r = static_cast<Ref*>(luaL_checkudata(L, 1, kRefMeta));
    if (r->gen != impl(L)->gen)
        luaL_error(L, "%s: game data can only be used during the callback that got it (keep ids, not components)", cname(r->t));
    return r;
}

// the element of an array view, or a field of a struct view: its address and type; an error text or ""
std::string locate(lua_State* L, Ref* r, int key, uint8_t** p, gt::Type* t, std::string* label) {
    const std::string tn = type_name(r->t);
    if (gt::kind(r->t) == gt::kStaticArray) {
        const uint32_t n = gt::elements(r->t);
        if (!lua_isinteger(L, key)) return tn + ": an array takes the indexes 1.." + std::to_string(n);
        const lua_Integer i = lua_tointeger(L, key);
        if (i < 1 || i > static_cast<lua_Integer>(n)) {
            char b[96];
            std::snprintf(b, sizeof b, "index %lld is outside 1..%u", static_cast<long long>(i), n);
            return b;
        }
        const gt::Type et = gt::inner(r->t);
        *p = r->p + static_cast<size_t>(i - 1) * gt::size(et);
        *t = et;
        *label = tn + "[" + std::to_string(static_cast<long long>(i)) + "]";
        return "";
    }
    size_t len = 0;
    const char* name = lua_type(L, key) == LUA_TSTRING ? lua_tolstring(L, key, &len) : nullptr;
    uint32_t off = 0;
    gt::Type ft = 0;
    if (!name || !gt::member(r->t, name, len, &off, &ft)) {
        const char* shown = name ? name : luaL_typename(L, key);
        return tn + " has no field " + shown;
    }
    *p = r->p + off;
    *t = ft;
    *label = tn + "." + std::string(name, len);
    return "";
}

int ref_index(lua_State* L) {
    Ref* r = check_ref(L);
    uint8_t* p = nullptr;
    gt::Type t = 0;
    bool pushed = false;
    bool raise = false;
    {
        std::string label;
        const std::string err = locate(L, r, 2, &p, &t, &label);
        if (!err.empty()) {
            lua_pushlstring(L, err.data(), err.size());
            raise = true;
        } else if (push_value(L, p, t, r->ro != 0)) {
            pushed = true;
        } else {
            const std::string e = label + ": a " + type_name(gt::resolve(t)) + " cannot be read from a script yet";
            lua_pushlstring(L, e.data(), e.size());
            raise = true;
        }
    }
    if (raise) return lua_error(L);
    return pushed ? 1 : 0;
}

int ref_newindex(lua_State* L) {
    Ref* r = check_ref(L);
    bool raise = false;
    {
        uint8_t* p = nullptr;
        gt::Type t = 0;
        std::string label;
        std::string err = locate(L, r, 2, &p, &t, &label);
        if (err.empty() && r->ro) err = "template data is read-only (" + label + ")";
        if (err.empty()) {
            const std::string w = write_value(L, 3, p, t);
            if (w == "is a struct: write its fields") err = label + " is a struct: write its fields";
            else if (w == "is an array: write its elements") err = label + " is an array: write its elements (" + label + "[1] = ...)";
            else if (w == " field cannot be written from a script") err = label + ": this" + w;
            else if (!w.empty()) err = label + " " + w;
        }
        if (!err.empty()) {
            lua_pushlstring(L, err.data(), err.size());
            raise = true;
        }
    }
    if (raise) return lua_error(L);
    return 0;
}

int ref_len(lua_State* L) {
    Ref* r = check_ref(L);
    if (gt::kind(r->t) != gt::kStaticArray) return luaL_error(L, "%s is a struct, not an array", cname(r->t));
    lua_pushinteger(L, gt::elements(r->t));
    return 1;
}

int ref_tostring(lua_State* L) {
    Ref* r = static_cast<Ref*>(luaL_checkudata(L, 1, kRefMeta));
    lua_pushfstring(L, "%s (%s)", cname(r->t), r->ro ? "template data" : "game data");
    return 1;
}

// ---- world methods -----------------------------------------------------------------------------------------------------

uintptr_t world_of(lua_State* L) {
    struct WorldUd { uintptr_t handle; };
    return static_cast<WorldUd*>(luaL_checkudata(L, 1, "fklua.world"))->handle;
}

// a component type by name; raises EMF's errors
gt::Type component_type(lua_State* L, int idx) {
    const char* name = luaL_checkstring(L, idx);
    const gt::Type t = gt::find(name);
    if (!t) luaL_error(L, "no type named %s", name);
    if (!gt::is_component(t)) luaL_error(L, "%s is not a component", name);
    return t;
}

int get_or_template(lua_State* L, bool tmpl) {
    const uintptr_t w = world_of(L);
    const gt::Type t = component_type(L, 2);
    const lua_Integer id = luaL_checkinteger(L, 3);
    uint64_t size = 0;
    Backend& be = impl(L)->be;
    void* p = tmpl ? const_cast<void*>(be.template_component(w, gt::hash(t), static_cast<uint32_t>(id), &size))
                   : be.component(w, gt::hash(t), static_cast<uint32_t>(id), &size);
    if (!p) {
        lua_pushnil(L);
        return 1;
    }
    if (size && size != gt::size(t))
        return luaL_error(L, "%s has %d bytes in the game, not %d (a game update?)", cname(t), static_cast<int>(size), static_cast<int>(gt::size(t)));
    push_ref(L, static_cast<uint8_t*>(p), t, tmpl);
    return 1;
}
int w_get(lua_State* L) { return get_or_template(L, false); }
int w_template(lua_State* L) { return get_or_template(L, true); }

int w_position(lua_State* L) {  // x, y, z in metres, or nil
    const uintptr_t w = world_of(L);
    const lua_Integer id = luaL_checkinteger(L, 2);
    static const gt::Type ct = gt::find("keen::ecs::CurrentTransform");
    static const int ox = gt::field("keen::ecs::CurrentTransform", "transform.position.x");
    static const int oy = gt::field("keen::ecs::CurrentTransform", "transform.position.y");
    static const int oz = gt::field("keen::ecs::CurrentTransform", "transform.position.z");
    if (!ct || ox < 0 || oy < 0 || oz < 0) return luaL_error(L, "world:position: CurrentTransform's position is not in this game's types");
    uint64_t size = 0;
    const uint8_t* p = static_cast<const uint8_t*>(impl(L)->be.component(w, gt::hash(ct), static_cast<uint32_t>(id), &size));
    if (!p) {
        lua_pushnil(L);
        return 1;
    }
    constexpr double kMetre = 4294967296.0;  // the game's fixed point: 1 m = 2^32
    lua_pushnumber(L, static_cast<double>(read_signed(p + ox, 8)) / kMetre);
    lua_pushnumber(L, static_cast<double>(read_signed(p + oy, 8)) / kMetre);
    lua_pushnumber(L, static_cast<double>(read_signed(p + oz, 8)) / kMetre);
    return 3;
}

int w_account(lua_State* L) {  // a player entity's account, server world only
    const uintptr_t w = world_of(L);
    const lua_Integer id = luaL_checkinteger(L, 2);
    Host::Impl* I = impl(L);
    if (I->be.world_kind(w) != 0 || I->accounts_session != I->be.session()) {
        lua_pushnil(L);
        return 1;
    }
    const auto it = I->accounts.find(static_cast<uint32_t>(id));
    if (it == I->accounts.end()) {
        lua_pushnil(L);
        return 1;
    }
    const std::string a = account_text(it->second);
    lua_pushlstring(L, a.data(), a.size());
    return 1;
}

// ---- health and attributes (lua.md 1.5): the game's replicated values ---------------------------------------------------
// EMF reads health through the game's attribute registry (attribute_get) and falls back to the replicated
// NetworkHealth; on game build 1313305 its attribute functions are one of the broken parts, so EMF gives NetworkHealth
// today and nil for every other attribute. FlameKit reads the game's own replicated components: NetworkHealth (health,
// healthMax), NetworkStamina (stamina, staminaMax), NetworkLevel (level). Mana and XP have no replicated copy: their
// slots in the attribute storage (Mana, Experience) are not known yet, so they read nil, as under EMF now.

// an unsigned field (one level: "health") of a component of the entity; false if the entity has none. Why not is
// logged once per component and reason (the first live test, 14:46: the party list had no health and no level).
bool read_component_u(lua_State* L, uintptr_t w, uint32_t id, const char* type, const char* field, uint64_t* out) {
    Host::Impl* I = impl(L);
    const gt::Type t = gt::find(type);
    uint32_t off = 0;
    gt::Type ft = 0;
    if (!t || !gt::member(t, field, std::strlen(field), &off, &ft)) {
        note_missing(I, std::string("health/attributes: ") + type + "." + field + " is not in this game's types");
        return false;
    }
    uint64_t size = 0;
    const auto* p = static_cast<const uint8_t*>(I->be.component(w, gt::hash(t), id, &size));
    if (!p) {
        note_missing(I, std::string("health/attributes: the game gave no ") + type + " for entity " + std::to_string(id) + " (" +
                            (I->be.world_kind(w) == 0 ? "server" : "client") + " world; said once per component)");
        return false;
    }
    if (size && size != gt::size(t)) {
        note_missing(I, std::string("health/attributes: ") + type + " has " + std::to_string(size) + " bytes in the game, not " +
                            std::to_string(gt::size(t)));
        return false;
    }
    *out = read_unsigned(p + off, gt::size(gt::resolve(ft)));
    return true;
}
// slot `i` of an attribute component's dataStorage (Health, Level, ...: the server's own copy); false if none
bool read_storage(lua_State* L, uintptr_t w, uint32_t id, const char* type, uint32_t i, int64_t* out) {
    Host::Impl* I = impl(L);
    const gt::Type t = gt::find(type);
    uint32_t off = 0;
    gt::Type ft = 0;
    if (!t || !gt::member(t, "dataStorage", 11, &off, &ft)) return false;
    ft = gt::resolve(ft);
    const gt::Type el = gt::resolve(gt::inner(ft));
    const uint32_t es = gt::size(el);
    if (gt::kind(ft) != gt::kStaticArray || i >= gt::elements(ft) || (es != 4 && es != 2 && es != 1)) return false;
    uint64_t size = 0;
    const auto* p = static_cast<const uint8_t*>(I->be.component(w, gt::hash(t), id, &size));
    if (!p || (size && size != gt::size(t))) return false;
    const uint8_t k = gt::kind(el);
    const bool is_signed = k == 0x03 || k == 0x05 || k == 0x07 || k == 0x09;
    *out = is_signed ? read_signed(p + off + i * es, es) : static_cast<int64_t>(read_unsigned(p + off + i * es, es));
    return true;
}

// slots `cs` (now) and `ms` (the maximum) of an attribute component's dataStorage on the server; false if there is none.
// Each entity's slots are logged when they change, at most 12 lines per component (to confirm which slot is which).
bool storage_pair(lua_State* L, uintptr_t w, uint32_t id, const char* type, uint32_t cs, uint32_t ms, int64_t* c, int64_t* m) {
    std::string slots;
    int64_t v[8] = {};
    uint32_t n = 0;
    for (; n < 8 && read_storage(L, w, id, type, n, &v[n]); ++n) slots += (n ? "," : "") + std::to_string(v[n]);
    if (n <= cs || n <= ms) return false;
    static std::map<std::string, std::string> last;
    static std::map<std::string, int> lines;
    const std::string key = std::string(type) + "|" + std::to_string(id);
    if (last[key] != slots && lines[type] < 12) {
        ++lines[type];
        impl(L)->log(std::string("health/attributes: ") + type + " of entity " + std::to_string(id) + ": [" + slots + "] (slot " +
                     std::to_string(cs) + " now, slot " + std::to_string(ms) + " the maximum; logged when it changes, 12 lines at most)");
    }
    last[key] = slots;
    *c = v[cs];
    *m = v[ms];
    if (*c < 0 || *m <= 0) return false;
    if (*c > *m) *m = *c;
    return true;
}

int l_health(lua_State* L) {  // health(world, id): current, maximum; nil when the entity has none
    const uintptr_t w = world_of(L);
    const lua_Integer id = luaL_checkinteger(L, 2);
    uint64_t cur = 0, max = 0;
    if (read_component_u(L, w, static_cast<uint32_t>(id), "keen::ecs::NetworkHealth", "health", &cur) &&
        read_component_u(L, w, static_cast<uint32_t>(id), "keen::ecs::NetworkHealth", "healthMax", &max)) {
        lua_pushinteger(L, static_cast<lua_Integer>(cur));
        lua_pushinteger(L, static_cast<lua_Integer>(max));
        return 2;
    }
    int64_t c = 0, m = 0;
    // (part 2) the game's own attribute registry, as EMF did (attribute_get health / max_health)
    if (impl(L)->be.world_kind(w) == 0 && impl(L)->be.attribute_get(w, static_cast<uint32_t>(id), 0x8EB84995u, &c) &&
        impl(L)->be.attribute_get(w, static_cast<uint32_t>(id), 0xDC8358BEu, &m) && m > 0) {
        lua_pushinteger(L, static_cast<lua_Integer>(c));
        lua_pushinteger(L, static_cast<lua_Integer>(m));
        return 2;
    }
    // the server's own Health. A player on 1313305 (15:22): [2605,0,1400,1205,0,800,104,2605] at full health, a
    // mini-boss (EMF): [1498,0,1498,0,0,0,0,1498]: slot 0 now, slot 7 the maximum (= slot 2 + slot 3 in both)
    if (impl(L)->be.world_kind(w) == 0 && storage_pair(L, w, static_cast<uint32_t>(id), "keen::ecs::Health", 0, 7, &c, &m)) {
        lua_pushinteger(L, static_cast<lua_Integer>(c));
        lua_pushinteger(L, static_cast<lua_Integer>(m));
        return 2;
    }
    lua_pushnil(L);
    return 1;
}

int l_attribute(lua_State* L) {  // attribute(world, id, attr): host only
    const uintptr_t w = world_of(L);
    const lua_Integer id = luaL_checkinteger(L, 2);
    static const char* const kNames[] = {"health", "max_health", "stamina", "max_stamina", "mana", "max_mana", "xp_pending", "xp", "xp_required", "level"};
    const char* attr = nullptr;
    if (lua_type(L, 3) == LUA_TSTRING) {
        attr = lua_tostring(L, 3);
        bool known = false;
        for (const char* n : kNames) known = known || std::strcmp(n, attr) == 0;
        if (!known)
            return luaL_error(L, "unknown attribute '%s' (health, max_health, stamina, max_stamina, mana, max_mana, xp_pending, xp, "
                                 "xp_required, level, or an attribute id)", attr);
    } else {
        luaL_checkinteger(L, 3);  // an attribute id
    }
    Host::Impl* I = impl(L);
    if (I->be.world_kind(w) != 0) {  // host only
        lua_pushnil(L);
        return 1;
    }
    {  // (part 2) the game's own attribute registry: the attribute's slot in the entity's Health / Stamina / Mana
        struct A { const char* name; uint32_t id; };
        static const A kIds[] = {{"health", 0x8EB84995u}, {"max_health", 0xDC8358BEu}, {"stamina", 0x04B6AA8Bu},
                                 {"max_stamina", 0xF443C410u}, {"mana", 0x6AA2574Eu}, {"max_mana", 0x17536777u}};
        uint32_t aid = 0;
        if (attr) {
            for (const A& a : kIds)
                if (std::strcmp(a.name, attr) == 0) aid = a.id;
        } else {
            aid = static_cast<uint32_t>(lua_tointeger(L, 3));
        }
        int64_t v = 0;
        if (aid && I->be.attribute_get(w, static_cast<uint32_t>(id), aid, &v)) {
            lua_pushinteger(L, static_cast<lua_Integer>(v));
            return 1;
        }
    }
    struct Src { const char* name; const char* type; const char* field; };
    static const Src kSrc[] = {{"health", "keen::ecs::NetworkHealth", "health"},     {"max_health", "keen::ecs::NetworkHealth", "healthMax"},
                               {"stamina", "keen::ecs::NetworkStamina", "stamina"}, {"max_stamina", "keen::ecs::NetworkStamina", "staminaMax"},
                               {"level", "keen::ecs::NetworkLevel", "level"}};
    for (const Src& s : kSrc) {
        if (!attr || std::strcmp(attr, s.name) != 0) continue;
        uint64_t v = 0;
        if (!read_component_u(L, w, static_cast<uint32_t>(id), s.type, s.field, &v)) {
            int64_t lv = 0;  // the level: the server's own Level component (slot 0, as features/spawn_nodes.lua reads it)
            if (std::strcmp(s.name, "level") == 0 && read_storage(L, w, static_cast<uint32_t>(id), "keen::ecs::Level", 0, &lv) && lv > 0) {
                note_missing(I, "emf.attribute: the level from the server's Level component (NetworkLevel was not there; said once)");
                lua_pushinteger(L, static_cast<lua_Integer>(lv));
                return 1;
            }
            if (std::strcmp(s.name, "level") == 0) {
                lua_pushnil(L);
                return 1;
            }
            break;  // health, stamina: the server's attribute storage below
        }
        lua_pushinteger(L, static_cast<lua_Integer>(v));
        return 1;
    }
    if (attr) {
        // the server's own attribute storage (a player on 1313305 has no NetworkHealth / NetworkStamina): Health and
        // Stamina slot 0 now, slot 7 the maximum (Health at full: [2605,0,1400,1205,0,800,104,2605]); Mana slot 0 /
        // slot 1 (at full: [483,483,80,800,500,0,420,63]). Stamina slot 0 / slot 2 (seen falling 592, 591, 590 with slot 2 at 592); Mana's maximum slot is a guess: storage_pair
        // logs the slots while they change
        struct St { const char* now; const char* max; const char* type; uint32_t cs, ms; };
        static const St kSt[] = {{"health", "max_health", "keen::ecs::Health", 0, 7},
                                 {"stamina", "max_stamina", "keen::ecs::Stamina", 0, 2},  // (15:54 live: [592,0,592,2000,...] falling 592, 591, ...)
                                 {"mana", "max_mana", "keen::ecs::Mana", 0, 1}};
        for (const St& st : kSt) {
            const bool is_max = std::strcmp(attr, st.max) == 0;
            if (!is_max && std::strcmp(attr, st.now) != 0) continue;
            int64_t c = 0, m = 0;
            if (storage_pair(L, w, static_cast<uint32_t>(id), st.type, st.cs, st.ms, &c, &m)) {
                lua_pushinteger(L, static_cast<lua_Integer>(is_max ? m : c));
                return 1;
            }
        }
    }
    {
        const std::string what = std::string("emf.attribute: '") + (attr ? attr : "(an attribute id)") +
                                 "' is not readable in FlameKit's Lua host yet (nil; EMF's attribute functions do not work on this game build either)";
        note_missing(I, what);
    }
    lua_pushnil(L);
    return 1;
}

// ---- events as tables ---------------------------------------------------------------------------------------------------

int struct_index_error(lua_State* L) {  // upvalue 1: the type's name
    if (lua_type(L, 2) == LUA_TSTRING)
        return luaL_error(L, "%s has no field %s", lua_tostring(L, lua_upvalueindex(1)), lua_tostring(L, 2));
    return 0;
}
void push_struct_meta(lua_State* L, gt::Type t) {  // one metatable per type: an unknown name is an error
    lua_getfield(L, LUA_REGISTRYINDEX, kStructMetas);
    lua_rawgetp(L, -1, reinterpret_cast<void*>(t));
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        const std::string n = type_name(t);
        lua_createtable(L, 0, 2);
        lua_pushlstring(L, n.data(), n.size());
        lua_pushcclosure(L, struct_index_error, 1);
        lua_setfield(L, -2, "__index");
        lua_pushfstring(L, "emf.struct.%s", n.c_str());
        lua_setfield(L, -2, "__name");
        lua_pushvalue(L, -1);
        lua_rawsetp(L, -3, reinterpret_cast<void*>(t));
    }
    lua_remove(L, -2);
}

// pushes a copy of the value at p as plain Lua: tables for structs and arrays
void push_copy(lua_State* L, const uint8_t* p, gt::Type t, int depth) {
    t = gt::resolve(t);
    const uint8_t k = gt::kind(t);
    if (depth > 32 || !lua_checkstack(L, 8)) {
        lua_pushnil(L);
        return;
    }
    if (k == gt::kStruct && !plain_struct(t)) {
        const uint32_t n = gt::count_fields(t);
        lua_createtable(L, 0, static_cast<int>(n));
        for (uint32_t i = 0; i < n; ++i) {
            const char* fn;
            size_t len;
            uint32_t off;
            gt::Type ft;
            if (!gt::field_at(t, i, &fn, &len, &off, &ft)) continue;
            push_copy(L, p + off, ft, depth + 1);
            lua_pushlstring(L, fn, len);
            lua_insert(L, -2);
            lua_rawset(L, -3);
        }
        push_struct_meta(L, t);
        lua_setmetatable(L, -2);
        return;
    }
    if (k == gt::kStaticArray) {
        const uint32_t n = gt::elements(t);
        const gt::Type et = gt::inner(t);
        const uint32_t es = gt::size(et);
        lua_createtable(L, static_cast<int>(n), 0);
        for (uint32_t i = 0; i < n; ++i) {
            push_copy(L, p + size_t(i) * es, et, depth + 1);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return;
    }
    if (!push_value(L, const_cast<uint8_t*>(p), t, true)) lua_pushnil(L);
}

int l_on_event(lua_State* L) {  // on_event(name, fn [, "server"/"client"])
    const char* name = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    int kind = 0;
    if (!lua_isnoneornil(L, 3)) {
        const char* k = luaL_checkstring(L, 3);
        if (std::strcmp(k, "server") == 0) kind = 0;
        else if (std::strcmp(k, "client") == 0) kind = 2;
        else return luaL_error(L, "the world kind is \"server\" or \"client\", not \"%s\"", k);
    }
    const gt::Type t = gt::find(name);
    if (!t || !gt::is_event(t)) return luaL_error(L, "%s is not an engine event", name);
    Host::Impl* I = impl(L);
    const int id = ++I->next_event;
    lua_getfield(L, LUA_REGISTRYINDEX, kEvents);
    lua_pushvalue(L, 2);
    lua_rawseti(L, -2, id);
    lua_pop(L, 1);
    lua_getfield(L, LUA_REGISTRYINDEX, kEventTypes);
    lua_pushinteger(L, static_cast<lua_Integer>(t));
    lua_rawseti(L, -2, id);
    lua_pop(L, 1);
    bool ok;
    {
        ok = I->be.event_listen(kind, type_name(t), gt::size(t), id);
    }
    lua_pushboolean(L, ok);
    return 1;
}

// the event kinds argument: "server" (default) / "client"
int kind_arg(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx)) return 0;
    const char* k = luaL_checkstring(L, idx);
    if (std::strcmp(k, "server") == 0) return 0;
    if (std::strcmp(k, "client") == 0) return 2;
    return luaL_error(L, "the world kind is \"server\" or \"client\", not \"%s\"", k);
}

int l_emits(lua_State* L) {  // emits(names [, kind])
    luaL_checktype(L, 1, LUA_TTABLE);
    const int kind = kind_arg(L, 2);
    const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, 1));
    for (lua_Integer i = 1; i <= n; ++i) {  // all checked first
        lua_rawgeti(L, 1, i);
        const char* name = lua_tostring(L, -1);
        const gt::Type t = name ? gt::find(name) : 0;
        if (!t || !gt::is_event(t)) return luaL_error(L, "%s is not an engine event", name ? name : "?");
        lua_pop(L, 1);
    }
    Host::Impl* I = impl(L);
    bool ok;
    {
        std::vector<std::string> names;
        for (lua_Integer i = 1; i <= n; ++i) {
            lua_rawgeti(L, 1, i);
            names.push_back(type_name(gt::find(lua_tostring(L, -1))));
            lua_pop(L, 1);
        }
        ok = I->be.emits_add(kind, names);
        if (ok)
            for (const std::string& s : names) I->emits[std::to_string(kind) + "|" + s] = 1;
    }
    lua_pushboolean(L, ok);
    return 1;
}

// fills the zeroed bytes at p (type t) from the table at idx, marking each written byte in the mask (the same layout,
// at mask + (p - base)); an error text or ""
struct Marks { uint8_t* base; uint8_t* mask; };
std::string fill(lua_State* L, int idx, uint8_t* p, gt::Type t, const std::string& label, int depth, const Marks& mk) {
    t = gt::resolve(t);
    if (depth > 16) return label + ": nested too deep";
    idx = lua_absindex(L, idx);
    const bool array = gt::kind(t) == gt::kStaticArray;
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        uint8_t* fp = nullptr;
        gt::Type ft = 0;
        std::string fl;
        if (array) {
            const lua_Integer i = lua_isinteger(L, -2) ? lua_tointeger(L, -2) : 0;
            if (i < 1 || i > static_cast<lua_Integer>(gt::elements(t))) {
                lua_pop(L, 2);
                return label + ": index outside 1.." + std::to_string(gt::elements(t));
            }
            ft = gt::inner(t);
            fp = p + size_t(i - 1) * gt::size(ft);
            fl = label + "[" + std::to_string(static_cast<long long>(i)) + "]";
        } else {
            if (lua_type(L, -2) != LUA_TSTRING) {
                lua_pop(L, 2);
                return label + ": the keys are field names";
            }
            size_t len = 0;
            const char* fname = lua_tolstring(L, -2, &len);
            uint32_t off = 0;
            if (!gt::member(t, fname, len, &off, &ft)) {
                const std::string e = label + " has no field " + std::string(fname, len);
                lua_pop(L, 2);
                return e;
            }
            fp = p + off;
            fl = label + "." + std::string(fname, len);
        }
        const gt::Type rt = gt::resolve(ft);
        const bool nested = (gt::kind(rt) == gt::kStruct && !plain_struct(rt)) || gt::kind(rt) == gt::kStaticArray;
        std::string e;
        if (nested) {
            if (!lua_istable(L, -1)) e = fl + " is a struct: give a table of its fields";
            else e = fill(L, -1, fp, rt, fl, depth + 1, mk);
        } else {
            const int vt = lua_type(L, -1);
            if (vt != LUA_TBOOLEAN && vt != LUA_TNUMBER && vt != LUA_TSTRING) e = "field " + fl + ": give a boolean, number or text";
            else {
                const std::string w = write_value(L, -1, fp, ft);
                if (!w.empty()) e = fl + (w[0] == ' ' ? ":" + w : " " + w);
                else std::memset(mk.mask + (fp - mk.base), 1, gt::size(gt::resolve(ft)));
            }
        }
        lua_pop(L, 1);
        if (!e.empty()) {
            lua_pop(L, 1);
            return e;
        }
    }
    return "";
}

int l_emit(lua_State* L) {  // emit(kind, name, fields)
    const int kind = kind_arg(L, 1);
    const char* name = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TTABLE);
    const gt::Type t = gt::find(name);
    if (!t || !gt::is_event(t)) return luaL_error(L, "%s is not an engine event", name);
    Host::Impl* I = impl(L);
    bool raise = false;
    bool ok = false;
    {
        const std::string short_name = type_name(t);
        if (!I->emits.count(std::to_string(kind) + "|" + short_name)) {
            const std::string e = short_name + " is not in emf.emits (call emf.emits({'" + short_name + "'}) at the start of main.lua)";
            lua_pushlstring(L, e.data(), e.size());
            raise = true;
        } else {
            std::string bytes(gt::size(t), '\0'), mask(gt::size(t), '\0');
            const Marks mk{reinterpret_cast<uint8_t*>(bytes.data()), reinterpret_cast<uint8_t*>(mask.data())};
            const std::string e = fill(L, 3, mk.base, t, short_name, 0, mk);
            if (!e.empty()) {
                lua_pushlstring(L, e.data(), e.size());
                raise = true;
            } else {
                ok = I->be.emit_queue(kind, short_name, bytes, mask);  // false: too many waiting (the DLL logs it)
            }
        }
    }
    if (raise) return lua_error(L);
    lua_pushboolean(L, ok);
    return 1;
}

}  // namespace

void spawn_parts(lua_State* L, int idx, std::vector<SpawnPart>* out) {  // emf.spawn's components (lua.dll's texts)
    idx = lua_absindex(L, idx);
    luaL_checktype(L, idx, LUA_TTABLE);
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "emf.spawn: the components' keys are component names");
        const char* name = lua_tostring(L, -2);
        const gt::Type t = component_type(L, -2);  // "no type named X" / "X is not a component"
        if (type_name(t) == "CurrentTransform") luaL_error(L, "emf.spawn: x, y, z give CurrentTransform");
        if (out->size() >= 15) luaL_error(L, "emf.spawn: at most 15 components");
        if (!lua_istable(L, -1)) luaL_error(L, "emf.spawn: %s: give a table of its fields", name);
        SpawnPart part;
        part.hash = gt::hash(t);
        part.bytes.assign(gt::size(t), '\0');
        std::string mask(gt::size(t), '\0');
        const Marks mk{reinterpret_cast<uint8_t*>(part.bytes.data()), reinterpret_cast<uint8_t*>(mask.data())};
        const std::string e = fill(L, -1, mk.base, t, type_name(t), 0, mk);
        if (!e.empty()) {
            lua_pushlstring(L, e.data(), e.size());
            lua_error(L);
        }
        out->push_back(std::move(part));
        lua_pop(L, 1);
    }
}

void open_data(lua_State* L) {  // emf is on the top of the stack
    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, kEvents);
    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, kStructMetas);
    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, kEventTypes);
    luaL_newmetatable(L, kRefMeta);
    const luaL_Reg meta[] = {{"__index", ref_index}, {"__newindex", ref_newindex}, {"__len", ref_len}, {"__tostring", ref_tostring},
                             {nullptr, nullptr}};
    luaL_setfuncs(L, meta, 0);
    lua_pushliteral(L, "game data");
    lua_setfield(L, -2, "__name");
    lua_pop(L, 1);
    const luaL_Reg fns[] = {{"on_event", l_on_event}, {"emits", l_emits}, {"emit", l_emit}, {"health", l_health}, {"attribute", l_attribute},
                            {nullptr, nullptr}};
    luaL_setfuncs(L, fns, 0);
}

void open_world_data(lua_State* L) {  // the world methods table is on the top of the stack
    const luaL_Reg fns[] = {{"get", w_get}, {"template", w_template}, {"position", w_position}, {"account", w_account}, {nullptr, nullptr}};
    luaL_setfuncs(L, fns, 0);
}

void Host::event(int id, uintptr_t world, const void* data, uint32_t size) {
    Impl& I = *impl_;
    if (!I.ok || !data) return;
    std::lock_guard<std::recursive_mutex> lock(I.mu);
    WorldScope scope(I, world);
    lua_State* L = I.L;
    lua_getfield(L, LUA_REGISTRYINDEX, kEvents);
    lua_rawgeti(L, -1, id);
    lua_remove(L, -2);
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        return;
    }
    lua_getfield(L, LUA_REGISTRYINDEX, kEventTypes);  // the type the listener asked for
    lua_rawgeti(L, -1, id);
    const gt::Type t = static_cast<gt::Type>(lua_tointeger(L, -1));
    lua_pop(L, 2);
    if (!t || size < gt::size(t)) {
        lua_pop(L, 1);
        return;
    }
    push_world(L, world);
    push_copy(L, static_cast<const uint8_t*>(data), t, 0);
    I.call(2, "on_event");
}

}  // namespace fklua
