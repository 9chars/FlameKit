// core_orders.cpp (2026-12-04, owner 11:06 "nodes first"): FlameKit's own enemy orders. See core_orders.hpp.
//
// What an order does is EMF 0.6.19's v39 enemy order (EMF docs reference.md "v39: enemy orders"), on the game's own
// data found BY NAME in its type data (game_types), so a game update that moves fields does not break it again:
//  - the target is the enemy's pick: SelectedTargets.targets[0] targetEntityId and targetRootEntityId;
//  - DynamicAggro.allowTargetSwitches off (the game's picker does not change its mind);
//  - the target gets an Alarmed entry (AggroTarget state 3) with aggro 100 in DynamicAggro.targets (its own entry, a
//    free one, else the one with the least aggro);
//  - an enemy at rest (Idle, Investigate, ReturnHome, FleeHome, WaitAtHome, ReactToNoise, Patrol and its waits,
//    Roaming, Guard, MoveToMarker, Sleep) is put in Combat; one in an attack, a hit, a fall, spawning, dead or fleeing is
//    left as it is;
// at once and on every server step. EMF saw in game: with the pick alone a Vukah did not move, with the entry alone
// neither; in Combat it walked 30 m to its target.
// An order ends when its time is up, the enemy or the target is gone (no component / no place), the enemy is dead, it
// became tame (unless `allies`), on cancel, or with a new order on the same enemy. Then the switches go back on, the pick
// and the entry are cleared when they are still the target's, and an enemy left in Combat with nothing picked goes to
// Idle. Refused: not the server world, 0 or the same entity, a player (entity 1..0x3FF), no enemy AI (DynamicAggro,
// SelectedTargets, DynamicEnemy01BehaviorState), a boss (Boss, BossHealthBar), tame without `allies`, dead, a target
// without a place, 256 orders held. Nothing is saved. (0.15.588, Rule 0n) EMF's orders are never used: when these
// can't run, enemy orders are refused (logged).
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

#include "core_orders.hpp"
#include "emf/emf.hpp"
#include "fk_status.hpp"
#include "fk_switch.hpp"
#include "game_types.hpp"

