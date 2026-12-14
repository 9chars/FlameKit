-- features/ship.lua (0.15.713, owner 2026-12-13 21:04 "start with B first": flying ships built from FlameKit's cubes;
-- his picks 21:04: building while holding a ship tool item, left click places a cube where you look and right click
-- removes it (a see-through preview of the spot), and the first version has placing and removing on a deck, saving,
-- steering from a helm, and a picker for the block look and size).
--
-- STEP 1, a probe (log what the real game sends first): on the server, what a player's game tells of him each step:
--   /flamekit.ship probe   (admins, chat) for 60 s, every change of his PlayerInput.fromClient.digitalInput (the game's
--                          PlayerInputType bits by name: MainhandAction 0 = left click, Block 30 = right click, ...),
--                          .mask, the actionbar selection, the item in his hand (0.15.714: from the action bar's slot;
--                          713 read Equipment.equipmentImpacts: nothing), with his camera (fromClient.camera position, orientation) and his position.
-- STEP 2 (0.15.715): building on a deck with the Ship Tool (FlameKit Native: Tool_Ship_FK, item 0xb4f5dfef, a copied
-- Torch, 0.15.716-717 a copied Construction Hammer (its build mode keeps the clicks), since 0.15.718 a copied
-- Screwdriver; at the Workbench, FlameKit's tab, or /flamekit.give Tool_Ship_FK):
--   /flamekit.ship new [block]    (admins) the ship's deck 6 m east of you, its top at your feet: (0.15.719) 8 x 8 m of
--                                 FlameKit's 1 m cubes (block: a building material number, first 143, Wood), cubes
--                                 like any other (0.15.715-718: the game's 8 m platform, 7.5 m wide: off the grid)
--   /flamekit.ship remove         (admins) the ship goes (deck and cubes)
--   /flamekit.ship block <n>      your cubes' look: a building material number, 128-254 (first: 128)
--   /flamekit.ship size 2|1|0.5   your cubes' size in metres (first: 1)
--   /flamekit.ship undo           (0.15.720, owner 07:27 "I dont have an undo option") takes back the last placed or
--                                 taken cube (the last 50 of this session); also the game's undo input (BuildingUndo,
--                                 if the game sends it with the Ship Tool in hand)
--   /flamekit.ship                what is set
-- Holding the Ship Tool near the ship: where you look (the server has your camera: PlayerInput.fromClient.camera, the
-- crosshair's ray = the camera's turn applied to +z) the spot beside the first cube or deck cell the ray meets shows
-- as a see-through outline (FlameKit's preview templates, a9789d6e-e8d5-428b-a001-04<size>00000000); left click
-- (MainhandAction, pressed) puts a cube there (FlameKit's cube look of your block, your size), right click (Block,
-- pressed) takes away the cube you look at. The ship is a grid of 0.5 m cells from its place (the deck's top
-- middle: the deck's cubes are cells -8..7 across, -2..-1 down); a cube of size n cells sits on its own size's grid
-- (a 2 m cube at multiples of 2 m). The ship is saved in ships.json (its place and every cube, v 2) and put back when
-- the world loads (a v 1 save, with the game's platform as its deck, gets the cube deck).
-- STEP 3 (0.15.721, owner 07:46 "steering from a helm"; his picks: keys, held at the helm; turning smoothly):
--   /flamekit.ship helm [off]     the cube you look at (with your camera) becomes the helm (one a ship; saved)
-- With the Ship Tool in hand, right click on the helm takes it (instead of taking the cube away): you are held at your
-- place on the ship while W / S speed it forward / back (up to 5 m/s, along its front: the deck's +z when made), A / D
-- turn it left / right (up to 30 degrees a second, round the ship's place), Jump / Crouch lift / lower it (2.5 m/s); the speeds
-- change smoothly (2.5 m/s and 1 rad/s each second). Right click again (anywhere) lets the helm go; the ship then slows
-- to a stop. While the ship moves, every cube is put at its place and turn each step (CurrentTransform position and
-- orientation, a turn round y), and every player standing on a cube of it (MovementCollider.attachmentEntityId) is
-- carried with it (core/ride.lua, way "net": position and network speed; the one at the helm to his place). The
-- grid, the preview and the clicks follow the ship (the camera's ray taken into the ship's own frame). Saved: its place
-- and turn (yaw) with the cubes (every 5 s while it moves, and when it stops).
-- (0.15.722) each cube is spawned with a NetworkMovementVelocity and gets the ship's speed at its place while it
-- moves (0 when it stops), so the player's game moves it on between its updates (they came at different times: the
-- ship flew apart while moving and came together when stopped); A / D the right way round.
-- (0.15.724) that was not it (08:14 "blocks still fly a apart"): fly_test's smoothing drew some of the cubes late in
-- his game. Now core/hold.lua draws the whole moving ship as one in the player's game (F.client_tick).
-- (The block and size picker panel comes next.)
-- Uses only core modules (rule 0b).

local admins = require("core.admins")
local players = require("core.players")
local ride = require("core.ride")
local hold = require("core.hold")

local F = { id = "ship", title = "Ship" }  -- no panel yet
local kit

-- keen::ecs::PlayerInputType (build 1313305, the game's enum)
local INPUT = { "MainhandAction", "MainhandAction_Tap", "MainhandAction_Hold", "MainhandAction_Release", "SecondaryBuildingAction",
  "ContextualAction", "ContextualAction_Tap", "ContextualAction_Hold", "AreaLoot", "SpecialAbility", "SpecialAbility_Tap",
  "SpecialAbility_Hold", "DropItem", "CancelAction", "QuickUse0", "QuickUse1", "QuickUse2", "QuickUse3", "QuickUse4", "QuickUse5",
  "QuickUse6", "QuickUse7", "QuickUse0_Release", "QuickUse1_Release", "QuickUse2_Release", "QuickUse3_Release", "QuickUse4_Release",
  "QuickUse5_Release", "QuickUse6_Release", "QuickUse7_Release", "Block", "Evade", "Jump", "HeadDive", "SwimStartDiving",
  "DiveAscend", "DiveDescend", "Glider", "Respawn", "BuildingModeFly", "BuildingModeFlyHorizonLock", "BuildingUndo",
  "BuildingBlueprintSnapping", "BuildingVoxelGridSnapping", "LockCombatTarget", "CombatTargetSelect1dLeft",
  "CombatTargetSelect1dRight", "CombatTargetSelect2dLeft", "CombatTargetSelect2dRight", "CombatTargetSelect2dUp",
  "CombatTargetSelect2dDown", "RangedCombatArm", "RangedCombatShoot", "RangedCombatShoot_Tap", "Sprint", "Walk", "Sneak" }
local PROBE_S = 60
local STEP_S = 1 / 60

local P = nil  -- the probe: { world, who, left (s), last (text) }

local M = 2 ^ 32                    -- the game's position unit per metre
local CELL = 0.5                    -- the ship's grid (m)
local SHIP_TOOL = 0xb4f5dfef        -- Tool_Ship_FK (FlameKit Native custom_blocks.cpp)
local DECK_BLOCK = 143               -- the deck's first block (Wood, Building_29_buildings_set_Wood_01)
local REACH = 8                     -- m from the player to a cube he places or takes
local RAY = 14                      -- m along the crosshair from the camera
local SIZES = { [2] = { cells = 4, ix = 0 }, [1] = { cells = 2, ix = 1 }, [0.5] = { cells = 1, ix = 2 } }
local MAX_CUBES = 2000
local COOL = 15                     -- steps (0.25 s) after a placed or taken cube before the next (0.15.720)
local LEFT, BLOCK, UNDO = 1 << 0, 1 << 30, 1 << 41  -- PlayerInputType MainhandAction, Block, BuildingUndo
local UNDO_MAX = 50
local JUMP, SNEAK = 1 << 32, 1 << 56  -- PlayerInputType Jump, Sneak
local VMAX, VUP, TURN = 5, 2.5, math.rad(30)  -- m/s forward, m/s up/down, rad/s turning
local ACC, TURN_ACC = 2.5, 1.0                -- their change each second
local SAVE_MOVING = 300                       -- steps between saves while moving

local function look_guid(m, ix) return string.format("a9789d6e-e8d5-428b-a001-01%02x000000%02x", ix, m) end
local function preview_guid(ix) return string.format("a9789d6e-e8d5-428b-a001-04%02x00000000", ix) end

-- the ship: { world, x0, y0, z0 (m: its place, the deck's top middle), cubes = { [key] = {i, j, k, n (cells), m (look),
-- id} }, occ = { "i,j,k" -> key }, todo = { cubes to spawn } }; per player: { preview, preview_ix, bits, m, size }
local S = { ship = nil, loaded = false, who = {} }

local function say(text)
  emf.log("ship: " .. text)
  pcall(emf.reply, "flamekit.ship: " .. text)
end

local function bits(v)
  local out = {}
  for k, name in ipairs(INPUT) do
    if v & (1 << (k - 1)) ~= 0 then out[#out + 1] = name end
  end
  return #out > 0 and table.concat(out, "+") or "-"
end

local function item_name(id)
  if not id or id == 0 then return nil end
  local ok, info = pcall(emf.item_info, id)
  return ok and type(info) == "table" and info.name or nil
end

-- What his game sends now: a key (what to compare) and the line's text.
local function read(world, who)
  local inp = world:get("PlayerInput", who)
  if not inp then return nil end
  local c = inp.fromClient
  local d = math.tointeger(c.digitalInput) or 0
  local items = {}
  local sel = "?"
  pcall(function() sel = tostring(c.actionbarSelectionAction.selectedIndex.index) end)
  -- (0.15.714; 713's Equipment read gave nothing) the item in hand: the action bar's slot `sel` (the player's
  -- SlotSelection.actionbarEntityIds: 8-slot inventories, core/bag.lua)
  local okh, held = pcall(function()
    local i = tonumber(sel)
    local bar = world:get("SlotSelection", who).actionbarEntityIds
    local inv = world:get("Inventory", bar[i // 8 + 1])
    local st = inv.slots[i % 8 + 1]
    return st.id
  end)
  if okh and held and held ~= 0 then items[#items + 1] = string.format("hand %x%s", held, item_name(held) and (" " .. item_name(held)) or "")
  elseif not okh then items[#items + 1] = "hand ? (" .. tostring(held) .. ")" end
  -- (0.15.717) with the Ship Tool a copied Construction Hammer (0.15.716) the clicks do not come as input bits (21:57
  -- probe: none): the game's building cursor (fromClient.cursorInput: primaryFlags, secondaryFlags, its transforms)
  local cur = "?"
  pcall(function()
    local ci = c.cursorInput
    local p1, p2 = ci.primaryTransform.position, ci.secondaryTransform.position
    cur = string.format("cursor flags %s/%s, attached %s, voxel %s, at %.2f %.2f %.2f / %.2f %.2f %.2f", tostring(ci.primaryFlags),
      tostring(ci.secondaryFlags), tostring(ci.isCursorAttachedToProp), tostring(ci.hoveredVoxelMaterialId), p1.x, p1.y, p1.z, p2.x, p2.y, p2.z)
  end)
  local key = string.format("%x|%s|%s|%s|%s", d, tostring(c.mask), sel, table.concat(items, ","), cur:gsub(", at .*", ""))
  local cam = "?"
  pcall(function()
    local p, o = c.camera.position, c.camera.orientation
    cam = string.format("camera %.2f %.2f %.2f, turned %.3f %.3f %.3f %.3f, distance %.2f", p.x, p.y, p.z, o.x, o.y, o.z, o.w, c.camera.distance)
  end)
  local x, y, z = world:position(who)
  local text = string.format("input %s; mask %s; actionbar %s; %s; %s; %s; he at %.2f %.2f %.2f", bits(d), tostring(c.mask), sel,
    #items > 0 and table.concat(items, ", ") or "hand empty", cur, cam, x or 0, y or 0, z or 0)
  return key, text
end

-- ---- the ship ----
local function cell_key(i, j, k) return i .. "," .. j .. "," .. k end

local function save()
  local sh = S.ship
  if not sh then kit.store.save("ships", {}) return end
  local cubes = {}
  for _, c in pairs(sh.cubes) do cubes[#cubes + 1] = { c.i, c.j, c.k, c.n, c.m } end
  kit.store.save("ships", { ship = { v = 2, x = sh.x0, y = sh.y0, z = sh.z0, yaw = sh.yaw, helm = sh.helm, cubes = cubes } })
end

-- A new ship (nothing spawned yet). undo: what was done, newest last ({ add = key } or { gone = {i, j, k, n, m} }).
-- (0.15.721) yaw: its turn round y (radians); byid: cube entity -> key; helm: a cube's key; pilot: who has the helm;
-- v, vy, w: its speeds (forward m/s, up m/s, turning rad/s).
local function new_ship(world, x, y, z)
  return { world = world, x0 = x, y0 = y, z0 = z, yaw = 0, cubes = {}, occ = {}, todo = {}, n = 0, undo = {}, byid = {},
           v = 0, vy = 0, w = 0, since_save = 0 }
end

local function did(sh, what)
  sh.undo[#sh.undo + 1] = what
  if #sh.undo > UNDO_MAX then table.remove(sh.undo, 1) end
end

local function add_cube(sh, i, j, k, n, m)
  local key = cell_key(i, j, k)
  local c = { i = i, j = j, k = k, n = n, m = m }
  sh.cubes[key] = c
  sh.n = sh.n + 1
  for a = 0, n - 1 do for b = 0, n - 1 do for d = 0, n - 1 do sh.occ[cell_key(i + a, j + b, k + d)] = key end end end
  sh.todo[#sh.todo + 1] = key
  return c
end

-- The deck: 8 x 8 m of 1 m cubes of block m, their top at the ship's place.
local function add_deck(sh, m)
  for i = -8, 6, 2 do for k = -8, 6, 2 do
    if not sh.occ[cell_key(i, -2, k)] then add_cube(sh, i, -2, k, 2, m) end
  end end
end

local function remove_cube(world, sh, key)
  local c = sh.cubes[key]
  if not c then return end
  for a = 0, c.n - 1 do for b = 0, c.n - 1 do for d = 0, c.n - 1 do sh.occ[cell_key(c.i + a, c.j + b, c.k + d)] = nil end end end
  if c.id then pcall(emf.destroy, world, c.id) sh.byid[c.id] = nil end
  if sh.helm == key then sh.helm = nil end
  sh.cubes[key] = nil
  sh.n = sh.n - 1
end

-- (0.15.721) the ship's frame: a point in it (m from its place, along its own axes) to the world and back; its turn
-- rotates +z towards +x (the quaternion (0, sin(yaw/2), 0, cos(yaw/2))).
local function to_world(sh, lx, ly, lz, yaw)
  local c, s = math.cos(yaw or sh.yaw), math.sin(yaw or sh.yaw)
  return sh.x0 + lx * c + lz * s, sh.y0 + ly, sh.z0 - lx * s + lz * c
end
local function to_local(sh, x, y, z)
  local c, s = math.cos(sh.yaw), math.sin(sh.yaw)
  local dx, dz = x - sh.x0, z - sh.z0
  return dx * c - dz * s, y - sh.y0, dx * s + dz * c
end
local function dir_local(sh, dx, dy, dz)
  local c, s = math.cos(sh.yaw), math.sin(sh.yaw)
  return dx * c - dz * s, dy, dx * s + dz * c
end

-- The middle of a cube of n cells at cell (i, j, k), in the world (m).
local function centre(sh, i, j, k, n)
  return to_world(sh, (i + n / 2) * CELL, (j + n / 2) * CELL, (k + n / 2) * CELL)
end

-- (0.15.722) entity id's NetworkMovementVelocity (the cubes are spawned with one: NET0).
local NET0 = { NetworkMovementVelocity = { speed = 0, direction = { x = 0, y = 0, z = 1 } } }
local function set_speed(world, id, vx, vy, vz)
  local n = world:get("NetworkMovementVelocity", id)
  local sp = math.sqrt(vx * vx + vy * vy + vz * vz)
  n.speed = sp
  if sp > 1e-6 then n.direction.x, n.direction.y, n.direction.z = vx / sp, vy / sp, vz / sp end
end

-- Puts entity id at world place x, y, z turned by the ship's yaw.
local function put(world, id, x, y, z, yaw)
  local t = world:get("CurrentTransform", id).transform
  t.position.x, t.position.y, t.position.z = math.floor(x * M), math.floor(y * M), math.floor(z * M)
  local o = t.orientation
  o.x, o.y, o.z, o.w = 0, math.sin(yaw / 2), 0, math.cos(yaw / 2)
end

-- The crosshair's ray: the camera's place (m) and the direction its turn gives +z.
local function aim(world, who)
  local c = world:get("PlayerInput", who).fromClient.camera
  local p, q = c.position, c.orientation
  local x, y, z, w = q.x, q.y, q.z, q.w
  return p.x / M, p.y / M, p.z / M, 2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)
end

-- Along the ray in the ship's grid (Amanatides-Woo): the first taken cell and the free one before it, and (0.15.720)
-- the free cell touching the most taken ones (faces; the first of those): owner 07:25 "if I accidently remove a cube, I
-- cannot get a new one down": through a hole at the deck's edge the ray meets nothing; the hole's cell touches its
-- sides, a cell over the deck only the deck under it.
local function cast(sh, px, py, pz, dx, dy, dz)
  px, py, pz = to_local(sh, px, py, pz)  -- (0.15.721) in the ship's own frame
  dx, dy, dz = dir_local(sh, dx, dy, dz)
  local ox, oy, oz = px / CELL, py / CELL, pz / CELL
  local i, j, k = math.floor(ox), math.floor(oy), math.floor(oz)
  local function axis(o, d, c)
    if d > 0 then return 1, (c + 1 - o) / d, 1 / d end
    if d < 0 then return -1, (o - c) / -d, 1 / -d end
    return 0, math.huge, math.huge
  end
  local si, ti, di = axis(ox, dx, i)
  local sj, tj, dj = axis(oy, dy, j)
  local sk, tk, dk = axis(oz, dz, k)
  local prev, touch, most = nil, nil, 0
  local limit = RAY / CELL
  local occ = sh.occ
  while true do
    local hit = occ[cell_key(i, j, k)]
    if hit then return hit, i, j, k, prev, touch end
    prev = { i, j, k }
    local faces = (occ[cell_key(i + 1, j, k)] and 1 or 0) + (occ[cell_key(i - 1, j, k)] and 1 or 0) + (occ[cell_key(i, j + 1, k)] and 1 or 0) +
                  (occ[cell_key(i, j - 1, k)] and 1 or 0) + (occ[cell_key(i, j, k + 1)] and 1 or 0) + (occ[cell_key(i, j, k - 1)] and 1 or 0)
    if faces > most then touch, most = prev, faces end
    local t
    if ti <= tj and ti <= tk then i, t, ti = i + si, ti, ti + di
    elseif tj <= tk then j, t, tj = j + sj, tj, tj + dj
    else k, t, tk = k + sk, tk, tk + dk end
    if t > limit then return nil, nil, nil, nil, nil, touch end
  end
end

-- Where a cube of n cells would go for the free cell e: on its size's grid; nil if a cell there is taken.
local function spot(sh, e, n)
  local i, j, k = e[1] // n * n, e[2] // n * n, e[3] // n * n
  for a = 0, n - 1 do for b = 0, n - 1 do for d = 0, n - 1 do
    if sh.occ[cell_key(i + a, j + b, k + d)] then return nil end
  end end end
  return i, j, k
end

local function who_of(pid)
  local w = S.who[pid]
  if not w then w = { m = 128, size = 1, bits = 0 } S.who[pid] = w end
  return w
end

local function in_hand(world, pid)
  local ok, id = pcall(function()
    local i = world:get("PlayerInput", pid).fromClient.actionbarSelectionAction.selectedIndex.index
    local bar = world:get("SlotSelection", pid).actionbarEntityIds
    return world:get("Inventory", bar[i // 8 + 1]).slots[i % 8 + 1].id
  end)
  return ok and id or nil
end

local function hide_preview(world, w)
  if w.preview then pcall(emf.destroy, world, w.preview) end
  w.preview, w.preview_ix = nil, nil
end

local function show_preview(world, w, ix, x, y, z, yaw)
  if w.preview and w.preview_ix ~= ix then hide_preview(world, w) end
  if not w.preview then
    local ok, id = pcall(emf.spawn, world, preview_guid(ix), x, y, z)
    if ok and id then w.preview, w.preview_ix = id, ix
    elseif not S.preview_said then S.preview_said = true emf.log("ship: the preview could not be spawned: " .. tostring(id)) end
    return
  end
  pcall(put, world, w.preview, x, y, z, yaw)
end

-- Takes back the newest thing done: "" or why not (nothing to undo; its cells taken since).
local function undo(world, sh)
  local u = table.remove(sh.undo)
  if not u then return "nothing to undo" end
  if u.add then
    if not sh.cubes[u.add] then return "the cube is gone already" end
    remove_cube(world, sh, u.add)
  else
    local i, j, k, n, m = table.unpack(u.gone)
    for a = 0, n - 1 do for b = 0, n - 1 do for d = 0, n - 1 do
      if sh.occ[cell_key(i + a, j + b, k + d)] then return "its place is taken now" end
    end end end
    add_cube(sh, i, j, k, n, m)
  end
  save()
  return ""
end

-- ---- the helm and steering (0.15.721) ----
local function tell(world, pid, text) pcall(emf.tell, world, pid, "Ship: " .. text) end

local function take_helm(world, sh, pid)
  if sh.pilot and sh.pilot ~= pid then tell(world, pid, "someone has the helm.") return end
  local x, y, z = world:position(pid)
  if not x then return end
  sh.pilot = pid
  sh.pilot_at = { to_local(sh, x, y, z) }
  tell(world, pid, "you have the helm: W / S forward and back, A / D turn, Jump / Crouch up and down; right click lets it go.")
  emf.log(string.format("ship: player %d took the helm", pid))
end

local function leave_helm(world, sh, why)
  if not sh.pilot then return end
  local pid = sh.pilot
  sh.pilot, sh.pilot_at = nil, nil
  ride.off(world, pid)
  tell(world, pid, why or "you let the helm go.")
  emf.log("ship: the helm let go (" .. (why or "by him") .. ")")
end

local function toward(v, target, step)
  if v < target then return math.min(v + step, target) end
  return math.max(v - step, target)
end

-- One step of the ship's flight: its speeds from the helm's keys, its new place and turn, and everything on it moved.
local function steer_step(world, sh)
  local stick_x, stick_y, bits = 0, 0, 0
  if sh.pilot then
    local ok = pcall(function()
      local c = world:get("PlayerInput", sh.pilot).fromClient
      stick_x, stick_y = c.movementStick.x, c.movementStick.y
      bits = math.tointeger(c.digitalInput) or 0
    end)
    if not ok or not world:position(sh.pilot) then leave_helm(world, sh, "the helm is free (its player is gone).") end
    -- (0.15.723, owner 08:04 "W and S don't work for forward and backwards"): what the game sends at the helm, logged
    -- when it changes
    local seen = string.format("%.1f %.1f %d %d", stick_x, stick_y, bits & JUMP ~= 0 and 1 or 0, bits & SNEAK ~= 0 and 1 or 0)
    if seen ~= sh.seen then
      sh.seen = seen
      emf.log(string.format("ship: at the helm: movementStick x %.2f y %.2f, jump %d, crouch %d, input bits %s; ship speed %.2f, turn %.2f, up %.2f, yaw %.2f",
        stick_x, stick_y, bits & JUMP ~= 0 and 1 or 0, bits & SNEAK ~= 0 and 1 or 0, string.format("%x", bits), sh.v, sh.w, sh.vy, sh.yaw))
    end
  end
  sh.v = toward(sh.v, stick_y * VMAX, ACC * STEP_S)
  sh.w = toward(sh.w, stick_x * TURN, TURN_ACC * STEP_S)  -- (0.15.722) D (x > 0) turns right: +z towards +x
  local up = (bits & JUMP ~= 0 and 1 or 0) - (bits & SNEAK ~= 0 and 1 or 0)
  sh.vy = toward(sh.vy, up * VUP, ACC * STEP_S)
  if math.abs(sh.v) < 1e-4 and math.abs(sh.w) < 1e-5 and math.abs(sh.vy) < 1e-4 then
    if sh.moved then  -- stopped: the cubes' speeds back to 0
      sh.moved = false
      for _, c in pairs(sh.cubes) do if c.id then pcall(set_speed, world, c.id, 0, 0, 0) end end
      save()
    end
    return
  end
  -- who stands on it (and where in its frame) before it moves
  local riders = {}
  for _, pid in ipairs(players.ids(world)) do
    if pid ~= sh.pilot then
      local on
      pcall(function()
        local r = world:get("MovementCollider", pid).results
        if r.m_isSet then on = r.m_value.attachmentEntityId end
      end)
      if on and sh.byid[on] then
        local x, y, z = world:position(pid)
        if x then riders[#riders + 1] = { pid, x, y, z, { to_local(sh, x, y, z) } } end
      end
    end
  end
  -- the move
  local yaw = sh.yaw + sh.w * STEP_S
  local fx, fz = math.sin(sh.yaw), math.cos(sh.yaw)
  local vx, vz = fx * sh.v, fz * sh.v
  sh.x0, sh.y0, sh.z0 = sh.x0 + fx * sh.v * STEP_S, sh.y0 + sh.vy * STEP_S, sh.z0 + fz * sh.v * STEP_S
  sh.yaw = yaw
  for _, c in pairs(sh.cubes) do
    if c.id then
      local x, y, z = centre(sh, c.i, c.j, c.k, c.n)
      pcall(put, world, c.id, x, y, z, yaw)
      -- (0.15.722) its speed (the ship's at that point: its place's speed + the turn's), with which the player's game
      -- moves it on between its updates: owner 07:59 "the blocks fly apart ... when it moves", 08:01 "they all come
      -- back together" when it stops: the cubes' updates reach his game at different times
      pcall(set_speed, world, c.id, vx + sh.w * (z - sh.z0), sh.vy, vz - sh.w * (x - sh.x0))
    end
  end
  for _, r in ipairs(riders) do
    local l = r[5]
    local x, y, z = to_world(sh, l[1], l[2], l[3])
    pcall(ride.move, world, r[1], x - r[2], y - r[3], z - r[4], STEP_S, "net")
  end
  if sh.pilot then  -- held at his place on it
    local px, py, pz = world:position(sh.pilot)
    local x, y, z = to_world(sh, sh.pilot_at[1], sh.pilot_at[2], sh.pilot_at[3])
    if px then pcall(ride.move, world, sh.pilot, x - px, y - py, z - pz, STEP_S, "net") end
  end
  sh.moved = true
  sh.since_save = sh.since_save + 1
  if sh.since_save >= SAVE_MOVING then sh.since_save = 0 save() end
end

-- One player's step with the Ship Tool in hand: the preview, and a click's cube.
local function build_step(world, pid, sh)
  local w = who_of(pid)
  local ok, bits = pcall(function() return math.tointeger(world:get("PlayerInput", pid).fromClient.digitalInput) or 0 end)
  bits = ok and bits or 0
  local pressed = bits & ~w.bits
  w.bits = bits
  -- (0.15.720, owner 07:25 "when I put down one cube. it puts down 2": a click's bit can drop for a step and come back)
  -- after a cube is placed or taken, no other for COOL steps
  if (w.cool or 0) > 0 then w.cool = w.cool - 1 pressed = 0 end
  if sh.pilot == pid then  -- (0.15.721) at the helm: no building; right click lets it go
    hide_preview(world, w)
    if pressed & BLOCK ~= 0 then leave_helm(world, sh) w.cool = COOL end
    return
  end
  local px, py, pz = world:position(pid)
  local okr, cx, cy, cz, dx, dy, dz = pcall(aim, world, pid)
  if not (okr and px) then hide_preview(world, w) return end
  local hit, hi, hj, hk, prev, touch = cast(sh, cx, cy, cz, dx, dy, dz)
  local sz = SIZES[w.size] or SIZES[1]
  local n = sz.cells
  local pi, pj, pk
  if hit and prev then pi, pj, pk = spot(sh, prev, n)
  elseif touch then pi, pj, pk = spot(sh, touch, n) end  -- (a hole: the free cell the ray passes that touches the ship)
  local near = function(x, y, z) return (x - px) ^ 2 + (y - py) ^ 2 + (z - pz) ^ 2 <= REACH * REACH end
  if pi then
    local x, y, z = centre(sh, pi, pj, pk, n)
    if near(x, y, z) then show_preview(world, w, sz.ix, x, y, z, sh.yaw) else pi = nil hide_preview(world, w) end
  else
    hide_preview(world, w)
  end
  if pressed & UNDO ~= 0 then
    if not S.undo_said then S.undo_said = true emf.log("ship: the game's undo input came (BuildingUndo)") end
    undo(world, sh)
    w.cool = COOL
  elseif pressed & LEFT ~= 0 and pi then
    if sh.n >= MAX_CUBES then
      pcall(emf.tell, world, pid, "Ship: the ship has its most cubes (" .. MAX_CUBES .. ").")
    else
      add_cube(sh, pi, pj, pk, n, w.m)
      did(sh, { add = cell_key(pi, pj, pk) })
      w.cool = COOL
      save()
    end
  elseif pressed & BLOCK ~= 0 and hit and hit == sh.helm then  -- (0.15.721) the helm: taken
    take_helm(world, sh, pid)
    w.cool = COOL
  elseif pressed & BLOCK ~= 0 and hit then
    local c = sh.cubes[hit]
    local x, y, z = centre(sh, c.i, c.j, c.k, c.n)
    if near(x, y, z) then
      did(sh, { gone = { c.i, c.j, c.k, c.n, c.m } })
      remove_cube(world, sh, hit)
      w.cool = COOL
      save()
    end
  end
end

-- Spawns what the ship still lacks, a few a step.
local function spawn_step(world, sh)
  for _ = 1, 20 do
    local key = table.remove(sh.todo, 1)
    if not key then return end
    local c = sh.cubes[key]
    if c and not c.id then
      local x, y, z = centre(sh, c.i, c.j, c.k, c.n)
      local ix = c.n == 4 and 0 or c.n == 2 and 1 or 2
      local ok, id = pcall(emf.spawn, world, look_guid(c.m, ix), x, y, z, NET0)
      if ok and id then
        c.id = id
        sh.byid[id] = key
        if sh.yaw ~= 0 then pcall(put, world, id, x, y, z, sh.yaw) end
      elseif not sh.cube_said then sh.cube_said = true emf.log("ship: a cube could not be spawned: " .. tostring(id)) end
    end
  end
end

local function load_saved(world)
  S.loaded = true
  local saved = kit.store.load("ships", {})
  local sv = type(saved) == "table" and saved.ship or nil
  if type(sv) ~= "table" or not tonumber(sv.x) then return end
  local sh = new_ship(world, tonumber(sv.x), tonumber(sv.y), tonumber(sv.z))
  sh.yaw = tonumber(sv.yaw) or 0
  for _, c in ipairs(type(sv.cubes) == "table" and sv.cubes or {}) do
    local i, j, k, n, m = tonumber(c[1]), tonumber(c[2]), tonumber(c[3]), tonumber(c[4]), tonumber(c[5])
    if i and j and k and (n == 1 or n == 2 or n == 4) and m and m >= 128 and m <= 254 then add_cube(sh, i, j, k, n, m) end
  end
  if type(sv.helm) == "string" and sh.cubes[sv.helm] then sh.helm = sv.helm end
  if tonumber(sv.v) ~= 2 then  -- (a 0.15.715-718 ship: the game's platform was its deck) the cube deck
    add_deck(sh, DECK_BLOCK)
    S.ship = sh
    save()
  end
  S.ship = sh
  emf.log(string.format("ship: the saved ship put back at %.1f, %.1f, %.1f with %d cubes", sh.x0, sh.y0, sh.z0, sh.n))
end

local function remove_ship(world)
  local sh = S.ship
  if not sh then return 0 end
  leave_helm(world, sh, "the ship is gone.")
  local n = sh.n
  for key in pairs(sh.cubes) do remove_cube(world, sh, key) end
  S.ship = nil
  save()
  return n
end

local function command(world, args)
  local who = emf.sender()
  local chat = type(who) == "table" and who.chat == true
  if not admins.is(chat and who.account or nil, who) then say("only FlameKit admins can use it.") return end
  local a = args[1]
  if a == "probe" then
    if not (chat and who.entity) then say("type it in the game's chat.") return end
    P = { world = world, who = who.entity, left = PROBE_S, n = 0 }
    say(string.format("logging what your game sends for %d s: switch items, click left and right, look around.", PROBE_S))
    return
  end
  if a == "new" then
    if not (chat and who.entity) then say("type it in the game's chat.") return end
    if S.ship then say("there is a ship already (" .. S.ship.n .. " cubes): /flamekit.ship remove first.") return end
    local m = DECK_BLOCK
    if args[2] then
      m = tonumber(args[2])
      if not m or m ~= math.floor(m) or m < 128 or m > 254 then say("the deck's block is a building material number, 128 to 254.") return end
    end
    local x, y, z = world:position(who.entity)
    if not x then say("where are you? (no position)") return end
    S.ship = new_ship(world, x + 6, y, z)
    add_deck(S.ship, m)
    save()
    say(string.format("a ship's deck (8 x 8 m of block %d) 6 m east of you. Hold the Ship Tool on it: left click places a cube, right click takes one away.", m))
    return
  end
  if a == "remove" then
    say(string.format("the ship is gone (%d cubes).", remove_ship(world)))
    return
  end
  if a == "helm" then
    if not S.ship then say("there is no ship.") return end
    local sh = S.ship
    if args[2] == "off" then
      leave_helm(world, sh, "the helm is gone.")
      sh.helm = nil
      save()
      say("the ship has no helm now.")
      return
    end
    if not (chat and who.entity) then say("type it in the game's chat, looking at a cube of the ship.") return end
    local ok, cx, cy, cz, dx, dy, dz = pcall(aim, world, who.entity)
    local hit = ok and cast(sh, cx, cy, cz, dx, dy, dz) or nil
    if not hit then say("look at a cube of the ship and type it again.") return end
    sh.helm = hit
    save()
    say("that cube is the helm: hold the Ship Tool and right click it to steer.")
    return
  end
  if a == "undo" then
    if not S.ship then say("there is no ship.") return end
    local why = undo(world, S.ship)
    say(why == "" and ("taken back (" .. S.ship.n .. " cubes now).") or (why .. "."))
    return
  end
  if not (chat and who.entity) then say("type it in the game's chat.") return end
  local w = who_of(who.entity)
  if a == "block" then
    local m = tonumber(args[2])
    if not m or m ~= math.floor(m) or m < 128 or m > 254 then say("the block is a building material number, 128 to 254.") return end
    w.m = m
  elseif a == "size" then
    local n = tonumber(args[2])
    if not (n and SIZES[n]) then say("the size is 2, 1 or 0.5 (metres).") return end
    w.size = n
  elseif a then
    say("new [block] | remove | undo | helm [off] | block <128-254> | size 2|1|0.5 | probe")
    return
  end
  say(string.format("your cubes: block %d, %s m; the ship: %s.", w.m, tostring(w.size),
    S.ship and (S.ship.n .. " cubes") or "none (/flamekit.ship new)"))
end

local function probe_step(world)
  if not P or P.world ~= world then return end
  P.left = P.left - STEP_S
  if P.left <= 0 then
    emf.log(string.format("ship: probe done (%d lines)", P.n))
    P = nil
    return
  end
  local ok, key, text = pcall(read, world, P.who)
  if not ok then
    if not P.err then P.err = true emf.log("ship: probe: " .. tostring(key)) end
    return
  end
  if key and key ~= P.last and P.n < 400 then
    P.last = key
    P.n = P.n + 1
    emf.log(string.format("ship: probe %.1f s: %s", PROBE_S - P.left, text))
  end
end

function F.tick(world)
  probe_step(world)
  if not S.loaded then load_saved(world) end
  local sh = S.ship
  if not sh then return end
  if sh.world ~= world then sh.world = world end
  spawn_step(world, sh)
  steer_step(world, sh)
  for _, pid in ipairs(players.ids(world)) do
    local w = S.who[pid]
    if in_hand(world, pid) == SHIP_TOOL then build_step(world, pid, sh)
    elseif w and w.preview then hide_preview(world, w) w.bits = 0 end
  end
end

-- (0.15.724) in the player's game: a moving ship drawn as one (core/hold.lua; owner 08:14 "blocks still fly a apart")
function F.client_tick(world)
  hold.step(world)
end

function F.setup(k)
  kit = k
  players.setup(k)
  pcall(emf.command, "ship", "new [block] | remove | undo | helm [off] | block <128-254> | size 2|1|0.5 | probe: flying ships built from cubes (admins; a test)",
    kit.guard(F, command, "the ship command"), { players = true })
end

return F
