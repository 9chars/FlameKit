-- features/monster_bars.lua (0.15.593): every monster near the player gets its name, level and a red health bar over
-- it, drawn in FlameKit's overlay (emf.marker: core_markers.cpp, the world markers layer), following it.
-- Owner 2026-12-04 16:52 "it would be nice is ALL monsters had this hovering above them with their name, not just raid
-- monsters"; 17:10 (the game's own bar still faded when its server time was kept fresh, 0.15.592) "can't you just do an
-- overlay instead".
--
-- In the player's own game (client_tick), from the player's world (what the game shows him):
--  - every SCAN_S seconds a walk over the world's entities, SCAN_BATCH a step (no hitch): a monster is an entity with
--    NetworkEnemy and health above 0, not a player's (CustomPlayerString), within RANGE m (setting mb_dot_range, 75 by default); its name from its animation
--    graph (core/monster_print + monster_names: the player's game knows no arsenal), else only its level;
--  - every UPDATE_S seconds each such monster's marker: a nameplate (0.15.595): its name over a red bar of its health
--    with "Lvl <level>  health/max" written in it (0.15.596) within PLATE_RANGE m, farther only the red diamond (0.15.603);
--    the name and the bar each have their own switch (mb_name, mb_bar; 0.15.604): both off, only the red diamond;
--    a dead (0 health) or far one is taken off.
-- Logged: the first walk ("monster bars: the first walk: ..."), the first monster without a name (its graph).

local print_ = require("core.monster_print")

-- (0.15.601, owner 18:48 "add a setting under the Settings tab to show FlameKit's Monster HP Bars instead of the in game
-- ones") the switch "Monster HP Bars" (mb_enabled, on by default) in the Settings tab's Features section; off: every
-- nameplate of FlameKit's is taken off (switched_off) and none is made
local F = { id = "monster_bars", title = "Monster HP Bars", enabled_setting = "mb_enabled" }

-- (0.15.603, owner 19:10 "the red dot can stay up to 50m, but the hp bar and name can appear closer like maybe 15 m?")
-- metres: a monster farther away has nothing (its red diamond fades out over the last 15 %)
-- (0.15.608, owner 20:16 "could you make that option configurable and default it to 75?") the setting mb_dot_range
-- ("Red diamond distance", 20-150 m, 75 by default; was 50 fixed), read every UPDATE_S
local RANGE = 75
local RANGE_MIN, RANGE_MAX = 20, 150
local function read_range()
  local ok, v = pcall(emf.setting, "mb_dot_range")
  v = ok and tonumber(v) or 75  -- (mod.json's default)
  RANGE = math.max(RANGE_MIN, math.min(RANGE_MAX, v))
end
local PLATE_RANGE = 15  -- metres: nearer, the whole nameplate; farther, only the red diamond
local PLATE_OUT = 16    -- metres: a nameplate goes back to the diamond only beyond this (no flicker at 15 m)
local SCAN_S = 1.0      -- a new walk over the entities every second
local SCAN_BATCH = 1500 -- entities looked at a step
local UPDATE_S = 0.25   -- the bars' health and level
local HEIGHT = 2.4      -- metres above the monster's feet when it has no UiOffsets (0.15.600)
local COLOUR = 0xd23232ff
-- (0.15.608, owner 20:03 "would you be able to put a green HP bar above pets and companions also in the over lay?") a
-- player's pet or companion (CustomPlayerString: the game's own name label) gets a green bar with its level and health
-- (and its name over it since 0.15.609); setting mb_companions ("Pets and companions", on by default)
local COMP_COLOUR = 0x32c850ff
-- (0.15.609, owner 20:24 "Maybe put its Name label above the HP bar, otherwise it looks good") the companion's name over
-- his green bar, as a monster's: the server sends each player's game the companions' bodies and names (channel
-- mbnames, "<entity>\t<name>" lines, from core/companions: when they change and every 10 s for late joiners)
local NAMES_CHANNEL = "mbnames"  -- (a channel name is a-z 0-9 _ . - only: "flamekit/mbnames" was refused, 20:36)
-- (0.15.610, owner 20:31 "the green HP label is a bit high on the dog and could be lowered closer to the monster
-- companion") a companion's bar this much lower than the game's own bar place (the hound's: 1.8 m -> 1.3 m)
local COMP_LOWER = 0.5
-- (0.15.632, owner 13:45 "would you also be able to add HP bars for players (green like you did for companions) and allow
-- players green diamond in the overlay be seen at unlimited distance? add options to make it configurable") the other
-- players: within the nameplate's distance a green nameplate (name, level and health in the bar, as companions'), farther
-- a green diamond with the name and the distance, out to the setting mb_player_range (0: no limit, the default); setting
-- mb_players (on by default). Name, health and level from the party list the server sends (features/party.lua F.others,
-- with the height since 0.15.632); the marker follows the player's body in this game (NetworkPlayerAttributes, the one
-- nearest the server's place within MATCH_R m), else stands at the server's place (sent twice a second).
local PLAYER_COLOUR = 0x46dc5aff
local MATCH_R = 12
local PLAYER_HEIGHT = 2.2  -- metres over a player's feet (players have no UiOffsets health bar place)
local kit

local C = { walk = nil, found = {}, near = {}, comp = {}, comp_names = {}, names_sent = nil, names_at = -100, marks = {}, scan_at = -10, upd_at = -10, names = {}, heights = {}, said = false,
            bodies = {}, pmarks = {} }  -- (0.15.632) bodies: the other players' bodies in this game; pmarks: their markers by name

local function get(world, comp, id)
  local ok, v = pcall(world.get, world, comp, id)
  if ok then return v end
  return nil
end
local function field(v, k)
  if v == nil then return nil end
  local ok, x = pcall(function() return v[k] end)
  return ok and x or nil
end

-- The monster's name (false: not a monster FlameKit can name). Kept from the last walk for the entities still there (a
-- walk keeps only the ones it saw, so a reused entity id is named again within a walk or two).
local function name_of(world, id, keep)
  local n = C.names[id]
  if n == nil then
    local ok, got = pcall(print_.name, world, id)
    n = ok and got or false
  end
  keep[id] = n
  return n
end

-- (0.15.600, owner 18:36 "how are you picking the height where the bar should be rendered?", 18:37 "yes" to the
-- game's own place) where the game puts its own health bar over this monster: UiOffsets.healthBarOffset (an Offset:
-- localOffset turned with the monster, worldOffset as it is), its height above the monster's place; the local part is
-- scaled with the monster (ScaleComponent.uniformScale). The sideways parts are left out. Each kind's numbers are logged
-- once (to check them against the picture).
local function bar_height(world, id, name)
  local uo = get(world, "UiOffsets", id)
  local hb = field(uo, "healthBarOffset")
  if hb == nil then
    local okt, t = pcall(world.template, world, "UiOffsets", id)
    hb = okt and field(t, "healthBarOffset") or nil
  end
  local ly = tonumber(field(field(hb, "localOffset"), "y"))
  local wy = tonumber(field(field(hb, "worldOffset"), "y"))
  if not (ly or wy) then return HEIGHT end
  local sc = tonumber(field(get(world, "ScaleComponent", id), "uniformScale")) or 1
  if sc <= 0 then sc = 1 end
  local h = (ly or 0) * sc + (wy or 0)
  C.height_said = C.height_said or {}
  local kind = name ~= "" and name or ("monster " .. id)
  if not C.height_said[kind] and (C.height_said.n or 0) < 12 then
    C.height_said[kind] = true
    C.height_said.n = (C.height_said.n or 0) + 1
    emf.log(string.format("monster bars: %s: the game's health bar place: local y %.2f, world y %.2f, scale %.2f -> %.2f m",
      kind, ly or 0, wy or 0, sc, h))
  end
  return h
end

-- One step of the walk over the entities: the monsters near the player go into C.found
local function walk_step(world, px, py, pz)
  local w = C.walk
  local stop = math.min(#w.ids, w.i + SCAN_BATCH - 1)
  for i = w.i, stop do
    local id = w.ids[i]
    -- (0.15.594, the probe of 17:31 in the owner's game) a living monster there: NetworkEnemy (a body keeps it, with
    -- 0 health), health above 0, not a player's (CustomPlayerString: pets and companions)
    if id ~= w.me and get(world, "NetworkPlayerAttributes", id) then w.bodies[#w.bodies + 1] = id end  -- (0.15.632) a player
    local enemy = id ~= w.me and get(world, "NetworkEnemy", id)
    local mine = id ~= w.me and w.comps and get(world, "CustomPlayerString", id) and (enemy or get(world, "NetworkAnimal", id))
    if mine then  -- (0.15.608) a player's pet or companion (a skeleton hound: NetworkEnemy; a pet: NetworkAnimal)
      local hp = get(world, "NetworkHealth", id)
      local cur, max = tonumber(field(hp, "health")), tonumber(field(hp, "healthMax"))
      local okp, x, y, z = pcall(world.position, world, id)
      if okp and x and (x - px) ^ 2 + (y - py) ^ 2 + (z - pz) ^ 2 <= RANGE * RANGE then
        C.comp_said = C.comp_said or { n = 0 }
        if not C.comp_said[id] and C.comp_said.n < 8 then  -- what a companion's health reads (a pet takes no damage)
          C.comp_said[id] = true
          C.comp_said.n = C.comp_said.n + 1
          emf.log(string.format("monster bars: companion %s (%s): health %s / %s%s", tostring(id), enemy and "a monster's body" or "an animal",
            tostring(cur), tostring(max), (cur and max and cur > 0 and max > 0) and "" or ": no bar (no health to show)"))
        end
        if cur and max and cur > 0 and max > 0 then
          w.found[id] = ""
          w.comp[id] = true
          w.heights[id] = C.heights[id] or math.max(0.5, bar_height(world, id, "") - COMP_LOWER)
        end
      end
    elseif enemy then
      w.enemies = w.enemies + 1
      local hp = get(world, "NetworkHealth", id)
      local cur = tonumber(field(hp, "health"))
      if cur and cur > 0 and not get(world, "CustomPlayerString", id) then
        local okp, x, y, z = pcall(world.position, world, id)
        if okp and x and (x - px) ^ 2 + (y - py) ^ 2 + (z - pz) ^ 2 <= RANGE * RANGE then
          local name = name_of(world, id, w.names)
          if name then w.named = w.named + 1 end
          w.found[id] = name or ""
          w.heights[id] = C.heights[id] or bar_height(world, id, name or "")
          w.near = w.near + 1
        end
      end
    end
  end
  w.i = stop + 1
  if w.i > #w.ids then
    C.near = w.found
    C.comp = w.comp
    C.bodies = w.bodies
    C.names = w.names
    C.heights = w.heights
    if not C.said then
      C.said = true
      emf.log(string.format("monster bars: the first walk: %d entities, %d monsters (NetworkEnemy), %d living within %d m, %d of them named",
        #w.ids, w.enemies, w.near, RANGE, w.named))
    end
    C.walk = nil
  end
end

local function take_off(id)
  pcall(emf.remove_marker, "mb" .. id)
  C.marks[id] = nil
end

-- The companions' names from the server's text ("<entity>\t<name>" lines).
local function take_names(text)
  local t = {}
  for id, name in tostring(text):gmatch("(%d+)\t([^\n]*)") do t[tonumber(id)] = name end
  C.comp_names = t
end

function F.setup(k)
  kit = k
  local ok = emf.net.channel(NAMES_CHANNEL, { version = 1, to = "players", max = 4096, per_10s = 30,
    on_player = kit.guard(F, function(world, from, data) take_names(data) end, "the companions' names") })
  if not ok then emf.log("monster bars: the channel " .. NAMES_CHANNEL .. " was refused: no companion names") end
end

-- The server: the companions' bodies and names to every player's game (and to the host's own game directly).
function F.tick(world)
  local now = os.clock()
  if now - (C.names_check or -10) < 2 then return end
  C.names_check = now
  local lines = {}
  for _, c in ipairs(require("core.companions").places()) do
    if c.id and c.name then lines[#lines + 1] = tostring(c.id) .. "\t" .. tostring(c.name):gsub("[\t\n]", " ") end
  end
  table.sort(lines)
  local text = table.concat(lines, "\n")
  if text == C.names_sent and now - C.names_at < 10 then return end
  C.names_sent, C.names_at = text, now
  local me = kit and kit.is_host() and emf.local_player() or nil
  if me then take_names(text) end  -- the host's own game is right here
  local okp, ids = pcall(require("core.players").ids, world)
  for _, pid in ipairs(okp and ids or {}) do
    if pid ~= me then pcall(emf.net.send_to, world, pid, NAMES_CHANNEL, text) end
  end
end

function F.client_tick(world)
  if not emf.marker then return end
  local me = emf.local_player()
  if not me or me == 0 then return end
  local okp, px, py, pz = pcall(world.position, world, me)
  if not (okp and px) then return end
  local now = os.clock()
  if C.walk then
    walk_step(world, px, py, pz)
  elseif now - C.scan_at >= SCAN_S then
    C.scan_at = now
    local oke, ids = pcall(world.entities, world)
    if oke and type(ids) == "table" then
      local okc, sc = pcall(emf.setting, "mb_companions")
      C.walk = { ids = ids, i = 1, me = me, found = {}, comp = {}, comps = not (okc and sc == false), names = {}, heights = {},
                 enemies = 0, named = 0, near = 0, bodies = {} }
      walk_step(world, px, py, pz)
    end
  end
  if now - C.upd_at < UPDATE_S then return end
  C.upd_at = now
  read_range()
  -- (0.15.602, owner 18:59 "an option to show the red dot on monster targets, but hide the HP bar and the name")
  -- (0.15.604, owner 19:21 "split the Name and Level and Health bar into two separate options") the switches mb_name (the
  -- name) and mb_bar (the bar with the level and health in it), both on by default; both off: only the red diamond
  local okn, sn = pcall(emf.setting, "mb_name")
  local okb, sb = pcall(emf.setting, "mb_bar")
  local show_name, show_bar = not (okn and sn == false), not (okb and sb == false)
  for id in pairs(C.marks) do  -- gone from the near list: off
    if not C.near[id] then take_off(id) end
  end
  for id, name in pairs(C.near) do
    local m = C.marks[id]
    local hp = get(world, "NetworkHealth", id)
    local cur, max = tonumber(field(hp, "health")), tonumber(field(hp, "healthMax"))
    local lv = tonumber(field(get(world, "NetworkLevel", id), "level"))
    local okq, x, y, z = pcall(world.position, world, id)
    local d2 = okq and x and (x - px) ^ 2 + (y - py) ^ 2 + (z - pz) ^ 2
    local far = not d2 or d2 > RANGE * RANGE
    if not (cur and max and max > 0) or cur <= 0 or far then
      if C.marks[id] then take_off(id) end
      C.near[id] = nil
    else
      -- (0.15.596, owner 17:53 "put the Level inside the HP bar to save space? like Lvl 45 [2000/2000]") the name alone
      -- above, the level in the bar
      local level = lv and lv > 0 and math.floor(lv) or 0
      local text = name
      local comp = C.comp[id] == true  -- (0.15.608) a pet or companion: green
      if comp then text = C.comp_names[id] or "" end  -- (0.15.609) his name from the server
      if name == "" and not comp then  -- (0.15.603) each kind FlameKit has no name for, once (20 at most), for monster_names_extra.tsv
        local okg, g = pcall(print_.part, world, id, "AnimationGraphResourceComponent2", "animationGraph")
        local key = tostring(okg and g)
        C.unnamed_said = C.unnamed_said or { n = 0 }
        if not C.unnamed_said[key] and C.unnamed_said.n < 20 then
          C.unnamed_said[key] = true
          C.unnamed_said.n = C.unnamed_said.n + 1
          local okp2, mx, my, mz = pcall(world.position, world, id)
          emf.log(string.format("monster bars: no name for monster %s (animation graph %s, level %s, health %s, at %s)", tostring(id), key,
            tostring(lv), tostring(max), okp2 and mx and string.format("%.0f %.0f %.0f", mx, my, mz) or "?"))
        end
      end
      -- (0.15.595, owner 17:42 "a small red bar"; his pick "Bar with HP numbers") a nameplate: the bar with "87 / 120" in it
      -- (0.15.603) the nameplate only within PLATE_RANGE m; one shown keeps it out to PLATE_OUT m
      local lim = (m and m.kind ~= "dot") and PLATE_OUT or PLATE_RANGE
      if not show_name then text = "" end
      local kind = "dot"
      if d2 <= lim * lim and show_bar then kind = "bar"
      elseif d2 <= lim * lim and text ~= "" then kind = "name" end
      cur, max = math.floor(cur + 0.5), math.floor(max + 0.5)
      if not m or m.kind ~= kind or m.text ~= text or m.range ~= RANGE or (kind == "bar" and (m.cur ~= cur or m.max ~= max or m.level ~= level)) then
        local spec = { entity = id, height = C.heights[id] or HEIGHT, colour = comp and COMP_COLOUR or COLOUR, shape = "none",
                       distance = false, max_distance = RANGE }
        if kind == "dot" then
          spec.dot_only = true
        elseif kind == "name" then  -- (0.15.604) the name and its diamond, no bar
          spec.no_bar, spec.text = true, text
        else
          spec.health, spec.health_max, spec.level = cur, max, level
          if text ~= "" then spec.text = text end
        end
        local ok = pcall(emf.marker, "mb" .. id, spec)
        if ok then C.marks[id] = { cur = cur, max = max, text = text, level = level, kind = kind, range = RANGE } end
      end
    end
  end
  F.players(world, px, py, pz, show_name, show_bar)
end

local function player_off(key)
  pcall(emf.remove_marker, "mp" .. key)
  C.pmarks[key] = nil
end

-- (0.15.632) The other players' markers (see PLAYER_COLOUR above): every UPDATE_S, from the party list and the bodies of
-- the last walk. Markers are named by the player's name (one per name).
function F.players(world, px, py, pz, show_name, show_bar)
  local oks, on = pcall(emf.setting, "mb_players")
  local okr, rv = pcall(emf.setting, "mb_player_range")
  local range = math.max(0, tonumber(okr and rv) or 0)  -- 0: no limit
  local okl, list = pcall(function() return require("features.party").others() end)
  list = (oks and on == false or not okl or type(list) ~= "table") and {} or list
  local used, want = {}, {}
  for _, p in ipairs(list) do
    if p.name and p.name ~= "" and p.x and p.z and not want[p.name] then
      -- his body in this game: the nearest player body to the server's place
      local body, bx, by, bz, best = nil, nil, nil, nil, MATCH_R * MATCH_R
      for _, id in ipairs(C.bodies) do
        if not used[id] then
          local okq, x, y, z = pcall(world.position, world, id)
          local d2 = okq and x and (x - p.x) ^ 2 + (z - p.z) ^ 2
          if d2 and d2 <= best then body, bx, by, bz, best = id, x, y, z, d2 end
        end
      end
      if body then used[body] = true end
      local x, y, z = bx or p.x, by or p.y, bz or p.z
      if y then
        local d2 = (x - px) ^ 2 + (y - py) ^ 2 + (z - pz) ^ 2
        local m = C.pmarks[p.name]
        local lim = (m and m.kind ~= "far") and PLATE_OUT or PLATE_RANGE
        local hp, hp_max = tonumber(p.hp) or -1, tonumber(p.hp_max) or -1
        local level = math.max(0, math.floor(tonumber(p.level) or 0))
        local kind = "far"
        if body and d2 <= lim * lim and hp_max > 0 and hp >= 0 then
          kind = show_bar and "bar" or show_name and "name" or "dot"
        end
        if range == 0 or d2 <= range * range then
          want[p.name] = { kind = kind, body = body, x = x, y = y, z = z, hp = math.floor(hp + 0.5), hp_max = math.floor(hp_max + 0.5),
                           level = level, range = range, name = p.name }
        end
      end
    end
  end
  for key in pairs(C.pmarks) do
    if not want[key] then player_off(key) end
  end
  for key, w in pairs(want) do
    local m = C.pmarks[key]
    local moved = not w.body and m and ((m.x - w.x) ^ 2 + (m.y - w.y) ^ 2 + (m.z - w.z) ^ 2 > 0.25)
    if not m or m.kind ~= w.kind or m.body ~= w.body or m.range ~= w.range or moved
        or (w.kind == "bar" and (m.hp ~= w.hp or m.hp_max ~= w.hp_max or m.level ~= w.level)) then
      local spec = { colour = PLAYER_COLOUR, max_distance = w.range }
      if w.body then spec.entity, spec.height = w.body, PLAYER_HEIGHT else spec.x, spec.y, spec.z = w.x, w.y + PLAYER_HEIGHT, w.z end
      if w.kind == "far" then  -- a diamond with the name and the distance
        spec.shape, spec.text, spec.distance = "diamond", w.name, true
      else  -- the nameplate, as a companion's
        spec.shape, spec.distance = "none", false
        if w.kind == "dot" then spec.dot_only = true
        elseif w.kind == "name" then spec.no_bar, spec.text = true, w.name
        else
          spec.health, spec.health_max, spec.level = w.hp, w.hp_max, w.level
          if show_name then spec.text = w.name end
        end
      end
      local ok = pcall(emf.marker, "mp" .. key, spec)
      if ok then C.pmarks[key] = w end
    end
  end
end

-- Switched off: every nameplate off, the walk and the lists forgotten
function F.switched_off()
  for id in pairs(C.marks) do take_off(id) end
  for key in pairs(C.pmarks) do player_off(key) end
  C.walk, C.near, C.comp, C.marks, C.names, C.heights, C.bodies = nil, {}, {}, {}, {}, {}, {}
end

F._state = C
return F
