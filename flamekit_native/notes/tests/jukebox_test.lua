-- features/jukebox.lua (the Juke Box): the sweep finds a placed box (its entity's UsedItem), a gone one is forgotten,
-- a saved one is found again after a restart, players' changes (only near it), the list sent, the music file for FlameKit Native (the box heard loudest, by distance), the
-- window's rows and clicks, songs counted through the playlist.
-- texlua flamekit_native/notes/tests/jukebox_test.lua flamekit
local mod = arg[1] or "flamekit"
package.path = mod .. "/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end

local dir = os.tmpname() os.remove(dir)
os.execute('mkdir -p "' .. dir .. '/music/christmas"')
local pl = io.open(dir .. "/music/christmas/playlist.txt", "w")
pl:write("01_a.ogg\t100.000\tSong A\n02_b.ogg\t50.000\tSong B\n") pl:close()

local clock = 1000
os.clock = function() return clock end
local channel, sent, store, logs, offers = nil, {}, {}, {}, {}
local ents = { [500] = { 10, 0, 10 }, [501] = { 30, 0, 30 }, [1] = { 10.5, 0, 10 }, [2] = { 100, 0, 100 } }
local used = { [501] = 0x1234 }  -- entity -> its UsedItem (501: another placed item)
package.loaded["core.game_events"] = { on = function() return true end }
package.loaded["core.items"] = { id = function(n) return n == "Prop_JukeBox_FK" and 0x15cfc645 or nil end }
package.loaded["core.players"] = { setup = function() end, ids = function() return { 1, 2 } end }
local me = 1
emf = {
  dir = dir,
  log = function(t) logs[#logs + 1] = t end,
  local_player = function() return me end,
  on_player_joined = function() end,
  offer = function(w, id, opts, fn) offers[id] = { opts = opts, fn = fn } return true end,
  offered = function(w, id) return offers[id] ~= nil end,
  json = { encode = function(t) return t end, decode = function(t) return t end },  -- (tables straight through)
  net = {
    channel = function(name, def) channel = def return true end,
    send_to = function(w, id, ch, text) sent[#sent + 1] = { id = id, msg = text } return true end,
    send = function(ch, msg) sent[#sent + 1] = { up = true, msg = msg } return true end,
  },
}
local notices = {}
local kit = {
  guard = function(_, fn) return fn end,
  is_host = function() return false end,
  debug = function() end,
  notice = function(tag, text) notices[tag] = text end,
  store = { load = function(n, d) return store[n] or d end, save = function(n, t) store[n] = t return true end },
}
local W = {
  entities = function() local t = {} for id in pairs(ents) do t[#t + 1] = id end table.sort(t) return t end,
  position = function(_, id) local p = ents[id] if p then return p[1], p[2], p[3] end end,
  get = function(_, comp, id)
    if comp == "UsedItem" and used[id] and ents[id] then
      return setmetatable({}, { __index = function(_, k) if k == "itemId" then return used[id] end end,
        __newindex = function(_, k, v) if k == "itemId" then used[id] = v end end })
    end
    return nil
  end,
}
-- Windows' paths in the feature ("\\"): on this test's Linux the backslash is a plain character of the name.
local real_open = io.open
local written = {}  -- the files opened for writing, in order (the menu's file must come before its toggle request)
io.open = function(p, m)
  local name = p:gsub("\\", "/")
  if m == "w" then written[#written + 1] = name:match("[^/]+$") end
  return real_open(name, m)
end
local function read(name) local f = real_open(dir .. "/" .. name, "r") if not f then return nil end local t = f:read("a") f:close() return t end

local F = require("features.jukebox")
-- (0.15.669) the real native_ui writes the menu's file: the Juke Box feature is its only feature here
package.loaded["features.loot_filter.client"] = {}
local NUI = require("features.native_ui")
kit.features = { F }
kit.enabled = function() return true end
kit.call = function(f, name, ...) return f[name](...) end
NUI.setup(kit)
F.setup(kit)
check(channel and channel.to == "both", "setup: the channel")

-- a song's place in the list
local i, into, round = F._song_at({ songs = { { seconds = 100 }, { seconds = 50 } }, total = 150 }, 170)
check(i == 1 and into == 20 and round == 1, "song_at: 170 s is song 1 at 20 s in the second round")

-- the first step after a start: no entities yet (16:46: the saved box was forgotten): no sweep
local real_entities = W.entities
W.entities = function() return {} end
F.tick(W)
W.entities = real_entities
clock = clock + 3

-- placed (from the bag: no event): the sweep finds it by its UsedItem; kept, sent, saved
used[500] = 0x15cfc645
F.tick(W)  -- (the sweep starts and, this small, ends in the same step)
F.tick(W)
local key = "10.0,0.0,10.0"
check(store.jukebox and store.jukebox.boxes[key] and not store.jukebox.boxes["30.0,0.0,30.0"], "the sweep finds the placed Juke Box (not another placed item)")
local to1
for _, s in ipairs(sent) do if s.id == 1 then to1 = s.msg end end
check(to1 and to1.op == "boxes" and #to1.list == 1 and to1.list[1].k == key and to1.list[1].pl == true, "every player gets the list")
local found = false
for _, l in ipairs(logs) do if l:find("a new box at 10.0,0.0,10.0 (entity 500)", 1, true) then found = true end end
check(found, "logged: a new box and its entity")
check(offers[500] and offers[500].opts.takes_e == true and offers[500].opts.verb == 0xf2f937e1, "the game's E on it: FlameKit's offer (\"Juke Box\", takes E from the game's Pick Up)")

-- the player's game: the list, the notice, E, the music file
channel.on_player(W, nil, to1)
F.client_tick(W)
local play = read("jukebox_play.dat") or ""
check(play:find("play %d+ christmas/01_a.ogg") and play:find("vol 0.400") and play:find("end\n$"), "music: song A at full volume (0.4) near it: " .. play)
sent = {}
offers[500].fn(W, 1, 500)
local open_msg = sent[1] and sent[1].id == 1 and sent[1].msg
check(open_msg and open_msg.op == "open" and open_msg.k == key, "E on the box: the server tells that player's game to open it")
-- (0.15.669, owner 2026-12-12 09:49: the first E opened the menu and shut it at once) the file as it was while the menu
-- was shut ("close") must be replaced by the box's menu before the request: the DLL reads the file as the request opens it
local stale = real_open(dir .. "/ui_jukebox.dat", "w") stale:write("gen\t1\nclose\ntitle\tJuke Box\nend\n") stale:close()
check(open_msg.b and open_msg.b.k == key and open_msg.b.st == "christmas", "E: the box comes with the open message")
written = {}
channel.on_player(W, nil, open_msg)
local order = table.concat(written, " ")
check(order == "ui_jukebox.dat ui_jukebox_toggle.request", "E: the menu's file first, then the toggle request: " .. order)
local dat = read("ui_jukebox.dat") or ""
check(dat:find("title\tMUSIC ORB", 1, true) and not dat:find("close", 1, true) and dat:find("opt\t5\tpickup", 1, true),
  "E: the menu's file has the box's menu, no close: " .. dat:gsub("\n", " | "))
check(read("ui_jukebox_toggle.request") ~= nil, "E: the window's toggle request")
local menu = F.window_rows(W)
check(menu.title == "MUSIC ORB" and menu.caption == "NOW PLAYING" and menu.value == "Song A" and #menu.options == 5
  and menu.options[4].adjust and menu.options[5].key == "pickup", "the menu: what plays, its five options (the volume with A / D)")

-- a click goes to the server; the server takes it only from a player near the box
sent = {}
F.window_click(W, "vol", "-")
check(sent[1] and sent[1].up and sent[1].msg.op == "vol" and math.abs(sent[1].msg.v - 0.3) < 1e-9, "Volume -: sent to the server")
channel.on_server(W, { player = 1 }, sent[1].msg)
channel.on_server(W, { player = 2 }, { op = "stop", k = key })
F.tick(W)
check(store.jukebox.boxes[key].vol == 0.3 and store.jukebox.boxes[key].playing == true, "the near player's volume taken; the far player's stop refused")
channel.on_server(W, { player = 1 }, { op = "skip", k = key })
F.tick(W)
check(math.abs(store.jukebox.boxes[key].pos - 100) < 1e-6, "Next song: song B's start")

-- near (0.5 m): the menu stays for its box
clock = clock + 1
F.client_tick(W)
check(not F.window_rows(W).close and F.window_rows(W).title == "MUSIC ORB", "0.5 m away: the menu stays open for its box")

-- far away: quieter; beyond 40 m: nothing
for _, s in ipairs(sent) do if s.id == 1 then to1 = s.msg end end
channel.on_player(W, nil, to1)
ents[1] = { 32, 0, 10 }
clock = clock + 2
F.client_tick(W)
play = read("jukebox_play.dat") or ""
local v = tonumber(play:match("vol ([%d%.]+)"))
check(play:find("02_b.ogg", 1, true) and v and v > 0 and v < 0.5, "22 m away: song B, quieter (" .. tostring(v) .. ")")
-- (0.15.670, owner 2026-12-12 10:17) walking away shuts the menu: beyond 8 m (CONTROL_M) its rows say close
check(F.window_rows(W).close == true, "22 m away: the menu shuts (its rows say close)")

-- a restart: the saved box is found again by its place (a new entity id), keeping its settings
package.loaded["features.jukebox"] = nil
local F2 = require("features.jukebox")
F2.setup(kit)
ents[600], used[600], ents[500] = { 10.1, 0, 10 }, 0x15cfc645, nil
clock = clock + 10
W.entities = function() return {} end
F2.tick(W)
W.entities = real_entities
check(store.jukebox.boxes[key] ~= nil, "after a restart: the first step (no entities yet) forgets no saved box")
clock = clock + 3
F2.tick(W)
F2.tick(W)
check(store.jukebox.boxes[key] and store.jukebox.boxes[key].vol == 0.3, "after a restart: the saved box is found again, its volume kept")
check(offers[600] ~= nil, "after a restart: its E prompt again")

-- out of the loaded world: every player far away, its entity unloaded: the box is kept, found again later
ents[1], ents[2] = { 500, 0, 500 }, { 600, 0, 600 }
ents[600] = nil
clock = clock + 3
F2.tick(W)
clock = clock + 6
for _ = 1, 4 do F2.tick(W) clock = clock + 6 end
check(store.jukebox.boxes[key] ~= nil, "no player near: its entity unloaded, the box is kept")
ents[1], ents[700], used[700] = { 10.5, 0, 10 }, { 10, 0, 10 }, 0x15cfc645
for _ = 1, 2 do F2.tick(W) clock = clock + 6 end
check(store.jukebox.boxes[key] and offers[700] ~= nil, "a player back: the box is found again (its new entity, its E prompt)")

-- (0.15.674, owner 2026-12-12 11:56) the radio: a station with a stream plays live, its title from FlameKit Native
ents[1] = { 10.5, 0, 10 }
channel.on_server(W, { player = 1 }, { op = "station", k = key, st = "classical" })
sent = {}
F2.tick(W)
local list_msg
for _, s in ipairs(sent) do if s.id == 1 then list_msg = s.msg end end
check(store.jukebox.boxes[key].station == "classical" and list_msg, "Station: Classical (a radio station) taken")
channel.on_player(W, nil, list_msg)
clock = clock + 1
F2.client_tick(W)
play = read("jukebox_play.dat") or ""
local rid = play:match("\nradio (%d+) https://stream%.srg%-ssr%.ch/srgssr/rsc_de/mp3/128\n")
check(rid and play:find("vol 0.300", 1, true) and play:find("end\n$"), "music: the radio line for Classical: " .. play:gsub("\n", " | "))
channel.on_player(W, nil, { op = "open", k = key, b = list_msg.list[1] })
menu = F2.window_rows(W)
check(menu.caption == "LIVE RADIO" and menu.value == "Tuning in..." and not menu.progress and #menu.options == 4
  and menu.options[2].key == "station" and menu.options[2].text == "Station: Classical", "the radio's menu: tuning in, no Next Song")
local nf = real_open(dir .. "/jukebox_now.dat", "w") nf:write("radio " .. rid .. "\nstate live\ntitle Bach - Air\nend\n") nf:close()
clock = clock + 2
check(F2.window_rows(W).value == "Bach - Air", "the radio's menu: the title on the air")
nf = real_open(dir .. "/jukebox_now.dat", "w") nf:write("radio " .. rid .. "\nstate lost\ntitle Bach - Air\nend\n") nf:close()
clock = clock + 2
check(F2.window_rows(W).value:find("Signal lost", 1, true), "the radio's menu: the signal lost")
nf = real_open(dir .. "/jukebox_now.dat", "w") nf:write("radio 123\nstate live\ntitle Other\nend\n") nf:close()
clock = clock + 2
check(F2.window_rows(W).value == "Tuning in...", "the radio's menu: another station's title is not this one's")
local skips = #logs
channel.on_server(W, { player = 1 }, { op = "skip", k = key })
check(#logs == skips, "Next Song on a radio station: nothing")
sent = {}
F2.window_click(W, "station")
check(sent[1] and sent[1].msg.op == "station" and sent[1].msg.st == "techno", "Station: after Classical comes Techno")
channel.on_server(W, { player = 1 }, { op = "station", k = key, st = "dance" })
channel.on_server(W, { player = 1 }, { op = "station", k = key, st = "nothing" })
check(store.jukebox.boxes[key] and true, "(the box is there)")
F2.tick(W)
check(store.jukebox.boxes[key].station == "dance", "Station: Dance taken, an unknown one refused")
channel.on_server(W, { player = 1 }, { op = "stop", k = key })
sent = {}
F2.tick(W)
for _, s in ipairs(sent) do if s.id == 1 then channel.on_player(W, nil, s.msg) end end
clock = clock + 2
F2.client_tick(W)
play = read("jukebox_play.dat") or ""
check(play:find("\nstop\n", 1, true) and not play:find("radio", 1, true), "Stop: the radio stops")

-- the window's Pick Up: the box goes, the item into the player's bag
local destroyed, given = nil, nil
emf.destroy = function(w, id) destroyed = id ents[id] = nil return true end
package.loaded["core.receive"] = { to_bag = function(w, p, item, n, opts, fn) given = { p, item, n } fn(w, n) return true end }
ents[1] = { 10.5, 0, 10 }
channel.on_server(W, { player = 1 }, { op = "pickup", k = key })
F2.tick(W)
check(destroyed == 700 and given and given[1] == 1 and given[2] == 0x15cfc645 and given[3] == 1, "Pick Up: the box's entity goes, one Juke Box into the player's bag")
check(next(store.jukebox.boxes) == nil, "Pick Up: the box is forgotten")

print(fails == 0 and "ALL PASSED (jukebox)" or ("FAILED: " .. fails))
os.exit(fails == 0 and 0 or 1)
