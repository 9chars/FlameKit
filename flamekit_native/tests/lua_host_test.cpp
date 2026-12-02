// lua_host_test.cpp (2026-12-02): offline tests of FlameKit's own Lua host (src/fk_lua_host.*, fk_lua_json.cpp, Lua 5.4.9),
// with a fake Backend (no game, no EMF). Linux or Windows:
//   g++ -std=c++20 -O1 -DGT_TEST -I ../tools/gamedata/gt_test -I src tests/lua_host_test.cpp src/fk_lua_host.cpp src/fk_lua_json.cpp
//       src/fk_lua_game.cpp src/fk_lua_data.cpp src/game_types.cpp fk_lua_all.o -o lua_host_test
//   (fk_lua_all.o: g++ -std=c++20 -O1 -DLUA_USE_LINUX -c src/fk_lua_all.cpp: Lua compiled as C++)
//   ./lua_host_test <a scratch folder> [<a COPY of the flamekit folder>]
// The second argument: FlameKit's real main.lua is loaded once, to list the emf calls the host does not have yet.
// Prints "LUA HOST TESTS: ALL PASSED" or the failures.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "fk_lua_host.hpp"

#include "../third_party/lua-5.4.9/lua.h"

namespace fs = std::filesystem;
#ifdef GT_TEST
const void* g_test_base = nullptr;  // game_types.cpp off Windows: no exe mapped here, so no game types (lua_data_test has them)
#endif

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, what)                                              \
    do {                                                               \
        if (cond) { ++g_pass; }                                        \
        else { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, what); } \
    } while (0)

struct FakeBackend : fklua::Backend {
    std::vector<std::string> lines, replies;
    std::map<uintptr_t, int> kinds;
    std::map<std::string, std::string> settings;  // declared settings and their text
    std::vector<std::string> sets;
    std::atomic<uint32_t> tick_n{100};
    bool quiet = false;
    void log(const std::string& line) override {
        lines.push_back(line);
        if (!quiet) std::printf("  [log] %s\n", line.c_str());
    }
    void reply(const std::string& line) override { replies.push_back(line); }
    double now_ms() override {
        using namespace std::chrono;
        return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
    }
    int world_kind(uintptr_t w) override { auto it = kinds.find(w); return it == kinds.end() ? -1 : it->second; }
    uint32_t world_tick(uintptr_t) override { return ++tick_n; }
    bool setting_text(const std::string& key, std::string* v) override {
        auto it = settings.find(key);
        if (it == settings.end()) return false;
        *v = it->second;
        return true;
    }
    bool setting_set(const std::string& key, const std::string& v) override {
        sets.push_back(key + "=" + v);
        if (!settings.count(key)) return false;
        settings[key] = v;
        return true;
    }
    // the game's calls (fk_lua_game.cpp)
    std::vector<std::string> commands, sent;
    std::vector<fklua::NetChannel> channels;
    std::string data_pending;  // the next world_data_poll hands it over once
    bool data_ready = false;
    std::vector<std::string> data_saved;
    std::map<uint64_t, std::string> pdata;
    uint32_t session() override { return 7; }
    std::string session_token() override { return "tok-7"; }
    uint32_t local_player() override { return 42; }
    bool request_save() override { return true; }
    bool command_add(const std::string& name, const std::string& help, bool players, int id) override {
        commands.push_back(name + "|" + help + "|" + (players ? "players" : "admins") + "|" + std::to_string(id));
        return name != "fk_test.taken";
    }
    bool net_channel(const fklua::NetChannel& c) override { channels.push_back(c); return true; }
    bool net_to_server(const std::string& ch, const std::string& d) override { sent.push_back("server " + ch + " " + d); return true; }
    bool net_to_player(uintptr_t w, uint32_t p, const std::string& ch, const std::string& d) override {
        sent.push_back("player " + std::to_string(w) + " " + std::to_string(p) + " " + ch + " " + std::to_string(d.size()));
        return true;
    }
    uint32_t net_to_players(uintptr_t, const std::string& ch, const std::string&) override { sent.push_back("all " + ch); return 3; }
    uint32_t net_peer(uintptr_t w, uint32_t p, const std::string& ch) override { return w == 0 && p == 0 && ch == "ch" ? 5 : 2; }
    bool world_data_poll(std::string* text) override {
        if (!data_ready) return false;
        data_ready = false;
        *text = data_pending;
        return true;
    }
    bool world_data_save(const std::string& text) override { data_saved.push_back(text); return true; }
    bool player_data(uint64_t a, std::string* text) override {
        auto it = pdata.find(a);
        if (it == pdata.end()) { text->clear(); return true; }  // "" when none
        *text = it->second;
        return true;
    }
    bool player_data_save(uint64_t a, const std::string& text) override { pdata[a] = text; return true; }
    bool players_available() override { return true; }
    bool hits_available() override { return false; }  // as EMF 0.6.19 on game build 1313305: the hit hook is off
    bool chat_available() override { return true; }
    std::map<std::string, uint32_t> key_codes = {{"F7", 0x76}, {"G", 0x47}, {"Space", 0x20}, {"P", 0x50}};
    std::map<uint32_t, bool> held;
    bool server_here = true;
    uint32_t key_code(const std::string& n) override { auto it = key_codes.find(n); return it == key_codes.end() ? 0 : it->second; }
    bool key_held(uint32_t c) override { return held[c]; }
    bool hosts_server() override { return server_here; }
    void entities(uintptr_t, std::vector<uint32_t>* out) override { *out = {1, 2, 900, 65000}; }
    bool player_name(uintptr_t w, uint32_t p, std::string* out) override { if (w != 0x1000 || p != 3) return false; *out = "SteamName"; return true; }
    bool character_name(uintptr_t w, uint32_t p, std::string* out) override { if (w != 0x1000 || p != 3) return false; *out = "Midevil"; return true; }
    std::vector<fklua::BuffType> types_list() {
        fklua::BuffType wet; wet.id = 0xAC13C6C3u; wet.slot = 2; wet.apply = 1; wet.flags = 0x02; wet.default_ns = 600000000000ll; wet.follow_up = 0;
        wet.has_text = true; wet.name = "Wet"; wet.description = "You are wet.";
        fklua::BuffType stew; stew.id = 0x5555; stew.slot = 0; stew.apply = 2; stew.flags = 0x05; stew.default_ns = 1800000000000ll; stew.follow_up = 7;
        return {wet, stew};
    }
    void buff_types(uintptr_t, std::vector<fklua::BuffType>* out) override { *out = types_list(); }
    bool buff_type(uintptr_t, uint32_t id, fklua::BuffType* out) override {
        for (auto& t : types_list()) if (t.id == id) { *out = t; return true; }
        return false;
    }
    void buffs(uintptr_t, uint32_t e, std::vector<fklua::Buff>* out) override {
        if (e != 3) return;
        fklua::Buff a; a.type = 0xAC13C6C3u; a.entity = 7001; a.slot = 2; a.level = 0; a.total_ns = 600000000000ll; a.remaining_ns = 812400000000ll / 2;
        a.has_name = true; a.name = "Wet";
        fklua::Buff b; b.type = 0x5555; b.entity = 7002; b.slot = 0; b.cleansed = true; b.level = 12;  // times not known yet
        *out = {b, a};
    }
    bool logged(const std::string& part) const {
        for (const auto& l : lines) if (l.find(part) != std::string::npos) return true;
        return false;
    }
    size_t count(const std::string& part) const {
        size_t n = 0;
        for (const auto& l : lines) if (l.find(part) != std::string::npos) ++n;
        return n;
    }
};

