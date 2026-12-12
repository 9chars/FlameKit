-- features/jukebox.lua: the Juke Box (0.15.659).
--
-- (owner 2026-12-11 13:00 "I'd like to try an add a unique item into the game called a "Juke Box". You would be able to
-- pick from different kinds of music: Christmas, Classical, Techno, Rock, Dance, etc. How near you are to it determines
-- how loud it is, but it could have a volume setting to. Interactive with an E menu?"; who hears it: "Everyone nearby";
-- the music: "Make original music, but use as much royalty public free material as you can. Primarily focus on
-- Christmas classics station.")
--
-- THE ITEM: Prop_JukeBox_FK, made by FlameKit Native (custom_blocks.cpp, a placed object: a copy of the small Prayer
-- Beacon with its own name, description and recipe). A placed one is an entity whose UsedItem is that item.
--
-- THE SERVER (F.tick, the world you host or the dedicated server) keeps every Juke Box: where it is, its station,
-- playing or not, its volume and where in the station's songs it is. Kept in jukebox.json (kit.store). Neither placing
-- one from the bag nor taking it up sends an event: THE SWEEP (below) finds every Juke Box entity, and a box whose
-- entity is gone is forgotten. Every player
-- gets the list on the channel jukebox (on a change, at a join and every RESEND_S as a time check). A player
-- within CONTROL_M of a box changes it through the same channel.
--
-- THE GAME'S E (0.15.660, owner 2026-12-11 16:21 "I just want it to be an E menu"): the server puts FlameKit's offer
-- on every box (emf.offer with takes_e: core_offers.cpp takes the game's own Pick Up / Dismantle off it; the prompt
-- says "E Juke Box", FlameKit Native's own text VERB). A player's E comes back to the server, which tells that player's
-- game to open the window. The window's Pick Up puts the box back into the bag.
--
-- THE PLAYER'S GAME: the Juke Box menu (0.15.661 in the game's style: F.window_rows through features/native_ui.lua
-- menu_lines to FlameKit Native's GameMenuLayer). The music (F.client_tick): the box heard loudest
-- (its volume times the distance: full within FULL_M, nothing beyond HEAR_M) goes to jukebox_play.dat, which FlameKit
-- Native plays (fk_audio.cpp: the file's lines are explained there). Everyone near the same box hears the same place in
-- the same song: the server sends where each box is in its songs, and each game counts on from there.
--
-- THE MUSIC: emf\mods\flamekit\music\<station>\playlist.txt: "<file>\t<seconds>\t<title>" per song, in order; the OGG
-- files beside it. Original arrangements of public domain carols, rendered with CC0 instrument samples (VSCO 2 CE) and
-- the GeneralUser GS sound font's sleigh bells (HANDOFF: the Juke Box).
--
-- THE RADIO (0.15.674, owner 2026-12-12 11:52 "instead of downloading music files into the mod, is there anyway to just
-- stream it?", 11:56 "I would try #2 first"): a station with a `stream` is a live internet radio station (MP3 over
-- HTTPS). Nothing to count: everyone near the box hears the station as it is now (a few seconds apart). Each game plays
-- it itself (FlameKit Native, fk_audio.cpp: the "radio" line of jukebox_play.dat) and says what is on the air in
-- jukebox_now.dat, which the menu shows. No Next Song: a station plays what it plays.

local F = { id = "jukebox", title = "Music Orb" }  -- (owner 2026-12-12 10:19 "lets rename Juke Box" to "Music Orb"": what players see; the ids stay)

local kit
local players = require("core.players")

local ITEM = "Prop_JukeBox_FK"
local CHANNEL = "jukebox"
-- (owner 2026-12-12 11:45 picked Classical, Techno and Dance; 11:56 as internet radio; 12:20 "the live channels are
-- good. what about adding one for rock and one for country? are there no live channels for Christmas music?". Each was
-- tried from the owner's PC: MP3 over HTTPS, the song titles sent, no sign-up. Radio Swiss Classic: Swiss public radio,
-- no ads; Technolovers TECHNO and Intense Radio "We love Dance": listed for any player in the radio-browser.info
-- directory; 181.FM (Virginia, USA; short station breaks): The Eagle (classic rock), Kickin' Country, Christmas Classics;
-- 12:27 "can you also find streams for Jazz, Reggae, Rap": Radio Swiss Jazz (Swiss public radio, no ads), "0 N - Reggae
-- on Radio" (0nlineradio, Germany), 181.FM The Beat (hip hop and R&B, clean versions). 181.FM's own Reggae Roots address
-- played its Top 40 channel when tried, so not that one.)
local STATIONS = {
  { id = "christmas", name = "Christmas" },
  { id = "xmasradio", name = "Christmas Radio", stream = "https://listen.181fm.com/181-xtraditional_128k.mp3" },
  { id = "classical", name = "Classical", stream = "https://stream.srg-ssr.ch/srgssr/rsc_de/mp3/128" },
  { id = "jazz", name = "Jazz", stream = "https://stream.srg-ssr.ch/srgssr/rsj/mp3/128" },
  { id = "rock", name = "Rock", stream = "https://listen.181fm.com/181-eagle_128k.mp3" },
  { id = "country", name = "Country", stream = "https://listen.181fm.com/181-kickincountry_128k.mp3" },
  { id = "reggae", name = "Reggae", stream = "https://0n-reggae.radionetz.de/0n-reggae.mp3" },
  { id = "rap", name = "Rap", stream = "https://listen.181fm.com/181-beat_128k.mp3" },
  { id = "techno", name = "Techno", stream = "https://stream.technolovers.fm/techno" },
  { id = "dance", name = "Dance", stream = "https://secure.live-streams.nl/main" },
}
local LOADED_M = 48       -- the world around a box is loaded while a player is this near (the server streams it)
local MOVED_M = 0.5       -- a saved box (before a restart) is the Juke Box entity found within this of its place
local SCAN_BUDGET = 0.02  -- seconds of entity walk per step
local CHECK_S = 2         -- the known boxes' entities looked at every this many seconds
local SWEEP_S = 5         -- a new sweep this long after the last one ended
local RESEND_S = 30       -- every player gets the list again (the time check)
local CONTROL_M = 8       -- how near a player must be to change a box (and the menu shuts beyond it)
local OFFER_M = 6         -- the E prompt shows within this
local VERB = 0xf2f937e1   -- "Music Orb": FlameKit Native's own text (custom_blocks.cpp kMenuTexts, GUID a7c41e3b-...)
local FULL_M = 4          -- full volume within this
local HEAR_M = 40         -- nothing beyond this
local VOLUME_STEP = 0.1
local DEFAULT_VOLUME = 0.4  -- a new box (owner 2026-12-11 16:46 "maybe default volume to 40% ?")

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

local function station(id)
  for _, s in ipairs(STATIONS) do if s.id == id then return s end end
  return nil
end

local function station_name(id)
  local s = station(id)
  return s and s.name or id
end

-- Whether a station can be played: a radio station always, one of our own when its songs are there.
local function playable(id)
  local s = station(id)
  return s ~= nil and (s.stream ~= nil or playlist(id) ~= nil)
end

-- The number a radio station goes by in jukebox_play.dat and jukebox_now.dat (the same for every box on it: walking
-- from one such box to the next, the station plays on).
local function radio_id(stream)
  local h = 0
  for c in stream:gmatch(".") do h = (h * 31 + c:byte()) % 1000003 end
  return 8000000000000000 + h
end

local function dist(ax, ay, az, bx, by, bz)
  return math.sqrt((ax - bx) ^ 2 + (ay - by) ^ 2 + (az - bz) ^ 2)
end

-- ---- the server ----
local S = {
  boxes = nil,     -- key -> { x, y, z, station, playing, vol, pos0, clock0, gen, ent }
  world = nil,     -- the server world of the last step (a game you host: the player's clicks go straight to it)
  scan = nil,      -- { ids, i, found = { entity -> {x, y, z} } } the sweep under way
  next_check = 0,
  next_sweep = 0,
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
          vol = tonumber(b.vol) or DEFAULT_VOLUME, pos0 = tonumber(b.pos) or 0, clock0 = os.clock(), gen = 0 }
      end
    end
  end
  return S.boxes
end

-- A box as the players' games get it (in the list, and with an E).
local function box_message(key, b)
  return { k = key, x = b.x, y = b.y, z = b.z, st = b.station, pl = b.playing, v = b.vol, pos = box_pos(b), g = b.gen }
end

local function list_message()
  local list = {}
  for key, b in pairs(boxes()) do list[#list + 1] = box_message(key, b) end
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

-- The item a placed entity was made from (its UsedItem), or nil.
local function used_item(world, id)
  local ok, u = pcall(world.get, world, "UsedItem", id)
  if not (ok and u ~= nil) then return nil end
  local okv, v = pcall(function() return u.itemId end)
  if okv and type(v) ~= "number" then okv, v = pcall(function() return v.value end) end
  return okv and tonumber(v) or nil
end

local function forget(key, why)
  boxes()[key] = nil
  S.dirty = true
  emf.log("juke box: the box at " .. key .. " is forgotten: " .. why)
end

-- Whether a player is within `r` of box `b` (the world there is loaded: a missing entity then means it is gone).
local function player_near(world, b, r)
  for _, id in ipairs(players.ids(world)) do
    local ok, x, y, z = pcall(world.position, world, id)
    if ok and x and dist(x, y, z, b.x, b.y, b.z) <= r then return true end
  end
  return false
end

-- A box whose entity is not there: gone (picked up, broken) when a player is near; only unloaded (17:12: the server
-- streams the world around the players) when none is: kept, found again by the next sweep that sees it.
local function lost(world, key, b, why)
  if player_near(world, b, LOADED_M) then
    forget(key, why)
  elseif b.ent then
    b.ent, b.offered = nil, nil
    emf.log("juke box: the box at " .. key .. " is out of the loaded world (no player near): kept")
  end
end

-- The game's E on a box: FlameKit's offer (see THE GAME'S E); `b.offered` once it was asked for.
local function open_for(world, player, ent)
  for key, b in pairs(boxes()) do
    if b.ent == ent then
      -- (0.15.669) the box comes with it: the menu shows it at once, even before the next list arrives
      local text = emf.json.encode({ op = "open", k = key, b = box_message(key, b) })
      if player == emf.local_player() and kit.is_host() then receive(world, text)
      else pcall(emf.net.send_to, world, player, CHANNEL, text) end
      emf.log(string.format("juke box: player %d pressed E on the box at %s", player, key))
      return
    end
  end
end

local function offer(world, b)
  local ok, res = pcall(emf.offer, world, b.ent, { verb = VERB, takes_e = true, range = OFFER_M },
    function(w, player, ent) open_for(w, player, ent) end)
  b.offered = ok and res == true
  if not b.offered then
    emf.log(string.format("juke box: the E prompt could not be put on entity %d (%s)", b.ent, tostring(ok and res or res)))
  end
end

-- THE SWEEP: every placed Juke Box is an entity whose UsedItem is the Juke Box item (2026-12-11 16:28: placing it from
-- the bag sends no BuildingPlaceEvent, and no event tells of its removal). A walk over the world's entities (SCAN_BUDGET
-- a step) every SWEEP_S finds them all: a new one is a new box, a saved one (from before a restart) is found again by
-- its place, a box whose entity is not there any more is forgotten.
local function sweep_start(world)
  S.item = S.item or require("core.items").id(ITEM)
  if not S.item then  -- (FlameKit Native adds the item while the world loads: asked again every 2 s; said once after a minute)
    S.no_item_since = S.no_item_since or os.clock()
    if not S.no_item_said and os.clock() - S.no_item_since > 60 then
      S.no_item_said = true
      emf.log("juke box: the item " .. ITEM .. " is not in this game: no Juke Boxes")
    end
    S.next_sweep = os.clock() + 2
    return
  end
  local ok, ids = pcall(world.entities, world)
  if not (ok and type(ids) == "table" and #ids > 0) then  -- (16:46: the first step after a start has no entities yet:
    S.next_sweep = os.clock() + 2                         -- a sweep then forgot the saved box, its settings with it)
    return
  end
  S.scan = { ids = ids, i = 1, found = {} }
end

local function sweep_done(world, found)
  local known = {}
  for key, b in pairs(boxes()) do
    if b.ent then
      if found[b.ent] then known[b.ent] = true else lost(world, key, b, "its entity " .. b.ent .. " is gone") end
    end
  end
  for ent, p in pairs(found) do
    if not known[ent] then
      local match
      for key, b in pairs(boxes()) do
        if not b.ent and dist(p[1], p[2], p[3], b.x, b.y, b.z) <= MOVED_M then match = key end
      end
      if match then
        boxes()[match].ent, boxes()[match].misses = ent, 0
        emf.log(string.format("juke box: the box at %s is entity %d again", match, ent))
        offer(world, boxes()[match])
      else
        local key = string.format("%.1f,%.1f,%.1f", p[1], p[2], p[3])
        boxes()[key] = { x = p[1], y = p[2], z = p[3], station = STATIONS[1].id, playing = true, vol = DEFAULT_VOLUME, pos0 = 0,
          clock0 = os.clock(), gen = 0, ent = ent }
        S.dirty = true
        emf.log(string.format("juke box: a new box at %s (entity %d)", key, ent))
        offer(world, boxes()[key])
      end
    end
  end
  for key, b in pairs(boxes()) do  -- a saved box not found: gone only where the world is loaded, after two sweeps
    if not b.ent and player_near(world, b, LOADED_M) then
      b.misses = (b.misses or 0) + 1
      if b.misses >= 2 then forget(key, "no Juke Box stands there any more") end
    end
  end
end

local function sweep_step(world)
  local sc = S.scan
  local stop = os.clock() + SCAN_BUDGET
  while sc.i <= #sc.ids and os.clock() < stop do
    local id = sc.ids[sc.i]
    sc.i = sc.i + 1
    local u = used_item(world, id)
    if u then sc.used = (sc.used or 0) + 1 end
    if u == S.item then
      local ok, x, y, z = pcall(world.position, world, id)
      if ok and x then sc.found[id] = { x, y, z } end
    end
  end
  if sc.i <= #sc.ids then return end
  S.scan = nil
  S.next_sweep = os.clock() + SWEEP_S
  local n = 0
  for _ in pairs(sc.found) do n = n + 1 end
  local line = string.format("%d entities, %d of them made from an item, %d Juke Box(es) (item 0x%08x)", #sc.ids, sc.used or 0, n, S.item)
  if line:gsub("^%d+ entities, %d+", "") ~= (S.last_sweep or ""):gsub("^%d+ entities, %d+", "") then
    emf.log("juke box: sweep: " .. line)
  end
  S.last_sweep = line
  sweep_done(world, sc.found)
end

-- Each known box's entity still a Juke Box (CHECK_S, between sweeps): a picked up one stops at once.
local function check_boxes(world)
  for key, b in pairs(boxes()) do
    if b.ent and used_item(world, b.ent) ~= S.item then
      lost(world, key, b, "its entity " .. b.ent .. " is gone")
    elseif b.ent then
      local ok, on = pcall(emf.offered, world, b.ent)
      if not (ok and on) then offer(world, b) end  -- (dropped, or refused before: asked again)
    end
  end
end

-- A player's change: { op = "station"|"play"|"stop"|"skip"|"vol", k = box key, st = station, v = volume }.
local function handle(world, player, msg)
  local b = msg.k and boxes()[msg.k]
  if not b then return end
  local ok, px, py, pz = pcall(world.position, world, player)
  if not (ok and px and dist(px, py, pz, b.x, b.y, b.z) <= CONTROL_M) then return end
  local now = os.clock()
  if msg.op == "station" and playable(tostring(msg.st)) then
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
  elseif msg.op == "pickup" then  -- the window's Pick Up: the box goes, the Juke Box into the player's bag
    if not b.ent then return end
    local okd = pcall(emf.destroy, world, b.ent)
    if not okd then emf.log("juke box: the box at " .. msg.k .. " could not be taken up") return end
    boxes()[msg.k] = nil
    S.dirty = true
    pcall(require("core.receive").to_bag, world, player, S.item, 1, nil, function(_, added)
      if (tonumber(added) or 0) < 1 then emf.log("juke box: player " .. player .. "'s bag took no Juke Box (full?)") end
    end)
    emf.log(string.format("juke box: player %d took up the box at %s", player, msg.k))
    return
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
  next_look = 0,
  beat = 0, next_beat = 0,
  playing = nil,   -- { id, file, vol } as last written
}

-- A box from the server's message (box_message), as the player's game keeps it.
local function box_of(b, now)
  return { x = tonumber(b.x), y = tonumber(b.y), z = tonumber(b.z), st = b.st, pl = b.pl == true, v = tonumber(b.v) or 0,
    pos0 = tonumber(b.pos) or 0, clock0 = now, g = tonumber(b.g) or 0 }
end

receive = function(world, data)
  local ok, msg = pcall(emf.json.decode, data)
  if ok and type(msg) == "table" and msg.op == "open" and msg.k then  -- the game's E on a box (THE GAME'S E)
    C.open = msg.k
    if type(msg.b) == "table" then C.boxes[msg.k] = box_of(msg.b, os.clock()) end
    require("features.native_ui").toggle_window(world, "jbx")  -- (the menu's file first, then the request)
    return
  end
  if not (ok and type(msg) == "table" and msg.op == "boxes" and type(msg.list) == "table") then return end
  local now = os.clock()
  local got = {}
  for _, b in ipairs(msg.list) do
    if type(b) == "table" and b.k then got[b.k] = box_of(b, now) end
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
  local st = best and station(best.st)
  local id, file, list = 0, nil, best and not (st and st.stream) and playlist(best.st)
  if st and st.stream then
    id, file = radio_id(st.stream), st.stream
    line = string.format("radio %d %s\n", id, file)
  elseif list then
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
end

function F.tick(world)
  S.world = world
  boxes()
  local now = os.clock()
  if S.scan then
    sweep_step(world)
  elseif now >= S.next_sweep then
    sweep_start(world)
  end
  if now >= S.next_check then
    S.next_check = now + CHECK_S
    if S.item then check_boxes(world) end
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
  -- (0.15.670, owner 2026-12-12 10:17 "the menu should disappear on its own also if you walk to far away") the menu is
  -- for its box only as far as the server takes changes from (CONTROL_M): beyond, it is for no box, so its rows say
  -- close (window_rows) and the menu shuts; walking back does not open it again (that is the next E).
  local open = C.open and C.boxes[C.open]
  if open and dist(px, py, pz, open.x, open.y, open.z) > CONTROL_M then C.open = nil end
  music(world, px, py, pz)
end

-- What FlameKit Native says is on the air (jukebox_now.dat, see THE RADIO) for the radio station `id`: { state, title }, or
-- nil when it is not playing that station. Read at most once a second.
local now_cache = { at = -1 }
local function on_air(id)
  local t = os.clock()
  if t - now_cache.at >= 1 then
    now_cache = { at = t }
    local f = emf.dir and io.open(emf.dir .. "\\jukebox_now.dat", "r")
    if f then
      local text = f:read("a") or ""
      f:close()
      if text:find("\nend\n$") then
        now_cache.id = tonumber(text:match("^radio (%d+)\n"))
        now_cache.state = text:match("\nstate (%a+)\n")
        now_cache.title = text:match("\ntitle ([^\n]*)\n") or ""
      end
    end
  end
  if now_cache.id ~= id then return nil end
  return { state = now_cache.state, title = now_cache.title }
end

-- The Juke Box menu (0.15.661: in the game's style, features/native_ui.lua menu_lines): what plays and how far, then
-- Play or Stop, Next Song (our own songs only), the station, the volume (A / D) and Pick Up.
function F.window_rows(world)
  local b = C.open and C.boxes[C.open]
  if not b then return { close = true, title = "Music Orb" } end
  local st = station(b.st)
  local list = not (st and st.stream) and playlist(b.st)
  local m = { title = "MUSIC ORB", subtitle = station_name(b.st) .. " Station", caption = "NOW PLAYING" }
  if st and st.stream then
    m.caption = b.pl and "LIVE RADIO" or "STOPPED"
    local now = b.pl and on_air(radio_id(st.stream))
    m.value = not b.pl and "" or not now and "Tuning in..." or now.state == "lost" and "Signal lost, tuning in again..."
      or now.state == "tuning" and "Tuning in..." or now.title ~= "" and now.title or "On the air"
  elseif list then
    local i, into = song_at(list, client_pos(b))
    local s = list.songs[i]
    m.caption = b.pl and "NOW PLAYING" or "STOPPED"
    m.value = s.title
    m.progress = into / s.seconds
    m.progress_text = string.format("%d:%02d / %d:%02d", math.floor(into / 60), math.floor(into % 60), math.floor(s.seconds / 60),
      math.floor(s.seconds % 60))
  end
  m.options = { { key = b.pl and "stop" or "play", text = b.pl and "Stop" or "Play", icon = b.pl and "stop" or "play" } }
  if not (st and st.stream) then m.options[#m.options + 1] = { key = "skip", text = "Next Song", icon = "next" } end
  m.options[#m.options + 1] = { key = "station", text = "Station: " .. station_name(b.st), icon = "station" }
  m.options[#m.options + 1] = { key = "vol", text = string.format("Volume  %d%%", math.floor(b.v * 100 + 0.5)), icon = "volume",
    bar = b.v, adjust = true }
  m.options[#m.options + 1] = { key = "pickup", text = "Pick Up", icon = "pickup" }
  return m
end

-- A use in the menu (`typed`: "-" or "+" for the volume's A / D).
function F.window_click(world, key, typed)
  local b = C.open and C.boxes[C.open]
  if not b then return end
  if key == "station" then  -- the next station that can be played
    local at = 1
    for i, st in ipairs(STATIONS) do if st.id == b.st then at = i end end
    for k = 1, #STATIONS do
      local st = STATIONS[(at + k - 1) % #STATIONS + 1]
      if playable(st.id) then
        if st.id ~= b.st then to_server({ op = "station", k = C.open, st = st.id }) end
        return
      end
    end
  elseif key == "pickup" then
    to_server({ op = key, k = C.open })  -- (the menu closes by itself: its box goes)
  elseif key == "play" or key == "stop" or key == "skip" then to_server({ op = key, k = C.open })
  elseif key == "vol" and (typed == "-" or typed == "+") then
    to_server({ op = "vol", k = C.open, v = b.v + (typed == "+" and VOLUME_STEP or -VOLUME_STEP) })
  end
end

-- (for the tests)
F._song_at = song_at

return F
