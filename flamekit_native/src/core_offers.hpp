// core_offers.hpp (2026-12-02, EMF replacement part 5): FlameKit's own emf.offer (E prompts), through the game's offer
// helpers in its teleport program's command buffer (core_teleport.cpp).
#pragma once
#include <cstdint>
#include <functional>
#include <string>

namespace fkoffers {

// (0.15.660, the Juke Box: owner 2026-12-11 16:21 "I just want it to be an E menu") an offer on something placed from
// the bag: the game's own E there is its Pick Up / Dismantle (the server's cursor, DismantleOverride). With this flag the
// offer also adds keen::ecs::DismantleOverride {overrideMethod true, method None}: that E is gone and FlameKit's offer
// has it (removed again with the offer).
constexpr uint32_t kTakesE = 4;

struct Options {
    uint32_t verb = 0;      // a loca tag id (0: "Use")
    uint32_t sequence = 0;  // an action sequence hash (0: Interaction_TouchDevice)
    uint32_t range = 0;     // metres (0: 32)
    uint32_t flags = 0;     // 1 low priority, 2 build mode, 4 takes E from the game's own Pick Up / Dismantle (kTakesE)
};

// Once, from the mod's load (after fktp::install): `used(world, player, entity)` when a player presses E on one of
// FlameKit's offers (on the server's event thread: hand it to the world's step). False: logged why.
bool install(const std::function<void(void* world, uint32_t player, uint32_t entity)>& used);
bool available();
// Puts the offer on `entity` of the server world (it shows after a step or two). False: refused (`why`).
bool offer(uint32_t entity, const Options& o, std::string* why);
bool remove(uint32_t entity);
// True while FlameKit's offer is on the entity (dropped when the entity is gone or lost it).
bool offered(uint32_t entity);
// Each server step (the world's thread): (19:15 live, no prompt showed) 3 s after an offer went in, what the entity
// holds is logged once (the offer's parts, the PlayerInRange tag the game's interaction_offer program needs).
void tick();

}  // namespace fkoffers
