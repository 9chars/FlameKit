-- features/ship.lua (0.15.713, step 1: the probe): admins only; /flamekit.ship probe logs each change of what the
-- player's game sends (input bits by name, mask, actionbar, equipment items, camera) for 60 s, then stops.
-- texlua flamekit_native/notes/tests/ship_test.lua flamekit
local mod = arg[1] or "flamekit"
package.path = mod .. "/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end
local logs, replies, sender, cmd = {}, {}, nil, nil
emf = {
  log = function(t) logs[#logs + 1] = t end,
  reply = function(t) replies[#replies + 1] = t end,
  sender = function() return sender end,
  command = function(name, help, fn) cmd = fn end,
  item_info = function(id) if id == 0x1234 then return { name = "Construction Hammer" } end end,
}
package.loaded["core.admins"] = { is = function(account, from) return type(from) == "table" and from.admin == true end }
local input = { fromClient = { digitalInput = 0, mask = 0, actionbarSelectionAction = { selectedIndex = { index = 2 } },
  camera = { position = { x = 1, y = 2, z = 3 }, orientation = { x = 0, y = 0, z = 0, w = 1 }, distance = 4 } } }
local inv2 = { slots = {} }
for k = 1, 8 do inv2.slots[k] = { id = 0, data = { count = 0 } } end
local W = {
  get = function(_, comp, id)
    if comp == "Inventory" and id == 51 then return inv2 end
    if id ~= 7 then return nil end
    if comp == "PlayerInput" then return input end
    if comp == "SlotSelection" then return { actionbarEntityIds = { 50, 51 } } end
  end,
  position = function(_, id) return 10, 20, 30 end,
}
local F = dofile(mod .. "/features/ship.lua")
F.setup({ guard = function(_, fn) return fn end })
sender = { chat = true, entity = 7, admin = false }
cmd(W, { "probe" })
check(replies[#replies]:find("admins", 1, true), "not an admin: refused")
sender.admin = true
cmd(W, { "probe" })
check(replies[#replies]:find("60 s", 1, true), "probe started")
F.tick(W)
check(logs[#logs]:find("input -; mask 0; actionbar 2; hand ? (", 1, true) and logs[#logs]:find("camera 1.00 2.00 3.00", 1, true), "the first line: " .. logs[#logs])
local n = #logs
F.tick(W)
check(#logs == n, "nothing new: no line")
input.fromClient.digitalInput = (1 << 0) | (1 << 30)
input.fromClient.actionbarSelectionAction.selectedIndex.index = 10
inv2.slots[3].id = 0x1234
F.tick(W)
check(logs[#logs]:find("input MainhandAction+Block;", 1, true) and logs[#logs]:find("hand 1234 Construction Hammer", 1, true), "clicks and the item in hand: " .. logs[#logs])
for _ = 1, 60 * 61 do F.tick(W) end
check(logs[#logs]:find("probe done (2 lines)", 1, true), "it stops after 60 s")
print(fails == 0 and "ALL PASSED" or (fails .. " FAILED"))
os.exit(fails == 0 and 0 or 1)
