-- features/chests.lua (0.15.618-0.15.626, owner 2026-12-05 08:59 "what are the odds that you could extract all the chest locations
-- in the game and put them on the mini as another mini map marker type with filter?"; 09:01 "start with the chests you've
-- been near first feature.. is it possible to add these to the 3d over lay as well so you can actually see where on the
-- game to run to with a little treasure chest icon maybe?"; 09:07 "I really only care about the gold and blue chests")
--
-- Chest Finder: every gold or blue loot chest a player has been near, on his minimap and as a chest icon in the 3D
-- overlay until it is opened.
--
-- The server's end: a walk through the world's entities (WALK_BATCH a step, a new walk every WALK_S) finds the loot
-- chests (a RandomLoot component) and tells their kind by their template's animation graph (the game's data,
-- tools/gamedata/chest_tpl.py, game build 1313305: the LootChest_Random_gold* templates use 4 graphs, the silver ones,
-- the game's blue chests, 4 others; wood chests and everything else are left out). A chest within SEEN m of a player
-- goes into that player's list (by account, kept in chests.json: every world chest has a fixed place), with whether it
-- is opened (InventoryEmptyState.isEmpty; kept from the last time it was in the world). Each player's game gets his
-- list over the channel "chests" when it changes (and every RESEND_S for a game that joined later): lines
-- "x y z kind opened", in parts of at most PART_BYTES.
--
-- A player's end: the list goes to chests.dat (the minimap draws it: the game's chest icon on a gold or blue disc, an
-- opened one faint; Minimap tab filters "Gold chests" / "Blue chests") and, for the unopened ones within the setting
-- chests_range m (the nearest MAX_MARKS), a chest marker in the 3D overlay (shape "chest": the game's icon on a disc,
-- with the distance), with the setting chests_overlay.

local F = { id = "chests", title = "Chest Finder", enabled_setting = "chests_enabled" }

local print_ = require("core.monster_print")
local kit

