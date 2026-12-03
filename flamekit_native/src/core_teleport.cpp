// core_teleport.cpp (2026-12-02, EMF replacement part 4): FlameKit's own emf.teleport, the way the game itself moves an
// entity, for game build 1313305 where EMF's is off. Owner: the Experimental Options' Fast Travel by Map Waypoint,
// Nearest Flame Altar and Nearest Ancient Spire buttons do nothing since the update.
//
// What was found (2026-12-02 18:50, tools/re, 1313305 server; HANDOFF "PART 4"):
//  - The game moves an entity by giving it a keen::ecs::Teleport component (80 bytes: targetTransform (WorldTransform,
//    56) +0, targetEntityId +56, delayEndTime +64, applied +72, searchBestSpawnPosition +73) through the program's
//    command buffer; its teleport code then moves the entity on a following step (the ground search, the destination
//    loaded around a player, fall damage, gliding and climbing reset: actor_teleport_fall_damage, actor_teleport_glider,
//    player_teleport_climbing_* read it).
//  - The command buffer is the program job's: job = ctx +0, buffer = job +8 (server 0x14065ce80, 389 callers); an entry
//    is alloc(buffer, buffer +0x10, kind, size, entity) (kind 3 = add a component, 4 = remove one); +0xc the component's
//    hash, +0x4c its size, +0x6c its bytes. The game has one helper per component: add Teleport(buffer, entity, Teleport*)
//    (server 0x14006e070, game 0x14025c870) and remove Teleport(buffer, entity) (server 0x1400477a0, game 0x14022ba20).
//    The program actor_teleport (a spawn point's teleport) fills a Teleport exactly so: the spawn point's transform,
//    targetEntityId = the spawn point, the rest 0.
// FlameKit queues a request; right after the game's own program actor_teleport ran on the SERVER world (FlameKit's
// hook_program, post: the job's storage kind 0), it adds the Teleport through that job's command buffer with the game's
// helper. Each step the request is watched: the entity's TeleportCount going up (or the Teleport gone and the entity
// moved) = moved; 10 s without = the Teleport is taken off again (never a player left frozen) and the request fails.
// SEH around every call into the game; the buffers given to the game are bigger than it writes (the helpers write
// nothing back).
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <vector>

#include "core_teleport.hpp"
#include "emf/emf.hpp"
#include "fk_sig.hpp"
#include "fk_switch.hpp"
#include "game_types.hpp"
#include "fk_status.hpp"

