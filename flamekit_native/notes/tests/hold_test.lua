-- core/hold.lua (0.15.724): a moving, turning structure whose pieces' updates reach the player's game late by
-- different amounts is drawn as one rigid thing, at an even pace; he, standing on it, stays put on it; a still one,
-- a piece not moving with it and a stopped one are left to the game.
-- texlua flamekit_native/notes/tests/hold_test.lua flamekit
local mod = arg[1] or "flamekit"
package.path = mod .. "/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end
local logs = {}
local M = 2 ^ 32
emf = { log = function(t) logs[#logs + 1] = t end, local_player = function() return 7 end }
local hold = dofile(mod .. "/core/hold.lua")

local function tf(x, y, z, yaw)
  return { position = { x = math.floor(x * M), y = math.floor(y * M), z = math.floor(z * M) },
           orientation = { x = 0, y = math.sin(yaw / 2), z = 0, w = math.cos(yaw / 2) } }
end
local RT, MC, SC = {}, {}, {}
local W = {
  get = function(_, comp, id)
    if comp == "RenderTransform" then return RT[id] end
    if comp == "MovementCollider" then return MC[id] end
    if comp == "ScaleComponent" or comp == "ModelComponent" then return SC[id] end
  end,
  entities = function() local l = { 7 } for id in pairs(RT) do if id ~= 7 then l[#l + 1] = id end end return l end,
}
-- the ship: 6 cubes at these places in its frame (m), turning and moving; 2000 a piece moving its own way; 3000 still
local OFF = { [2001] = { 0, 0, 0 }, [2002] = { 1, 0, 0 }, [2003] = { 0, 0, 1 }, [2004] = { 3, 1, 2 }, [2005] = { -2, 0, 4 }, [2006] = { 2, 0, -3 } }
local function pose(t) return 100 + 0.05 * t, 50 + 0.01 * t, 200 + 0.03 * t, 0.004 * t end  -- (a tick)
local function place(id, t)
  local x0, y0, z0, yaw = pose(t)
  local o = OFF[id]
  local c, s = math.cos(yaw), math.sin(yaw)
  return x0 + o[1] * c + o[3] * s, y0 + o[2], z0 - o[1] * s + o[3] * c, yaw
end
local LATE = { [2001] = 0, [2002] = 2, [2003] = 5, [2004] = 1, [2005] = 3, [2006] = 0 }  -- ticks its updates come late
for id in pairs(OFF) do SC[id] = {} end
SC[2000], SC[3000] = {}, {}
local function set(id, t, x, y, z, yaw)
  RT[id] = RT[id] or { transform = tf(x, y, z, yaw), interpolationSource = tf(x, y, z, yaw), interpolationTarget = tf(x, y, z, yaw) }
  local r = RT[id]
  local a = tf(x, y, z, yaw)
  r.interpolationTarget.position, r.interpolationTarget.orientation = a.position, a.orientation
  r.transform = tf(x, y, z, yaw)
  r.interpolationNewestTick = t
end
MC[7] = { results = { m_isSet = true, m_value = { attachmentEntityId = 2002 } } }
local real = os.clock
local tick = 1000
local pat = { 2, 2, 2, 3, 2 }
local worst, ok_me, drawn_steps, drawing = 0, true, {}, 0
for k = 1, 200 do
  os.clock = function() return 50 + k / 28 end
  tick = tick + pat[(k - 1) % #pat + 1]
  for id in pairs(OFF) do
    local t = tick - LATE[id]
    if k % (LATE[id] + 1) == 0 or k < 3 then set(id, t, place(id, t)) end  -- (late and sometimes skipped)
  end
  set(2000, tick, 120 + 0.2 * k, 50, 200, 0)  -- someone else's thing nearby
  set(3000, 5, 105, 50, 205, 0)               -- still
  do  -- he: 1 m above cube 2002, his update on time
    local x, y, z = place(2002, tick)
    set(7, tick, x, y + 1, z, 0)
  end
  hold.step(W)
  if k > 40 then
    -- every pair of ship cubes drawn at their true distance; turned alike
    local ref = RT[2001].interpolationTarget
    local yaw = 2 * math.atan(ref.orientation.y, ref.orientation.w)
    local c, s = math.cos(yaw), math.sin(yaw)
    for id, o in pairs(OFF) do
      local p = RT[id].interpolationTarget.position
      local ex = ref.position.x / M + o[1] * c + o[3] * s
      local ez = ref.position.z / M - o[1] * s + o[3] * c
      local ey = ref.position.y / M + o[2]
      worst = math.max(worst, math.abs(p.x / M - ex), math.abs(p.y / M - ey), math.abs(p.z / M - ez))
      local q = RT[id].interpolationTarget.orientation
      worst = math.max(worst, math.abs(q.y - ref.orientation.y))
    end
    local me = RT[7].interpolationTarget.position
    local cube = RT[2002].interpolationTarget.position
    if math.abs((me.y - cube.y) / M - 1) > 0.01 or math.abs(me.x - cube.x) / M > 0.01 then ok_me = false end
    drawn_steps[#drawn_steps + 1] = RT[2001].interpolationTarget.position.x / M
  end
end
check(worst < 0.002, string.format("moving and turning, updates late by 0 to 5 ticks: the cubes drawn as one (worst %.4f m)", worst))
check(ok_me, "he is drawn standing on his cube all along")
local lo, hi = math.huge, 0
for k = 2, #drawn_steps do local d = drawn_steps[k] - drawn_steps[k - 1] lo, hi = math.min(lo, d), math.max(hi, d) end
check(hi - lo < 0.02, string.format("drawn at an even pace: %.3f to %.3f m a step", lo, hi))
local x2000 = RT[2000].interpolationTarget.position.x / M
check(math.abs(x2000 - (120 + 0.2 * 200)) < 1e-6, "a thing moving its own way is left to the game")
check(RT[3000].interpolationTarget.position.x == math.floor(105 * M), "a still thing nearby is left alone")
local said = false
for _, l in ipairs(logs) do if l:find("hold: 6 pieces drawn as one", 1, true) then said = true end end
check(said, "logged: 6 pieces drawn as one")

-- it stops: no more updates; after QUIET the game's own drawing (nothing written)
local final = {}
for id in pairs(OFF) do local x, y, z, yaw = place(id, tick) set(id, tick, x, y, z, yaw) final[id] = RT[id].interpolationTarget.position.x end
for k = 1, 30 do
  os.clock = function() return 60 + k / 28 end
  for id in pairs(OFF) do RT[id].interpolationTarget.position.x = final[id] RT[id].transform.position.x = final[id] end
  hold.step(W)
end
local same = true
for id in pairs(OFF) do if RT[id].interpolationTarget.position.x ~= final[id] then same = false end end
check(same, "stopped: the cubes are where the server put them (not drawn any more)")
os.clock = real

print(fails == 0 and "ALL PASSED" or (fails .. " FAILED"))
os.exit(fails == 0 and 0 or 1)
