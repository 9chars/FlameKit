-- core/leap.lua (Super B Jump): a quick second tap in the air leaps with the Double Jump skill; without it the answer
-- is "no_double_jump", with unreadable skills "skills_unread", without stamina "tired" (0.15.644: these said nothing,
-- or "tired" only), once per jump, and no refused jump logs a "landed" line from the last leap's numbers.
-- texlua flamekit_native/notes/tests/leap_test.lua flamekit
local mod = arg[1] or "flamekit"
package.path = mod .. "/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end

local has = true
package.loaded["core.skills"] = { DOUBLE_JUMP = 1, has = function() return has end }
package.loaded["core.fall_guard"] = { step = function() end, arm = function() end, guard = function() end }
local stamina = 100
local logs = {}
emf = { attribute = function() return stamina end, log = function(m) logs[#logs + 1] = m end }

local leap = require("core.leap")
local t, y = 0, 900
local loco = { state = 0, jumpCount = 0 }
local input = { fromClient = { digitalInput = 0, movementStick = { x = 0, y = 0 } } }
local function slots() local s = {} for k = 1, 4 do s[k] = { impulse = { x = 0, y = 0, z = 0 }, endTime = 0 } end return s end
local imp = { impulses = slots() }
local W = {
  tick = function() return t end,
  position = function() return 0, y, 0 end,
  get = function(self, c) if c == "DynamicLocomotion" then return loco elseif c == "PlayerInput" then return input
    elseif c == "Impulse" then return imp elseif c == "CurrentTransform" then return { transform = { orientation = { x = 0, y = 0, z = 0, w = 1 } } } end end,
}
local s = {}
local function step(down) input.fromClient.digitalInput = down and leap.JUMP_BIT or 0; t = t + 1; return leap.step(W, 7, s, { window = 11 }) end
-- one jump: on the ground, the first tap (jump), in the air, the second tap 5 steps later; then down again
local function jump()
  local got = {}
  loco.state, loco.jumpCount = 0, 0
  got[#got + 1] = step(false)
  loco.state, loco.jumpCount = 2, 1  -- in the air after the first tap
  got[#got + 1] = step(true)
  for _ = 1, 4 do got[#got + 1] = step(false) end
  got[#got + 1] = step(true)   -- the second tap
  got[#got + 1] = step(false)
  got[#got + 1] = step(true)   -- a third tap in the same jump: no second answer
  y = y + 40
  got[#got + 1] = step(false)
  y = 900
  loco.state, loco.jumpCount = 0, 0
  got[#got + 1] = step(false)  -- landed
  local r = {}
  for _, g in ipairs(got) do if g then r[#r + 1] = g end end
  return table.concat(r, ",")
end

check(jump() == "leap,landed", "with the skill and stamina: a leap, then its landing")
has = false
check(jump() == "no_double_jump", "without the Double Jump skill: said once, and no 'landed' from the last leap")
has = nil
check(jump() == "skills_unread", "skills that cannot be read: said once")
has, stamina = true, 10
check(jump() == "tired", "too little stamina: 'tired' once, and no 'landed' from the last leap")
stamina = 100
check(jump() == "leap,landed", "and a leap again")
for _, l in ipairs(logs) do print("log: " .. l) end  -- (only when leap.lua stopped itself)
print(fails == 0 and "ALL PASSED (leap)" or (fails .. " FAILED"))