namespace fktp {
namespace {
constexpr const char* kMod = "flamekit core";

using AddFn = bool (*)(void* buffer, uint32_t entity, const void* teleport);
using RemoveFn = bool (*)(void* buffer, uint32_t entity);
AddFn g_add = nullptr;
RemoveFn g_remove = nullptr;
bool g_ok = false;
std::atomic<bool> g_faulted{false};

// the game's types, by name
uint32_t g_h_ct = 0, g_h_tp = 0, g_h_count = 0;
int g_ct_transform = -1;              // CurrentTransform.transform (a WorldTransform)
int g_tp_transform = -1, g_tp_entity = -1, g_tp_search = -1, g_count_counter = -1;
constexpr uint32_t kTeleportSize = 0x50;  // what the game's helper copies
constexpr uint32_t kWorldTransformSize = 56;

struct Job {
    Request r;
    int state = 0;           // 0 queued, 1 pushed (watching), 2 to take the Teleport off (gave up)
    uint64_t queued_ms = 0, pushed_ms = 0;
    int count_before = -1;
    double fx = 0, fy = 0, fz = 0;  // where it stood when pushed
    double tx = 0, ty = 0, tz = 0;  // the target (a spawn point's place when given one)
    std::string why;
};
std::mutex g_mx;
std::deque<Job> g_jobs;
std::deque<std::function<bool(void*)>> g_cmds;  // other modules' commands (queue_command)
std::vector<Result> g_done;
std::atomic<int> g_logged{0};

void* comp(uint32_t hash, uint32_t entity) {
    EmfWorld* w = emf::api() && emf::api()->server_world ? emf::api()->server_world() : nullptr;
    return w && hash && entity && emf::api()->get_component ? emf::api()->get_component(w, hash, entity, nullptr) : nullptr;
}
bool position_of(uint32_t entity, double* x, double* y, double* z) {
    const auto* c = static_cast<const uint8_t*>(comp(g_h_ct, entity));
    if (!c) return false;
    int64_t p[3];
    std::memcpy(p, c + g_ct_transform, sizeof p);
    *x = static_cast<double>(p[0]) / 4294967296.0;
    *y = static_cast<double>(p[1]) / 4294967296.0;
    *z = static_cast<double>(p[2]) / 4294967296.0;
    return true;
}
int counter_of(uint32_t entity) {
    const auto* c = static_cast<const uint8_t*>(comp(g_h_count, entity));
    return c ? c[g_count_counter] : -1;
}

// the job's command buffer, when this run is the server world's (job +0 = the storage, its +8 the kind: 0 server)
void* server_buffer(void* ctx) {
    if (!ctx) return nullptr;
    auto* job = *static_cast<uint8_t**>(ctx);
    if (!job) return nullptr;
    const uint8_t* storage = *reinterpret_cast<uint8_t**>(job);
    if (!storage || storage[8] != 0) return nullptr;
    return *reinterpret_cast<void**>(job + 8);
}

int call_add(void* buf, uint32_t e, const uint8_t* tp, bool* ok) {  // 0 ok, 1 a fault
    __try {
        *ok = g_add(buf, e, tp);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
}
int call_remove(void* buf, uint32_t e, bool* ok) {
    __try {
        *ok = g_remove(buf, e);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
}

void fail(Job& j, const std::string& why) {
    Result res;
    res.world = j.r.world;
    res.token = j.r.token;
    res.entity = j.r.entity;
    res.reason = why;
    position_of(j.r.entity, &res.x, &res.y, &res.z);
    g_done.push_back(res);
}

// After the game's actor_teleport ran: the queued requests get their Teleport, a given-up one has it taken off.
void post(void* ctx, void*) {
    if (!g_ok || g_faulted.load()) return;
    {
        std::lock_guard<std::mutex> l(g_mx);
        bool any = !g_cmds.empty();
        for (const Job& j : g_jobs) any = any || j.state == 0 || j.state == 2;
        if (!any) return;
    }
    void* buf = server_buffer(ctx);
    if (!buf) return;
    std::lock_guard<std::mutex> l(g_mx);
    const uint64_t now = GetTickCount64();
    for (size_t n = g_cmds.size(); n > 0 && !g_cmds.empty(); --n) {  // other modules' commands (a false one: again next run)
        auto fn = std::move(g_cmds.front());
        g_cmds.pop_front();
        if (!fn(buf)) g_cmds.push_back(std::move(fn));
    }
    for (auto it = g_jobs.begin(); it != g_jobs.end();) {
        Job& j = *it;
        if (j.state == 2) {  // gave up: the Teleport off again
            bool ok = false;
            if (call_remove(buf, j.r.entity, &ok) != 0) {
                g_faulted = true;
                EMF_LOG(kMod, "teleport: the game's remove Teleport FAULTED: FlameKit's teleport is off until the game restarts");
            }
            fail(j, j.why);
            it = g_jobs.erase(it);
            continue;
        }
        if (j.state != 0) { ++it; continue; }
        // one under way already (the game's own, or ours): wait, at most 5 s
        if (comp(g_h_tp, j.r.entity)) {
            if (now - j.queued_ms > 5000) {
                fail(j, "a teleport of this entity was still under way after 5 s");
                it = g_jobs.erase(it);
            } else {
                ++it;
            }
            continue;
        }
        const auto* cur = static_cast<const uint8_t*>(comp(g_h_ct, j.r.entity));
        if (!cur) {
            fail(j, "the entity has no CurrentTransform (gone, or not a creature or player)");
            it = g_jobs.erase(it);
            continue;
        }
        alignas(16) uint8_t tp[0x80] = {};
        if (j.r.spawn_point) {  // as the game's actor_teleport: the spawn point's transform and its id
            const auto* sp = static_cast<const uint8_t*>(comp(g_h_ct, j.r.spawn_point));
            if (!sp) {
                fail(j, "the spawn point has no CurrentTransform");
                it = g_jobs.erase(it);
                continue;
            }
            std::memcpy(tp + g_tp_transform, sp + g_ct_transform, kWorldTransformSize);
            std::memcpy(tp + g_tp_entity, &j.r.spawn_point, 4);
            position_of(j.r.spawn_point, &j.tx, &j.ty, &j.tz);
        } else {
            std::memcpy(tp + g_tp_transform, cur + g_ct_transform, kWorldTransformSize);  // its orientation and scale
            const int64_t p[3] = {std::llround(j.r.x * 4294967296.0), std::llround(j.r.y * 4294967296.0), std::llround(j.r.z * 4294967296.0)};
            std::memcpy(tp + g_tp_transform, p, sizeof p);
            if (j.r.has_yaw) {  // about the up axis
                const double h = j.r.yaw_deg * 3.14159265358979323846 / 360.0;
                const float q[4] = {0.0f, static_cast<float>(std::sin(h)), 0.0f, static_cast<float>(std::cos(h))};
                std::memcpy(tp + g_tp_transform + 24, q, sizeof q);
            }
            j.tx = j.r.x, j.ty = j.r.y, j.tz = j.r.z;
        }
        tp[g_tp_search] = j.r.ground ? 1 : 0;
        position_of(j.r.entity, &j.fx, &j.fy, &j.fz);
        j.count_before = counter_of(j.r.entity);
        bool ok = false;
        if (call_add(buf, j.r.entity, tp, &ok) != 0) {
            g_faulted = true;
            EMF_LOG(kMod, "teleport: the game's add Teleport FAULTED: FlameKit's teleport is off until the game restarts");
            fail(j, "the game's teleport faulted");
            it = g_jobs.erase(it);
            continue;
        }
        if (!ok) {  // the job's command buffer is full: the next step
            ++it;
            continue;
        }
        j.state = 1;
        j.pushed_ms = now;
        if (g_logged.fetch_add(1) < 8)
            EMF_LOG(kMod, "teleport: entity %u from %.1f %.1f %.1f to %.1f %.1f %.1f%s%s: the Teleport is with the game (TeleportCount %d)",
                    j.r.entity, j.fx, j.fy, j.fz, j.tx, j.ty, j.tz, j.r.spawn_point ? " (a spawn point)" : "", j.r.ground ? " (ground search)" : "",
                    j.count_before);
        ++it;
    }
}
}  // namespace

bool install() {
    static bool tried = false;
    if (tried) return g_ok;
    tried = true;
    if (fksw::off("core.teleport")) {
        fkstat::set("Teleport", false, fkstat::kSwitchedOff);
        EMF_LOG(kMod, "teleport: FlameKit's own teleport off (\"off core.teleport\")");
        return false;
    }
    g_add = reinterpret_cast<AddFn>(sig::addr(sig::kTeleportAdd));
    g_remove = reinterpret_cast<RemoveFn>(sig::addr(sig::kTeleportRemove));
    if (!g_add || !g_remove) {
        fkstat::set("Teleport", false, fkstat::kNotFound);
        EMF_LOG(kMod, "teleport: FlameKit's own teleport OFF: the game's Teleport helpers were not found");
        return false;
    }
    const gt::Type ct = gt::find("keen::ecs::CurrentTransform"), tpt = gt::find("keen::ecs::Teleport"), cnt = gt::find("keen::ecs::TeleportCount");
    g_ct_transform = gt::field("keen::ecs::CurrentTransform", "transform.position.x");
    g_tp_transform = gt::field("keen::ecs::Teleport", "targetTransform.position.x");
    g_tp_entity = gt::field("keen::ecs::Teleport", "targetEntityId");
    g_tp_search = gt::field("keen::ecs::Teleport", "searchBestSpawnPosition");
    g_count_counter = gt::field("keen::ecs::TeleportCount", "counter");
    const int orient = gt::field("keen::ecs::Teleport", "targetTransform.orientation.x");
    if (!ct || !tpt || !cnt || gt::size(tpt) != kTeleportSize || g_ct_transform < 0 || g_tp_transform != 0 || g_tp_entity < 0 ||
        g_tp_search < 0 || g_count_counter < 0 || orient != 24 || g_tp_entity < static_cast<int>(kWorldTransformSize) ||
        gt::size(gt::find("keen::WorldTransform")) != kWorldTransformSize) {
        fkstat::set("Teleport", false, fkstat::kNotAsExpected);
        EMF_LOG(kMod, "teleport: FlameKit's own teleport OFF: the game's Teleport / CurrentTransform are not as on 1313305");
        return false;
    }
    g_h_ct = gt::hash(ct);
    g_h_tp = gt::hash(tpt);
    g_h_count = gt::hash(cnt);
    if (!emf::api() || !emf::api()->hook_program || !emf::api()->hook_program("actor_teleport", nullptr, post, nullptr)) {
        fkstat::set("Teleport", false, "could not be hooked");
        EMF_LOG(kMod, "teleport: FlameKit's own teleport OFF: the game's program actor_teleport could not be hooked");
        return false;
    }
    sig::note_used(sig::kTeleportAdd, true);
    sig::note_used(sig::kTeleportRemove, true);
    g_ok = true;
    fkstat::set("Teleport", true);
    EMF_LOG(kMod, "teleport: FlameKit's own teleport ON (the game's add Teleport at +0x%llx, run after the game's actor_teleport)",
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_add) - reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))));
    return true;
}

