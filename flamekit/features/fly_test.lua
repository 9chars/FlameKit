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
--   /flamekit.flytest n frame   (0.15.681) the same, and each step it also writes what a moving platform tells the one
--                           standing on it: LastTransform (where it was, its velocity) and InertialFrame.lastDeltaPosition
--                           (how far it moved). (Owner 08:23, the first try: "it seems smooth, but it wasn't "bound" to
--                           the structure so it kept sliding underneath me away".) The 5 s log line also gives the deck's
--                           InertialFrame and LastTransform.velocity as the game left them before the write.
--
-- (0.15.682, owner 08:36 after frame mode: "it did not keep me on it"; the server log: the deck's InertialFrame read
-- back 0 every time, the game resets it) A player's movement is worked out in his own game, so the carry is done there:
-- while a test runs, the server tells the player who started it (channel "flytest"), and his game, each step he stands
-- on a moving platform (MovementCollider.results.attachmentEntityId has MovingPlatform), moves him by as much as that
-- platform moved on his screen since the last step (RenderTransform: what he sees). Every second a log line in his
-- game: what he stands on, the platform's move, and what the game itself has in its InertialFrame and LastTransform.
-- (Owner 08:37, a screenshot: copies of the pieces left in the air, "eventually it clear them out?") Every 2 s his game
-- also counts the moving platforms near him (100 m) and how many of them moved on his screen in those 2 s: pieces left
-- behind are ones whose moves his game did not get.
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
local C = { on = false, att = nil, last = nil, log_at = 0, moved = 0, steps = 0, count_at = 0, seen = {} }  -- the player's game

local function tell_game(world, id, on)
  pcall(emf.net.send_to, world, id, CHANNEL, on and "on" or "off")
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
  local frame = args[2] == "frame"
  local x, y, z = world:position(who.entity)
  if not x then say("where are you? (no position)") return end
  x = x + 6
  T = { world = world, who = who.entity, x0 = x, y0 = y, z0 = z, pieces = {}, todo = {}, t = -1, stats = { n = 0, sum = 0, most = 0 },
        frame = frame }
  tell_game(world, who.entity, true)
  T.todo[1] = { guid = DECK, dx = 0, dz = 0, deck = true }
  for _, c in ipairs(cells(n)) do T.todo[#T.todo + 1] = { guid = CUBE, dx = c[1] * 2 + 1, dz = c[2] * 2 + 1 } end
  say(string.format("a deck and %d cubes 6 m east of you%s; %d s to step on, then they fly.", n,
    frame and " (writing the platform's motion for riders)" or "", BOARD_S))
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
  local seen = ""
  if st.n == 299 and T.pieces[1] then  -- what the game itself has in the deck's frame (before this step's write)
    pcall(function()
      local f = world:get("InertialFrame", T.pieces[1].id).lastDeltaPosition
      local v = world:get("LastTransform", T.pieces[1].id).velocity
      seen = string.format("; the deck's InertialFrame delta %.4f, %.4f, %.4f, LastTransform velocity %.3f, %.3f, %.3f",
        f.x, f.y, f.z, v.x, v.y, v.z)
    end)
  end
  local c0 = os.clock()
  local ox, oy, oz = path(T.t)
  local px, py, pz = path(T.t - STEP_S)
  local dx, dy, dz = ox - px, oy - py, oz - pz
  local bx, by, bz = T.x0 + ox, T.y0 + oy, T.z0 + oz
  local lost = 0
  for _, p in ipairs(T.pieces) do
    local ok = pcall(function()
      local cur = world:get("CurrentTransform", p.id).transform.position
      if T.frame then  -- where it was and how fast it goes, as a moving platform reports them
        local last = world:get("LastTransform", p.id)
        last.transform.position.x, last.transform.position.y, last.transform.position.z = cur.x, cur.y, cur.z
        last.velocity.x, last.velocity.y, last.velocity.z = dx / STEP_S, dy / STEP_S, dz / STEP_S
        local f = world:get("InertialFrame", p.id).lastDeltaPosition
        f.x, f.y, f.z = dx, dy, dz
      end
      cur.x = math.floor((bx + p.dx) * M)
      cur.y = math.floor(by * M)
      cur.z = math.floor((bz + p.dz) * M)
    end)
    if not ok then lost = lost + 1 end
  end
  local ms = (os.clock() - c0) * 1000
  st.n, st.sum, st.most = st.n + 1, st.sum + ms, math.max(st.most, ms)
  if st.n >= 300 then
    emf.log(string.format("fly_test: %d pieces (%d not moved)%s: Lua %.3f ms a step (most %.3f) over %d steps; at %.1f, %.1f, %.1f%s",
      #T.pieces, lost, T.frame and " frame" or "", st.sum / st.n, st.most, st.n, bx, by, bz, seen))
    T.stats = { n = 0, sum = 0, most = 0 }
  end
end

-- The player's game: carried by the moving platform he stands on (see the top).
function F.client_tick(world)
  if not C.on then return end
  local me = emf.local_player()
  if not me or me == 0 then return end
  local att, d, info = nil, nil, nil
  pcall(function()
    local r = world:get("MovementCollider", me).results
    if r.m_isSet and r.m_value.attachmentEntityId ~= 0 then att = r.m_value.attachmentEntityId end
  end)
  if att and not pcall(world.get, world, "MovingPlatform", att) then att = nil end
  if att then
    local pos = world:get("RenderTransform", att).transform.position
    local x, y, z = pos.x, pos.y, pos.z
    if C.att == att and C.last then
      local dx, dy, dz = x - C.last[1], y - C.last[2], z - C.last[3]
      if math.abs(dx) < 5 * M and math.abs(dy) < 5 * M and math.abs(dz) < 5 * M then
        local mine = world:get("CurrentTransform", me).transform.position
        mine.x, mine.y, mine.z = mine.x + dx, mine.y + dy, mine.z + dz
        d = { dx / M, dy / M, dz / M }
        C.moved = C.moved + 1
      end
    end
    C.att, C.last = att, { x, y, z }
    if os.clock() >= C.log_at then
      pcall(function()
        local f = world:get("InertialFrame", att).lastDeltaPosition
        local v = world:get("LastTransform", att).velocity
        local cur = world:get("CurrentTransform", att).transform.position
        info = string.format("its InertialFrame %.4f %.4f %.4f, LastTransform velocity %.3f %.3f %.3f, CurrentTransform - RenderTransform %.3f %.3f %.3f m",
          f.x, f.y, f.z, v.x, v.y, v.z, (cur.x - x) / M, (cur.y - y) / M, (cur.z - z) / M)
      end)
    end
  else
    C.att, C.last = nil, nil
  end
  C.steps = C.steps + 1
  if os.clock() >= C.count_at then  -- the moving platforms near him, and how many moved since the last count
    C.count_at = os.clock() + 2
    pcall(function()
      local px, py, pz = world:position(me)
      local near, moved, seen = 0, 0, {}
      for _, id in ipairs(world:entities()) do
        if pcall(world.get, world, "MovingPlatform", id) then
          local x, y, z = world:position(id)
          if x and px and (x - px) ^ 2 + (y - py) ^ 2 + (z - pz) ^ 2 < 100 * 100 then
            near = near + 1
            seen[id] = { x, y, z }
            local was = C.seen[id]
            if was and (math.abs(was[1] - x) > 0.05 or math.abs(was[2] - y) > 0.05 or math.abs(was[3] - z) > 0.05) then moved = moved + 1 end
          end
        end
      end
      C.seen = seen
      emf.log(string.format("fly_test (game): %d moving platforms within 100 m, %d of them moved in the last 2 s", near, moved))
    end)
  end
  if os.clock() >= C.log_at then
    C.log_at = os.clock() + 1
    emf.log(string.format("fly_test (game): on %s; carried %d of %d steps; last move %s; %s", tostring(att),
      C.moved, C.steps, d and string.format("%.4f %.4f %.4f m", d[1], d[2], d[3]) or "-", info or ""))
    C.moved, C.steps = 0, 0
  end
end

function F.setup(k)
  kit = k
  pcall(emf.net.channel, CHANNEL, {
    version = 1, to = "players", max = 16, per_10s = 20,
    on_player = kit.guard(F, function(world, from, data)
      C.on = data == "on"
      C.att, C.last = nil, nil
      emf.log("fly_test (game): " .. (C.on and "on: carried by the test's platforms" or "off"))
    end, "the fly test's switch"),
  })
  pcall(emf.command, "flytest", "[n]|off: a deck and n cubes (the game's moving platforms) that fly a circle (admins; a test)",
    kit.guard(F, command, "the fly test command"), { players = true })
end

return F
