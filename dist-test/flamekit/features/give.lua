-- features/give.lua (0.15.653, owner 2026-12-10 12:20 "can you give me some Ministry Magic Block into my bag"): an
-- admin command that puts items straight into a player's bag. EMF's own console "put" is off on this game build ("put
-- refused": its inventory transaction pattern moved, HANDOFF 2026-12-02 PART 3); emf.put in FlameKit's Lua host is
-- FlameKit's own put, which works (through core/receive.lua, 0.15.657: the pickup on the player's screen).
--
--   /flamekit.give <item debug name> [n] [player entity]   (chat or console; admins only) puts n (default 1, at most
--     10000) of the item into the player's bag: in chat your own, from the server's console the player entity named
--     (the first player to join a local server is entity 1). What the bag cannot take is reported, not dropped.
--
-- Nothing else changes. Uses only core modules (HANDOFF rule 0b).

local admins = require("core.admins")
local receive = require("core.receive")  -- (0.15.657) the one way an item is given to a player

local F = { id = "give", title = "Give" }  -- no panel: not a tab
local kit

local MAX = 10000

-- One line back to whoever typed it (console or chat), and the server's log.
local function say(text)
  emf.log("give: " .. text)
  pcall(emf.reply, "flamekit.give: " .. text)
end

local function command(world, args)
  local who = emf.sender()
  local chat = type(who) == "table" and who.chat == true
  local account = chat and who.account or nil
  if not admins.is(account, who) then say("only FlameKit admins can use it.") return end
  local name = args[1]
  if not name or name == "" then say("usage: flamekit.give <item debug name> [n] [player entity]") return end
  local n = math.floor(tonumber(args[2]) or 1)
  if n < 1 or n > MAX then say(string.format("the count must be 1 to %d.", MAX)) return end
  local player = tonumber(args[3])
  if not player and chat then player = who.entity end
  if not player then
    local okl, me = pcall(emf.local_player)
    if okl and me and me ~= 0 then player = me end
  end
  if not player or player == 0 then say("which player? From the console: flamekit.give <item> <n> <player entity>.") return end
  local oki, id = pcall(emf.item, name)
  if not oki or not id then say("no item called " .. tostring(name) .. " on this server.") return end
  local okp, asked, why = pcall(receive.to_bag, world, player, id, n, nil, function(_, added)
    if added >= n then say(string.format("%d %s put into player %s's bag.", added, name, tostring(player)))
    else say(string.format("%d of %d %s put into player %s's bag; the bag took no more.", added, n, name, tostring(player))) end
  end)
  if not okp then say("the put was refused: " .. tostring(asked))
  elseif asked == false then say("the put was refused: " .. tostring(why)) end
end

-- Registers the command (chat and console).
function F.setup(k)
  kit = k
  pcall(emf.command, "give", "<item debug name> [n] [player entity]: puts n of the item into a player's bag (admins)",
    kit.guard(F, command, "the give command"), { players = true })
end

return F
