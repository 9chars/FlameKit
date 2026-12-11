// fk_lua_host.hpp (2026-12-02, EMF replacement phase 2): FlameKit's OWN Lua host, to run FlameKit's Lua (emf\mods\flamekit)
// instead of EMF's lua.dll. Lua 5.4.9 is compiled into flamekit_native.dll (fk_lua_all.cpp, as C++).
//
// It gives the Lua EMF's names, with the rules of EMF 0.6.19's docs/modding/lua.md (so feature code does not change):
// the `emf` table (id, dir, host = "FlameKit" (not in EMF's), log/print, reply, json, setting, set_setting,
// on_setting_changed, on_tick, session, session_token, local_player, request_save, command, sender, net.*,
// on_world_data, save_world_data, player_data, save_player_data, on_player_joined/left/died, on_hit, on_chat, on_key,
// key_down, on_event, emits, emit, health, attribute (read), buff_types, buff_type, buffs so far), `world` (tick,
// is_server, is_client, entities, get, template, position, account, name, character_name)
// objects for the callbacks, `require` from the mod's folder (Lua source only), the sandbox (no os.exit/os.execute/
// io.popen/package.loadlib, debug = {traceback}), the 256 MB memory cap, the 250 ms stop that pcall cannot catch, and
// the client step that leaves the mod out while its server step is busy (at most 30 in a row).
//
// Everything that touches the game or EMF goes through a Backend (below). The DLL fills it with FlameKit's own game
// access (core_shadow.cpp) or, for a part not FlameKit's own yet, with EMF's native function (the EmfApi table: same
// store, so EMF's Mods tab and FlameKit Native's emf::setting_* reads see the same settings). This file, fk_lua_host.cpp
// and fk_lua_json.cpp have NO Windows and NO EMF code, so the host is tested offline (tests/lua_host_test.cpp).
//
// Differences from EMF's lua.dll, on purpose (owner 2026-12-02 09:34: "Leave out hot reload and loading other mods"):
//  - one mod (FlameKit), loaded once; no reloading when its files change;
//  - an error or a 250 ms stop ends THAT call (logged with its stack) and the mod keeps running. EMF pauses the whole
//    mod until a file changes; without a reload that would be until the next start.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct lua_State;

