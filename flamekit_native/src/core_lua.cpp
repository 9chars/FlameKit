// core_lua.cpp (2026-12-02, EMF replacement phase 2, step 2): connects FlameKit's own Lua host (fk_lua_host.*) to the game.
// ON by default since 0.15.569 (owner 2026-12-02 20:12); the line "off lua_host" in fk_switches.txt (next to this DLL)
// turns it off (EMF's lua.dll runs FlameKit then). In every process (a player's game, a dedicated server):
//  - the host loads emf\mods\flamekit (mod.json, main.lua) when this DLL loads;
//  - it gets every world step through emf::api()->on_tick (FlameKit's own tick dispatch when core.ticks is on, else
//    EMF's), with the world handle, its kind and tick from emf::api() (FlameKit's own world access where it has taken
//    over: core_shadow.cpp);
//  - its settings are EMF's settings of the mod "flamekit" (setting_text / setting_set / on_setting_changed), the same
//    ones EMF's Mods tab, EMF.exe and this DLL's emf::setting_* read;
//  - its log lines go into emf_core.log as "[flamekit] ...", as EMF's lua.dll writes them;
//  - (step 3) commands, mod messages, world and player data (EMF's WorldFile of "flamekit": the same files), player
//    events, hits, players' chat, keys and the entity list go to EMF's native functions (the Backend below);
//  - (step 4) the game's data: components and template halves by EMF's get_component / get_template_component (the
//    LAYOUT comes from the game's own reflection, fk_lua_data.cpp), engine events by EMF's on_event, the Lua's own
//    events by one ECS program per emf.emits call (register_program_def + emit_event).
// main.lua returns at once when EMF's lua.dll runs it without "off lua_host" (it checks emf.host, which only
// FlameKit's host has), so FlameKit's Lua never runs twice.
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "emf/emf.hpp"
#include "emf/keys.hpp"
#include "emf/storage.hpp"
#include "core_hits.hpp"
#include "core_attrs.hpp"
#include "core_teleport.hpp"
#include "core_orders.hpp"
#include "core_markers.hpp"
#include "core_offers.hpp"
#include "core_items.hpp"
#include "emf_more.hpp"
#include "fk_lua_host.hpp"
#include "fk_switch.hpp"
#include "fk_status.hpp"

// whether the core's table has the function (an older core's table is shorter)
#define FK_HAS(f) (emf::api() && emf::api()->size >= offsetof(EmfApi, f) + sizeof(emf::api()->f) && emf::api()->f)

