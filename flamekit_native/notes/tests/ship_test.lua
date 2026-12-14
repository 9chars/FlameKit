-- features/ship.lua (0.15.713, step 1: the probe): admins only; /flamekit.ship probe logs each change of what the
-- player's game sends (input bits by name, mask, actionbar, equipment items, camera) for 60 s, then stops.
-- texlua flamekit_native/notes/tests/ship_test.lua flamekit
local mod = arg[1] or "flamekit"
package.path = mod .. "/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end
local logs, replies, sender, cmd = {}, {}, nil, nil
emf = {
  log = function(t) logs[#logs + 1] = t end,
  reply = function(t) replies[#replies + 1] = t end,
  sender = function() return sender end,
  command = function(name, help, fn) cmd = fn end,
  item_info = function(id) if id == 0x1234 then return { name = "Construction Hammer" } end end,
}
package.loaded["core.admins"] = { is = function(account, from) return type(from) == "table" and from.admin == true end }
package.loaded["core.players"] = { setup = function() end, ids = function() return { 7 } end }
local input = { fromClient = { digitalInput = 0, mask = 0, actionbarSelectionAction = { selectedIndex = { index = 2 } },
  camera = { position = { x = 1, y = 2, z = 3 }, orientation = { x = 0, y = 0, z = 0, w = 1 }, distance = 4 } } }
local inv2 = { slots = {} }
for k = 1, 8 do inv2.slots[k] = { id = 0, data = { count = 0 } } end
local W = {
  get = function(_, comp, id)
    if comp == "Inventory" and id == 51 then return inv2 end
    if id ~= 7 then return nil end
    if comp == "PlayerInput" then return input end
    if comp == "SlotSelection" then return { actionbarEntityIds = { 50, 51 } } end
  end,
  position = function(_, id) return 10, 20, 30 end,
}
local F = dofile(mod .. "/features/ship.lua")
F.setup({ guard = function(_, fn) return fn end, store = { load = function(_, d) return d end, save = function() return true end } })
sender = { chat = true, entity = 7, admin = false }
cmd(W, { "probe" })
check(replies[#replies]:find("admins", 1, true), "not an admin: refused")
sender.admin = true
cmd(W, { "probe" })
check(replies[#replies]:find("60 s", 1, true), "probe started")
F.tick(W)
check(logs[#logs]:find("input -; mask 0; actionbar 2; hand ? (", 1, true) and logs[#logs]:find("camera 1.00 2.00 3.00", 1, true), "the first line: " .. logs[#logs])
local n = #logs
F.tick(W)
check(#logs == n, "nothing new: no line")
input.fromClient.digitalInput = (1 << 0) | (1 << 30)
input.fromClient.actionbarSelectionAction.selectedIndex.index = 10
inv2.slots[3].id = 0x1234
F.tick(W)
check(logs[#logs]:find("input MainhandAction+Block;", 1, true) and logs[#logs]:find("hand 1234 Construction Hammer", 1, true), "clicks and the item in hand: " .. logs[#logs])
for _ = 1, 60 * 61 do F.tick(W) end
check(logs[#logs]:find("probe done (2 lines)", 1, true), "it stops after 60 s")
-- (0.15.715) STEP 2: building with the Ship Tool
do
  local M = 2 ^ 32
  local saved = {}
  local spawned, destroyed, nid = {}, {}, 1000
  local pos = {}
  local tells = {}
  emf.spawn = function(w, guid, x, y, z) nid = nid + 1 spawned[#spawned + 1] = { id = nid, guid = guid, x = x, y = y, z = z }
    pos[nid] = { transform = { position = { x = math.floor(x * M), y = math.floor(y * M), z = math.floor(z * M) } } } return nid end
  emf.destroy = function(w, id) destroyed[#destroyed + 1] = id pos[id] = nil return true end
  emf.tell = function(w, id, t) tells[#tells + 1] = t end
  package.loaded["core.players"] = { setup = function() end, ids = function() return { 7 } end }
  local kit2 = { guard = function(_, fn) return fn end,
    store = { load = function(name, d) return saved[name] or d end, save = function(name, v) saved[name] = v return true end } }
  local px, py, pz = 106, 20, -53
  local function look(cx, cy, cz, a)  -- the camera at cx, cy, cz, turned down by angle a (radians), facing +z
    local c = input.fromClient.camera
    c.position.x, c.position.y, c.position.z = cx * M, cy * M, cz * M
    c.orientation.x, c.orientation.y, c.orientation.z, c.orientation.w = math.sin(a / 2), 0, 0, math.cos(a / 2)
  end
  local bar = { slots = {} }
  for k = 1, 8 do bar.slots[k] = { id = 0 } end
  bar.slots[1].id = 0xb4f5dfef  -- the Ship Tool in slot 0
  input.fromClient.actionbarSelectionAction.selectedIndex.index = 0
  input.fromClient.digitalInput = 0
  local W2 = {
    get = function(_, comp, id)
      if comp == "CurrentTransform" then return pos[id] end
      if comp == "Inventory" and id == 60 then return bar end
      if id ~= 7 then return nil end
      if comp == "PlayerInput" then return input end
      if comp == "SlotSelection" then return { actionbarEntityIds = { 60, 61 } } end
    end,
    position = function(_, id) if id == 7 then return px, py, pz end end,
  }
  local G = dofile(mod .. "/features/ship.lua")
  G.setup(kit2)
  sender = { chat = true, entity = 7, admin = true }
  local real_pos = W2.position
  W2.position = function(_, id) if id == 7 then return 100, 20, -50 end end
  cmd(W2, { "new" })
  W2.position = real_pos
  check(replies[#replies]:find("8 x 8 m of block 143) 6 m east", 1, true) and saved.ships.ship.x == 106 and #saved.ships.ship.cubes == 64 and saved.ships.ship.v == 2,
    "new: (0.15.719) a deck of 64 1 m cubes of Wood 6 m east, saved")
  for _ = 1, 4 do G.tick(W2) end
  local decks, top = 0, true
  for _, sp in ipairs(spawned) do
    if sp.guid == "a9789d6e-e8d5-428b-a001-01010000008f" then decks = decks + 1 if sp.y ~= 19.5 then top = false end end
  end
  check(decks == 64 and top, "the deck's 64 cubes spawned (20 a step), their top at his feet: " .. decks)
  look(106.2, 22.5, -55, math.atan(0.5))  -- down at the deck, 5 m ahead
  G.tick(W2)
  local prev = spawned[#spawned]
  check(prev.guid == "a9789d6e-e8d5-428b-a001-040100000000", "holding the tool: the 1 m preview: " .. prev.guid)
  check(prev.y == 20.5, "the preview stands on the deck (1 m cube, centre 0.5 m up): " .. prev.y)
  local function click(b)  -- a click: pressed one step, then the cool-down (0.15.720: 15 steps)
    input.fromClient.digitalInput = b
    G.tick(W2)
    input.fromClient.digitalInput = 0
    for _ = 1, 16 do G.tick(W2) end
  end
  click(1)  -- left click
  local cube = spawned[#spawned]
  check(cube.guid == "a9789d6e-e8d5-428b-a001-010100000080" and cube.y == 20.5 and #saved.ships.ship.cubes == 65,
    "left click: a 1 m cube of block 128 there, saved: " .. cube.guid .. " " .. cube.y)
  click(1)
  check(#saved.ships.ship.cubes == 66 and spawned[#spawned].guid:find("^a9789d6e%-e8d5%-428b%-a001%-0101"), "again: a second cube beside the first")
  sender = { chat = true, entity = 7, admin = true }
  cmd(W2, { "block", "153" })
  cmd(W2, { "size", "0.5" })
  check(replies[#replies]:find("block 153, 0.5 m", 1, true), "block and size picked")
  click(1)
  check(spawned[#spawned].guid == "a9789d6e-e8d5-428b-a001-010200000099" and #saved.ships.ship.cubes == 67, "a 0.5 m Fired Brick cube: " .. spawned[#spawned].guid)
  local nd = #destroyed
  click(1 << 30)  -- right click
  check(#destroyed == nd + 1 and #saved.ships.ship.cubes == 66, "right click: the cube looked at is taken away")
  -- (0.15.720) a click whose bit drops for a step and comes back: one cube
  local n0 = #saved.ships.ship.cubes
  input.fromClient.digitalInput = 1 G.tick(W2)
  input.fromClient.digitalInput = 0 G.tick(W2)
  input.fromClient.digitalInput = 1 G.tick(W2)
  input.fromClient.digitalInput = 0
  for _ = 1, 16 do G.tick(W2) end
  check(#saved.ships.ship.cubes == n0 + 1, "a flickering click places one cube, not two")
  click(1 << 30)  -- (and take it away again)
  -- (0.15.720) a hole at the deck's edge (nothing behind it): the hole's cell is the spot
  cmd(W2, { "size", "1" })
  local function has(i, j, k) for _, c in ipairs(saved.ships.ship.cubes) do if c[1] == i and c[2] == j and c[3] == k then return true end end end
  local n1 = #saved.ships.ship.cubes
  look(103.2, 22.5, -48, math.rad(60))  -- (steeply down at the deck's +z edge row, x cells -6..-5)
  click(1 << 30)
  local gone = not has(-6, -2, 6)
  click(1)
  check(gone and has(-6, -2, 6) and #saved.ships.ship.cubes == n1, "the edge deck cube taken away is put back in its hole")
  -- (0.15.720) undo: the last placed cube goes, then the last taken one comes back; the game's undo input too
  sender = { chat = true, entity = 7, admin = true }
  cmd(W2, { "undo" })
  check(not has(-6, -2, 6) and replies[#replies]:find("taken back", 1, true), "undo: the cube just placed goes")
  click(1 << 41)
  check(has(-6, -2, 6), "the game's undo input: the cube taken before comes back")
  cmd(W2, { "undo" })
  cmd(W2, { "undo" })
  local u = 0
  for _ = 1, 60 do cmd(W2, { "undo" }) if replies[#replies]:find("nothing to undo", 1, true) then u = u + 1 end end
  check(u > 0, "undo until there is nothing left: said")
  local nd2 = #destroyed
  bar.slots[1].id = 0x1234
  G.tick(W2)
  check(#destroyed == nd2 + 1, "the tool put away: the preview goes")
  -- the saved ship comes back with the world
  local before, want = #spawned, #saved.ships.ship.cubes
  local G2 = dofile(mod .. "/features/ship.lua")
  G2.setup(kit2)
  for _ = 1, 5 do G2.tick(W2) end
  check(#spawned == before + want, "a new load: all its saved cubes put back: " .. (#spawned - before) .. " of " .. want)
  local said = false
  for _, l in ipairs(logs) do if l:find("ship: the saved ship put back at 106.0, 20.0, -50.0 with " .. want .. " cubes", 1, true) then said = true end end
  check(said, "the put-back said in the log")
  cmd(W2, { "remove" })
  check(replies[#replies]:find("the ship is gone (" .. want .. " cubes)", 1, true) and saved.ships.ship == nil, "remove: all gone, the save emptied")
  -- a 0.15.715-718 save (no v: the game's platform was the deck) gets the cube deck
  saved.ships = { ship = { x = 106, y = 20, z = -50, cubes = { { 0, 0, 0, 2, 128 } } } }
  local G3 = dofile(mod .. "/features/ship.lua")
  G3.setup(kit2)
  G3.tick(W2)
  check(#saved.ships.ship.cubes == 65 and saved.ships.ship.v == 2, "an old save: its cube and a new deck of 64, saved as v 2")
  cmd(W2, { "remove" })
  cmd(W2, { "new", "300" })
  check(replies[#replies]:find("128 to 254", 1, true), "new with a wrong block: refused")
end

-- (0.15.721) STEP 3: the helm and steering
do
  local M = 2 ^ 32
  local saved = {}
  local ents, nid = {}, 2000
  local function ent(x, y, z) return { transform = { position = { x = math.floor(x * M), y = math.floor(y * M), z = math.floor(z * M) },
    orientation = { x = 0, y = 0, z = 0, w = 1 } } } end
  local net = { [7] = { speed = 0, direction = { x = 0, y = 0, z = 0 } }, [8] = { speed = 0, direction = { x = 0, y = 0, z = 0 } } }
  emf.spawn = function(w, guid, x, y, z, parts)
    nid = nid + 1 ents[nid] = ent(x, y, z)
    if parts and parts.NetworkMovementVelocity then net[nid] = { speed = 0, direction = { x = 0, y = 0, z = 1 } } end
    return nid
  end
  emf.destroy = function(w, id) ents[id] = nil return true end
  local told = {}
  emf.tell = function(w, id, t) told[#told + 1] = t end
  ents[7] = ent(106, 20, -53)   -- he (the pilot)
  ents[8] = ent(108, 20, -48)   -- another player, standing on the deck
  local mc = { [7] = { results = { m_isSet = false, m_value = { attachmentEntityId = 0 } } }, [8] = { results = { m_isSet = true, m_value = { attachmentEntityId = 0 } } } }
  package.loaded["core.players"] = { setup = function() end, ids = function() return { 7, 8 } end }
  local kit4 = { guard = function(_, fn) return fn end,
    store = { load = function(name, d) return saved[name] or d end, save = function(name, v) saved[name] = v return true end } }
  local inp = { fromClient = { digitalInput = 0, mask = 0, movementStick = { x = 0, y = 0 }, actionbarSelectionAction = { selectedIndex = { index = 0 } },
    camera = { position = { x = 0, y = 0, z = 0 }, orientation = { x = 0, y = 0, z = 0, w = 1 }, distance = 4 } } }
  local bar = { slots = { { id = 0xb4f5dfef }, { id = 0 }, { id = 0 }, { id = 0 }, { id = 0 }, { id = 0 }, { id = 0 }, { id = 0 } } }
  local W4 = {
    get = function(_, comp, id)
      if comp == "CurrentTransform" then return ents[id] end
      if comp == "NetworkMovementVelocity" then return net[id] end
      if comp == "MovementCollider" then return mc[id] end
      if comp == "Inventory" and id == 60 then return bar end
      if id ~= 7 then return nil end
      if comp == "PlayerInput" then return inp end
      if comp == "SlotSelection" then return { actionbarEntityIds = { 60, 61 } } end
    end,
    position = function(_, id) local e = ents[id] if e then local p = e.transform.position return p.x / M, p.y / M, p.z / M end end,
  }
  local function look(cx, cy, cz, a)
    local c = inp.fromClient.camera
    c.position.x, c.position.y, c.position.z = cx * M, cy * M, cz * M
    c.orientation.x, c.orientation.y, c.orientation.z, c.orientation.w = math.sin(a / 2), 0, 0, math.cos(a / 2)
  end
  local G = dofile(mod .. "/features/ship.lua")
  G.setup(kit4)
  sender = { chat = true, entity = 7, admin = true }
  local wp = W4.position
  W4.position = function(_, id) if id == 7 then return 100, 20, -50 end return wp(_, id) end
  cmd(W4, { "new" })
  W4.position = wp
  for _ = 1, 5 do G.tick(W4) end
  look(106.2, 22.5, -55, math.atan(0.5))  -- at the deck, 5 m ahead
  cmd(W4, { "helm" })
  check(replies[#replies]:find("that cube is the helm", 1, true) and saved.ships.ship.helm == "0,-2,-2", "helm: the cube looked at is the helm, saved: " .. tostring(saved.ships.ship.helm))
  -- the other player stands on a deck cube
  local some
  for id, e in pairs(ents) do if id > 2000 then some = id break end end
  mc[8].results.m_value.attachmentEntityId = some
  -- right click on the helm: he takes it
  inp.fromClient.digitalInput = 1 << 30
  G.tick(W4)
  inp.fromClient.digitalInput = 0
  for _ = 1, 16 do G.tick(W4) end
  check(told[#told]:find("you have the helm", 1, true), "right click on the helm: he has it")
  local function zz(id) return ents[id].transform.position.z / M end
  local cz0, pz0, oz0 = zz(some), zz(7), zz(8)
  inp.fromClient.movementStick.y = 1  -- W
  for _ = 1, 60 * 4 do G.tick(W4) end
  inp.fromClient.movementStick.y = 0
  local moved = zz(some) - cz0
  check(moved > 10 and moved < 20, string.format("W for 4 s: the ship goes forward (+z) %.1f m (5 m/s, 2 s to speed up)", moved))
  check(math.abs((zz(7) - pz0) - moved) < 0.01 and math.abs((zz(8) - oz0) - moved) < 0.01, "he (at the helm) and the one on the deck move with it")
  check(net[8].speed > 4, "the rider's network speed is the ship's: " .. net[8].speed)
  check(net[some] and math.abs(net[some].speed - 5) < 1e-6 and math.abs(net[some].direction.z - 1) < 1e-6, "0.15.722: a cube's network speed is the ship's (5 m/s along +z)")
  for _ = 1, 60 * 3 do G.tick(W4) end
  local stopped = zz(some)
  G.tick(W4)
  check(zz(some) == stopped, "W let go: it slows to a stop")
  check(net[some].speed == 0, "stopped: the cubes' network speeds are 0")
  -- turning: D for 3 s
  inp.fromClient.movementStick.x = 1
  for _ = 1, 60 do G.tick(W4) end
  do  -- turning: each cube's speed is the turn's at its place (moves it to where the next step puts it)
    local id = some
    local p0 = { ents[id].transform.position.x / M, ents[id].transform.position.z / M }
    local n = net[id]
    local ex, ez = p0[1] + n.direction.x * n.speed / 60, p0[2] + n.direction.z * n.speed / 60
    G.tick(W4)
    local p1 = { ents[id].transform.position.x / M, ents[id].transform.position.z / M }
    check(n.speed > 0.05 and math.abs(p1[1] - ex) < 0.01 and math.abs(p1[2] - ez) < 0.01,
      string.format("0.15.722: turning, a cube's network speed %.2f m/s leads to its next place (%.3f %.3f / %.3f %.3f)", n.speed, ex, ez, p1[1], p1[2]))
  end
  for _ = 1, 60 * 2 - 1 do G.tick(W4) end
  inp.fromClient.movementStick.x = 0
  for _ = 1, 60 * 2 do G.tick(W4) end
  local yaw = saved.ships.ship.yaw
  local o = ents[some].transform.orientation
  check(yaw > 0.5 and math.abs(o.y - math.sin(yaw / 2)) < 1e-6, string.format("D: the ship turns right, +z towards +x (yaw %.2f), its cubes turned with it", yaw))
  -- the building follows the turned ship: a cube placed is put on the turned grid
  local n0 = #saved.ships.ship.cubes
  inp.fromClient.digitalInput = 1 << 30  -- right click: lets the helm go
  G.tick(W4) inp.fromClient.digitalInput = 0 for _ = 1, 16 do G.tick(W4) end
  check(told[#told]:find("let the helm go", 1, true), "right click again: the helm let go")
  cmd(W4, { "helm", "off" })
  check(saved.ships.ship.helm == nil, "helm off: no helm")
  cmd(W4, { "remove" })
end

print(fails == 0 and "ALL PASSED" or (fails .. " FAILED"))
os.exit(fails == 0 and 0 or 1)
