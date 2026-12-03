// core_hits.hpp (2026-12-02, EMF replacement): FlameKit's own "hits before they land" (EMF's hit rules), for game
// build 1313305 where EMF's hook is off ("the ApplyHitToEntity signature is not usable on this game build").
#pragma once
#include <cstdint>

namespace fkhits {

// A rule as lua.md "Hits" describes emf.hit_rule. kinds: bit 0 entity hits, 1 fall, 2 shroud, 3 cold, 4 drowning (the
// last four: the game's own damage without a hit; only `to`, cancel, scale, add and min_health count for them)
struct Rule {
    enum Who { kAny = 0, kEntity, kPlayers, kCreatures, kObjects };
    int from = kAny, to = kAny;
    uint32_t from_id = 0, to_id = 0;
    bool crit = false, backstab = false, weakspot = false, healing = false;
    uint16_t types = 0;   // a bit per keen::impact::DamageTypeNew (0: any)
    uint8_t attacks = 0;  // a bit per keen::impact::AttackCategory (0: any)
    bool cancel = false;
    double scale = 1.0;
    int64_t add = 0;
    int64_t min_health = -1;  // -1: none
    uint32_t kinds = 1;
};

// Hooks the game's applyHitToEntity (once; in every process: a game hosts a server world too). False: logged why.
bool install();
bool available();
// A rule's id (> 0), or 0 when the hook is not there.
uint32_t add(const Rule& r);
bool remove(uint32_t id);
// Whether damage of `kinds` beyond hits (fall, shroud, cold, drowning) can be ruled (FlameKit's hooks on those programs).
bool env_available();
// Hooks the game's fall / shroud / cold / drowning programs (once; after fkattrs::install: the give-back is the game's
// attribute add). False: logged why.
bool install_env();

}  // namespace fkhits
