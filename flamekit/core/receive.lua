-- core/receive.lua (0.15.657): THE ONE WAY FlameKit gives a player an item, with the game's pickup on his screen.
--
-- (owner 2026-12-11 09:19 "when items go into my bag from chopping, can it also pop up the graphic display message come
-- up on the screen like other items do? any item that goes into one my bags (or companions bags) should display that
-- graphic pop up message"; 09:26 "anytime I receive an item regardless of whichever bag of mine it goes into or how I
-- get the item: I need to see this graphic message pop up ... please standardize and factor the code accordingly so
-- this doesn't keep happening")
--
-- RULE: every feature that hands a player an item uses this file. Nothing calls emf.put into a player itself, and
-- nothing stores an item for a player out of the game's sight (a companion's bag) without receive.stored. Not a
-- receive (emf.put as it is): a put into a chest, a body or a companion's chest, and a put back into the bag it was
-- taken out of a moment before (features/loot_filter/server.lua: the sweep's put-back; it never left the player).
--
-- The game shows its pickup (the item's picture, name and count on the right of the screen) for its PickupEvent (owner
-- 09:24, /flamekit.give: "yes it did pop up the message"). FlameKit's own put sends the game's PickupEvent only for a
-- plain put into a player in a host program that has it (core_items.cpp), and says so: emf.put's callback gets
-- fn(world, added, shown). For everything else this file sends the event itself, for the player, from entity 0 (as
-- the game's own loot straight into the bag from a pickaxe): exactly one pickup on screen for each item received.
--
--   receive.to_bag(world, player, item, count, opts, fn)  puts `count` x `item` into the player's bag (emf.put):
--        opts.level, opts.rarity: as emf.put's (nil: the game's own, a plain put); opts.own_line: the caller writes its
--        own Loot tab line for it (Auto Loot's report): the game's line for the pickup is left out (core/own_puts).
--        fn(world, added) once the game answered. Returns false and why when the put was refused at once (fn is not
--        called).
--   receive.stored(world, player, item, count, own_line)  the pickup on the player's screen for an item FlameKit
--        stored for him where the game does not see it (a companion's bag); true when it was sent.
--
-- EMF wants the events a mod sends named in its first run (a new one needs a server restart): PickupEvent is named
-- when this file is first loaded, in the first run (core/loot_route.lua and the features require it).
-- Shared core code (HANDOFF rule 0b): any feature may use it; it uses no feature.

local own_puts = require("core.own_puts")

local receive = {}

local can_send = false
do
  local ok, said = pcall(emf.emits, { "PickupEvent" }, "server")
  can_send = ok and said ~= false
  if not can_send then emf.log("receive: PickupEvent cannot be sent (" .. tostring(said) .. "): no pickup on screen for what FlameKit gives") end
end

local said_refused = false
-- Sends the game's PickupEvent: `count` x `item` picked up by `player` from entity 0.
local function show(player, item, count)
  if not can_send then return false end
  local ok, sent = pcall(emf.emit, "server", "PickupEvent",
    { hideInUi = false, itemCount = count, itemId = item, pickedUpByEntityId = player, pickedUpFromEntityId = 0 })
  if ok and sent ~= false then return true end
  if not said_refused then
    said_refused = true
    emf.log("receive: PickupEvent not sent (" .. tostring(sent) .. "): said once")
  end
  return false
end

-- Whole numbers, or nil when the player or item is none.
local function args(player, item, count)
  player, item, count = tonumber(player), tonumber(item), math.floor(tonumber(count) or 0)
  if not (player and item) or player == 0 or item == 0 or count <= 0 then return nil end
  return player, item, count
end

function receive.to_bag(world, player, item, count, opts, fn)
  opts = opts or {}
  local p, it, n = args(player, item, count)
  if not p then return false end
  -- the game's PickupEvent (or this file's) for it is FlameKit's own: the caller has its line
  if opts.own_line then own_puts.note(p, it, n) end
  local put_opts = nil
  if opts.level or opts.rarity then put_opts = { level = opts.level or 0, rarity = opts.rarity or 0 } end
  local ok, why = pcall(emf.put, world, p, it, n, function(w, added, shown)
    added = math.floor(tonumber(added) or 0)
    if added > 0 and not shown then show(p, it, added) end  -- the game did not show it: shown here (once)
    if opts.own_line and added < n then own_puts.claim(p, it, n - added) end  -- what did not go in: no pickup comes for it
    if fn then fn(w, added) end
  end, put_opts)
  if ok and why == false then ok, why = false, "refused" end
  if not ok and opts.own_line then own_puts.claim(p, it, n) end
  if not ok then return false, why end
  return true
end

function receive.stored(world, player, item, count, own_line)
  local p, it, n = args(player, item, count)
  if not p then return false end
  if own_line then own_puts.note(p, it, n) end
  local sent = show(p, it, n)
  if not sent and own_line then own_puts.claim(p, it, n) end
  return sent
end

return receive
