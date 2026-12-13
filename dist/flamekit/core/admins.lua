-- core/admins.lua: who is a FlameKit admin, for every feature (HANDOFF rule 0b: features never call each other).
--
-- An admin is (unchanged since 0.15.422): one of EMF's own admins (the server's console; a player in a user group that
-- may kick and ban, i.e. who joined with the server's Admin password: from.admin), the host of a hosted game
-- (from.is_local), or an account on the admin list.
--
-- THE ADMIN LIST (0.15.690, owner 2026-12-13 12:53 "we also need to update the mod so I can configured who the admins
-- are on the server"; 13:00 "Chat commands + file"): admins.txt in the mod's folder on the server
-- (emf\mods\flamekit\admins.txt), one account per line, a name after a # for the reader:
--     0x485890b753e75ad1  # Midevil
-- Edited by hand (read again at most every 10 s) or with /flamekit.admin add|remove|list (features/admins_cmd.lua).
-- The first time, it is made from the companions' old list npc_admins.json (which is then renamed
-- npc_admins.json.moved_to_admins_txt: one list, not two), or with the owner's account alone.

local store = require("core.store")

local M = {}

M.OWNER_ACCOUNT = "0x485890b753e75ad1"  -- the server owner: the first admin of a new list
local list, read_at = nil, -1          -- { {account, name}, ... }

local function file() return emf.dir .. "\\admins.txt" end

-- An account as the game gives it: "0x" and 16 hex digits, lower case; nil if `a` is none.
function M.account(a)
  a = tostring(a or ""):lower()
  if a:match("^0x%x+$") and #a <= 18 then return a end
  return nil
end

local function write(l)
  local f, why = io.open(file(), "w")
  if not f then emf.log("admins: admins.txt was not written: " .. tostring(why)) return false end
  f:write("# FlameKit admins on this server: one account per line, a name after # (changed with /flamekit.admin).\n")
  for _, e in ipairs(l) do f:write(e.account .. (e.name and e.name ~= "" and ("  # " .. e.name) or "") .. "\n") end
  f:close()
  return true
end

local function parse(text)
  local l, seen = {}, {}
  text = text:gsub("^\239\187\191", "")  -- Notepad's byte order mark
  for line in (text .. "\n"):gmatch("([^\r\n]*)[\r\n]") do
    local acc, rest = line:match("^%s*(0[xX]%x+)%s*(.*)$")
    acc = M.account(acc)
    if acc and not seen[acc] then
      seen[acc] = true
      l[#l + 1] = { account = acc, name = rest:match("^#%s*(.-)%s*$") }
    end
  end
  return l
end

-- The list, read again at most every 10 s; made the first time (see the top).
local function load()
  local now = os.time()
  if list and now - read_at < 10 then return list end
  read_at = now
  local f = io.open(file(), "r")
  if f then
    list = parse(f:read("a") or "")
    f:close()
    return list
  end
  local old = store.load("npc_admins", nil)
  local l = {}
  if type(old) == "table" then
    for _, a in ipairs(old) do
      local acc = M.account(a)
      if acc then l[#l + 1] = { account = acc, name = acc == M.OWNER_ACCOUNT and "the server owner" or nil } end
    end
  end
  if #l == 0 then l[1] = { account = M.OWNER_ACCOUNT, name = "the server owner" } end
  if write(l) and type(old) == "table" then
    pcall(os.rename, emf.dir .. "\\npc_admins.json", emf.dir .. "\\npc_admins.json.moved_to_admins_txt")
    emf.log("admins: admins.txt made from npc_admins.json (" .. #l .. " accounts)")
  end
  list = l
  return list
end

-- Is this player (account; `from` as EMF's messages and commands give it, may be nil) a FlameKit admin?
function M.is(account, from)
  if type(from) == "table" and (from.admin == true or from.is_local == true) then return true end
  local acc = M.account(account)
  if not acc then return false end
  for _, e in ipairs(load()) do if e.account == acc then return true end end
  return false
end

-- The list: { {account, name}, ... } (a copy).
function M.list()
  local out = {}
  for _, e in ipairs(load()) do out[#out + 1] = { account = e.account, name = e.name } end
  return out
end

-- Adds an account (name: for the reader); false and why when it cannot.
function M.add(account, name)
  local acc = M.account(account)
  if not acc then return false, "not an account" end
  local l = load()
  for _, e in ipairs(l) do
    if e.account == acc then
      if name and name ~= "" then e.name = name write(l) end
      return true
    end
  end
  l[#l + 1] = { account = acc, name = name }
  return write(l), "admins.txt could not be written"
end

-- Removes an account; false and why when it cannot (the last admin stays: someone must be able to add others).
function M.remove(account)
  local acc = M.account(account)
  if not acc then return false, "not an account" end
  local l = load()
  for i, e in ipairs(l) do
    if e.account == acc then
      if #l == 1 then return false, "the last admin on the list stays" end
      table.remove(l, i)
      return write(l), "admins.txt could not be written"
    end
  end
  return false, "not on the list"
end

return M
