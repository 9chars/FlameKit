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
--   /flamekit.flytest models  (0.15.699) FlameKit's cube with four of the game's own models, still, in a row (the cube
--                           MODEL: a model's texture moves with it; the voxel drawing's slides, owner 16:17 / 17:57)
--   /flamekit.flytest look  (0.15.693) four still cubes in a row east of you, 3 m apart, nearest first, each drawn
--                           another way (LOOKS below), to see which draws a solid block
--   /flamekit.flytest [n] [way] [material]   (0.15.692) a material number (1-255): the cubes also get the game's
--                           VoxelModelResourceComponent {model = the 2 m Cube's voxel model, materialOverride = the
--                           material}: do they then look like a building block in that material? (THE BLOCK LOOK)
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
local STEP_S = 1 / 60
local WAYS = { "pos", "net", "all" }
local WAY_OK = {}
for _, w in ipairs(WAYS) do WAY_OK[w] = true end
local PHASE_S = 20  -- seconds of each piece mode (plain, smooth) in turn
local NET0 = { NetworkMovementVelocity = { speed = 0, direction = { x = 0, y = 0, z = 1 } } }
local CUBE_VOXELS = "fce81735-b3c7-4e56-baf5-8540e0b54a7e"  -- VoxelModelResource 4 x 4 x 4 cells (2 m), all filled
-- (0.15.693) owner 15:52 on 0.15.692's cubes (fce81735, material 250): "they look like the see-through build preview".
-- fce81735's cells are all 0x12, the build menu preview's value; the game's own voxel objects have real material
-- numbers in their cells. d157dfea-... is 4 x 4 x 4 cells too, all 0x0a (material 10). The four looks, nearest first:
local STONE_VOXELS = "d157dfea-093b-4393-95f1-ceb5bd093f48"
-- (0.15.699) owner 17:40 "fix the sliding textures", 17:57 "cube model": the voxel drawing's textures are projected from
-- the world (they slide over a moving block); a model's are its own. Four of the game's models that are 2 m boxes
-- (their templates' colliders: half 1, 1, 1), on FlameKit's cube, nearest first (0.15.700: the cube keeps the game's model
-- components, Prop_Collision_1x1x1's model by default; 0.15.699 gave them at the spawn: refused, 18:02):
-- (0.15.701) owner 18:16, a screenshot of 0.15.700's: all four the SAME red X (Prop_Collision_1x1x1's model, the
-- cube's own; or the game's "model not loaded" stand-in). Now, nearest first: the cube as it is; the cube given the
-- 2 m platform's lattice model (loaded, as the platform's template is); the cube given the cairn block's model; and the
-- cairn block PROP itself (its own template: how that model looks when loaded with it). { label, model or nil, template }
local MODELS = {
  { "FlameKit's cube as it is", nil },
  { "FlameKit's cube with the lattice model", "f79f1298-4a96-4089-ba10-e9a27b74edfa" },
  { "FlameKit's cube with the cairn block model", "3eabe05b-36ce-403c-91f2-4d8aa20d85f1" },
  { "the cairn block prop itself", nil, "5e5f8e86-c66b-4d44-ae3d-8ea6728ac25a" },
}
local LOOKS = {
  { "preview cube, material 250 (as 0.15.692)", CUBE_VOXELS, 250 },
  { "material-10 cube, no override", STONE_VOXELS, 0 },
  { "material-10 cube, material 250", STONE_VOXELS, 250 },
  { "preview cube, material 10", CUBE_VOXELS, 10 },
}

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
  if args[1] == "models" then  -- (0.15.699) FlameKit's cube with the game's box models, still
    clear(world)
    local x, y, z = world:position(who.entity)
    if not x then say("where are you? (no position)") return end
    T = { world = world, who = who.entity, x0 = x, y0 = y, z0 = z, way = "net", pieces = {}, mine = {}, todo = {}, t = -1,
          stats = { n = 0, sum = 0, most = 0 }, refused = {}, carried = 0, steps_on = 0, net_parts = 0, look_parts = 0, still = true }
    local names = {}
    for k, m in ipairs(MODELS) do
      T.todo[#T.todo + 1] = { guid = m[3] or FK_CUBE, dx = 3 + 3 * k, dz = 0, cube = true,
        parts = m[2] and { ModelResource = { model = m[2] } } or {} }  -- (0.15.700) the cube has the model components
      names[#names + 1] = k .. ": " .. m[1]
    end
    say("four in a row east of you, nearest first: " .. table.concat(names, "; ") .. ".")
    return
  end
  if args[1] == "look" then  -- (0.15.693) the four looks, still
    clear(world)
    local x, y, z = world:position(who.entity)
    if not x then say("where are you? (no position)") return end
    T = { world = world, who = who.entity, x0 = x, y0 = y, z0 = z, way = "net", pieces = {}, mine = {}, todo = {}, t = -1,
          stats = { n = 0, sum = 0, most = 0 }, refused = {}, carried = 0, steps_on = 0, net_parts = 0, look_parts = 0, still = true }
    local names = {}
    for k, l in ipairs(LOOKS) do
      T.todo[#T.todo + 1] = { guid = FK_CUBE, alt = CUBE, dx = 3 + 3 * k, dz = 0, cube = true,
        parts = { VoxelModelResourceComponent = { model = l[2], materialOverride = l[3] }, VoxelModelVolatile = {} } }
      names[#names + 1] = k .. ": " .. l[1]
    end
    say("four cubes east of you, nearest first: " .. table.concat(names, "; ") .. ".")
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
  if material and (material < 1 or material > 255) then say("the material is a number 1 to 255.") return end
  clear(world)
  local x, y, z = world:position(who.entity)
  if not x then say("where are you? (no position)") return end
  x = x + 6
  T = { world = world, who = who.entity, x0 = x, y0 = y, z0 = z, way = way, pieces = {}, mine = {}, todo = {}, t = -1,
        stats = { n = 0, sum = 0, most = 0 }, refused = {}, carried = 0, steps_on = 0, net_parts = 0, material = material,
        look_parts = 0 }
  T.todo[1] = { guid = DECK, dx = 0, dz = 0 }
  for _, c in ipairs(cells(n)) do
    if material then  -- (0.15.697) FlameKit's cube: its corner at the cell's, its top at the deck's
      T.todo[#T.todo + 1] = { guid = FK_CUBE, alt = CUBE, dx = c[1] * 2, dy = -2, dz = c[2] * 2, alt_dx = c[1] * 2 + 1, alt_dz = c[2] * 2 + 1, cube = true }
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
      local parts = s.parts or NET0
      if s.cube and T.material then  -- (0.15.692) THE BLOCK LOOK
        parts = { NetworkMovementVelocity = NET0.NetworkMovementVelocity,
                  VoxelModelResourceComponent = { model = CUBE_VOXELS, materialOverride = T.material }, VoxelModelVolatile = {} }
      end
      local ok, id = pcall(emf.spawn, world, s.guid, T.x0 + s.dx, T.y0 + (s.dy or 0), T.z0 + s.dz, parts)
      if not (ok and id) and s.alt then  -- (0.15.697) FlameKit's cube not in this world's templates: the game's platform
        if not T.alt_said then T.alt_said = true emf.log("fly_test: FlameKit's cube could not be spawned (" .. tostring(id) .. "): the game's 2 m platform instead") end
        s.guid, s.dx, s.dz, s.dy = s.alt, s.alt_dx or s.dx, s.alt_dz or s.dz, nil
        ok, id = pcall(emf.spawn, world, s.guid, T.x0 + s.dx, T.y0, T.z0 + s.dz, parts)
      elseif ok and id and s.alt then
        T.fk_cubes = (T.fk_cubes or 0) + 1
      end
      if ok and id then
        T.net_parts = T.net_parts + 1
        if parts ~= NET0 then
          T.look_parts = T.look_parts + 1
          if T.look_parts == 1 then  -- what the server's entity has now
            local okv, v = pcall(world.get, world, "VoxelModelResourceComponent", id)
            emf.log(string.format("fly_test: the first cube's VoxelModelResourceComponent on the server: %s",
              okv and v and (tostring(v.model) .. " material " .. tostring(v.materialOverride)) or ("none (" .. tostring(v) .. ")")))
          end
        end
      else
        if parts ~= NET0 and not T.look_said then T.look_said = true emf.log("fly_test: a spawn with the block look failed: " .. tostring(id)) end
        ok, id = pcall(emf.spawn, world, s.guid, T.x0 + s.dx, T.y0 + (s.dy or 0), T.z0 + s.dz)  -- (without them)
      end
      if ok and id then
        T.pieces[#T.pieces + 1] = { id = id, dx = s.dx, dy = s.dy or 0, dz = s.dz }
        T.mine[id] = true
      else emf.log("fly_test: a spawn failed: " .. tostring(id)) end
    end
    if #T.todo == 0 and T.still then  -- (0.15.693) the looks stay where they are
      emf.log(string.format("fly_test: the %d look cubes are out (%d with the voxel model, %d FlameKit's cubes)", #T.pieces, T.look_parts, T.fk_cubes or 0))
      return
    end
    if #T.todo == 0 then
      T.t = -BOARD_S
      tell(string.format("%d pieces out; %d s to step on.", #T.pieces, BOARD_S))
      emf.log(string.format("fly_test: %d of %d pieces spawned with a NetworkMovementVelocity, %d with the block look (material %s), %d FlameKit's cubes",
        T.net_parts, #T.pieces, T.look_parts, tostring(T.material), T.fk_cubes or 0))
    end
    return
  end
  if T.still then return end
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
  local ms = (os.clock() - c0) * 1000
  st.n, st.sum, st.most = st.n + 1, st.sum + ms, math.max(st.most, ms)
  if st.n >= 300 then
    emf.log(string.format("fly_test: %d pieces (%d not moved), %s: Lua %.3f ms a step (most %.3f) over %d steps; at %.1f, %.1f, %.1f; on it %d steps, carried (%s) %d",
      #T.pieces, lost, phase, st.sum / st.n, st.most, st.n, bx, by, bz, T.steps_on, tostring(T.way_now), T.carried))
    T.stats = { n = 0, sum = 0, most = 0 }
    T.steps_on, T.carried = 0, 0
  end
end

-- (0.15.693) In the player's game: what the moving piece he stands on has of the voxel model drawing (is the server's
-- VoxelModelResourceComponent sent to his game, and does his game make the drawing for it?). Owner 15:53, a screenshot
-- of 0.15.692's cubes: they still look like the lattice pieces. Logged when he steps onto another moving piece that
-- has one of them, at most 12 lines a game.
local C = { under = nil, said = 0 }
local VOXEL_PARTS = { "VoxelModelResourceComponent", "VoxelModel", "VoxelModelVolatile" }
function F.client_tick(world)
  if C.said >= 12 then return end
  local me = emf.local_player and emf.local_player()
  if not me then return end
  local under = 0
  local okm, mc = pcall(world.get, world, "MovementCollider", me)
  if not (okm and mc) then return end  -- (not there yet: the world is still loading)
  pcall(function()
    local r = mc.results
    if r.m_isSet then under = r.m_value.attachmentEntityId end
  end)
  if under == C.under then return end
  C.under = under
  if under == 0 then return end
  local out = {}
  for _, c in ipairs(VOXEL_PARTS) do
    local ok, v = pcall(world.get, world, c, under)
    if ok and v then
      if c == "VoxelModelResourceComponent" then out[#out + 1] = c .. " {" .. tostring(v.model) .. ", material " .. tostring(v.materialOverride) .. "}"
      elseif c == "VoxelModelVolatile" then out[#out + 1] = c .. " {lastModel " .. tostring(v.lastModel) .. ", lastMaterialOverride " ..
        tostring(v.lastMaterialOverride) .. ", isChangePending " .. tostring(v.isChangePending) .. "}"
      else out[#out + 1] = c .. " {renderModelHandle " .. tostring(v.renderModelHandle) .. ", renderBricksHandle " .. tostring(v.renderBricksHandle) .. "}" end
    end
  end
  C.said = C.said + 1
  emf.log(string.format("fly_test (game): standing on %d: %s", under, #out > 0 and table.concat(out, "; ") or "none of the voxel model parts"))
end

function F.setup(k)
  kit = k
  pcall(emf.command, "flytest", "[n] [way]|off: a deck and n cubes (the game's moving platforms) that fly a circle (admins; a test)",
    kit.guard(F, command, "the fly test command"), { players = true })
end

return F
