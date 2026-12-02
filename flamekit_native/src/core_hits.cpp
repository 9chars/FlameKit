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
#include <mutex>
#include <vector>

#include "core_hits.hpp"
#include "emf/emf.hpp"
#include "fk_hook.hpp"
#include "fk_sig.hpp"
#include "fk_switch.hpp"
#include "game_types.hpp"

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
    if (t_rules.empty()) return g_original(a, b, c, hit);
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
    for (const Rule& r : t_rules) {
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

}  // namespace

bool install() {
    static bool tried = false;
    if (tried) return g_ok;
    tried = true;
    if (fksw::off("core.hits")) {
        EMF_LOG(kMod, "hits before they land: off (\"off core.hits\" in fk_switches.txt)");
        return false;
    }
    const uintptr_t fn = sig::addr(sig::kApplyHit);
    if (!fn) {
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
        EMF_LOG(kMod, "hits before they land: OFF: applyHitToEntity does not read HitCandidate.healthChange (+%d) as on 1313305", O.health);
        return false;
    }
    g_hash_destructible = gt::hash(gt::find("keen::ecs::Destructible"));
    g_hash_combat = gt::hash(gt::find("keen::ecs::CombatFlags"));
    g_hash_health = gt::hash(gt::find("keen::ecs::Health"));
    if (!fkhook::install("applyHitToEntity (hit rules)", reinterpret_cast<void*>(fn), reinterpret_cast<void*>(&detour),
                         reinterpret_cast<void**>(&g_original))) {
        EMF_LOG(kMod, "hits before they land: OFF: applyHitToEntity could not be hooked");
        return false;
    }
    sig::note_used(sig::kApplyHit, true);
    g_ok = true;
    EMF_LOG(kMod, "hits before they land: ON (FlameKit's own hook on applyHitToEntity at +0x%llx; HitCandidate healthChange +%d, "
                  "flags +%d): hit rules work", static_cast<unsigned long long>(fn - reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))),
            O.health, O.flags);
    return true;
}

bool available() { return g_ok; }

uint32_t add(const Rule& r) {
    if (!g_ok) return 0;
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
