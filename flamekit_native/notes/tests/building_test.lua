-- features/building.lua (0.15.453): Free build's switch, PvP, Bigger altar areas, remembered spots, the files.
-- texlua flamekit_native/notes/tests/building_test.lua   (from the repo's top folder)
package.path = "flamekit/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end

local files, store, logs, announced = {}, {}, {}, {}
local dir = "D"
local function fake_open(path, mode)
  local name = path:match("[^\\]+$")
  if mode == "r" then
    local text = files[name]
    if not text then return nil end
    return { lines = function() return text:gmatch("[^\n]+") end, close = function() end, read = function() return text end }
  end
  local buf = {}
  return { write = function(_, ...) for _, x in ipairs({ ... }) do buf[#buf + 1] = x end end,
           close = function() files[name] = table.concat(buf) end }
end
io.open = fake_open
os.remove = function(path) files[path:match("[^\\]+$")] = nil return true end
os.rename = function(a, b)
  local na, nb = a:match("[^\\]+$"), b:match("[^\\]+$")
  if files[na] == nil then return nil end
  files[nb], files[na] = files[na], nil
  return true
end
emf = { dir = dir, log = function(s) logs[#logs + 1] = s end, local_player = function() return 1 end,
  json = { encode = function(t) return t end, decode = function(t) return t end },
  net = { channel = function() return true end, send = function() return true end, send_to = function() return true end,
          peer = function() return 1 end } }
package.loaded["core.players"] = { setup = function() end, ids = function() return { 1, 2 } end,
  name = function(w, id, fb) return "P" .. id end }
package.loaded["core.game_events"] = { on = function() return true end }
package.loaded["core.admins"] = { is = function(account, from) return account == "0xa1" end }
package.loaded["features.chat"] = { announce = function(w, line) announced[#announced + 1] = line end }
local kit = { guard = function(F, fn) return fn end, is_host = function() return true end,
  store = { load = function(name, default) if store[name] ~= nil then return store[name] end return default end,
            save = function(name, v) store[name] = v return true end } }
store.experimental = { ["0xa1"] = { freebuild = true, shroud = true }, ["0xb2"] = { shroud = true } }
local pos = { [1] = { 100, 50, 100 }, [2] = { 900, 50, 900 } }
local W = { is_server = function() return true end, account = function(self, id) return ({ [1] = "0xa1", [2] = "0xb2" })[id] end,
  position = function(self, id) local p = pos[id] if p then return p[1], p[2], p[3] end end }

local B = require("features.building")
B.setup(kit)
local st = B._state(W, "0xa1", 1, nil)
check(st.freebuild == nil and store.building and next(store.building.freebuild) == nil, "(0.15.566) Free build starts off at each load (not copied)")
check(B._state(W, "0xb2", 2, nil).freebuild == nil, "a player without it: off")
B._handle(W, "0xa1", 1, { op = "set", key = "freebuild", on = true })  -- (0.15.566) switched on by hand after the load
check(B._state(W, "0xa1", 1, nil).freebuild == true, "player 1 switched it on")
for k in pairs(announced) do announced[k] = nil end
for _ = 1, 30 do B.tick(W) end
check(files["free_build_server.txt"] == "1\n", "the server's list: player 1 only")
check(files["altar_size_server.txt"] == "1.5\n", "bigger altar areas on by default")

local pvp = require("core.pvp_state")
pvp.set("0xa1", true)
for _ = 1, 30 do B.tick(W) end
check(files["free_build_server.txt"] == "", "in PvP: nobody on the list")
check(B._handle(W, "0xa1", 1, { op = "set", key = "freebuild", on = true }).note == "Off while you are in PvP.", "switching on in PvP: refused")
pvp.set("0xa1", false)

B._handle(W, "0xb2", 2, { op = "set", key = "freebuild", on = true })
check(store.building.freebuild["0xb2"] == true and #announced == 1 and announced[1]:find("ON free build"), "switched on, saved, told")
check(B._handle(W, "0xb2", 2, { op = "set", key = "bigaltars", on = false }).note:find("Only FlameKit admins"), "bigger altar areas: admins only")
B._handle(W, "0xa1", 1, { op = "set", key = "bigaltars", on = false })
for _ = 1, 30 do B.tick(W) end
check(store.experimental_world.bigaltars == false and files["altar_size_server.txt"] == "1\n", "an admin switched it off")

files["altar_areas_server.txt"] = "0 0 0 50 100 50\n"
B._on_place(W, { ownerId = 1, position = { x = 10, y = 10, z = 10 } })
check(next(store.free_build_spots or {}) == nil, "a piece in an altar area: no spot")
B._on_place(W, { ownerId = 1, position = { x = 100, y = 50, z = 100 } })
local n = 0 for _ in pairs(store.free_build_spots or {}) do n = n + 1 end
check(n == 1 and files["free_build_spots.txt"] == "112.0 48.0 112.0\n", "a piece outside: its 32 m cell remembered")
B._on_place(W, { ownerId = 1, position = { x = 129, y = 50, z = 100 } })
n = 0 for _ in pairs(store.free_build_spots) do n = n + 1 end
check(n == 1, "a piece over the grid line but inside the spot's area: no new spot")
B._handle(W, "0xa1", 1, { op = "set", key = "freebuild", on = false })
B._on_place(W, { ownerId = 1, position = { x = 500, y = 50, z = 500 } })
n = 0 for _ in pairs(store.free_build_spots) do n = n + 1 end
check(n == 1, "Free build off: no spot")
B._handle(W, "0xa1", 1, { op = "set", key = "freebuild", on = true })

local s1 = B._state(W, "0xa1", 1, nil)
check(s1.spot.total == 1 and s1.spot.key and s1.spot.dist == 17, "the tab: the nearest spot and how far")
check(B._handle(W, "0xb2", 2, { op = "forget_spot" }).note:find("Only FlameKit admins"), "forget: admins only")
check(B._handle(W, "0xa1", 1, { op = "forget_spot" }).note:find("Forgot the spot at 112, 112"), "forget this spot")
check(files["free_build_spots.txt"] == "", "the spots file empty again")

for i = 1, 100 do store.free_build_spots[i .. ",0,0"] = { i * 32 + 16, 16, 16 } end
B._reset() store.free_build_spots = store.free_build_spots
B._handle(W, "0xa1", 1, { op = "set", key = "freebuild", on = true })  -- (0.15.566) a reload starts with Free build off
B._handle(W, "0xb2", 2, { op = "set", key = "freebuild", on = true })
B._on_place(W, { ownerId = 1, position = { x = 5000, y = 50, z = 5000 } })
n = 0 for _ in pairs(store.free_build_spots) do n = n + 1 end
check(n == 100 and B._state(W, "0xa1", 1, nil).note:find("limit of 100"), "at 100 spots: not kept, the player told")
check(B._handle(W, "0xa1", 1, { op = "forget_all_spots" }).note:find("Forgot all 100"), "forget all spots")

check(files["free_build_spot_half.txt"] == "24\n", "the spot size written for FlameKit Native")
check(files["free_build_server.txt.tmp"] == nil, "no temporary file left behind")

-- Free build inside altar areas (admins)
check(B._handle(W, "0xb2", 2, { op = "set", key = "altars", on = true }).note:find("Only FlameKit admins"), "inside altar areas: admins only")
B._handle(W, "0xa1", 1, { op = "set", key = "altars", on = true })
for _ = 1, 30 do B.tick(W) end
check(store.building.altars["0xa1"] == true and files["free_build_server.txt"] == "1 a\n2\n", "an admin's line has \" a\": " .. tostring(files["free_build_server.txt"]))
local sa = B._state(W, "0xa1", 1, nil)
check(sa.altars == true and sa.altars_on == true, "the tab: inside altar areas on")
B._handle(W, "0xa1", 1, { op = "set", key = "altars", on = false })
for _ = 1, 30 do B.tick(W) end
check(files["free_build_server.txt"] == "1\n2\n" and store.building.altars["0xa1"] == nil, "switched off again")

-- the map without a flame altar
files["altar_areas_server.txt"] = ""
for _ = 1, 30 do B.tick(W) end
check(B._state(W, "0xa1", 1, nil).noaltars == nil, "no altar: not told before a minute")

local rows = B.panel(W)
local keys = {}
for _, r in ipairs(rows) do if r.button then keys[#keys + 1] = r.button .. (r.disabled and "(off)" or "") end end
check(table.concat(keys, " ") == "b:free b:altars b:unlimited b:big b:forget(off) b:forgetall(off)", "the tab's buttons, always shown: " .. table.concat(keys, " "))
-- (0.15.566) the map memory line
local text = {}
for _, r in ipairs(rows) do if r.text then text[#text + 1] = r.text end end
check(table.concat(text, "|"):find("Map memory", 1, true) ~= nil, "the map memory heading or line is shown")
-- Unlimited blocks (0.15.585: only the bag, owner 2026-12-04 13:46; shapes: the picked material, 0.15.584)
do
  local bagm, itemsm = require("core.bag"), require("core.items")
  local BLOCK, SHAPE, ROOFSHAPE, ROOFMAT = 0x77, 0x99, 0x9a, 0x9b
  local held = { [1] = { [BLOCK] = 5000 }, [500] = { [BLOCK] = 3000 } }
  local puts = {}
  itemsm.debug_name = function(id)
    return ({ [BLOCK] = "Block_T5_Stone_Granite", [SHAPE] = "Blueprint_Voxel_Block_Foundation_2m", [ROOFSHAPE] = "Blueprint_Voxel_Block_Wall_Roof_2m",
      [ROOFMAT] = "Block_T4_Wood_Roof" })[id] or "Prop_Chair"
  end
  itemsm.max_stack = function() return 5000 end
  bagm.stacks = function(w, p) local out = {} for it, c in pairs(held[p] or {}) do out[#out + 1] = { item = it, count = c } end return out, true end
  emf.put = function(w, ent, item, n, fn) puts[#puts + 1] = ent .. ":" .. n held[ent][item] = (held[ent][item] or 0) + n fn(true, n) return true end
  -- the game's values are views (userdata in the game): here a table behind a metatable
  local function view(t) return setmetatable({}, { __index = t }) end
  local W2 = { is_server = W.is_server, account = W.account, position = W.position,
    get = function(self, name, id)
      if name == "SlotSelection" and id == 1 then
        return view({ materialSelection = view({ blueprintMaterialDefaultItemId = BLOCK, blueprintMaterialRoofItemId = ROOFMAT, terrainMaterialItemId = 0 }) })
      end
    end }
  B._handle(W2, "0xa1", 1, { op = "set", key = "unlimited", on = true })
  B._on_place(W2, { ownerId = 1, position = { x = 10, y = 10, z = 10 }, trackingItemId = BLOCK })
  check(#puts == 0, "a full stack in the bag: nothing filled (no magic chest either)")
  held[1][BLOCK] = 4990
  B._on_place(W2, { ownerId = 1, position = { x = 10, y = 10, z = 10 }, trackingItemId = BLOCK })
  check(table.concat(puts, " ") == "1:10", "the bag below a full stack: filled to 5000: " .. table.concat(puts, " "))
  held[1][BLOCK] = 4000
  puts = {}
  B._on_place(W2, { ownerId = 1, position = { x = 10, y = 10, z = 10 }, trackingItemId = SHAPE })
  check(table.concat(puts, " ") == "1:1000", "a shape: the picked material refilled: " .. table.concat(puts, " "))
  held[1][ROOFMAT] = 10
  puts = {}
  B._on_place(W2, { ownerId = 1, position = { x = 10, y = 10, z = 10 }, trackingItemId = ROOFSHAPE })
  check(table.concat(puts, " ") == "1:4990", "a roof shape: the picked roof material refilled: " .. table.concat(puts, " "))
  check(held[500][BLOCK] == 3000, "a chest is never filled")
  B._handle(W2, "0xa1", 1, { op = "set", key = "unlimited", on = false })
  -- (0.15.637) the item census: bag and the magic chests near the player, per block, stacks counted; a far chest and a
  -- chest without DynamicInventoryCraftingStock (a loot chest) left out; not-blocks left out; his game asked
  local sent = {}
  emf.net.send_to = function(w, to, ch, msg) sent[#sent + 1] = to .. ":" .. tostring(msg.op) return true end
  bagm.stacks = function(w, p) return { { item = BLOCK, count = 5000 }, { item = BLOCK, count = 288 }, { item = 0x55, count = 3 } }, true end
  bagm.entity_stacks = function(w, id)
    if id == 600 then return { { item = BLOCK, count = 40 }, { item = ROOFMAT, count = 7 } } end
    return { { item = BLOCK, count = 999 } }
  end
  local where = { [1] = { 100, 50, 100 }, [600] = { 150, 50, 120 }, [601] = { 400, 50, 400 }, [602] = { 110, 50, 100 } }
  local W3 = { position = function(self, id) local q = where[id] if q then return q[1], q[2], q[3] end end,
    entities = function() return { 1, 600, 601, 602 } end,
    get = function(self, name, id)
      if name == "InventorySetup" and (id == 600 or id == 601 or id == 602) then return {} end
      if name == "DynamicInventoryCraftingStock" and (id == 600 or id == 601) then return {} end
    end }
  local lines = B._census(W3, 1)
  local all = table.concat(lines, "\n")
  check(lines[1]:find("1 magic chest(s) within 120 m", 1, true) ~= nil, "census: one magic chest near (the far one and the loot chest left out): " .. lines[1])
  check(all:find("Block_T5_Stone_Granite (00000077): bag 5288 (2 stack(s)), magic chests 40 (1 stack(s)) = 5328", 1, true) ~= nil, "census: the block, bag and chest side by side")
  check(all:find("Block_T4_Wood_Roof (0000009b): bag 0 (0 stack(s)), magic chests 7 (1 stack(s)) = 7", 1, true) ~= nil, "census: a block only in a chest")
  check(not all:find("Prop_Chair", 1, true), "census: not-blocks left out")
  check(sent[#sent] == "1:census", "census: his game is asked for its build menu amounts")
  -- (0.15.638) the voxel survey: blocks around the player by kind, the world's own or a player's, and material
  emf.block_at = function(w, x, y, z)
    if y < 50 then return { kind = "terrain", material = 3, world = true, health = 10 } end
    if x > 100 and y < 52 then return { kind = "building", material = 200, world = (x > 102), health = 30 } end
    return { kind = "empty" }
  end
  local v = B._voxels(W3, 1, 3)
  local vall = table.concat(v, "\n")
  check(v[1]:find("within 3 m", 1, true) ~= nil, "voxels: the head line: " .. v[1])
  check(vall:find("building WORLD'S OWN material 200: ", 1, true) ~= nil and vall:find("building a player's material 200: ", 1, true) ~= nil,
    "voxels: the world's own and a player's blocks of one material told apart")
  check(vall:find("terrain WORLD'S OWN material 3: ", 1, true) ~= nil and vall:find("health 10", 1, true) ~= nil, "voxels: terrain, with its health")
end
-- (0.15.690) a world kept for players without FlameKit (map_memory.txt "game"): bigger altar areas stay off
do
  package.loaded["features.building"] = nil
  files["map_memory.txt"] = "game\n"
  store.experimental_world = nil
  local G = require("features.building")
  G.setup(kit)
  for _ = 1, 30 do G.tick(W) end
  check(files["altar_size_server.txt"] == "1\n", "game map: altar_size_server.txt 1 although nobody switched it off")
  local gs = G._state(W, "0xa1", 1, nil)
  check(gs.bigaltars == nil and gs.gamemap == true, "game map: the tab shows it off, for this server")
  local r = G._handle(W, "0xa1", 1, { op = "set", key = "bigaltars", on = true })
  check(r and r.note and r.note:find("players without FlameKit", 1, true) ~= nil and files["altar_size_server.txt"] == "1\n", "game map: an admin cannot switch it on")
  files["map_memory.txt"] = nil
end
print(fails == 0 and "ALL PASSED (building)" or (fails .. " FAILED"))
