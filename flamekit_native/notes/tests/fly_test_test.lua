-- features/fly_test.lua (the fly test, 0.15.680/0.15.687): admins only; a deck and n cubes spawned beside the player,
-- a few a step; nothing moves while boarding; then every piece's CurrentTransform follows the path (rise, circle), the
-- pieces keeping their places; a log line every 300 steps; on the server, the player who stands on a piece is carried
-- by the way asked (pos, net, all: his position moved; net also his NetworkMovementVelocity, all also his
-- LastTransform; default net); not when he stands elsewhere; the pieces spawned with a NetworkMovementVelocity, which
-- is their speed in the smooth turns (20 s plain, 20 s smooth); "off" removes them all.
-- texlua flamekit_native/notes/tests/fly_test_test.lua flamekit
local mod = arg[1] or "flamekit"
package.path = mod .. "/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end

local M = 2 ^ 32
local logs, replies, tells, spawned, destroyed, sender = {}, {}, {}, {}, {}, nil
local comps = { CurrentTransform = {}, NetworkMovementVelocity = {} }
local next_id = 100
local cmd
emf = {
  log = function(t) logs[#logs + 1] = t end,
  reply = function(t) replies[#replies + 1] = t end,
  tell = function(w, id, t) tells[#tells + 1] = t end,
  sender = function() return sender end,
  command = function(name, help, fn) cmd = fn end,
  spawn = function(w, guid, x, y, z, parts)
    next_id = next_id + 1
    if parts and parts.NetworkMovementVelocity then
      comps.NetworkMovementVelocity[next_id] = { speed = 0, direction = { x = 0, y = 0, z = 1 } }
    end
    spawned[#spawned + 1] = { id = next_id, guid = guid, x = x, y = y, z = z, parts = parts }
    comps.CurrentTransform[next_id] = { transform = { position = { x = math.floor(x * M), y = math.floor(y * M), z = math.floor(z * M) } } }
    return next_id
  end,
  destroy = function(w, id) destroyed[#destroyed + 1] = id comps.CurrentTransform[id] = nil return true end,
}
package.loaded["core.admins"] = { is = function(account, from) return type(from) == "table" and from.admin == true end }
-- the player (7) on the server: his movement components; what he stands on (MovementCollider)
local function player(on)
  comps.CurrentTransform[7] = { transform = { position = { x = 100 * M, y = 20 * M, z = -50 * M } } }
  comps.MovementCollider = { [7] = { results = { m_isSet = on ~= nil, m_value = { attachmentEntityId = on or 0 } } } }
  comps.LastTransform = { [7] = { transform = { position = { x = 100 * M, y = 20 * M, z = -50 * M } } } }
  comps.NetworkMovementVelocity[7] = { speed = 0, direction = { x = 0, y = 0, z = 0 } }
end
player(nil)
local W = {
  position = function(_, id) if id == 7 then return 100, 20, -50 end end,
  get = function(_, comp, id) local t = comps[comp] return t and t[id] or nil end,  -- (nil: not there, as the game's)
}
local function pos(id) return comps.CurrentTransform[id].transform.position end
-- (0.15.706) the server's clock: 1/60 s a step unless a test says otherwise
local now, step_len = 0, 1 / 60
local real_clock = os.clock
os.clock = function() return now end
local F = dofile(mod .. "/features/fly_test.lua")
os.clock = real_clock
local tick0 = F.tick
F.tick = function(w) now = now + step_len return tick0(w) end
F.setup({ guard = function(_, fn) return fn end })
check(cmd ~= nil, "the command is registered")

sender = { chat = true, entity = 7, admin = false }
cmd(W, { "10" })
check(#spawned == 0 and replies[#replies]:find("admins", 1, true), "not an admin: refused")

sender = { chat = true, entity = 7, admin = true }
cmd(W, { "4", "fly" })
check(replies[#replies]:find("pos, net, all", 1, true) and #spawned == 0, "an unknown way: refused")
cmd(W, { "10" })
check(replies[#replies]:find("10 cubes", 1, true) and replies[#replies]:find("carried: net", 1, true), "the answer: a deck and 10 cubes, carried by net")
F.tick(W)
check(#spawned == 11 and spawned[1].guid:find("^8e0b45c4") and spawned[2].guid:find("^b3af71d1"), "one step: the deck and 10 cubes spawned (20 a step at most)")
check(spawned[1].x == 106 and spawned[1].y == 20 and spawned[1].z == -50, "the deck 6 m east of the player, at his feet")
local grid = true
for k = 2, #spawned do
  local dx, dz = spawned[k].x - 106, spawned[k].z + 50
  if math.abs(dx) < 4 and math.abs(dz) < 4 then grid = false end
  if (dx - 1) % 2 ~= 0 or (dz - 1) % 2 ~= 0 then grid = false end
end
check(grid, "the cubes on a 2 m grid around the 8 m deck, none on it")
check(tells[#tells]:find("15 s to step on", 1, true), "told: the pieces are out, 15 s to step on")
for _ = 1, 60 * 14 do F.tick(W) end
check(pos(101).y == math.floor(20 * M), "boarding: nothing moved")
for _ = 1, 60 * 5 do F.tick(W) end
local y = pos(101).y / M
check(y > 21 and y < 24, "rising after boarding: the deck at " .. y)
check(pos(7).y == 20 * M, "standing on the ground: not carried")
local c = spawned[2]
check(math.abs(pos(c.id).y / M - y) < 1e-6, "a cube at the deck's height")

local netlog = false
for _, l in ipairs(logs) do if l:find("11 of 11 pieces spawned with a NetworkMovementVelocity", 1, true) then netlog = true end end
check(netlog, "the pieces spawned with a NetworkMovementVelocity")
check(comps.NetworkMovementVelocity[101].speed == 0 and tells[#tells]:find("pieces: plain", 1, true), "the first 20 s: plain, the pieces' speed 0")

-- he steps on the deck: carried by net (his position, his network speed)
comps.MovementCollider[7].results = { m_isSet = true, m_value = { attachmentEntityId = 101 } }
local y0 = pos(7).y
F.tick(W)
check(pos(7).y > y0 and comps.NetworkMovementVelocity[7].speed > 0, "on the deck: net, his position moved, his network speed set")
local has_log = false
for _, l in ipairs(logs) do if l:find("on the server he has CurrentTransform LastTransform NetworkMovementVelocity MovementCollider", 1, true) then has_log = true end end
check(has_log, "the server logs his movement components once")
for _ = 1, 60 * 20 do F.tick(W) end
local n = comps.NetworkMovementVelocity[101]
check(tells[#tells]:find("pieces: smooth", 1, true) and n.speed > 2 and n.speed < 4 and math.abs(n.direction.x ^ 2 + n.direction.y ^ 2 + n.direction.z ^ 2 - 1) < 1e-6,
  "after 20 s: smooth, every piece's network speed is the structure's (about 3 m/s), a unit direction")
check(comps.NetworkMovementVelocity[spawned[5].id].speed == n.speed, "a cube the same")
local ps = comps.NetworkMovementVelocity[7].speed
check(ps > 2 and ps < 4, "his network speed the platform's (not piled up)")
comps.MovementCollider[7].results = { m_isSet = true, m_value = { attachmentEntityId = 9999 } }
F.tick(W)
check(comps.NetworkMovementVelocity[7].speed < 1e-6, "stepping off: the platform's speed taken out of his network speed")
comps.MovementCollider[7].results = { m_isSet = true, m_value = { attachmentEntityId = 101 } }
for _ = 1, 60 * 20 do F.tick(W) end
check(comps.NetworkMovementVelocity[101].speed == 0 and tells[#tells]:find("pieces: plain", 1, true), "after 40 s: plain again")
comps.NetworkMovementVelocity[7] = nil
for _ = 1, 60 * 5 do F.tick(W) end
local refused = false
for _, l in ipairs(logs) do if l:find("the net write was refused", 1, true) then refused = true end end
check(refused, "a way his entity cannot take: logged once, nothing breaks")
local logged = false
for _, l in ipairs(logs) do if l:find("11 pieces (0 not moved), smooth: Lua", 1, true) and l:find("carried (net)", 1, true) then logged = true end end
check(logged, "the log: pieces, the Lua time of a step, how often he was carried")
local dx = pos(c.id).x / M - pos(101).x / M
check(math.abs(dx - (c.x - 106)) < 1e-6, "flying: the cube keeps its place on the deck")

cmd(W, { "off" })
check(#destroyed == 11 and replies[#replies]:find("11 pieces removed", 1, true), "off: all 11 removed")
F.tick(W)
check(#destroyed == 11, "nothing after off")
cmd(W, { "500" })
check(replies[#replies]:find("0 to 400", 1, true), "more than 400: refused")

-- one way only
player(nil)
cmd(W, { "0", "pos" })
check(replies[#replies]:find("carried: pos", 1, true), "pos only: said")
for _ = 1, 60 * 20 do F.tick(W) end
comps.MovementCollider[7].results = { m_isSet = true, m_value = { attachmentEntityId = spawned[#spawned].id } }
local b2 = pos(7).y
for _ = 1, 60 do F.tick(W) end
check(pos(7).y ~= b2 and comps.LastTransform[7].transform.position.y == 20 * M, "pos only: moved by his position, nothing else")
comps.MovementCollider[7].results = { m_isSet = true, m_value = { attachmentEntityId = 9999 } }
local b3 = pos(7).y
for _ = 1, 60 do F.tick(W) end
check(pos(7).y == b3, "standing on something not the test's: not carried")
cmd(W, { "off" })

-- (0.15.703) a material number: FlameKit's cube look of that material (not the deck)
player(nil)
local first = #spawned + 1
cmd(W, { "3", "250" })
check(replies[#replies]:find("drawn as material 250", 1, true) and replies[#replies]:find("carried: net", 1, true), "a material: said, the way stays net")
F.tick(W)
local deck, cube = spawned[first], spawned[first + 1]
check(deck.guid:find("^8e0b45c4") and cube.guid == "a9789d6e-e8d5-428b-a001-0100000000fa" and cube.parts.NetworkMovementVelocity ~= nil,
  "a material flight: the deck and FlameKit's cube look of material 250 (fa)")
check(cube.y == 19 and (cube.x - 106) % 2 == 1, "(0.15.704) the cube in the cell's middle, 1 m down (centred: its top at the deck's)")
cmd(W, { "off" })
cmd(W, { "3", "pos", "127" })
check(replies[#replies]:find("128 to 254", 1, true), "material 127: refused")
cmd(W, { "3", "pos", "255" })
check(replies[#replies]:find("128 to 254", 1, true), "material 255: refused")

-- (0.15.697) when FlameKit's cube cannot be spawned: the game's 2 m platform as before, said once
local real_spawn = emf.spawn
emf.spawn = function(w, guid, ...) if guid:find("^a9789d6e") then return nil end return real_spawn(w, guid, ...) end
first = #spawned + 1
cmd(W, { "1", "250" })
F.tick(W)
local fk = spawned[first + 1]
local fell = false
for _, l in ipairs(logs) do if l:find("FlameKit's cube could not be spawned", 1, true) then fell = true end end
check(fk.guid:find("^b3af71d1") and fk.y == 20 and (fk.x - 106) % 2 == 1 and fell, "no FlameKit cube: the game's platform at the cell's middle, said once")
emf.spawn = real_spawn
cmd(W, { "off" })

-- (0.15.703) look: FlameKit's plain cube and the looks asked for (default 4), still, in a row east
player(nil)
first = #spawned + 1
cmd(W, { "look" })
check(replies[#replies]:find("5 cubes", 1, true) and replies[#replies]:find("1: FlameKit's cube", 1, true) and replies[#replies]:find("5: material 196", 1, true),
  "look: the default four looks and the plain cube, told")
F.tick(W)
local L = {}
for k = first, #spawned do L[#L + 1] = spawned[k] end
check(#L == 13 and L[1].guid == "a9789d6e-e8d5-428b-a001-63460855e254" and L[2].guid == "a9789d6e-e8d5-428b-a001-010000000080" and
  L[3].guid == "a9789d6e-e8d5-428b-a001-010100000080" and L[4].guid == "a9789d6e-e8d5-428b-a001-010200000080" and
  L[11].guid == "a9789d6e-e8d5-428b-a001-0100000000c4" and L[13].guid == "a9789d6e-e8d5-428b-a001-0102000000c4",
  "look: the plain cube, then materials 128 .. 196, each 2 m, 1 m and 0.5 m")
check(L[1].x == 106 and L[2].x == 109 and L[11].x == 118 and L[1].z == -50 and L[3].x == 109 and L[3].z == -47 and L[4].z == -45,
  "look: east, 3 m apart, the 1 m cubes 3 m south, the 0.5 m ones 5 m")
check(L[1].y == 20 and L[2].y == 21 and L[3].y == 20.5 and L[4].y == 20.25, "look: standing on the ground (the looks centred)")
local y0 = pos(L[1].id).y
for _ = 1, 60 * 30 do F.tick(W) end
check(pos(L[1].id).y == y0 and #spawned == first + 12, "look: they stay still, nothing more spawned")
cmd(W, { "look", "213", "143" })
check(replies[#replies]:find("3 cubes", 1, true) and replies[#replies]:find("2: material 213", 1, true), "look with materials: those")
cmd(W, { "look", "12" })
check(replies[#replies]:find("128 to 254", 1, true), "look with material 12: refused")
cmd(W, { "off" })

-- (0.15.709) the path follows the steps (the engine's ticks), not the real time between them
player(nil)
cmd(W, { "0" })
F.tick(W)
local deck = spawned[#spawned]
for _ = 1, 60 * 15 do F.tick(W) end  -- boarding over
for _ = 1, 60 * 4 do F.tick(W) end
local y_even = pos(deck.id).y
cmd(W, { "off" })
cmd(W, { "0" })
F.tick(W)
deck = spawned[#spawned]
step_len = 1 / 30
for _ = 1, 60 * 15 + 60 * 4 do F.tick(W) end  -- (as many steps as the even flight had)
check(math.abs(pos(deck.id).y - y_even) / M < 1e-6, "steps 1/30 s apart: after the same number of steps, the same height (" .. pos(deck.id).y / M .. " / " .. y_even / M .. ")")
step_len = 1 / 60
local spaced = false
for _ = 1, 400 do F.tick(W) end
for _, l in ipairs(logs) do if l:find("ms apart (16.7 to 33.3)", 1, true) then spaced = true end end
check(spaced, "the log tells how far apart the steps came")
cmd(W, { "off" })

-- (0.15.707) the player's game: standing on a moving piece, how its updates arrive and how it is drawn, every 5 s
emf.local_player = function() return 7 end
local function wt() return { position = { x = 0, y = 0, z = 0 } } end
comps.RenderTransform = { [600] = { transform = { position = { x = 0, y = 0, z = 0 } }, interpolationSource = wt(), interpolationTarget = wt(),
  interpolationSourceTick = 5, interpolationNewestTick = 6 } }
comps.CurrentTransform[600] = { transform = { position = { x = 0, y = 0, z = 0 } } }
comps.MovementCollider[7].results = { m_isSet = true, m_value = { attachmentEntityId = 600 } }
local real = os.clock
local tnow = 0
os.clock = function() return tnow end
local nl = #logs
for k = 0, 60 * 5 + 1 do
  tnow = k / 60
  if k % 3 == 0 then comps.CurrentTransform[600].transform.position.x = k * M / 100 end  -- 20 updates a s
  comps.RenderTransform[600].transform.position.x = (k - k % 2) * M / 100  -- drawn moving every other step
  F.client_tick(W)
end
os.clock = real
local line
local draws = {}
for k = nl + 1, #logs do
  if logs[k]:find("fly_test (game): on ", 1, true) then line = logs[k] end
  if logs[k]:find("fly_test (game) draw ", 1, true) then draws[#draws + 1] = logs[k] end
end
check(line and line:find("fly_test (game): on 600 for 5.0 s: 100 updates from the server (20.0 a s, 50 ms apart", 1, true) and
  line:find("steps not moved", 1, true) and line:find("0.000 to 0.020", 1, true), "game: the arrivals and the drawn moves logged: " .. tostring(line))
comps.MovementCollider[7].results = { m_isSet = false, m_value = { attachmentEntityId = 0 } }
F.client_tick(W)
check(#draws == 40 and draws[1]:find("draw 1/1 600", 1, true) and draws[1]:find("piece cur 0.000,0.000 ren", 1, true) and draws[1]:find("ticks 5/6", 1, true)
  and draws[40]:find("draw 1/40", 1, true), "(0.15.708) game: 40 steps of the drawing logged once it moves: " .. #draws .. " " .. tostring(draws[#draws]))
local nl2 = #logs
check(#logs == nl2, "game: off the piece, nothing")

-- (0.15.710) the smoothing in the player's game: a piece whose updates bring 2 or 3 ticks (0.05 m a tick) is drawn
-- moving the same each step, and he on it gets the same correction (stays 1 m from it)
do
  local function wt2(x) return { position = { x = x, y = 0, z = 0 } } end
  comps.MovingPlatform = { [700] = {} }
  comps.DoNotSave = { [700] = {} }
  comps.CurrentTransform[700] = { transform = { position = { x = 0, y = 0, z = 0 } } }
  comps.RenderTransform[700] = { transform = wt2(0), interpolationSource = wt2(0), interpolationTarget = wt2(0), interpolationSourceTick = 0, interpolationNewestTick = 0 }
  comps.RenderTransform[7] = { transform = wt2(M), interpolationSource = wt2(M), interpolationTarget = wt2(M), interpolationSourceTick = 0, interpolationNewestTick = 0 }
  -- (0.15.711) 701: a piece without MovingPlatform / DoNotSave in his game, 5 m away, moving with 700
  comps.RenderTransform[701] = { transform = wt2(5 * M), interpolationSource = wt2(5 * M), interpolationTarget = wt2(5 * M), interpolationSourceTick = 0, interpolationNewestTick = 0 }
  comps.MovementCollider[7].results = { m_isSet = true, m_value = { attachmentEntityId = 700 } }
  W.entities = function() local l = {} for k = 1, 500 do l[k] = 1000 + k end l[#l + 1] = 700 l[#l + 1] = 7 l[#l + 1] = 701 return l end
  local tick, pat, drawn, gap, drawn2 = 100, { 2, 2, 2, 3, 2, 2, 2, 2, 3 }, {}, {}, {}
  local real2 = os.clock
  for k = 1, 160 do
    os.clock = function() return 100 + k / 28 end
    local prev = tick
    tick = tick + pat[(k - 1) % #pat + 1]
    for _, id in ipairs({ 700, 7, 701 }) do
      local r = comps.RenderTransform[id]
      local base = id == 7 and M or id == 701 and 5 * M or 0
      r.interpolationSource.position.x = base + math.floor(prev * 0.05 * M)  -- (as the engine: from the last update to the new one)
      r.interpolationTarget.position.x = base + math.floor(tick * 0.05 * M)
      r.interpolationSourceTick, r.interpolationNewestTick = prev, tick
    end
    F.client_tick(W)
    drawn[k] = comps.RenderTransform[700].interpolationTarget.position.x / M
    drawn2[k] = comps.RenderTransform[701].interpolationTarget.position.x / M
    gap[k] = (comps.RenderTransform[7].interpolationTarget.position.x - comps.RenderTransform[700].interpolationTarget.position.x) / M
  end
  os.clock = real2
  local lo, hi, raw_lo, raw_hi = math.huge, 0, 0.10, 0.15
  for k = 60, 160 do local d = drawn[k] - drawn[k - 1] lo, hi = math.min(lo, d), math.max(hi, d) end
  check(hi - lo < 0.02 and lo > 0.09 and hi < 0.13, string.format("smooth: drawn steps %.3f to %.3f m (the updates %.2f to %.2f)", lo, hi, raw_lo, raw_hi))
  local lo2, hi2 = math.huge, 0
  for k = 100, 160 do local d = drawn2[k] - drawn2[k - 1] lo2, hi2 = math.min(lo2, d), math.max(hi2, d) end
  check(hi2 - lo2 < 0.02 and lo2 > 0.09, string.format("smooth: a piece found by moving with his (no MovingPlatform here) drawn evenly too: %.3f to %.3f", lo2, hi2))
  local same = true
  for k = 60, 160 do if math.abs(gap[k] - 1) > 1e-6 then same = false end end
  check(same, "smooth: he is drawn 1 m from the piece all along (the same correction)")
  local found = false
  for _, l in ipairs(logs) do if l:find("moving pieces to draw evenly", 1, true) then found = true end end
  check(found, "smooth: the pieces found, said")
  local said = false
  for _, l in ipairs(logs) do if l:find("fly_test (game) smooth: on 700, 150 steps: drawn move", 1, true) then said = true end end
  check(said, "smooth: how evenly it is drawn, logged")
end

print(fails == 0 and "ALL PASSED" or (fails .. " FAILED"))
os.exit(fails == 0 and 0 or 1)
