-- core/loot_route.lua (0.15.376, owner 2026-11-21 09:35 "Auto Loot"): the order of the places, the Auto Junk List first.
-- (0.15.657) and the game's pickup on screen (core/receive.lua): one PickupEvent for the player per bag or companion
-- that took something, none for the ground or the junk list; none of FlameKit's own when the game showed the put.
-- Run from the repository: texlua flamekit_native/notes/tests/loot_route_test.lua
package.path = "flamekit/?.lua;" .. package.path
local dropped = {}
package.loaded["core.ground_loot"] = {
  drop = function(w, item, n) dropped[#dropped + 1] = { item = item, n = n } return 1, 900 end,
  mark = function() end, sparkle = function() end,
}
local bag_room = 0
local puts = {}
local events, emits_named = {}, nil
emf = {
  log = function() end,
  emits = function(names, kind) emits_named = names[1] .. "/" .. kind return true end,
  emit = function(kind, name, f) events[#events + 1] = { kind = kind, name = name, f = f } return true end,
  put = function(w, player, item, n, fn, opts)
    local added = math.min(n, bag_room)
    bag_room = bag_room - added
    puts[#puts + 1] = { player = player, item = item, n = added, opts = opts }
    fn(w, added)
    return true
  end,
}
local route = require("core.loot_route")
local comp_room = 0
route.set_companion(function(w, player, account, item, n) local s = math.min(n, comp_room) comp_room = comp_room - s return s end)
local junk = {}
route.set_junk(function(w, account, item, gear) return junk[item] end)
local last
route.set_report(function(w, r) last = r end)
local W = {}
local function check(c, what) if not c then error("FAILED: " .. what, 2) end print("ok   " .. what) end
local function run(choice, n, bag, comp)
  bag_room, comp_room, dropped, puts, last, events = bag, comp, {}, {}, nil, {}
  route.deliver(W, 7, "0xaa", choice, 0x11, n, 10, 2, 0, 0, 0, false, function() error("nothing goes back here") end)
  return last
end
check(emits_named == "PickupEvent/server", "PickupEvent named for the server in the first run")
local function popups()
  local t = {}
  for _, e in ipairs(events) do
    assert(e.kind == "server" and e.name == "PickupEvent" and e.f.hideInUi == false and e.f.pickedUpByEntityId == 7
      and e.f.pickedUpFromEntityId == 0 and e.f.itemId == 0x11)
    t[#t + 1] = e.f.itemCount
  end
  return table.concat(t, ",")
end
local r = run("bag", 5, 99, 99)
check(r.bag == 5 and r.companion == 0 and r.ground == 0, "main bag: all into the bag")
check(popups() == "5", "main bag: the pickup on screen for the 5")
r = run("bag", 5, 2, 2)
check(r.bag == 2 and r.companion == 2 and r.ground == 1 and dropped[1].n == 1, "main bag full: then the companions, then the ground")
check(puts[1].opts.level == 10 and puts[1].opts.rarity == 2, "level and quality kept")
check(popups() == "2,2", "main bag full: a pickup for the bag's 2 and the companion's 2, none for the ground")
r = run("companion", 5, 99, 3)
check(r.companion == 3 and r.bag == 2 and r.ground == 0, "companion bag: the companions first, then the main bag")
check(popups() == "3,2", "companion bag: a pickup for the companion's 3, then the bag's 2")
r = run("companion", 5, 1, 1)
check(r.companion == 1 and r.bag == 1 and r.ground == 3, "companion bag: both full, then the ground")
r = run("ground", 5, 99, 99)
check(r.ground == 5 and r.bag == 0 and r.companion == 0 and #puts == 0, "ground: all on the ground")
check(#events == 0, "ground: no pickup on screen")
junk[0x11] = "delete"
r = run("bag", 5, 99, 99)
check(r.junk == "delete" and #puts == 0 and #dropped == 0, "junk set to Delete: gone, before any bag")
check(#events == 0, "junk: no pickup on screen")
junk[0x11] = "drop"
r = run("companion", 5, 99, 99)
check(r.junk == "drop" and #puts == 0 and r.ground == 5 and #dropped == 1, "junk set to Drop: on the ground, before any bag")
junk[0x11] = nil
-- the Loot tab keeps Auto Loot's own line: the pickup FlameKit sent is claimed (no second line from the event)
local own_puts = require("core.own_puts")
r = run("companion", 4, 0, 99)
check(own_puts.claim(7, 0x11, 4) == true, "the shown pickup is noted as FlameKit's own (the Loot tab leaves it out)")
-- the game showed the put itself (emf.put's callback: shown): no second pickup from FlameKit
local plain_put = emf.put
emf.put = function(w, player, item, n, fn, opts)
  puts[#puts + 1] = { player = player, item = item, n = n, opts = opts }
  fn(w, n, true)
  return true
end
r = run("bag", 3, 99, 99)
check(r.bag == 3 and #events == 0, "the game showed it: no pickup of FlameKit's own")
emf.put = plain_put
-- an emit that is refused: said once, the loot is where it went, nothing noted is left behind for it
emf.emit = function() return false end
r = run("companion", 3, 99, 99)
check(r.companion == 3 and #events == 0, "a refused emit: the companion still has the loot")
print("ALL PASSED (loot_route)")
