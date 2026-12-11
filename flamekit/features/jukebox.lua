-- features/jukebox.lua: the Juke Box (0.15.659).
--
-- (owner 2026-12-11 13:00 "I'd like to try an add a unique item into the game called a "Juke Box". You would be able to
-- pick from different kinds of music: Christmas, Classical, Techno, Rock, Dance, etc. How near you are to it determines
-- how loud it is, but it could have a volume setting to. Interactive with an E menu?"; who hears it: "Everyone nearby";
-- the music: "Make original music, but use as much royalty public free material as you can. Primarily focus on
-- Christmas classics station.")
--
-- THE ITEM: Prop_JukeBox_FK, made by FlameKit Native (custom_blocks.cpp, a placed object: a copy of the small Prayer
-- Beacon with its own name, description and recipe). Placing it is the game's own BuildingPlaceEvent with that item.
--
-- THE SERVER (F.tick, the world you host or the dedicated server) keeps every Juke Box: where it is, its station,
-- playing or not, its volume and where in the station's songs it is. Kept in jukebox.json (kit.store). The game has no
-- "removed" event: each box's entity is found by its place (the nearest entity within FIND_M of where it was placed,
-- looked for over a few steps, SCAN_BUDGET each) and a box whose entity is gone, or moved, is forgotten. Every player
-- gets the list on the channel jukebox (on a change, at a join and every RESEND_S as a time check). A player
-- within CONTROL_M of a box changes it through the same channel.
--
-- THE PLAYER'S GAME (F.client_tick): within NEAR_M of a box a notice says "press E"; E opens or closes the Juke Box
-- window (FlameKit Native's window, rows from F.window_rows: features/native_ui.lua). The music: the box heard loudest
-- (its volume times the distance: full within FULL_M, nothing beyond HEAR_M) goes to jukebox_play.dat, which FlameKit
-- Native plays (fk_audio.cpp: the file's lines are explained there). Everyone near the same box hears the same place in
-- the same song: the server sends where each box is in its songs, and each game counts on from there.
--
-- THE MUSIC: emf\mods\flamekit\music\<station>\playlist.txt: "<file>\t<seconds>\t<title>" per song, in order; the OGG
-- files beside it. Original arrangements of public domain carols, rendered with CC0 instrument samples (VSCO 2 CE) and
-- the GeneralUser GS sound font's sleigh bells (HANDOFF: the Juke Box).

local F = { id = "jukebox", title = "Juke Box" }

local kit
local players = require("core.players")

local ITEM = "Prop_JukeBox_FK"
local CHANNEL = "jukebox"
local STATIONS = { { id = "christmas", name = "Christmas" } }  -- (the owner's other kinds come later)
local FIND_M = 1.5        -- a placed box's entity: the nearest within this of where it was placed
local MOVED_M = 0.5       -- a box's entity further than this from the box: gone (its id went to something else)
local SCAN_BUDGET = 0.02  -- seconds of entity walk per step
local CHECK_S = 3         -- the boxes' entities looked at every this many seconds
local RESEND_S = 30       -- every player gets the list again (the time check)
local CONTROL_M = 8       -- how near a player must be to change a box
local NEAR_M = 4          -- the "press E" notice
local FULL_M = 4          -- full volume within this
local HEAR_M = 40         -- nothing beyond this
local VOLUME_STEP = 0.1

-- ---- the stations' songs (both sides read the same files) ----
local lists = {}  -- station id -> { songs = { {file, seconds, title} }, total = seconds } (false: none)

local function playlist(station)
  if lists[station] ~= nil then return lists[station] or nil end
  local songs, total = {}, 0
  local f = emf.dir and io.open(emf.dir .. "\\music\\" .. station .. "\\playlist.txt", "r")
  if f then
    for line in f:lines() do
      local file, sec, title = line:match("^([%w_%-%.]+%.ogg)\t([%d%.]+)\t(.+)$")
      sec = tonumber(sec)
      if file and sec and sec > 0 then
        songs[#songs + 1] = { file = file, seconds = sec, title = title }
        total = total + sec
      end
    end
    f:close()
  end
  lists[station] = #songs > 0 and { songs = songs, total = total } or false
  if not lists[station] then kit.debug("warn", "juke box: station %s has no songs (music\\%s\\playlist.txt)", station, station) end
  return lists[station] or nil
end

-- Where `pos` seconds into a station's songs is: the song's number, the seconds into it, and the round (how many times
-- the whole list has played before).
local function song_at(list, pos)
  local round = math.floor(pos / list.total)
  local into = pos - round * list.total
  for i, s in ipairs(list.songs) do
    if into < s.seconds then return i, into, round end
    into = into - s.seconds
  end
  return #list.songs, 0, round
end

local function station_name(id)
  for _, s in ipairs(STATIONS) do if s.id == id then return s.name end end
  return id
end

local function dist(ax, ay, az, bx, by, bz)
  return math.sqrt((ax - bx) ^ 2 + (ay - by) ^ 2 + (az - bz) ^ 2)
end

-- ---- the server ----
local S = {
  boxes = nil,     -- key -> { x, y, z, station, playing, vol, pos0, clock0, gen, ent, misses }
  world = nil,     -- the server world of the last step (a game you host: the player's clicks go straight to it)
  scan = nil,      -- { ids, i, best = { key -> {ent, d} } } a walk over the world's entities
  next_check = 0,
  next_send = 0,
  dirty = false,   -- send the list (and save) at the next step
  item = nil,
}

local function box_pos(b)  -- where the box is in its station's songs now
  if not b.playing then return b.pos0 end
  return b.pos0 + (os.clock() - b.clock0)
end

local function save()
  local out = {}
  for key, b in pairs(S.boxes or {}) do
    out[key] = { x = b.x, y = b.y, z = b.z, station = b.station, playing = b.playing, vol = b.vol, pos = box_pos(b) }
  end
  pcall(kit.store.save, "jukebox", { boxes = out })
end

local function boxes()
  if S.boxes then return S.boxes end
  S.boxes = {}
  local ok, t = pcall(kit.store.load, "jukebox", {})
  if ok and type(t) == "table" and type(t.boxes) == "table" then
    for key, b in pairs(t.boxes) do
      if type(b) == "table" and tonumber(b.x) and tonumber(b.y) and tonumber(b.z) then
        S.boxes[key] = { x = b.x, y = b.y, z = b.z, station = b.station or STATIONS[1].id, playing = b.playing ~= false,
          vol = tonumber(b.vol) or 0.6, pos0 = tonumber(b.pos) or 0, clock0 = os.clock(), gen = 0, misses = 0 }
      end
    end
  end
  return S.boxes
end

local function list_message()
  local list = {}
  for key, b in pairs(boxes()) do
    list[#list + 1] = { k = key, x = b.x, y = b.y, z = b.z, st = b.station, pl = b.playing, v = b.vol, pos = box_pos(b), g = b.gen }
  end
  return emf.json.encode({ op = "boxes", list = list })
end

local receive  -- (the player's side, below)

local function send_all(world)
  local text = list_message()
  local me = emf.local_player()
  for _, id in ipairs(players.ids(world)) do
    if id == me and kit.is_host() then
      receive(world, text)
    else
      pcall(emf.net.send_to, world, id, CHANNEL, text)
    end
  end
end

-- A walk over the world's entities for the boxes without one (a few steps, SCAN_BUDGET each).
local function scan_start(world)
  if S.scan then return end
  local any = false
  for _, b in pairs(boxes()) do if not b.ent then any = true end end
  if not any then return end
  local ok, ids = pcall(world.entities, world)
  if not (ok and type(ids) == "table") then return end
  local skip = {}
  for _, p in ipairs(players.ids(world)) do skip[p] = true end
  S.scan = { ids = ids, i = 1, best = {}, skip = skip }
end

local function scan_step(world)
  local sc = S.scan
  if not sc then return end
  local stop = os.clock() + SCAN_BUDGET
  local want = {}
  for key, b in pairs(boxes()) do if not b.ent then want[key] = b end end
  while sc.i <= #sc.ids and os.clock() < stop do
    local id = sc.ids[sc.i]
    sc.i = sc.i + 1
    if not sc.skip[id] then
      local ok, x, y, z = pcall(world.position, world, id)
      if ok and x then
        for key, b in pairs(want) do
          local d = dist(x, y, z, b.x, b.y, b.z)
          if d <= FIND_M and (not sc.best[key] or d < sc.best[key].d) then sc.best[key] = { ent = id, d = d } end
        end
      end
    end
  end
  if sc.i <= #sc.ids then return end
  S.scan = nil
  for key, b in pairs(want) do
    local hit = sc.best[key]
    if hit then
      b.ent, b.misses = hit.ent, 0
      emf.log(string.format("juke box: the box at %s is entity %d (%.2f m from where it was placed)", key, hit.ent, hit.d))
    else
      b.misses = (b.misses or 0) + 1
      emf.log(string.format("juke box: no entity within %.1f m of the box at %s (walk %d of 2)", FIND_M, key, b.misses))
      if b.misses >= 2 then
        boxes()[key] = nil
        S.dirty = true
        emf.log("juke box: the box at " .. key .. " is forgotten: nothing stands there")
      end
    end
  end
end

-- Each box's entity still there (CHECK_S): a gone one (picked up, destroyed) forgets the box.
local function check_boxes(world)
  for key, b in pairs(boxes()) do
    if b.ent then
      local ok, x, y, z = pcall(world.position, world, b.ent)
      if not (ok and x and dist(x, y, z, b.x, b.y, b.z) <= MOVED_M) then
        boxes()[key] = nil
        S.dirty = true
        emf.log(string.format("juke box: the box at %s (entity %d) is gone: forgotten", key, b.ent))
      end
    end
  end
end

-- A BuildingPlaceEvent: a Juke Box placed is a new box (playing the first station).
local function on_place(world, e)
  S.item = S.item or require("core.items").id(ITEM)
  local okv, v = pcall(function() return e.trackingItemId end)  -- (a number, or a view with .value)
  if okv and type(v) ~= "number" then okv, v = pcall(function() return v.value end) end
  local item = okv and tonumber(v) or 0
  if item == 0 or item ~= S.item then return end
  local x, y, z
  pcall(function() local q = e.position x, y, z = tonumber(q.x), tonumber(q.y), tonumber(q.z) end)
  if not (x and y and z) then
    emf.log("juke box: a Juke Box was placed, but the event has no position: not kept")
    return
  end
  local key = string.format("%.1f,%.1f,%.1f", x, y, z)
  boxes()[key] = { x = x, y = y, z = z, station = STATIONS[1].id, playing = true, vol = 0.6, pos0 = 0, clock0 = os.clock(), gen = 0, misses = 0 }
  S.dirty = true
  emf.log(string.format("juke box: placed at %s by player %s", key, tostring(e.ownerId)))
end

-- A player's change: { op = "station"|"play"|"stop"|"skip"|"vol", k = box key, st = station, v = volume }.
local function handle(world, player, msg)
  local b = msg.k and boxes()[msg.k]
  if not b then return end
  local ok, px, py, pz = pcall(world.position, world, player)
  if not (ok and px and dist(px, py, pz, b.x, b.y, b.z) <= CONTROL_M) then return end
  local now = os.clock()
  if msg.op == "station" and playlist(tostring(msg.st)) then
    b.station, b.pos0, b.clock0 = tostring(msg.st), 0, now
  elseif msg.op == "play" then
    b.playing, b.clock0 = true, now
  elseif msg.op == "stop" then
    b.pos0, b.playing = box_pos(b), false
  elseif msg.op == "skip" then
    local list = playlist(b.station)
    if not list then return end
    local i, _, round = song_at(list, box_pos(b))
    local start = round * list.total
    for j = 1, i do start = start + list.songs[j].seconds end
    b.pos0, b.clock0 = start, now
  elseif msg.op == "vol" and tonumber(msg.v) then
    b.vol = math.max(0, math.min(1, math.floor(tonumber(msg.v) * 10 + 0.5) / 10))
  else
    return
  end
  b.gen = (b.gen or 0) + 1
  S.dirty = true
  emf.log(string.format("juke box: player %d: %s at %s", player, msg.op, msg.k))
end

-- ---- the player's game ----
local C = {
  boxes = {},      -- key -> { x, y, z, st, pl, v, pos0, clock0, g }
  open = nil,      -- the box the window is for
  near = nil,      -- the box within NEAR_M (the notice)
  next_look = 0,
  beat = 0, next_beat = 0,
  playing = nil,   -- { id, file, vol } as last written
}

receive = function(world, data)
  local ok, msg = pcall(emf.json.decode, data)
  if not (ok and type(msg) == "table" and msg.op == "boxes" and type(msg.list) == "table") then return end
  local now = os.clock()
  local got = {}
  for _, b in ipairs(msg.list) do
    if type(b) == "table" and b.k then
      got[b.k] = { x = tonumber(b.x), y = tonumber(b.y), z = tonumber(b.z), st = b.st, pl = b.pl == true,
        v = tonumber(b.v) or 0, pos0 = tonumber(b.pos) or 0, clock0 = now, g = tonumber(b.g) or 0 }
    end
  end
  C.boxes = got
end

local function client_pos(b)
  return b.pl and b.pos0 + (os.clock() - b.clock0) or b.pos0
end

local function to_server(msg)
  if kit.is_host() and S.world then
    handle(S.world, emf.local_player(), msg)
  else
    pcall(emf.net.send, CHANNEL, emf.json.encode(msg))
  end
end

-- Writes jukebox_play.dat for FlameKit Native: the box heard loudest, or "stop".
local function write_play(text)
  local f = emf.dir and io.open(emf.dir .. "\\jukebox_play.dat", "w")
  if not f then return end
  f:write(text)
  f:close()
end

local function music(world, px, py, pz)
  local best, best_vol, best_key = nil, 0, nil
  for key, b in pairs(C.boxes) do
    if b.pl and b.x then
      local d = dist(px, py, pz, b.x, b.y, b.z)
      local fall = d <= FULL_M and 1 or d >= HEAR_M and 0 or (1 - (d - FULL_M) / (HEAR_M - FULL_M)) ^ 2
      local v = b.v * fall
      if v > best_vol or (not best and d < HEAR_M) then best, best_vol, best_key = b, v, key end
    end
  end
  local line = "stop\n"
  local id, file, list = 0, nil, best and playlist(best.st)
  if list then
    local i, into, round = song_at(list, client_pos(best))
    local h = 0
    for c in best_key:gmatch(".") do h = (h * 31 + c:byte()) % 1000003 end
    id = ((h * 131 + best.g) % 1000000) * 10000000 + (round % 100000) * 100 + i
    file = best.st .. "/" .. list.songs[i].file
    line = string.format("play %d %s %.2f\n", id, file, into)
  end
  local now = os.clock()
  local p = C.playing
  if id == 0 and p and p.id == 0 then return end  -- (stopped and told so: no beats needed)
  local changed = not p or p.id ~= id or math.abs(p.vol - best_vol) > 0.03
  if not changed and now < C.next_beat then return end
  C.next_beat = now + 1
  C.beat = C.beat + 1
  write_play(string.format("beat %d\n%svol %.3f\nend\n", C.beat, line, best_vol))
  if not p or p.id ~= id then
    kit.debug("info", "juke box: %s", file and ("playing " .. file .. string.format(" (volume %.2f)", best_vol)) or "nothing to play")
  end
  C.playing = { id = id, vol = best_vol }
end

local function toggle_window()
  local f = emf.dir and io.open(emf.dir .. "\\ui_jukebox_toggle.request", "w")
  if f then f:write("toggle\n") f:close() end
end

-- E: the window of the box you stand at (and closes it again).
local function on_e(world)
  if not C.near and not C.open then return end
  if C.near then C.open = C.near end
  toggle_window()
end

-- ---- the feature ----
function F.setup(k)
  kit = k
  players.setup(k)
  local ok = emf.net.channel(CHANNEL, {
    version = 1, to = "both", max = 8192, per_10s = 40,
    on_server = kit.guard(F, function(world, from, data)
      if type(from) ~= "table" or not from.player or from.player == 0 then return end
      local okd, msg = pcall(emf.json.decode, data)
      if okd and type(msg) == "table" then handle(world, from.player, msg) end
    end, "a Juke Box change from a player"),
    on_player = kit.guard(F, function(world, from, data) receive(world, data) end, "the Juke Boxes from the server"),
  })
  if not ok then emf.log("juke box: the channel " .. CHANNEL .. " was refused: no Juke Box music") end
  local okr = require("core.game_events").on("BuildingPlaceEvent", function(world, e) pcall(on_place, world, e) end)
  if not okr then emf.log("juke box: BuildingPlaceEvent cannot be heard: a placed Juke Box is not noticed") end
  pcall(emf.on_player_joined, function() S.next_send = 0 end)
  local okk = pcall(emf.on_key, "E", kit.guard(F, on_e, "the Juke Box's E"), "client")
  if not okk then emf.log("juke box: the E key cannot be heard: no Juke Box window") end
end

function F.tick(world)
  S.world = world
  boxes()
  local now = os.clock()
  if S.scan then
    scan_step(world)
  elseif now >= S.next_check then
    S.next_check = now + CHECK_S
    check_boxes(world)
    scan_start(world)
  end
  if S.dirty or now >= S.next_send then
    if S.dirty then save() end
    S.dirty = false
    S.next_send = now + RESEND_S
    send_all(world)
  end
end

function F.client_tick(world)
  local now = os.clock()
  if now < C.next_look then return end
  C.next_look = now + 0.25
  local me = emf.local_player()
  local ok, px, py, pz = pcall(world.position, world, me)
  if not (ok and px) then return end
  local near, nd = nil, NEAR_M
  for key, b in pairs(C.boxes) do
    if b.x then
      local d = dist(px, py, pz, b.x, b.y, b.z)
      if d <= nd then near, nd = key, d end
    end
  end
  if near ~= C.near then
    C.near = near
    if near then kit.notice("jukebox.near", "Juke Box: press E for its menu", "8cd2ff", nil, { noted = true })
    else kit.notice("jukebox.near") end
  end
  music(world, px, py, pz)
end

-- The Juke Box window: what plays, the stations, Play / Stop / Next song, the volume.
function F.window_rows(world)
  local b = C.open and C.boxes[C.open]
  if not b then return { { heading = "Juke Box" }, { text = "This Juke Box is gone.", dim = true } } end
  local list = playlist(b.st)
  local rows = { { heading = "Juke Box" } }
  if list then
    local i, into = song_at(list, client_pos(b))
    local s = list.songs[i]
    rows[#rows + 1] = { text = string.format("%s %s  (%d:%02d / %d:%02d)", b.pl and "Playing:" or "Stopped:", s.title,
      math.floor(into / 60), math.floor(into % 60), math.floor(s.seconds / 60), math.floor(s.seconds % 60)) }
  end
  rows[#rows + 1] = { label = true, text = "Station" }
  for _, st in ipairs(STATIONS) do
    rows[#rows + 1] = { button = "st:" .. st.id, text = st.name, selected = b.st == st.id, same_line = true }
  end
  rows[#rows + 1] = { button = b.pl and "stop" or "play", text = b.pl and "Stop" or "Play" }
  rows[#rows + 1] = { button = "skip", text = "Next song", same_line = true }
  rows[#rows + 1] = { label = true, text = string.format("Volume %d%%", math.floor(b.v * 100 + 0.5)) }
  rows[#rows + 1] = { button = "down", text = "-", same_line = true, disabled = b.v <= 0 }
  rows[#rows + 1] = { button = "up", text = "+", same_line = true, disabled = b.v >= 1 }
  return rows
end

function F.window_click(world, key)
  local b = C.open and C.boxes[C.open]
  if not b then return end
  local st = key:match("^st:(.+)$")
  if st then to_server({ op = "station", k = C.open, st = st })
  elseif key == "play" or key == "stop" or key == "skip" then to_server({ op = key, k = C.open })
  elseif key == "up" or key == "down" then
    to_server({ op = "vol", k = C.open, v = b.v + (key == "up" and VOLUME_STEP or -VOLUME_STEP) })
  end
end

-- (for the tests)
F._song_at = song_at

return F
