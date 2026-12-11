-- features/give.lua (/flamekit.give): from the console with a player entity, from chat into the sender's own bag,
-- admins only, a short bag reported, unknown items and bad counts refused.
-- texlua flamekit_native/notes/tests/give_test.lua flamekit
local mod = arg[1] or "flamekit"
package.path = mod .. "/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end

local cmd, sender, replies, puts, room = nil, nil, {}, {}, 1e9
package.loaded["core.admins"] = { is = function(account, from)
  return (type(from) == "table" and from.admin == true) or account == "admin1" end }
emf = {
  command = function(name, help, fn) if name == "give" then cmd = fn end end,
  sender = function() return sender end,
  local_player = function() return nil end,
  item = function(name) if name == "Block_T5_Ministry_Magic_FK" then return 0x7c38c212 end return nil end,
  put = function(w, who, item, n, fn) local added = math.min(n, room) puts[#puts + 1] = { who = who, item = item, n = n } fn(w, added) end,
  log = function() end,
  reply = function(t) replies[#replies + 1] = t end,
  emits = function() return true end,  -- (0.15.657) core/receive.lua names PickupEvent
  emit = function() return true end,
}
local F = require("features.give")
F.setup({ guard = function(_, fn) return fn end })
check(cmd ~= nil, "the command is registered")
local W = {}
local function run(s, args) sender, replies, puts = s, {}, {} cmd(W, args) return replies[#replies] or "" end

local r = run({ admin = true }, { "Block_T5_Ministry_Magic_FK", "500", "1" })
check(#puts == 1 and puts[1].who == 1 and puts[1].n == 500 and puts[1].item == 0x7c38c212, "console: 500 into player 1's bag")
check(r:find("500 Block_T5_Ministry_Magic_FK put into player 1's bag", 1, true) ~= nil, "console: told: " .. r)
r = run({ chat = true, entity = 7, account = "admin1" }, { "Block_T5_Ministry_Magic_FK", "20" })
check(#puts == 1 and puts[1].who == 7 and puts[1].n == 20, "chat: an admin's own bag")
r = run({ chat = true, entity = 8, account = "someone" }, { "Block_T5_Ministry_Magic_FK", "20" })
check(#puts == 0 and r:find("only FlameKit admins", 1, true), "chat: not an admin: refused")
r = run({ admin = true }, { "Block_T5_Ministry_Magic_FK", "5" })
check(#puts == 0 and r:find("which player", 1, true), "console without a player: asks which")
r = run({ admin = true }, { "Nothing_Here", "5", "1" })
check(#puts == 0 and r:find("no item called", 1, true), "an unknown item: refused")
r = run({ admin = true }, { "Block_T5_Ministry_Magic_FK", "0", "1" })
check(#puts == 0 and r:find("the count must be", 1, true), "count 0: refused")
r = run({ admin = true }, { "Block_T5_Ministry_Magic_FK", "20000", "1" })
check(#puts == 0 and r:find("the count must be", 1, true), "count over 10000: refused")
room = 300
r = run({ admin = true }, { "Block_T5_Ministry_Magic_FK", "500", "1" })
check(r:find("300 of 500", 1, true) and r:find("the bag took no more", 1, true), "a full bag: how many it took")
room = 1e9
emf.put = function() error("refused here") end
r = run({ admin = true }, { "Block_T5_Ministry_Magic_FK", "5", "1" })
check(r:find("the put was refused", 1, true) ~= nil, "a refused put: said")

print(fails == 0 and "ALL PASSED (give)" or ("FAILED: " .. fails))
os.exit(fails == 0 and 0 or 1)