static void write(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

// runs `code`, which must set the global `r` to a string; returns it ("ERR: ..." when the chunk failed)
static std::string eval(fklua::Host& h, const std::string& code) {
    std::string err;
    if (!h.run("r = nil\n" + code, &err)) return "ERR: " + err;
    lua_State* L = h.state();
    lua_getglobal(L, "r");
    std::string out = lua_tostring(L, -1) ? lua_tostring(L, -1) : "(nil)";
    lua_pop(L, 1);
    return out;
}

static void test_json(fklua::Host& h) {
    std::printf("-- json\n");
    auto e = [&](const std::string& lua) { return eval(h, "r = emf.json.encode(" + lua + ")"); };
    // the example in EMF's lua.md, word for word
    CHECK(e("{op = \"get\", args = {key = \"apple\"}, tags = {\"a\", \"b\"}}") == R"({"args":{"key":"apple"},"op":"get","tags":["a","b"]})", "lua.md example");
    // what EMF wrote into emf\config\flamekit\0001.txt: an empty list as {}, floats with .0 and in their shortest form
    CHECK(e("{items = {}, x = 1774.3192138671875, s = {0.0, 1.0, 1.2000000476837158}, n = 6}") ==
              R"({"items":{},"n":6,"s":[0.0,1.0,1.2000000476837158],"x":1774.3192138671875})", "EMF's number forms");
    CHECK(e("3.0") == "3.0" && e("-0.0") == "-0.0" && e("1e300") == "1e+300" && e("0.1") == "0.1", "floats");
    CHECK(e("math.maxinteger") == "9223372036854775807", "big integer");
    CHECK(e("\"q\\\"\\\\\\n\\t\\1/é\"") == "\"q\\\"\\\\\\n\\t\\u0001/é\"", "string escapes");
    CHECK(e("emf.json.null") == "null" && e("{a = emf.json.null}") == R"({"a":null})", "null");
    CHECK(e("true") == "true", "boolean");
    CHECK(e("setmetatable({}, {__index = {a = 1}})") == "{}", "metatables are ignored");
    auto refused = [&](const std::string& lua, const std::string& part) {
        const std::string r = eval(h, "local v, m = emf.json.encode(" + lua + ") r = (v == nil and m) or ('GOT ' .. tostring(v))");
        return r.find(part) != std::string::npos;
    };
    CHECK(refused("{1, 2, x = 3}", "both integer and string keys"), "mixed keys refused");
    CHECK(refused("{[1] = 1, [3] = 3}", "not part of 1..n"), "sparse list refused");
    CHECK(refused("{[1.5] = 1}", "not part of 1..n"), "float key refused");
    CHECK(refused("0/0", "NaN and infinity"), "NaN refused");
    CHECK(refused("print", "function cannot be written"), "function refused");
    CHECK(refused("io.stdout", "only emf.json.null"), "userdata refused");
    CHECK(refused("\"\\255\"", "not valid UTF-8"), "bad UTF-8 refused");
    CHECK(refused("(function() local t = {} t.t = t return t end)()", "deeper than 64"), "self reference refused");
    CHECK(eval(h, "local ok = pcall(emf.json.encode) r = tostring(ok)") == "false", "no argument: a usage error");

    auto d = [&](const std::string& json_lua, const std::string& expr) {
        return eval(h, "local v, m = emf.json.decode(" + json_lua + ") r = (v == nil) and ('NIL ' .. m) or tostring(" + expr + ")");
    };
    CHECK(d("'{\"a\":[1,2.5,\"x\",true,null],\"b\":{}}'", "math.type(v.a[1]) .. math.type(v.a[2]) .. v.a[3] .. tostring(v.a[4]) .. tostring(v.a[5] == emf.json.null) .. tostring(next(v.b))") ==
              "integerfloatxtruetruenil", "decode values");
    CHECK(d("'-0'", "math.type(v) .. v") == "integer0", "-0 is the integer 0");
    CHECK(d("'9223372036854775808'", "math.type(v)") == "float", "past 64 bits: a float");
    CHECK(d("'1e2'", "math.type(v)") == "float", "an exponent: a float");
    CHECK(d("5", "v") == "5", "a number argument");
    CHECK(d("'\"\\\\ud83d\\\\ude00\"'", "#v") == "4", "surrogate pair");
    CHECK(d("'\"\\\\ud83d\"'", "v").rfind("NIL", 0) == 0, "lone surrogate refused");
    CHECK(d("'{\"a\":1,\"a\":2}'", "v.a") == "2", "a repeated key keeps its last value");
    CHECK(d("'\\239\\187\\191{}'", "v").rfind("NIL", 0) == 0, "a byte order mark is an error");
    CHECK(d("'[1,]'", "v").rfind("NIL emf.json.decode:", 0) == 0, "bad JSON: nil and a message");
    CHECK(d("'{} x'", "v").rfind("NIL", 0) == 0, "text after the value");
    CHECK(d("string.rep('[', 65) .. string.rep(']', 65)", "v").rfind("NIL", 0) == 0, "65 levels refused");
    CHECK(d("string.rep('[', 64) .. string.rep(']', 64)", "type(v)") == "table", "64 levels fine");
    CHECK(eval(h, "r = tostring(emf.json.decode('null') == emf.json.null)") == "true", "decode null");
    CHECK(eval(h, "r = tostring(emf.json.decode(emf.json.encode({1,{a='b'}}))[2].a)") == "b", "round trip");
}

static void test_mod(const fs::path& scratch) {
    std::printf("-- a test mod\n");
    const fs::path dir = scratch / "testmod";
    fs::remove_all(dir);
    write(dir / "mod.json", "\xEF\xBB\xBF" R"({"id": "fk_test", "main": "main.lua", "settings": [
      {"key": "on", "type": "bool", "default": true},
      {"key": "size", "type": "slider", "min": 120, "max": 480, "step": 20, "default": 300},
      {"key": "scale", "type": "slider", "min": 0.5, "max": 2, "step": 0.25, "default": 1},
      {"key": "speed", "type": "float", "default": 1.5},
      {"key": "corner", "type": "select", "options": ["a", "b"], "default": "a"},
      {"key": "where", "type": "choice", "choices": ["x", "y"], "default": 1},
      {"key": "key", "type": "keybind", "default": "F4"},
      {"key": "later", "type": "bool", "default": false}]})");
    write(dir / "core" / "a.lua", "return { name = 'core.a', dir = emf.dir }\n");
    write(dir / "feat" / "init.lua", "return 'feat init'\n");
    write(dir / "bad.lua", "return = 1\n");
    write(dir / "data.txt", "line1\n");
    write(dir / "main.lua", R"(
local a = require("core.a")
assert(a.name == "core.a" and require("feat") == "feat init")
emf.log("main ran", 1, true, nil)
print("printed", 2)
emf.reply("replied")
order = {}
emf.on_tick(function(world) order[#order + 1] = "first" end)
emf.on_tick(function(world) order[#order + 1] = "second" error("boom in second") end)
emf.on_tick(function(world) order[#order + 1] = "third" last_world = world end)
emf.on_setting_changed(function(key) changed = (changed or "") .. key .. ";" end)
)");
    FakeBackend be;
    be.kinds = {{0x1000, 0}, {0x2000, 2}, {0x3000, 1}};
    be.settings = {{"on", "1"}, {"size", "300"}, {"scale", "1.25"}, {"speed", "1.5"}, {"corner", "b"}, {"where", "1"}, {"key", "F4"}};
    fklua::Options o;
    o.mod_dir = dir.string();
    fklua::Host h(be, o);
    CHECK(h.load(), "the test mod loads");
    CHECK(h.id() == "fk_test", "id from mod.json (with a UTF-8 BOM)");
    CHECK(be.logged("main ran 1 true nil") && be.logged("printed\t2"), "emf.log joins with spaces, print with tabs");
    CHECK(be.replies.empty() && be.logged("replied"), "emf.reply outside a command: a log line");
    CHECK(be.logged("main.lua ran in"), "the load line");

    std::printf("-- require, the sandbox\n");
    CHECK(eval(h, "r = emf.id .. '|' .. tostring(emf.dir == require('core.a').dir)") == "fk_test|true", "emf.id, emf.dir");
    CHECK(eval(h, "r = rawget(emf, 'host')") == "FlameKit", "emf.host: only FlameKit's host has it (main.lua's guard)");
    CHECK(eval(h, "local ok, m = pcall(require, 'bad') r = m").find("fk_test/bad.lua:1:") != std::string::npos, "a module that does not compile: named error");
    CHECK(eval(h, "local ok, m = pcall(require, 'nothere') r = m").find("no file 'fk_test/nothere.lua'") != std::string::npos, "a missing module");
    CHECK(eval(h, "r = tostring(os.exit) .. tostring(os.execute) .. tostring(io.popen) .. tostring(package.loadlib) .. tostring(debug.getinfo) .. type(debug.traceback) .. package.cpath") ==
              "nilnilnilnilnilfunction", "sandbox");
    CHECK(eval(h, "local f, m = load(string.dump(function() return 1 end)) r = tostring(f) .. ' ' .. tostring(m)").find("attempt to load a binary chunk") != std::string::npos, "bytecode refused by load");
    CHECK(eval(h, "local f, m = load('return 7') r = tostring(f())") == "7", "load of source still works");
    CHECK(eval(h, "local env = {x = 5} r = tostring(load('return x', 'n', 'b', env)())") == "5", "load with an env (mode forced to t)");
    CHECK(eval(h, "local f = io.open(emf.dir .. package.config:sub(1, 1) .. 'data.txt') r = f:read('l') f:close()") == "line1", "io.open in emf.dir");

    std::printf("-- settings\n");
    CHECK(eval(h, "r = tostring(emf.setting('on')) .. math.type(emf.setting('size')) .. emf.setting('size')") == "trueinteger300", "bool, whole slider");
    CHECK(eval(h, "r = math.type(emf.setting('scale')) .. emf.setting('scale') .. math.type(emf.setting('speed'))") == "float1.25float", "decimal slider, float");
    CHECK(eval(h, "r = emf.setting('corner') .. math.type(emf.setting('where')) .. emf.setting('where') .. emf.setting('key')") == "binteger1F4", "select, choice, keybind");
    CHECK(eval(h, "r = tostring(emf.setting('later'))") == "false", "declared in mod.json but not in EMF yet: false");
    CHECK(eval(h, "r = tostring(emf.setting('nope'))") == "nil" && be.count("\"nope\", which is not one of this mod's settings") == 1, "unknown setting: nil, logged once");
    eval(h, "r = tostring(emf.setting('nope'))");
    CHECK(be.count("\"nope\", which is not one of this mod's settings") == 1, "...only once");
    CHECK(eval(h, "r = tostring(emf.set_setting('on', false)) .. tostring(emf.set_setting('size', 340)) .. tostring(emf.set_setting('scale', 0.75))") == "truetruetrue", "set_setting");
    CHECK(be.settings["on"] == "0" && be.settings["size"] == "340" && be.settings["scale"] == "0.75", "set_setting writes EMF's text");
    CHECK(eval(h, "r = tostring(emf.setting('on'))") == "false", "read back");
    CHECK(eval(h, "local ok = pcall(emf.set_setting, 'on', {}) r = tostring(ok)") == "false", "a table is a usage error");

    std::printf("-- ticks, worlds\n");
    h.setting_changed("size");
    h.setting_changed("on");
    h.tick(0x1000);
    CHECK(eval(h, "r = table.concat(order, ',')") == "first,second,third", "every on_tick runs, an error ends only its own call");
    CHECK(be.logged("on_tick: fk_test/main.lua:9: boom in second") && be.logged("stack traceback"), "the error with its place and stack");
    CHECK(eval(h, "r = changed") == "size;on;", "setting changes come at the next tick, in order");
    CHECK(eval(h, "r = tostring(last_world:is_server()) .. tostring(last_world:is_client()) .. math.type(last_world:tick())") == "truefalseinteger", "world methods");
    eval(h, "first_world = last_world");
    h.tick(0x1000);
    CHECK(eval(h, "r = tostring(first_world == last_world)") == "true", "the same world object every step");
    CHECK(be.count("boom in second") == 1, "the same error again within a minute is not logged again");
    h.tick(0x2000);
    CHECK(eval(h, "r = tostring(last_world:is_client())") == "true", "client world");
    eval(h, "order = {}");
    h.tick(0x3000);
    CHECK(eval(h, "r = tostring(#order)") == "0", "the prediction world gets no on_tick");
    CHECK(eval(h, "local ok, m = pcall(function() return last_world:permissions(1) end) r = m").find("world:permissions is not in FlameKit's Lua host yet") != std::string::npos, "a world method not here yet: a clear error");
    CHECK(eval(h, "r = tostring(emf.spawn)") == "nil" && be.logged("emf.spawn is not in FlameKit's Lua host yet"), "an emf name not here yet: nil, logged");

    std::printf("-- the 250 ms stop, memory\n");
    be.quiet = true;
    eval(h, R"(emf.on_tick(function(world) if spin then spin = false while true do end end end))");
    eval(h, "spin = true");
    auto t0 = std::chrono::steady_clock::now();
    h.tick(0x1000);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(be.logged("the script ran longer than 250 ms (an endless loop?)") && ms < 1000, "an endless loop is stopped");
    eval(h, R"(

emf.on_tick(function(world) if spin2 then spin2 = false pcall(function() while true do end end) caught = true while true do end end end))");
    eval(h, "spin2 = true caught = false");
    size_t before = be.count("the script ran longer than 250 ms");
    h.tick(0x1000);
    CHECK(be.count("the script ran longer than 250 ms") == before + 1, "a pcall inside cannot keep the loop going");
    CHECK(eval(h, "r = tostring(caught)") == "true", "(the pcall returned, the loop after it was stopped too)");
    eval(h, R"(emf.on_tick(function(world) if spin3 then spin3 = false pcall(function() while true do end end) end end))");
    eval(h, "spin3 = true");
    before = be.lines.size();
    h.tick(0x1000);
    bool reported = false;
    for (size_t i = before; i < be.lines.size(); ++i) if (be.lines[i].find("ran longer than 250 ms") != std::string::npos) reported = true;
    CHECK(reported, "a stop caught by pcall is still reported");
    eval(h, "order = {}");
    h.tick(0x1000);
    CHECK(eval(h, "r = table.concat(order, ',')") == "first,second,third", "the mod keeps running after a stop");
    eval(h, R"(emf.on_tick(function(world) if eat then eat = false local t = {} for i = 1, 1e6 do t[i] = string.rep('x', 4194304) .. i end end end))");
    eval(h, "eat = true");
    h.tick(0x1000);
    CHECK(be.logged("not enough memory"), "the 256 MB cap");
    CHECK(eval(h, "collectgarbage() r = tostring(collectgarbage('count') < 65536)") == "true", "memory comes back after the call");
    be.quiet = false;

    std::printf("-- a client step while the server step is busy\n");
    eval(h, R"(emf.on_tick(function(world) if world:is_server() and busy then busy = false local t = os.clock() while os.clock() - t < 0.15 do end end
                                         if world:is_client() then client_steps = (client_steps or 0) + 1 end end))");
    eval(h, "busy = true client_steps = 0");
    std::thread server([&] { h.tick(0x1000); });
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    for (int i = 0; i < 5; ++i) h.tick(0x2000);  // skipped: the server step holds the mod
    server.join();
    CHECK(eval(h, "r = tostring(client_steps)") == "0", "client steps skipped while the server step runs");
    h.tick(0x2000);
    CHECK(eval(h, "r = tostring(client_steps)") == "1", "then the client step runs again");
}

static void test_game(const fs::path& scratch) {
    std::printf("-- the game's calls (session, commands, emf.net, data, players, hits)\n");
    const fs::path dir = scratch / "gamemod";
    fs::remove_all(dir);
    write(dir / "mod.json", R"({"id": "fk_test", "main": "main.lua", "settings": [
      {"key": "dump_key", "type": "keybind", "default": "F7"}, {"key": "none_key", "type": "keybind", "default": ""}]})");
    write(dir / "main.lua", R"(
got = {}
emf.on_key("dump_key", function(world) got.dump = (got.dump or 0) + 1 got.dump_server = world:is_server() end)
emf.on_key("P", function(world) got.p = (got.p or 0) + 1 end, "client")
emf.on_key("none_key", function(world) got.none = true end)
got.chat_ok = emf.on_chat(function(world, account, entity, text) got.chat = account .. "|" .. entity .. "|" .. text end)
ok_junk = emf.command("junk", "<add|remove>: your list", function(world, args)
  got.args = table.concat(args, ",")
  got.sender = emf.sender()
  emf.reply("reply in a command", 1)
end, {players = true})
ok_bare = emf.command("fk_test", ": the bare one", function(world, args) got.bare = #args end)
ok_long = emf.command("this_name_is_much_too_long_to_fit", "", function() end)
ok_taken = emf.command("taken", "", function() end)
ok_ch = emf.net.channel("ch", {version = 2, to = "both", max = 8000, per_10s = 50,
  on_server = function(world, from, data) got.server = {from = from, data = data, server = world:is_server()} end,
  on_player = function(world, from, data) got.player = data end})
emf.on_world_data(function(world, text) got.data = (got.data or "") .. "[" .. text .. "]" end)
got.joined_ok = emf.on_player_joined(function(world, p) got.joined = p end)
emf.on_player_died(function(world, p) got.died = p end)
got.hit_ok = emf.on_hit(function(world, hit) got.hits = (got.hits or 0) + 1 got.hit = hit end)
emf.on_hit(function(world, hit) got.shroud = (got.shroud or 0) + 1 end, {kinds = {"shroud", "fall"}})
emf.on_hit(function(world, hit) got.allk = (got.allk or 0) + 1 end, {kinds = "all"})
)");
    FakeBackend be;
    be.quiet = true;
    be.kinds = {{0x1000, 0}, {0x2000, 2}};
    be.settings = {{"dump_key", "F7"}, {"none_key", ""}};
    fklua::Options o;
    o.mod_dir = dir.string();
    fklua::Host h(be, o);
    CHECK(h.load(), "the mod loads");
    CHECK(eval(h, "r = emf.session() .. ' ' .. emf.session_token() .. ' ' .. emf.local_player() .. ' ' .. tostring(emf.request_save())") == "7 tok-7 42 true", "session, session_token, local_player, request_save");

    // commands
    CHECK(eval(h, "r = tostring(ok_junk) .. tostring(ok_bare) .. tostring(ok_long) .. tostring(ok_taken)") == "truetruefalsefalse", "emf.command answers");
    CHECK(be.commands.size() == 3 && be.commands[0] == "fk_test.junk|<add|remove>: your list|players|1" && be.commands[1] == "fk_test|: the bare one|admins|2",
          "command names: <id>.<name>, the bare <id>, the players option");
    CHECK(be.logged("fk_test.this_name_is_much_too_long_to_fit (41 characters) is not added: command names are 1-32"), "a name too long: EMF's line");
    fklua::CommandSender who;
    who.chat = true; who.entity = 3; who.account = 0x05891a85470cffe2ull; who.admin = false;
    h.command(1, 0x1000, {"add", "Wood"}, who);
    CHECK(eval(h, "r = got.args .. ' ' .. tostring(got.sender.chat) .. got.sender.entity .. got.sender.account .. tostring(got.sender.admin)") ==
              "add,Wood true30x05891a85470cffe2false", "the command's args and emf.sender()");
    CHECK(be.replies.size() == 1 && be.replies[0] == "reply in a command 1", "emf.reply inside a command");
    CHECK(eval(h, "r = tostring(emf.sender())") == "nil", "emf.sender() outside commands: nil");
    eval(h, "emf.reply('outside')");
    CHECK(be.replies.size() == 1 && be.logged("outside"), "emf.reply outside a command: the log");
    h.command(4, 0x1000, {}, who);  // the refused one: nothing
    h.command(2, 0x1000, {}, who);
    CHECK(eval(h, "r = tostring(got.bare)") == "0", "the bare command, no args");

    // emf.net
    CHECK(eval(h, "r = tostring(ok_ch)") == "true" && be.channels.size() == 1 && be.channels[0].name == "ch" && be.channels[0].version == 2 &&
              be.channels[0].to_server && be.channels[0].to_players && be.channels[0].max_size == 8000 && be.channels[0].per_10s == 50, "emf.net.channel");
    CHECK(eval(h, "local ok, m = pcall(emf.net.channel, 'x', {version = 1, to = 'nowhere'}) r = m").find("to is \"server\", \"players\" or \"both\", not nowhere") != std::string::npos, "a bad 'to': EMF's error");
    CHECK(eval(h, "local ok, m = pcall(emf.net.channel, 'x', {to = 'server'}) r = m").find("version is a whole number") != std::string::npos, "no version: an error");
    CHECK(eval(h, "r = tostring(emf.net.channel('ch', {version = 3, to = 'both'}))") == "true" && be.channels.size() == 1 &&
              be.logged("emf.net.channel: ch changed its version or directions"), "a changed definition: kept, logged");
    eval(h, R"(emf.net.channel('ch', {version = 2, to = 'both',
      on_server = function(world, from, data) got.server = {from = from, data = data, server = world:is_server()} end,
      on_player = function(world, from, data) got.player = data end}))");
    CHECK(eval(h, "r = tostring(emf.net.send('ch', 'hi'))") == "true" && be.sent.back() == "server ch hi", "emf.net.send");
    eval(h, "emf.on_tick(function(world) if send_now then send_now = false got.to = emf.net.send_to(world, 9, 'ch', 'a\\0b') got.all = emf.net.send_all(world, 'ch', 'x') got.peer = emf.net.peer(world, 9, 'ch') end end)");
    eval(h, "send_now = true");
    h.tick(0x1000);
    CHECK(be.sent.size() >= 3 && be.sent[be.sent.size() - 2] == "player 4096 9 ch 3" && be.sent.back() == "all ch", "send_to (binary data), send_all");
    CHECK(eval(h, "r = tostring(got.to) .. got.all .. got.peer .. emf.net.peer(nil, 0, 'ch')") == "true325", "answers; peer(nil, 0, name): the server's");
    fklua::NetFrom from;
    from.player = 9; from.account = 0x485890b753e75ad1ull; from.version = 2; from.admin = true; from.local = false;
    h.net_message("ch", true, 0x1000, from, std::string("d\0z", 3));
    CHECK(eval(h, "local s = got.server r = s.from.player .. s.from.account .. tostring(s.from.admin) .. tostring(s.from.is_local) .. s.from.version .. #s.data .. tostring(s.server)") ==
              "90x485890b753e75ad1truefalse23true", "a message to the server side: from, data");
    h.net_message("ch", false, 0x2000, from, "down");
    CHECK(eval(h, "r = got.player") == "down", "a message to the player side");
    h.net_message("nothere", true, 0x1000, from, "x");  // no such channel: nothing

    // world and player data
    h.tick(0x1000);
    CHECK(eval(h, "r = tostring(got.data)") == "nil", "no data before the world's data came");
    be.data_pending = "kills=5";
    be.data_ready = true;
    h.tick(0x2000);
    CHECK(eval(h, "r = tostring(got.data)") == "nil", "a client step does not read the world's data");
    h.tick(0x1000);
    h.tick(0x1000);
    CHECK(eval(h, "r = got.data") == "[kills=5]", "on_world_data once per world load, on the server step");
    eval(h, "emf.on_world_data(function(world, text) got.late = text end)");
    h.tick(0x1000);
    CHECK(eval(h, "r = got.late .. got.data") == "kills=5[kills=5]", "registered later: the current text on the next server step");
    be.data_pending = "kills=0";
    be.data_ready = true;
    h.tick(0x1000);
    CHECK(eval(h, "r = got.data .. got.late") == "[kills=5][kills=0]kills=0", "another world load: every fn again");
    CHECK(eval(h, "r = tostring(emf.save_world_data('kills=6'))") == "true" && be.data_saved.back() == "kills=6", "save_world_data");
    CHECK(eval(h, "r = '[' .. emf.player_data('0x05891A85470CFFE2') .. ']'") == "[]", "player_data: \"\" when none");
    CHECK(eval(h, "r = tostring(emf.save_player_data('0x05891a85470cffe2', 'v=1')) .. emf.player_data('0x05891a85470cffe2')") == "truev=1", "save_player_data, read back");
    CHECK(eval(h, "r = tostring(emf.player_data('0x0')) .. tostring(emf.save_player_data('0x0000', 'x'))") == "nilfalse", "the all-zero account: nil and false");
    CHECK(eval(h, "local ok, m = pcall(emf.player_data, '12345') r = m").find("an account is \"0x\" and up to 16 hex digits") != std::string::npos, "a bad account: an error");

    // player events
    CHECK(eval(h, "r = tostring(got.joined_ok)") == "true", "on_player_joined: true when the game tells");
    fklua::PlayerEvent pe;
    pe.kind = fklua::PlayerEvent::Joined; pe.account = 0x3c7d90b3165e75f8ull; pe.player = 2; pe.host = false; pe.name = "SuperB";
    h.player_event(0x1000, pe);
    CHECK(eval(h, "local p = got.joined r = p.player .. p.account .. p.name .. tostring(p.host) .. tostring(p.killer)") == "20x3c7d90b3165e75f8SuperBfalsenil", "joined: p");
    pe.kind = fklua::PlayerEvent::Died; pe.killer = 900;
    h.player_event(0x1000, pe);
    CHECK(eval(h, "r = got.died.killer") == "900", "died: the killer");

    // hits
    CHECK(eval(h, "r = tostring(got.hit_ok)") == "false", "on_hit: false while the game's hit hook is off (as EMF on 1313305)");
    fklua::Hit hit;
    hit.attacker = 1; hit.source = 5000; hit.target = 77; hit.part = 77; hit.amount = 120; hit.flags = 0x8u | 0x2000u;
    hit.damage_types = (1 << 0) | (1 << 3) | (1 << 8); hit.attacks = 2 | 32; hit.kind = 0; hit.weapon_item = 0xabcd;
    hit.health_before = 500; hit.health_after = 0; hit.position[0] = 1.5f; hit.position[1] = 2; hit.position[2] = -3;
    h.hit(0x1000, hit);
    CHECK(eval(h, "local x = got.hit r = x.attacker .. x.target .. x.amount .. tostring(x.crit) .. tostring(x.killed) .. tostring(x.blocked) .. table.concat(x.types, ',') .. x.attack .. table.concat(x.attacks, ',') .. tostring(x.health_before) .. x.health_after .. x.kind .. x.position.x .. x.position.z .. x.weapon_item") ==
              "177120truetruefalsecut,fire,poisonrangedranged,aoenil0hit1.5-3.043981", "the hit table (lua.md 'Hits')");
    hit.kind = 2; hit.health_before = 40; hit.health_after = 39; hit.flags = 0x01000000u;
    h.hit(0x1000, hit);
    CHECK(eval(h, "r = got.hits .. got.shroud .. got.allk .. got.hit.kind") == "112hit", "kinds: entity hits by default, shroud only where asked, all");
    // keys
    be.held[0x76] = true;  // F7, the dump_key setting's key
    h.tick(0x2000);        // a client step while this game hosts: not the key's world
    CHECK(eval(h, "r = tostring(got.dump)") == "nil", "on_key: not on the client step while this game hosts a server");
    h.tick(0x1000);
    h.tick(0x1000);        // still held: no second press
    CHECK(eval(h, "r = got.dump .. tostring(got.dump_server)") == "1true", "on_key: once per press, after the server step");
    be.held[0x76] = false;
    h.tick(0x1000);
    be.settings["dump_key"] = "G";  // the player changed the key while the game runs
    be.held[0x47] = true;
    h.tick(0x1000);
    CHECK(eval(h, "r = got.dump") == "2", "on_key: the player's choice now");
    be.held[0x50] = true;
    h.tick(0x1000);
    CHECK(eval(h, "r = tostring(got.p)") == "nil", "on_key 'client': not on a server step");
    h.tick(0x2000);
    CHECK(eval(h, "r = tostring(got.p) .. tostring(got.none)") == "1nil", "on_key 'client' on the client step; a keybind set to none never fires");
    be.server_here = false;
    be.held[0x47] = false;
    h.tick(0x2000);
    be.held[0x47] = true;
    h.tick(0x2000);
    CHECK(eval(h, "r = got.dump .. tostring(got.dump_server)") == "3false", "on_key: the client step when this game hosts no server");
    CHECK(eval(h, "r = tostring(emf.key_down('dump_key')) .. tostring(emf.key_down('Space')) .. tostring(emf.key_down('none_key')) .. tostring(emf.key_down('nokey'))") == "truefalsefalsefalse", "key_down");
    CHECK(eval(h, "local ok, m = pcall(emf.on_key, 'G', function() end, 'moon') r = m").find("the world kind is \"server\" or \"client\", not \"moon\"") != std::string::npos, "on_key: a bad kind, EMF's error");
    // chat, entities
    h.chat(0x1000, 0x485890b753e75ad1ull, 4, "hello there");
    CHECK(eval(h, "r = tostring(got.chat_ok) .. got.chat") == "true0x485890b753e75ad1|4|hello there", "on_chat");
    CHECK(eval(h, "emf.on_tick(function(world) if ents then ents = false local e = world:entities() got.ents = #e .. ':' .. e[4] end end) ents = true r = ''") == "", "");
    h.tick(0x1000);
    CHECK(eval(h, "r = got.ents") == "4:65000", "world:entities");
    // names, buffs
    eval(h, "emf.on_tick(function(world) if names then names = false got.n = tostring(world:name(3)) .. '|' .. tostring(world:character_name(3)) .. '|' .. tostring(world:name(4)) end end) names = true");
    h.tick(0x1000);
    CHECK(eval(h, "r = got.n") == "SteamName|Midevil|nil", "world:name, world:character_name, nil when not known");
    eval(h, R"(emf.on_tick(function(world) if bt then bt = false
      local all, food = emf.buff_types(world), emf.buff_types(world, 'food')
      local w = emf.buff_type(world, 0xAC13C6C3)
      got.bt = #all .. ' ' .. #food .. ' ' .. w.name .. ' ' .. w.slot .. ' ' .. w.apply .. ' ' .. tostring(w.saved) .. ' ' .. tostring(w.hidden) .. ' ' .. w.seconds .. ' ' .. tostring(emf.buff_type(world, 1))
      local s = emf.buff_type(world, 0x5555)
      got.bt2 = tostring(s.name) .. ' ' .. tostring(s.hidden) .. ' ' .. tostring(s.ends_on_death) .. ' ' .. s.apply .. ' ' .. s.follow_up
      local b = emf.buffs(world, 3)
      got.b = #b .. ' ' .. b[1].slot .. ' ' .. tostring(b[1].cleansed) .. ' ' .. tostring(b[1].seconds) .. ' ' .. b[1].level .. ' ' .. tostring(b[1].name) .. ' ' .. b[2].name .. ' ' .. b[2].seconds .. ' ' .. b[2].seconds_left .. ' ' .. b[2].entity .. ' ' .. #emf.buffs(world, 4)
    end end) bt = true)");
    h.tick(0x1000);
    CHECK(eval(h, "r = got.bt") == "2 1 Wet debuff reset true false 600.0 nil", "buff_types (and by slot), buff_type");
    CHECK(eval(h, "r = got.bt2") == "nil true true replace 7", "a type without text (a dedicated server): no name");
    CHECK(eval(h, "r = got.b") == "2 food true nil 12 nil Wet 600.0 406.2 7001 0", "buffs: slot order, times nil when not known yet");
    CHECK(eval(h, "local ok, m = pcall(emf.buff_types, nil, 'snacks') r = m").find("the slot is") != std::string::npos, "buff_types: a bad slot");
    CHECK(eval(h, "local ok, m = pcall(emf.on_hit, function() end, {kinds = {}}) r = m").find("at least one name") != std::string::npos &&
          eval(h, "local ok, m = pcall(emf.on_hit, function() end, {kinds = 'lava'}) r = m").find("unknown kind 'lava'") != std::string::npos, "kinds: an empty list or an unknown name is an error");
}