namespace fklua {

// What the game hands the host (plain data: the DLL copies EMF's structs into these)
struct CommandSender {  // EMF's EmfCommandSender (lua.md emf.sender: {chat, entity, account, admin})
    bool chat = false;  // a player typed it in the game's chat
    uint32_t entity = 0;
    uint64_t account = 0;
    bool admin = false;
};
struct NetFrom {  // EMF's EmfNetFrom (lua.md emf.net.channel: from = {player, account, admin, is_local, version})
    uint32_t player = 0;
    uint64_t account = 0;
    uint32_t version = 0;  // the channel version the other side has
    bool admin = false;
    bool local = false;
};
struct NetChannel {  // a channel as emf.net.channel defines it; the DLL puts its own mod id in front of the name
    std::string name;
    uint32_t version = 0;
    bool to_server = false, to_players = false;
    uint32_t max_size = 0, per_10s = 0;  // 0: EMF's defaults (4096 bytes, 100 messages)
};
struct PlayerEvent {  // EMF's EmfPlayerEvent
    enum Kind { Joined = 1, Left = 2, Died = 3 };
    int kind = 0;
    uint64_t account = 0;
    uint32_t player = 0;
    uint32_t killer = 0;  // died: the last hitter within 10 s, else 0
    bool host = false;
    std::string name;
};
struct Hit {  // EMF's EmfHit (lua.md "Hits" says what each becomes in Lua)
    uint32_t attacker = 0, source = 0, target = 0, part = 0;
    int32_t amount = 0, stamina = 0;
    uint32_t flags = 0;          // EMF_HIT_*: 0x1 blocked, 0x2 parried, 0x8 crit, 0x20 backstab, 0x40 weakspot,
                                 // 0x2000 killed, 0x4000 healing, 0x01000000 instant
    uint16_t damage_types = 0;   // a bit per type (0 cut ... 12 explosion)
    uint8_t attacks = 0;         // a bit per attack kind (1 melee ... 64 skill shot)
    uint8_t kind = 0;            // 0 hit, 1 fall, 2 shroud, 3 cold, 4 drowning
    uint32_t weapon_category = 0, weapon_item = 0, program = 0, impact = 0;
    uint16_t reaction = 0;
    bool from_mod = false;
    int32_t health_before = -1, health_after = -1;  // -1: not known
    float position[3] = {0, 0, 0};
};

struct BuffType {  // EMF's EmfBuffType (+ its texts) (lua.md "Buffs": the type table)
    uint32_t id = 0;
    uint8_t slot = 0;        // 0 food, 1 buff, 2 debuff, 3 rested, 4 terrain
    uint8_t apply = 0;       // given again: 0 refused ("once"), 1 timer again ("reset"), 2/3 a new one ("replace")
    uint32_t flags = 0;      // 0x01 hidden, 0x02 saved, 0x04 ends on death
    int64_t default_ns = 0;
    uint32_t follow_up = 0;
    bool has_text = false;   // false on a dedicated server (no game text)
    std::string name, description;
};
struct Buff {  // EMF's EmfBuff (lua.md "Buffs": the list emf.buffs gives)
    uint32_t type = 0, entity = 0, level = 0;
    uint8_t slot = 0;
    bool cleansed = false;
    int64_t total_ns = -1, remaining_ns = -1;  // -1: not known yet
    bool has_name = false;
    std::string name;
};

struct ItemInfo {  // EMF's EmfItemInfo (lua.md emf.item_info: {id, name, max_stack, guid})
    uint32_t id = 0;
    uint16_t max_stack = 0;
    uint8_t guid[16] = {};  // as the game stores it (Windows layout)
    std::string name;       // the debug name
};
struct SpawnPart {  // one component given with a spawn: its hash and the game's bytes
    uint32_t hash = 0;
    std::string bytes;
};
struct TeleportRequest {  // emf.teleport (lua.md 1.7)
    uint32_t entity = 0;
    bool has_pos = false;
    double x = 0, y = 0, z = 0;
    bool ground = false, has_yaw = false;
    double yaw = 0;
    uint32_t spawn_point = 0;
};
struct ItemsRequest {  // EMF's EmfItemsRequest (put_items_ex / take_items)
    uint32_t entity = 0, item = 0, count = 0, level = 0;
    int rarity = -1;   // -1: the game's default
    uint64_t slot = 0;
    bool exact = false;
};

// ---- markers, blocks, enemy orders, paths (fk_lua_space.cpp; EMF 0.6.19's lua.md 1.25, 1.29, 1.32, 1.37) ----
struct Marker {  // EMF's EmfMarker
    uint32_t entity = 0;
    std::string id, text;
    double x = 0, y = 0, z = 0;
    float height = 0, max_distance = 0, bar = 0;
    uint32_t rgba = 0, icon = 0, flags = 0, game_icon = 0;  // flags: 1 world, 2 game map, 4 edge arrow, 8 distance, 16 minimap, 32 bar, 64 plate
    uint32_t health = 0, health_max = 0;  // (0.15.595) a nameplate (flag 64): the health written in its bar
    uint32_t level = 0;                   // (0.15.596) and the level in front of it ("Lvl 45  2000/2000"; 0: none)
    bool dot_only = false;                // (0.15.602) a nameplate of only its diamond (no name, no bar)
    bool no_bar = false;                  // (0.15.604) a nameplate of its name and diamond, no bar
    uint8_t shape = 0;  // 0 diamond, 1 circle, 2 square, 3 none
};
struct BlockInfo {  // EMF's EmfBlockInfo
    uint32_t kind = 0;  // 0 empty, 1 terrain, 2 building
    uint32_t material = 0, fill = 0, hardness = 0;
    int32_t health = 0, damage = -1;  // damage -1: not known
    float x = 0, y = 0, z = 0;
    int32_t world = -1;  // 1 the world's own, 0 a player's, -1 not known
};
struct BreakRequest {  // EMF's EmfBreakBlocks
    uint32_t flags = 0;  // 1 at once, 2 drops, 4 the world's own blocks too, 8 terrain a player placed too
    float x = 0, y = 0, z = 0, radius = 1, height = 0;
    int32_t damage[5] = {0, 0, 0, 0, 0};  // all 0: the game's T4 pickaxe
    std::vector<uint8_t> materials;       // empty: every material
};
struct EnemyOrder {  // EMF's EmfEnemyOrder
    uint32_t enemy = 0, target = 0, flags = 0;  // flags 1: allies
    float seconds = 0;
    int32_t damage = 0;
};
struct PathQuery {  // EMF's EmfPathQuery
    uint32_t owner = 0;
    float from[3] = {0, 0, 0}, to[3] = {0, 0, 0};
    uint16_t moves = 0;  // 1 walk, 4|8|16 jumps, 32 doors, 64 swim
    uint8_t max_jump_up = 0, max_jump_down = 0;
    float width = 0, height = 0;
    bool closest = false;
    uint32_t nodes = 0;
};
struct PathPoint { float x = 0, y = 0, z = 0; uint32_t move = 0, door = 0; };

struct HitRule {  // emf.hit_rule (lua.md "Hits"): who: 0 any, 1 an entity, 2 players, 3 creatures, 4 objects
    int from = 0, to = 0;
    uint32_t from_id = 0, to_id = 0;
    bool crit = false, backstab = false, weakspot = false, healing = false, cancel = false;
    uint16_t types = 0;   // DamageTypeNew bits (0 any)
    uint8_t attacks = 0;  // AttackCategory bits (0 any)
    double scale = 1.0;
    int64_t add = 0, min_health = -1;
    uint32_t kinds = 1;  // bit 0 hits, 1 fall, 2 shroud, 3 cold, 4 drowning
};

// What the host needs from the rest of FlameKit Native. Called with the host's lock held (one Lua call at a time).
class Backend {
public:
    virtual ~Backend() = default;
    // one line for emf_core.log; the DLL writes it as "[flamekit] <line>", as EMF's lua.dll does
    virtual void log(const std::string& line) = 0;
    // the answer to a console / chat command (emf.reply); until FlameKit has its own console: the log
    virtual void reply(const std::string& line) { log(line); }
    // milliseconds from any fixed point (the 250 ms stop, slow-step lines)
    virtual double now_ms() = 0;
    // a world handle's kind (0 server, 1 prediction, 2 client; -1 unknown) and tick (core_shadow.cpp knows both)
    virtual int world_kind(uintptr_t world) = 0;
    virtual uint32_t world_tick(uintptr_t world) = 0;
    // the mod's settings, in the store EMF keeps (<game>\emf\config\<id>.ini): the value as text (false: not declared)
    // and a change with EMF's checks (false: refused, EMF logs why). A change is reported back with
    // Host::setting_changed (EMF's on_setting_changed).
    virtual bool setting_text(const std::string& key, std::string* value) = 0;
    virtual bool setting_set(const std::string& key, const std::string& value) = 0;

