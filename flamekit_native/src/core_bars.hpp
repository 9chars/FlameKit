// core_bars.hpp (2026-12-04, owner 16:42-16:52): every monster keeps the game's own red health bar with its level over
// it. Owner 16:50: "when the monster first spawns in the red HP bar with level appears, after a couple seconds, the bar
// fades completely away"; 16:52 "it would be nice is ALL monsters had this hovering above them ..., not just raid
// monsters". The game shows an enemy's bar for a few seconds after its HealthBar.lastChange (keen::Time; a server-only
// component the game sets at the spawn and in its "healthbar" program at every hit). Once a second, on the server, every
// living monster (HealthBar and enemy AI: DynamicEnemy01BehaviorState, not Dead) gets lastChange = the world's time now
// (EMF's ecs_time_ns), so its bar stays up. Fields by name; switch "off core.bars".
#pragma once

namespace fkbars {
bool install();
void step(void* world);  // every world step (core_lua's on_tick); works on the server world once a second
}  // namespace fkbars
