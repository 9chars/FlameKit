-- (0.15.644) item rarities only as the game defines them (keen::ItemRarity 0-4): core/items.lua items.rarity,
-- core/ground_loot.lua ground.pickup_of (a loose drop's stray rarity byte, 34 on G-Portal, read as Common), and
-- features/companions/05_inventory.lua (a companion's stored stack with such a rarity mended at the chest's opening,
-- so emf.put no longer refuses it).
-- texlua flamekit_native/notes/tests/rarity_test.lua flamekit
local mod = arg[1] or "flamekit"
package.path = mod .. "/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end
local logs = {}
emf = { log = function(s) logs[#logs + 1] = s end }

local items = require("core.items")
check(items.rarity(0) == 0 and items.rarity(4) == 4 and items.rarity("2") == 2, "0-4 are rarities")
check(items.rarity(34) == nil and items.rarity(-1) == nil and items.rarity(5) == nil, "34, -1 and 5 are not")
check(items.rarity(2.5) == nil and items.rarity(nil) == nil and items.rarity("rare") == nil, "nor 2.5, nil or a word")

local ground = require("core.ground_loot")
local drops = {
  [10] = { itemId = 3928746815, level = 0, rarity = 34, pickupAmount = 500 },
  [11] = { itemId = 3928746815, level = 0, rarity = 34, pickupAmount = 20 },
  [12] = { itemId = 1323406480, level = 12, rarity = 3, pickupAmount = 1 },
}
local W = { get = function(self, comp, id) if comp == "DynamicRuntimePickupItem" and drops[id] then return { data = drops[id] } end end,
  template = function() return nil end }
local it, n, lv, r = ground.pickup_of(W, 10)
check(it == 3928746815 and n == 500 and lv == 0 and r == 0, "a drop with rarity byte 34 reads as Common: " .. tostring(r))
check(#logs == 1 and logs[1]:find("rarity byte 34, not 0%-4"), "logged: " .. tostring(logs[1]))
ground.pickup_of(W, 11)
check(#logs == 1, "the same odd value is logged once")
it, n, lv, r = ground.pickup_of(W, 12)
check(r == 3 and lv == 12, "a real rarity (Epic) is kept")

-- the companion's chest opening (inv.open_at) mends a stored stack with rarity 34
local src = io.open(mod .. "/features/companions/05_inventory.lua"):read("a")
local a = src:find("function inv.open_at", 1, true)
local b = src:find("\nend\n", a, true) + 4
local saved = 0
local inv = { open = {}, PUT_WAIT = 10, CHEST = "chest", prompt = function() end, count = function(l) return #l end }
local env = setmetatable({ inv = inv, log = function(s) logs[#logs + 1] = s end, say = function() end,
  roster_save = function() saved = saved + 1 end,
  emf = { spawn = function() return 900 end, hit_rule = function() return 1 end, session = function() return 1 end, log = emf.log },
}, { __index = _G })
assert(load(src:sub(a, b), "open_at", "t", env))()
local rr = { name = "Bark Twain", inv = {
  { item = 3928746815, count = 500, level = 0, rarity = 34 },
  { item = 1323406480, count = 1, level = 12, rarity = 3, unlocked = 2 },
  { item = 42, count = 5 },
} }
local Wc = { position = function() return 0, 0, 0 end, tick = function() return 100 end, get = function() return nil end }
inv.open_at(Wc, 1, 77, rr, 1, 0, 1)
local q = inv.open["Bark Twain"] and inv.open["Bark Twain"].queue
check(q and q[1].rarity == 0 and rr.inv[1].rarity == 0, "the stack stored with rarity 34 is queued as Common and his record mended")
check(q and q[2].rarity == 3 and q[2].unlocked == 2 and q[3].rarity == nil, "the others unchanged (Epic, no rarity)")
check(saved >= 1, "his mended record is saved")
local mended = false
for _, l in ipairs(logs) do if l:find("stored with rarity 34, not 0%-4: mended to Common") then mended = true end end
check(mended, "the mending is logged")
print(fails == 0 and "ALL PASSED (rarity)" or (fails .. " FAILED"))
