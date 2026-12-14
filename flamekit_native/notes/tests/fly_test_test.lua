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
    if parts and parts.VoxelModelResourceComponent then
      comps.VoxelModelResourceComponent = comps.VoxelModelResourceComponent or {}
      comps.VoxelModelResourceComponent[next_id] = parts.VoxelModelResourceComponent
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
local F = dofile(mod .. "/features/fly_test.lua")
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

-- (0.15.692) THE BLOCK LOOK: a material number gives the cubes the voxel model, not the deck
player(nil)
local first = #spawned + 1
cmd(W, { "3", "250" })
check(replies[#replies]:find("drawn as material 250", 1, true) and replies[#replies]:find("carried: net", 1, true), "a material: said, the way stays net")
F.tick(W)
local deck, cube = spawned[first], spawned[first + 1]
check(deck.parts.VoxelModelResourceComponent == nil and cube.parts.VoxelModelResourceComponent.model == "fce81735-b3c7-4e56-baf5-8540e0b54a7e" and
  cube.parts.VoxelModelResourceComponent.materialOverride == 250 and cube.parts.NetworkMovementVelocity ~= nil and cube.parts.VoxelModelVolatile ~= nil, "the cubes get the 2 m Cube's voxels in material 250, the deck not")
local looklog = false
for _, l in ipairs(logs) do if l:find("first cube's VoxelModelResourceComponent on the server: fce81735-b3c7-4e56-baf5-8540e0b54a7e material 250", 1, true) then looklog = true end end
check(looklog, "the server's component logged")
cmd(W, { "off" })
cmd(W, { "3", "pos", "0" })
check(replies[#replies]:find("1 to 255", 1, true), "material 0: refused")

-- (0.15.693) the four looks: still cubes in a row, each its voxel model and material
player(nil)
first = #spawned + 1
cmd(W, { "look" })
check(replies[#replies]:find("1: preview cube, material 250", 1, true) and replies[#replies]:find("4: preview cube, material 10", 1, true), "look: the four told, nearest first")
F.tick(W)
local L = {}
for k = first, #spawned do L[#L + 1] = spawned[k] end
check(#L == 4 and L[1].x == 106 and L[4].x == 115 and L[1].z == -50, "look: four cubes east, 3 m apart")
check(L[2].parts.VoxelModelResourceComponent.model:find("^d157dfea") and L[2].parts.VoxelModelResourceComponent.materialOverride == 0 and
  L[3].parts.VoxelModelResourceComponent.materialOverride == 250 and L[4].parts.VoxelModelResourceComponent.model:find("^fce81735") and
  L[4].parts.VoxelModelResourceComponent.materialOverride == 10 and L[1].parts.VoxelModelVolatile ~= nil, "look: the models and materials, with VoxelModelVolatile")
local y0 = pos(L[1].id).y
for _ = 1, 60 * 30 do F.tick(W) end
check(pos(L[1].id).y == y0 and #spawned == first + 3, "look: they stay still, nothing more spawned")
cmd(W, { "off" })

-- (0.15.693) the player's game: what the piece he stands on has of the voxel drawing, once per piece
emf.local_player = function() return 7 end
comps.VoxelModelResourceComponent = { [500] = { model = "fce81735-b3c7-4e56-baf5-8540e0b54a7e", materialOverride = 250 } }
comps.VoxelModelVolatile = { [500] = { lastModel = "fce81735-b3c7-4e56-baf5-8540e0b54a7e", lastMaterialOverride = 250, isChangePending = false } }
comps.MovementCollider[7].results = { m_isSet = true, m_value = { attachmentEntityId = 500 } }
local nlogs = #logs
F.client_tick(W) F.client_tick(W)
check(#logs == nlogs + 1 and logs[#logs]:find("standing on 500: VoxelModelResourceComponent {fce81735-b3c7-4e56-baf5-8540e0b54a7e, material 250}; VoxelModelVolatile {lastModel", 1, true),
  "game: the piece's voxel parts logged once: " .. tostring(logs[#logs]))
comps.MovementCollider[7].results = { m_isSet = true, m_value = { attachmentEntityId = 501 } }
F.client_tick(W)
check(logs[#logs]:find("standing on 501: none of the voxel model parts", 1, true), "game: a piece without them")

-- (0.15.697) FlameKit's cube: material flights and the looks use it (corner of the cell, 2 m down for a floor); when it
-- cannot be spawned, the game's 2 m platform as before
player(nil)
first = #spawned + 1
cmd(W, { "1", "250" })
F.tick(W)
local fk = spawned[first + 1]
check(fk.guid == "a9789d6e-e8d5-428b-a001-63460855e254" and fk.y == 18 and (fk.x - 106) % 2 == 0, "material flight: FlameKit's cube at the cell's corner, 2 m down")
cmd(W, { "off" })
local real_spawn = emf.spawn
emf.spawn = function(w, guid, ...) if guid == "a9789d6e-e8d5-428b-a001-63460855e254" then return nil end return real_spawn(w, guid, ...) end
first = #spawned + 1
cmd(W, { "1", "250" })
F.tick(W)
fk = spawned[first + 1]
local fell = false
for _, l in ipairs(logs) do if l:find("FlameKit's cube could not be spawned", 1, true) then fell = true end end
check(fk.guid:find("^b3af71d1") and fk.y == 20 and (fk.x - 106) % 2 == 1 and fell, "no FlameKit cube: the game's platform at the cell's middle, said once")
emf.spawn = real_spawn
cmd(W, { "off" })

-- (0.15.699) the models: FlameKit's cubes with four game models, still
player(nil)
first = #spawned + 1
cmd(W, { "models" })
F.tick(W)
local Mm = {}
for k = first, #spawned do Mm[#Mm + 1] = spawned[k] end
check(#Mm == 4 and Mm[1].guid == "a9789d6e-e8d5-428b-a001-63460855e254" and Mm[1].parts.ModelResource == nil and
  Mm[2].parts.ModelResource.model:find("^f79f1298") and Mm[3].parts.ModelResource.model:find("^3eabe05b") and
  Mm[4].guid:find("^5e5f8e86") and Mm[1].x == 106, "models: the cube as it is, with the lattice, with the cairn model, the cairn prop")
cmd(W, { "off" })

print(fails == 0 and "ALL PASSED" or (fails .. " FAILED"))
os.exit(fails == 0 and 0 or 1)