namespace fkorders {
namespace {

constexpr const char* kMod = "flamekit core";
constexpr size_t kMaxOrders = 256;
constexpr uint8_t kAlarmed = 3;           // keen::ecs::AggroTargetState::Alarmed
constexpr uint8_t kIdle = 2, kDead = 3, kCombat = 6;  // keen::enemy01::State
// keen::enemy01::State values at rest (an order puts these in Combat)
constexpr uint8_t kRest[] = {2 /*Idle*/,        5 /*Investigate*/,      7 /*ReturnHome*/,  8 /*FleeHome*/,
                             9 /*WaitAtHome*/,  10 /*ReactToNoise*/,    11 /*Patrol*/,     12 /*TurnAfterPatrol*/,
                             13 /*WaitAfterPatrol*/, 15 /*Roaming*/,    20 /*Guard*/,      24 /*MoveToMarker*/,
                             25 /*Sleep*/};

struct Order {
    uint32_t id = 0;
    void* world = nullptr;
    uint32_t enemy = 0, target = 0;
    float seconds = 0;
    bool allies = false;
    uint64_t start_ms = 0;
    bool cancel = false;
};

bool g_ok = false;
// hashes of the components
uint32_t g_h_aggro = 0, g_h_sel = 0, g_h_state = 0, g_h_ct = 0, g_h_boss = 0, g_h_bossbar = 0, g_h_tame = 0;
// fields
int g_sel_targets = -1, g_ti_size = 0, g_ti_target = -1, g_ti_root = -1;
int g_ag_targets = -1, g_ag_count = 0, g_at_size = 0, g_at_entity = -1, g_at_state = -1, g_at_aggro = -1, g_ag_switch = -1;
int g_bs_state = -1;

std::mutex g_mx;
std::vector<Order> g_orders;
std::atomic<uint32_t> g_next{1};
uint32_t g_logged = 0;
uint64_t g_ended_gone = 0, g_ended_dead = 0, g_ended_time = 0, g_ended_cancel = 0, g_ended_tame = 0, g_combat_puts = 0;
uint64_t g_last_summary_ms = 0;

void* comp(void* world, uint32_t hash, uint32_t entity) {
    return world && hash && entity && emf::api() && emf::api()->get_component
               ? emf::api()->get_component(static_cast<EmfWorld*>(world), hash, entity, nullptr)
               : nullptr;
}
bool is_server(void* world) {
    return world && emf::api() && emf::api()->server_world && emf::api()->server_world() == world;
}
bool at_rest(uint8_t s) {
    for (uint8_t r : kRest)
        if (s == r) return true;
    return false;
}

// The writes (no C++ objects here: __try). Returns false if the game's memory faulted.
bool write_order(uint8_t* sel, uint8_t* ag, uint8_t* bs, uint32_t target, bool* put_in_combat) {
    __try {
        uint8_t* pick = sel + g_sel_targets;  // slot 0
        *reinterpret_cast<uint32_t*>(pick + g_ti_target) = target;
        *reinterpret_cast<uint32_t*>(pick + g_ti_root) = target;
        ag[g_ag_switch] = 0;
        uint8_t* slots = ag + g_ag_targets;
        int mine = -1, free_slot = -1, least = -1;
        float least_aggro = 0;
        for (int i = 0; i < g_ag_count; ++i) {
            uint8_t* s = slots + static_cast<size_t>(i) * g_at_size;
            const uint32_t e = *reinterpret_cast<uint32_t*>(s + g_at_entity);
            const uint8_t st = s[g_at_state];
            const float a = *reinterpret_cast<float*>(s + g_at_aggro);
            if (st != 0 && e == target) { mine = i; break; }
            if (st == 0 && free_slot < 0) free_slot = i;
            if (least < 0 || a < least_aggro) { least = i; least_aggro = a; }
        }
        const int use = mine >= 0 ? mine : free_slot >= 0 ? free_slot : least;
        if (use >= 0) {
            uint8_t* s = slots + static_cast<size_t>(use) * g_at_size;
            *reinterpret_cast<uint32_t*>(s + g_at_entity) = target;
            s[g_at_state] = kAlarmed;
            *reinterpret_cast<float*>(s + g_at_aggro) = 100.0f;
        }
        *put_in_combat = false;
        if (at_rest(bs[g_bs_state])) {
            bs[g_bs_state] = kCombat;
            *put_in_combat = true;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void undo_order(uint8_t* sel, uint8_t* ag, uint8_t* bs, uint32_t target) {
    __try {
        if (ag) {
            ag[g_ag_switch] = 1;
            uint8_t* slots = ag + g_ag_targets;
            for (int i = 0; i < g_ag_count; ++i) {
                uint8_t* s = slots + static_cast<size_t>(i) * g_at_size;
                if (*reinterpret_cast<uint32_t*>(s + g_at_entity) == target && s[g_at_state] != 0) {
                    s[g_at_state] = 0;
                    *reinterpret_cast<uint32_t*>(s + g_at_entity) = 0;
                    *reinterpret_cast<float*>(s + g_at_aggro) = 0.0f;
                }
            }
        }
        bool picked = false;
        if (sel) {
            uint8_t* pick = sel + g_sel_targets;
            if (*reinterpret_cast<uint32_t*>(pick + g_ti_target) == target) {
                *reinterpret_cast<uint32_t*>(pick + g_ti_target) = 0;
                *reinterpret_cast<uint32_t*>(pick + g_ti_root) = 0;
            }
            picked = *reinterpret_cast<uint32_t*>(pick + g_ti_target) != 0;
        }
        if (bs && !picked && bs[g_bs_state] == kCombat) bs[g_bs_state] = kIdle;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
uint8_t read_state(const uint8_t* bs) {
    __try {
        return bs[g_bs_state];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0xff;
    }
}
uint32_t read_pick(const uint8_t* sel) {
    __try {
        return *reinterpret_cast<const uint32_t*>(sel + g_sel_targets + g_ti_target);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// Ends an order: the enemy's switches back, its pick and entry cleared (when its components are still there).
void end_order(const Order& o) {
    undo_order(static_cast<uint8_t*>(comp(o.world, g_h_sel, o.enemy)), static_cast<uint8_t*>(comp(o.world, g_h_aggro, o.enemy)),
               static_cast<uint8_t*>(comp(o.world, g_h_state, o.enemy)), o.target);
}

// Why an order cannot hold now (nullptr: it can). Fills the enemy's components.
const char* check(void* world, uint32_t enemy, uint32_t target, bool allies, uint8_t** sel, uint8_t** ag, uint8_t** bs, int* kind) {
    *sel = static_cast<uint8_t*>(comp(world, g_h_sel, enemy));
    *ag = static_cast<uint8_t*>(comp(world, g_h_aggro, enemy));
    *bs = static_cast<uint8_t*>(comp(world, g_h_state, enemy));
    *kind = 0;
    if (!*sel || !*ag || !*bs) { *kind = 1; return "it has no enemy AI (DynamicAggro, SelectedTargets, DynamicEnemy01BehaviorState) or is gone"; }
    if (read_state(*bs) == kDead) { *kind = 2; return "it is dead"; }
    if (!allies && comp(world, g_h_tame, enemy)) { *kind = 3; return "it is a player's ally (tame)"; }
    if (!comp(world, g_h_ct, target)) { *kind = 1; return "the target has no place (gone)"; }
    return nullptr;
}

}  // namespace

bool install() {
    static bool tried = false;
    if (tried) return g_ok;
    tried = true;
    if (fksw::off("core.orders")) {
        fkstat::set("Enemy orders", false, fkstat::kSwitchedOff);
        EMF_LOG(kMod, "enemy orders: OFF (\"off core.orders\"): no enemy orders are given");
        return false;
    }
    auto hash_of = [](const char* q) { const gt::Type t = gt::find(q); return t ? gt::hash(t) : 0u; };
    g_h_aggro = hash_of("keen::ecs::DynamicAggro");
    g_h_sel = hash_of("keen::ecs::SelectedTargets");
    g_h_state = hash_of("keen::ecs::DynamicEnemy01BehaviorState");
    g_h_ct = hash_of("keen::ecs::CurrentTransform");
    g_h_boss = hash_of("keen::ecs::Boss");
    g_h_bossbar = hash_of("keen::ecs::BossHealthBar");
    g_h_tame = hash_of("keen::ecs::IsTame");
    g_sel_targets = gt::field("keen::ecs::SelectedTargets", "targets");
    g_ti_size = static_cast<int>(gt::size(gt::find("keen::ecs::TargetInfo")));
    g_ti_target = gt::field("keen::ecs::TargetInfo", "targetEntityId");
    g_ti_root = gt::field("keen::ecs::TargetInfo", "targetRootEntityId");
    g_ag_targets = gt::field("keen::ecs::DynamicAggro", "targets");
    g_ag_switch = gt::field("keen::ecs::DynamicAggro", "allowTargetSwitches");
    g_at_size = static_cast<int>(gt::size(gt::find("keen::ecs::AggroTarget")));
    g_at_entity = gt::field("keen::ecs::AggroTarget", "entityId");
    g_at_state = gt::field("keen::ecs::AggroTarget", "state");
    g_at_aggro = gt::field("keen::ecs::AggroTarget", "aggro");
    g_bs_state = gt::field("keen::ecs::DynamicEnemy01BehaviorState", "state");
    {
        const gt::Type ag = gt::find("keen::ecs::DynamicAggro");
        uint32_t off = 0;
        gt::Type ft = 0;
        if (ag && gt::member(ag, "targets", 7, &off, &ft)) g_ag_count = static_cast<int>(gt::elements(gt::resolve(ft)));
    }
    const bool fields = g_h_aggro && g_h_sel && g_h_state && g_h_ct && g_sel_targets >= 0 && g_ti_size > 0 && g_ti_target >= 0 &&
                        g_ti_root >= 0 && g_ag_targets >= 0 && g_ag_switch >= 0 && g_at_size > 0 && g_at_entity >= 0 &&
                        g_at_state >= 0 && g_at_aggro >= 0 && g_bs_state >= 0 && g_ag_count > 0 && g_ag_count <= 16 &&
                        g_ti_target + 4 <= g_ti_size && g_at_aggro + 4 <= g_at_size;
    if (!fields || !emf::api() || !emf::api()->get_component || !emf::api()->server_world) {
        fkstat::set("Enemy orders", false, fkstat::kNotAsExpected);
        EMF_LOG(kMod, "enemy orders: FlameKit's own OFF: the game's DynamicAggro / SelectedTargets / DynamicEnemy01BehaviorState "
                      "are not as expected (fields not found by name): no enemy orders are given");
        return false;
    }
    g_ok = true;
    fkstat::set("Enemy orders", true, "FlameKit's own");
    EMF_LOG(kMod, "enemy orders: FlameKit's own ON (pick SelectedTargets +0x%x, aggro list +0x%x of %d x %d bytes, switches +0x%x, "
                  "state +0x%x; the game's types by name)",
            g_sel_targets, g_ag_targets, g_ag_count, g_at_size, g_ag_switch, g_bs_state);
    return true;
}

bool available() { return g_ok; }

uint32_t order(void* world, uint32_t enemy, uint32_t target, float seconds, bool allies, std::string* why) {
    if (!g_ok) { *why = "FlameKit's enemy orders are off (see \"enemy orders:\" in the log)"; return 0; }
    if (!is_server(world)) { *why = "not the server world"; return 0; }
    if (!enemy || !target || enemy == target) { *why = "enemy and target must be two entities"; return 0; }
    if (enemy < 0x400) { *why = "the enemy is a player"; return 0; }
    if (!std::isfinite(seconds) || seconds < 0 || seconds > 86400) { *why = "seconds out of range (0..86400)"; return 0; }
    if (comp(world, g_h_boss, enemy) || comp(world, g_h_bossbar, enemy)) { *why = "it is a boss (its fight stays the game's)"; return 0; }
    uint8_t *sel, *ag, *bs;
    int kind;
    if (const char* no = check(world, enemy, target, allies, &sel, &ag, &bs, &kind)) { *why = no; return 0; }
    Order old{};
    bool had_old = false;
    Order o;
    {
        std::lock_guard<std::mutex> l(g_mx);
        for (size_t i = 0; i < g_orders.size(); ++i)
            if (g_orders[i].enemy == enemy) {  // a new order on the same enemy ends the old one
                old = g_orders[i];
                had_old = true;
                g_orders.erase(g_orders.begin() + static_cast<long>(i));
                break;
            }
        if (g_orders.size() >= kMaxOrders) { *why = "256 orders are held"; return 0; }
        o.id = g_next.fetch_add(1);
        if (!o.id) o.id = g_next.fetch_add(1);
        o.world = world;
        o.enemy = enemy;
        o.target = target;
        o.seconds = seconds;
        o.allies = allies;
        o.start_ms = GetTickCount64();
        g_orders.push_back(o);
    }
    if (had_old && old.target != target) end_order(old);
    bool combat = false;
    if (!write_order(sel, ag, bs, target, &combat)) {
        std::lock_guard<std::mutex> l(g_mx);
        for (size_t i = 0; i < g_orders.size(); ++i)
            if (g_orders[i].id == o.id) { g_orders.erase(g_orders.begin() + static_cast<long>(i)); break; }
        *why = "the enemy's data could not be written";
        return 0;
    }
    if (combat) ++g_combat_puts;
    if (g_logged < 5) {
        ++g_logged;
        EMF_LOG(kMod, "enemy orders: order %u: enemy %u goes for %u%s (FlameKit's own)", o.id, enemy, target, combat ? ", put in Combat" : "");
    }
    return o.id;
}

bool cancel(uint32_t id) {
    std::lock_guard<std::mutex> l(g_mx);
    for (Order& o : g_orders)
        if (o.id == id && !o.cancel) { o.cancel = true; return true; }
    return false;
}

uint32_t target_of(void* world, uint32_t enemy) {
    if (!g_ok) return 0;
    const auto* sel = static_cast<const uint8_t*>(comp(world, g_h_sel, enemy));
    return sel ? read_pick(sel) : 0;
}

void step(void* world) {
    if (!g_ok || !is_server(world)) return;
    std::vector<Order> now, ended;
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (g_orders.empty()) return;
        now = g_orders;
    }
    const uint64_t ms = GetTickCount64();
    std::vector<uint32_t> drop;
    for (const Order& o : now) {
        if (o.world != world) continue;
        const char* end = nullptr;
        if (o.cancel) { end = "cancel"; ++g_ended_cancel; }
        else if (o.seconds > 0 && ms - o.start_ms >= static_cast<uint64_t>(o.seconds * 1000.0f)) { end = "time"; ++g_ended_time; }
        uint8_t *sel = nullptr, *ag = nullptr, *bs = nullptr;
        int kind = 0;
        if (!end) {
            if (check(world, o.enemy, o.target, o.allies, &sel, &ag, &bs, &kind)) {
                end = "gone";
                if (kind == 2) ++g_ended_dead;
                else if (kind == 3) ++g_ended_tame;
                else ++g_ended_gone;
            }
        }
        if (end) {
            end_order(o);
            drop.push_back(o.id);
            continue;
        }
        bool combat = false;
        if (!write_order(sel, ag, bs, o.target, &combat)) { drop.push_back(o.id); ++g_ended_gone; continue; }
        if (combat) ++g_combat_puts;
    }
    size_t held = 0;
    {
        std::lock_guard<std::mutex> l(g_mx);
        for (uint32_t id : drop)
            for (size_t i = 0; i < g_orders.size(); ++i)
                if (g_orders[i].id == id) { g_orders.erase(g_orders.begin() + static_cast<long>(i)); break; }
        held = g_orders.size();
    }
    if (ms - g_last_summary_ms >= 60000) {
        g_last_summary_ms = ms;
        EMF_LOG(kMod, "enemy orders: %zu held; ended so far: %llu target or enemy gone, %llu enemy dead, %llu time up, %llu cancelled, "
                      "%llu tame; put in Combat %llu time(s)",
                held, static_cast<unsigned long long>(g_ended_gone), static_cast<unsigned long long>(g_ended_dead),
                static_cast<unsigned long long>(g_ended_time), static_cast<unsigned long long>(g_ended_cancel),
                static_cast<unsigned long long>(g_ended_tame), static_cast<unsigned long long>(g_combat_puts));
    }
}

}  // namespace fkorders
