// fk_lua_json.cpp (2026-12-02, EMF replacement phase 2): emf.json for FlameKit's own Lua host, written to give the same
// text as EMF's lua.dll (checked against files EMF wrote: emf\config\flamekit\0001.txt):
//  - objects with their keys sorted, no spaces; an empty table is {} (EMF wrote "items":{} for an empty list);
//  - integers as integers, floats in the shortest form that reads back exactly, with ".0" when whole (0.0, 1.0,
//    1.2000000476837158, 1774.3192138671875);
//  - emf.json.null for null; nil, NaN/infinity, functions, other userdata, mixed or gapped keys, nesting deeper than 64
//    and text over 1 MiB are refused with EMF's own wording (the texts in EMF's lua.dll);
//  - the rules of EMF 0.6.19's docs/modding/lua.md "JSON (1.18)": bad input never raises, encode and decode give nil and
//    a message; metatables are ignored; a repeated key keeps its last value; a byte order mark is an error; -0 is 0.
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

extern "C" {
#include "../third_party/lua-5.4.9/lua.h"
#include "../third_party/lua-5.4.9/lauxlib.h"
}

#include "fk_lua_host.hpp"

namespace fklua {
namespace {

constexpr const char* kNullKey = "fklua.json.null";
constexpr size_t kMaxText = 1024 * 1024;
constexpr int kMaxDepth = 64;

void push_null(lua_State* L) { lua_getfield(L, LUA_REGISTRYINDEX, kNullKey); }

bool is_null(lua_State* L, int idx) {
    if (lua_type(L, idx) != LUA_TUSERDATA) return false;
    push_null(L);
    const bool same = lua_rawequal(L, idx, -1) != 0;
    lua_pop(L, 1);
    return same;
}

// ---- encode ---------------------------------------------------------------------------------------------------------

bool valid_utf8(const unsigned char* s, size_t n) {
    size_t i = 0;
    while (i < n) {
        const unsigned char c = s[i];
        size_t len = 0;
        uint32_t cp = 0;
        if (c < 0x80) { ++i; continue; }
        if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; }
        else return false;
        if (i + len > n) return false;
        for (size_t k = 1; k < len; ++k) {
            if ((s[i + k] & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (s[i + k] & 0x3F);
        }
        if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000) || cp > 0x10FFFF ||
            (cp >= 0xD800 && cp <= 0xDFFF))
            return false;
        i += len;
    }
    return true;
}

void put_string(std::string& out, const char* s, size_t n) {
    out.push_back('"');
    for (size_t i = 0; i < n; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
}

void put_float(std::string& out, double v) {
    char buf[40];
    for (int prec = 1; prec <= 17; ++prec) {
        std::snprintf(buf, sizeof buf, "%.*g", prec, v);
        if (std::strtod(buf, nullptr) == v) break;
    }
    out += buf;
    if (!std::strpbrk(buf, ".eEn")) out += ".0";  // a whole float stays a float: 1.0, not 1
}

struct Encoder {
    lua_State* L;
    std::string out;
    std::string error;

    bool fail(const std::string& why) {
        error = why;
        return false;
    }

    bool value(int idx, int depth) {
        idx = lua_absindex(L, idx);
        if (out.size() > kMaxText) return fail("the JSON text would be longer than 1 MiB");
        switch (lua_type(L, idx)) {
            case LUA_TNIL: return fail("nil cannot be written as JSON (use emf.json.null for null)");
            case LUA_TBOOLEAN: out += lua_toboolean(L, idx) ? "true" : "false"; return true;
            case LUA_TNUMBER:
                if (lua_isinteger(L, idx)) {
                    char buf[32];
                    std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(lua_tointeger(L, idx)));
                    out += buf;
                } else {
                    const double v = lua_tonumber(L, idx);
                    if (!std::isfinite(v)) return fail("NaN and infinity cannot be written as JSON");
                    put_float(out, v);
                }
                return true;
            case LUA_TSTRING: {
                size_t n = 0;
                const char* s = lua_tolstring(L, idx, &n);
                if (!valid_utf8(reinterpret_cast<const unsigned char*>(s), n)) return fail("a string is not valid UTF-8");
                put_string(out, s, n);
                return true;
            }
            case LUA_TUSERDATA:
                if (is_null(L, idx)) { out += "null"; return true; }
                return fail("a userdata cannot be written as JSON (only emf.json.null)");
            case LUA_TTABLE: return table(idx, depth);
            default: return fail(std::string(luaL_typename(L, idx)) + " cannot be written as JSON");
        }
    }

    bool table(int idx, int depth) {
        if (depth >= kMaxDepth) return fail("tables nest deeper than 64 levels (or refer to themselves)");
        if (!lua_checkstack(L, 8)) return fail("the table is too deep");
        // what keys does it have?
        lua_Integer count = 0, max_int = 0;
        bool ints = false, strs = false, other_key = false;
        lua_pushnil(L);
        while (lua_next(L, idx)) {
            lua_pop(L, 1);
            ++count;
            if (lua_type(L, -1) == LUA_TNUMBER && lua_isinteger(L, -1)) {
                ints = true;
                const lua_Integer k = lua_tointeger(L, -1);
                if (k < 1) other_key = true;
                if (k > max_int) max_int = k;
            } else if (lua_type(L, -1) == LUA_TSTRING) {
                strs = true;
            } else {
                other_key = true;
            }
        }
        if (count == 0) { out += "{}"; return true; }
        if (ints && strs)
            return fail("a table with both integer and string keys cannot be written as JSON (an array has only the keys 1..n, an object only string keys)");
        if (other_key || (ints && max_int != count))
            return fail("an integer key that is not part of 1..n cannot be written as JSON (an array has the keys 1..n, an object only string keys)");
        if (ints) {
            out.push_back('[');
            for (lua_Integer i = 1; i <= count; ++i) {
                if (i > 1) out.push_back(',');
                lua_rawgeti(L, idx, i);
                const bool ok = value(-1, depth + 1);
                lua_pop(L, 1);
                if (!ok) return false;
            }
            out.push_back(']');
            return true;
        }
        std::vector<std::string> keys;
        keys.reserve(static_cast<size_t>(count));
        lua_pushnil(L);
        while (lua_next(L, idx)) {
            lua_pop(L, 1);
            size_t n = 0;
            const char* s = lua_tolstring(L, -1, &n);  // a string key: no conversion of the key happens
            keys.emplace_back(s, n);
        }
        std::sort(keys.begin(), keys.end());
        out.push_back('{');
        bool first = true;
        for (const std::string& k : keys) {
            if (!valid_utf8(reinterpret_cast<const unsigned char*>(k.data()), k.size())) return fail("a string is not valid UTF-8");
            if (!first) out.push_back(',');
            first = false;
            put_string(out, k.data(), k.size());
            out.push_back(':');
            lua_pushlstring(L, k.data(), k.size());
            lua_rawget(L, idx);
            const bool ok = value(-1, depth + 1);
            lua_pop(L, 1);
            if (!ok) return false;
        }
        out.push_back('}');
        return true;
    }
};

// true: the text is on the stack; false: the error message is on the stack (no C++ object is alive when the caller
// raises it: Lua's errors are a longjmp)
bool encode_to_stack(lua_State* L) {
    Encoder e{L, {}, {}};
    if (!e.value(1, 0)) {
        const std::string msg = "emf.json.encode: " + e.error;
        lua_pushlstring(L, msg.data(), msg.size());
        return false;
    }
    if (e.out.size() > kMaxText) {
        lua_pushstring(L, "emf.json.encode: the JSON text would be longer than 1 MiB");
        return false;
    }
    lua_pushlstring(L, e.out.data(), e.out.size());
    return true;
}

// lua.md: "Bad input never raises a Lua error: encode and decode give nil and a message"
int l_encode(lua_State* L) {
    luaL_checkany(L, 1);  // a missing argument is a usage error, as for other emf functions
    lua_settop(L, 1);
    if (encode_to_stack(L)) return 1;
    lua_pushnil(L);
    lua_insert(L, -2);
    return 2;
}

// ---- decode ---------------------------------------------------------------------------------------------------------

struct Decoder {
    lua_State* L;
    const char* s;
    size_t n;
    size_t i = 0;
    std::string error;

