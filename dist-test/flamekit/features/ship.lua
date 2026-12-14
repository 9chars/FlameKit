-- features/ship.lua (0.15.713, owner 2026-12-13 21:04 "start with B first": flying ships built from FlameKit's cubes;
-- his picks 21:04: building while holding a ship tool item, left click places a cube where you look and right click
-- removes it (a see-through preview of the spot), and the first version has placing and removing on a deck, saving,
-- steering from a helm, and a picker for the block look and size).
--
-- STEP 1, a probe (log what the real game sends first): on the server, what a player's game tells of him each step:
--   /flamekit.ship probe   (admins, chat) for 60 s, every change of his PlayerInput.fromClient.digitalInput (the game's
--                          PlayerInputType bits by name: MainhandAction 0 = left click, Block 30 = right click, ...),
--                          .mask, the actionbar selection, the item in his hand (0.15.714: from the action bar's slot;
--                          713 read Equipment.equipmentImpacts: nothing), with his camera (fromClient.camera position, orientation) and his position.
-- Uses only core modules (rule 0b).

local admins = require("core.admins")

local F = { id = "ship", title = "Ship" }  -- no panel yet
local kit

-- keen::ecs::PlayerInputType (build 1313305, the game's enum)
local INPUT = { "MainhandAction", "MainhandAction_Tap", "MainhandAction_Hold", "MainhandAction_Release", "SecondaryBuildingAction",
  "ContextualAction", "ContextualAction_Tap", "ContextualAction_Hold", "AreaLoot", "SpecialAbility", "SpecialAbility_Tap",
  "SpecialAbility_Hold", "DropItem", "CancelAction", "QuickUse0", "QuickUse1", "QuickUse2", "QuickUse3", "QuickUse4", "QuickUse5",
  "QuickUse6", "QuickUse7", "QuickUse0_Release", "QuickUse1_Release", "QuickUse2_Release", "QuickUse3_Release", "QuickUse4_Release",
  "QuickUse5_Release", "QuickUse6_Release", "QuickUse7_Release", "Block", "Evade", "Jump", "HeadDive", "SwimStartDiving",
  "DiveAscend", "DiveDescend", "Glider", "Respawn", "BuildingModeFly", "BuildingModeFlyHorizonLock", "BuildingUndo",
  "BuildingBlueprintSnapping", "BuildingVoxelGridSnapping", "LockCombatTarget", "CombatTargetSelect1dLeft",
  "CombatTargetSelect1dRight", "CombatTargetSelect2dLeft", "CombatTargetSelect2dRight", "CombatTargetSelect2dUp",
  "CombatTargetSelect2dDown", "RangedCombatArm", "RangedCombatShoot", "RangedCombatShoot_Tap", "Sprint", "Walk", "Sneak" }
local PROBE_S = 60
local STEP_S = 1 / 60

local P = nil  -- the probe: { world, who, left (s), last (text) }

local function say(text)
  emf.log("ship: " .. text)
  pcall(emf.reply, "flamekit.ship: " .. text)
end

local function bits(v)
  local out = {}
  for k, name in ipairs(INPUT) do
    if v & (1 << (k - 1)) ~= 0 then out[#out + 1] = name end
  end
  return #out > 0 and table.concat(out, "+") or "-"
end

local function item_name(id)
  if not id or id == 0 then return nil end
  local ok, info = pcall(emf.item_info, id)
  return ok and type(info) == "table" and info.name or nil
end

-- What his game sends now: a key (what to compare) and the line's text.
local function read(world, who)
  local inp = world:get("PlayerInput", who)
  if not inp then return nil end
  local c = inp.fromClient
  local d = math.tointeger(c.digitalInput) or 0
  local items = {}
  local sel = "?"
  pcall(function() sel = tostring(c.actionbarSelectionAction.selectedIndex.index) end)
  -- (0.15.714; 713's Equipment read gave nothing) the item in hand: the action bar's slot `sel` (the player's
  -- SlotSelection.actionbarEntityIds: 8-slot inventories, core/bag.lua)
  local okh, held = pcall(function()
    local i = tonumber(sel)
    local bar = world:get("SlotSelection", who).actionbarEntityIds
    local inv = world:get("Inventory", bar[i // 8 + 1])
    local st = inv.slots[i % 8 + 1]
    return st.id
  end)
  if okh and held and held ~= 0 then items[#items + 1] = string.format("hand %x%s", held, item_name(held) and (" " .. item_name(held)) or "")
  elseif not okh then items[#items + 1] = "hand ? (" .. tostring(held) .. ")" end
  local key = string.format("%x|%s|%s|%s", d, tostring(c.mask), sel, table.concat(items, ","))
  local cam = "?"
  pcall(function()
    local p, o = c.camera.position, c.camera.orientation
    cam = string.format("camera %.2f %.2f %.2f, turned %.3f %.3f %.3f %.3f, distance %.2f", p.x, p.y, p.z, o.x, o.y, o.z, o.w, c.camera.distance)
  end)
  local x, y, z = world:position(who)
  local text = string.format("input %s; mask %s; actionbar %s; %s; %s; he at %.2f %.2f %.2f", bits(d), tostring(c.mask), sel,
    #items > 0 and table.concat(items, ", ") or "hand empty", cam, x or 0, y or 0, z or 0)
  return key, text
end

local function command(world, args)
  local who = emf.sender()
  local chat = type(who) == "table" and who.chat == true
  if not admins.is(chat and who.account or nil, who) then say("only FlameKit admins can use it.") return end
  if args[1] == "probe" then
    if not (chat and who.entity) then say("type it in the game's chat.") return end
    P = { world = world, who = who.entity, left = PROBE_S, n = 0 }
    say(string.format("logging what your game sends for %d s: switch items, click left and right, look around.", PROBE_S))
    return
  end
  say("probe: log what your game sends for 60 s (a test).")
end

function F.tick(world)
  if not P or P.world ~= world then return end
  P.left = P.left - STEP_S
  if P.left <= 0 then
    emf.log(string.format("ship: probe done (%d lines)", P.n))
    P = nil
    return
  end
  local ok, key, text = pcall(read, world, P.who)
  if not ok then
    if not P.err then P.err = true emf.log("ship: probe: " .. tostring(key)) end
    return
  end
  if key and key ~= P.last and P.n < 400 then
    P.last = key
    P.n = P.n + 1
    emf.log(string.format("ship: probe %.1f s: %s", PROBE_S - P.left, text))
  end
end

function F.setup(k)
  kit = k
  pcall(emf.command, "ship", "probe: log what your game sends for 60 s (admins; the start of flying ships)",
    kit.guard(F, command, "the ship command"), { players = true })
end

return F