    // ---- the game's calls (fk_lua_game.cpp). The defaults: "not here" (an offline test overrides what it tests) ----
    virtual uint32_t session() { return 0; }                // EMF server_session: changes when a world loads
    virtual std::string session_token() { return std::string(); }  // this run of the game and its hosted session
    virtual uint32_t local_player() { return 0; }
    virtual bool request_save() { return false; }
    // a console / chat command; the game calls Host::command(id, ...) when it is typed
    virtual bool command_add(const std::string& /*full_name*/, const std::string& /*help*/, bool /*players*/, int /*id*/) { return false; }
    // mod messages (EMF v27); the game calls Host::net_message for each one that arrives
    virtual bool net_channel(const NetChannel& /*c*/) { return false; }
    virtual bool net_to_server(const std::string& /*channel*/, const std::string& /*data*/) { return false; }
    virtual bool net_to_player(uintptr_t /*world*/, uint32_t /*player*/, const std::string& /*channel*/, const std::string& /*data*/) { return false; }
    virtual uint32_t net_to_players(uintptr_t /*world*/, const std::string& /*channel*/, const std::string& /*data*/) { return 0; }
    virtual uint32_t net_peer(uintptr_t /*world*/, uint32_t /*player*/, const std::string& /*channel*/) { return 0; }
    // the world's data (EMF's WorldFile of this mod: <game>\emf\config\<id>\<slot>.txt and .players.txt), from the server
    // world's step: true once per world load, with its text
    virtual bool world_data_poll(std::string* /*text*/) { return false; }
    virtual bool world_data_save(const std::string& /*text*/) { return false; }
    virtual bool player_data(uint64_t /*account*/, std::string* /*text*/) { return false; }  // false: not readable now (nil)
    virtual bool player_data_save(uint64_t /*account*/, const std::string& /*text*/) { return false; }
    // whether the game tells the host about players (Host::player_event) and hits (Host::hit) on this core and build
    virtual bool players_available() { return false; }
    virtual bool hits_available() { return false; }
    // players' chat lines (Host::chat), where players' chat is on
    virtual bool chat_available() { return false; }
    // keys: a key's code from its name ("G", "F7", "Space", "0xba"; 0 = not a key) and whether it is held now (EMF's
    // keys::down: only while the game is in front; EMF's core reads mods' keys as up while its console or a wheel has
    // them and, with its "chat key gate" on (emf_core.log), while the game's chat or rename box is open)
    virtual uint32_t key_code(const std::string& /*name*/) { return 0; }
    virtual bool key_held(uint32_t /*code*/) { return false; }
    // whether this process hosts a server world now (on_key runs after the server world's step then, else the client's)
    virtual bool hosts_server() { return false; }
    // every entity id of the world (world:entities)
    virtual void entities(uintptr_t /*world*/, std::vector<uint32_t>* /*out*/) {}
    // a player's chat name (players' chat on) / character name (the Social tab's); false: not known (nil)
    virtual bool player_name(uintptr_t /*world*/, uint32_t /*player*/, std::string* /*out*/) { return false; }
    virtual bool character_name(uintptr_t /*world*/, uint32_t /*player*/, std::string* /*out*/) { return false; }
    // buffs (EMF v32): the types (all), one type, an entity's active buffs in slot order
    virtual void buff_types(uintptr_t /*world*/, std::vector<BuffType>* /*out*/) {}
    virtual bool buff_type(uintptr_t /*world*/, uint32_t /*id*/, BuffType* /*out*/) { return false; }
    virtual void buffs(uintptr_t /*world*/, uint32_t /*entity*/, std::vector<Buff>* /*out*/) {}