    bool fail(const char* what) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "%s at byte %zu", what, i + 1);
        error = buf;
        return false;
    }
    void ws() {
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    }
    bool lit(const char* word) {
        const size_t len = std::strlen(word);
        if (n - i < len || std::memcmp(s + i, word, len) != 0) return fail("not JSON");
        i += len;
        return true;
    }
    static int hex(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
    bool hex4(uint32_t* v) {
        if (n - i < 4) return fail("a short \\u escape");
        uint32_t r = 0;
        for (int k = 0; k < 4; ++k) {
            const int h = hex(s[i + k]);
            if (h < 0) return fail("a bad \\u escape");
            r = (r << 4) | static_cast<uint32_t>(h);
        }
        i += 4;
        *v = r;
        return true;
    }
    static void put_utf8(std::string& o, uint32_t cp) {
        if (cp < 0x80) o.push_back(static_cast<char>(cp));
        else if (cp < 0x800) { o.push_back(static_cast<char>(0xC0 | (cp >> 6))); o.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
        else if (cp < 0x10000) {
            o.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            o.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            o.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            o.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            o.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            o.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            o.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    bool string(std::string& o) {
        ++i;  // the opening quote
        size_t start = i;
        while (true) {
            if (i >= n) return fail("a string without its closing quote");
            const unsigned char c = static_cast<unsigned char>(s[i]);
            if (c == '"') { o.append(s + start, i - start); ++i; break; }
            if (c < 0x20) return fail("a control character inside a string");
            if (c != '\\') { ++i; continue; }
            o.append(s + start, i - start);
            ++i;
            if (i >= n) return fail("a string without its closing quote");
            const char e = s[i++];
            switch (e) {
                case '"': o.push_back('"'); break;
                case '\\': o.push_back('\\'); break;
                case '/': o.push_back('/'); break;
                case 'b': o.push_back('\b'); break;
                case 'f': o.push_back('\f'); break;
                case 'n': o.push_back('\n'); break;
                case 'r': o.push_back('\r'); break;
                case 't': o.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!hex4(&cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        uint32_t lo = 0;
                        if (n - i < 2 || s[i] != '\\' || s[i + 1] != 'u') return fail("a lone surrogate in \\u");
                        i += 2;
                        if (!hex4(&lo)) return false;
                        if (lo < 0xDC00 || lo > 0xDFFF) return fail("a lone surrogate in \\u");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return fail("a lone surrogate in \\u");
                    }
                    put_utf8(o, cp);
                    break;
                }
                default: return fail("an unknown escape in a string");
            }
            start = i;
        }
        if (!valid_utf8(reinterpret_cast<const unsigned char*>(o.data()), o.size())) return fail("a string is not valid UTF-8");
        return true;
    }
    bool number() {
        const size_t start = i;
        bool is_float = false;
        if (s[i] == '-') ++i;
        if (i >= n || !(s[i] >= '0' && s[i] <= '9')) return fail("not JSON");
        if (s[i] == '0') ++i;
        else while (i < n && s[i] >= '0' && s[i] <= '9') ++i;
        if (i < n && s[i] == '.') {
            is_float = true;
            ++i;
            if (i >= n || !(s[i] >= '0' && s[i] <= '9')) return fail("a number without digits after the point");
            while (i < n && s[i] >= '0' && s[i] <= '9') ++i;
        }
        if (i < n && (s[i] == 'e' || s[i] == 'E')) {
            is_float = true;
            ++i;
            if (i < n && (s[i] == '+' || s[i] == '-')) ++i;
            if (i >= n || !(s[i] >= '0' && s[i] <= '9')) return fail("a number without digits in its exponent");
            while (i < n && s[i] >= '0' && s[i] <= '9') ++i;
        }
        const std::string text(s + start, i - start);
        if (!is_float) {
            errno = 0;
            char* end = nullptr;
            const long long v = std::strtoll(text.c_str(), &end, 10);
            if (errno == 0 && end && *end == '\0') {
                lua_pushinteger(L, static_cast<lua_Integer>(v));
                return true;
            }
        }
        lua_pushnumber(L, std::strtod(text.c_str(), nullptr));  // too big for an integer: a float, as Lua reads it
        return true;
    }
    bool value(int depth) {
        ws();
        if (i >= n) return fail("the text ends early");
        if (!lua_checkstack(L, 4)) return fail("too deep");
        const char c = s[i];
        if (c == '{') {
            if (depth >= kMaxDepth) return fail("objects and arrays nest deeper than 64 levels");
            ++i;
            lua_newtable(L);
            ws();
            if (i < n && s[i] == '}') { ++i; return true; }
            while (true) {
                ws();
                if (i >= n || s[i] != '"') return fail("an object key that is not a string");
                std::string key;
                if (!string(key)) return false;
                ws();
                if (i >= n || s[i] != ':') return fail("a ':' is missing");
                ++i;
                lua_pushlstring(L, key.data(), key.size());
                if (!value(depth + 1)) return false;
                lua_rawset(L, -3);
                ws();
                if (i < n && s[i] == ',') { ++i; continue; }
                if (i < n && s[i] == '}') { ++i; return true; }
                return fail("a ',' or '}' is missing");
            }
        }
        if (c == '[') {
            if (depth >= kMaxDepth) return fail("objects and arrays nest deeper than 64 levels");
            ++i;
            lua_newtable(L);
            ws();
            if (i < n && s[i] == ']') { ++i; return true; }
            lua_Integer k = 0;
            while (true) {
                if (!value(depth + 1)) return false;
                lua_rawseti(L, -2, ++k);
                ws();
                if (i < n && s[i] == ',') { ++i; continue; }
                if (i < n && s[i] == ']') { ++i; return true; }
                return fail("a ',' or ']' is missing");
            }
        }
        if (c == '"') {
            std::string v;
            if (!string(v)) return false;
            lua_pushlstring(L, v.data(), v.size());
            return true;
        }
        if (c == 't') { if (!lit("true")) return false; lua_pushboolean(L, 1); return true; }
        if (c == 'f') { if (!lit("false")) return false; lua_pushboolean(L, 0); return true; }
        if (c == 'n') { if (!lit("null")) return false; push_null(L); return true; }
        if (c == '-' || (c >= '0' && c <= '9')) return number();
        return fail("not JSON");
    }
};

int l_decode(lua_State* L) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, 1, &n);
    std::string error;
    if (json_decode_push(L, s, n, &error)) return 1;
    const std::string msg = "emf.json.decode: " + error;
    lua_pushnil(L);
    lua_pushlstring(L, msg.data(), msg.size());
    return 2;
}

