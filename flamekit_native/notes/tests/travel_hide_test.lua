-- features/travel_hide: a player without PlayerInput / TeleportCount (joining, leaving, an empty slot) is read as nil
-- without an error (0.15.644: the reads went through pcall and raised "attempt to index a nil value"), and a fast
-- travel still hides FlameKit's UI and shows it again.
-- Usage: texlua travel_hide_test.lua <mod folder>
package.path = arg[1] .. "/?.lua;" .. package.path
local sent, logs = {}, {}
emf = {
  log = function(s) logs[#logs + 1] = s end,
  local_player = function() return 0 end,
  net = {
    channel = function() return true end,
    send_to = function(world, pid, ch, data) sent[#sent + 1] = pid .. "=" .. data end,
  },
}
package.loaded["core.players"] = { setup = function() end, ids = function() return { 1, 2, 3 } end }
local kit = { debug = function() end, guard = function(f, fn) return fn end }
-- every error a pcall swallows is counted (the game's host logs them: "a Lua error a pcall caught")
local caught, real_pcall = {}, pcall
pcall = function(...)
  local r = table.pack(real_pcall(...))
  if not r[1] then caught[#caught + 1] = tostring(r[2]) end
  return table.unpack(r, 1, r.n)
end
local F = require("features.travel_hide")
F.setup(kit)

local t = 0
local p1 = { fromClient = { teleportAction = { versionData = 5 } }, fromClientIsReadyForGameplay = true }
local c1 = { counter = 2 }
local world = {
  is_server = function() return true end,
  tick = function() return t end,
  get = function(self, comp, pid)
    if pid ~= 1 then return nil end  -- players 2 and 3: nothing there
    return comp == "PlayerInput" and p1 or comp == "TeleportCount" and c1 or nil
  end,
}
local function step(n) for _ = 1, n or 1 do t = t + 1; F.tick(world) end end

step(5)  -- would raise on players 2 and 3 if a nil were indexed (no pcall round the tick here)
assert(#sent == 0, "nothing hidden without a travel")
assert(#caught == 0, "no error raised for players without components: " .. tostring(caught[1]))

p1.fromClient.teleportAction.versionData = 6  -- the travel request
step(100)
assert(#sent == 0, "not hidden before 5.3 s")
c1.counter = 3  -- the teleport
step(230)
assert(sent[1] == "1=1", "hidden 5.3 s after the request: " .. tostring(sent[1]))
p1.fromClientIsReadyForGameplay = false  -- loading
step(60)
p1.fromClientIsReadyForGameplay = true  -- loaded
step()
assert(sent[2] == "1=0", "shown again when loaded: " .. tostring(sent[2]))
assert(#sent == 2, "only player 1 was told anything")
assert(#caught == 0, "no error raised during the travel: " .. tostring(caught[1]))
print("ALL PASSED (travel_hide)")