bool available() { return g_ok && !g_faulted.load(); }

bool queue_command(std::function<bool(void*)> fn) {
    if (!available()) return false;
    std::lock_guard<std::mutex> l(g_mx);
    if (g_cmds.size() >= 256) return false;
    g_cmds.push_back(std::move(fn));
    return true;
}

bool queue(const Request& r, std::string* why) {
    if (!available()) { *why = "FlameKit's teleport is off (see \"teleport:\" in the log)"; return false; }
    if (!r.entity) { *why = "no entity"; return false; }
    if (!r.spawn_point && (!r.has_pos || !std::isfinite(r.x) || !std::isfinite(r.y) || !std::isfinite(r.z) || std::fabs(r.x) > 1e6 ||
                           std::fabs(r.y) > 1e6 || std::fabs(r.z) > 1e6)) {
        *why = "x, y, z are not a place (or give spawn_point)";
        return false;
    }
    if (r.has_yaw && !std::isfinite(r.yaw_deg)) { *why = "yaw is not a number"; return false; }
    std::lock_guard<std::mutex> l(g_mx);
    for (const Job& j : g_jobs)
        if (j.r.entity == r.entity) { *why = "a teleport of this entity is already under way"; return false; }
    if (g_jobs.size() >= 64) { *why = "64 teleports under way"; return false; }
    Job j;
    j.r = r;
    j.queued_ms = GetTickCount64();
    g_jobs.push_back(j);
    return true;
}

