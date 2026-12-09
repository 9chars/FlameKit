-- core/kit.lua: a call stopped by the host's 250 ms time limit ends only that call (0.15.640); a feature is stopped only
-- when it keeps running into the limit, or at once for any other error.
-- Usage: texlua kit_test.lua <mod folder>
package.path = arg[1] .. "/?.lua;" .. package.path
local clock = 1000
os.time = function() return clock end
local logs = {}
emf = {
  dir = os.getenv("TMPDIR") or "/tmp",
  log = function(s) logs[#logs + 1] = s end,
  setting = function() return nil end,
  note = function() end,
}
local kit = require("core.kit")
kit.note = function() end

local STOP = "flamekit/features/experimental.lua:424: the script ran longer than 250 ms (an endless loop?)"
local f = { id = "experimental", title = "Experimental" }
local calls = 0
local guarded = kit.guard(f, function(what)
  calls = calls + 1
  if what then error(what, 0) end
end, "a message from a player")

guarded(STOP)
assert(kit.enabled(f), "one time stop: the feature goes on")
assert(logs[#logs]:find("one call stopped by the time limit in a message from a player %(1 of 3"), logs[#logs])
guarded()
assert(calls == 2, "the next call runs")

clock = clock + 700  -- the first stop is older than 10 minutes: forgotten
guarded(STOP)
guarded(STOP)
assert(kit.enabled(f), "two stops within 10 minutes: still on")
guarded(STOP)
assert(not kit.enabled(f), "three within 10 minutes: an endless loop, stopped")
assert(tostring(f.broken):find("ran longer than"), "why it stopped is kept")

local g = { id = "other", title = "Other" }
kit.guard(g, function() error("attempt to index a nil value", 0) end, "a key")()
assert(not kit.enabled(g), "any other error stops the feature at once, as before")

local h = { id = "ticker", title = "Ticker", tick = function() error(STOP, 0) end }
kit.call(h, "tick")
assert(kit.enabled(h), "kit.call: a time stop in a tick does not stop the feature either")
print("ALL PASSED (kit)")
