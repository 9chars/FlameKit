-- features/loot_filter/server.lua: the half that changes inventories.
--
-- It runs wherever the world is hosted: your own game (single-player, friends joined) or a dedicated server. It keeps
-- one junk list per player account and removes that player's junk when they loot it or ask for a dump.
--
-- A player's list comes from their own game (a "sync" message from client.lua) or from the chat command, and is kept
-- with the world (emf.save_player_data), so it is there again when they join, before their game has said hello.
--
-- How a removal runs: the player's bag is read, every junk stack is queued, and a few stacks per step are taken out
-- with emf.take from exactly their slot (the game's own inventory transaction; a stack that moved meanwhile is
-- skipped). A taken stack that is not handed on is gone; "drop" puts it on the ground at the player's feet as a loose
-- pickup (core/ground_loot.lua, the same drop Auto Loot uses: it keeps the stack's level and quality).
-- (2026-12-03, game build 1313305; owner: "one of the items in my bag is flickering. It's Sulfer") "drop" used EMF's
-- emf.give, which still builds a pickup the old way (PickupItem.itemId); this game moved a pickup's item to
-- DynamicRuntimePickupItem (core/ground_loot.lua), so every emf.give was refused. Each refused stack went back into the
-- bag, its PickupEvent started the next sweep 3 steps later, and the same stacks went out and back in about 12 times a
-- second (the tile flickered). Now: the drop is ground_loot's, and a stack that still cannot be dropped stays in the bag
-- and is left out of the sweeps for STUCK_STEPS (the player is told once), so a refusal can never loop. The loop also
-- flooded the Loot tab (owner 12:00: "the loot window no longer outputs the message that loot was collected": some 3400
-- "Sulfur x2" lines pushed the real ones out); a put-back is FlameKit's own put now (core/own_puts.lua): no line.
--
-- Dropping: a loose pickup is what mining and harvesting leave, and with the game's auto loot on the game collects it
-- again within a tenth of a second (seen in game). A mod cannot switch that off, but the server knows each player's
-- auto loot setting (PlayerInput.fromClientSettings.flags, bit 12: checked in game), so the player's own game is told
-- and warns them (client.lua).

local S = {}

local kit, items, bag

local PER_STEP = 4       -- stacks taken per player and server step
local SETTLE_STEPS = 3   -- steps between a pickup and the removal (the stack has to be in the bag first)
S.MAX_ITEMS = 400        -- names on one player's list (a player's saved text may be 16 KiB)
local AUTO_LOOT_BIT = 12  -- ClientPlayerSettings.flags: auto collect loose loot
local STUCK_STEPS = 60 * 60 * 10  -- a junk kind that could not be dropped is left in the bag this long (10 minutes)
local DROP_SPREAD = 1.5   -- m around the player's feet
local ground = require("core.ground_loot")
local own_puts = require("core.own_puts")

local players = {}       -- account -> the player's state (below)
local by_entity = {}     -- player entity -> account, in this session
local own_drops = {}     -- pickup entity -> {item, left}: what this mod dropped is not junk when picked up again
local now = 0            -- server steps
local session = nil

S.to_local = nil         -- set by init.lua: function(world, msg) for the player whose game hosts the world
S.CHANNEL = "lf"

-- The options a player has before his game sent any.
local function default_opts()
  return { auto = true, action = "drop", keep_hotbar = true, show_all = false }
end

-- A new player state: his list, options, entity, the queue of stacks to remove and the counts.
local function new_state(account)
  return { account = account, junk = {}, ids = nil, opts = default_opts(), entity = 0,
           queue = {}, inflight = 0, inflight_since = 0, sweep_at = nil, again = false, tally = {}, auto_loot = nil,
           stuck = {} }  -- stuck: item id -> step until which it is not swept (it could not be dropped)
end

-- ---- a player's state ----

