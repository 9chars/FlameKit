// core_markers.cpp (2026-12-04): FlameKit's own markers. See core_markers.hpp.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "core_markers.hpp"
#include "emf/emf.hpp"
#include "fk_status.hpp"
#include "fk_switch.hpp"
#include "game_types.hpp"

namespace fkmarks {
namespace {

constexpr const char* kMod = "flamekit core";
constexpr const char* kChannel = "flamekit_native/marks";
constexpr double kFix = 4294967296.0;  // WorldPosition: 1 m = 2^32
constexpr size_t kMaxOwn = 256, kMaxSent = 1024;
constexpr size_t kMsg = 16000;  // EMF_NET_MAX_MESSAGE is 16384

struct Held {
    Mark m;
    double px = 0, py = 0, pz = 0;  // the followed entity's place now (entity markers)
    bool placed = false;
};

std::mutex g_mx;
std::map<std::string, Held> g_own;   // this game's own (emf.marker)
std::map<std::string, Held> g_sent;  // sent by the server to this game
std::atomic<uint64_t> g_version{1};
bool g_ok = false, g_draw = false;

Camera g_cam;  // under g_mx
// (0.15.588, owner 15:13 "the render is a bit laggy") the camera's bytes in the player's world, found at its last step:
// the overlay reads them itself at every picture (the newest the game wrote), and moves the camera on by its speed
// between two changes it saw (camera_now). Cleared when the world goes or the read fails.
std::atomic<const uint8_t*> g_cam_ptr{nullptr};
uint32_t g_h_input = 0, g_h_ct = 0;
int g_cam_off = -1, g_ct_pos = -1;

// the server's side: what was sent, to follow the entities
struct Out {
    Mark m;
    uint32_t player = 0;  // 0: everyone
    double sx = 0, sy = 0, sz = 0;  // the place last sent
    bool sent_place = false;
};
std::map<std::string, Out> g_out;  // under g_mx
uint64_t g_last_follow = 0;

void bump() { g_version.fetch_add(1); }

bool read_pos(void* world, uint32_t entity, double* x, double* y, double* z) {
    if (!world || !entity || g_h_ct == 0 || g_ct_pos < 0 || !emf::api() || !emf::api()->get_component) return false;
    __try {
        const auto* p = static_cast<const uint8_t*>(emf::api()->get_component(static_cast<EmfWorld*>(world), g_h_ct, entity, nullptr));
        if (!p) return false;
        const auto* w = reinterpret_cast<const int64_t*>(p + g_ct_pos);
        *x = static_cast<double>(w[0]) / kFix;
        *y = static_cast<double>(w[1]) / kFix;
        *z = static_cast<double>(w[2]) / kFix;
        return std::isfinite(*x) && std::isfinite(*y) && std::isfinite(*z);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// q applied to v (unit quaternion x, y, z, w)
void rotate(float qx, float qy, float qz, float qw, float vx, float vy, float vz, float* ox, float* oy, float* oz) {
    const float tx = 2.0f * (qy * vz - qz * vy), ty = 2.0f * (qz * vx - qx * vz), tz = 2.0f * (qx * vy - qy * vx);
    *ox = vx + qw * tx + (qy * tz - qz * ty);
    *oy = vy + qw * ty + (qz * tx - qx * tz);
    *oz = vz + qw * tz + (qx * ty - qy * tx);
}

bool parse_camera(const uint8_t* p, Camera* c, float* fov_raw);
bool read_camera(void* world, uint32_t me, Camera* c, float* fov_raw) {
    if (!world || !me || g_h_input == 0 || g_cam_off < 0 || !emf::api() || !emf::api()->get_component) return false;
    const uint8_t* p = nullptr;
    __try {
        p = static_cast<const uint8_t*>(emf::api()->get_component(static_cast<EmfWorld*>(world), g_h_input, me, nullptr));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        p = nullptr;
    }
    if (!p) {
        g_cam_ptr.store(nullptr);
        return false;
    }
    p += g_cam_off;
    const bool ok = parse_camera(p, c, fov_raw);
    g_cam_ptr.store(ok ? p : nullptr);
    return ok;
}
bool parse_camera(const uint8_t* p, Camera* c, float* fov_raw) {
    __try {
        const auto* w = reinterpret_cast<const int64_t*>(p);
        const auto* f = reinterpret_cast<const float*>(p + 24);  // orientation x y z w, distance, fovY, aspectRatio
        float qx = f[0], qy = f[1], qz = f[2], qw = f[3];
        const float n = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
        if (!(n > 0.5f && n < 1.5f)) return false;
        qx /= n, qy /= n, qz /= n, qw /= n;
        float fov = f[5];
        *fov_raw = fov;
        if (fov > 3.2f) fov = fov * 3.14159265f / 180.0f;  // in degrees
        if (!(fov > 0.1f && fov < 3.1f)) return false;
        c->x = static_cast<double>(w[0]) / kFix;
        c->y = static_cast<double>(w[1]) / kFix;
        c->z = static_cast<double>(w[2]) / kFix;
        rotate(qx, qy, qz, qw, 0, 0, 1, &c->fx, &c->fy, &c->fz);
        rotate(qx, qy, qz, qw, 0, 1, 0, &c->ux, &c->uy, &c->uz);
        rotate(qx, qy, qz, qw, 1, 0, 0, &c->rx, &c->ry, &c->rz);
        c->tan_half = std::tan(fov * 0.5f);
        return std::isfinite(c->x) && std::isfinite(c->y) && std::isfinite(c->z);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---- the wire: lines of tab-separated fields ----
std::string clean(const std::string& s) {
    std::string o = s;
    for (char& ch : o)
        if (ch == '\t' || ch == '\n' || ch == '\r') ch = ' ';
    return o;
}
std::string line_set(const Mark& m, double x, double y, double z) {
    char head[320];
    std::snprintf(head, sizeof head, "S\t%s\t%u\t%.3f\t%.3f\t%.3f\t%.2f\t%.1f\t%.3f\t%u\t%u\t%u\t", clean(m.id).c_str(), m.entity, x, y, z,
                  m.height, m.max_distance, m.bar, m.rgba, m.flags, static_cast<unsigned>(m.shape));
    return std::string(head) + clean(m.text) + "\n";
}
std::string line_place(const std::string& id, double x, double y, double z) {
    char b[200];
    std::snprintf(b, sizeof b, "P\t%s\t%.3f\t%.3f\t%.3f\n", clean(id).c_str(), x, y, z);
    return b;
}
std::vector<std::string> fields(const std::string& line) {
    std::vector<std::string> f;
    size_t a = 0;
    for (;;) {
        const size_t b = line.find('\t', a);
        if (b == std::string::npos) { f.push_back(line.substr(a)); break; }
        f.push_back(line.substr(a, b - a));
        a = b + 1;
    }
    return f;
}

// a message from the server (the player's game)
std::atomic<uint32_t> g_got{0};
void on_player(EmfWorld*, const EmfNetFrom*, const void* data, uint32_t size, void*) {
    if (!data || !size) return;
    const std::string text(static_cast<const char*>(data), size);
    uint32_t n = 0;
    {
        std::lock_guard<std::mutex> l(g_mx);
        size_t a = 0;
        while (a < text.size()) {
            size_t b = text.find('\n', a);
            if (b == std::string::npos) b = text.size();
            const std::string line = text.substr(a, b - a);
            a = b + 1;
            const auto f = fields(line);
            if (f.empty()) continue;
            if (f[0] == "S" && f.size() >= 13) {
                Held h;
                h.m.id = f[1];
                h.m.entity = static_cast<uint32_t>(std::strtoul(f[2].c_str(), nullptr, 10));
                h.m.x = std::atof(f[3].c_str());
                h.m.y = std::atof(f[4].c_str());
                h.m.z = std::atof(f[5].c_str());
                h.m.height = static_cast<float>(std::atof(f[6].c_str()));
                h.m.max_distance = static_cast<float>(std::atof(f[7].c_str()));
                h.m.bar = static_cast<float>(std::atof(f[8].c_str()));
                h.m.rgba = static_cast<uint32_t>(std::strtoul(f[9].c_str(), nullptr, 10));
                h.m.flags = static_cast<uint32_t>(std::strtoul(f[10].c_str(), nullptr, 10));
                h.m.shape = static_cast<uint8_t>(std::strtoul(f[11].c_str(), nullptr, 10));
                h.m.text = f[12];
                auto it = g_sent.find(h.m.id);
                if (it != g_sent.end() && it->second.placed) {  // keep the followed place seen here
                    h.px = it->second.px, h.py = it->second.py, h.pz = it->second.pz, h.placed = true;
                }
                if (g_sent.size() < kMaxSent || it != g_sent.end()) g_sent[h.m.id] = h;
                ++n;
            } else if (f[0] == "U" && f.size() >= 2) {
                if (f[1] == "*") g_sent.clear();
                else g_sent.erase(f[1]);
                ++n;
            } else if (f[0] == "P" && f.size() >= 5) {
                auto it = g_sent.find(f[1]);
                if (it != g_sent.end()) {
                    it->second.m.x = std::atof(f[2].c_str());
                    it->second.m.y = std::atof(f[3].c_str());
                    it->second.m.z = std::atof(f[4].c_str());
                }
                ++n;
            }
        }
    }
    if (n) bump();
    if (g_got.fetch_add(1) < 3) EMF_LOG(kMod, "markers: %u marker line(s) came from the server", n);
}
void on_server(EmfWorld*, const EmfNetFrom*, const void*, uint32_t, void*) {}  // players send nothing here

// One message: at most kMsg bytes (EMF: a channel's messages are at most 16384 bytes)
uint32_t to_games_one(void* world, uint32_t player, const char* data, size_t size) {
    if (player) return emf::api()->net_to_player && emf::api()->net_to_player(static_cast<EmfWorld*>(world), player, kChannel, data,
                                                                               static_cast<uint32_t>(size)) ? 1u : 0u;
    return emf::api()->net_to_players ? emf::api()->net_to_players(static_cast<EmfWorld*>(world), kChannel, data, static_cast<uint32_t>(size)) : 0u;
}
// The lines in as few messages as fit (whole lines each); how many games got the first.
uint32_t to_games(void* world, uint32_t player, const std::string& text) {
    if (!world || text.empty() || !emf::api()) return 0;
    uint32_t first = 0;
    bool any = false;
    size_t a = 0;
    while (a < text.size()) {
        size_t b = (std::min)(text.size(), a + kMsg);
        if (b < text.size()) {
            const size_t nl = text.rfind('\n', b - 1);
            if (nl == std::string::npos || nl < a) break;  // a line longer than a message: never (a line is under 400 bytes)
            b = nl + 1;
        }
        const uint32_t n = to_games_one(world, player, text.data() + a, b - a);
        if (!any) first = n, any = true;
        a = b;
    }
    return first;
}

void server_step(void* world) {
    const uint64_t now = GetTickCount64();
    if (now - g_last_follow < 250) return;
    g_last_follow = now;
    std::string all;
    std::map<uint32_t, std::string> one;
    {
        std::lock_guard<std::mutex> l(g_mx);
        for (auto& [id, o] : g_out) {
            if (!o.m.entity) continue;
            double x, y, z;
            if (!read_pos(world, o.m.entity, &x, &y, &z)) continue;
            if (o.sent_place && std::fabs(x - o.sx) < 0.3 && std::fabs(y - o.sy) < 0.3 && std::fabs(z - o.sz) < 0.3) continue;
            o.sx = x, o.sy = y, o.sz = z, o.sent_place = true;
            (o.player ? one[o.player] : all) += line_place(id, x, y, z);
        }
    }
    if (!all.empty()) to_games(world, 0, all);
    for (auto& [p, t] : one) to_games(world, p, t);
}

// (0.15.589 PROBE, owner 15:48 "track it down") ClientPlayerInput's camera changes only 10-22 times a second. The
// singletons LocalPlayerCameraTransform and LocalPlayerCamera (written by player_camera_control, EMF ecs_programs.md)
// have no type data: their bytes are logged next to the camera, to find the camera the game draws with. At most 12
// lines a run, one a second, with how many of this world's steps changed each (and steps a second).
bool copy_singleton(void* world, const char* name, uint8_t* out, size_t n) {
    if (!emf::api() || !emf::api()->singleton) return false;
    __try {
        const auto* p = static_cast<const uint8_t*>(emf::api()->singleton(static_cast<EmfWorld*>(world), name));
        if (!p) return false;
        std::memcpy(out, p, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void probe_dump(const char* what, const uint8_t* b, size_t n) {
    std::string line;
    char t[64];
    for (size_t i = 0; i + 4 <= n; i += 4) {
        float fv;
        std::memcpy(&fv, b + i, 4);
        if (i % 8 == 0 && i + 8 <= n) {
            int64_t iv = 0;
            std::memcpy(&iv, b + i, 8);
            std::snprintf(t, sizeof t, " +%zx:%.4g|%.2f", i, fv, static_cast<double>(iv) / kFix);
        } else {
            std::snprintf(t, sizeof t, " +%zx:%.4g", i, fv);
        }
        line += t;
    }
    EMF_LOG(kMod, "markers probe: %s:%s", what, line.c_str());
}
void probe(void* world, bool got, const Camera& c) {
    static uint64_t probe_at = 0, probe_n = 0, steps = 0, ch_t = 0, ch_c = 0;
    static uint8_t last_t[96], last_c[160], now_t[96], now_c[160];
    if (probe_n >= 12) return;
    ++steps;
    const bool ht = copy_singleton(world, "LocalPlayerCameraTransform", now_t, sizeof now_t);
    const bool hc = copy_singleton(world, "LocalPlayerCamera", now_c, sizeof now_c);
    if (ht) { if (std::memcmp(last_t, now_t, sizeof now_t)) ++ch_t; std::memcpy(last_t, now_t, sizeof now_t); }
    if (hc) { if (std::memcmp(last_c, now_c, sizeof now_c)) ++ch_c; std::memcpy(last_c, now_c, sizeof now_c); }
    const uint64_t now = GetTickCount64();
    if (now - probe_at < 1000 || !got) return;
    if (probe_at) {
        ++probe_n;
        EMF_LOG(kMod, "markers probe: %llu step(s) in the last second; changed: transform %llu, camera %llu; ClientPlayerInput camera at "
                      "%.2f %.2f %.2f forward %.3f %.3f %.3f", static_cast<unsigned long long>(steps), static_cast<unsigned long long>(ch_t),
                static_cast<unsigned long long>(ch_c), c.x, c.y, c.z, c.fx, c.fy, c.fz);
        if (ht) probe_dump("LocalPlayerCameraTransform", last_t, sizeof last_t);
        if (hc) probe_dump("LocalPlayerCamera", last_c, sizeof last_c);
        if (!ht && !hc) EMF_LOG(kMod, "markers probe: neither singleton is there");
    }
    probe_at = now;
    steps = ch_t = ch_c = 0;
}

void client_step(void* world) {
    static void* last_world = nullptr;
    if (world != last_world) {  // another world (a new game, another server): the markers sent to the last one go
        last_world = world;
        g_cam_ptr.store(nullptr);
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_sent.empty()) EMF_LOG(kMod, "markers: a new world: %zu sent marker(s) of the last one forgotten", g_sent.size());
        g_sent.clear();
    }
    const uint32_t me = emf::api() && emf::api()->local_player ? emf::api()->local_player() : 0;
    Camera c;
    float fov_raw = 0;
    const bool got = read_camera(world, me, &c, &fov_raw);
    static int said = 0;
    if (got && said < 1) {
        ++said;
        EMF_LOG(kMod, "markers: the camera: at %.1f %.1f %.1f, forward %.2f %.2f %.2f, up %.2f %.2f %.2f, fovY %.3f (player %u)", c.x, c.y, c.z,
                c.fx, c.fy, c.fz, c.ux, c.uy, c.uz, fov_raw, me);
    }
    probe(world, got, c);
    // the followed entities' places in this world (when that id is here and near the server's place)
    std::vector<std::pair<std::string, uint32_t>> own_follow, sent_follow;
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (got) {
            c.at = GetTickCount64();
            g_cam = c;
        }
        for (auto& [id, h] : g_own)
            if (h.m.entity) own_follow.emplace_back(id, h.m.entity);
        for (auto& [id, h] : g_sent)
            if (h.m.entity) sent_follow.emplace_back(id, h.m.entity);
    }
    if (own_follow.empty() && sent_follow.empty()) return;
    struct P { bool ok; double x, y, z; };
    std::vector<P> own_p(own_follow.size()), sent_p(sent_follow.size());
    for (size_t i = 0; i < own_follow.size(); ++i) own_p[i].ok = read_pos(world, own_follow[i].second, &own_p[i].x, &own_p[i].y, &own_p[i].z);
    for (size_t i = 0; i < sent_follow.size(); ++i) sent_p[i].ok = read_pos(world, sent_follow[i].second, &sent_p[i].x, &sent_p[i].y, &sent_p[i].z);
    bool changed = false;
    std::lock_guard<std::mutex> l(g_mx);
    for (size_t i = 0; i < own_follow.size(); ++i) {
        auto it = g_own.find(own_follow[i].first);
        if (it == g_own.end()) continue;
        if (own_p[i].ok) it->second.px = own_p[i].x, it->second.py = own_p[i].y, it->second.pz = own_p[i].z, it->second.placed = true, changed = true;
        else if (it->second.placed) it->second.placed = false, changed = true;
    }
    for (size_t i = 0; i < sent_follow.size(); ++i) {
        auto it = g_sent.find(sent_follow[i].first);
        if (it == g_sent.end()) continue;
        Held& h = it->second;
        // the same id in this world is the same creature only when it is near the place the server sent
        const bool is_close = sent_p[i].ok && std::fabs(sent_p[i].x - h.m.x) < 6 && std::fabs(sent_p[i].y - h.m.y) < 6 && std::fabs(sent_p[i].z - h.m.z) < 6;
        if (is_close) h.px = sent_p[i].x, h.py = sent_p[i].y, h.pz = sent_p[i].z, h.placed = true, changed = true;
        else if (h.placed) h.placed = false, changed = true;
    }
    if (changed) bump();
}

}  // namespace

bool install() {
    static bool tried = false;
    if (tried) return g_ok;
    tried = true;
    if (fksw::off("core.markers")) {
        fkstat::set("Markers", false, fkstat::kSwitchedOff);
        EMF_LOG(kMod, "markers: OFF (\"off core.markers\"): no markers are shown or sent");
        return false;
    }
    const gt::Type in = gt::find("keen::ecs::ClientPlayerInput"), ct = gt::find("keen::ecs::CurrentTransform");
    g_h_input = in ? gt::hash(in) : 0;
    g_h_ct = ct ? gt::hash(ct) : 0;
    g_cam_off = gt::field("keen::ecs::ClientPlayerInput", "data.camera");
    g_ct_pos = gt::field("keen::ecs::CurrentTransform", "transform.position");
    const gt::Type cam = gt::find("keen::ecs::ClientCamera");
    const bool cam_ok = cam && gt::size(cam) >= 52 && gt::field("keen::ecs::ClientCamera", "orientation") == 24 &&
                        gt::field("keen::ecs::ClientCamera", "fovY") == 44;
    if (!g_h_ct || g_ct_pos < 0 || !emf::api() || !emf::api()->net_channel || !emf::api()->get_component) {
        fkstat::set("Markers", false, fkstat::kNotAsExpected);
        EMF_LOG(kMod, "markers: OFF: CurrentTransform or EMF's mod messages are not there: no markers are shown or sent");
        return false;
    }
    EmfNetChannel d{};
    d.size = sizeof d;
    d.version = 1;
    d.name = kChannel;
    d.flags = EMF_NET_TO_PLAYERS;
    d.max_size = 16384;  // EMF_NET_MAX_MESSAGE (more is refused)
    d.per_10s = 1000;
    d.on_server = on_server;
    d.on_player = on_player;
    d.user = nullptr;
    if (!emf::api()->net_channel(&d)) {
        fkstat::set("Markers", false, fkstat::kNotAsExpected);
        EMF_LOG(kMod, "markers: OFF: the mod channel %s was refused (EMF's line above says why): no markers are shown or sent", kChannel);
        return false;
    }
    g_ok = true;
    g_draw = g_h_input && g_cam_off >= 0 && cam_ok;
    fkstat::set("Markers", true, g_draw ? "FlameKit's own" : "FlameKit's own (sent only: no camera here)");
    EMF_LOG(kMod, "markers: FlameKit's own ON (channel %s; camera ClientPlayerInput +0x%x %s; place CurrentTransform +0x%x)", kChannel,
            g_cam_off, g_draw ? "found" : "NOT found (nothing drawn)", g_ct_pos);
    return true;
}

bool available() { return g_ok; }
bool drawing() { return g_ok && g_draw; }

bool set(const Mark& m) {
    if (!g_ok || m.id.empty()) return false;
    {
        std::lock_guard<std::mutex> l(g_mx);
        auto it = g_own.find(m.id);
        if (it == g_own.end() && g_own.size() >= kMaxOwn) return false;
        Held h;
        h.m = m;
        if (it != g_own.end() && it->second.m.entity == m.entity) h.px = it->second.px, h.py = it->second.py, h.pz = it->second.pz, h.placed = it->second.placed;
        g_own[m.id] = h;
    }
    bump();
    return true;
}
bool remove(const std::string& id) {
    bool had;
    {
        std::lock_guard<std::mutex> l(g_mx);
        had = g_own.erase(id) > 0;
    }
    if (had) bump();
    return had;
}
uint32_t clear() {
    uint32_t n;
    {
        std::lock_guard<std::mutex> l(g_mx);
        n = static_cast<uint32_t>(g_own.size());
        g_own.clear();
    }
    bump();
    return n;
}

uint32_t send(void* world, uint32_t player, const Mark& m) {
    if (!g_ok || !world || m.id.empty()) return 0;
    double x = m.x, y = m.y, z = m.z;
    if (m.entity && !read_pos(world, m.entity, &x, &y, &z)) {
        if (m.x == 0 && m.y == 0 && m.z == 0) return 0;  // nothing to show it at
    }
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (g_out.size() >= kMaxSent && !g_out.count(m.id)) return 0;
        Out& o = g_out[m.id];
        o.m = m;
        o.player = player;
        o.sx = x, o.sy = y, o.sz = z, o.sent_place = true;
    }
    return to_games(world, player, line_set(m, x, y, z));
}
uint32_t unsend(void* world, uint32_t player, const std::string& id) {
    if (!g_ok || !world) return 0;
    {
        std::lock_guard<std::mutex> l(g_mx);
        g_out.erase(id);
    }
    return to_games(world, player, "U\t" + clean(id) + "\n");
}

void step(void* world) {
    if (!g_ok || !world || !emf::api() || !emf::api()->world_kind) return;
    const uint8_t kind = emf::api()->world_kind(static_cast<EmfWorld*>(world));
    if (kind == EMF_WORLD_SERVER) server_step(world);
    else if (kind == EMF_WORLD_CLIENT && g_draw) client_step(world);
}

bool camera(Camera* out) {
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_cam.at || GetTickCount64() - g_cam.at > 1500) return false;
    *out = g_cam;
    return true;
}

bool camera_now(Camera* out, CameraStats* st) {
    static Camera s0, s1;  // the last two different cameras seen (the overlay's thread only)
    static double t0 = 0, t1 = 0;
    static uint64_t changes = 0;
    LARGE_INTEGER q, f;
    QueryPerformanceCounter(&q);
    QueryPerformanceFrequency(&f);
    const double now = static_cast<double>(q.QuadPart) / static_cast<double>(f.QuadPart);
    Camera c;
    float fov_raw = 0;
    const uint8_t* p = g_cam_ptr.load();
    if (!p || !parse_camera(p, &c, &fov_raw)) return camera(out);  // no fresh bytes: the last step's camera
    c.at = GetTickCount64();
    const bool changed = c.x != s1.x || c.y != s1.y || c.z != s1.z || c.fx != s1.fx || c.fy != s1.fy || c.fz != s1.fz || c.ux != s1.ux;
    if (changed) {
        s0 = s1, t0 = t1;
        s1 = c, t1 = now;
        ++changes;
    }
    if (st) st->changes = changes;
    *out = s1;
    out->at = c.at;
    // moved on by the speed between the last two changes, for at most one such step (and 50 ms): the game writes the
    // camera less often than the overlay draws
    const double step = t1 - t0, ahead = now - t1;
    if (t0 > 0 && step > 0.004 && step < 0.1 && ahead > 0) {
        const double k = (std::min)(ahead, (std::min)(step, 0.05)) / step;
        auto lerp = [k](float a, float b) { return static_cast<float>(b + (b - a) * k); };
        out->x = s1.x + (s1.x - s0.x) * k;
        out->y = s1.y + (s1.y - s0.y) * k;
        out->z = s1.z + (s1.z - s0.z) * k;
        out->fx = lerp(s0.fx, s1.fx), out->fy = lerp(s0.fy, s1.fy), out->fz = lerp(s0.fz, s1.fz);
        out->ux = lerp(s0.ux, s1.ux), out->uy = lerp(s0.uy, s1.uy), out->uz = lerp(s0.uz, s1.uz);
        // made square again: forward, up across it, right = up x forward
        float n = std::sqrt(out->fx * out->fx + out->fy * out->fy + out->fz * out->fz);
        if (n > 1e-4f) out->fx /= n, out->fy /= n, out->fz /= n;
        const float d = out->ux * out->fx + out->uy * out->fy + out->uz * out->fz;
        out->ux -= d * out->fx, out->uy -= d * out->fy, out->uz -= d * out->fz;
        n = std::sqrt(out->ux * out->ux + out->uy * out->uy + out->uz * out->uz);
        if (n > 1e-4f) out->ux /= n, out->uy /= n, out->uz /= n;
        out->rx = out->uy * out->fz - out->uz * out->fy;
        out->ry = out->uz * out->fx - out->ux * out->fz;
        out->rz = out->ux * out->fy - out->uy * out->fx;
    }
    return true;
}

void views(std::vector<View>* out) {
    out->clear();
    std::lock_guard<std::mutex> l(g_mx);
    auto add = [out](const char* kind, const std::string& id, const Held& h) {
        View v;
        v.key = std::string(kind) + id;
        v.text = h.m.text;
        if (h.m.entity && h.placed) v.x = h.px, v.y = h.py, v.z = h.pz;
        else v.x = h.m.x, v.y = h.m.y, v.z = h.m.z;
        if (h.m.entity && !h.placed && v.x == 0 && v.y == 0 && v.z == 0) return;  // a followed entity not seen yet
        v.y += h.m.height;
        v.max_distance = h.m.max_distance;
        v.bar = (h.m.flags & kBar) ? std::clamp(h.m.bar, 0.0f, 1.0f) : -1.0f;
        v.rgba = h.m.rgba;
        v.flags = h.m.flags;
        v.shape = h.m.shape;
        out->push_back(std::move(v));
    };
    for (const auto& [id, h] : g_own) add("o:", id, h);
    for (const auto& [id, h] : g_sent) add("s:", id, h);
}

uint64_t version() { return g_version.load(); }

bool project(const Camera& c, double x, double y, double z, int w, int h, float* px, float* py, float* depth) {
    const double dx = x - c.x, dy = y - c.y, dz = z - c.z;
    const double f = dx * c.fx + dy * c.fy + dz * c.fz;
    const double r = dx * c.rx + dy * c.ry + dz * c.rz;
    const double u = dx * c.ux + dy * c.uy + dz * c.uz;
    *depth = static_cast<float>(f);
    const double focal = (h * 0.5) / (c.tan_half > 1e-3f ? c.tan_half : 1e-3f);
    if (f < 0.05) {  // behind: the direction only (for the edge arrow)
        const double ff = f < -0.05 ? -f : 0.05;
        *px = static_cast<float>(w * 0.5 + r / ff * focal);
        *py = static_cast<float>(h * 0.5 - u / ff * focal);
        return false;
    }
    *px = static_cast<float>(w * 0.5 + r / f * focal);
    *py = static_cast<float>(h * 0.5 - u / f * focal);
    return true;
}

}  // namespace fkmarks
