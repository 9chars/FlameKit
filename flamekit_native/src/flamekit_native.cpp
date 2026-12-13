// flamekit_native: FlameKit's native part: the minimap, item details, item icons and updates.
//
// EMF gives a mod text lines and windows, but no way to draw a picture that stays on screen. So this mod draws by
// itself, the simple way: a small window of its own that floats over the game's window. The window is "layered"
// (every pixel has its own transparency), lets every click through to the game, never takes the keyboard, and is
// only shown while the game is the window in front. No game code is hooked for it.
//
// What it draws: a round map of the ground around the player, north at the top, painted from the game's own height
// data (read straight from the game's data files), and an arrow for the way the player faces.
//
// Threads: EMF calls on_tick on the game's world thread; that only copies the player's position and facing into
// atomics. A thread of this mod owns the overlay window and redraws it about 30 times a second.
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <functional>
#include <cctype>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <share.h>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core_markers.hpp"
#include "emf/emf.hpp"
#include "emf/generated/components.hpp"
#include "emf/keys.hpp"

#include "fk_log.hpp"
#include "game_layout.hpp"
#include "fk_switch.hpp"
#include "item_icons.hpp"
#include "quest_list.hpp"
#include "ground_cache.hpp"
// custom_blocks.cpp: a FlameKit item's own picture (BC7 256 x 256) and its source item (the junk list's tiles)
bool fk_blocks_item_picture(unsigned int item_id, const unsigned char** bc7_256, unsigned int* source_item);
#include "web_update.hpp"
#include <shellapi.h>  // ShellExecuteW: the Debug section's "Open log folder" (0.15.106)
#pragma comment(lib, "shell32.lib")

#ifndef MOD_ID
#define MOD_ID "flamekit_native"
#endif

namespace gen = emf::gen::ecs;

#include "loadscreen_art.h"
namespace fk_audio { void start(const std::wstring& flamekit_dir); }  // fk_audio.cpp: the Juke Box's music (0.15.659)
#include "fk_status.hpp"
#include "fk_hook.hpp"
#include "fk_sig.hpp"
#include "game_layout.hpp"
extern "C" {
size_t ZSTD_decompress(void* dst, size_t dstCapacity, const void* src, size_t compressedSize);
unsigned ZSTD_isError(size_t code);
}
void fk_blocks_status(int* added, int* total, int* icons, unsigned long long* bytes);
void fk_blocks_set_cursor_item(unsigned int item_id);  // custom_blocks.cpp: the selected building item (preview models)
void fk_blocks_set_player_reader(unsigned int (*item_of)(unsigned int player), unsigned int (*local_id)());  // custom_blocks.cpp
void fk_blocks_world_entering();  // custom_blocks.cpp: a world is being entered: the build menu's lists as the game has them
void fk_blocks_world_entered();   // custom_blocks.cpp: the world is loaded: the picked building material is taken again
void fk_blocks_set_building_material(unsigned int item_id);  // custom_blocks.cpp: the picked building material (2026-11-30 option 2)  // custom_blocks.cpp (the load screen)

bool fk_loca_text(uint32_t tag, std::string* out);  // (0.15.613) custom_blocks.cpp: the game's own text lookup

namespace {
constexpr const char* kMod = MOD_ID;
constexpr const char* kKit = "flamekit";  // the settings live in FlameKit's own mod (one place for the whole kit)
constexpr float kPi = 3.14159265358979f;

// ---- settings (in the flamekit mod's mod.json, group Minimap; changed in EMF's Mods tab) ----

// (0.15.190) The pointer key: names FlameKit gives the keys EMF's key names leave out (mouse buttons, and the left and
// right Shift, Ctrl and Alt: emf::keys::parse_key refuses those), the rest as EMF names them.
struct PointerKeyName {
    uint32_t vk;
    const char* name;
};
static const PointerKeyName kPointerKeyNames[] = {
    {VK_RBUTTON, "MouseRight"}, {VK_MBUTTON, "MouseMiddle"}, {VK_XBUTTON1, "Mouse4"}, {VK_XBUTTON2, "Mouse5"},
    {VK_LSHIFT, "LeftShift"},   {VK_RSHIFT, "RightShift"},   {VK_LCONTROL, "LeftCtrl"}, {VK_RCONTROL, "RightCtrl"},
    {VK_LMENU, "LeftAlt"},      {VK_RMENU, "RightAlt"},
};
// The name written in the settings for pointer-mode key `vk` (FlameKit's own names first, then EMF's).
inline std::string pointer_key_name(uint32_t vk) {
    for (const auto& k : kPointerKeyNames)
        if (k.vk == vk) return k.name;
    std::string name = emf::keys::detail::key_name(vk);
    if (name.rfind("key ", 0) == 0) name = name.substr(4);  // "key 0xba": written "0xba"
    return name;
}
// The pointer-mode key from its setting text (the old choices too; Right Alt when it is empty or unknown).
inline uint32_t pointer_key_vk(const std::string& text) {
    if (text == "right_alt" || text.empty()) return VK_RMENU;  // the old choices (0.15.189 and before)
    if (text == "right_ctrl") return VK_RCONTROL;
    if (text == "caps_lock") return VK_CAPITAL;
    const std::wstring w(text.begin(), text.end());
    for (const auto& k : kPointerKeyNames)
        if (emf::keys::detail::same_ignoring_case(w, k.name)) return k.vk;
    const uint32_t vk = emf::keys::parse_key(w);
    return vk ? vk : VK_RMENU;
}

struct Settings {
    bool show = true;
    bool hide_build = true;  // ui_hide_build: all of FlameKit's UI hides in build mode (switched in the Windows tab)
    bool emf_update = true;  // (0.15.455) emf_update: FlameKit's updater keeps EMF up to date (switched in the About tab)
    int size = 300;          // the dial's width and height in pixels
    int map_opacity = 50;    // (0.15.611) map_opacity: how solid the minimap is, 10-100 % (owner 20:41: 50 %)
    bool square = false;     // map_shape: the dial is a square instead of a circle (0.15.75)
    // (0.15.628, owner 2026-12-05 13:15 "add another option called windowed and allow this window to be resized or made
    // full screen easily? it still needs to contain the display settings for clock. altitude, location, etc") map_shape
    // "window": a window with a title bar, moved and resized like the pinned windows (its place and size: ui_layout.txt,
    // "minimap"), the map a rectangle filling it, the clock and location lines under it; map_full: it fills the game
    // window (its title bar's button, a double click on the title bar, or the key map_full_key)
    bool window = false;
    bool full = false;
    uint32_t full_vk = 0;
    // (0.15.629, owner 13:29 "add another title bar button to toggle transparency on and off") map_solid: the minimap
    // fully solid instead of map_opacity (the windowed minimap's title bar button)
    bool solid = false;
    // (0.15.632, owner 13:45 "add the currently selected way point to the 3d overlay maybe with a label with the waypoint
    // name and how many m away") map_wp_world: the map waypoint in the 3D view
    bool wp_world = true;
    uint32_t toggle_vk = VK_F10;
    uint32_t window_vk = VK_F4;   // opens and closes FlameKit's window (setting window_key)
    uint32_t exp_vk = VK_F6;      // shows and hides the Experimental window (setting exp_window_key, 0.15.74)
    uint32_t party_vk = VK_F7;    // shows and hides the Party window (setting party_window_key, 0.15.81)
    uint32_t board_vk = VK_F5;    // shows and hides the PvP Leaderboard (setting board_window_key, 0.15.95)
    uint32_t messages_vk = VK_F8; // shows and hides the Messages window (setting messages_window_key, 0.15.123)
    // (0.15.403, owner 2026-11-21 15:39 "add a font size setting for each tab under the "Messages" section in the
    // "Settings" tab") the Messages window's letter height per tab: Chat, Battle, Loot (msg_size_chat/_battle/_loot)
    int msg_px[3] = {13, 13, 13};
    int pointer_vk = VK_RMENU;    // held: the pointer for the pinned windows (setting pointer_key)
    bool pointer_toggle = false;  // pointer_toggle (0.15.79): one press shows the pointer, the next (or Esc) puts it away
    uint32_t zoom_in_vk = 0, zoom_out_vk = 0;
    int zoom = 2;            // index into kRanges
    bool markers = true;     // altars and the map markers you have found
    bool water = true;       // the water sources you placed
    bool players = true;     // other players
    bool custom = true;      // the markers the player placed on the map
    bool hidden[64] = {};             // by style: its filter is switched off in the Minimap tab
    bool enemies = true;              // (0.15.612) the monsters near: red dots (filter "en" in map_hide)
    bool chests_gold = true, chests_blue = true;  // (0.15.618) the chests the player has been near (filters "cg", "cb")
    bool undiscovered = false;        // also the places the player has not found yet, faded
    bool undiscovered_names = false;  // and their name on the line under the dial when one is nearest (same as above)
    bool clock = true;       // the time of day under the dial
    bool big_text = false;   // dials bigger than Large magnify the map, its symbols and its letters (off: they show more of the world)
    bool altitude = true;    // how high the player is, in metres, at the end of the clock's line
    bool where = true;       // the region and the place the player is in, under the clock
    bool labels = true;      // names under the markers at the closer zoom steps
    bool hide_menus = true;  // hidden while the game shows its mouse pointer (the big map, the bag, any menu)
    bool move = false;       // being moved: shown in menus too, and the mouse can drag it
    int pos_x = -1, pos_y = -1;  // where the player dragged it: thousandths of the free width and height; -1: the corner
};
constexpr float kRanges[] = {50, 80, 120, 200, 350, 600, 1000};  // metres from the middle to the rim, per zoom step
constexpr int kRangeCount = 7;
std::mutex g_settings_lock;
Settings g_settings;

void read_filters(Settings& s);  // below, with the list of marker styles

// The height of the minimap's letters for a dial `n` pixels wide. They grow with the dial up to the Large size (300)
// and stay there on bigger dials, where bigger letters only take room; `big_text` lets them keep growing.
int letter_px(const Settings& s, int n) {
    const int px = std::max(12, n / 14);
    return s.big_text ? px : std::min(px, 21);
}

// A copy of the settings as last read.
Settings settings() {
    std::lock_guard<std::mutex> l(g_settings_lock);
    return g_settings;
}

// Reads FlameKit's settings from EMF (minimap, keys, window) into g_settings.
void read_settings() {
    Settings s;
    s.show = emf::setting_bool(kKit, "map_show", true);
    s.size = static_cast<int>(emf::setting_float(kKit, "map_size", 300.0));
    s.size = std::clamp(s.size, 100, 600);
    s.map_opacity = std::clamp(static_cast<int>(emf::setting_float(kKit, "map_opacity", 50.0) + 0.5), 10, 100);
    const std::string shape = emf::setting_text(kKit, "map_shape", "circle");
    s.square = shape == "square";
    s.window = shape == "window";
    s.full = emf::setting_bool(kKit, "map_full", false);
    s.solid = emf::setting_bool(kKit, "map_solid", false);
    s.wp_world = emf::setting_bool(kKit, "map_wp_world", true);
    const std::string fkey = emf::setting_text(kKit, "map_full_key", "");
    s.full_vk = fkey.empty() ? 0 : emf::keys::parse_key(std::wstring(fkey.begin(), fkey.end()));
    const std::string key = emf::setting_text(kKit, "map_toggle_key", "F10");
    s.toggle_vk = key.empty() ? 0 : emf::keys::parse_key(std::wstring(key.begin(), key.end()));
    const std::string zin = emf::setting_text(kKit, "map_zoom_in_key", "NumpadAdd");
    s.zoom_in_vk = zin.empty() ? 0 : emf::keys::parse_key(std::wstring(zin.begin(), zin.end()));
    const std::string zout = emf::setting_text(kKit, "map_zoom_out_key", "NumpadSubtract");
    s.zoom_out_vk = zout.empty() ? 0 : emf::keys::parse_key(std::wstring(zout.begin(), zout.end()));
    // (0.15.112, owner) the zoom keys act even while the player types in the game's chat: only F1-F12 and the numpad keys
    // (features/settings.lua refuses others when they are chosen; a hand-edited ini gets none)
    auto game_key = [](uint32_t vk) { return (vk >= VK_F1 && vk <= VK_F12) || (vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) ? vk : 0u; };
    s.zoom_in_vk = game_key(s.zoom_in_vk);
    s.zoom_out_vk = game_key(s.zoom_out_vk);
    s.full_vk = game_key(s.full_vk);  // (0.15.628) the windowed minimap's full screen key, likewise
    s.zoom = std::clamp(static_cast<int>(emf::setting_float(kKit, "map_zoom", 2.0) + 0.5), 0, kRangeCount - 1);
    const std::string wkey = emf::setting_text(kKit, "window_key", "F4");
    s.window_vk = wkey.empty() ? 0 : emf::keys::parse_key(std::wstring(wkey.begin(), wkey.end()));
    const std::string ekey = emf::setting_text(kKit, "exp_window_key", "F6");
    s.exp_vk = ekey.empty() ? 0 : emf::keys::parse_key(std::wstring(ekey.begin(), ekey.end()));
    const std::string pwkey = emf::setting_text(kKit, "party_window_key", "F7");
    s.party_vk = pwkey.empty() ? 0 : emf::keys::parse_key(std::wstring(pwkey.begin(), pwkey.end()));
    const std::string mkey = emf::setting_text(kKit, "messages_window_key", "F8");
    s.messages_vk = mkey.empty() ? 0 : emf::keys::parse_key(std::wstring(mkey.begin(), mkey.end()));
    s.msg_px[0] = std::clamp(static_cast<int>(emf::setting_float(kKit, "msg_size_chat", 13.0) + 0.5), 9, 28);
    s.msg_px[1] = std::clamp(static_cast<int>(emf::setting_float(kKit, "msg_size_battle", 13.0) + 0.5), 9, 28);
    s.msg_px[2] = std::clamp(static_cast<int>(emf::setting_float(kKit, "msg_size_loot", 13.0) + 0.5), 9, 28);
    const std::string bkey = emf::setting_text(kKit, "board_window_key", "F5");
    s.board_vk = bkey.empty() ? 0 : emf::keys::parse_key(std::wstring(bkey.begin(), bkey.end()));
    // (0.15.190, owner: "bind any key to it that I want (including mouse buttons)") the pointer key is any key or
    // mouse button but the left one, by FlameKit's own names (pointer_key_vk); 0.15.189 and before: right_alt,
    // right_ctrl or caps_lock, still read
    s.pointer_vk = pointer_key_vk(emf::setting_text(kKit, "pointer_key", "RightAlt"));
    s.pointer_toggle = emf::setting_bool(kKit, "pointer_toggle", false);
    s.markers = true;  // its own switch is gone: the marker filters (map_hide) decide
    s.water = true;  // its own switch is gone: the marker filters (map_hide) decide
    s.players = emf::setting_bool(kKit, "map_players", true);
    s.custom = true;  // its own switch is gone: the marker filters (map_hide) decide
    s.undiscovered = emf::setting_bool(kKit, "map_undiscovered", false);
    read_filters(s);
    s.undiscovered_names = s.undiscovered;  // their names follow "names under the markers", like every other marker's
    s.clock = emf::setting_bool(kKit, "map_clock", true);
    s.altitude = emf::setting_bool(kKit, "map_altitude", true);
    s.big_text = emf::setting_bool(kKit, "map_big_text", false);
    s.where = emf::setting_bool(kKit, "map_where", true);
    s.labels = emf::setting_bool(kKit, "map_labels", true);
    s.hide_menus = emf::setting_bool(kKit, "map_hide_in_menus", true);
    s.hide_build = emf::setting_bool(kKit, "ui_hide_build", true);
    s.emf_update = emf::setting_bool(kKit, "emf_update", true);  // (0.15.455) also true with an older Lua part (not declared)
    s.move = false;  // set by the UI thread while the pointer is out (the setting map_move is gone since 0.15.34)
    s.pos_x = static_cast<int>(emf::setting_float(kKit, "map_x", -1.0));
    s.pos_y = static_cast<int>(emf::setting_float(kKit, "map_y", -1.0));
    std::lock_guard<std::mutex> l(g_settings_lock);
    g_settings = s;
}

// ---- what the world thread tells the overlay thread ----

std::atomic<float> g_x{0}, g_z{0};        // the player's place in metres (x east, z north)
std::atomic<float> g_y{0};                // how high the player is, in metres
std::atomic<float> g_heading{0};          // radians, clockwise from north
std::atomic<uint64_t> g_world_tick{0};   // (the load screen) GetTickCount64 of the player's world's last step
std::atomic<uint64_t> g_seen{0};          // GetTickCount64 of the last update; old = no world

double meters(int64_t fixed) { return static_cast<double>(fixed) / 4294967296.0; }  // 1 m = 2^32

// What is drawn on top of the ground. kind: the marker's row in kStyles. state: the game's visibility (2 visible,
// 3 completed).
constexpr float kNoHeight = -1.0e9f;
struct Marker {
    float x, z;
    uint8_t kind, state;
    std::string name;  // the name a player gave it, when the game has one
    float y = kNoHeight;  // (0.15.125) its height, for the waypoint a click sets (kNoHeight: not known)
};
struct Other {  // another player
    float x, z;
    std::string name;
    std::string label;  // (0.15.279) a companion's own name (name is then its owner's, for the colour)
};
struct Ping {
    float x, z;
    uint64_t at;  // GetTickCount64 when it was seen
};
struct Shared {
    std::mutex lock;
    std::vector<Marker> markers;
    std::vector<Other> players;
    std::vector<Other> companions;  // (0.15.278) companions: x, z and the owner's character name (FarPlayers)
    std::vector<Other> enemies;     // (0.15.612) the living monsters this game knows of: x, z
    std::vector<Ping> pings;
    bool waypoint = false;
    float wx = 0, wy = 0, wz = 0;  // (0.15.632: wy, for the waypoint's marker in the 3D view)
    float time_of_day = -1;  // hours, -1 not known
    bool is_day = true;
    float minutes_left = -1;  // real minutes until night (by day) or day (by night); -1 not known
    std::vector<uint32_t> announced;  // the ids of the places the game announced, oldest first (from its events)
    std::string region, place;        // where the player is: the region, and the named place inside it if any
    struct Spire {
        float x, z;
        std::string region;
    };
    std::vector<Spire> spires;        // every Ancient Spire known, with its region's name (for region_at)
};
Shared g_shared;
void waypoint_mark(const Settings& s);  // (0.15.632) below: the map waypoint in the 3D view

// The party window and the minimap (both on the UI thread): the player followed on the minimap (clicked in the party
// window; "" none), and the players whose health is 0.
std::string g_tracked;
std::unordered_set<std::string> g_down;

// The region at a place (x east, z north, in metres): the one of the nearest Ancient Spire, the same rule as for the
// player's own region on the minimap. Empty when no spire is known yet.
std::string region_at(float x, float z) {
    std::lock_guard<std::mutex> l(g_shared.lock);
    const Shared::Spire* best = nullptr;
    float best_d = 0;
    for (const Shared::Spire& sp : g_shared.spires) {
        const float d = (sp.x - x) * (sp.x - x) + (sp.z - z) * (sp.z - z);
        if (!best || d < best_d) best = &sp, best_d = d;
    }
    return best ? best->region : std::string();
}

// The game's own name for the place whose name tag has this id (see Loca below); false when it is not known.
bool place_name(uint32_t id, std::string& out);

// The game's marker types (its map marker registry, read with a probe on 2026-11-11, game build 1287369). `label` is this mod's own short name for it; the shapes and colours are this
// mod's own, grouped like the game's map filter: flame things gold and orange, dungeons purple and red, places
// cream, green and brown.
enum Shape : uint8_t { kAltar, kDrop, kDiamond, kSquare, kDisc, kTriangle, kTower, kHouse, kRing, kLabel };
// kLabel (0.15.617): no symbol, only the place's name, as the game's own map shows such places (their marker type has
// no icon and showLabel set)
struct Style {
    uint32_t id;         // the game's number for the type: FNV-1a of the 16 bytes of the type id its markers carry
    const char* label;
    Shape shape;
    uint8_t r, g, b;     // the fill
    uint8_t r2, g2, b2;  // the mark in its middle
    float size;          // in symbol units
    uint8_t show;        // 0: once the player has found it; 1: also when the game keeps no "found" state for it; 2: always
    bool custom;         // a marker the player placed: the icon sits on a dark disc
};
constexpr Style kStyles[] = {
    {2756168611u, "Flame Altar", kAltar, 250, 196, 60, 226, 92, 30, 1.0f, 1, false},  // 658ad7a1-2821-4c8b-a908-c2f2f93fd96f
    {2167439548u, "Flame Altar", kAltar, 250, 196, 60, 226, 92, 30, 1.0f, 1, false},  // 65ac1a61-2153-4d55-9fcf-a9994f35c2a7
    {1116990181u, "", kDrop, 96, 176, 244, 96, 176, 244, 1.0f, 1, false},  // 6581fe05-f752-4b40-9de1-2c647c451406
    {2708501182u, "Ancient Spire", kTower, 250, 196, 60, 120, 70, 20, 1.0f, 0, false},  // 2bad3206-cad7-469a-a358-64ea99181416
    {2561857117u, "Ancient Spire", kTower, 150, 150, 156, 70, 70, 76, 1.0f, 0, false},  // cf788a1f-0f2a-464d-903d-51eca6186ee2
    {278227022u, "Travel Point", kRing, 250, 196, 60, 40, 26, 10, 0.8f, 0, false},  // 5ebdad4b-08b6-4578-8d63-fe9917449eaf
    {2068618774u, "Flame Shrine", kDisc, 240, 130, 40, 255, 226, 120, 0.62f, 0, false},  // d486f2ce-66a3-4ef4-86a4-bf2ea9a24373
    {1844990217u, "Flame Sanctum", kSquare, 250, 196, 60, 40, 60, 130, 0.78f, 0, false},  // aee9062f-4642-438e-a743-1cb156b5673a
    {4099254117u, "Gem Forge", kSquare, 236, 120, 44, 60, 24, 10, 0.72f, 0, false},  // 2db08430-3cb3-4962-bda4-ac6d2e57654b
    {2909445535u, "Obelisk", kTriangle, 250, 196, 60, 120, 70, 20, 0.8f, 0, false},  // 643190e1-b5cf-44a2-8001-7508ea877847
    {4293256260u, "Elixir Well", kDiamond, 160, 96, 204, 236, 214, 250, 0.85f, 0, false},  // 8cc3aae1-5041-462d-a03d-bb81cef9c611
    {3089427013u, "Dungeon", kSquare, 150, 90, 200, 236, 214, 250, 0.74f, 0, false},  // f6889e13-fe04-4a7f-99d2-b02195d7e888
    {1322152652u, "Hollow Halls", kSquare, 190, 44, 60, 255, 220, 200, 1.0f, 0, false},  // 8d041ba5-4af7-46c4-b76b-3751c8d5a4d8
    {660000613u, "Shroud Nest", kDisc, 110, 150, 190, 30, 30, 60, 0.72f, 0, false},  // cbe63957-cac4-48be-a127-8137ff2a9c0e
    {1419656634u, "Vault", kTriangle, 170, 110, 210, 40, 20, 60, 0.8f, 0, false},  // 188d04bd-6710-4fea-b38c-34f0dc42eed6
    {1101555824u, "Tomb", kSquare, 150, 140, 170, 50, 44, 66, 0.72f, 0, false},  // 593043e8-6667-4f5e-94e0-52f6e2807956
    {3050313574u, "Village", kHouse, 226, 216, 186, 90, 70, 50, 0.78f, 0, false},  // 8e313547-131a-46fe-b430-c8d028d52573
    {1359276241u, "Farm", kDisc, 150, 196, 110, 50, 80, 30, 0.62f, 0, false},  // fa92b5da-6559-45d5-a7c0-66e3b5d5a90a
    {3675766579u, "Cave", kDisc, 150, 120, 90, 40, 30, 22, 0.66f, 0, false},  // a9ea4318-7cbc-4804-ad6c-7d7a6e229be5
    {1755200041u, "Mine", kTriangle, 170, 170, 176, 60, 60, 66, 0.72f, 0, false},  // 9bdc9998-a8a4-4ede-979d-9a815e106df0
    {1789853740u, "Camp", kTriangle, 226, 216, 186, 90, 70, 50, 0.72f, 0, false},  // c85fd053-92c1-4827-9aff-d8f0dfe73977
    {2704970124u, "Enemy Camp", kTriangle, 226, 80, 64, 60, 14, 10, 0.78f, 0, false},  // fe05bfcd-bd2b-4761-923f-a00e5abd2579
    {2671522318u, "Balefire", kTriangle, 244, 150, 50, 90, 40, 10, 0.72f, 0, false},  // 073adc32-ceee-488a-9321-1d69c78418bb
    {450427246u, "Grave", kDisc, 226, 60, 50, 60, 10, 10, 0.9f, 2, false},  // mapmarker_player_corpse
    {1784071603u, "Flame Altar", kAltar, 250, 196, 60, 60, 160, 60, 1.0f, 1, false},  // mapmarker_spawn_flame_altar
    {3450519378u, "Base", kHouse, 240, 240, 244, 60, 60, 66, 0.8f, 1, false},  // marker_home_base
    {3308163813u, "Quest", kDiamond, 250, 226, 70, 90, 70, 10, 0.8f, 1, false},  // mapmarker_quest
    {2815089672u, "Quest", kDiamond, 250, 150, 40, 90, 40, 10, 0.9f, 1, false},  // mapmarker_questImportant
    {1589260420u, "", kRing, 226, 216, 186, 40, 44, 52, 0.8f, 1, true},  // icon_goal
    {980816720u, "", kRing, 226, 216, 186, 40, 44, 52, 0.8f, 1, true},  // icon_chest
    {1896031902u, "", kRing, 226, 216, 186, 40, 44, 52, 0.8f, 1, true},  // icon_glider
    {2714037481u, "", kRing, 226, 216, 186, 40, 44, 52, 0.8f, 1, true},  // icon_loot
    {3652295404u, "", kRing, 226, 216, 186, 40, 44, 52, 0.8f, 1, true},  // icon_plants
    {681966380u, "", kRing, 226, 216, 186, 40, 44, 52, 0.8f, 1, true},  // icon_wildlife
    {498680621u, "", kRing, 226, 216, 186, 40, 44, 52, 0.8f, 1, true},  // icon_water
    {4264546349u, "", kRing, 226, 216, 186, 40, 44, 52, 0.8f, 1, true},  // icon_fish
    {4004551358u, "", kRing, 226, 216, 186, 40, 44, 52, 0.8f, 1, true},  // icon_ore
    {241522943u, "", kRing, 226, 216, 186, 40, 44, 52, 0.8f, 1, true},  // icon_combat
    // (0.15.617, owner 2026-12-05 08:49 "yes add the new ones, but make sure they have the icon associated with them as
    // well") marker types of game build 1313305 that had no row; their icons and look are the game's own (its marker
    // type list, keen::MapMarkerType, resource 40690 of enshrouded.kfc: tools/gamedata/map_marker_types.py)
    {2949516383u, "Notes", kDiamond, 236, 240, 246, 70, 80, 96, 0.72f, 0, false},  // fffa09d9-623a-4daa-b202-c7b35bfb178b, icon mapmarker_investigation ("Vorgoth Notes")
    {2343026978u, "Notes", kDiamond, 236, 240, 246, 70, 80, 96, 0.5f, 0, false},  // mapmarker_investigation, drawn at 40 (not 70)
    {3507827154u, "", kLabel, 240, 232, 210, 0, 0, 0, 1.0f, 0, false},  // no icon, its name only ("Oasis")
    {2542184947u, "", kLabel, 240, 232, 210, 0, 0, 0, 1.0f, 0, false},  // no icon, its name only ("Twin Peaks")
    {2072506214u, "", kLabel, 240, 232, 210, 0, 0, 0, 1.0f, 0, false},  // no icon, its name only (an event hall)
    {1162749170u, "", kLabel, 240, 232, 210, 0, 0, 0, 1.0f, 0, false},  // no icon, its name only ("Plains for First Base")
};
constexpr int kStyleCount = static_cast<int>(sizeof(kStyles) / sizeof(kStyles[0]));
constexpr int kWaterStyle = 2;
constexpr int kQuestStyle = 26;  // the game's quest mark (mapmarker_quest)
static_assert(kStyles[kQuestStyle].id == 3308163813u, "kQuestStyle is the quest marker's row");

// The filter each style belongs to: its short name in the setting map_hide (a list of the names that are hidden,
// with commas between). The Minimap tab of the panel (features/minimap.lua) has the same names.
constexpr const char* kFilter[] = {
    "al", "al", "wa", "sp", "sp", "tp", "fs", "sa", "sf", "ob", "sr", "ew", "hh", "sn", "va", "to", "vi", "fa", "ca", "mi",
    "cp", "ec", "ba", "gr", "al", "hb", "qu", "qu", "m0", "m1", "m2", "m3", "m4", "m5", "m6", "m7", "m8", "m9",
    "nt", "nt", "lm", "lm", "lm", "lm",  // (0.15.617) notes; landmarks (names only)
};
static_assert(sizeof(kFilter) / sizeof(kFilter[0]) == sizeof(kStyles) / sizeof(kStyles[0]), "one filter name per style");

// Which marker kinds are hidden on the minimap (setting map_hide).
void read_filters(Settings& s) {
    const std::string hide = "," + emf::setting_text(kKit, "map_hide", "") + ",";
    for (int i = 0; i < kStyleCount && i < 64; ++i)
        s.hidden[i] = hide.find(std::string(",") + kFilter[i] + ",") != std::string::npos;
    s.enemies = hide.find(",en,") == std::string::npos;
    s.chests_gold = hide.find(",cg,") == std::string::npos;
    s.chests_blue = hide.find(",cb,") == std::string::npos;
}

// Other players at any distance. The game tells a player's game only about the players near it; FlameKit's half on the
// world's host sends everyone's place, and the Lua part writes it to emf\mods\flamekit\far_players.dat: a line with
// a number that goes up with every list, then a line "x z name" per player. Read here a few times a second; a list
// that stops changing (no FlameKit on this server, or it stopped) is dropped after four seconds.
// (0.15.278, owner 2026-11-18) a line "c x z owner" is a companion, with its owner's character name: kept in its own
// list, never merged with or renamed like a player (older versions skip these lines: they don't start with a number).
struct FarPlayers {
    std::wstring path;
    std::vector<Other> list;
    std::vector<Other> companions;
    std::string seq;
    uint64_t changed = 0, looked = 0;

    // Adds the far players that `players` (the ones this game knows itself, by name) does not have yet.
    void add_to(std::vector<Other>& players, std::vector<Other>& companions_out, uint64_t now) {
        if (path.empty()) {
            wchar_t exe[MAX_PATH];
            const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
            std::wstring dir(exe, n);
            const size_t slash = dir.find_last_of(L"\\/");
            path = (slash == std::wstring::npos ? std::wstring() : dir.substr(0, slash + 1)) + L"emf\\mods\\flamekit\\far_players.dat";
        }
        if (now - looked > 300) {
            looked = now;
            if (FILE* f = _wfsopen(path.c_str(), L"rb", _SH_DENYNO)) {
                char buf[8192];
                const size_t got = fread(buf, 1, sizeof buf - 1, f);
                fclose(f);
                buf[got] = 0;
                const char* p = buf;
                const char* eol = std::strchr(p, '\n');
                std::string first = eol ? std::string(p, eol) : std::string(p);
                while (!first.empty() && first.back() == '\r') first.pop_back();
                if (!first.empty() && first != seq) {  // a new list
                    seq = first;
                    changed = now;
                    list.clear();
                    companions.clear();
                    while (eol && list.size() < 64 && companions.size() < 64) {
                        p = eol + 1;
                        eol = std::strchr(p, '\n');
                        std::string line = eol ? std::string(p, eol) : std::string(p);
                        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
                        const bool companion = line.size() > 2 && line[0] == 'c' && line[1] == ' ';
                        if (companion) line.erase(0, 2);
                        char* after_x = nullptr;
                        char* after_z = nullptr;
                        const float x = std::strtof(line.c_str(), &after_x);
                        if (after_x == line.c_str()) continue;
                        const float z = std::strtof(after_x, &after_z);
                        if (after_z == after_x || x < 0 || x > 10240 || z < 0 || z > 10240) continue;
                        while (*after_z == ' ') ++after_z;
                        std::string rest(after_z), label;
                        if (companion) {  // "owner<TAB>companion's name"
                            const size_t tab = rest.find('\t');
                            if (tab != std::string::npos) {
                                label = rest.substr(tab + 1);
                                rest.erase(tab);
                            }
                        }
                        (companion ? companions : list).push_back({x, z, rest, label});
                    }
                }
            }
        }
        if (now - changed > 4000) return;  // no fresh list: only the players this game knows itself
        companions_out = companions;
        // A joined game knows the players near it only by their connection (account) names: each one takes the name
        // of the list's nearest player (the server's list has character names), when that one is close by.
        for (Other& near_one : players) {
            float best = 30.0f * 30.0f;
            for (const Other& far_one : list) {
                const float dx = near_one.x - far_one.x, dz = near_one.z - far_one.z;
                if (dx * dx + dz * dz < best) {
                    best = dx * dx + dz * dz;
                    near_one.name = far_one.name;
                }
            }
        }
        for (const Other& far_one : list) {
            bool known = false;
            for (const Other& near_one : players) {  // the same player: the same name, or standing in the same place
                const float dx = near_one.x - far_one.x, dz = near_one.z - far_one.z;
                known = known || near_one.name == far_one.name || dx * dx + dz * dz < 30.0f * 30.0f;
            }
            if (!known) players.push_back(far_one);
        }
    }
};
FarPlayers g_far_players;

// The clock: the game's day and night object (EMF's docs: g38_daytime::Daytime). All times in nanoseconds.
void read_clock(emf::World w, float& hours, bool& is_day, float& minutes_left) {
    hours = -1;
    minutes_left = -1;
    const auto* d = static_cast<const uint8_t*>(w.singleton("g38_daytime::Daytime"));
    if (!d) return;
    auto at = [&](size_t offset) {
        int64_t v = 0;
        std::memcpy(&v, d + offset, sizeof v);
        return v;
    };
    const int64_t day = 24ll * 3600ll * 1000000000ll;
    const int64_t day_start = at(0x28), night_start = at(0x30), day_real = at(0x38), night_real = at(0x40), now = at(0x48);
    if (now < 0 || now >= day) return;
    hours = static_cast<float>(static_cast<double>(now) / 3600e9);
    const bool sane = day_start >= 0 && day_start < night_start && night_start < day && day_real > 10000000000ll &&
                      day_real < 36000000000000ll && night_real > 10000000000ll && night_real < 36000000000000ll;
    is_day = sane ? (now >= day_start && now < night_start) : (hours >= 6 && hours < 18);
    static bool said = false;
    if (!said) {
        said = true;
        FK_LOG(fklog::kInfo, "minimap: clock: day starts %.2f h, night starts %.2f h, a day lasts %.1f min, a night %.1f min (%s)",
                day_start / 3600e9, night_start / 3600e9, day_real / 60e9, night_real / 60e9, sane ? "used" : "not used");
    }
    if (!sane) return;
    if (is_day) {
        minutes_left = static_cast<float>(static_cast<double>(night_start - now) / static_cast<double>(night_start - day_start) *
                                          (day_real / 60e9));
    } else {
        const int64_t to_go = now < day_start ? day_start - now : day - now + day_start;
        minutes_left = static_cast<float>(static_cast<double>(to_go) / static_cast<double>(day - (night_start - day_start)) *
                                          (night_real / 60e9));
    }
}

// ---- what the game keeps outside its entities: the player's own map markers and the names players gave things ----
//
// Both live in objects of the client world whose layout EMF's docs do not cover; they were worked out from the running
// game (build 1287369, 2026-11-11). Every read goes through ReadProcessMemory, which fails instead of crashing when
// the memory is not there, and every value is checked; when a check fails the minimap simply shows none of them.
//
// (0.15.622) Until 0.15.621 these reads waited for game build 1287369 (kLayoutsBuild, g_layouts_ok, peek), so a game
// update turned them all off. Now each read proves what it reads (the names, the custom markers, the quest list), so a
// layout a game update moved gives nothing rather than something wrong, and is looked for where it can be.

// (0.15.613-0.15.614 the memory probe that found the custom markers' new layout, marker_probe_scan, is in git.)

// Reads `bytes` at `at` of the game's memory: false (nothing read) where that memory is not there, never a crash. What
// is read with it must prove itself (0.15.627: the one copy for the names, the custom markers and the quest tables).
bool raw_read(uint64_t at, void* into, size_t bytes) {
    SIZE_T got = 0;
    return at > 0x10000 && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(at), into, bytes, &got) && got == bytes;
}

// The names players gave to flame altars, chests and so on: "CustomPlayerStringsSystem" has a pool of entries of
// 0x140 bytes (key at +0x10, a pointer to the text at +0x18 that points at the entry's own +0x38, length at +0x20);
// the pool's size is the u32 at +0x1e0 and its address the pointer at +0x1e8. The game only has the names of things
// near the player, so the ones seen are remembered until the game closes.
void read_custom_names(emf::World w, std::unordered_map<uint64_t, std::string>& names) {
    const uint64_t sys = reinterpret_cast<uint64_t>(w.singleton("CustomPlayerStringsSystem"));
    if (!sys) return;
    // every entry proves itself (its text pointer points at its own +0x38), so a moved layout gives no names rather
    // than wrong ones
    // (2026-12-02, owner: the flame altar names are gone from the minimap) a game update can move the pool's place in
    // the system: {u32 size; ...; pointer} is looked for in its first 0x800 bytes (an entry that points its text at
    // its own +0x38 proves it), +0x1e0 first. Said in the log when it is found somewhere else, or not at all.
    static int64_t at = -1;   // the size's offset found (the pointer 8 bytes after it); -2: looked, not found
    static int looks = 0;
    auto pool_at = [&](uint64_t off, uint32_t* cap, uint64_t* pool) {
        if (!raw_read(sys + off, cap, 4) || !raw_read(sys + off + 8, pool, 8)) return false;
        if (*cap == 0 || *cap > 8192 || *pool < sys || *pool > sys + 0x4000) return false;
        for (uint32_t i = 0; i < *cap && i < 64; ++i) {  // one real entry proves it
            uint64_t key = 0, text = 0;
            if (!raw_read(*pool + uint64_t(i) * 0x140 + 0x10, &key, 8) || !raw_read(*pool + uint64_t(i) * 0x140 + 0x18, &text, 8)) return false;
            if (key && text == *pool + uint64_t(i) * 0x140 + 0x38) return true;
        }
        return false;
    };
    uint32_t capacity = 0;
    uint64_t pool = 0;
    if (at < 0 && looks < 20) {  // until found (the pool may be empty early on): at most 20 looks
        ++looks;
        if (pool_at(0x1e0, &capacity, &pool)) {
            at = 0x1e0;
        } else {
            for (uint64_t off = 0; off < 0x800; off += 8)
                if (pool_at(off, &capacity, &pool)) {
                    at = static_cast<int64_t>(off);
                    EMF_LOG(kMod, "minimap: the names players gave things are at CustomPlayerStringsSystem +0x%llx now (was +0x1e0)",
                            static_cast<unsigned long long>(off));
                    break;
                }
            if (at < 0 && looks == 20)
                EMF_LOG(kMod, "minimap: the names players gave things (flame altars, chests) were NOT found in CustomPlayerStringsSystem "
                              "(a game update moved them?): no names on the minimap");
        }
    }
    if (at < 0) return;
    if (!raw_read(sys + at, &capacity, 4) || !raw_read(sys + at + 8, &pool, 8)) return;
    if (capacity == 0 || capacity > 8192 || pool < sys || pool > sys + 0x4000) return;
    std::vector<uint8_t> all(static_cast<size_t>(capacity) * 0x140);
    if (!raw_read(pool, all.data(), all.size())) return;
    for (uint32_t i = 0; i < capacity; ++i) {
        const uint8_t* e = &all[static_cast<size_t>(i) * 0x140];
        uint64_t key, text, length;
        std::memcpy(&key, e + 0x10, 8);
        std::memcpy(&text, e + 0x18, 8);
        std::memcpy(&length, e + 0x20, 8);
        if (!key || text != pool + static_cast<uint64_t>(i) * 0x140 + 0x38 || length == 0 || length > 0x100) continue;
        names[key].assign(reinterpret_cast<const char*>(e + 0x38), static_cast<size_t>(length));
    }
}

// The markers the game's map marks as quests ("!", in place of their own icon): the step each quest in progress is at
// now, from the game's quest table (quest_list.hpp).
// (0.15.622-0.15.625, owner 2026-12-05 11:04 "do Quest marks on the minimap next") on game build 1313305 the old
// fixed read (+0x34ee0, build 1287369 only) found nothing; the 12-05 11:36 dump of the owner's game showed why: the
// game keeps one record per quest (188), and the one at +0x34ee0 was only one of them. Now the tables are looked for
// in G38UiPlayData (its first kQuestScan bytes), proven by a step that points at a marker the client really has, so
// they are found once the markers have loaded (some 30 s after joining): looked for every kQuestLookMs until then.
// Once found they are read again at every look at the markers (2 s), and looked for again when one is not right.
constexpr uint64_t kQuestScan = 0x200000, kQuestChunk = 0x10000, kQuestLookMs = 15000;
std::string offsets_text(const std::vector<uint64_t>& at) {
    std::string out;
    for (uint64_t o : at) {
        char one[24];
        std::snprintf(one, sizeof one, " +0x%llx", static_cast<unsigned long long>(o));
        out += one;
    }
    return out;
}
// `bytes` from `at` in the object, chunk by chunk, as far as they can be read
void read_object(uint64_t at, uint64_t bytes, std::vector<uint8_t>& out) {
    out.clear();
    for (uint64_t done = 0; done < bytes; done += kQuestChunk) {
        const size_t had = out.size();
        const size_t n = static_cast<size_t>(std::min<uint64_t>(kQuestChunk, bytes - done));
        out.resize(had + n);
        if (!raw_read(at + done, out.data() + had, n)) {
            out.resize(had);
            return;
        }
    }
}
std::vector<uint32_t> quest_marks(emf::World w) {
    std::vector<uint32_t> out;
    const uint64_t ui = reinterpret_cast<uint64_t>(w.singleton("G38UiPlayData"));
    if (!ui) return out;
    static uint64_t found_ui = 0;
    static std::vector<quest_list::Found> tables;  // the game's tables of journal records (empty: not found)
    static uint64_t next_look = 0;
    static int looks = 0, number_logs = 0;
    static size_t said_numbers = 0;
    static bool said_looking = false;
    if (ui != found_ui) tables.clear();  // another client world (another server): found again
    std::vector<uint8_t> all;
    if (!tables.empty()) {
        bool ok = true;
        for (quest_list::Found& t : tables) {
            // each table again from kPre before its first head (marks reads the records' first u32), with room for
            // records added since (the run decides how many)
            read_object(ui + t.first - quest_list::kPre, quest_list::kPre + (t.count + 64) * quest_list::kStride, all);
            const size_t n = all.size() > quest_list::kPre ? quest_list::run_length(all.data(), all.size(), quest_list::kPre) : 0;
            if (n < quest_list::kMinRun) {
                EMF_LOG(kMod, "quest marks: the game's table at G38UiPlayData +0x%llx is gone: looked for again",
                        static_cast<unsigned long long>(t.first));
                ok = false;
                break;
            }
            if (n != t.count) {
                EMF_LOG(kMod, "quest marks: the game's table at +0x%llx has %zu records now (was %zu)",
                        static_cast<unsigned long long>(t.first), n, t.count);
                t.count = n;
            }
            quest_list::marks(all.data() + quest_list::kPre, t.count, out);
        }
        if (ok) return out;
        out.clear();
        tables.clear();
        next_look = 0;
    }
    const uint64_t now = GetTickCount64();
    if (now < next_look) return out;
    next_look = now + kQuestLookMs;
    ++looks;
    std::unordered_set<uint32_t> known;  // the numbers of the game's markers (the client world's MapMarker entities)
    const uint32_t empty = quest_list::empty_number();
    w.for_each_entity([&](uint32_t id) {
        if (const auto* m = w.get<gen::MapMarker>(id)) {
            const uint32_t h = quest_list::marker_number(reinterpret_cast<const uint8_t*>(&m->markerId.bytes), sizeof m->markerId.bytes);
            if (h != empty) known.insert(h);
        }
    });
    if (known.empty()) return out;  // the markers have not loaded yet
    read_object(ui, kQuestScan, all);
    tables = quest_list::find(all.data(), all.size(), known);
    if (!tables.empty()) {
        found_ui = ui;
        std::string where;
        for (const quest_list::Found& t : tables) {
            quest_list::marks(all.data() + t.first, t.count, out);
            char one[48];
            std::snprintf(one, sizeof one, " +0x%llx (%zu)", static_cast<unsigned long long>(t.first), t.count);
            where += one;
        }
        EMF_LOG(kMod, "quest marks: the game's tables found in G38UiPlayData at%s: %zu marked now (look %d, %zu markers known)",
                where.c_str(), out.size(), looks, known.size());
        return out;
    }
    if (!said_looking) {
        said_looking = true;
        EMF_LOG(kMod, "quest marks: the game's quest table was not found yet (%llu KB of G38UiPlayData looked through, %zu "
                      "markers known); looked for every %llu s", static_cast<unsigned long long>(all.size() / 1024), known.size(),
                static_cast<unsigned long long>(kQuestLookMs / 1000));
    }
    // where the game's marker numbers stand in the object, to see how it looks on this build (logged when their count
    // changes, 5 times at most)
    std::vector<uint64_t> at;
    const size_t numbers = quest_list::numbers_at(all.data(), all.size(), known, at);
    if (numbers && numbers != said_numbers && number_logs < 5) {
        said_numbers = numbers;
        ++number_logs;
        EMF_LOG(kMod, "quest marks: not found yet; %zu marker numbers in G38UiPlayData, at%s%s", numbers,
                offsets_text(at).c_str(), numbers > at.size() ? " ..." : "");
    }
    return out;
}

// ---- item icons ----
// The game's item details (GUID and rarity) for the icons FlameKit's window draws (WindowLayer::picture, item_icons.hpp).
struct ItemMeta {
    uint8_t guid[16];
    uint8_t rarity;
};
std::mutex g_item_meta_lock;
std::unordered_map<uint32_t, ItemMeta> g_item_meta;  // filled once, when the item details are written
std::atomic<bool> g_ui_request{false};  // F4 (window_key) was pressed: FlameKit's own UI (ui_thread)
std::atomic<bool> g_exp_toggle{false};  // the Experimental window's key was pressed (ui_thread shows or hides it)
std::atomic<bool> g_party_toggle{false};  // the Party window's key (0.15.81)
std::atomic<bool> g_messages_toggle{false};  // the Messages window's key (0.15.123)
std::atomic<bool> g_board_toggle{false};  // the PvP Leaderboard's key (0.15.95)
// (0.15.100, owner) "Check for updates" clicked: until then (GetTickCount64), an update that is ready shows the update
// dialog again, even when it was shown for that version already
std::atomic<uint64_t> g_update_ask_until{0};
std::atomic<bool> g_changelog_request{false};  // (0.15.193) the About tab's Change Log button: ChangeLogDialog opens

// A key as players read it ("F6", "K"; "" for none), for the window titles (0.15.81, owner: "Experimental [F6]")
std::wstring key_label(uint32_t vk) {
    if (!vk) return L"";
    const std::string n = emf::keys::detail::key_name(vk);
    return std::wstring(n.begin(), n.end());
}

// Every step of the player's world: the minimap and window keys, and what the overlay needs from the world (position, facing, markers, items).
// (2026-12-03) every player's building item in this game's world (NetworkCursor.currentBuildingItemId), read when the
// game asks for a preview model (custom_blocks.cpp model_get1_detour, on the game's main thread, as this tick): the
// world of the last tick, while it is fresh (2 s).
emf::World g_cursor_world{};
uint64_t g_cursor_world_at = 0;
unsigned int cursor_item_read(unsigned int player) {
    __try {
        const auto* nc = g_cursor_world.get<gen::NetworkCursor>(player);
        return nc ? nc->currentBuildingItemId.value : 0u;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
}
unsigned int cursor_item_of(unsigned int player) {
    if (!g_cursor_world_at || GetTickCount64() - g_cursor_world_at > 2000) return 0;
    return cursor_item_read(player);
}
unsigned int cursor_local_id() { return emf::local_player(); }

void on_world_tick(emf::World w) {
    if (!w.is_client()) return;
    g_world_tick.store(GetTickCount64());
    g_cursor_world = w;
    g_cursor_world_at = GetTickCount64();
    static bool reader_set = false;
    if (!reader_set) {
        reader_set = true;
        fk_blocks_set_player_reader(&cursor_item_of, &cursor_local_id);
    }
    const Settings s = settings();
    static emf::keys::Edge toggle;
    if (toggle.pressed(emf::keys::down(s.toggle_vk))) emf::set_setting(kKit, "map_show", s.show ? "0" : "1");
    static emf::keys::Edge full_key;  // (0.15.628) the windowed minimap: full screen and back
    if (s.full_vk && full_key.pressed(emf::keys::down(s.full_vk)) && s.window) emf::set_setting(kKit, "map_full", s.full ? "0" : "1");
    static emf::keys::Edge zoom_in, zoom_out;
    if (s.zoom_in_vk && zoom_in.pressed(emf::keys::down(s.zoom_in_vk)) && s.zoom > 0)
        emf::set_setting(kKit, "map_zoom", std::to_string(s.zoom - 1).c_str());
    if (s.zoom_out_vk && zoom_out.pressed(emf::keys::down(s.zoom_out_vk)) && s.zoom < kRangeCount - 1)
        emf::set_setting(kKit, "map_zoom", std::to_string(s.zoom + 1).c_str());

    static emf::keys::Edge ui_key;  // FlameKit's own UI (ui_thread)
    if (ui_key.pressed(emf::keys::down(s.window_vk))) g_ui_request = true;
    static emf::keys::Edge exp_key;
    if (s.exp_vk && exp_key.pressed(emf::keys::down(s.exp_vk))) g_exp_toggle = true;
    static emf::keys::Edge party_key;
    if (s.party_vk && party_key.pressed(emf::keys::down(s.party_vk))) g_party_toggle = true;
    static emf::keys::Edge board_key;
    if (s.board_vk && board_key.pressed(emf::keys::down(s.board_vk))) g_board_toggle = true;
    static emf::keys::Edge messages_key;
    if (s.messages_vk && messages_key.pressed(emf::keys::down(s.messages_vk))) g_messages_toggle = true;
    {  // (2026-11-29) the building item the player has selected: custom_blocks.cpp's 6m/8m aiming previews. (15:45 "you've
        // got them switched around": NetworkCursor follows a step later than the preview is made) The player's own input
        // (ClientPlayerInputData.createBuildingItemAction, set when the shape is picked) first, NetworkCursor otherwise.
        uint32_t item = 0;
        if (const auto* in = w.get<gen::ClientPlayerInputData>(emf::local_player())) item = in->createBuildingItemAction.itemId.value;
        if (!item)
            if (const auto* nc = w.get<gen::NetworkCursor>(emf::local_player())) item = nc->currentBuildingItemId.value;
        fk_blocks_set_cursor_item(item);
        // (2026-11-30 14:56) the building material picked in the build menu (MaterialSelection): custom_blocks.cpp puts a
        // FlameKit block into the game's building list while it is picked
        // (15:37 owner: placing works, the preview stays red; no pick was ever logged) The player has no MaterialSelection
        // component: the pick is SlotSelection.materialSelection (+200). MaterialSelection is the fallback.
        if (const auto* ss = w.get<gen::SlotSelection>(emf::local_player()))
            fk_blocks_set_building_material(ss->materialSelection.blueprintMaterialDefaultItemId.value);
        else if (const auto* ms = w.get<gen::MaterialSelection>(emf::local_player()))
            fk_blocks_set_building_material(ms->blueprintMaterialDefaultItemId.value);
    }
    const auto* t = w.get<gen::CurrentTransform>(emf::local_player());
    if (!t) return;
    // Item details for FlameKit's panel (a Lua mod cannot read the game's item definitions): once per game start,
    // every item's rarity, level and type go into emf\\mods\\flamekit\\item_details.dat, a line "id rarity level_min
    // level_max category sub_category" per item (the id in hex). Read from the game's own ItemInfo: rarity, category,
    // the byte after it (ammunitionType), itemLevelRange (min, max). (2026-12-01) Their places come from the game's own
    // type data (game_layout.hpp: 0x17, 0xcc, 0xcd, 0x674 in build 1287369; the level range at 0x678 in 1313305); when
    // they are not found nothing is written and the panel shows what it knows itself.
    {
        static bool written = false;
        if (!written && !gl::ok(gl::kDetails)) {
            written = true;
            FK_LOG(fklog::kWarn, "item details: not written: their fields were not found in the game's type data");
        }
        if (!written) {
            written = true;
            wchar_t exe[MAX_PATH];
            const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
            std::wstring dir(exe, n);
            const size_t slash = dir.find_last_of(L"\\/");
            const std::wstring path = (slash == std::wstring::npos ? std::wstring() : dir.substr(0, slash + 1)) + L"emf\\mods\\flamekit\\item_details.dat";
            std::string text;
            int count = 0, odd = 0;
            emf::for_each_item(w, [&](const EmfItemInfo& i) {
                uint64_t size = 0;
                const auto* data = static_cast<const uint8_t*>(emf::api()->item_data(w.raw(), i.item_id, &size));
                const gl::Layout& L = gl::L;
                if (!data || size != L.item_size) return void(++odd);
                uint32_t lo, hi;
                std::memcpy(&lo, data + L.item_levels, 4);
                std::memcpy(&hi, data + L.item_levels + 4, 4);
                const uint8_t rarity = data[L.item_rarity];
                if (rarity > 4 || lo > 200 || hi > 200) return void(++odd);  // not what these fields hold: leave it out
                {
                    std::lock_guard<std::mutex> l(g_item_meta_lock);
                    ItemMeta& meta = g_item_meta[i.item_id];
                    std::memcpy(meta.guid, i.guid, 16);
                    meta.rarity = rarity;
                }
                char line[64];
                snprintf(line, sizeof line, "%08x %u %u %u %u %u\n", i.item_id, rarity, lo, hi, data[L.item_category], data[L.item_category2]);
                text += line;
                ++count;
            });
            if (count > 0 && odd * 10 < count) {
                if (FILE* f = _wfsopen(path.c_str(), L"wb", _SH_DENYNO)) {
                    fwrite(text.data(), 1, text.size(), f);
                    fclose(f);
                }
                FK_LOG(fklog::kInfo, "item details: %d items written for the panel (%d left out)", count, odd);
            } else {
                _wremove(path.c_str());
                FK_LOG(fklog::kWarn, "item details: the game's item definitions are not as expected (%d read, %d odd): none written", count, odd);
            }
        }
    }
    const auto& q = t->transform.orientation;
    // the way the player faces: the orientation applied to +z, flattened onto the ground
    const float fx = 2.0f * (q.x * q.z + q.w * q.y);
    const float fz = 1.0f - 2.0f * (q.x * q.x + q.y * q.y);
    g_x.store(static_cast<float>(meters(t->transform.position.x)));
    g_z.store(static_cast<float>(meters(t->transform.position.z)));
    g_y.store(static_cast<float>(meters(t->transform.position.y)));
    if (std::fabs(fx) + std::fabs(fz) > 1e-4f) g_heading.store(std::atan2(fx, fz));
    g_seen.store(GetTickCount64());

    // (0.15.502, owner 15:14 "is there a way the game can play a siren or warning sound when the raid notice comes in?")
    // features/spawn_nodes.lua writes emf\mods\flamekit\play_sound.txt ("<n> <file>.wav", n new each time); the file
    // from emf\mods\flamekit\sounds\ is played through Windows (winmm PlaySoundW, async: it never holds the game)
    {
        static uint64_t sound_looked = 0;
        static std::string sound_last;
        const uint64_t tnow = GetTickCount64();
        if (tnow - sound_looked > 250) {
            sound_looked = tnow;
            static std::wstring dir;
            if (dir.empty()) {
                wchar_t exe[MAX_PATH];
                const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
                std::wstring d(exe, n);
                const size_t slash = d.find_last_of(L"\\/");
                dir = (slash == std::wstring::npos ? std::wstring() : d.substr(0, slash + 1)) + L"emf\\mods\\flamekit\\";
            }
            if (FILE* f = _wfsopen((dir + L"play_sound.txt").c_str(), L"rb", _SH_DENYNO)) {
                char buf[128] = {};
                const size_t got = fread(buf, 1, sizeof buf - 1, f);
                fclose(f);
                std::string line(buf, got);
                while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
                if (!sound_last.empty() && line != sound_last) {
                    const size_t sp = line.find(' ');
                    std::string name = sp == std::string::npos ? std::string() : line.substr(sp + 1);
                    bool ok = !name.empty() && name.size() < 64;
                    for (char c : name) ok = ok && (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.');
                    ok = ok && name.find("..") == std::string::npos;
                    if (ok) {
                        using PlaySoundFn = BOOL(WINAPI*)(LPCWSTR, HMODULE, DWORD);
                        static PlaySoundFn play = reinterpret_cast<PlaySoundFn>(GetProcAddress(LoadLibraryW(L"winmm.dll"), "PlaySoundW"));
                        const std::wstring file = dir + L"sounds\\" + std::wstring(name.begin(), name.end());
                        const bool played = play && play(file.c_str(), nullptr, 0x00020000 /*SND_FILENAME*/ | 0x0001 /*SND_ASYNC*/ | 0x0002 /*SND_NODEFAULT*/);
                        FK_LOG(fklog::kInfo, "sound: %s %s", name.c_str(), played ? "played" : "could not be played");
                    }
                }
                sound_last = line.empty() ? std::string("-") : line;
            } else if (sound_last.empty()) {
                sound_last = "-";
            }
        }
    }

    // markers and players: a look through every entity every two seconds (they seldom change)
    static std::vector<uint32_t> player_ids;
    static std::vector<uint32_t> enemy_ids;  // (0.15.612) the monsters (their places are read ten times a second)
    static uint64_t scanned = 0, updated = 0;
    const uint64_t now = GetTickCount64();
    if (now - scanned > 2000) {
        scanned = now;
        std::vector<Marker> markers;
        player_ids.clear();
        enemy_ids.clear();
        static std::unordered_map<uint64_t, std::string> names;
        if (s.markers) read_custom_names(w, names);
        const uint32_t me = emf::local_player();
        struct Named {  // a flame altar a player named: the name sits on the altar itself, not on its map marker
            float x, z;
            const std::string* name;
        };
        std::vector<Named> altars;
        // Where the player is. The game has no outlines for its regions (Springlands, Revelwood, ...) that a mod can
        // read, and it announces a region only now and then; each region has one Ancient Spire that carries its name,
        // so the region is taken to be the one of the nearest spire. Under it: the named place the player is inside
        // (the game marks that one), else the nearest named place the player has found.
        static std::unordered_set<uint32_t> place_ids, spire_ids;
        std::string place, nearest_region;
        std::vector<Shared::Spire> spires;
        // a place counts as near while it is on the dial (but at least 150 m, so the closest zoom steps still name things)
        const double reach = std::max(150.0, static_cast<double>(kRanges[s.zoom]));
        double nearest = 1e18, nearest_place = reach * reach;
        auto tag_id = [&](uint32_t id, uint32_t& out) {
            const gen::LocaTagComponent* tag = w.get_template<gen::LocaTagComponent>(id);
            if (!tag) tag = w.get<gen::LocaTagComponent>(id);
            if (!tag) return false;
            out = 0x811c9dc5u;
            for (uint8_t b : tag->locaTag.bytes) out = (out ^ b) * 0x01000193u;
            return true;
        };
        // (0.15.612, owner 2026-12-04 21:01 "Placeholder Watchtower 01 is named Balefire Stronghold "Iron Heart"") a
        // map marker's own name, the one the game's map shows: the text of its MapMarker.markerId (a loca tag on build
        // 1313305: keen::ecs::MapMarker {LocaTagReference markerId, MapMarkerTypeReference markerType, ...}). The
        // entity's LocaTagComponent is its builder's name ("Placeholder Watchtower 01"), used only when the marker's
        // own tag has no text.
        auto marker_name = [&](uint32_t id, std::string& out) {
            if (const auto* mk = w.get<gen::MapMarker>(id)) {
                uint32_t mid = 0x811c9dc5u;
                for (uint8_t b : mk->markerId.bytes) mid = (mid ^ b) * 0x01000193u;
                if (place_name(mid, out)) return true;
            }
            uint32_t tid;
            return tag_id(id, tid) && place_name(tid, out);
        };
        const std::vector<uint32_t> quests = quest_marks(w);
        w.for_each_entity([&](uint32_t id) {
            if (const auto* here = w.get<gen::Location>(id)) {
                uint32_t tid;
                if (tag_id(id, tid)) {
                    // an Ancient Spire carries its region's name: the game announces the region through it
                    bool spire = false, drawn = false;
                    if (const auto* m = w.get<gen::MapMarker>(id)) {
                        uint32_t type = 0x811c9dc5u;
                        for (uint8_t b : m->markerType.bytes) type = (type ^ b) * 0x01000193u;
                        for (int i = 0; i < kStyleCount; ++i)
                            if (kStyles[i].id == type) {
                                drawn = true;
                                spire = kStyles[i].shape == kTower;
                            }
                    }
                    if (spire) {
                        spire_ids.insert(tid);
                        {
                            const auto* rt = w.get<gen::RenderTransform>(id);
                            const auto* ct = rt ? nullptr : w.get<gen::CurrentTransform>(id);
                            const bool placed = rt || ct;
                            if (placed) {
                                std::string name;
                                if (place_name(tid, name))
                                    spires.push_back({static_cast<float>(meters((rt ? rt->transform : ct->transform).position.x)),
                                                      static_cast<float>(meters((rt ? rt->transform : ct->transform).position.z)), std::move(name)});
                            }
                            const double dx = placed ? meters((rt ? rt->transform : ct->transform).position.x) - g_x.load() : 1e9;
                            const double dz = placed ? meters((rt ? rt->transform : ct->transform).position.z) - g_z.load() : 1e9;
                            if (dx * dx + dz * dz < nearest) {
                                std::string name;
                                if (place_name(tid, name)) {
                                    nearest = dx * dx + dz * dz;
                                    nearest_region = name;
                                }
                            }
                        }
                    } else {
                        place_ids.insert(tid);
                        // the named place the player is in, else the nearest one the player has found (a village,
                        // a lake, a pass, a part of a town)
                        const auto* seen = w.get<gen::MapMarkerVisibilityState>(id);
                        const auto* rt = w.get<gen::RenderTransform>(id);
                        const auto* ct = rt ? nullptr : w.get<gen::CurrentTransform>(id);
                        if (here->isInLocation) {
                            if (marker_name(id, place)) nearest_place = -1.0;  // inside: nothing is nearer
                        } else if (seen && (static_cast<int>(seen->visibility) >= 2 || (s.undiscovered && s.undiscovered_names)) && (rt || ct) &&
                                   nearest_place >= 0.0) {
                            const auto& at = (rt ? rt->transform : ct->transform).position;
                            const double dx = meters(at.x) - g_x.load(), dz = meters(at.z) - g_z.load();
                            const double dist2 = dx * dx + dz * dz;
                            std::string name;
                            if (dist2 < nearest_place && marker_name(id, name)) {
                                nearest_place = dist2;
                                place = name;
                            }
                        }
                        (void)drawn;
                    }
                }
            }
            if (s.markers && w.get<gen::ClientBaseIdComponent>(id)) {
                const auto* given = w.get<gen::CustomPlayerString>(id);
                const auto* at = given ? w.get<gen::CurrentTransform>(id) : nullptr;
                const auto found = at ? names.find(given->stringId.value) : names.end();
                if (found != names.end())
                    altars.push_back({static_cast<float>(meters(at->transform.position.x)),
                                      static_cast<float>(meters(at->transform.position.z)), &found->second});
            }
            if (id != me && w.get<gen::NetworkPlayerAttributes>(id)) player_ids.push_back(id);
            // (0.15.612, owner 2026-12-04 20:56 "Is there a way to add enemies to the mini map?") a monster: NetworkEnemy
            // with health left, not a player's companion (CustomPlayerString), as the Monster HP Bars take them
            if (s.enemies && w.get<gen::NetworkEnemy>(id) && !w.get<gen::CustomPlayerString>(id)) {
                const auto* hp = w.get<gen::NetworkHealth>(id);
                if (hp && hp->health > 0) enemy_ids.push_back(id);
            }
            if (!s.markers) return;
            const auto* m = w.get<gen::MapMarker>(id);
            if (!m) return;
            uint32_t type = 0x811c9dc5u;  // FNV-1a of the type id's bytes: the number the game's registry knows it by
            for (uint8_t b : m->markerType.bytes) type = (type ^ b) * 0x01000193u;
            int kind = -1;
            for (int i = 0; i < kStyleCount; ++i)
                if (type == kStyles[i].id) {
                    kind = i;
                    break;
                }
            if (kind < 0) {  // name labels, quest hints and other types this mod does not draw
                // (0.15.612, owner 20:56 "fix the missing labels on the mini map such as "Placeholder Watchtower 01"?
                // Also bring back player custom markers?") each marker type this mod has no row for, once (60 at most):
                // its number, type id, found state, game name and any player-given name. Kept on purpose: after a game
                // update it shows the new marker types (0.15.617 added six from it).
                static std::unordered_set<uint32_t> said_types;
                if (said_types.size() < 60 && said_types.insert(type).second) {
                    char gid[40];
                    const uint8_t* b = m->markerType.bytes;
                    std::snprintf(gid, sizeof gid, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[3], b[2], b[1], b[0],
                                  b[5], b[4], b[7], b[6], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
                    std::string game_name, given;
                    const gen::LocaTagComponent* tag = w.get_template<gen::LocaTagComponent>(id);
                    if (!tag) tag = w.get<gen::LocaTagComponent>(id);
                    if (tag) {
                        uint32_t tag_id = 0x811c9dc5u;
                        for (uint8_t tb : tag->locaTag.bytes) tag_id = (tag_id ^ tb) * 0x01000193u;
                        place_name(tag_id, game_name);
                    }
                    if (const auto* cps = w.get<gen::CustomPlayerString>(id)) {
                        const auto found = names.find(cps->stringId.value);
                        if (found != names.end()) given = found->second;
                    }
                    const auto* vis = w.get<gen::MapMarkerVisibilityState>(id);
                    const auto* rt = w.get<gen::RenderTransform>(id);
                    const auto* ct = rt ? nullptr : w.get<gen::CurrentTransform>(id);
                    const auto* pp = rt ? &rt->transform.position : ct ? &ct->transform.position : nullptr;
                    FK_LOG(fklog::kInfo, "minimap: marker type %u (%s) not drawn: entity %u, state %d, game name '%s', given name '%s', at %.0f %.0f",
                           type, gid, id, vis ? static_cast<int>(vis->visibility) : -1, game_name.c_str(), given.c_str(),
                           pp ? meters(pp->x) : -1.0, pp ? meters(pp->z) : -1.0);
                }
                return;
            }
            bool quest = false;  // a quest points at this marker: drawn as the game's quest mark, like on its map
            if (!quests.empty() && kQuestStyle >= 0 && !s.hidden[kQuestStyle]) {
                const uint32_t marker = quest_list::marker_number(reinterpret_cast<const uint8_t*>(&m->markerId.bytes), sizeof m->markerId.bytes);
                quest = std::find(quests.begin(), quests.end(), marker) != quests.end();
            }
            if (!quest && (s.hidden[kind] || (kind == kWaterStyle && !s.water))) return;
            const auto* vis = w.get<gen::MapMarkerVisibilityState>(id);
            const int state = vis ? static_cast<int>(vis->visibility) : -1;
            const uint8_t show = kStyles[kind].show;
            // not found yet (unless asked for): no icon. A quest mark shows on a hinted marker too (state 1, the game's
            // green circle), never on one the player knows nothing of (state 0): as on the game's map (0.15.625, owner's
            // screenshots 11:50: green "!" at Carpentry Camp and two Ancient Obelisks, all state 1)
            const bool seen = show == 2 || (vis ? state >= 2 || s.undiscovered : show == 1);
            const bool hinted = show == 2 || (vis ? state >= 1 || s.undiscovered : show == 1);
            if (quest ? !hinted : !seen) return;
            const auto* rt = w.get<gen::RenderTransform>(id);
            const auto* ct = rt ? nullptr : w.get<gen::CurrentTransform>(id);
            if (!rt && !ct) return;
            const auto& p = rt ? rt->transform.position : ct->transform.position;
            std::string name;
            // (a type without a label of its own, the water sources, shows no name either: the game gives those names
            // such as "Water Dispenser 1" by itself)
            if (const auto* given = kStyles[kind].label[0] ? w.get<gen::CustomPlayerString>(id) : nullptr) {
                const auto found = names.find(given->stringId.value);
                if (found != names.end()) name = found->second;
            }
            if (name.empty() && kStyles[kind].show == 0) marker_name(id, name);  // a place the player found: the game's map name
            markers.push_back({static_cast<float>(meters(p.x)), static_cast<float>(meters(p.z)),
                               static_cast<uint8_t>(quest ? kQuestStyle : kind),
                               static_cast<uint8_t>(quest ? 2 : state < 0 ? 2 : state), std::move(name),
                               static_cast<float>(meters(p.y))});
        });
        for (Marker& k : markers) {  // flame altars take the name of the named altar that stands where they are
            if (!k.name.empty() || kStyles[k.kind].shape != kAltar) continue;
            for (const Named& a : altars)
                if (std::fabs(a.x - k.x) < 12.0f && std::fabs(a.z - k.z) < 12.0f) {
                    k.name = *a.name;
                    break;
                }
        }
        for (const Marker& k : markers) {  // flame altars count as places too: by the name a player gave them
            if (kStyles[k.kind].shape != kAltar || nearest_place < 0.0) continue;
            const double dx = k.x - g_x.load(), dz = k.z - g_z.load();
            if (dx * dx + dz * dz < nearest_place) {
                nearest_place = dx * dx + dz * dz;
                place = k.name.empty() ? std::string(kStyles[k.kind].label) : k.name;
            }
        }
        // the player's own markers (custom markers): "MapMarkerRegistry" keeps them in a pool of 0xc0-byte nodes (its
        // +0x68: capacity 0x400 and node size 0xc0; +0x90 the count) chained from the pointer at +0x40: each node has the
        // place at +0x00 (x), +0x08 (y) and +0x10 (z) (1 m = 2^32), the colour (0-7) at +0x18, the type's number at
        // +0x1c, the name at +0x20 with its length at +0xa0, the next node at +0xb8. (0.15.615, owner 2026-12-04 20:56
        // "bring back player custom markers"; checked on game build 1313305 by the probes of 12-04 22:26 / 22:35: the
        // layout is 1287369's; the markers had vanished only because FlameKit's memory reads (peek) are gated off on a
        // build EMF does not know.) The reads here go through ReadProcessMemory (it fails instead of crashing) and every
        // node proves itself (a place in the world, a name that fits); the walk stops at the first that does not.
        if (s.markers && s.custom) {
            const uint64_t reg = reinterpret_cast<uint64_t>(w.singleton("MapMarkerRegistry"));
            uint64_t node = 0;
            std::unordered_map<uint32_t, int> tally;
            int walked = 0;
            bool broke = false;
            if (reg && raw_read(reg + 0x40, &node, 8)) {
                for (; node && walked < 4096; ++walked) {
                    uint8_t e[0xc0];
                    if (!raw_read(node, e, sizeof e)) { broke = true; break; }
                    int64_t x, y, z;
                    uint32_t type;
                    uint64_t length, next;
                    std::memcpy(&x, e + 0x00, 8);
                    std::memcpy(&y, e + 0x08, 8);
                    std::memcpy(&z, e + 0x10, 8);
                    std::memcpy(&type, e + 0x1c, 4);
                    std::memcpy(&length, e + 0xa0, 8);
                    std::memcpy(&next, e + 0xb8, 8);
                    const double mx = meters(x), mz = meters(z);
                    if (length > 127 || mx <= 0 || mx > 10240 || mz <= 0 || mz > 10240 || (length < 127 && e[0x20 + length] != 0)) {
                        broke = true;
                        break;
                    }
                    ++tally[type];
                    for (int k = 0; k < kStyleCount; ++k)
                        if (kStyles[k].id == type) {
                            if (s.hidden[k]) break;
                            const double my = meters(y);
                            markers.push_back({static_cast<float>(mx), static_cast<float>(mz), static_cast<uint8_t>(k), 2,
                                               kStyles[k].custom ? std::string(reinterpret_cast<const char*>(e + 0x20), static_cast<size_t>(length))
                                                                 : std::string(),
                                               my > -1000 && my < 5000 && my != 0 ? static_cast<float>(my) : kNoHeight});
                            break;
                        }
                    node = next;
                }
            }
            std::string kinds;
            for (const auto& [kind, howmany] : tally) kinds += std::to_string(kind) + " x" + std::to_string(howmany) + "  ";
            if (broke) kinds += "(the walk stopped at a node that did not check out)";
            static std::string said_kinds = "-";
            if (kinds != said_kinds) {
                said_kinds = kinds;
                FK_LOG(broke ? fklog::kWarn : fklog::kInfo, "minimap: the player's custom markers (type x count): %s",
                       kinds.empty() ? "none" : kinds.c_str());
            }
        }
        {
            // (0.15.490, owner 13:56-13:57: the raid's place "just like how the mini map uses it to determine the players
            // location", "just the one thats closest to the player with the raid is triggered or started") what the
            // minimap names as where this player is goes to emf\mods\flamekit\where_now.txt, "place<TAB>region", when it
            // changes; features/spawn_nodes.lua sends it to the server when asked at a raid's start
            static std::string said_where;
            std::string where_text = (place == nearest_region ? std::string() : place) + "\t" + nearest_region + "\n";
            for (char& c : where_text) if (c == '\r') c = ' ';
            if (where_text != said_where) {
                static std::wstring where_path;
                if (where_path.empty()) {
                    wchar_t exe[MAX_PATH];
                    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
                    std::wstring dir(exe, n);
                    const size_t slash = dir.find_last_of(L"\\/");
                    where_path = (slash == std::wstring::npos ? std::wstring() : dir.substr(0, slash + 1)) + L"emf\\mods\\flamekit\\where_now.txt";
                }
                if (FILE* f = _wfopen(where_path.c_str(), L"wb")) {
                    std::fwrite(where_text.data(), 1, where_text.size(), f);
                    std::fclose(f);
                    said_where = where_text;
                }
            }
        }
        std::lock_guard<std::mutex> l(g_shared.lock);
        g_shared.region = nearest_region;
        g_shared.place = place == nearest_region ? std::string() : place;
        g_shared.markers.swap(markers);
        g_shared.spires.swap(spires);
    }
    // the waypoint, the other players' places and the clock: ten times a second
    if (now - updated > 100) {
        updated = now;
        std::vector<Other> players;
        if (s.players) {
            for (uint32_t id : player_ids) {
                const auto* rt = w.get<gen::RenderTransform>(id);
                const auto* ct = rt ? nullptr : w.get<gen::CurrentTransform>(id);
                if (!rt && !ct) continue;
                const auto& p = rt ? rt->transform.position : ct->transform.position;
                // The connection (account) name: the character name can only be read where the world is hosted. With a
                // fresh list from the server's FlameKit, FarPlayers puts each one's character name in its place (the
                // nearest within 30 m); on a server without FlameKit the account name stays (0.15.112, owner).
                const auto name = emf::player_name(w, id);
                players.push_back({static_cast<float>(meters(p.x)), static_cast<float>(meters(p.z)), name ? *name : std::string()});
            }
        }
        std::vector<Other> companions;
        if (s.players) g_far_players.add_to(players, companions, now);
        std::vector<Other> enemies;  // (0.15.612) where the monsters are now (a dead one drops out at once)
        if (s.enemies) {
            for (uint32_t id : enemy_ids) {
                const auto* hp = w.get<gen::NetworkHealth>(id);
                if (!hp || hp->health == 0) continue;
                const auto* rt = w.get<gen::RenderTransform>(id);
                const auto* ct = rt ? nullptr : w.get<gen::CurrentTransform>(id);
                if (!rt && !ct) continue;
                const auto& p = rt ? rt->transform.position : ct->transform.position;
                enemies.push_back({static_cast<float>(meters(p.x)), static_cast<float>(meters(p.z)), std::string()});
            }
        }
        const auto* wp = w.get<gen::PlayerWaypoint>(emf::local_player());
        float hours, minutes;
        bool is_day = true;
        read_clock(w, hours, is_day, minutes);
        std::lock_guard<std::mutex> l(g_shared.lock);
        g_shared.players.swap(players);
        g_shared.companions.swap(companions);
        g_shared.enemies.swap(enemies);
        g_shared.waypoint = wp && wp->enabled;
        if (g_shared.waypoint) {
            g_shared.wx = static_cast<float>(meters(wp->waypointPosition.x));
            g_shared.wy = static_cast<float>(meters(wp->waypointPosition.y));  // (0.15.632) for the 3D view's marker
            g_shared.wz = static_cast<float>(meters(wp->waypointPosition.z));
        }
        g_shared.time_of_day = hours;
        g_shared.is_day = is_day;
        g_shared.minutes_left = minutes;
    }
    waypoint_mark(s);
}

// (0.15.632) The player's map waypoint in the 3D view (setting map_wp_world): one of FlameKit's world markers
// (core_markers), light blue, with the name of the map marker it is on (the nearest within kWpNameR m, as the minimap
// names it; "Waypoint" on none) and the distance, an arrow at the screen's edge when it is behind; at any distance.
// Set again only when the place or the name changed; taken off when the waypoint is cleared or the setting is off.
void waypoint_mark(const Settings& s) {
    constexpr float kWpNameR = 30.0f;
    static std::string shown;  // the place and name the marker has ("": none)
    std::string key;
    fkmarks::Mark m;
    if (s.wp_world && fkmarks::drawing()) {
        std::lock_guard<std::mutex> l(g_shared.lock);
        if (g_shared.waypoint) {
            float best = kWpNameR * kWpNameR;
            for (const Marker& k : g_shared.markers) {
                const float d2 = (k.x - g_shared.wx) * (k.x - g_shared.wx) + (k.z - g_shared.wz) * (k.z - g_shared.wz);
                if (d2 > best) continue;
                const std::string n = k.name.empty() ? std::string(kStyles[k.kind].label) : k.name;
                if (n.empty()) continue;
                best = d2;
                m.text = n;
            }
            if (m.text.empty()) m.text = "Waypoint";
            m.x = g_shared.wx;
            m.y = g_shared.wy + 3.0;
            m.z = g_shared.wz;
            char k2[64];
            snprintf(k2, sizeof k2, "%.1f %.1f %.1f ", m.x, m.y, m.z);
            key = k2 + m.text;
        }
    }
    if (key == shown) return;
    if (key.empty()) {
        fkmarks::remove("fk_waypoint");
        shown.clear();
        FK_LOG(fklog::kInfo, "waypoint: off the 3D view");
        return;
    }
    m.id = "fk_waypoint";
    m.rgba = 0x6ee2ffffu;
    m.shape = fkmarks::kDiamond;
    // (0.15.633, owner 14:19 "can the waypoint label text be below the dot? and the distance to the right of the dot?")
    m.flags = fkmarks::kWorld | fkmarks::kDistance | fkmarks::kEdgeArrow | fkmarks::kLabelBelow;
    m.max_distance = 0;  // any distance
    if (fkmarks::set(m)) {
        shown = key;
        FK_LOG(fklog::kInfo, "waypoint: in the 3D view at %.0f %.0f %.0f, '%s'", m.x, m.y - 3.0, m.z, m.text.c_str());
    }
}

// ---- the map: the game's own height data, read straight from the game's data files ----
//
// The game keeps its map as textures inside its data files (enshrouded.kfc lists every piece of content: its size,
// which enshrouded_NNN.dat file it is in and where). The map's pieces lie one after the other in one file:
//   the base map: the whole world (10,240 m square), 1280 x 1280 heights of 16 bits, 8 m a pixel, north row first;
//   then, for each of 10 x 10 tiles (west to east, row by row from the south): a relief tile (1024 x 1024, BC4
//   compressed, 1 m a pixel, fine relief around the base height, 127.5 = none, north row first) and a shroud tile.
// The game stores identical pieces once. Relief tiles that repeat are the flat ones (open sea), so the tiles with
// the flattest base map are taken to be those. Everything is checked (sizes, counts, the flat tile really being
// flat, neighbouring tiles fitting together); if a check fails the minimap shows a plain dial instead of a map.
struct MapData {
    static constexpr int kBase = 1280, kTile = 1024, kTiles = 10, kWorld = 10240;
    static constexpr uint32_t kBaseBytes = kBase * kBase * 2, kReliefBytes = kTile * kTile / 2,
                              kShroudBytes = kTile * kTile;
    std::vector<uint16_t> base;
    FILE* dat = nullptr;                         // the game data file the tiles are in
    int64_t where[kTiles][kTiles] = {};          // [x][row from the north]: the tile's place in dat
    std::vector<uint8_t> tiles[kTiles][kTiles];  // [x][row from the north], loaded when first needed
    bool tried[kTiles][kTiles] = {};
    bool ok = false;
    std::string note;                            // how opening went, for the log

    // A little-endian 32-bit number at `at`.
    static uint32_t u32(const std::vector<uint8_t>& d, size_t at) {
        return static_cast<uint32_t>(d[at]) | (static_cast<uint32_t>(d[at + 1]) << 8) |
               (static_cast<uint32_t>(d[at + 2]) << 16) | (static_cast<uint32_t>(d[at + 3]) << 24);
    }

    // Reads `bytes` at offset `at` of the open data file; false when it cannot.
    bool read_at(int64_t at, void* into, size_t bytes) {
        return dat && _fseeki64(dat, at, SEEK_SET) == 0 && fread(into, 1, bytes, dat) == bytes;
    }

    // Unpacks one BC4 texture of kTile x kTile pixels (blocks of 4 x 4 pixels, 8 bytes each).
    static void unpack_bc4(const uint8_t* in, uint8_t* out) {
        for (int by = 0; by < kTile / 4; ++by) {
            for (int bx = 0; bx < kTile / 4; ++bx, in += 8) {
                int pal[8];
                pal[0] = in[0];
                pal[1] = in[1];
                if (pal[0] > pal[1]) {
                    for (int i = 1; i < 7; ++i) pal[i + 1] = ((7 - i) * pal[0] + i * pal[1]) / 7;
                } else {
                    for (int i = 1; i < 5; ++i) pal[i + 1] = ((5 - i) * pal[0] + i * pal[1]) / 5;
                    pal[6] = 0;
                    pal[7] = 255;
                }
                uint64_t bits = 0;
                for (int i = 0; i < 6; ++i) bits |= static_cast<uint64_t>(in[2 + i]) << (8 * i);
                for (int p = 0; p < 16; ++p, bits >>= 3)
                    out[static_cast<size_t>(by * 4 + p / 4) * kTile + bx * 4 + p % 4] = static_cast<uint8_t>(pal[bits & 7]);
            }
        }
    }

    // Reads and unpacks one relief tile (BC4) of the map; false when it cannot be read.
    bool load_tile(int tx, int ty, std::vector<uint8_t>& into) {
        std::vector<uint8_t> packed(kReliefBytes);
        if (!read_at(where[tx][ty], packed.data(), packed.size())) return false;
        into.resize(static_cast<size_t>(kTile) * kTile);
        unpack_bc4(packed.data(), into.data());
        return true;
    }

    // Finds the map in the game's data files in game_dir (ends with a backslash). Sets ok and note.
    void open(const std::wstring& game_dir) {
        ok = false;
        std::vector<uint8_t> dir;
        {
            FILE* f = _wfsopen((game_dir + L"enshrouded.kfc").c_str(), L"rb", _SH_DENYNO);
            if (!f) return void(note = "enshrouded.kfc could not be opened");
            _fseeki64(f, 0, SEEK_END);
            const int64_t size = _ftelli64(f);
            _fseeki64(f, 0, SEEK_SET);
            if (size < 256 || size > (int64_t{1} << 30)) {
                fclose(f);
                return void(note = "enshrouded.kfc has an unexpected size");
            }
            dir.resize(static_cast<size_t>(size));
            const bool read = fread(dir.data(), 1, dir.size(), f) == dir.size();
            fclose(f);
            if (!read) return void(note = "enshrouded.kfc could not be read");
        }
        if (u32(dir, 0) != 0x3443464B) return void(note = "enshrouded.kfc is not in the known format (KFC4)");
        // the header: 16 places, each {where (counted from the field itself), how many}; 7 and 8 list the content
        auto place = [&](int i, size_t& at, size_t& count) {
            const size_t field = 16 + static_cast<size_t>(i) * 8;
            at = field + u32(dir, field);
            count = u32(dir, field + 4);
        };
        size_t keys, key_count, values, value_count;
        place(7, keys, key_count);
        place(8, values, value_count);
        if (key_count != value_count || key_count == 0 || keys + key_count * 16 > dir.size() ||
            values + value_count * 16 > dir.size())
            return void(note = "enshrouded.kfc: the content list is not where it was expected");

        struct Piece {
            uint32_t at, size;
        };
        for (size_t i = 0; i < key_count && !ok; ++i) {
            if (u32(dir, keys + i * 16) != kBaseBytes) continue;  // a base map has exactly this size
            const uint32_t base_at = u32(dir, values + i * 16);
            const uint32_t file = dir[values + i * 16 + 6] | (dir[values + i * 16 + 7] << 8);
            // everything after it in the same file, in the file's order
            std::vector<Piece> after;
            for (size_t j = 0; j < key_count; ++j) {
                const uint32_t f = dir[values + j * 16 + 6] | (dir[values + j * 16 + 7] << 8);
                const uint32_t at = u32(dir, values + j * 16);
                if (f == file && at > base_at) after.push_back({at, u32(dir, keys + j * 16)});
            }
            std::sort(after.begin(), after.end(), [](const Piece& a, const Piece& b) { return a.at < b.at; });
            std::vector<int64_t> relief;  // the relief tiles that follow, in order
            for (const Piece& p : after) {
                if (p.size == kReliefBytes) relief.push_back(p.at);
                else if (p.size != kShroudBytes) break;
            }
            if (relief.size() < 50 || relief.size() > 100) continue;

            wchar_t name[40];
            swprintf(name, 40, L"enshrouded_%03u.dat", file);
            if (dat) fclose(dat);
            dat = _wfsopen((game_dir + name).c_str(), L"rb", _SH_DENYNO);
            if (!dat) {
                note = "the game data file with the map could not be opened";
                continue;
            }
            base.resize(static_cast<size_t>(kBase) * kBase);
            if (!read_at(base_at, base.data(), kBaseBytes)) {
                note = "the base map could not be read";
                continue;
            }
            // the flat tiles: as many as there are relief tiles missing (plus the one that is stored)
            const int total = kTiles * kTiles, stored = static_cast<int>(relief.size());
            const int flat_count = stored < total ? total - stored + 1 : 0;
            std::vector<int> range(total), order(total);
            for (int k = 0; k < total; ++k) {
                const int x = k % kTiles, ty = kTiles - 1 - k / kTiles, n = kBase / kTiles;
                uint16_t lo = 0xFFFF, hi = 0;
                for (int y = ty * n; y < (ty + 1) * n; ++y)
                    for (int xx = x * n; xx < (x + 1) * n; ++xx) {
                        const uint16_t h = base[static_cast<size_t>(y) * kBase + xx];
                        lo = std::min(lo, h);
                        hi = std::max(hi, h);
                    }
                range[k] = hi - lo;
                order[k] = k;
            }
            std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return range[a] < range[b]; });
            std::vector<bool> flat(total, false);
            for (int n = 0; n < flat_count; ++n) flat[order[n]] = true;
            int next = 0;
            int64_t flat_at = -1;
            for (int k = 0; k < total; ++k) {
                const int x = k % kTiles, ty = kTiles - 1 - k / kTiles;
                if (flat[k] && flat_at >= 0) {
                    where[x][ty] = flat_at;
                    continue;
                }
                if (next >= stored) {
                    next = -1;
                    break;
                }
                where[x][ty] = relief[next++];
                if (flat[k]) flat_at = where[x][ty];
            }
            if (next != stored) {
                note = "the map's tiles could not be put in order";
                continue;
            }
            if (flat_at >= 0) {  // the flat tile must really be flat: every block like the first
                std::vector<uint8_t> packed(kReliefBytes);
                bool same = read_at(flat_at, packed.data(), packed.size());
                for (size_t b = 8; same && b < packed.size(); b += 8) same = memcmp(&packed[b], &packed[0], 8) == 0;
                if (!same) {
                    note = "the map's tiles are not laid out as expected (the flat tile is not flat)";
                    continue;
                }
            }
            // neighbouring tiles must fit together along their shared edges
            std::vector<uint8_t> edges(static_cast<size_t>(total) * 4 * kTile);  // per tile: north, south, west, east
            bool read = true;
            {
                std::vector<uint8_t> tile;
                for (int x = 0; x < kTiles && read; ++x)
                    for (int ty = 0; ty < kTiles && read; ++ty) {
                        read = load_tile(x, ty, tile);
                        if (!read) break;
                        uint8_t* e = &edges[static_cast<size_t>(ty * kTiles + x) * 4 * kTile];
                        for (int i = 0; i < kTile; ++i) {
                            e[i] = tile[i];
                            e[kTile + i] = tile[static_cast<size_t>(kTile - 1) * kTile + i];
                            e[2 * kTile + i] = tile[static_cast<size_t>(i) * kTile];
                            e[3 * kTile + i] = tile[static_cast<size_t>(i) * kTile + kTile - 1];
                        }
                    }
            }
            if (!read) {
                note = "a map tile could not be read";
                continue;
            }
            double worst = 0;
            auto seam = [&](int xa, int ya, int ea, int xb, int yb, int eb) {
                const uint8_t* a = &edges[(static_cast<size_t>(ya * kTiles + xa) * 4 + ea) * kTile];
                const uint8_t* b = &edges[(static_cast<size_t>(yb * kTiles + xb) * 4 + eb) * kTile];
                double sum = 0;
                for (int i = 0; i < kTile; ++i) sum += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
                worst = std::max(worst, sum / kTile);
            };
            for (int x = 0; x < kTiles; ++x)
                for (int ty = 0; ty < kTiles; ++ty) {
                    if (x + 1 < kTiles) seam(x, ty, 3, x + 1, ty, 2);   // east edge against the next tile's west edge
                    if (ty + 1 < kTiles) seam(x, ty, 1, x, ty + 1, 0);  // south edge against the north edge below
                }
            char text[160];
            snprintf(text, sizeof(text), "%d relief tiles, %d flat, worst seam %.1f", stored, flat_count, worst);
            note = text;
            if (worst > 16.0) {
                note += " (tiles do not fit together: not used)";
                continue;
            }
            ok = true;
        }
        if (!ok) {
            if (note.empty()) note = "the map was not found in the game's data files";
            base.clear();
            if (dat) fclose(dat);
            dat = nullptr;
        }
    }

    // One pixel of the fine relief; (ix, iy) in metres from the world's north-west corner.
    float detail_at(int ix, int iy) {
        ix = std::clamp(ix, 0, kWorld - 1);
        iy = std::clamp(iy, 0, kWorld - 1);
        const int tx = ix / kTile, ty = iy / kTile;
        auto& t = tiles[tx][ty];
        if (t.empty()) {
            if (tried[tx][ty]) return 127.5f;
            tried[tx][ty] = true;
            if (!load_tile(tx, ty, t)) {
                std::vector<uint8_t>().swap(t);
                return 127.5f;
            }
        }
        return static_cast<float>(t[static_cast<size_t>(iy % kTile) * kTile + (ix % kTile)]);
    }

    // Frees the tiles far from the player's tile, so memory stays small while travelling.
    void forget_far(float px, float py) {
        const int cx = static_cast<int>(px) / kTile, cy = static_cast<int>(py) / kTile;
        for (int x = 0; x < kTiles; ++x)
            for (int y = 0; y < kTiles; ++y)
                if (std::abs(x - cx) > 2 || std::abs(y - cy) > 2) {
                    if (!tiles[x][y].empty()) std::vector<uint8_t>().swap(tiles[x][y]);
                    tried[x][y] = false;
                }
    }

    // The base map's height at cell bx, by (clamped to the map).
    float base_at(int bx, int by) const {
        bx = std::clamp(bx, 0, kBase - 1);
        by = std::clamp(by, 0, kBase - 1);
        return static_cast<float>(base[static_cast<size_t>(by) * kBase + bx]);
    }

    // The height at (px, py) metres from the north-west corner, in the base map's units. fine: add the relief.
    float height(float px, float py, bool fine) {
        const float bx = px / 8.0f - 0.5f, by = py / 8.0f - 0.5f;
        const int x0 = static_cast<int>(std::floor(bx)), y0 = static_cast<int>(std::floor(by));
        const float fx = bx - static_cast<float>(x0), fy = by - static_cast<float>(y0);
        float h = (base_at(x0, y0) * (1 - fx) + base_at(x0 + 1, y0) * fx) * (1 - fy) +
                  (base_at(x0, y0 + 1) * (1 - fx) + base_at(x0 + 1, y0 + 1) * fx) * fy;
        if (fine) {
            const float dx = px - 0.5f, dy = py - 0.5f;
            const int u0 = static_cast<int>(std::floor(dx)), v0 = static_cast<int>(std::floor(dy));
            const float gx = dx - static_cast<float>(u0), gy = dy - static_cast<float>(v0);
            const float d = (detail_at(u0, v0) * (1 - gx) + detail_at(u0 + 1, v0) * gx) * (1 - gy) +
                            (detail_at(u0, v0 + 1) * (1 - gx) + detail_at(u0 + 1, v0 + 1) * gx) * gy;
            h += (d - 127.5f) * 4.0f;  // fitted to the contour lines of the game's map
        }
        return h;
    }
};

// The game's map draws a contour line every 160 units of height, at heights of 160 k - 16 (fitted to a screenshot).
constexpr float kLineStep = 160.0f, kLineShift = 16.0f;

// The ground's colour for a height: the game's own colour strip for its map (151 colours, low to high).
// colour number = kGradientAt0 + height * kGradientStep (fitted to a screenshot of the game's map: correlation 0.99).
constexpr float kGradientAt0 = 1.7f, kGradientStep = 0.00906f;
constexpr unsigned char kGradient[151][3] = {
    {59, 42, 55}, {59, 41, 55}, {60, 41, 55}, {59, 42, 55}, {59, 42, 55}, {60, 42, 55}, {60, 43, 55}, {59, 43, 55},
    {60, 42, 55}, {60, 43, 56}, {60, 43, 55}, {60, 43, 55}, {60, 44, 56}, {60, 44, 55}, {60, 44, 55}, {61, 44, 55},
    {61, 44, 55}, {61, 44, 55}, {60, 44, 55}, {61, 45, 54}, {61, 45, 54}, {61, 45, 55}, {61, 45, 55}, {61, 45, 55},
    {61, 45, 54}, {61, 46, 54}, {61, 46, 54}, {61, 47, 54}, {61, 47, 54}, {62, 47, 54}, {62, 47, 54}, {62, 48, 54},
    {62, 47, 54}, {62, 48, 54}, {62, 48, 54}, {62, 48, 54}, {63, 48, 54}, {62, 49, 53}, {63, 49, 54}, {63, 49, 54},
    {64, 49, 54}, {64, 50, 53}, {64, 51, 54}, {64, 50, 54}, {64, 51, 54}, {64, 51, 53}, {64, 52, 54}, {64, 52, 54},
    {64, 52, 53}, {65, 52, 54}, {65, 53, 54}, {65, 53, 53}, {66, 53, 53}, {65, 53, 53}, {65, 54, 53}, {66, 54, 54},
    {67, 55, 54}, {66, 55, 54}, {66, 55, 53}, {66, 55, 54}, {67, 56, 54}, {67, 56, 54}, {68, 56, 54}, {68, 57, 54},
    {68, 57, 54}, {69, 58, 54}, {69, 58, 54}, {69, 59, 54}, {69, 59, 55}, {69, 59, 55}, {70, 60, 55}, {71, 61, 54},
    {71, 61, 55}, {71, 61, 56}, {72, 61, 55}, {71, 62, 56}, {72, 62, 56}, {72, 63, 56}, {73, 63, 56}, {73, 64, 57},
    {74, 64, 57}, {74, 65, 57}, {75, 66, 57}, {75, 66, 58}, {75, 67, 58}, {76, 67, 58}, {77, 68, 59}, {77, 68, 59},
    {78, 69, 59}, {78, 70, 60}, {79, 70, 61}, {81, 72, 61}, {81, 73, 63}, {83, 75, 63}, {84, 77, 65}, {85, 78, 66},
    {86, 79, 67}, {88, 81, 68}, {91, 83, 69}, {92, 84, 71}, {93, 86, 72}, {95, 88, 73}, {97, 90, 75}, {99, 92, 77},
    {100, 94, 78}, {103, 96, 81}, {104, 98, 82}, {106, 100, 84}, {108, 102, 86}, {111, 104, 88}, {113, 106, 89}, {115, 108, 91},
    {117, 111, 93}, {119, 113, 95}, {121, 114, 98}, {123, 117, 99}, {125, 119, 101}, {127, 121, 103}, {129, 124, 105}, {131, 125, 107},
    {134, 127, 109}, {135, 129, 110}, {137, 132, 112}, {139, 134, 114}, {141, 135, 116}, {143, 137, 117}, {144, 139, 119}, {146, 141, 120},
    {148, 142, 122}, {149, 144, 124}, {151, 146, 126}, {152, 147, 127}, {154, 148, 128}, {155, 150, 130}, {156, 152, 130}, {157, 152, 132},
    {160, 156, 135}, {162, 158, 137}, {164, 161, 140}, {166, 163, 142}, {167, 164, 144}, {168, 165, 146}, {168, 166, 148}, {168, 167, 149},
    {169, 168, 150}, {168, 167, 151}, {169, 168, 153}, {169, 169, 153}, {169, 169, 154}, {170, 170, 155}, {169, 169, 156}};

// The ground's colour at height h (the game map's gradient).
void ground_colour(float h, float& r, float& g, float& b) {
    const float at = std::clamp(kGradientAt0 + h * kGradientStep, 0.0f, 149.999f);
    const int i = static_cast<int>(at);
    const float t = at - static_cast<float>(i);
    r = kGradient[i][0] + (kGradient[i + 1][0] - kGradient[i][0]) * t;
    g = kGradient[i][1] + (kGradient[i + 1][1] - kGradient[i][1]) * t;
    b = kGradient[i][2] + (kGradient[i + 1][2] - kGradient[i][2]) * t;
}

// ---- the game's own marker icons, read from the game's data files like the map ----
//
// Each icon is a small picture of 4 bytes a pixel (red, green, blue, opacity), stored as one piece of content. The
// pieces are found by their content ids (size and three numbers the game derives from the bytes themselves; read with
// a probe on 2026-11-11, game build 1287369). When the game's art changes, an id no longer matches and that marker
// keeps this mod's own drawn symbol.
struct IconRef {
    uint32_t size, hash0, hash1, hash2;
    int w, h;
    float scale;  // against the usual marker size (the game's own display sizes)
};
constexpr IconRef kIcons[] = {  // the first kStyleCount rows belong to kStyles, row for row
    {16384u, 511943985u, 3739089463u, 258719913u, 64, 64, 1.00f},  // mapmarker_flame_altar
    {16384u, 511943985u, 3739089463u, 258719913u, 64, 64, 1.00f},  // mapmarker_flame_altar
    {65536u, 673224124u, 4025193430u, 2346658751u, 128, 128, 0.60f},  // mapmarker_playerWaterSource
    {16384u, 3179167945u, 2454621683u, 1373348907u, 64, 64, 1.00f},  // mapmarker_tower
    {65536u, 2339892285u, 3111655191u, 2462849357u, 128, 128, 1.00f},  // mapmarker_tower_locked
    {65536u, 616344246u, 3938618342u, 2799123197u, 128, 128, 1.00f},  // mapmarker_fastTravel
    {16384u, 1663573834u, 554447804u, 1264960929u, 64, 64, 1.00f},  // mapmarker_flame_essence
    {65536u, 3078959843u, 1922780983u, 2381746606u, 128, 128, 1.00f},  // mapmarker_nighttemple
    {65536u, 3431917313u, 4109631440u, 1472996711u, 128, 128, 1.00f},  // mapmarker_shroudforge
    {65536u, 799950576u, 3954884293u, 50268387u, 128, 128, 1.00f},  // mapmarker_obelisk
    {16384u, 1666387575u, 555089270u, 861826546u, 64, 64, 1.00f},  // mapmarker_well_plant
    {65536u, 482082781u, 3650554489u, 744997189u, 128, 128, 1.00f},  // mapmarker_dungeon
    {65536u, 3483265244u, 1526757667u, 728917313u, 128, 128, 1.00f},  // mapmarker_bigDungeon
    {65536u, 814009353u, 1417597604u, 4020882306u, 128, 128, 1.00f},  // mapmarker_fognest
    {16384u, 4134626610u, 1417370089u, 1045431324u, 64, 64, 1.00f},  // mapmarker_challenge_chamber
    {65536u, 885240485u, 3283078049u, 156119147u, 128, 128, 1.00f},  // mapmarker_tomb
    {16384u, 648809789u, 91953629u, 1854029161u, 64, 64, 1.00f},  // mapmarker_village
    {16384u, 4264358740u, 418475412u, 2597032061u, 64, 64, 1.00f},  // mapmarker_farm
    {16384u, 997792393u, 3362481661u, 992524301u, 64, 64, 1.00f},  // mapmarker_cave
    {16384u, 87018296u, 2316654354u, 181009191u, 64, 64, 1.00f},  // mapmarker_mine
    {65536u, 422969863u, 4249325467u, 532682902u, 128, 128, 1.00f},  // mapmarker_survivorcamp
    {16384u, 1669416812u, 790188021u, 4116868485u, 64, 64, 1.15f},  // mapmarker_special_enemy_camp
    {65536u, 3082310149u, 1847367042u, 4240598420u, 128, 128, 1.00f},  // mapmarker_balefire
    {16384u, 3699699091u, 3890777897u, 741648778u, 64, 64, 1.00f},  // mapmarker_player_corpse
    {65536u, 3477252100u, 3557848775u, 1328772466u, 128, 128, 1.00f},  // mapmarker_spawn_flame_altar
    {16384u, 3630026044u, 746142433u, 315567973u, 64, 64, 1.00f},  // marker_home_base
    {65536u, 258746434u, 2579613154u, 3630612667u, 128, 128, 1.00f},  // mapmarker_quest
    {65536u, 1378955790u, 1901394782u, 2401594232u, 128, 128, 1.00f},  // mapmarker_questImportant
    {65536u, 3377716232u, 1163290808u, 1716631083u, 128, 128, 1.00f},  // icon_goal
    {65536u, 2299573798u, 2480844021u, 3957838657u, 128, 128, 1.00f},  // icon_chest
    {65536u, 4062068787u, 1327149095u, 2957843366u, 128, 128, 1.00f},  // icon_glider
    {65536u, 1400908785u, 3338858860u, 3475498208u, 128, 128, 1.00f},  // icon_loot
    {65536u, 2850377460u, 1863229139u, 3711566616u, 128, 128, 1.00f},  // icon_plants
    {65536u, 1581869194u, 2683568563u, 3271625931u, 128, 128, 1.00f},  // icon_wildlife
    {65536u, 454053519u, 753769762u, 2025824774u, 128, 128, 1.00f},  // icon_water
    {65536u, 943916620u, 2233448268u, 1217996695u, 128, 128, 1.00f},  // icon_fish
    {65536u, 2748578648u, 1204496229u, 2484649697u, 128, 128, 1.00f},  // icon_ore
    {65536u, 910080561u, 1182354097u, 2641106818u, 128, 128, 1.00f},  // icon_combat
    {16384u, 738820097u, 3855358667u, 3914151525u, 64, 64, 1.00f},  // mapmarker_investigation (0.15.617: Vorgoth Notes)
    {16384u, 738820097u, 3855358667u, 3914151525u, 64, 64, 0.57f},  // mapmarker_investigation, the game's 40 against 70
    {0u, 0u, 0u, 0u, 0, 0, 1.00f},  // the four kLabel rows: the game has no icon for them
    {0u, 0u, 0u, 0u, 0, 0, 1.00f},
    {0u, 0u, 0u, 0u, 0, 0, 1.00f},
    {0u, 0u, 0u, 0u, 0, 0, 1.00f},
    {4096u, 3381602357u, 2296465782u, 7809476u, 32, 32, 1.00f},  // mapmarker_completed
    {16384u, 1611239519u, 3682802717u, 3276021245u, 64, 64, 1.00f},  // mapmarker_waypoint
    {65536u, 2648233764u, 3042888061u, 746622285u, 128, 128, 1.00f},  // mapmarker_playerPing
};
constexpr int kIconCompleted = kStyleCount, kIconWaypoint = kStyleCount + 1, kIconPing = kStyleCount + 2;
// (0.15.618) the game's chest icon (the custom marker "Chest", icon_chest): its row
constexpr int style_row(uint32_t id) {
    for (int i = 0; i < kStyleCount; ++i)
        if (kStyles[i].id == id) return i;
    return -1;
}
constexpr int kIconChest = style_row(980816720u);
static_assert(kIconChest >= 0, "icon_chest has a row");
constexpr int kIconCount = kStyleCount + 3;
static_assert(sizeof(kIcons) / sizeof(kIcons[0]) == kIconCount);

struct Icon {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;    // as stored; empty: not found
    std::vector<uint8_t> scaled;  // shrunk to scaled_px x scaled_px
    int scaled_px = 0;
};

struct Icons {
    Icon icon[kIconCount];
    int found = 0;

    // Reads every icon it can find from the game's data files in game_dir (ends with a backslash).
    void load(const std::wstring& game_dir) {
        std::vector<uint8_t> dir;
        FILE* f = _wfsopen((game_dir + L"enshrouded.kfc").c_str(), L"rb", _SH_DENYNO);
        if (!f) return;
        _fseeki64(f, 0, SEEK_END);
        const int64_t size = _ftelli64(f);
        _fseeki64(f, 0, SEEK_SET);
        if (size >= 256 && size <= (int64_t{1} << 30)) {
            dir.resize(static_cast<size_t>(size));
            if (fread(dir.data(), 1, dir.size(), f) != dir.size()) dir.clear();
        }
        fclose(f);
        if (dir.empty() || MapData::u32(dir, 0) != 0x3443464B) return;
        auto place = [&](int i, size_t& at, size_t& count) {
            const size_t field = 16 + static_cast<size_t>(i) * 8;
            at = field + MapData::u32(dir, field);
            count = MapData::u32(dir, field + 4);
        };
        size_t keys, key_count, values, value_count;
        place(7, keys, key_count);
        place(8, values, value_count);
        if (key_count != value_count || keys + key_count * 16 > dir.size() || values + value_count * 16 > dir.size()) return;
        for (size_t i = 0; i < key_count; ++i) {
            const uint32_t bytes = MapData::u32(dir, keys + i * 16);
            if (bytes != 4096 && bytes != 16384 && bytes != 65536) continue;  // the sizes icons have
            for (int k = 0; k < kIconCount; ++k) {
                const IconRef& ref = kIcons[k];
                if (ref.size != bytes || !icon[k].rgba.empty() || MapData::u32(dir, keys + i * 16 + 4) != ref.hash0 ||
                    MapData::u32(dir, keys + i * 16 + 8) != ref.hash1 || MapData::u32(dir, keys + i * 16 + 12) != ref.hash2)
                    continue;
                const uint32_t at = MapData::u32(dir, values + i * 16);
                const uint32_t file = dir[values + i * 16 + 6] | (dir[values + i * 16 + 7] << 8);
                wchar_t name[40];
                swprintf(name, 40, L"enshrouded_%03u.dat", file);
                FILE* d = _wfsopen((game_dir + name).c_str(), L"rb", _SH_DENYNO);
                if (!d) continue;
                std::vector<uint8_t> data(bytes);
                if (_fseeki64(d, at, SEEK_SET) == 0 && fread(data.data(), 1, bytes, d) == bytes) {
                    icon[k].w = ref.w;
                    icon[k].h = ref.h;
                    icon[k].rgba.swap(data);
                    ++found;
                }
                fclose(d);
            }
        }
    }

    // Icon k, shrunk to px x px (4 bytes a pixel, colour not yet times opacity); nullptr when it was not found.
    const uint8_t* sized(int k, int px) { return icon_sized(icon[k], px); }

    // (0.15.618) any icon, shrunk to px x px (kept in the icon: one size at a time)
    static const uint8_t* icon_sized(Icon& ic, int px) {
        if (ic.rgba.empty() || px < 2) return nullptr;
        if (ic.scaled_px != px) {
            ic.scaled.assign(static_cast<size_t>(px) * px * 4, 0);
            for (int y = 0; y < px; ++y) {
                const int y0 = y * ic.h / px, y1 = std::max(y0 + 1, (y + 1) * ic.h / px);
                for (int x = 0; x < px; ++x) {
                    const int x0 = x * ic.w / px, x1 = std::max(x0 + 1, (x + 1) * ic.w / px);
                    uint32_t r = 0, g = 0, b = 0, a = 0, n = 0;
                    for (int yy = y0; yy < y1; ++yy)
                        for (int xx = x0; xx < x1; ++xx) {
                            const uint8_t* p = &ic.rgba[(static_cast<size_t>(yy) * ic.w + xx) * 4];
                            r += p[0] * p[3];
                            g += p[1] * p[3];
                            b += p[2] * p[3];
                            a += p[3];
                            ++n;
                        }
                    uint8_t* o = &ic.scaled[(static_cast<size_t>(y) * px + x) * 4];
                    if (a) {
                        o[0] = static_cast<uint8_t>(r / a);
                        o[1] = static_cast<uint8_t>(g / a);
                        o[2] = static_cast<uint8_t>(b / a);
                        o[3] = static_cast<uint8_t>(a / n);
                    }
                }
            }
            ic.scaled_px = px;
        }
        return ic.scaled.data();
    }
};

// ---- the game's own names for places, read from the game's data files ----
//
// The game's texts are one piece of content per language: a list of {id, where the text is, its length, ...} rows
// of 24 bytes, sorted by id, then the texts. A map marker names its place with a tag whose id is FNV-1a of the
// tag's 16 bytes. The English list is found by its content id (read with a probe on 2026-11-11, game build 1287369)
// or, after a game update changed it, by looking for a list that says "Flame Altar" where the flame altar's tag is.
// Without a list the markers keep this mod's own short names.
struct Loca {
    std::vector<uint8_t> blob;
    uint32_t rows = 0, first = 0;
    std::atomic<bool> ready{false};

    // A little-endian 32-bit number at p.
    static uint32_t u32(const uint8_t* p) {
        return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
               (static_cast<uint32_t>(p[3]) << 24);
    }

    // The text for `id`; false when there is none.
    static bool find(const std::vector<uint8_t>& b, uint32_t first_row, uint32_t count, uint32_t id, std::string& out) {
        uint32_t lo = 0, hi = count;
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2;
            const size_t row = first_row + static_cast<size_t>(mid) * 24;
            const uint32_t at = u32(&b[row]);
            if (at == id) {
                const size_t text = row + 4 + u32(&b[row + 4]), length = u32(&b[row + 8]);
                if (length > 4096 || text + length > b.size()) return false;
                out.assign(reinterpret_cast<const char*>(&b[text]), length);
                return true;
            }
            if (at < id) lo = mid + 1;
            else hi = mid;
        }
        return false;
    }

    // Is `b` a list of texts? Sets its row count and where the rows start.
    static bool valid(const std::vector<uint8_t>& b, uint32_t& first_row, uint32_t& count) {
        if (b.size() < 64) return false;
        first_row = u32(&b[0]);
        count = u32(&b[4]);
        if (first_row != 8 || count < 1000 || count > 400000 || first_row + static_cast<size_t>(count) * 24 > b.size()) return false;
        for (uint32_t i = 1; i < count; i += std::max<uint32_t>(1, count / 64))  // sorted, as far as a few samples show
            if (u32(&b[first_row + static_cast<size_t>(i) * 24]) <= u32(&b[first_row + static_cast<size_t>(i - 1) * 24])) return false;
        return true;
    }

    bool name(uint32_t id, std::string& out) const { return ready.load() && find(blob, first, rows, id, out); }

    // Reads the game's English texts (place names) from its data files; `note` says what happened.
    void load(const std::wstring& game_dir, std::string& note) {
        constexpr uint32_t kKnown[4] = {1733004u, 3191761838u, 3367547340u, 3724958107u};  // En_Us in build 1287369
        constexpr uint32_t kFlameAltarTag = 4125307802u;  // FNV-1a of 29417954-ce46-4f07-8f0c-60eb804fab28
        std::vector<uint8_t> dir;
        FILE* f = _wfsopen((game_dir + L"enshrouded.kfc").c_str(), L"rb", _SH_DENYNO);
        if (!f) return void(note = "enshrouded.kfc could not be opened");
        _fseeki64(f, 0, SEEK_END);
        const int64_t size = _ftelli64(f);
        _fseeki64(f, 0, SEEK_SET);
        if (size >= 256 && size <= (int64_t{1} << 30)) {
            dir.resize(static_cast<size_t>(size));
            if (fread(dir.data(), 1, dir.size(), f) != dir.size()) dir.clear();
        }
        fclose(f);
        if (dir.empty() || MapData::u32(dir, 0) != 0x3443464B) return void(note = "enshrouded.kfc is not in the known format");
        auto place = [&](int i, size_t& at, size_t& count) {
            const size_t field = 16 + static_cast<size_t>(i) * 8;
            at = field + MapData::u32(dir, field);
            count = MapData::u32(dir, field + 4);
        };
        size_t keys, key_count, values, value_count;
        place(7, keys, key_count);
        place(8, values, value_count);
        if (key_count != value_count || keys + key_count * 16 > dir.size() || values + value_count * 16 > dir.size())
            return void(note = "the content list is not where it was expected");
        FILE* open_file = nullptr;
        uint32_t open_index = 0xFFFFFFFF;
        auto read = [&](size_t i, size_t bytes, std::vector<uint8_t>& into) {
            const uint32_t at = MapData::u32(dir, values + i * 16);
            const uint32_t file = dir[values + i * 16 + 6] | (dir[values + i * 16 + 7] << 8);
            if (file != open_index) {
                if (open_file) fclose(open_file);
                wchar_t name[40];
                swprintf(name, 40, L"enshrouded_%03u.dat", file);
                open_file = _wfsopen((game_dir + name).c_str(), L"rb", _SH_DENYNO);
                open_index = open_file ? file : 0xFFFFFFFF;
            }
            into.resize(bytes);
            return open_file && _fseeki64(open_file, at, SEEK_SET) == 0 && fread(into.data(), 1, bytes, open_file) == bytes;
        };
        std::string text;
        for (int pass = 0; pass < 2 && !ready.load(); ++pass) {  // 0: the known list; 1: any list that fits
            for (size_t i = 0; i < key_count && !ready.load(); ++i) {
                const uint32_t bytes = MapData::u32(dir, keys + i * 16);
                if (pass == 0) {
                    if (bytes != kKnown[0] || MapData::u32(dir, keys + i * 16 + 4) != kKnown[1] ||
                        MapData::u32(dir, keys + i * 16 + 8) != kKnown[2] || MapData::u32(dir, keys + i * 16 + 12) != kKnown[3])
                        continue;
                } else {
                    if (bytes < 300000 || bytes > 16000000) continue;
                    std::vector<uint8_t> head;  // a list starts with 8 and its row count
                    if (!read(i, 8, head) || Loca::u32(&head[0]) != 8) continue;
                    const uint32_t count = Loca::u32(&head[4]);
                    if (count < 1000 || count > 400000 || static_cast<uint64_t>(count) * 24 + 8 > bytes) continue;
                }
                std::vector<uint8_t> whole;
                uint32_t first_row, count;
                if (!read(i, bytes, whole) || !valid(whole, first_row, count)) continue;
                if (!find(whole, first_row, count, kFlameAltarTag, text) || text != "Flame Altar") continue;
                blob.swap(whole);
                first = first_row;
                rows = count;
                note = pass == 0 ? "the known English list" : "found by its content (the game's files have changed)";
                ready.store(true);
            }
        }
        if (open_file) fclose(open_file);
        if (!ready.load() && note.empty()) note = "no English list of the game's texts was found";
    }
};
Loca g_loca;
// The game's name of place `id`, without its text marks; false when there is none.
bool place_name(uint32_t id, std::string& out) {
    std::string raw;
    // (0.15.613, owner 21:13: still "Placeholder Watchtower 01") the text the game itself shows for the tag (its own
    // lookup, the player's language); the list read from the game's files (g_loca, found by its content since the
    // update: it is not the list the game shows) only where that lookup is not there (before its first use)
    const bool game = fk_loca_text(id, &raw);
    if (!game && !g_loca.name(id, raw)) return false;
    static std::atomic<bool> said{false};
    if (game && !said.exchange(true)) FK_LOG(fklog::kInfo, "minimap: names: from the game's own text lookup (as the game shows them)");
    // the game's texts carry marks such as <location>Ferndale</location>: only the words are wanted
    out.clear();
    bool mark = false;
    for (char ch : raw) {
        if (ch == '<') mark = true;
        else if (ch == '>' && mark) mark = false;
        else if (!mark) out.push_back(ch);
    }
    return !out.empty();
}

// ---- drawing: a picture of w x h pixels, 4 bytes a pixel (blue, green, red, alpha; colours already times alpha) ----

struct Canvas {
    int w = 0, h = 0;
    int dial = 0;  // the dial's width: the picture is wider by `ox` on each side, so a long line of text under it fits
    int dial_h = 0;  // (0.15.628) the windowed minimap's map height (0: as high as it is wide)
    int ox = 0;    // added to every x: drawing is written as if the dial began at x = 0
    int oy = 0;    // (0.15.628) added to every y: the windowed minimap's map begins under its title bar
    uint32_t* px = nullptr;

    // Paints colour (r, g, b: 0..255) with coverage a (0..1) over pixel (x, y).
    void blend(int x, int y, float r, float g, float b, float a) {
        x += ox;
        y += oy;
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.0f) return;
        a = std::min(a, 1.0f);
        uint32_t& p = px[y * w + x];
        const float inv = 1.0f - a;
        const float pb = static_cast<float>(p & 0xFF), pg = static_cast<float>((p >> 8) & 0xFF);
        const float pr = static_cast<float>((p >> 16) & 0xFF), pa = static_cast<float>((p >> 24) & 0xFF);
        const uint32_t nb = static_cast<uint32_t>(b * a + pb * inv + 0.5f);
        const uint32_t ng = static_cast<uint32_t>(g * a + pg * inv + 0.5f);
        const uint32_t nr = static_cast<uint32_t>(r * a + pr * inv + 0.5f);
        const uint32_t na = static_cast<uint32_t>(255.0f * a + pa * inv + 0.5f);
        p = (std::min(na, 255u) << 24) | (std::min(nr, 255u) << 16) | (std::min(ng, 255u) << 8) | std::min(nb, 255u);
    }

    // A filled triangle with soft edges.
    void triangle(float x0, float y0, float x1, float y1, float x2, float y2, float r, float g, float b, float alpha) {
        const int minx = static_cast<int>(std::floor(std::min({x0, x1, x2}))) - 1;
        const int maxx = static_cast<int>(std::ceil(std::max({x0, x1, x2}))) + 1;
        const int miny = static_cast<int>(std::floor(std::min({y0, y1, y2}))) - 1;
        const int maxy = static_cast<int>(std::ceil(std::max({y0, y1, y2}))) + 1;
        auto edge = [](float ax, float ay, float bx, float by, float px_, float py_) {
            const float len = std::sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
            if (len < 1e-6f) return 0.0f;
            return ((bx - ax) * (py_ - ay) - (by - ay) * (px_ - ax)) / len;  // signed distance to the edge's line
        };
        const float area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
        const float sign = area < 0 ? -1.0f : 1.0f;
        for (int y = miny; y <= maxy; ++y) {
            for (int x = minx; x <= maxx; ++x) {
                const float cx = static_cast<float>(x) + 0.5f, cy = static_cast<float>(y) + 0.5f;
                const float d0 = sign * edge(x0, y0, x1, y1, cx, cy);
                const float d1 = sign * edge(x1, y1, x2, y2, cx, cy);
                const float d2 = sign * edge(x2, y2, x0, y0, cx, cy);
                const float d = std::min({d0, d1, d2});  // how far inside (pixels); negative outside
                blend(x, y, r, g, b, alpha * std::clamp(d + 0.5f, 0.0f, 1.0f));
            }
        }
    }

    // A filled disc, or with `thick` > 0 a ring of that thickness, with soft edges.
    void disc(float cx, float cy, float radius, float r, float g, float b, float alpha, float thick = 0.0f) {
        const int x0 = static_cast<int>(std::floor(cx - radius)) - 1, x1 = static_cast<int>(std::ceil(cx + radius)) + 1;
        const int y0 = static_cast<int>(std::floor(cy - radius)) - 1, y1 = static_cast<int>(std::ceil(cy + radius)) + 1;
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                const float dx = static_cast<float>(x) + 0.5f - cx, dy = static_cast<float>(y) + 0.5f - cy;
                const float d = std::sqrt(dx * dx + dy * dy);
                float inside = radius - d;
                if (thick > 0.0f) inside = std::min(inside, d - (radius - thick));
                blend(x, y, r, g, b, alpha * std::clamp(inside + 0.5f, 0.0f, 1.0f));
            }
        }
    }

    // A square standing on a corner.
    void diamond(float cx, float cy, float radius, float r, float g, float b, float alpha) {
        triangle(cx, cy - radius, cx - radius, cy, cx + radius, cy, r, g, b, alpha);
        triangle(cx, cy + radius, cx + radius, cy, cx - radius, cy, r, g, b, alpha);
    }

    // A box with round ends.
    void pill(float x0, float y0, float x1, float y1, float r, float g, float b, float alpha) {
        const float rad = (y1 - y0) * 0.5f, cy = (y0 + y1) * 0.5f;
        for (int y = static_cast<int>(std::floor(y0)); y <= static_cast<int>(std::ceil(y1)); ++y) {
            for (int x = static_cast<int>(std::floor(x0)); x <= static_cast<int>(std::ceil(x1)); ++x) {
                const float px_ = static_cast<float>(x) + 0.5f, py_ = static_cast<float>(y) + 0.5f;
                const float ax = std::clamp(px_, x0 + rad, x1 - rad);
                const float d = std::sqrt((px_ - ax) * (px_ - ax) + (py_ - cy) * (py_ - cy));
                blend(x, y, r, g, b, alpha * std::clamp(rad - d + 0.5f, 0.0f, 1.0f));
            }
        }
    }

    // A square picture of px x px pixels (4 bytes a pixel: red, green, blue, opacity) with its middle at (cx, cy).
    // `grey`: drawn in light grey instead of its own colours (a place the player has not found yet).
    void picture(const uint8_t* data, int px, float cx, float cy, float alpha, bool grey = false) {
        const int x0 = static_cast<int>(std::floor(cx - static_cast<float>(px) * 0.5f + 0.5f));
        const int y0 = static_cast<int>(std::floor(cy - static_cast<float>(px) * 0.5f + 0.5f));
        for (int y = 0; y < px; ++y)
            for (int x = 0; x < px; ++x) {
                const uint8_t* p = &data[(static_cast<size_t>(y) * px + x) * 4];
                if (!p[3]) continue;
                if (grey) {  // its brightness only, as a mid grey, so the shape stays readable
                    const float v = 105.0f + (0.30f * p[0] + 0.59f * p[1] + 0.11f * p[2]) * 0.35f;
                    blend(x0 + x, y0 + y, v, v, v, alpha * static_cast<float>(p[3]) / 255.0f);
                } else {
                    blend(x0 + x, y0 + y, p[0], p[1], p[2], alpha * static_cast<float>(p[3]) / 255.0f);
                }
            }
    }
};

// Text, drawn by Windows into a small picture of its own and laid over the canvas (Windows' text drawing does not
// write transparency, so its brightness is used as coverage).
struct TextPainter {
    // The scratch picture Windows draws one line into. 2048 wide: a line is never cut off in a wide window (it was 640
    // until 0.15.31, and width() said no line was wider, so the wrapping never wrapped and long lines were cut off).
    static constexpr int kW = 2048, kH = 96;  // (0.15.661: 96 for the game-style menus' big titles; was 64)
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    uint32_t* bits = nullptr;
    HFONT font = nullptr;
    int font_px = 0;
    int weight = FW_SEMIBOLD;  // set before the first ready()
    // (0.15.661, the game-style menus) the font: Segoe UI unless set before the first ready() (one of FlameKit's own
    // fonts, emf\mods\flamekit\fonts: GameMenuLayer loads them), italic, and extra pixels between the letters
    const wchar_t* face = L"Segoe UI";
    bool italic = false;
    int extra = 0;

    // Makes the painter's drawing surface and font of `px` pixels (once); false when Windows refused.
    bool ready(HDC screen, int px) {
        if (!dc) {
            dc = CreateCompatibleDC(screen);
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = kW;
            bi.bmiHeader.biHeight = -kH;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            void* p = nullptr;
            bitmap = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &p, nullptr, 0);
            if (!dc || !bitmap || !p) return false;
            bits = static_cast<uint32_t*>(p);
            SelectObject(dc, bitmap);
            SetTextColor(dc, RGB(255, 255, 255));
            SetBkMode(dc, TRANSPARENT);
        }
        if (!bits) return false;
        if (px != font_px) {
            HFONT made = CreateFontW(-px, 0, 0, 0, weight, italic ? 1 : 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
            if (!made) return false;
            SelectObject(dc, made);
            SetTextCharacterExtra(dc, extra);
            if (font) DeleteObject(font);
            font = made;
            font_px = px;
        }
        return true;
    }

    int width(const std::wstring& text) {  // the line's real width (for wrapping); drawing stops at kW
        SIZE sz{};
        GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &sz);
        return sz.cx;
    }

    // Draws `text` with its top left corner at (x, y), in colour r g b over a dark shadow.
    // Draws `text` small and sharp, its ink centred on (cx, cy): the letters are made `scale` times too big (ready()
    // must have been called with that bigger size) and each pixel takes the average of its scale x scale piece. No
    // shadow. For a mark of a few pixels, where Windows' own small letters come out soft and heavy.
    void draw_fine(Canvas& c, float cx, float cy, const std::wstring& text, int scale, float r, float g, float b) {
        const int wide = std::min(width(text), kW - 2), tall = std::min(kH, font_px + font_px / 2 + 2);
        for (int row = 0; row < tall; ++row) std::fill(bits + row * kW, bits + row * kW + wide + 2, 0u);
        TextOutW(dc, 0, 0, text.c_str(), static_cast<int>(text.size()));
        GdiFlush();
        int x0 = wide, x1 = -1, y0 = tall, y1 = -1;  // the ink's box
        for (int row = 0; row < tall; ++row)
            for (int col = 0; col < wide; ++col)
                if ((bits[row * kW + col] >> 8) & 0xFF) {
                    x0 = std::min(x0, col), x1 = std::max(x1, col);
                    y0 = std::min(y0, row), y1 = std::max(y1, row);
                }
        if (x1 < x0) return;
        const int ow = (x1 - x0 + scale) / scale, oh = (y1 - y0 + scale) / scale;
        const int left = static_cast<int>(std::floor(cx - static_cast<float>(ow) * 0.5f + 0.5f));
        const int top = static_cast<int>(std::floor(cy - static_cast<float>(oh) * 0.5f + 0.5f));
        for (int oy = 0; oy < oh; ++oy)
            for (int ox = 0; ox < ow; ++ox) {
                int sum = 0;
                for (int sy = 0; sy < scale; ++sy)
                    for (int sx = 0; sx < scale; ++sx) {
                        const int col = x0 + ox * scale + sx, row = y0 + oy * scale + sy;
                        if (col <= x1 && row <= y1) sum += (bits[row * kW + col] >> 8) & 0xFF;
                    }
                const float cover = static_cast<float>(sum) / (255.0f * static_cast<float>(scale * scale));
                if (cover > 0.0f) c.blend(left + ox, top + oy, r, g, b, cover);
            }
    }

    // Draws only the outline of `text` (0.15.56, the timer in a buff badge): the letters' ink grown by 1 px in every
    // direction, minus the ink itself, in colour r g b. The inside of each letter is not drawn, so what is under it
    // (the badge's icon) shows through.
    void draw_hollow(Canvas& c, int x, int y, const std::wstring& text, float r, float g, float b) {
        const int wide = std::min(width(text), kW - 2), tall = std::min(kH, font_px + font_px / 2 + 2);
        for (int row = 0; row < tall; ++row) std::fill(bits + row * kW, bits + row * kW + wide + 2, 0u);
        TextOutW(dc, 0, 0, text.c_str(), static_cast<int>(text.size()));
        GdiFlush();
        const int gw = wide + 2, gh = tall + 2;  // with a pixel of room on every side for the outline
        std::vector<float> ink(static_cast<size_t>(gw) * gh, 0.0f);
        for (int row = 0; row < tall; ++row)
            for (int col = 0; col < wide; ++col)
                ink[static_cast<size_t>(row + 1) * gw + col + 1] = static_cast<float>((bits[row * kW + col] >> 8) & 0xFF) / 255.0f;
        for (int gy = 0; gy < gh; ++gy)
            for (int gx = 0; gx < gw; ++gx) {
                float grown = 0.0f;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int ny = gy + dy, nx = gx + dx;
                        if (nx >= 0 && ny >= 0 && nx < gw && ny < gh) grown = std::max(grown, ink[static_cast<size_t>(ny) * gw + nx]);
                    }
                const float ring = grown - ink[static_cast<size_t>(gy) * gw + gx];
                if (ring > 0.02f) c.blend(x + gx - 1, y + gy - 1, r, g, b, ring);
            }
    }

    // Draws `text` at x, y in colour r, g, b (with an outline and anti-aliasing) onto canvas c.
    void draw(Canvas& c, int x, int y, const std::wstring& text, float r, float g, float b, float alpha = 1.0f) {
        const int wide = std::min(width(text), kW - 2), tall = std::min(kH, font_px + font_px / 2 + 2);
        for (int row = 0; row < tall; ++row) std::fill(bits + row * kW, bits + row * kW + wide + 2, 0u);
        TextOutW(dc, 0, 0, text.c_str(), static_cast<int>(text.size()));
        GdiFlush();
        for (int pass = 0; pass < 2; ++pass) {
            for (int row = 0; row < tall; ++row) {
                for (int col = 0; col < wide; ++col) {
                    const float cover = static_cast<float>((bits[row * kW + col] >> 8) & 0xFF) / 255.0f;
                    if (cover <= 0.0f) continue;
                    if (pass == 0) c.blend(x + col + 1, y + row + 1, 8, 10, 14, alpha * cover * 0.85f);
                    else c.blend(x + col, y + row, r, g, b, alpha * cover);
                }
            }
        }
    }
};

// UTF-8 to UTF-16 (Windows' wide text).
std::wstring widen(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

// (0.15.112) The one "has this file changed?" check of the files the Lua part writes: its modification time and size in
// one number (2: the file is missing; never 0, so a fresh 0 always reads the file once).
uint64_t file_stamp(const std::wstring& file) {
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &info)) return 2;
    return ((static_cast<uint64_t>(info.ftLastWriteTime.dwHighDateTime) << 32 | info.ftLastWriteTime.dwLowDateTime) ^ info.nFileSizeLow) | 1;
}

// (0.15.112) The one word wrap of FlameKit's windows: the lines of `s` that fit in `width` pixels in `tp`'s letters,
// words kept whole where they can be; each "\n" starts a new line (an empty paragraph is an empty line). `cont` goes in
// front of every line after a paragraph's first (the About window's bullets).
std::vector<std::wstring> wrap_words(TextPainter& tp, const std::wstring& s, int width, const std::wstring& cont = L"") {
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start <= s.size()) {
        const size_t nl = s.find(L'\n', start);
        const std::wstring para = s.substr(start, nl == std::wstring::npos ? std::wstring::npos : nl - start);
        std::wstring line;
        size_t at = 0;
        while (at < para.size()) {
            size_t sp = para.find(L' ', at);
            if (sp == std::wstring::npos) sp = para.size();
            const std::wstring word = para.substr(at, sp - at);
            const std::wstring tryline = line.empty() ? word : line + L" " + word;
            if (!line.empty() && tp.width(tryline) > width) {
                out.push_back(line);
                line = cont + word;
            } else {
                line = tryline;
            }
            at = sp + 1;
        }
        out.push_back(line);
        if (nl == std::wstring::npos) break;
        start = nl + 1;
    }
    return out;
}

// A player's symbol and colour: worked out from the player's name, so the same player gets the same pair on every
// PC and in every session, on the minimap and in the party window alike. 6 shapes x 8 colours.
struct PlayerStyle {
    int shape;  // 0 circle, 1 square, 2 diamond, 3 triangle up, 4 triangle down, 5 star
    uint8_t r, g, b;
};
// A player's symbol and colour on the minimap and in the lists, from his name (the same for everyone).
PlayerStyle player_style(const std::string& name) {
    uint32_t h = 2166136261u;
    for (unsigned char c : name) h = (h ^ c) * 16777619u;
    static const uint8_t kColours[8][3] = {{255, 170, 60}, {255, 230, 90}, {255, 120, 190}, {100, 220, 255},
                                           {190, 140, 255}, {170, 240, 100}, {255, 110, 90}, {240, 240, 240}};
    const uint8_t* c = kColours[(h / 6) % 8];
    return {static_cast<int>(h % 6), c[0], c[1], c[2]};
}
// Draws the symbol centred on (cx, cy), `size` pixels across, with a dark outline.
void draw_player_mark(Canvas& c, float cx, float cy, float size, const PlayerStyle& st) {
    auto shape = [&](float half, float r, float g, float b) {
        switch (st.shape) {
        case 0: c.disc(cx, cy, half, r, g, b, 1.0f); break;
        case 1:
            c.triangle(cx - half, cy - half, cx + half, cy - half, cx + half, cy + half, r, g, b, 1.0f);
            c.triangle(cx - half, cy - half, cx + half, cy + half, cx - half, cy + half, r, g, b, 1.0f);
            break;
        case 2:
            c.triangle(cx, cy - half * 1.25f, cx + half * 1.25f, cy, cx, cy + half * 1.25f, r, g, b, 1.0f);
            c.triangle(cx, cy - half * 1.25f, cx, cy + half * 1.25f, cx - half * 1.25f, cy, r, g, b, 1.0f);
            break;
        case 3: c.triangle(cx, cy - half * 1.2f, cx + half * 1.15f, cy + half * 0.9f, cx - half * 1.15f, cy + half * 0.9f, r, g, b, 1.0f); break;
        case 4: c.triangle(cx, cy + half * 1.2f, cx - half * 1.15f, cy - half * 0.9f, cx + half * 1.15f, cy - half * 0.9f, r, g, b, 1.0f); break;
        default:
            c.triangle(cx, cy - half * 1.25f, cx + half * 1.1f, cy + half * 0.65f, cx - half * 1.1f, cy + half * 0.65f, r, g, b, 1.0f);
            c.triangle(cx, cy + half * 1.25f, cx - half * 1.1f, cy - half * 0.65f, cx + half * 1.1f, cy - half * 0.65f, r, g, b, 1.0f);
            break;
        }
    };
    const float half = size * 0.5f;
    shape(half + 1.6f, 16, 18, 24);
    shape(half, st.r, st.g, st.b);
}

// What draw_dial lays over the ground: a copy of g_shared taken once a frame.
// (0.15.618, owner 2026-12-05 09:01 "start with the chests you've been near first feature.. is it possible to add these to
// the 3d over lay as well") a gold or blue loot chest the player has been near: written by FlameKit's Lua
// (features/chests.lua: the server's list for this player) to emf\mods\flamekit\chests.dat, a line "x y z kind opened"
// each (kind g or b, opened 0 or 1)
struct ChestMark {
    float x = 0, y = 0, z = 0;
    bool gold = true, opened = false;
};

struct Overlay {
    std::vector<Marker> markers;
    std::vector<Other> players;
    std::vector<Other> companions;
    std::vector<Other> enemies;  // (0.15.612)
    std::vector<ChestMark> chests;  // (0.15.618)
    std::vector<Ping> pings;
    bool waypoint = false;
    float wx = 0, wz = 0;
    float time_of_day = -1;
    bool is_day = true;
    float minutes_left = -1;
    std::string region, place;
    uint64_t now = 0;
};

// The dial: the map of the ground around (x east, z north; metres) out to `range` metres at the rim, a gold rim, a
// red mark for north, small marks for east, south and west, and the player's arrow in the middle turned to `heading`
// (radians, clockwise from north). Without map data: a dark see-through disc instead of the ground.
// (0.15.630) The windowed minimap's ground, kept from one picture to the next: ground_cache.hpp.
GroundCache g_ground;  // the one windowed minimap's (UI thread)

// Where the world is on the minimap's map: the round or square dial (w x w, a rim around the ground) or, windowed
// (0.15.628), a rectangle that is ground to its edges. One place for it: draw_dial, the clicks and the hover names.
struct DialGeom {
    int w = 0, h = 0;          // the map's size in pixels
    float midx = 0, midy = 0;  // its middle: the player
    float R = 0, rim = 0;      // the dial's outer edge and its rim (windowed: the shorter half, no rim)
    float mpp = 1;             // metres a pixel: `range` from the middle to the rim (windowed: to the nearer edge)
    bool rect = false;         // windowed
};
DialGeom dial_geom(int w, int h, float range, bool windowed) {
    DialGeom g;
    g.w = w;
    g.h = windowed ? h : w;
    g.rect = windowed;
    g.midx = static_cast<float>(g.w) * 0.5f;
    g.midy = static_cast<float>(g.h) * 0.5f;
    g.R = std::min(g.midx, g.midy) - 2.0f;
    g.rim = windowed ? 0.0f : std::max(3.0f, static_cast<float>(w) * 0.022f);
    g.mpp = range / std::max(1.0f, g.R - g.rim);
    return g;
}

// x_east, z_north: the place in the middle of the map (the player, or where the windowed minimap was panned to);
// me_x, me_z: the player, where the arrow is drawn (0.15.629: at the edge when panned away from him).
void draw_dial(Canvas& c, MapData& map, float x_east, float z_north, float me_x, float me_z, float range, float heading,
               const Overlay& ov, const Settings& s, TextPainter& text, Icons& icons) {
    // the dial is the square at the top of the picture, in its middle; windowed (0.15.628) the map is c.dial x c.dial_h
    const DialGeom gm = dial_geom(c.dial, c.dial_h, range, s.window);
    const int n = gm.w, nh = gm.h;
    const int nsym = std::min(n, nh);  // what letters and symbols are sized by
    std::fill(c.px, c.px + static_cast<size_t>(c.w) * c.h, 0u);
    if (gm.rect) {  // windowed: the window's body around the map (under the clock and location lines); its title bar and
                    // frame come after (MinimapLayer::draw_window_frame)
        for (int y = 0; y < c.h; ++y) {
            const int my = y - c.oy;
            const bool map_row = my >= 0 && my < nh;
            for (int x = 0; x < c.w; ++x) {
                const int mx = x - c.ox;
                if (map_row && mx >= 0 && mx < n) {
                    x = c.ox + n - 1;  // past the map on this row
                    continue;
                }
                c.blend(mx, my, 14, 15, 19, 0.78f);
            }
        }
    }
    const float mid = gm.midx, midy = gm.midy;  // across, down (the same on the round and square dial)
    const float R = gm.R;               // outer edge of the rim
    const float rim = gm.rim;
    const float mpp = gm.mpp;           // metres a pixel
    const bool fine = mpp < 5.0f;                        // far out, the base map alone is enough
    const float step = kLineStep * (mpp < 1.3f ? 1.0f : mpp < 3.0f ? 2.0f : 4.0f);  // farther out: fewer lines
    const float px0 = x_east, py0 = static_cast<float>(MapData::kWorld) - z_north;
    static std::vector<float> heights;
    // (0.15.630) windowed: the ground from GroundCache, the middle on whole cells (the markers and the arrow with it, so
    // they stay on the ground under them)
    GroundCache& ground = g_ground;
    if (gm.rect && map.ok) {
        map.forget_far(px0, py0);
        const int i0 = static_cast<int>(std::floor(px0 / mpp - mid)), j0 = static_cast<int>(std::floor(py0 / mpp - midy));
        // a cell's height at its middle and its colour as below (the ground's colour, darker on a contour line)
        auto height = [&](int i, int j) { return map.height((static_cast<float>(i) + 0.5f) * mpp, (static_cast<float>(j) + 0.5f) * mpp, fine); };
        auto colour = [&](float hh, float hr, float hb) {
            float r, g, b;
            ground_colour(hh, r, g, b);
            const float band = std::floor((hh + kLineShift) / step);
            if (std::floor((hr + kLineShift) / step) != band || std::floor((hb + kLineShift) / step) != band) {
                r *= 0.78f;  // a contour line
                g *= 0.78f;
                b *= 0.78f;
            }
            auto byte = [](float v) { return static_cast<uint32_t>(std::clamp(v + 0.5f, 0.0f, 255.0f)); };
            return 0xFF000000u | (byte(r) << 16) | (byte(g) << 8) | byte(b);
        };
        ground.cover(height, colour, i0, j0, n, nh, mpp, step, fine);
        const int sx0 = i0 - ground.ci0, sy0 = j0 - ground.cj0;
        for (int y = 0; y < nh; ++y) {
            const int ty = y + c.oy, tx = c.ox;
            if (ty < 0 || ty >= c.h || tx < 0 || tx + n > c.w) continue;
            std::memcpy(&c.px[static_cast<size_t>(ty) * c.w + tx], &ground.px[static_cast<size_t>(sy0 + y) * ground.cw + sx0],
                        static_cast<size_t>(n) * 4);
        }
        x_east = (static_cast<float>(i0) + mid) * mpp;
        z_north = static_cast<float>(MapData::kWorld) - (static_cast<float>(j0) + midy) * mpp;
    }
    const size_t row = static_cast<size_t>(n) + 1;
    if (map.ok && !gm.rect) {
        map.forget_far(px0, py0);
        heights.assign(row * (static_cast<size_t>(nh) + 1), 0.0f);
        for (int y = 0; y <= nh; ++y) {
            for (int x = 0; x <= n; ++x) {
                const float dx = static_cast<float>(x) + 0.5f - mid, dy = static_cast<float>(y) + 0.5f - midy;
                if (!gm.rect && (s.square ? std::max(std::fabs(dx), std::fabs(dy)) > R + 2.0f : dx * dx + dy * dy > (R + 2.0f) * (R + 2.0f))) continue;
                heights[static_cast<size_t>(y) * row + x] = map.height(px0 + dx * mpp, py0 + dy * mpp, fine);
            }
        }
    }
    for (int y = 0; y < nh && !(gm.rect && map.ok); ++y) {  // (windowed with the map: the ground cache above)
        for (int x = 0; x < n; ++x) {
            const float dx = static_cast<float>(x) + 0.5f - mid, dy = static_cast<float>(y) + 0.5f - midy;
            // the distance from the middle: round for the circle, the larger of the two for the square (0.15.75), so the
            // ground, its soft edge and the rim follow the dial's shape; windowed: ground to the edges, no rim
            const float d = gm.rect ? 0.0f : s.square ? std::max(std::fabs(dx), std::fabs(dy)) : std::sqrt(dx * dx + dy * dy);
            if (!gm.rect && d > R + 1.0f) continue;
            const float cover = gm.rect ? 1.0f : std::clamp(R - d, 0.0f, 1.0f);
            if (map.ok) {
                const float h = heights[static_cast<size_t>(y) * row + x];
                float r, g, b;
                ground_colour(h, r, g, b);
                const float band = std::floor((h + kLineShift) / step);
                const float hr = heights[static_cast<size_t>(y) * row + x + 1];
                const float hb = heights[static_cast<size_t>(y + 1) * row + x];
                if (std::floor((hr + kLineShift) / step) != band || std::floor((hb + kLineShift) / step) != band) {
                    r *= 0.78f;  // a contour line
                    g *= 0.78f;
                    b *= 0.78f;
                }
                c.blend(x, y, r, g, b, cover);
            } else {
                c.blend(x, y, 16, 20, 26, 0.62f * cover);
            }
            if (gm.rect) continue;
            const float in_rim = std::min(R - d, d - (R - rim));
            c.blend(x, y, 214, 176, 92, std::clamp(in_rim + 0.5f, 0.0f, 1.0f));                     // the rim
        }
    }
    // ---- on top of the ground: markers, players, the waypoint, pings ----
    const float inner = R - rim;                       // the ground's radius in pixels
    // symbols and icons grow with the dial up to the Large size (300), like the letters, unless asked to keep growing
    const float sym_n = static_cast<float>(s.big_text ? nsym : std::min(nsym, 300));
    const float u = sym_n * 0.045f;    // the size all symbols are measured in
    // Where a place in the world is on the dial; false when it is outside. clamp: put it at the edge instead.
    auto place = [&](float wx, float wz, float margin, bool clamp, float& sx, float& sy, bool& outside) {
        float dx = (wx - x_east) / mpp, dy = -(wz - z_north) / mpp;
        if (gm.rect) {  // (0.15.628) windowed: inside the rectangle, a margin from its edges
            const float lx = std::max(1.0f, mid - 2.0f - margin), ly = std::max(1.0f, midy - 2.0f - margin);
            outside = std::fabs(dx) > lx || std::fabs(dy) > ly;
            if (outside) {
                if (!clamp) return false;
                const float t = std::min(std::fabs(dx) > lx ? lx / std::fabs(dx) : 1.0f, std::fabs(dy) > ly ? ly / std::fabs(dy) : 1.0f);
                dx *= t;
                dy *= t;
            }
        } else {
            const float d = s.square ? std::max(std::fabs(dx), std::fabs(dy)) : std::sqrt(dx * dx + dy * dy), limit = inner - margin;
            outside = d > limit;
            if (outside) {
                if (!clamp) return false;
                dx *= limit / d;
                dy *= limit / d;
            }
        }
        sx = mid + dx;
        sy = midy + dy;
        return true;
    };
    float sx, sy;
    bool outside;
    // the game's icons: about as large as on its own map when zoomed in, smaller when more ground is in view
    const float icon_px = sym_n * (mpp < 1.3f ? 0.150f : mpp < 4.0f ? 0.125f : 0.100f);
    // the names on the map (markers, other players) are smaller than the lines under the dial, so more of them fit;
    // their own painter, so the two letter sizes are not made anew every frame
    static TextPainter names;
    const int name_px = std::max(11, letter_px(s, nsym) * 7 / 10);
    const bool labels = s.labels && mpp < 2.5f && names.ready(nullptr, name_px);
    // three passes: other markers, then flame altars, then graves (owner, 0.15.209: your grave is never hidden under
    // another marker)
    constexpr uint32_t kGraveId = 450427246u;  // mapmarker_player_corpse
    for (int pass = 0; pass < 3; ++pass) {
        for (const Marker& k : ov.markers) {
            const Style& st = kStyles[k.kind];
            const int want = st.id == kGraveId ? 2 : st.shape == kAltar ? 1 : 0;
            if (want != pass) continue;
            const float q = u * st.size, a = k.state == 3 ? 0.55f : k.state < 2 ? 0.45f : 1.0f;  // dimmer once completed or not found yet
            if (!place(k.x, k.z, std::max(q + 1.0f, icon_px * 0.45f), false, sx, sy, outside)) continue;
            const int ipx = static_cast<int>(icon_px * kIcons[k.kind].scale + 0.5f);
            if (const uint8_t* pic = icons.sized(k.kind, ipx)) {  // the game's own icon
                if (st.custom) c.disc(sx, sy, static_cast<float>(ipx) * 0.46f, 34, 38, 46, 0.92f);  // a dark disc under it
                c.picture(pic, ipx, sx, sy, k.state < 2 ? 0.8f : 1.0f, k.state < 2);  // light grey while not found yet
                if (k.state < 2) {  // and a small "?" at its lower right
                    static TextPainter badge;
                    badge.weight = FW_NORMAL;  // thin strokes: the mark is only a few pixels high
                    const int bpx = std::max(8, ipx * 7 / 20);
                    if (badge.ready(nullptr, std::min(bpx * 3, 52))) {  // 3 times too big; 52: what the painter's picture holds
                        const float bx = sx + static_cast<float>(ipx) * 0.15f, by = sy + static_cast<float>(ipx) * 0.14f;  // well onto the icon: its picture has empty edges
                        c.disc(bx, by, static_cast<float>(bpx) * 0.56f - 1.0f, 62, 66, 74, 0.96f);  // a dark grey dot
                        badge.draw_fine(c, bx, by, L"?", 3, 255, 232, 150);
                    }
                }
                if (k.state == 3) {  // completed: the game's tick at its lower right
                    const int tpx = std::max(8, ipx * 9 / 20);
                    if (const uint8_t* tick = icons.sized(kIconCompleted, tpx))
                        c.picture(tick, tpx, sx + static_cast<float>(ipx) * 0.30f, sy + static_cast<float>(ipx) * 0.28f, 1.0f);
                }
                if (labels && (!k.name.empty() || st.label[0])) {
                    const std::wstring name = widen(k.name.empty() ? std::string(st.label) : k.name);
                    names.draw(c, static_cast<int>(sx) - names.width(name) / 2, static_cast<int>(sy) + ipx / 2 - 2, name, 240, 232, 210,
                              k.state < 2 ? 0.7f : 1.0f);
                }
                continue;
            }
            const float fr = st.r, fg = st.g, fb = st.b, mr = st.r2, mg = st.g2, mb = st.b2;
            const float dr = fr * 0.16f, dg = fg * 0.16f, db = fb * 0.16f;  // the outline: the fill, very dark
            switch (st.shape) {
            case kAltar:
                c.diamond(sx, sy, q + 1.5f, dr, dg, db, a);
                c.diamond(sx, sy, q, fr, fg, fb, a);
                c.triangle(sx, sy - q * 0.62f, sx - q * 0.36f, sy + q * 0.36f, sx + q * 0.36f, sy + q * 0.36f, mr, mg, mb, a);
                break;
            case kDrop: {
                const float rr = q * 0.46f, cy = sy + q * 0.18f;
                c.disc(sx, cy, rr + 1.3f, 16, 30, 52, a);
                c.triangle(sx, cy - rr * 2.3f - 1.6f, sx - rr - 1.0f, cy - rr * 0.3f, sx + rr + 1.0f, cy - rr * 0.3f, 16, 30, 52, a);
                c.disc(sx, cy, rr, fr, fg, fb, a);
                c.triangle(sx, cy - rr * 2.2f, sx - rr * 0.92f, cy - rr * 0.35f, sx + rr * 0.92f, cy - rr * 0.35f, fr, fg, fb, a);
                break;
            }
            case kDiamond:
                c.diamond(sx, sy, q + 1.4f, dr, dg, db, a);
                c.diamond(sx, sy, q, fr, fg, fb, a);
                c.disc(sx, sy, q * 0.28f, mr, mg, mb, a);
                break;
            case kSquare: {
                const float e = q * 0.78f;
                c.pill(sx - e - 1.4f, sy - e - 1.4f, sx + e + 1.4f, sy + e + 1.4f, dr, dg, db, a);
                c.triangle(sx - e, sy - e, sx - e, sy + e, sx + e, sy + e, fr, fg, fb, a);
                c.triangle(sx - e, sy - e, sx + e, sy + e, sx + e, sy - e, fr, fg, fb, a);
                c.disc(sx, sy, q * 0.30f, mr, mg, mb, a);
                break;
            }
            case kDisc:
                c.disc(sx, sy, q + 1.4f, dr, dg, db, a);
                c.disc(sx, sy, q, fr, fg, fb, a);
                c.disc(sx, sy, q * 0.38f, mr, mg, mb, a);
                break;
            case kTriangle:
                c.triangle(sx, sy - q - 2.2f, sx - q - 2.0f, sy + q * 0.8f + 1.4f, sx + q + 2.0f, sy + q * 0.8f + 1.4f, dr, dg, db, a);
                c.triangle(sx, sy - q, sx - q, sy + q * 0.8f, sx + q, sy + q * 0.8f, fr, fg, fb, a);
                c.disc(sx, sy + q * 0.25f, q * 0.24f, mr, mg, mb, a);
                break;
            case kTower: {  // a tall block with a pointed top
                const float hw = q * 0.42f;
                c.triangle(sx, sy - q * 1.25f - 2.0f, sx - hw - 2.2f, sy - q * 0.3f, sx + hw + 2.2f, sy - q * 0.3f, dr, dg, db, a);
                c.triangle(sx - hw - 1.4f, sy - q * 0.45f, sx - hw - 1.4f, sy + q + 1.4f, sx + hw + 1.4f, sy + q + 1.4f, dr, dg, db, a);
                c.triangle(sx - hw - 1.4f, sy - q * 0.45f, sx + hw + 1.4f, sy + q + 1.4f, sx + hw + 1.4f, sy - q * 0.45f, dr, dg, db, a);
                c.triangle(sx, sy - q * 1.25f, sx - hw - 0.8f, sy - q * 0.4f, sx + hw + 0.8f, sy - q * 0.4f, fr, fg, fb, a);
                c.triangle(sx - hw, sy - q * 0.4f, sx - hw, sy + q, sx + hw, sy + q, fr, fg, fb, a);
                c.triangle(sx - hw, sy - q * 0.4f, sx + hw, sy + q, sx + hw, sy - q * 0.4f, fr, fg, fb, a);
                c.disc(sx, sy + q * 0.25f, q * 0.2f, mr, mg, mb, a);
                break;
            }
            case kHouse: {  // a box with a roof
                const float e = q * 0.66f;
                c.triangle(sx, sy - q - 2.2f, sx - q - 2.2f, sy - q * 0.1f + 1.0f, sx + q + 2.2f, sy - q * 0.1f + 1.0f, dr, dg, db, a);
                c.triangle(sx - e - 1.4f, sy - q * 0.2f, sx - e - 1.4f, sy + q * 0.8f + 1.4f, sx + e + 1.4f, sy + q * 0.8f + 1.4f, dr, dg, db, a);
                c.triangle(sx - e - 1.4f, sy - q * 0.2f, sx + e + 1.4f, sy + q * 0.8f + 1.4f, sx + e + 1.4f, sy - q * 0.2f, dr, dg, db, a);
                c.triangle(sx, sy - q, sx - q, sy - q * 0.1f, sx + q, sy - q * 0.1f, fr, fg, fb, a);
                c.triangle(sx - e, sy - q * 0.1f, sx - e, sy + q * 0.8f, sx + e, sy + q * 0.8f, fr, fg, fb, a);
                c.triangle(sx - e, sy - q * 0.1f, sx + e, sy + q * 0.8f, sx + e, sy - q * 0.1f, fr, fg, fb, a);
                c.disc(sx, sy + q * 0.4f, q * 0.22f, mr, mg, mb, a);
                break;
            }
            case kRing:
                c.disc(sx, sy, q + 1.4f, dr, dg, db, a);
                c.disc(sx, sy, q, fr, fg, fb, a);
                c.disc(sx, sy, q * 0.5f, mr, mg, mb, a);
                break;
            case kLabel:  // (0.15.617) the name alone, centred on the place, as the game's map writes it
                if (labels && !k.name.empty()) {
                    const std::wstring name = widen(k.name);
                    names.draw(c, static_cast<int>(sx) - names.width(name) / 2, static_cast<int>(sy) - name_px / 2, name, fr, fg, fb, a);
                }
                continue;
            }
            if (labels && (!k.name.empty() || st.label[0])) {
                const std::wstring name = widen(k.name.empty() ? std::string(st.label) : k.name);
                names.draw(c, static_cast<int>(sx) - names.width(name) / 2, static_cast<int>(sy + q) + 1, name, 240, 232, 210, a);
            }
        }
    }
    // (0.15.618) the chests the player has been near: the game's chest icon on a gold or blue disc, an opened one faint
    {
        // (0.15.619, owner 09:37 "the circle icons on the mini map for the chests could be smaller") 0.65 of a marker's
        // icon size (was 0.9); the chest icon fills more of its disc (0.95, was 0.8)
        // (0.15.620, owner 10:13 "the map markers on the mini map for treasure chests are still too big") 0.45
        const int cpx = std::max(6, static_cast<int>(icon_px * 0.45f + 0.5f));
        for (const ChestMark& k : ov.chests) {
            if (!place(k.x, k.z, icon_px * 0.45f, false, sx, sy, outside) || outside) continue;
            const float a = k.opened ? 0.4f : 1.0f;
            const float rr = static_cast<float>(cpx) * 0.5f;
            c.disc(sx, sy, rr + 1.4f, 14, 12, 10, 0.9f * a);
            if (k.gold) c.disc(sx, sy, rr, 214, 160, 40, a);
            else c.disc(sx, sy, rr, 52, 112, 214, a);
            if (const uint8_t* pic = icons.sized(kIconChest, static_cast<int>(cpx * 0.95f))) c.picture(pic, static_cast<int>(cpx * 0.95f), sx, sy, a);
        }
    }
    for (const Ping& k : ov.pings) {  // a ping: bright green, with two rings that keep growing, for eight seconds
        const float age = static_cast<float>(ov.now - k.at) / 1000.0f;
        if (age > 8.0f || !place(k.x, k.z, u, true, sx, sy, outside)) continue;
        const float fade = std::min(1.0f, (8.0f - age) / 1.0f);
        for (int ring = 0; ring < 2; ++ring) {
            const float t = age * 0.9f + static_cast<float>(ring) * 0.5f, beat = t - std::floor(t);
            c.disc(sx, sy, u * (0.7f + 2.4f * beat) + 1.0f, 6, 40, 14, fade * (1.0f - beat) * 0.8f, 5.0f);
            c.disc(sx, sy, u * (0.7f + 2.4f * beat), 70, 255, 110, fade * (1.0f - beat), 3.0f);
        }
        const int ppx = static_cast<int>(icon_px + 0.5f);
        if (const uint8_t* pic = icons.sized(kIconPing, ppx)) {  // the game's own ping icon in the middle
            c.picture(pic, ppx, sx, sy, fade);
        } else {
            c.disc(sx, sy, u * 0.62f + 1.6f, 6, 40, 14, fade);
            c.disc(sx, sy, u * 0.62f, 70, 255, 110, fade);
            c.disc(sx, sy, u * 0.24f, 226, 255, 232, fade);
        }
    }
    if (ov.waypoint && place(ov.wx, ov.wz, u, true, sx, sy, outside)) {  // the waypoint: a light blue ring with a dot
        const int wpx = static_cast<int>(icon_px + 0.5f);
        if (const uint8_t* pic = icons.sized(kIconWaypoint, wpx)) {  // the game's own waypoint icon
            c.picture(pic, wpx, sx, sy, 1.0f);
        } else {
            c.disc(sx, sy, u * 0.86f + 1.4f, 10, 30, 44, 1.0f);
            c.disc(sx, sy, u * 0.86f, 120, 226, 255, 1.0f);
            c.disc(sx, sy, u * 0.52f, 10, 30, 44, 1.0f);
            c.disc(sx, sy, u * 0.26f, 232, 250, 255, 1.0f);
        }
    }
    // (0.15.278, owner 2026-11-18) companions: a small dot in the owner's player colour, smaller than a player's mark,
    // with a dark outline; at the edge when far away. Under the players, so a player is never hidden. (0.15.279, owner)
    // the companion's own name above it, in the owner's colour, like a player's name.
    // (0.15.612) the monsters: small red dots with a dark outline, only those on the dial (none at the edge), under the
    // companions and players
    for (const Other& k : ov.enemies) {
        if (!place(k.x, k.z, u, false, sx, sy, outside) || outside) continue;
        c.disc(sx, sy, u * 0.24f + 1.2f, 30, 8, 8, 0.9f);
        c.disc(sx, sy, u * 0.24f, 226, 44, 44, 1.0f);
    }
    for (const Other& k : ov.companions) {
        if (!place(k.x, k.z, u, true, sx, sy, outside)) continue;
        const PlayerStyle st = player_style(k.name);
        c.disc(sx, sy, u * 0.32f + 1.4f, 16, 18, 24, 1.0f);
        if (k.name.empty()) c.disc(sx, sy, u * 0.32f, 246, 246, 250, 1.0f);
        else c.disc(sx, sy, u * 0.32f, st.r, st.g, st.b, 1.0f);
        if (!outside && !k.label.empty() && names.ready(nullptr, name_px)) {
            const std::wstring label = widen(k.label);
            const uint8_t lr = k.name.empty() ? 246 : st.r, lg = k.name.empty() ? 246 : st.g, lb = k.name.empty() ? 250 : st.b;
            names.draw(c, static_cast<int>(sx) - names.width(label) / 2, static_cast<int>(sy - u * 0.32f) - names.font_px - 3, label, lr, lg, lb);
        }
    }
    for (const Other& k : ov.players) {  // other players: their symbol and colour (as in the party window), at the edge when
                                         // far away, and the name; a white dot for a player whose name is not known
        if (!place(k.x, k.z, u, true, sx, sy, outside)) continue;
        if (k.name.empty()) {
            c.disc(sx, sy, u * 0.5f + 1.5f, 20, 22, 28, 1.0f);
            c.disc(sx, sy, u * 0.5f, 246, 246, 250, 1.0f);
            continue;
        }
        const PlayerStyle st = player_style(k.name);
        const bool tracked = !g_tracked.empty() && k.name == g_tracked, down = g_down.count(k.name) > 0;
        if (tracked) c.disc(sx, sy, u * 1.15f + 4.5f, 255, 214, 90, 0.95f);  // followed (party window): a gold ring
        if (down) c.disc(sx, sy, u * 1.15f + 2.0f, 235, 40, 40, 1.0f);       // health 0: a red ring
        draw_player_mark(c, sx, sy, u * 1.15f, st);
        if ((!outside || tracked) && names.ready(nullptr, name_px)) {
            const std::wstring name = widen(k.name);
            names.draw(c, static_cast<int>(sx) - names.width(name) / 2, static_cast<int>(sy - u * 0.6f) - names.font_px - 4, name, st.r, st.g, st.b);
        }
    }

    const float m = sym_n * 0.055f;  // size of the marks
    const float nm = sym_n * 0.055f;                  // north's: narrower and shorter than it was, and a purer red
    // the four marks at the edge (windowed: at the middle of each side of the rectangle)
    const float top = gm.rect ? 2.0f : midy - R + rim;
    c.triangle(mid, top + nm * 1.5f, mid - nm * 0.62f, top + 1.0f, mid + nm * 0.62f, top + 1.0f, 238, 24, 24, 1.0f);  // north
    const float t = std::max(1.5f, m * 0.28f), len = m * 1.1f;
    const float ex = gm.rect ? mid - 3.0f : R - rim - 1.0f, ey = gm.rect ? midy - 3.0f : R - rim - 1.0f;
    c.triangle(mid + ex, midy - t, mid + ex, midy + t, mid + ex - len, midy, 222, 214, 190, 0.9f);  // east
    c.triangle(mid - ex, midy - t, mid - ex, midy + t, mid - ex + len, midy, 222, 214, 190, 0.9f);  // west
    c.triangle(mid - t, midy + ey, mid + t, midy + ey, mid, midy + ey - len, 222, 214, 190, 0.9f);  // south

    // the player's arrow, like the one on the game's map: an orange-red arrowhead with a notch, a smaller piece
    // behind it, and a dark outline
    const float L = sym_n * 0.062f, W = L * 0.70f;  // like the other symbols: no bigger than on the Large dial
    const float cs = std::cos(heading), sn = std::sin(heading);
    float ax = mid, ay = midy;  // (0.15.629) where the player is on the map: the middle, or (panned) his place, at the edge when off it
    if (me_x != x_east || me_z != z_north) {
        bool off;
        place(me_x, me_z, L * 1.2f, true, ax, ay, off);
    }
    auto turn = [&](float px_, float py_, float& ox, float& oy) {
        ox = ax + px_ * cs - py_ * sn;
        oy = ay + px_ * sn + py_ * cs;
    };
    // a shape of four corners: tip, left, notch, right (notch between the back corners), as two triangles
    auto quad = [&](float tx_, float ty_, float lx_, float ly_, float nx_, float ny_, float rx_, float ry_, float r, float g,
                    float b, float r2, float g2, float b2) {
        float tx, ty, lx, ly, nx, ny, rx, ry;
        turn(tx_, ty_, tx, ty);
        turn(lx_, ly_, lx, ly);
        turn(nx_, ny_, nx, ny);
        turn(rx_, ry_, rx, ry);
        c.triangle(tx, ty, lx, ly, nx, ny, r, g, b, 1.0f);
        c.triangle(tx, ty, nx, ny, rx, ry, r2, g2, b2, 1.0f);
    };
    const float o = 1.6f;  // the outline's width in pixels
    // outlines first (dark teal), then the two pieces
    quad(0, -L - o * 1.6f, -W - o * 1.3f, L * 0.62f + o, 0, L * 0.20f + o, W + o * 1.3f, L * 0.62f + o, 30, 52, 54, 30, 52, 54);
    quad(0, L * 0.30f - o, -W * 0.62f - o, L + o * 0.9f, 0, L * 0.80f + o, W * 0.62f + o, L + o * 0.9f, 30, 52, 54, 30, 52, 54);
    quad(0, -L, -W, L * 0.62f, 0, L * 0.20f, W, L * 0.62f, 240, 98, 64, 222, 82, 54);
    quad(0, L * 0.42f, -W * 0.55f, L * 0.95f, 0, L * 0.78f, W * 0.55f, L * 0.95f, 240, 98, 64, 222, 82, 54);

    if (s.move && !gm.rect) {  // the pointer is out: it can be dragged (and its markers clicked); windowed: its frame is lit
        if (s.square) {
            const float t2 = std::max(3.0f, rim), a0 = mid - R - 1.0f, a1 = mid + R + 1.0f;
            for (int yy = static_cast<int>(a0); yy < static_cast<int>(a1); ++yy)
                for (int xx = static_cast<int>(a0); xx < static_cast<int>(a1); ++xx) {
                    const float ex = std::min(xx - a0, a1 - 1 - xx), ey = std::min(yy - a0, a1 - 1 - yy);
                    if (std::min(ex, ey) < t2) c.blend(xx, yy, 110, 226, 255, 0.95f);
                }
        } else {
            c.disc(mid, mid, R + 1.0f, 110, 226, 255, 0.95f, std::max(3.0f, rim));
        }
    }

    // ---- under the dial: one line with the clock and, at its end, how high the player is ----
    const bool show_clock = s.clock && ov.time_of_day >= 0;
    if ((show_clock || s.altitude) && c.h > nh + c.oy && text.ready(nullptr, letter_px(s, nsym))) {
        // Always in the usual letters. The line may reach past the dial on both sides (the picture is wider than the
        // dial for that); only when even that is not enough is the shorter wording used.
        const int alt_m = static_cast<int>(std::lround(g_y.load()));
        const int total = show_clock ? static_cast<int>(ov.time_of_day * 60.0f + 0.5f) % (24 * 60) : 0;
        const int left = ov.minutes_left >= 0 ? static_cast<int>(std::ceil(ov.minutes_left)) : -1;
        TextPainter* tp = &text;
        std::wstring t;
        float icon = 0.0f, lead = 0.0f;
        for (int form = 0; form < 2; ++form) {
            wchar_t part[96];
            t.clear();
            if (show_clock) {
                if (left >= 0 && form == 0) {
                    swprintf(part, 96, L"%02d:%02d   %ls in %d min", total / 60, total % 60, ov.is_day ? L"Night" : L"Day", left);
                } else if (left >= 0) {
                    swprintf(part, 96, L"%02d:%02d  %ls in %dm", total / 60, total % 60, ov.is_day ? L"Night" : L"Day", left);
                } else {
                    swprintf(part, 96, L"%02d:%02d", total / 60, total % 60);
                }
                t = part;
            }
            if (s.altitude) {
                swprintf(part, 96, form == 0 ? L"%lsAlt %d m" : L"%lsAlt %dm", !show_clock ? L"" : form == 0 ? L"   " : L"  ", alt_m);
                t += part;
            }
            icon = show_clock ? static_cast<float>(text.font_px) * 0.42f : 0.0f;
            lead = show_clock ? icon * 2.0f + 8.0f : 0.0f;  // room for the sun or the moon
            const float room = static_cast<float>(c.w) - 24.0f - lead;
            if (static_cast<float>(text.width(t)) <= room) break;
        }
        const int tw = tp->width(t), th = text.font_px + text.font_px / 3;  // the pill keeps the line's usual height
        const float full = static_cast<float>(tw) + lead;
        const float x0 = mid - full * 0.5f, y0 = static_cast<float>(nh) + 3.0f;
        c.pill(x0 - 10.0f, y0, x0 + full + 10.0f, y0 + static_cast<float>(th) + 4.0f, 14, 17, 22, 0.72f);
        if (show_clock) {
            const float ix = x0 + icon, iy = y0 + (static_cast<float>(th) + 4.0f) * 0.5f;
            if (ov.is_day) {
                c.disc(ix, iy, icon, 255, 208, 84, 1.0f);  // the sun
            } else {
                c.disc(ix, iy, icon, 206, 216, 240, 1.0f);  // the moon: a disc with a bite out of it
                c.disc(ix + icon * 0.45f, iy - icon * 0.2f, icon * 0.86f, 14, 17, 22, 1.0f);
            }
        }
        tp->draw(c, static_cast<int>(x0 + lead), static_cast<int>(y0) + 1 + (text.font_px - tp->font_px) / 2, t, 236, 228, 206);
    }

    // ---- under that: where the player is, on one line (0.15.101, owner): "Blackmire / Flame Altar" ----
    if (s.where && text.ready(nullptr, letter_px(s, nsym)) && (!ov.region.empty() || !ov.place.empty())) {
        const int line = text.font_px * 4 / 3 + 8;
        const float y0 = static_cast<float>(nh) + 3.0f + ((s.clock || s.altitude) ? static_cast<float>(line) : 0.0f);
        std::wstring region = widen(ov.region), place = widen(ov.place);
        const std::wstring sep = (!region.empty() && !place.empty()) ? L" / " : L"";
        const int room = c.w - 24;  // the line may reach past the dial (the picture is wider for that)
        auto shorten = [&](std::wstring& t) {
            t.resize(t.size() - 2);
            t.back() = L'\u2026';
        };
        while (text.width(region + sep + place) > room) {  // too long: the place first, then the region
            if (place.size() > 4) shorten(place);
            else if (region.size() > 4) shorten(region);
            else break;
        }
        const int wr = text.width(region), ws = text.width(sep), wp = text.width(place), tw = wr + ws + wp;
        const int th = text.font_px + text.font_px / 3;
        const float x0 = mid - static_cast<float>(tw) * 0.5f;
        c.pill(x0 - 10.0f, y0, x0 + static_cast<float>(tw) + 10.0f, y0 + static_cast<float>(th) + 4.0f, 14, 17, 22, 0.72f);
        if (!region.empty()) text.draw(c, static_cast<int>(x0), static_cast<int>(y0) + 1, region, 250, 206, 110);
        if (!sep.empty()) text.draw(c, static_cast<int>(x0) + wr, static_cast<int>(y0) + 1, sep, 170, 170, 180);
        if (!place.empty()) text.draw(c, static_cast<int>(x0) + wr + ws, static_cast<int>(y0) + 1, place, 236, 228, 206);
    }
}

// ---- the overlay window ----

HWND g_overlay = nullptr;

struct FindGame {
    DWORD pid;
    HWND best;
    long long best_area;
};

// EnumWindows callback: the game's main window (visible, not owned, of the game's process, the biggest).
BOOL CALLBACK find_game_window(HWND h, LPARAM lp) {
    auto* f = reinterpret_cast<FindGame*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != f->pid || h == g_overlay || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    RECT r{};
    if (!GetClientRect(h, &r)) return TRUE;
    const long long area = static_cast<long long>(r.right - r.left) * (r.bottom - r.top);
    if (area > f->best_area) {
        f->best_area = area;
        f->best = h;
    }
    return TRUE;
}

// The game's main window: the largest visible top-level window of this process.
HWND game_window() {
    FindGame f{GetCurrentProcessId(), nullptr, 0};
    EnumWindows(find_game_window, reinterpret_cast<LPARAM>(&f));
    return f.best_area >= 200 * 200 ? f.best : nullptr;
}

// ==== FlameKit's UI framework ====
// One overlay window over the game's picture shows all of FlameKit's UI. Each piece (the minimap, the Auto Junk List
// window, the lines in the lower left corner) is a Layer: it draws into its own picture (a Canvas) and says where that
// goes, in the game window's client coordinates. The Compositor puts the visible layers into one picture the size of
// the game window's client area (the surface: premultiplied BGRA, top row first, plain memory), and the Presenter
// shows the part of it that changed. Today's presenter is a layered window kept in front of the game; a presenter that
// draws the same surface inside the game's own frame (Vulkan) can take its place without the layers changing. Input
// goes the other way: the presenter hands mouse and keys to the layers (Compositor::mouse / key).
// Everything here runs on one thread (ui_thread), so the layers need no locks of their own.

struct Frame {  // what a layer gets to know about this moment
    uint64_t now = 0;
    HWND game = nullptr;
    int gw = 0, gh = 0;      // the game window's client size
    POINT origin{};          // its client area's top left corner on the screen
    bool game_front = false; // the game's own window is the foreground window
    bool ours_front = false; // a window of the game's process is the foreground window (the game, or FlameKit's overlay)
    bool in_world = false;   // a world runs (the player's position came within the last 1.5 s)
    bool in_menu = false;    // one of the game's menus is open (bag, map, skills, ...): the game shows its own pointer
};

// Build mode (0.15.59, owner: declutter the screen while building): the Lua part writes "build 1" into ui_hud.dat while
// the player builds and ui_hide_build is on (HudLayer reads it, hidden or not). Every layer is then hidden unless it
// says otherwise (Layer::stays_in_build). Owner, 0.15.61: ALL of FlameKit's UI on screen hides in build mode, the lower
// left lines too; only FlameKit's window (F4, opened on purpose) stays, and a future build mode feature may opt out.
std::atomic<bool> g_build_hide{false};
// (0.15.281, owner 2026-11-18: "a lot of the UI elements don't disappear during zoning ... It just looks goofy") a fast
// travel's animation and loading screen: the server's FlameKit tells the game (features/travel_hide.lua), the Lua part
// writes "travel 1" into ui_hud.dat, and ALL of FlameKit's UI hides (FlameKit's window too). (0.15.283, owner 14:39,
// Rule 0n: no fallbacks) the minimap's own old TeleportCount rule (hidden until the player moved) is removed: this is
// the only fast travel hide.
std::atomic<bool> g_travel_hide{false};

struct Layer {
    virtual ~Layer() = default;
    virtual const char* name() const = 0;
    virtual bool stays_in_build() const { return false; }  // true: shown in build mode too (see g_build_hide)
    virtual bool ignores_hides() const { return false; }   // (the load screen) shown even while FlameKit's UI hides
    bool shown() const {  // what is on screen now
        return visible && (ignores_hides() || (!(g_build_hide.load() && !stays_in_build()) && !g_travel_hide.load()));
    }
    // Brings the layer up to date: visible, rect (where, in the game window's client coordinates; its size is the
    // canvas's) and the picture. Sets changed when the picture changed.
    virtual void update(const Frame& f) = 0;
    virtual bool wants_mouse() const { return false; }  // takes clicks on its own pixels now
    virtual bool wants_keys() const { return false; }   // takes the keyboard: the overlay becomes the front window
    virtual void mouse(UINT msg, int x, int y) {}       // x, y: in the layer's own picture
    virtual void mouse_left() {}
    virtual void wheel(int delta, int x, int y) {}      // the mouse wheel over the layer (delta: WHEEL_DELTA a notch)
    virtual void key(WPARAM vk) {}
    virtual void chr(WPARAM ch) {}                      // (0.15.309) a typed character (WM_CHAR), for text boxes
    virtual void lost_front() {}                        // another window took the front while the layer had the keys

    bool visible = false;
    bool changed = true;
    uint32_t opacity = 255;  // (0.15.611) the whole layer's opacity when it is put on the screen (255: as drawn)
    RECT rect{};
    Canvas canvas;
    std::vector<uint32_t> pixels;
    // Gives the layer's canvas the size w x h (cleared).
    void resize(int w, int h) {
        if (canvas.w == w && canvas.h == h && canvas.px) return;
        pixels.assign(static_cast<size_t>(w) * h, 0u);
        canvas.w = w;
        canvas.h = h;
        canvas.px = pixels.data();
        changed = true;
    }
    // Moves the layer to x, y on the screen (marked changed when it moved).
    void place(int x, int y) {
        const RECT r{x, y, x + canvas.w, y + canvas.h};
        if (!EqualRect(&r, &rect)) {
            rect = r;
            changed = true;
        }
    }
};

HDC g_screen = nullptr;  // the screen's DC, for the text painters (UI thread)
std::wstring g_flamekit_dir;  // ...\emf\mods\flamekit\ (ends with a backslash)
std::wstring g_game_dir;      // the game's folder (ends with a backslash)
std::wstring g_emf_version;   // (0.15.455) the EMF this game runs (emf\emf_core.dll's FileVersion at the start), for the About tab

// The folder of the running exe (the game's folder), with a trailing backslash.
std::wstring game_dir_of_process() {
    wchar_t exe[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir(exe, n);
    return dir.substr(0, dir.find_last_of(L"\\/") + 1);
}

std::string window_info(HWND h) {
    // For the log: a window of the game's process with its class and title; any other program's window only by its
    // program's file name and window class, never its title (another program's titles can hold private things).
    if (!h) return "(none)";
    wchar_t cls[96] = L"";
    GetClassNameW(h, cls, 96);
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    char out[400];
    if (pid == GetCurrentProcessId()) {
        wchar_t title[96] = L"";
        GetWindowTextW(h, title, 96);
        snprintf(out, sizeof out, "%p class '%ls' title '%ls' (the game's process)", static_cast<void*>(h), cls, title);
        return out;
    }
    wchar_t program[MAX_PATH] = L"?";
    if (HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        DWORD n = MAX_PATH;
        wchar_t full[MAX_PATH];
        if (QueryFullProcessImageNameW(proc, 0, full, &n)) {
            const wchar_t* slash = wcsrchr(full, L'\\');
            wcsncpy_s(program, slash ? slash + 1 : full, _TRUNCATE);
        }
        CloseHandle(proc);
    }
    snprintf(out, sizeof out, "%p program %ls, class '%ls'", static_cast<void*>(h), program, cls);
    return out;
}

// ---- the minimap layer ----
// Moving it with the mouse: only while the "move" setting is on.
bool g_pointer_mode = false;  // the pointer is out: FlameKit's window is open or Right Alt is held (UI thread)
bool g_pointer_hold = false;  // Right Alt is held while the game's process is in front (UI thread)
// (0.15.112) FlameKit's window (F4), the update window or the About window is open: the pointer is out and the backdrop
// covers the game. The one list of them is in ui_thread_body (set once a round, before the layers' update).
bool g_ui_modal = false;

// (0.15.618) the minimap's icons once loaded (the 3D overlay draws the game's chest icon from them); the overlay thread
Icons* g_map_icons = nullptr;

// (0.15.618) the chests the player has been near, from chests.dat (FlameKit's Lua writes it), read every 2 s
struct ChestFile {
    std::wstring path;
    std::string said;
    uint64_t looked = 0;
    std::vector<ChestMark> list;
    void read(uint64_t now) {
        if (now - looked < 2000) return;
        looked = now;
        if (path.empty()) path = g_flamekit_dir + L"chests.dat";
        FILE* f = _wfsopen(path.c_str(), L"rb", _SH_DENYNO);
        if (!f) {
            list.clear();
            return;
        }
        std::string text;
        char buf[16384];
        size_t got;
        while ((got = fread(buf, 1, sizeof buf, f)) > 0 && text.size() < (4u << 20)) text.append(buf, got);
        fclose(f);
        if (text == said) return;
        said = text;
        list.clear();
        size_t at = 0;
        while (at < text.size()) {
            size_t eol = text.find('\n', at);
            if (eol == std::string::npos) eol = text.size();
            const std::string line = text.substr(at, eol - at);
            at = eol + 1;
            ChestMark m;
            char kind = 0;
            int opened = 0;
            if (std::sscanf(line.c_str(), "%f %f %f %c %d", &m.x, &m.y, &m.z, &kind, &opened) == 5 && (kind == 'g' || kind == 'b')) {
                m.gold = kind == 'g';
                m.opened = opened != 0;
                list.push_back(m);
            }
        }
    }
};

// A click for the Lua part, through FlameKit's window's ui_actions.txt (set when the window exists; 0.15.75, for the
// minimap's waypoint clicks).
std::function<void(const std::string&, const std::string&)> g_act;

// The places and sizes of FlameKit's windows (ui_layout.txt; the format: at the pinned windows below). Here, before
// the minimap, which keeps its windowed place in it too (0.15.628).
struct LayoutEntry {
    int x = -1, y = -1, w = 0;
    bool collapsed = false, hidden = false;
    int h = 0;  // the height the player gave it (0: as tall as its content); a pinned window is at most this tall
};
struct Layout {
    std::unordered_map<std::string, LayoutEntry> entries;
    bool loaded = false;
    // Reads the windows' places and sizes from ui_layout.txt.
    void load() {
        loaded = true;
        if (FILE* fp = _wfsopen((g_flamekit_dir + L"ui_layout.txt").c_str(), L"rb", _SH_DENYNO)) {
            char line[256], id[64];
            while (fgets(line, sizeof line, fp)) {
                int x, y, w, c, hid, h = 0;  // the height came in 0.15.28: older lines have 6 fields
                if (sscanf_s(line, "%63s %d %d %d %d %d %d", id, static_cast<unsigned>(sizeof id), &x, &y, &w, &c, &hid, &h) >= 6)
                    entries[id] = {x, y, w, c != 0, hid != 0, h};
            }
            fclose(fp);
        }
        FK_LOG(fklog::kInfo, "pinned: layout read: %d window(s)", static_cast<int>(entries.size()));
    }
    // Writes the windows' places and sizes to ui_layout.txt.
    void save() {
        std::string text;
        for (const auto& [id, e] : entries) {
            char line[160];
            snprintf(line, sizeof line, "%s %d %d %d %d %d %d\n", id.c_str(), e.x, e.y, e.w, e.collapsed ? 1 : 0, e.hidden ? 1 : 0, e.h);
            text += line;
        }
        const std::wstring file = g_flamekit_dir + L"ui_layout.txt", tmp = file + L".tmp";
        bool ok = false;
        if (FILE* fp = _wfsopen(tmp.c_str(), L"wb", _SH_DENYNO)) {
            ok = fwrite(text.data(), 1, text.size(), fp) == text.size();
            ok = fclose(fp) == 0 && ok;
        }
        ok = ok && MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (!ok) FK_LOG(fklog::kError, "pinned: ui_layout.txt could not be written (error %lu)", GetLastError());
    }
    // The layout entry of window `id` (read from the file the first time).
    LayoutEntry& get(const std::string& id) {
        if (!loaded) load();
        return entries[id];
    }
};
Layout g_layout;

struct MinimapLayer : Layer {
    const char* name() const override { return "minimap"; }
    TextPainter text;
    Icons icons;
    ChestFile chests;  // (0.15.618)
    MapData map;
    bool loaded = false;
    uint64_t drawn_at = 0, said_at = 0;
    bool said_shown = false;
    bool dragging = false, has_drag = false, dropped = false;
    POINT grab{}, drag_pos{};  // where in the picture it was grabbed; the picture's top left corner (client coordinates)
    int pad = 0, dial_w = 0, dial_h = 0;
    // (0.15.75, owner) A click on a map marker with the pointer out sets the waypoint there; on the marker that is the
    // waypoint already, it clears it. What the last picture showed, to find the marker under the pointer.
    std::vector<Marker> last_markers;
    float last_x = 0, last_z = 0, last_range = 1;
    bool last_square = false;
    POINT down_at{};
    bool pressed = false;
    int hover_x = -1, hover_y = -1;  // the pointer over the dial (picture coordinates), for the marker's name (0.15.77)
    // where the map is in the picture and its size (round and square: the dial at `pad` across; windowed: under the
    // title bar), for the clicks and the hover names
    int map_ox = 0, map_oy = 0, map_w = 0, map_h = 0;
    // ---- (0.15.628) windowed (map_shape "window"): a title bar with full screen and hide buttons, moved by the title
    // bar and sized at the lower right corner while the pointer is out, like the pinned windows; its place and size in
    // ui_layout.txt as "minimap" (x, y, width, height); full screen: the setting map_full
    static constexpr int kHead = 28, kGrip = 14, kMinW = 240, kMinH = 220, kDefW = 420, kDefH = 470;
    bool last_window = false, last_full = false;
    enum WinDrag { kNoDrag, kWinMove, kWinSize } wdrag = kNoDrag;
    POINT wgrab{};
    RECT full_r{}, hide_r{};
    uint64_t title_down_at = 0;  // the last press on the title bar: a second within the double-click time = full screen
    // (0.15.629, owner 13:28 "anyway I can click and drag the mouse to move around the piece of the map I am looking
    // at?") the windowed map is panned by dragging it: it then shows view_x, view_z (metres) in its middle instead of the
    // player, until the title bar's Center button
    bool panned = false, panning = false;
    float view_x = 0, view_z = 0, pan_x0 = 0, pan_z0 = 0;
    RECT center_r{}, solid_r{};
    bool last_solid = false;
    TextPainter title_text;
    bool title_fonts = false;
    // timing, for the log at full
    uint64_t draws = 0, draw_us = 0, draw_max_us = 0, timing_at = 0;

    // Reads the map, the marker icons and the place names from the game's data files (once, on the UI thread).
    void load() {
        loaded = true;
        const uint64_t began = GetTickCount64();
        map.open(g_game_dir);
        icons.load(g_game_dir);
        g_map_icons = &icons;  // (0.15.618) the 3D overlay's chest icon comes from here
        FK_LOG(fklog::kInfo, "minimap: icons: %d of %d of the game's marker icons found in its data files", icons.found, kIconCount);
        std::string loca_note;
        g_loca.load(g_game_dir, loca_note);
        FK_LOG(fklog::kInfo, "minimap: names: %s: %s (%u texts)", g_loca.ready.load() ? "the game's place names are used" : "no place names",
               loca_note.c_str(), g_loca.rows);
        FK_LOG(fklog::kInfo, "minimap: map: %s: %s (%llu ms)", map.ok ? "read from the game's data files" : "no map, plain dial",
               map.note.c_str(), GetTickCount64() - began);
    }

    void update(const Frame& f) override {
        if (!loaded) load();
        Settings s = settings();
        // (0.15.611, owner 2026-12-04 20:41 "can you also make the mini map 50% transparent and add an option for this in
        // the mini map settings tab?") the whole minimap (its dial, markers and names) at map_opacity %
        const uint32_t op = s.solid ? 255u : static_cast<uint32_t>(s.map_opacity * 255 / 100);  // (0.15.629) or solid
        if (op != opacity) {
            opacity = op;
            changed = true;
        }
        // While the pointer is out (FlameKit's window open, or the pointer key held) the minimap can be dragged, like the
        // pinned windows; let go, its place is kept (map_x, map_y). "Reset place" in the Windows tab undoes it (0.15.139).
        s.move = g_pointer_mode;
        if (!g_pointer_mode && dragging) {
            dragging = false;
            dropped = true;
        }
        // (0.15.111) the one menu check of all of FlameKit's windows (Frame::in_menu, ui_thread): it keeps the menu while
        // another program is in front and leaves the game's chat out. The minimap had its own copy of the check before,
        // so it came up over the bag when the game lost the front.
        const bool in_menu = s.hide_menus && f.in_menu;
        const bool want = s.show && f.in_world && !in_menu && f.game && f.gw > 0;
        if (want != visible) {
            visible = want;
            changed = true;
            FK_LOG(fklog::kDebug, "minimap: %s (show %d, world %d, menu %d)", want ? "shown" : "hidden", s.show,
                   f.in_world, in_menu);
        }
        if (!visible) return;
        // about 30 pictures a second; (0.15.630) about 60 while the windowed map is panned or the window moved or sized
        if (f.now - drawn_at < ((panning || wdrag != kNoDrag) ? 15u : 33u) && !dragging) return;
        drawn_at = f.now;

        // (0.15.628) windowed: the window's place and size (or the whole game window), the map under the title bar
        int win_x = 0, win_y = 0;
        if (s.window) {
            if (wdrag != kNoDrag && (!g_pointer_mode || s.full)) end_window_drag();  // the pointer put away mid-drag: kept there
            if (!g_pointer_mode) pressed = panning = false;  // (0.15.629) a pan ends where it was when the pointer goes away
            window_rect(f, s, win_x, win_y, dial_w, dial_h);
            const int line = letter_px(s, std::min(dial_w, dial_h)) * 4 / 3 + 8;  // one line of text under the map
            const int info = ((s.clock || s.altitude) ? line : 0) + (s.where ? line : 0);
            pad = 0;
            map_ox = 1;
            map_oy = kHead;
            map_w = dial_w - 2;
            map_h = std::max(40, dial_h - kHead - info - 6);
            resize(dial_w, dial_h);
            canvas.dial = map_w;
            canvas.dial_h = map_h;
            canvas.ox = map_ox;
            canvas.oy = map_oy;
        } else {
            const int line = letter_px(s, s.size) * 4 / 3 + 8;  // one line of text under the dial
            dial_w = s.size;
            dial_h = s.size + 4 + ((s.clock || s.altitude) ? line : 0) + (s.where ? line : 0);
            pad = (s.clock || s.altitude) ? s.size / 4 : 0;  // room on each side for the clock's line
            map_ox = pad;
            map_oy = 0;
            map_w = map_h = dial_w;
            resize(dial_w + 2 * pad, dial_h);
            canvas.dial = dial_w;
            canvas.dial_h = 0;
            canvas.ox = pad;
            canvas.oy = 0;
        }
        Overlay over;
        over.now = f.now;
        {
            std::lock_guard<std::mutex> l(g_shared.lock);
            auto& pings = g_shared.pings;
            pings.erase(std::remove_if(pings.begin(), pings.end(), [&](const Ping& p) { return f.now - p.at > 8000; }), pings.end());
            over.markers = g_shared.markers;
            over.players = g_shared.players;
            over.companions = g_shared.companions;
            over.enemies = g_shared.enemies;
            over.pings = pings;
            over.waypoint = g_shared.waypoint;
            over.wx = g_shared.wx;
            over.wz = g_shared.wz;
            over.time_of_day = g_shared.time_of_day;
            over.is_day = g_shared.is_day;
            over.minutes_left = g_shared.minutes_left;
            over.region = g_shared.region;
            over.place = g_shared.place;
        }
        chests.read(f.now);  // (0.15.618) the chests the player has been near, by the Minimap tab's two filters
        for (const ChestMark& k : chests.list)
            if (k.gold ? s.chests_gold : s.chests_blue) over.chests.push_back(k);
        LARGE_INTEGER t0, t1, freq;
        QueryPerformanceCounter(&t0);
        const int sized_by = s.window ? std::min(map_w, map_h) : s.size;  // letters and the range grow with the map
        text.ready(g_screen, letter_px(s, sized_by));
        const float more = s.big_text ? 1.0f : std::max(1.0f, static_cast<float>(sized_by) / 300.0f);
        last_x = g_x.load();
        last_z = g_z.load();
        last_range = kRanges[s.zoom] * more;
        last_square = s.square;
        last_window = s.window;
        last_full = s.full;
        last_solid = s.solid;
        last_markers = over.markers;
        const float me_x = g_x.load(), me_z = g_z.load();
        if (!s.window) panned = false;  // (0.15.629) panning is the windowed minimap's only
        if (panned) {
            last_x = view_x;
            last_z = view_z;
        }
        draw_dial(canvas, map, last_x, last_z, me_x, me_z, last_range, g_heading.load(), over, s, text, icons);
        if (s.window) draw_window_frame(s);
        draw_hover_name();
        draw_cursor_place();
        QueryPerformanceCounter(&t1);
        QueryPerformanceFrequency(&freq);
        const uint64_t us = static_cast<uint64_t>((t1.QuadPart - t0.QuadPart) * 1000000 / freq.QuadPart);
        ++draws;
        draw_us += us;
        draw_max_us = std::max(draw_max_us, us);
        if (f.now - timing_at >= 10000) {
            FK_LOG(fklog::kDebug, "minimap: %llu pictures in %.1f s, %.2f ms each on average, %.2f ms the longest; player at x %.0f z %.0f, "
                   "heading %.2f, %d marker(s), %d other player(s)%s", draws, (f.now - timing_at) / 1000.0, draws ? draw_us / 1000.0 / draws : 0.0,
                   draw_max_us / 1000.0, g_x.load(), g_z.load(), g_heading.load(), static_cast<int>(over.markers.size()),
                   static_cast<int>(over.players.size()),
                   s.window ? ("; ground " + std::to_string(g_ground.built) + " built, " + std::to_string(g_ground.strips) + " strip updates").c_str() : "");
            draws = draw_us = draw_max_us = 0;
            timing_at = f.now;
        }
        changed = true;

        if (s.window) {
            place(win_x, win_y);
            if (!said_shown) {
                said_shown = true;
                FK_LOG(fklog::kInfo, "minimap: first shown windowed at %d,%d, %dx%d%s (game %dx%d)", win_x, win_y, dial_w, dial_h,
                       s.full ? ", full screen" : "", f.gw, f.gh);
            }
            return;
        }
        // where: the lower right corner, 24 px in (0.15.101, owner: no Corner or distance settings), or where the player put
        // it, or where it is being dragged (the dial's corner, then the pad)
        constexpr int kMargin = 24;
        int x = f.gw - dial_w - kMargin, y = f.gh - dial_h - kMargin;
        const int free_x = std::max(1, f.gw - dial_w), free_y = std::max(1, f.gh - dial_h);
        if (has_drag) {
            x = std::clamp(static_cast<int>(drag_pos.x) + pad, 0, free_x);
            y = std::clamp(static_cast<int>(drag_pos.y), 0, free_y);
            if (dropped) {  // let go: remember the place and end the move (on the game's own thread)
                dropped = false;
                has_drag = false;
                const int px = static_cast<int>(x * 1000ll / free_x), py = static_cast<int>(y * 1000ll / free_y);
                FK_LOG(fklog::kInfo, "minimap: moved to %d,%d (thousandths of the free room)", px, py);
                emf::run_on_world(EMF_WORLD_CLIENT, [px, py](emf::World) {
                    emf::set_setting(kKit, "map_x", std::to_string(px));
                    emf::set_setting(kKit, "map_y", std::to_string(py));
                });
            }
        } else if (s.pos_x >= 0 && s.pos_y >= 0) {
            x = static_cast<int>(static_cast<long long>(std::min(s.pos_x, 1000)) * free_x / 1000);
            y = static_cast<int>(static_cast<long long>(std::min(s.pos_y, 1000)) * free_y / 1000);
        }
        place(x - pad, y);
        if (!said_shown) {
            said_shown = true;
            FK_LOG(fklog::kInfo, "minimap: first shown at %ld,%ld (game %dx%d), size %d", rect.left, rect.top, f.gw, f.gh, s.size);
        }
    }

    bool wants_mouse() const override { return g_pointer_mode && visible; }
    // (0.15.101, owner) the mouse wheel over the minimap zooms it: up closer, down farther (map_zoom, as the zoom keys)
    void wheel(int delta, int x, int y) override {
        const int now = settings().zoom;
        const int next = std::clamp(now + (delta > 0 ? -1 : 1), 0, kRangeCount - 1);
        if (next == now) return;
        FK_LOG(fklog::kDebug, "minimap: zoom %d with the mouse wheel", next);
        emf::run_on_world(EMF_WORLD_CLIENT, [next](emf::World) { emf::set_setting(kKit, "map_zoom", std::to_string(next)); });
    }
    void mouse_left() override { hover_x = hover_y = -1; }
    // Pressed and let go on the same spot: a click (a marker's waypoint). Moved more than a few pixels: a drag.
    void mouse(UINT msg, int x, int y) override {
        if (last_window) {
            window_mouse(msg, x, y);
            return;
        }
        if (msg == WM_LBUTTONDOWN) {
            grab = {x, y};
            down_at = {x, y};
            pressed = true;
        }
        if (msg == WM_MOUSEMOVE) {
            hover_x = x;
            hover_y = y;
        }
        if (msg == WM_MOUSEMOVE && pressed) {
            if (!dragging && (std::abs(x - down_at.x) > 4 || std::abs(y - down_at.y) > 4)) {
                drag_pos = {rect.left, rect.top};
                dragging = has_drag = true;
            }
            if (dragging) drag_pos = {rect.left + x - grab.x, rect.top + y - grab.y};
        } else if (msg == WM_LBUTTONUP && pressed) {
            pressed = false;
            if (dragging) {
                dragging = false;
                dropped = true;
            } else {
                click(x - map_ox, y - map_oy);
            }
        }
    }

    // (0.15.628) The windowed minimap's place and size: the whole game window at full screen, else the player's (its
    // layout entry "minimap"), first in the lower right corner; always inside the game window.
    void window_rect(const Frame& f, const Settings& s, int& x, int& y, int& w, int& h) {
        if (s.full) {
            x = y = 0;
            w = f.gw;
            h = f.gh;
            return;
        }
        const LayoutEntry& e = g_layout.get("minimap");
        w = std::clamp(e.w > 0 ? e.w : kDefW, std::min(kMinW, f.gw), std::max(kMinW, f.gw));
        h = std::clamp(e.h > 0 ? e.h : kDefH, std::min(kMinH, f.gh), std::max(kMinH, f.gh));
        x = std::clamp(e.x >= 0 ? e.x : f.gw - w - 24, 0, std::max(0, f.gw - w));
        y = std::clamp(e.y >= 0 ? e.y : f.gh - h - 24, 0, std::max(0, f.gh - h));
    }

    // (0.15.628) The windowed minimap's title bar, frame, buttons and resize grip, over what draw_dial drew (the map and,
    // under it, the clock and location lines on the window's body).
    void draw_window_frame(const Settings& s) {
        const int ox = canvas.ox, oy = canvas.oy;
        canvas.ox = canvas.oy = 0;
        const int w = canvas.w, h = canvas.h;
        auto box = [&](int x0, int y0, int x1, int y1, float r, float g, float b, float a) {
            for (int yy = std::max(0, y0); yy < std::min(h, y1); ++yy)
                for (int xx = std::max(0, x0); xx < std::min(w, x1); ++xx) canvas.blend(xx, yy, r, g, b, a);
        };
        if (!title_fonts) {
            title_fonts = true;
            title_text.ready(g_screen, 16);
        }
        box(0, 0, w, kHead, 30, 34, 44, 0.92f);  // the title bar
        const std::wstring k = key_label(s.toggle_vk);
        const std::wstring t = k.empty() ? std::wstring(L"Minimap") : L"Minimap [" + k + L"]";
        title_text.draw(canvas, 8, 5, t, 235, 225, 205);
        // the buttons at the right: full screen (a square; at full screen two, back to the window) and hide
        hide_r = {w - 26, 3, w - 4, kHead - 3};
        full_r = {w - 52, 3, w - 30, kHead - 3};
        center_r = {w - 78, 3, w - 56, kHead - 3};  // (0.15.629) Center: back to the player (lit gold while panned away)
        solid_r = {w - 104, 3, w - 82, kHead - 3};  // (0.15.629) see-through off and on
        auto over = [&](const RECT& r) { return g_pointer_mode && hover_x >= r.left && hover_y >= r.top && hover_x < r.right && hover_y < r.bottom; };
        for (const RECT* r : {&solid_r, &center_r, &full_r, &hide_r}) {
            const bool lit = over(*r);
            box(r->left, r->top, r->right, r->bottom, lit ? 80.0f : 50.0f, lit ? 84.0f : 54.0f, lit ? 96.0f : 64.0f, 1.0f);
        }
        {
            const float ccx = (center_r.left + center_r.right) * 0.5f, ccy = (center_r.top + center_r.bottom) * 0.5f;
            const float cr = panned ? 255.0f : 150.0f, cg = panned ? 214.0f : 150.0f, cb = panned ? 90.0f : 160.0f;
            canvas.disc(ccx, ccy, 6.5f, cr, cg, cb, 1.0f, 1.6f);  // a ring with a dot: the player
            canvas.disc(ccx, ccy, 2.2f, cr, cg, cb, 1.0f);
        }
        {  // see-through: a ring, filled when solid, a faint half when see-through
            const float scx = (solid_r.left + solid_r.right) * 0.5f, scy = (solid_r.top + solid_r.bottom) * 0.5f;
            canvas.disc(scx, scy, 6.5f, 230, 230, 235, 1.0f, 1.6f);
            if (s.solid) {
                canvas.disc(scx, scy, 5.0f, 230, 230, 235, 1.0f);
            } else {
                for (int yy = static_cast<int>(scy) - 5; yy <= static_cast<int>(scy) + 5; ++yy)
                    for (int xx = static_cast<int>(scx) - 5; xx < static_cast<int>(scx); ++xx)
                        if ((xx + 0.5f - scx) * (xx + 0.5f - scx) + (yy + 0.5f - scy) * (yy + 0.5f - scy) <= 25.0f) canvas.blend(xx, yy, 230, 230, 235, 0.45f);
            }
        }
        title_text.draw(canvas, hide_r.left + (hide_r.right - hide_r.left - title_text.width(L"\u00D7")) / 2, hide_r.top + 1, L"\u00D7", 230, 230, 235);
        auto outline = [&](int x0, int y0, int x1, int y1) {
            box(x0, y0, x1, y0 + 1, 230, 230, 235, 1.0f);
            box(x0, y1 - 1, x1, y1, 230, 230, 235, 1.0f);
            box(x0, y0, x0 + 1, y1, 230, 230, 235, 1.0f);
            box(x1 - 1, y0, x1, y1, 230, 230, 235, 1.0f);
        };
        const int cx = (full_r.left + full_r.right) / 2, cy = (full_r.top + full_r.bottom) / 2;
        if (s.full) {  // back to the window: two small squares
            outline(cx - 5, cy - 2, cx + 3, cy + 6);
            outline(cx - 2, cy - 5, cx + 6, cy + 3);
        } else {  // full screen: one big square
            outline(cx - 6, cy - 6, cx + 7, cy + 7);
            box(cx - 6, cy - 6, cx + 7, cy - 4, 230, 230, 235, 1.0f);
        }
        if (g_pointer_mode) {  // movable now: a lit frame, and the resize grip (not at full screen)
            box(0, 0, w, 1, 120, 160, 220, 1.0f);
            box(0, h - 1, w, h, 120, 160, 220, 1.0f);
            box(0, 0, 1, h, 120, 160, 220, 1.0f);
            box(w - 1, 0, w, h, 120, 160, 220, 1.0f);
            if (!s.full)
                for (int k2 = 0; k2 < kGrip; k2 += 3) box(w - kGrip + k2, h - 2 - k2 / 3, w - 2, h - 1 - k2 / 3, 140, 170, 220, 0.9f);
        }
        canvas.ox = ox;
        canvas.oy = oy;
    }

    // (0.15.628) A setting of the minimap from the UI thread (the world thread writes it).
    static void set_map(const char* key, bool on) {
        emf::run_on_world(EMF_WORLD_CLIENT, [key, on](emf::World) { emf::set_setting(kKit, key, on ? "1" : "0"); });
    }

    // (0.15.628) The windowed minimap and the mouse (only while the pointer is out): the title bar's buttons, a double
    // click on the title bar (full screen and back), moving by the title bar and sizing at the lower right corner (not
    // at full screen), a click on a marker (its waypoint, as on the round minimap).
    void window_mouse(UINT msg, int x, int y) {
        auto in = [&](const RECT& r) { return x >= r.left && y >= r.top && x < r.right && y < r.bottom; };
        LayoutEntry& e = g_layout.get("minimap");
        if (msg == WM_MOUSEMOVE) {
            hover_x = x;
            hover_y = y;
            if (pressed && !panning && (std::abs(x - down_at.x) > 4 || std::abs(y - down_at.y) > 4)) {  // a drag on the map: panning
                panning = true;
                if (!panned) {
                    view_x = last_x;
                    view_z = last_z;
                }
                pan_x0 = view_x;
                pan_z0 = view_z;
            }
            if (panning) {  // the map follows the pointer: dragged right, the place more to the west is in the middle
                const DialGeom g = dial_geom(map_w, map_h, last_range, true);
                view_x = pan_x0 - static_cast<float>(x - down_at.x) * g.mpp;
                view_z = pan_z0 + static_cast<float>(y - down_at.y) * g.mpp;
                panned = true;
                drawn_at = 0;
            }
            if (wdrag == kWinMove) {
                e.x = rect.left + x - wgrab.x;
                e.y = rect.top + y - wgrab.y;
                drawn_at = 0;
            } else if (wdrag == kWinSize) {
                e.w = std::max(kMinW, x + static_cast<int>(wgrab.x));
                e.h = std::max(kMinH, y + static_cast<int>(wgrab.y));
                drawn_at = 0;
            }
            return;
        }
        if (msg == WM_LBUTTONUP) {
            if (wdrag != kNoDrag) {
                end_window_drag();
            } else if (pressed) {
                pressed = false;
                if (panning) {
                    panning = false;
                    FK_LOG(fklog::kDebug, "minimap: panned to %.0f %.0f", view_x, view_z);
                } else if (y >= map_oy && y < map_oy + map_h) {
                    click(x - map_ox, y - map_oy);
                }
            }
            return;
        }
        if (msg != WM_LBUTTONDOWN) return;
        const uint64_t now = GetTickCount64();
        if (in(solid_r)) {
            FK_LOG(fklog::kInfo, "minimap: %s with its title bar button", last_solid ? "see-through again" : "solid");
            set_map("map_solid", !last_solid);
        } else if (in(center_r)) {
            if (panned) FK_LOG(fklog::kInfo, "minimap: centred on the player again (was panned to %.0f %.0f)", view_x, view_z);
            panned = panning = false;
            drawn_at = 0;
        } else if (in(hide_r)) {
            FK_LOG(fklog::kInfo, "minimap: hidden with its x button (the minimap key shows it again)");
            set_map("map_show", false);
        } else if (in(full_r)) {
            FK_LOG(fklog::kInfo, "minimap: %s with its title bar button", last_full ? "back to its window" : "full screen");
            set_map("map_full", !last_full);
        } else if (y < kHead) {
            if (now - title_down_at <= GetDoubleClickTime()) {
                title_down_at = 0;
                FK_LOG(fklog::kInfo, "minimap: %s with a double click on its title bar", last_full ? "back to its window" : "full screen");
                set_map("map_full", !last_full);
            } else {
                title_down_at = now;
                if (!last_full) {
                    wdrag = kWinMove;
                    wgrab = {x, y};
                    e.x = rect.left;
                    e.y = rect.top;
                }
            }
        } else if (!last_full && x >= canvas.w - kGrip && y >= canvas.h - kGrip) {
            wdrag = kWinSize;
            wgrab = {canvas.w - x, canvas.h - y};
            e.w = canvas.w;
            e.h = canvas.h;
        } else {
            pressed = true;
            down_at = {x, y};
        }
    }

    // (0.15.628) A move or resize of the windowed minimap ended: its place and size are kept.
    void end_window_drag() {
        wdrag = kNoDrag;
        LayoutEntry& e = g_layout.get("minimap");
        e.x = rect.left;
        e.y = rect.top;
        e.w = canvas.w;
        e.h = canvas.h;
        g_layout.save();
        FK_LOG(fklog::kInfo, "minimap: windowed at %d,%d, %dx%d", e.x, e.y, e.w, e.h);
    }
    // The marker nearest (cx, cy) on the dial within 14 pixels, or none (what the last picture showed).
    const Marker* nearest(int cx, int cy) const {
        if (cx < 0 || cy < 0 || cx >= map_w || cy >= map_h) return nullptr;
        const DialGeom g = dial_geom(map_w, map_h, last_range, last_window);
        const Marker* best = nullptr;
        float best_d = 14.0f;
        for (const Marker& k : last_markers) {
            const float sx = g.midx + (k.x - last_x) / g.mpp, sy = g.midy - (k.z - last_z) / g.mpp;
            const float d = std::hypot(sx - static_cast<float>(cx), sy - static_cast<float>(cy));
            if (d < best_d) {
                best_d = d;
                best = &k;
            }
        }
        return best;
    }
    // (0.15.77, owner) With the pointer out, the name of the marker under it, in a small dark box beside it: the name
    // a player gave it, else the game's name for that kind of marker (the same text as the labels under the markers).
    void draw_hover_name() {
        if (!g_pointer_mode || hover_x < 0 || dragging || wdrag != kNoDrag || panning) return;
        const Marker* k = nearest(hover_x - map_ox, hover_y - map_oy);
        if (!k) return;
        const Style& st = kStyles[k->kind];
        const std::wstring name = widen(k->name.empty() ? std::string(st.label) : k->name);
        if (name.empty()) return;
        // (0.15.79, owner: too big, too far from the pointer, cut off at the edge) the size of the labels under the
        // markers, right above the marker itself (below it at the dial's top), always inside the picture
        static TextPainter tip;
        const Settings s = settings();
        const int px = std::max(11, letter_px(s, std::min(map_w, map_h)) * 7 / 10);
        if (!tip.ready(nullptr, px)) return;
        const DialGeom g = dial_geom(map_w, map_h, last_range, last_window);
        // in picture coordinates: the box is drawn with the picture's offsets off (0.15.628: before, the round
        // minimap's offset was added twice, the box stood `pad` to the right of its marker)
        const int mx = map_ox + static_cast<int>(g.midx + (k->x - last_x) / g.mpp), my = map_oy + static_cast<int>(g.midy - (k->z - last_z) / g.mpp);
        const int ox = canvas.ox, oy = canvas.oy;
        canvas.ox = canvas.oy = 0;
        const int tw = tip.width(name), bw = tw + 8, bh = px + 6;
        int x0 = std::clamp(mx - bw / 2, 0, std::max(0, canvas.w - bw));
        int y0 = my - 12 - bh;
        if (y0 < map_oy) y0 = my + 12;
        y0 = std::clamp(y0, 0, std::max(0, canvas.h - bh));
        for (int y = y0; y < y0 + bh && y < canvas.h; ++y)
            for (int x = x0; x < x0 + bw && x < canvas.w; ++x) {
                const bool edge = y == y0 || y == y0 + bh - 1 || x == x0 || x == x0 + bw - 1;
                if (edge) canvas.blend(x, y, 214, 176, 92, 1.0f);
                else canvas.blend(x, y, 20, 22, 28, 0.92f);
            }
        tip.draw(canvas, x0 + 4, y0 + 2, name, 240, 232, 210);
        canvas.ox = ox;
        canvas.oy = oy;
    }

    // (0.15.631, owner 13:42 "add the map coordinate output based on where the mouse cursor is over the map ... into a
    // like a tool tip that hovers along with the mouse cursor") With the pointer over the map's ground: the place under it
    // ("4313, 7452": x east, z north, metres, as FlameKit writes places elsewhere) in a small box beside the pointer.
    void draw_cursor_place() {
        if (!g_pointer_mode || hover_x < 0 || dragging || wdrag != kNoDrag) return;
        const int cx = hover_x - map_ox, cy = hover_y - map_oy;
        if (cx < 0 || cy < 0 || cx >= map_w || cy >= map_h) return;
        const DialGeom g = dial_geom(map_w, map_h, last_range, last_window);
        const float dx = static_cast<float>(cx) + 0.5f - g.midx, dy = static_cast<float>(cy) + 0.5f - g.midy;
        if (!g.rect) {  // the round or square dial: on its ground only, not on the rim or the corners outside it
            const float d = last_square ? std::max(std::fabs(dx), std::fabs(dy)) : std::sqrt(dx * dx + dy * dy);
            if (d > g.R - g.rim) return;
        }
        const float wx = last_x + dx * g.mpp, wz = last_z - dy * g.mpp;
        wchar_t place_text[40];
        swprintf(place_text, 40, L"%.0f, %.0f", wx, wz);
        static TextPainter coords;
        if (!coords.ready(nullptr, 13)) return;
        const int ox = canvas.ox, oy = canvas.oy;
        canvas.ox = canvas.oy = 0;
        const int tw = coords.width(place_text), bw = tw + 10, bh = 13 + 8;
        // below and to the right of the pointer, clear of the arrow (0.15.633, owner 14:19: at +16 the pointer's right edge
        // covered the box's left side); turned over at the edges
        int x0 = hover_x + 26, y0 = hover_y + 18;
        if (x0 + bw > canvas.w) x0 = hover_x - 8 - bw;
        if (y0 + bh > canvas.h) y0 = hover_y - 8 - bh;
        x0 = std::clamp(x0, 0, std::max(0, canvas.w - bw));
        y0 = std::clamp(y0, 0, std::max(0, canvas.h - bh));
        for (int y = y0; y < y0 + bh && y < canvas.h; ++y)
            for (int x = x0; x < x0 + bw && x < canvas.w; ++x) {
                const bool edge = y == y0 || y == y0 + bh - 1 || x == x0 || x == x0 + bw - 1;
                if (edge) canvas.blend(x, y, 214, 176, 92, 1.0f);
                else canvas.blend(x, y, 20, 22, 28, 0.92f);
            }
        coords.draw(canvas, x0 + 5, y0 + 3, place_text, 240, 232, 210);
        canvas.ox = ox;
        canvas.oy = oy;
    }

    // The marker nearest the click within 14 pixels: its place goes to the Lua part as the waypoint ("wp x z", metres),
    // or "wp clear" when it is the waypoint already (within 3 m). The server writes the player's PlayerWaypoint.
    void click(int cx, int cy) {
        if (!g_act) return;
        const Marker* best = nearest(cx, cy);
        if (!best) {
            FK_LOG(fklog::kDebug, "minimap: click at %d,%d: no marker there", cx, cy);
            return;
        }
        bool is_wp = false;
        float wx = 0, wz = 0;
        {
            std::lock_guard<std::mutex> l(g_shared.lock);
            is_wp = g_shared.waypoint && std::hypot(g_shared.wx - best->x, g_shared.wz - best->z) < 3.0f;
            wx = g_shared.wx;
            wz = g_shared.wz;
        }
        if (is_wp) {
            FK_LOG(fklog::kInfo, "minimap: click on the waypoint's marker (%.0f %.0f): waypoint cleared", wx, wz);
            g_act("wp", "clear");
        } else if (best->state < 2) {  // (0.15.127, owner) no waypoint on a place not discovered yet (the "?" ones)
            FK_LOG(fklog::kInfo, "minimap: click on an undiscovered marker (kind %d) at %.0f %.0f: no waypoint", best->kind, best->x, best->z);
            g_act("wp", "undiscovered");
        } else {
            char arg[96];  // (0.15.125) "x,y,z" with the marker's height when known: Map Waypoint goes straight there
            if (best->y != kNoHeight) snprintf(arg, sizeof arg, "%.1f,%.1f,%.1f", best->x, best->y, best->z);
            else snprintf(arg, sizeof arg, "%.1f,%.1f", best->x, best->z);
            FK_LOG(fklog::kInfo, "minimap: click on a marker (kind %d) at %.0f %.0f, height %s: waypoint set there", best->kind, best->x,
                   best->z, best->y != kNoHeight ? std::to_string(static_cast<int>(best->y)).c_str() : "not known");
            g_act("wp", arg);
        }
    }
};

// ---- pinned windows: shown while the player plays ----
// A pinned window stays on the screen and never takes the mouse or the keyboard, so the game is played as usual. While
// the pointer is out (FlameKit's window is open, or Right Alt is held: g_pointer_mode) every pinned window can be dragged
// by its title bar, made wider or narrower from its lower right corner, collapsed to its title bar (the "-" button) or
// hidden (the "x" button; FlameKit's window, tab Windows, shows it again). Where each one is, its width and whether it is
// collapsed or hidden are kept in emf\mods\flamekit\ui_layout.txt (this DLL is its one writer):
//   <window id> <x> <y> <width> <collapsed 0|1> <hidden 0|1> <height>   (x, y: its top left corner in the game window, -1:
//   default; height: 0 as tall as the content, else at most this tall, the content then scrolls). "window" is FlameKit's
//   own window (F4), which can be moved and resized the same way.


// The game's data files (item_icons.hpp): item icons for FlameKit's window, buff icons for the party window. One copy
// of the 9 MB index, used on FlameKit's UI thread only.
ItemIcons& game_files() {
    static ItemIcons files = [] {
        ItemIcons f;
        f.open = [](const char* file, void*) {
            std::wstring wide(file, file + std::strlen(file));
            return _wfsopen((g_game_dir + wide).c_str(), L"rb", _SH_DENYNO);
        };
        return f;
    }();
    return files;
}

// (0.15.539, owner 2026-11-24 07:13 "cleaning up the UI you made. it looks awful") FORM ALIGNMENT, for every tab of rows
// and every Experimental-style window: a label that starts a line and is followed on that line by a drop-down (a
// "form row": "Waves [2 v]") gets the width of the widest such label in its section (rows between two headings or
// separators), and its drop-down the width of the widest such drop-down there, so the drop-downs line up in one
// column instead of zig-zagging. Rows that are not form rows are laid out as before.
template <class R, class LabelW, class ListW>
void form_widths(const std::vector<R>& rows, LabelW label_w, ListW list_w, std::vector<int>& lab, std::vector<int>& lst) {
    lab.assign(rows.size(), -1);
    lst.assign(rows.size(), -1);
    std::vector<size_t> sec;
    auto flush = [&] {
        int ml = 0, md = 0;
        for (size_t i : sec) {
            ml = std::max(ml, label_w(rows[i]));
            md = std::max(md, list_w(rows[i + 1]));
        }
        for (size_t i : sec) {
            lab[i] = ml;
            lst[i + 1] = md;
        }
        sec.clear();
    };
    for (size_t i = 0; i < rows.size(); ++i) {
        const R& r = rows[i];
        if (r.kind == 'h' || r.kind == 's') flush();
        else if (r.kind == 'l' && !r.same && i + 1 < rows.size() && rows[i + 1].kind == 'd' && rows[i + 1].same) sec.push_back(i);
    }
    flush();
}

struct PinnedLayer;
std::vector<PinnedLayer*> g_pinned;  // every pinned window, for the Windows tab

struct PinnedLayer : Layer {
    std::string id;
    std::wstring title;
    int default_w = 300, min_w = 220, max_w = 640;
    // the first place: in 1/10000 of the game window's width and height (rounded), measured in the owner's layout at
    // 1920x1080 (0.15.123); def_bottom_px instead of def_y_pt: this many pixels above the bottom edge
    int def_x_pt = 120, def_y_pt = 3330, def_bottom_px = -1;
    // the first height (at most this tall; fixed_height: this tall), in pixels at 1080 high, scaled with the game window;
    // 0: as tall as the content
    int default_h = 0, game_h = 1080;
    int given_h() { const LayoutEntry& e = lay(); return e.h > 0 ? e.h : default_h > 0 ? (default_h * game_h + 540) / 1080 : 0; }
    // (0.15.104, owner: the default places were all over the place) instead of def_x_pt: centred across the screen, or
    // this many pixels from the right edge (the window's right side), so the right-hand windows line up at any resolution
    bool def_center = false;
    int def_right_px = -1;
    // (0.15.117, owner: a new notice was cut off) always as tall as its content: a height the player gave it is ignored
    bool fit_height = false;
    bool fixed_height = false;  // (0.15.105) a height the player gave it is kept even when the content is shorter
    bool default_hidden = false;  // (0.15.112) hidden until the player shows it: decided before its entry first exists
    bool default_checked = false;
    static constexpr int kGrip = 14;
    int kHead = 28;          // the title bar's height (0 with headless)
    bool headless = false;   // no title bar (the Notices window): dragged anywhere in pointer mode, sized at its corner
    TextPainter text, little;  // ("small" is a macro in Windows' headers)
    bool fonts = false, dirty = true, was_pointer = false;
    enum Drag { kNone, kMove, kSize, kScroll } drag = kNone;
    // (0.15.115, owner) the scroll bar takes the mouse: drag its handle, or click above or below it for a page
    int bar_top = 0, bar_len = 0, thumb_y = 0, thumb_len = 0, scroll_grab = 0;
    virtual void scrolled() {}  // the player scrolled (wheel or bar): Messages stops following the newest
    POINT grab{};
    int mouse_x = -1, mouse_y = -1;
    RECT collapse_r{}, hide_r{};
    int scroll = 0, max_scroll = 0;  // the content scrolls (mouse wheel, pointer out) when the window is shorter than it

    PinnedLayer(std::string i, std::wstring t, int w) : id(std::move(i)), title(std::move(t)), default_w(w) { g_pinned.push_back(this); }
    const char* name() const override { return id.c_str(); }
    LayoutEntry& lay() { return g_layout.get(id); }

    bool hide_in_menus = false;  // hidden while one of the game's menus is open (Frame::in_menu), like the minimap
    virtual bool active(const Frame& f) { return f.in_world && !(hide_in_menus && f.in_menu); }  // shown at all now (besides hidden)
    virtual int content_height(int width) = 0;                  // the content's height at this width
    virtual void draw_content(int top, int width) = 0;          // into canvas, below the title bar
    virtual bool refresh(const Frame& f) { return false; }      // read new data; true when the content changed
    virtual void content_click(int x, int y) {}                 // a click on the content (y from the content's top)
    virtual bool content_hover(int x, int y) { return false; }  // the pointer over the content (-1, -1: gone); true: draw again
    virtual uint32_t hotkey() const { return 0; }                // the key that shows and hides it, for its title (0: none)
    virtual bool press(int x, int y) { return false; }           // a headless window's own button under a press (true: taken)
    // (0.15.377) something of its own in the title bar after the title (the Messages window's tabs), from x `left`;
    // a press there (true: taken, not a drag)
    virtual void draw_title_extra(int left, int width) {}
    virtual bool title_click(int x, int y) { return false; }

    // Fills a rectangle with colour r, g, b at opacity a.
    void box(int x0, int y0, int x1, int y1, float r, float g, float b, float a) {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) canvas.blend(x, y, r, g, b, a);
    }

    // Draws the pinned window: its frame and title bar, then its content (sized by its layout entry and content).
    void draw_all() {
        if (!fonts) {
            fonts = true;
            text.ready(g_screen, 16);
            little.ready(g_screen, 13);
        }
        LayoutEntry& e = lay();
        const int w = std::clamp(e.w > 0 ? e.w : default_w, min_w, max_w);
        const int natural = kHead + (e.collapsed ? 0 : content_height(w) + 8);
        const int eh = given_h();
        const int h = e.collapsed ? kHead
                      : fit_height ? natural
                      : eh > 0 ? (fixed_height ? std::max(eh, kHead + 40) : std::min(natural, std::max(eh, kHead + 40)))  // at most this tall
                               : natural;
        max_scroll = std::max(0, natural - h);
        scroll = std::clamp(scroll, 0, max_scroll);
        resize(w, h);
        std::fill(pixels.begin(), pixels.end(), 0u);
        box(0, 0, w, h, 14, 15, 19, 0.78f);                         // the body
        if (!e.collapsed) {
            draw_content(kHead + 4 - scroll, w - (max_scroll ? 10 : 0));
            std::fill(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(kHead) * w, 0u);  // scrolled up under the title bar
            if (max_scroll) {  // a thin scroll bar at the right
                const int track = h - kHead - 6, thumb = std::max(20, track * (h - kHead) / std::max(1, natural - kHead));
                const int ty = kHead + 3 + (track - thumb) * scroll / max_scroll;
                box(w - 8, kHead + 3, w - 3, kHead + 3 + track, 40, 42, 50, 1.0f);
                const bool held = drag == kScroll;
                box(w - 8, ty, w - 3, ty + thumb, held ? 170.0f : 120.0f, held ? 178.0f : 128.0f, held ? 200.0f : 145.0f, 1.0f);
                bar_top = kHead + 3, bar_len = track, thumb_y = ty, thumb_len = thumb;
            }
        }
        if (!headless) box(0, 0, w, kHead, 30, 34, 44, 0.92f);      // the title bar
        if (g_pointer_mode) {                                       // movable now: a lit frame
            box(0, 0, w, 1, 120, 160, 220, 1.0f);
            box(0, h - 1, w, h, 120, 160, 220, 1.0f);
            box(0, 0, 1, h, 120, 160, 220, 1.0f);
            box(w - 1, 0, w, h, 120, 160, 220, 1.0f);
        }
        if (headless) {  // no title, no buttons: only the resize grip while the pointer is out
            hide_r = collapse_r = RECT{};
            if (g_pointer_mode)
                for (int k = 0; k < kGrip; k += 3) box(w - kGrip + k, h - 2 - k / 3, w - 2, h - 1 - k / 3, 140, 170, 220, 0.9f);
            changed = true;
            return;
        }
        {  // the title, and the key that shows and hides the window: "Experimental [F6]" (0.15.81, owner)
            const std::wstring k = key_label(hotkey());
            const std::wstring t = k.empty() ? title : title + L" [" + k + L"]";
            text.draw(canvas, 8, 5, t, 235, 225, 205);
            draw_title_extra(8 + text.width(t) + 12, w - 56);  // (0.15.377) up to the collapse button
        }
        // the buttons at the right of the title bar: "-" collapse (or "+" open), "x" hide
        hide_r = {w - 26, 3, w - 4, kHead - 3};
        collapse_r = {w - 52, 3, w - 30, kHead - 3};
        auto knob = [&](const RECT& r, const wchar_t* label) {
            const bool over = g_pointer_mode && mouse_x >= r.left && mouse_y >= r.top && mouse_x < r.right && mouse_y < r.bottom;
            box(r.left, r.top, r.right, r.bottom, over ? 80.0f : 50.0f, over ? 84.0f : 54.0f, over ? 96.0f : 64.0f, 1.0f);
            text.draw(canvas, r.left + (r.right - r.left - text.width(label)) / 2, r.top + 1, label, 230, 230, 235);
        };
        knob(collapse_r, e.collapsed ? L"+" : L"\u2013");
        knob(hide_r, L"\u00D7");
        if (g_pointer_mode && !e.collapsed)  // the resize grip: a small stair in the lower right corner
            for (int k = 0; k < kGrip; k += 3) box(w - kGrip + k, h - 2 - k / 3, w - 2, h - 1 - k / 3, 140, 170, 220, 0.9f);
        changed = true;
    }

    void update(const Frame& f) override {
        if (default_hidden && !default_checked) {
            // (0.15.112) Before lay(): lay() makes the entry, so a check after it always found one and the PvP
            // Leaderboard was never hidden at the start (0.15.95 to 0.15.111).
            default_checked = true;
            if (!g_layout.loaded) g_layout.load();
            if (!g_layout.entries.count(id)) {
                lay().hidden = true;
                g_layout.save();
                FK_LOG(fklog::kInfo, "pinned: %s hidden until the player shows it (first time)", id.c_str());
            }
        }
        LayoutEntry& e = lay();
        if (refresh(f)) dirty = true;
        const bool want = !e.hidden && active(f) && f.gw > 0;
        if (want != visible) {
            visible = want;
            changed = true;
            FK_LOG(fklog::kDebug, "pinned: %s %s", id.c_str(), want ? "shown" : "hidden");
        }
        if (!visible) return;
        if (f.gh > 0 && f.gh != game_h) {  // the default height follows the game window's
            game_h = f.gh;
            dirty = true;
        }
        if (was_pointer != g_pointer_mode) {
            was_pointer = g_pointer_mode;
            dirty = true;
            if (!g_pointer_mode && drag != kNone) end_drag();
        }
        if (dirty) {
            dirty = false;
            draw_all();
        }
        int x = e.x >= 0 ? e.x
                : def_center ? (f.gw - canvas.w) / 2
                : def_right_px >= 0 ? f.gw - def_right_px - canvas.w
                : (f.gw * def_x_pt + 5000) / 10000;
        int y = e.y >= 0 ? e.y : def_bottom_px >= 0 ? f.gh - def_bottom_px - canvas.h : (f.gh * def_y_pt + 5000) / 10000;
        x = std::clamp(x, 0, std::max(0, f.gw - canvas.w));
        y = std::clamp(y, 0, std::max(0, f.gh - canvas.h));
        place(x, y);
    }

    // A drag ended: the window's new place and width are saved.
    void end_drag() {
        drag = kNone;
        LayoutEntry& e = lay();
        e.x = rect.left;
        e.y = rect.top;
        e.w = canvas.w;
        g_layout.save();
        FK_LOG(fklog::kInfo, "pinned: %s placed at %d,%d, %d wide, at most %d tall", id.c_str(), e.x, e.y, e.w, e.h);
    }

    void wheel(int delta, int x, int y) override {
        if (!max_scroll) return;
        const int to = std::clamp(scroll - delta * 40 / WHEEL_DELTA, 0, max_scroll);
        if (to != scroll) {
            scroll = to;
            dirty = true;
            scrolled();
        }
    }

    bool wants_mouse() const override { return visible && g_pointer_mode; }
    void mouse_left() override {
        mouse_x = mouse_y = -1;
        content_hover(-1, -1);
        dirty = true;
    }
    void mouse(UINT msg, int x, int y) override {
        LayoutEntry& e = lay();
        auto in = [&](const RECT& r) { return x >= r.left && y >= r.top && x < r.right && y < r.bottom; };
        if (msg == WM_MOUSEMOVE) {
            if (drag == kMove) {
                e.x = rect.left + x - grab.x;
                e.y = rect.top + y - grab.y;
            } else if (drag == kSize) {  // wider or narrower, and taller or shorter (at most as tall as the content)
                e.w = std::clamp(x + static_cast<int>(grab.x), min_w, max_w);
                e.h = std::max(kHead + 40, y + static_cast<int>(grab.y));
                dirty = true;
            } else if (drag == kScroll && max_scroll > 0) {  // the scroll bar's handle follows the pointer
                const int room = std::max(1, bar_len - thumb_len);
                const int to = std::clamp((y - scroll_grab - bar_top) * max_scroll / room, 0, max_scroll);
                if (to != scroll) {
                    scroll = to;
                    dirty = true;
                    scrolled();
                }
            }
            if (x != mouse_x || y != mouse_y) {
                const bool hover_change = in(collapse_r) != (mouse_x >= collapse_r.left && mouse_y >= collapse_r.top && mouse_x < collapse_r.right && mouse_y < collapse_r.bottom) ||
                                          in(hide_r) != (mouse_x >= hide_r.left && mouse_y >= hide_r.top && mouse_x < hide_r.right && mouse_y < hide_r.bottom);
                mouse_x = x;
                mouse_y = y;
                if (hover_change) dirty = true;
                if (content_hover(x, y >= kHead ? y - (kHead + 4) + scroll : -1)) dirty = true;
            }
            return;
        }
        if (msg == WM_LBUTTONUP) {
            if (drag == kScroll) {
                drag = kNone;
                dirty = true;
            } else if (drag != kNone) {
                end_drag();
            }
            return;
        }
        if (msg != WM_LBUTTONDOWN) return;
        if (in(hide_r)) {
            e.hidden = true;
            g_layout.save();
            dirty = true;
            FK_LOG(fklog::kInfo, "pinned: %s hidden with its x button", id.c_str());
        } else if (in(collapse_r)) {
            e.collapsed = !e.collapsed;
            g_layout.save();
            dirty = true;
            FK_LOG(fklog::kInfo, "pinned: %s %s", id.c_str(), e.collapsed ? "collapsed" : "opened");
        } else if (!e.collapsed && x >= canvas.w - kGrip && y >= canvas.h - kGrip) {
            drag = kSize;
            grab = {canvas.w - x, canvas.h - y};
        } else if (max_scroll > 0 && !e.collapsed && x >= canvas.w - 12 && y >= bar_top && y < bar_top + bar_len) {
            if (y >= thumb_y && y < thumb_y + thumb_len) {  // the handle: dragged
                drag = kScroll;
                scroll_grab = y - thumb_y;
            } else {  // above or below it: a page up or down
                scroll = std::clamp(scroll + (y < thumb_y ? -1 : 1) * std::max(20, canvas.h - kHead - 20), 0, max_scroll);
                scrolled();
            }
            dirty = true;
        } else if (headless && !e.collapsed && press(x, y)) {
            // (0.15.114) a headless window's own button (the Notices window's x): not a drag
        } else if (!headless && y < kHead && title_click(x, y)) {
            dirty = true;  // (0.15.377) the title bar's own button (the Messages window's tabs): not a drag
        } else if (y < kHead || headless) {
            drag = kMove;
            grab = {x, y};
            e.x = rect.left;
            e.y = rect.top;
        } else if (!e.collapsed) {
            content_click(x, y - (kHead + 4) + scroll);
        }
    }
};

// ---- the party window: every player in the game, with health, mana and level ----
// From the Lua part (features/party.lua) in emf\mods\flamekit\ui_party.dat. Each player has a symbol and a colour from
// their name (player_style), the same as on the minimap. You first, then the others by name.
struct PartyLayer : PinnedLayer {
    // A buff or debuff (since 0.15.49): the game's type id, its slot (0 food, 1 buff, 2 debuff, 3 rested, 4 terrain),
    // the seconds left (-1: no time limit) and its name in the player's language (may be empty).
    struct Buff {
        uint32_t type = 0;
        int slot = 1, left = -1;
        std::wstring name;
    };
    struct Member {
        bool you = false;
        int hp = -1, hp_max = -1, mana = -1, mana_max = -1, level = -1;
        int stamina = -1, stamina_max = -1;  // (2026-12-02) the "s" line under the player
        float x = -1, z = -1;  // where (metres, x east, z north); -1: not known
        std::string name;
        std::wstring where;    // the location line, made when the list is read
        std::vector<Buff> buffs;
        bool pvp = false;      // PvP on (0.15.109): a red "PvP" tag on the name line, for everyone to see
        int lock = 0;          // (0.15.134) seconds before this player may leave PvP (hit by a PvP player): "PvP 42s"
    };
    std::vector<Member> members;
    bool server = false;  // the list came from FlameKit's server half (else: what this game knows itself)
    uint64_t stamp = 0, next_read = 0;
    static constexpr int kRow = 88;  // (2026-12-02) 76 + the stamina bar
    // the buffs (since 0.15.52 on the name line, behind the name; 0.15.54: 30 px, the time left inside, the tile 10 px
    // taller while that player has buffs): a badge per buff (the game's icon on its slot's colour), as many as fit
    // before the level; the last one says "+N" when there are more. Name, kind and exact time in the tooltip.
    static constexpr int kBadge = 30, kBadgeGap = 3, kBuffIcon = 22, kBuffExtra = 10;
    int last_width = 300;
    int hover_member = -1, hover_buff = -1;  // the badge under the pointer (-1: none; hover_buff -2: the "+N" badge)
    std::unordered_map<uint32_t, std::vector<uint8_t>> buff_pics;  // buff type -> its icon (empty: none to be had)
    struct Spot {
        int member, buff, first_hidden;  // buff -2: the "+N" badge, which stands for buffs first_hidden.. of that player
        RECT r;                          // in content coordinates (from the content's top, as content_hover gets them)
    };
    std::vector<Spot> spots;             // the badges as last drawn
    TextPainter timer;                   // the time inside a badge: 13 px, only its outline drawn (0.15.56, owner: the icon shows through)
    bool timer_ready = false;

    int member_height(const Member& m, int) const { return kRow + (m.buffs.empty() ? 0 : kBuffExtra); }
    // the time left, for the tooltip: "12:05 left"
    static std::wstring long_time(int s) {
        if (s < 0) return L"no time limit";
        wchar_t b[32];
        if (s < 3600) swprintf_s(b, L"%d:%02d left", s / 60, s % 60);
        else swprintf_s(b, L"%d:%02d:%02d left", s / 3600, s / 60 % 60, s % 60);
        return b;
    }

    PartyLayer() : PinnedLayer("party", L"Party", 432) { hide_in_menus = true; def_x_pt = 151; def_y_pt = 2361; default_h = 792; }  // left
    uint32_t hotkey() const override { return settings().party_vk; }
    // its key (party_window_key, 0.15.81) shows and hides it, like the Experimental window's
    bool party_key(const Frame& f) {
        if (!g_party_toggle.exchange(false) || !f.in_world) return false;
        LayoutEntry& e = lay();
        e.hidden = !e.hidden;
        g_layout.save();
        FK_LOG(fklog::kInfo, "party window: %s (its key)", e.hidden ? "hidden" : "shown");
        return true;
    }

    bool refresh(const Frame& f) override {
        const bool keyed = party_key(f);
        if (f.now < next_read) return keyed;
        next_read = f.now + 250;
        const bool read = read_list();
        return update_where() || read || keyed;
    }

    // Each player's location line: the region (the one of the nearest Ancient Spire, as on the minimap), and for the
    // others how far away and in which direction from you ("320 m NE"); for you, the named place you are in or near.
    bool update_where() {
        const float mx = g_x.load(), mz = g_z.load();
        std::string my_region, my_place;
        {
            std::lock_guard<std::mutex> l(g_shared.lock);
            my_region = g_shared.region;
            my_place = g_shared.place;
        }
        bool changed = false;
        for (Member& m : members) {
            std::wstring w;
            if (m.you) {
                w = widen(my_region);
                if (!my_place.empty()) w += (w.empty() ? L"" : L" \u00B7 ") + widen(my_place);
            } else if (m.x >= 0 && m.z >= 0) {
                const std::string r = region_at(m.x, m.z);
                const float dx = m.x - mx, dz = m.z - mz, d = std::sqrt(dx * dx + dz * dz);
                std::wstring away;
                if (d < 15.0f) {
                    away = L"next to you";
                } else {
                    static const wchar_t* kDir[] = {L"N", L"NE", L"E", L"SE", L"S", L"SW", L"W", L"NW"};
                    const float deg = std::atan2(dx, dz) * 57.29578f;  // 0 north, 90 east
                    const int k = (static_cast<int>(std::floor((deg + 360.0f + 22.5f) / 45.0f))) % 8;
                    wchar_t buf[48];
                    if (d < 1000.0f) swprintf_s(buf, L"%d m %s", static_cast<int>(d + 0.5f), kDir[k]);
                    else swprintf_s(buf, L"%.1f km %s", d / 1000.0f, kDir[k]);
                    away = buf;
                }
                w = r.empty() ? away : widen(r) + L" \u00B7 " + away;
            } else {
                w = L"location not known";
            }
            if (w != m.where) {
                m.where = std::move(w);
                changed = true;
            }
        }
        return changed;
    }

    // Reads ui_party.dat (the party list from the Lua part) when it changed; true when it did.
    bool read_list() {
        const std::wstring file = g_flamekit_dir + L"ui_party.dat";
        const uint64_t st = file_stamp(file);
        if (st == stamp) return false;
        FILE* fp = _wfsopen(file.c_str(), L"rb", _SH_DENYNO);
        if (!fp) return false;
        std::vector<Member> list;
        bool from_server = false, complete = false;
        char line[512];
        while (fgets(line, sizeof line, fp)) {
            line[std::strcspn(line, "\r\n")] = 0;
            if (std::strcmp(line, "end") == 0) {
                complete = true;
                break;
            }
            if (std::strncmp(line, "source ", 7) == 0) {
                from_server = std::strcmp(line + 7, "server") == 0;
                continue;
            }
            if (line[0] == 's' && line[1] == '\t') {  // (2026-12-02, owner) the stamina of the player above: now, maximum
                if (!list.empty()) sscanf_s(line + 2, "%d\t%d", &list.back().stamina, &list.back().stamina_max);
                continue;
            }
            if (line[0] == 'b' && line[1] == '\t') {  // a buff of the player above (since 0.15.49)
                Buff bf;
                unsigned type = 0;
                int used = 0;
                if (!list.empty() && list.back().buffs.size() < 24 &&
                    sscanf_s(line + 2, "%x\t%d\t%d\t%n", &type, &bf.slot, &bf.left, &used) == 3 && used > 0) {
                    bf.type = type;
                    bf.name = widen(line + 2 + used);
                    list.back().buffs.push_back(std::move(bf));
                }
                continue;
            }
            if (std::strcmp(line, "v\tpvp") == 0) {  // the player above has PvP on (0.15.109)
                if (!list.empty()) list.back().pvp = true;
                continue;
            }
            if (std::strncmp(line, "v\tlock\t", 7) == 0) {  // (0.15.134) their PvP cool-down, in seconds
                if (!list.empty()) list.back().lock = std::max(0, std::atoi(line + 7));
                continue;
            }
            if (line[0] != 'p' || line[1] != '\t') continue;
            Member m;
            int you = 0, used = 0;
            // since 0.15.25 with the place: "... <level> <x> <z> <name>"; before: "... <level> <name>"
            int with_place = 0;
            for (const char* t = line + 2; *t; ++t) with_place += *t == '\t';
            const bool ok = with_place >= 8
                                ? sscanf_s(line + 2, "%d\t%d\t%d\t%d\t%d\t%d\t%f\t%f\t%n", &you, &m.hp, &m.hp_max, &m.mana, &m.mana_max, &m.level, &m.x, &m.z, &used) == 8
                                : sscanf_s(line + 2, "%d\t%d\t%d\t%d\t%d\t%d\t%n", &you, &m.hp, &m.hp_max, &m.mana, &m.mana_max, &m.level, &used) == 6;
            if (ok && used > 0) {
                m.you = you != 0;
                m.name = line + 2 + used;
                list.push_back(std::move(m));
            }
        }
        fclose(fp);
        if (!complete) return false;
        stamp = st;
        for (Member& m : list)  // debuffs first (what a party needs to see), then terrain, buffs, food, rested
            std::stable_sort(m.buffs.begin(), m.buffs.end(), [](const Buff& a, const Buff& b) {
                static const int kOrder[5] = {3, 2, 0, 4, 1};  // by slot: food, buff, debuff, rested, terrain
                return kOrder[std::clamp(a.slot, 0, 4)] < kOrder[std::clamp(b.slot, 0, 4)];
            });
        std::sort(list.begin(), list.end(), [](const Member& a, const Member& b) {
            if (a.you != b.you) return a.you;
            return _stricmp(a.name.c_str(), b.name.c_str()) < 0;
        });
        members = std::move(list);
        server = from_server;
        g_down.clear();
        for (const Member& m : members)
            if (m.hp == 0 && m.hp_max > 0) g_down.insert(m.name);
        FK_LOG(fklog::kDebug, "party: %d player(s), from %s", static_cast<int>(members.size()), server ? "the server half" : "this game alone");
        return true;
    }

    int content_height(int width) override {
        last_width = width;
        int h = members.empty() ? kRow : 0;
        for (const Member& m : members) h += member_height(m, width);
        if (!server) h += 36;           // the note about the server
        if (g_pointer_mode) h += 22;    // how to follow a player
        return h;
    }

    // A click on a player (pointer out): follow that player on the minimap (a gold ring, the name even at the edge);
    // a click on the followed player stops it.
    void content_click(int x, int y) override {
        if (y < 0) return;
        int top = 0, row = -1;
        for (size_t i = 0; i < members.size() && row < 0; ++i) {
            const int h = member_height(members[i], last_width);
            if (y < top + h) row = static_cast<int>(i);
            top += h;
        }
        if (row < 0) return;
        const std::string& name = members[static_cast<size_t>(row)].name;
        g_tracked = g_tracked == name ? std::string() : name;
        dirty = true;
        FK_LOG(fklog::kInfo, "party: %s", g_tracked.empty() ? "no player followed on the minimap" : ("following " + g_tracked + " on the minimap").c_str());
    }

    // The badge under the pointer: which player and which of their buffs.
    bool content_hover(int x, int y) override {
        int hm = -1, hb = -1;
        if (x >= 0 && y >= 0)
            for (const Spot& sp : spots)
                if (x >= sp.r.left && x < sp.r.right && y >= sp.r.top && y < sp.r.bottom) {
                    hm = sp.member;
                    hb = sp.buff;
                }
        if (hm == hover_member && hb == hover_buff) return false;
        hover_member = hm;
        hover_buff = hb;
        return true;
    }

    // A buff's badge: a rounded square in its slot's colour (green buff, red debuff, amber food, blue rested, brown
    // terrain) with the game's icon on it (a letter where the game has none). Under 10 s left it is drawn fainter.
    void badge(int x, int y, const Buff& b, bool over) {
        static const float kSlot[5][3] = {{170, 120, 40}, {40, 125, 85}, {165, 45, 45}, {55, 95, 160}, {130, 80, 40}};
        const float* c = kSlot[std::clamp(b.slot, 0, 4)];
        const float lift = over ? 1.25f : 1.0f;
        const float fade = b.left >= 0 && b.left < 10 ? 0.55f : 0.95f;
        box(x + 1, y, x + kBadge - 1, y + kBadge, c[0] * 0.45f, c[1] * 0.45f, c[2] * 0.45f, 0.95f);  // the rim
        box(x, y + 1, x + kBadge, y + kBadge - 1, c[0] * 0.45f, c[1] * 0.45f, c[2] * 0.45f, 0.95f);
        box(x + 2, y + 2, x + kBadge - 2, y + kBadge - 2, std::min(255.0f, c[0] * lift), std::min(255.0f, c[1] * lift), std::min(255.0f, c[2] * lift), fade);
        auto have = buff_pics.find(b.type);
        if (have == buff_pics.end()) {
            std::vector<uint8_t> pic;
            if (!game_files().buff_icon(b.type, kBuffIcon, pic)) pic.clear();
            have = buff_pics.emplace(b.type, std::move(pic)).first;
            if (buff_pics.size() == 1)
                FK_LOG(fklog::kInfo, "party: buff icons from the game's files: %d buff types, %d with an icon%s%s", game_files().buff_types,
                       static_cast<int>(game_files().buff_icon_guid.size()), game_files().note.empty() ? "" : "; ", game_files().note.c_str());
        }
        if (!have->second.empty()) {
            canvas.picture(have->second.data(), kBuffIcon, x + kBadge * 0.5f, y + kBadge * 0.5f, fade > 0.9f ? 1.0f : 0.6f);
        } else {
            const std::wstring letter = b.name.empty() ? std::wstring(L"?") : b.name.substr(0, 1);
            text.draw(canvas, x + (kBadge - text.width(letter)) / 2, y + 4, letter, 245, 245, 245);
        }
        if (b.left >= 0) {  // the time left, over the icon's lower part: hollow digits, a black outline, the icon inside
            if (!timer_ready) {
                timer_ready = true;
                timer.ready(g_screen, 13);  // semibold, as the 0.15.54 timer
            }
            wchar_t t[16];
            if (b.left < 60) swprintf_s(t, L"%d", b.left);
            else if (b.left < 3600) swprintf_s(t, L"%dm", (b.left + 30) / 60);
            else swprintf_s(t, L"%dh", (b.left + 1800) / 3600);
            const int tw = timer.width(t), tx = x + (kBadge - tw) / 2, ty = y + kBadge - timer.font_px - 3;
            timer.draw_hollow(canvas, tx, ty, t, 0, 0, 0);
        }
    }
    // The "+N" badge for buffs that do not fit.
    void more_badge(int x, int y, int n, bool over) {
        const float v = over ? 95.0f : 70.0f;
        box(x + 1, y, x + kBadge - 1, y + kBadge, 30, 32, 38, 0.95f);
        box(x, y + 1, x + kBadge, y + kBadge - 1, 30, 32, 38, 0.95f);
        box(x + 2, y + 2, x + kBadge - 2, y + kBadge - 2, v, v + 4, v + 12, 0.95f);
        const std::wstring t = L"+" + std::to_wstring(n);
        text.draw(canvas, x + (kBadge - text.width(t)) / 2, y + 4, t, 235, 235, 240);
    }

    // A bar in the game's style: a dark frame, the fill with a lighter top, a notch every 100 points, a bright end, and
    // the exact values in the middle ("742 / 980"); grey when not known.
    void bar(int x, int y, int w, int h, int cur, int max, float r, float g, float b) {
        box(x, y, x + w, y + h, 10, 12, 14, 0.9f);
        box(x, y, x + w, y + 1, 70, 74, 80, 1.0f);
        const bool known = cur >= 0 && max > 0;
        const int inner = w - 4;
        const int fill = known ? std::clamp(static_cast<int>(static_cast<long long>(inner) * cur / max), 0, inner) : 0;
        for (int yy = y + 2; yy < y + h - 2; ++yy) {
            const float t = static_cast<float>(yy - y - 2) / std::max(1, h - 5);
            const float shade = 1.15f - 0.35f * t;  // lighter at the top
            for (int xx = x + 2; xx < x + 2 + fill; ++xx) canvas.blend(xx, yy, std::min(255.0f, r * shade), std::min(255.0f, g * shade), std::min(255.0f, b * shade), 1.0f);
        }
        if (known && max >= 200)
            for (int k = 100; k < max; k += 100) {
                const int nx = x + 2 + static_cast<int>(static_cast<long long>(inner) * k / max);
                if (nx < x + 2 + fill) box(nx, y + 2, nx + 1, y + h - 2, r * 0.45f, g * 0.45f, b * 0.45f, 0.9f);
            }
        if (fill > 2) box(x + fill, y + 2, x + 2 + fill, y + h - 2, 235, 255, 235, 0.9f);  // the bright end
        const std::wstring v = known ? std::to_wstring(cur) + L" / " + std::to_wstring(max) : std::wstring(L"?");
        little.draw(canvas, x + (w - little.width(v)) / 2, y + (h - little.font_px) / 2 - 2, v, 245, 245, 245);
    }

    void draw_content(int top, int width) override {
        int y = top;
        last_width = width;
        int tip_x = -1, tip_y = -1;
        std::vector<std::pair<std::wstring, int>> tip;  // the tooltip's lines (text, slot for its colour; -1: grey)
        spots.clear();
        if (members.empty()) {
            text.draw(canvas, 10, y + 4, L"...", 150, 150, 160);
            y += kRow;
        }
        for (size_t mi = 0; mi < members.size(); ++mi) {
            const Member& m = members[mi];
            const int mh = member_height(m, width);
            const PlayerStyle st = player_style(m.name);
            const bool tracked = !g_tracked.empty() && m.name == g_tracked;
            const bool down = m.hp == 0 && m.hp_max > 0;
            if (tracked) {  // followed on the minimap: a gold frame
                // the stamina bar ends at y + 84: the bottom line one pixel under it (kRow 88 - 3), as the top line is above the name
                box(3, y - 2, width - 3, y - 1, 255, 214, 90, 1.0f);
                box(3, y + mh - 3, width - 3, y + mh - 2, 255, 214, 90, 1.0f);
                box(3, y - 2, 4, y + mh - 2, 255, 214, 90, 1.0f);
                box(width - 4, y - 2, width - 3, y + mh - 2, 255, 214, 90, 1.0f);
            }
            if (down) box(4, y - 1, width - 4, y + mh - 3, 120, 20, 20, 0.45f);  // health 0: a red glow
            draw_player_mark(canvas, 16.0f, static_cast<float>(y + 11 + (m.buffs.empty() ? 0 : kBuffExtra / 2)), 13.0f, st);
            const int extra = m.buffs.empty() ? 0 : kBuffExtra;  // the badges are taller than the name line
            const int ny = y + 2 + extra / 2;
            const std::wstring nm = widen(m.name) + (m.you ? L" (you)" : L"");
            text.draw(canvas, 30, ny, nm, st.r, st.g, st.b);
            int right = width - 10;
            if (m.level >= 0) {
                const std::wstring lv = L"Lv " + std::to_wstring(m.level);
                right -= text.width(lv);
                text.draw(canvas, right, ny, lv, 200, 200, 210);
                right -= 10;
            }
            if (m.pvp) {  // (0.15.109, owner) PvP on: a red tag before the level, everyone sees who can be fought
                // (0.15.134, owner) with the cool-down: "PvP 42s", the time before they may leave PvP, for everyone
                const std::wstring kPvp = m.lock > 0 ? L"PvP " + std::to_wstring(m.lock) + L"s" : L"PvP";
                const int tw = text.width(kPvp) + 10;
                box(right - tw, ny + 1, right, ny + 20, m.lock > 0 ? 190.0f : 150.0f, 30, 30, 0.9f);
                text.draw(canvas, right - tw + 5, ny, kPvp, 255, 225, 220);
                right -= tw + 8;
            }
            if (down) text.draw(canvas, right - text.width(L"DOWN"), ny, L"DOWN", 255, 70, 60);
            {  // the buffs, behind the name: as many as fit before the level (and DOWN)
                const int from = 30 + text.width(nm) + 8, to = (down ? right - text.width(L"DOWN") - 6 : right) - 2;
                const int room = std::max(0, (to - from + kBadgeGap) / (kBadge + kBadgeGap));
                const int n = static_cast<int>(m.buffs.size());
                const int shown = n <= room ? n : std::max(0, room - 1);  // the last place: "+N"
                const int by = y + 2;
                for (int bi = 0; bi < shown; ++bi) {
                    const int bx = from + bi * (kBadge + kBadgeGap);
                    const bool over = static_cast<int>(mi) == hover_member && bi == hover_buff;
                    badge(bx, by, m.buffs[static_cast<size_t>(bi)], over);
                    spots.push_back({static_cast<int>(mi), bi, 0, {bx, by - top, bx + kBadge, by - top + kBadge}});
                    if (over) {
                        static const wchar_t* kKind[5] = {L"Food", L"Buff", L"Debuff", L"Rested", L"Terrain"};
                        const Buff& b = m.buffs[static_cast<size_t>(bi)];
                        const int sl = std::clamp(b.slot, 0, 4);
                        tip = {{b.name.empty() ? std::wstring(kKind[sl]) : b.name, sl}, {std::wstring(kKind[sl]) + L" \u00B7 " + long_time(b.left), -1}};
                        tip_x = bx;
                        tip_y = by;
                    }
                }
                if (shown < n && room > 0) {
                    const int bx = from + shown * (kBadge + kBadgeGap);
                    const bool over = static_cast<int>(mi) == hover_member && hover_buff == -2;
                    more_badge(bx, by, n - shown, over);
                    spots.push_back({static_cast<int>(mi), -2, shown, {bx, by - top, bx + kBadge, by - top + kBadge}});
                    if (over) {
                        tip.clear();
                        for (int bi = shown; bi < n; ++bi) {
                            const Buff& b = m.buffs[static_cast<size_t>(bi)];
                            tip.push_back({(b.name.empty() ? std::wstring(L"?") : b.name) + L" \u00B7 " + long_time(b.left), std::clamp(b.slot, 0, 4)});
                        }
                        tip_x = bx;
                        tip_y = by;
                    }
                }
            }
            if (!m.where.empty()) little.draw(canvas, 30, y + 23 + extra, m.where, 170, 175, 185);  // where they are
            bar(10, y + 42 + extra, width - 20, 16, m.hp, m.hp_max, 120, 200, 110);       // health: green
            bar(10, y + 60 + extra, width - 20, 12, m.mana, m.mana_max, 80, 150, 225);    // mana: blue, thinner
            bar(10, y + 74 + extra, width - 20, 10, m.stamina, m.stamina_max, 215, 70, 60);  // (2026-12-02, owner) stamina: red
            y += mh;
        }
        if (!tip.empty()) {  // the tooltip of the badge under the pointer: name, kind and time left (or the "+N" list)
            static const float kTint[5][3] = {{235, 190, 110}, {120, 220, 160}, {255, 120, 110}, {140, 180, 245}, {215, 160, 110}};
            int w = 0;
            for (const auto& l : tip) w = std::max(w, (l.second >= 0 && tip.size() == 2 && &l == &tip[0] ? text.width(l.first) : little.width(l.first)));
            w += 16;
            const int h = static_cast<int>(tip.size()) * 20 + 8;
            const int x = std::clamp(tip_x, 4, std::max(4, width - w - 4));
            const int ty = tip_y + kBadge + 4 + h <= canvas.h ? tip_y + kBadge + 4 : tip_y - h - 4;
            box(x, ty, x + w, ty + h, 22, 24, 30, 0.97f);
            box(x, ty, x + w, ty + 1, 120, 128, 145, 1.0f);
            for (size_t i = 0; i < tip.size(); ++i) {
                const auto& l = tip[i];
                const int ly = ty + 4 + static_cast<int>(i) * 20;
                if (l.second >= 0) {
                    const float* c = kTint[l.second];
                    if (tip.size() == 2 && i == 0) text.draw(canvas, x + 8, ly - 1, l.first, c[0], c[1], c[2]);
                    else little.draw(canvas, x + 8, ly + 1, l.first, c[0], c[1], c[2]);
                } else {
                    little.draw(canvas, x + 8, ly + 1, l.first, 190, 195, 205);
                }
            }
        }
        if (!server) {
            little.draw(canvas, 10, y + 2, L"Mana, level and other players need", 255, 176, 96);
            little.draw(canvas, 10, y + 18, L"FlameKit on the server", 255, 176, 96);
            y += 36;
        }
        if (g_pointer_mode) little.draw(canvas, 10, y + 3, L"Click a player to follow them on the minimap", 160, 190, 230);
    }
};

// ---- the Messages window: what FlameKit's features just did ----
// From the Lua part (kit.note in core/kit.lua) in emf\mods\flamekit\ui_messages.dat: "m <number> <rrggbb> <text>" lines
// and "p <number> <player name>\t<text>" (a player's chat line, in the player's colour), the last 100, oldest first,
// then "end". In a world, hidden in the game's menus (0.15.107): the last 5 messages, the last 10 while the pointer is
// out, or all of them once the player sized it (0.15.105). Hidden with its x button, it stays hidden (the FlameKit
// Menu's Windows tab shows it again).
// (0.15.377, owner 2026-11-21 09:35 "replace the existing text box behavior with a tabbed control ... 3 tabs: Chat,
// Battle, Loot") three tabs in the title bar, each with its own file: Chat (ui_messages.dat, as before), Battle
// (ui_battle.dat) and Loot (ui_loot.dat), both "m" lines from kit.note_tab. Owner 09:48: a tab that is not shown says
// how many new lines it has ("Battle (12)"); the shown tab never changes by itself.
struct MessagesLayer : PinnedLayer {
    struct Msg {
        int n = 0;
        uint8_t r = 255, g = 176, b = 96;
        std::wstring text;
        uint64_t at = 0;  // GetTickCount64 when it came; 0: before this game start
    };
    struct Feed {
        const wchar_t* file;
        const wchar_t* label;
        std::vector<Msg> all;
        int newest = 0, seen = 0;  // seen: the newest number when the tab was last shown
        bool first = true;
        uint64_t stamp = 0;
    };
    Feed feeds[3] = {{L"ui_messages.dat", L"Chat"}, {L"ui_battle.dat", L"Battle"}, {L"ui_loot.dat", L"Loot"}};
    int tab = 0;
    RECT tab_r[3]{};
    std::vector<size_t> shown;               // indices into the shown feed's all
    int shown_tab = -1;
    std::vector<std::pair<size_t, std::wstring>> lines;  // the wrapped lines of the shown messages (message index, text)
    uint64_t next_read = 0;
    static constexpr int kNew = 5, kAll = 10;
    // (0.15.403, owner 15:39 a font size per tab; 15:40 "get rid of the bold on the font maybe?") the lines' own letters:
    // regular weight (the window's other text stays semibold), the tab's size from the Settings tab
    TextPainter lines_text;
    int lines_px = 0;   // the size the lines were laid out with (another size: laid out again)
    int px_now() const { return settings().msg_px[std::clamp(tab, 0, 2)]; }
    int line_h() const { return lines_px + lines_px / 3 + 1; }  // 13 px letters: 18, as before
    TextPainter& lines_font() {
        const int px = px_now();
        if (lines_text.font_px == 0) lines_text.weight = FW_NORMAL;
        lines_text.ready(g_screen, px);
        lines_px = px;
        return lines_text;
    }

    // (0.15.105, owner: it holds the chat now) sized freely in both directions at its lower right corner: once the
    // player gave it a height it keeps that height and shows every kept message, scrolled to the newest (the mouse wheel
    // scrolls back; at the bottom again it follows the newest)
    MessagesLayer() : PinnedLayer("messages", L"Messages", 548) {  // lower left, 3 px above the bottom
        def_x_pt = 21;
        def_bottom_px = 3;
        default_h = 138;
        fixed_height = true;
        max_w = 1400;
    }
    bool stick = true;  // follows the newest message
    void scrolled() override { stick = scroll >= max_scroll; }  // the wheel or the scroll bar
    uint32_t hotkey() const override { return settings().messages_vk; }  // (0.15.123, owner) in its title, like the others

    // (0.15.107, owner) hidden in the game's menus like the other windows
    bool active(const Frame& f) override { return f.in_world && !f.in_menu; }

    // new lines in a tab that is not shown (those that came in this game run)
    int unread(const Feed& fd) const {
        int n = 0;
        for (const Msg& m : fd.all)
            if (m.n > fd.seen && m.at != 0) ++n;
        return n;
    }

    // Reads one message feed file (Messages, Battle, Loot) when it changed; true when it did.
    bool read_file(Feed& fd, uint64_t now, bool chat) {
        const std::wstring file = g_flamekit_dir + fd.file;
        const uint64_t st = file_stamp(file);
        if (st == fd.stamp) return false;
        FILE* fp = _wfsopen(file.c_str(), L"rb", _SH_DENYNO);
        if (!fp) return false;
        std::vector<Msg> list;
        bool complete = false;
        char line[1024];
        while (fgets(line, sizeof line, fp)) {
            line[std::strcspn(line, "\r\n")] = 0;
            if (std::strcmp(line, "end") == 0) {
                complete = true;
                break;
            }
            Msg m;
            unsigned rgb = 0;
            int used = 0;
            if (sscanf_s(line, "m %d %6x %n", &m.n, &rgb, &used) == 2 && used > 0) {
                m.r = static_cast<uint8_t>(rgb >> 16), m.g = static_cast<uint8_t>(rgb >> 8), m.b = static_cast<uint8_t>(rgb);
                m.text = widen(line + used);
                list.push_back(std::move(m));
            } else if (chat && sscanf_s(line, "p %d %n", &m.n, &used) == 1 && used > 0) {
                // (0.15.112) a player's chat line: "p <n> <name>\t<text>", in the player's colour (player_style, the one
                // place the colour is worked out: the Party window's and the minimap's too)
                const char* name = line + used;
                const char* tab_c = std::strchr(name, '\t');
                if (!tab_c) continue;
                const PlayerStyle ps = player_style(std::string(name, tab_c));
                m.r = ps.r, m.g = ps.g, m.b = ps.b;
                m.text = widen(tab_c + 1);
                list.push_back(std::move(m));
            }
        }
        fclose(fp);
        if (!complete) return false;
        fd.stamp = st;
        int top = 0;
        for (const Msg& m : list) top = std::max(top, m.n);
        const bool reset = top < fd.newest;  // the Lua part was loaded again: its numbers start again at 1
        if (reset) fd.seen = 0;
        std::unordered_map<int, const Msg*> old;  // (0.15.377) by number: the Battle tab keeps up to 1000
        old.reserve(fd.all.size());
        for (const Msg& o : fd.all) old[o.n] = &o;
        for (Msg& m : list) {
            const auto it = old.find(m.n);
            if (it != old.end() && it->second->text == m.text) m.at = it->second->at;
            else m.at = fd.first ? 0 : (reset || m.n > fd.newest) ? now : 0;
        }
        if (fd.first) fd.seen = top;
        fd.first = false;
        fd.newest = top;
        fd.all = std::move(list);
        FK_LOG(fklog::kDebug, "messages: %d in %ls, newest %d", static_cast<int>(fd.all.size()), fd.file, fd.newest);
        return true;
    }

    void draw_title_extra(int left, int width) override {
        // the tabs: "Chat", "Battle (12)", "Loot" (0.15.377); the shown one lit
        int x = left;
        for (int i = 0; i < 3; ++i) {
            const Feed& fd = feeds[i];
            std::wstring label = fd.label;
            const int u = i == tab ? 0 : unread(fd);
            if (u > 0) label += L" (" + std::to_wstring(u) + L")";
            const int tw = little.width(label) + 14;
            if (x + tw > width) {
                tab_r[i] = RECT{};
                continue;
            }
            tab_r[i] = {x, 4, x + tw, kHead - 4};
            const bool over = g_pointer_mode && mouse_x >= tab_r[i].left && mouse_y >= tab_r[i].top && mouse_x < tab_r[i].right && mouse_y < tab_r[i].bottom;
            if (i == tab) box(x, 4, x + tw, kHead - 4, 70, 90, 130, 1.0f);
            else box(x, 4, x + tw, kHead - 4, over ? 60.0f : 42.0f, over ? 64.0f : 46.0f, over ? 76.0f : 56.0f, 1.0f);
            little.draw(canvas, x + 7, 7, label, i == tab ? 245 : u > 0 ? 255 : 200, i == tab ? 245 : u > 0 ? 210 : 200, i == tab ? 250 : u > 0 ? 120 : 210);
            x += tw + 4;
        }
    }

    bool title_click(int x, int y) override {
        for (int i = 0; i < 3; ++i) {
            const RECT& r = tab_r[i];
            if (r.right > r.left && x >= r.left && y >= r.top && x < r.right && y < r.bottom) {
                if (i != tab) {
                    feeds[tab].seen = feeds[tab].newest;
                    tab = i;
                    stick = true;
                    shown_tab = -1;  // shown again from the new tab
                    FK_LOG(fklog::kInfo, "messages window: tab %ls", feeds[i].label);
                }
                feeds[i].seen = feeds[i].newest;
                return true;
            }
        }
        return false;
    }

    int hover_tab = -1;
    bool content_hover(int x, int y) override {  // the tabs light under the pointer (mouse_x, mouse_y: the window's)
        int h = -1;
        for (int i = 0; i < 3; ++i) {
            const RECT& r = tab_r[i];
            if (r.right > r.left && mouse_x >= r.left && mouse_y >= r.top && mouse_x < r.right && mouse_y < r.bottom) h = i;
        }
        if (h == hover_tab) return false;
        hover_tab = h;
        return true;
    }

    bool refresh(const Frame& f) override {
        bool keyed = false;
        if (g_messages_toggle.exchange(false) && f.in_world) {  // its key shows and hides it (0.15.123)
            LayoutEntry& le = lay();
            le.hidden = !le.hidden;
            g_layout.save();
            keyed = true;
            FK_LOG(fklog::kInfo, "messages window: %s (its key)", le.hidden ? "hidden" : "shown");
        }
        bool counts = px_now() != lines_px;  // (0.15.403) the size changed in the Settings tab: laid out again
        bool shown_changed = false;  // the shown tab's file brought new lines
        if (f.now >= next_read) {
            next_read = f.now + 250;
            for (int i = 0; i < 3; ++i)
                if (read_file(feeds[i], f.now, i == 0)) {
                    if (i != tab) counts = true;  // another tab's count changed
                    else shown_changed = true;
                }
        }
        Feed& fd = feeds[tab];
        fd.seen = fd.newest;  // the shown tab has nothing new
        std::vector<size_t> want;  // the last 5, or 10 while the pointer is out; all when it has a height (the player's or its default)
        const size_t n = given_h() > 0 ? fd.all.size() : g_pointer_mode ? kAll : kNew;
        for (size_t i = fd.all.size() > n ? fd.all.size() - n : 0; i < fd.all.size(); ++i) want.push_back(i);
        // (2026-12-03, owner 12:05 "its not update the window render": the Loot tab stood still while new lines came)
        // a full tab (the Lua part keeps the last 300 lines) has the same indices before and after a new line, so the
        // indices alone said "nothing changed" and the window kept the old lines: a new line in the shown tab is a change
        if (want == shown && shown_tab == tab && !shown_changed) {
            if (stick && lay().h > 0 && scroll < max_scroll) {  // sized just now: to the newest
                scroll = max_scroll;
                return true;
            }
            return counts || keyed;
        }
        shown = std::move(want);
        shown_tab = tab;
        if (stick) scroll = 1 << 28;  // to the newest (draw_all keeps it in range)
        return true;
    }

    int content_height(int width) override {
        lines.clear();
        const Feed& fd = feeds[tab];
        for (size_t i : shown)  // each message wrapped to the width, words kept whole where they can be
            if (i < fd.all.size())
                for (std::wstring& l : wrap_words(lines_font(), fd.all[i].text, width - 20)) lines.push_back({i, std::move(l)});
        lines_font();
        return std::max<int>(1, static_cast<int>(lines.size())) * line_h() + static_cast<int>(shown.size()) * 2 + 4;
    }

    void draw_content(int top, int width) override {
        int y = top;
        const Feed& fd = feeds[tab];
        TextPainter& lt = lines_font();
        if (lines.empty())
            lt.draw(canvas, 10, y,
                        tab == 0 ? L"No messages yet"
                        : tab == 1 ? L"No battle lines yet (Settings tab, Messages: Battle messages)"
                                   : L"No loot lines yet (Settings tab, Auto Loot)",
                        140, 145, 155);
        size_t last = static_cast<size_t>(-1);
        for (const auto& [i, l] : lines) {
            if (i >= fd.all.size()) continue;
            const Msg& m = fd.all[i];
            if (i != last && last != static_cast<size_t>(-1)) y += 2;  // a little room between two messages
            last = i;
            lt.draw(canvas, 10, y, l, m.r, m.g, m.b);
            y += line_h();
        }
    }
};

// ---- the PvP Leaderboard (0.15.95, owner) ----
// A pinned window: the players ranked by their kills of other players, with how often each one died to another player.
// From features/leaderboard.lua in emf\mods\flamekit\ui_board.dat: "source server|none", "r <rank> <kills> <deaths>
// <you 0|1> <name>" (tab separated, best first), "end". Its key (setting board_window_key, F5) shows and hides it;
// hidden until that key is pressed the first time (it has no line in ui_layout.txt yet). Names in each player's colour
// (the Party window's and the minimap's), your own row lit.
struct BoardLayer : PinnedLayer {
    struct Row {
        int rank = 0, kills = 0, deaths = 0;
        bool you = false;
        std::wstring name;
        PlayerStyle style{};
    };
    std::vector<Row> rows;
    bool from_server = false, known = false;
    uint64_t stamp = 0, next_read = 0, next_ask = 0;
    static constexpr int kLine = 22;

    BoardLayer() : PinnedLayer("board", L"PvP Leaderboard", 640) {  // centred
        hide_in_menus = true;
        def_center = true;
        def_y_pt = 2278;
        default_h = 361;
        default_hidden = true;
    }
    uint32_t hotkey() const override { return settings().board_vk; }

    // Reads ui_board.dat (the PvP Leaderboard) when it changed; true when it did.
    bool read_file() {
        const std::wstring file = g_flamekit_dir + L"ui_board.dat";
        const uint64_t st = file_stamp(file);
        if (st == stamp) return false;
        FILE* fp = _wfsopen(file.c_str(), L"rb", _SH_DENYNO);
        if (!fp) return false;
        std::vector<Row> got;
        bool complete = false, server = false;
        char line[512];
        while (fgets(line, sizeof line, fp)) {
            line[std::strcspn(line, "\r\n")] = 0;
            if (std::strcmp(line, "end") == 0) {
                complete = true;
                break;
            }
            if (std::strcmp(line, "source server") == 0) server = true;
            Row r;
            int you = 0, used = 0;
            if (sscanf_s(line, "r\t%d\t%d\t%d\t%d\t%n", &r.rank, &r.kills, &r.deaths, &you, &used) == 4 && used > 0) {
                r.you = you != 0;
                r.name = widen(line + used);
                r.style = player_style(line + used);
                got.push_back(std::move(r));
            }
        }
        fclose(fp);
        if (!complete) return false;
        stamp = st;
        rows = std::move(got);
        from_server = server;
        known = true;
        FK_LOG(fklog::kDebug, "leaderboard: ui_board.dat read: %d row(s)%s", static_cast<int>(rows.size()), server ? "" : " (no board from the server)");
        return true;
    }

    bool refresh(const Frame& f) override {
        bool again = false;
        bool asked = false;  // (0.15.96) the Experimental window's "Leaderboard" button (features/experimental.lua)
        if (f.now >= next_ask) {
            next_ask = f.now + 100;
            const std::wstring req = g_flamekit_dir + L"ui_board_toggle.request";
            if (GetFileAttributesW(req.c_str()) != INVALID_FILE_ATTRIBUTES) {
                DeleteFileW(req.c_str());
                asked = true;
            }
        }
        if ((g_board_toggle.exchange(false) || asked) && f.in_world) {
            LayoutEntry& e = lay();
            e.hidden = !e.hidden;
            g_layout.save();
            FK_LOG(fklog::kInfo, "leaderboard: %s (%s)", e.hidden ? "hidden" : "shown", asked ? "the Experimental window's button" : "its key");
            again = true;
        }
        if (f.now >= next_read) {
            next_read = f.now + 500;
            if (read_file()) again = true;
        }
        return again;
    }

    int content_height(int width) override {
        return rows.empty() ? kLine + 6 : static_cast<int>(rows.size() + 1) * kLine + 6;
    }

    void draw_content(int top, int width) override {
        if (rows.empty()) {
            const wchar_t* t = !known ? L"Waiting for the server..." : !from_server ? L"This server does not run FlameKit's PvP Leaderboard"
                                                                                      : L"No PvP kills yet";
            little.draw(canvas, 10, top + 3, t, 140, 145, 155);
            return;
        }
        const int col_deaths = width - 12, col_kills = width - 72;  // right edges of the number columns
        auto right = [&](int edge, int y, const std::wstring& t, float r, float g, float b) { little.draw(canvas, edge - little.width(t), y, t, r, g, b); };
        int y = top + 2;
        little.draw(canvas, 10, y, L"#", 150, 155, 170);
        little.draw(canvas, 40, y, L"Player", 150, 155, 170);
        right(col_kills, y, L"Kills", 150, 155, 170);
        right(col_deaths, y, L"Deaths", 150, 155, 170);
        box(8, y + kLine - 4, width - 8, y + kLine - 3, 90, 96, 110, 0.9f);
        y += kLine;
        for (const Row& r : rows) {
            if (r.you) box(4, y - 2, width - 4, y + kLine - 4, 70, 90, 130, 0.45f);
            const bool top3 = r.rank <= 3;
            const float rr = r.rank == 1 ? 255 : r.rank == 2 ? 215 : r.rank == 3 ? 220 : 200;
            const float rg = r.rank == 1 ? 210 : r.rank == 2 ? 220 : r.rank == 3 ? 150 : 200;
            const float rb = r.rank == 1 ? 80 : r.rank == 2 ? 230 : r.rank == 3 ? 90 : 205;
            little.draw(canvas, 10, y, std::to_wstring(r.rank), top3 ? rr : 200.0f, top3 ? rg : 200.0f, top3 ? rb : 205.0f);
            std::wstring name = r.name;
            const int room = col_kills - 48 - 40;
            while (name.size() > 3 && little.width(name) > room) {
                name.resize(name.size() - 2);
                name.back() = L'…';
            }
            little.draw(canvas, 40, y, name, r.style.r, r.style.g, r.style.b);
            right(col_kills, y, std::to_wstring(r.kills), 235, 225, 205);
            right(col_deaths, y, std::to_wstring(r.deaths), 235, 225, 205);
            y += kLine;
        }
    }
};

std::string version_in(const std::wstring& mod_json);  // (the monitor's, further down)

// ---- the Notices window (since 0.15.54): warnings and short news ----
// From the Lua part (kit.notice in core/kit.lua) in emf\mods\flamekit\ui_notices.dat: "n <tag> <rrggbb> <text>" lines,
// then "end". A warning stays until the feature that set it takes it back (the owner, 0.15.53: the Auto-Collect warning
// got lost among the messages); short news (0.15.114: the server's state, an older server) goes by itself after 10 s
// (the Lua part takes it back). This DLL adds its own short news: a new update downloaded (green, 10 s, from
// UpdateDialog). With the pointer out each notice has an x that closes it (0.15.114, owner): it stays closed while the
// same notice is up; a notice that comes back later shows again. No title bar: in pointer mode it is dragged anywhere
// and sized at its lower right corner; its place is kept in ui_layout.txt as "notices". Shown only while there is a
// notice, hidden in the game's menus.
struct NoticeLayer : PinnedLayer {
    struct Note {
        std::string tag;
        uint8_t r = 255, g = 90, b = 80;
        std::wstring text;
        std::wstring key() const { return widen(tag) + L"\x1f" + text; }
    };
    std::vector<Note> from_file;  // what ui_notices.dat says
    std::vector<Note> notes;      // what is shown: the file's and this DLL's own, less the closed ones
    std::unordered_set<std::wstring> closed;  // closed with their x (Note::key)
    std::vector<std::pair<size_t, std::wstring>> lines;  // (note index, a wrapped line)
    std::vector<std::pair<RECT, size_t>> closers;         // each shown note's x (canvas coordinates)
    uint64_t stamp = 0, next_read = 0;
    bool was_pointer_out = false;
    static constexpr int kLine = 21, kBar = 4, kX = 16;

    // The Notices window: no title bar, hidden in menus, grows with its notices, top centre.
    NoticeLayer() : PinnedLayer("notices", L"Notices", 640) {
        headless = true;
        kHead = 0;
        hide_in_menus = true;
        fit_height = true;  // grows with each new notice
        def_center = true;  // top centre
        def_y_pt = 963;
    }

    bool active(const Frame& f) override { return f.in_world && !notes.empty() && !(hide_in_menus && f.in_menu); }

    // The notices to show: those in the file that the player has not closed (a closed one may come back when it is new).
    void rebuild(uint64_t) {
        std::vector<Note> list;
        for (const Note& n : from_file)
            if (!closed.count(n.key())) list.push_back(n);
        // a closed notice that is no longer up may show again if it comes back
        for (auto it = closed.begin(); it != closed.end();) {
            bool up = false;
            for (const Note& n : from_file) up = up || n.key() == *it;
            it = up ? std::next(it) : closed.erase(it);
        }
        notes = std::move(list);
    }

    // Reads ui_notices.dat when it changed; true when it did.
    bool read_file() {
        const std::wstring file = g_flamekit_dir + L"ui_notices.dat";
        const uint64_t st = file_stamp(file);
        if (st == stamp) return false;
        std::vector<Note> list;
        bool complete = st == 2;  // no file: no notices
        if (FILE* fp = st == 2 ? nullptr : _wfsopen(file.c_str(), L"rb", _SH_DENYNO)) {
            char line[1024];
            while (fgets(line, sizeof line, fp)) {
                line[std::strcspn(line, "\r\n")] = 0;
                if (std::strcmp(line, "end") == 0) {
                    complete = true;
                    break;
                }
                char tag[64] = "";
                unsigned rgb = 0;
                int used = 0;
                if (sscanf_s(line, "n %63s %6x %n", tag, static_cast<unsigned>(sizeof tag), &rgb, &used) == 2 && used > 0) {
                    Note n;
                    n.tag = tag;
                    n.r = static_cast<uint8_t>(rgb >> 16), n.g = static_cast<uint8_t>(rgb >> 8), n.b = static_cast<uint8_t>(rgb);
                    n.text = widen(line + used);
                    list.push_back(std::move(n));
                }
            }
            fclose(fp);
        }
        if (!complete) return false;  // half written: read again later
        stamp = st;
        from_file = std::move(list);
        FK_LOG(fklog::kInfo, "notices: %d from the Lua part", static_cast<int>(from_file.size()));
        return true;
    }

    bool refresh(const Frame& f) override {
        bool again = false;
        if (was_pointer_out != g_pointer_mode) {  // the x buttons come and go with the pointer
            was_pointer_out = g_pointer_mode;
            again = true;
        }
        if (f.now >= next_read) {
            next_read = f.now + 250;
            if (read_file()) again = true;
        }
        if (again) rebuild(f.now);
        return again;
    }

    bool press(int x, int y) override {
        for (const auto& [r, i] : closers) {
            if (x < r.left || y < r.top || x >= r.right || y >= r.bottom || i >= notes.size()) continue;
            closed.insert(notes[i].key());
            FK_LOG(fklog::kInfo, "notices: '%s' closed with its x", notes[i].tag.c_str());
            rebuild(GetTickCount64());
            dirty = true;
            return true;
        }
        return false;
    }

    int content_height(int width) override {
        lines.clear();
        const int room = width - 24 - kBar - (g_pointer_mode ? kX + 6 : 0);  // the x takes room only while it is there
        for (size_t i = 0; i < notes.size(); ++i) {  // each notice wrapped to the width, words kept whole
            if (notes[i].text.empty()) continue;
            for (std::wstring& l : wrap_words(text, notes[i].text, room)) lines.push_back({i, std::move(l)});
        }
        return static_cast<int>(lines.size()) * kLine + static_cast<int>(notes.empty() ? 0 : notes.size() - 1) * 8 + 4;
    }

    void draw_content(int top, int width) override {
        closers.clear();
        int y = top;
        size_t last = static_cast<size_t>(-1);
        int from = y;
        auto bar = [&](size_t i, int y0, int y1) {
            if (i < notes.size()) box(6, y0, 6 + kBar, y1, notes[i].r, notes[i].g, notes[i].b, 1.0f);  // the notice's colour, at its left
        };
        for (const auto& l : lines) {
            if (l.first != last) {
                if (last != static_cast<size_t>(-1)) {
                    bar(last, from, y);
                    y += 8;
                }
                last = l.first;
                from = y;
                if (g_pointer_mode) {  // its x, at the right of its first line
                    const RECT r{width - kX - 6, y + 2, width - 6, y + 2 + kX};
                    box(r.left, r.top, r.right, r.bottom, 60, 62, 72, 1.0f);
                    little.draw(canvas, r.left + (kX - little.width(L"×")) / 2, r.top, L"×", 235, 235, 240);
                    closers.push_back({r, l.first});
                }
            }
            const Note& n = notes[l.first];
            text.draw(canvas, 14 + kBar, y, l.second, n.r, n.g, n.b);
            y += kLine;
        }
        if (last != static_cast<size_t>(-1)) bar(last, from, y);
    }
};

// ---- item tiles: the same everywhere in FlameKit's UI ----
// An Enshrouded item in FlameKit's UI is a tile: its icon on its rarity's colour (WindowLayer::tile) and, under the
// pointer, this tooltip. The details come from the Lua part (core/items.lua items.tip), so the DLL never reads the game
// for them: the Auto Junk List's B and J lines (ui_list.dat) and any tab's item rows ("r i ..." in ui_tabs.dat).
struct ItemTip {
    std::wstring name;     // the game's name in the player's language
    int rarity = -1;       // 0 Common .. 4 Legendary, -1 not known
    std::wstring level;    // item level: "12" or "12-14", "" not known
    std::wstring type;     // "Material", "Ammunition, Arrows", ...
    int count = 0;         // how many the player carries (shown on the tile itself, not in the tooltip)
    std::wstring command;  // the debug name, for chat commands
    std::wstring hint;     // what a click does, dimmed at the bottom
};
constexpr uint8_t kRarityRgb[5][3] = {{217, 212, 199}, {95, 211, 95}, {79, 163, 255}, {181, 107, 255}, {255, 180, 60}};
const wchar_t* const kRarityName[5] = {L"Common", L"Uncommon", L"Rare", L"Epic", L"Legendary"};

// Draws an item's tooltip near the pointer (mx, my), kept inside a canvas of w x h: the name in its rarity's colour, then
// item level, rarity, type, the command name and the hint; a frame in the rarity's colour.
void draw_item_tip(Canvas& c, TextPainter& text, int mx, int my, int w, int h, const ItemTip& t) {
    const bool known = t.rarity >= 0 && t.rarity < 5;
    const uint8_t* rc = known ? kRarityRgb[t.rarity] : kRarityRgb[0];
    struct Line {
        std::wstring s;
        float r, g, b;
    };
    std::vector<Line> lines;
    lines.push_back({t.name.empty() ? t.command : t.name, static_cast<float>(rc[0]), static_cast<float>(rc[1]), static_cast<float>(rc[2])});
    if (!t.level.empty()) lines.push_back({L"Item level " + t.level, 225, 225, 230});
    if (known) lines.push_back({std::wstring(L"Rarity: ") + kRarityName[t.rarity], 225, 225, 230});
    if (!t.type.empty()) lines.push_back({L"Type: " + t.type, 225, 225, 230});
    if (!t.command.empty()) lines.push_back({L"Command name: " + t.command, 140, 145, 155});
    if (!t.hint.empty()) lines.push_back({t.hint, 160, 190, 230});
    int tw = 0;
    for (const Line& l : lines) tw = std::max(tw, text.width(l.s));
    tw += 20;
    const int th = 22 * static_cast<int>(lines.size()) + 12;
    const int x0 = std::clamp(mx + 16, 0, std::max(0, w - tw)), y0 = std::clamp(my + 20, 0, std::max(0, h - th));
    for (int y = y0; y < y0 + th; ++y)
        for (int x = x0; x < x0 + tw; ++x) c.blend(x, y, 24, 25, 30, 0.97f);
    for (int x = x0; x < x0 + tw; ++x) {  // the frame in the rarity's colour
        c.blend(x, y0, rc[0], rc[1], rc[2], 1.0f);
        c.blend(x, y0 + th - 1, rc[0], rc[1], rc[2], 1.0f);
    }
    for (int y = y0; y < y0 + th; ++y) {
        c.blend(x0, y, rc[0], rc[1], rc[2], 1.0f);
        c.blend(x0 + tw - 1, y, rc[0], rc[1], rc[2], 1.0f);
    }
    int ly = y0 + 6;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i == lines.size() - 1 && !t.hint.empty()) ly += 4;  // a little room before the hint
        text.draw(c, x0 + 10, ly, lines[i].s, lines[i].r, lines[i].g, lines[i].b);
        ly += 22;
    }
}
std::string read_text(const std::wstring& path, size_t max);

// ---- README.md, for the window's About tab (0.15.192, owner; it was the About window of 0.15.103) ----
// README.md from FlameKit's repository on GitHub (raw.githubusercontent.com, branch main), fetched on its own thread
// each time the About tab is opened. Markdown is shown plainly: headings in gold, ** and ` left out, bullets as dots,
// table rows as their cells.
struct ReadmeFetch {
    std::mutex lock;
    bool busy = false, done = false, failed = false;
    std::string text;
};
ReadmeFetch g_readme;

struct Readme {
    struct Line {
        std::wstring text;
        bool head = false;
    };
    std::vector<Line> source, lines;  // source: README's lines, cleaned; lines: wrapped to the box
    bool have_text = false;
    int wrapped_w = -1;

    // Downloads the README from the repository in the background (once at a time).
    static void fetch() {
        {
            std::lock_guard<std::mutex> l(g_readme.lock);
            if (g_readme.busy) return;
            g_readme.busy = true;
            g_readme.done = false;
        }
        std::thread([] {
            std::vector<uint8_t> raw;
            const bool ok = web_update::fetch(L"/9chars/FlameKit/main/README.md", raw, nullptr);
            std::lock_guard<std::mutex> l(g_readme.lock);
            g_readme.busy = false;
            g_readme.done = true;
            g_readme.failed = !ok || raw.empty();
            g_readme.text.assign(raw.begin(), raw.end());
            FK_LOG(ok ? fklog::kInfo : fklog::kWarn, "about: README.md %s (%d bytes)", ok ? "fetched" : "could NOT be fetched", static_cast<int>(raw.size()));
        }).detach();
    }

    // Text without markdown's ** and ` marks.
    static std::wstring strip(std::wstring t) {
        for (const wchar_t* cut : {L"**", L"`"}) {
            for (size_t at; (at = t.find(cut)) != std::wstring::npos;) t.erase(at, std::wcslen(cut));
        }
        return t;
    }

    // Turns the README's markdown into lines (headings marked), for the About tab.
    void take_text(const std::string& md) {
        source.clear();
        size_t at = 0;
        while (at <= md.size()) {
            size_t nl = md.find('\n', at);
            if (nl == std::string::npos) nl = md.size();
            std::string l = md.substr(at, nl - at);
            at = nl + 1;
            if (!l.empty() && l.back() == '\r') l.pop_back();
            std::wstring t = widen(l);
            Line out;
            if (!t.empty() && t[0] == L'#') {
                size_t k = t.find_first_not_of(L'#');
                out.head = true;
                t = k == std::wstring::npos ? L"" : t.substr(k);
                while (!t.empty() && t[0] == L' ') t.erase(0, 1);
            } else if (t.rfind(L"- ", 0) == 0 || t.rfind(L"* ", 0) == 0) {
                t = L"\u2022 " + t.substr(2);
            } else if (!t.empty() && t[0] == L'|') {
                if (t.find(L"---") != std::wstring::npos) continue;  // a table's line under its head
                std::wstring row;
                size_t p = 1;
                while (p < t.size()) {
                    size_t q = t.find(L'|', p);
                    if (q == std::wstring::npos) q = t.size();
                    std::wstring cell = t.substr(p, q - p);
                    while (!cell.empty() && cell.front() == L' ') cell.erase(0, 1);
                    while (!cell.empty() && cell.back() == L' ') cell.pop_back();
                    if (!cell.empty()) row += (row.empty() ? L"" : L"  \u2013  ") + cell;
                    p = q + 1;
                }
                t = row;
            }
            out.text = strip(t);
            source.push_back(std::move(out));
        }
        while (!source.empty() && source.back().text.empty()) source.pop_back();
        have_text = true;
        wrapped_w = -1;
    }

    // Wraps the README's lines to `width` pixels (again only when the width changed).
    void wrap(TextPainter& text, TextPainter& head, int width) {
        if (wrapped_w == width) return;
        wrapped_w = width;
        lines.clear();
        for (const Line& src : source) {
            TextPainter& tp = src.head ? head : text;
            if (src.text.empty()) {
                lines.push_back({L"", false});
                continue;
            }
            const bool bullet = src.text.rfind(L"\u2022 ", 0) == 0;  // its next lines start under the text, not the dot
            for (std::wstring& l : wrap_words(tp, src.text, width, bullet ? L"  " : L"")) lines.push_back({std::move(l), src.head});
        }
    }
};

// ---- FlameKit's window: a tab per feature ----
// This layer only draws and takes clicks: it never reads the game. What it shows comes from the Lua part
// (features/native_ui.lua), and every click goes back to the Lua part as a line in emf\mods\flamekit\ui_actions.txt;
// the Lua part does exactly what the old panel's buttons do. Each file has one writer; native_ui.lua describes them:
//   ui_tabs.dat   the tabs, and the rows of the tab shown (the same rows the old panel draws, from the feature's
//                 panel(world)): headings, texts, buttons, separators, drawn here by one general row drawer
//   ui_list.dat   the Auto Junk List tab's own view: the bag and the junk list as icons, Auto, Dump Junk, Drop/Delete
// EMF has no channel between a native mod and a Lua mod yet (EMF_REQUESTS.md, 8): when it has, only the read_* and
// act functions change. F4 (window_key, while the game is in front) opens the window and it takes the keyboard and mouse; F6 or
// Esc closes it, and so does another window taking the front (Alt+Tab). Long tabs show in pages, never scroll.
struct WindowLayer : Layer {
    bool stays_in_build() const override { return true; }  // see g_build_hide
    const char* name() const override { return "FlameKit window"; }
    struct Entry {
        uint32_t id = 0;    // item id; 0: the game does not know the item (a grey square)
        int count = 0;      // how many you carry
        std::string key;    // the game's debug name: what the Lua part knows the item by
        std::wstring name;  // the game's own name for it
        int rarity = -1;    // the item tile's details (core/items.lua items.tip): for the tooltip
        std::wstring level, type;
    };
    struct Tab {
        std::string id;
        std::wstring title;
    };
    struct Opt {  // the Auto Junk List's own settings, as buttons on its view ("P" lines of ui_list.dat)
        std::string key;  // what a click sends back: "opt <key>"
        bool lit = false;
        std::wstring label, tip;  // the tooltip: the setting's help from mod.json
    };
    struct ListOpt {  // one entry of a drop-down's list (0.15.73)
        int number = 0;   // what a click sends, as a row button's number; 0 for a heading
        bool heading = false, selected = false, has_colour = false;
        uint8_t r = 0, g = 0, b = 0;
        std::wstring label;
    };
    struct Row {
        char kind = 't';  // h heading, t text, b button, s separator, l a label on a line of buttons, d a drop-down
        bool same = false, selected = false, disabled = false, dim = false;
        bool has_colour = false;
        uint8_t r = 0, g = 0, b = 0;
        int number = 0;  // a button's number in its generation
        std::wstring text, tip;
        // an item tile (kind i): the item and its details for the tooltip
        uint32_t item = 0;
        int count = 0, rarity = -1;
        std::wstring level, type, command;
        std::vector<ListOpt> list;  // a drop-down's entries (kind d)
    };
    static constexpr wchar_t kRedLine = L'\x01';  // at the start of a tooltip's paragraph: drawn in red
    enum Kind { kBagItem, kJunkItem, kAuto, kDump, kDrop, kDropOption, kBagPrev, kBagNext, kJunkPrev, kJunkNext, kTab, kRowButton, kRowPrev, kRowNext, kCheckUpdates, kPinShow, kPinReset, kHideBuild, kScrollTrack, kScrollThumb, kClose, kOpt, kRowItem, kListBox, kListOpt, kChangeLog, kWinKey, kWinToggle, kMapShow, kMapReset, kResetAll, kWinPtrKey, kEmfUpdate };
    struct Hit {
        RECT r;
        Kind kind;
        size_t index;
        const std::wstring* tip = nullptr;
        const Row* row = nullptr;  // an item tile of a tab of rows: its details for the tooltip
    };
    static constexpr int kIcon = 64, kGap = 8, kPad = 16, kTitle = 32, kGrip = 16, kBarW = 10;
    static constexpr int kDefW = 895, kDefH = 860, kMinW = 560, kMinH = 440;
    // The window's size and layout now (lay_out). They were constants before the window could be resized (0.15.28),
    // hence the k names. The size comes from ui_layout.txt ("window"), else the default.
    int kW = kDefW, kH = kDefH;
    int kTop = 82;  // where a tab's content starts: under the title bar and the tab rows
    int kCols = 10, kBagRows = 5, kJunkRows = 4, kBagHead = 0, kBagTop = 0, kJunkHead = 0, kJunkTop = 0;
    std::wstring warning;            // the Auto Junk List's warning (ui_list.dat "W"), drawn in red over the bag; empty: none
    std::vector<std::wstring> warning_lines;
    int warning_y = 0;
    int kViewTop = 0, kViewBottom = 0;  // a tab of rows: the part of the window it scrolls in
    std::vector<RECT> tab_r;           // where each tab is in the tab rows
    RECT close_r{};
    enum WinDrag { kStill, kMoving, kSizing } win_drag = kStill;
    POINT win_grab{};
    std::string version;  // FlameKit's version, for the title bar (mod.json)

    bool open = false, close_asked = false, dirty = true, drop_open = false;
    bool key_toggle_pending = false;
    uint64_t last_toggle = 0;  // when the window key last opened or closed the window (GetTickCount64)
    // the tabs
    std::vector<Tab> tabs;
    std::string current;                  // the tab shown: the first one the first time in a game, after that the last one
    std::string viewing;                  // what the Lua part was last told it shows ("" none)
    std::string rows_of;                  // the tab the rows belong to
    uint64_t generation = 0;
    std::vector<Row> rows;
    size_t rows_page = 0;
    int list_open = -1, list_scroll = 0;  // the drop-down that is open (its row number), and how far its list is scrolled
    RECT list_r{};                        // where the open list is
    int rows_scroll = 0, max_scroll = 0;  // a tab of rows: how far it is scrolled down (pixels), and how far it can be
    bool thumb_drag = false;
    int thumb_grab = 0;
    RECT track_r{}, thumb_r{};
    // the Auto Junk List tab
    std::vector<Entry> bag, junk;
    // what the player just moved, while the window is open: a gold frame on it, and its list goes to its page
    std::unordered_set<std::string> moved_junk, moved_bag;
    std::string show_junk, show_bag;  // just moved: go to its page once the new list is read
    uint64_t next_open_check = 0;
    std::vector<Opt> opts;
    int opts_y = 0;  // where the option buttons are: beside Auto / Dump Junk / Drop when they fit, else a line under them
    bool auto_on = false, delete_junk = false;
    size_t bag_page = 0, junk_page = 0;
    int mouse_x = -1, mouse_y = -1;
    std::vector<Hit> hits;
    std::vector<std::string> actions;
    uint64_t last_action = 0, list_stamp = 0, tabs_stamp = 0;
    TextPainter text, head;  // head: the About tab's README headings
    bool fonts = false;
    Readme readme;  // the About tab (0.15.192): README.md, fetched each time the tab is opened
    std::wstring readme_status;
    std::unordered_map<uint32_t, std::vector<uint8_t>> pictures;  // an empty one: no picture to be had

    WindowLayer() {
        // the clicks already in ui_actions.txt (from an earlier game): new numbers start above them
        if (FILE* fp = _wfsopen((g_flamekit_dir + L"ui_actions.txt").c_str(), L"rb", _SH_DENYNO)) {
            char line[512];
            while (fgets(line, sizeof line, fp)) last_action = std::max<uint64_t>(last_action, std::strtoull(line, nullptr, 10));
            fclose(fp);
        }
    }

    static uint64_t stamp_of(const std::wstring& file) { return file_stamp(file); }

    // Reads ui_list.dat. False (and nothing changed) while the file is missing or half written.
    bool read_list() {
        FILE* fp = _wfsopen((g_flamekit_dir + L"ui_list.dat").c_str(), L"rb", _SH_DENYNO);
        if (!fp) return false;
        std::vector<Entry> b, j;
        std::vector<Opt> o;
        std::wstring warn;
        bool a = false, del = false, complete = false;
        char line[1024];
        while (fgets(line, sizeof line, fp)) {
            line[std::strcspn(line, "\r\n")] = 0;
            if (std::strcmp(line, "end") == 0) {
                complete = true;
                break;
            }
            char key[400] = "", action[16] = "";
            unsigned id = 0;
            int count = 0, on = 0, used = 0;
            if (sscanf_s(line, "O %d %15s", &on, action, static_cast<unsigned>(sizeof action)) == 2) {
                a = on != 0;
                del = std::strcmp(action, "delete") == 0;
            } else if ((line[0] == 'B' || line[0] == 'J') && line[1] == '\t') {  // an item tile: id, count, key, rarity, level, type, name
                std::vector<std::string> f;
                for (const char* at = line + 2;;) {
                    const char* tab = std::strchr(at, '\t');
                    f.emplace_back(at, tab ? static_cast<size_t>(tab - at) : std::strlen(at));
                    if (!tab) break;
                    at = tab + 1;
                }
                if (f.size() >= 7) {
                    Entry e;
                    e.id = static_cast<uint32_t>(std::strtoul(f[0].c_str(), nullptr, 16));
                    e.count = std::atoi(f[1].c_str());
                    e.key = f[2];
                    e.rarity = std::atoi(f[3].c_str());
                    e.level = widen(f[4]);
                    e.type = widen(f[5]);
                    e.name = widen(f[6]);
                    (line[0] == 'B' ? b : j).push_back(std::move(e));
                }
            } else if ((line[0] == 'B' || line[0] == 'J') &&
                       sscanf_s(line + 1, " %x %d %399s %n", &id, &count, key, static_cast<unsigned>(sizeof key), &used) == 3 && used > 0) {
                Entry e;  // the older form (before 0.15.36): no details
                e.id = id;
                e.count = count;
                e.key = key;
                e.name = widen(line + 1 + used);
                (line[0] == 'B' ? b : j).push_back(std::move(e));
            } else if (line[0] == 'W' && line[1] == '\t') {  // a warning over the bag, in red (since 0.15.49)
                warn = widen(line + 2);
            } else if (line[0] == 'P' && sscanf_s(line + 1, " %399s %d %n", key, static_cast<unsigned>(sizeof key), &on, &used) == 2 && used > 0) {
                const std::string rest = line + 1 + used;  // "<label><tab><tooltip>"
                const size_t tab = rest.find('\t');
                o.push_back({key, on != 0, widen(rest.substr(0, tab)), tab == std::string::npos ? std::wstring() : widen(rest.substr(tab + 1))});
            }
        }
        fclose(fp);
        if (!complete) {
            FK_LOG(fklog::kDebug, "window: ui_list.dat is half written, read again later");
            return false;
        }
        bag = std::move(b);
        junk = std::move(j);
        opts = std::move(o);
        warning = std::move(warn);
        auto_on = a;
        delete_junk = del;
        FK_LOG(fklog::kDebug, "window: ui_list.dat read: %d in the bag, %d on the junk list, auto %d, %s", static_cast<int>(bag.size()),
               static_cast<int>(junk.size()), auto_on, delete_junk ? "delete" : "drop");
        return true;
    }

    static std::wstring unescape(const std::string& s) {  // "\n" in the file is a line break
        std::string out;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == 'n') {
                out += '\n';
                ++i;
            } else {
                out += s[i];
            }
        }
        return widen(out);
    }

    // Reads ui_tabs.dat. False (and nothing changed) while the file is missing or half written.
    bool read_tabs() {
        FILE* fp = _wfsopen((g_flamekit_dir + L"ui_tabs.dat").c_str(), L"rb", _SH_DENYNO);
        if (!fp) return false;
        std::vector<Tab> t;
        std::vector<Row> r;
        std::string of;
        uint64_t gen = 0;
        bool complete = false;
        std::string line;
        char buf[4096];
        while (fgets(buf, sizeof buf, fp)) {
            line = buf;
            while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
            if (line == "end") {
                complete = true;
                break;
            }
            std::vector<std::string> f;
            for (size_t at = 0;;) {
                const size_t tab = line.find('\t', at);
                f.push_back(line.substr(at, tab == std::string::npos ? std::string::npos : tab - at));
                if (tab == std::string::npos) break;
                at = tab + 1;
            }
            if (f[0] == "tab" && f.size() >= 3) {
                t.push_back({f[1], widen(f[2])});
            } else if (f[0] == "view" && f.size() >= 3) {
                of = f[1];
                gen = std::strtoull(f[2].c_str(), nullptr, 10);
            } else if (f[0] == "r" && f.size() >= 10) {
                Row row;
                row.kind = f[1].empty() ? 't' : f[1][0];
                row.same = f[2] == "1";
                row.selected = f[3] == "1";
                row.disabled = f[4] == "1";
                row.dim = f[5] == "1";
                if (f[6].size() == 6) {
                    const unsigned long rgb = std::strtoul(f[6].c_str(), nullptr, 16);
                    row.has_colour = true;
                    row.r = static_cast<uint8_t>(rgb >> 16);
                    row.g = static_cast<uint8_t>(rgb >> 8);
                    row.b = static_cast<uint8_t>(rgb);
                }
                row.number = std::atoi(f[7].c_str());
                row.text = unescape(f[8]);
                row.tip = unescape(f[9]);
                if (row.kind == 'i' && f.size() >= 16) {  // an item tile
                    row.item = static_cast<uint32_t>(std::strtoul(f[10].c_str(), nullptr, 16));
                    row.count = std::atoi(f[11].c_str());
                    row.rarity = std::atoi(f[12].c_str());
                    row.level = widen(f[13]);
                    row.type = unescape(f[14]);
                    row.command = widen(f[15]);
                } else if (row.kind == 'i') {
                    row.kind = 't';
                } else if (row.kind == 'd') {  // a drop-down: each entry "<number>\x1f<h|o|s>\x1f<rrggbb|->\x1f<label>"
                    for (size_t k = 10; k < f.size(); ++k) {
                        const std::string& e = f[k];
                        const size_t a = e.find('\x1f'), b = a == std::string::npos ? a : e.find('\x1f', a + 1),
                                     c = b == std::string::npos ? b : e.find('\x1f', b + 1);
                        if (c == std::string::npos) continue;
                        ListOpt o;
                        o.number = std::atoi(e.substr(0, a).c_str());
                        o.heading = e[a + 1] == 'h';
                        o.selected = e[a + 1] == 's';
                        const std::string col = e.substr(b + 1, c - b - 1);
                        if (col.size() == 6) {
                            const unsigned long rgb = std::strtoul(col.c_str(), nullptr, 16);
                            o.has_colour = true;
                            o.r = static_cast<uint8_t>(rgb >> 16);
                            o.g = static_cast<uint8_t>(rgb >> 8);
                            o.b = static_cast<uint8_t>(rgb);
                        }
                        o.label = unescape(e.substr(c + 1));
                        row.list.push_back(std::move(o));
                    }
                }
                r.push_back(std::move(row));
            }
        }
        fclose(fp);
        if (!complete) return false;
        tabs = std::move(t);
        tabs.push_back({"windows", L"Windows"});  // this DLL's own tab: the pinned windows
        tabs.push_back({"about", L"About"});      // and this one: updates and README.md (0.15.192, owner: the last tab)
        if (of != rows_of || gen != generation) rows_page = of == rows_of ? rows_page : 0;
        if (of != rows_of) rows_scroll = 0;
        if (of != rows_of || list_open >= static_cast<int>(r.size()) || (list_open >= 0 && r[static_cast<size_t>(list_open)].kind != 'd')) list_open = -1;
        rows_of = of;
        generation = gen;
        rows = std::move(r);
        FK_LOG(fklog::kDebug, "window: ui_tabs.dat read: %d tab(s); rows of '%s' (generation %llu): %d", static_cast<int>(tabs.size()), rows_of.c_str(),
               generation, static_cast<int>(rows.size()));
        return true;
    }

    // A click, for the Lua part: "<what> <argument>". ui_actions.txt is written to a new file and then put in place of
    // the old one in one step, so the Lua part never reads half of it.
    void act(const std::string& what, const std::string& arg) {
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        const uint64_t ms = ((static_cast<uint64_t>(ft.dwHighDateTime) << 32 | ft.dwLowDateTime) - 116444736000000000ull) / 10000;
        last_action = std::max(ms, last_action + 1);
        actions.push_back(std::to_string(last_action) + " " + what + " " + arg);
        if (actions.size() > 16) actions.erase(actions.begin());
        std::string all;
        for (const std::string& line : actions) all += line + "\n";
        const std::wstring file = g_flamekit_dir + L"ui_actions.txt", tmp = file + L".tmp";
        bool ok = false;
        if (FILE* fp = _wfsopen(tmp.c_str(), L"wb", _SH_DENYNO)) {
            ok = fwrite(all.data(), 1, all.size(), fp) == all.size();
            ok = fclose(fp) == 0 && ok;
        }
        ok = ok && MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (ok) FK_LOG(fklog::kInfo, "window: click: %s %s (action %llu)", what.c_str(), arg.c_str(), last_action);
        else FK_LOG(fklog::kError, "window: click: %s %s: ui_actions.txt could not be written (error %lu)", what.c_str(), arg.c_str(), GetLastError());
    }

    // Tells the Lua part which generic tab is shown (it writes that tab's rows only then).
    void tell_view() {
        const std::string want = open && current != "loot_filter" && current != "windows" && current != "about" ? current : "";
        if (want == viewing) return;
        viewing = want;
        act("view", want.empty() ? "-" : want);
    }

    size_t pages(size_t n, int rows) const { return std::max<size_t>(1, (n + kCols * rows - 1) / (kCols * rows)); }

    // (2026-12-02) A FlameKit item's picture, kIcon x kIcon (straight colours): its own (block_icons.h: BC7, 256 x 256,
    // premultiplied like the game's own icons: the colours are divided back by the opacity) or its source item's from
    // the game's data files. False: not a FlameKit item, or no picture.
    bool fk_picture(uint32_t id, std::vector<uint8_t>& out) {
        const unsigned char* bc7 = nullptr;
        unsigned int src = 0;
        if (!fk_blocks_item_picture(id, &bc7, &src)) return false;
        if (bc7) {
            constexpr uint32_t kW = 256;
            std::vector<uint8_t> full(static_cast<size_t>(kW) * kW * 4, 0);
            for (uint32_t by = 0; by < kW / 4; ++by)
                for (uint32_t bx = 0; bx < kW / 4; ++bx)
                    bcdec_bc7(bc7 + (static_cast<size_t>(by) * (kW / 4) + bx) * 16, &full[(static_cast<size_t>(by) * 4 * kW + bx * 4) * 4],
                              static_cast<int>(kW * 4));
            for (size_t i = 0; i < full.size(); i += 4) {  // premultiplied -> straight
                const unsigned a = full[i + 3];
                if (a > 0 && a < 255)
                    for (int k = 0; k < 3; ++k) full[i + k] = static_cast<uint8_t>(std::min(255u, (full[i + k] * 255u + a / 2) / a));
            }
            ItemIcons::fit(full, kW, kW, kIcon, out);
            return true;
        }
        if (!src) return false;
        ItemMeta sm{};
        {
            std::lock_guard<std::mutex> l(g_item_meta_lock);
            const auto m = g_item_meta.find(src);
            if (m == g_item_meta.end()) return false;
            sm = m->second;
        }
        return game_files().icon(sm.guid, kIcon, out);
    }

    // An item's icon (read from the game's data and kept), or nullptr when it has none or is not known yet.
    const std::vector<uint8_t>* picture(uint32_t id) {
        if (id == 0) return nullptr;
        const auto have = pictures.find(id);
        if (have != pictures.end()) return have->second.empty() ? nullptr : &have->second;
        ItemMeta meta{};
        {
            std::lock_guard<std::mutex> l(g_item_meta_lock);
            const auto m = g_item_meta.find(id);
            if (m == g_item_meta.end()) return nullptr;  // not known yet (the item details come at the first world step)
            meta = m->second;
        }
        static const uint8_t kRarity[5][3] = {{138, 134, 126}, {95, 211, 95}, {79, 163, 255}, {181, 107, 255}, {255, 180, 60}};
        std::vector<uint8_t> pic;
        if (game_files().icon(meta.guid, kIcon, pic)) {
            const uint8_t* c = kRarity[meta.rarity < 5 ? meta.rarity : 0];
            for (int py = 0; py < kIcon; ++py) {
                const float shade = 0.62f - 0.34f * static_cast<float>(py) / (kIcon - 1);
                for (int px = 0; px < kIcon; ++px) {
                    uint8_t* p = &pic[(static_cast<size_t>(py) * kIcon + px) * 4];
                    const float a = p[3] / 255.0f;
                    for (int k = 0; k < 3; ++k) p[k] = static_cast<uint8_t>(p[k] * a + c[k] * shade * (1.0f - a) + 0.5f);
                    p[3] = 255;
                }
            }
        } else if (fk_picture(id, pic)) {
            // a FlameKit block or ground material: its own picture (or its source's), on the same rarity backing
            const uint8_t* c = kRarity[meta.rarity < 5 ? meta.rarity : 0];
            for (int py = 0; py < kIcon; ++py) {
                const float shade = 0.62f - 0.34f * static_cast<float>(py) / (kIcon - 1);
                for (int px = 0; px < kIcon; ++px) {
                    uint8_t* p = &pic[(static_cast<size_t>(py) * kIcon + px) * 4];
                    const float a = p[3] / 255.0f;
                    for (int k = 0; k < 3; ++k) p[k] = static_cast<uint8_t>(p[k] * a + c[k] * shade * (1.0f - a) + 0.5f);
                    p[3] = 255;
                }
            }
        } else {
            pic.clear();
            FK_LOG(fklog::kDebug, "window: no picture for item %08x", id);
        }
        auto& kept = pictures[id] = std::move(pic);
        return kept.empty() ? nullptr : &kept;
    }

    // Fills a rectangle with colour r, g, b at opacity a.
    void box(int x0, int y0, int x1, int y1, float r, float g, float b, float a) {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) canvas.blend(x, y, r, g, b, a);
    }
    // A frame `t` pixels thick.
    void frame_box(int x0, int y0, int x1, int y1, int t, float r, float g, float b) {
        box(x0, y0, x1, y0 + t, r, g, b, 1.0f);
        box(x0, y1 - t, x1, y1, r, g, b, 1.0f);
        box(x0, y0, x0 + t, y1, r, g, b, 1.0f);
        box(x1 - t, y0, x1, y1, r, g, b, 1.0f);
    }
    bool inside(const RECT& r) const { return mouse_x >= r.left && mouse_y >= r.top && mouse_x < r.right && mouse_y < r.bottom; }
    void button(int x, int y, int w, const std::wstring& label, bool lit, Kind kind, size_t index = 0, bool disabled = false,
                const Row* row = nullptr) {
        const RECT r{x, y, x + w, y + 30};
        const bool over = inside(r) && !disabled;
        if (lit && row && row->has_colour) box(r.left, r.top, r.right, r.bottom, row->r * 0.45f, row->g * 0.45f, row->b * 0.45f, 1.0f);
        else if (lit) box(r.left, r.top, r.right, r.bottom, 70, 140, 80, 1.0f);
        else box(r.left, r.top, r.right, r.bottom, over ? 74.0f : 52.0f, over ? 74.0f : 52.0f, over ? 84.0f : 60.0f, 1.0f);
        if (over) frame_box(r.left, r.top, r.right, r.bottom, 1, 200, 200, 210);
        float tr = 240, tg = 240, tb = 240;
        if (disabled) tr = tg = tb = 120;
        else if (!lit && row && row->has_colour) tr = row->r, tg = row->g, tb = row->b;
        text.draw(canvas, x + (w - text.width(label)) / 2, y + 5, label, tr, tg, tb);
        hits.push_back({r, kind, index, row && !row->tip.empty() ? &row->tip : nullptr});
    }
    // Draws one item tile: its icon, count, hover frame and the marks for items being moved.
    void tile(const Entry& e, int x, int y, Kind kind, size_t index) {
        if (const std::vector<uint8_t>* pic = picture(e.id)) canvas.picture(pic->data(), kIcon, x + kIcon * 0.5f, y + kIcon * 0.5f, 1.0f);
        else box(x, y, x + kIcon, y + kIcon, 70, 70, 76, 1.0f);
        if (e.count > 0) {
            const std::wstring count = std::to_wstring(e.count);
            text.draw(canvas, x + kIcon - text.width(count) - 5, y + kIcon - 22, count, 255, 255, 255);
        }
        const RECT r{x, y, x + kIcon, y + kIcon};
        if (inside(r)) frame_box(x, y, x + kIcon, y + kIcon, 2, 235, 225, 205);
        if ((kind == kJunkItem && moved_junk.count(e.key)) || (kind == kBagItem && moved_bag.count(e.key)))
            frame_box(x - 3, y - 3, x + kIcon + 3, y + kIcon + 3, 3, 255, 200, 60);  // just moved here: a gold frame
        hits.push_back({r, kind, index});
    }
    void section(const std::wstring& heading, float r, float g, float b, const std::vector<Entry>& list, size_t& page, int rows_n, int head_y,
                 int top, Kind item, Kind prev, Kind next) {
        text.draw(canvas, kPad, head_y + 4, heading + L" (" + std::to_wstring(list.size()) + L")", r, g, b);
        const size_t n = pages(list.size(), rows_n), per = static_cast<size_t>(kCols * rows_n);
        page = std::min(page, n - 1);
        if (n > 1) pager(head_y, page, n, prev, next);
        if (list.empty()) text.draw(canvas, kPad, top + kIcon / 2 - 10, L"Empty", 150, 150, 160);
        for (size_t i = page * per; i < list.size() && i < (page + 1) * per; ++i) {
            const size_t k = i - page * per;
            tile(list[i], kPad + static_cast<int>(k % kCols) * (kIcon + kGap), top + static_cast<int>(k / kCols) * (kIcon + kGap), item, i);
        }
    }
    void pager(int y, size_t page, size_t n, Kind prev, Kind next) {  // "< 2/3 >" at the right
        const std::wstring where = std::to_wstring(page + 1) + L"/" + std::to_wstring(n);
        const int right = kW - kPad, ww = text.width(where) + 16;
        button(right - 30, y, 30, L">", false, next);
        text.draw(canvas, right - 30 - ww + 8, y + 5, where, 200, 200, 210);
        button(right - 30 - ww - 30, y, 30, L"<", false, prev);
    }

    // Lines of `s` that fit in `width` pixels (words kept whole where they can be).
    std::vector<std::wstring> wrap(const std::wstring& s, int width) { return wrap_words(text, s, width); }

    // The rows of a generic tab: laid out top to bottom, buttons along a line while they fit (same_line), a new page
    // where the window ends. Draws the page shown.
    // A tab of rows (every feature's tab but the Auto Junk List and Windows): laid out top to bottom and scrolled
    // (mouse wheel, the scroll bar at the right: drag its thumb, or click above or below it). Rows outside the view are
    // cut off by draw() (clear_outside). The page control (pager, "< 1/2 >") stays for views that want pages.
    void draw_rows() {
        struct Placed {
            const Row* row;
            int x, y, w, h;
            std::vector<std::wstring> lines;
        };
        std::vector<Placed> placed;
        int content_h = 0;
        list_row = nullptr;
        auto layout = [&](int right) {  // y from 0; the content's height into content_h
            placed.clear();
            const int left = kPad;
            int x = left, y = 10, line_h = 0;
            auto newline = [&] {
                if (line_h > 0) y += line_h + 6;
                x = left;
                line_h = 0;
            };
            auto drop_w = [&](const Row& r) {  // as wide as its longest entry, within the window
                int widest = text.width(r.text);
                for (const ListOpt& o : r.list) widest = std::max(widest, text.width(o.label) + (o.heading ? 0 : 12));
                return std::min(right - left, std::max(220, widest + 48));
            };
            std::vector<int> form_lab, form_lst;  // (0.15.539) form alignment
            form_widths(rows, [&](const Row& r) { return text.width(r.text) + 8; }, drop_w, form_lab, form_lst);
            for (size_t ri = 0; ri < rows.size(); ++ri) {
                const Row& r = rows[ri];
                if (r.kind == 'b' || r.kind == 'i' || r.kind == 'l' || r.kind == 'd') {  // run along the line and wrap
                    const bool tile_row = r.kind == 'i';
                    int w = tile_row ? kIcon : std::max(34, text.width(r.text) + 22);
                    if (r.kind == 'l') w = form_lab[ri] >= 0 ? form_lab[ri] + 10 : text.width(r.text) + 8;
                    if (r.kind == 'd') w = form_lst[ri] >= 0 ? form_lst[ri] : drop_w(r);
                    const int h = tile_row ? kIcon : 30;
                    if (!(r.same && x > left && x + w <= right)) newline();
                    placed.push_back({&r, x, y, w, h, {}});
                    x += w + (tile_row ? kGap : 6);
                    line_h = std::max(line_h, h);
                } else {
                    newline();
                    if (r.kind == 's') {
                        placed.push_back({&r, left, y + 6, right - left, 1, {}});
                        y += 14;
                    } else {
                        std::vector<std::wstring> lines = wrap(r.text, right - left);
                        const int lh = r.kind == 'h' ? 26 : 22;
                        const int h = lh * static_cast<int>(lines.size()) + (r.kind == 'h' ? 4 : 0);
                        placed.push_back({&r, left, y + (r.kind == 'h' ? 4 : 0), right - left, h, std::move(lines)});
                        y += h + 2;
                    }
                }
            }
            newline();
            content_h = y + 10;
        };
        const int view = kViewBottom - kViewTop;
        layout(kW - kPad);
        const bool bar = content_h > view;
        if (bar) layout(kW - kPad - kBarW - 8);  // room for the scroll bar
        max_scroll = std::max(0, content_h - view);
        rows_scroll = std::clamp(rows_scroll, 0, max_scroll);
        const size_t first_hit = hits.size();
        for (const Placed& p : placed) {
            const int y = kViewTop + p.y - rows_scroll;
            if (y + p.h < kViewTop || y > kViewBottom) continue;  // out of view
            const Row& r = *p.row;
            if (r.kind == 'i') {  // an item tile: the same as the Auto Junk List's, with the same tooltip
                Entry e;
                e.id = r.item;
                e.count = r.count;
                e.name = r.text;
                tile(e, p.x, y, kRowItem, static_cast<size_t>(r.number));
                hits.back().row = &r;
                if (r.selected) frame_box(p.x - 3, y - 3, p.x + kIcon + 3, y + kIcon + 3, 3, 255, 200, 60);
            } else if (r.kind == 'b') {
                button(p.x, y, p.w, r.text, r.selected, kRowButton, static_cast<size_t>(r.number), r.disabled, &r);
            } else if (r.kind == 'l') {  // a label among buttons
                float cr = 220, cg = 220, cb = 225;
                if (r.dim) cr = cg = cb = 150;
                if (r.has_colour) cr = r.r, cg = r.g, cb = r.b;
                text.draw(canvas, p.x, y + 5, r.text, cr, cg, cb);
            } else if (r.kind == 'd') {  // a drop-down, closed: the entry chosen and an arrow; a click opens its list
                const RECT dr{p.x, y, p.x + p.w, y + 30};
                const int index = static_cast<int>(&r - rows.data());
                const bool is_open = list_open == index, over = inside(dr);
                box(dr.left, dr.top, dr.right, dr.bottom, over || is_open ? 66.0f : 44.0f, over || is_open ? 66.0f : 44.0f, over || is_open ? 76.0f : 52.0f, 1.0f);
                frame_box(dr.left, dr.top, dr.right, dr.bottom, 1, is_open ? 235 : 120, is_open ? 225 : 120, is_open ? 205 : 132);
                float cr = 240, cg = 240, cb = 240;
                if (r.has_colour) cr = r.r, cg = r.g, cb = r.b;
                text.draw(canvas, p.x + 10, y + 5, r.text, cr, cg, cb);
                const int ax = dr.right - 22, ay = y + 12;  // the arrow: a small triangle pointing down (up while open)
                for (int k = 0; k < 6; ++k) {
                    const int row_y = is_open ? ay + 5 - k : ay + k;
                    box(ax + k, row_y, ax + 12 - k, row_y + 1, 220, 220, 225, 1.0f);
                }
                hits.push_back({dr, kListBox, static_cast<size_t>(index), r.tip.empty() ? nullptr : &r.tip});
                if (is_open) list_row = &r;
            } else if (r.kind == 's') {
                box(p.x, y, p.x + p.w, y + 1, 90, 90, 100, 1.0f);
            } else {
                float cr = 220, cg = 220, cb = 225;
                if (r.kind == 'h') cr = 255, cg = 210, cb = 122;
                if (r.dim) cr = cg = cb = 150;
                if (r.has_colour) cr = r.r, cg = r.g, cb = r.b;
                int ly = y;
                for (const std::wstring& l : p.lines) {
                    text.draw(canvas, p.x, ly, l, cr, cg, cb);
                    ly += r.kind == 'h' ? 26 : 22;
                }
            }
        }
        if (list_row) draw_list(*list_row);
        for (size_t i = first_hit; i < hits.size();) {  // a button half out of view takes clicks only on its visible part
            const RECT v{0, kViewTop, kW, kViewBottom};
            if (!IntersectRect(&hits[i].r, &hits[i].r, &v)) hits.erase(hits.begin() + static_cast<std::ptrdiff_t>(i));
            else ++i;
        }
        if (bar) {  // the scroll bar: a track, and a thumb as tall as the part in view
            const int x0 = kW - kPad - kBarW, x1 = kW - kPad;
            const int track_h = view - 8, thumb_h = std::max(30, track_h * view / content_h);
            const int thumb_y = kViewTop + 4 + (max_scroll ? (track_h - thumb_h) * rows_scroll / max_scroll : 0);
            track_r = {x0, kViewTop + 4, x1, kViewTop + 4 + track_h};
            thumb_r = {x0, thumb_y, x1, thumb_y + thumb_h};
            box(track_r.left, track_r.top, track_r.right, track_r.bottom, 40, 42, 50, 1.0f);
            const bool over = thumb_drag || inside(thumb_r);
            box(thumb_r.left + 1, thumb_r.top, thumb_r.right - 1, thumb_r.bottom, over ? 150.0f : 110.0f, over ? 160.0f : 118.0f, over ? 185.0f : 135.0f, 1.0f);
            hits.push_back({track_r, kScrollTrack, 0});
            hits.push_back({thumb_r, kScrollThumb, 0});
        } else {
            track_r = thumb_r = RECT{};
        }
        if (rows.empty()) text.draw(canvas, kPad, kViewTop + 14, rows_of == current ? L"Nothing here" : L"...", 150, 150, 160);
    }

    // The open drop-down's list (0.15.73): under the drop-down (over it when there is no room below), up to 14 entries,
    // scrolled with the mouse wheel; headings in gold take no click, the chosen entry is lit. A click on an entry sends
    // it like a row button and closes the list; a click anywhere else only closes it.
    const Row* list_row = nullptr;
    static constexpr int kListLine = 26, kListMax = 14;
    void draw_list(const Row& r) {
        RECT dr{};  // where the open drop-down was drawn (its hit)
        for (const Hit& h : hits)
            if (h.kind == kListBox && static_cast<int>(h.index) == list_open) dr = h.r;
        if (dr.right == 0) return;  // scrolled out of view: no list
        const int n = static_cast<int>(r.list.size());
        const int below = (kViewBottom - 4 - dr.bottom) / kListLine, above = (dr.top - kViewTop - 4) / kListLine;
        const bool down = below >= std::min(n, 6) || below >= above;
        const int shown = std::max(1, std::min({n, kListMax, down ? below : above}));
        list_scroll = std::clamp(list_scroll, 0, std::max(0, n - shown));
        const int top = down ? dr.bottom + 2 : dr.top - 2 - shown * kListLine;
        list_r = {dr.left, top, dr.right, top + shown * kListLine};
        box(list_r.left, list_r.top, list_r.right, list_r.bottom, 28, 30, 38, 1.0f);
        hits.push_back({list_r, kListOpt, 0});  // first, so the entries (drawn later) are found before it: headings and the bar take the click and do nothing
        frame_box(list_r.left, list_r.top, list_r.right, list_r.bottom, 1, 150, 150, 165);
        for (int i = 0; i < shown; ++i) {
            const ListOpt& o = r.list[static_cast<size_t>(list_scroll + i)];
            const RECT er{list_r.left + 1, top + i * kListLine, list_r.right - 1, top + (i + 1) * kListLine};
            if (o.heading) {
                text.draw(canvas, er.left + 8, er.top + 3, o.label, 255, 210, 122);
                continue;
            }
            const bool over = inside(er);
            if (o.selected) box(er.left, er.top, er.right, er.bottom, 60, 120, 70, 1.0f);
            else if (over) box(er.left, er.top, er.right, er.bottom, 70, 72, 84, 1.0f);
            float cr = 235, cg = 235, cb = 240;
            if (o.has_colour) cr = o.r, cg = o.g, cb = o.b;
            text.draw(canvas, er.left + 20, er.top + 3, o.label, cr, cg, cb);
            hits.push_back({er, kListOpt, static_cast<size_t>(o.number)});
        }
        if (n > shown) {  // a thin bar at the right: where the part shown is in the whole list
            const int track = shown * kListLine, th = std::max(16, track * shown / n);
            const int ty = top + (n > shown ? (track - th) * list_scroll / (n - shown) : 0);
            box(list_r.right - 5, ty, list_r.right - 2, ty + th, 140, 140, 155, 1.0f);
        }
    }

    // Everything drawn above and below the scrolled view goes: the background is drawn there again.
    void clear_outside() {
        for (int y = 0; y < kH; ++y) {
            if (y >= kViewTop && y < kViewBottom) continue;
            std::fill(pixels.begin() + static_cast<std::ptrdiff_t>(y) * kW, pixels.begin() + static_cast<std::ptrdiff_t>(y + 1) * kW, 0u);
        }
        box(0, 0, kW, kViewTop, 18, 18, 22, 0.94f);
        box(0, kViewBottom, kW, kH, 18, 18, 22, 0.94f);
    }

    // Scrolls the tab's rows to `to` (within what there is).
    void scroll_to(int to) {
        const int v = std::clamp(to, 0, max_scroll);
        if (v != rows_scroll) {
            rows_scroll = v;
            dirty = true;
        }
    }

    void wheel(int delta, int x, int y) override {
        if (current == "loot_filter" || current == "windows") return;  // (the About tab scrolls like a tab of rows)
        if (list_open >= 0 && x >= list_r.left && x < list_r.right && y >= list_r.top && y < list_r.bottom) {
            list_scroll -= delta * 3 / WHEEL_DELTA;  // 3 entries a notch; draw_list keeps it in range
            dirty = true;
            return;
        }
        scroll_to(rows_scroll - delta * 66 / WHEEL_DELTA);  // 3 lines a notch
    }

    void fetch_readme() {  // each time the About tab is opened: README.md as it is on GitHub now
        readme.have_text = false;
        readme_status = L"Loading README.md from GitHub...";
        Readme::fetch();
        dirty = true;
    }

    // The About tab (0.15.192, owner): README.md in a box under the update line, scrolled like a tab of rows (the same
    // scroll bar, wheel and view; clear_outside cuts off what is scrolled out).
    void draw_readme() {
        const int view = kViewBottom - kViewTop, line = 22;
        box(kPad, kViewTop, kW - kPad, kViewBottom, 24, 26, 32, 1.0f);
        frame_box(kPad, kViewTop, kW - kPad, kViewBottom, 1, 70, 74, 86);
        if (!readme.have_text) {
            max_scroll = rows_scroll = 0;
            track_r = thumb_r = RECT{};
            text.draw(canvas, kPad + 12, kViewTop + 10, readme_status, 150, 155, 165);
            return;
        }
        readme.wrap(text, head, kW - 2 * kPad - 24 - kBarW - 8);
        const int content_h = static_cast<int>(readme.lines.size()) * line + 16;
        max_scroll = std::max(0, content_h - view);
        rows_scroll = std::clamp(rows_scroll, 0, max_scroll);
        for (size_t i = 0; i < readme.lines.size(); ++i) {
            const int y = kViewTop + 8 + static_cast<int>(i) * line - rows_scroll;
            if (y + line < kViewTop || y > kViewBottom) continue;  // out of view
            const Readme::Line& l = readme.lines[i];
            if (l.head) head.draw(canvas, kPad + 12, y, l.text, 255, 210, 122);
            else text.draw(canvas, kPad + 12, y, l.text, 225, 225, 230);
        }
        if (max_scroll > 0) {  // the scroll bar: as draw_rows'
            const int x0 = kW - kPad - kBarW - 4, x1 = kW - kPad - 4;
            const int track_h = view - 8, thumb_h = std::max(30, track_h * view / content_h);
            const int thumb_y = kViewTop + 4 + (track_h - thumb_h) * rows_scroll / max_scroll;
            track_r = {x0, kViewTop + 4, x1, kViewTop + 4 + track_h};
            thumb_r = {x0, thumb_y, x1, thumb_y + thumb_h};
            box(track_r.left, track_r.top, track_r.right, track_r.bottom, 40, 42, 50, 1.0f);
            const bool over = thumb_drag || inside(thumb_r);
            box(thumb_r.left + 1, thumb_r.top, thumb_r.right - 1, thumb_r.bottom, over ? 150.0f : 110.0f, over ? 160.0f : 118.0f, over ? 185.0f : 135.0f, 1.0f);
            hits.push_back({track_r, kScrollTrack, 0});
            hits.push_back({thumb_r, kScrollThumb, 0});
        } else {
            track_r = thumb_r = RECT{};
        }
    }

    // The Windows tab (this DLL's own): each pinned window with Show/Hide and Reset, and how to move them.
    // (0.15.112) the key settings of the Windows tab: label and setting
    struct WinKey {
        const wchar_t* label;
        const char* key;
    };
    static constexpr int kWinKeyCount = 5;
    static constexpr WinKey kWinKeys[kWinKeyCount] = {{L"FlameKit Menu", "window_key"},  // (0.15.195, owner) was in the Settings tab
                                           {L"Key that shows and hides the PvP Leaderboard", "board_window_key"},
                                           {L"Key that shows and hides the Experimental window", "exp_window_key"},
                                           {L"Key that shows and hides the Party window", "party_window_key"},
                                           {L"Key that shows and hides the Messages window", "messages_window_key"}};
    int capture_win = -1;  // the key setting of the Windows tab waiting for a key (-1: none)
    uint64_t capture_end = 0;  // (0.15.195) when a key was taken: the window key pressed for it does not close the window
    bool capture_ptr = false;  // (0.15.190) Set Pointer Key waits for any key or mouse button (update() looks)
    std::unordered_set<uint32_t> ptr_seen_down;  // keys already down when the wait began: taken only once let go and pressed
    void stop_capture() {  // the Lua part's Settings waits too: the same click again ends it there
        if (capture_win < 0) return;
        act("opt", std::string("k:") + kWinKeys[capture_win].key + ":c");
        capture_win = -1;
    }

    // The Windows tab: every pinned window with Show/Hide and Reset place, and the key settings.
    void draw_windows() {
        int y = kTop + 14;
        text.draw(canvas, kPad, y, L"Pinned windows", 255, 210, 122);
        y += 34;
        for (size_t i = 0; i < g_pinned.size(); ++i) {
            PinnedLayer* p = g_pinned[i];
            const bool hidden = p->lay().hidden;
            text.draw(canvas, kPad, y + 5, p->title, 230, 230, 235);
            button(kPad + 200, y, 110, hidden ? L"Show" : L"Hide", !hidden, kPinShow, i);
            button(kPad + 320, y, 150, L"Reset place", false, kPinReset, i);
            y += 40;
        }
        {  // (0.15.139, owner) the minimap here too; its Location section in the Minimap tab is gone
            const bool shown = settings().show;
            text.draw(canvas, kPad, y + 5, L"Minimap", 230, 230, 235);
            button(kPad + 200, y, 110, shown ? L"Hide" : L"Show", shown, kMapShow);
            button(kPad + 320, y, 150, L"Reset place", false, kMapReset);
            y += 40;
        }
        text.draw(canvas, kPad, y + 5, L"FlameKit Menu", 230, 230, 235);
        button(kPad + 320, y, 150, L"Reset place", false, kPinReset, g_pinned.size());  // its place and size
        y += 40;
        {  // (0.15.139, owner) every window above back at its default place (and size), at once
            static const std::wstring kTip = L"Puts every window above back at its default place and size: the pinned "
                                              L"windows, the minimap and this menu. Shown or hidden stays as it is.";
            button(kPad + 320, y, 150, L"Reset All", false, kResetAll);
            hits.back().tip = &kTip;
            y += 46;
        }
        {  // (0.15.62, owner: it affects all of FlameKit's UI, so it belongs here; it was in the Minimap tab)
            static const std::wstring kTip = L"While you build, all of FlameKit on your screen is hidden so nothing is in the way: "
                                              L"the minimap, the party window, Messages, Notices and the lines in the lower left "
                                              L"corner. This window still opens.";
            const bool on = settings().hide_build;
            text.draw(canvas, kPad, y + 5, L"In build mode", 230, 230, 235);
            button(kPad + 200, y, 270, on ? L"Hide all of FlameKit: ON" : L"Hide all of FlameKit: OFF", on, kHideBuild);
            hits.back().tip = &kTip;
            y += 40;
        }
        {  // (0.15.112, owner) the settings of the "Windows" group: nowhere else in FlameKit's window before. Changed through
            // the Lua part's Settings feature, the same way as in the Settings tab ("k:<key>:c" waits for a key, "b:" switches)
            y += 6;
            text.draw(canvas, kPad, y, L"Keys and pointer", 255, 210, 122);
            y += 34;
            const Settings st = settings();
            const uint32_t vks[kWinKeyCount] = {st.window_vk, st.board_vk, st.exp_vk, st.party_vk, st.messages_vk};
            for (int i = 0; i < kWinKeyCount; ++i) {
                text.draw(canvas, kPad, y + 5, kWinKeys[i].label, 230, 230, 235);
                const std::wstring k = key_label(vks[i]);
                button(kPad + 430, y, 150, capture_win == i ? L"press a key" : k.empty() ? L"none" : k, capture_win == i, kWinKey,
                       static_cast<size_t>(i));
                y += 40;
            }
            // (0.15.190, owner) the pointer key: any key or mouse button (but the left one)
            text.draw(canvas, kPad, y + 5, L"Pointer key (any key or mouse button)", 230, 230, 235);
            {
                const std::string pn = pointer_key_name(st.pointer_vk);
                button(kPad + 430, y, 150, capture_ptr ? L"press one" : std::wstring(pn.begin(), pn.end()), capture_ptr, kWinPtrKey);
            }
            y += 40;
            // (0.15.194, owner) Pointer key behavior: Press & Hold (pointer_toggle off, the default) or Toggle (on); a click
            // switches between the two
            text.draw(canvas, kPad, y + 5, L"Pointer key behavior", 230, 230, 235);
            button(kPad + 430, y, 150, st.pointer_toggle ? L"Toggle" : L"Press & Hold", false, kWinToggle);
            y += 40;

        }
        // (0.15.194, owner) the help text under the settings is gone
    }

    void draw_junk() {
        // what the three buttons do, under the pointer
        static const std::wstring kAutoTip = L"ON: junk is dropped or deleted (see Drop / Delete) as soon as you loot it.\n"
                                              L"OFF: junk stays in your bag until you press Dump Junk or your Dump Key.";
        static const std::wstring kDumpTip = L"Drops or deletes every stack of junk in your bag now (see Drop / Delete).\n"
                                              L"Weapons, armour, rings, tools, summoning items and trophies are left alone unless Show All Bag Items "
                                              L"is on. Junk on the action bar goes too.";
        static const std::wstring kDropTip = L"What happens to junk. Drop: it lands on the ground at your feet, and you can pick it up again. "
                                              L"Delete: it is destroyed for good.\n"
                                              L"\x01With Drop mode set, turn off the game's \"Auto-Collect Scattered Loot\" setting or the junk comes straight "
                                              L"back into your bag.";
        static const std::wstring kDropOnlyTip = L"Junk lands on the ground at your feet; you can pick it up again.";
        static const std::wstring kDeleteTip = L"Junk is destroyed for good. It cannot be brought back.";
        const std::wstring drop_label = std::wstring(delete_junk ? L"Delete" : L"Drop") + L" ▾";
        const int drop_w = std::max(text.width(L"Delete ▾"), text.width(L"Drop ▾")) + 28;
        // (0.15.106, owner) Auto, Drop/Delete, then Dump Junk last, at the row's end where it is easiest to hit
        const int by = kTop + 10;
        const int dump_w = text.width(L"Dump Junk") + 28, dump_x = kW - kPad - dump_w;
        button(dump_x, by, dump_w, L"Dump Junk", false, kDump);
        hits.back().tip = &kDumpTip;
        const int drop_x = dump_x - 8 - drop_w;
        button(drop_x, by, drop_w, drop_label, false, kDrop);
        hits.back().tip = &kDropTip;
        // (0.15.189, owner) the Dump Key button sits between Auto and Drop / Delete, in this row
        int left_x = drop_x;
        size_t key_opt = opts.size();
        for (size_t i = 0; i < opts.size(); ++i)
            if (opts[i].key.rfind("k:lf_dump_key", 0) == 0) key_opt = i;
        if (key_opt < opts.size()) {
            const int w = text.width(opts[key_opt].label) + 22;
            left_x = drop_x - 8 - w;
            button(left_x, by, w, opts[key_opt].label, opts[key_opt].lit, kOpt, key_opt);
            if (!opts[key_opt].tip.empty()) hits.back().tip = &opts[key_opt].tip;
        }
        const int auto_w = text.width(L"Auto: OFF") + 28;
        button(left_x - 8 - auto_w, by, auto_w, auto_on ? L"Auto: ON" : L"Auto: OFF", auto_on, kAuto);
        hits.back().tip = &kAutoTip;
        int ox = kPad;  // the feature's other settings
        for (size_t i = 0; i < opts.size(); ++i) {
            if (i == key_opt) continue;  // (0.15.189) drawn in the row above
            const int w = text.width(opts[i].label) + 22;
            button(ox, opts_y, w, opts[i].label, opts[i].lit, kOpt, i);
            if (!opts[i].tip.empty()) hits.back().tip = &opts[i].tip;
            ox += w + 8;
        }
        for (size_t i = 0; i < warning_lines.size(); ++i)  // the warning: red, over the bag
            text.draw(canvas, kPad, warning_y + static_cast<int>(i) * 22, warning_lines[i], 255, 90, 80);
        section(L"In your bag", 255, 210, 122, bag, bag_page, kBagRows, kBagHead, kBagTop, kBagItem, kBagPrev, kBagNext);
        section(L"Your junk list", 255, 74, 61, junk, junk_page, kJunkRows, kJunkHead, kJunkTop, kJunkItem, kJunkPrev, kJunkNext);
        if (drop_open) {  // the drop-down's options, over what is below
            box(drop_x - 1, by + 29, drop_x + drop_w + 1, by + 30 + 2 * 30 + 1, 200, 200, 210, 1.0f);
            button(drop_x, by + 30, drop_w, L"Drop", !delete_junk, kDropOption, 0);
            hits.back().tip = &kDropOnlyTip;
            button(drop_x, by + 60, drop_w, L"Delete", delete_junk, kDropOption, 1);
            hits.back().tip = &kDeleteTip;
        }
    }

    // Lays the window out at its size now: the tab rows (as many as the tabs need), where a tab's content starts, the
    // part a tab of rows scrolls in, and the Auto Junk List's grids (as many icons across and rows down as fit).
    void lay_out() {
        tab_r.clear();
        int total = 0;
        for (const Tab& t : tabs) total += text.width(t.title) + 32;
        const int pad = total <= kW - 2 * kPad ? 28 : 18;  // narrower tabs first, then a second row
        int tx = kPad, ty = kTitle + 6;
        for (const Tab& t : tabs) {
            const int w = text.width(t.title) + pad;
            if (tx > kPad && tx + w > kW - kPad) {
                tx = kPad;
                ty += 34;
            }
            tab_r.push_back({tx, ty, tx + w, ty + 30});
            tx += w + 4;
        }
        kTop = ty + 30 + 14;
        kCols = std::max(1, (kW - 2 * kPad + kGap) / (kIcon + kGap));
        warning_lines = warning.empty() ? std::vector<std::wstring>() : wrap(warning, kW - 2 * kPad);
        const int warn_h = warning_lines.empty() ? 0 : static_cast<int>(warning_lines.size()) * 22 + 8;
        const int grid_h = kH - kTop - 52 - 30 - kPad - 30 - kPad - warn_h;
        const int grid_rows = std::max(2, (grid_h + 2 * kGap) / (kIcon + kGap));
        kBagRows = std::max(1, (grid_rows * 5 + 4) / 9);
        kJunkRows = std::max(1, grid_rows - kBagRows);
        {  // the Auto Junk List's option buttons: at the left of its top row when they fit, else a line under it
            int need = 0, right = 0;
            for (const Opt& o : opts) need += text.width(o.label) + 22 + 8;
            right = std::max(text.width(L"Delete \u25BE"), text.width(L"Drop \u25BE")) + 28 + 8 + text.width(L"Dump Junk") + 28 + 8 +
                    text.width(L"Auto: OFF") + 28 + 8;
            opts_y = kPad + need + right <= kW - kPad ? kTop + 10 : kTop + 48;
        }
        warning_y = kTop + 52 + (opts_y > kTop + 10 ? 38 : 0);
        kBagHead = warning_y + warn_h;
        kBagTop = kBagHead + 30;
        kJunkHead = kBagTop + kBagRows * kIcon + (kBagRows - 1) * kGap + kPad;
        kJunkTop = kJunkHead + 30;
        kViewTop = kTop + 2 + (current == "about" ? 84 : 0);  // About: the Check for updates button and (0.15.455) the EMF row above
        kViewBottom = kH - kPad;
    }

    // Draws FlameKit's window: the tabs, then the shown tab's content.
    void draw() {
        if (!fonts) {
            fonts = true;
            text.ready(g_screen, 16);
            head.ready(g_screen, 17);
        }
        resize(kW, kH);
        hits.clear();
        std::fill(pixels.begin(), pixels.end(), 0u);
        lay_out();
        box(0, 0, kW, kH, 18, 18, 22, 0.94f);
        const bool rows_tab = current != "loot_filter" && current != "windows" && current != "about";
        if (rows_tab || current == "about") {  // first, so the title bar and the tabs are drawn over what is scrolled out at the top
            if (rows_tab) draw_rows();
            else draw_readme();
            clear_outside();
        }
        // the title bar: FlameKit and its version, the x that closes the window; dragged to move the window
        box(0, 0, kW, kTitle, 30, 34, 44, 0.95f);
        {  // its title, and the key that opens and closes it (0.15.81, owner): "FlameKit v0.15.81 [F4]"
            const std::wstring k = key_label(settings().window_vk);
            std::wstring t = version.empty() ? std::wstring(L"FlameKit") : L"FlameKit v" + widen(version);
            if (!k.empty()) t += L" [" + k + L"]";
            text.draw(canvas, 12, 7, t, 235, 225, 205);
        }
        close_r = {kW - 32, 5, kW - 8, kTitle - 5};
        {
            const bool over = inside(close_r);
            box(close_r.left, close_r.top, close_r.right, close_r.bottom, over ? 170.0f : 50.0f, over ? 60.0f : 54.0f, over ? 60.0f : 64.0f, 1.0f);
            text.draw(canvas, close_r.left + (close_r.right - close_r.left - text.width(L"\u00D7")) / 2, close_r.top + 1, L"\u00D7", 235, 235, 240);
            hits.push_back({close_r, kClose, 0});
        }
        // the tab rows
        for (size_t i = 0; i < tabs.size() && i < tab_r.size(); ++i) {
            const RECT& r = tab_r[i];
            const bool on = tabs[i].id == current;
            const bool over = inside(r);
            box(r.left, r.top, r.right, r.bottom, on ? 46.0f : over ? 50.0f : 32.0f, on ? 92.0f : over ? 56.0f : 36.0f, on ? 150.0f : over ? 70.0f : 44.0f, 1.0f);
            text.draw(canvas, r.left + (r.right - r.left - text.width(tabs[i].title)) / 2, r.top + 5, tabs[i].title, on ? 235.0f : 170.0f,
                      on ? 240.0f : 190.0f, 255);
            hits.push_back({r, kTab, i});
        }
        box(kPad, kTop - 6, kW - kPad, kTop - 5, 70, 110, 170, 1.0f);
        if (current == "loot_filter") draw_junk();
        else if (current == "windows") draw_windows();
        if (current == "about") {  // the updater's normal check, at once (web_update::g_check_now); was on What's New until 0.15.192
            const int cw = text.width(L"Check for updates") + 24;
            // how often the updater looks (web_update.hpp): every minute, on both channels (0.15.131)
            const bool test = read_text(g_flamekit_dir + L"update_channel.txt", 16).rfind("test", 0) == 0;
            text.draw(canvas, kPad, kTop + 9, test ? L"FlameKit looks for updates every minute (Development)." : L"FlameKit looks for updates every minute.",
                      150, 155, 165);
            button(kW - kPad - cw, kTop + 4, cw, L"Check for updates", false, kCheckUpdates);
            const int lw = text.width(L"Change Log") + 24;  // (0.15.193, owner) changes.txt in its own window (ChangeLogDialog)
            button(kW - kPad - cw - 8 - lw, kTop + 4, lw, L"Change Log", false, kChangeLog);
            // (0.15.455, owner 18:45 "we need my mod to display the EMF version some place too, probably in the "About"
            // tab? and probably add an option there also to "Keep Enshrouded Modding Framework (EMF) updated."") the EMF
            // this game runs (and one waiting for the next start), and the switch for EMF's own update (emf_update.hpp)
            static const std::wstring kEmfTip =
                L"On: FlameKit keeps the Enshrouded Modding Framework (EMF), which FlameKit runs on, at the version FlameKit "
                L"was tested with. It never installs an older EMF, keeps the EMF from before the update in "
                L"emf\\flamekit_emf_backup, and the new EMF starts with the next game start. Your EMF settings and other "
                L"mods are not touched.\nOff: EMF stays as it is; you update it yourself.";
            const std::string waiting = emf_update::ready_version();
            std::wstring line = L"Enshrouded Modding Framework (EMF): v" + (g_emf_version.empty() ? std::wstring(L"?") : g_emf_version);
            if (!waiting.empty()) line += L"  (v" + widen(waiting) + L" installs at restart)";  // (0.15.456, owner 18:56 wording)
            text.draw(canvas, kPad, kTop + 49, line, 150, 155, 165);
            const bool on = settings().emf_update;
            const std::wstring label = on ? L"Keep EMF updated: ON" : L"Keep EMF updated: OFF";
            const int ew = text.width(L"Keep EMF updated: OFF") + 24;
            button(kW - kPad - ew, kTop + 44, ew, label, on, kEmfUpdate);
            hits.back().tip = &kEmfTip;
        }
        // the frame, and the grip in the lower right corner that resizes the window
        frame_box(0, 0, kW, kH, 1, 120, 160, 220);
        for (int k = 0; k < kGrip; k += 3) box(kW - kGrip + k, kH - 2 - k / 3, kW - 2, kH - 1 - k / 3, 140, 170, 220, 0.9f);
        for (const Hit& h : hits) {  // under the pointer: an item's tooltip (the standard one), or a button's
            if (!inside(h.r)) continue;
            if ((h.kind == kBagItem && h.index < bag.size()) || (h.kind == kJunkItem && h.index < junk.size())) {
                const Entry& e = h.kind == kBagItem ? bag[h.index] : junk[h.index];
                ItemTip t;
                t.name = e.name;
                t.rarity = e.rarity;
                t.level = e.level;
                t.type = e.type;
                t.count = e.count;
                t.command = widen(e.key);
                t.hint = h.kind == kBagItem ? L"Click: put it on your junk list" : L"Click: take it off your junk list";
                draw_item_tip(canvas, text, mouse_x, mouse_y, kW, kH, t);
                break;
            }
            if (h.kind == kRowItem && h.row) {
                ItemTip t;
                t.name = h.row->text;
                t.rarity = h.row->rarity;
                t.level = h.row->level;
                t.type = h.row->type;
                t.count = h.row->count;
                t.command = h.row->command;
                t.hint = h.row->tip;
                draw_item_tip(canvas, text, mouse_x, mouse_y, kW, kH, t);
                break;
            }
            std::wstring tip;
            if (h.tip) tip = *h.tip;
            if (tip.empty()) continue;
            // a paragraph (between line breaks) that starts with kRedLine is a warning: drawn in red, the mark left out
            std::vector<std::wstring> lines;
            std::vector<bool> warn;
            for (size_t at = 0; at <= tip.size();) {
                size_t nl = tip.find(L'\n', at);
                if (nl == std::wstring::npos) nl = tip.size();
                std::wstring para = tip.substr(at, nl - at);
                const bool red = !para.empty() && para[0] == kRedLine;
                if (red) para.erase(0, 1);
                for (std::wstring& l : wrap(para, 420)) {
                    lines.push_back(std::move(l));
                    warn.push_back(red);
                }
                at = nl + 1;
            }
            int tw = 0;
            for (const std::wstring& l : lines) tw = std::max(tw, text.width(l));
            tw += 16;
            const int th = 22 * static_cast<int>(lines.size()) + 8;
            const int tx2 = std::clamp(mouse_x + 14, 0, std::max(0, kW - tw)), ty = std::clamp(mouse_y + 20, 0, std::max(0, kH - th));
            box(tx2, ty, tx2 + tw, ty + th, 30, 30, 36, 1.0f);
            frame_box(tx2, ty, tx2 + tw, ty + th, 1, 120, 120, 130);
            int ly = ty + 4;
            for (size_t i = 0; i < lines.size(); ++i) {
                if (warn[i]) text.draw(canvas, tx2 + 8, ly, lines[i], 255, 90, 80);
                else text.draw(canvas, tx2 + 8, ly, lines[i], 240, 240, 240);
                ly += 22;
            }
            break;
        }
        changed = true;
    }

    // Closes FlameKit's window (anything waiting for a key or being moved is dropped); `why` for the log.
    void close(const char* why) {
        stop_capture();  // (0.15.112) a key setting of the Windows tab waiting for a key: not any more
        open = close_asked = drop_open = false;
        moved_junk.clear();
        moved_bag.clear();
        show_junk.clear();
        show_bag.clear();
        mouse_x = mouse_y = -1;
        visible = false;
        changed = true;
        tell_view();
        FK_LOG(fklog::kInfo, "window: closed (%s)", why);
    }

    void update(const Frame& f) override {
        // (0.15.190) Set Pointer Key: the first key or mouse button pressed now (not the left button: it clicks; not the
        // window's key; Esc stops waiting) becomes the pointer key. The plain Shift/Ctrl/Alt codes are left out: their
        // left or right one is taken. A key already down when the wait began counts only after it was let go.
        if (capture_ptr) {
            if (!open || current != "windows") {
                capture_ptr = false;
                act("opt", "k:pointer_key:c");
            } else {
                const uint32_t wk = settings().window_vk;
                for (uint32_t vk = 0x02; vk <= 0xFE && capture_ptr; ++vk) {
                    if (vk == 0x03 || (vk >= 0x10 && vk <= 0x12) || vk == wk) continue;
                    const bool down = (GetAsyncKeyState(static_cast<int>(vk)) & 0x8000) != 0;
                    if (!down) { ptr_seen_down.erase(vk); continue; }
                    if (ptr_seen_down.count(vk)) continue;
                    if (vk == VK_ESCAPE) {
                        capture_ptr = false;
                        act("opt", "k:pointer_key:c");
                        break;
                    }
                    capture_ptr = false;
                    act("key", pointer_key_name(vk));  // the Lua part's Settings takes it as pointer_key
                    FK_LOG(fklog::kInfo, "window: pointer key set to %s", pointer_key_name(vk).c_str());
                }
            }
        }
        if (open && current == "about" && !readme.have_text && readme_status.empty()) fetch_readme();  // opened on it
        if (open && current == "about" && !readme.have_text) {  // README.md has come (or could not be had)
            std::lock_guard<std::mutex> l(g_readme.lock);
            if (g_readme.done) {
                if (g_readme.failed) readme_status = L"README.md could not be loaded from GitHub (no internet?).";
                else readme.take_text(g_readme.text);
                g_readme.done = false;
                dirty = true;
            }
        }
        // the Lua part asks for the window on a tab (after an update: What's New; features/changes.lua): ui_open.dat
        // holds the tab's id; opened once, the file is deleted
        if (!open && f.now >= next_open_check) {
            next_open_check = f.now + 500;
            const std::wstring file = g_flamekit_dir + L"ui_open.dat";
            if (f.in_world && f.game_front && GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES) {
                const std::string tab = read_text(file, 64);
                DeleteFileW(file.c_str());
                std::string id;
                for (char c : tab)
                    if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') id += c;
                if (!id.empty()) current = id;
                g_ui_request = true;
                FK_LOG(fklog::kInfo, "window: opened by the Lua part on tab %s", current.c_str());
            }
        }
        // (0.15.79, owner) the window key toggles: open, the key closes it. The key is seen twice when the window has the
        // keyboard (its own key message and the game thread's key check), so a second press within 400 ms is the same one.
        bool want_toggle = g_ui_request.exchange(false);
        if (key_toggle_pending) {
            key_toggle_pending = false;
            want_toggle = true;
        }
        if (want_toggle && open && (capture_win >= 0 || f.now - capture_end < 600)) want_toggle = false;  // a key being set
        if (want_toggle) {
            if (f.now - last_toggle < 400) {
                // the same press, seen a second time
            } else if (open) {
                last_toggle = f.now;
                close_asked = true;
            } else if (f.game_front) {
                last_toggle = f.now;
                open = true;
                if (version.empty()) version = version_in(g_flamekit_dir + L"mod.json");
                list_stamp = tabs_stamp = 0;  // read at once
                dirty = true;
                FK_LOG(fklog::kInfo, "window: opened (its key), tab %s", current.c_str());
            } else {
                FK_LOG(fklog::kInfo, "window: its key ignored: the game's window is not the front window");
            }
        }
        if (open && (close_asked || !f.in_world)) close(close_asked ? "its key, Esc or its x" : "the world ended");
        if (!open) return;
        tell_view();
        const uint64_t ls = stamp_of(g_flamekit_dir + L"ui_list.dat"), ts = stamp_of(g_flamekit_dir + L"ui_tabs.dat");
        if (ls != list_stamp && read_list()) {
            list_stamp = ls;
            dirty = true;
            auto go_to = [&](std::string& key, const std::vector<Entry>& list, size_t& page, int rows_n) {
                for (size_t i = 0; i < list.size() && !key.empty(); ++i)
                    if (list[i].key == key) {
                        page = i / static_cast<size_t>(std::max(1, kCols * rows_n));
                        key.clear();
                    }
            };
            go_to(show_junk, junk, junk_page, kJunkRows);
            go_to(show_bag, bag, bag_page, kBagRows);
        }
        if (ts != tabs_stamp && read_tabs()) {
            tabs_stamp = ts;
            dirty = true;
            bool known = false;
            for (const Tab& t : tabs) known = known || t.id == current;
            if (!known && !tabs.empty()) {
                current = tabs[0].id;
                tell_view();
            }
        }
        LayoutEntry& e = g_layout.get("window");  // its size and place: the player's (ui_layout.txt), else the defaults
        // (0.15.123) the default: the owner's layout at 1920x1080 (895 wide, 1064 of 1080 high), the height scaled
        const int w = std::clamp(e.w > 0 ? e.w : kDefW, kMinW, std::max(kMinW, f.gw));
        const int h = std::clamp(e.h > 0 ? e.h : (f.gh * 9852 + 5000) / 10000, kMinH, std::max(kMinH, f.gh));
        if (w != kW || h != kH) {
            kW = w;
            kH = h;
            dirty = true;
        }
        if (dirty) {
            dirty = false;
            draw();
        }
        visible = true;
        const int x = e.x >= 0 ? e.x : (f.gw * 2964 + 5000) / 10000, y = e.y >= 0 ? e.y : (f.gh * 102 + 5000) / 10000;
        place(std::clamp(x, 0, std::max(0, f.gw - kW)), std::clamp(y, 0, std::max(0, f.gh - kH)));
    }

    // A drag of FlameKit's window ended: its place and size are saved.
    void end_win_drag() {
        win_drag = kStill;
        LayoutEntry& e = g_layout.get("window");
        e.x = rect.left;
        e.y = rect.top;
        e.w = kW;
        e.h = kH;
        g_layout.save();
        FK_LOG(fklog::kInfo, "window: placed at %d,%d, %dx%d", e.x, e.y, e.w, e.h);
    }

    bool wants_mouse() const override { return open; }
    bool wants_keys() const override { return open; }
    void key(WPARAM vk) override {
        const uint32_t wk = settings().window_vk;
        if (vk == VK_ESCAPE) {
            close_asked = true;
            return;
        }
        if (current == "windows" && capture_win >= 0) {  // (0.15.195) waiting for a key: even the window key is the answer
            capture_win = -1;
            capture_end = GetTickCount64();
            std::string name = emf::keys::detail::key_name(static_cast<uint32_t>(vk));
            if (name.rfind("key ", 0) == 0) name = name.substr(4);
            act("key", name);
            return;
        }
        if (wk && vk == wk) {  // the window key: the same toggle as the game thread's key check (deduplicated in update)
            key_toggle_pending = true;
            return;
        }
        // any other key: to the Lua part (a setting's Change takes it as the setting's key; else the shown tab's feature)
        if (current == "windows") {  // only a key setting waiting for a key takes it (0.15.112)
            if (capture_win < 0) return;
            capture_win = -1;  // the Lua part's Settings ends its own wait when it takes the key
        }
        std::string name = emf::keys::detail::key_name(static_cast<uint32_t>(vk));
        if (name.rfind("key ", 0) == 0) name = name.substr(4);  // "key 0xba": the setting is written "0xba"
        act("key", name);
    }
    // Another program took the front (a click on it, Alt+Tab): the window stays open (owner, 0.15.41), like the pinned
    // windows; it no longer gets the keys until it is clicked again (WM_MOUSEACTIVATE gives it the front back). F4, Esc
    // and its x close it.
    void lost_front() override {
        if (open) FK_LOG(fklog::kInfo, "window: another program took the front: the window stays open");
    }
    void mouse_left() override {
        mouse_x = mouse_y = -1;
        dirty = true;
    }
    void mouse(UINT msg, int x, int y) override {
        if (msg == WM_MOUSEMOVE) {
            if (win_drag == kMoving) {  // dragged by its title bar
                LayoutEntry& e = g_layout.get("window");
                e.x = rect.left + x - win_grab.x;
                e.y = rect.top + y - win_grab.y;
            } else if (win_drag == kSizing) {  // resized from its lower right corner
                LayoutEntry& e = g_layout.get("window");
                e.w = x + win_grab.x;
                e.h = y + win_grab.y;
            }
            if (thumb_drag) {  // the scroll bar's thumb follows the pointer
                const int track_h = track_r.bottom - track_r.top, thumb_h = thumb_r.bottom - thumb_r.top;
                if (track_h > thumb_h) scroll_to((y - thumb_grab - track_r.top) * max_scroll / (track_h - thumb_h));
            }
            if (x != mouse_x || y != mouse_y) {
                mouse_x = x;
                mouse_y = y;
                dirty = true;
            }
            return;
        }
        if (msg == WM_LBUTTONUP) {
            if (win_drag != kStill) end_win_drag();
            if (thumb_drag) {
                thumb_drag = false;
                dirty = true;
            }
            return;
        }
        if (msg != WM_LBUTTONDOWN) return;
        const bool was_open = drop_open;
        drop_open = false;
        const int list_was = list_open;
        list_open = -1;
        dirty = true;
        for (auto it = hits.rbegin(); it != hits.rend(); ++it) {  // the last drawn is on top (the drop-down's options)
            const Hit& h = *it;
            if (x < h.r.left || y < h.r.top || x >= h.r.right || y >= h.r.bottom) continue;
            switch (h.kind) {
            case kTab:
                if (h.index < tabs.size() && tabs[h.index].id != current) {
                    stop_capture();
                    current = tabs[h.index].id;
                    rows_page = 0;
                    rows_scroll = 0;
                    if (current == "about") fetch_readme();
                    FK_LOG(fklog::kInfo, "window: tab %s", current.c_str());
                    tell_view();
                }
                break;
            case kPinShow:
                if (h.index < g_pinned.size()) {
                    LayoutEntry& e = g_pinned[h.index]->lay();
                    e.hidden = !e.hidden;
                    g_pinned[h.index]->dirty = true;
                    g_layout.save();
                    FK_LOG(fklog::kInfo, "window: pinned window %s %s", g_pinned[h.index]->id.c_str(), e.hidden ? "hidden" : "shown");
                }
                break;
            case kPinReset:
                if (h.index == g_pinned.size()) {  // FlameKit's window: its default place and size
                    g_layout.get("window") = LayoutEntry{};
                    g_layout.save();
                    FK_LOG(fklog::kInfo, "window: back to its first place and size");
                } else if (h.index < g_pinned.size()) {
                    g_pinned[h.index]->lay() = LayoutEntry{};
                    g_pinned[h.index]->dirty = true;
                    g_layout.save();
                    FK_LOG(fklog::kInfo, "window: pinned window %s back to its default place", g_pinned[h.index]->id.c_str());
                }
                break;
            case kMapShow:  // (0.15.139) switched by the Lua part's Settings, like "Hide all of FlameKit"
                act("opt", "b:map_show");
                break;
            case kMapReset:
                emf::set_setting(kKit, "map_x", "-1");
                emf::set_setting(kKit, "map_y", "-1");
                g_layout.get("minimap") = LayoutEntry{};  // (0.15.628) the windowed minimap's place and size too
                g_layout.save();
                emf::set_setting(kKit, "map_full", "0");
                FK_LOG(fklog::kInfo, "window: the minimap back to its default place");
                break;
            case kResetAll:  // (0.15.139, owner) every pinned window, the minimap and this menu
                for (PinnedLayer* p : g_pinned) {
                    const bool hidden = p->lay().hidden;  // shown or hidden stays as it is
                    p->lay() = LayoutEntry{};
                    p->lay().hidden = hidden;
                    p->dirty = true;
                }
                g_layout.get("window") = LayoutEntry{};
                g_layout.get("minimap") = LayoutEntry{};  // (0.15.628) the windowed minimap
                g_layout.save();
                emf::set_setting(kKit, "map_x", "-1");
                emf::set_setting(kKit, "map_y", "-1");
                emf::set_setting(kKit, "map_full", "0");
                FK_LOG(fklog::kInfo, "window: every window back to its default place");
                break;
            case kClose:
                close_asked = true;
                break;
            case kOpt:
                if (h.index < opts.size()) act("opt", opts[h.index].key);
                break;
            case kHideBuild:  // the setting is switched by the Lua part (features/settings.lua), like the Auto Junk List's options
                act("opt", "b:ui_hide_build");
                break;
            case kEmfUpdate:  // (0.15.455) the same way: EMF's own setting emf_update, saved by the Lua part
                act("opt", "b:emf_update");
                FK_LOG(fklog::kInfo, "window: Keep EMF updated %s", settings().emf_update ? "off" : "on");
                break;
            case kWinKey:  // (0.15.112) wait for a key (the same click again: stop waiting)
                if (h.index < kWinKeyCount) {
                    const int i = static_cast<int>(h.index);
                    act("opt", std::string("k:") + kWinKeys[i].key + ":c");
                    capture_win = capture_win == i ? -1 : i;  // another one waiting: the Lua part switches to this one too
                }
                break;
            case kWinToggle:
                act("opt", "b:pointer_toggle");
                break;
            case kWinPtrKey:  // (0.15.190) wait for any key or mouse button (update() takes it); the same click again: stop
                act("opt", "k:pointer_key:c");  // the Lua part's Settings waits for it too
                capture_ptr = !capture_ptr;
                ptr_seen_down.clear();
                for (uint32_t vk = 0x02; capture_ptr && vk <= 0xFE; ++vk)  // what is down now is not the answer
                    if ((GetAsyncKeyState(static_cast<int>(vk)) & 0x8000) != 0) ptr_seen_down.insert(vk);
                break;
            case kScrollThumb:
                thumb_drag = true;
                thumb_grab = y - thumb_r.top;
                break;
            case kScrollTrack:  // above or below the thumb: a view's height up or down
                scroll_to(rows_scroll + (y < thumb_r.top ? -1 : 1) * (kViewBottom - kViewTop - 40));
                break;
            case kChangeLog:
                g_changelog_request = true;
                FK_LOG(fklog::kInfo, "window: Change Log");
                break;
            case kCheckUpdates:
                web_update::g_check_now = true;
                g_update_ask_until = GetTickCount64() + 20000;
                FK_LOG(fklog::kInfo, "window: Check for updates");
                break;
            case kRowButton:
            case kRowItem:
                if (h.kind == kRowItem && h.index == 0) break;  // an item tile without a click
                act("tab", rows_of + "/" + std::to_string(generation) + "/" + std::to_string(h.index));
                break;
            case kListBox:  // open (or close) a drop-down; the list starts with the chosen entry near the top
                if (list_was != static_cast<int>(h.index) && h.index < rows.size()) {
                    list_open = static_cast<int>(h.index);
                    list_scroll = 0;
                    const std::vector<ListOpt>& l = rows[h.index].list;
                    for (size_t k = 0; k < l.size(); ++k)
                        if (l[k].selected) list_scroll = std::max(0, static_cast<int>(k) - 3);
                }
                break;
            case kListOpt:
                if (h.index == 0) {  // a heading or the bar: the list stays open
                    list_open = list_was;
                    break;
                }
                act("tab", rows_of + "/" + std::to_string(generation) + "/" + std::to_string(h.index));
                break;
            case kRowPrev: if (rows_page > 0) --rows_page; break;
            case kRowNext: ++rows_page; break;
            // A moved item gets a gold frame where it went. Moved straight back (the player changed their mind), it
            // gets none: it is back where it was.
            case kBagItem:
                if (h.index < bag.size()) {
                    const std::string& key = bag[h.index].key;
                    act("junk", key);
                    if (!moved_bag.erase(key)) moved_junk.insert(key);
                    show_junk = key;
                }
                break;
            case kJunkItem:
                if (h.index < junk.size()) {
                    const std::string& key = junk[h.index].key;
                    act("keep", key);
                    if (!moved_junk.erase(key)) moved_bag.insert(key);
                    show_bag = key;
                }
                break;
            case kAuto: act("auto", auto_on ? "0" : "1"); break;
            case kDump: act("dump", "-"); break;
            case kDrop: drop_open = !was_open; break;
            case kDropOption: act("action", h.index == 1 ? "delete" : "drop"); break;
            case kBagPrev: if (bag_page > 0) --bag_page; break;
            case kBagNext: ++bag_page; break;
            case kJunkPrev: if (junk_page > 0) --junk_page; break;
            case kJunkNext: ++junk_page; break;
            }
            return;
        }
        // nothing to click there: the lower right corner resizes the window, the title bar moves it
        if (x >= kW - kGrip && y >= kH - kGrip) {
            win_drag = kSizing;
            win_grab = {kW - x, kH - y};
        } else if (y < kTitle) {
            win_drag = kMoving;
            win_grab = {x, y};
            LayoutEntry& e = g_layout.get("window");
            e.x = rect.left;
            e.y = rect.top;
        }
    }
};

// ---- the backdrop: the whole game window takes the pointer while FlameKit's window is open ----
// Fully clear pixels of a layered window let the mouse through to the game, which hides its pointer over its own
// window. While FlameKit's window is open, this layer covers the game window with pixels that are as good as clear
// (alpha 1 of 255) so the pointer stays visible everywhere; a click outside FlameKit's window does nothing.
// ---- FlameKit's Experimental window (0.15.74, owner): Fast Travel, PvP and the test monsters while playing ----
// A pinned window (title bar, moved, sized, hidden like the others; its key exp_window_key shows and hides it). Its rows
// come from the Lua part (features/experimental.lua F.window_rows) in emf\mods\flamekit\ui_exp.dat: "gen <n>", then
// "r" lines as in ui_tabs.dat (kinds h heading, t text, s separator, b button, l label, d drop-down), then "end". A click
// goes back through FlameKit's window's ui_actions.txt as "exp <generation>/<button number>". Clicks need the pointer
// key held, as on every pinned window. The drop-down's list opens in the window, which grows while it is open.
// (0.15.309, owner 2026-11-20 10:00: "Companion Roster needs to be its own complete window") the same window serves the
// Companion Roster too (second constructor): rows in ui_roster.dat, clicks as "ros ...", shown and hidden when
// ui_roster_toggle.request appears (its button in the Experimental tab), hidden at first. Row kind e (both): a text
// box; a click puts the keyboard there (the overlay takes the front), typing edits it, Enter sends
// "<verb> <generation>/<number>/<the text as hex UTF-8>", Esc or a click elsewhere drops it.
struct ExperimentalLayer : PinnedLayer {
    struct Opt {
        int number = 0;
        bool heading = false, selected = false, has_colour = false;
        uint8_t r = 0, g = 0, b = 0;
        std::wstring label;
    };
    struct Row {
        char kind = 't';
        bool same = false, selected = false, disabled = false, dim = false, has_colour = false;
        uint8_t r = 0, g = 0, b = 0;
        int number = 0;
        std::wstring text, tip;  // tip: its tooltip (0.15.97: shown while the pointer is over it)
        std::vector<Opt> list;
    };
    struct Placed {
        size_t row;
        RECT box;                        // content coordinates
        std::vector<std::wstring> lines;  // a text row's lines
    };
    struct Hit {
        RECT r;
        int kind;  // 0 a button (number), 1 a drop-down (row), 2 a list entry (number), 3 the list (nothing)
        int value;
    };
    WindowLayer* window = nullptr;  // its act() writes the click for the Lua part
    std::wstring file_name = L"ui_exp.dat";  // (0.15.309) its rows
    std::string verb = "exp";                 // its clicks' word in ui_actions.txt
    std::wstring toggle_request;              // shown and hidden when this file appears (empty: its key, exp_window_key)
    uint64_t next_ask = 0;
    int edit_row = -1;                        // the text box being typed in (-1: none)
    std::wstring edit_text;
    std::vector<Row> rows;
    uint64_t gen = 0, stamp = 0, next_read = 0;
    std::vector<Placed> placed;
    std::vector<Hit> hits;
    int laid_w = -1, content_h = 0;
    int list_open = -1, list_scroll = 0;
    RECT list_box{};
    int hover_x = -1, hover_y = -1;
    static constexpr int kLine = 26, kListMax = 12, kBtnH = 28;

    uint32_t hotkey() const override { return toggle_request.empty() ? settings().exp_vk : 0; }
    // right side, left of the PvP Leaderboard's place (12 px + its 300 + 12 px from the right edge)
    ExperimentalLayer() : PinnedLayer("experimental", L"Experimental", 256) {  // right, 121 px from the edge
        def_right_px = 121;
        def_y_pt = 1889;
        default_h = 500;
        hide_in_menus = true;
        max_w = 760;
    }
    // (0.15.309) the Companion Roster: in the middle, hidden until its button shows it
    ExperimentalLayer(std::string i, std::wstring t, std::wstring file, std::string v, std::wstring request)
        : PinnedLayer(std::move(i), std::move(t), 560) {
        file_name = std::move(file);
        verb = std::move(v);
        toggle_request = std::move(request);
        def_center = true;
        def_y_pt = 1200;
        default_h = 760;
        hide_in_menus = true;
        default_hidden = true;
        max_w = 1000;
    }

    bool wants_keys() const override { return visible && edit_row >= 0; }
    // Closes the text box being edited.
    void stop_edit(const char* how) {
        if (edit_row < 0) return;
        edit_row = -1;
        edit_text.clear();
        dirty = true;
        FK_LOG(fklog::kDebug, "%s: text box closed (%s)", id.c_str(), how);
    }
    void key(WPARAM vk) override {
        if (edit_row < 0) return;
        if (vk == VK_ESCAPE) {
            stop_edit("Esc");
        } else if (vk == VK_BACK) {
            if (!edit_text.empty()) edit_text.pop_back();
            dirty = true;
        } else if (vk == VK_RETURN) {
            const int number = edit_row < static_cast<int>(rows.size()) ? rows[static_cast<size_t>(edit_row)].number : 0;
            if (number > 0 && window) {
                std::string utf8;
                const int n = WideCharToMultiByte(CP_UTF8, 0, edit_text.c_str(), static_cast<int>(edit_text.size()), nullptr, 0, nullptr, nullptr);
                if (n > 0) {
                    utf8.resize(static_cast<size_t>(n));
                    WideCharToMultiByte(CP_UTF8, 0, edit_text.c_str(), static_cast<int>(edit_text.size()), utf8.data(), n, nullptr, nullptr);
                }
                static const char* hex = "0123456789abcdef";
                std::string h;
                for (unsigned char c : utf8) {
                    h.push_back(hex[c >> 4]);
                    h.push_back(hex[c & 15]);
                }
                window->act(verb, std::to_string(gen) + "/" + std::to_string(number) + (h.empty() ? "" : "/" + h));
            }
            stop_edit("Enter");
        }
    }
    void chr(WPARAM ch) override {
        if (edit_row < 0 || ch < 0x20 || ch == 0x7f) return;  // Backspace, Enter and Esc come as keys
        if (edit_text.size() < 40) edit_text.push_back(static_cast<wchar_t>(ch));
        dirty = true;
    }
    void lost_front() override { stop_edit("another window took the front"); }

    // A row text from the file: \n escapes back into line breaks.
    static std::wstring unescape(const std::string& s) {
        std::wstring w = widen(s);
        std::wstring out;
        for (size_t i = 0; i < w.size(); ++i) {
            if (w[i] == L'\\' && i + 1 < w.size() && w[i + 1] == L'n') {
                out += L'\n';
                ++i;
            } else {
                out += w[i];
            }
        }
        return out;
    }
    // A colour "rrggbb" into r, g, b; false when it is not one.
    static bool colour(const std::string& c, uint8_t& r, uint8_t& g, uint8_t& b) {
        if (c.size() != 6) return false;
        const unsigned long rgb = std::strtoul(c.c_str(), nullptr, 16);
        r = static_cast<uint8_t>(rgb >> 16), g = static_cast<uint8_t>(rgb >> 8), b = static_cast<uint8_t>(rgb);
        return true;
    }

    // Reads this window's rows file (ui_exp.dat or ui_roster.dat) when it changed; true when it did.
    bool read_file() {
        const std::wstring file = g_flamekit_dir + file_name;
        const uint64_t st = file_stamp(file);
        if (st == stamp) return false;
        FILE* fp = _wfsopen(file.c_str(), L"rb", _SH_DENYNO);
        if (!fp) return false;
        std::string all;
        char buf[8192];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, fp)) > 0) all.append(buf, n);
        fclose(fp);
        std::vector<Row> got;
        uint64_t g = 0;
        bool complete = false;
        size_t at = 0;
        while (at < all.size()) {
            size_t nl = all.find('\n', at);
            if (nl == std::string::npos) nl = all.size();
            std::string line = all.substr(at, nl - at);
            at = nl + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line == "end") {
                complete = true;
                break;
            }
            std::vector<std::string> f;
            for (size_t p = 0;;) {
                const size_t tab = line.find('\t', p);
                f.push_back(line.substr(p, tab == std::string::npos ? std::string::npos : tab - p));
                if (tab == std::string::npos) break;
                p = tab + 1;
            }
            if (f[0] == "gen" && f.size() >= 2) {
                g = std::strtoull(f[1].c_str(), nullptr, 10);
            } else if (f[0] == "r" && f.size() >= 10) {
                Row r;
                r.kind = f[1].empty() ? 't' : f[1][0];
                r.same = f[2] == "1";
                r.selected = f[3] == "1";
                r.disabled = f[4] == "1";
                r.dim = f[5] == "1";
                r.has_colour = colour(f[6], r.r, r.g, r.b);
                r.number = std::atoi(f[7].c_str());
                r.text = unescape(f[8]);
                r.tip = unescape(f[9]);
                if (r.kind == 'd') {
                    for (size_t k = 10; k < f.size(); ++k) {
                        const std::string& e = f[k];
                        const size_t a = e.find('\x1f'), b = a == std::string::npos ? a : e.find('\x1f', a + 1),
                                     c = b == std::string::npos ? b : e.find('\x1f', b + 1);
                        if (c == std::string::npos) continue;
                        Opt o;
                        o.number = std::atoi(e.substr(0, a).c_str());
                        o.heading = e[a + 1] == 'h';
                        o.selected = e[a + 1] == 's';
                        o.has_colour = colour(e.substr(b + 1, c - b - 1), o.r, o.g, o.b);
                        o.label = unescape(e.substr(c + 1));
                        r.list.push_back(std::move(o));
                    }
                }
                got.push_back(std::move(r));
            }
        }
        if (!complete) return false;
        stamp = st;
        gen = g;
        if (list_open >= static_cast<int>(got.size()) || (list_open >= 0 && got[static_cast<size_t>(list_open)].kind != 'd')) list_open = -1;
        if (edit_row >= static_cast<int>(got.size()) || (edit_row >= 0 && got[static_cast<size_t>(edit_row)].kind != 'e')) stop_edit("the rows changed");
        rows = std::move(got);
        laid_w = -1;
        FK_LOG(fklog::kDebug, "%s: rows read: %d row(s), generation %llu", id.c_str(), static_cast<int>(rows.size()),
               static_cast<unsigned long long>(gen));
        return true;
    }

    bool refresh(const Frame& f) override {
        bool again = false;
        bool asked = false;  // (0.15.309) the Companion Roster's button
        if (!toggle_request.empty() && f.now >= next_ask) {
            next_ask = f.now + 100;
            const std::wstring req = g_flamekit_dir + toggle_request;
            if (GetFileAttributesW(req.c_str()) != INVALID_FILE_ATTRIBUTES) {
                DeleteFileW(req.c_str());
                asked = true;
            }
        }
        if (((toggle_request.empty() && g_exp_toggle.exchange(false)) || asked) && f.in_world) {
            LayoutEntry& e = lay();
            e.hidden = !e.hidden;
            g_layout.save();
            FK_LOG(fklog::kInfo, "%s: %s (%s)", id.c_str(), e.hidden ? "hidden" : "shown", asked ? "its button" : "its key");
            again = true;
        }
        if (edit_row >= 0 && lay().hidden) stop_edit("the window was hidden");
        if (f.now >= next_read) {
            next_read = f.now + 200;
            if (read_file()) again = true;
        }
        return again;
    }

    // Wraps text to `width` pixels.
    std::vector<std::wstring> wrap_text(const std::wstring& t, int width) {
        std::vector<std::wstring> out = wrap_words(text, t, width);
        if (out.size() > 1 && out.back().empty()) out.pop_back();  // a text ending in "\n": no empty line after it (as before)
        return out;
    }

    // The width of a drop-down list for row r. (0.15.540, owner 2026-11-24 07:40: the Spawn Nodes window's "Within 2 m"
    // box "could be shorter ... it just needs to be a little bit longer than the longest text in the box"): its longest
    // entry plus room for the arrow, no longer at least 200 px (every Experimental-style window: Experimental, Companion
    // Roster, Spawn Nodes).
    int list_width(const Row& r, int width) {
        int widest = text.width(r.text);
        for (const Opt& o : r.list) widest = std::max(widest, text.width(o.label) + (o.heading ? 0 : 12));
        return std::min(width - 16, std::max(60, widest + 44));
    }

    // Places the rows (buttons, labels, drop-downs, text boxes) for `width` pixels; again only when the width changed.
    void lay_out(int width) {
        if (laid_w == width) return;
        laid_w = width;
        placed.clear();
        const int left = 8, right = width - 8;
        int x = left, y = 2, line_h = 0;
        auto newline = [&] {
            if (line_h > 0) y += line_h + 5;
            x = left;
            line_h = 0;
        };
        std::vector<int> form_lab, form_lst;  // (0.15.539) form alignment
        form_widths(rows, [&](const Row& r) { return text.width(r.text) + 6; }, [&](const Row& r) { return list_width(r, width); }, form_lab, form_lst);
        for (size_t i = 0; i < rows.size(); ++i) {
            const Row& r = rows[i];
            if (r.kind == 'b' || r.kind == 'l' || r.kind == 'd' || r.kind == 'e') {
                int w = std::max(30, text.width(r.text) + 18);
                if (r.kind == 'l') w = form_lab[i] >= 0 ? form_lab[i] + 10 : text.width(r.text) + 6;
                if (r.kind == 'd') w = form_lst[i] >= 0 ? form_lst[i] : list_width(r, width);
                if (r.kind == 'e') w = std::min(width - 16, 240);
                if (!(r.same && x > left && x + w <= right)) newline();
                placed.push_back({i, {x, y, x + w, y + kBtnH}, {}});
                x += w + 5;
                line_h = std::max(line_h, kBtnH);
            } else {
                newline();
                if (r.kind == 's') {
                    placed.push_back({i, {left, y + 4, right, y + 5}, {}});
                    y += 10;
                } else {
                    std::vector<std::wstring> lines = wrap_text(r.text, right - left);
                    const int lh = r.kind == 'h' ? 22 : 19;
                    const int h = lh * static_cast<int>(lines.size()) + (r.kind == 'h' && i > 0 ? 6 : 0);
                    placed.push_back({i, {left, y + (r.kind == 'h' && i > 0 ? 6 : 0), right, y + h}, std::move(lines)});
                    y += h + 2;
                }
            }
        }
        newline();
        content_h = y + 2;
    }

    // Where the open list goes: under its drop-down (content coordinates); the window grows to hold it.
    RECT list_place() {
        for (const Placed& p : placed)
            if (static_cast<int>(p.row) == list_open) {
                const int n = static_cast<int>(rows[p.row].list.size()), shown = std::max(1, std::min(n, kListMax));
                return {p.box.left, p.box.bottom + 2, p.box.right, p.box.bottom + 2 + shown * kLine};
            }
        return RECT{};
    }

    int content_height(int width) override {
        lay_out(width);
        int h = content_h;
        if (list_open >= 0) h = std::max(h, static_cast<int>(list_place().bottom) + 4);
        return h;
    }

    bool in(const RECT& r, int x, int y) const { return x >= r.left && y >= r.top && x < r.right && y < r.bottom; }

    void draw_content(int top, int width) override {
        lay_out(width);
        hits.clear();
        auto shift = [&](RECT r) { return RECT{r.left, r.top + top, r.right, r.bottom + top}; };
        for (const Placed& p : placed) {
            const Row& r = rows[p.row];
            const RECT b = shift(p.box);
            if (r.kind == 's') {
                box(b.left, b.top, b.right, b.bottom, 90, 90, 100, 1.0f);
            } else if (r.kind == 'b') {
                const bool over = g_pointer_mode && !r.disabled && in(p.box, hover_x, hover_y);
                if (r.selected && r.has_colour) box(b.left, b.top, b.right, b.bottom, r.r * 0.45f, r.g * 0.45f, r.b * 0.45f, 1.0f);
                else if (r.selected) box(b.left, b.top, b.right, b.bottom, 70, 140, 80, 1.0f);
                else box(b.left, b.top, b.right, b.bottom, over ? 74.0f : 52.0f, over ? 74.0f : 52.0f, over ? 84.0f : 60.0f, 1.0f);
                float tr = 240, tg = 240, tb = 240;
                if (r.disabled) tr = tg = tb = 120;
                else if (!r.selected && r.has_colour) tr = r.r, tg = r.g, tb = r.b;
                text.draw(canvas, b.left + (b.right - b.left - text.width(r.text)) / 2, b.top + 4, r.text, tr, tg, tb);
                if (!r.disabled) hits.push_back({p.box, 0, r.number});
            } else if (r.kind == 'l') {
                float cr = 220, cg = 220, cb = 225;
                if (r.has_colour) cr = r.r, cg = r.g, cb = r.b;
                text.draw(canvas, b.left, b.top + 4, r.text, cr, cg, cb);
            } else if (r.kind == 'e') {  // (0.15.309) a text box; the one being typed in shows the typed text and a caret
                const bool typing = edit_row == static_cast<int>(p.row);
                const bool over = g_pointer_mode && in(p.box, hover_x, hover_y);
                box(b.left, b.top, b.right, b.bottom, typing ? 30.0f : 24.0f, typing ? 34.0f : 26.0f, typing ? 46.0f : 32.0f, 1.0f);
                const float er = typing ? 120.0f : over ? 150.0f : 90.0f, eg = typing ? 160.0f : over ? 150.0f : 90.0f,
                            eb = typing ? 220.0f : over ? 165.0f : 104.0f;
                box(b.left, b.top, b.right, b.top + 1, er, eg, eb, 1.0f);
                box(b.left, b.bottom - 1, b.right, b.bottom, er, eg, eb, 1.0f);
                box(b.left, b.top, b.left + 1, b.bottom, er, eg, eb, 1.0f);
                box(b.right - 1, b.top, b.right, b.bottom, er, eg, eb, 1.0f);
                std::wstring t = typing ? edit_text : r.text;
                while (t.size() > 1 && text.width(t) > (b.right - b.left) - 20) t.erase(0, 1);  // the end stays in view
                text.draw(canvas, b.left + 6, b.top + 4, t, 240, 240, 240);
                if (typing) {
                    const int cx = b.left + 7 + text.width(t);
                    box(cx, b.top + 5, cx + 2, b.bottom - 5, 200, 220, 255, 1.0f);
                }
                hits.push_back({p.box, 4, static_cast<int>(p.row)});
            } else if (r.kind == 'd') {
                // (0.15.120) a disabled drop-down (the test monsters in PvP): greyed out, never opens
                if (r.disabled && list_open == static_cast<int>(p.row)) list_open = -1;
                const bool open_now = list_open == static_cast<int>(p.row),
                           over = g_pointer_mode && !r.disabled && in(p.box, hover_x, hover_y);
                box(b.left, b.top, b.right, b.bottom, over || open_now ? 66.0f : 44.0f, over || open_now ? 66.0f : 44.0f, over || open_now ? 76.0f : 52.0f, 1.0f);
                box(b.left, b.top, b.right, b.top + 1, 120, 120, 132, 1.0f);
                box(b.left, b.bottom - 1, b.right, b.bottom, 120, 120, 132, 1.0f);
                box(b.left, b.top, b.left + 1, b.bottom, 120, 120, 132, 1.0f);
                box(b.right - 1, b.top, b.right, b.bottom, 120, 120, 132, 1.0f);
                float cr = 240, cg = 240, cb = 240;
                if (r.disabled) cr = cg = cb = 120;
                else if (r.has_colour) cr = r.r, cg = r.g, cb = r.b;
                {  // (0.15.97) cut to the box, before the arrow: it ran out of the box in the owner's game
                    std::wstring t = r.text;
                    const int room = b.right - 28 - (b.left + 8);
                    while (t.size() > 2 && text.width(t) > room) {
                        t.resize(t.size() - 2);
                        t.push_back(L'\u2026');
                    }
                    text.draw(canvas, b.left + 8, b.top + 4, t, cr, cg, cb);
                }
                const int ax = b.right - 20, ay = b.top + 11;
                for (int k = 0; k < 6; ++k) {
                    const int ry = open_now ? ay + 5 - k : ay + k;
                    box(ax + k, ry, ax + 12 - k, ry + 1, 220, 220, 225, 1.0f);
                }
                if (!r.disabled) hits.push_back({p.box, 1, static_cast<int>(p.row)});
            } else {
                float cr = 220, cg = 220, cb = 225;
                if (r.kind == 'h') cr = 255, cg = 210, cb = 122;
                if (r.dim) cr = cg = cb = 150;
                if (r.has_colour) cr = r.r, cg = r.g, cb = r.b;
                int ly = b.top;
                for (const std::wstring& l : p.lines) {
                    text.draw(canvas, b.left, ly, l, cr, cg, cb);
                    ly += r.kind == 'h' ? 22 : 19;
                }
            }
        }
        list_box = RECT{};
        if (list_open >= 0) {  // the open list, over what is below it
            const Row& r = rows[static_cast<size_t>(list_open)];
            const RECT lr = list_place();
            const int n = static_cast<int>(r.list.size()), shown = (lr.bottom - lr.top) / kLine;
            list_scroll = std::clamp(list_scroll, 0, std::max(0, n - shown));
            list_box = lr;
            const RECT b = shift(lr);
            box(b.left, b.top, b.right, b.bottom, 28, 30, 38, 1.0f);
            box(b.left, b.top, b.right, b.top + 1, 150, 150, 165, 1.0f);
            box(b.left, b.bottom - 1, b.right, b.bottom, 150, 150, 165, 1.0f);
            hits.push_back({lr, 3, 0});
            for (int i = 0; i < shown && list_scroll + i < n; ++i) {
                const Opt& o = r.list[static_cast<size_t>(list_scroll + i)];
                const RECT er{lr.left + 1, lr.top + i * kLine, lr.right - 1, lr.top + (i + 1) * kLine};
                const RECT eb = shift(er);
                if (o.heading) {
                    text.draw(canvas, eb.left + 6, eb.top + 4, o.label, 255, 210, 122);
                    continue;
                }
                const bool over = g_pointer_mode && in(er, hover_x, hover_y);
                if (o.selected) box(eb.left, eb.top, eb.right, eb.bottom, 60, 120, 70, 1.0f);
                else if (over) box(eb.left, eb.top, eb.right, eb.bottom, 70, 72, 84, 1.0f);
                float cr = 235, cg = 235, cb = 240;
                if (o.has_colour) cr = o.r, cg = o.g, cb = o.b;
                text.draw(canvas, eb.left + 18, eb.top + 4, o.label, cr, cg, cb);
                hits.push_back({er, 2, o.number});
            }
            if (n > shown) {
                const int track = shown * kLine, th = std::max(14, track * shown / n);
                const int ty = b.top + (track - th) * list_scroll / std::max(1, n - shown);
                box(b.right - 5, ty, b.right - 2, ty + th, 140, 140, 155, 1.0f);
            }
        }
        // (0.15.97, owner: the explanations moved from text rows into tooltips) the tooltip of what the pointer is over:
        // under it, or above it when it does not fit below; as wide as the window
        if (list_open < 0 && g_pointer_mode && hover_x >= 0) {
            for (const Placed& p : placed) {
                const Row& r = rows[p.row];
                if (r.tip.empty() || !(r.kind == 'b' || r.kind == 'd' || r.kind == 'l' || r.kind == 'e') || !in(p.box, hover_x, hover_y)) continue;
                const std::vector<std::wstring> tl = wrap_words(little, r.tip, width - 16 - 16);
                const int lh = 17, h = static_cast<int>(tl.size()) * lh + 10;
                int y0 = static_cast<int>(p.box.bottom) + top + 4;
                if (y0 + h > canvas.h - 4) y0 = std::max(kHead + 2, static_cast<int>(p.box.top) + top - h - 4);
                const int x0 = 8, x1 = width - 8;
                box(x0, y0, x1, y0 + h, 20, 22, 28, 0.97f);
                box(x0, y0, x1, y0 + 1, 150, 150, 165, 1.0f);
                box(x0, y0 + h - 1, x1, y0 + h, 150, 150, 165, 1.0f);
                box(x0, y0, x0 + 1, y0 + h, 150, 150, 165, 1.0f);
                box(x1 - 1, y0, x1, y0 + h, 150, 150, 165, 1.0f);
                int ly = y0 + 5;
                for (const std::wstring& l : tl) {
                    little.draw(canvas, x0 + 8, ly, l, 230, 230, 235);
                    ly += lh;
                }
                break;
            }
        }
    }

    bool content_hover(int x, int y) override {
        if (x == hover_x && y == hover_y) return false;
        hover_x = x;
        hover_y = y;
        return true;
    }

    void content_click(int x, int y) override {
        const int was = list_open;
        list_open = -1;
        dirty = true;
        for (auto it = hits.rbegin(); it != hits.rend(); ++it) {  // the last drawn is on top (the list)
            if (!in(it->r, x, y)) continue;
            if (it->kind == 4) {  // (0.15.309) a text box: typed in from now on (its text to start with)
                if (edit_row != it->value) {
                    edit_row = it->value;
                    edit_text = rows[static_cast<size_t>(it->value)].text;
                    FK_LOG(fklog::kDebug, "%s: text box %d opened", id.c_str(), edit_row);
                }
                return;
            }
            stop_edit("a click elsewhere");
            if (it->kind == 0 && it->value > 0 && window) {
                window->act(verb, std::to_string(gen) + "/" + std::to_string(it->value));
            } else if (it->kind == 1) {
                if (was != it->value) {
                    list_open = it->value;
                    list_scroll = 0;
                    const std::vector<Opt>& l = rows[static_cast<size_t>(it->value)].list;
                    for (size_t k = 0; k < l.size(); ++k)
                        if (l[k].selected) list_scroll = std::max(0, static_cast<int>(k) - 3);
                }
            } else if (it->kind == 2 && it->value > 0 && window) {
                window->act(verb, std::to_string(gen) + "/" + std::to_string(it->value));
            } else if (it->kind == 3) {
                list_open = was;  // a heading or the bar: the list stays open
            }
            return;
        }
        stop_edit("a click elsewhere");
    }

    void wheel(int delta, int x, int y) override {
        const int cy = y - (kHead + 4) + scroll;
        if (list_open >= 0 && in(list_box, x, cy)) {
            list_scroll -= delta * 3 / WHEEL_DELTA;  // draw_content keeps it in range
            dirty = true;
            return;
        }
        PinnedLayer::wheel(delta, x, y);
    }
};

// ---- the Change Log window (0.15.193, owner) ----
// The About tab's Change Log button: changes.txt (what What's New showed until 0.15.193) in a scrollable box with an OK
// button, as the About window of 0.15.103 was. OK, Esc or Enter close it.
struct ChangeLogDialog : Layer {
    bool stays_in_build() const override { return true; }
    const char* name() const override { return "change log window"; }
    bool open = false, dirty = true, fonts = false, have_text = false;
    struct Line {
        std::wstring text;
        bool head = false, now = false, rule = false;  // now: this version's heading (blue); rule: a separator line
    };
    std::vector<Line> source, lines;  // source: changes.txt's lines; lines: wrapped to the box
    TextPainter text, head;
    RECT ok_r{}, box_r{};
    int mouse_x = -1, mouse_y = -1, scroll = 0, max_scroll = 0, w = 0, h = 0, wrapped_w = -1;
    bool dragging = false;  // the scroll bar's handle is held
    int bar_top = 0, bar_len = 0, thumb_y = 0, thumb_len = 0, grab = 0;
    std::wstring status = L"Nothing is written down about this version.";
    static constexpr int kHead = 32, kLine = 20;

    // Fills a rectangle with colour r, g, b at opacity a.
    void fill(int x0, int y0, int x1, int y1, float r, float g, float b, float a) {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) canvas.blend(x, y, r, g, b, a);
    }

    // changes.txt (beside mod.json): the versions newest first, "0.15.0 Nov 12, 2026" and then "- " lines. Shown as
    // What's New showed it until 0.15.193: this version, then "Previous Versions", up to 12 versions.
    void read_changes() {
        source.clear();
        const std::string mine = version_in(g_flamekit_dir + L"mod.json");
        const std::string all = read_text(g_flamekit_dir + L"changes.txt", 4u << 20);
        int shown = 0;
        bool skip = false;
        size_t at = 0;
        while (at < all.size()) {
            size_t nl = all.find('\n', at);
            if (nl == std::string::npos) nl = all.size();
            std::string l = all.substr(at, nl - at);
            at = nl + 1;
            if (!l.empty() && l.back() == '\r') l.pop_back();
            if (l.rfind("\xEF\xBB\xBF", 0) == 0) l.erase(0, 3);
            const bool heading = !l.empty() && std::isdigit(static_cast<unsigned char>(l[0])) && l.find('.') != std::string::npos &&
                                 l.find_first_not_of("0123456789.") > l.find('.');
            if (heading) {
                const size_t sp = l.find(' ');
                const std::string v = l.substr(0, sp);
                std::string date = sp == std::string::npos ? "" : l.substr(sp + 1);
                while (!date.empty() && date.back() == ' ') date.pop_back();
                skip = shown >= 12;
                if (skip) break;
                ++shown;
                if (shown == 2) {
                    if (!source.empty()) source.push_back({L"", false, false, false});
                    source.push_back({L"", false, false, true});
                    source.push_back({L"Previous Versions", true, false, false});
                }
                if (shown > 1) source.push_back({L"", false, false, false});
                source.push_back({widen(v + (date.empty() ? "" : " (" + date + ")")), true, v == mine, false});
                continue;
            }
            if (skip || shown == 0) continue;
            size_t k = l.find_first_not_of(" \t");
            if (k == std::string::npos) continue;
            if (l.compare(k, 2, "- ") == 0) k += 2;
            source.push_back({L"\u2022 " + widen(l.substr(k)), false, false, false});
        }
        have_text = !source.empty();
        wrapped_w = -1;
    }

    // Wraps the change log's lines to `width` pixels (again only when the width changed).
    void wrap(int width) {
        if (wrapped_w == width) return;
        wrapped_w = width;
        lines.clear();
        for (const Line& src : source) {
            TextPainter& tp = src.head ? head : text;
            if (src.text.empty()) {
                lines.push_back(src);
                continue;
            }
            const bool bullet = src.text.rfind(L"\u2022 ", 0) == 0;  // its next lines start under the text, not the dot
            for (std::wstring& l : wrap_words(tp, src.text, width, bullet ? L"  " : L"")) lines.push_back({std::move(l), src.head, src.now, false});
        }
    }

    // Draws the Change Log window: its title, the text and its scroll bar.
    void draw() {
        if (!fonts) {
            fonts = true;
            head.ready(g_screen, 17);
            text.ready(g_screen, 15);
        }
        resize(w, h);
        std::fill(pixels.begin(), pixels.end(), 0u);
        fill(0, 0, w, h, 14, 15, 19, 0.96f);
        fill(0, 0, w, kHead, 30, 34, 44, 1.0f);
        fill(0, 0, w, 1, 120, 160, 220, 1.0f);
        fill(0, h - 1, w, h, 120, 160, 220, 1.0f);
        fill(0, 0, 1, h, 120, 160, 220, 1.0f);
        fill(w - 1, 0, w, h, 120, 160, 220, 1.0f);
        head.draw(canvas, 12, 6, L"Change Log", 235, 225, 205);
        box_r = {14, kHead + 12, w - 14, h - 62};
        fill(box_r.left, box_r.top, box_r.right, box_r.bottom, 22, 24, 30, 1.0f);
        fill(box_r.left, box_r.top, box_r.right, box_r.top + 1, 70, 74, 86, 1.0f);
        fill(box_r.left, box_r.bottom - 1, box_r.right, box_r.bottom, 70, 74, 86, 1.0f);
        const int inner_w = box_r.right - box_r.left - 34, view_h = box_r.bottom - box_r.top - 12;
        if (!have_text) {
            text.draw(canvas, box_r.left + 12, box_r.top + 10, status, 150, 155, 165);
        } else {
            wrap(inner_w);
            const int total = static_cast<int>(lines.size()) * kLine;
            max_scroll = std::max(0, total - view_h);
            scroll = std::clamp(scroll, 0, max_scroll);
            for (size_t i = 0; i < lines.size(); ++i) {
                const int y = box_r.top + 6 + static_cast<int>(i) * kLine - scroll;
                if (y < box_r.top + 2 || y + kLine > box_r.bottom - 2) continue;  // only whole lines inside the box
                if (lines[i].rule) fill(box_r.left + 12, y + kLine / 2, box_r.right - 24, y + kLine / 2 + 1, 90, 90, 100, 1.0f);
                else if (lines[i].now) head.draw(canvas, box_r.left + 12, y, lines[i].text, 159, 210, 255);
                else if (lines[i].head) head.draw(canvas, box_r.left + 12, y, lines[i].text, 255, 210, 122);
                else text.draw(canvas, box_r.left + 12, y, lines[i].text, 225, 225, 230);
            }
            if (max_scroll > 0) {  // the scroll bar (0.15.115: dragged with the mouse, or a click above or below its handle)
                const int track = box_r.bottom - box_r.top - 8, th = std::max(24, track * view_h / std::max(1, total));
                const int ty = box_r.top + 4 + (track - th) * scroll / max_scroll;
                fill(box_r.right - 14, box_r.top + 4, box_r.right - 4, box_r.bottom - 4, 40, 42, 50, 1.0f);
                fill(box_r.right - 14, ty, box_r.right - 4, ty + th, dragging ? 170.0f : 120.0f, dragging ? 178.0f : 128.0f,
                     dragging ? 200.0f : 145.0f, 1.0f);
                bar_top = box_r.top + 4, bar_len = track, thumb_y = ty, thumb_len = th;
            } else {
                bar_len = 0;
            }
        }
        const int bw = 120, bh = 32;
        ok_r = {(w - bw) / 2, h - bh - 16, (w + bw) / 2, h - 16};
        const bool over = mouse_x >= ok_r.left && mouse_y >= ok_r.top && mouse_x < ok_r.right && mouse_y < ok_r.bottom;
        fill(ok_r.left, ok_r.top, ok_r.right, ok_r.bottom, over ? 92.0f : 62.0f, over ? 96.0f : 66.0f, over ? 108.0f : 76.0f, 1.0f);
        fill(ok_r.left, ok_r.top, ok_r.right, ok_r.top + 1, 120, 160, 220, 1.0f);
        fill(ok_r.left, ok_r.bottom - 1, ok_r.right, ok_r.bottom, 120, 160, 220, 1.0f);
        text.draw(canvas, ok_r.left + (bw - text.width(L"OK")) / 2, ok_r.top + 7, L"OK", 235, 235, 240);
        changed = true;
    }

    void update(const Frame& f) override {
        if (g_changelog_request.exchange(false)) {  // the About tab's Change Log button: changes.txt as it is now
            open = true;
            dirty = true;
            scroll = 0;
            read_changes();
            FK_LOG(fklog::kInfo, "change log: opened (%d line(s))", static_cast<int>(source.size()));
        }
        const bool want = open && f.gw > 0 && f.gh > 0;
        if (want != visible) {
            visible = want;
            changed = true;
        }
        if (!visible) return;
        // (0.15.115, owner: bigger) up to 1100 x 900, 40 px inside the game window on each side
        const int nw = std::min(1100, std::max(320, f.gw - 80)), nh = std::min(900, std::max(240, f.gh - 80));
        if (nw != w || nh != h) {
            w = nw;
            h = nh;
            wrapped_w = -1;
            dirty = true;
        }
        if (dirty) {
            dirty = false;
            draw();
        }
        place(std::max(0, (f.gw - w) / 2), std::max(0, (f.gh - h) / 2));
    }

    // Closes the Change Log window.
    void close(const char* how) {
        open = false;
        FK_LOG(fklog::kInfo, "change log: closed (%s)", how);
    }
    bool wants_mouse() const override { return open; }
    bool wants_keys() const override { return open; }
    void key(WPARAM vk) override {
        if (vk == VK_ESCAPE) close("Esc");
        else if (vk == VK_RETURN) close("Enter");
        else if (vk == VK_DOWN || vk == VK_NEXT) { scroll += vk == VK_DOWN ? kLine : (box_r.bottom - box_r.top - 40); dirty = true; }
        else if (vk == VK_UP || vk == VK_PRIOR) { scroll -= vk == VK_UP ? kLine : (box_r.bottom - box_r.top - 40); dirty = true; }
    }
    void wheel(int delta, int x, int y) override {
        scroll -= delta * 3 * kLine / WHEEL_DELTA;  // draw keeps it in range
        dirty = true;
    }
    void mouse_left() override {
        mouse_x = mouse_y = -1;
        dirty = true;
    }
    void mouse(UINT msg, int x, int y) override {
        if (msg == WM_MOUSEMOVE) {
            if (dragging && max_scroll > 0) {  // the handle follows the pointer (draw keeps scroll in range)
                scroll = (y - grab - bar_top) * max_scroll / std::max(1, bar_len - thumb_len);
                dirty = true;
            }
            if (x != mouse_x || y != mouse_y) {
                mouse_x = x;
                mouse_y = y;
                dirty = true;
            }
            return;
        }
        if (msg == WM_LBUTTONDOWN && bar_len > 0 && x >= box_r.right - 18 && x < box_r.right && y >= bar_top && y < bar_top + bar_len) {
            if (y >= thumb_y && y < thumb_y + thumb_len) {  // the handle: dragged
                dragging = true;
                grab = y - thumb_y;
            } else {  // above or below it: a page
                scroll += (y < thumb_y ? -1 : 1) * (box_r.bottom - box_r.top - 40);
            }
            dirty = true;
            return;
        }
        if (msg == WM_LBUTTONUP && dragging) {
            dragging = false;
            dirty = true;
            return;
        }
        if (msg == WM_LBUTTONUP && x >= ok_r.left && y >= ok_r.top && x < ok_r.right && y < ok_r.bottom) close("OK");
    }
};

// ---- a menu in the game's own style (0.15.661) ----
// (owner 2026-12-11 17:21 "anyway to put the E menu options actually into the menu in the game? instead of a window that
// pops up in the mod?"; the game has no menu a mod can fill, so 17:28 "maybe try B?": FlameKit's menu drawn like the
// game's villager menu: the slate panel with its faint circles, gold lines with round knots top and bottom, an orb at the
// left, a big capital title, an italic subtitle, the options as a list with the chosen one lit and the E key on it, the
// keys line under it.) Low on the screen above the action bar, centred, sized to the game window (the look was measured
// on the owner's 2551 x 1423 screenshot: every size below is at that height). It takes the pointer and the keyboard
// while open, like the game's own menus: W / S (or the arrows, or the pointer) choose, E / Space / Enter use, A / D
// change an option that has a bar (the volume), Esc closes; a click uses an option; a click beside it (on the game) or
// Alt+Tab closes it (lost_front, 0.15.672).
// THE FILE (one writer: features/native_ui.lua menu_lines; read every 200 ms while open):
//   gen <n>                                       the generation the options' numbers belong to
//   title <text> | subtitle <text> | caption <text> | value <text>
//   progress <0..1> <text>                        a dashed bar and its text (a song's place)
//   opt <number> <icon> <bar -1|0..1> <adjust 0|1> <text>   an option (icon: stop play next station volume pickup)
//   close                                         the menu closes (its object is gone)
//   end
// fields separated by tabs. A use goes to the Lua part as "<verb> <gen>/<number>", a change as ".../2d" (-) or ".../2b" (+).
// The fonts: emf\mods\flamekit\fonts (OFL; loaded privately, once).
struct GameMenuLayer : Layer {
    const char* name() const override { return "game menu"; }
    struct Opt {
        int number = 0;
        std::string icon;
        float bar = -1.0f;
        bool adjust = false;
        std::wstring text;
    };
    WindowLayer* window = nullptr;
    std::wstring file_name, request;
    std::string verb;
    bool open = false, dirty = true, fonts = false;
    uint64_t gen = 0, stamp = 0, next_read = 0, next_ask = 0;
    std::wstring title, subtitle, caption, value, progress_text;
    float progress = -1.0f;
    std::vector<Opt> opts;
    int sel = 0, hover = -1;
    static constexpr float kMenuScale = 0.75f;  // (0.15.671) of the villager menu's size (the measured one: 1423 px high)
    float s = 1.0f;  // the scale (the game window's height / 1423 x kMenuScale)
    int w = 0, h = 0, px0 = 0, py0 = 0, pw = 0, ph = 0;
    std::vector<RECT> row_r;
    RECT key_minus{}, key_plus{};
    TextPainter t_title, t_sub, t_caption, t_value, t_opt, t_small, t_key, t_hint;
    float last_scale = 0.0f;

    GameMenuLayer(std::wstring file, std::string v, std::wstring req) : file_name(std::move(file)), request(std::move(req)), verb(std::move(v)) {}

    static void load_fonts() {
        static bool done = false;
        if (done) return;
        done = true;
        int n = 0;
        for (const wchar_t* f : {L"FK-Cinzel.ttf", L"FK-Alegreya.ttf", L"FK-Alegreya-Italic.ttf", L"FK-AlegreyaSans.ttf"})
            n += AddFontResourceExW((g_flamekit_dir + L"fonts\\" + f).c_str(), FR_PRIVATE, nullptr) > 0 ? 1 : 0;
        FK_LOG(n == 4 ? fklog::kInfo : fklog::kWarn, "game menu: %d of 4 fonts loaded (emf\\mods\\flamekit\\fonts)%s", n,
               n == 4 ? "" : ": Windows' own fonts stand in for the missing ones");
    }
    void set_fonts() {  // the painters at this scale (again when the game window's height changed)
        if (s == last_scale) return;
        last_scale = s;
        auto mk = [&](TextPainter& t, const wchar_t* face, int weight, float px, int extra = 0) {
            t.face = face;
            t.weight = weight;
            t.extra = static_cast<int>(std::lround(extra * s));
            t.font_px = 0;  // (made again at the new size)
            t.ready(g_screen, std::max(10, static_cast<int>(std::lround(px * s))));
        };
        mk(t_title, L"FK Cinzel", FW_NORMAL, 54, 5);
        mk(t_sub, L"FK Alegreya Italic", FW_NORMAL, 38);
        mk(t_caption, L"FK Cinzel", FW_NORMAL, 32, 3);
        mk(t_value, L"FK Alegreya", FW_NORMAL, 40);
        mk(t_opt, L"FK Alegreya", FW_NORMAL, 40);
        mk(t_small, L"FK Alegreya", FW_NORMAL, 34);
        mk(t_key, L"FK Alegreya Sans", FW_NORMAL, 26);
        mk(t_hint, L"FK Alegreya", FW_NORMAL, 34);
    }

    bool read_file() {
        const std::wstring file = g_flamekit_dir + file_name;
        const uint64_t st = file_stamp(file);
        if (st == stamp) return false;
        bool complete = false, close_it = false;
        uint64_t g = 0;
        std::wstring ti, su, ca, va, pt;
        float pr = -1.0f;
        std::vector<Opt> list;
        if (FILE* fp = st == 2 ? nullptr : _wfsopen(file.c_str(), L"rb", _SH_DENYNO)) {
            char line[2048];
            while (fgets(line, sizeof line, fp)) {
                line[std::strcspn(line, "\r\n")] = 0;
                std::vector<std::string> f;
                for (char* p = line;;) {
                    char* tab = std::strchr(p, '\t');
                    f.emplace_back(p, tab ? static_cast<size_t>(tab - p) : std::strlen(p));
                    if (!tab) break;
                    p = tab + 1;
                }
                const std::string& k = f[0];
                if (k == "end") { complete = true; break; }
                if (k == "close") close_it = true;
                else if (k == "gen" && f.size() > 1) g = std::strtoull(f[1].c_str(), nullptr, 10);
                else if (k == "title" && f.size() > 1) ti = widen(f[1]);
                else if (k == "subtitle" && f.size() > 1) su = widen(f[1]);
                else if (k == "caption" && f.size() > 1) ca = widen(f[1]);
                else if (k == "value" && f.size() > 1) va = widen(f[1]);
                else if (k == "progress" && f.size() > 2) pr = std::clamp(static_cast<float>(std::atof(f[1].c_str())), 0.0f, 1.0f), pt = widen(f[2]);
                else if (k == "opt" && f.size() > 5) {
                    Opt o;
                    o.number = std::atoi(f[1].c_str());
                    o.icon = f[2];
                    o.bar = static_cast<float>(std::atof(f[3].c_str()));
                    o.adjust = f[4] == "1";
                    o.text = widen(f[5]);
                    list.push_back(std::move(o));
                }
            }
            fclose(fp);
        }
        if (!complete) return false;  // half written (or none yet): read again later
        stamp = st;
        gen = g, title = ti, subtitle = su, caption = ca, value = va, progress = pr, progress_text = pt;
        opts = std::move(list);
        sel = std::clamp(sel, 0, std::max(0, static_cast<int>(opts.size()) - 1));
        if (close_it && open) close("its object is gone");
        dirty = true;
        return true;
    }

    // ---- drawing ----
    void fill(float x0, float y0, float x1, float y1, float r, float g, float b, float a) {
        for (int y = static_cast<int>(y0); y < static_cast<int>(y1); ++y)
            for (int x = static_cast<int>(x0); x < static_cast<int>(x1); ++x) canvas.blend(x, y, r, g, b, a);
    }
    void ring_in_panel(float cx, float cy, float rad, float a) {  // one of the panel's faint circles (inside the panel only)
        const float th = 2.0f * s;
        for (int y = std::max(py0, static_cast<int>(cy - rad - 2)); y <= std::min(py0 + ph - 1, static_cast<int>(cy + rad + 2)); ++y)
            for (int x = std::max(px0, static_cast<int>(cx - rad - 2)); x <= std::min(px0 + pw - 1, static_cast<int>(cx + rad + 2)); ++x) {
                const float d = std::hypot(x + 0.5f - cx, y + 0.5f - cy);
                const float cov = std::clamp(std::min(rad - d, d - (rad - th)) + 0.5f, 0.0f, 1.0f);
                if (cov > 0) canvas.blend(x, y, 150, 160, 210, a * cov);
            }
    }
    void knot(float cx, float cy, bool big) {
        const float r = (big ? 14.0f : 10.0f) * s;
        canvas.disc(cx, cy, r, 214, 196, 138, 1.0f, 3.0f * s);
        canvas.disc(cx, cy, 4.0f * s, 214, 196, 138, 1.0f);
    }
    void keycap(float x, float cy, const std::wstring& k) {  // a white key with its letter, as the game draws keys
        const int kw = std::max(static_cast<int>(36 * s), t_key.width(k) + static_cast<int>(14 * s));
        const float kh = 34.0f * s;
        fill(x + 2 * s, cy - kh / 2, x + kw - 2 * s, cy + kh / 2, 245, 245, 245, 1.0f);
        fill(x, cy - kh / 2 + 2 * s, x + kw, cy + kh / 2 - 2 * s, 245, 245, 245, 1.0f);
        t_key.draw(canvas, static_cast<int>(x + (kw - t_key.width(k)) / 2.0f), static_cast<int>(cy - t_key.font_px * 0.62f), k, 20, 20, 24);
    }
    int keycap_w(const std::wstring& k) { return std::max(static_cast<int>(36 * s), t_key.width(k) + static_cast<int>(14 * s)); }
    void text_mid(TextPainter& t, float cx, float cy, const std::wstring& txt, float r, float g, float b) {
        t.draw(canvas, static_cast<int>(cx - t.width(txt) / 2.0f), static_cast<int>(cy - t.font_px * 0.62f), txt, r, g, b);
    }
    void text_left(TextPainter& t, float x, float cy, const std::wstring& txt, float r, float g, float b) {
        t.draw(canvas, static_cast<int>(x), static_cast<int>(cy - t.font_px * 0.62f), txt, r, g, b);
    }
    void icon(const std::string& name, float cx, float cy) {  // the gold signs before the options
        const float R = 240, G = 210, B = 120, u = s;
        if (name == "stop") fill(cx - 9 * u, cy - 9 * u, cx + 9 * u, cy + 9 * u, R, G, B, 1.0f);
        else if (name == "play") canvas.triangle(cx - 8 * u, cy - 11 * u, cx + 11 * u, cy, cx - 8 * u, cy + 11 * u, R, G, B, 1.0f);
        else if (name == "next") {
            for (float k : {-6.0f, 6.0f}) canvas.triangle(cx + (k - 6) * u, cy - 10 * u, cx + (k + 6) * u, cy, cx + (k - 6) * u, cy + 10 * u, R, G, B, 1.0f);
        } else if (name == "station" || name == "volume") {  // a note
            canvas.disc(cx - 5 * u, cy + 8 * u, 6 * u, R, G, B, 1.0f);
            fill(cx, cy - 12 * u, cx + 2.5f * u, cy + 8 * u, R, G, B, 1.0f);
            canvas.triangle(cx + 2 * u, cy - 12 * u, cx + 11 * u, cy - 6 * u, cx + 2 * u, cy - 4 * u, R, G, B, 1.0f);
        } else if (name == "pickup") {  // an arrow down
            fill(cx - 2.5f * u, cy - 12 * u, cx + 2.5f * u, cy + 2 * u, R, G, B, 1.0f);
            canvas.triangle(cx - 10 * u, cy, cx + 10 * u, cy, cx, cy + 12 * u, R, G, B, 1.0f);
        }
    }
    void draw() {
        if (!fonts) {
            fonts = true;
            load_fonts();
        }
        set_fonts();
        resize(w, h);
        std::fill(pixels.begin(), pixels.end(), 0u);
        const float x0 = static_cast<float>(px0), y0 = static_cast<float>(py0), x1 = x0 + pw, y1 = y0 + ph;
        // the panel: slate blue, darker to the right, and the game's faint circles
        for (int x = px0; x < px0 + pw; ++x) {
            const float t = static_cast<float>(x - px0) / pw;
            for (int y = py0; y < py0 + ph; ++y) canvas.blend(x, y, 62 - 16 * t, 64 - 16 * t, 96 - 22 * t, 0.86f);
        }
        const float circles[][3] = {{260, 120, 210}, {900, 300, 260}, {1250, 60, 190}, {1500, 330, 230}, {600, -40, 170}, {1100, 420, 150}};
        for (const auto& c : circles) ring_in_panel(x0 + c[0] * s, y0 + c[1] * s, c[2] * s, 0.13f);
        // the gold lines and their knots
        for (float y : {y0, y1}) {
            fill(x0 - 30 * s, y - 2.5f * s, x1 + 10 * s, y + 2.5f * s, 120, 104, 64, 1.0f);
            fill(x0 - 30 * s, y - 1.0f * s, x1 + 10 * s, y + 1.0f * s, 214, 196, 138, 1.0f);
        }
        knot(x0 + 20 * s, y0, true), knot(x1 + 10 * s, y0, false), knot(x0 + 20 * s, y1, false), knot(x1 + 10 * s, y1, false);
        // the orb: a deep blue sphere with stars, a bronze rim and a gold note
        const float ox = x0 - 15 * s, oy = (y0 + y1) / 2 + 25 * s, orr = 150 * s;
        for (int y = static_cast<int>(oy - orr); y <= static_cast<int>(oy + orr); ++y)
            for (int x = static_cast<int>(ox - orr); x <= static_cast<int>(ox + orr); ++x) {
                const float d = std::hypot(x + 0.5f - ox, y + 0.5f - oy) / orr;
                if (d > 1.0f) continue;
                const float k = (1 - d) * (1 - d);
                canvas.blend(x, y, 8 + 30 * k, 20 + 70 * k, 60 + 150 * k, std::clamp((1 - d) * orr + 0.5f, 0.0f, 1.0f));
            }
        uint32_t seed = 3;
        for (int i = 0; i < 90; ++i) {
            seed = seed * 1664525u + 1013904223u;
            const float a = (seed >> 8) % 6283 / 1000.0f;
            seed = seed * 1664525u + 1013904223u;
            const float rr = std::sqrt((seed >> 8) % 1000 / 1000.0f) * (orr - 14 * s);
            seed = seed * 1664525u + 1013904223u;
            const float sz = (seed >> 8) % 5 < 3 ? 1.0f : static_cast<float>((seed >> 8) % 3 + 1);
            canvas.disc(ox + rr * std::cos(a), oy + rr * std::sin(a), sz * s, 200, 225, 255, 0.5f + ((seed >> 4) % 50) / 100.0f);
        }
        canvas.disc(ox, oy, orr, 96, 74, 44, 1.0f, 12 * s);
        canvas.disc(ox, oy, orr - 4 * s, 160, 128, 78, 1.0f, 3 * s);
        {  // the note (two heads, stems, a beam)
            const float nx = ox + 60 * s, ny = oy, R = 240, G = 214, B = 140;
            canvas.disc(nx - 30 * s, ny + 34 * s, 17 * s, R, G, B, 0.95f);
            canvas.disc(nx + 30 * s, ny + 22 * s, 17 * s, R, G, B, 0.95f);
            fill(nx - 17 * s, ny - 46 * s, nx - 10 * s, ny + 34 * s, R, G, B, 0.95f);
            fill(nx + 43 * s, ny - 58 * s, nx + 50 * s, ny + 22 * s, R, G, B, 0.95f);
            canvas.triangle(nx - 17 * s, ny - 46 * s, nx + 50 * s, ny - 58 * s, nx + 50 * s, ny - 40 * s, R, G, B, 0.95f);
            canvas.triangle(nx - 17 * s, ny - 46 * s, nx + 50 * s, ny - 40 * s, nx - 17 * s, ny - 28 * s, R, G, B, 0.95f);
        }
        // the left column: title, subtitle, a line, caption, value, progress
        const float lc = x0 + 357 * s;
        text_mid(t_title, lc, y0 + 75 * s, title, 245, 245, 250);
        text_mid(t_sub, lc, y0 + 128 * s, subtitle, 190, 192, 205);
        fill(lc - 210 * s, y0 + 167 * s, lc + 210 * s, y0 + 169 * s, 170, 172, 190, 0.8f);
        text_mid(t_caption, lc, y0 + 215 * s, caption, 215, 215, 225);
        {  // the value (what plays): (0.15.676, owner 2026-12-12 12:25 "this needs to handle long song names better": a
           // radio title ran out of the column over the options) wrapped to the column, two lines at most (one above a
           // song's progress bar); what is left over is cut with "…"
            const int room = static_cast<int>(400 * s);
            std::vector<std::wstring> lines = wrap_words(t_value, value, room);
            const size_t most = progress >= 0 ? 1 : 2;
            if (lines.size() > most) {
                std::wstring rest = lines[most - 1];
                for (size_t i = most; i < lines.size(); ++i) rest += L" " + lines[i];
                lines.resize(most);
                lines.back() = rest;
            }
            for (std::wstring& l : lines) {
                if (t_value.width(l) <= room) continue;
                while (!l.empty() && t_value.width(l + L"\u2026") > room) {
                    l.pop_back();
                    if (!l.empty() && l.back() >= 0xD800 && l.back() <= 0xDBFF) l.pop_back();  // (not half a character)
                }
                while (!l.empty() && l.back() == L' ') l.pop_back();
                l += L"\u2026";
            }
            const float vy = y0 + (lines.size() > 1 ? 243 : 262) * s;
            for (size_t i = 0; i < lines.size(); ++i) text_mid(t_value, lc, vy + i * 42 * s, lines[i], 126, 220, 140);
        }
        if (progress >= 0) {
            const float bx = lc - 215 * s;
            for (int i = 0; i < 8; ++i) {
                const bool on = (i + 0.5f) / 8.0f <= progress;
                fill(bx + i * 30 * s, y0 + 312 * s, bx + (i * 30 + 23) * s, y0 + 322 * s, on ? 205.0f : 110.0f, on ? 205.0f : 112.0f, on ? 215.0f : 130.0f, 1.0f);
            }
            text_left(t_small, bx + 258 * s, y0 + 317 * s, progress_text, 225, 225, 232);
        }
        fill(x0 + 570 * s, y0 + 45 * s, x0 + 572 * s, y1 - 45 * s, 150, 152, 175, 0.7f);
        // the options
        const float rx = x0 + 610 * s, ry = y0 + 42 * s, rh = 64 * s;
        row_r.assign(opts.size(), RECT{});
        key_minus = key_plus = RECT{};
        for (size_t i = 0; i < opts.size(); ++i) {
            const Opt& o = opts[i];
            const float y = ry + i * rh, cy = y + 28 * s;
            row_r[i] = {static_cast<LONG>(rx - 10 * s), static_cast<LONG>(y - 4 * s), static_cast<LONG>(x1 - 40 * s), static_cast<LONG>(y + rh - 4 * s)};
            const bool chosen = static_cast<int>(i) == sel;
            if (chosen) {  // a light brushed band, the E key, the gold diamond
                const float bw = 900 * s;
                for (int x = 0; x < static_cast<int>(bw); ++x) {
                    const float a = 0.24f * std::pow(1.0f - x / bw, 0.6f);
                    for (int yy = static_cast<int>(y - 4 * s); yy < static_cast<int>(y + rh - 12 * s); ++yy) canvas.blend(static_cast<int>(rx - 10 * s) + x, yy, 255, 255, 255, a);
                }
                keycap(rx + 4 * s, cy, L"E");
            } else {
                icon(o.icon, rx + 22 * s, cy);
            }
            text_left(t_opt, rx + 62 * s, cy, o.text, chosen ? 250.0f : 238.0f, chosen ? 250.0f : 238.0f, chosen ? 252.0f : 242.0f);
            const float after = rx + 62 * s + t_opt.width(o.text);
            if (chosen && o.bar < 0) canvas.diamond(after + 26 * s, cy, 10 * s, 240, 200, 90, 1.0f);
            if (o.bar >= 0) {  // a bar (the volume) and its two keys
                const float vx = after + 30 * s;
                for (int j = 0; j < 10; ++j) {
                    const bool on = (j + 0.5f) / 10.0f <= o.bar;
                    fill(vx + j * 26 * s, cy - 5 * s, vx + (j * 26 + 20) * s, cy + 5 * s, on ? 205.0f : 100.0f, on ? 205.0f : 102.0f, on ? 215.0f : 120.0f, 1.0f);
                }
                if (o.adjust) {
                    const float ka = vx + 280 * s, kd = vx + 330 * s;
                    keycap(ka, cy, L"A");
                    keycap(kd, cy, L"D");
                    key_minus = {static_cast<LONG>(ka), static_cast<LONG>(cy - 18 * s), static_cast<LONG>(ka + keycap_w(L"A")), static_cast<LONG>(cy + 18 * s)};
                    key_plus = {static_cast<LONG>(kd), static_cast<LONG>(cy - 18 * s), static_cast<LONG>(kd + keycap_w(L"D")), static_cast<LONG>(cy + 18 * s)};
                }
            }
        }
        // the keys line under it
        float hx = x0 + 820 * s;
        const float hy = y1 + 34 * s;
        for (const auto& [k, label] : std::vector<std::pair<std::wstring, std::wstring>>{{L"W/S", L"Choose"}, {L"E", L"Use"}, {L"Esc", L"Close"}}) {
            keycap(hx, hy, k);
            const float kw = static_cast<float>(keycap_w(k));
            text_left(t_hint, hx + kw + 12 * s, hy, label, 240, 240, 244);
            hx += kw + 12 * s + t_hint.width(label) + 50 * s;
        }
        changed = true;
    }

    void update(const Frame& f) override {
        if (f.now >= next_ask) {  // the toggle request (the feature: the game's E on its object)
            next_ask = f.now + 100;
            const std::wstring req = g_flamekit_dir + request;
            if (GetFileAttributesW(req.c_str()) != INVALID_FILE_ATTRIBUTES) {
                DeleteFileW(req.c_str());
                if (open) close("E again");
                else if (f.in_world) {
                    open = true;
                    sel = 0;
                    stamp = 0;  // (read at once)
                    dirty = true;
                    FK_LOG(fklog::kInfo, "%s: opened", verb.c_str());
                }
            }
        }
        if (open && f.now >= next_read) {
            next_read = f.now + 200;
            read_file();
        }
        if (open && !f.in_world) close("the world was left");
        const bool want = open && f.gw > 0 && f.gh > 0;
        if (want != visible) {
            visible = want;
            changed = true;
        }
        if (!visible) return;
        // (0.15.671, owner 2026-12-12 10:19 "the whole UI element can be sized down a bit as well, its a bit too big on
        // the screen IMO") drawn at kMenuScale of the villager menu's size, its bottom where the villager menu's is
        const float ns = std::clamp(f.gh / 1423.0f * kMenuScale, 0.4f, 1.2f);
        if (ns != s || w == 0) {
            s = ns;
            px0 = static_cast<int>(175 * s), py0 = static_cast<int>(25 * s), pw = static_cast<int>(1620 * s), ph = static_cast<int>(385 * s);
            w = px0 + pw + static_cast<int>(40 * s), h = py0 + ph + static_cast<int>(80 * s);
            dirty = true;
        }
        if (dirty) {
            dirty = false;
            draw();
        }
        place((f.gw - pw) / 2 - px0, static_cast<int>(f.gh * (1235.0f / 1423.0f)) - (py0 + ph));  // the panel's bottom 1235 of 1423 down (850 + 385)
    }

    // (0.15.672, owner 2026-12-12 10:40 "when the menu loses focus, it just should disappear, because the second you
    // click with the mouse or tab out and tab back in, the menu loses focus and just doesn't respond to input") another
    // window took the front (a click on the game beside the menu, Alt+Tab): the menu closes, as the game's own menus do.
    // (The overlay hears this only when it had the front: never while the menu is opening and taking it.)
    void lost_front() override {
        if (open) close("another window took the front");
    }

    void close(const char* how) {
        open = false;
        hover = -1;
        FK_LOG(fklog::kInfo, "%s: closed (%s)", verb.c_str(), how);
    }
    void use(int i, const char* how) {
        if (!window || i < 0 || i >= static_cast<int>(opts.size())) return;
        window->act(verb, std::to_string(gen) + "/" + std::to_string(opts[i].number) + how);
    }
    bool wants_mouse() const override { return open; }
    bool wants_keys() const override { return open; }
    void key(WPARAM vk) override {
        const int n = static_cast<int>(opts.size());
        if (vk == VK_ESCAPE) close("Esc");
        else if ((vk == 'W' || vk == VK_UP) && n) sel = (sel + n - 1) % n, dirty = true;
        else if ((vk == 'S' || vk == VK_DOWN) && n) sel = (sel + 1) % n, dirty = true;
        else if (vk == 'E' || vk == VK_SPACE || vk == VK_RETURN) use(sel, "");
        else if ((vk == 'A' || vk == VK_LEFT) && n && opts[sel].adjust) use(sel, "/2d");
        else if ((vk == 'D' || vk == VK_RIGHT) && n && opts[sel].adjust) use(sel, "/2b");
    }
    void mouse_left() override { hover = -1; }
    void mouse(UINT msg, int x, int y) override {
        const POINT p{x, y};
        if (msg == WM_MOUSEMOVE) {
            for (size_t i = 0; i < row_r.size(); ++i)
                if (PtInRect(&row_r[i], p) && static_cast<int>(i) != sel) sel = static_cast<int>(i), dirty = true;
            return;
        }
        if (msg != WM_LBUTTONUP) return;
        if (PtInRect(&key_minus, p)) return use(sel, "/2d");
        if (PtInRect(&key_plus, p)) return use(sel, "/2b");
        for (size_t i = 0; i < row_r.size(); ++i)
            if (PtInRect(&row_r[i], p)) {
                sel = static_cast<int>(i);
                if (!opts[i].adjust) use(sel, "");
                dirty = true;
            }
    }
};

// ---- the update dialog (0.15.83, owner) ----
// When the updater has a new version ready for the next start (update_status.txt "ready|Update vX is ready: ..."; since
// 0.15.456 also the Enshrouded Modding Framework's: "ready|Enshrouded Modding Framework (EMF) vY is ready: ..." or
// "ready|Update vX and Enshrouded Modding Framework (EMF) vY are ready: ..."), a
// small window in the middle of the game window says so, like a Windows dialog, besides the lower left line. Once per
// version in a game session. It takes the pointer and the keyboard while it is open (0.15.85 tried leaving them to the
// game; the owner found having to use the pointer key to answer it too clumsy, 0.15.86). OK, Esc or Enter close it; Restart Game closes the game the way Alt+F4 does (WM_CLOSE: the
// owner's restart helper does the same) and a hidden PowerShell starts it again through Steam once the game's process
// has ended (the new version is put in place at that start). If the game is still running after 120 s (the close did
// not happen), nothing is started.
struct UpdateDialog : Layer {
    bool stays_in_build() const override { return true; }
    const char* name() const override { return "update dialog"; }
    bool open = false, dirty = true, fonts = false;
    std::string announced;  // the status line the dialog was shown for (once per line: per version)
    std::wstring message, message2;  // (0.15.456) what was downloaded: FlameKit, the Enshrouded Modding Framework or both (two lines)
    uint64_t next_read = 0;
    TextPainter text, head;
    RECT ok_r{}, restart_r{};
    int mouse_x = -1, mouse_y = -1;
    bool restarting = false;
    // (0.15.457, owner 19:06 "the dialog box is too small or you need to wrap the next to the next line so it doesn't
    // cut it off") 480 wide again; the message is wrapped by its measured width and the height follows the lines (kH)
    static constexpr int kW = 480, kHead = 32;
    int kH = 176;

    // Fills a rectangle with colour r, g, b at opacity a.
    void box(int x0, int y0, int x1, int y1, float r, float g, float b, float a) {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) canvas.blend(x, y, r, g, b, a);
    }

    // Reads update_status.txt (what the updater is doing), every second (every 0.25 s after the Check for updates button).
    void read_status(uint64_t now) {
        const bool asked = now < g_update_ask_until.load();  // the Check for updates button: show it again
        next_read = now + (asked ? 250 : 1000);
        FILE* fp = _wfsopen((g_flamekit_dir + L"update_status.txt").c_str(), L"rb", _SH_DENYNO);
        if (!fp) return;
        char line[256] = "";
        const bool got = fgets(line, sizeof line, fp) != nullptr;
        fclose(fp);
        if (!got || std::strncmp(line, "ready|", 6) != 0) return;
        // (0.15.456, owner 18:53 "it says "FlameKit v0.6.19 has been downloaded" thats a bug", 18:54 "it should say
        // Enshrouded Modding Framework (EMF)") the line names FlameKit ("ready|Update vX is ready: ..."), EMF
        // ("ready|Enshrouded Modding Framework (EMF) vY is ready: ...") or both ("ready|Update vX and Enshrouded Modding
        // Framework (EMF) vY are ready: ..."; web_update.hpp's status): each version is read after its own name
        const auto after = [&](const char* key) {
            std::string ver;
            if (const char* v = std::strstr(line, key))
                for (v += std::strlen(key); *v && *v != ' ' && *v != ':' && *v != '\r' && *v != '\n'; ++v) ver += *v;
            return ver;
        };
        const std::string kit = after("|Update v"), emf_v = after("(EMF) v");
        // (0.15.472) "ready|FlameKit restored N missing ... file(s): restart the game" (web_update.hpp's repair): the
        // window says what was restored and why it was missing
        const bool restored = std::strstr(line, "|FlameKit restored ") != nullptr;
        if (kit.empty() && emf_v.empty() && !restored) return;
        std::string key = line;
        while (!key.empty() && (key.back() == '\n' || key.back() == '\r' || key.back() == ' ')) key.pop_back();
        if (key == announced && !asked) return;
        if (asked) g_update_ask_until = 0;
        announced = key;
        const std::wstring emf_name = L"Enshrouded Modding Framework (EMF) v" + widen(emf_v);
        message2.clear();
        if (restored) {
            std::string what = key.substr(key.find('|') + 1);
            what = what.substr(0, what.find(':'));
            message = widen(what) + L". They were most likely removed by an antivirus program.";
        } else if (!kit.empty() && !emf_v.empty()) {
            message = L"FlameKit v" + widen(kit) + L" and " + emf_name + L" have been downloaded.";
        } else if (!kit.empty()) {
            message = L"FlameKit v" + widen(kit) + L" has been downloaded.";
        } else {
            message = emf_name + L" has been downloaded.";
        }
        open = true;
        dirty = true;
        FK_LOG(fklog::kInfo, "update dialog: shown for %s%s%s%s", kit.empty() ? "" : ("FlameKit v" + kit).c_str(),
               !kit.empty() && !emf_v.empty() ? " and " : "", emf_v.empty() ? "" : ("EMF v" + emf_v).c_str(), asked ? " (Check for updates)" : "");
    }

    // Draws the update window: what was downloaded and that it takes effect at the next start.
    void draw() {
        if (!fonts) {
            fonts = true;
            head.ready(g_screen, 17);
            text.ready(g_screen, 16);
        }
        // the lines of the message, wrapped to the window's width as the font measures them
        std::vector<std::wstring> lines;
        for (const std::wstring* m : {&message, &message2})
            if (!m->empty())
                for (std::wstring& l : wrap_words(text, *m, kW - 40)) lines.push_back(std::move(l));
        const int line_h = 24;
        kH = kHead + 14 + static_cast<int>(lines.size()) * line_h + 8 + line_h + 18 + 32 + 14;
        resize(kW, kH);
        std::fill(pixels.begin(), pixels.end(), 0u);
        box(0, 0, kW, kH, 14, 15, 19, 0.94f);
        box(0, 0, kW, kHead, 30, 34, 44, 1.0f);
        box(0, 0, kW, 1, 120, 160, 220, 1.0f);
        box(0, kH - 1, kW, kH, 120, 160, 220, 1.0f);
        box(0, 0, 1, kH, 120, 160, 220, 1.0f);
        box(kW - 1, 0, kW, kH, 120, 160, 220, 1.0f);
        head.draw(canvas, 12, 6, L"FlameKit update", 235, 225, 205);
        int ty = kHead + 14;
        for (const std::wstring& l : lines) {
            text.draw(canvas, 20, ty, l, 90, 220, 110);
            ty += line_h;
        }
        text.draw(canvas, 20, ty + 8, restarting ? L"Closing the game; it starts again by itself..." : L"Restart the game to load it!",
                  225, 225, 230);
        const int bw = 130, bh = 32, by = kH - bh - 14;
        restart_r = {kW - 16 - bw, by, kW - 16, by + bh};
        ok_r = {restart_r.left - 12 - bw, by, restart_r.left - 12, by + bh};
        auto button = [&](const RECT& r, const wchar_t* label, bool main) {
            const bool over = mouse_x >= r.left && mouse_y >= r.top && mouse_x < r.right && mouse_y < r.bottom;
            const float base = main ? 62.0f : 50.0f;
            box(r.left, r.top, r.right, r.bottom, over ? base + 30 : base, over ? base + 34 : base + 4, over ? base + 46 : base + 14, 1.0f);
            if (main) {
                box(r.left, r.top, r.right, r.top + 1, 120, 160, 220, 1.0f);
                box(r.left, r.bottom - 1, r.right, r.bottom, 120, 160, 220, 1.0f);
            }
            text.draw(canvas, r.left + (r.right - r.left - text.width(label)) / 2, r.top + 6, label, 235, 235, 240);
        };
        button(ok_r, L"OK", true);
        button(restart_r, L"Restart Game", false);
        changed = true;
    }

    void update(const Frame& f) override {
        if (!next_read) next_read = f.now + 5000;  // the updater clears the last session's line at its start first
        if (f.now >= next_read && !restarting) read_status(f.now);
        const bool want = open && f.gw > 0 && f.gh > 0;
        if (want != visible) {
            visible = want;
            changed = true;
        }
        if (!visible) return;
        if (dirty) {
            dirty = false;
            draw();
        }
        place(std::max(0, (f.gw - kW) / 2), std::max(0, (f.gh - kH) / 2));
    }

    // Closes the update window.
    void close(const char* how) {
        open = false;
        FK_LOG(fklog::kInfo, "update dialog: closed (%s)", how);
    }

    // (0.15.86) The waiting part must not be a child of the game: Steam counts the game's child processes as the game, so
    // the first version (a PowerShell started by the game) made Steam say the game was still running. Now a short-lived
    // PowerShell has Windows (WMI, Win32_Process.Create) start restart_game.ps1 on its own, and ends at once; that one
    // waits for the game's process to end and for Steam to let go of it (no enshrouded.exe left, then 5 s more), then
    // starts the game through Steam. It writes restart_game.log next to itself.
    void restart_game() {
        HWND g = game_window();
        if (!g) {
            FK_LOG(fklog::kWarn, "update dialog: Restart Game: the game's window was not found");
            return;
        }
        const DWORD pid = GetCurrentProcessId();
        const std::wstring script = g_flamekit_dir + L"restart_game.ps1";
        static const char kScript[] =
            "param([string]$Mode, [int]$GamePid)\r\n"
            "$log = Join-Path $PSScriptRoot 'restart_game.log'\r\n"
            "function Log($t) { Add-Content -Path $log -Value ((Get-Date -Format 'yyyy-MM-dd HH:mm:ss') + ' ' + $t) }\r\n"
            "if ($Mode -eq 'launch') {\r\n"
            "  Set-Content -Path $log -Value ((Get-Date -Format 'yyyy-MM-dd HH:mm:ss') + ' restart asked for the game process ' + $GamePid)\r\n"
            "  $exe = Join-Path $PSHOME 'powershell.exe'\r\n"
            "  $cmd = '\"' + $exe + '\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File \"' + $PSCommandPath + '\" wait ' + $GamePid\r\n"
            "  $r = Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{ CommandLine = $cmd }\r\n"
            "  Log ('waiter started by Windows: result ' + $r.ReturnValue + ', process ' + $r.ProcessId)\r\n"
            "  if (-not $r -or $r.ReturnValue -ne 0) { exit 2 }\r\n"
            "  exit 0\r\n"
            "}\r\n"
            "$p = Get-Process -Id $GamePid -ErrorAction SilentlyContinue\r\n"
            "if ($p -and -not $p.WaitForExit(120000)) { Log 'the game is still running after 120 s: not started again'; exit 1 }\r\n"
            "Log 'the game process ended'\r\n"
            "for ($i = 0; $i -lt 60; $i++) { if (-not (Get-Process -Name 'enshrouded' -ErrorAction SilentlyContinue)) { break }; Start-Sleep -Seconds 1 }\r\n"
            "Start-Sleep -Seconds 5\r\n"
            "Log 'starting the game through Steam'\r\n"
            "Start-Process 'steam://rungameid/1203620'\r\n";
        bool wrote = false;
        if (FILE* fp = _wfopen(script.c_str(), L"wb")) {
            wrote = fwrite(kScript, 1, sizeof kScript - 1, fp) == sizeof kScript - 1;
            fclose(fp);
        }
        if (!wrote) {
            FK_LOG(fklog::kWarn, "update dialog: Restart Game: restart_game.ps1 could not be written: the game is left running");
            return;
        }
        wchar_t sys[MAX_PATH] = L"C:\\Windows";
        GetWindowsDirectoryW(sys, MAX_PATH);
        std::wstring cmd = L"\"";
        cmd += sys;
        cmd += L"\\System32\\WindowsPowerShell\\v1.0\\powershell.exe\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File \"";
        cmd += script + L"\" launch " + std::to_wstring(pid);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> line(cmd.begin(), cmd.end());
        line.push_back(0);
        if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            FK_LOG(fklog::kWarn, "update dialog: Restart Game: PowerShell could not be started (error %lu): the game is left running", GetLastError());
            return;
        }
        CloseHandle(pi.hThread);
        // the launcher hands the wait to Windows and ends; only then is the game closed
        const DWORD waited = WaitForSingleObject(pi.hProcess, 15000);
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess);
        if (waited != WAIT_OBJECT_0 || code != 0) {
            FK_LOG(fklog::kWarn, "update dialog: Restart Game: the launcher %s (exit %lu): the game is left running",
                   waited == WAIT_OBJECT_0 ? "failed" : "did not finish in 15 s", code);
            return;
        }
        restarting = true;
        dirty = true;
        FK_LOG(fklog::kInfo, "update dialog: Restart Game: closing the game (WM_CLOSE, like Alt+F4); it starts again through Steam (restart_game.log)");
        PostMessageW(g, WM_CLOSE, 0, 0);
    }

    bool wants_mouse() const override { return open; }
    bool wants_keys() const override { return open; }
    void key(WPARAM vk) override {
        if (vk == VK_ESCAPE) close("Esc");
        else if (vk == VK_RETURN) close("Enter");
    }
    void mouse_left() override {
        mouse_x = mouse_y = -1;
        dirty = true;
    }
    void mouse(UINT msg, int x, int y) override {
        if (msg == WM_MOUSEMOVE) {
            if (x != mouse_x || y != mouse_y) {
                mouse_x = x;
                mouse_y = y;
                dirty = true;
            }
            return;
        }
        if (msg != WM_LBUTTONUP || restarting) return;
        const POINT p{x, y};
        if (PtInRect(&ok_r, p)) close("OK");
        else if (PtInRect(&restart_r, p)) restart_game();
    }
};

struct BackdropLayer : Layer {
    bool stays_in_build() const override { return true; }  // see g_build_hide
    const char* name() const override { return "backdrop"; }
    void update(const Frame& f) override {
        const bool want = (g_ui_modal || g_pointer_hold) && f.gw > 0 && f.gh > 0;
        if (want != visible) {
            visible = want;
            changed = true;
            FK_LOG(fklog::kDebug, "backdrop: %s", want ? "on (the pointer shows over the whole game window)" : "off");
        }
        if (!visible) return;
        if (canvas.w != f.gw || canvas.h != f.gh) {
            resize(f.gw, f.gh);
            std::fill(pixels.begin(), pixels.end(), 0x01000000u);
        }
        place(0, 0);
    }
    bool wants_mouse() const override { return visible; }
    // While Right Alt is held the overlay is the front window, so the game gets no mouse moves (it would turn the
    // camera) and its own pointer lock is let go; the game gets the front back when Right Alt is let go.
    bool wants_keys() const override { return visible && g_pointer_hold; }
};

// The game's own mouse pointer, so FlameKit's windows look like the game's: taken from Windows while the game shows its
// pointer (in its menus); until then (or if the game draws its pointer itself) Windows' arrow. Only an arrow-like colour
// pointer is taken: the game's is 64x64 in colour with its tip at the top left. A black-and-white pointer, or one whose
// hot spot is not in its top left quarter (resize and splitter pointers have it in the middle), is refused and looked
// for again: 0.15.41 once took a 32x32 black-and-white column-resize pointer the game's window showed for a moment.
HCURSOR g_game_cursor = nullptr;
void look_for_game_cursor() {
    if (g_game_cursor) return;
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !ci.hCursor) return;
    static const LPCSTR kSystem[] = {IDC_ARROW, IDC_IBEAM, IDC_WAIT, IDC_CROSS, IDC_UPARROW, IDC_SIZENWSE, IDC_SIZENESW, IDC_SIZEWE,
                                     IDC_SIZENS, IDC_SIZEALL, IDC_NO, IDC_HAND, IDC_APPSTARTING, IDC_HELP};
    for (LPCSTR id : kSystem)
        if (ci.hCursor == LoadCursorA(nullptr, id)) return;  // one of Windows' own: not the game's
    static HCURSOR refused = nullptr;  // the last one refused (not said again)
    if (ci.hCursor == refused) return;
    ICONINFO ii{};
    if (!GetIconInfo(ci.hCursor, &ii)) return;
    BITMAP bm{};
    GetObject(ii.hbmColor ? ii.hbmColor : ii.hbmMask, sizeof bm, &bm);
    const bool colour = ii.hbmColor != nullptr;
    const LONG w = bm.bmWidth, h = colour ? bm.bmHeight : bm.bmHeight / 2;  // a black-and-white one: two masks stacked
    const bool tip_top_left = static_cast<LONG>(ii.xHotspot) < std::max<LONG>(1, w / 4) && static_cast<LONG>(ii.yHotspot) < std::max<LONG>(1, h / 4);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (!colour || !tip_top_left) {
        refused = ci.hCursor;
        FK_LOG(fklog::kInfo, "cursor: a pointer of %ldx%ld (%s, hot spot %lu,%lu) is not the game's arrow: not used", w, h,
               colour ? "colour" : "black and white", ii.xHotspot, ii.yHotspot);
        return;
    }
    g_game_cursor = static_cast<HCURSOR>(CopyIcon(ci.hCursor));
    FK_LOG(fklog::kInfo, "cursor: the game's pointer is used for FlameKit's windows (%ldx%ld, hot spot %lu,%lu)", w, h, ii.xHotspot, ii.yHotspot);
}

// ---- the main screen's version line ----
// In a world nothing at all (owner, 0.15.113/0.15.114: screen space; the server's state, an older server and a new
// update are short notices in the Notices window). On the game's main screen: "FlameKit vX" in the lower RIGHT corner,
// unless the player switched show_label off (the Lua part's ui_hud.dat: its label line is empty then). ui_hud.dat also
// carries "build 1" (build mode: g_build_hide).
struct HudLayer : Layer {
    const char* name() const override { return "lower left lines"; }
    struct Line {
        std::wstring text;
        uint8_t r, g, b;
        bool operator==(const Line& o) const { return text == o.text && r == o.r && g == o.g && b == o.b; }
    };
    TextPainter text;
    bool font = false;
    std::vector<Line> shown;
    std::wstring label;
    uint64_t next_read = 0;
    bool in_world = false, hud_file = false, drawn_in_world = false;  // hud_file: ui_hud.dat was there (its label line says whether the label is on)
    std::wstring version;                     // the Lua part's version, for the label before a world (0.15.88)

    // Every 0.2 s: the requests from the Lua part (open the log folder, ...), the HUD label, build mode and the other files the HUD shows.
    void read_files(uint64_t now) {
        next_read = now + 200;  // 0.15.59: build mode should hide the windows quickly (was 500)
        {  // (0.15.106) the Debug section's "Open log folder" button (features/experimental.lua): Explorer on the logs
            const std::wstring req = g_flamekit_dir + L"ui_open_logs.request";
            if (GetFileAttributesW(req.c_str()) != INVALID_FILE_ATTRIBUTES) {
                DeleteFileW(req.c_str());
                const std::wstring dir = g_flamekit_dir + L"logs";
                const HINSTANCE r = ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                FK_LOG(reinterpret_cast<INT_PTR>(r) > 32 ? fklog::kInfo : fklog::kWarn, "log folder: opened in Explorer (%lld)",
                       static_cast<long long>(reinterpret_cast<INT_PTR>(r)));
            }
        }
        {  // (0.15.124) the Debug section's update channel buttons: look for updates at once on the new channel
            const std::wstring req = g_flamekit_dir + L"ui_update_check.request";
            if (GetFileAttributesW(req.c_str()) != INVALID_FILE_ATTRIBUTES) {
                DeleteFileW(req.c_str());
                web_update::g_check_now = true;
                FK_LOG(fklog::kInfo, "update channel changed: looking for updates now");
            }
        }
        if (FILE* fp = _wfsopen((g_flamekit_dir + L"ui_hud.dat").c_str(), L"rb", _SH_DENYNO)) {
            std::wstring new_label;
            bool complete = false, build = false, travel = false;
            char line[512];
            while (fgets(line, sizeof line, fp)) {
                line[std::strcspn(line, "\r\n")] = 0;
                if (std::strcmp(line, "end") == 0) {
                    complete = true;
                    break;
                }
                if (std::strcmp(line, "build 1") == 0) {
                    build = true;
                } else if (std::strcmp(line, "travel 1") == 0) {
                    travel = true;
                } else if (std::strncmp(line, "label ", 6) == 0) {
                    new_label = widen(line + 6);
                }
            }
            fclose(fp);
            if (complete) {
                hud_file = true;
                build = build && in_world;  // a build mode left over from the last game counts only in a world
                if (build != g_build_hide.load()) {
                    g_build_hide = build;
                    FK_LOG(fklog::kInfo, "build mode: FlameKit's windows %s", build ? "hidden" : "shown again");
                }
                // not gated by in_world (unlike build mode): during the loading screen the player's position may stop
                // coming, and the UI must stay hidden then too. The Lua part writes the file again in the next world.
                if (travel != g_travel_hide.load()) {
                    g_travel_hide = travel;
                    FK_LOG(fklog::kInfo, "fast travel: all of FlameKit's UI %s (the server's signal)", travel ? "hidden" : "shown again");
                }
                label = new_label;
            }
        }
    }

    void update(const Frame& f) override {
        in_world = f.in_world;
        if (f.now >= next_read) read_files(f.now);
        std::vector<Line> want;
        // (owner 2026-11-29 10:28 "get rid of that "FlameKit v0.15.563" label completely out of the lower right corner ...
        // its no longer needed with the big load screen up") nothing on the game's main screen any more: the load screen
        // (LoadScreenLayer) shows FlameKit's version while a world is entered. This layer still reads ui_hud.dat and the
        // Lua part's requests (read_files).
        const bool vis = f.gw > 0 && f.gh > 0 && !want.empty();
        if (vis != visible) {
            visible = vis;
            changed = true;
            FK_LOG(fklog::kDebug, "lower left lines: %s", vis ? "shown" : "hidden");
        }
        if (!visible) return;
        if (want != shown || drawn_in_world != in_world) {
            shown = want;
            drawn_in_world = in_world;
            if (!font) {
                font = true;
                text.ready(g_screen, 18);
            }
            // (0.15.90, owner) the main screen's line on a translucent dark box, so it stands out
            const int pad = in_world ? 4 : 8, top = in_world ? 2 : 2;  // (0.15.92, 0.15.93) the box 4 px tighter in all
            int w = 8;
            for (const Line& l : shown) w = std::max(w, text.width(l.text) + 2 * pad);
            resize(w, static_cast<int>(shown.size()) * 24 + 2 * top);
            std::fill(pixels.begin(), pixels.end(), 0u);
            if (!in_world)
                for (int y = 0; y < canvas.h; ++y)
                    for (int x = 0; x < canvas.w; ++x) canvas.blend(x, y, 10, 11, 14, 0.62f);
            for (size_t i = 0; i < shown.size(); ++i) text.draw(canvas, pad, top + static_cast<int>(i) * 24, shown[i].text, shown[i].r, shown[i].g, shown[i].b);
            changed = true;
            FK_LOG(fklog::kDebug, "lower left lines: %d line(s), first '%ls'", static_cast<int>(shown.size()), shown.empty() ? L"" : shown[0].text.c_str());
        }
        // (0.15.91, owner) 5 pixels from the corner's edges (it was 1.2% and 2% in, over some of the game's own UI); the
        // text's own top and side padding is inside the picture
        place(in_world ? 5 - 4 : f.gw - 1 - canvas.w, in_world ? f.gh - 5 - canvas.h + 2 : f.gh - 1 - canvas.h);  // main screen's box: 1 px in (0.15.92)
    }
};

// ---- the compositor: the layers into one surface ----
// ---- (2026-12-04) FlameKit's own markers over the 3D view (core_markers.cpp) ----
// Owner 14:16 "adding the overlays so I can see spawn node locations. also would be nice to mark monsters as well": EMF
// 0.6.19 draws no markers on game build 1313305, so Spawn Nodes' node, trip wire and raid monster markers showed
// nothing. Drawn here, about 30 times a second, with the camera the player's world gave last (fkmarks::camera): the
// shape (diamond, circle, square) in the marker's colour with a dark rim, its text above, a bar (raid monsters' health)
// and the distance under it; beyond max_distance hidden (faded over its last 15 %); off screen or behind, an arrow at
// the screen's edge for markers that ask for one. The layer is only as big as what it draws (its rect), so a few
// markers cost little. Hidden in the game's menus, in build mode (as the rest of FlameKit's UI) and outside a world.
// (0.15.588, owner 15:13 "the render is a bit laggy, but works", 15:26 "keep the overlay and just make it smoother") drawn
// at every round of the overlay (which then waits 4 ms instead of 15 while markers show), with the camera the game wrote
// last, moved on by its speed (fkmarks::camera_now); the distances put together from cached digits instead of a new
// text picture for every number.
std::atomic<bool> g_world_marks_shown{false};
struct WorldMarkLayer : Layer {
    const char* name() const override { return "world markers"; }
    uint64_t t_draws = 0, t_us = 0, t_max_us = 0, t_at = 0, t_changes = 0;
    TextPainter text;
    struct Sprite {
        int w = 0, h = 0;
        std::vector<uint8_t> a;  // coverage
        uint64_t used = 0;
    };
    std::unordered_map<std::wstring, Sprite> sprites;
    uint64_t drawn_at = 0, said_at = 0;
    bool said_first = false;
    std::vector<fkmarks::View> vs;
    Icon chest_icon;  // (0.15.618) the game's chest icon (a copy of the minimap's: its own size cache)

    // (0.15.595) the cache holds every size (the key is the size and the text): nameplates use two
    const Sprite* sprite(const std::wstring& t, int px, uint64_t now) {
        const std::wstring key = std::to_wstring(px) + L"\x1f" + t;
        auto it = sprites.find(key);
        if (it != sprites.end()) {
            it->second.used = now;
            return &it->second;
        }
        if (!text.ready(g_screen, px)) return nullptr;
        if (sprites.size() >= 240) {  // the oldest goes (never one this picture uses)
            auto old = sprites.end();
            for (auto i = sprites.begin(); i != sprites.end(); ++i)
                if (i->second.used != now && (old == sprites.end() || i->second.used < old->second.used)) old = i;
            if (old != sprites.end()) sprites.erase(old);
        }
        Sprite sp;
        sp.w = std::min(text.width(t), TextPainter::kW - 2);
        sp.h = std::min(TextPainter::kH, px + px / 2 + 2);
        for (int row = 0; row < sp.h; ++row) std::fill(text.bits + row * TextPainter::kW, text.bits + row * TextPainter::kW + sp.w + 2, 0u);
        TextOutW(text.dc, 0, 0, t.c_str(), static_cast<int>(t.size()));
        GdiFlush();
        sp.a.resize(static_cast<size_t>(sp.w) * sp.h);
        for (int row = 0; row < sp.h; ++row)
            for (int col = 0; col < sp.w; ++col) sp.a[static_cast<size_t>(row) * sp.w + col] = static_cast<uint8_t>((text.bits[row * TextPainter::kW + col] >> 8) & 0xFF);
        sp.used = now;
        return &(sprites[key] = std::move(sp));
    }
    // the sprite with its top left at x, y (an outline under it), in r g b
    static void blit(Canvas& c, const Sprite& sp, int x, int y, float r, float g, float b, float alpha) {
        for (int pass = 0; pass < 2; ++pass)
            for (int row = 0; row < sp.h; ++row)
                for (int col = 0; col < sp.w; ++col) {
                    const float cover = sp.a[static_cast<size_t>(row) * sp.w + col] / 255.0f;
                    if (cover <= 0.0f) continue;
                    if (pass == 0) {
                        c.blend(x + col + 1, y + row + 1, 8, 10, 14, alpha * cover * 0.9f);
                        c.blend(x + col - 1, y + row, 8, 10, 14, alpha * cover * 0.5f);
                    } else {
                        c.blend(x + col, y + row, r, g, b, alpha * cover);
                    }
                }
    }

    struct Item {
        const fkmarks::View* v;
        float x, y, depth, dist, alpha;
        bool arrow;
        float ax, ay;  // the arrow's direction
        const Sprite* label = nullptr;
        int metres_w = 0;
        bool plate = false;  // (0.15.595) a nameplate: the text above a bar with the health written in it
        wchar_t hp_text[48] = {};
        int hp_w = 0;
        RECT box{};
    };

    void hide() {
        g_world_marks_shown = false;
        if (visible) {
            visible = false;
            changed = true;
        }
    }
    // (0.15.597, owner 18:06 "make the HP text stick out more") the sprite with a dark rim all round (8 directions)
    static void blit_rim(Canvas& c, const Sprite& sp, int x, int y, float r, float g, float b, float alpha) {
        static const int d[8][2] = {{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}};
        for (int pass = 0; pass < 2; ++pass)
            for (int row = 0; row < sp.h; ++row)
                for (int col = 0; col < sp.w; ++col) {
                    const float cover = sp.a[static_cast<size_t>(row) * sp.w + col] / 255.0f;
                    if (cover <= 0.0f) continue;
                    if (pass == 0) {
                        for (const auto& o : d) c.blend(x + col + o[0], y + row + o[1], 6, 6, 8, alpha * cover * 0.85f);
                    } else {
                        c.blend(x + col, y + row, r, g, b, alpha * cover);
                    }
                }
    }
    // Text that changes often (numbers) put together from cached letters: its width, and drawn at x, y when c is given
    // (rim: with blit_rim)
    int glyphs(Canvas* c, int x, int y, const wchar_t* t, int px, uint64_t now, float r, float g, float b, float alpha, bool rim = false) {
        int w = 0;
        for (const wchar_t* q = t; *q; ++q) {
            const Sprite* sp = sprite(std::wstring(1, *q), px, now);
            if (!sp) continue;
            if (c) {
                if (rim) blit_rim(*c, *sp, x + w, y, r, g, b, alpha);
                else blit(*c, *sp, x + w, y, r, g, b, alpha);
            }
            w += sp->w;
        }
        return w;
    }
    // "123 m": its width, and drawn at x, y when c is given
    int metres(Canvas* c, int x, int y, float dist, int px, uint64_t now, float alpha) {
        wchar_t m[24];
        swprintf(m, 24, L"%.0f m", dist);
        return glyphs(c, x, y, m, px, now, 220, 224, 232, alpha * 0.9f);
    }
    // a filled box, each pixel once (its part of the pixel as coverage at the edges): (0.15.599) two triangles met along
    // the diagonal, where their soft edges laid a fainter line through a see-through bar
    static void box(Canvas& c, float x0, float y0, float x1, float y1, float r, float g, float b, float a) {
        if (x1 <= x0 || y1 <= y0) return;
        const int ix0 = static_cast<int>(std::floor(x0)), ix1 = static_cast<int>(std::ceil(x1));
        const int iy0 = static_cast<int>(std::floor(y0)), iy1 = static_cast<int>(std::ceil(y1));
        for (int y = iy0; y < iy1; ++y) {
            const float cy = std::min(static_cast<float>(y + 1), y1) - std::max(static_cast<float>(y), y0);
            if (cy <= 0) continue;
            for (int x = ix0; x < ix1; ++x) {
                const float cx = std::min(static_cast<float>(x + 1), x1) - std::max(static_cast<float>(x), x0);
                if (cx > 0) c.blend(x, y, r, g, b, a * cx * cy);
            }
        }
    }
    int metres_h = 0;

    void update(const Frame& f) override {
        if (!fkmarks::drawing() || !f.in_world || f.in_menu || !f.game || f.gw <= 0 || f.gh <= 0) return hide();
        LARGE_INTEGER q0, q1, qf;
        QueryPerformanceCounter(&q0);
        drawn_at = f.now;
        fkmarks::Camera cam;
        fkmarks::CameraStats cs;
        if (!fkmarks::camera_now(&cam, &cs)) return hide();
        fkmarks::views(&vs);
        if (vs.empty()) return hide();
        const float s = std::max(0.75f, static_cast<float>(f.gh) / 1080.0f);
        const int px = std::max(11, static_cast<int>(14.0f * s + 0.5f));
        const float margin = 40.0f * s;
        // (0.15.601, owner 18:45 "get rid of the raid monster label now when the new HP bar is active") a monster with a
        // nameplate of this game's (monster bars) shows no other marker over it; off screen its edge arrow stays
        std::unordered_set<uint32_t> plated;
        for (const auto& v : vs)
            if ((v.flags & fkmarks::kPlate) && v.entity) plated.insert(v.entity);
        std::vector<Item> items;
        items.reserve(vs.size());
        for (const auto& v : vs) {
            if (!(v.flags & fkmarks::kWorld)) continue;
            Item it{};
            it.v = &v;
            const bool front = fkmarks::project(cam, v.x, v.y, v.z, f.gw, f.gh, &it.x, &it.y, &it.depth);
            const double dx = v.x - cam.x, dy = v.y - cam.y, dz = v.z - cam.z;
            it.dist = static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz));
            it.alpha = 1.0f;
            if (v.max_distance > 0) {
                if (it.dist > v.max_distance) continue;
                const float fade0 = v.max_distance * 0.85f;
                if (it.dist > fade0) it.alpha = 1.0f - (it.dist - fade0) / (v.max_distance - fade0);
            }
            const bool on_screen = front && it.x >= 0 && it.y >= 0 && it.x < f.gw && it.y < f.gh;
            if (on_screen && !(v.flags & fkmarks::kPlate) && v.entity && plated.count(v.entity)) continue;
            if (!on_screen) {
                if (!(v.flags & fkmarks::kEdgeArrow)) continue;
                const float cx = f.gw * 0.5f, cy = f.gh * 0.5f;
                float ddx = it.x - cx, ddy = it.y - cy;
                const float len = std::sqrt(ddx * ddx + ddy * ddy);
                if (len < 1e-3f) { ddx = 0; ddy = 1; } else { ddx /= len; ddy /= len; }
                const float hx = cx - margin, hy = cy - margin;
                const float k = std::min(std::fabs(ddx) > 1e-4f ? hx / std::fabs(ddx) : 1e9f, std::fabs(ddy) > 1e-4f ? hy / std::fabs(ddy) : 1e9f);
                it.x = cx + ddx * k;
                it.y = cy + ddy * k;
                it.arrow = true;
                it.ax = ddx;
                it.ay = ddy;
            }
            items.push_back(it);
        }
        if (items.empty()) return hide();
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.dist > b.dist; });  // the near ones on top
        // what each needs, and the box of it all
        RECT all{f.gw, f.gh, 0, 0};
        const float rad0 = 6.5f * s;  // a marker's symbol (0.15.618: a chest's disc 1.5 times that, chest_rad)
        // (0.15.595, owner 17:42 "it doesn't look very good, its a small red bar"; his pick "Bar with HP numbers") the
        // nameplate: the bar 120 x 14 px (at 1080 lines), its health "87 / 120" in it, the name and level above it
        // (0.15.597, owner 18:06 "make the font bigger. put a red diamond above the monster's name") the bar's letters 15 px
        // (were 11) with a dark rim, the bar 20 px tall and 160 wide, a red diamond over the name
        // (0.15.601, owner 18:47 "make the HP bar height (not its position) a few pixels smaller. keep the width the
        // same") 16 px tall (was 20), 160 wide; the letters stay 15 px (their ink, digits about 11 px, fits)
        const float plate_w = 160.0f * s, plate_h = 16.0f * s;
        const int hp_px = std::max(11, static_cast<int>(15.0f * s + 0.5f));
        const float gem = 6.0f * s;  // the diamond's half size
        // (0.15.605, owner 19:31 "Make the white text gray color so it doesn't stand out so much? maybe that a bit
        // translucent as well") the nameplates' letters (name, level and health) light gray at 75 % (were white, solid);
        // their dark rim and shadow go with them
        const float txt = 200.0f, txt_a = 0.75f;
        for (auto& it : items) {
            const float rad = (!it.arrow && it.v->shape == fkmarks::kChest) ? rad0 * 1.5f : rad0;
            float l = it.x - rad - 3, r = it.x + rad + 3, t = it.y - rad - 3, b = it.y + rad + 3;
            it.plate = !it.arrow && (it.v->flags & fkmarks::kPlate);
            if (it.plate && it.v->dot_only) {  // (0.15.602) only the diamond, where the bar would be
                l = it.x - gem - 4, r = it.x + gem + 4, t = it.y - gem - 4, b = it.y + gem + 4;
            } else if (it.plate && it.v->no_bar) {  // (0.15.604) the name where the bar would be, its diamond over it
                if (!it.v->text.empty()) it.label = sprite(widen(it.v->text), px, f.now);
                const float lh = it.label ? static_cast<float>(it.label->h) : 0.0f;
                l = it.x - gem - 4, r = it.x + gem + 4;
                t = it.y + plate_h - lh - 2 * s - 2 * gem - 4;
                b = it.y + plate_h + 3;
                if (it.label) {
                    l = std::min(l, it.x - it.label->w * 0.5f - 2);
                    r = std::max(r, it.x + it.label->w * 0.5f + 2);
                }
            } else if (it.plate) {
                if (!it.v->text.empty()) it.label = sprite(widen(it.v->text), px, f.now);
                // (0.15.596, owner 17:53 "put the Level inside the HP bar to save space? like Lvl 45 [2000/2000]")
                if (it.v->level) swprintf(it.hp_text, 48, L"Lvl %u  %u/%u", it.v->level, it.v->health, it.v->health_max);
                else swprintf(it.hp_text, 48, L"%u/%u", it.v->health, it.v->health_max);
                it.hp_w = glyphs(nullptr, 0, 0, it.hp_text, hp_px, f.now, 0, 0, 0, 0);
                l = it.x - plate_w * 0.5f - 3;
                r = it.x + plate_w * 0.5f + 3;
                t = it.y - 3 * s - (it.label ? it.label->h : 0) - 4 * s - 2 * gem - 4;
                b = it.y + plate_h + 3;
                if (it.label) {
                    l = std::min(l, it.x - it.label->w * 0.5f - 2);
                    r = std::max(r, it.x + it.label->w * 0.5f + 2);
                }
            } else if (!it.arrow) {
                if (!it.v->text.empty()) it.label = sprite(widen(it.v->text), px, f.now);
                if (it.v->flags & fkmarks::kDistance) {
                    it.metres_w = metres(nullptr, 0, 0, it.dist, px, f.now, 1.0f);
                    if (const Sprite* d = sprite(L"0", px, f.now)) metres_h = d->h;
                }
                const bool below = (it.v->flags & fkmarks::kLabelBelow) != 0;  // (0.15.633) the waypoint's layout
                if (it.label) {
                    l = std::min(l, it.x - it.label->w * 0.5f - 2);
                    r = std::max(r, it.x + it.label->w * 0.5f + 2);
                    if (!below) t = std::min(t, it.y - rad - 4 * s - it.label->h);
                }
                float under = it.y + rad + 3 * s;
                if (it.v->bar >= 0) under += 6 * s;
                if (below) {  // the text under the shape, the distance to its right
                    if (it.label) under += it.label->h;
                    if (it.metres_w) {
                        r = std::max(r, it.x + rad + 5 * s + it.metres_w + 2);
                        t = std::min(t, it.y - metres_h * 0.5f - 2);
                        b = std::max(b, it.y + metres_h * 0.5f + 2);
                    }
                } else if (it.metres_w) {
                    l = std::min(l, it.x - it.metres_w * 0.5f - 2);
                    r = std::max(r, it.x + it.metres_w * 0.5f + 2);
                    under += metres_h;
                }
                l = std::min(l, it.x - 20 * s - 2);
                r = std::max(r, it.x + 20 * s + 2);
                b = std::max(b, under + 2);
            } else {
                const float a = 12 * s;
                l = it.x - a, r = it.x + a, t = it.y - a, b = it.y + a;
            }
            it.box = {static_cast<LONG>(std::floor(l)), static_cast<LONG>(std::floor(t)), static_cast<LONG>(std::ceil(r)), static_cast<LONG>(std::ceil(b))};
            all.left = std::min(all.left, it.box.left);
            all.top = std::min(all.top, it.box.top);
            all.right = std::max(all.right, it.box.right);
            all.bottom = std::max(all.bottom, it.box.bottom);
        }
        all.left = std::max<LONG>(all.left, 0);
        all.top = std::max<LONG>(all.top, 0);
        all.right = std::min<LONG>(all.right, f.gw);
        all.bottom = std::min<LONG>(all.bottom, f.gh);
        if (all.right <= all.left || all.bottom <= all.top) return hide();
        const int w = all.right - all.left, h = all.bottom - all.top;
        resize(w, h);
        std::fill(pixels.begin(), pixels.end(), 0u);
        canvas.ox = 0;
        const float ox = static_cast<float>(all.left), oy = static_cast<float>(all.top);
        for (const auto& it : items) {
            const float rad = (!it.arrow && it.v->shape == fkmarks::kChest) ? rad0 * 1.5f : rad0;  // (0.15.618)
            const uint32_t rgba = it.v->rgba ? it.v->rgba : 0xff9632ffu;
            const float cr = static_cast<float>((rgba >> 24) & 0xff), cg = static_cast<float>((rgba >> 16) & 0xff), cb = static_cast<float>((rgba >> 8) & 0xff);
            const float ca = ((rgba & 0xff) / 255.0f) * it.alpha;
            if (ca <= 0.01f) continue;
            const float x = it.x - ox, y = it.y - oy;
            if (it.arrow) {  // a triangle pointing out, with a dark rim
                const float a = 10 * s, bw = 7 * s;
                const float tx = x + it.ax * a, ty = y + it.ay * a;
                const float bx = x - it.ax * a * 0.4f, by = y - it.ay * a * 0.4f;
                const float px_ = -it.ay, py_ = it.ax;
                canvas.triangle(tx + it.ax * 2, ty + it.ay * 2, bx + px_ * (bw + 2), by + py_ * (bw + 2), bx - px_ * (bw + 2), by - py_ * (bw + 2), 10, 12, 16, ca * 0.8f);
                canvas.triangle(tx, ty, bx + px_ * bw, by + py_ * bw, bx - px_ * bw, by - py_ * bw, cr, cg, cb, ca);
                continue;
            }
            if (it.plate && it.v->dot_only) {  // (0.15.602, owner 18:59 "just want to see the red dot") the diamond alone
                canvas.diamond(x, y, gem + 2.0f, 8, 8, 10, 0.9f * it.alpha);
                canvas.diamond(x, y, gem, cr, cg, cb, ca);
                continue;
            }
            if (it.plate && it.v->no_bar) {  // (0.15.604, owner 19:21 "split the Name and Level and Health bar into two
                // separate options") the name alone, its bottom where the bar's is, the red diamond over it
                const float label_top = y + plate_h - (it.label ? it.label->h : 0);
                if (it.label) blit(canvas, *it.label, static_cast<int>(x - it.label->w * 0.5f), static_cast<int>(label_top), txt, txt, txt, txt_a * it.alpha);
                const float gy = label_top - 2 * s - gem;
                canvas.diamond(x, gy, gem + 2.0f, 8, 8, 10, 0.9f * it.alpha);
                canvas.diamond(x, gy, gem, cr, cg, cb, ca);
                continue;
            }
            if (it.plate) {  // frame, the empty part, the health in red with a lighter top, its numbers, the name above
                const float x0 = x - plate_w * 0.5f, x1 = x + plate_w * 0.5f, y0 = y, y1 = y + plate_h;
                const float share = it.v->health_max ? std::clamp(static_cast<float>(it.v->health) / it.v->health_max, 0.0f, 1.0f) : 0.0f;
                // (0.15.597, owner 18:12 "make the HP bar translucent a bit so it blends in with the game more") the bar's
                // parts see-through (the frame 55 %, the empty part 40 %, the health 45 %); its letters stay solid (0.15.605: light gray at 75 %, below)
                // (0.15.599, owner 18:26 "the red fill of the HP bar doesn't look translucent") the parts were drawn over each
                // other (the frame's box under the whole bar, the empty part under the health too: 85 % in all where the
                // health is). Now each pixel gets one of them: the frame only round the edge, the empty part only right of the
                // health, so the health is really 45 %.
                const float fw = 1.5f;
                box(canvas, x0 - fw, y0 - fw, x1 + fw, y0, 8, 8, 10, 0.55f * it.alpha);  // top
                box(canvas, x0 - fw, y1, x1 + fw, y1 + fw, 8, 8, 10, 0.55f * it.alpha);  // bottom
                box(canvas, x0 - fw, y0, x0, y1, 8, 8, 10, 0.55f * it.alpha);            // left
                box(canvas, x1, y0, x1 + fw, y1, 8, 8, 10, 0.55f * it.alpha);            // right
                const float xf = x0 + (x1 - x0) * share;
                // (0.15.608) the empty part a dark shade of the bar's own colour (a monster's red: 46 18 18 as before; a
                // pet's or companion's green: dark green)
                if (share < 1.0f) box(canvas, xf, y0, x1, y1, cr * 0.22f, cg * 0.22f + 7, cb * 0.22f + 7, 0.40f * it.alpha);
                if (share > 0.0f) {
                    // (0.15.598, owner 18:21 "red in the red bar needs to be more transparent") the health 45 % (was 70)
                    box(canvas, x0, y0, xf, y1, cr, cg, cb, ca * 0.45f);
                    box(canvas, x0, y0, xf, y0 + (y1 - y0) * 0.35f, std::min(255.0f, cr + 45), std::min(255.0f, cg + 35), std::min(255.0f, cb + 35), ca * 0.20f);
                }
                // the letters' ink is about hp_px tall from the top of their picture (Segoe UI: a little lower): centred on that
                // (0.15.602, owner 18:56 "move the HP bar text label up at least a pixel or so") 2 px higher (at 1080 lines)
                glyphs(&canvas, static_cast<int>(x - it.hp_w * 0.5f), static_cast<int>(y0 + (plate_h - hp_px) * 0.5f - 1.0f - 2.0f * s), it.hp_text, hp_px,
                       f.now, txt, txt, txt, txt_a * it.alpha, true);
                const float label_top = y0 - 3 * s - (it.label ? it.label->h : 0);
                if (it.label) blit(canvas, *it.label, static_cast<int>(x - it.label->w * 0.5f), static_cast<int>(label_top), txt, txt, txt, txt_a * it.alpha);
                const float gy = label_top - 2 * s - gem;  // the red diamond over the name
                canvas.diamond(x, gy, gem + 2.0f, 8, 8, 10, 0.9f * it.alpha);
                canvas.diamond(x, gy, gem, cr, cg, cb, ca);
                continue;
            }
            switch (it.v->shape) {
                case fkmarks::kCircle:
                    canvas.disc(x, y, rad + 1.5f, 10, 12, 16, ca * 0.8f);
                    canvas.disc(x, y, rad, cr, cg, cb, ca);
                    break;
                case fkmarks::kSquare:
                    canvas.triangle(x - rad - 1.5f, y - rad - 1.5f, x + rad + 1.5f, y - rad - 1.5f, x + rad + 1.5f, y + rad + 1.5f, 10, 12, 16, ca * 0.8f);
                    canvas.triangle(x - rad - 1.5f, y - rad - 1.5f, x + rad + 1.5f, y + rad + 1.5f, x - rad - 1.5f, y + rad + 1.5f, 10, 12, 16, ca * 0.8f);
                    canvas.triangle(x - rad, y - rad, x + rad, y - rad, x + rad, y + rad, cr, cg, cb, ca);
                    canvas.triangle(x - rad, y - rad, x + rad, y + rad, x - rad, y + rad, cr, cg, cb, ca);
                    break;
                case fkmarks::kNone:
                    break;
                case fkmarks::kChest: {  // (0.15.618) the game's chest icon on a disc of the marker's colour (rad: 1.5x)
                    canvas.disc(x, y, rad + 1.5f, 10, 12, 16, ca * 0.85f);
                    canvas.disc(x, y, rad, cr, cg, cb, ca);
                    if (g_map_icons && chest_icon.rgba.empty() && !g_map_icons->icon[kIconChest].rgba.empty()) {
                        chest_icon.w = g_map_icons->icon[kIconChest].w;
                        chest_icon.h = g_map_icons->icon[kIconChest].h;
                        chest_icon.rgba = g_map_icons->icon[kIconChest].rgba;  // its own copy: its own size cache
                    }
                    // (0.15.619, owner 09:37 "the circle on the overlay is the right size, but the treasure chest icon is a bit
                    // too small inside the circle") the icon 2.2 x the disc's radius (was 1.6): its picture has empty edges
                    const int ipx = static_cast<int>(rad * 2.2f);
                    if (const uint8_t* pic = Icons::icon_sized(chest_icon, ipx)) canvas.picture(pic, ipx, x, y, it.alpha);
                    break;
                }
                default:
                    canvas.diamond(x, y, rad + 2.0f, 10, 12, 16, ca * 0.8f);
                    canvas.diamond(x, y, rad, cr, cg, cb, ca);
                    break;
            }
            const bool below = (it.v->flags & fkmarks::kLabelBelow) != 0;  // (0.15.633) the waypoint's layout
            if (it.label && !below) blit(canvas, *it.label, static_cast<int>(x - it.label->w * 0.5f), static_cast<int>(y - rad - 4 * s - it.label->h), 255, 255, 255, it.alpha);
            float under = y + rad + 3 * s;
            if (it.v->bar >= 0) {
                const float bw = 20 * s, bh = 4 * s;
                canvas.pill(x - bw - 1, under - 1, x + bw + 1, under + bh + 1, 10, 12, 16, 0.8f * it.alpha);
                if (it.v->bar > 0.01f) canvas.pill(x - bw, under, x - bw + 2 * bw * it.v->bar, under + bh, cr, cg, cb, ca);
                under += bh + 2 * s;
            }
            if (below) {  // the text under the shape, the distance to its right, level with the shape's middle
                if (it.label) blit(canvas, *it.label, static_cast<int>(x - it.label->w * 0.5f), static_cast<int>(under), 255, 255, 255, it.alpha);
                if (it.metres_w) metres(&canvas, static_cast<int>(x + rad + 5 * s), static_cast<int>(y - metres_h * 0.5f), it.dist, px, f.now, it.alpha);
            } else if (it.metres_w) {
                metres(&canvas, static_cast<int>(x - it.metres_w * 0.5f), static_cast<int>(under), it.dist, px, f.now, it.alpha);
            }
        }
        place(all.left, all.top);
        visible = true;
        changed = true;
        g_world_marks_shown = true;
        QueryPerformanceCounter(&q1);
        QueryPerformanceFrequency(&qf);
        const uint64_t us = static_cast<uint64_t>((q1.QuadPart - q0.QuadPart) * 1000000 / qf.QuadPart);
        ++t_draws;
        t_us += us;
        t_max_us = std::max(t_max_us, us);
        if (f.now - t_at >= 10000) {
            if (t_at) FK_LOG(fklog::kDebug, "world markers: %llu pictures in %.1f s, %.2f ms each, %.2f ms the longest; the camera changed %llu "
                                            "time(s) a second", t_draws, (f.now - t_at) / 1000.0, t_draws ? t_us / 1000.0 / t_draws : 0.0,
                             t_max_us / 1000.0, (cs.changes - t_changes) * 1000ull / std::max<uint64_t>(1, f.now - t_at));
            t_draws = t_us = t_max_us = 0;
            t_at = f.now;
            t_changes = cs.changes;
        }
        if (!said_first || f.now - said_at >= 60000) {
            FK_LOG(said_first ? fklog::kDebug : fklog::kInfo, "world markers: %zu of %zu drawn (%dx%d at %ld,%ld); camera at %.1f %.1f %.1f",
                   items.size(), vs.size(), w, h, all.left, all.top, cam.x, cam.y, cam.z);
            said_first = true;
            said_at = f.now;
        }
    }
};

struct Compositor {
    std::vector<Layer*> layers;  // bottom first
    std::vector<RECT> was_rect;
    std::vector<bool> was_visible;

    // Grows rectangle `into` to take in r too.
    static void unite(RECT& into, const RECT& r) {
        if (IsRectEmpty(&r)) return;
        if (IsRectEmpty(&into)) into = r;
        else UnionRect(&into, &into, &r);
    }

    // Puts what changed into `surface` (w x h); returns the part that changed (empty: nothing).
    RECT compose(uint32_t* surface, int w, int h, bool all) {
        if (was_rect.size() != layers.size()) {
            was_rect.assign(layers.size(), RECT{});
            was_visible.assign(layers.size(), false);
        }
        RECT dirty{};
        if (all) dirty = {0, 0, w, h};
        for (size_t i = 0; i < layers.size(); ++i) {
            Layer* l = layers[i];
            const bool moved = !EqualRect(&l->rect, &was_rect[i]);
            if (l->changed || moved || l->shown() != was_visible[i]) {
                if (was_visible[i]) unite(dirty, was_rect[i]);
                if (l->shown()) unite(dirty, l->rect);
            }
            l->changed = false;
            was_rect[i] = l->rect;
            was_visible[i] = l->shown();
        }
        const RECT screen{0, 0, w, h};
        IntersectRect(&dirty, &dirty, &screen);
        if (IsRectEmpty(&dirty)) return dirty;
        for (int y = dirty.top; y < dirty.bottom; ++y) std::fill(surface + static_cast<size_t>(y) * w + dirty.left, surface + static_cast<size_t>(y) * w + dirty.right, 0u);
        for (Layer* l : layers) {
            if (!l->shown() || !l->canvas.px) continue;
            RECT part;
            if (!IntersectRect(&part, &l->rect, &dirty)) continue;
            const uint32_t op = l->opacity;
            for (int y = part.top; y < part.bottom; ++y) {
                const uint32_t* src = l->canvas.px + static_cast<size_t>(y - l->rect.top) * l->canvas.w + (part.left - l->rect.left);
                uint32_t* dst = surface + static_cast<size_t>(y) * w + part.left;
                for (int x = part.left; x < part.right; ++x, ++src, ++dst) {
                    uint32_t s = *src;
                    if (op < 255 && s) {  // (0.15.611) the layer's opacity: premultiplied, so every channel scales
                        auto sc = [&](int shift) { return ((((s >> shift) & 0xFF) * op + 127) / 255) << shift; };
                        s = sc(24) | sc(16) | sc(8) | sc(0);
                    }
                    const uint32_t a = s >> 24;
                    if (a == 255 || *dst == 0) {
                        *dst = s;
                    } else if (a) {  // premultiplied "over"
                        const uint32_t d = *dst, inv = 255 - a;
                        auto ch = [&](int shift) { return std::min<uint32_t>(255, ((s >> shift) & 0xFF) + (((d >> shift) & 0xFF) * inv + 127) / 255) << shift; };
                        *dst = ch(24) | ch(16) | ch(8) | ch(0);
                    }
                }
            }
        }
        return dirty;
    }

    // Whether any layer is shown.
    bool any_visible() const {
        for (const Layer* l : layers)
            if (l->shown()) return true;
        return false;
    }
    // The top shown layer that wants the keyboard, or nullptr.
    Layer* keys_layer() const {
        for (auto it = layers.rbegin(); it != layers.rend(); ++it)
            if ((*it)->shown() && (*it)->wants_keys()) return *it;
        return nullptr;
    }
    // Whether any shown layer wants the mouse.
    bool any_mouse() const {
        for (const Layer* l : layers)
            if (l->shown() && l->wants_mouse()) return true;
        return false;
    }
    Layer* mouse_layer(int x, int y) const {  // the top layer that takes the mouse there
        const POINT p{x, y};
        for (auto it = layers.rbegin(); it != layers.rend(); ++it)
            if ((*it)->shown() && (*it)->wants_mouse() && PtInRect(&(*it)->rect, p)) return *it;
        return nullptr;
    }
};

// ---- the presenter: a layered window over the game's window ----
// It covers the game window's client area exactly and lets every click through, except while a layer takes the mouse
// (then clicks on its fully clear pixels still go to the game: that is how layered windows work). Kept in front of the
// game: topmost while a window of the game's process is the front window, else just above the game's window, so other
// programs' windows cover it the way they cover the game. Windows tells this thread when the front window changes
// (SetWinEventHook), and the order is checked again every 0.5 s and by the watchdog.
struct WindowPresenter {
    HWND win = nullptr;
    HDC mem = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old = nullptr;
    uint32_t* bits = nullptr;
    int w = 0, h = 0;
    POINT at{};
    bool shown = false, interactive = false, topmost = false;

    // Gives the overlay's bitmap the size nw x nh; false when it already had it.
    bool resize(int nw, int nh) {
        if (nw == w && nh == h && bits) return false;
        if (bitmap) {
            SelectObject(mem, old);
            DeleteObject(bitmap);
            bitmap = nullptr;
            bits = nullptr;
        }
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = nw;
        bi.bmiHeader.biHeight = -nh;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* p = nullptr;
        bitmap = CreateDIBSection(g_screen, &bi, DIB_RGB_COLORS, &p, nullptr, 0);
        if (!bitmap || !p) {
            FK_LOG(fklog::kError, "overlay: CreateDIBSection %dx%d failed (error %lu)", nw, nh, GetLastError());
            bitmap = nullptr;
            w = h = 0;
            return false;
        }
        old = SelectObject(mem, bitmap);
        bits = static_cast<uint32_t*>(p);
        w = nw;
        h = nh;
        std::fill(bits, bits + static_cast<size_t>(w) * h, 0u);
        FK_LOG(fklog::kInfo, "overlay: surface %dx%d", w, h);
        return true;
    }

    // Shows the changed part. moved: the window's place or size changed (then all of it).
    void present(const POINT& origin, const RECT& dirty, bool whole) {
        const bool moved = origin.x != at.x || origin.y != at.y;
        at = origin;
        SIZE size{w, h};
        POINT zero{0, 0};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UPDATELAYEREDWINDOWINFO info{};
        info.cbSize = sizeof(info);
        info.hdcDst = g_screen;
        info.pptDst = &at;
        info.psize = &size;
        info.hdcSrc = mem;
        info.pptSrc = &zero;
        info.pblend = &blend;
        info.dwFlags = ULW_ALPHA;
        info.prcDirty = (whole || moved) ? nullptr : &dirty;
        if (!UpdateLayeredWindowIndirect(win, &info)) {
            static uint64_t said = 0;
            const uint64_t now = GetTickCount64();
            if (now - said > 5000) {
                said = now;
                FK_LOG(fklog::kError, "overlay: UpdateLayeredWindowIndirect failed (error %lu; surface %dx%d at %ld,%ld)", GetLastError(), w, h, at.x, at.y);
            }
        }
    }

    // Lets clicks through to the game, or takes the mouse (and the keyboard) for FlameKit's windows.
    void set_interactive(bool mouse, bool keys) {
        const bool want = mouse || keys;
        LONG_PTR ex = GetWindowLongPtrW(win, GWL_EXSTYLE);
        LONG_PTR next = want ? (ex & ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT)) : (ex | WS_EX_TRANSPARENT);
        next = keys ? (next & ~static_cast<LONG_PTR>(WS_EX_NOACTIVATE)) : (next | WS_EX_NOACTIVATE);
        if (next != ex) {
            SetWindowLongPtrW(win, GWL_EXSTYLE, next);
            FK_LOG(fklog::kInfo, "overlay: takes the mouse %s, the keyboard %s", want ? "yes" : "no", keys ? "yes" : "no");
        }
        interactive = want;
    }

    // In front of the game: topmost while the game's process has the front window, else right above the game's window.
    HWND owner = nullptr;  // the game's window, as the overlay's owner (0.15.94)
    void order(HWND game, bool ours_front, const char* why, bool force = true) {
        if (!shown || !game) return;
        if (owner != game) {
            // (0.15.94) The game's window owns the overlay: Windows always keeps an owned window in front of its owner. On
            // the game's main screen, after Alt+Tab, SetWindowPos(HWND_TOPMOST) succeeded but the overlay stayed below the
            // game's window and not topmost (0.15.88 to 0.15.93, 29 of 29 checks a minute failed); in a world it never did.
            SetLastError(0);
            SetWindowLongPtrW(win, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(game));
            const DWORD err = GetLastError();
            owner = game;
            FK_LOG(err ? fklog::kWarn : fklog::kInfo, "overlay: owned by the game's window %p%s", static_cast<void*>(game),
                   err ? " FAILED" : "");
        }
        // (0.15.590, owner 15:48 "track it down") SetWindowPos on the overlay waits for the game's window (its owner) to
        // answer, and the game's thread answers between its frames: 80-120 ms, every 0.5 s (the 0.15.589 timing: "window
        // order 87.8 ms"), so every picture of FlameKit's stalled that long. The regular check now only puts the overlay
        // back when Windows took it out of its place (no longer topmost / no longer right above the game's window); a
        // change of the front window (force) always does it.
        const bool is_top = (GetWindowLongPtrW(win, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        if (!force && topmost == ours_front) {
            if (ours_front && is_top) return;
            if (!ours_front && !is_top && GetWindow(game, GW_HWNDPREV) == win) return;
        }
        if (ours_front) {
            if (!SetWindowPos(win, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)) {
                static int said = 0;
                if (said++ < 20) FK_LOG(fklog::kWarn, "overlay: SetWindowPos topmost refused (error %lu, %s)", GetLastError(), why);
            }
        } else {
            SetWindowPos(win, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            HWND above = GetWindow(game, GW_HWNDPREV);  // the window just above the game's: go under it
            if (above && above != win) SetWindowPos(win, above, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        if (topmost != ours_front) FK_LOG(fklog::kInfo, "overlay: %s (%s)", ours_front ? "topmost" : "just above the game's window", why);
        topmost = ours_front;
    }

    // Shows or hides the overlay window (never taking the focus).
    void show(bool on) {
        if (on == shown) return;
        shown = on;
        ShowWindow(win, on ? SW_SHOWNOACTIVATE : SW_HIDE);
        FK_LOG(fklog::kInfo, "overlay: %s", on ? "shown" : "hidden (nothing to show)");
    }
};

Compositor g_compositor;
WindowPresenter g_presenter;
Layer* g_mouse_capture = nullptr;  // the layer that got the button press: it gets the mouse until the release
Layer* g_mouse_over = nullptr;     // the layer under the pointer, for mouse_left
std::atomic<bool> g_reorder{true}; // the front window changed: put the overlay in order now

// The overlay window's messages: the mouse goes to FlameKit's layers, the game's pointer is used, the keys go to the layer that wants them.
LRESULT CALLBACK overlay_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return g_compositor.keys_layer() ? MA_ACTIVATE : MA_NOACTIVATE;
    case WM_SETCURSOR:
        if (g_presenter.interactive) {
            SetCursor(g_game_cursor ? g_game_cursor : LoadCursorA(nullptr, IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_SYSKEYDOWN:  // Alt (Right Alt: the pointer for the pinned windows) and Alt+key: never Windows' window menu
    case WM_SYSKEYUP:
    case WM_SYSCHAR:
        if (msg == WM_SYSKEYDOWN && wp == VK_F4) {  // Alt+F4 over FlameKit: the game's own close, never the overlay's
            if (HWND g = game_window()) PostMessageW(g, WM_CLOSE, 0, 0);
            FK_LOG(fklog::kInfo, "overlay: Alt+F4 passed to the game's window");
        }
        return 0;
    case WM_CLOSE:  // only the game closes the overlay (with itself)
        return 0;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_KEYMENU) return 0;
        break;
    case WM_CHAR:  // (0.15.309) typed text, for the Companion Roster's name box
        if (Layer* l = g_compositor.keys_layer()) l->chr(wp);
        return 0;
    case WM_KEYDOWN:
        if (Layer* l = g_compositor.keys_layer()) {
            FK_LOG(fklog::kDebug, "overlay: key %llu to %s", static_cast<unsigned long long>(wp), l->name());
            l->key(wp);
        }
        return 0;
    case WM_ACTIVATE:
        FK_LOG(fklog::kDebug, "overlay: %s", LOWORD(wp) == WA_INACTIVE ? "lost the front" : "got the front");
        if (LOWORD(wp) == WA_INACTIVE)
            for (Layer* l : g_compositor.layers) l->lost_front();
        return 0;
    case WM_MOUSELEAVE:
        if (g_mouse_over) g_mouse_over->mouse_left();
        g_mouse_over = nullptr;
        return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONDOWN: {
        const int x = static_cast<short>(LOWORD(lp)), y = static_cast<short>(HIWORD(lp));
        Layer* l = g_mouse_capture ? g_mouse_capture : g_compositor.mouse_layer(x, y);
        if (msg == WM_MOUSEMOVE && l != g_mouse_over) {
            if (g_mouse_over) g_mouse_over->mouse_left();
            g_mouse_over = l;
            TRACKMOUSEEVENT t{sizeof(TRACKMOUSEEVENT), TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
        }
        if (!l) return 0;
        if (msg == WM_LBUTTONDOWN) {
            g_mouse_capture = l;
            SetCapture(h);
            FK_LOG(fklog::kDebug, "overlay: click at %d,%d to %s", x, y, l->name());
        }
        l->mouse(msg, x - l->rect.left, y - l->rect.top);
        if (msg == WM_LBUTTONUP && g_mouse_capture) {
            g_mouse_capture = nullptr;
            ReleaseCapture();
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {  // the position comes in screen coordinates
        POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
        ScreenToClient(h, &pt);
        if (Layer* l = g_mouse_capture ? g_mouse_capture : g_compositor.mouse_layer(pt.x, pt.y))
            l->wheel(GET_WHEEL_DELTA_WPARAM(wp), pt.x - l->rect.left, pt.y - l->rect.top);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (g_mouse_capture) {
            g_mouse_capture->mouse(WM_LBUTTONUP, -1, -1);
            g_mouse_capture = nullptr;
        }
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// Windows' front-window event: the overlay is put in order again.
void CALLBACK on_foreground(HWINEVENTHOOK, DWORD, HWND h, LONG, LONG, DWORD, DWORD) {
    g_reorder = true;
    FK_LOG(fklog::kInfo, "windows: front window: %s", window_info(h).c_str());
}

// ---- the watchdog ----
// While a window of the game's process is the front window and the overlay has something to show, the overlay must be
// shown, topmost, above the game's window in Windows' window order, and over the game's client area. Checked 4 times a
// second; every failure is a warning in the log with the window that was in the way, and is repaired at once (and
// checked again). A summary every minute (normal level).
struct Watchdog {
    uint64_t next = 0, summary_at = 0;
    uint64_t checks = 0, failures = 0, repaired = 0;

    static bool above_game(HWND win, HWND game) {  // win comes before game in the window order (top first)
        int steps = 0;
        for (HWND w = GetWindow(win, GW_HWNDNEXT); w && steps < 4096; w = GetWindow(w, GW_HWNDNEXT), ++steps)
            if (w == game) return true;
        return false;
    }

    // What is wrong with the overlay (not shown, below the game's window, not over its client area), or empty.
    std::string problem(HWND win, HWND game, const POINT& origin, int gw, int gh) {
        std::string p;
        if (!IsWindowVisible(win)) p += "not shown; ";
        // (0.15.94) only being below the game's window counts: the overlay is owned by it, topmost or not
        if (!above_game(win, game)) p += (GetWindowLongPtrW(win, GWL_EXSTYLE) & WS_EX_TOPMOST) ? "below the game's window; " : "below the game's window (not topmost); ";
        RECT r{};
        GetWindowRect(win, &r);
        if (r.left != origin.x || r.top != origin.y || r.right - r.left != gw || r.bottom - r.top != gh) {
            char s[160];
            snprintf(s, sizeof s, "at %ld,%ld %ldx%ld instead of %ld,%ld %dx%d; ", r.left, r.top, r.right - r.left, r.bottom - r.top, origin.x,
                     origin.y, gw, gh);
            p += s;
        }
        return p;
    }

    // 4 times a second: checks the overlay and repairs it; a summary line every minute.
    void tick(const Frame& f, bool should_show) {
        if (f.now < next) return;
        next = f.now + 250;
        if (f.now - summary_at >= 60000) {
            if (summary_at) FK_LOG(fklog::kInfo, "watchdog: last minute: %llu checks, %llu failures, %llu repaired", checks, failures, repaired);
            summary_at = f.now;
            checks = failures = repaired = 0;
        }
        if (!should_show || !f.ours_front || !f.game || IsIconic(f.game)) return;
        ++checks;
        const std::string p = problem(g_presenter.win, f.game, f.origin, f.gw, f.gh);
        if (p.empty()) {
            FK_LOG(fklog::kDebug, "watchdog: ok");
            return;
        }
        ++failures;
        POINT mid{f.origin.x + f.gw / 2, f.origin.y + f.gh / 2};
        HWND top = WindowFromPoint(mid);
        FK_LOG(fklog::kWarn, "watchdog: FAILED: overlay %s| front window: %s | top window at the game's centre: %s", p.c_str(),
               window_info(GetForegroundWindow()).c_str(), window_info(top).c_str());
        if (!IsWindowVisible(g_presenter.win)) {
            g_presenter.shown = false;
            g_presenter.show(true);
        }
        g_presenter.order(f.game, true, "watchdog repair");
        // (0.15.112) The hide-and-show-again repair of 0.15.90 is gone: it did not help, and the overlay has belonged to the
        // game's window since 0.15.94 (owned windows stay in front of their owner), which fixed the main screen.
        const std::string again = problem(g_presenter.win, f.game, f.origin, f.gw, f.gh);
        if (again.empty()) {
            ++repaired;
            FK_LOG(fklog::kWarn, "watchdog: repaired");
        } else {
            FK_LOG(fklog::kWarn, "watchdog: STILL FAILING after the repair: %s", again.c_str());
        }
    }
};


// ---- the load screen (2026-11-29, owner 09:24 "a FlameKit branded logo and load screen telling the user what's loading
// up as it goes"; 09:25 "I don't want to make it complicated"; 09:31 the stacked bolt logo with a flickering flame) ----
// While the game loads after it starts: FlameKit's logo in the middle of the black screen (the game's own Enshrouded logo
// in the lower right is left alone), its version and EMF's, and a few lines on what is loading: FlameKit's blocks, their
// icons, the game's data (the bytes it has read) and entering the world. Shown only until the player is in a world (or
// the game sits at its menu: nothing read for a while and no world): once per game start. The art (loadscreen_art.h,
// made by tools/content/loadscreen/export.py): the logo without its flame, and the flame's three layers and glow, which
// are drawn each frame with a gentle sway, stretch and pulse (the same motion as the preview the owner approved).
struct LoadScreenLayer : Layer {
    const char* name() const override { return "load_screen"; }
    // (owner 09:45 "it never showed up at all": while a world is entered the fast travel hide is on, which hid every
    // layer) the load screen is the one layer shown through FlameKit's hides
    bool ignores_hides() const override { return true; }
    bool done = false, art_ok = false, tried = false;
    // (2026-12-03) the fade out when the world comes up: its start, the last picture and where it was
    static constexpr uint64_t kOut = 700;
    uint64_t leaving = 0;
    std::vector<uint32_t> last;
    int last_w = 0, last_h = 0, last_x = 0, last_y = 0;
    uint64_t start = 0, bytes_at = 0, said_at = 0;
    unsigned long long bytes = 0;
    std::vector<uint8_t> art;  // the unpacked art
    // the art at the size of this game window (made again when that changes)
    int sw = 0, sh = 0, fx = 0, fy = 0, fw = 0, fh = 0;
    float scale = 1.0f;
    std::vector<uint32_t> logo;                // premultiplied BGRA, sw x sh
    std::vector<float> layer_px[3], glow_px;   // coverage 0..1, fw x fh
    TextPainter text, minor;  // (not "small": a Windows header defines it)
    std::wstring version;

    static float sample(const std::vector<float>& m, int w, int h, float x, float y) {  // bilinear, 0 outside
        if (x < 0.0f || y < 0.0f || x > static_cast<float>(w - 1) || y > static_cast<float>(h - 1)) return 0.0f;
        const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
        const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
        const float tx = x - static_cast<float>(x0), ty = y - static_cast<float>(y0);
        const float a = m[static_cast<size_t>(y0) * w + x0], b = m[static_cast<size_t>(y0) * w + x1];
        const float c = m[static_cast<size_t>(y1) * w + x0], d = m[static_cast<size_t>(y1) * w + x1];
        return (a * (1 - tx) + b * tx) * (1 - ty) + (c * (1 - tx) + d * tx) * ty;
    }

    bool unpack() {
        tried = true;
        art.resize(kLsRawSize);
        const size_t n = ZSTD_decompress(art.data(), art.size(), kLsArt, sizeof kLsArt);
        art_ok = !ZSTD_isError(n) && n == kLsRawSize;
        FK_LOG(art_ok ? fklog::kInfo : fklog::kError, "load screen: logo %s", art_ok ? "ready" : "could NOT be unpacked: no load screen");
        if (!art_ok) art.clear();
        return art_ok;
    }

    // (2026-12-03 09:06, owner: "Keep the logo the same size, but keep the animated flame nut icon left justified to the
    // "FlameKit" logo text") The art is stacked (the nut over the word); the logo is now put together side by side: the
    // nut (art columns 157-490, rows 0-342, its flame included) on the left, the word (columns 6-645, rows 419-541) to
    // its right, centred on the nut's middle (row 190). kSide* are this side-by-side logo's size, in art pixels.
    static constexpr int kNutX = 157, kNutW = 334, kNutH = 343, kWordX = 6, kWordY = 419, kWordW = 640, kWordH = 123;
    static constexpr int kSideGap = 44, kSideW = kNutW + kSideGap + kWordW, kSideH = kNutH, kWordTop = 190 - kWordH / 2;
    std::vector<uint8_t> side;  // the side-by-side logo, premultiplied BGRA kSideW x kSideH (made once from the art)
    void make_side() {
        side.assign(static_cast<size_t>(kSideW) * kSideH * 4, 0);
        auto copy = [&](int sx, int sy, int w, int h, int dx, int dy) {
            for (int y = 0; y < h; ++y)
                std::memcpy(&side[(static_cast<size_t>(dy + y) * kSideW + dx) * 4], &art[(static_cast<size_t>(sy + y) * kLsW + sx) * 4],
                            static_cast<size_t>(w) * 4);
        };
        copy(kNutX, 0, kNutW, kNutH, 0, 0);
        copy(kWordX, kWordY, kWordW, kWordH, kNutW + kSideGap, kWordTop);
    }

    // The art at scale s: the logo (bilinear, premultiplied) and the flame's layers and glow.
    void make(float s) {
        scale = s;
        if (side.empty()) make_side();
        sw = std::max(1, static_cast<int>(kSideW * s + 0.5f));
        sh = std::max(1, static_cast<int>(kSideH * s + 0.5f));
        logo.assign(static_cast<size_t>(sw) * sh, 0u);
        const uint8_t* src = side.data();
        for (int y = 0; y < sh; ++y)
            for (int x = 0; x < sw; ++x) {
                const float gx = std::min((x + 0.5f) / s - 0.5f, static_cast<float>(kSideW - 1)), gy = std::min((y + 0.5f) / s - 0.5f, static_cast<float>(kSideH - 1));
                const int x0 = std::max(0, static_cast<int>(gx)), y0 = std::max(0, static_cast<int>(gy));
                const int x1 = std::min(x0 + 1, kSideW - 1), y1 = std::min(y0 + 1, kSideH - 1);
                const float tx = std::max(0.0f, gx - x0), ty = std::max(0.0f, gy - y0);
                uint32_t out = 0;
                for (int c = 0; c < 4; ++c) {
                    auto at = [&](int xx, int yy) { return static_cast<float>(src[(static_cast<size_t>(yy) * kSideW + xx) * 4 + c]); };
                    const float v = (at(x0, y0) * (1 - tx) + at(x1, y0) * tx) * (1 - ty) + (at(x0, y1) * (1 - tx) + at(x1, y1) * tx) * ty;
                    out |= static_cast<uint32_t>(std::min(255.0f, v + 0.5f)) << (8 * c);
                }
                logo[static_cast<size_t>(y) * sw + x] = out;
            }
        fx = static_cast<int>((kLsFlameX - kNutX) * s);  // the flame: in the nut, which moved left by kNutX
        fy = static_cast<int>(kLsFlameY * s);
        fw = std::max(1, static_cast<int>(kLsFlameW * s + 0.5f));
        fh = std::max(1, static_cast<int>(kLsFlameH * s + 0.5f));
        const uint8_t* masks = art.data() + static_cast<size_t>(kLsW) * kLsH * 4;
        for (int k = 0; k < 4; ++k) {
            std::vector<float> src_f(static_cast<size_t>(kLsFlameW) * kLsFlameH);
            for (size_t i = 0; i < src_f.size(); ++i) src_f[i] = masks[k * src_f.size() + i] / 255.0f;
            std::vector<float>& dst = k < 3 ? layer_px[k] : glow_px;
            dst.assign(static_cast<size_t>(fw) * fh, 0.0f);
            for (int y = 0; y < fh; ++y)
                for (int x = 0; x < fw; ++x)
                    dst[static_cast<size_t>(y) * fw + x] = sample(src_f, kLsFlameW, kLsFlameH, (x + 0.5f) / s - 0.5f, (y + 0.5f) / s - 0.5f);
        }
        FK_LOG(fklog::kInfo, "load screen: logo at %dx%d (scale %.2f)", sw, sh, s);
    }

    // The flame at time t (0..1, one loop) into the canvas, its region's top left at (x0, y0).
    void draw_flame(int x0, int y0, float t) {
        constexpr float kPi2 = 6.2831853f;
        struct L { float top[3], bot[3], amp, ph; };
        static const L layers[3] = {{{0.86f, 0.24f, 0.05f}, {1.0f, 0.55f, 0.12f}, 1.0f, 0.0f},
                                    {{1.0f, 0.50f, 0.08f}, {1.0f, 0.78f, 0.25f}, 1.3f, 1.7f},
                                    {{1.0f, 0.86f, 0.45f}, {1.0f, 0.97f, 0.82f}, 1.6f, 3.1f}};
        const float top = kLsFlameTop * scale, base = kLsFlameBase * scale, span = base - top;
        float sway[3], stretch[3];
        for (int k = 0; k < 3; ++k) {
            const L& l = layers[k];
            sway[k] = (std::sin(kPi2 * (t + l.ph / kPi2)) * 3.2f + std::sin(kPi2 * (2 * t + l.ph)) * 1.6f) * l.amp * scale;
            stretch[k] = 0.035f * std::sin(kPi2 * (2 * t + l.ph / 3));
        }
        const float core = 0.5f + 0.5f * std::sin(kPi2 * (3 * t + 0.4f));
        const float glow = 0.60f + 0.12f * std::sin(kPi2 * (2 * t + 0.9f));
        for (int y = 0; y < fh; ++y) {
            const float ly = static_cast<float>(fy + y);  // in the scaled logo
            const float h = std::clamp((base - ly) / span, 0.0f, 1.0f), hp = std::pow(h, 1.6f);
            const float tc = std::clamp((ly - top) / span, 0.0f, 1.0f);
            for (int x = 0; x < fw; ++x) {
                const float g = glow_px[static_cast<size_t>(y) * fw + x] * glow;
                float r = 0, gg = 0, b = 0, a = 0;
                for (int k = 0; k < 3; ++k) {
                    const float sy = base - (base - ly) / (1.0f + stretch[k] * h) - static_cast<float>(fy);
                    const float m = sample(layer_px[k], fw, fh, static_cast<float>(x) - sway[k] * hp, sy);
                    if (m <= 0.0f) continue;
                    float c[3];
                    for (int i = 0; i < 3; ++i) c[i] = layers[k].top[i] * (1 - tc) + layers[k].bot[i] * tc;
                    if (k == 2) {
                        static const float warm[3] = {1.0f, 0.80f, 0.35f};
                        for (int i = 0; i < 3; ++i) c[i] = c[i] * (1 - 0.25f * core) + warm[i] * 0.25f * core;
                    }
                    r = r * (1 - m) + c[0] * m;
                    gg = gg * (1 - m) + c[1] * m;
                    b = b * (1 - m) + c[2] * m;
                    a = std::max(a, m);
                }
                if (g > 0.003f) canvas.blend(x0 + x, y0 + y, 255.0f, 115.0f, 25.0f, std::min(1.0f, g));
                if (a > 0.003f) canvas.blend(x0 + x, y0 + y, r * 255.0f, gg * 255.0f, b * 255.0f, std::min(1.0f, a));
            }
        }
    }

    // (owner 09:58 "as soon as the screen goes to the black loading, the logo should come up immediately"; 10:04 more
    // detail on what is loading) The game's own log (enshrouded.log beside the exe) says what its loading screen into a
    // world does: "[play] start creation step LoadingScreenStart" (it starts), "[Session] finished transition from
    // 'Lobby'" (the server took the player), "start creation step GameClientInit" (the world is set up), "pending scene
    // render finished flags: { ... }" (what the renderer still prepares; {} when nothing), "start creation step
    // LoadingScreenDone" (it ends). What the log gained is read about 5 times a second, line by line in order.
    long long log_at = 0;
    uint64_t log_read_at = 0;
    int ev_start = 0, ev_done = 0;  // loading screens started and ended (counted, so none is missed between frames)
    // (2026-12-13, owner 14:25 "the load screen should make sure the password has been accepted before displaying as it
    // causes this situation when a password is rejected, it kicks back to the server screen, but FlameKit still shows the
    // load screen") the number of the loading screen the game took down WITHOUT a world: its log then has "start
    // destruction step LoadingScreenStart" with no LoadingScreenDone before it (a wrong password: "JoinGameFailed_
    // WrongPassword", "Failed to join session."; any other failed join the same). 0: none.
    int ev_failed = 0, ev_done_of = 0;
    bool connected = false, set_up = false, prepared = false, reported = false;
    std::vector<std::string> pending;  // what the renderer still prepares (the game's names)
    void log_line(const std::string& l) {
        if (l.find("start destruction step LoadingScreenStart") != std::string::npos) {
            if (ev_done_of != ev_start) ev_failed = ev_start;  // taken down before it was done: no world came
        } else if (l.find("start creation step LoadingScreenStart") != std::string::npos) {
            ++ev_start;
            connected = set_up = prepared = reported = false;
            pending.clear();
        } else if (l.find("[Session] finished transition from 'Lobby'") != std::string::npos) {
            connected = true;
        } else if (l.find("start creation step GameClientInit") != std::string::npos) {
            connected = set_up = true;
        } else if (const size_t at = l.find("pending scene render finished flags: {"); at != std::string::npos) {
            set_up = reported = true;
            pending.clear();
            const size_t open = l.find('{', at), close = l.find('}', at);
            std::string list = close != std::string::npos ? l.substr(open + 1, close - open - 1) : std::string();
            size_t p = 0;
            while (p < list.size()) {
                size_t q = list.find(',', p);
                if (q == std::string::npos) q = list.size();
                std::string name = list.substr(p, q - p);
                name.erase(0, name.find_first_not_of(' '));
                name.erase(name.find_last_not_of(' ') + 1);
                if (!name.empty()) pending.push_back(name);
                p = q + 1;
            }
            prepared = pending.empty();
        } else if (l.find("start creation step LoadingScreenDone") != std::string::npos) {
            ++ev_done;
            ev_done_of = ev_start;
        }
    }
    void read_log(uint64_t now) {
        if (now - log_read_at < 200) return;
        log_read_at = now;
        FILE* fp = _wfsopen((g_game_dir + L"enshrouded.log").c_str(), L"rb", _SH_DENYNO);
        if (!fp) return;
        _fseeki64(fp, 0, SEEK_END);
        const long long size = _ftelli64(fp);
        if (size < log_at) log_at = 0;  // a new log (the game started again)
        if (size > log_at) {
            const long long from = std::max(log_at, size - 1048576);
            std::string chunk(static_cast<size_t>(size - from), '\0');
            _fseeki64(fp, from, SEEK_SET);
            chunk.resize(fread(chunk.data(), 1, chunk.size(), fp));
            size_t p = 0;
            for (size_t nl; (nl = chunk.find('\n', p)) != std::string::npos; p = nl + 1) log_line(chunk.substr(p, nl - p));
            log_at = from + static_cast<long long>(p);  // whole lines only (the rest next time)
        }
        fclose(fp);
    }
    // (owner 10:08 "make it be a list with a check mark next to it like all the others": the one "Preparing:" line that
    // got shorter moved everything around) What the renderer prepares, one line each, always in this order; a line is
    // ticked once the game no longer lists its names as pending.
    struct Prep {
        const wchar_t* text;
        const char* names[2];
    };
    static constexpr Prep kPrep[] = {{L"Terrain", {"VoxelMeshing", nullptr}},     {L"Buildings", {"BrickTree", nullptr}},
                                     {L"Models", {"ModelLoader", nullptr}},       {L"Water", {"WaterBrickTree", nullptr}},
                                     {L"Lighting", {"WorldSdf", "GpuCache"}},     {L"Weather", {"Weather", nullptr}}};
    // (2026-12-03, owner 08:42 "its not telling me anything new like how many hooks it has into the memory, what features
    // it found in memory and what it enabled") The Lua part's features (ui_features.dat, core/kit.lua), read once a second.
    struct Feat { std::wstring title, state; };
    std::vector<Feat> feats;
    uint64_t feats_at = 0;
    void read_feats(uint64_t now) {
        if (now - feats_at < 1000) return;
        feats_at = now;
        std::vector<uint8_t> raw;
        if (!web_update::read_file(g_flamekit_dir + L"ui_features.dat", raw)) return;
        feats.clear();
        std::string all(raw.begin(), raw.end()), line;
        size_t p = 0;
        while (p < all.size()) {
            size_t nl = all.find('\n', p);
            if (nl == std::string::npos) nl = all.size();
            line = all.substr(p, nl - p);
            p = nl + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const size_t t1 = line.find('\t'), t2 = t1 == std::string::npos ? t1 : line.find('\t', t1 + 1);
            if (t2 == std::string::npos) continue;
            feats.push_back({widen(line.substr(t1 + 1, t2 - t1 - 1)), widen(line.substr(t2 + 1))});
        }
    }

    bool prep_done(const Prep& p) const {
        if (prepared) return true;
        if (!reported) return false;
        for (const std::string& n : pending)
            for (const char* name : p.names)
                if (name && n == name) return false;
        return true;
    }

    void update(const Frame& f) override {
        // (owner 09:41 "it should only show on the load screen going INTO the world not when the game immediately starts
        // up") shown from the game's loading screen into a world (its log line, above; or the world's first step, should
        // the log not say) until the player is in it; again the next time a world is entered
        const bool was = visible;
        const bool world = f.now - g_world_tick.load() < 5000;
        auto begin = [&](const char* why) {
            start = f.now;
            done = false;
            fk_blocks_status(nullptr, nullptr, nullptr, &bytes);
            bytes_at = bytes;  // the world's data is counted from here
            FK_LOG(fklog::kInfo, "load screen: entering a world (%s)", why);
            fk_blocks_world_entering();  // (2026-12-10) the build menu's lists as the game has them while the world loads
        };
        const int starts = ev_start, dones = ev_done;
        read_log(f.now);
        if (ev_start != starts) begin("the game's loading screen started");
        else if (world && !start && !done) begin("the world's first step");
        if (start && !done && ev_failed == ev_start && ev_failed != 0 && !world) {
            // (2026-12-13) the game went back to its menu without a world (a wrong password, a refused join): the load
            // screen goes away at once, ready for the next try; the build menu's pick stays held until a world is loaded
            FK_LOG(fklog::kInfo, "load screen: the game's loading screen was taken down without a world after %.1f s (the join failed): hidden",
                   (f.now - start) / 1000.0);
            ev_failed = 0;
            start = 0;
            leaving = 0;
            last.clear();
        }
        if (start && !done && (ev_done != dones || f.in_world)) {
            done = true;
            // (owner 09:24 "fade that flame kit load screen to black before the main world loads up ... and make sure it
            // can't reappear when the user clicks back") the game shows the world about 20 ms after its last "still
            // preparing" line, too soon to fade before it: the screen goes out over black instead (the last picture fades
            // into black, then the black fades away from the world), kOut ms in all
            if (was && !pixels.empty()) {
                leaving = f.now;
                last = pixels;
                last_w = canvas.w;
                last_h = canvas.h;
                last_x = rect.left;
                last_y = rect.top;
            }
            fk_blocks_status(nullptr, nullptr, nullptr, &bytes);
            FK_LOG(fklog::kInfo, "load screen: done (%s after %.1f s, %llu MB read)", ev_done != dones ? "the game's loading screen ended" : "in the world",
                   (f.now - start) / 1000.0, (bytes - bytes_at) >> 20);
            fk_blocks_world_entered();  // (2026-12-10) the picked building material is taken again
        }
        if (done && !world) {  // the world is over: ready for the next
            done = false;
            start = 0;
            leaving = 0;
        }
        if (leaving && f.now - leaving >= kOut) {  // the fade out is over: nothing of the load screen is kept
            leaving = 0;
            last.clear();
            last.shrink_to_fit();
        }
        // (owner 09:45 "it never showed up at all": the Claude app was the front window, the game on screen beside it) not
        // only while the game is in front: the overlay then sits just above the game's window, under the front window
        visible = start && (!done || leaving) && f.game && !IsIconic(f.game) && f.gw >= 320 && f.gh >= 240 && (art_ok || (!tried && unpack()));
        if (start && !done && f.now - said_at >= 2000) {  // (while a world is entered: what the screen does, every 2 s)
            said_at = f.now;
            FK_LOG(fklog::kInfo, "load screen: %s (game window %s, game in front %d, ours in front %d, %dx%d, travel hide %d, build hide %d)",
                   visible ? "shown" : "NOT shown", f.game ? "yes" : "no", f.game_front ? 1 : 0, f.ours_front ? 1 : 0, f.gw, f.gh,
                   g_travel_hide.load() ? 1 : 0, g_build_hide.load() ? 1 : 0);
        }
        if (!visible) {
            if (was) {
                changed = true;
                std::fill(pixels.begin(), pixels.end(), 0u);  // nothing of it left in the layer's picture either
            }
            return;
        }
        if (leaving) {  // the fade out: over the whole game window
            resize(f.gw, f.gh);
            place(0, 0);
            const float t = static_cast<float>(f.now - leaving);
            const float half = kOut * 0.5f;
            if (t < half) {  // the last picture into black (the black opaque)
                const uint32_t k = static_cast<uint32_t>((1.0f - t / half) * (1.0f - t / half) * 256.0f);
                std::fill(pixels.begin(), pixels.end(), 0xFF000000u);
                for (int y = 0; y < last_h; ++y) {
                    const int py = last_y + y;
                    if (py < 0 || py >= f.gh) continue;
                    for (int x = 0; x < last_w; ++x) {
                        const int px = last_x + x;
                        if (px < 0 || px >= f.gw) continue;
                        const uint32_t v = last[static_cast<size_t>(y) * last_w + x];
                        const uint32_t rb = ((v & 0x00FF00FFu) * k >> 8) & 0x00FF00FFu, g = (((v >> 8) & 0xFFu) * k >> 8) << 8;
                        pixels[static_cast<size_t>(py) * f.gw + px] = 0xFF000000u | rb | g;
                    }
                }
            } else {  // the black away from the world
                const float a = std::clamp(1.0f - (t - half) / half, 0.0f, 1.0f);
                std::fill(pixels.begin(), pixels.end(), static_cast<uint32_t>(a * a * 255.0f) << 24);
            }
            changed = true;
            return;
        }
        // (2026-12-03 09:01, owner on the first two-column screen: "this whole screen needs to get cleaned up and
        // reorganized.. you cannot read anything": the logo took 40% of the height, the right column ran off the bottom,
        // its parts were in a smaller type with notes squeezed after them) Now: a smaller logo; two columns of the same
        // size under their own headings with a line between them; one type size for every line; the parts that are on
        // in a grid of two, the parts that are off each on a line of its own with the reason; everything made smaller
        // together when the window is too low for it.
        // the logo the size it always had (0.40 of the window's height for the stacked art's 548 rows), now side by side
        const float s = std::min(f.gh * 0.40f / kLsH, f.gw * 0.62f / kSideW);
        if (std::fabs(s - scale) > 0.001f || logo.empty()) make(s);

        // what the right column shows
        read_feats(f.now);
        int sig_found = 0, sig_here = 0, fields_found = 0, fields_total = 0;
        sig::counts(&sig_found, &sig_here);
        gl::counts(&fields_found, &fields_total);
        const int hooks = fkhook::count();
        const std::vector<fkstat::Part> parts = fkstat::all();
        std::vector<const fkstat::Part*> on, off;
        for (const fkstat::Part& pt : parts) (pt.on ? on : off).push_back(&pt);
        int feats_on = 0;
        std::wstring feats_off;
        for (const Feat& ft : feats) {
            if (ft.state == L"on") ++feats_on;
            else feats_off += (feats_off.empty() ? L"" : L", ") + ft.title + (ft.state == L"off" ? L"" : L" (" + ft.state + L")");
        }
        const int grid_rows = (static_cast<int>(on.size()) + 1) / 2;
        // rows: heading, 4 counts, (features off), gap, "switched on" heading, the grid, ("off" heading, one per part)
        const float right_rows = 1.6f + 4 + (feats_off.empty() ? 0 : 1) + 0.6f + 1.4f + grid_rows + (off.empty() ? 0 : 1.4f + off.size());
        const float left_rows = 1.6f + 11;
        // the type: 1.9% of the window's height, smaller if the columns would not fit under the logo
        int line_px = std::max(14, static_cast<int>(f.gh * 0.019f));
        const int below = static_cast<int>(f.gh * 0.94f) - static_cast<int>(f.gh * 0.05f) - sh;
        while (line_px > 11 && (line_px * 1.5f) * (std::max(left_rows, right_rows) + 3.7f) > below) --line_px;
        const int small_px = std::max(11, line_px * 4 / 5);
        const int line_h = line_px + line_px / 2;
        const int col_w = std::max(line_px * 20, static_cast<int>(f.gw * 0.29f)), gap = line_px * 3;
        const int cw = std::max(sw, col_w * 2 + gap);
        // (owner 09:10 "a bit more empty space between the logo and the column of text below it") 1.5 lines more
        const int under_logo = line_h + line_h / 2;
        const int ch = sh + small_px * 3 + under_logo + static_cast<int>(line_h * (std::max(left_rows, right_rows) + 0.5f));
        resize(cw, ch);
        place((f.gw - cw) / 2, std::max(0, static_cast<int>(f.gh * 0.05f)));
        std::fill(pixels.begin(), pixels.end(), 0u);
        const int lx = (cw - sw) / 2;
        for (int y = 0; y < sh; ++y) std::memcpy(&pixels[static_cast<size_t>(y) * cw + lx], &logo[static_cast<size_t>(y) * sw], static_cast<size_t>(sw) * 4);
        draw_flame(lx + fx, fy, static_cast<float>((f.now - start) % 1500) / 1500.0f);

        if (version.empty()) {
            version = L"FlameKit " + widen(version_in(g_flamekit_dir + L"mod.json"));
            if (!g_emf_version.empty()) version += L"     EMF " + g_emf_version;
        }
        if (!minor.ready(g_screen, small_px) || !text.ready(g_screen, line_px)) return;
        int y = sh + small_px / 2;
        minor.draw(canvas, (cw - minor.width(version)) / 2, y, version, 165, 170, 180);
        y += small_px * 2 + small_px / 2 + under_logo;
        const int top = y;
        const int left_x = (cw - (col_w * 2 + gap)) / 2, right_x = left_x + col_w + gap;
        const int mark_w = text.width(L"✓  ");
        auto fit = [&](TextPainter& tp, std::wstring t, int room) {  // cut to the room left, with "..."
            if (room <= 0) return std::wstring();
            if (tp.width(t) <= room) return t;
            while (!t.empty() && tp.width(t + L"...") > room) t.pop_back();
            return t + L"...";
        };
        enum Mark { kOk, kWait, kWarn, kOff };
        const int dots = static_cast<int>((f.now / 400) % 4);
        // one line: its mark, its text (white when done, dimmer while waiting, grey when off), cut to `room`
        auto row = [&](int x, int yy, Mark m, const std::wstring& t, int room) {
            switch (m) {
                case kOk: text.draw(canvas, x, yy, L"✓", 255, 170, 60); break;
                case kWait: text.draw(canvas, x, yy, std::wstring(1, L"·••·"[dots]), 255, 140, 40); break;
                case kWarn: text.draw(canvas, x, yy, L"!", 255, 200, 70); break;
                case kOff: text.draw(canvas, x, yy, L"✗", 200, 90, 80); break;
            }
            const int c = m == kOk ? 235 : m == kOff ? 165 : 225;
            text.draw(canvas, x + mark_w, yy, fit(text, t, room - mark_w), c, c, m == kOk ? 238 : c + 5);
        };
        auto heading = [&](int x, int yy, const wchar_t* t) { minor.draw(canvas, x, yy, t, 255, 150, 50); };

        // the left column: the world loading
        int added = 0, total = 0, icons = 0;
        unsigned long long read = 0;
        fk_blocks_status(&added, &total, &icons, &read);
        // (owner 09:10 "the "LOADING THE WORLD" section should be closer to the other column of text") the left column's
        // lines end near the line between the columns: they start at its widest line's width (the longest each line can
        // get, so nothing moves while they change) left of the column's right edge
        int left_w = minor.width(L"LOADING THE WORLD");
        for (const wchar_t* w : {L"World data: 99999 MB loaded", L"FlameKit's blocks: 99 added", L"Adding FlameKit's blocks...",
                                 L"Preparing their icons...", L"Connecting to the server...", L"Setting up the world..."})
            left_w = std::max(left_w, mark_w + text.width(w));
        const int lc = left_x + std::max(0, col_w - left_w);
        heading(lc, y, L"LOADING THE WORLD");
        y += static_cast<int>(line_h * 1.6f);
        wchar_t buf[160];
        // (owner 10:16 "put the "World Data" part at the very top of the list")
        swprintf(buf, 160, L"World data: %llu MB loaded", (read - bytes_at) / (1024ull * 1024ull));
        row(lc, y, kWait, buf, left_x + col_w - lc), y += line_h;
        row(lc, y, added == total ? kOk : kWait,
            added == total ? L"FlameKit's blocks: " + std::to_wstring(added) + L" added" : std::wstring(L"Adding FlameKit's blocks..."), left_x + col_w - lc), y += line_h;
        row(lc, y, icons ? kOk : kWait, icons ? L"Icons ready" : L"Preparing their icons...", left_x + col_w - lc), y += line_h;
        row(lc, y, connected ? kOk : kWait, connected ? L"Connected to the server" : L"Connecting to the server...", left_x + col_w - lc), y += line_h;
        row(lc, y, set_up ? kOk : kWait, set_up ? L"World set up" : L"Setting up the world...", left_x + col_w - lc), y += line_h;
        for (const Prep& p : kPrep) row(lc, y, prep_done(p) ? kOk : kWait, p.text, left_x + col_w - lc), y += line_h;

        // the line between the columns
        const int div_x = left_x + col_w + gap / 2, div_bottom = top + static_cast<int>(line_h * (std::max(left_rows, right_rows) - 0.4f));
        for (int yy = top; yy < div_bottom && yy < ch; ++yy) canvas.blend(div_x, yy, 255.0f, 150.0f, 50.0f, 0.35f);

        // the right column: FlameKit in the game
        y = top;
        heading(right_x, y, L"FLAMEKIT IN THE GAME");
        y += static_cast<int>(line_h * 1.6f);
        swprintf(buf, 160, L"%d hooks into the game", hooks);
        row(right_x, y, hooks > 0 ? kOk : kOff, buf, col_w), y += line_h;
        swprintf(buf, 160, L"%d of %d game data fields found", fields_found, fields_total);
        row(right_x, y, fields_total && fields_found == fields_total ? kOk : kWarn, buf, col_w), y += line_h;
        swprintf(buf, 160, L"%d of %d game code places found", sig_found, sig_here);
        row(right_x, y, sig_here && sig_found == sig_here ? kOk : kWarn, buf, col_w), y += line_h;
        if (feats.empty()) row(right_x, y, kWait, L"Features: starting...", col_w);
        else {
            swprintf(buf, 160, L"%d of %d features on", feats_on, static_cast<int>(feats.size()));
            row(right_x, y, feats_off.empty() ? kOk : kWarn, buf, col_w);
        }
        y += line_h;
        if (!feats_off.empty()) row(right_x + mark_w, y, kOff, L"off: " + feats_off, col_w - mark_w), y += line_h;
        y += static_cast<int>(line_h * 0.6f);
        heading(right_x, y, L"SWITCHED ON");
        y += static_cast<int>(line_h * 1.4f);
        const int cell = col_w / 2;
        for (size_t i = 0; i < on.size(); ++i) {
            const int cx = right_x + static_cast<int>(i % 2) * cell, cy = y + static_cast<int>(i / 2) * line_h;
            row(cx, cy, kOk, widen(on[i]->name), cell - line_px / 2);
        }
        y += grid_rows * line_h;
        if (!off.empty()) {
            y += static_cast<int>(line_h * 0.4f);
            heading(right_x, y, L"OFF");
            y += line_h;
            for (const fkstat::Part* pt : off) {
                row(right_x, y, kOff, widen(pt->name) + (pt->note.empty() ? L"" : L": " + widen(pt->note)), col_w);
                y += line_h;
            }
        }
        // (owner 10:09 "a short fade in from black") the whole screen comes up over 0.6 s (premultiplied: every channel)
        const float fade = std::clamp(static_cast<float>(f.now - start) / 600.0f, 0.0f, 1.0f);
        if (fade < 1.0f) {
            const uint32_t k = static_cast<uint32_t>(fade * fade * 256.0f);
            for (uint32_t& px : pixels) {
                const uint32_t rb = ((px & 0x00FF00FFu) * k >> 8) & 0x00FF00FFu, ga = (((px >> 8) & 0x00FF00FFu) * k) & 0xFF00FF00u;
                px = rb | ga;
            }
        }
        changed = true;
    }
};

// ---- the UI thread ----
void ui_thread_body() {
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    g_screen = GetDC(nullptr);
    g_presenter.mem = CreateCompatibleDC(g_screen);
    WNDCLASSW wc{};
    wc.lpfnWndProc = overlay_proc;
    wc.hInstance = inst;
    wc.lpszClassName = L"FlameKitOverlay";
    if (!RegisterClassW(&wc)) {
        FK_LOG(fklog::kError, "overlay: RegisterClass failed (error %lu): FlameKit shows nothing", GetLastError());
        return;
    }
    g_overlay = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName,
                                L"FlameKit", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, inst, nullptr);
    if (!g_overlay) {
        FK_LOG(fklog::kError, "overlay: CreateWindow failed (error %lu): FlameKit shows nothing", GetLastError());
        return;
    }
    g_presenter.win = g_overlay;
    const HWINEVENTHOOK hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, on_foreground, 0, 0, WINEVENT_OUTOFCONTEXT);
    FK_LOG(hook ? fklog::kInfo : fklog::kError, "overlay: window %p created; front window notifications %s", static_cast<void*>(g_overlay),
           hook ? "on" : "FAILED (the order is still checked every 0.5 s)");

    MinimapLayer minimap;
    HudLayer hud;
    WindowLayer window;
    BackdropLayer backdrop;
    PartyLayer party;
    MessagesLayer messages;
    NoticeLayer notices;
    ExperimentalLayer experimental;
    experimental.window = &window;
    ExperimentalLayer roster("companion_roster", L"Companion Roster", L"ui_roster.dat", "ros", L"ui_roster_toggle.request");
    roster.window = &window;
    // (0.15.539, owner 2026-11-24 07:16 "We need to move a lot of this out to its own window so its easier to create and
    // manage nodes as I'm moving around the map") the Spawn Nodes window: rows from features/spawn_nodes.lua
    // F.window_rows in ui_nodes.dat, clicks "nod ...", shown and hidden by ui_nodes_toggle.request (its button in the
    // Spawn Nodes tab); at the left, out of the way of the middle of the screen.
    ExperimentalLayer nodes_win("spawn_nodes_window", L"Spawn Nodes", L"ui_nodes.dat", "nod", L"ui_nodes_toggle.request");
    nodes_win.window = &window;
    nodes_win.def_center = false;
    nodes_win.def_x_pt = 120;
    nodes_win.def_y_pt = 1500;
    nodes_win.default_h = 560;
    // (0.15.659, owner 2026-12-11 13:00 the Juke Box: "Interactive with an E menu?") the Juke Box menu: features/jukebox.lua
    // F.window_rows through native_ui's menu_lines into ui_jukebox.dat, uses "jbx ...", opened by ui_jukebox_toggle.request
    // (the game's E on a Juke Box); 0.15.661 drawn in the game's style (GameMenuLayer). Its music: fk_audio.cpp.
    GameMenuLayer jukebox_win(L"ui_jukebox.dat", "jbx", L"ui_jukebox_toggle.request");  // (0.15.661: in the game's style)
    jukebox_win.window = &window;
    fk_audio::start(g_flamekit_dir);
    BoardLayer board;
    LoadScreenLayer load_screen;  // (2026-11-29) the game's first loading screen
    UpdateDialog update_dialog;
    ChangeLogDialog change_log;
    g_act = [&window](const std::string& what, const std::string& arg) { window.act(what, arg); };
    WorldMarkLayer world_marks;  // (2026-12-04) FlameKit's own markers over the 3D view, under all of FlameKit's windows
    g_compositor.layers = {&load_screen, &world_marks, &hud, &backdrop, &minimap, &party, &messages, &notices, &experimental, &board, &window, &roster, &nodes_win, &jukebox_win, &change_log, &update_dialog};  // bottom first (the minimap and the pinned windows over the backdrop: they take the mouse)
    Watchdog watchdog;
    HWND game = nullptr;
    uint64_t looked = 0, ordered = 0, stats_at = 0;
    bool said_game = false, keys_had = false, f12_was = false;
    POINT pointer_at{-1, -1};  // where the pointer was when it was last put away (game window coordinates; -1: never)
    int restore_rounds = 0;    // rounds left to put the pointer back there
    uint64_t frames = 0, frame_us = 0, frame_max_us = 0;
    std::string slow_parts;  // (0.15.589) the slowest round's parts over 2 ms

    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        LARGE_INTEGER t0, t1, freq;
        QueryPerformanceCounter(&t0);
        Frame f;
        f.now = GetTickCount64();
        if ((!game || !IsWindow(game)) && f.now - looked > 1000) {
            looked = f.now;
            game = game_window();
            if (game) {
                RECT r{};
                GetClientRect(game, &r);
                const LONG_PTR style = GetWindowLongPtrW(game, GWL_STYLE), ex = GetWindowLongPtrW(game, GWL_EXSTYLE);
                FK_LOG(fklog::kInfo, "overlay: game window: %s, %ldx%ld, style %08llx ex %08llx (%s)", window_info(game).c_str(), r.right, r.bottom,
                       static_cast<unsigned long long>(style), static_cast<unsigned long long>(ex),
                       (style & WS_CAPTION) ? "a window with a frame" : "borderless");
                said_game = true;
            } else if (!said_game) {
                FK_LOG(fklog::kDebug, "overlay: no game window yet");
            }
        }
        f.game = game;
        if (game) {
            RECT client{};
            GetClientRect(game, &client);
            ClientToScreen(game, &f.origin);
            f.gw = client.right;
            f.gh = client.bottom;
        }
        const HWND front = GetForegroundWindow();
        DWORD front_pid = 0;
        GetWindowThreadProcessId(front, &front_pid);
        f.game_front = game && front == game;
        f.ours_front = front_pid == GetCurrentProcessId();
        f.in_world = f.now - g_seen.load() < 1500;

        // Ctrl+Shift+F12, while the game's process is in front: the next debug level
        const bool f12 = f.ours_front && (GetAsyncKeyState(VK_F12) & 0x8000) && (GetAsyncKeyState(VK_CONTROL) & 0x8000) &&
                         (GetAsyncKeyState(VK_SHIFT) & 0x8000);
        if (f12 && !f12_was) fklog::set_mode((fklog::g_mode.load() + 1) % 3);
        f12_was = f12;

        // The pointer key (setting pointer_key: Right Alt, Right Ctrl or Caps Lock) held while the game's process is in
        // front: the pointer is out for the pinned windows
        const Settings ps = settings();
        const int pointer_vk = ps.pointer_vk;
        const bool key_now = f.ours_front && f.in_world && (GetAsyncKeyState(pointer_vk) & 0x8000) != 0;
        // (0.15.79, owner) pointer_toggle: a press switches the pointer on, the next press or Esc switches it off; it also
        // goes off when the world ends or another program takes the front. Without it: out while the key is held.
        bool hold = key_now;
        {
            // (0.15.80) the press is taken from the key alone: when the pointer goes away the game takes the front back, and
            // for a moment no window of ours is in front, which looked like a new press and switched it on again (59 ms
            // later in the owner's log). A press counts only when the key went down, while ours is in front, and at
            // least 250 ms after the last switch.
            static bool key_was = false, esc_was = false, toggled = false;
            static uint64_t switched_at = 0;
            const bool raw = (GetAsyncKeyState(pointer_vk) & 0x8000) != 0;
            if (ps.pointer_toggle) {
                if (raw && !key_was && f.ours_front && f.in_world && f.now - switched_at >= 250) {
                    switched_at = f.now;
                    toggled = !toggled;
                    FK_LOG(fklog::kInfo, "pointer: switched %s with its key", toggled ? "on" : "off");
                }
                const bool esc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
                if (esc && !esc_was && toggled) {
                    switched_at = f.now;
                    toggled = false;
                    FK_LOG(fklog::kInfo, "pointer: switched off with Esc");
                }
                esc_was = esc;
                if (!f.in_world || (!f.ours_front && f.now - switched_at >= 250)) toggled = false;  // (not in the moment the front changes)
                hold = toggled;
            } else {
                toggled = false;
            }
            key_was = raw;
        }
        if (hold != g_pointer_hold) {
            g_pointer_hold = hold;
            FK_LOG(fklog::kInfo, "pointer: the pointer key (vk %02x) %s", pointer_vk, hold ? "held: the pinned windows take the mouse" : "let go");
        }
        // The pointer comes back where it was the last time the pointer was out (Right Alt or FlameKit's window), so it
        // does not jump around; the first time, in the middle of the game window. It is put there at once and on the
        // next 4 rounds (60 ms), because the game may still move it while it lets go of the mouse.
        {
            g_ui_modal = window.open || update_dialog.open || change_log.open;  // the one list (see g_ui_modal)
            const bool mode = hold || g_ui_modal;
            if (mode && !g_pointer_mode) {
                restore_rounds = 5;
            } else if (!mode && g_pointer_mode) {
                POINT p{};
                if (GetCursorPos(&p) && f.gw > 0) {
                    pointer_at = {p.x - f.origin.x, p.y - f.origin.y};
                    FK_LOG(fklog::kDebug, "pointer: left at %ld,%ld in the game window", pointer_at.x, pointer_at.y);
                }
            }
            g_pointer_mode = mode;
            if (restore_rounds > 0 && g_pointer_mode && f.gw > 0 && f.gh > 0) {
                --restore_rounds;
                const LONG x = pointer_at.x >= 0 ? std::clamp<LONG>(pointer_at.x, 0, f.gw - 1) : f.gw / 2;
                const LONG y = pointer_at.y >= 0 ? std::clamp<LONG>(pointer_at.y, 0, f.gh - 1) : f.gh / 2;
                SetCursorPos(f.origin.x + x, f.origin.y + y);
                if (restore_rounds == 4) FK_LOG(fklog::kDebug, "pointer: put back at %ld,%ld in the game window", x, y);
            } else if (!g_pointer_mode) {
                restore_rounds = 0;
            }
        }

        // One of the game's menus is open (bag, map, skills, ...): the game's own window is in front and shows the
        // pointer (a pointer "showing" without a picture is hidden: the game hides it that way too). FlameKit's own
        // pointer is not a menu: then FlameKit's overlay is in front.
        // (0.15.107, owner) While another program is in front, the last state is kept: a click outside the game while a
        // menu was open made FlameKit's windows appear over the game's menu (the menu check only works with the game in
        // front).
        static bool menu_was = false;
        // (0.15.110, owner) The game's chat is not a menu: Enter opens it and shows the game's pointer, which looked like a
        // menu and hid FlameKit's windows. Enter pressed in the game with no menu open starts "chat"; the next Enter (sent)
        // or Esc ends it, and so does the pointer going away. While it lasts the pointer does not count as a menu.
        static bool chat_open = false, enter_was = false, esc_was_chat = false;
        static uint64_t chat_at = 0;  // when Enter opened it
        {
            const bool enter = (GetAsyncKeyState(VK_RETURN) & 0x8000) != 0, esc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
            if (f.game_front && f.in_world && !g_pointer_mode) {
                if (enter && !enter_was) {
                    if (chat_open) {
                        chat_open = false;
                        FK_LOG(fklog::kDebug, "chat: closed (Enter)");
                    } else if (!menu_was) {
                        chat_open = true;
                        chat_at = f.now;
                        FK_LOG(fklog::kDebug, "chat: opened (Enter): the game's pointer is not a menu now");
                    }
                }
                if (esc && !esc_was_chat && chat_open) {
                    chat_open = false;
                    FK_LOG(fklog::kDebug, "chat: closed (Esc)");
                }
            }
            if (!f.in_world) chat_open = false;
            enter_was = enter;
            esc_was_chat = esc;
        }
        if (f.game_front && !g_pointer_mode) {
            CURSORINFO ci{};
            ci.cbSize = sizeof(ci);
            const bool pointer = GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) != 0 && ci.hCursor != nullptr;
            static uint64_t pointer_gone_at = 0;
            static bool chat_pointer_seen = false;
            if (!chat_open) chat_pointer_seen = false;
            else if (pointer) chat_pointer_seen = true;
            if (chat_open && !chat_pointer_seen && f.now - chat_at > 1000) {
                // (0.15.112) Enter opened no chat (the game's pointer never came within a second): not chat after all,
                // so a menu opened next hides FlameKit's windows again
                chat_open = false;
                FK_LOG(fklog::kDebug, "chat: none after Enter (no pointer within a second)");
            } else if (chat_open && chat_pointer_seen && !pointer) {  // the chat closed some other way (the pointer gone for 0.5 s)
                if (!pointer_gone_at) pointer_gone_at = f.now;
                else if (f.now - pointer_gone_at > 500) {
                    chat_open = false;
                    FK_LOG(fklog::kDebug, "chat: closed (the game's pointer went away)");
                }
            } else {
                pointer_gone_at = 0;
            }
            f.in_menu = pointer && !chat_open;
            menu_was = f.in_menu;
        } else if (!f.ours_front) {
            f.in_menu = menu_was;
        } else if (g_pointer_mode) {
            menu_was = false;  // FlameKit's own pointer: not a game menu
        }

        // (0.15.589, owner 15:48 "track it down": one round of ~95 ms every 10 s) each part of the round timed; the slowest
        // round's parts go into the 10 s line
        static const double per_us = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return static_cast<double>(q.QuadPart) / 1e6; }();
        auto qpc_us = [] {
            LARGE_INTEGER q;
            QueryPerformanceCounter(&q);
            return static_cast<uint64_t>(static_cast<double>(q.QuadPart) / per_us);
        };
        struct Part { const char* name; uint64_t us; };
        Part parts[24];
        int part_n = 0;
        uint64_t mark_us = static_cast<uint64_t>(static_cast<double>(t0.QuadPart) / per_us);  // from the round's start
        auto part = [&](const char* name) {
            const uint64_t n = qpc_us();
            if (part_n < 24) parts[part_n++] = {name, n - mark_us};
            mark_us = n;
        };
        part("window, keys and pointer");
        if (f.game_front) look_for_game_cursor();  // the game's pointer, while the game shows it in its menus
        part("the game's pointer");
        for (Layer* l : g_compositor.layers) {
            l->update(f);
            part(l->name());
        }

        // the keyboard and the mouse: to the overlay while a layer takes them
        Layer* keys = g_compositor.keys_layer();
        g_presenter.set_interactive(g_compositor.any_mouse(), keys != nullptr);
        if (keys && !keys_had) {
            g_presenter.show(true);
            g_presenter.order(game, true, "a layer takes the keyboard");
            SetForegroundWindow(g_overlay);
            SetFocus(g_overlay);
            FK_LOG(fklog::kInfo, "overlay: took the front for %s: %s", keys->name(), GetForegroundWindow() == g_overlay ? "ok" : "REFUSED by Windows");
        } else if (!keys && keys_had) {
            if (game && IsWindow(game)) SetForegroundWindow(game);
            FK_LOG(fklog::kInfo, "overlay: gave the front back to the game");
        }
        keys_had = keys != nullptr;

        const bool should_show = game && f.gw > 0 && f.gh > 0 && !IsIconic(game) && g_compositor.any_visible();
        if (should_show) {
            const bool fresh = g_presenter.resize(f.gw, f.gh);
            if (g_presenter.bits) {
                const bool all = fresh || !g_presenter.shown;  // after being hidden the surface is out of date: all of it again
                part("mouse and keyboard");
                const RECT dirty = g_compositor.compose(g_presenter.bits, g_presenter.w, g_presenter.h, all);
                part("compose");
                const bool moved = f.origin.x != g_presenter.at.x || f.origin.y != g_presenter.at.y;
                if (!IsRectEmpty(&dirty) || moved || all) g_presenter.present(f.origin, dirty, all);
                part("present");
            }
            if (!g_presenter.shown) {
                g_presenter.show(true);
                g_reorder = true;
            }
        } else {
            g_compositor.compose(g_presenter.bits ? g_presenter.bits : nullptr, 0, 0, false);  // keeps the layers' "was" in step
            // (2026-12-03, owner 09:24: "when I click back to that window, I briefly see the flame kit load screen reappear
            // for a split second") Hidden, the overlay window kept its last picture (the load screen when it ended while
            // the game was not in front: 09:15:20 hidden, 09:15:40 shown again) and Windows showed it for a moment when
            // the window came back. Before it is hidden it now gets an empty picture.
            if (g_presenter.shown && g_presenter.bits) {
                std::fill(g_presenter.bits, g_presenter.bits + static_cast<size_t>(g_presenter.w) * g_presenter.h, 0u);
                g_presenter.present(f.origin, RECT{}, true);
            }
            g_presenter.show(false);
        }
        part("show or hide");
        if (g_presenter.shown) {
            const bool reorder = g_reorder.exchange(false);
            if (reorder || f.now - ordered > 500) {
                ordered = f.now;
                g_presenter.order(game, f.ours_front, reorder ? "front window" : "regular check", reorder);
            }
        }
        part("window order");
        watchdog.tick(f, should_show);
        part("watchdog");

        QueryPerformanceCounter(&t1);
        QueryPerformanceFrequency(&freq);
        const uint64_t us = static_cast<uint64_t>((t1.QuadPart - t0.QuadPart) * 1000000 / freq.QuadPart);
        ++frames;
        frame_us += us;
        if (us > frame_max_us) {  // the slowest round: its slow parts
            slow_parts.clear();
            for (int i = 0; i < part_n; ++i)
                if (parts[i].us >= 2000) {
                    char b[96];
                    std::snprintf(b, sizeof b, "%s%s %.1f ms", slow_parts.empty() ? "" : ", ", parts[i].name, parts[i].us / 1000.0);
                    slow_parts += b;
                }
        }
        frame_max_us = std::max(frame_max_us, us);
        if (f.now - stats_at >= 10000) {
            if (stats_at)
                FK_LOG(fklog::kDebug, "overlay: %llu rounds in %.1f s, %.2f ms each on average, %.2f ms the longest; front %s; shown %d, topmost %d, "
                       "takes mouse %d; the longest's slow parts: %s", frames, (f.now - stats_at) / 1000.0, frames ? frame_us / 1000.0 / frames : 0.0,
                       frame_max_us / 1000.0, f.game_front ? "the game" : f.ours_front ? "FlameKit" : "another program", g_presenter.shown,
                       g_presenter.topmost, g_presenter.interactive, slow_parts.empty() ? "none over 2 ms" : slow_parts.c_str());
            stats_at = f.now;
            frames = frame_us = frame_max_us = 0;
        }
        Sleep(g_world_marks_shown.load() ? 4 : 15);  // (0.15.588) markers over the 3D view: more pictures a second
    }
}
void ui_thread() { fklog::guarded("ui", ui_thread_body); }


// ---- the monitor: what goes on around FlameKit, into FlameKit's log ----
// Once at the start: this DLL's build, the versions, Windows, the computer, the screens. Then: the debug level from
// debug.txt every 2 s; EMF's log (emf\emf_core.log, which also has the Lua part's lines: "[flamekit] ...") copied in
// line by line every second; the game process's memory, handles and CPU every minute (every 10 s at full).
std::string read_text(const std::wstring& path, size_t max = 4096) {
    std::string out;
    if (FILE* fp = _wfsopen(path.c_str(), L"rb", _SH_DENYNO)) {
        out.resize(max);
        out.resize(fread(out.data(), 1, max, fp));
        fclose(fp);
    }
    return out;
}

// The version in a mod.json, or "?".
std::string version_in(const std::wstring& mod_json) {
    const std::string text = read_text(mod_json, 16384);
    const size_t at = text.find("\"version\"");
    if (at == std::string::npos) return "?";
    const size_t q1 = text.find('"', text.find(':', at) + 1), q2 = q1 == std::string::npos ? q1 : text.find('"', q1 + 1);
    return q2 == std::string::npos ? "?" : text.substr(q1 + 1, q2 - q1 - 1);
}

// EnumDisplayMonitors callback: logs one screen.
BOOL CALLBACK log_monitor(HMONITOR m, HDC, LPRECT, LPARAM) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(m, &mi))
        FK_LOG(fklog::kInfo, "system: screen %ls: %ldx%ld at %ld,%ld%s", mi.szDevice, mi.rcMonitor.right - mi.rcMonitor.left,
               mi.rcMonitor.bottom - mi.rcMonitor.top, mi.rcMonitor.left, mi.rcMonitor.top, (mi.dwFlags & MONITORINFOF_PRIMARY) ? " (main)" : "");
    return TRUE;
}

// The start lines of the log: versions, build, debug level, update channel, Windows, screens.
void log_start_info() {
    FK_LOG(fklog::kInfo, "start: FlameKit Native %s (FlameKit Lua part %s), built %s %s with MSVC %d; debug level %s; update channel %s",
           version_in(g_game_dir + L"emf\\mods\\flamekit_native\\mod.json").c_str(), version_in(g_flamekit_dir + L"mod.json").c_str(), __DATE__,
           __TIME__, _MSC_FULL_VER, fklog::mode_name(fklog::g_mode.load()),
           read_text(g_flamekit_dir + L"update_channel.txt", 16).rfind("test", 0) == 0 ? "test (dist-test)" : "players (dist)");
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW os{};
    os.dwOSVersionInfoSize = sizeof(os);
    if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"))) fn(&os);
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    GlobalMemoryStatusEx(&mem);
    FK_LOG(fklog::kInfo, "system: Windows %lu.%lu build %lu, %lu processors, %.1f GB memory (%.1f GB free), screen DPI %d",
           os.dwMajorVersion, os.dwMinorVersion, os.dwBuildNumber, si.dwNumberOfProcessors, mem.ullTotalPhys / 1073741824.0,
           mem.ullAvailPhys / 1073741824.0, GetDeviceCaps(g_screen ? g_screen : GetDC(nullptr), LOGPIXELSX));
    EnumDisplayMonitors(nullptr, nullptr, log_monitor, 0);
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    WIN32_FILE_ATTRIBUTE_DATA info{};
    GetFileAttributesExW(exe, GetFileExInfoStandard, &info);
    SYSTEMTIME t{};
    FileTimeToSystemTime(&info.ftLastWriteTime, &t);
    FK_LOG(fklog::kInfo, "system: game program %ls, %llu bytes, changed %04u-%02u-%02u", exe,
           (static_cast<unsigned long long>(info.nFileSizeHigh) << 32) | info.nFileSizeLow, t.wYear, t.wMonth, t.wDay);
}

// The monitor thread: the debug level, EMF's log copied into FlameKit's, and resource use, all the time.
void monitor_body() {
    log_start_info();
    const std::wstring emf_log = g_game_dir + L"emf\\emf_core.log";
    uint64_t emf_pos = 0, next_mode = 0, next_tail = 0, next_stats = 0, cpu_was = 0, cpu_at = 0;
    std::string partial;
    for (;;) {
        const uint64_t now = GetTickCount64();
        if (now >= next_mode) {
            next_mode = now + 2000;
            fklog::read_mode();
        }
        if (now >= next_tail) {  // EMF's log, the new lines
            next_tail = now + 1000;
            HANDLE h = CreateFileW(emf_log.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                LARGE_INTEGER size{};
                GetFileSizeEx(h, &size);
                if (static_cast<uint64_t>(size.QuadPart) < emf_pos) {  // a new file: from its start
                    emf_pos = 0;
                    partial.clear();
                }
                if (static_cast<uint64_t>(size.QuadPart) > emf_pos) {
                    LARGE_INTEGER at{};
                    at.QuadPart = static_cast<LONGLONG>(emf_pos);
                    SetFilePointerEx(h, at, nullptr, FILE_BEGIN);
                    std::string chunk(static_cast<size_t>(std::min<uint64_t>(size.QuadPart - emf_pos, 1 << 20)), '\0');
                    DWORD got = 0;
                    ReadFile(h, chunk.data(), static_cast<DWORD>(chunk.size()), &got, nullptr);
                    chunk.resize(got);
                    emf_pos += got;
                    partial += chunk;
                    size_t start = 0;
                    for (size_t nl; (nl = partial.find('\n', start)) != std::string::npos; start = nl + 1) {
                        std::string line = partial.substr(start, nl - start);
                        while (!line.empty() && line.back() == '\r') line.pop_back();
                        if (line.empty()) continue;
                        const bool lua = line.find("[flamekit]") != std::string::npos;
                        const bool bad = line.find("error") != std::string::npos || line.find("ERROR") != std::string::npos ||
                                         line.find(" failed") != std::string::npos || line.find("FAILED") != std::string::npos;
                        FK_LOG(bad ? fklog::kWarn : fklog::kInfo, "%s %s", lua ? "lua|" : "emf|", line.c_str());
                    }
                    partial.erase(0, start);
                }
                CloseHandle(h);
            }
        }
        if (now >= next_stats) {  // the game process: memory, handles, CPU
            next_stats = now + (fklog::g_mode.load() == fklog::kFull ? 10000 : 60000);
            PROCESS_MEMORY_COUNTERS_EX pm{};
            pm.cb = sizeof(pm);
            GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof(pm));
            DWORD handles = 0;
            GetProcessHandleCount(GetCurrentProcess(), &handles);
            FILETIME c, e, k, u;
            GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
            const uint64_t cpu = ((static_cast<uint64_t>(k.dwHighDateTime) << 32 | k.dwLowDateTime) + (static_cast<uint64_t>(u.dwHighDateTime) << 32 | u.dwLowDateTime)) / 10000;  // ms
            SYSTEM_INFO si{};
            GetNativeSystemInfo(&si);
            const double load = cpu_at && now > cpu_at ? 100.0 * (cpu - cpu_was) / (now - cpu_at) / si.dwNumberOfProcessors : 0.0;
            FK_LOG(fklog::kInfo, "process: memory %.0f MB in use (%.0f MB private), %lu handles, %lu GDI and %lu USER objects, CPU %.1f%% of the computer",
                   pm.WorkingSetSize / 1048576.0, pm.PrivateUsage / 1048576.0, handles, GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS),
                   GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS), load);
            cpu_was = cpu;
            cpu_at = now;
        }
        Sleep(500);
    }
}
void monitor_thread() { fklog::guarded("monitor", monitor_body); }

// The updater thread (web_update.hpp).
void updater_body() {
    web_update::Updater updater;
    updater.mods = g_game_dir + L"emf\\mods\\";
    updater.log = [](int level, const char* text) {
        FK_LOG(level == 2 ? fklog::kWarn : level == 1 ? fklog::kDebug : fklog::kInfo, "%s", text);
    };
    updater.emf_wanted = [] { return settings().emf_update; };  // (0.15.455) the About tab's "Keep EMF updated"
    updater.run();
}
void updater_thread() { fklog::guarded("updater", updater_body); }
}  // namespace

bool fk_companions_load();  // companions_server.cpp (0.15.364): the companion system's server part
bool fk_loot_news_load();   // loot_news.cpp (0.15.399): new loose items and containers to the Lua part, as events
bool fk_build_anywhere_load(bool dedicated);  // build_anywhere.cpp (0.15.413): the build hammer's altar check (test)
bool fk_custom_blocks_load(bool dedicated);   // custom_blocks.cpp (0.15.563): FlameKit's block items, in memory
bool fk_cube_template_load();  // fk_cube_template.cpp (0.15.697): FlameKit's own flying cube template, in the world's templates
const EmfApi* fk_core_own_api(const EmfApi* api);  // core_shadow.cpp (2026-12-02): FlameKit's own copy of EMF's table
void fk_core_shadow_load();                         // core_shadow.cpp: phase 1 of replacing EMF, shadow mode
bool fk_lua_host_load(const std::wstring& flamekit_dir);  // core_lua.cpp (2026-12-02): FlameKit's own Lua host, "on lua_host"

// (0.15.364, owner 2026-11-20 17:39 "lets get everything folded into one DLL") this DLL now also runs on a dedicated
// server (mod.json side "both"). There only the companion part runs: no window, no updater (a server's FlameKit is
// put there by its admin; the updater would replace the server's files with a player's version), no settings.
bool dedicated_server_process() {
    wchar_t exe[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring name(exe, n);
    name = name.substr(name.find_last_of(L"\\/") + 1);
    return _wcsicmp(name.c_str(), L"enshrouded_server.exe") == 0;
}

extern "C" __declspec(dllexport) bool emf_mod_load(const EmfApi* api) {
    g_game_dir = game_dir_of_process();
    g_flamekit_dir = g_game_dir + L"emf\\mods\\flamekit\\";
    // FlameKit's own log (fk_log.hpp): first, so everything after is in it. (2026-12-03) A dedicated server keeps 30.
    fklog::open(g_flamekit_dir, dedicated_server_process() ? fklog::Log::kKeepServer : fklog::Log::kKeep);
    if (dedicated_server_process()) {
        if (!emf::init(fk_core_own_api(api))) return false;
    fk_core_shadow_load();
        fk_lua_host_load(g_flamekit_dir);  // (2026-12-02) off unless "on lua_host" in fk_switches.txt
        // (2026-12-01) each can be switched off in fk_switches.txt (fk_switch.hpp)
        const bool ok = !fksw::off("companions") && fk_companions_load();
        const bool news = !fksw::off("loot_news") && fk_loot_news_load();
        if (!fksw::off("build_anywhere")) fk_build_anywhere_load(true);  // (0.15.413) the server's cursor check
        fk_custom_blocks_load(true);   // (0.15.563) the block items, before the world loads
        if (!fksw::off("cube_template")) fk_cube_template_load();  // (0.15.697) FlameKit's flying cube
        FK_LOG(news ? fklog::kInfo : fklog::kWarn, "start: loot news %s", news ? "on" : "NOT on");
        FK_LOG(ok ? fklog::kInfo : fklog::kWarn, "start: on a dedicated server: only the companion part runs (%s)", ok ? "loaded" : "NOT loaded");
        EMF_LOG(kMod, "on a dedicated server: only the companion part runs (%s)", ok ? "loaded" : "NOT loaded");
        // (2026-12-03, owner 08:53 "where are the log files for flame kit stored server side? I dont see it anyplace")
        // The server's FlameKit log (emf\mods\flamekit\logs\flamekit_<start>.log) had only the few lines FlameKit
        // writes there itself; everything else went to emf_core.log, which EMF starts anew at every server start. The
        // monitor thread (as in a player's game) copies EMF's log into it and adds the start lines and the process's
        // memory and CPU every minute: one full log per server start, the last 30 kept.
        std::thread(monitor_thread).detach();
        return true;
    }
    // (0.15.455) the EMF this game runs, for the About tab: read before any thread of this DLL starts. (0.15.458, owner
    // 19:22 "when the game mod loads up, it needs to add a message to the "Chat" tab displaying the current running EMF
    // version") also written to emf\mods\flamekit\emf_version.txt, which the Lua part reads once (core/kit.lua)
    {
        const std::string v = emf_update::version_string(g_game_dir + L"emf\\emf_core.dll", L"FileVersion");
        g_emf_version = widen(v);
        web_update::write_file(g_flamekit_dir + L"emf_version.txt", std::vector<uint8_t>(v.begin(), v.end()));
    }
    // a new version's Lua part, held since the last session: in place now, so the Lua part and this DLL switch together
    const bool installed = web_update::install_pending(g_game_dir + L"emf\\mods\\", [](const char* text) {
        FK_LOG(std::strstr(text, "failed") || std::strstr(text, "does not match") ? fklog::kWarn : fklog::kInfo, "%s", text);
    });
    if (installed) {
        // EMF read FlameKit's mod.json (its settings) before this DLL loaded, so settings a new version adds would not
        // exist until the next start (0.15.60: a new setting read as off). A few seconds later mod.json gets a new
        // modification time, unchanged; EMF's file watcher then reads it again and reloads the Lua part.
        std::thread([] {
            Sleep(8000);
            const std::wstring json = g_flamekit_dir + L"mod.json";
            const HANDLE h = CreateFileW(json.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
            bool done = false;
            if (h != INVALID_HANDLE_VALUE) {
                FILETIME now;
                GetSystemTimeAsFileTime(&now);
                done = SetFileTime(h, nullptr, nullptr, &now) != 0;
                CloseHandle(h);
            }
            FK_LOG(done ? fklog::kInfo : fklog::kWarn, "update: flamekit\\mod.json %s, so EMF reads the new version's settings now",
                   done ? "touched" : "could NOT be touched");
        }).detach();
    }
    if (!emf::init(fk_core_own_api(api))) return false;
    fk_core_shadow_load();
    if (!emf::has_v13()) {
        EMF_LOG(kMod, "needs EMF API v13 or newer");
        FK_LOG(fklog::kError, "start: needs EMF API v13 or newer: FlameKit Native does not run");
        return false;
    }
    {
        const auto build = emf::game_build();
        FK_LOG(fklog::kInfo, "start: game build %u%s", build ? build->number : 0u, build && build->known ? "" : " (not known to EMF)");
    }
    read_settings();
    emf::on_setting_changed(kKit, [](emf::World, const std::string&) { read_settings(); });
    emf::on_tick(on_world_tick);
    std::thread(updater_thread).detach();  // FlameKit's own updates, straight from its repository (web_update.hpp)
    // pings (and, to learn from, the places the game announces) arrive as events of the client world
    const bool events = emf::add_program("flamekit_native_events", EMF_WORLD_CLIENT, {"UiPingEvent", "UiCurrentLocationEvent"}, {},
                                         [](void* ctx) {
        emf::read<gen::UiPingEvent>(ctx, [](const gen::UiPingEvent& e) {
            static int said = 0;
            const float x = static_cast<float>(meters(e.position.x)), z = static_cast<float>(meters(e.position.z));
            if (said++ < 10) FK_LOG(fklog::kInfo, "events: ping from entity %u at x %.1f z %.1f", e.senderEntityId.id, x, z);
            std::lock_guard<std::mutex> l(g_shared.lock);
            if (g_shared.pings.size() < 32) g_shared.pings.push_back({x, z, GetTickCount64()});
        });
        emf::read<gen::UiCurrentLocationEvent>(ctx, [](const gen::UiCurrentLocationEvent& e) {
            static int said = 0;
            if (said++ < 40)
                FK_LOG(fklog::kInfo, "events: location event: id %08x, entity %u, new %d, player at x %.0f z %.0f", static_cast<unsigned>(e.location.value),
                        e.entityId.id, e.isNew ? 1 : 0, g_x.load(), g_z.load());
            std::lock_guard<std::mutex> l(g_shared.lock);
            if (g_shared.announced.size() >= 32) g_shared.announced.erase(g_shared.announced.begin());
            g_shared.announced.push_back(e.location.value);
        });
    });
    if (!events) FK_LOG(fklog::kWarn, "events: the events program was refused: no pings on the minimap");
    std::thread(ui_thread).detach();
    std::thread(monitor_thread).detach();
    // (0.15.364) the companion system's server part: it acts only on a world this game hosts
    if (!fksw::off("loot_news")) fk_loot_news_load();  // (0.15.399) a game that hosts: its server world
    if (!fksw::off("build_anywhere")) fk_build_anywhere_load(false);  // (0.15.413) the cursor check in this game (and a hosted server world)
    fk_custom_blocks_load(false);   // (0.15.563) the block items, names, icons and menus, before a world loads
    if (!fksw::off("cube_template")) fk_cube_template_load();  // (0.15.697) FlameKit's flying cube
    const bool companions = !fksw::off("companions") && fk_companions_load();
    FK_LOG(companions ? fklog::kInfo : fklog::kWarn, "start: the companion part %s", companions ? "loaded" : "NOT loaded");
    const bool own_lua = fk_lua_host_load(g_flamekit_dir);  // (2026-12-02) off unless "on lua_host" in fk_switches.txt
    FK_LOG(fklog::kInfo, "start: FlameKit's Lua runs on %s", own_lua ? "FlameKit's own Lua host" : "EMF's lua.dll");
    FK_LOG(fklog::kInfo, "start: loaded (the native part of FlameKit)");
    return true;
}