    // ---- items and changes to the world (fk_lua_world.cpp) ----
    virtual uint32_t find_item(uintptr_t /*world*/, const std::string& /*debug_name*/) { return 0; }
    virtual bool item_info(uintptr_t /*world*/, uint32_t /*id*/, ItemInfo* /*out*/) { return false; }
    // the name the game shows (game: the player's language always); false: none (the dedicated server, ...)
    virtual bool item_name(uintptr_t /*world*/, uint32_t /*id*/, bool /*game*/, std::string* /*out*/) { return false; }
    virtual std::string language() { return std::string(); }  // "en_us", ...; "" when not known
    // (0.15.637) what the build menu's materials on hand hold of FlameKit's blocks now (the player's game; "" elsewhere)
    virtual std::string materials_on_hand() { return std::string(); }
    // a template at x, y, z (metres) with extra spawn components: the new entity id, 0 if refused (logged)
    virtual uint32_t spawn(uintptr_t /*world*/, const uint8_t* /*guid16*/, double /*x*/, double /*y*/, double /*z*/,
                           const std::vector<SpawnPart>& /*parts*/) { return 0; }
    virtual bool destroy(uintptr_t /*world*/, uint32_t /*entity*/) { return false; }
    virtual uint32_t give(uintptr_t /*world*/, uint32_t /*player*/, uint32_t /*item*/, uint32_t /*count*/) { return 0; }
    // put items into / take them out of an inventory; the game's answer comes later as Host::items_done(world, token, n)
    virtual bool items_put(uintptr_t /*world*/, const ItemsRequest& /*r*/, uint64_t /*token*/) { return false; }
    virtual bool items_take(uintptr_t /*world*/, const ItemsRequest& /*r*/, uint64_t /*token*/) { return false; }
    virtual bool tell(uintptr_t /*world*/, uint32_t /*player*/, const std::string& /*text*/, bool /*system*/) { return false; }
    virtual bool time_of_day(uintptr_t /*world*/, double* /*hours*/) { return false; }
    virtual bool attribute_add(uintptr_t /*world*/, uint32_t /*entity*/, uint32_t /*attr_id*/, int32_t /*delta*/) { return false; }
    // moves an entity as fast travel does; the answer comes as Host::teleport_done(world, token, ...); false: refused (why)
    virtual bool teleport(uintptr_t /*world*/, const TeleportRequest& /*r*/, uint64_t /*token*/, std::string* why) {
        *why = "teleport is not in this host";
        return false;
    }
    // an attribute's value from the game's own registry (its slot in the entity's Health / Stamina / Mana); false: not known
    virtual bool attribute_get(uintptr_t /*world*/, uint32_t /*entity*/, uint32_t /*attr_id*/, int64_t* /*value*/) { return false; }
    virtual bool damage(uintptr_t /*world*/, uint32_t /*attacker*/, uint32_t /*target*/, int32_t /*amount*/) { return false; }
    // a rule for entity hits before they land: its id, 0 when refused (FlameKit's hook is not there)
    virtual uint32_t hit_rule_add(const HitRule& /*r*/) { return 0; }
    virtual bool hit_rule_remove(uint32_t /*id*/) { return false; }

