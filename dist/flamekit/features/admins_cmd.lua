-- features/admins_cmd.lua (0.15.690, owner 2026-12-13 12:53 "we also need to update the mod so I can configured who the
-- admins are on the server"; 13:00 "Chat commands + file"): the admin list (core/admins.lua: admins.txt) from chat or
-- the server's console. Admins only.
--
--   /flamekit.admin list                     the admin list (account and name), and the online players with theirs
--   /flamekit.admin add <player|account>      a player online by name (any case; the start of a name that only one
--                                             player's starts with) or an account (0x...)
--   /flamekit.admin remove <player|account>   the same; the last admin on the list stays
--
-- Uses only core modules (rule 0b).

local admins = require("core.admins")
local players = require("core.players")

local F = { id = "admins_cmd", title = "Admins" }  -- no panel
local kit

local function say(text)
  emf.log("admins: " .. text)
  pcall(emf.reply, "flamekit.admin: " .. text)
end

-- The online players: { {id, name, account} }.
local function online(world)
  local out = {}
  for _, id in ipairs(players.ids(world)) do
    local ok, acc = pcall(world.account, world, id)
    acc = ok and admins.account(acc) or nil
    if acc then out[#out + 1] = { id = id, name = players.name(world, id, "?"), account = acc } end
  end
  return out
end

-- Who `what` (a name or an account) is: account, name; or nil and why.
local function who_is(world, what)
  local acc = admins.account(what)
  if acc then
    for _, p in ipairs(online(world)) do if p.account == acc then return acc, p.name end end
    return acc, nil
  end
  local want = what:lower()
  local exact, starts = nil, {}
  for _, p in ipairs(online(world)) do
    local n = p.name:lower()
    if n == want then exact = p end
    if n:sub(1, #want) == want then starts[#starts + 1] = p end
  end
  if exact then return exact.account, exact.name end
  if #starts == 1 then return starts[1].account, starts[1].name end
  if #starts > 1 then
    local names = {}
    for _, p in ipairs(starts) do names[#names + 1] = p.name end
    return nil, "more than one player's name starts with that: " .. table.concat(names, ", ")
  end
  return nil, "no player online called " .. what .. " (an account works too: 0x...)"
end

local function command(world, args)
  local who = emf.sender()
  local chat = type(who) == "table" and who.chat == true
  if not admins.is(chat and who.account or nil, who) then say("only FlameKit admins can use it.") return end
  local what = args[1]
  local target = table.concat(args, " ", 2)
  if what == "list" or what == nil then
    local lines = {}
    for _, e in ipairs(admins.list()) do lines[#lines + 1] = e.account .. (e.name and (" " .. e.name) or "") end
    say("admins: " .. (#lines > 0 and table.concat(lines, "; ") or "none"))
    local on = {}
    for _, p in ipairs(online(world)) do on[#on + 1] = p.name .. " " .. p.account .. (admins.is(p.account) and " (admin)" or "") end
    if #on > 0 then say("online: " .. table.concat(on, "; ")) end
  elseif (what == "add" or what == "remove") and target ~= "" then
    local acc, name = who_is(world, target)
    if not acc then say(name) return end
    local label = (name or "") .. " " .. acc
    if what == "add" then
      local ok, why = admins.add(acc, name)
      say(ok and (label .. " is an admin now.") or ("not added: " .. tostring(why)))
    else
      local ok, why = admins.remove(acc)
      say(ok and (label .. " is no longer an admin.") or ("not removed: " .. tostring(why)))
    end
  else
    say("usage: flamekit.admin list | add <player|account> | remove <player|account>")
  end
end

function F.setup(k)
  kit = k
  players.setup(k)
  pcall(emf.command, "admin", "list | add <player|account> | remove <player|account>: FlameKit's admins on this server (admins)",
    kit.guard(F, command, "the admin command"), { players = true })
end

return F