void drain(void* world, const std::function<void(const Result&)>& fn) {
    std::vector<Result> now;
    {
        std::lock_guard<std::mutex> l(g_mx);
        const uint64_t t = GetTickCount64();
        for (auto it = g_jobs.begin(); it != g_jobs.end();) {
            Job& j = *it;
            if (j.state == 0 && t - j.queued_ms > 10000) {  // the game's actor_teleport did not run with a server job for 10 s
                fail(j, "the game's teleport program did not run for 10 s");
                it = g_jobs.erase(it);
                continue;
            }
            if (j.state != 1) { ++it; continue; }
            const int c = counter_of(j.r.entity);
            double x = 0, y = 0, z = 0;
            const bool here = position_of(j.r.entity, &x, &y, &z);
            const bool under_way = comp(g_h_tp, j.r.entity) != nullptr;
            const double from_start = here ? std::sqrt((x - j.fx) * (x - j.fx) + (y - j.fy) * (y - j.fy) + (z - j.fz) * (z - j.fz)) : 0;
            const bool moved = (c >= 0 && j.count_before >= 0 && c != j.count_before) || (!under_way && from_start > 0.5);
            if (moved) {
                Result res;
                res.world = j.r.world;
                res.token = j.r.token;
                res.entity = j.r.entity;
                res.moved = true;
                res.x = x, res.y = y, res.z = z;
                res.distance = std::sqrt((x - j.tx) * (x - j.tx) + (y - j.ty) * (y - j.ty) + (z - j.tz) * (z - j.tz));
                res.off_target = res.distance > (j.r.spawn_point ? 25.0 : 1.0);
                g_done.push_back(res);
                if (g_logged.fetch_add(1) < 8)
                    EMF_LOG(kMod, "teleport: entity %u moved: now at %.1f %.1f %.1f, %.1f m from the target (TeleportCount %d -> %d, %llu ms)", j.r.entity,
                            x, y, z, res.distance, j.count_before, c, static_cast<unsigned long long>(t - j.pushed_ms));
                it = g_jobs.erase(it);
                continue;
            }
            if (t - j.pushed_ms > 10000) {  // never a player left frozen: the Teleport off again, then failed
                j.state = 2;
                j.why = "the game did not move it within 10 s (its Teleport was taken off again)";
                EMF_LOG(kMod, "teleport: entity %u was not moved within 10 s: its Teleport is taken off again", j.r.entity);
            }
            ++it;
        }
        for (auto it = g_done.begin(); it != g_done.end();) {
            if (it->world == world) {
                now.push_back(*it);
                it = g_done.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (const Result& r : now) fn(r);
}

}  // namespace fktp