const EmfApi* fk_core_emf_api();  // core_shadow.cpp: EMF's own table (all of it: EMF 0.6.19's calls past 0.6.6's)
bool fk_item_name(uint32_t id, bool game, std::string* out);  // custom_blocks.cpp: the game's own item names
namespace {
constexpr const char* kLuaMod = "flamekit";  // the Lua part's mod id: its log prefix, its settings, its world data
// EMF puts a DLL's mod messages under its own mod id ("a channel goes under your own mod id"; only EMF's lua.dll may
// use a Lua mod's): FlameKit's host sends "flamekit/<name>" as "flamekit_native/<name>". So with "on lua_host" a game and
// a server must both have it on (or both off) for FlameKit's messages to arrive.
constexpr const char* kNetPrefix = "flamekit_native/";

fklua::Host* g_host = nullptr;  // lives for the whole process (world steps may come until the very end)
emf::WorldFile g_world_file(kLuaMod);  // the same files as EMF's lua.dll: emf\config\flamekit\<slot>.txt, .players.txt
bool g_players = false, g_hits = false, g_chat = false;  // what EMF said when the host asked for them
thread_local bool t_in_command = false;  // emf.reply goes to the command's answer only inside a command

std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
EmfWorld* raw(uintptr_t w) { return reinterpret_cast<EmfWorld*>(w); }

// names EMF keeps pointers to (commands, channels): they live as long as the process
std::deque<std::string> g_names;
const char* keep(const std::string& s) {
    g_names.push_back(s);
    return g_names.back().c_str();
}
struct ChannelRec { std::string short_name; };
std::deque<ChannelRec> g_channels;

// emf.emits / emf.emit: one ECS program per emits call, on its world kind; each step it sends what the Lua queued,
// writing only the bytes the Lua gave over the event EMF hands out (EMF sets the timeStamp)
struct EmitProgram {
    struct Pending { const char* name; std::string bytes, mask; };
    std::vector<const char*> out;  // the events it sends, NULL-terminated
    std::mutex mu;
    std::vector<Pending> queue;
};
std::deque<EmitProgram> g_programs;            // a deque: the programs never move (EMF keeps their address)
std::map<std::string, EmitProgram*> g_emit_by;  // "<kind>|<event>" -> its program
std::atomic<int> g_emit_waiting{0};
int g_program_n = 0;

void emit_program(void* ctx, void* user) {
    auto* p = static_cast<EmitProgram*>(user);
    std::vector<EmitProgram::Pending> take;
    {
        std::lock_guard<std::mutex> l(p->mu);
        take.swap(p->queue);
    }
    if (take.empty()) return;
    g_emit_waiting -= static_cast<int>(take.size());
    for (const EmitProgram::Pending& e : take) {
        auto* ev = static_cast<uint8_t*>(emf::api()->emit_event(ctx, e.name, static_cast<uint32_t>(e.bytes.size())));
        if (!ev) continue;  // EMF logged why
        for (size_t i = 0; i < e.bytes.size(); ++i)
            if (e.mask[i]) ev[i] = static_cast<uint8_t>(e.bytes[i]);
    }
}

// Mod messages, E presses, player events, hits and chat lines come from EMF outside a world step, where EMF refuses spawn / give / put ("call it from
// an on_tick/run_on_world callback, on the world passed to it"; the first live test 15:27: the companion's Inventory
// chest). So they are handed to the Lua at the start of that world's next step (inside FlameKit's on_tick), as EMF's
// lua.dll does.
std::mutex g_defer_mu;
std::vector<std::pair<EmfWorld*, std::function<void()>>> g_deferred;
void defer(EmfWorld* w, std::function<void()> fn) {
    std::lock_guard<std::mutex> l(g_defer_mu);
    if (g_deferred.size() >= 4096) g_deferred.erase(g_deferred.begin());  // a world that stopped stepping: the oldest go
    g_deferred.emplace_back(w, std::move(fn));
}
void run_deferred(EmfWorld* w) {
    std::vector<std::function<void()>> now;
    {
        std::lock_guard<std::mutex> l(g_defer_mu);
        for (auto it = g_deferred.begin(); it != g_deferred.end();) {
            if (it->first == w) {
                now.push_back(std::move(it->second));
                it = g_deferred.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (auto& fn : now) fn();
}

void net_cb(EmfWorld* w, const EmfNetFrom* f, const void* data, uint32_t size, void* user, bool server_side) {
    if (!g_host || !f) return;
    fklua::NetFrom from;
    from.player = f->player;
    from.account = f->account;
    from.version = f->peer_version;
    from.admin = f->admin != 0;
    from.local = f->local != 0;
    defer(w, [name = static_cast<ChannelRec*>(user)->short_name, server_side, w, from, text = std::string(static_cast<const char*>(data), size)] {
        if (g_host) g_host->net_message(name, server_side, reinterpret_cast<uintptr_t>(w), from, text);
    });
}

class EmfBackend : public fklua::Backend {
public:
    void log(const std::string& line) override { EMF_LOG(kLuaMod, "%s", line.c_str()); }
    double now_ms() override {
        static const double per_ms = [] {
            LARGE_INTEGER f;
            QueryPerformanceFrequency(&f);
            return static_cast<double>(f.QuadPart) / 1000.0;
        }();
        LARGE_INTEGER c;
        QueryPerformanceCounter(&c);
        return static_cast<double>(c.QuadPart) / per_ms;
    }
    int world_kind(uintptr_t world) override {
        const EmfApi* a = emf::api();
        return a && a->world_kind && world ? a->world_kind(reinterpret_cast<EmfWorld*>(world)) : -1;
    }
    uint32_t world_tick(uintptr_t world) override {
        const EmfApi* a = emf::api();
        return a && a->world_tick && world ? a->world_tick(reinterpret_cast<EmfWorld*>(world)) : 0;
    }
    // as emf::setting_text, but telling "not declared" apart from an empty value (see setting_text in emf_api.h)
    bool setting_text(const std::string& key, std::string* value) override {
        if (!emf::has_v13()) return false;
        char first[128];
        first[1] = 1;
        const uint32_t n = emf::api()->setting_text(kLuaMod, key.c_str(), first, sizeof first);
        if (n == 0) {
            value->clear();
            return first[1] == 0;
        }
        if (n < sizeof first) {
            value->assign(first, n);
            return true;
        }
        std::string big(n + 1, '\0');
        emf::api()->setting_text(kLuaMod, key.c_str(), big.data(), n + 1);
        big.resize(n);
        *value = std::move(big);
        return true;
    }
    bool setting_set(const std::string& key, const std::string& value) override {
        return emf::set_setting(kLuaMod, key.c_str(), value);
    }

    // ---- the game's calls (fk_lua_game.cpp), each on EMF's function ----
    void reply(const std::string& line) override {
        if (t_in_command && FK_HAS(command_reply)) emf::api()->command_reply("%s", line.c_str());
        else log(line);
    }
    uint32_t session() override { return FK_HAS(server_session) ? emf::api()->server_session() : 0; }
    std::string session_token() override {  // this process (its id and start time) and its hosted session
        FILETIME created{}, a{}, b{}, c{};
        GetProcessTimes(GetCurrentProcess(), &created, &a, &b, &c);
        char buf[64];
        std::snprintf(buf, sizeof buf, "%08lx-%08lx%08lx-%u", GetCurrentProcessId(), created.dwHighDateTime, created.dwLowDateTime, session());
        return buf;
    }
    uint32_t local_player() override { return FK_HAS(local_player) ? emf::api()->local_player() : 0; }
    bool request_save() override { return FK_HAS(request_save) && emf::api()->request_save(); }
    bool command_add(const std::string& name, const std::string& help, bool players, int id) override {
        if (!FK_HAS(register_command_ex)) return false;
        EmfCommandDef d{};
        d.size = sizeof d;
        d.flags = players ? EMF_COMMAND_PLAYERS : 0u;
        d.name = keep(name);
        d.help = keep(help);
        d.user = reinterpret_cast<void*>(static_cast<intptr_t>(id));
        d.cb = [](EmfWorld* w, int argc, const char* const* argv, void* user) {
            if (!g_host) return;
            std::vector<std::string> args;
            for (int i = 1; i < argc; ++i) args.emplace_back(argv[i] ? argv[i] : "");
            fklua::CommandSender who;
            if (FK_HAS(command_sender)) {
                EmfCommandSender s{};
                s.size = sizeof s;
                if (emf::api()->command_sender(&s)) {
                    who.chat = s.from_chat != 0;
                    who.entity = s.entity;
                    who.account = s.account;
                    who.admin = s.admin != 0;
                }
            }
            const bool before = t_in_command;
            t_in_command = true;
            g_host->command(static_cast<int>(reinterpret_cast<intptr_t>(user)), reinterpret_cast<uintptr_t>(w), args, who);
            t_in_command = before;
        };
        return emf::api()->register_command_ex(&d);
    }
    bool net_channel(const fklua::NetChannel& c) override {
        if (!FK_HAS(net_channel)) return false;
        g_channels.push_back(ChannelRec{c.name});
        EmfNetChannel d{};
        d.size = sizeof d;
        d.version = c.version;
        d.name = keep(kNetPrefix + c.name);
        d.flags = (c.to_server ? EMF_NET_TO_SERVER : 0u) | (c.to_players ? EMF_NET_TO_PLAYERS : 0u);
        d.max_size = c.max_size;
        d.per_10s = c.per_10s;
        d.on_server = [](EmfWorld* w, const EmfNetFrom* f, const void* data, uint32_t size, void* u) { net_cb(w, f, data, size, u, true); };
        d.on_player = [](EmfWorld* w, const EmfNetFrom* f, const void* data, uint32_t size, void* u) { net_cb(w, f, data, size, u, false); };
        d.user = &g_channels.back();
        return emf::api()->net_channel(&d);
    }
    bool net_to_server(const std::string& ch, const std::string& data) override {
        return FK_HAS(net_to_server) && emf::api()->net_to_server((kNetPrefix + ch).c_str(), data.data(), static_cast<uint32_t>(data.size()));
    }
    bool net_to_player(uintptr_t w, uint32_t player, const std::string& ch, const std::string& data) override {
        return FK_HAS(net_to_player) &&
               emf::api()->net_to_player(raw(w), player, (kNetPrefix + ch).c_str(), data.data(), static_cast<uint32_t>(data.size()));
    }
    uint32_t net_to_players(uintptr_t w, const std::string& ch, const std::string& data) override {
        return FK_HAS(net_to_players) ? emf::api()->net_to_players(raw(w), (kNetPrefix + ch).c_str(), data.data(), static_cast<uint32_t>(data.size())) : 0;
    }
    uint32_t net_peer(uintptr_t w, uint32_t player, const std::string& ch) override {
        return FK_HAS(net_peer) ? emf::api()->net_peer(raw(w), player, (kNetPrefix + ch).c_str()) : 0;
    }
    bool world_data_poll(std::string* text) override {
        bool got = false;
        g_world_file.poll([&](const std::string& t) {
            *text = t;
            got = true;
        });
        return got;
    }
    bool world_data_save(const std::string& text) override { return g_world_file.save(text); }
    bool player_data(uint64_t account, std::string* text) override {
        const auto t = g_world_file.player(account);
        if (!t) return false;
        *text = *t;
        return true;
    }
    bool player_data_save(uint64_t account, const std::string& text) override { return g_world_file.save_player(account, text); }
    bool players_available() override { return g_players; }
    bool hits_available() override { return g_hits; }
    bool chat_available() override { return g_chat; }
    uint32_t key_code(const std::string& name) override { return emf::keys::parse_key(widen(name)); }
    bool key_held(uint32_t code) override { return emf::keys::down(code); }
    bool hosts_server() override { return FK_HAS(server_world) && emf::api()->server_world() != nullptr; }
    // ---- the game's data (fk_lua_data.cpp) ----
    void* component(uintptr_t w, uint32_t hash, uint32_t entity, uint64_t* size) override {
        return FK_HAS(get_component) && w ? emf::api()->get_component(raw(w), hash, entity, size) : nullptr;
    }
    const void* template_component(uintptr_t w, uint32_t hash, uint32_t entity, uint64_t* size) override {
        return FK_HAS(get_template_component) && w ? emf::api()->get_template_component(raw(w), hash, entity, size) : nullptr;
    }
    bool event_listen(int kind, const std::string& name, uint32_t size, int id) override {
        if (!FK_HAS(on_event)) return false;
        return emf::api()->on_event(kind == 2 ? EMF_WORLD_CLIENT : EMF_WORLD_SERVER, keep(name), size,
                                    [](EmfWorld* w, const void* ev, uint32_t sz, void* u) {
                                        if (g_host) g_host->event(static_cast<int>(reinterpret_cast<intptr_t>(u)), reinterpret_cast<uintptr_t>(w), ev, sz);
                                    },
                                    reinterpret_cast<void*>(static_cast<intptr_t>(id)));
    }
    bool emits_add(int kind, const std::vector<std::string>& names) override {
        if (!FK_HAS(register_program_def) || !FK_HAS(emit_event)) return false;
        std::vector<std::string> fresh;
        for (const std::string& n : names)
            if (!g_emit_by.count(std::to_string(kind) + "|" + n)) fresh.push_back(n);
        if (fresh.empty()) return true;
        g_programs.emplace_back();
        EmitProgram& p = g_programs.back();
        for (const std::string& n : fresh) p.out.push_back(keep(n));
        p.out.push_back(nullptr);
        EmfProgramDef d{};
        d.size = sizeof d;
        d.name = keep("flamekit_lua_emits_" + std::to_string(++g_program_n));
        d.world_kind = kind == 2 ? EMF_WORLD_CLIENT : EMF_WORLD_SERVER;
        d.fn = emit_program;
        d.user = &p;
        d.events_out = p.out.data();
        if (!emf::api()->register_program_def(&d)) return false;  // EMF logged why
        for (const std::string& n : fresh) g_emit_by[std::to_string(kind) + "|" + n] = &p;
        return true;
    }
    bool emit_queue(int kind, const std::string& name, const std::string& bytes, const std::string& mask) override {
        const auto it = g_emit_by.find(std::to_string(kind) + "|" + name);
        if (it == g_emit_by.end()) return false;
        if (bytes.size() >= 256) {  // EMF: "Events of 256 bytes or more cannot be sent"
            log("emf.emit: " + name + " has " + std::to_string(bytes.size()) + " bytes: events of 256 bytes or more cannot be sent");
            return false;
        }
        if (g_emit_waiting.load() >= 256) {
            log("emf.emit: too many events waiting (more than 256)");
            return false;
        }
        EmitProgram& p = *it->second;
        const char* stored = nullptr;
        for (const char* o : p.out)
            if (o && name == o) stored = o;
        std::lock_guard<std::mutex> l(p.mu);
        p.queue.push_back(EmitProgram::Pending{stored, bytes, mask});
        ++g_emit_waiting;
        return true;
    }
    bool player_name(uintptr_t w, uint32_t player, std::string* out) override {
        char buf[256] = {};
        if (!FK_HAS(player_name) || !w || !emf::api()->player_name(raw(w), player, buf, sizeof buf) || !buf[0]) return false;
        *out = buf;
        return true;
    }
    bool character_name(uintptr_t w, uint32_t player, std::string* out) override {
        char buf[256] = {};
        if (!FK_HAS(player_character_name) || !w || !emf::api()->player_character_name(raw(w), player, buf, sizeof buf) || !buf[0]) return false;
        *out = buf;
        return true;
    }
    // a buff type's name (0) or description (1) in the player's language; false on a dedicated server (no game text)
    static bool buff_text(uint32_t id, uint32_t which, std::string* out) {
        char buf[512] = {};
        if (!FK_HAS(buff_text) || !emf::api()->buff_text(id, which, buf, sizeof buf)) return false;
        *out = buf;
        return true;
    }
    static fklua::BuffType convert(const EmfBuffType& t) {
        fklua::BuffType b;
        b.id = t.id;
        b.slot = t.slot;
        b.apply = t.apply_type;
        b.flags = t.flags;
        b.default_ns = t.default_ns;
        b.follow_up = t.follow_up;
        b.has_text = buff_text(t.id, 0, &b.name);
        if (b.has_text) buff_text(t.id, 1, &b.description);
        return b;
    }
    void buff_types(uintptr_t w, std::vector<fklua::BuffType>* out) override {  // the EmfBuffType of 0.6.6 = 0.6.19's
        if (!FK_HAS(buff_types) || !w) return;
        const uint32_t n = emf::api()->buff_types(raw(w), nullptr, 0);
        std::vector<EmfBuffType> v(n);
        for (EmfBuffType& t : v) t.size = sizeof t;
        const uint32_t got = n ? emf::api()->buff_types(raw(w), v.data(), n) : 0;
        for (uint32_t i = 0; i < got && i < n; ++i) out->push_back(convert(v[i]));
    }
    bool buff_type(uintptr_t w, uint32_t id, fklua::BuffType* out) override {
        if (!FK_HAS(buff_type) || !w) return false;
        EmfBuffType t{};
        t.size = sizeof t;
        if (!emf::api()->buff_type(raw(w), id, &t)) return false;
        *out = convert(t);
        return true;
    }
    void buffs(uintptr_t w, uint32_t entity, std::vector<fklua::Buff>* out) override {  // at most 40 (lua.md)
        if (!FK_HAS(buffs_of) || !w) return;
        EmfBuff v[40] = {};
        for (EmfBuff& b : v) b.size = sizeof b;
        const uint32_t n = emf::api()->buffs_of(raw(w), entity, v, 40);
        for (uint32_t i = 0; i < n && i < 40; ++i) {
            fklua::Buff b;
            b.type = v[i].type;
            b.entity = v[i].entity;
            b.slot = v[i].slot;
            b.cleansed = v[i].cleansed != 0;
            b.level = v[i].level;
            b.total_ns = v[i].total_ns;
            b.remaining_ns = v[i].remaining_ns;
            b.has_name = buff_text(v[i].type, 0, &b.name);
            out->push_back(b);
        }
    }
    // ---- items and changes to the world (fk_lua_world.cpp) ----
    uint32_t find_item(uintptr_t w, const std::string& name) override {
        return FK_HAS(find_item) && w ? emf::api()->find_item(raw(w), name.c_str()) : 0;
    }
    bool item_info(uintptr_t w, uint32_t id, fklua::ItemInfo* out) override {
        if (!FK_HAS(item_info) || !w) return false;
        EmfItemInfo i{};
        i.size = sizeof i;
        if (!emf::api()->item_info(raw(w), id, &i)) return false;
        out->id = i.item_id;
        out->max_stack = i.max_stack;
        std::memcpy(out->guid, i.guid, 16);
        out->name.assign(i.name, strnlen(i.name, sizeof i.name));
        return true;
    }
    bool item_name(uintptr_t w, uint32_t id, bool game, std::string* out) override {
        // (2026-12-03) FlameKit's own lookup first: EMF's is off on game build 1313305 (custom_blocks.cpp fk_item_name)
        if (fk_item_name(id, game, out) && !out->empty()) return true;
        if (!FK_HAS(item_name)) return false;
        char buf[256] = {};
        const uint32_t n = emf::api()->item_name(raw(w), id, game ? EMF_ITEM_NAME_GAME_TEXT : 0u, buf, sizeof buf);
        if (n == 0) return false;
        if (n < sizeof buf) {
            out->assign(buf, n);
            return true;
        }
        std::string big(n + 1, '\0');
        emf::api()->item_name(raw(w), id, game ? EMF_ITEM_NAME_GAME_TEXT : 0u, big.data(), n + 1);
        big.resize(n);
        *out = std::move(big);
        return true;
    }
    std::string language() override {
        if (!FK_HAS(game_language)) return std::string();
        char code[32] = {};
        return emf::api()->game_language(code, sizeof code) ? std::string(code) : std::string();
    }
    uint32_t spawn(uintptr_t w, const uint8_t* guid, double x, double y, double z, const std::vector<fklua::SpawnPart>& parts) override {
        if (!w) return 0;
        if (parts.empty()) return FK_HAS(spawn) ? emf::api()->spawn(raw(w), guid, x, y, z) : 0;
        if (!FK_HAS(spawn_ex)) return 0;
        std::vector<EmfComponentInit> init;
        for (const fklua::SpawnPart& p : parts) init.push_back(EmfComponentInit{p.hash, static_cast<uint32_t>(p.bytes.size()), p.bytes.data()});
        return emf::api()->spawn_ex(raw(w), guid, x, y, z, init.data(), static_cast<uint32_t>(init.size()));
    }
    bool destroy(uintptr_t w, uint32_t entity) override { return FK_HAS(destroy) && w && emf::api()->destroy(raw(w), entity); }
    uint32_t give(uintptr_t w, uint32_t player, uint32_t item, uint32_t count) override {
        return FK_HAS(give_item) && w ? emf::api()->give_item(raw(w), player, item, count) : 0;
    }
    static void items_cb(EmfWorld* w, uint32_t, uint32_t, uint32_t, uint32_t done, void* user) {
        if (g_host) g_host->items_done(reinterpret_cast<uintptr_t>(w), reinterpret_cast<uint64_t>(user), done);
    }
    static EmfItemsRequest request(const fklua::ItemsRequest& r, uint64_t token) {
        EmfItemsRequest q{};
        q.size = sizeof q;
        q.entity = r.entity;
        q.item = r.item;
        q.count = r.count;
        q.level = r.level;
        if (r.rarity >= 0) {
            q.rarity = static_cast<uint8_t>(r.rarity);
            q.flags |= EMF_ITEMS_RARITY;
        }
        if (r.exact) q.flags |= EMF_ITEMS_EXACT_SLOT;
        q.slot = r.slot;
        q.cb = items_cb;
        q.user = reinterpret_cast<void*>(token);
        return q;
    }
    // FlameKit's own put / take (core_items.cpp) where it works, else EMF's (off on 1313305)
    static bool own_items(uintptr_t w, const fklua::ItemsRequest& r, uint64_t token, bool take) {
        fkitems::Request q;
        q.take = take;
        q.entity = r.entity;
        q.item = r.item;
        q.count = r.count;
        q.level = r.level;
        q.rarity = r.rarity;
        q.slot = r.slot;
        q.exact = r.exact;
        q.token = token;
        q.world = raw(w);
        return fkitems::queue(q);
    }
    bool items_put(uintptr_t w, const fklua::ItemsRequest& r, uint64_t token) override {
        if (!w) return false;
        if (fkitems::available()) return own_items(w, r, token, false);
        if (FK_HAS(put_items_ex)) {
            const EmfItemsRequest q = request(r, token);
            return emf::api()->put_items_ex(raw(w), &q);
        }
        return FK_HAS(put_items) && emf::api()->put_items(raw(w), r.entity, r.item, r.count, items_cb, reinterpret_cast<void*>(token));
    }
    bool items_take(uintptr_t w, const fklua::ItemsRequest& r, uint64_t token) override {
        if (!w) return false;
        if (fkitems::available()) return own_items(w, r, token, true);
        if (!FK_HAS(take_items)) return false;
        const EmfItemsRequest q = request(r, token);
        return emf::api()->take_items(raw(w), &q);
    }
    bool tell(uintptr_t w, uint32_t player, const std::string& text, bool system) override {
        if (!w) return false;
        if (FK_HAS(chat_tell_ex)) return emf::api()->chat_tell_ex(raw(w), player, text.c_str(), system ? EMF_CHAT_SYSTEM : 0u);
        return FK_HAS(chat_tell) && emf::api()->chat_tell(raw(w), player, text.c_str());
    }
    bool time_of_day(uintptr_t w, double* hours) override {
        if (!w) return false;
        const auto h = emf::detail::time_of_day_with(emf::api(), raw(w));
        if (!h) return false;
        *hours = *h;
        return true;
    }
    bool attribute_add(uintptr_t w, uint32_t entity, uint32_t attr, int32_t delta) override {
        if (fkattrs::available()) return w && fkattrs::add(raw(w), entity, attr, delta);  // FlameKit's own (the game's code)
        return FK_HAS(attribute_add) && w && emf::api()->attribute_add(raw(w), entity, attr, delta);
    }
    bool teleport(uintptr_t w, const fklua::TeleportRequest& t, uint64_t token, std::string* why) override {  // FlameKit's own (core_teleport.cpp)
        if (!w || world_kind(w) != 0) {
            *why = "only on the server world";
            return false;
        }
        fktp::Request r;
        r.world = raw(w);
        r.entity = t.entity;
        r.has_pos = t.has_pos;
        r.x = t.x, r.y = t.y, r.z = t.z;
        r.ground = t.ground;
        r.has_yaw = t.has_yaw;
        r.yaw_deg = t.yaw;
        r.spawn_point = t.spawn_point;
        r.token = token;
        return fktp::queue(r, why);
    }
    bool attribute_get(uintptr_t w, uint32_t entity, uint32_t attr, int64_t* value) override {
        return w && fkattrs::get(raw(w), entity, attr, value);
    }
    bool damage(uintptr_t w, uint32_t attacker, uint32_t target, int32_t amount) override {
        return FK_HAS(damage) && w && emf::api()->damage(raw(w), attacker, target, amount);
    }
    bool offer(uintptr_t w, uint32_t entity, uint32_t verb, const std::string& text, int sequence, uint32_t range, uint32_t flags) override {
        if (fkoffers::available()) {  // FlameKit's own (core_offers.cpp): the server world only
            if (!w || world_kind(w) != 0) return false;
            fkoffers::Options o;
            o.verb = verb;
            o.sequence = sequence == 1 ? EMF_SEQUENCE_BUTTON : EMF_SEQUENCE_TOUCH;
            o.range = range;
            o.flags = flags;
            std::string why;
            if (fkoffers::offer(entity, o, &why)) return true;
            static int said = 0;
            if (said++ < 12) EMF_LOG(kLuaMod, "emf.offer on %u refused: %s", entity, why.c_str());
            return false;
        }
        if (!FK_HAS(offer) || !w) return false;
        EmfOffer o{};
        o.size = sizeof o;
        o.verb = verb;
        o.text = text.empty() ? nullptr : keep(text);
        o.sequence = sequence == 1 ? EMF_SEQUENCE_BUTTON : EMF_SEQUENCE_TOUCH;
        o.range_m = static_cast<uint8_t>(range);
        o.flags = static_cast<uint8_t>(flags);
        return emf::api()->offer(raw(w), entity, &o, [](EmfWorld* ww, uint32_t player, uint32_t ent, void*) {
            defer(ww, [ww, player, ent] {
                if (g_host) g_host->offer_used(reinterpret_cast<uintptr_t>(ww), player, ent);
            });
        }, nullptr);
    }
    bool offer_remove(uintptr_t w, uint32_t entity) override {
        if (fkoffers::available()) return fkoffers::remove(entity);
        return FK_HAS(offer_remove) && w && emf::api()->offer_remove(raw(w), entity);
    }
    bool offered(uintptr_t w, uint32_t entity) override {
        if (fkoffers::available()) return fkoffers::offered(entity);
        return FK_HAS(offer_active) && w && emf::api()->offer_active(raw(w), entity);
    }
    bool wheel_open(const std::string& title, const std::vector<std::string>& labels, uint32_t hold_key, uint64_t token) override {
        if (!FK_HAS(wheel_open) || labels.empty() || labels.size() > 64) return false;
        std::vector<const char*> items;
        for (const std::string& l : labels) items.push_back(l.c_str());
        EmfWheel wh{};
        wh.size = sizeof wh;
        wh.title = title.empty() ? nullptr : keep(title);  // kept: EMF copies the labels, the title is not said
        wh.items = items.data();  // EMF copies the labels
        wh.count = static_cast<uint32_t>(items.size());
        wh.hold_key = hold_key;
        wh.world_kind = EMF_WORLD_CLIENT;
        wh.cb = [](EmfWorld* ww, int choice, void* user) {
            if (g_host) g_host->wheel_done(reinterpret_cast<uintptr_t>(ww), reinterpret_cast<uint64_t>(user), choice);
        };
        wh.user = reinterpret_cast<void*>(token);
        return emf::api()->wheel_open(&wh);
    }
    uint32_t hit_rule_add(const fklua::HitRule& h) override {  // FlameKit's own hook (core_hits.cpp)
        fkhits::Rule r;
        r.from = h.from;
        r.to = h.to;
        r.from_id = h.from_id;
        r.to_id = h.to_id;
        r.crit = h.crit;
        r.backstab = h.backstab;
        r.weakspot = h.weakspot;
        r.healing = h.healing;
        r.types = h.types;
        r.attacks = h.attacks;
        r.cancel = h.cancel;
        r.scale = h.scale;
        r.add = h.add;
        r.min_health = h.min_health;
        r.kinds = h.kinds;
        return fkhits::add(r);
    }
    bool hit_rule_remove(uint32_t id) override { return fkhits::remove(id); }

    // ---- markers, blocks, enemy orders, paths: EMF 0.6.19's own (emf_more.hpp; its table, not FlameKit's 0.6.6 copy) ----
    static const EmfApi* more() { return fk_core_emf_api(); }
    static emf_more::Marker emf_marker(const fklua::Marker& m) {
        emf_more::Marker e{};
        e.size = sizeof e;
        e.entity = m.entity;
        e.id = m.id.c_str();
        e.x = m.x; e.y = m.y; e.z = m.z;
        e.text = m.text.empty() ? nullptr : m.text.c_str();
        e.height = m.height;
        e.max_distance = m.max_distance;
        e.rgba = m.rgba;
        e.icon = m.icon;
        e.flags = m.flags;
        e.shape = m.shape;
        e.game_icon = m.game_icon;
        e.bar = m.bar;
        return e;
    }
    // (2026-12-04) FlameKit's own markers (core_markers.cpp) where they work: EMF 0.6.19 draws none on 1313305
    static fkmarks::Mark own_mark(const fklua::Marker& m) {
        fkmarks::Mark k;
        k.id = m.id;
        k.text = m.text;
        k.entity = m.entity;
        k.x = m.x; k.y = m.y; k.z = m.z;
        k.height = m.height;
        k.max_distance = m.max_distance;
        k.bar = m.bar;
        k.rgba = m.rgba;
        k.flags = m.flags;
        k.shape = m.shape;
        return k;
    }
    bool marker_set(const fklua::Marker& m) override {
        if (fkmarks::drawing()) return fkmarks::set(own_mark(m));
        auto f = emf_more::get(more(), &emf_more::Table::marker_set);
        if (!f) return false;
        const emf_more::Marker e = emf_marker(m);
        return f(&e);
    }
    bool marker_remove(const std::string& id) override {
        if (fkmarks::drawing()) return fkmarks::remove(id);
        auto f = emf_more::get(more(), &emf_more::Table::marker_remove);
        return f && f(id.c_str());
    }
    uint32_t marker_clear() override {
        if (fkmarks::drawing()) return fkmarks::clear();
        auto f = emf_more::get(more(), &emf_more::Table::marker_clear);
        return f ? f() : 0;
    }
    uint32_t marker_send(uint32_t player, const fklua::Marker& m) override {
        if (fkmarks::available()) return FK_HAS(server_world) ? fkmarks::send(emf::api()->server_world(), player, own_mark(m)) : 0;
        auto f = emf_more::get(more(), &emf_more::Table::marker_send);
        if (!f) return 0;
        const emf_more::Marker e = emf_marker(m);
        return f(player, &e, 1);
    }
    uint32_t marker_unsend(uint32_t player, const std::string& id) override {
        if (fkmarks::available()) return FK_HAS(server_world) ? fkmarks::unsend(emf::api()->server_world(), player, id) : 0;
        auto f = emf_more::get(more(), &emf_more::Table::marker_unsend);
        return f ? f(player, id.c_str()) : 0;
    }
    static void block_info(const emf_more::BlockInfo& b, fklua::BlockInfo* out) {
        out->kind = b.kind;
        out->material = b.material;
        out->fill = b.fill;
        out->hardness = b.hardness;
        out->health = b.health;
        out->damage = b.damage;
        out->x = b.x; out->y = b.y; out->z = b.z;
        out->world = b.kind == 0 ? -1 : b.world;
    }
    bool block_at(uintptr_t w, float x, float y, float z, fklua::BlockInfo* out) override {
        auto f = emf_more::get(more(), &emf_more::Table::block_at);
        if (!f || !w) return false;
        emf_more::BlockInfo b{};
        b.size = sizeof b;
        b.world = -1;
        if (!f(raw(w), x, y, z, &b)) return false;
        block_info(b, out);
        return true;
    }
    bool find_wall(uintptr_t w, const float* from, const float* to, bool terrain, fklua::BlockInfo* out) override {
        if (!w) return false;
        emf_more::BlockInfo b{};
        b.size = sizeof b;
        b.world = -1;
        bool hit = false;
        auto ex = emf_more::get(more(), &emf_more::Table::find_wall_ex);
        if (ex) {
            hit = ex(raw(w), from, to, terrain ? 0x1u : 0u, &b);
        } else {
            auto f = emf_more::get(more(), &emf_more::Table::find_wall);
            if (!f) return false;
            hit = f(raw(w), from, to, &b);  // an EMF before v47: building blocks only
        }
        if (!hit) return false;
        block_info(b, out);
        return true;
    }
    uint32_t break_blocks(uintptr_t w, const fklua::BreakRequest& r, uint64_t token, std::string* why) override {
        auto f = emf_more::get(more(), &emf_more::Table::break_blocks);
        if (!f) {
            *why = "this EMF has no break_blocks (EMF 0.6.19 or newer)";
            return 0;
        }
        emf_more::BreakBlocks b{};
        b.size = sizeof b;
        b.flags = r.flags;
        b.x = r.x; b.y = r.y; b.z = r.z;
        b.radius = r.radius;
        b.height = r.height;
        for (int i = 0; i < 5; ++i) b.damage[i] = r.damage[i];
        b.material_count = static_cast<uint32_t>(r.materials.size());
        b.materials = r.materials.empty() ? nullptr : r.materials.data();
        const uint32_t id = f(raw(w), &b, [](EmfWorld* world, uint32_t, const emf_more::BreakResult* res, void* user) {
            const uint64_t t = reinterpret_cast<uint64_t>(user);
            const uint32_t status = res ? res->status : 2, damaged = res ? res->damaged : 0, removed = res ? res->removed : 0,
                           dropped = res ? res->dropped : 0;
            defer(world, [world, t, status, damaged, removed, dropped] {
                if (g_host) g_host->break_done(reinterpret_cast<uintptr_t>(world), t, status, damaged, removed, dropped);
            });
        }, reinterpret_cast<void*>(token));
        if (!id) why->assign(b.why, strnlen(b.why, sizeof b.why));
        return id;
    }
    uint32_t enemy_order(uintptr_t w, const fklua::EnemyOrder& o, std::string* why) override {
        // (2026-12-04) FlameKit's own (core_orders): EMF's refuses every enemy on game build 1313305 ("it has no enemy AI
        // to send (DynamicAggro, SelectedTargets)"). `damage` needs EMF's hit rules (off on 1313305): refused here.
        if (fkorders::available()) {
            if (o.damage) { *why = "damage is not given by FlameKit's own enemy orders"; return 0; }
            return fkorders::order(raw(w), o.enemy, o.target, o.seconds, (o.flags & 0x1u) != 0, why);
        }
        auto f = emf_more::get(more(), &emf_more::Table::enemy_order);
        if (!f) {
            *why = "this EMF has no enemy orders (EMF 0.6.19 or newer)";
            return 0;
        }
        emf_more::EnemyOrder e{};
        e.size = sizeof e;
        e.enemy = o.enemy;
        e.target = o.target;
        e.flags = o.flags;
        e.seconds = o.seconds;
        e.damage = o.damage;
        const uint32_t id = f(raw(w), &e);
        if (!id) why->assign(e.why, strnlen(e.why, sizeof e.why));
        return id;
    }
    bool enemy_order_cancel(uint32_t id) override {
        if (fkorders::available()) return fkorders::cancel(id);
        auto f = emf_more::get(more(), &emf_more::Table::enemy_order_cancel);
        return f && f(id);
    }
    uint32_t enemy_target(uintptr_t w, uint32_t enemy) override {
        if (fkorders::available()) return w ? fkorders::target_of(raw(w), enemy) : 0;
        auto f = emf_more::get(more(), &emf_more::Table::enemy_target);
        return f && w ? f(raw(w), enemy) : 0;
    }
    uint32_t path_find(uintptr_t w, const fklua::PathQuery& q, uint64_t token, std::string* why) override {
        auto f = emf_more::get(more(), &emf_more::Table::path_find);
        if (!f) {
            *why = "this EMF has no path_find (EMF 0.6.19 or newer)";
            return 0;
        }
        emf_more::PathQuery e{};
        e.size = sizeof e;
        e.owner = q.owner;
        for (int i = 0; i < 3; ++i) { e.from[i] = q.from[i]; e.to[i] = q.to[i]; }
        e.moves = q.moves;
        e.max_jump_up = q.max_jump_up;
        e.max_jump_down = q.max_jump_down;
        e.width = q.width;
        e.height = q.height;
        e.closest = q.closest ? 1 : 0;
        e.max_nodes = q.nodes;
        const uint32_t id = f(raw(w), &e, [](EmfWorld* world, uint32_t, const emf_more::PathResult* res, const emf_more::PathPoint* pts, void* user) {
            const uint64_t t = reinterpret_cast<uint64_t>(user);
            std::vector<fklua::PathPoint> points;
            const uint32_t status = res ? res->status : 8;
            const bool reaches = res && res->reaches;
            const float length = res ? res->length : 0.0f;
            if (res && pts) {
                const bool doors = res->size >= offsetof(emf_more::PathResult, doors) + sizeof(res->doors) && res->doors;
                const uint32_t n = res->count > 512 ? 512 : res->count;
                points.reserve(n);
                for (uint32_t i = 0; i < n; ++i) {
                    fklua::PathPoint p;
                    p.x = pts[i].x; p.y = pts[i].y; p.z = pts[i].z;
                    p.move = pts[i].move;
                    p.door = doors ? res->doors[i] : 0;
                    points.push_back(p);
                }
            }
            defer(world, [world, t, status, reaches, length, points = std::move(points)] {
                if (g_host) g_host->path_done(reinterpret_cast<uintptr_t>(world), t, status, reaches, length, points);
            });
        }, reinterpret_cast<void*>(token));
        if (!id) *why = "EMF refused the path query (its log says why; on game build 1313305 EMF has paths off)";
        return id;
    }
    bool path_cancel(uint32_t id) override {
        auto f = emf_more::get(more(), &emf_more::Table::path_cancel);
        return f && f(id);
    }

    void entities(uintptr_t w, std::vector<uint32_t>* out) override {
        if (!FK_HAS(for_each_entity) || !w) return;
        emf::api()->for_each_entity(raw(w), [](uint32_t e, void* u) { static_cast<std::vector<uint32_t>*>(u)->push_back(e); }, out);
    }
};

EmfBackend g_backend;

std::string utf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
}  // namespace

// Called by flamekit_native's emf_mod_load once emf::init and core_shadow are set up, in every process.
// `flamekit_dir`: <game>\emf\mods\flamekit\ (with the slash). True when the host runs FlameKit's Lua.
bool fk_lua_host_load(const std::wstring& flamekit_dir) {
    // (owner 2026-12-02 20:12 "I don't need backwards compatibility for a big change like this") FlameKit's own host is
    // ON by default from 0.15.569: the server and the players' games change together with the update (a game and a
    // server must both have it on, or both off: kNetPrefix). "off lua_host" in fk_switches.txt goes back to EMF's lua.dll.
    if (fksw::off("lua_host")) {
        EMF_LOG(kLuaMod, "FlameKit's Lua host: off (\"off lua_host\" in fk_switches.txt: EMF's lua.dll runs FlameKit)");
        return false;
    }
    std::wstring dir = flamekit_dir;
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    fklua::Options o;
    o.mod_dir = utf8(dir);
    g_host = new fklua::Host(g_backend, o);
    fkhits::install();  // hits before they land (emf.hit_rule): FlameKit's own hook, before the Lua adds its rules
    fkitems::install();  // emf.put / emf.take: FlameKit's own, through the game's inventory transaction
    fkattrs::install();  // emf.attribute_add: FlameKit's own, through the game's attribute add
    fkhits::install_env();  // hit rules for fall / shroud / cold / drowning: around the game's own programs
    fktp::install();     // emf.teleport: FlameKit's own, the game's Teleport through its teleport program's command buffer
    fkorders::install(); // (2026-12-04) emf.enemy_order: FlameKit's own (EMF's refuses every enemy on 1313305)
    fkmarks::install();  // (2026-12-04) emf.marker / send_marker: FlameKit's own (EMF draws none on 1313305)
    fkoffers::install([](void* w, uint32_t player, uint32_t entity) {  // emf.offer: FlameKit's own E prompts (the same buffer)
        EmfWorld* ww = static_cast<EmfWorld*>(w);
        defer(ww, [ww, player, entity] {
            if (g_host) g_host->offer_used(reinterpret_cast<uintptr_t>(ww), player, entity);
        });
    });
    // before the Lua runs (it asks whether these work) and before the first world ("died" needs it then)
    g_world_file.attach();
    if (FK_HAS(on_player))
        g_players = emf::api()->on_player([](EmfWorld* w, const EmfPlayerEvent* e, void*) {
            if (!g_host || !e) return;
            fklua::PlayerEvent p;
            p.kind = static_cast<int>(e->kind);
            p.account = e->account;
            p.player = e->player;
            p.killer = e->killer;
            p.host = e->host != 0;
            p.name.assign(e->name, strnlen(e->name, sizeof e->name));
            defer(w, [w, p] {  // (16:00 live: companions spawned on a join were refused) at the world's next step
                if (g_host) g_host->player_event(reinterpret_cast<uintptr_t>(w), p);
            });
        }, nullptr);
    if (FK_HAS(on_hit))
        g_hits = emf::api()->on_hit([](EmfWorld* w, const EmfHit* h, void*) {
            if (!g_host || !h) return;
            fklua::Hit x;
            x.attacker = h->attacker; x.source = h->source; x.target = h->target; x.part = h->part;
            x.amount = h->amount; x.stamina = h->stamina; x.flags = h->flags;
            x.damage_types = h->damage_types; x.attacks = h->attacks; x.kind = h->kind;
            x.weapon_category = h->weapon_category; x.weapon_item = h->weapon_item; x.program = h->program; x.impact = h->impact;
            x.reaction = h->reaction; x.from_mod = h->from_mod != 0;
            x.health_before = h->health_before; x.health_after = h->health_after;
            x.position[0] = h->position[0]; x.position[1] = h->position[1]; x.position[2] = h->position[2];
            defer(w, [w, x] {  // (16:00 live: destroy refused from a hit) at the world's next step
                if (g_host) g_host->hit(reinterpret_cast<uintptr_t>(w), x);
            });
        }, nullptr);
    if (FK_HAS(on_chat))
        g_chat = emf::api()->on_chat([](EmfWorld* w, uint64_t account, uint32_t entity, const char* text, void*) {
            if (!g_host) return;
            defer(w, [w, account, entity, t = std::string(text ? text : "")] {
                if (g_host) g_host->chat(reinterpret_cast<uintptr_t>(w), account, entity, t);
            });
        }, nullptr);
    if (!g_host->load()) {
        EMF_LOG(kLuaMod, "FlameKit's Lua host: FlameKit's Lua did NOT start (the lines above say why); EMF's lua.dll leaves "
                         "it out unless \"off lua_host\" is set, so FlameKit's Lua does not run in this process");
        return false;
    }
    if (emf::has_v13())
        emf::api()->on_setting_changed(kLuaMod, [](EmfWorld*, const char*, const char* key, void*) {
            if (g_host && key) g_host->setting_changed(key);
        }, nullptr);
    // EMF's OWN on_tick (as EMF's lua.dll registers it), not FlameKit's own dispatch (core.ticks): EMF refuses spawn,
    // destroy, give and put outside its own world callbacks ("call it from an on_tick/run_on_world callback")
    const EmfApi* emf_own = fk_core_emf_api();
    auto on_tick = emf_own && emf_own->on_tick ? emf_own->on_tick : emf::api()->on_tick;
    on_tick([](EmfWorld* world, void*) {
        if (!g_host) return;
        run_deferred(world);  // mod messages, E presses, player events, hits, chat since the last step (spawn allowed here)
        fkitems::drain(world, [](void* w, uint64_t token, uint32_t done) {  // FlameKit's own put / take answers
            if (g_host) g_host->items_done(reinterpret_cast<uintptr_t>(w), token, done);
        });
        fkoffers::tick();  // (diagnostic) what an offered entity holds, once
        fktp::drain(world, [](const fktp::Result& r) {  // FlameKit's own teleport answers
            if (g_host) g_host->teleport_done(reinterpret_cast<uintptr_t>(r.world), r.token, r.moved, r.x, r.y, r.z, r.distance, r.off_target,
                                              r.reason, r.entity);
        });
        fkorders::step(world);  // FlameKit's own enemy orders, written again every server step (before Lua's tick)
        fkmarks::step(world);   // FlameKit's own markers: followed places sent (server), the camera read (the player's world)
        g_host->tick(reinterpret_cast<uintptr_t>(world));
    }, nullptr);
    fkstat::set("Lua host", true, "FlameKit's own");
    EMF_LOG(kLuaMod, "FlameKit's Lua host: ON, it runs FlameKit's Lua (EMF's lua.dll leaves it out); from EMF: player events %s, "
                     "hits %s, players' chat %s; mod messages go as \"%s<name>\"", g_players ? "yes" : "NO", g_hits ? "yes" : "NO",
            g_chat ? "yes" : "NO", kNetPrefix);
    {
        using emf_more::Table;
        const EmfApi* t = fk_core_emf_api();
        EMF_LOG(kLuaMod, "FlameKit's Lua host: from EMF's table (size %u): markers %s, sent markers %s, block_at / find_wall %s / %s, "
                         "break_blocks %s, enemy orders %s, path_find %s", t ? t->size : 0u,
                emf_more::get(t, &Table::marker_set) ? "yes" : "NO", emf_more::get(t, &Table::marker_send) ? "yes" : "NO",
                emf_more::get(t, &Table::block_at) ? "yes" : "NO", emf_more::get(t, &Table::find_wall_ex) ? "yes" : "NO",
                emf_more::get(t, &Table::break_blocks) ? "yes" : "NO", emf_more::get(t, &Table::enemy_order) ? "yes" : "NO",
                emf_more::get(t, &Table::path_find) ? "yes" : "NO");
    }
    return true;
}