    // the game's own "E <verb>" prompt on an entity of the server world (EMF v25); a press comes back as
    // Host::offer_used(world, player, entity). verb: a loca id (0 = Use); sequence: 0 touch, 1 button; flags: 1 low
    // priority, 2 build mode
    virtual bool offer(uintptr_t /*world*/, uint32_t /*entity*/, uint32_t /*verb*/, const std::string& /*text*/, int /*sequence*/,
                       uint32_t /*range_m*/, uint32_t /*flags*/) { return false; }
    virtual bool offer_remove(uintptr_t /*world*/, uint32_t /*entity*/) { return false; }
    virtual bool offered(uintptr_t /*world*/, uint32_t /*entity*/) { return false; }
    // the radial wheel on this game's screen (EMF v10): the pick comes back as Host::wheel_done(world, token, choice)
    virtual bool wheel_open(const std::string& /*title*/, const std::vector<std::string>& /*labels*/, uint32_t /*hold_key*/,
                            uint64_t /*token*/) { return false; }

    // ---- markers (EMF v33): this game's own (false where nothing draws) / sent to a player's game (0 = every player) ----
    virtual bool marker_set(const Marker& /*m*/) { return false; }
    virtual bool marker_remove(const std::string& /*id*/) { return false; }
    virtual uint32_t marker_clear() { return 0; }
    virtual uint32_t marker_send(uint32_t /*player*/, const Marker& /*m*/) { return 0; }
    virtual uint32_t marker_unsend(uint32_t /*player*/, const std::string& /*id*/) { return 0; }
    // ---- blocks (EMF v44 / v47) on the server world: false = nil (clear line, not loaded, not the server world) ----
    virtual bool block_at(uintptr_t /*world*/, float /*x*/, float /*y*/, float /*z*/, BlockInfo* /*out*/) { return false; }
    virtual bool find_wall(uintptr_t /*world*/, const float* /*from*/, const float* /*to*/, bool /*terrain*/, BlockInfo* /*out*/) { return false; }
    // the answer comes as Host::break_done(world, token, ...); 0: refused (why)
    virtual uint32_t break_blocks(uintptr_t /*world*/, const BreakRequest& /*r*/, uint64_t /*token*/, std::string* why) {
        *why = "breaking blocks is not in this host";
        return 0;
    }
    // ---- enemy orders (EMF v39) ----
    virtual uint32_t enemy_order(uintptr_t /*world*/, const EnemyOrder& /*o*/, std::string* why) {
        *why = "enemy orders are not in this host";
        return 0;
    }
    virtual bool enemy_order_cancel(uint32_t /*id*/) { return false; }
    virtual uint32_t enemy_target(uintptr_t /*world*/, uint32_t /*enemy*/) { return 0; }
    // ---- paths on the game's path grid (EMF v37): the answer comes as Host::path_done; 0: refused (why) ----
    virtual uint32_t path_find(uintptr_t /*world*/, const PathQuery& /*q*/, uint64_t /*token*/, std::string* why) {
        *why = "paths are not in this host";
        return 0;
    }
    virtual bool path_cancel(uint32_t /*id*/) { return false; }