-- A junk list from a message, checked: names only, at most 96 characters each, no doubles, at most MAX_ITEMS.
local function clean_names(list)
  local junk, n = {}, 0
  if type(list) == "table" then
    for _, name in ipairs(list) do
      if type(name) == "string" and name ~= "" and #name <= 96 and not junk[name] and n < S.MAX_ITEMS then
        -- (a kept kind on the list stays on it: it is only removed while the player's show_all is on: removable)
        junk[name] = true
        n = n + 1
      end
    end
  end
  return junk
end

-- Options from a message, checked (anything else keeps its default).
local function clean_opts(o)
  local opts = default_opts()
  if type(o) == "table" then
    if type(o.auto) == "boolean" then opts.auto = o.auto end
    if o.action == "drop" or o.action == "delete" then opts.action = o.action end
    if type(o.keep_hotbar) == "boolean" then opts.keep_hotbar = o.keep_hotbar end
    if type(o.show_all) == "boolean" then opts.show_all = o.show_all end  -- the player's lf_show_all
  end
  return opts
end

-- A player's junk list, sorted.
function S.names(st)
  local names = {}
  for name in pairs(st.junk) do names[#names + 1] = name end
  table.sort(names)
  return names
end

-- The state of the player with this account, read from the world's saved data the first time. nil while the world's
-- data has not come yet (right after a load).
local function state(account)
  if not account then return nil end
  local st = players[account]
  if st then return st end
  local ok, text = pcall(emf.player_data, account)
  if not ok or text == nil then return nil end
  st = new_state(account)
  if text ~= "" then
    local data = emf.json.decode(text)
    if type(data) == "table" then
      st.junk = clean_names(data.items)
      st.opts = clean_opts(data.opts)
    end
  end
  players[account] = st
  return st
end

-- Saves a player's list and options with the world (emf.save_player_data).
local function save(st)
  local text = emf.json.encode({ items = S.names(st), opts = st.opts })
  local ok, saved = pcall(emf.save_player_data, st.account, text)
  if not ok or not saved then emf.log("the junk list of player " .. tostring(st.entity) .. " was not saved with the world") end  -- never the account in a log
end

-- The account of player entity `entity` (kept once known).
local function account_of(world, entity)
  if not entity or entity == 0 then return nil end
  local account = by_entity[entity]
  if account then return account end
  local ok, a = pcall(world.account, world, entity)
  if ok and a then
    by_entity[entity] = a
    return a
  end
  return nil
end

-- Needs a world (item lookups): call inside callbacks.
local function resolve(st)
  if st.ids then return end
  st.ids = {}
  for name in pairs(st.junk) do
    local id = items.id(name)
    if id then st.ids[id] = name end
  end
end

-- ---- telling the player ----

-- "Junk discarded: Twigs x30, Plant Fibre x7" (msg: {action, total, items = {{id, count}, ...}}, at most 3 kinds).
function S.summary(msg)
  local parts, named = {}, 0
  for _, pair in ipairs(msg.items or {}) do
    parts[#parts + 1] = items.name(pair[1]) .. " x" .. pair[2]
    named = named + pair[2]
  end
  local text = (msg.action == "drop" and "Junk dropped: " or "Junk discarded: ") .. table.concat(parts, ", ")
  if msg.total > named then text = text .. " and " .. (msg.total - named) .. " more" end
  return text
end

-- A message for the player's own game (client.lua): straight to it when it is this game, over EMF's mod messages
-- when it is a joined game with FlameKit, and as a chat line when the player has no FlameKit (`text` then).
local function send(world, st, msg, text)
  local player = st.entity
  if S.to_local and player ~= 0 and player == emf.local_player() then
    S.to_local(world, msg)
    return
  end
  if player == 0 then return end
  local ok, sent = pcall(emf.net.send_to, world, player, S.CHANNEL, emf.json.encode(msg))
  if ok and sent then return end
  if text then pcall(emf.tell, world, player, text, { system = true }) end
end

-- Tells the player's own game whether their auto loot is on (a player without FlameKit gets a chat line when it is on
-- and their junk is to be dropped).
local function tell_auto_loot(world, st)
  if st.auto_loot == nil then return end
  local text = nil
  if st.auto_loot and st.opts.action == "drop" then
    text = "FlameKit: dropped junk is coming back into your bag. Turn OFF \"Auto-Collect Scattered Loot\" in the game settings."
  end
  send(world, st, { op = "autoloot", on = st.auto_loot }, text)
end

-- The player's auto loot setting, as their game sent it to the server (PlayerInput is on the server only): read when
-- their list comes and once a second after; their game is told when it changed.
local function check_auto_loot(world, st)
  if st.entity == 0 then return end
  local ok, input = pcall(world.get, world, "PlayerInput", st.entity)
  local flags = ok and input and input.fromClientSettings and input.fromClientSettings.flags
  if not flags then return end
  local on = (flags >> AUTO_LOOT_BIT) & 1 == 1
  if on ~= st.auto_loot then
    st.auto_loot = on
    emf.log("auto loot of player " .. tostring(st.entity) .. ": " .. (on and "on" or "off"))
    tell_auto_loot(world, st)
  end
end

-- Lists that came before their player was in the world (connected, entity 0: measured 2026-11-13, about 15 s after
-- EMF's link is up): kept by account and taken the moment EMF says the player joined (0.15.57).
local early = {}  -- account -> the latest "sync" message

-- ---- removing ----

-- Whether a bag stack is junk by this player's list (gear and kept kinds only while he shows all items).
local function removable(st, stack)
  if not st.ids[stack.item] then return false end
  -- (0.15.189, owner) the action bar is wiped too, whatever an older game sends as keep_hotbar
  -- a piece with its own level and perks, and the kept kinds (weapons, armour, rings, tools, summoning items, trophies),
  -- are junk only while the player has switched on Show all bag items
  if not st.opts.show_all and (stack.gear or items.is_keeper(st.ids[stack.item])) then return false end
  return true
end

-- Queues every junk stack of the player's bag. Returns how many stacks, or nil while an earlier removal still runs.
local function sweep(world, st)
  if st.inflight > 0 or #st.queue > 0 then
    st.again = true
    return nil
  end
  resolve(st)
  for _, stack in ipairs(bag.stacks(world, st.entity)) do
    local until_step = st.stuck[stack.item]
    if until_step and now >= until_step then st.stuck[stack.item] = nil until_step = nil end
    if not until_step and removable(st, stack) then st.queue[#st.queue + 1] = stack end
  end
  return #st.queue
end

-- A sweep is done: tells the player what was dropped or deleted, and sweeps again soon when more came in meanwhile.
local function finish(world, st)
  local total, list = 0, {}
  for id, count in pairs(st.tally) do
    total = total + count
    if #list < 3 then list[#list + 1] = { id, count } end
  end
  st.tally = {}
  if total > 0 then
    local msg = { op = "done", action = st.opts.action, total = total, items = list }
    send(world, st, msg, S.summary(msg))
  end
  if st.again then
    st.again = false
    st.sweep_at = now + SETTLE_STEPS
  end
end

-- EMF took a junk stack out of the bag: dropped on the ground (marked as the list's own) or deleted, and counted.
local function on_taken(world, st, stack, taken, action, run)
  if run ~= session then return end  -- an answer from the world before this one
  st.inflight = math.max(0, st.inflight - 1)
  if taken and taken > 0 then
    if action == "drop" then
      local okp, x, y, z = pcall(world.position, world, st.entity)
      local made, pickup = 0, nil
      if okp and x then
        made, pickup = ground.drop(world, stack.item, taken, x, y, z, stack.level or 0, stack.rarity or 0, DROP_SPREAD)
      end
      if made > 0 and pickup then
        own_drops[pickup] = { item = stack.item, left = taken }
      else
        -- it could not be dropped: back into the bag (nothing is lost), with its level and quality, and this kind is
        -- left out of the sweeps for a while: the put-back is a pickup too, and must not start the next sweep's same drop
        own_puts.note(st.entity, stack.item, taken)  -- never left the bag for the player: no Loot tab line for it
        -- (0.15.657) not a receive (core/receive.lua's rule): no pickup on screen for what never left the bag
        emf.put(world, st.entity, stack.item, taken, nil, { level = stack.level or 0, rarity = stack.rarity or 0 })
        st.stuck[stack.item] = now + STUCK_STEPS
        emf.log(string.format("junk list (server): player %s: %s x%d could not be dropped (%s): back in the bag, left alone for %d s",
          tostring(st.entity), items.name(stack.item), taken, okp and x and "the ground refused it" or "no position",
          STUCK_STEPS // 60))
        local text = "Auto Junk List: " .. items.name(stack.item) .. " could not be dropped. It stays in your bag."
        send(world, st, { op = "info", text = text }, text)
        taken = 0
      end
    end
    if taken > 0 then st.tally[stack.item] = (st.tally[stack.item] or 0) + taken end
  end
  if st.inflight == 0 and #st.queue == 0 then finish(world, st) end
end

-- Takes up to PER_STEP queued junk stacks out of the player's bag this step (emf.take).
local function pump(world, st)
  if #st.queue == 0 then return end
  local action, run = st.opts.action, session
  for _ = 1, PER_STEP do
    local stack = table.remove(st.queue, 1)
    if not stack then break end
    local asked = emf.take(world, stack.owner or st.entity, stack.item, stack.count, function(w, taken)
      on_taken(w, st, stack, taken, action, run)
    end, { slot = stack.slot, exact = true })
    if asked then
      if st.inflight == 0 then st.inflight_since = now end
      st.inflight = st.inflight + 1
    end
  end
  if st.inflight == 0 and #st.queue == 0 then finish(world, st) end
end

-- Remove the junk in the player's bag now. Returns a line when there is nothing to do.
local function dump(world, st)
  local n = sweep(world, st)
  if n == nil then return "The Auto Junk List is still busy with the last removal." end
  if n == 0 then return "No junk in your bag." end
  return nil
end

-- ---- what comes in ----

-- A message from a player's game. `from` = {player = entity, account = text}: who it is comes from the server's own
-- records, never from the message, so a player can only ever change their own list and their own bag. True when taken.
function S.handle(world, from, msg)
  if type(msg) ~= "table" or not from then return false end
  if (not from.player or from.player == 0) and type(from.account) == "string" and msg.op == "sync" then
    early[from.account] = msg  -- connected, not in the world yet: taken when they join
    return false
  end
  if not from.player or from.player == 0 then return false end
  local st = state(from.account)
  if not st then return false end  -- the world's saved data has not come yet: the sender tries again
  st.entity = from.player
  by_entity[from.player] = from.account
  kit.debug("debug", "junk list (server): %s from player entity %s", tostring(msg.op), tostring(from.player))
  if msg.op == "sync" then
    st.junk = clean_names(msg.items)
    st.opts = clean_opts(msg.opts)
    st.ids = nil
    save(st)
    send(world, st, { op = "synced" })  -- (0.15.57) the player's game stops resending once it has this
    st.auto_loot = nil
    check_auto_loot(world, st)  -- read now, not at the next second: a game that just said hello learns it at once
    tell_auto_loot(world, st)
  elseif msg.op == "dump" then
    local why = dump(world, st)
    if why then send(world, st, { op = "info", text = why }, why) end
  end
  return true
end

-- The game's PickupEvent, once per pickup by anyone.
function S.on_pickup(world, e)
  if e.itemCount == 0 then return end
  local mine = own_drops[e.pickedUpFromEntityId]
  if mine and mine.item == e.itemId then  -- something this mod dropped is back in a bag: left alone (no loop)
    mine.left = mine.left - e.itemCount
    if mine.left <= 0 then own_drops[e.pickedUpFromEntityId] = nil end
    return
  end
  local st = state(account_of(world, e.pickedUpByEntityId))
  if not st or not st.opts.auto or next(st.junk) == nil then return end
  st.entity = e.pickedUpByEntityId
  resolve(st)
  if st.ids[e.itemId] then st.sweep_at = now + SETTLE_STEPS end
end

-- Every server step: forgets everything in a new world session; per player the due sweep, the Auto Loot check (every 60 steps) and the queue.
function S.tick(world)
  local s = emf.session()
  if s ~= session then  -- another world: entity ids and saved lists of the old one mean nothing
    session = s
    players, by_entity, own_drops = {}, {}, {}
  end
  now = now + 1
  for _, st in pairs(players) do
    if st.inflight > 0 and now - st.inflight_since > 600 then st.inflight = 0 end  -- an answer that never came (10 s)
    if st.sweep_at and now >= st.sweep_at then
      st.sweep_at = nil
      sweep(world, st)
    end
    if now % 60 == 0 then check_auto_loot(world, st) end
    pump(world, st)
  end
end

-- The chat and console command: /flamekit.junk add <item> ... It acts on whoever typed it, so players without FlameKit
-- in their own game can use the filter on a server that has it.
local function command(world, args)
  local who = emf.sender()
  local player, account
  if who and who.chat then
    player, account = who.entity, who.account
  else
    player = emf.local_player()
    account = account_of(world, player)
  end
  local st = player and player ~= 0 and state(account) or nil
  if not st then
    emf.reply("The Auto Junk List does not know which player you are (try again in a moment).")
    return
  end
  st.entity = player
  by_entity[player] = account

  local verb = (args[1] or "list"):lower()
  local text = table.concat(args, " ", 2)
  local changed = false
  if verb == "list" then
    local names = S.names(st)
    emf.reply(#names .. " item(s) on your junk list")
    for i, name in ipairs(names) do
      if i > 8 then
        emf.reply("... and " .. (#names - 8) .. " more")
        break
      end
      emf.reply("  " .. items.name(name) .. "  [" .. name .. "]")
    end
  elseif verb == "add" then
    local _, name = items.find(text)
    if not name then
      emf.reply("no item named \"" .. text .. "\": `items <part of the name>` lists names")
    elseif items.is_keeper(name) and not st.opts.show_all then
      emf.reply(items.name(name) .. " cannot be junk: weapons, armour, rings, tools and summoning items are always kept")
    elseif #S.names(st) >= S.MAX_ITEMS then
      emf.reply("your junk list is full (" .. S.MAX_ITEMS .. " items)")
    else
      st.junk[name] = true
      changed = true
      emf.reply(items.name(name) .. " is junk now")
    end
  elseif verb == "remove" then
    local _, name = items.find(text)
    if not name and st.junk[text] then name = text end
    if name and st.junk[name] then
      st.junk[name] = nil
      changed = true
      emf.reply(items.name(name) .. " is kept again")
    else
      emf.reply("\"" .. text .. "\" is not on your junk list")
    end
  elseif verb == "dump" then
    emf.reply(dump(world, st) or "removing the junk in your bag")
  elseif verb == "clear" then
    if (args[2] or "") ~= "yes" then
      emf.reply("this empties your whole junk list: type `junk clear yes` to do it")
    else
      st.junk = {}
      changed = true
      emf.reply("your junk list is empty")
    end
  else
    emf.reply("junk add <item> | junk remove <item> | junk list | junk dump | junk clear yes")
  end
  if changed then
    st.ids = nil
    save(st)
    send(world, st, { op = "list", items = S.names(st) })  -- the player's own game keeps its copy in step
  end
end

-- Answers Auto Loot's junk question (core/loot_route.lua), listens for pickups and registers the junk command.
function S.setup(k, F)
  kit, items, bag = k, k.items, k.bag
  -- (0.15.376, owner 2026-11-21 09:35 "The loot MUST be evaluated by the auto junk list first") Auto Loot asks here,
  -- through core/loot_route.lua, what this player's list does with an item: "drop", "delete" or nil (keep). The same
  -- rule as a pickup: the list on, the item on it, gear and kept kinds only while the player shows all items.
  require("core.loot_route").set_junk(function(world, account, item, gear)
    if not kit.enabled(F) then return nil end  -- (kit.guard drops the answer: checked here)
    local st = state(account)
    if not st or not st.opts.auto or next(st.junk) == nil then return nil end
    resolve(st)
    if removable(st, { item = item, gear = gear and true or false }) then return st.opts.action end
    return nil
  end)
  require("core.game_events").on("PickupEvent", kit.guard(F, S.on_pickup, "PickupEvent"))  -- (0.15.380) shared with the Loot tab
  emf.on_world_data(function() end)  -- asks EMF for this world's saved data: the players' lists are kept beside it
  emf.on_player_left(kit.guard(F, function(world, p)
    players[p.account] = nil  -- the list stays saved with the world; what was running for them stops
    by_entity[p.player] = nil
    early[p.account] = nil
  end, "a player leaving"))
  emf.on_player_joined(kit.guard(F, function(world, p)
    local msg = p and p.account and early[p.account]
    if not msg then return end
    early[p.account] = nil
    S.handle(world, { player = p.player, account = p.account }, msg)  -- their list came before they were in the world
  end, "a player joining"))
  emf.command("junk", "<add|remove|list|dump|clear> <item>: your Auto Junk List",
    kit.guard(F, command, "the junk command"), { players = true })
end

return S
