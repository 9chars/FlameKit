-- core/ground_loot.lua: puts items on the ground as loose loot, with the quality and level they should have.
--
-- How (tested on the local server, 2026-11-15): the game's generic pickup template spawned with a PickupItem
-- {itemId, level, rarity, pickupAmount}. A player who picks it up gets exactly that item: a sword given rarity 4 and
-- level 10 came out legendary, level 10 (the same sword given rarity 0: common). EMF's emf.give cannot do this (it
-- only knows the item type: the game's defaults). What a loose item cannot carry: a gem socketed into a weapon, and
-- anything else beyond type, level, quality and amount. The game still caps a gear piece's level by its tier.
-- Shared core code (HANDOFF rule 0b): any feature may use it; it uses no feature.

local ground = {}

-- the generic pickup template (EMF docs, re_inventory_api.md; this text form is the one emf.spawn takes)
ground.PICKUP = "a56d2777-daf1-4164-90d4-b7b12749c723"
ground.MAX_AMOUNT = 65535  -- PickupItem.pickupAmount is a u16
-- (0.15.149, owner: a legendary helmet floated in the air) a pickup does not fall: it stays where it is spawned, so it is
-- made just above the given height (a body's position is at its feet), not 1 m above it as before
ground.LIFT = 0.25
-- (0.15.150, owner: "put a sparkle particle effect on them") the game's pickup with an effect of its own (template
-- list from the game's files); untested which effect it shows. A caller picks it with `template`; the default stays plain.
-- 0.15.150 Base_LootPickup_VFX (1b22afc5-...) showed only "a very bright orb" (owner); 0.15.151 tries the one with a model
ground.PICKUP_VFX = "c799a6d4-88ef-4bdf-ba38-9faf23592b6e"  -- Base_LootPickup_Model_VFX

local RARITY = { common = 0, uncommon = 1, rare = 2, epic = 3, legendary = 4 }
local odd_rarity = {}  -- rarity bytes outside 0-4 already logged (ground.pickup_of)

-- Drops `count` of `item` (an id or a debug name) at x, y, z, `spread` m to a random side (default 2), with
-- `level` (0: the game's default) and `rarity` (0-4 or a name; default 0). Returns the number of pickups made.
-- `template` (optional): another pickup template (ground.PICKUP_VFX); if the game refuses it, the plain one is used.
-- (0.15.389) the pickups FlameKit made (entity -> os.time()), kept 5 minutes: features/chop_loot.lua leaves them alone
local own = {}
-- Whether loose item `id` was put down by FlameKit in the last 5 minutes.
function ground.is_own(id)
  local t = own[id]
  if t and os.time() - t > 300 then own[id] = nil t = nil end
  return t ~= nil
end
-- Forgets FlameKit's own loose items older than 5 minutes.
function ground.forget_old()
  local now = os.time()
  for id, t in pairs(own) do if now - t > 300 then own[id] = nil end end
end

-- (2026-12-02, game build 1313305; owner 18:23 "I dont think I saw any loot go to the ground") the game moved a pickup's
-- item: PickupItem (the template's) now names it by reference (item: an ItemReference), and the entity's own item is
-- DynamicRuntimePickupItem.data {itemId, level, rarity, pickupAmount} (keen::ecs::PickupItemData; the game's programs
-- loot_pickup_item, loot_pickup_in_range, area_loot read it there). Before 1313305: PickupItem {itemId, level, rarity,
-- pickupAmount}. Which one this game has is decided once from its types.
local said = 0
ground.old_layout = false  -- set when this game has no DynamicRuntimePickupItem (a build before 1313305)
-- The spawn components for a pickup of `n` x `item` (level, rarity), in this game's layout.
function ground.parts(item, level, rarity, n)
  if ground.old_layout then
    return { PickupItem = { itemId = item, level = level, rarity = rarity, pickupAmount = n } }
  end
  return { DynamicRuntimePickupItem = { data = { itemId = item, level = level, rarity = rarity, pickupAmount = n } } }
end
-- What loose item `id` holds: item id, amount, level, rarity (nil when it is not a pickup).
function ground.pickup_of(world, id)
  local ok, d = pcall(world.get, world, "DynamicRuntimePickupItem", id)
  local p = ok and d and d.data
  if p and (tonumber(p.itemId) or 0) == 0 then p = nil end
  if not p then  -- (18:34 live: chopped wood was not taken) the template's own item (a drop the game made from its template)
    local okt, td = pcall(world.template, world, "RuntimePickupItem", id)
    p = okt and td and td.data or nil
    if p and (tonumber(p.itemId) or 0) == 0 then p = nil end
  end
  if not p then  -- an older game: PickupItem holds the item itself
    local okp, q = pcall(world.get, world, "PickupItem", id)
    if okp and q and pcall(function() return q.itemId end) then p = q end
  end
  if not p then return nil end
  -- (0.15.644) the rarity byte only as the game defines it (0-4, core/items.lua items.rarity): a drop holding another
  -- value (34 on G-Portal) has no quality of its own, so Common; each odd value is logged once (item, value)
  local raw = tonumber(p.rarity) or 0
  local rarity = require("core.items").rarity(raw)
  if not rarity then
    rarity = 0
    if not odd_rarity[raw] then
      odd_rarity[raw] = true
      emf.log(string.format("ground loot: loose item %s (item %s) has rarity byte %s, not 0-4: taken as Common",
        tostring(id), tostring(p.itemId), tostring(raw)))
    end
  end
  return tonumber(p.itemId), tonumber(p.pickupAmount), tonumber(p.level) or 0, rarity
end

-- Puts `count` of `item` (id or name) on the ground around x, y, z with the given level and rarity, spread over `spread` m; how many were put down.
function ground.drop(world, item, count, x, y, z, level, rarity, spread, template)
  if type(item) == "string" then
    local ok, id = pcall(emf.item, item)
    item = ok and id or nil
  end
  if not item or not x then return 0 end
  count = math.floor(tonumber(count) or 1)
  rarity = RARITY[rarity] or tonumber(rarity) or 0
  spread = spread or 2
  local made, last = 0, nil
  while count > 0 do
    local n = math.min(count, ground.MAX_AMOUNT)
    local ang = math.random() * 2 * math.pi
    local d = spread * (0.6 + 0.4 * math.random())
    local px, py, pz = x + math.cos(ang) * d, y + ground.LIFT, z + math.sin(ang) * d
    local parts = ground.parts(item, math.floor(tonumber(level) or 0), rarity, n)
    local ok, id = false, nil
    if template and template ~= ground.PICKUP then ok, id = pcall(emf.spawn, world, template, px, py, pz, parts) end
    if not ok or not id or id == 0 then ok, id = pcall(emf.spawn, world, ground.PICKUP, px, py, pz, parts) end
    if not ok and not ground.old_layout and tostring(id):find("DynamicRuntimePickupItem", 1, true) then
      ground.old_layout = true  -- an older game: PickupItem {itemId, ...}
      emf.log("ground loot: this game has no DynamicRuntimePickupItem: pickups are made the old way (PickupItem.itemId)")
      parts = ground.parts(item, math.floor(tonumber(level) or 0), rarity, n)
      ok, id = pcall(emf.spawn, world, ground.PICKUP, px, py, pz, parts)
    end
    if ok and id and id ~= 0 then
      made, last = made + 1, id
      own[id] = os.time()
      if said < 4 then  -- (12-02) the first few: what the pickup really holds, read back
        said = said + 1
        local it, am = ground.pickup_of(world, id)
        emf.log(string.format("ground loot: pickup %s spawned for item %s x%d: it holds item %s x%s (%s)", tostring(id), tostring(item), n,
          tostring(it), tostring(am), it == item and am == n and "as asked" or "NOT as asked"))
      end
    else
      if said < 4 then said = said + 1 emf.log("ground loot: the pickup was refused: " .. tostring(id)) end
      break
    end
    count = count - n
  end
  return made, last  -- (0.15.152) also the last pickup's entity id, for a caller that marks it
end

-- (0.15.152-0.15.157) the game's grave flame (VFX_SubEntity_Player_LootCorpse_Tombstone_Flame) was put on dropped
-- items: removed in 0.15.158 (owner: too strong). (0.15.171, owner: "I wish we could find the right sparkle ... that would
-- really help find the item on the ground") the game's fireflies made for loot pickups, on a dropped item's spot until
-- it is picked up (or MARK_S), at most MARK_MAX at once. Not saved: after a FlameKit reload a mark is not tracked.
-- (0.15.172, owner: "the same sparkle effect that appears on a body when it dies") the game's glowing loot spot's base
-- template (a loot container with no model: EMF re_content.md 4.1), as a mark only; untested. core/loot_spots.lua never
-- takes these marks for a monster's loot (ground.is_mark). 0.15.171 had the fireflies (Lootpickup_Scatter_VFX_Bait_T1_
-- Fire_Fly_Above, c2091afd-...).
-- (0.15.173, owner: that is "the loot pile one", not the sparkle) no mark for now: the sparkle on a dead body is an
-- effect component the game adds to the body (transform_to_loot), being read first (features/loot_drop.lua)
-- (0.15.175, owner picked it) glowing specks, a separate effect on the item's spot as the flame was
-- (0.15.181, owner picked it from the flamekit.fx preview: "probably the only one out of all of those that might work")
-- 0.15.177's fireflies (Lootpickup_Scatter_VFX_Bait_T1_Fire_Fly_Above) did not show; 0.15.175: the glowing specks
ground.MARK_FX = "eb3633fc-6b5b-4cfa-b133-60b2c87ed66e"  -- VFX_Altar_FlameEssence
ground.MARK_S = 600
ground.MARK_MAX = 300
local marks, marks_n = {}, 0  -- effect id -> { item = pickup id, at = os.time(), x, y, z = where the mark was put }
-- (0.15.197, owner: "sometimes this loot moves and slides around ... I would like the sparkle to move along with it")
-- an item that moved this far from its mark gets a new mark where it is now (the old one is removed)
ground.FOLLOW_M = 0.6

-- (0.15.174, owner: the sparkle on a dead body; experiment) that sparkle is put on by the player's game itself
-- (client_transformed_to_loot) when the server sends TransformedToLootEvent {entityId, useVfxDefaultParameters} for the
-- body. The same event for a dropped item, in case the game sparkles it too. Untested; EMF lets a script send it only
-- when it named it at the server start (ground.emits in a feature's setup), so it needs one server restart.
ground.SPARKLE = false  -- (0.15.175) off: no sparkle seen on a dropped item (owner, 0.15.174)
local sparkle_ok = nil  -- nil: not asked yet; false: the event cannot be sent
-- Declares to EMF that FlameKit sends TransformedToLootEvent (the loot sparkle); without it no sparkle is shown.
function ground.emits()
  local ok, said = pcall(emf.emits, { "TransformedToLootEvent" }, "server")
  sparkle_ok = ok and said ~= false
  if not sparkle_ok then emf.log("ground loot: TransformedToLootEvent cannot be sent (" .. tostring(said) .. "): no sparkle on dropped items") end
end
-- Gives loose item `pickup` the game's loot sparkle; true when it was sent.
function ground.sparkle(world, pickup)
  if not ground.SPARKLE or not sparkle_ok or not pickup then return false end
  local ok, done = pcall(emf.emit, "server", "TransformedToLootEvent", { entityId = pickup, useVfxDefaultParameters = true })
  return ok and done ~= false
end

-- Puts a marker effect (MARK_FX) on loose item `pickup` (debug); says what happened.
function ground.mark(world, pickup)
  if not ground.MARK_FX then return "off" end
  if marks_n >= ground.MARK_MAX then return "too many" end
  local ok, x, y, z = pcall(world.position, world, pickup)
  if not ok or not x then return "item not found" end
  local oks, id = pcall(emf.spawn, world, ground.MARK_FX, x, y, z)
  if not oks or not id or id == 0 then return "refused (" .. tostring(id) .. ")" end
  marks[id], marks_n = { item = pickup, at = os.time(), x = x, y = y, z = z }, marks_n + 1
  return "placed"
end

-- True for one of these marks (so nothing takes a mark for a monster's loot spot).
function ground.is_mark(id) return marks[id] ~= nil end

-- Removes the marks of items that were picked up, and moves a mark with its item when the item slid away (0.15.197:
-- a new mark at the item's spot, the old one removed). Call now and then from a feature's server tick.
function ground.fx_tick(world)
  if marks_n == 0 then return end
  local now = os.time()
  local moved = {}
  for id, m in pairs(marks) do
    local ok, x, y, z = pcall(world.position, world, m.item)
    if not ok or not x or now - m.at >= ground.MARK_S then
      marks[id], marks_n = nil, marks_n - 1
      pcall(emf.destroy, world, id)
    elseif m.x and y and z then
      local dx, dy, dz = x - m.x, y - m.y, z - m.z
      if dx * dx + dy * dy + dz * dz >= ground.FOLLOW_M * ground.FOLLOW_M then moved[#moved + 1] = { id, m, x, y, z } end
    end
  end
  for _, mv in ipairs(moved) do  -- (after the walk: the table is not changed while pairs() goes through it)
    local old, m, x, y, z = mv[1], mv[2], mv[3], mv[4], mv[5]
    local oks, id = pcall(emf.spawn, world, ground.MARK_FX, x, y, z)
    if oks and id and id ~= 0 then
      marks[old] = nil
      pcall(emf.destroy, world, old)
      marks[id] = { item = m.item, at = m.at, x = x, y = y, z = z }
    end  -- refused: the old mark stays, and it is tried again next time
  end
end

return ground
