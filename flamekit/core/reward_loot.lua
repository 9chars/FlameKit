-- core/reward_loot.lua: SPAWN NODES' OWN REWARD LOOT. (0.15.547, owner 2026-11-24 09:41 "add in the "reward loot" system like we build for the test
-- monsters and this should be configurable by group as well", 09:45 "make it configurable. so I can do reward loot
-- (exactly like how test monsters work), normal monster loot, and/or no loot ... if the player chooses no loot, it drops
-- nothing"): the same rule as the test monsters' Reward loot (written from features/experimental.lua drop_test_loot,
-- 0.15.142-0.15.186), as Spawn Nodes' own code. KEEP THEM SEPARATE (owner 2026-11-24 11:06 "the monster test loot reward
-- system should not be connected to or depend on the reward system for the spawn nodes system ... "test monsters" is
-- experimental and the spawn nodes is an actual game feature so their functionality must remain separate ... there could
-- be new stuff tested in the "test monsters" code that could impact the "spawn nodes" feature and we cannot have that"):
-- Experimental's test monsters do not use this file and this file uses nothing of Experimental. Do not merge them; a
-- change tried on the test monsters goes into experimental.lua only. Both use the plain core helpers (core/item_db,
-- core/loot_chest, core/bag).
--
--   reward.give(world, x, y, z, killer, level, boss)  a kill's reward, as the test monsters': 10 or 15 runes and 5 or 10
--        legendary runes (twice for a boss) into the killer's bag (player entity; what the bag does not take, and all of
--        them when no killer is known, into the loot chest), and one legendary item (cosmetic, weapon, armor, ring or
--        gem; gear at `level`) into a loot chest that comes up on the ground at x, y, z (core/loot_chest.lua).
--        (owner 2026-11-24 10:47 "for reward loot: everything should end up in the chest except the runes? regular
--        monster loot should never end up in these chests ever. ONLY the special high level reward items".) The game's
--        own loot never goes into these chests: clear_game_loot throws it away. Returns one line for the log.
--   reward.clear_game_loot(world, id, x, z, y)  the monster's own game loot goes: what is in its body is taken out and
--        thrown away 2, 3 and 5 s after the death (the game puts it in 1.5-3 s after), a separate loot pile the game
--        leaves where it died (core/loot_spots.lua) is removed 2 s after, and (0.15.547, found 10:08 cross-checking
--        features/loose_loot.lua) what it throws loose on the ground (a Shroud Fog Nest drone's Archaic Essence) within
--        DROP_R m and DROP_TICKS of the death is removed the moment the game makes it (core/loot_news.lua, the DLL's
--        news; never FlameKit's own loose items or loot marks: core/ground_loot.lua is_own, is_mark). An item a player
--        drops by hand on that spot in those 10 s goes too (owner 11:06: "if a player dumps some shit to the ground who
--        cares?").
--   reward.tick(world)  every server step (does its work once per world step, whoever calls it).

local M = {}
local item_db = require("core.item_db")
local loot_chest = require("core.loot_chest")
local receive = require("core.receive")    -- (0.15.657) the runes into the bag: the one way an item is given to a player
local bag = require("core.bag")
local spots = require("core.loot_spots")
local news = require("core.loot_news")      -- (0.15.547) loose drops, the moment the game makes them
local ground = require("core.ground_loot")  -- (0.15.547) FlameKit's own loot marks: never removed

M.DLC_CHANCE = 3     -- (2026-12-02) one of the paid packs' other items with one kill in 3 (owner 21:55 "you can make it more common": was 8)
M.WINTER_CHANCE = 4  -- (2026-12-02) a Christmas decoration with one kill in 4 in the season (see M.give)
M.KINDS = { "cosmetic", "weapon", "armor", "ring", "gem" }  -- (0.15.162, owner: "we want cosmetics too")
local PICK_TRIES = 5
local not_legendary = {}  -- debug names that came out of the chest below legendary (0.15.168)
local steps, last_tick = 0, nil
local clears, piles = {}, {}  -- { id, at } bodies to empty; { id, x, z, at } loot piles to remove
local deaths, hooked = {}, false  -- (0.15.547) { id, x, y, z, from, till } (world ticks): loose drops to remove
local DROP_R, DROP_UP, DROP_TICKS = 6, 4, 60 * 10

-- (0.15.547) a new loose item (the DLL's news): removed when it lies within DROP_R m of a death that wants its game loot gone
local function on_pickup(world, pid, x, y, z, tick)
  if not (x and z) or #deaths == 0 then return end
  for _, d in ipairs(deaths) do
    if (not tick or (tick >= d.from and tick <= d.till)) and (x - d.x) ^ 2 + (z - d.z) ^ 2 <= DROP_R * DROP_R
       and (not y or not d.y or math.abs(y - d.y) <= DROP_UP) then
      -- never FlameKit's own: its loot marks, nor loose items it put down itself (Auto Loot "Ground", a junk drop: ground.drop)
      if ground.is_mark(pid) or ground.is_own(pid) then return end
      local ok = pcall(emf.destroy, world, pid)
      emf.log(string.format("reward loot: monster %s: a loose drop (%s) removed%s", tostring(d.id), tostring(pid), ok and "" or " (FAILED)"))
      return
    end
  end
end

-- Puts legendary item `name` into the loot chest at x, y, z; one that comes out below legendary is noted, taken back and
-- another one tried (PICK_TRIES times at most). (0.15.168, owner: "it also dropped uncommon gems and rings")
local checks = {}  -- (2026-12-02 22:35) { at, chest, name, iid, level, tries, key, x, y, z, again }: rarity checks waiting
local function give_legendary(world, key, x, y, z, name, level, tries)
  loot_chest.put(world, key, x, y, z, name, 1, level, "legendary", function(added, chest)
    if not added or added < 1 or not chest then return end
    -- (2026-12-02 22:35, owner 22:30 "theres no weapons or armor or gems.. its not dropping right") the item's rarity
    -- (ItemState.itemRarityUi) is the game's UI copy, filled by its own program a step or more after the item came in:
    -- read at once it was 0 for EVERY item (285 "came out rarity 0" in 2 minutes), so every weapon, armour piece, ring
    -- and gem was taken back and noted as never legendary. It is read 1 s later now, and a 0 again 2 s after that.
    local okn, iid = pcall(emf.item, name)
    checks[#checks + 1] = { at = steps + 60, chest = chest, name = name, iid = okn and iid or nil, level = level, tries = tries,
      key = key, x = x, y = y, z = z }
  end)
end
local checks_said = 0
local function check_rarity(world, c)
  if not c.iid then return end
  for _, st in ipairs(bag.entity_stacks(world, c.chest)) do
    if st.item == c.iid and checks_said < 12 then  -- (22:35) the first ones, to see the rarity the game shows
      checks_said = checks_said + 1
      emf.log(string.format("reward loot: rarity check: %s in chest %s: rarity %s level %s (%s)", c.name, tostring(c.chest),
        tostring(st.rarity), tostring(st.level), c.again and "3 s after" or "1 s after"))
    end
    if st.item == c.iid and st.rarity ~= nil and st.rarity < 4 then
      if not c.again and st.rarity == 0 then  -- (the UI copy may not be filled yet) once more, 2 s later
        c.again, c.at = true, steps + 120
        checks[#checks + 1] = c
        return
      end
      not_legendary[c.name] = true
      emf.log(string.format("reward loot: %s came out rarity %s, not legendary: taken back, another one picked", c.name, tostring(st.rarity)))
      pcall(emf.take, world, st.owner, st.item, 1, function() end, { slot = st.slot, exact = true })
      if c.tries > 1 then
        local nxt
        for _ = 1, 20 do
          local k = M.KINDS[math.random(#M.KINDS)]
          nxt = k == "cosmetic" and item_db.pick_cosmetic() or item_db.pick(k, c.level)
          if nxt and not not_legendary[nxt] then break end
        end
        if nxt then give_legendary(world, c.key, c.x, c.y, c.z, nxt, c.level, c.tries - 1) end
      end
      return
    end
  end
end

function M.give(world, x, y, z, killer, level, boss)
  if not x then return "no position" end
  local twice = boss and 2 or 1
  level = math.max(1, math.floor(tonumber(level) or 1))
  local runes, lrunes = (math.random(2) == 1 and 10 or 15) * twice, (math.random(2) == 1 and 5 or 10) * twice
  local key = killer or "nobody"
  -- the runes into the killer's bag; what does not fit (or all of them, no killer known) into the chest
  local function to_bag(item, n)
    local iid = item
    if type(iid) == "string" then local okn, v = pcall(emf.item, iid) iid = okn and v or nil end
    if not killer or not iid then loot_chest.put(world, key, x, y, z, item, n, 0, 0) return end
    local okp, asked = pcall(receive.to_bag, world, killer, iid, n, nil, function(w, added)
      if added < n then loot_chest.put(w, key, x, y, z, iid, n - added, 0, 0) end  -- the bag is full: the rest in the chest
    end)
    if not okp or asked == false then loot_chest.put(world, key, x, y, z, iid, n, 0, 0) end
  end
  to_bag(item_db.RUNE, runes)
  to_bag(item_db.LEGENDARY_RUNE, lrunes)
  local kind, name
  for _ = 1, 20 do
    kind = M.KINDS[math.random(#M.KINDS)]
    name = kind == "cosmetic" and item_db.pick_cosmetic() or item_db.pick(kind, level)
    if name and not not_legendary[name] then break end
  end
  if name then give_legendary(world, key, x, y, z, name, level, PICK_TRIES) end
  -- (owner 2026-12-02 21:51 "you tell me": the Christmas decorations) from December 1 to January 6, one kill in
  -- WINTER_CHANCE also puts one Christmas decoration into the chest, besides the legendary item (decorations have no
  -- rarity: they are not the legendary pick); a boss always gives one
  local extra = ""
  local d = os.date("*t")
  if (d.month == 12 or (d.month == 1 and d.day <= 6)) and #item_db.WINTER_DECOR > 0 and (boss or math.random(M.WINTER_CHANCE) == 1) then
    local deco = item_db.WINTER_DECOR[math.random(#item_db.WINTER_DECOR)]
    loot_chest.put(world, key, x, y, z, deco, 1, 0, 0)
    extra = ", Christmas decoration " .. deco .. " to the chest"
  end
  -- (owner 2026-12-02 21:53 "all paid DLC items could be reward loot") all year, one kill in DLC_CHANCE (a boss:
  -- always) also puts one of the paid packs' other items into the chest (item_db.DLC_EXTRA; the packs' cosmetics are in the
  -- legendary pick already)
  if #item_db.DLC_EXTRA > 0 and (boss or math.random(M.DLC_CHANCE) == 1) then  -- (21:55) a boss always
    local e = item_db.DLC_EXTRA[math.random(#item_db.DLC_EXTRA)]
    loot_chest.put(world, key, x, y, z, e[1], e[2], 0, 0)
    extra = extra .. ", DLC item " .. e[1] .. (e[2] > 1 and (" x" .. e[2]) or "") .. " to the chest"
  end
  return string.format("%d runes and %d legendary runes to %s, %s %s level %d legendary to the chest%s", runes, lrunes,
    killer and ("player entity " .. tostring(killer) .. "'s bag") or "the chest (no killer known)", tostring(kind), tostring(name), level, extra)
end

function M.clear_game_loot(world, id, x, z, y)
  for _, t in ipairs({ 120, 180, 300 }) do clears[#clears + 1] = { id = id, at = steps + t } end
  if x and z then
    piles[#piles + 1] = { id = id, x = x, z = z, at = steps + 120 }
    local okt, now = pcall(world.tick, world)
    now = okt and tonumber(now) or nil
    if now then
      if not hooked then news.on_pickup(on_pickup) hooked = true end
      deaths[#deaths + 1] = { id = id, x = x, y = y, z = z, from = now - 30, till = now + DROP_TICKS }
    end
  end
end

-- Whether anything is waiting (a caller may skip the tick).
function M.busy() return #clears > 0 or #piles > 0 or #deaths > 0 or #checks > 0 end

function M.tick(world)
  local okt, t = pcall(world.tick, world)
  if okt and t ~= nil then
    if t == last_tick then return end  -- already done this world step (more than one feature may call it)
    last_tick = t
  end
  steps = steps + 1
  if #checks > 0 then  -- (22:35) the rarity checks that are due
    local due, keep = {}, {}
    for _, c in ipairs(checks) do if c.at <= steps then due[#due + 1] = c else keep[#keep + 1] = c end end
    checks = keep
    for _, c in ipairs(due) do pcall(check_rarity, world, c) end
  end
  pcall(loot_chest.tick, world, bag)  -- (once per world step: see core/loot_chest.lua) waiting puts, empty chests go
  if #clears > 0 then
    local keep = {}
    for _, d in ipairs(clears) do
      if d.at > steps then keep[#keep + 1] = d
      else
        for _, st in ipairs(bag.entity_stacks(world, d.id)) do
          pcall(emf.take, world, st.owner, st.item, st.count, function() end, { slot = st.slot, exact = true })
        end
      end
    end
    clears = keep
  end
  if #piles > 0 then
    local keep = {}
    for _, p in ipairs(piles) do
      if p.at > steps then keep[#keep + 1] = p
      else
        spots.find(p.id, p.x, p.z, nil, function(w, ids)
          for _, cid in ipairs(ids) do pcall(emf.destroy, w, cid) end
          if #ids > 0 then emf.log(string.format("reward loot: monster %s: its game loot pile removed (%d)", tostring(p.id), #ids)) end
        end)
      end
    end
    piles = keep
  end
  pcall(spots.tick, world)  -- answers the questions asked above (at the next step); nothing to do when none waits
  if #deaths > 0 then  -- (0.15.547) the loose drops: the news read while a death waits; old deaths forgotten
    pcall(news.tick, world, true)
    local okn, now = pcall(world.tick, world)
    now = okn and tonumber(now) or nil
    if now then
      local keep = {}
      for _, d in ipairs(deaths) do if d.till >= now then keep[#keep + 1] = d end end
      deaths = keep
    end
  end
end

return M
