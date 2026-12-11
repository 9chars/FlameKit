-- core/receive.lua (0.15.657, owner 2026-12-11 09:26 "anytime I receive an item regardless of whichever bag of mine it
-- goes into or how I get the item: I need to see this graphic message pop up"): exactly one pickup on the player's
-- screen for each item received; the Loot tab's own line kept or left out as asked.
-- texlua flamekit_native/notes/tests/receive_test.lua flamekit
local mod = arg[1] or "flamekit"
package.path = mod .. "/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end

local events, puts, named, room, show_game = {}, {}, nil, 1e9, false
emf = {
  log = function() end,
  emits = function(names, kind) named = names[1] .. "/" .. kind return true end,
  emit = function(kind, name, f) events[#events + 1] = f return true end,
  put = function(w, player, item, n, fn, opts)
    puts[#puts + 1] = { player = player, item = item, n = n, opts = opts }
    local added = math.min(n, room)
    if fn then fn(w, added, show_game and added > 0) end
    return true
  end,
}
local receive = require("core.receive")
local own_puts = require("core.own_puts")
local W = {}
local function reset() events, puts = {}, {} end
check(named == "PickupEvent/server", "PickupEvent named for the server when the file loads (the first run)")

reset()
local got
receive.to_bag(W, 3, 0x55, 10, nil, function(_, added) got = added end)
check(got == 10 and puts[1].opts == nil, "a plain put: no level or quality asked (the game's own)")
check(#events == 1 and events[1].itemCount == 10 and events[1].itemId == 0x55 and events[1].pickedUpByEntityId == 3
  and events[1].pickedUpFromEntityId == 0 and events[1].hideInUi == false, "the game did not show it: one pickup sent, from 0")

reset()
show_game = true
receive.to_bag(W, 3, 0x55, 10, nil, function(_, added) got = added end)
check(got == 10 and #events == 0, "the game showed it: none sent (no second pickup)")
show_game = false

reset()
receive.to_bag(W, 3, 0x66, 4, { level = 12, rarity = 3, own_line = true })
check(puts[1].opts and puts[1].opts.level == 12 and puts[1].opts.rarity == 3, "level and quality go to the put")
check(#events == 1 and own_puts.claim(3, 0x66, 4) == true, "own_line: the pickup is noted as FlameKit's (no second Loot line)")
check(own_puts.claim(3, 0x66, 1) == false, "own_line: nothing left noted after the pickup")

reset()
room = 3
receive.to_bag(W, 3, 0x77, 8, { own_line = true }, function(_, added) got = added end)
check(got == 3 and #events == 1 and events[1].itemCount == 3, "a fuller bag: the pickup for what went in (3 of 8)")
check(own_puts.claim(3, 0x77, 3) == true and own_puts.claim(3, 0x77, 1) == false, "what did not go in is not left noted")
room = 1e9

reset()
room = 0
receive.to_bag(W, 3, 0x77, 8, nil, function(_, added) got = added end)
check(got == 0 and #events == 0, "a full bag: no pickup")
room = 1e9

reset()
check(receive.stored(W, 9, 0x88, 6, true) == true and #events == 1 and events[1].pickedUpByEntityId == 9 and events[1].itemCount == 6,
  "stored for him elsewhere (a companion's bag): the pickup on his screen")
check(own_puts.claim(9, 0x88, 6) == true, "stored, own_line: noted as FlameKit's")

reset()
check(receive.to_bag(W, 0, 0x55, 1) == false and receive.stored(W, 3, 0, 1) == false and #puts == 0 and #events == 0,
  "no player or no item: nothing")

reset()
emf.emit = function() return false end
check(receive.stored(W, 9, 0x99, 2, true) == false and own_puts.claim(9, 0x99, 2) == false, "a refused emit: nothing left noted")

print(fails == 0 and "ALL PASSED (receive)" or ("FAILED: " .. fails))
os.exit(fails == 0 and 0 or 1)