int l_null_tostring(lua_State* L) {
    lua_pushliteral(L, "emf.json.null");
    return 1;
}

}  // namespace

bool json_decode_push(lua_State* L, const char* text, size_t len, std::string* error) {
    if (len > kMaxText) {
        if (error) *error = "the JSON text is longer than 1 MiB";
        return false;
    }
    const int top = lua_gettop(L);
    Decoder d{L, text, len, 0, {}};
    bool ok = d.value(0);
    if (ok) {
        d.ws();
        if (d.i != d.n) ok = d.fail("more text after the JSON value");
    }
    if (!ok) {
        lua_settop(L, top);
        if (error) *error = d.error;
        return false;
    }
    lua_settop(L, top + 1);  // only the value
    return true;
}

void open_json(lua_State* L) {
    // the null value: one userdata for the life of the state
    lua_getfield(L, LUA_REGISTRYINDEX, kNullKey);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_newuserdatauv(L, 0, 0);
        lua_newtable(L);
        lua_pushcfunction(L, l_null_tostring);
        lua_setfield(L, -2, "__tostring");
        lua_pushliteral(L, "emf.json.null");
        lua_setfield(L, -2, "__name");
        lua_setmetatable(L, -2);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, kNullKey);
    }
    lua_newtable(L);
    lua_insert(L, -2);
    lua_setfield(L, -2, "null");
    lua_pushcfunction(L, l_encode);
    lua_setfield(L, -2, "encode");
    lua_pushcfunction(L, l_decode);
    lua_setfield(L, -2, "decode");
}

}  // namespace fklua
