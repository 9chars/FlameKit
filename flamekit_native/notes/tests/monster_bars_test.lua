-- features/monster_bars.lua (0.15.593): names, levels and red bars over the monsters near the player.
-- texlua flamekit_native/notes/tests/monster_bars_test.lua   (from the repo's top folder)
package.path = "flamekit/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end
local marks, logs = {}, {}
local t = 0
os.clock = function() return t end
local sets = { mb_name = true, mb_bar = true, mb_companions = true }
emf = { log = function(s) logs[#logs + 1] = s end, local_player = function() return 1 end, setting = function(k) return sets[k] end,
  marker = function(id, spec) marks[id] = spec return true end, remove_marker = function(id) marks[id] = nil return true end }
package.loaded["core.monster_print"] = { name = function(w, id) return ({ [10] = "Wolf", [11] = "Shroud Soldier", [12] = "Wolf", [13] = "Boar" })[id] end }
local comps = {
  [1] = { NetworkLevel = { level = 20 }, NetworkHealth = { health = 100, healthMax = 100 } },
  [10] = { NetworkEnemy = {}, NetworkLevel = { level = 12 }, NetworkHealth = { health = 50, healthMax = 100 },
    UiOffsets = { healthBarOffset = { localOffset = { x = 0, y = 1.5, z = 0 }, worldOffset = { x = 0, y = 0.2, z = 0 } } }, ScaleComponent = { uniformScale = 2 } },
  [11] = { NetworkEnemy = {}, NetworkLevel = { level = 30 }, NetworkHealth = { health = 300, healthMax = 300 } },
  [12] = { NetworkAnimal = {}, NetworkLevel = { level = 5 }, NetworkHealth = { health = 10, healthMax = 10 }, CustomPlayerString = {} },
  [13] = { NetworkEnemy = {}, NetworkLevel = { level = 7 }, NetworkHealth = { health = 70, healthMax = 70 } },
  [14] = { NetworkEnemy = {}, NetworkHealth = { health = 0, healthMax = 99 } },
}
local pos = { [1] = { 0, 0, 0 }, [10] = { 10, 0, 0 }, [11] = { 0, 0, 12 }, [12] = { 5, 0, 0 }, [13] = { 200, 0, 0 }, [14] = { 1, 0, 0 } }
local W = { entities = function() return { 1, 10, 11, 12, 13, 14 } end,
  get = function(self, c, id) return comps[id] and comps[id][c] end,
  position = function(self, id) local p = pos[id] if p then return p[1], p[2], p[3] end end }
local F = require("features.monster_bars")
F.client_tick(W)
check(marks.mb10 and marks.mb10.text == "Wolf" and marks.mb10.level == 12 and marks.mb10.health == 50 and marks.mb10.health_max == 100 and marks.mb10.entity == 10
  and marks.mb10.shape == "none", "a wolf 10 m away: name, level, its health 50 / 100")
check(math.abs(marks.mb10.height - 3.2) < 1e-6, "the game's own bar place: 1.5 x scale 2 + 0.2 = 3.2 m: " .. tostring(marks.mb10.height))
check(marks.mb11 and marks.mb11.height == 2.4, "no UiOffsets: 2.4 m")
check(marks.mb11 and marks.mb11.text == "Shroud Soldier" and marks.mb11.level == 30 and marks.mb11.health == 300, "a soldier 12 m away")
check(marks.mb12 and marks.mb12.colour == 0x32c850ff and marks.mb12.text == nil and marks.mb12.health == 10 and marks.mb12.level == 5,
  "(0.15.608) a pet (a player's): a green bar, its level and health, no name of FlameKit's")
check(marks.mb10 and marks.mb10.colour == 0xd23232ff, "a monster's stays red")
check(not marks.mb13, "200 m away: none")
check(not marks.mb1 and not marks.mb14, "the player and a body (0 health): none")
local walk_line
for _, l in ipairs(logs) do if l:find("the first walk") then walk_line = l end end
check(walk_line and walk_line:find("6 entities, 4 monsters %(NetworkEnemy%), 2 living within 75 m, 2 of them named"), "the first walk logged: " .. tostring(walk_line))
comps[10].NetworkHealth.health = 0
t = 0.3
F.client_tick(W)
check(not marks.mb10, "dead: taken off")
pos[11] = { 0, 0, 80 }
t = 0.6
F.client_tick(W)
check(not marks.mb11, "walked away (80 m): taken off")
pos[13] = { 30, 0, 0 }
t = 0.9
F.client_tick(W)
check(not marks.mb13, "(0.15.603) 30 m away, not yet walked: none")
for _ = 1, 3 do t = t + 1.1 F.client_tick(W) end
check(marks.mb13 and marks.mb13.dot_only == true and marks.mb13.text == nil and marks.mb13.health == nil and marks.mb13.max_distance == 75,
  "(0.15.603) 30 m away: only the red diamond, out to 75 m (0.15.608: was 50)")
pos[13] = { 10, 0, 0 }
t = t + 0.3 F.client_tick(W)
check(marks.mb13 and not marks.mb13.dot_only and marks.mb13.text == "Boar" and marks.mb13.health == 70, "(0.15.603) 10 m: the whole nameplate")
pos[13] = { 15.5, 0, 0 }
t = t + 0.3 F.client_tick(W)
check(marks.mb13 and not marks.mb13.dot_only, "(0.15.603) 15.5 m after near: still the nameplate (no flicker at 15 m)")
pos[13] = { 17, 0, 0 }
t = t + 0.3 F.client_tick(W)
check(marks.mb13 and marks.mb13.dot_only == true, "(0.15.603) 17 m: back to the diamond")
pos[13] = { 15.5, 0, 0 }
t = t + 0.3 F.client_tick(W)
check(marks.mb13 and marks.mb13.dot_only == true, "(0.15.603) 15.5 m coming in: still the diamond")
pos[13] = { 60, 0, 0 }
t = t + 0.3 F.client_tick(W)
check(marks.mb13 and marks.mb13.dot_only == true, "(0.15.608) 60 m: the diamond (75 m by default)")
sets.mb_dot_range = 40
t = t + 0.3 F.client_tick(W)
check(not marks.mb13, "(0.15.608) Red diamond distance 40: 60 m away: nothing")
pos[13] = { 30, 0, 0 }
for _ = 1, 3 do t = t + 1.1 F.client_tick(W) end
check(marks.mb13 and marks.mb13.max_distance == 40, "(0.15.608) 30 m with the distance at 40: the diamond, fading out to 40 m")
sets.mb_dot_range = nil
pos[13] = { 80, 0, 0 }
t = t + 0.3 F.client_tick(W)
check(not marks.mb13, "(0.15.608) 80 m: nothing")
pos[11] = { 0, 0, 12 }
for _ = 1, 3 do t = t + 1.1 F.client_tick(W) end
check(marks.mb11 ~= nil and not marks.mb11.dot_only, "back near: on again")
sets.mb_name = false
t = t + 0.3
F.client_tick(W)
check(marks.mb11 and not marks.mb11.dot_only and marks.mb11.text == nil and marks.mb11.health == 300 and marks.mb11.level == 30, "(0.15.604) name off: the bar alone")
sets.mb_name, sets.mb_bar = true, false
t = t + 0.3
F.client_tick(W)
check(marks.mb11 and marks.mb11.no_bar == true and marks.mb11.text == "Shroud Soldier" and marks.mb11.health == nil and marks.mb11.level == nil, "(0.15.604) bar off: the name alone")
pos[11] = { 0, 0, 30 }
t = t + 0.3
F.client_tick(W)
check(marks.mb11 and marks.mb11.dot_only == true and marks.mb11.text == nil, "(0.15.604) bar off, 30 m: the diamond")
pos[11] = { 0, 0, 12 }
sets.mb_name = false
t = t + 0.3
F.client_tick(W)
check(marks.mb11 and marks.mb11.dot_only == true and marks.mb11.text == nil and marks.mb11.health == nil, "both off: only the red diamond")
-- (0.15.608) a hound companion (NetworkEnemy + CustomPlayerString), a pet whose health reads 0, and the switch
sets.mb_name, sets.mb_bar = true, true
comps[15] = { NetworkEnemy = {}, CustomPlayerString = {}, NetworkLevel = { level = 50 }, NetworkHealth = { health = 2000, healthMax = 3680 } }
comps[16] = { NetworkAnimal = {}, CustomPlayerString = {}, NetworkHealth = { health = 0, healthMax = 0 } }
pos[15], pos[16] = { 3, 0, 0 }, { 4, 0, 0 }
W.entities = function() return { 1, 10, 11, 12, 13, 14, 15, 16 } end
for _ = 1, 3 do t = t + 1.1 F.client_tick(W) end
check(marks.mb15 and marks.mb15.colour == 0x32c850ff and marks.mb15.health == 2000 and marks.mb15.health_max == 3680 and marks.mb15.text == nil,
  "(0.15.608) a hound companion: green, 2000 / 3680, no name")
check(math.abs(marks.mb15.height - 1.9) < 1e-6, "(0.15.610) his bar 0.5 m under the game's place (2.4 -> 1.9): " .. tostring(marks.mb15.height))
-- (0.15.609) the server's names: the server half (F.tick, as the host) hands them to the game half directly
package.loaded["core.companions"] = { places = function() return { { id = 15, name = "Skull Smasher" }, { name = "no body" } } end }
package.loaded["core.players"] = { ids = function() return { 1 } end }
local sent = {}
emf.net = { send_to = function(w, pid, ch, text) sent[#sent + 1] = { pid, ch, text } return true end, channel = function() return true end }
F.setup({ is_host = function() return true end, guard = function(f, fn) return fn end })
F.tick(W)
for _ = 1, 3 do t = t + 1.1 F.client_tick(W) end
check(marks.mb15 and marks.mb15.text == "Skull Smasher" and marks.mb15.colour == 0x32c850ff, "(0.15.609) his name over his green bar: " .. tostring(marks.mb15 and marks.mb15.text))
check(#sent == 0, "the host's own game is not sent it over the net")
check(not marks.mb16, "(0.15.608) a pet with no health to show (0 / 0): none")
local said16
for _, l in ipairs(logs) do if l:find("companion 16") then said16 = l end end
check(said16 and said16:find("no bar"), "its health logged once: " .. tostring(said16))
sets.mb_companions = false
for _ = 1, 3 do t = t + 1.1 F.client_tick(W) end
check(not marks.mb15 and not marks.mb12 and marks.mb11 ~= nil, "(0.15.608) Pets and companions off: theirs go, the monsters' stay")
-- (0.15.632, owner 13:45) the other players: green nameplate near, a green diamond with name and distance farther, any
-- distance by default; from the party list (features/party.lua F.others) and their bodies in this game
local party = {}
package.loaded["features.party"] = { others = function() return party end }
sets.mb_companions = true
comps[20] = { NetworkPlayerAttributes = {} }  -- Anna's body in this game, 6 m away
pos[20] = { 6, 0, 0 }
party = { { name = "Anna", hp = 800, hp_max = 1000, level = 25, x = 6.5, y = 0, z = 0.5 },
          { name = "Bob", hp = 500, hp_max = 500, level = 30, x = 3000, y = 40, z = 2000 },   -- far: no body here
          { name = "Cid", hp = 100, hp_max = 100, level = 5, x = 50, z = 50 } }               -- no height (an older server)
W.entities = function() return { 1, 10, 11, 12, 13, 14, 15, 16, 20 } end
for _ = 1, 3 do t = t + 1.1 F.client_tick(W) end
local a, b = marks["mpAnna"], marks["mpBob"]
check(a and a.entity == 20 and a.colour == 0x46dc5aff and a.health == 800 and a.health_max == 1000 and a.level == 25 and a.text == "Anna"
  and a.max_distance == 0, "a player 6 m away: a green nameplate on his body (name, level 25, 800 / 1000), no distance limit")
check(b and b.entity == nil and b.shape == "diamond" and b.text == "Bob" and b.distance == true and b.max_distance == 0
  and b.x == 3000 and math.abs(b.y - 42.2) < 1e-6 and b.z == 2000, "a player 3.6 km away: a green diamond with his name and the distance, at the server's place")
check(marks["mpCid"] == nil, "no height known (an older server): none")
pos[20] = { 40, 0, 0 }
party[1].x, party[1].z = 40.4, 0
for _ = 1, 3 do t = t + 1.1 F.client_tick(W) end
a = marks["mpAnna"]
check(a and a.entity == 20 and a.shape == "diamond" and a.text == "Anna" and a.distance == true and a.health == nil,
  "40 m away: his diamond with name and distance, still on his body")
sets.mb_player_range = "1000"
for _ = 1, 3 do t = t + 1.1 F.client_tick(W) end
check(marks["mpAnna"] and marks["mpAnna"].max_distance == 1000 and marks["mpBob"] == nil, "a 1000 m limit: Anna kept (max 1000), Bob (3.6 km) taken off")
sets.mb_player_range = nil
sets.mb_players = false
for _ = 1, 3 do t = t + 1.1 F.client_tick(W) end
check(marks["mpAnna"] == nil and marks["mpBob"] == nil, "Players off: none")
sets.mb_players = nil
for _ = 1, 3 do t = t + 1.1 F.client_tick(W) end
check(marks["mpAnna"] ~= nil and marks["mpBob"] ~= nil, "on again (the default): back")
F.switched_off()
check(next(marks) == nil, "switched off: every nameplate taken off")
check(F.enabled_setting == "mb_enabled", "its switch is mb_enabled (the Settings tab's Features section)")
print(fails == 0 and "ALL PASSED (monster_bars)" or (fails .. " FAILED"))
