-- (0.15.621) core/dive.lua: a Fast Dive landing is the game's boom only (owner 2026-12-05 10:51: no crater, no damage)
-- texlua flamekit_native/notes/tests/fastdive_boom_test.lua   (from the repo's top folder)
package.path = "flamekit/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end

local spawns, rules, removed, damaged = {}, 0, 0, 0
emf = {
  spawn = function(world, guid, x, y, z, comps) spawns[#spawns + 1] = { guid = guid, x = x, y = y, z = z, comps = comps } return 900 + #spawns end,
  hit_rule = function(r) rules = rules + 1 return rules end,
  hit_rule_remove = function() removed = removed + 1 end,
  damage = function() damaged = damaged + 1 return true end,
  log = function() end,
  local_player = function() return 0 end,
}
package.loaded["core.fall_guard"] = { step = function() end }

local tick, state, py, vy = 1000, 2, 500, -30
local imp = { impulses = {} }
for k = 1, 4 do imp.impulses[k] = { impulse = { x = 0, y = 0, z = 0 }, endTime = 0 } end
local W = {
  tick = function() return tick end,
  is_server = function() return true end,
  position = function() return 10, py, 20 end,
  get = function(self, c)
    if c == "DynamicLocomotion" then return { state = state } end
    if c == "Impulse" then return imp end
    if c == "Velocity" then return { velocity = { y = vy } } end
    if c == "DynamicFallDamage" then return { fallStartAltitude = py } end
    if c == "PlayerInput" then return { fromClient = { movementStick = { y = 0 } } } end
    return nil
  end,
}
local D = require("core.dive")

-- a free-fall dive (above the altitude, falling) and its landing, with the player's boom setting
local function dive_and_land(boom)
  local s = {}
  state, py, vy = 2, 1500, -30
  local opts = { speed = 10, boom = boom, auto = 1000 }
  tick = tick + 1
  D.step(W, 1, s, opts)  -- the highest point
  py = 1470; tick = tick + 1
  local what = D.step(W, 1, s, opts)
  state, py, vy = 0, 300, 0; tick = tick + 1
  local landed = D.step(W, 1, s, opts)
  return what, landed, s
end

local what, landed, s = dive_and_land(1)
check(what == "dive", "a free fall above 1000 m dives: " .. tostring(what))
check(landed == "landed" and s.landed_with == "on", "landed, boom on: " .. tostring(landed) .. " " .. tostring(s.landed_with))
check(#spawns == 1 and spawns[1].guid == "896758dd-f2d5-4e26-89f0-a4856f489e77", "one spawn, the MeteoricDescent boom: " .. #spawns)
check(spawns[1] and spawns[1].comps == nil, "spawned as the game's own (no faction, no scale)")
check(spawns[1] and spawns[1].x == 10 and math.abs(spawns[1].y - 300.2) < 1e-6 and spawns[1].z == 20, "at the landing, 0.2 m up")
check(rules == 1, "the diver's 1.5 s shield set")
tick = tick + 100
D.tick(W)
check(removed == 1, "the shield removed after 1.5 s")

spawns = {}
what, landed, s = dive_and_land(0)
check(landed == "landed" and s.landed_with == "off", "boom off: landed, nothing: " .. tostring(s.landed_with))
check(#spawns == 0 and rules == 1, "boom off: no spawn, no shield")

spawns = {}
what, landed, s = dive_and_land(nil)
check(#spawns == 1, "no setting sent: the boom (the default)")

check(damaged == 0, "nothing damaged (emf.damage never called)")
check(D.LANDINGS == nil and D.blast == nil and D.MARGIN == nil and D.in_base == nil, "no crater sizes, rings, base margins left")
check(package.loaded["core.bases"] == nil, "core/bases.lua is not loaded")
print(fails == 0 and "ALL PASSED (fast dive boom)" or (fails .. " FAILED"))
