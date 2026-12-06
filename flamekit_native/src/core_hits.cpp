// core_hits.cpp (2026-12-02, EMF replacement): FlameKit's own hits before they land, i.e. EMF's hit rules (lua.md
// "Hits": emf.hit_rule), done the way EMF did them on 1273043 - a hook on the game's applyHitToEntity that changes or
// drops the hit before the game applies it. On build 1313305 EMF's own hook is off ("the ApplyHitToEntity signature is
// not usable on this game build"), so Invincible Mode, the damage bonus, the dummy's harmless hits and every other rule
// did nothing since the game update (owner 16:12: "I want it fixed and working like it worked before").
//
// What was found (2026-12-02 16:25, 1313305 server exe; tools/re):
//  - applyHitToEntity is called by the ECS program impact_hit_conclusion (descriptor 0x141376550, update 0x140199010)
//    three times; its 4th argument is a keen::ecs::HitCandidate (a type in the game's reflection, 336 bytes): the code
//    reads targetId (+148), flags (+152), healthChange (+188), staminaChange (+192), impactId (+212), hitReaction
//    (+224), candidateType (+324), sendHitEvent (+332) there. So every field is taken from the reflection by NAME
//    (game_types.cpp), and the hook is only installed when the function really reads healthChange at that offset
//    (mov esi,[r13+off]: 41 8B B5 <off>).
//  - healthChange is NEGATIVE for damage: for a destructible the game computes min(health + change, health), and for an
//    actor it passes the change to its attribute code (attribute 0x8EB84995 = EMF_ATTR_HEALTH) and marks the killing
//    blow when health went from > 0 to <= 0. Healing has the flag WasHealing (bit 14) and a positive change.
//  - flags = keen::ecs::HitEventFlags (the bits EMF reports: 0 blocked, 1 parried, 3 crit, 5 backstab, 6 weakspot,
//    13 killing blow, 14 healing); damageTypes = keen::impact::DamageTypeNew bits; attackCategory = AttackCategory bits.
//  - The function returns nothing: a cancelled hit is simply not passed on (no damage, number, reaction, aggro, XP).
//
// Rules (lua.md): from / to (an entity, players, creatures, objects), crit / backstab / weakspot (only such hits),
// types, attack, healing (healing hits only; else damage hits only), then cancel, scale, add (after the scale),
// min_health (the target keeps at least that much). A damage hit never becomes a heal, nor a heal damage. Rules apply in
// id order; cancel wins. A hit passed up a target of several parts meets the rules once (the same HitCandidate again in
// the same thread is passed on as already decided). Fall, shroud, cold and drowning are not hits here (part 2).
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "core_attrs.hpp"
#include "core_hits.hpp"
#include "emf/emf.hpp"
#include "fk_hook.hpp"
#include "fk_sig.hpp"
#include "fk_switch.hpp"
#include "game_types.hpp"
#include "fk_status.hpp"

