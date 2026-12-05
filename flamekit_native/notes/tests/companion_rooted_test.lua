-- (0.15.608) companions leave rooted monsters (plants) alone: 07_fight's rooted() and fight_candidates()
-- texlua flamekit_native/notes/tests/companion_rooted_test.lua   (from the repo's top folder)
package.path = "flamekit/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end
local graphs = { [101] = "d0bb91dd-e7bf-48b9-86bb-b6e489de690f", [102] = "1b11fd9b-8b4d-42ce-a098-d3033ee1bddf" }
package.loaded["core.monster_print"] = { part = function(w, id, c, f) return graphs[id] end }
local logs = {}
local pos = { [1] = { 0, 0, 0 }, [7] = { 1, 0, 0 }, [101] = { 3, 0, 0 }, [102] = { 4, 0, 0 } }
local W = { tick = function() return 100 end, position = function(self, id) local p = pos[id] if p then return p[1], p[2], p[3] end end,
  get = function(self, c, id) if c == "NetworkHealth" then return { health = 50 } end end }
local env = setmetatable({ log = function(s) logs[#logs + 1] = s end, name_of = { [7] = "Skull Smasher" }, F = { SKIP_NEAR = 6 },
  SKIP_TICKS = 600, FIGHT_RANGE = 20, near_monsters = { [1] = { 101, 102 } }, threats = { [7] = { [101] = 90 } } }, { __index = _G })
local src = io.open("flamekit/features/companions/07_fight.lua"):read("a")
local a = src:find("ROOTED_GRAPHS = {", 1, true)
local b = src:find("\nend\n", src:find("function fight_candidates", a, true), true) + 4
local mon = src:find("function monster_alive", 1, true)
local mon_end = src:find("\nend\n", mon, true) + 4
assert(load(src:sub(mon, mon_end) .. src:sub(a, b), "fight", "t", env))()
check(env.rooted(W, 101) and env.rooted(W, 101):find("blue ground plant"), "the blue plant's kind is rooted")
check(env.rooted(W, 102) == false, "a Stinger is not")
local list = env.fight_candidates(W, 7, { player = 1 }, "Aggressive", 0, 0, 0, 1, 0, 0)
check(#list == 1 and list[1].id == 102, "candidates: the Stinger only, the plant (which hit him) left alone: " .. #list)
local said = 0
for _, l in ipairs(logs) do if l:find("leaves 101 alone") then said = said + 1 end end
env.fight_candidates(W, 7, { player = 1, rooted_said = { [101] = true } }, "Aggressive", 0, 0, 0, 1, 0, 0)
check(said == 1, "said once: " .. tostring(logs[1]))
print(fails == 0 and "ALL PASSED (companion rooted)" or (fails .. " FAILED"))