local WALK_BATCH = 2000  -- entities looked at a step
local WALK_S = 3         -- a new walk at most this often
local SEEN = 60          -- metres: a chest this near a player goes into his list
local RESEND_S = 20      -- a player's list again this often (a game that joined later gets it)
local PART_BYTES = 14000 -- the channel's messages stay under EMF's 16384
local MAX_MARKS = 40     -- the 3D overlay: the nearest this many unopened chests
-- (0.15.626, owner 2026-12-05 12:26 "I destroyed a treasure chest before I could open it with the pick axe, so the
-- chest is gone, but the chest marker still shows") an unopened chest that is gone comes off the list: a player within
-- GONE_R m of its place and no gold or blue chest there (within SAME_R m) in GONE_WALKS walks in a row. Two walks (6 s
-- at least) and only that close, so that a chest the game puts into the world only as players come near (its
-- spawner, 0.15.619) is not taken first; one the game puts back there later goes into the list again as any chest
-- does. An opened chest is never taken: its faint mark costs nothing, and the list keeps it opened across a server
-- restart (0.15.620), which a new entry would not.
local GONE_R = 15
local SAME_R = 2
local GONE_WALKS = 2
local CHANNEL = "chests"

-- the chests' kinds by their template's animation graph (game build 1313305, the game's data)
local GOLD = {
  ["05238882-e436-41cc-8706-772c9761b620"] = true,  -- LootChest_Random_gold*, _Gold_Locked_Pickable_*
  ["fd466cd5-d66e-4969-8c48-b4d6ca37df7a"] = true,  -- the gold fog / water / skeleton chests
  ["a880a239-af9f-49aa-988d-b11be7189b85"] = true,  -- the gold sarcophagi (Hollow Halls, cairns)
  ["80b95944-ddcd-4aca-aa84-7612b7003674"] = true,  -- LootChest_Random_gold_Sarcophagus*
}
local BLUE = {
  ["fe4774fd-6135-4396-8580-1cf6bf13f6d6"] = true,  -- LootChest_Random_silver*, _Silver_Locked_Pickable_*
  ["b3196dcc-b3cf-4b7c-a5f3-917288e1aa2a"] = true,  -- the silver fog / water chests
  ["988503e6-cc8f-4df9-8966-83ff7b5798ac"] = true,  -- the silver sarcophagi (Hollow Halls, cairns)
  ["248eeb19-fdce-476a-aa3a-83442dd0d076"] = true,  -- LootChest_Random_silver_Sarcophagus*
}

local function get(world, comp, id)
  local ok, v = pcall(world.get, world, comp, id)
  if ok then return v end
  return nil
end
local function field(v, k)
  if v == nil then return nil end
  local ok, x = pcall(function() return v[k] end)
  if ok then return x end
  return nil
end

-- ---- the server's end ----

local S = {
  walk = nil, walk_at = -100, live = {},   -- live: entity -> { key, x, y, z, k, o } from the last walk
  kinds = {},                               -- loot chest entity -> "g" / "b" / false (its graph is looked at once; 0.15.638: loot chests of the last walk only)
  known = nil,                              -- account -> { key -> { x, y, z, k, o } } (chests.json)
  dirty = false, saved_at = 0,
  sent = {}, sent_at = {}, seq = 0,         -- account -> the text last sent, when
  unknown_said = {}, unknown_n = 0, spawner_n = 0,
  missing = {},                             -- account -> { key -> walks in a row its chest was not there } (not kept)
}

local function load_known()
  if S.known then return end
  S.known = {}
  for acc, list in pairs(kit.store.load("chests", {})) do
    if type(list) == "table" then
      local t = {}
      for key, c in pairs(list) do
        if type(c) == "table" and tonumber(c.x) and tonumber(c.z) then
          t[key] = { x = tonumber(c.x), y = tonumber(c.y) or 0, z = tonumber(c.z), k = c.k == "b" and "b" or "g", o = c.o == true }
        end
      end
      S.known[acc] = t
    end
  end
end

-- "g", "b" or false: a gold or blue loot chest (a RandomLoot component, an inventory and a gold or silver chest's graph)
-- (0.15.619, owner 09:34 "im standing next to a marker where there is no chest?": the chest templates' *_trigger
-- variants are the chests' spawners, with RandomLoot and the chest's graph but no inventory - a chest only once the
-- game spawns it; lootnear found nothing with an inventory there) a chest has its inventory (InventorySetup).
-- (0.15.638) Asked afresh every walk whether it is a loot chest (RandomLoot and InventorySetup: two lookups); only a
-- loot chest's kind (its graph, the costly part) is kept, in S.kinds (see walk_step). Before, every entity's answer was
-- kept by its id, and an id the game gave to a new entity (a chest where a monster had been) kept the old answer.
local function kind_of(world, id)
  if not get(world, "RandomLoot", id) then return false end
  if not get(world, "InventorySetup", id) then
    if S.spawner_n < 10 then  -- said, 10 at most
      S.spawner_n = S.spawner_n + 1
      local okp, x, y, z = pcall(world.position, world, id)
      local okg, g = pcall(print_.part, world, id, "AnimationGraphResourceComponent2", "animationGraph")
      emf.log(string.format("chests: a chest spawner, no inventory (not a chest yet): entity %s at %s, graph %s", tostring(id),
        okp and x and string.format("%.0f %.0f %.0f", x, y, z) or "?", tostring(okg and g)))
    end
    return false
  end
  local k = S.kinds[id]
  if k ~= nil then return k, true end
  k = false
  do
    local okg, g = pcall(print_.part, world, id, "AnimationGraphResourceComponent2", "animationGraph")
    g = okg and g or nil
    if g and GOLD[g] then k = "g"
    elseif g and BLUE[g] then k = "b"
    elseif S.unknown_n < 20 and not S.unknown_said[tostring(g)] then  -- a loot chest of another kind (wood, ...): once each
      S.unknown_said[tostring(g)] = true
      S.unknown_n = S.unknown_n + 1
      emf.log(string.format("chests: a loot chest of another kind (not gold or blue): entity %s, graph %s", tostring(id), tostring(g)))
    end
  end
  S.kinds[id] = k
  return k, true
end

local function key_of(x, y, z)
  return string.format("%d,%d,%d", math.floor(x + 0.5), math.floor(y + 0.5), math.floor(z + 0.5))
end

-- One step of the walk; at its end the chests found replace the last walk's.
-- (0.15.638, owner 2026-12-06 11:03 "a chest in the production server that doesn't show up on my chest finder":
-- G-Portal 10:39:12 "feature chests stopped in tick: chests.lua:160: the script ran longer than 250 ms") S.kinds kept
-- every entity ever looked at (a non-chest's false was never taken out), and the end of every walk went through all of
-- it: on production, where monsters, drops and shots come and go all the time, it grew until a walk's end took 140 ms
-- and then over 250 ms, ~100 min after the start, and the Lua host stopped the Chest Finder until a restart. Now each
-- walk keeps the kinds of the loot chests IT saw (w.kinds) and they replace the old ones at its end: never more than the
-- world's loot chests, and no loop over the old ones.
local function walk_step(world, now)
  if not S.walk then
    if now - S.walk_at < WALK_S then return false end
    local ok, ids = pcall(world.entities, world)
    if not (ok and type(ids) == "table") then return false end
    S.walk = { ids = ids, i = 1, found = {}, kinds = {} }
    S.walk_at = now
  end
  local w = S.walk
  local stop = math.min(#w.ids, w.i + WALK_BATCH - 1)
  for i = w.i, stop do
    local id = w.ids[i]
    local k, chest = kind_of(world, id)  -- chest: a loot chest of any kind (its kind kept for the next walk)
    if chest then w.kinds[id] = k end
    if k then
      local okp, x, y, z = pcall(world.position, world, id)
      if okp and x then
        local es = get(world, "InventoryEmptyState", id)
        w.found[id] = { key = key_of(x, y, z), x = x, y = y, z = z, k = k, o = field(es, "isEmpty") == true }
      end
    end
  end
  w.i = stop + 1
  if w.i <= #w.ids then return false end
  S.kinds = w.kinds  -- the kinds of the loot chests this walk saw (nothing else is kept)
  S.live = w.found
  S.walk = nil
  return true
end

-- Whether a gold or blue chest of the last walk stands at the place of `c`.
local function still_there(c)
  for _, l in pairs(S.live) do
    if (l.x - c.x) ^ 2 + (l.z - c.z) ^ 2 <= SAME_R * SAME_R and math.abs(l.y - c.y) <= 3 then return true end
  end
  return false
end

-- (0.15.626) The unopened chests of `list` near the player (within GONE_R) that the last GONE_WALKS walks did not find:
-- taken off.
local function drop_gone(acc, list, px, pz)
  local miss = S.missing[acc] or {}
  S.missing[acc] = miss
  for key, c in pairs(list) do
    if not c.o and (c.x - px) ^ 2 + (c.z - pz) ^ 2 <= GONE_R * GONE_R and not still_there(c) then
      miss[key] = (miss[key] or 0) + 1
      if miss[key] >= GONE_WALKS then
        list[key], miss[key], S.dirty = nil, nil, true
        emf.log(string.format("chests: the %s chest at %.0f %.0f %.0f is gone (destroyed?): off player %s's list",
          c.k == "b" and "blue" or "gold", c.x, c.y, c.z, acc))
      end
    else
      miss[key] = nil
    end
  end
end

-- Each player's list: the live chests near him go in; every live chest's opened state is brought up to date; a chest
-- near him that is gone comes off.
local function update_lists(world)
  load_known()
  local okp, ids = pcall(require("core.players").ids, world)
  for _, pid in ipairs(okp and ids or {}) do
    local oka, acc = pcall(world.account, world, pid)
    local ok2, px, py, pz = pcall(world.position, world, pid)
    if oka and acc and ok2 and px then
      acc = tostring(acc)
      local list = S.known[acc] or {}
      S.known[acc] = list
      for _, c in pairs(S.live) do
        local have = list[c.key]
        if have then
          -- (0.15.620, owner 10:10-10:11: a blue chest he had emptied before the 10:00 restart opened empty, its marker
          -- back to unopened) opened stays opened: the game forgets the chest's empty state at a restart
          -- (InventoryEmptyState.isEmpty false again) but not that its loot was taken
          if c.o and not have.o then have.o, S.dirty = true, true end
        elseif (c.x - px) ^ 2 + (c.z - pz) ^ 2 <= SEEN * SEEN then
          list[c.key] = { x = c.x, y = c.y, z = c.z, k = c.k, o = c.o }
          S.dirty = true
        end
      end
      drop_gone(acc, list, px, pz)
    end
  end
end

local function list_text(list)
  local lines = {}
  for _, c in pairs(list) do
    lines[#lines + 1] = string.format("%.1f %.1f %.1f %s %d", c.x, c.y, c.z, c.k, c.o and 1 or 0)
  end
  table.sort(lines)
  return table.concat(lines, "\n")
end

local function send(world, pid, acc, now)
  local text = list_text(S.known[acc] or {})
  if text == S.sent[acc] and now - (S.sent_at[acc] or -100) < RESEND_S then return end
  S.sent[acc], S.sent_at[acc] = text, now
  S.seq = S.seq + 1
  local parts, cur = {}, {}
  local size = 0
  for line in (text .. "\n"):gmatch("([^\n]*)\n") do
    if line ~= "" then
      if size + #line + 1 > PART_BYTES and #cur > 0 then parts[#parts + 1] = table.concat(cur, "\n") cur, size = {}, 0 end
      cur[#cur + 1] = line
      size = size + #line + 1
    end
  end
  parts[#parts + 1] = table.concat(cur, "\n")
  for i, p in ipairs(parts) do
    local msg = string.format("%d %d %d\n%s", S.seq, i, #parts, p)
    local me = kit and kit.is_host() and emf.local_player() or nil
    if pid == me then F._take(msg) else pcall(emf.net.send_to, world, pid, CHANNEL, msg) end
  end
end

function F.tick(world)
  local now = os.clock()
  if not walk_step(world, now) then return end
  update_lists(world)
  local okp, ids = pcall(require("core.players").ids, world)
  for _, pid in ipairs(okp and ids or {}) do
    local oka, acc = pcall(world.account, world, pid)
    if oka and acc then send(world, pid, tostring(acc), now) end
  end
  if S.dirty and now - S.saved_at > 30 then
    S.dirty, S.saved_at = false, now
    kit.store.save("chests", S.known)
  end
end

-- ---- a player's end ----

local C = { parts = {}, seq = nil, list = {}, marks = {}, upd_at = -10, written = nil }

local function write_dat()
  local lines = {}
  for _, c in ipairs(C.list) do
    lines[#lines + 1] = string.format("%.1f %.1f %.1f %s %d", c.x, c.y, c.z, c.k, c.o and 1 or 0)
  end
  local text = table.concat(lines, "\n") .. "\n"
  if text == C.written then return end
  local f = io.open(emf.dir .. "\\chests.dat", "w")
  if f then
    f:write(text)
    f:close()
    C.written = text
  end
end

-- A message from the server: "<seq> <part> <parts>" then lines; the list is taken once every part of a seq is in.
function F._take(msg)
  if kit and not kit.enabled(F) then return end
  local seq, part, parts, body = tostring(msg):match("^(%d+) (%d+) (%d+)\n?(.*)$")
  seq, part, parts = tonumber(seq), tonumber(part), tonumber(parts)
  if not (seq and part and parts) then return end
  if C.seq ~= seq then C.seq, C.parts = seq, {} end
  C.parts[part] = body or ""
  for i = 1, parts do if not C.parts[i] then return end end
  local list = {}
  for i = 1, parts do
    for x, y, z, k, o in C.parts[i]:gmatch("([%-%d%.]+) ([%-%d%.]+) ([%-%d%.]+) ([gb]) ([01])") do
      list[#list + 1] = { x = tonumber(x), y = tonumber(y), z = tonumber(z), k = k, o = o == "1" }
    end
  end
  C.list = list
  write_dat()
end

function F.setup(k)
  kit = k
  local ok = emf.net.channel(CHANNEL, { version = 1, to = "players", max = 16384, per_10s = 60,
    on_player = kit.guard(F, function(world, from, data) F._take(data) end, "the chest list") })
  if not ok then emf.log("chests: the channel " .. CHANNEL .. " was refused: no chest lists") end
end

local function take_off(key)
  pcall(emf.remove_marker, "ch" .. key)
  C.marks[key] = nil
end

function F.client_tick(world)
  local now = os.clock()
  if now - C.upd_at < 0.5 then return end
  C.upd_at = now
  local oko, on = pcall(emf.setting, "chests_overlay")
  local okr, range = pcall(emf.setting, "chests_range")
  range = math.max(25, math.min(500, okr and tonumber(range) or 150))
  local want = {}
  if not (oko and on == false) then
    local me = emf.local_player()
    local okp, px, py, pz = pcall(world.position, world, me)
    if okp and px then
      local near = {}
      for _, c in ipairs(C.list) do
        if not c.o then
          local d2 = (c.x - px) ^ 2 + (c.y - py) ^ 2 + (c.z - pz) ^ 2
          if d2 <= range * range then near[#near + 1] = { c = c, d2 = d2 } end
        end
      end
      table.sort(near, function(a, b) return a.d2 < b.d2 end)
      for i = 1, math.min(#near, MAX_MARKS) do
        local c = near[i].c
        want[key_of(c.x, c.y, c.z)] = c
      end
    end
  end
  for key in pairs(C.marks) do if not want[key] then take_off(key) end end
  for key, c in pairs(want) do
    local m = C.marks[key]
    if not m or m.range ~= range then
      local ok = pcall(emf.marker, "ch" .. key, { x = c.x, y = c.y + 1.2, z = c.z, shape = "chest",
        colour = c.k == "g" and 0xd6a028ff or 0x3470d6ff, distance = true, max_distance = range })
      if ok then C.marks[key] = { range = range } end
    end
  end
end

function F.switched_off()
  for key in pairs(C.marks) do take_off(key) end
  C.marks, C.list, C.seq, C.parts = {}, {}, nil, {}
  write_dat()  -- an empty chests.dat: none on the minimap either
end

F._state, F._server = C, S
return F