namespace fkhits {
namespace {
constexpr const char* kMod = "flamekit core";

using ApplyFn = void (*)(void*, void*, void*, void*);
ApplyFn g_original = nullptr;
std::atomic<bool> g_ok{false};

// the HitCandidate's fields, from the reflection
struct Offsets {
    int attacker = -1, source = -1, root_target = -1, target = -1, flags = -1, health = -1, stamina = -1, types = -1, attacks = -1,
        impact = -1, counter = -1, stamp = -1;
} O;
uint32_t g_hash_destructible = 0, g_hash_combat = 0, g_hash_health = 0;

std::mutex g_mx;
std::vector<std::pair<uint32_t, Rule>> g_rules;  // in id order
uint32_t g_next = 0;
std::atomic<uint32_t> g_gen{1};

int32_t rd32(const uint8_t* p, int off) {
    int32_t v;
    std::memcpy(&v, p + off, 4);
    return v;
}
void wr32(uint8_t* p, int off, int32_t v) { std::memcpy(p + off, &v, 4); }

void* comp(uint32_t hash, uint32_t entity) {
    EmfWorld* w = emf::api() && emf::api()->server_world ? emf::api()->server_world() : nullptr;
    return w && hash && entity && emf::api()->get_component ? emf::api()->get_component(w, hash, entity, nullptr) : nullptr;
}
// players are entity ids 1..0x3FF (EMF's docs); objects: Destructible and no CombatFlags; creatures: the rest
int kind_of(uint32_t e) {
    if (e >= 1 && e <= 0x3FF) return Rule::kPlayers;
    if (comp(g_hash_destructible, e) && !comp(g_hash_combat, e)) return Rule::kObjects;
    return Rule::kCreatures;
}
bool who_matches(int who, uint32_t id, uint32_t e1, uint32_t e2) {
    switch (who) {
        case Rule::kAny: return true;
        case Rule::kEntity: return e1 == id || (e2 && e2 == id);
        default: return (e1 && kind_of(e1) == who) || (e2 && e2 != e1 && kind_of(e2) == who);
    }
}
// the current health of the level that takes the hit: its Health attribute storage, slot 0 (bit 0 of +6: storage set)
bool health_of(uint32_t e, int64_t* out) {
    const auto* h = static_cast<const uint8_t*>(comp(g_hash_health, e));
    if (!h || !(h[6] & 1)) return false;
    uint16_t at;
    std::memcpy(&at, h + 4, 2);
    if (at < 8 || at > 36) return false;
    *out = rd32(h, at);
    return true;
}

// what the rules made of one hit (kept for the next call with the same HitCandidate: a target of several parts)
thread_local const void* t_last = nullptr;
thread_local int64_t t_last_stamp = 0;
thread_local uint32_t t_last_impact = 0, t_last_counter = 0, t_last_root = 0;
thread_local bool t_last_cancel = false;
thread_local uint32_t t_gen = 0;
thread_local std::vector<Rule> t_rules;

std::atomic<int> g_seen{0};

BeforeFn g_before[4] = {};  // FlameKit Native's own checks (add_before)
std::atomic<int> g_before_n{0};

void detour(void* a, void* b, void* c, void* hit) {
    auto* h = static_cast<uint8_t*>(hit);
    if (!h || !g_ok.load(std::memory_order_relaxed)) return g_original(a, b, c, hit);
    const int seen = g_seen.load(std::memory_order_relaxed);
    if (seen < 6) {  // the first hits, once: to check the layout in the log
        g_seen.fetch_add(1);
        EMF_LOG(kMod, "hits (check): attacker %u source %u target %u part %u flags 0x%x healthChange %d staminaChange %d types 0x%x attack 0x%x",
                rd32(h, O.attacker), rd32(h, O.source), rd32(h, O.root_target), rd32(h, O.target), rd32(h, O.flags), rd32(h, O.health),
                rd32(h, O.stamina), static_cast<unsigned>(*reinterpret_cast<const uint16_t*>(h + O.types)), static_cast<unsigned>(h[O.attacks]));
    }
    const uint32_t gen = g_gen.load(std::memory_order_acquire);
    if (t_gen != gen) {
        std::lock_guard<std::mutex> l(g_mx);
        t_rules.clear();
        for (const auto& r : g_rules) t_rules.push_back(r.second);
        t_gen = gen;
    }
    const int natives = g_before_n.load(std::memory_order_acquire);
    if (t_rules.empty() && !natives) return g_original(a, b, c, hit);
    int64_t stamp;
    std::memcpy(&stamp, h + O.stamp, 8);
    const uint32_t impact = static_cast<uint32_t>(rd32(h, O.impact)), counter = *reinterpret_cast<const uint16_t*>(h + O.counter);
    const uint32_t root_now = static_cast<uint32_t>(rd32(h, O.root_target));
    if (t_last == hit && t_last_stamp == stamp && t_last_impact == impact && t_last_counter == counter && t_last_root == root_now) {  // passed up: decided already
        if (t_last_cancel) return;
        return g_original(a, b, c, hit);
    }
    const uint32_t flags = static_cast<uint32_t>(rd32(h, O.flags));
    const bool healing = (flags >> 14) & 1;
    const uint32_t attacker = static_cast<uint32_t>(rd32(h, O.attacker)), source = static_cast<uint32_t>(rd32(h, O.source));
    const uint32_t root = static_cast<uint32_t>(rd32(h, O.root_target)), part = static_cast<uint32_t>(rd32(h, O.target));
    const uint16_t types = *reinterpret_cast<const uint16_t*>(h + O.types);
    const uint8_t attacks = h[O.attacks];
    int64_t amount = -static_cast<int64_t>(rd32(h, O.health));  // > 0 damage, < 0 healing (EMF's sign)
    int64_t stamina = -static_cast<int64_t>(rd32(h, O.stamina));
    bool cancel = false, changed = false;
    int64_t keep = -1;
    if (natives) {
        HitInfo hi;
        hi.attacker = attacker;
        hi.source = source;
        hi.target = root;
        hi.part = part;
        hi.flags = flags;
        hi.healing = healing;
        hi.health_change = rd32(h, O.health);
        for (int i = 0; i < natives && !cancel; ++i) cancel = g_before[i] && g_before[i](hi);
    }
    for (const Rule& r : t_rules) {
        if (cancel) break;
        if (!(r.kinds & 1)) continue;  // fall, shroud, cold, drowning only: not an entity hit
        if (r.healing != healing) continue;
        if ((r.crit && !((flags >> 3) & 1)) || (r.backstab && !((flags >> 5) & 1)) || (r.weakspot && !((flags >> 6) & 1))) continue;
        if (r.types && !(types & r.types)) continue;
        if (r.attacks && !(attacks & r.attacks)) continue;
        if (!who_matches(r.from, r.from_id, attacker, source == attacker ? 0 : source)) continue;
        if (!who_matches(r.to, r.to_id, root, part)) continue;
        if (r.cancel) {
            cancel = true;
            break;
        }
        if (r.scale != 1.0 || r.add) {
            amount = static_cast<int64_t>(std::llround(static_cast<double>(amount) * r.scale)) + r.add;
            if (!healing && amount < 0) amount = 0;  // damage never becomes a heal
            if (healing && amount > 0) amount = 0;   // nor a heal damage
            if (flags & 1) stamina = static_cast<int64_t>(std::llround(static_cast<double>(stamina) * r.scale));  // a blocked hit's stamina
            changed = true;
        }
        if (r.min_health >= 0 && r.min_health > keep) keep = r.min_health;
    }
    t_last = hit;
    t_last_stamp = stamp;
    t_last_impact = impact;
    t_last_counter = counter;
    t_last_root = root;
    t_last_cancel = cancel;
    if (cancel) return;
    if (keep >= 0 && !healing && amount > 0) {  // min_health: the level that takes the hit (the part, else the actor)
        int64_t cur = 0;
        if (health_of(part, &cur) || health_of(root, &cur)) {
            const int64_t most = cur - keep;
            if (amount > most) {
                amount = most > 0 ? most : 0;
                changed = true;
            }
        }
    }
    if (changed) {
        const int64_t hc = -amount, sc = -stamina;
        wr32(h, O.health, static_cast<int32_t>(hc < INT32_MIN ? INT32_MIN : hc > INT32_MAX ? INT32_MAX : hc));
        wr32(h, O.stamina, static_cast<int32_t>(sc < INT32_MIN ? INT32_MIN : sc > INT32_MAX ? INT32_MAX : sc));
    }
    g_original(a, b, c, hit);
}

int field(const char* name) { return gt::field("keen::ecs::HitCandidate", name); }

// ---- (2026-12-02 19:45) the game's damage without a hit: fall, shroud, cold, drowning (EMF's rule kinds) ----
// The game takes that health in its own programs, which write the Health attribute directly (1313305 server:
// fall_damage_infliction 0x14008b300 sets values[slot of health 0x8EB84995] and recomputes; fog_resistance_update,
// bodyheat_depletion and oxygen_update the same way): no HitCandidate. So FlameKit runs around each of those programs
// on the server world (hook_program pre and post): before, the health of every entity a rule of that kind protects
// (a player: entity ids 1-64 with PlayerState; or the rule's entity); after, what the program took is ruled as a hit
// would be (cancel: all given back; scale / add; min_health) and given back with the game's own attribute add
// (core_attrs.cpp), inside the program's run (it has Health to write). First 8 logged: "hits (fall): ...".
// (0.15.635, owner 2026-12-06 09:07 "it let me die from cold weather": the first 8 lines were all there was, so nothing
// showed what happened after them) Every player is watched, with or without a rule, and once a minute each player who
// lost health this way gets one line per kind: how often, how much was taken and given back, how much with no rule, and
// the lowest health seen. A give-back that fails is logged at once (at most 5 a minute).
struct EnvProg { const char* name; uint32_t bit; const char* kind; };
const EnvProg kEnv[] = {{"fall_damage_infliction", 1u << 1, "fall"}, {"fog_resistance_update", 1u << 2, "shroud"},
                        {"bodyheat_depletion", 1u << 3, "cold"}, {"oxygen_update", 1u << 4, "drowning"}};
std::atomic<bool> g_env_ok{false};
uint32_t g_hash_player = 0;
std::atomic<int> g_env_said{0};
struct EnvSnap { uint32_t e; int64_t health; };
// (0.15.635) the minute's numbers for one kind and one player
struct EnvStat {
    uint32_t times = 0, unruled = 0, failed = 0;
    int64_t taken = 0, back = 0, unruled_taken = 0, lowest = INT64_MAX;
};
std::mutex g_env_stat_mx;
std::map<std::pair<int, uint32_t>, EnvStat> g_env_stats;  // (kind, entity) -> this minute's numbers
uint64_t g_env_stat_due = 0;                              // GetTickCount64 of the next summary (under g_env_stat_mx)
uint32_t g_env_failed_said = 0;                           // FAILED lines this minute (under g_env_stat_mx)
thread_local std::vector<EnvSnap> t_env;
thread_local int t_env_prog = -1;
thread_local std::vector<Rule> t_env_rules;
thread_local uint32_t t_env_gen = 0;

bool server_run(void* ctx) {  // this run of the program is the server world's (job +0 storage, its +8 kind 0)
    if (!ctx) return false;
    auto* job = *static_cast<uint8_t**>(ctx);
    const uint8_t* storage = job ? *reinterpret_cast<uint8_t**>(job) : nullptr;
    return storage && storage[8] == 0;
}
void env_rules_now() {
    const uint32_t gen = g_gen.load(std::memory_order_acquire);
    if (t_env_gen == gen) return;
    std::lock_guard<std::mutex> l(g_mx);
    t_env_rules.clear();
    for (const auto& r : g_rules) t_env_rules.push_back(r.second);
    t_env_gen = gen;
}
// a rule of this kind for entity e (env damage has no attacker: a rule with a `from` never matches)
bool env_rule_for(const Rule& r, uint32_t bit, uint32_t e) {
    if (!(r.kinds & bit) || r.from != Rule::kAny || r.healing) return false;
    switch (r.to) {
        case Rule::kAny: return true;
        case Rule::kEntity: return r.to_id == e;
        case Rule::kPlayers: return e >= 1 && e <= 0x3FF && comp(g_hash_player, e);
        default: return false;  // creatures / objects: not looked at for these kinds
    }
}
void env_pre(void* ctx, void* user) {
    t_env.clear();
    t_env_prog = -1;
    if (!g_env_ok.load(std::memory_order_relaxed) || !server_run(ctx)) return;
    const int pi = static_cast<int>(reinterpret_cast<uintptr_t>(user));
    env_rules_now();
    const uint32_t bit = kEnv[pi].bit;
    for (const Rule& r : t_env_rules) {  // an entity a rule names (players are all watched below)
        if (!(r.kinds & bit) || r.from != Rule::kAny || r.healing || r.to != Rule::kEntity || !r.to_id) continue;
        if (r.to_id >= 1 && r.to_id <= 64 && comp(g_hash_player, r.to_id)) continue;
        int64_t h = 0;
        if (health_of(r.to_id, &h)) t_env.push_back({r.to_id, h});
    }
    // (0.15.635) every player, ruled or not: what the game takes without a rule goes into the minute's summary
    for (uint32_t e = 1; e <= 64; ++e) {
        int64_t h = 0;
        if (comp(g_hash_player, e) && health_of(e, &h)) t_env.push_back({e, h});
    }
    if (!t_env.empty()) t_env_prog = pi;
}
// (0.15.635) the minute's summary, one line per kind and player who lost health that way (caller holds g_env_stat_mx)
void env_summary_locked(uint64_t now) {
    g_env_stat_due = now + 60000;
    g_env_failed_said = 0;
    for (const auto& kv : g_env_stats) {
        const EnvStat& st = kv.second;
        const uint32_t ruled = st.times - st.unruled;
        char ruled_part[160] = "", unruled_part[160] = "", failed_part[64] = "";
        if (ruled)
            snprintf(ruled_part, sizeof ruled_part, "%u time(s) under a rule: %lld taken, %lld given back", ruled,
                     static_cast<long long>(st.taken - st.unruled_taken), static_cast<long long>(st.back));
        if (st.unruled)
            snprintf(unruled_part, sizeof unruled_part, "%s%u time(s) with NO rule: %lld taken", ruled ? "; " : "", st.unruled,
                     static_cast<long long>(st.unruled_taken));
        if (st.failed) snprintf(failed_part, sizeof failed_part, "; %u give-back(s) FAILED", st.failed);
        EMF_LOG(kMod, "hits (%s), the last minute: entity %u: %s%s%s; lowest health %lld", kEnv[kv.first.first].kind, kv.first.second,
                ruled_part, unruled_part, failed_part, static_cast<long long>(st.lowest));
    }
    g_env_stats.clear();
}
void env_post(void* ctx, void* user) {
    const int pi = static_cast<int>(reinterpret_cast<uintptr_t>(user));
    if (t_env_prog != pi || t_env.empty()) return;
    t_env_prog = -1;
    EmfWorld* w = emf::api() && emf::api()->server_world ? emf::api()->server_world() : nullptr;
    if (!w || !server_run(ctx)) return;
    const uint32_t bit = kEnv[pi].bit;
    for (const EnvSnap& s : t_env) {
        int64_t now = 0;
        if (!health_of(s.e, &now) || now >= s.health) continue;
        const int64_t took = s.health - now;
        int64_t amount = took, keep = -1;
        bool cancel = false, ruled = false;
        for (const Rule& r : t_env_rules) {
            if (!env_rule_for(r, bit, s.e)) continue;
            ruled = true;
            if (r.cancel) { cancel = true; break; }
            if (r.scale != 1.0 || r.add) {
                amount = static_cast<int64_t>(std::llround(static_cast<double>(amount) * r.scale)) + r.add;
                if (amount < 0) amount = 0;
            }
            if (r.min_health >= 0 && r.min_health > keep) keep = r.min_health;
        }
        if (cancel) amount = 0;
        if (keep >= 0 && s.health - amount < keep) amount = s.health > keep ? s.health - keep : 0;
        const int64_t back = ruled ? took - amount : 0;  // what the rules give back (negative: more taken)
        bool ok = true;
        if (back != 0)
            ok = fkattrs::add(w, s.e, 0x8EB84995u, static_cast<int32_t>(back < INT32_MIN ? INT32_MIN : back > INT32_MAX ? INT32_MAX : back));
        if (back != 0 && g_env_said.fetch_add(1) < 8)
            EMF_LOG(kMod, "hits (%s): entity %u lost %lld health in the game's %s: %lld given back%s%s", kEnv[pi].kind, s.e,
                    static_cast<long long>(took), kEnv[pi].name, static_cast<long long>(back), cancel ? " (cancel)" : "", ok ? "" : " - FAILED");
        std::lock_guard<std::mutex> l(g_env_stat_mx);
        EnvStat& st = g_env_stats[{pi, s.e}];
        ++st.times;
        st.taken += took;
        if (ruled) st.back += back; else { ++st.unruled; st.unruled_taken += took; }
        const int64_t after = ok ? now + back : now;
        if (after < st.lowest) st.lowest = after;
        if (!ok) {
            ++st.failed;
            if (g_env_failed_said++ < 5)
                EMF_LOG(kMod, "hits (%s): entity %u lost %lld health in the game's %s: giving back %lld FAILED (health %lld)", kEnv[pi].kind,
                        s.e, static_cast<long long>(took), kEnv[pi].name, static_cast<long long>(back), static_cast<long long>(now));
        }
    }
    t_env.clear();
    const uint64_t tick = GetTickCount64();
    std::lock_guard<std::mutex> l(g_env_stat_mx);
    if (g_env_stat_due == 0) g_env_stat_due = tick + 60000;
    else if (tick >= g_env_stat_due) env_summary_locked(tick);
}

}  // namespace

bool install() {
    static bool tried = false;
    if (tried) return g_ok;
    tried = true;
    if (fksw::off("core.hits")) {
        fkstat::set("Hit rules", false, fkstat::kSwitchedOff);
        EMF_LOG(kMod, "hits before they land: off (\"off core.hits\" in fk_switches.txt)");
        return false;
    }
    const uintptr_t fn = sig::addr(sig::kApplyHit);
    if (!fn) {
        fkstat::set("Hit rules", false, fkstat::kNotFound);
        EMF_LOG(kMod, "hits before they land: OFF: applyHitToEntity was not found in this game build (hit rules are refused)");
        return false;
    }
    O.attacker = field("rootSourceId");
    O.source = field("sourceId");
    O.root_target = field("rootTargetId");
    O.target = field("targetId");
    O.flags = field("flags");
    O.health = field("healthChange");
    O.stamina = field("staminaChange");
    O.types = field("damageTypes");
    O.attacks = field("attackCategory");
    O.impact = field("impactId");
    O.counter = field("hitCounter");
    O.stamp = field("timeStamp");
    const int* all[] = {&O.attacker, &O.source, &O.root_target, &O.target, &O.flags, &O.health, &O.stamina, &O.types, &O.attacks,
                        &O.impact, &O.counter, &O.stamp};
    for (const int* f : all)
        if (*f < 0) {
            fkstat::set("Hit rules", false, fkstat::kNotAsExpected);
            EMF_LOG(kMod, "hits before they land: OFF: keen::ecs::HitCandidate is not as expected in the game's types");
            return false;
        }
    // the function must read healthChange at that offset (mov esi,[r13+disp32] = 41 8B B5 <disp32>) in its first 0x1400 bytes
    bool reads = false;
    const auto* code = reinterpret_cast<const uint8_t*>(fn);
    for (int i = 0; i + 7 <= 0x1400 && !reads; ++i) {
        int32_t d;
        std::memcpy(&d, code + i + 3, 4);
        reads = code[i] == 0x41 && code[i + 1] == 0x8B && code[i + 2] == 0xB5 && d == O.health;
    }
    if (!reads) {
        fkstat::set("Hit rules", false, fkstat::kNotAsExpected);
        EMF_LOG(kMod, "hits before they land: OFF: applyHitToEntity does not read HitCandidate.healthChange (+%d) as on 1313305", O.health);
        return false;
    }
    g_hash_destructible = gt::hash(gt::find("keen::ecs::Destructible"));
    g_hash_combat = gt::hash(gt::find("keen::ecs::CombatFlags"));
    g_hash_health = gt::hash(gt::find("keen::ecs::Health"));
    if (!fkhook::install("applyHitToEntity (hit rules)", reinterpret_cast<void*>(fn), reinterpret_cast<void*>(&detour),
                         reinterpret_cast<void**>(&g_original))) {
        fkstat::set("Hit rules", false, "could not be hooked");
        EMF_LOG(kMod, "hits before they land: OFF: applyHitToEntity could not be hooked");
        return false;
    }
    sig::note_used(sig::kApplyHit, true);
    g_ok = true;
    fkstat::set("Hit rules", true);
    EMF_LOG(kMod, "hits before they land: ON (FlameKit's own hook on applyHitToEntity at +0x%llx; HitCandidate healthChange +%d, "
                  "flags +%d): hit rules work", static_cast<unsigned long long>(fn - reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))),
            O.health, O.flags);
    return true;
}

