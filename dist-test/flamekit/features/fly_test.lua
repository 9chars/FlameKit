-- features/fly_test.lua (0.15.680, a TEST, not a feature): can a structure of cubes fly smoothly, and at what cost?
--
-- (owner 2026-12-13 07:40 Fortnite LEGO's "dynamic block": a block you steer and fly, and what is built on it comes
-- along; 07:43 "the goal is buildable structures we can fly and move around in"; 08:05 "why couldnt you build with small
-- cubes?"; 08:08 "yeah I guess and test to see if its possible performance wise".) The game's built pieces are terrain
-- and cannot move; the game's own moving platforms can (HANDOFF 2026-12-13 RESEARCH: keen::ecs::MovingPlatform +
-- InertialFrame: who stands on one is carried). This spawns the game's own test platforms and moves them:
--
--   /flamekit.flytest [n]   (admins, chat) a deck (Collider_Prototype_MovingPlatform_8m) 6 m east of you at your feet,
--                           and n cubes (Collider_Prototype_MovingPlatform_2m, default 40, at most 400) laid out as a
--                           floor around it, 2 m apart. 15 s to step on; then they rise 4 m and fly a slow circle of
--                           15 m (3 m/s) with a gentle bob, for 3 minutes, then come back down where they started.
--   /flamekit.flytest off   everything it spawned goes.
--   /flamekit.flytest n [way]   (0.15.686) the same, carried one way (below); without a way, his game tries them in
--                           turn, 20 s each, and says which one in the corner.
--
-- THE CARRY (owner 08:23, the first try: "it seems smooth, but it wasn't "bound" to the structure so it kept sliding
-- underneath me away"). What did not carry him:
--   0.15.681 the platforms' LastTransform and InertialFrame written on the server (the game resets InertialFrame);
--   0.15.682 his CurrentTransform moved in his own game ("carried 26 of 26 steps", 08:55 "it does not carry me": his
--            movement keeps its own position);
--   0.15.683-685 his InertialFrame / Velocity in his game: in a player's own game his entity has neither (685's log
--            "he has InertialFrame false, Velocity false"), and the platforms have no InertialFrame there either.
-- His game's movement is in its locomotion components (exe types: DynamicLocomotion {inputVelocity, ...},
-- MovementVector {velocity, movement}, PlayerLocomotion). Each step he stands on something with a collider that moved
-- on his screen (RenderTransform) since his last step, his game (`way`):
--   move    MovementVector.movement += the move
--   mvel    MovementVector.velocity += the move per second
--   input   DynamicLocomotion.inputVelocity += the move per second
--   last    the platform's own LastTransform in his game: where it was a step ago, its velocity (a platform's motion as
--           the game's moving things have it)
--   pos     his CurrentTransform += the move (as 0.15.682, for comparison)
-- Once, when it starts, his game logs which movement components his entity and the platform have. The server tells
-- the player who started it (channel "flytest": "on <way>" or "on cycle", "off"). Every second a log line in his game.
-- (Owner 08:37, a screenshot: copies of pieces left in the air; 08:49 "the further away I get from it, the less updates
-- it sends me ... while I'm on the ship, everything updates cleanly".)
--
-- Each server step every piece's CurrentTransform is written (the game sends transforms to the games and they smooth
-- them, RenderTransform's interpolation). Every 5 s a line in the log: pieces, the Lua time of a step (mean, most).
-- The pieces are the game's DoNotSave templates: a restart takes them away too. Uses only core modules (rule 0b).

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

local T = nil  -- the test: { world, who, x0, y0, z0, pieces = {{id, dx, dz}}, todo = {...}, t, stats }
local CHANNEL = "flytest"
local WAYS = { "move", "mvel", "input", "last", "pos" }
local WAY_OK = { cycle = true }
for _, w in ipairs(WAYS) do WAY_OK[w] = true end
local WAY_S = 20  -- (cycle) seconds a way is tried
local C = { way = nil, att = nil, last = nil, at = nil, log_at = 0, moved = 0, steps = 0, refused = {} }  -- the player's game

-- `way`: one of WAYS or "cycle" (on), or false (off)
local function tell_game(world, id, way)
  pcall(emf.net.send_to, world, id, CHANNEL, way and ("on " .. way) or "off")
end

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
  tell_game(world, T.who, false)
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
  clear(world)
  local way = args[2] or "cycle"
  if not WAY_OK[way] then say("the way is " .. table.concat(WAYS, ", ") .. " (or none: all in turn).") return end
  local x, y, z = world:position(who.entity)
  if not x then say("where are you? (no position)") return end
  x = x + 6
  T = { world = world, who = who.entity, x0 = x, y0 = y, z0 = z, pieces = {}, todo = {}, t = -1, stats = { n = 0, sum = 0, most = 0 } }
  tell_game(world, who.entity, way)
  T.todo[1] = { guid = DECK, dx = 0, dz = 0, deck = true }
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

function F.tick(world)
  if not T or T.world ~= world then return end
  -- spawning, a few a step
  if #T.todo > 0 then
    for _ = 1, SPAWN_PER_STEP do
      local s = table.remove(T.todo, 1)
      if not s then break end
      local ok, id = pcall(emf.spawn, world, s.guid, T.x0 + s.dx, T.y0, T.z0 + s.dz)
      if ok and id then T.pieces[#T.pieces + 1] = { id = id, dx = s.dx, dz = s.dz }
      else emf.log("fly_test: a spawn failed: " .. tostring(id)) end
    end
    if #T.todo == 0 then
      T.t = -BOARD_S
      tell(string.format("%d pieces out; %d s to step on.", #T.pieces, BOARD_S))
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
  local bx, by, bz = T.x0 + ox, T.y0 + oy, T.z0 + oz
  local lost = 0
  for _, p in ipairs(T.pieces) do
    local ok = pcall(function()
      local cur = world:get("CurrentTransform", p.id).transform.position
      cur.x = math.floor((bx + p.dx) * M)
      cur.y = math.floor(by * M)
      cur.z = math.floor((bz + p.dz) * M)
    end)
    if not ok then lost = lost + 1 end
  end
  local ms = (os.clock() - c0) * 1000
  st.n, st.sum, st.most = st.n + 1, st.sum + ms, math.max(st.most, ms)
  if st.n >= 300 then
    emf.log(string.format("fly_test: %d pieces (%d not moved): Lua %.3f ms a step (most %.3f) over %d steps; at %.1f, %.1f, %.1f",
      #T.pieces, lost, st.sum / st.n, st.most, st.n, bx, by, bz))
    T.stats = { n = 0, sum = 0, most = 0 }
  end
end

-- Whether he can be carried by entity `id`: anything with a collider and a RenderTransform; one that does not move
-- carries him by nothing. (MovingPlatform is a tag of no fields: world:get gives nil for it either way, 0.15.683 found
-- none; in a player's game the platforms have no InertialFrame, 0.15.684 found none.)
local function has(world, comp, id)
  local ok, v = pcall(world.get, world, comp, id)
  return ok and v ~= nil
end
local function is_platform(world, id)
  return has(world, "RenderTransform", id) and (has(world, "Collider", id) or has(world, "ClientCollider", id))
end

local LOOK = { "CurrentTransform", "LastTransform", "RenderTransform", "MovementVector", "DynamicLocomotion", "PlayerLocomotion",
  "Movement", "NetworkMovementVelocity", "Velocity", "InertialFrame", "MovementCollider" }
local function which(world, id)
  local out = {}
  for _, c in ipairs(LOOK) do if has(world, c, id) then out[#out + 1] = c end end
  return table.concat(out, " ")
end

-- His game's carry by `way` this step: the platform `att` moved by d (m) in dt s, now at x, y, z (game units).
local function carry(world, way, me, att, d, dt, raw)
  if way == "move" then
    local m = world:get("MovementVector", me).movement
    m.x, m.y, m.z = m.x + d[1], m.y + d[2], m.z + d[3]
  elseif way == "mvel" then
    local v = world:get("MovementVector", me).velocity
    v.x, v.y, v.z = v.x + d[1] / dt, v.y + d[2] / dt, v.z + d[3] / dt
  elseif way == "input" then
    local v = world:get("DynamicLocomotion", me).inputVelocity
    v.x, v.y, v.z = v.x + d[1] / dt, v.y + d[2] / dt, v.z + d[3] / dt
  elseif way == "last" then
    local l = world:get("LastTransform", att)
    l.transform.position.x, l.transform.position.y, l.transform.position.z = raw[1], raw[2], raw[3]
    l.velocity.x, l.velocity.y, l.velocity.z = d[1] / dt, d[2] / dt, d[3] / dt
  else
    local mine = world:get("CurrentTransform", me).transform.position
    mine.x, mine.y, mine.z = mine.x + math.floor(d[1] * M), mine.y + math.floor(d[2] * M), mine.z + math.floor(d[3] * M)
  end
end

-- The player's game: carried by what he stands on (THE CARRY at the top).
function F.client_tick(world)
  if not C.way then return end
  local me = emf.local_player()
  if not me or me == 0 then return end
  local now = os.clock()
  local att, d = nil, nil
  pcall(function()
    local r = world:get("MovementCollider", me).results
    if r.m_isSet and r.m_value.attachmentEntityId ~= 0 then att = r.m_value.attachmentEntityId end
  end)
  if att and not is_platform(world, att) then att = nil end
  if att and not C.looked then
    C.looked = true
    emf.log("fly_test (game): he has " .. which(world, me) .. "; what he stands on has " .. which(world, att))
  end
  -- the way now: fixed, or (cycle) the next every WAY_S from the first move under him
  local way = C.way
  if way == "cycle" then
    local k = C.cycle_at and (math.floor((now - C.cycle_at) / WAY_S) % #WAYS + 1) or 1
    way = WAYS[k]
    if C.cycle_at and way ~= C.cycle_way then
      C.cycle_way = way
      emf.log("fly_test (game): now trying " .. way)
      pcall(kit.note, string.format("Fly test: trying way %d of %d (%s)", k, #WAYS, way), "#ffd75f", true)
    end
  end
  if att then
    local okp, x, y, z = pcall(function()
      local pos = world:get("RenderTransform", att).transform.position
      return pos.x, pos.y, pos.z
    end)
    if okp then
      if C.att == att and C.last and C.at and now > C.at then
        local dx, dy, dz = x - C.last[1], y - C.last[2], z - C.last[3]
        if math.abs(dx) < 5 * M and math.abs(dy) < 5 * M and math.abs(dz) < 5 * M and (dx ~= 0 or dy ~= 0 or dz ~= 0) then
          d = { dx / M, dy / M, dz / M }
          if C.way == "cycle" and not C.cycle_at then C.cycle_at = now end
          local okw, why = pcall(carry, world, way, me, att, d, now - C.at, C.last)
          if okw then C.moved = C.moved + 1 elseif not C.refused[way] then
            C.refused[way] = true
            emf.log("fly_test (game): the " .. way .. " write was refused: " .. tostring(why))
          end
        end
      end
      C.att, C.last = att, { x, y, z }
    end
  else
    C.att, C.last = nil, nil
  end
  C.at = now
  C.steps = C.steps + 1
  if now >= C.log_at then
    C.log_at = now + 1
    emf.log(string.format("fly_test (game, %s): on %s; carried %d of %d steps; last move %s", way, tostring(att),
      C.moved, C.steps, d and string.format("%.4f %.4f %.4f m", d[1], d[2], d[3]) or "-"))
    C.moved, C.steps = 0, 0
  end
end

function F.setup(k)
  kit = k
  pcall(emf.net.channel, CHANNEL, {
    version = 1, to = "players", max = 16, per_10s = 20,
    on_player = kit.guard(F, function(world, from, data)
      local way = type(data) == "string" and data:match("^on (%a+)$")
      C.way = way and WAY_OK[way] and way or nil
      C.att, C.last, C.at, C.looked, C.cycle_at, C.cycle_way, C.refused = nil, nil, nil, false, nil, nil, {}
      emf.log("fly_test (game): " .. (C.way and ("on: carried (" .. C.way .. ") by the test's platforms") or "off"))
    end, "the fly test's switch"),
  })
  pcall(emf.command, "flytest", "[n]|off: a deck and n cubes (the game's moving platforms) that fly a circle (admins; a test)",
    kit.guard(F, command, "the fly test command"), { players = true })
end

return F
