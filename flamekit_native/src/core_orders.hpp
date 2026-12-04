// core_orders.hpp (2026-12-04, owner 11:06 "nodes first"): FlameKit's own enemy orders (emf.enemy_order /
// enemy_order_cancel / enemy_target), the way EMF 0.6.19 gives them. EMF's refuses every enemy on game build 1313305
// ("it has no enemy AI to send (DynamicAggro, SelectedTargets)": both types grew), so the raid monsters of Spawn Nodes
// were never sent at a player ("0 with an order").
#pragma once
#include <cstdint>
#include <string>

namespace fkorders {

// Finds the game's types and fields (once). False: logged why (EMF's orders are used then).
bool install();
bool available();
// An order: `enemy` goes for `target` (any entity with a place) until `seconds` pass (0: until it ends otherwise), the
// target or the enemy is gone or dead, or it is cancelled. Inside a server world callback only. 0 and `why` if refused.
uint32_t order(void* world, uint32_t enemy, uint32_t target, float seconds, bool allies, std::string* why);
bool cancel(uint32_t id);  // any thread; it ends at the next server step
uint32_t target_of(void* world, uint32_t enemy);  // its pick now (SelectedTargets slot 0), 0 = nothing
// Every server step (the server world's on_tick): every order written again, ended ones put back.
void step(void* world);

}  // namespace fkorders