static void smoke_flamekit(const fs::path& scratch, const fs::path& copy) {
    std::printf("-- FlameKit's own main.lua (a copy), to list what the host lacks\n");
    FakeBackend be;
    be.quiet = false;  // every line as it comes (a crash leaves the last one)
    be.kinds = {{0x1000, 0}, {0x2000, 2}};
    fklua::Options o;
    o.mod_dir = copy.string();
    fklua::Host h(be, o);
    const fs::path cwd = fs::current_path();
    fs::current_path(scratch);  // FlameKit writes emf.dir .. "\\file": off Windows such a name lands in the current folder
    {  // "on lua_host" where main.lua's guard looks: FlameKit's host must run FlameKit anyway (it has emf.host)
        // main.lua opens emf.dir .. "\\..\\flamekit_native\\fk_switches.txt": on Windows the folder beside the copy
        // (inside obj\lua_host_test), elsewhere one file with that name in the copy's parent folder
        write(fs::path(copy.string() + "\\..\\flamekit_native\\fk_switches.txt"), "on lua_host\n");
    }
    std::printf("  loading FlameKit's main.lua ...\n");
    const bool ok = h.load();
    std::printf("  loaded: %s; a server step ...\n", ok ? "yes" : "no");
    if (ok) { h.tick(0x1000); std::printf("  a client step ...\n"); h.tick(0x2000); }
    std::printf("  steps done\n");
    fs::current_path(cwd);
    CHECK(ok && be.logged("feature(s) loaded") && !be.logged("EMF's Lua host leaves it out"), "FlameKit's main.lua runs in FlameKit's host with \"on lua_host\"");
    std::printf("  main.lua %s; %zu log lines. Not in the host yet, in the order met:\n", ok ? "ran" : "stopped", be.lines.size());
    for (const auto& l : be.lines)
        if (l.find("not in FlameKit's Lua host yet") != std::string::npos || l.find("FAILED") != std::string::npos ||
            l.find("main.lua") != std::string::npos || l.find(": ") == std::string::npos || l.find("on_tick") != std::string::npos || l.find("ERROR") != std::string::npos)
            std::printf("    %s\n", l.substr(0, 300).c_str());
}

