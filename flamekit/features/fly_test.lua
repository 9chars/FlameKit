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
--   /flamekit.flytest [n] [way] [material]   (0.15.692) a building material number (128-254): the cubes are
--                           FlameKit's cubes drawn as that block (0.15.703: FlameKit's cube look of that material, the
--                           cairn block's model with the block's own side textures: FlameKit Native fk_cube_template.cpp)
--   /flamekit.flytest look [material ...]  (0.15.703) still cubes in a row east of you, 3 m apart, nearest first:
--                           FlameKit's plain cube (the cairn block), then the looks of the materials given (default
--                           LOOKS); (0.15.704) each a 2 m cube, its 1 m cube 3 m south of it (0.15.705: and its 0.5 m
--                           cube 5 m south); (0.15.693-702 "look"
--                           showed voxel drawings and "models" game models: both gone)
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
-- And his game measured the jerk (0.15.689, removed in 0.15.690 before Stable): mean step 0.124 m, spread 0.16-0.23,
-- the same plain and smooth: the pieces' NetworkMovementVelocity changes nothing (owner 12:52 "I dont seen much change").
-- THE BLOCK LOOK (owner 2026-12-13 15:36 "go ahead": the research into a cube that looks like a building block). The
-- game has an entity component that draws a voxel model: keen::ecs::VoxelModelResourceComponent {model
-- ObjectReference<VoxelModelResource> +0, materialOverride uint8 +16} (both exes; with VoxelModel {renderModelHandle,
-- renderBricksHandle} and VoxelModelVolatile {lastModel, lastMaterialOverride, ...} for the drawing). No template uses
-- it. The game's data has 78 VoxelModelResources; fce81735-... is 4 x 4 x 4 cells all filled (0x12: the build menu's
-- 2 m Cube preview; a cell is 0.5 m). A cell's byte is a voxel material, and materialOverride one for all of them.
-- (0.15.694) 16:03 his game's log: standing on look cube 2 it had VoxelModelResourceComponent {d157dfea, material 0}
-- (so the server sends it) but no VoxelModel and no VoxelModelVolatile: his game never made a drawing; owner 16:06 "they
-- all look pretty much the same". The game's own code that gives an entity a voxel model (enshrouded.exe 0x14028df20,
-- build 1313305: the model GUID from its data +0x45c / +0x46c) adds VoxelModelResourceComponent AND VoxelModelVolatile
-- (36 bytes, all zero) together; VoxelModel is not given there. So the cubes now get VoxelModelVolatile = {} too.
-- (Owner 08:37, a screenshot: copies of pieces left in the air; 08:49 "the further away I get from it, the less updates
-- it sends me ... while I'm on the ship, everything updates cleanly".)

local admins = require("core.admins")

local F = { id = "fly_test", title = "Fly Test" }  -- no panel
local kit

local DECK = "8e0b45c4-3a16-4359-89ef-065aa16890bb"  -- Collider_Prototype_MovingPlatform_8m
local CUBE = "b3af71d1-1b95-4b80-b65f-ed35ba3d6645"  -- Collider_Prototype_MovingPlatform_2m
-- (0.15.697) FlameKit's own cube (FlameKit Native fk_cube_template.cpp: the 2 m platform with a solid 2 m box and no
-- lattice model, in the world's templates of the server and of every game with FlameKit). Its block is drawn from its
-- place towards +x, +y, +z, so a cell's cube is spawned at the cell's corner, 2 m lower than the deck's top (a floor).
local FK_CUBE = "a9789d6e-e8d5-428b-a001-63460855e254"
local M = 2 ^ 32           -- the game's position unit per metre
local BOARD_S = 15         -- seconds to step on
local RISE_S, RISE_M = 8, 4
local RADIUS, SPEED = 15, 3
local FLY_S = 180
local SPAWN_PER_STEP = 20
local STEP_S = 1 / 60      -- a server step: the engine's tick (0.15.706-708 used the real time between steps: 0.15.709 back)
local clock = os.clock
local WAYS = { "pos", "net", "all" }
local WAY_OK = {}
for _, w in ipairs(WAYS) do WAY_OK[w] = true end
local PHASE_S = 20  -- seconds of each piece mode (plain, smooth) in turn
local NET0 = { NetworkMovementVelocity = { speed = 0, direction = { x = 0, y = 0, z = 1 } } }
-- (0.15.693-702) the voxel looks (VoxelModelResourceComponent: their textures slide on a moving block, owner 17:40) and
-- the game's box models (a spawn cannot change the template's model, owner 18:23) were tried here; 0.15.702 gave
-- FlameKit's cube the cairn block's model in its template (owner 18:35 "yes the texture stays put like normal").
-- (0.15.703, owner 18:39 "full block textures") FlameKit's cube looks: one template per building material number,
-- a9789d6e-e8d5-428b-a001-0100000000<material in hex>, drawn with that block's side textures.
-- (0.15.704) the looks are the game's plain 1 m box model (the cairn block's rims and sideways textures gone), in
-- sizes (size: 0 or nil the 2 m cube, 1 the 1 m cube, 2 (0.15.705) the 0.5 m cube), all centred on their place.
local function look_guid(m, size) return string.format("a9789d6e-e8d5-428b-a001-01%02x000000%02x", size or 0, m) end
local LOOKS = { 128, 143, 153, 196 }  -- Stone Castle, Wood, Fired Bricks, Obsidian (the game's numbers in 1313305)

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
  if args[1] == "look" then  -- (0.15.703) FlameKit's plain cube and the looks asked for, still
    local ms = {}
    for k = 2, #args do
      local m = tonumber(args[k])
      if not m or m ~= math.floor(m) or m < 128 or m > 254 then say("a material is a building material number, 128 to 254.") return end
      ms[#ms + 1] = m
    end
    if #ms == 0 then ms = LOOKS end
    if #ms > 12 then say("at most 12 materials.") return end
    clear(world)
    local x, y, z = world:position(who.entity)
    if not x then say("where are you? (no position)") return end
    T = { world = world, who = who.entity, x0 = x, y0 = y, z0 = z, way = "net", pieces = {}, mine = {}, todo = {}, t = -1,
          stats = { n = 0, sum = 0, most = 0 }, refused = {}, carried = 0, steps_on = 0, net_parts = 0, still = true }
    T.todo[1] = { guid = FK_CUBE, dx = 6, dz = 0, cube = true, parts = {} }
    local names = { "1: FlameKit's cube" }
    for k, m in ipairs(ms) do  -- (0.15.704) centred: the 2 m cube 1 m up, the 1 m cube 0.5 m up, standing on the ground
      T.todo[#T.todo + 1] = { guid = look_guid(m), dx = 6 + 3 * k, dy = 1, dz = 0, cube = true, parts = {} }
      T.todo[#T.todo + 1] = { guid = look_guid(m, 1), dx = 6 + 3 * k, dy = 0.5, dz = 3, cube = true, parts = {} }
      T.todo[#T.todo + 1] = { guid = look_guid(m, 2), dx = 6 + 3 * k, dy = 0.25, dz = 5, cube = true, parts = {} }
      names[#names + 1] = (k + 1) .. ": material " .. m
    end
    say(1 + #ms .. " cubes in a row east of you, nearest first (each material's 1 m cube 3 m south of it, its 0.5 m cube 5 m south): " .. table.concat(names, "; ") .. ".")
    return
  end
  local n = math.floor(tonumber(args[1]) or 40)
  if n < 0 or n > 400 then say("n must be 0 to 400.") return end
  local way, material = "net", nil
  for k = 2, 3 do  -- the way and the material, in any order
    local a = args[k]
    if a and tonumber(a) then material = math.floor(tonumber(a))
    elseif a then way = a end
  end
  if not WAY_OK[way] then say("the way is " .. table.concat(WAYS, ", ") .. " (none: net).") return end
  if material and (material < 128 or material > 254) then say("the material is a building material number, 128 to 254.") return end
  clear(world)
  local x, y, z = world:position(who.entity)
  if not x then say("where are you? (no position)") return end
  x = x + 6
  T = { world = world, who = who.entity, x0 = x, y0 = y, z0 = z, way = way, pieces = {}, mine = {}, todo = {}, t = -1,
        stats = { n = 0, sum = 0, most = 0 }, refused = {}, carried = 0, steps_on = 0, net_parts = 0, material = material }
  T.todo[1] = { guid = DECK, dx = 0, dz = 0 }
  for _, c in ipairs(cells(n)) do
    if material then  -- (0.15.702) FlameKit's cube: in the cell's middle, its top at the deck's (0.15.703: its look;
      -- 0.15.704: centred on its place, so 1 m down)
      T.todo[#T.todo + 1] = { guid = look_guid(material), alt = CUBE, dx = c[1] * 2 + 1, dy = -1, dz = c[2] * 2 + 1, cube = true }
    else
      T.todo[#T.todo + 1] = { guid = CUBE, dx = c[1] * 2 + 1, dz = c[2] * 2 + 1, cube = true }
    end
  end
  say(string.format("a deck and %d cubes 6 m east of you (carried: %s%s); %d s to step on, then they fly.", n, way,
    material and (", the cubes drawn as material " .. material) or "", BOARD_S))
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

-- The carry on the server by `way`: the player `me` moved with the structure's step move d (m) in dt s.
local function carry(world, way, me, d, dt)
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
    local ax, ay, az = d[1] / dt, d[2] / dt, d[3] / dt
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
local function carry_step(world, d, dt)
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
  local ok, why = pcall(carry, world, way, T.who, d, dt)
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
      local parts = s.parts or NET0
      local ok, id = pcall(emf.spawn, world, s.guid, T.x0 + s.dx, T.y0 + (s.dy or 0), T.z0 + s.dz, parts)
      if not (ok and id) and s.alt then  -- (0.15.697) FlameKit's cube not in this world's templates: the game's platform
        if not T.alt_said then T.alt_said = true emf.log("fly_test: FlameKit's cube could not be spawned (" .. tostring(id) .. "): the game's 2 m platform instead") end
        s.guid, s.dx, s.dz, s.dy = s.alt, s.alt_dx or s.dx, s.alt_dz or s.dz, nil
        ok, id = pcall(emf.spawn, world, s.guid, T.x0 + s.dx, T.y0, T.z0 + s.dz, parts)
      elseif ok and id and s.alt then
        T.fk_cubes = (T.fk_cubes or 0) + 1
      end
      if ok and id and parts == NET0 then T.net_parts = T.net_parts + 1 end
      if ok and id then
        T.pieces[#T.pieces + 1] = { id = id, dx = s.dx, dy = s.dy or 0, dz = s.dz }
        T.mine[id] = true
      else emf.log("fly_test: a spawn failed: " .. tostring(id)) end
    end
    if #T.todo == 0 and T.still then  -- (0.15.693) the looks stay where they are
      emf.log(string.format("fly_test: the %d look cubes are out", #T.pieces))
      return
    end
    if #T.todo == 0 then
      T.t = -BOARD_S
      tell(string.format("%d pieces out; %d s to step on.", #T.pieces, BOARD_S))
      emf.log(string.format("fly_test: %d of %d pieces spawned with a NetworkMovementVelocity, %d FlameKit's cubes (material %s)",
        T.net_parts, #T.pieces, T.fk_cubes or 0, tostring(T.material)))
    end
    return
  end
  if T.still then return end
  -- (0.15.706-708 the path's time was the server's real clock; owner 20:16 flight, his game's log: each update the
  -- players' games get is stamped with the engine's tick numbers, and with the real clock the pieces moved 0.032 to
  -- 0.072 m a tick instead of an even 0.05. 0.15.709: one step = one tick = 1/60 s of the path again, so every update's
  -- position fits its tick.) The real time between steps is still measured for the log.
  local now = clock()
  local gap = T.last_clock and now - T.last_clock or STEP_S
  T.last_clock = now
  local dt = STEP_S
  T.t = T.t + dt
  if T.t < 0 then return end
  if T.t > RISE_S * 2 + FLY_S + 1 then
    if not T.landed then T.landed = true tell("back down; /flamekit.flytest off removes it.") end
    return
  end
  local st = T.stats
  local c0 = clock()
  local ox, oy, oz = path(T.t)
  local px, py, pz = path(T.t - dt)
  local bx, by, bz = T.x0 + ox, T.y0 + oy, T.z0 + oz
  local d = { ox - px, oy - py, oz - pz }
  carry_step(world, d, dt)
  -- the pieces' mode: plain and smooth in turn
  local phase = math.floor(T.t / PHASE_S) % 2 == 0 and "plain" or "smooth"
  if phase ~= T.phase then
    T.phase = phase
    tell(phase == "smooth" and "pieces: smooth (they tell your game their speed)" or "pieces: plain")
  end
  local sp = math.sqrt(d[1] ^ 2 + d[2] ^ 2 + d[3] ^ 2) / dt
  local dir = sp > 1e-6 and { d[1] / dt / sp, d[2] / dt / sp, d[3] / dt / sp } or nil
  local lost = 0
  for _, p in ipairs(T.pieces) do
    local ok = pcall(function()
      local cur = world:get("CurrentTransform", p.id).transform.position
      cur.x = math.floor((bx + p.dx) * M)
      cur.y = math.floor((by + (p.dy or 0)) * M)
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
  local ms = (clock() - c0) * 1000
  st.n, st.sum, st.most = st.n + 1, st.sum + ms, math.max(st.most, ms)
  st.dsum, st.dmin, st.dmax = (st.dsum or 0) + gap, math.min(st.dmin or gap, gap), math.max(st.dmax or gap, gap)
  if st.n >= 300 then
    emf.log(string.format("fly_test: %d pieces (%d not moved), %s: Lua %.3f ms a step (most %.3f) over %d steps; steps %.1f ms apart (%.1f to %.1f); at %.1f, %.1f, %.1f; on it %d steps, carried (%s) %d",
      #T.pieces, lost, phase, st.sum / st.n, st.most, st.n, st.dsum / st.n * 1000, st.dmin * 1000, st.dmax * 1000, bx, by, bz, T.steps_on, tostring(T.way_now), T.carried))
    T.stats = { n = 0, sum = 0, most = 0 }
    T.steps_on, T.carried = 0, 0
  end
end

-- (0.15.707, owner 19:57 on 706: "maybe only marginally. it still jerks pretty consistently") The server's steps are
-- 60 a second (16.7 ms apart on average, 8 to 40 ms; its 19:56 log), so the jerk is how the moves reach and are drawn in
-- the player's game. Measured there, while he stands on a moving piece: how often the piece's CurrentTransform changes
-- (the server's updates arriving: count, gaps), and per step of his game how far its RenderTransform (what is drawn)
-- moved: mean, least, most, and the steps it did not move at all. One line every 5 s, at most 24 a game.
local C = { said = 0 }
local function dist(a, b)
  return math.sqrt((a.x - b.x) ^ 2 + (a.y - b.y) ^ 2 + (a.z - b.z) ^ 2) / M
end
local function copy(p) return { x = p.x, y = p.y, z = p.z } end
-- (0.15.708, owner 20:05 "go ahead": step 1 of smoothing the glide in the player's game) How the engine draws a moving
-- piece and its rider: keen::ecs::RenderTransform {transform +0, interpolationSource +56, interpolationTarget +112
-- (WorldTransform each), interpolationSourceTick +168, interpolationNewestTick +172}. While he stands on a moving piece,
-- 40 game steps in a row, once a flight (at most 2 bursts a game): per step the time, and for the piece and for him
-- their CurrentTransform, RenderTransform.transform, interpolationSource and interpolationTarget positions (x and z, m,
-- from the piece's first CurrentTransform) and the two ticks.
local B = { bursts = 0 }
local function rt_line(world, id, o)
  local ok, line = pcall(function()
    local c = world:get("CurrentTransform", id).transform.position
    local r = world:get("RenderTransform", id)
    local function xz(p) return string.format("%.3f,%.3f", (p.x - o.x) / M, (p.z - o.z) / M) end
    return string.format("cur %s ren %s src %s tgt %s ticks %s/%s", xz(c), xz(r.transform.position), xz(r.interpolationSource.position),
      xz(r.interpolationTarget.position), tostring(r.interpolationSourceTick), tostring(r.interpolationNewestTick))
  end)
  return ok and line or ("? " .. tostring(line))
end
local function burst(world, me, under)
  if B.bursts >= 2 or B.done == under then return end
  if not B.id or B.id ~= under then
    local okc, c = pcall(function() return world:get("CurrentTransform", under).transform.position end)
    if not (okc and c) then return end
    if B.id ~= under then B.id, B.first, B.n, B.moved = under, copy(c), 0, false return end
  end
  local c = world:get("CurrentTransform", under).transform.position
  if not B.moved then
    if c.x == B.first.x and c.z == B.first.z then return end
    B.moved, B.t0, B.first = true, os.clock(), copy(c)
  end
  B.n = B.n + 1
  emf.log(string.format("fly_test (game) draw %d/%d %d %.0f ms: piece %s | me %s", B.bursts + 1, B.n, under, (os.clock() - B.t0) * 1000,
    rt_line(world, under, B.first), rt_line(world, me, B.first)))
  if B.n >= 40 then B.bursts, B.id, B.done = B.bursts + 1, nil, under end  -- (one burst a piece: a flight)
end

local function measure(world)
  if (C.said >= 24 and B.bursts >= 2) or not emf.local_player then return end
  local me = emf.local_player()
  if not me then return end
  local okm, mc = pcall(world.get, world, "MovementCollider", me)
  if not (okm and mc) then return end
  local under = 0
  pcall(function() local r = mc.results if r.m_isSet then under = r.m_value.attachmentEntityId end end)
  if under == 0 then C.on = nil B.id = nil return end
  pcall(burst, world, me, under)
  local okc, cur = pcall(function() return world:get("CurrentTransform", under).transform.position end)
  local okr, ren = pcall(function() return world:get("RenderTransform", under).transform.position end)
  if not (okc and cur and okr and ren) then return end
  local now = os.clock()
  local m = C.on
  if not m or m.id ~= under then
    C.on = { id = under, t0 = now, cur = copy(cur), ren = copy(ren), last_upd = now, upd = 0, gap_max = 0, gap_sum = 0,
             steps = 0, mv_sum = 0, mv_min = math.huge, mv_max = 0, still = 0 }
    return
  end
  if cur.x ~= m.cur.x or cur.y ~= m.cur.y or cur.z ~= m.cur.z then
    local gap = now - m.last_upd
    m.upd, m.gap_sum, m.gap_max, m.last_upd = m.upd + 1, m.gap_sum + gap, math.max(m.gap_max, gap), now
    m.cur = copy(cur)
  end
  local mv = dist(ren, m.ren)
  m.ren = copy(ren)
  m.steps, m.mv_sum, m.mv_min, m.mv_max = m.steps + 1, m.mv_sum + mv, math.min(m.mv_min, mv), math.max(m.mv_max, mv)
  if mv < 1e-6 then m.still = m.still + 1 end
  local span = now - m.t0
  if span >= 5 and C.said < 24 then
    C.said = C.said + 1
    emf.log(string.format("fly_test (game): on %d for %.1f s: %d updates from the server (%.1f a s, %.0f ms apart, most %.0f); %d steps of the game (%.1f a s): drawn move %.3f m a step (%.3f to %.3f), %d steps not moved",
      under, span, m.upd, m.upd / span, m.upd > 0 and m.gap_sum / m.upd * 1000 or 0, m.gap_max * 1000, m.steps, m.steps / span,
      m.steps > 0 and m.mv_sum / m.steps or 0, m.steps > 0 and m.mv_min or 0, m.mv_max, m.still))
    C.on = nil
  end
end

-- (0.15.710, owner 20:05 "go ahead" on the smoothing; 20:25 on 709, the server moving by its ticks again: "not much
-- different, maybe a little more smooth"; his game's log: now an even 0.05 m a tick, but each update holds 2 ticks
-- (0.10 m) or 3 (0.15 m) and his game draws every update over one of its steps: the speed on screen jumps by half every
-- few updates.) THE SMOOTHING, in the player's game: the flight's pieces (entities with MovingPlatform and DoNotSave:
-- the game's test platforms and FlameKit's cubes; looked for all the time, a part each step) are drawn at an even pace. Each piece's
-- updates are kept by their tick (RenderTransform.interpolationNewestTick, its interpolationTarget = the update); one
-- drawing tick D for all of them advances each step by the ticks a step brings on average and is pulled gently towards
-- LAG ticks behind the newest; each piece's RenderTransform.interpolationTarget is written as its position at D (between
-- the two updates around it) and interpolationSource as the last one written: the engine then slides it evenly between
-- them. The player himself, standing on one, gets the same correction as that piece (so he stays on it). Only the
-- drawing changes: CurrentTransform (where things are, what is stood on) stays the server's.
local LAG = 3            -- ticks behind the newest update (50 ms)
local S = { pieces = {}, scan_at = -1, D = nil, rate = 2, lastN = nil, log = nil, said = 0, found_said = 0 }
-- (each step looks at SCAN_STEP of the world's entities, so the search never costs one step much; a full pass takes
-- about a second in a busy world)
local SCAN_STEP = 400
-- (0.15.711) A piece is also any entity moving exactly with the one he stands on (its last update the same move, within
-- 1 mm, and within 60 m): the pieces of his flight, whatever parts his game gives them, and other riders.
local function moving_with(world, id, ref)
  if not ref then return false end
  local ok, r = pcall(world.get, world, "RenderTransform", id)
  if not (ok and r) then return false end
  local t, f = r.interpolationTarget.position, r.interpolationSource.position
  local mm = M / 1000
  return math.abs((t.x - f.x) - ref.dx) < mm and math.abs((t.y - f.y) - ref.dy) < mm and math.abs((t.z - f.z) - ref.dz) < mm and
    (ref.dx ~= 0 or ref.dy ~= 0 or ref.dz ~= 0) and math.abs(t.x - ref.x) < 60 * M and math.abs(t.z - ref.z) < 60 * M
end
local function smooth_scan(world, now, ref, me)
  if not S.scan then
    if now < S.scan_at then return end
    local ok, list = pcall(world.entities, world)
    if not ok or type(list) ~= "table" then
      S.scan_at = now + 1
      if not S.list_said then S.list_said = true emf.log("fly_test (game) smooth: the world's entities cannot be listed here: " .. tostring(list)) end
      return
    end
    S.scan = { list = list, i = 0, found = {} }
  end
  local sc = S.scan
  local last = math.min(#sc.list, sc.i + SCAN_STEP)
  for k = sc.i + 1, last do
    local id = sc.list[k]
    local was = S.pieces[id]
    local fresh = was and #was.samples > 0 and S.lastN and S.lastN - was.samples[#was.samples].t < 120  -- (still getting updates)
    if id ~= me and (fresh or (has(world, "MovingPlatform", id) and has(world, "DoNotSave", id)) or moving_with(world, id, ref)) then
      sc.found[id] = S.pieces[id] or { samples = {} }
    end
  end
  sc.i = last
  if last < #sc.list then return end
  local n = 0
  for _ in pairs(sc.found) do n = n + 1 end
  S.pieces, S.scan, S.scan_at = sc.found, nil, now + 1
  if n ~= (S.said_n or 0) and S.found_said < 10 then
    S.said_n = n
    S.found_said = S.found_said + 1
    emf.log(string.format("fly_test (game) smooth: %d moving pieces to draw evenly (of %d entities)", n, #sc.list))
  end
end
local function at_tick(sm, D)  -- a piece's position at drawing tick D from its updates
  local n = #sm
  if n == 0 then return nil end
  if D <= sm[1].t then return sm[1].x, sm[1].y, sm[1].z end
  for k = 2, n do
    local a, b = sm[k - 1], sm[k]
    if D <= b.t then
      local f = (D - a.t) / (b.t - a.t)
      return a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f, a.z + (b.z - a.z) * f
    end
  end
  if n >= 2 then  -- past the newest: on at the last pace (a late update)
    local a, b = sm[n - 1], sm[n]
    local f = math.min((D - b.t) / (b.t - a.t), 2)
    return b.x + (b.x - a.x) * f, b.y + (b.y - a.y) * f, b.z + (b.z - a.z) * f
  end
  return sm[n].x, sm[n].y, sm[n].z
end
-- (0.15.711) 0.15.710 found no pieces in his game (no "smooth:" line): once, which parts the piece he rides has there
local PARTS = { "MovingPlatform", "DoNotSave", "ModelResource", "ModelComponent", "ColliderResourceComponent", "InertialFrame",
  "NetworkMovementVelocity", "ScaleComponent", "RenderTransform", "LastTransform" }
local function parts_of(world, id)
  local out = {}
  for _, c in ipairs(PARTS) do if has(world, c, id) then out[#out + 1] = c end end
  return table.concat(out, " ")
end
local function smooth(world)
  if not emf.local_player then return end
  local now = os.clock()
  local me = emf.local_player()
  local under = 0
  pcall(function()
    local r = world:get("MovementCollider", me).results
    if r.m_isSet then under = r.m_value.attachmentEntityId end
  end)
  local ref  -- the move of the piece he stands on in its last update (the engine's, before this step's writing)
  if under ~= 0 then
    pcall(function()
      local r = world:get("RenderTransform", under)
      local t, f = r.interpolationTarget.position, r.interpolationSource.position
      local pc = S.pieces[under]
      local fx, fy, fz = f.x, f.y, f.z
      if pc and pc.ex then fx, fy, fz = pc.ex, pc.ey, pc.ez end  -- (its source was written by the smoothing: the update before)
      if pc and pc.ex and t.x == pc.dx and t.y == pc.dy and t.z == pc.dz then return end  -- (no new update this step)
      ref = { dx = t.x - fx, dy = t.y - fy, dz = t.z - fz, x = t.x, z = t.z }
    end)
    if S.pieces[under] == nil and ref then S.pieces[under] = { samples = {} } end  -- (the one he stands on, at once)
  end
  smooth_scan(world, now, ref, me)
  if under ~= 0 and not S.parts_said and not S.pieces[under] and has(world, "RenderTransform", under) then
    S.parts_said = true
    local n = 0
    for _ in pairs(S.pieces) do n = n + 1 end
    emf.log(string.format("fly_test (game) smooth: he stands on %d, not one of the %d pieces found; it has: %s", under, n, parts_of(world, under)))
  end
  if next(S.pieces) == nil then S.D = nil return end
  -- the updates
  local N
  for id, pc in pairs(S.pieces) do
    local ok, r = pcall(world.get, world, "RenderTransform", id)
    if ok and r then
      local t = r.interpolationNewestTick
      local sm = pc.samples
      if t and (#sm == 0 or t > sm[#sm].t) then
        local p = r.interpolationTarget.position
        sm[#sm + 1] = { t = t, x = p.x, y = p.y, z = p.z }
        if #sm > 8 then table.remove(sm, 1) end
      end
      pc.r = r
      if t and (not N or t > N) then N = t end
    else
      pc.r = nil
    end
  end
  if not N then return end
  -- the drawing tick
  if S.lastN and N > S.lastN then S.rate = S.rate * 0.95 + (N - S.lastN) * 0.05 end
  S.lastN = N
  if not S.D or math.abs(N - LAG - S.D) > 12 then S.D = N - LAG
  else S.D = S.D + S.rate + 0.1 * ((N - LAG) - (S.D + S.rate)) end
  -- (0.15.712, owner 20:41 on 711 "worse maybe"; his log: in a step the engine has ALREADY taken the new update (its
  -- interpolationTarget) and worked out the drawn transform from it before FlameKit's step runs, and keeps the written
  -- interpolationSource: 711 only moved the slide's start back, so the drawing went from the even position to the raw
  -- update: worse.) Now each step the drawn transform itself, the slide's start and its end are all the even position;
  -- the newest update is read from the piece's kept updates (the engine's target is FlameKit's between updates).
  -- He, on one: his newest update (his own, kept by its tick) moved by that piece's correction (even position - its
  -- newest update).
  local mr
  if under ~= 0 then
    pcall(function()
      mr = world:get("RenderTransform", me)
      local t = mr.interpolationNewestTick
      if t and (not S.me_raw or t > S.me_raw.t) then
        local p = mr.interpolationTarget.position
        S.me_raw = { t = t, x = p.x, y = p.y, z = p.z }
      end
    end)
  end
  for id, pc in pairs(S.pieces) do
    local r = pc.r
    if r and #pc.samples >= 2 then
      local x, y, z = at_tick(pc.samples, S.D)
      x, y, z = math.floor(x), math.floor(y), math.floor(z)
      local raw = pc.samples[#pc.samples]
      for _, f in ipairs({ r.transform.position, r.interpolationSource.position, r.interpolationTarget.position }) do
        f.x, f.y, f.z = x, y, z
      end
      if id == under and mr and S.me_raw then
        pcall(function()
          local cx, cy, cz = S.me_raw.x + (x - raw.x), S.me_raw.y + (y - raw.y), S.me_raw.z + (z - raw.z)
          for _, f in ipairs({ mr.transform.position, mr.interpolationSource.position, mr.interpolationTarget.position }) do
            f.x, f.y, f.z = cx, cy, cz
          end
        end)
        -- the log: how evenly the ridden piece is drawn now, over 150 steps of its flight (one a ride, at most 4 a game)
        if pc.dx and S.said < 4 then
          local mv = math.sqrt((x - pc.dx) ^ 2 + (y - pc.dy) ^ 2 + (z - pc.dz) ^ 2) / M
          local L = S.log
          if not L or L.id ~= id then L = { id = id, n = 0, sum = 0, lo = math.huge, hi = 0 } S.log = L end
          if mv > 0 then
            L.n, L.sum, L.lo, L.hi = L.n + 1, L.sum + mv, math.min(L.lo, mv), math.max(L.hi, mv)
            if L.n == 150 then
              S.said = S.said + 1
              emf.log(string.format("fly_test (game) smooth: on %d, 150 steps: drawn move %.3f m a step (%.3f to %.3f), drawing %.1f ticks behind, %.2f ticks a step",
                id, L.sum / L.n, L.lo, L.hi, N - S.D, S.rate))
            end
          end
        end
      end
      pc.dx, pc.dy, pc.dz = x, y, z
      pc.ex, pc.ey, pc.ez = raw.x, raw.y, raw.z
    end
  end
end
function F.client_tick(world)
  measure(world)  -- (what the engine had, before the smoothing writes)
  smooth(world)
end

function F.setup(k)
  kit = k
  pcall(emf.command, "flytest", "[n] [way] [material]|look [material ...]|off: a deck and n cubes (the game's moving platforms) that fly a circle (admins; a test)",
    kit.guard(F, command, "the fly test command"), { players = true })
end

return F
