// lua_data_test.cpp (2026-12-02): offline tests of the Lua host's decoder (src/fk_lua_data.cpp) against the game's REAL
// type data: the exe is mapped at its image base (as tools/gamedata/gt_test does) and game_types.cpp reads its
// reflection; the components and events are buffers laid out by those types. Linux only (mmap):
//   g++ -std=c++20 -O1 -DGT_TEST -I tools/gamedata/gt_test -I flamekit_native/src flamekit_native/tests/lua_data_test.cpp
//       flamekit_native/src/fk_lua_{host,game,data,json,world,space}.cpp flamekit_native/src/game_types.cpp fk_lua_all.o -o lua_data_test
//   ./lua_data_test <enshrouded_server.exe or enshrouded.exe> <scratch folder> [<a COPY of the flamekit folder>]
#include <sys/mman.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "fk_lua_host.hpp"
#include "game_types.hpp"
#include "gt_test_win.h"

#include "../third_party/lua-5.4.9/lua.h"

namespace fs = std::filesystem;
const void* g_test_base = nullptr;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, what)                                                                  \
    do {                                                                                   \
        if (cond) ++g_pass;                                                                \
        else { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, what); }       \
    } while (0)

static bool map_exe(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    std::vector<uint8_t> d;
    uint8_t b[1 << 16];
    size_t r;
    while ((r = fread(b, 1, sizeof b, f)) > 0) d.insert(d.end(), b, b + r);
    fclose(f);
    auto* dos = (IMAGE_DOS_HEADER*)d.data();
    auto* nt = (IMAGE_NT_HEADERS64*)(d.data() + dos->e_lfanew);
    const uint64_t base = nt->OptionalHeader.ImageBase, size = nt->OptionalHeader.SizeOfImage;
    void* m = mmap((void*)base, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (m != (void*)base) return false;
    memcpy(m, d.data(), 0x1000);
    auto* sh = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        memcpy((uint8_t*)m + sh[i].VirtualAddress, d.data() + sh[i].PointerToRawData,
               std::min(sh[i].SizeOfRawData, sh[i].Misc.VirtualSize ? sh[i].Misc.VirtualSize : sh[i].SizeOfRawData));
    g_test_base = m;
    return true;
}

// a component laid out by the game's type: a zeroed buffer of its size
struct Comp {
    std::vector<uint8_t> bytes;
    gt::Type t = 0;
    template <class T> void set(const char* path, T v) {
        const int off = gt::field(qn().c_str(), path);
        if (off >= 0) std::memcpy(bytes.data() + off, &v, sizeof v);
        else std::printf("  (no field %s)\n", path);
    }
    template <class T> T get(const char* path) const {
        T v{};
        const int off = gt::field(qn().c_str(), path);
        if (off >= 0) std::memcpy(&v, bytes.data() + off, sizeof v);
        return v;
    }
    std::string qn() const { size_t n = 0; const char* s = gt::qname(t, &n); return std::string(s, n); }
};
static Comp make(const char* name) {
    Comp c;
    c.t = gt::find(name);
    c.bytes.assign(gt::size(c.t), 0);
    return c;
}

struct Backend : fklua::Backend {
    std::vector<std::string> lines;
    std::map<std::pair<uint32_t, uint32_t>, Comp*> comps, templates;  // (hash, entity)
    std::map<uintptr_t, int> kinds{{0x1000, 0}, {0x2000, 2}};
    std::vector<std::string> listens, emitted;
    std::vector<std::string> emits_names;
    void log(const std::string& l) override { lines.push_back(l); }
    double now_ms() override {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    int world_kind(uintptr_t w) override { auto it = kinds.find(w); return it == kinds.end() ? -1 : it->second; }
    uint32_t world_tick(uintptr_t) override { return 1; }
    bool setting_text(const std::string&, std::string*) override { return false; }
    bool setting_set(const std::string&, const std::string&) override { return false; }
    uint32_t session() override { return 3; }
    void* component(uintptr_t, uint32_t hash, uint32_t e, uint64_t* size) override {
        auto it = comps.find({hash, e});
        if (it == comps.end()) return nullptr;
        *size = it->second->bytes.size();
        return it->second->bytes.data();
    }
    const void* template_component(uintptr_t, uint32_t hash, uint32_t e, uint64_t* size) override {
        auto it = templates.find({hash, e});
        if (it == templates.end()) return nullptr;
        *size = it->second->bytes.size();
        return it->second->bytes.data();
    }
    bool event_listen(int kind, const std::string& name, uint32_t size, int id) override {
        listens.push_back(std::to_string(kind) + " " + name + " " + std::to_string(size) + " " + std::to_string(id));
        return true;
    }
    bool emits_add(int kind, const std::vector<std::string>& names) override {
        for (auto& n : names) emits_names.push_back(std::to_string(kind) + " " + n);
        return true;
    }
    bool emit_queue(int kind, const std::string& name, const std::string& bytes, const std::string& mask) override {
        emitted.push_back(std::to_string(kind) + " " + name);
        last_bytes = bytes;
        last_mask = mask;
        return true;
    }
    std::string last_bytes, last_mask;
    std::vector<fklua::SpawnPart> spawned;  // (12-02) the components of the last spawn
    uint32_t spawn(uintptr_t, const uint8_t*, double, double, double, const std::vector<fklua::SpawnPart>& parts) override {
        spawned = parts;
        return 4242;
    }
    bool logged(const std::string& p) const {
        for (auto& l : lines) if (l.find(p) != std::string::npos) return true;
        return false;
    }
};

static std::string eval(fklua::Host& h, const std::string& code) {
    std::string err;
    if (!h.run("r = nil\n" + code, &err)) return "ERR: " + err;
    lua_State* L = h.state();
    lua_getglobal(L, "r");
    std::string out = lua_tostring(L, -1) ? lua_tostring(L, -1) : "(nil)";
    lua_pop(L, 1);
    return out;
}
static bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

int main(int argc, char** argv) {
    if (argc < 3 || !map_exe(argv[1])) { std::printf("usage: lua_data_test <exe> <scratch>\n"); return 2; }
    if (!gt::init()) { std::printf("the exe's type table was not found\n"); return 2; }
    std::printf("types: %u\n", gt::count());
    const fs::path dir = fs::absolute(argv[2]) / "datamod";
    fs::create_directories(dir);
    std::ofstream(dir / "mod.json") << R"({"id": "fk_test", "main": "main.lua"})";
    std::ofstream(dir / "main.lua") << R"(
got = {}
ok_died = emf.on_event("EntityDiedEvent", function(world, e) got.died = e got.died_id = e.deadEntityId got.died_t = e.timeStamp end)
ok_pick = emf.on_event("keen::ecs::PickupEvent", function(world, e) got.pick = e end, "client")
ok_emits = emf.emits({"AddThreatTargetEvent"}, "server")
emf.on_tick(function(world) if tick_fn then local f = tick_fn tick_fn = nil f(world) end end)
)";
    Backend be;
    fklua::Options o;
    o.mod_dir = dir.string();
    fklua::Host h(be, o);
    CHECK(h.load(), "the mod loads");
    for (auto& l : be.lines) std::printf("  [log] %s\n", l.substr(0, 200).c_str());

    // ---- components, by the game's own types ----
    Comp faction = make("Faction");
    faction.bytes[0] = 7;
    Comp ct = make("CurrentTransform");
    ct.set<int64_t>("transform.position.x", int64_t(1774.25 * 4294967296.0));
    ct.set<int64_t>("transform.position.y", int64_t(-12.5 * 4294967296.0));
    ct.set<int64_t>("transform.position.z", int64_t(9930.75 * 4294967296.0));
    ct.set<float>("transform.orientation.w", 1.0f);
    Comp inv = make("Inventory");
    inv.set<uint32_t>("slots", 0x11);                  // slots[1].id (ItemId -> HashKey32 -> u32)
    std::memcpy(inv.bytes.data() + 4, "\x1e\0\0\0", 4); // slots[1].data.count = 30
    std::memcpy(inv.bytes.data() + 8, "\x84\x03\0\0", 4); // slots[1].data.pide = 900
    Comp sel = make("SlotSelection");
    sel.set<uint32_t>("actionbarEntityIds", 202);
    Comp pin = make("PlayerInput");
    Comp model = make("ModelResource");
    for (int i = 0; i < 16; ++i) model.bytes[i] = uint8_t(0xa0 + i);
    be.comps[{gt::hash(faction.t), 5}] = &faction;
    be.comps[{gt::hash(ct.t), 5}] = &ct;
    be.comps[{gt::hash(inv.t), 201}] = &inv;
    be.comps[{gt::hash(sel.t), 100}] = &sel;
    be.comps[{gt::hash(pin.t), 100}] = &pin;
    be.templates[{gt::hash(model.t), 5}] = &model;

    auto in_tick = [&](const std::string& body) {  // runs body inside an on_tick callback (a real world), result in r
        eval(h, "tick_fn = function(world) " + body + " end");
        h.tick(0x1000);
        return eval(h, "");
    };
    (void)in_tick;
    auto tick_r = [&](const std::string& body) {
        eval(h, "r_tick = nil tick_fn = function(world) local ok, v = pcall(function() " + body + " end) r_tick = ok and tostring(v) or ('ERR ' .. tostring(v)) end");
        h.tick(0x1000);
        return eval(h, "r = r_tick");
    };

    std::printf("-- world:get\n");
    CHECK(tick_r("return world:get('Faction', 5).faction") == "7", "an enum field reads as its number");
    CHECK(tick_r("local f = world:get('Faction', 5) f.faction = 11 return f.faction") == "11" && faction.bytes[0] == 11, "writing a field changes the game's data");
    CHECK(has(tick_r("world:get('Faction', 5).faction = 300"), "Faction.faction out of range (0 to 255)"), "300 into a byte: EMF's error");
    CHECK(has(tick_r("world:get('Faction', 5).faction = 1.5"), "Faction.faction needs a whole number (0 to 255)"), "a fraction: an error");
    CHECK(has(tick_r("world:get('Faction', 5).faction = 'x'"), "needs a whole number"), "text into a number: an error");
    CHECK(has(tick_r("return world:get('Faction', 5).factoin"), "Faction has no field factoin"), "a field the type does not have: an error");
    CHECK(has(tick_r("world:get('Faction', 5).factoin = 1"), "Faction has no field factoin"), "writing a field the type does not have: an error");
    CHECK(tick_r("return tostring(world:get('Faction', 6))") == "nil", "an entity without it: nil");
    CHECK(has(tick_r("return world:get('NoSuchThing', 5)"), "no type named NoSuchThing"), "an unknown type: EMF's error");
    CHECK(has(tick_r("return world:get('WorldPosition', 5)"), "WorldPosition is not a component"), "not a component: EMF's error");
    CHECK(tick_r("return world:get('keen::ecs::Faction', 5).faction") == "11", "the full name works too");

    std::printf("-- nested structs, arrays, plain ids\n");
    CHECK(tick_r("local t = world:get('CurrentTransform', 5) return t.transform.position.x") == std::to_string(int64_t(1774.25 * 4294967296.0)), "nested structs, the raw fixed point");
    CHECK(tick_r("return world:get('CurrentTransform', 5).transform.orientation.w") == "1.0", "a float");
    CHECK(has(tick_r("world:get('CurrentTransform', 5).transform = 1"), "CurrentTransform.transform is a struct: write its fields"), "assigning a struct: EMF's error");
    CHECK(has(tick_r("world:get('CurrentTransform', 5).transform.orientation.w = 0/0"), "needs a finite number (not NaN or infinity)"), "NaN into a float");
    CHECK(has(tick_r("world:get('CurrentTransform', 5).transform.orientation.w = 1e39"), "too big for a 32-bit float"), "too big for a float");
    CHECK(tick_r("local t = world:get('CurrentTransform', 5) t.transform.orientation.w = 0.5 return t.transform.orientation.w") == "0.5" &&
          ct.get<float>("transform.orientation.w") == 0.5f, "writing a float");
    CHECK(tick_r("local x, y, z = world:position(5) return x .. ' ' .. y .. ' ' .. z") == "1774.25 -12.5 9930.75", "world:position in metres");
    CHECK(tick_r("return tostring(world:position(6))") == "nil", "world:position of an entity without one: nil");
    CHECK(tick_r("local inv = world:get('Inventory', 201) return #inv.slots .. ' ' .. inv.slots[1].id .. ' ' .. inv.slots[1].data.count .. ' ' .. inv.slots[1].data.pide .. ' ' .. inv.slots[2].id") ==
              "8 17 30 900 0", "an array (# and [1..n]); ItemId and EntityId as plain numbers");
    CHECK(has(tick_r("return world:get('Inventory', 201).slots[9]"), "index 9 is outside 1..8"), "an index past the end: EMF's error");
    CHECK(has(tick_r("world:get('Inventory', 201).slots = {}"), "Inventory.slots is an array: write its elements (Inventory.slots[1] = ...)"), "assigning an array: EMF's error");
    CHECK(tick_r("local inv = world:get('Inventory', 201) inv.slots[1].data.count = 31 inv.slots[1].data.pide = 901 return inv.slots[1].data.count + inv.slots[1].data.pide") == "932",
          "writing an array element's fields, a plain EntityId");
    CHECK(tick_r("local s = world:get('SlotSelection', 100) return s.actionbarEntityIds[1] .. ' ' .. #s.actionbarEntityIds") == "202 2", "an array of EntityId: numbers");
    CHECK(has(tick_r("world:get('Inventory', 201).slots[1].data.count = -1"), "out of range (0 to 4294967295)"), "a negative into an unsigned");

    std::printf("-- PlayerInput: the game's own size (EMF's lua.dll expects 1472)\n");
    CHECK(tick_r("return tostring(world:get('PlayerInput', 100) ~= nil)") == "true", "PlayerInput is readable at the game's size");
    std::printf("  PlayerInput: %u bytes in this exe\n", gt::size(pin.t));

    std::printf("-- valid only during the callback\n");
    tick_r("kept = world:get('Faction', 5) return 1");
    CHECK(has(eval(h, "local ok, m = pcall(function() return kept.faction end) r = m"), "game data can only be used during the callback that got it"), "a view kept past its callback: an error");

    std::printf("-- world:template\n");
    CHECK(tick_r("return world:template('ModelResource', 5).model") == "a3a2a1a0-a5a4-a7a6-a8a9-aaabacadaeaf", "an object reference reads as its GUID text (EMF's order: the first three groups turned round, 0.15.594)");
    CHECK(has(tick_r("world:template('ModelResource', 5).model = 'x'"), "template data is read-only (ModelResource.model)"), "template data is read-only");
    CHECK(tick_r("return tostring(world:get('ModelResource', 5))") == "nil", "the instance half is not the template half");

    std::printf("-- health and attributes (the game's replicated values)\n");
    Comp nh = make("NetworkHealth"), ns = make("NetworkStamina"), nl = make("NetworkLevel");
    nh.set<uint32_t>("health", 734); nh.set<uint32_t>("healthMax", 1200);
    ns.set<uint16_t>("stamina", 95); ns.set<uint16_t>("staminaMax", 140);
    nl.set<uint16_t>("level", 27);
    for (auto* c : {&nh, &ns, &nl}) be.comps[{gt::hash(c->t), 5}] = c;
    CHECK(tick_r("local c, m = emf.health(world, 5) return c .. '/' .. m") == "734/1200", "emf.health: NetworkHealth");
    CHECK(tick_r("return tostring(emf.health(world, 6))") == "nil", "emf.health: nil without one");
    CHECK(tick_r("return emf.attribute(world, 5, 'health') .. ' ' .. emf.attribute(world, 5, 'max_health') .. ' ' .. emf.attribute(world, 5, 'stamina') .. ' ' .. emf.attribute(world, 5, 'max_stamina') .. ' ' .. emf.attribute(world, 5, 'level')") ==
          "734 1200 95 140 27", "emf.attribute: health, stamina, level");
    CHECK(tick_r("return tostring(emf.attribute(world, 5, 'mana'))") == "nil" && be.logged("emf.attribute: 'mana' is not readable"), "mana: nil, said once");
    CHECK(has(tick_r("return emf.attribute(world, 5, 'manna')"), "unknown attribute 'manna'"), "an unknown attribute name: EMF's error");
    {  // a player on 1313305: no NetworkHealth, the server's Health / Mana storage (15:22 live values)
        static Comp ph = make("Health"), pm = make("Mana");
        const int32_t hs[8] = {2400, 0, 1400, 1205, 0, 800, 104, 2605};
        const int32_t ms[8] = {300, 483, 80, 800, 500, 0, 420, 63};
        const int ho = gt::field("keen::ecs::Health", "dataStorage"), mo = gt::field("keen::ecs::Mana", "dataStorage");
        std::memcpy(ph.bytes.data() + ho, hs, sizeof hs);
        std::memcpy(pm.bytes.data() + mo, ms, sizeof ms);
        be.comps[{gt::hash(ph.t), 7}] = &ph;
        be.comps[{gt::hash(pm.t), 7}] = &pm;
        CHECK(tick_r("local c, m = emf.health(world, 7) return c .. '/' .. m") == "2400/2605", "emf.health: the server's Health (slot 0 / slot 7)");
        CHECK(tick_r("return emf.attribute(world, 7, 'mana') .. '/' .. emf.attribute(world, 7, 'max_mana')") == "300/483", "mana: slot 0 / slot 1");
        CHECK(be.logged("keen::ecs::Health of entity 7: [2400,0,1400,1205,0,800,104,2605]"), "the slots logged");
        static Comp pst = make("Stamina");
        const int32_t ss[8] = {90, 0, 120, 2000, 500, 313, 240, 352};
        std::memcpy(pst.bytes.data() + gt::field("keen::ecs::Stamina", "dataStorage"), ss, sizeof ss);
        be.comps[{gt::hash(pst.t), 7}] = &pst;
        CHECK(tick_r("return emf.attribute(world, 7, 'stamina') .. '/' .. emf.attribute(world, 7, 'max_stamina') .. ' ' .. emf.attribute(world, 7, 'health')") ==
                  "90/120 2400", "stamina (slot 0 / slot 2) and health from the server's storage");
    }
    eval(h, "tick_fn = function(world) r_c = tostring(emf.attribute(world, 5, 'stamina')) .. ' ' .. tostring((emf.health(world, 5))) end");
    h.tick(0x2000);
    CHECK(eval(h, "r = r_c") == "nil 734", "on a client world: attribute nil (host only), health given");

    std::printf("-- a GUID field (2026-12-13: VoxelModelResourceComponent.model, an ObjectReference)\n");
    {
        const std::string r = tick_r("local id = emf.spawn(world, 'a56d2777-daf1-4164-90d4-b7b12749c723', 1, 2, 3, "
                                     "{ VoxelModelResourceComponent = { model = 'fce81735-b3c7-4e56-baf5-8540e0b54a7e', materialOverride = 252 } }) return id");
        const gt::Type t = gt::find("VoxelModelResourceComponent");
        const bool one = be.spawned.size() == 1 && t && be.spawned[0].hash == gt::hash(t) && be.spawned[0].bytes.size() == 20;
        // the GUID in the game's layout (its first three groups little-endian), then the material byte at +16
        CHECK(r == "4242" && one &&
                  std::memcmp(be.spawned[0].bytes.data(), "\x35\x17\xe8\xfc\xc7\xb3\x56\x4e\xba\xf5\x85\x40\xe0\xb5\x4a\x7e\xfc", 17) == 0,
              "a spawn with an ObjectReference field from its GUID text and a material byte");
        CHECK(has(tick_r("emf.spawn(world, 'a56d2777-daf1-4164-90d4-b7b12749c723', 1, 2, 3, { VoxelModelResourceComponent = { model = 'nope' } })"),
                  "VoxelModelResourceComponent.model needs a GUID text (xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx)"),
              "a GUID field: not a GUID text, an error");
    }

    std::printf("-- loose items (game build 1313305: DynamicRuntimePickupItem.data)\n");
    {
        const std::string r = tick_r("local id = emf.spawn(world, 'a56d2777-daf1-4164-90d4-b7b12749c723', 1, 2, 3, "
                                     "{ DynamicRuntimePickupItem = { data = { itemId = 0x11223344, level = 7, rarity = 4, pickupAmount = 300 } } }) return id");
        const gt::Type t = gt::find("DynamicRuntimePickupItem");
        const bool one = be.spawned.size() == 1 && t && be.spawned[0].hash == gt::hash(t) && be.spawned[0].bytes.size() == 8;
        CHECK(r == "4242" && one && std::memcmp(be.spawned[0].bytes.data(), "\x44\x33\x22\x11\x07\x04\x2c\x01", 8) == 0,
              "a pickup spawns with DynamicRuntimePickupItem.data {itemId, level, rarity, pickupAmount}");
        Comp pick = make("DynamicRuntimePickupItem");
        pick.set<uint32_t>("data.itemId", 0x55667788u);
        pick.set<uint16_t>("data.pickupAmount", 12);
        pick.set<uint8_t>("data.level", 3);
        be.comps[{gt::hash(pick.t), 77}] = &pick;
        CHECK(tick_r("local d = world:get('DynamicRuntimePickupItem', 77).data return d.itemId .. ' ' .. d.pickupAmount .. ' ' .. d.level") ==
                  "1432778632 12 3", "a loose item's item, amount and level read from DynamicRuntimePickupItem.data");
        CHECK(has(tick_r("return world:get('PickupItem', 77) and world:get('PickupItem', 77).itemId"), "") , "(PickupItem has no itemId on 1313305: no crash)");
    }

    std::printf("-- world:account\n");
    fklua::PlayerEvent pe;
    pe.kind = fklua::PlayerEvent::Joined; pe.player = 3; pe.account = 0x485890b753e75ad1ull;
    h.player_event(0x1000, pe);
    CHECK(tick_r("return world:account(3)") == "0x485890b753e75ad1", "world:account from the player events");
    eval(h, "tick_fn = function(world) r_c = tostring(world:account(3)) end");
    h.tick(0x2000);
    CHECK(eval(h, "r = r_c") == "nil", "world:account on the client world: nil");
    pe.kind = fklua::PlayerEvent::Left;
    h.player_event(0x1000, pe);
    CHECK(tick_r("return tostring(world:account(3))") == "nil", "after the player left: nil");

    std::printf("-- events\n");
    CHECK(eval(h, "r = tostring(ok_died) .. tostring(ok_pick)") == "truetrue", "on_event answers");
    CHECK(be.listens.size() == 2 && be.listens[0] == "0 EntityDiedEvent 16 1" && be.listens[1] == "2 PickupEvent 48 2", "on_event: short names, the game's sizes, the kinds");
    CHECK(has(eval(h, "local ok, m = pcall(emf.on_event, 'Faction', function() end) r = m"), "Faction is not an engine event"), "a component as an event: EMF's error");
    Comp died = make("EntityDiedEvent");
    died.set<int64_t>("timeStamp", 123456789);
    died.set<uint32_t>("deadEntityId", 77);
    h.event(1, 0x1000, died.bytes.data(), static_cast<uint32_t>(died.bytes.size()));
    CHECK(eval(h, "r = got.died_id .. ' ' .. got.died_t .. ' ' .. type(got.died)") == "77 123456789 table", "the event as a table, plain ids and times");
    CHECK(has(eval(h, "local ok, m = pcall(function() return got.died.deadEntityID end) r = m"), "EntityDiedEvent has no field deadEntityID"), "an unknown name in an event table: an error");
    CHECK(eval(h, "r = tostring(rawget(got.died, 'nothing'))") == "nil", "rawget reads without the check");
    Comp pick = make("PickupEvent");
    pick.set<float>("position.x", 2.5f);
    pick.set<uint32_t>("itemId", 0x22);
    pick.set<uint32_t>("itemCount", 4);
    pick.set<uint8_t>("targetSlotId.slotIndex", 3);
    pick.set<uint8_t>("hideInUi", 1);
    h.event(2, 0x2000, pick.bytes.data(), static_cast<uint32_t>(pick.bytes.size()));
    CHECK(eval(h, "local e = got.pick r = e.position.x .. ' ' .. e.itemId .. ' ' .. e.itemCount .. ' ' .. e.targetSlotId.slotIndex .. ' ' .. tostring(e.hideInUi)") ==
              "2.5 34 4 3 true", "nested event fields, a typedef ItemId");
    CHECK(be.emits_names.size() == 1 && be.emits_names[0] == "0 AddThreatTargetEvent" && eval(h, "r = tostring(ok_emits)") == "true", "emits");
    CHECK(eval(h, "r = tostring(emf.emit('server', 'AddThreatTargetEvent', { attackerId = 5, targetId = 1, threatValue = 100 }))") == "true" &&
          be.emitted.size() == 1 && be.emitted[0] == "0 AddThreatTargetEvent", "emit");
    {
        Comp ev = make("AddThreatTargetEvent");
        CHECK(be.last_bytes.size() == ev.bytes.size(), "the event's bytes: the game's size");
        std::memcpy(ev.bytes.data(), be.last_bytes.data(), std::min(ev.bytes.size(), be.last_bytes.size()));
        CHECK(ev.get<uint32_t>("attackerId") == 5 && ev.get<uint32_t>("targetId") == 1 && ev.get<float>("threatValue") == 100.0f && ev.get<int64_t>("timeStamp") == 0,
              "the fields at the game's offsets; absent fields 0");
        const int ts = gt::field("keen::ecs::AddThreatTargetEvent", "timeStamp"), at = gt::field("keen::ecs::AddThreatTargetEvent", "attackerId"),
                  tv = gt::field("keen::ecs::AddThreatTargetEvent", "threatValue"), pool = gt::field("keen::ecs::AddThreatTargetEvent", "threatPoolId");
        CHECK(be.last_mask.size() == ev.bytes.size() && be.last_mask[ts] == 0 && be.last_mask[ts + 7] == 0 && be.last_mask[at] == 1 &&
              be.last_mask[at + 3] == 1 && be.last_mask[tv] == 1 && be.last_mask[pool] == 0,
              "the mask: only the fields the mod gave (the timeStamp the game sets stays)");
    }
    CHECK(has(eval(h, "local ok, m = pcall(emf.emit, 'server', 'AddThreatTargetEvent', { attackerID = 5 }) r = m"), "AddThreatTargetEvent has no field attackerID"), "emit: an unknown field");
    CHECK(has(eval(h, "local ok, m = pcall(emf.emit, 'server', 'AddThreatTargetEvent', { attackerId = {} }) r = m"), "field AddThreatTargetEvent.attackerId: give a boolean, number or text"), "emit: a table for a plain id");
    CHECK(has(eval(h, "local ok, m = pcall(emf.emit, 'server', 'EntityDiedEvent', { deadEntityId = 5 }) r = m"), "EntityDiedEvent is not in emf.emits (call emf.emits({'EntityDiedEvent'}) at the start of main.lua)"), "emit: not declared");
    CHECK(has(eval(h, "local ok, m = pcall(emf.emit, 'client', 'AddThreatTargetEvent', {}) r = m"), "is not in emf.emits"), "emit: declared for the server, not the client");
    CHECK(has(eval(h, "local ok, m = pcall(emf.emits, {'Faction'}) r = m"), "Faction is not an engine event"), "emits: not an event");

    if (argc >= 4) {  // FlameKit's real Lua on the real types: a player with a body, a few hundred steps
        std::printf("-- FlameKit's own Lua (a copy) on the game's types: what still fails\n");
        Backend fb;
        fklua::Options fo;
        fo.mod_dir = fs::absolute(argv[3]).string();
        fklua::Host fh(fb, fo);
        const fs::path cwd = fs::current_path();
        fs::current_path(fs::absolute(argv[2]));  // FlameKit writes emf.dir .. "\\file": off Windows such names land here
        Comp pfac = make("Faction"), pct = make("CurrentTransform"), pinv = make("Inventory"), psel = make("SlotSelection"),
             ppin = make("PlayerInput"), pcpi = make("ClientPlayerInput");
        pfac.bytes[0] = 7;
        pct.set<int64_t>("transform.position.x", int64_t(100) << 32);
        for (auto* c : {&pfac, &pct, &psel, &ppin, &pcpi}) fb.comps[{gt::hash(c->t), 1}] = c;
        fb.comps[{gt::hash(pinv.t), 201}] = &pinv;
        const bool ok = fh.load();
        fklua::PlayerEvent j;
        j.kind = fklua::PlayerEvent::Joined; j.player = 1; j.account = 0xaaull; j.host = true; j.name = "Tester";
        if (ok) {
            fh.player_event(0x1000, j);
            for (int i = 0; i < 400; ++i) { fh.tick(0x1000); fh.tick(0x2000); }
        }
        fs::current_path(cwd);
        std::printf("  main.lua %s; %zu log lines; errors and calls not in the host yet:\n", ok ? "ran" : "FAILED", fb.lines.size());
        std::map<std::string, int> seen;
        for (auto& l : fb.lines) {
            const bool err = l.find("ERROR") != std::string::npos || l.find("on_tick:") == 0 || l.find("not in FlameKit's Lua host yet") != std::string::npos ||
                             l.find("stopped in") != std::string::npos || l.find("a pcall caught") != std::string::npos;
            if (!err) continue;
            const std::string key = l.substr(0, l.find('\n')).substr(0, 220);
            if (seen[key]++ == 0) std::printf("    %s\n", key.c_str());
        }
    }

    std::printf("%d checks passed, %d failed\n", g_pass, g_fail);
    std::printf(g_fail ? "LUA DATA TESTS: FAILED\n" : "LUA DATA TESTS: ALL PASSED\n");
    return g_fail ? 1 : 0;
}