bool available() { return g_ok; }

bool add_before(BeforeFn fn) {
    if (!fn || !install()) return false;
    std::lock_guard<std::mutex> l(g_mx);
    const int n = g_before_n.load();
    if (n >= 4) return false;
    g_before[n] = fn;
    g_before_n.store(n + 1, std::memory_order_release);
    return true;
}

bool env_available() { return g_env_ok.load(); }

bool install_env() {
    static bool tried = false;
    if (tried) return g_env_ok;
    tried = true;
    if (fksw::off("core.hits.env")) {
        fkstat::set("Environment hits", false, fkstat::kSwitchedOff);
        EMF_LOG(kMod, "hits (fall, shroud, cold, drowning): off (\"off core.hits.env\")");
        return false;
    }
    if (!fkattrs::available()) {
        fkstat::set("Environment hits", false, "needs Attributes");
        EMF_LOG(kMod, "hits (fall, shroud, cold, drowning): OFF: they need FlameKit's attribute add (see \"attributes:\")");
        return false;
    }
    g_hash_health = gt::hash(gt::find("keen::ecs::Health"));
    g_hash_player = gt::hash(gt::find("keen::ecs::PlayerState"));
    if (!g_hash_health || !g_hash_player || !emf::api() || !emf::api()->hook_program) {
        fkstat::set("Environment hits", false, fkstat::kNotFound);
        EMF_LOG(kMod, "hits (fall, shroud, cold, drowning): OFF: Health / PlayerState or the program hooks are not there");
        return false;
    }
    std::string done, not_done;
    for (int i = 0; i < 4; ++i) {
        const bool ok = emf::api()->hook_program(kEnv[i].name, env_pre, env_post, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
        std::string& to = ok ? done : not_done;
        if (!to.empty()) to += ", ";
        to += kEnv[i].kind;
    }
    if (done.empty()) {
        fkstat::set("Environment hits", false, "could not be hooked");
        EMF_LOG(kMod, "hits (fall, shroud, cold, drowning): OFF: none of the game's programs could be hooked");
        return false;
    }
    g_env_ok = true;
    fkstat::set("Environment hits", true);
    EMF_LOG(kMod, "hits (fall, shroud, cold, drowning): ON for %s%s%s (FlameKit around the game's own programs; the give-back with the "
                  "game's attribute add)", done.c_str(), not_done.empty() ? "" : "; NOT: ", not_done.c_str());
    return true;
}

uint32_t add(const Rule& r) {
    if (!(r.kinds & 1) && (r.kinds & ~1u) && g_env_ok.load()) {  // fall / shroud / cold / drowning only: the env hooks suffice
    } else if (!g_ok) {
        return 0;
    }
    std::lock_guard<std::mutex> l(g_mx);
    const uint32_t id = ++g_next;
    g_rules.emplace_back(id, r);
    g_gen.fetch_add(1, std::memory_order_release);
    return id;
}

bool remove(uint32_t id) {
    std::lock_guard<std::mutex> l(g_mx);
    for (auto it = g_rules.begin(); it != g_rules.end(); ++it)
        if (it->first == id) {
            g_rules.erase(it);
            g_gen.fetch_add(1, std::memory_order_release);
            return true;
        }
    return false;
}

}  // namespace fkhits