    // ---- the game's data (fk_lua_data.cpp: the decoder; types from the game's own reflection, game_types.cpp) ----
    // a component's data / its template half (hash: the type's FNV-1a-32 hash; size: the game's size), nullptr if none
    virtual void* component(uintptr_t /*world*/, uint32_t /*hash*/, uint32_t /*entity*/, uint64_t* /*size*/) { return nullptr; }
    virtual const void* template_component(uintptr_t /*world*/, uint32_t /*hash*/, uint32_t /*entity*/, uint64_t* /*size*/) { return nullptr; }
    // engine events: listen (kind 0 server, 2 client; the game calls Host::event(id, ...) for each), declare the ones the
    // mod sends, and queue one (its bytes, laid out by the game's own type) for the next step of that world kind
    virtual bool event_listen(int /*kind*/, const std::string& /*short_name*/, uint32_t /*size*/, int /*id*/) { return false; }
    virtual bool emits_add(int /*kind*/, const std::vector<std::string>& /*short_names*/) { return false; }
    // bytes: the event laid out by the game's type; mask: 1 for each byte the mod gave (the rest stays what the game
    // set, e.g. the timeStamp EMF fills in)
    virtual bool emit_queue(int /*kind*/, const std::string& /*short_name*/, const std::string& /*bytes*/, const std::string& /*mask*/) { return false; }
};

struct Options {
    std::string mod_dir;           // the mod's folder, as emf.dir gives it (<game>\emf\mods\flamekit, no slash at the end)
    double call_limit_ms = 250.0;  // EMF: "A call that runs longer than 250 ms (an endless loop) is stopped"
    size_t memory_limit = size_t(256) << 20;  // EMF: "A Lua mod may use up to 256 MB of memory"
    double slow_step_ms = 50.0;    // one world step of all on_tick callbacks over this: logged at most once a minute
    int client_skips_max = 30;     // EMF: a client step leaves the mod out while its server step is busy, at most 30 in a row
};

class Host {
public:
    Host(Backend& backend, Options options);
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    // Reads mod.json (id, main, settings), opens Lua, runs `prelude` (tests only; empty in the game), then the mod's
    // main file. False: logged why; the host stays empty (tick does nothing).
    bool load(const std::string& prelude = std::string());
    bool loaded() const;
    const std::string& id() const;

    // Every step of a world (server, client): the setting changes reported since the last step, then every on_tick
    // callback with that world. Any thread; one Lua call at a time.
    void tick(uintptr_t world);

    // EMF's on_setting_changed for this mod: queued, given to the Lua (emf.on_setting_changed) at the next tick.
    void setting_changed(const std::string& key);

    // From the game, on the world's thread (fk_lua_game.cpp): a command typed (args without the command's name), a mod
    // message that arrived (`server_side`: on the server world, else on a player's client world), a player who joined,
    // left or died, a hit that landed.
    void command(int id, uintptr_t world, const std::vector<std::string>& args, const CommandSender& who);
    void net_message(const std::string& channel, bool server_side, uintptr_t world, const NetFrom& from, const std::string& data);
    void player_event(uintptr_t world, const PlayerEvent& e);
    void hit(uintptr_t world, const Hit& h);
    void chat(uintptr_t world, uint64_t account, uint32_t entity, const std::string& text);
    void event(int id, uintptr_t world, const void* data, uint32_t size);
    // the game's answer to an emf.put / emf.take (Backend::items_put / items_take): how many were put in / taken out
    // (0.15.657) shown: the game's own PickupEvent went with a put (the pickup on the player's screen): emf.put's callback
    // gets it as its third argument
    void items_done(uintptr_t world, uint64_t token, uint32_t done, bool shown = false);
    // the game moved an entity of emf.teleport, or gave up (reason): fn(moved, x, y, z, info, world)
    void teleport_done(uintptr_t world, uint64_t token, bool moved, double x, double y, double z, double distance, bool off_target,
                       const std::string& reason, uint32_t entity);
    // a player pressed E on an entity with the mod's offer (emf.offer) / picked in a wheel (choice 0-based, -1 cancelled)
    void offer_used(uintptr_t world, uint32_t player, uint32_t entity);
    void wheel_done(uintptr_t world, uint64_t token, int choice);

    // emf.break_blocks' answer (status 0 done, 1 cancelled, 2 failed): fn(world, result)
    void break_done(uintptr_t world, uint64_t token, uint32_t status, uint32_t damaged, uint32_t removed, uint32_t dropped);
    // emf.path_find's answer (status: EMF_PATH_* 1..8): fn(world, result, points)
    void path_done(uintptr_t world, uint64_t token, uint32_t status, bool reaches, float length, const std::vector<PathPoint>& points);

    // Tests: run a chunk in the mod's state; false and `error` when it fails.
    bool run(const std::string& code, std::string* error = nullptr);
    lua_State* state();  // tests only

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

// fk_lua_json.cpp: emf.json (encode, decode, null), and the decoder for mod.json
void open_json(lua_State* L);  // pushes the emf.json table
// Decodes `text`; pushes the value (true) or nothing and sets `error` (false). Never raises (but out of memory).
bool json_decode_push(lua_State* L, const char* text, size_t len, std::string* error);

}  // namespace fklua
