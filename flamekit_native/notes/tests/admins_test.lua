-- core/admins.lua + features/admins_cmd.lua (0.15.690): the admin list admins.txt (made from npc_admins.json the first
-- time, which is then renamed; or the owner alone), read again after a hand edit; EMF's admins and the host count;
-- /flamekit.admin list / add / remove by player name (any case, a unique start) or account; only admins may use it;
-- the last admin stays.
-- texlua flamekit_native/notes/tests/admins_test.lua flamekit
local mod = arg[1] or "flamekit"
package.path = mod .. "/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end

local dir = os.tmpname() os.remove(dir)
os.execute('mkdir -p "' .. dir .. '"')
local real_open = io.open
io.open = function(p, m) return real_open((p:gsub("\\", "/")), m) end
local real_rename = os.rename
os.rename = function(a, b) return real_rename((a:gsub("\\", "/")), (b:gsub("\\", "/"))) end
local function read(name) local f = real_open(dir .. "/" .. name, "r") if not f then return nil end local t = f:read("a") f:close() return t end
local function write(name, t) local f = real_open(dir .. "/" .. name, "w") f:write(t) f:close() end
local clock = 1000
os.time = function() return clock end

local logs, replies, sender, cmd = {}, {}, nil, nil
emf = {
  dir = dir,
  log = function(t) logs[#logs + 1] = t end,
  reply = function(t) replies[#replies + 1] = t end,
  sender = function() return sender end,
  command = function(name, help, fn) cmd = fn end,
  json = {
    decode = function(t) local out = {} for a in t:gmatch('"(0x%x+)"') do out[#out + 1] = a end return out end,
    encode = function(v) return "[]" end,
  },
}
package.loaded["core.players"] = {
  setup = function() end,
  ids = function() return { 1, 2, 3 } end,
  name = function(_, id) return ({ "Midevil", "Bob", "Bobby" })[id] end,
}
local W = { account = function(_, id) return ({ "0x485890b753e75ad1", "0x00000000000000b0", "0x00000000000000bb" })[id] end }

-- the first time: from npc_admins.json
write("npc_admins.json", '["0x485890b753e75ad1","0x1111111111111111"]')
local admins = require("core.admins")
check(admins.is("0x1111111111111111") and admins.is("0x485890B753E75AD1"), "made from npc_admins.json (any case)")
local txt = read("admins.txt") or ""
check(txt:find("0x485890b753e75ad1  # the server owner", 1, true) and txt:find("0x1111111111111111\n", 1, true), "admins.txt written: " .. txt:gsub("\n", " | "))
check(read("npc_admins.json") == nil and read("npc_admins.json.moved_to_admins_txt") ~= nil, "npc_admins.json renamed: one list")
check(not admins.is("0x2222222222222222"), "an account not on the list: no")
check(admins.is(nil, { admin = true }) and admins.is(nil, { is_local = true }), "EMF's admins and the host: yes")

-- a hand edit is read again after 10 s
write("admins.txt", "# mine\n0x485890b753e75ad1 # me\n  0x3333333333333333\nnot an account\n")
check(not admins.is("0x3333333333333333"), "within 10 s: the old list")
clock = clock + 11
check(admins.is("0x3333333333333333") and not admins.is("0x1111111111111111"), "after 10 s: the hand-edited list")

-- the command
local F = dofile(mod .. "/features/admins_cmd.lua")
F.setup({ guard = function(_, fn) return fn end })
check(cmd ~= nil, "the command is registered")
sender = { chat = true, account = "0x00000000000000b0", entity = 2 }
cmd(W, { "add", "Bob" })
check(replies[#replies]:find("only FlameKit admins", 1, true) and not admins.is("0x00000000000000b0"), "not an admin: refused")
sender = { chat = true, account = "0x485890b753e75ad1", entity = 1 }
cmd(W, { "add", "bob" })
check(replies[#replies]:find("Bob 0x00000000000000b0 is an admin now", 1, true) and admins.is("0x00000000000000b0"), "add by name, any case (exact beats a longer name)")
check((read("admins.txt") or ""):find("0x00000000000000b0  # Bob", 1, true), "written with his name")
cmd(W, { "add", "Bo" })
check(replies[#replies]:find("more than one player", 1, true), "a start two names share: refused, both named")
cmd(W, { "add", "Bobb" })
check(admins.is("0x00000000000000bb"), "a start only one name has")
cmd(W, { "add", "Nobody" })
check(replies[#replies]:find("no player online called Nobody", 1, true), "no such player")
cmd(W, { "add", "0x4444444444444444" })
check(admins.is("0x4444444444444444"), "add by account (not online)")
cmd(W, { "list" })
check(replies[#replies - 1]:find("0x00000000000000b0 Bob", 1, true) and replies[#replies]:find("Midevil 0x485890b753e75ad1 (admin)", 1, true), "list: the list and who is online")
cmd(W, { "remove", "Bob" })
check(replies[#replies]:find("no longer an admin", 1, true) and not admins.is("0x00000000000000b0"), "remove by name")
for _, a in ipairs({ "0x3333333333333333", "0x00000000000000bb", "0x4444444444444444" }) do cmd(W, { "remove", a }) end
cmd(W, { "remove", "Midevil" })
check(replies[#replies]:find("the last admin on the list stays", 1, true) and admins.is("0x485890b753e75ad1"), "the last admin stays")

-- a new server: no file, no old list: the owner alone
local dir2 = os.tmpname() os.remove(dir2)
os.execute('mkdir -p "' .. dir2 .. '"')
emf.dir = dir2
clock = clock + 11
check(admins.is("0x485890b753e75ad1") and not admins.is("0x00000000000000b0"), "a new server: the owner alone")
local f2 = real_open(dir2 .. "/admins.txt", "r")
check(f2 ~= nil, "a new server: admins.txt made")
if f2 then f2:close() end

print(fails == 0 and "ALL PASSED" or (fails .. " FAILED"))
os.exit(fails == 0 and 0 or 1)
