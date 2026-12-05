-- (0.15.610) core/threat.lua M.taunt: a companion on top of a monster's threat table
-- texlua flamekit_native/notes/tests/threat_taunt_test.lua   (from the repo's top folder)
package.path = "flamekit/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end
local function slots(list)
  local t = {}
  for i = 1, 6 do t[i] = list[i] or { entityId = { id = 0 }, state = 0, aggro = 0 } end
  return { targets = t }
end
local aggro = {
  [100] = slots({ { entityId = { id = 1 }, state = 3, aggro = 80 } }),                      -- after the player (80)
  [101] = slots({ { entityId = { id = 1 }, state = 3, aggro = 80 }, { entityId = { id = 7 }, state = 3, aggro = 140 } }),
  [102] = slots({ { entityId = { id = 2 }, state = 3, aggro = 1 }, { entityId = { id = 3 }, state = 3, aggro = 1 },
    { entityId = { id = 4 }, state = 3, aggro = 1 }, { entityId = { id = 5 }, state = 3, aggro = 1 },
    { entityId = { id = 6 }, state = 3, aggro = 1 }, { entityId = { id = 8 }, state = 3, aggro = 1 } }),
}
local W = { get = function(self, c, id) return c == "DynamicAggro" and aggro[id] or nil end }
local T = require("core.threat")
local what, a = T.taunt(W, 100, 7)
check(what == "added" and a == 150, "a free slot: the hound added at the set 150 (the player at 80): " .. tostring(what) .. " " .. tostring(a))
check(aggro[100].targets[2].entityId.id == 7 and aggro[100].targets[2].state == 3, "slot 2: the hound, Alarmed")
check(aggro[100].targets[1].aggro == 80, "the player's slot untouched")
aggro[100].targets[1].aggro = 200  -- the player built his own threat
what, a = T.taunt(W, 100, 7)
check(what == "kept" and a == 150, "(owner 20:34) the player at 200: the hound stays at 150, the player can pull it: " .. tostring(a))
aggro[100].targets[2].aggro = 120  -- time lowered it
what, a = T.taunt(W, 100, 7)
check(a == 150, "fallen to 120: back to 150")
what, a = T.taunt(W, 101, 7)
check(what == "kept" and a == 150, "his slot at 140: raised to 150")
aggro[101].targets[2].aggro = 300  -- his bites raised it
what, a = T.taunt(W, 101, 7)
check(a == 300, "raised by his own hits to 300: left as it is")
check(T.taunt(W, 102, 7) == "full", "6 slots of the game's own: full, none pushed out")
check(T.taunt(W, 103, 7) == "none", "no threat table: none")
print(fails == 0 and "ALL PASSED (threat taunt)" or (fails .. " FAILED"))
