-- features/building.lua (0.15.452, owner 2026-11-22 14:58 "#10 lets make this happen. it should be its own feature
-- anyways", 15:09 "I'm good with it having its own tab", 17:16 "make it its own feature"): the Building tab. Free build
-- and Bigger altar areas, moved out of features/experimental.lua (Rule 0n: the Experimental tab's Building section is
-- gone; this tab has the same controls).
--
-- FREE BUILD (per player, saved; off while the player is in PvP). FlameKit Native (src/build_anywhere.cpp) adds a
-- building area for each player it is on for (free_build_server.txt on the server, free_build_client.txt in that
-- player's own game: entity ids, one a line), outside flame altar areas only: since 0.15.475 a 24 m area around the
-- player, only while a building item is selected (it was 112 m around the player always and overloaded G-Portal). Every piece such a player places outside
-- the altar areas and the remembered spots makes its 32 m grid cell a REMEMBERED SPOT (the server's BuildingPlaceEvent):
-- the spots are kept in free_build_spots.json (kit.store) and handed to FlameKit Native in free_build_spots.txt ("x y z"
-- of each cell's centre in m), which keeps a 48 m building area over each from the server's start, so what is built
-- there is saved like inside an altar's area. At most SPOTS_MAX spots. Admins forget the nearest spot or all of them.
--
-- FREE BUILD INSIDE ALTAR AREAS (0.15.453, owner 17:19 "alter area rule for admins" -> "make this a setting and put it
-- into the "Building" tab", 17:29 "add the setting for admin free build mode staying on inside other peoples bases"): an
-- admin's own switch; while it is on, his Free build also works inside flame altar areas (other players' bases too).
-- In the list files his line is "<entity> a". Only admins can switch it on; it works only while he is an admin.
--
-- BIGGER ALTAR AREAS (the world's option, admins only, on unless switched off): every altar's area 1.5 times as big.
-- Kept in experimental_world.json ({ bigaltars = false } when off; the same file as before the move); FlameKit Native
-- reads the factor from altar_size_server.txt (the server) / altar_size_client.txt (a player's own game).
-- (0.15.690, owner 2026-12-13 13:06 "the new server also has to use the NORMAL memory pool size for the world map so users
-- without the mod can play on it") A server with "game" in map_memory.txt (beside this Lua part, set up with the server)
-- keeps the game's map memory and altar areas: Bigger altar areas stay off there and cannot be switched on.
--
-- UNLIMITED BLOCKS (0.15.563, owner 2026-11-28 12:56 "an "Unlimited Block" under the "Building" tab which just lets the
-- player keep using the same block without having to craft more as long is they have some of it in their inventory",
-- 12:59 "fill them up to a max stack size and keep it there"): per player, saved (building.json "unlimited"). After each
-- BuildingPlaceEvent of that player whose trackingItemId is a block item (debug name with "Block"), his bag is filled
-- back up to one full stack of that block (items.max_stack: 5000) through core/receive.lua; one fill at a time per player and block.
-- (0.15.583-584 also filled the base's magic chests; 0.15.585, owner: only the bag.)
-- (0.15.584) Built with a shape, the event names the shape: the material is the one picked (SlotSelection).
--
-- The tab: a player's game asks the server for its state every ASK_STEPS on the channel "build" ({op = "get"}; the
-- answer {op = "state", freebuild, pvp, bigaltars, admin, spot, note}); a click sends {op = "set" | "forget_spot" |
-- "forget_all_spots"}. In a game that hosts the world everything is done right here (no message).
-- Players' Free build switch was in experimental.json (key "freebuild"): copied once into building.json.
-- Uses only core modules (HANDOFF rule 0b), and features.chat for the announcements, as features/experimental.lua does.

local admins = require("core.admins")
local bag = require("core.bag")
local items = require("core.items")
local receive = require("core.receive")  -- (0.15.657) the one way an item is given to a player
local players = require("core.players")
local pvp_state = require("core.pvp_state")

local F = { id = "building", title = "Building" }
local kit

local CHANNEL = "build"
local ASK_STEPS = 300          -- the player's game asks for its state every 5 s
local FILE_STEPS = 30          -- the files for FlameKit Native: every half second
local ALTAR_FACTOR = "1.5"
local SPOT_STEP, SPOTS_MAX = 32, 100   -- (0.15.449, owner 14:58 "put a cap on it for now"): each spot is one more zone in
                                       -- the game's building-area list, sent whole to every player at each change
local SPOT_HALF = 24           -- m each way: a spot's area (the same as kSpotHalf in build_anywhere.cpp)
local SPOT_EDGE = 2            -- m kept free inside a spot's edge for the piece itself
local SPOT_NEAR = 64           -- m: the nearest spot within this is the one the tab shows (and Forget this spot forgets)

-- (0.15.568, owner 2026-12-01 23:36) for now what is built with Free build outside altar areas is NOT kept through a
-- server restart (the remembered spots are kept out of the zone list the server saves, so the bases' magic chests work)
local TIP = "Build anywhere outside flame altar areas. FOR NOW what you build there is TEMPORARY: it is gone after the next "
  .. "server restart (being worked on). Inside an "
  .. "altar's area the game's normal building rules apply. Outside them the hammer uses only the materials in your bag. "
  .. "Needs FlameKit on the server too. Off while you are in PvP. Everyone on the server is told when you switch it."

-- ---- the server's half (where the world is hosted) ----

local S = { saved = nil, altars = nil, world = nil, spots = nil, written = {}, said = {}, full_told = {}, steps = 0, notes = {},
            admin_seen = {}, no_altar_since = nil, pool = nil, pool_told = 0 }

-- Writes `text` to file `name` beside the Lua part for FlameKit Native, only when it changed. (0.15.453) Through a
-- temporary file put in its place, so FlameKit Native never reads half a file (while the name is missing for a moment it
-- keeps what it read before).
local function write_file(name, text, what)
  if S.written[name] == text then return end
  local path = emf.dir .. "\\" .. name
  local f = io.open(path .. ".tmp", "w")
  if not f then return end
  f:write(text)
  f:close()
  os.remove(path)
  if not os.rename(path .. ".tmp", path) then
    emf.log("building: " .. name .. " could not be put in place")
    return
  end
  S.written[name] = text
  if what then emf.log("building: " .. what .. " now " .. (text ~= "" and text:gsub("\n", " ") or "(nobody)")) end
end

-- (0.15.566) The map's chunk memory as FlameKit Native last wrote it (fk_pool_status.txt beside this Lua part, every 10 s):
-- { chunks, limit, dropped, pool } or nil. Since game build 1313305 the game's pool fits about 35,000 map chunks; FlameKit
-- Native gives it twice the room. When it is full the game silently DROPS chunks: parts of bases go missing, and a save
-- made then keeps them missing.
local function pool_read()
  local f = io.open(emf.dir .. "\\fk_pool_status.txt", "r")
  if not f then return nil end
  local line = f:read("*l") or ""
  f:close()
  local c, l, d, m = line:match("chunks (%d+) limit (%d+) dropped (%d+) pool_mib (%d+)")
  if not c then return nil end
  return { chunks = tonumber(c), limit = tonumber(l), dropped = tonumber(d), pool = tonumber(m) }
end

-- One line about it for the Building tab ("" when unknown).
local function pool_text(p, who)
  if not p then return "" end
  local pct = p.limit > 0 and math.floor(p.chunks * 100 / p.limit + 0.5) or 0
  return string.format("%s: %d of about %d map chunks (%d%%)%s", who, p.chunks, p.limit, pct,
    p.dropped > 0 and string.format(", %d DROPPED", p.dropped) or "")
end

-- Every player's Free build switch (account -> true), loaded once; the first time copied from experimental.json.
local function saved()
  if S.saved then return S.saved end
  local ok, t = pcall(kit.store.load, "building", nil)
  -- (0.15.566, owner 2026-12-01 21:58 "free build needs to be default off every time the mod loads. I don't want to
  -- encourage users to have that on until its tested more") every player's Free build starts OFF at each load: the saved
  -- switches are not read back (each player switches it on again in the Building tab when wanted)
  if ok and type(t) == "table" then
    S.saved = {}
    S.altars = type(t.altars) == "table" and t.altars or {}
    S.unlimited = type(t.unlimited) == "table" and t.unlimited or {}
    return S.saved
  end
  S.saved, S.altars, S.unlimited = {}, {}, {}  -- (0.15.566) Free build is not copied from experimental.json either
  pcall(kit.store.save, "building", { freebuild = S.saved, altars = S.altars, unlimited = S.unlimited })
  return S.saved
end

-- Whether Free build works for this player now: switched on and not in PvP.
local function free_on(account)
  return account ~= nil and saved()[tostring(account)] == true and not pvp_state.on(account)
end

-- Saves the players' switches (building.json).
local function save_switches()
  saved()
  pcall(kit.store.save, "building", { freebuild = S.saved, altars = S.altars, unlimited = S.unlimited })
end

-- Whether this player has Unlimited blocks on.
local function unlimited_on(account)
  saved()
  return account ~= nil and S.unlimited[tostring(account)] == true
end

-- Unlimited blocks: after a piece is placed, fills the player's bag back up to one full stack of the block he used.
-- (0.15.585, owner 2026-12-04 13:46 "thats going to be too confusing for players, just make sure the players in bag
-- stack is 5000") Only the bag: 0.15.583/584 also filled every magic chest of the base that held the block (the game
-- pays from those too), which left players with several full stacks they did not know about (the build tool showed
-- 15001). With a full stack in the bag nothing is done, wherever the game took the piece from.
S.filling = {}  -- "player item" -> os.clock() of a fill on its way (one at a time; forgotten after 2 s)

-- A field of a game value (a view: userdata, or a table in the tests), or nil.
local function field(v, k)
  if v == nil then return nil end
  local ok, x = pcall(function() return v[k] end)
  return ok and x or nil
end
-- An item id read from the game (a number, or {value = n}), 0 when none.
local function item_id(v)
  if type(v) ~= "number" then v = field(v, "value") end
  return tonumber(v) or 0
end

local function refill(world, owner, account, e)
  if not unlimited_on(account) then return end
  local item = item_id(field(e, "trackingItemId"))
  if item == 0 then return end
  local name = items.debug_name(item)
  -- (0.15.584, owner 13:17 "it never refills either stack") Built with a shape, the event names the SHAPE
  -- ("Blueprint_Voxel_Block_Wall_Roof_2m", 1 in the bag) and not the material it used: the material is the one picked in
  -- the building tool, the player's SlotSelection.materialSelection (blueprintMaterialRoofItemId for roof shapes,
  -- terrainMaterialItemId for terrain shapes, else blueprintMaterialDefaultItemId). (0.15.585) The game's values are
  -- views (userdata), not tables: 584 took them for missing ("no SlotSelection").
  if name and name:find("^Blueprint") then
    local shape = name
    local oks, sel = pcall(world.get, world, "SlotSelection", owner)
    local ms = oks and field(sel, "materialSelection") or nil
    local mat = 0
    if ms ~= nil then
      if shape:find("Roof") then mat = item_id(field(ms, "blueprintMaterialRoofItemId"))
      elseif shape:find("Terrain") then mat = item_id(field(ms, "terrainMaterialItemId")) end
      if mat == 0 then mat = item_id(field(ms, "blueprintMaterialDefaultItemId")) end
    end
    if mat == 0 then
      S.no_mat = S.no_mat or {}
      if not S.no_mat[shape] then
        S.no_mat[shape] = true
        emf.log(string.format("building: unlimited blocks: player %d placed the shape %s: its material is not known (%s), not filled", owner, shape,
          ms ~= nil and "none picked" or "no SlotSelection"))
      end
      return
    end
    item, name = mat, items.debug_name(mat)
  end
  -- a building block ("Block_...") or a ground material ("Build_TerrainMaterial_...", the place event of a terrain shape)
  if not (name and (name:find("Block") or name:find("TerrainMaterial")) and not name:find("^Blueprint")) then
    S.not_block = S.not_block or {}  -- (0.15.563 review) logged once per item, not at every placement
    if not S.not_block[item] then
      S.not_block[item] = true
      emf.log(string.format("building: unlimited blocks: player %d placed %s (%s): not a block, not filled", owner, tostring(name), tostring(item)))
    end
    return
  end
  local key = owner .. " " .. item
  local busy = S.filling[key]
  if busy and os.clock() - busy < 2 then return end
  local max = items.max_stack(item)
  if not max then return end
  local stacks, ok = bag.stacks(world, owner)
  if ok == false then return end
  local have = 0
  for _, st in ipairs(stacks or {}) do if st.item == item then have = have + (st.count or 0) end end
  if have >= max then return end
  local n = max - have
  S.filling[key] = os.clock()
  -- (0.15.657) core/receive.lua: the one way an item is given to a player (the pickup on his screen); own_line: no
  -- Loot tab line for a refill
  local okp, asked, why = pcall(receive.to_bag, world, owner, item, n, { own_line = true }, function(_, added)
    S.filling[key] = nil
    emf.log(string.format("building: unlimited blocks: player %d had %d %s, %s added", owner, have, name, tostring(added)))
  end)
  if not okp or asked == false then
    S.filling[key] = nil
    emf.log(string.format("building: unlimited blocks: player %d: the put of %d %s failed (%s)", owner, n, name, tostring(okp and why or asked)))
  end
end

-- (0.15.637, owner 2026-12-06 09:53 "a lot of bugs with handling items ... quantities wrong, not showing up between the
-- build menu, players bags, and magical chests") THE ITEM CENSUS: the server's console command "items <player entity>"
-- writes, for every block and ground material the player has, what is in his bag (count and stacks) and in the magic
-- chests within CENSUS_R m of him (built chests: DynamicInventoryCraftingStock), side by side, and asks his game to
-- write what its build menu holds of FlameKit's blocks ("item census (this game)" in that game's log).
local CENSUS_R = 120  -- m: a flame altar's area is up to 240 m across (bigger altar areas aside)
local function census(world, player)
  local out = {}
  local per, order = {}, {}
  local function note(item, count, chest)
    local name = items.debug_name(item)
    if not (name and (name:find("Block") or name:find("TerrainMaterial")) and not name:find("^Blueprint")) then return end
    local p = per[item]
    if not p then
      p = { name = name, bag = 0, bag_stacks = 0, chests = 0, chest_stacks = 0 }
      per[item] = p
      order[#order + 1] = item
    end
    if chest then p.chests, p.chest_stacks = p.chests + count, p.chest_stacks + 1
    else p.bag, p.bag_stacks = p.bag + count, p.bag_stacks + 1 end
  end
  local stacks, ok = bag.stacks(world, player)
  if ok == false then return { string.format("item census: player %s: no bag (not a player here)", tostring(player)) } end
  for _, st in ipairs(stacks or {}) do note(st.item, st.count or 0, false) end
  local x, _, z = world:position(player)
  local chests = 0
  if x then
    for _, id in ipairs(world:entities()) do
      local okp, cx, _, cz = pcall(world.position, world, id)
      if okp and cx and (cx - x) ^ 2 + (cz - z) ^ 2 <= CENSUS_R * CENSUS_R then
        local okc, c = pcall(world.get, world, "DynamicInventoryCraftingStock", id)
        local oks, setup = pcall(world.get, world, "InventorySetup", id)
        if okc and c ~= nil and oks and setup ~= nil then
          chests = chests + 1
          for _, st in ipairs(bag.entity_stacks(world, id)) do note(st.item, st.count or 0, true) end
        end
      end
    end
  end
  table.sort(order, function(a, b) return per[a].name < per[b].name end)
  out[1] = string.format("item census: player %s: %d magic chest(s) within %d m; every block and ground material, bag and chests:",
    tostring(player), chests, CENSUS_R)
  for _, item in ipairs(order) do
    local p = per[item]
    out[#out + 1] = string.format("item census: %s (%08x): bag %d (%d stack(s)), magic chests %d (%d stack(s)) = %d", p.name, item,
      p.bag, p.bag_stacks, p.chests, p.chest_stacks, p.bag + p.chests)
  end
  if #order == 0 then out[#out + 1] = "item census: no block or ground material in the bag or those chests" end
  pcall(emf.net.send_to, world, player, CHANNEL, emf.json.encode({ op = "census" }))
  out[#out + 1] = "item census: his game writes its build menu's amounts into its own log (\"item census (this game)\")"
  return out
end

-- (0.15.638, owner 2026-12-06 11:27 "I placed a 8m block down and its not giving me the option to remove it"; 11:47 a 4m
-- shape cannot remove any of it either, while a 4m piece of the same material beside it can be removed) THE VOXEL
-- SURVEY: the server's console command "voxels <player entity> [radius m]" samples the blocks around the player (every
-- VOX_STEP m up to the radius, at most VOX_R) and counts them by kind (building / terrain), by whether the game holds
-- them as the world's own (players cannot remove those) or a player's, and by material; a few places of each group are
-- given, so the 8m piece's blocks can be told from the 4m piece's beside it.
local VOX_STEP, VOX_R = 1, 10
local function voxels(world, player, r)
  local x, y, z = world:position(player)
  if not x then return { string.format("voxels: player %s: no position", tostring(player)) } end
  if not emf.block_at then return { "voxels: emf.block_at is not there" } end
  r = math.min(math.max(tonumber(r) or 6, 1), VOX_R)
  local groups, order, n = {}, {}, 0
  for dx = -r, r, VOX_STEP do
    for dy = -r, r, VOX_STEP do
      for dz = -r, r, VOX_STEP do
        local ok, b = pcall(emf.block_at, world, x + dx, y + dy, z + dz)
        if ok and type(b) == "table" and b.kind and b.kind ~= "empty" and b.kind ~= 0 then
          n = n + 1
          local key = string.format("%s %s material %s", tostring(b.kind), b.world == true and "WORLD'S OWN" or b.world == false
            and "a player's" or "owner unknown", tostring(b.material))
          local g = groups[key]
          if not g then
            g = { n = 0, at = {} }
            groups[key] = g
            order[#order + 1] = key
          end
          g.n = g.n + 1
          local hp = tonumber(b.health)
          if hp then g.hmin, g.hmax = math.min(g.hmin or hp, hp), math.max(g.hmax or hp, hp) end
          if #g.at < 3 then g.at[#g.at + 1] = string.format("%.1f %.1f %.1f", x + dx, y + dy, z + dz) end
        end
      end
    end
  end
  table.sort(order, function(a, b) return groups[a].n > groups[b].n end)
  local out = { string.format("voxels: player %s at %.1f %.1f %.1f, every %d m within %d m: %d blocks", tostring(player), x, y, z,
    VOX_STEP, r, n) }
  for _, k in ipairs(order) do
    local g = groups[k]
    out[#out + 1] = string.format("voxels: %s: %d, health %s (at %s)", k, g.n, g.hmin and (g.hmin == g.hmax and tostring(g.hmin)
      or (g.hmin .. "-" .. g.hmax)) or "?", table.concat(g.at, "; "))
  end
  return out
end

-- Whether this player is an admin: core/admins' list, or seen as one in a message (EMF's own admins, the host).
local function is_admin(account, from)
  account = tostring(account)
  local yes = admins.is(account, from) == true
  if from then S.admin_seen[account] = yes or nil end  -- a message says what he is now (also when he stopped being one)
  return yes or S.admin_seen[account] == true
end

-- Whether this player's Free build also works inside altar areas: his switch, while he is an admin.
local function altars_on(account)
  saved()
  return account ~= nil and S.altars[tostring(account)] == true and is_admin(account, nil)
end

-- How many altar areas the server knows (altar_areas_server.txt, written by FlameKit Native); nil while there is no file.
local function altar_count()
  local f = io.open(emf.dir .. "\\altar_areas_server.txt", "r")
  if not f then return nil end
  local n = 0
  for line in f:lines() do if line:match("%d") then n = n + 1 end end
  f:close()
  return n
end

-- (0.15.461) Whether FlameKit Native adds Free build's areas the old way, which needs a flame altar on the map
-- (free_build_way.txt "altar": its hooks on the game's list could not be set, or "fkbuild clear off"). Since 0.15.460 it
-- adds them right after the game empties its list ("clear"), with or without an altar: no file (an older FlameKit Native)
-- counts as that too.
local function needs_altar()
  local f = io.open(emf.dir .. "\\free_build_way.txt", "r")
  local way = f and f:read("l")
  if f then f:close() end
  return way ~= nil and way:match("^%s*altar") ~= nil
end

-- (0.15.690) true on a world kept for players without FlameKit (map_memory.txt says "game"; read once, as FlameKit Native
-- reads it once at its start).
local function game_map()
  if S.game_map == nil then
    local f = io.open(emf.dir .. "\\map_memory.txt", "r")
    local word = f and f:read("*l")
    if f then f:close() end
    S.game_map = word ~= nil and word:match("^%s*(%a+)") == "game"
  end
  return S.game_map
end

-- The world's Bigger altar areas: on unless an admin switched it off (experimental_world.json); (0.15.690) never on a
-- world kept for players without FlameKit.
local function big_on()
  if game_map() then return false end
  if S.world == nil then
    local ok, w = pcall(kit.store.load, "experimental_world", {})
    S.world = (ok and type(w) == "table") and w or {}
  end
  return S.world.bigaltars ~= false
end

-- The remembered spots (cell key -> { x, y, z } centre in m), loaded once.
local function spots()
  if S.spots == nil then
    local ok, t = pcall(kit.store.load, "free_build_spots", {})
    S.spots = (ok and type(t) == "table") and t or {}
  end
  return S.spots
end

-- How many spots there are.
local function spot_count()
  local n = 0
  for _ in pairs(spots()) do n = n + 1 end
  return n
end

-- Saves the spots and writes free_build_spots.txt for FlameKit Native (when it changed); how many there are.
local function spots_write(save)
  if save then pcall(kit.store.save, "free_build_spots", spots()) end
  local lines, n = {}, 0
  for _, c in pairs(spots()) do
    n = n + 1
    lines[n] = string.format("%.1f %.1f %.1f", c[1], c[2], c[3])
  end
  table.sort(lines)
  write_file("free_build_spot_half.txt", string.format("%d\n", SPOT_HALF))  -- (0.15.453) the one place the size is set
  write_file("free_build_spots.txt", table.concat(lines, "\n") .. (n > 0 and "\n" or ""))
  return n
end

-- Whether x, y, z lies in one of the server's altar areas (altar_areas_server.txt, written by FlameKit Native).
local function in_altar_area(x, y, z)
  local fa = io.open(emf.dir .. "\\altar_areas_server.txt", "r")
  if not fa then return false end
  for line in fa:lines() do
    local a = {}
    for v in line:gmatch("%-?[%d%.]+") do a[#a + 1] = tonumber(v) end
    if #a == 6 and x >= a[1] and x <= a[4] and y >= a[2] and y <= a[5] and z >= a[3] and z <= a[6] then
      fa:close()
      return true
    end
  end
  fa:close()
  return false
end

-- A BuildingPlaceEvent: for a player with Free build on, a piece outside the altar areas and every remembered spot makes
-- its 32 m cell a remembered spot (at most SPOTS_MAX; the player is told when the limit is reached).
local function on_place(world, e)
  local owner = tonumber((pcall(function() return e.ownerId end) and e.ownerId) or 0) or 0
  if owner == 0 then return end
  local oka, account = pcall(world.account, world, owner)
  account = oka and account and tostring(account) or nil
  pcall(refill, world, owner, account, e)
  if not free_on(account) then return end
  local x, y, z
  pcall(function() local q = e.position x, y, z = tonumber(q.x), tonumber(q.y), tonumber(q.z) end)
  if not (x and y and z) then
    local okp, px, py, pz = pcall(world.position, world, owner)
    if okp then x, y, z = px, py, pz end
  end
  if not (x and y and z) then return end
  if in_altar_area(x, y, z) then
    emf.log(string.format("building: free build: placed by %d at %.1f %.1f %.1f, in an altar area: no spot", owner, x, y, z))
    return
  end
  local cx, cy, cz = math.floor(x / SPOT_STEP), math.floor(y / SPOT_STEP), math.floor(z / SPOT_STEP)
  local key = cx .. "," .. cy .. "," .. cz
  local inside = spots()[key]
  if not inside then  -- (0.15.444) already inside a spot's area, even over a grid line: no new spot
    local lim = SPOT_HALF - SPOT_EDGE
    for _, c in pairs(spots()) do
      if math.abs(x - c[1]) <= lim and math.abs(y - c[2]) <= lim and math.abs(z - c[3]) <= lim then inside = c break end
    end
  end
  if inside then
    emf.log(string.format("building: free build: placed by %d at %.1f %.1f %.1f, in the remembered spot %.0f %.0f %.0f",
      owner, x, y, z, inside[1], inside[2], inside[3]))
    return
  end
  local n = spot_count()
  if n >= SPOTS_MAX then
    emf.log("building: free build: remembered spots full (" .. n .. "), not kept: " .. key)
    if os.time() - (S.full_told[account] or 0) >= 60 then
      S.full_told[account] = os.time()
      S.notes[account] = string.format("Free build: the server's limit of %d remembered spots is reached. What you build here is "
        .. "not kept: it goes at the next restart or after about 30 minutes. An admin can forget spots in the Building tab.", SPOTS_MAX)
    end
    return
  end
  spots()[key] = { cx * SPOT_STEP + SPOT_STEP / 2, cy * SPOT_STEP + SPOT_STEP / 2, cz * SPOT_STEP + SPOT_STEP / 2 }
  local total = spots_write(true)
  emf.log(string.format("building: free build: a spot remembered at %.0f %.0f %.0f (placed by %d at %.1f %.1f %.1f; %d spot(s))",
    spots()[key][1], spots()[key][2], spots()[key][3], owner, x, y, z, total))
end

-- The remembered spot nearest player entity `entity` (centre within SPOT_NEAR m across, 48 m up or down): its key, centre
-- and distance, and the player's position; nil when there is none.
local function spot_for(world, entity)
  if not world or not entity then return nil end
  local okp, x, y, z = pcall(world.position, world, entity)
  if not okp or not x then return nil end
  local best, bk, bc = nil, nil, nil
  for k, c in pairs(spots()) do
    local dx, dy, dz = x - c[1], y - c[2], z - c[3]
    local d = math.sqrt(dx * dx + dz * dz)
    if d <= SPOT_NEAR and math.abs(dy) <= 48 and (not best or d < best) then best, bk, bc = d, k, c end
  end
  return bk, bc, best, x, y, z
end

-- What the tab shows player `entity` about the spots: how many, and the nearest (logged when it changes).
local function spot_info(world, account, entity)
  local info = { total = spot_count() }
  local key, c, d, x, y, z = spot_for(world, entity)
  if key then
    info.key, info.x, info.y, info.z = key, math.floor(c[1] + 0.5), math.floor(c[2] + 0.5), math.floor(c[3] + 0.5)
    info.dist = math.floor(d + 0.5)
  end
  local said = string.format("%s|%s|%s", tostring(key), tostring(info.dist), x and (math.floor(x / 8) .. "," .. math.floor(z / 8)) or "?")
  if S.said[tostring(account)] ~= said then
    S.said[tostring(account)] = said
    emf.log(string.format("building: free build: panel spot for %s (entity %s at %s): %s", tostring(account), tostring(entity),
      x and string.format("%.1f %.1f %.1f", x, y, z) or "no position",
      key and string.format("%d %d %d, %d m", info.x, info.y, info.z, info.dist) or "none within " .. SPOT_NEAR .. " m"))
  end
  return info
end

-- A player's state for his tab.
local function state(world, account, entity, from)
  account = tostring(account)
  local admin = is_admin(account, from)
  local st = { op = "state", freebuild = saved()[account] == true or nil, pvp = pvp_state.on(account) or nil,
               altars = S.altars[account] == true or nil, altars_on = altars_on(account) or nil,
               unlimited = unlimited_on(account) or nil,
               bigaltars = big_on() or nil, gamemap = game_map() or nil, admin = admin or nil, spot = spot_info(world, account, entity),
               noaltars = (S.no_altar_since ~= nil and os.time() - S.no_altar_since >= 60) or nil, note = S.notes[account],
               pool = S.pool }
  S.notes[account] = nil
  return st
end

-- Tells everyone with FlameKit (the Messages and Notices windows), as the Experimental tab's switches do.
local function announce(world, line)
  local sent, why = pcall(function() return require("features.chat").announce(world, line, nil, { colour = "#ff9632", seconds = 10 }) end)
  if not sent then emf.log("building: the announcement was not sent (" .. tostring(why) .. ")") end
end

-- A message from a player's game (or the host's own click): does it, and answers with his state.
local function handle(world, account, entity, msg, from)
  account = tostring(account)
  local function refused(text) local st = state(world, account, entity, from) st.note = text return st end
  if msg.op == "set" and msg.key == "freebuild" then
    if pvp_state.on(account) and msg.on == true then return refused("Off while you are in PvP.") end
    local on = msg.on == true
    if (saved()[account] == true) ~= on then
      saved()[account] = on or nil
      save_switches()
      emf.log(string.format("building: player %s switched Free build %s", tostring(entity), on and "on" or "off"))  -- never the account in a log
      announce(world, string.format("%s turned %s free build.", players.name(world, entity, "a player"), on and "ON" or "OFF"))
    end
  elseif msg.op == "set" and msg.key == "altars" then  -- (0.15.453) an admin's Free build inside altar areas
    if not is_admin(account, from) then return refused("Only FlameKit admins can use Free build inside altar areas.") end
    local on = msg.on == true
    saved()
    if (S.altars[account] == true) ~= on then
      S.altars[account] = on or nil
      save_switches()
      emf.log(string.format("building: player %s switched Free build inside altar areas %s", tostring(entity), on and "on" or "off"))
    end
  elseif msg.op == "set" and msg.key == "unlimited" then  -- (0.15.563) the player's own Unlimited blocks
    local on = msg.on == true
    saved()
    if (S.unlimited[account] == true) ~= on then
      S.unlimited[account] = on or nil
      save_switches()
      emf.log(string.format("building: player %s switched Unlimited blocks %s", tostring(entity), on and "on" or "off"))
    end
  elseif msg.op == "set" and msg.key == "bigaltars" then
    if not is_admin(account, from) then return refused("Only FlameKit admins can switch Bigger altar areas.") end
    if game_map() then return refused("This server keeps the game's own altar areas, so players without FlameKit can play here.") end
    big_on()
    if msg.on == true then S.world.bigaltars = nil else S.world.bigaltars = false end  -- only "off" is kept
    pcall(kit.store.save, "experimental_world", S.world)
    emf.log(string.format("building: player %s switched bigger altar areas %s", tostring(entity), msg.on == true and "on" or "off"))
    announce(world, string.format("%s turned %s bigger altar areas.", players.name(world, entity, "a player"), msg.on == true and "ON" or "OFF"))
  elseif msg.op == "forget_spot" then
    if not is_admin(account, from) then return refused("Only FlameKit admins can forget Free build spots.") end
    local key, c = spot_for(world, entity)
    if not key then return refused("There is no remembered spot within " .. SPOT_NEAR .. " m of you.") end
    spots()[key] = nil
    local total = spots_write(true)
    emf.log(string.format("building: free build: player %s forgot the spot at %.0f %.0f %.0f (%d left)", tostring(entity), c[1], c[2], c[3], total))
    return refused(string.format("Forgot the spot at %.0f, %.0f. What was built there is temporary again.", c[1], c[3]))
  elseif msg.op == "forget_all_spots" then
    if not is_admin(account, from) then return refused("Only FlameKit admins can forget Free build spots.") end
    local n = spot_count()
    S.spots = {}
    spots_write(true)
    emf.log(string.format("building: free build: player %s forgot all %d remembered spot(s)", tostring(entity), n))
    return refused(n > 0 and string.format("Forgot all %d remembered spot(s). What was built there is temporary again.", n)
      or "There are no remembered spots.")
  end
  return state(world, account, entity, from)
end

-- Every server step: every FILE_STEPS the files for FlameKit Native (who Free build is on for, the altar factor, the spots).
function F.tick(world)
  if not world:is_server() then return end
  S.steps = S.steps + 1
  if S.steps % FILE_STEPS ~= 0 then return end
  local ids = {}
  for _, id in ipairs(players.ids(world)) do
    local ok, account = pcall(world.account, world, id)
    if ok and account and free_on(account) then ids[#ids + 1] = tostring(id) .. (altars_on(account) and " a" or "") end
  end
  table.sort(ids)
  -- (0.15.453, owner 17:19 "#5 go ahead") a map without any flame altar while FlameKit Native adds Free build's areas the
  -- old way, which needs one: the tab says so once it has been so for a minute. (0.15.461, owner 20:15 "it does show the
  -- "map has no flame alter yet" message": since 0.15.460 Free build works without an altar, so only in the old way)
  local altars = altar_count()
  if altars == 0 and needs_altar() then S.no_altar_since = S.no_altar_since or os.time() else S.no_altar_since = nil end
  write_file("free_build_server.txt", table.concat(ids, "\n") .. (#ids > 0 and "\n" or ""), "free build: server list")
  -- (0.15.566, owner 2026-12-01 #1) the map's chunk memory; dropped chunks are told to everyone at once (and again when more
  -- are dropped, at most every 5 minutes): the admins must restart the server with a fix before a save keeps the damage
  local okp, p = pcall(pool_read)
  S.pool = okp and p or nil
  if S.pool and S.pool.dropped > 0 and S.pool.dropped > S.pool_told and os.time() - (S.pool_told_at or 0) >= 300 then
    S.pool_told, S.pool_told_at = S.pool.dropped, os.time()
    emf.log(string.format("building: MAP CHUNK MEMORY FULL: the server dropped %d map chunks (%d in use)", S.pool.dropped, S.pool.chunks))
    announce(world, string.format("FlameKit WARNING for admins: the server's map memory is full, %d map chunks were dropped "
      .. "(parts of bases missing). Restart the server before it saves; tell the FlameKit maker.", S.pool.dropped))
  end
  write_file("altar_size_server.txt", (big_on() and ALTAR_FACTOR or "1") .. "\n", "bigger altar areas: altar_size_server.txt")
  spots_write(false)
end

-- ---- the player's game ----

local C = { shown = nil, since_ask = ASK_STEPS, steps = 0, note = nil, all_asked = nil, last_peer = nil }

-- Whether this Lua state hosts the world (a game that hosts, or the server).
local function hosting(world)
  return kit.is_host() or world:is_server()
end

-- The server's version of the channel (0: the server has no Building feature).
local function peer()
  local ok, version = pcall(emf.net.peer, nil, 0, CHANNEL)
  return ok and version or 0
end

-- This player's state: made right here in a world you host, else the server's last answer.
local function my_state(world)
  if hosting(world) then
    local me = emf.local_player()
    if not me or me == 0 then return nil end
    local ok, account = pcall(world.account, world, me)
    if not (ok and account) then return nil end
    return state(world, account, me, { is_local = true })
  end
  return C.shown
end

-- Sends `msg` to the server; true when sent.
local function ask(msg)
  local ok, sent = pcall(emf.net.send, CHANNEL, emf.json.encode(msg))
  C.since_ask = 0
  return ok and sent == true
end

-- A click in this game: done here in a world you host (the note comes back at once), else sent to the server.
local function act(world, msg)
  if hosting(world) then
    local me = emf.local_player()
    local ok, account = pcall(world.account, world, me)
    if ok and account then C.note = handle(world, account, me, msg, { is_local = true }).note end
  elseif C.shown then
    ask(msg)
  end
end

-- Every step of the player's game: asks the server for the state every ASK_STEPS, and writes this game's files for
-- FlameKit Native every FILE_STEPS (Free build on for me, the altar factor: from the server's answer).
function F.client_tick(world)
  C.steps = C.steps + 1
  local version = peer()
  if version ~= C.last_peer then
    C.last_peer, C.shown, C.since_ask = version, nil, ASK_STEPS
  end
  C.since_ask = C.since_ask + 1
  if not hosting(world) and version ~= 0 and C.since_ask >= ASK_STEPS then ask({ op = "get" }) end
  if C.steps % FILE_STEPS ~= 0 then return end
  local okv, v = pcall(my_state, world)
  v = okv and v or nil
  -- no answer from the server yet (just joined, or a server without this tab): the files are left as they are, so a
  -- reload of the Lua part never switches the bigger altar areas or Free build off in this game for a moment
  if not v then return end
  local me = emf.local_player()
  local on = v and v.freebuild == true and not v.pvp and me and me ~= 0
  write_file("free_build_client.txt", on and (tostring(me) .. (v.altars_on and " a" or "") .. "\n") or "", "free build: this game's list")
  write_file("altar_size_client.txt", ((v and v.bigaltars == true) and ALTAR_FACTOR or "1") .. "\n", "bigger altar areas: altar_size_client.txt")
end

-- The Building tab's rows.
function F.panel(world)
  local v = my_state(world)
  if not v then
    return { { dim = true, text = (hosting(world) or peer() ~= 0) and "Asking the server..."
      or "This server does not run FlameKit's Building tab (or not this version)." } }
  end
  local rows = {}
  local note = C.note or v.note
  if note then rows[#rows + 1] = { color = "#ffb060", text = note } end
  rows[#rows + 1] = { heading = "Free build" }
  if v.pvp then
    rows[#rows + 1] = { button = "b:free", text = "Off   Free build (off in PvP)", disabled = true,
      tooltip = "Off while you are in PvP, so nobody can cheat in a fight. It comes back when you switch PvP off." }
  else
    rows[#rows + 1] = { button = "b:free", text = (v.freebuild and "On    " or "Off   ") .. "Free build", selected = v.freebuild == true, tooltip = TIP }
  end
  local admin = v.admin == true
  local only = admin and "" or " (admins only)"
  rows[#rows + 1] = { button = "b:altars", text = (v.altars and "On    " or "Off   ") .. "Free build inside altar areas" .. only,
    selected = v.altars == true, disabled = (not admin) or nil,
    tooltip = "For admins: your Free build keeps working inside flame altar areas too, other players' bases included, so you can "
      .. "fix or remove pieces there. Only for you, and only while Free build is on. Off: inside an altar's area the game's "
      .. "normal building rules apply." .. (admin and "" or " Only FlameKit admins can use it.") }
  if v.noaltars then
    rows[#rows + 1] = { color = "#ffb060", text = "This map has no flame altar yet: Free build needs at least one flame altar somewhere on the map for now." }
  end
  rows[#rows + 1] = { heading = "Blocks" }
  rows[#rows + 1] = { button = "b:unlimited", text = (v.unlimited and "On    " or "Off   ") .. "Unlimited blocks",
    selected = v.unlimited == true,
    tooltip = "Keep building with the same block without crafting more: each time you place a block, your bag is filled back "
      .. "up to a full stack of it (5000), as long as you still have some. Only for you. Needs FlameKit on the server too." }
  local on = v.bigaltars == true
  rows[#rows + 1] = { heading = "Flame altars" }
  rows[#rows + 1] = { button = "b:big", text = (on and "On    " or "Off   ") .. "Bigger altar areas (1.5x)"
      .. (v.gamemap and " (off on this server)" or only),
    selected = on, disabled = (not admin or v.gamemap) or nil,
    tooltip = "Every flame altar's building area is 1.5 times as wide, high and deep; an altar's level still sets its size (40 m becomes "
      .. "60 m, 160 m becomes 240 m). For the whole server: everyone's altars. What you build in the bigger area is kept like anything "
      .. "inside an altar's area. Players need this FlameKit version in their own game to see and use the bigger area. On unless an "
      .. "admin switches it off. Only FlameKit admins can switch it; everyone on the server is told."
      .. (v.gamemap and " This server keeps the game's own altar areas and map memory (map_memory.txt), so players without "
        .. "FlameKit can play here: it stays off." or "") }
  -- (0.15.566, owner 2026-12-01 #2) how full the map's chunk memory is, on the server and in this game
  rows[#rows + 1] = { heading = "Map memory" }
  local okm, mine = pcall(pool_read)
  mine = okm and mine or nil
  local lines = {}
  if v.pool then lines[#lines + 1] = { v.pool, "Server" } end
  if mine and not (hosting(world) and v.pool) then lines[#lines + 1] = { mine, "Your game" } end
  if #lines == 0 then
    rows[#rows + 1] = { dim = true, text = "Map memory: not known yet (FlameKit Native writes it every 10 seconds)." }
  end
  for _, l in ipairs(lines) do
    local p = l[1]
    rows[#rows + 1] = { dim = p.dropped == 0 or nil, color = p.dropped > 0 and "#ff6040" or nil, text = pool_text(p, l[2]),
      tooltip = "Since the game update of Dec 1, 2026 the game keeps every map chunk (16 m cube of buildings and dug ground) in a "
        .. "memory pool that fits about 35,000; FlameKit gives it twice the room (" .. p.pool .. " MiB). When it is full the game "
        .. "silently drops chunks: parts of bases go missing and placed blocks vanish. Big bases, bigger altar areas and "
        .. "remembered spots all use it." .. (p.dropped > 0 and " DROPPED chunks: restart before the world saves." or "") }
  end
  local sp = v.spot or { total = 0 }
  local total = sp.total or 0
  rows[#rows + 1] = { heading = "Remembered spots" }
  rows[#rows + 1] = { dim = true, text = string.format("Remembered Free build spots: %d of %d", total, SPOTS_MAX),
    tooltip = "Places where someone built with Free build. Each is a 32 m square of the world with a building area over it (48 m wide "
      .. "and high), so what was built there stays through restarts like inside an altar's area." }
  if sp.key then
    rows[#rows + 1] = { dim = true, text = string.format("Nearest spot: %d, %d (height %d), centre %d m away", sp.x, sp.z, sp.y, sp.dist or 0) }
  else
    rows[#rows + 1] = { dim = true, text = "No remembered spot within " .. SPOT_NEAR .. " m of you." }
  end
  rows[#rows + 1] = { button = "b:forget", text = "Forget this spot" .. only, disabled = (not admin or not sp.key) or nil,
    tooltip = (sp.key and string.format("Forgets the remembered spot at %d, %d. What was built in it is temporary again: the game removes "
      .. "it at the next restart or after about 30 minutes. Its border shows while your building tool is out.", sp.x, sp.z)
      or ("No remembered spot within " .. SPOT_NEAR .. " m of you: walk to one to forget it.")) .. (admin and "" or " Only FlameKit admins can use it.") }
  local asked = admin and total > 0 and C.all_asked and os.time() - C.all_asked <= 5
  rows[#rows + 1] = { button = "b:forgetall", selected = asked or nil, disabled = (not admin or total == 0) or nil,
    text = asked and string.format("Click again to forget all %d spots", total) or (string.format("Forget all spots (%d)", total) .. only),
    tooltip = "Forgets every remembered Free build spot on the map at once. What was built in them is temporary again: the game removes "
      .. "it at the next restart or after about 30 minutes. Click twice within 5 seconds."
      .. (total == 0 and " There are no remembered spots now." or "") .. (admin and "" or " Only FlameKit admins can use it.") }
  return rows
end

-- A click in the Building tab.
function F.click(world, key)
  C.note = nil
  local v = my_state(world)
  if not v then return end
  if key == "b:free" then
    if v.pvp then return end
    act(world, { op = "set", key = "freebuild", on = not (v.freebuild == true) })
  elseif key == "b:altars" then
    act(world, { op = "set", key = "altars", on = not (v.altars == true) })
  elseif key == "b:unlimited" then
    act(world, { op = "set", key = "unlimited", on = not (v.unlimited == true) })
  elseif key == "b:big" then
    act(world, { op = "set", key = "bigaltars", on = not (v.bigaltars == true) })
  elseif key == "b:forget" then
    act(world, { op = "forget_spot" })
  elseif key == "b:forgetall" then  -- the second click within 5 s does it
    if not (C.all_asked and os.time() - C.all_asked <= 5) then C.all_asked = os.time() return end
    C.all_asked = nil
    act(world, { op = "forget_all_spots" })
  end
end

-- (No F.connected: kit.connected says "FlameKit not supported by server!" when any feature answers false, and this
-- tab's channel only works after a rejoin when it is new (0.15.452, 17:26: the message came for that reason). The tab
-- itself says when the server does not answer.)

-- The channel (the server's and the players' ends), the building pieces (remembered spots) and the files at the start.
function F.setup(k)
  kit = k
  players.setup(k)
  local ok = emf.net.channel(CHANNEL, {
    version = 1, to = "both", max = 4096, per_10s = 60,
    on_server = kit.guard(F, function(world, from, data)
      if type(from) ~= "table" or not from.player or from.player == 0 then return end
      local okd, msg = pcall(emf.json.decode, data)
      if not (okd and type(msg) == "table") then return end
      local account = from.account
      if (not account or tostring(account):match("^0x0*$")) then
        local oka, a = pcall(world.account, world, from.player)
        account = oka and a or nil
      end
      if not account then return end
      local st = handle(world, account, from.player, msg, from)
      pcall(emf.net.send_to, world, from.player, CHANNEL, emf.json.encode(st))
    end, "a Building message from a player"),
    on_player = kit.guard(F, function(world, from, data)
      local okd, msg = pcall(emf.json.decode, data)
      if okd and type(msg) == "table" and msg.op == "state" then
        C.shown = msg
        if msg.note then C.note = msg.note end
      elseif okd and type(msg) == "table" and msg.op == "census" then  -- (0.15.637) the server's item census
        local okm, line = pcall(emf.materials_on_hand)
        emf.log("item census (this game): the build menu's materials on hand: "
          .. (okm and line or "not known (FlameKit Native's build menu hooks are not on in this game)"))
      end
    end, "the Building state from the server"),
  })
  if not ok then emf.log("building: the channel flamekit/build was refused: the Building tab cannot reach the server") end
  pcall(emf.command, "items", "<player entity>: the item census: what the player has of every block in his bag and the magic chests near him, "
    .. "and his game's build menu amounts (in his game's log)", kit.guard(F, function(world, args)
    local player = tonumber(args and args[1])
    if not player then emf.reply("items: give a player's entity id (1 is the first player)") return end
    local lines = census(world, player)
    for _, l in ipairs(lines) do emf.log(l) end
    emf.reply(table.concat(lines, "\n"))
  end, "the items command"))
  pcall(emf.command, "voxels", "<player entity> [radius m]: the blocks around the player by kind, the world's own or a player's, "
    .. "and material (why a piece cannot be removed)", kit.guard(F, function(world, args)
    local player = tonumber(args and args[1])
    if not player then emf.reply("voxels: give a player's entity id (1 is the first player)") return end
    local lines = voxels(world, player, args[2])
    for _, l in ipairs(lines) do emf.log(l) end
    emf.reply(table.concat(lines, "\n"))
  end, "the voxels command"))
  local okr = require("core.game_events").on("BuildingPlaceEvent", function(world, e) pcall(on_place, world, e) end)
  if not okr then emf.log("building: BuildingPlaceEvent cannot be heard: no remembered spots") end
  pcall(spots_write, false)
end

-- tests only
F._state = function(world, account, entity, from) return state(world, account, entity, from) end
F._handle = function(world, account, entity, msg, from) return handle(world, account, entity, msg, from) end
F._on_place = function(world, e) return on_place(world, e) end
F._census = function(world, player) return census(world, player) end
F._voxels = function(world, player, r) return voxels(world, player, r) end
F._reset = function() S.saved, S.altars, S.unlimited, S.world, S.spots, S.written, S.said, S.notes, S.filling, S.not_block = nil, nil, nil, nil, nil, {}, {}, {}, {}, nil end

return F
