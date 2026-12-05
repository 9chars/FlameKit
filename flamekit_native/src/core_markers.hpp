// core_markers.hpp (2026-12-04, owner 14:16 "adding the overlays so I can see spawn node locations. also would be nice
// to mark monsters as well"): FlameKit's own markers over the 3D view, in place of EMF's (EMF 0.6.19's marker drawing
// is off on game build 1313305: its UI scope hooks no longer match, "markers: drawing off"; marker_send still worked,
// but nothing was drawn). Spawn Nodes' node and trip wire markers (emf.marker, an admin's own game) and its raid monster
// markers (emf.send_marker from the server) go through here, and FlameKit's overlay (flamekit_native.cpp, the world
// markers layer) draws them with the game's own camera.
//
// Where things come from (1313305, all by name from the game's type data):
//  - the camera: the local player's ClientPlayerInput.data.camera (keen::ecs::ClientCamera: position WorldPosition in
//    1/2^32 m, orientation quaternion (forward = +z turned by it, EMF re_villager_jobs.md), fovY, aspectRatio), read
//    every step of the player's world; (0.15.589 probe) the player's world steps only ~33 times a second, and the
//    singletons LocalPlayerCameraTransform / LocalPlayerCamera change at the same steps (no newer camera there): the
//    overlay reads these bytes at every picture and moves the camera on by its speed between steps (camera_now);
//  - a followed entity's place: its CurrentTransform in the player's world when that entity is there and near the place
//    the server last sent (the ids of the two worlds need not be the same), else the server's place (sent again when it
//    moved 0.3 m, at most every 0.25 s).
// Sent markers go from the server to the players' games on FlameKit Native's own mod channel "flamekit_native/marks"
// (EMF's mod messages): lines "S" set, "U" off ("*": all), "P" a new place. A game without this channel (older
// FlameKit) gets nothing: send() answers how many games it went to, as EMF's marker_send did.
// (0.15.588, Rule 0n) EMF's markers are never used: when FlameKit's can't run, no markers are shown or sent (logged).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace fkmarks {

enum : uint32_t { kWorld = 1, kGameMap = 2, kEdgeArrow = 4, kDistance = 8, kMinimap = 16, kBar = 32, kPlate = 64,
                  kLabelBelow = 128 };  // (0.15.633) the text under the shape, the distance to its right (the waypoint's)
enum : uint8_t { kDiamond = 0, kCircle = 1, kSquare = 2, kNone = 3, kChest = 4 };  // kChest (0.15.618): the game's chest icon on a disc

struct Mark {
    std::string id, text;
    uint32_t entity = 0;  // followed (0: the place x, y, z)
    double x = 0, y = 0, z = 0;
    float height = 0, max_distance = 0, bar = -1;  // bar: 0..1 (a bar is drawn with kBar or bar >= 0), -1 none
    uint32_t rgba = 0, flags = kWorld;
    uint8_t shape = kDiamond;
    uint32_t health = 0, health_max = 0;  // (0.15.595) kPlate: a nameplate, the health written in its bar
    uint32_t level = 0;                   // (0.15.596) and the level in front of it
    bool dot_only = false;                // (0.15.602) only the nameplate's diamond
    bool no_bar = false;                  // (0.15.604) the nameplate's name and diamond, no bar
};

bool install();      // the channel and the game's fields; once (both the game and the dedicated server)
bool available();    // FlameKit's own markers work in this process
bool drawing();      // and this process has a game to draw them on (not the dedicated server)

// This game's own markers (emf.marker): any thread
bool set(const Mark& m);
bool remove(const std::string& id);
uint32_t clear();

// The server: to one player's game (player = its entity in the server world) or to all (0); how many games
uint32_t send(void* server_world, uint32_t player, const Mark& m);
uint32_t unsend(void* server_world, uint32_t player, const std::string& id);

// Every world step (core_lua's on_tick): the server sends the places of followed entities; the player's world reads
// the camera and the followed entities' places
void step(void* world);

// For drawing (the overlay's thread)
struct Camera {
    double x = 0, y = 0, z = 0;          // metres
    float fx = 0, fy = 0, fz = 1;        // forward
    float ux = 0, uy = 1, uz = 0;        // up
    float rx = 1, ry = 0, rz = 0;        // right
    float tan_half = 0.6f;               // tan(fovY / 2)
    uint64_t at = 0;                     // GetTickCount64 of the read (0: never)
};
bool camera(Camera* out);  // false: no camera read in the last 1.5 s
// (0.15.588) the camera now, for a picture: the game's newest bytes, moved on by its speed (the overlay's thread only)
struct CameraStats { uint64_t changes = 0; };  // how many times the camera changed so far
bool camera_now(Camera* out, CameraStats* st);
struct View {              // a marker as it is to be drawn now
    std::string key, text;
    double x = 0, y = 0, z = 0;  // the point to draw at (height included)
    float max_distance = 0, bar = -1;
    uint32_t rgba = 0, flags = 0;
    uint8_t shape = kDiamond;
    uint32_t health = 0, health_max = 0, level = 0;
    uint32_t entity = 0;  // (0.15.601) the entity it follows (0: a place)
    bool dot_only = false;  // (0.15.602)
    bool no_bar = false;    // (0.15.604)
};
void views(std::vector<View>* out);  // every marker of this game (its own and the sent ones), followed places now
uint64_t version();                   // changes whenever a marker or a place changed

// A world point on a screen of w x h pixels: false when behind the camera. depth: metres along the view.
bool project(const Camera& c, double x, double y, double z, int w, int h, float* px, float* py, float* depth);

}  // namespace fkmarks
