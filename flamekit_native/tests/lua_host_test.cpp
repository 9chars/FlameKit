// lua_host_test.cpp (2026-12-02): offline tests of FlameKit's own Lua host (src/fk_lua_host.*, fk_lua_json.cpp, Lua 5.4.9),
// with a fake Backend (no game, no EMF). Linux or Windows:
//   g++ -std=c++20 -O1 -I src tests/lua_host_test.cpp src/fk_lua_host.cpp src/fk_lua_json.cpp fk_lua_all.o -o lua_host_test
//   (fk_lua_all.o: gcc -std=c99 -O1 -DLUA_USE_LINUX -c src/fk_lua_all.c)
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

extern "C" {
#include "../third_party/lua-5.4.9/lua.h"
}

namespace fs = std::filesystem;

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
    CHECK(be.replies.size() == 1 && be.replies[0] == "replied", "emf.reply");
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
    CHECK(eval(h, "local ok, m = pcall(function() return last_world:entities() end) r = m").find("world:entities is not in FlameKit's Lua host yet") != std::string::npos, "a world method not here yet: a clear error");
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

static void smoke_flamekit(const fs::path& scratch, const fs::path& copy) {
    std::printf("-- FlameKit's own main.lua (a copy), to list what the host lacks\n");
    FakeBackend be;
    be.quiet = true;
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
    const bool ok = h.load();
    if (ok) { h.tick(0x1000); h.tick(0x2000); }
    fs::current_path(cwd);
    CHECK(ok && be.logged("feature(s) loaded") && !be.logged("EMF's Lua host leaves it out"), "FlameKit's main.lua runs in FlameKit's host with \"on lua_host\"");
    std::printf("  main.lua %s; %zu log lines. Not in the host yet, in the order met:\n", ok ? "ran" : "stopped", be.lines.size());
    for (const auto& l : be.lines)
        if (l.find("not in FlameKit's Lua host yet") != std::string::npos || l.find("FAILED") != std::string::npos ||
            l.find("main.lua") != std::string::npos || l.find(": ") == std::string::npos || l.find("on_tick") != std::string::npos || l.find("ERROR") != std::string::npos)
            std::printf("    %s\n", l.substr(0, 300).c_str());
}

int main(int argc, char** argv) {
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
    if (argc >= 3) smoke_flamekit(scratch, fs::absolute(argv[2]));
    std::printf("%d checks passed, %d failed\n", g_pass, g_fail);
    std::printf(g_fail ? "LUA HOST TESTS: FAILED\n" : "LUA HOST TESTS: ALL PASSED\n");
    return g_fail ? 1 : 0;
}