#if defined(_WIN32)
#include <windows.h>
static LONG WINAPI on_crash(EXCEPTION_POINTERS* e) {
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       static_cast<LPCWSTR>(e->ExceptionRecord->ExceptionAddress), &m);
    std::printf("CRASH: exception 0x%08lx at %p (module %p, +0x%llx), address 0x%llx\n", e->ExceptionRecord->ExceptionCode,
                e->ExceptionRecord->ExceptionAddress, static_cast<void*>(m),
                static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(e->ExceptionRecord->ExceptionAddress) - reinterpret_cast<uintptr_t>(m)),
                static_cast<unsigned long long>(e->ExceptionRecord->NumberParameters > 1 ? e->ExceptionRecord->ExceptionInformation[1] : 0));
    // the stack (return addresses as module offsets: look them up in obj\lua_host_test.map)
    CONTEXT c = *e->ContextRecord;
    for (int i = 0; i < 24; ++i) {
        DWORD64 image = 0;
        PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &image, nullptr);
        std::printf("  frame %2d: +0x%llx\n", i, static_cast<unsigned long long>(c.Rip - image));
        if (!f) {  // a leaf function: the return address is on the stack
            c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp);
            c.Rsp += 8;
        } else {
            void* handler_data = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, c.Rip, f, &c, &handler_data, &establisher, nullptr);
        }
        if (!c.Rip) break;
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // every line reaches the log even if the test crashes
#if defined(_WIN32)
    SetUnhandledExceptionFilter(on_crash);
#endif
    if (argc < 2) { std::printf("usage: lua_host_test <scratch folder> [<copy of the flamekit folder>]\n"); return 2; }
    const fs::path scratch = fs::absolute(argv[1]);
    fs::create_directories(scratch);
    {
        FakeBackend be;
        be.quiet = true;
        const fs::path dir = scratch / "jsonmod";
        write(dir / "mod.json", R"({"id": "fk_json", "main": "main.lua"})");
        write(dir / "main.lua", "");
        fklua::Options o;
        o.mod_dir = dir.string();
        fklua::Host h(be, o);
        CHECK(h.load(), "an empty mod loads");
        test_json(h);
    }
    test_mod(scratch);
    test_game(scratch);
    if (argc >= 3) smoke_flamekit(scratch, fs::absolute(argv[2]));
    std::printf("%d checks passed, %d failed\n", g_pass, g_fail);
    std::printf(g_fail ? "LUA HOST TESTS: FAILED\n" : "LUA HOST TESTS: ALL PASSED\n");
    return g_fail ? 1 : 0;
}
