-- features/fly_test.lua (0.15.680, a TEST, not a feature): can a structure of cubes fly smoothly, and at what cost?
--
-- (owner 2026-12-13 07:40 Fortnite LEGO's "dynamic block": a block you steer and fly, and what is built on it comes
-- along; 07:43 "the goal is buildable structures we can fly and move around in"; 08:05 "why couldnt you build with small
-- cubes?"; 08:08 "yeah I guess and test to see if its possible performance wise".) The game's built pieces are terrain
-- and cannot move; the game's own moving platforms can (HANDOFF 2026-12-13 RESEARCH: keen::ecs::MovingPlatform +
-- InertialFrame: who stands on one is carried). This spawns the game's own test platforms and moves them:
--
--   /flamekit.flytest [n] [way]   (admins, chat) a deck (Collider_Prototype_MovingPlatform_8m) 6 m east of you at your
--                           feet, and n cubes (Collider_Prototype_MovingPlatform_2m, default 40, at most 400) laid out as
--                           a floor around it, 2 m apart. 15 s to step on; then they rise 4 m and fly a slow circle of
--                           15 m (3 m/s) with a gentle bob, for 3 minutes, then come back down where they started.
--                           `way`: how you are carried (THE CARRY: pos, net, all; default net).
--   /flamekit.flytest off   everything it spawned goes.
--
-- Each server step every piece's CurrentTransform is written (the game sends transforms to the games and they smooth
-- them: 08:23 "it seems smooth"). Every 5 s a line in the log: pieces, the Lua time of a step (mean, most). The pieces
-- are the game's DoNotSave templates: a restart takes them away too. Uses only core modules (rule 0b).
--
-- THE CARRY (08:23: "it wasn't "bound" to the structure so it kept sliding underneath me away"). What did not carry:
--   0.15.681 the platforms' LastTransform and InertialFrame written on the server (the game resets InertialFrame);
--   0.15.682-686 anything in the player's OWN game: his entity there has only CurrentTransform, RenderTransform,
--            NetworkMovementVelocity and MovementCollider (686's log), so writes to his InertialFrame, Velocity,
--            MovementVector or DynamicLocomotion there fail, and his CurrentTransform there is overwritten: his game
--            shows what the server sends (NetworkMovementVelocity), his movement is worked out on the SERVER.
-- So now (0.15.687) on the server, each step the player who started the test stands on one of its pieces (his
-- MovementCollider.results.attachmentEntityId there), by the step's move of the structure:
--   frame, vel, input   his InertialFrame.lastDeltaPosition / Velocity / DynamicLocomotion.inputVelocity: no carry
--   pos     his CurrentTransform += the move: CARRIED
-- Once, when he first stands on it, the server logs which movement components his entity has there. The way now is
-- told in his chat when it changes; a refused write is logged once.
-- (0.15.688) 11:33 "the last way seemed to be the only way that worked" (pos: on it 300 of 300 steps); 11:40 "it was
-- slightly jittery, but not unbearable ... it would be nice to smooth it out a bit if possible. I did not feel any
-- rubber-banding". His game draws him from what the server sends: his position and NetworkMovementVelocity {speed,
-- direction}, with which it guesses where he is between updates. The carry moved his position but not that speed, so
-- between updates his game guessed him standing still and the next update pulled him along: the jitter, likely. Now
-- three ways that all move his position (the frame, vel and input ways are gone: no carry):
--   pos     his CurrentTransform += the move (as 0.15.687)
--   net     the same, and the platform's speed added into his NetworkMovementVelocity
--   all     the same as net, and his LastTransform moved too (his own step's move then reads as his alone)
-- (0.15.689) 12:20 "all tests seem to suffer from the same small jerk type motion. the character and the platform are
-- in sync, so the platform is jerking too. test #2 seemed the best": net is now the way (no cycle of ways). The jerk
-- is the platform's own: his game draws a piece between the transforms the server sends, and a piece has no speed to
-- guess with (the game's moving creatures do: NetworkMovementVelocity). So the pieces are spawned with a
-- NetworkMovementVelocity, and the flight takes turns, 20 s each from the start of the flight, told in his chat:
--   plain   the pieces' NetworkMovementVelocity left at 0 (as before)
--   smooth  each step every piece's NetworkMovementVelocity = the structure's speed
-- And his game MEASURES the jerk: each step it stands him on something that moved, the length of that move; every 2 s
-- a line in his game's log: mean step, its spread (standard deviation / mean) and the steps over 1.8 x the mean.
-- (Owner 08:37, a screenshot: copies of pieces left in the air; 08:49 "the further away I get from it, the less updates
-- it sends me ... while I'm on the ship, everything updates cleanly".)

local admins = require("core.admins")

local F = { id = "fly_test", title = "Fly Test" }  -- no panel
local kit

local DECK = "8e0b45c4-3a16-4359-89ef-065aa16890bb"  -- Collider_Prototype_MovingPlatform_8m
local CUBE = "b3af71d1-1b95-4b80-b65f-ed35ba3d6645"  -- Collider_Prototype_MovingPlatform_2m
local M = 2 ^ 32           -- the game's position unit per metre
local BOARD_S = 15         -- seconds to step on
local RISE_S, RISE_M = 8, 4
local RADIUS, SPEED = 15, 3
local FLY_S = 180
local SPAWN_PER_STEP = 20
local STEP_S = 1 / 60
local WAYS = { "pos", "net", "all" }
local WAY_OK = {}
for _, w in ipairs(WAYS) do WAY_OK[w] = true end
local PHASE_S = 20  -- seconds of each piece mode (plain, smooth) in turn
local NET0 = { NetworkMovementVelocity = { speed = 0, direction = { x = 0, y = 0, z = 1 } } }
local G = { last = nil, att = nil, steps = {}, log_at = 0 }  -- the player's game: the jerk measured

-- the test: { world, who, x0, y0, z0, way, pieces = {{id, dx, dz}}, mine = {id -> true}, todo = {...}, t, stats,
-- looked, refused = {way -> true}, carried, steps_on, net_written, phase, net_parts (pieces spawned with
-- NetworkMovementVelocity) }
local T = nil

local function say(text)
  emf.log("fly_test: " .. text)
  pcall(emf.reply, "flamekit.flytest: " .. text)
end

local function tell(text)
  emf.log("fly_test: " .. text)
  if T and T.who then pcall(emf.tell, T.world, T.who, "Fly test: " .. text) end
end

local function clear(world)
  if not T then return 0 end
  local n = 0
  for _, p in ipairs(T.pieces) do
    if pcall(emf.destroy, world, p.id) then n = n + 1 end
  end
  T = nil
  return n
end

-- The cells of the cube floor around the deck (2 m cells; the 8 m deck takes the middle 4 x 4: cells -2..1), nearest
-- first: n of {i, j}, the cell's middle at (2i + 1, 2j + 1) m from the deck's.
local function cells(n)
  local all = {}
  local r = 2
  while (2 * r) ^ 2 - 16 < n do r = r + 1 end
  for i = -r, r - 1 do
    for j = -r, r - 1 do
      if not (i >= -2 and i <= 1 and j >= -2 and j <= 1) then
        all[#all + 1] = { i, j, math.max(math.abs(i + 0.5), math.abs(j + 0.5)) + 0.01 * (math.abs(i + 0.5) + math.abs(j + 0.5)) }
      end
    end
  end
  table.sort(all, function(a, b) return a[3] < b[3] end)
  local cut = {}
  for k = 1, n do cut[k] = { all[k][1], all[k][2] } end
  return cut
end

local function command(world, args)
  local who = emf.sender()
  local chat = type(who) == "table" and who.chat == true
  if not admins.is(chat and who.account or nil, who) then say("only FlameKit admins can use it.") return end
  if args[1] == "off" then
    say(string.format("%d pieces removed.", clear(world)))
    return
  end
  if not chat or not who.entity then say("type it in the game's chat (it starts beside you).") return end
  local n = math.floor(tonumber(args[1]) or 40)
  if n < 0 or n > 400 then say("n must be 0 to 400.") return end
  local way = args[2] or "net"
  if not WAY_OK[way] then say("the way is " .. table.concat(WAYS, ", ") .. " (none: net).") return end
  clear(world)
  local x, y, z = world:position(who.entity)
  if not x then say("where are you? (no position)") return end
  x = x + 6
  T = { world = world, who = who.entity, x0 = x, y0 = y, z0 = z, way = way, pieces = {}, mine = {}, todo = {}, t = -1,
        stats = { n = 0, sum = 0, most = 0 }, refused = {}, carried = 0, steps_on = 0, net_parts = 0 }
  T.todo[1] = { guid = DECK, dx = 0, dz = 0 }
  for _, c in ipairs(cells(n)) do T.todo[#T.todo + 1] = { guid = CUBE, dx = c[1] * 2 + 1, dz = c[2] * 2 + 1 } end
  say(string.format("a deck and %d cubes 6 m east of you (carried: %s); %d s to step on, then they fly.", n, way, BOARD_S))
end

-- Where the structure's middle is at time t (s from the end of boarding): rise, a circle with a bob, then back down.
local function path(t)
  if t <= 0 then return 0, 0, 0 end
  if t < RISE_S then return 0, RISE_M * (t / RISE_S), 0 end
  local f = t - RISE_S
  if f < FLY_S then
    local a = f * SPEED / RADIUS
    return RADIUS * math.sin(a), RISE_M + 2 * math.sin(f * 0.4), RADIUS * (1 - math.cos(a))
  end
  local back = f - FLY_S  -- down where it started, in RISE_S
  local a = FLY_S * SPEED / RADIUS
  local k = math.max(0, 1 - back / RISE_S)
  return RADIUS * math.sin(a) * k, (RISE_M + 2 * math.sin(FLY_S * 0.4)) * k, RADIUS * (1 - math.cos(a)) * k
end

local function has(world, comp, id)
  local ok, v = pcall(world.get, world, comp, id)
  return ok and v ~= nil
end

local LOOK = { "CurrentTransform", "LastTransform", "Velocity", "InertialFrame", "MovementVector", "DynamicLocomotion",
  "PlayerLocomotion", "Movement", "NetworkMovementVelocity", "MovementCollider" }
local function which(world, id)
  local out = {}
  for _, c in ipairs(LOOK) do if has(world, c, id) then out[#out + 1] = c end end
  return table.concat(out, " ")
end

-- The carry on the server by `way`: the player `me` moved with the structure's step move d (m).
local function carry(world, way, me, d)
  local mx, my, mz = math.floor(d[1] * M), math.floor(d[2] * M), math.floor(d[3] * M)
  local p = world:get("CurrentTransform", me).transform.position
  p.x, p.y, p.z = p.x + mx, p.y + my, p.z + mz
  if way == "net" or way == "all" then  -- the speed his game guesses with: his own and the platform's
    local n = world:get("NetworkMovementVelocity", me)
    local ox, oy, oz = n.direction.x * n.speed, n.direction.y * n.speed, n.direction.z * n.speed
    local w = T.net_written  -- what this wrote last step: still there (the game did not write his own since), his own
    if w and math.abs(ox - w[1]) < 1e-3 and math.abs(oy - w[2]) < 1e-3 and math.abs(oz - w[3]) < 1e-3 then  -- is it less ours
      ox, oy, oz = ox - w[4], oy - w[5], oz - w[6]
    end
    local ax, ay, az = d[1] / STEP_S, d[2] / STEP_S, d[3] / STEP_S
    local vx, vy, vz = ox + ax, oy + ay, oz + az
    local sp = math.sqrt(vx * vx + vy * vy + vz * vz)
    n.speed = sp
    if sp > 1e-6 then n.direction.x, n.direction.y, n.direction.z = vx / sp, vy / sp, vz / sp end
    T.net_written = { vx, vy, vz, ax, ay, az }
  else
    T.net_written = nil
  end
  if way == "all" then
    local l = world:get("LastTransform", me).transform.position
    l.x, l.y, l.z = l.x + mx, l.y + my, l.z + mz
  end
end

-- What the player who started it stands on, on the server (an entity id or nil).
local function stands_on(world, me)
  local att
  pcall(function()
    local r = world:get("MovementCollider", me).results
    if r.m_isSet and r.m_value.attachmentEntityId ~= 0 then att = r.m_value.attachmentEntityId end
  end)
  return att
end

-- The carry this step: if he stands on a piece, by the way now.
local function carry_step(world, d)
  local att = stands_on(world, T.who)
  if not (att and T.mine[att]) then
    local w = T.net_written
    if w then  -- off it: the platform's speed out of his network speed again (if the game has not written his own since)
      T.net_written = nil
      pcall(function()
        local n = world:get("NetworkMovementVelocity", T.who)
        local ox, oy, oz = n.direction.x * n.speed, n.direction.y * n.speed, n.direction.z * n.speed
        if math.abs(ox - w[1]) < 1e-3 and math.abs(oy - w[2]) < 1e-3 and math.abs(oz - w[3]) < 1e-3 then
          local vx, vy, vz = ox - w[4], oy - w[5], oz - w[6]
          local sp = math.sqrt(vx * vx + vy * vy + vz * vz)
          n.speed = sp
          if sp > 1e-6 then n.direction.x, n.direction.y, n.direction.z = vx / sp, vy / sp, vz / sp end
        end
      end)
    end
    return
  end
  if not T.looked then
    T.looked = true
    emf.log("fly_test: on the server he has " .. which(world, T.who))
  end
  local way = T.way
  T.way_now = way
  T.steps_on = T.steps_on + 1
  local ok, why = pcall(carry, world, way, T.who, d)
  if ok then T.carried = T.carried + 1
  elseif not T.refused[way] then
    T.refused[way] = true
    emf.log("fly_test: the " .. way .. " write was refused: " .. tostring(why))
  end
end

function F.tick(world)
  if not T or T.world ~= world then return end
  -- spawning, a few a step
  if #T.todo > 0 then
    for _ = 1, SPAWN_PER_STEP do
      local s = table.remove(T.todo, 1)
      if not s then break end
      local ok, id = pcall(emf.spawn, world, s.guid, T.x0 + s.dx, T.y0, T.z0 + s.dz, NET0)
      if ok and id then T.net_parts = T.net_parts + 1
      else ok, id = pcall(emf.spawn, world, s.guid, T.x0 + s.dx, T.y0, T.z0 + s.dz) end  -- (without it)
      if ok and id then
        T.pieces[#T.pieces + 1] = { id = id, dx = s.dx, dz = s.dz }
        T.mine[id] = true
      else emf.log("fly_test: a spawn failed: " .. tostring(id)) end
    end
    if #T.todo == 0 then
      T.t = -BOARD_S
      tell(string.format("%d pieces out; %d s to step on.", #T.pieces, BOARD_S))
      emf.log(string.format("fly_test: %d of %d pieces spawned with a NetworkMovementVelocity", T.net_parts, #T.pieces))
    end
    return
  end
  T.t = T.t + STEP_S
  if T.t < 0 then return end
  if T.t > RISE_S * 2 + FLY_S + 1 then
    if not T.landed then T.landed = true tell("back down; /flamekit.flytest off removes it.") end
    return
  end
  local st = T.stats
  local c0 = os.clock()
  local ox, oy, oz = path(T.t)
  local px, py, pz = path(T.t - STEP_S)
  local bx, by, bz = T.x0 + ox, T.y0 + oy, T.z0 + oz
  local d = { ox - px, oy - py, oz - pz }
  carry_step(world, d)
  -- the pieces' mode: plain and smooth in turn
  local phase = math.floor(T.t / PHASE_S) % 2 == 0 and "plain" or "smooth"
  if phase ~= T.phase then
    T.phase = phase
    tell(phase == "smooth" and "pieces: smooth (they tell your game their speed)" or "pieces: plain")
  end
  local sp = math.sqrt(d[1] ^ 2 + d[2] ^ 2 + d[3] ^ 2) / STEP_S
  local dir = sp > 1e-6 and { d[1] / STEP_S / sp, d[2] / STEP_S / sp, d[3] / STEP_S / sp } or nil
  local lost = 0
  for _, p in ipairs(T.pieces) do
    local ok = pcall(function()
      local cur = world:get("CurrentTransform", p.id).transform.position
      cur.x = math.floor((bx + p.dx) * M)
      cur.y = math.floor(by * M)
      cur.z = math.floor((bz + p.dz) * M)
    end)
    if ok and T.net_parts > 0 then
      pcall(function()
        local n = world:get("NetworkMovementVelocity", p.id)
        if phase == "smooth" and dir then
          n.speed, n.direction.x, n.direction.y, n.direction.z = sp, dir[1], dir[2], dir[3]
        else
          n.speed = 0
        end
      end)
    end
    if not ok then lost = lost + 1 end
  end
  local ms = (os.clock() - c0) * 1000
  st.n, st.sum, st.most = st.n + 1, st.sum + ms, math.max(st.most, ms)
  if st.n >= 300 then
    emf.log(string.format("fly_test: %d pieces (%d not moved), %s: Lua %.3f ms a step (most %.3f) over %d steps; at %.1f, %.1f, %.1f; on it %d steps, carried (%s) %d",
      #T.pieces, lost, phase, st.sum / st.n, st.most, st.n, bx, by, bz, T.steps_on, tostring(T.way_now), T.carried))
    T.stats = { n = 0, sum = 0, most = 0 }
    T.steps_on, T.carried = 0, 0
  end
end

-- The player's game: how evenly what he stands on moves on his screen (the jerk, measured; see the top). Only while he
-- stands on something that moves.
function F.client_tick(world)
  local me = emf.local_player()
  if not me or me == 0 then return end
  local att, x, y, z
  pcall(function()
    local r = world:get("MovementCollider", me).results
    if r.m_isSet and r.m_value.attachmentEntityId ~= 0 then
      att = r.m_value.attachmentEntityId
      local p = world:get("RenderTransform", att).transform.position
      x, y, z = p.x, p.y, p.z
    end
  end)
  if not x then G.att, G.last = nil, nil return end
  if G.att == att and G.last then
    local l = math.sqrt(((x - G.last[1]) / M) ^ 2 + ((y - G.last[2]) / M) ^ 2 + ((z - G.last[3]) / M) ^ 2)
    if l > 0 and l < 5 then G.steps[#G.steps + 1] = l end
  end
  G.att, G.last = att, { x, y, z }
  local now = os.clock()
  if now >= G.log_at then
    G.log_at = now + 2
    local n = #G.steps
    if n >= 10 then
      local sum, big = 0, 0
      for _, v in ipairs(G.steps) do sum = sum + v end
      local mean = sum / n
      local var = 0
      for _, v in ipairs(G.steps) do var = var + (v - mean) ^ 2 if v > 1.8 * mean then big = big + 1 end end
      emf.log(string.format("fly_test (game): on %d: %d steps, mean %.4f m, spread %.2f, %d over 1.8x the mean",
        att, n, mean, math.sqrt(var / n) / mean, big))
    end
    G.steps = {}
  end
end

function F.setup(k)
  kit = k
  pcall(emf.command, "flytest", "[n] [way]|off: a deck and n cubes (the game's moving platforms) that fly a circle (admins; a test)",
    kit.guard(F, command, "the fly test command"), { players = true })
end

return F
