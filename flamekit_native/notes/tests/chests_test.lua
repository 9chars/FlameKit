-- (0.15.618) features/chests.lua: the server finds gold and blue chests near a player, keeps them, sends his list; his
-- game writes chests.dat and puts chest markers in the overlay for the unopened ones in range.
-- texlua flamekit_native/notes/tests/chests_test.lua   (from the repo's top folder)
package.path = "flamekit/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end
local dir = os.tmpname() .. "_d"
os.execute('mkdir "' .. dir .. '"')
local t = 0
os.clock = function() return t end
local graphs = { [20] = "05238882-e436-41cc-8706-772c9761b620", [21] = "fe4774fd-6135-4396-8580-1cf6bf13f6d6",
  [22] = "d7664e2d-aa7a-415d-ab89-5488e1f446b0", [23] = "05238882-e436-41cc-8706-772c9761b620" }
package.loaded["core.monster_print"] = { part = function(w, id) return graphs[id] end }
package.loaded["core.players"] = { ids = function() return { 1 } end }
local comps = {
  [20] = { RandomLoot = {}, InventorySetup = {}, InventoryEmptyState = { isEmpty = false } },  -- gold, 10 m
  [21] = { RandomLoot = {}, InventorySetup = {}, InventoryEmptyState = { isEmpty = true } },   -- blue, opened, 20 m
  [22] = { RandomLoot = {}, InventorySetup = {} },                                             -- wood: left out
  [23] = { RandomLoot = {}, InventorySetup = {}, InventoryEmptyState = { isEmpty = false } },  -- gold, 300 m: not near
  [24] = { Inventory = {} },                                                                   -- not a loot chest
  [25] = { RandomLoot = {} },  -- (0.15.619) a gold chest's spawner (*_trigger): no inventory, not a chest
}
graphs[25] = "05238882-e436-41cc-8706-772c9761b620"
local pos = { [25] = { 102, 50, 102 }, [1] = { 100, 50, 100 }, [20] = { 110, 50, 100 }, [21] = { 100, 50, 120 }, [22] = { 105, 50, 100 }, [23] = { 400, 50, 100 }, [24] = { 101, 50, 100 } }
local W = {
  entities = function() return { 1, 20, 21, 22, 23, 24, 25 } end,
  get = function(self, c, id) return comps[id] and comps[id][c] or nil end,
  position = function(self, id) local p = pos[id] if p then return p[1], p[2], p[3] end end,
  account = function(self, id) return id == 1 and "acc1" or nil end,
}
local store, sent, marks, logs, sets = {}, {}, {}, {}, { chests_overlay = true, chests_range = 150 }
emf = {
  dir = dir, log = function(s) logs[#logs + 1] = s end,
  setting = function(k) return sets[k] end,
  local_player = function() return 1 end,
  net = { channel = function() return true end, send_to = function(w, pid, ch, m) sent[#sent + 1] = m return true end },
  marker = function(n, s) marks[n] = s return true end, remove_marker = function(n) marks[n] = nil end,
}
local kit = { is_host = function() return false end, enabled = function() return true end, guard = function(f, fn) return fn end,
  store = { load = function(n, d) return store[n] or d end, save = function(n, v) store[n] = v return true end } }
local F = dofile("flamekit/features/chests.lua")
F.setup(kit)
F.tick(W)
check(#sent == 1, "one message to the player: " .. #sent)
local body = sent[1] or ""
check(body:find("^%d+ 1 1\n"), "the message's head: seq 1 of 1")
check(body:find("110.0 50.0 100.0 g 0", 1, true) ~= nil, "the gold chest 10 m away, not opened")
check(body:find("100.0 50.0 120.0 b 1", 1, true) ~= nil, "the blue chest 20 m away, opened")
check(not body:find(" 105.0 50.0 100.0", 1, true) and not body:find("400.0", 1, true), "no wood chest, none 300 m away")
check(not body:find("102.0 50.0 102.0", 1, true), "(0.15.619) no spawner without an inventory")
local said
for _, l in ipairs(logs) do if l:find("another kind") then said = l end end
check(said and said:find("d7664e2d"), "the wood chest's graph logged once")
-- the player's game
F._take(body)
local f = io.open(dir .. "\\chests.dat", "r")
local dat = f and f:read("a") or ""
if f then f:close() end
check(dat:find("110.0 50.0 100.0 g 0", 1, true) and dat:find("100.0 50.0 120.0 b 1", 1, true), "chests.dat written: " .. dat:gsub("\n", " | "))
t = 1
F.client_tick(W)
local n = 0
for name, s in pairs(marks) do n = n + 1 check(s.shape == "chest" and s.colour == 0xd6a028ff and s.max_distance == 150, "a gold chest marker: " .. name) end
check(n == 1, "one marker: the opened blue chest has none: " .. n)
-- it moves away; the list is kept; it comes back near the far one
pos[1] = { 400, 50, 110 }
t = 10
F.tick(W)
check(store.chests == nil, "not saved yet: at most every 30 s")
local list
t = 40
F.tick(W)
list = store.chests and store.chests.acc1
local count = 0
for _ in pairs(list or {}) do count = count + 1 end
check(count == 3, "saved: the two from before and the far gold one (3): " .. count)
-- opened in the world: the next walk updates it, wherever the player is
comps[20].InventoryEmptyState.isEmpty = true
t = 80
F.tick(W)
local last = sent[#sent]
check(last:find("110.0 50.0 100.0 g 1", 1, true) ~= nil, "the gold chest opened: sent as opened")
F._take(last)
-- (0.15.620) a restart: the game says "not empty" again; it stays opened
comps[20].InventoryEmptyState.isEmpty = false
t = 120
F.tick(W)
check(sent[#sent]:find("110.0 50.0 100.0 g 1", 1, true) ~= nil, "(0.15.620) not empty again after a restart: still opened")
t = 121
pos[1] = { 100, 50, 100 }
F.client_tick(W)
check(next(marks) == nil, "no markers now (both near ones opened; the far one is 300 m away)")
sets.chests_range = 400
t = 122
F.client_tick(W)
n = 0
for _ in pairs(marks) do n = n + 1 end
check(n == 1, "with a 400 m distance the far gold chest shows: " .. n)
sets.chests_overlay = false
t = 123
F.client_tick(W)
check(next(marks) == nil, "Chest icons in the world off: none")
-- (0.15.626, owner 12:26 "I destroyed a treasure chest before I could open it ... the chest marker still shows")
pos[1] = { 100, 50, 100 }
comps[26] = { RandomLoot = {}, InventorySetup = {}, InventoryEmptyState = { isEmpty = false } }  -- gold, unopened, 9 m
graphs[26] = "05238882-e436-41cc-8706-772c9761b620"
pos[26] = { 105, 50, 108 }
local all_ids = { 1, 20, 21, 22, 23, 24, 25, 26 }
local function ids_without(gone)
  return function()
    local out = {}
    for _, id in ipairs(all_ids) do if not gone[id] then out[#out + 1] = id end end
    return out
  end
end
W.entities = ids_without({})
t = 130
F.tick(W)
check(sent[#sent]:find("105.0 50.0 108.0 g 0", 1, true) ~= nil, "a new gold chest 9 m away: in the list")
W.entities = ids_without({ [26] = true, [20] = true })  -- both gone for one walk
t = 134
F.tick(W)
check(sent[#sent]:find("105.0 50.0 108.0 g 0", 1, true) ~= nil, "gone in one walk only: still in the list")
W.entities = ids_without({})  -- back (the game had not put it in yet)
t = 138
F.tick(W)
W.entities = ids_without({ [26] = true, [20] = true })
t = 142
F.tick(W)
check(sent[#sent]:find("105.0 50.0 108.0 g 0", 1, true) ~= nil, "back in between: the count starts again, still in the list")
t = 146
F.tick(W)
local gone_sent = sent[#sent]
check(not gone_sent:find("105.0 50.0 108.0", 1, true), "gone in two walks in a row, the player 9 m away: off the list")
check(gone_sent:find("110.0 50.0 100.0 g 1", 1, true) ~= nil, "the OPENED gold chest gone as long: kept (opened stays known)")
check(gone_sent:find("100.0 50.0 120.0 b 1", 1, true) ~= nil and gone_sent:find("400.0 50.0 100.0 g", 1, true) ~= nil,
  "the blue chest and the far gold chest (300 m away): kept")
local glog
for _, l in ipairs(logs) do if l:find("is gone") then glog = l end end
check(glog and glog:find("gold chest at 105 50 108", 1, true) and glog:find("acc1", 1, true), "logged: " .. tostring(glog))
F._take(gone_sent)
f = io.open(dir .. "\\chests.dat", "r")
dat = f and f:read("a") or ""
if f then f:close() end
check(not dat:find("105.0 50.0 108.0", 1, true), "chests.dat: the gone chest no longer on the minimap")
t = 180
F.tick(W)
local kept = 0
for _ in pairs(store.chests.acc1 or {}) do kept = kept + 1 end
check(kept == 3, "saved without it (3 left): " .. kept)
pos[1] = { 100, 50, 125 }  -- 18 m from where it stood: a chest missing there now is not looked at
W.entities = ids_without({ [26] = true })
comps[27] = { RandomLoot = {}, InventorySetup = {}, InventoryEmptyState = { isEmpty = false } }
graphs[27], pos[27] = "fe4774fd-6135-4396-8580-1cf6bf13f6d6", { 100, 50, 143 }  -- blue, 18 m from the player
all_ids[#all_ids + 1] = 27
W.entities = ids_without({ [26] = true })
t = 184
F.tick(W)
W.entities = ids_without({ [26] = true, [27] = true })
t = 188
F.tick(W)
t = 192
F.tick(W)
check(sent[#sent]:find("100.0 50.0 143.0 b 0", 1, true) ~= nil, "a chest missing 18 m away (beyond 15 m): kept")
W.entities = ids_without({})  -- a chest at the gone one's place again later: it goes in again when the player is near
pos[1] = { 100, 50, 100 }
t = 196
F.tick(W)
check(sent[#sent]:find("105.0 50.0 108.0 g 0", 1, true) ~= nil, "a chest there again later: in the list again")
F.switched_off()
f = io.open(dir .. "\\chests.dat", "r")
dat = f and f:read("a") or "x"
if f then f:close() end
check(dat == "\n", "switched off: chests.dat emptied")
-- (0.15.638) the kinds kept: only the last walk's loot chests (production's ever-growing table stopped the Chest Finder),
-- and an entity id the game gives to a new entity is looked at afresh (a chest where a monster had been)
do
  local S = F._server
  local n, other = 0, 0
  for id in pairs(S.kinds) do
    n = n + 1
    if not (comps[id] and comps[id].RandomLoot and comps[id].InventorySetup) then other = other + 1 end
  end
  check(n > 0 and other == 0, "only loot chests' kinds kept: " .. n .. " kept, " .. other .. " of them not a loot chest")
  for id = 1000, 1999 do comps[id] = { Health = {} } end  -- 1000 monsters come ...
  local many = { 1 }
  for id = 1000, 1999 do many[#many + 1] = id end
  W.entities = function() return many end
  S.walk, S.walk_at = nil, -1e9
  for _ = 1, 3 do F.tick(W) t = t + 10 end
  n = 0
  for _ in pairs(S.kinds) do n = n + 1 end
  check(n == 0, "1000 monsters walked: none of them kept: " .. n)
  comps[1500] = { RandomLoot = {}, InventorySetup = {}, InventoryEmptyState = { isEmpty = false } }  -- ... one id a gold chest now
  graphs[1500] = "05238882-e436-41cc-8706-772c9761b620"
  pos[1500] = { 103, 50, 103 }
  S.walk, S.walk_at = nil, -1e9
  for _ = 1, 3 do F.tick(W) t = t + 10 end
  check(S.kinds[1500] == "g" and S.live[1500] ~= nil, "an id that was a monster's and is a gold chest now: found")
end
print(fails == 0 and "ALL PASSED (chests)" or (fails .. " FAILED"))
