-- features/monster_bars.lua (0.15.593): every monster near the player gets its name, level and a red health bar over
-- it, drawn in FlameKit's overlay (emf.marker: core_markers.cpp, the world markers layer), following it.
-- Owner 2026-12-04 16:52 "it would be nice is ALL monsters had this hovering above them with their name, not just raid
-- monsters"; 17:10 (the game's own bar still faded when its server time was kept fresh, 0.15.592) "can't you just do an
-- overlay instead".
--
-- In the player's own game (client_tick), from the player's world (what the game shows him):
--  - every SCAN_S seconds a walk over the world's entities, SCAN_BATCH a step (no hitch): a monster is an entity with
--    NetworkLevel and NetworkHealth whose kind FlameKit can name (core/monster_print + monster_names: its arsenal or
--    animation graph), not a player (CharacterSetup) and not tame (IsTame), within RANGE m;
--  - every UPDATE_S seconds each such monster's marker: "<name>  Lv <level>", a red bar of its health (NetworkHealth),
--    no shape, no distance; a dead (0 health) or far one is taken off.
-- Logged: the first walk ("monster bars: N entities, N with a level, N monsters named, N near").

local print_ = require("core.monster_print")

local F = { id = "monster_bars", title = "Monster bars" }

local RANGE = 50        -- metres: a monster farther away has no bar
local SCAN_S = 1.0      -- a new walk over the entities every second
local SCAN_BATCH = 1500 -- entities looked at a step
local UPDATE_S = 0.25   -- the bars' health and level
local HEIGHT = 2.4      -- metres above the monster's feet
local COLOUR = 0xd23232ff

local C = { walk = nil, found = {}, near = {}, marks = {}, scan_at = -10, upd_at = -10, names = {}, said = false }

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

-- One step of the walk over the entities: the monsters near the player go into C.found
local function walk_step(world, px, py, pz)
  local w = C.walk
  local stop = math.min(#w.ids, w.i + SCAN_BATCH - 1)
  for i = w.i, stop do
    local id = w.ids[i]
    if id ~= w.me and get(world, "NetworkLevel", id) then
      w.leveled = w.leveled + 1
      if get(world, "NetworkHealth", id) and not get(world, "CharacterSetup", id) and not get(world, "IsTame", id) then
        local name = name_of(world, id, w.names)
        if name then
          w.named = w.named + 1
          local okp, x, y, z = pcall(world.position, world, id)
          if okp and x and (x - px) ^ 2 + (y - py) ^ 2 + (z - pz) ^ 2 <= RANGE * RANGE then
            w.found[id] = name
            w.near = w.near + 1
          end
        end
      end
    end
  end
  w.i = stop + 1
  if w.i > #w.ids then
    C.near = w.found
    C.names = w.names
    if not C.said then
      C.said = true
      emf.log(string.format("monster bars: the first walk: %d entities, %d with a level, %d monsters named, %d within %d m",
        #w.ids, w.leveled, w.named, w.near, RANGE))
    end
    C.walk = nil
  end
end

local function take_off(id)
  pcall(emf.remove_marker, "mb" .. id)
  C.marks[id] = nil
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
      C.walk = { ids = ids, i = 1, me = me, found = {}, names = {}, leveled = 0, named = 0, near = 0 }
      walk_step(world, px, py, pz)
    end
  end
  if now - C.upd_at < UPDATE_S then return end
  C.upd_at = now
  for id in pairs(C.marks) do  -- gone from the near list: off
    if not C.near[id] then take_off(id) end
  end
  for id, name in pairs(C.near) do
    local hp = get(world, "NetworkHealth", id)
    local cur, max = tonumber(field(hp, "health")), tonumber(field(hp, "healthMax"))
    local lv = tonumber(field(get(world, "NetworkLevel", id), "level"))
    local okq, x, y, z = pcall(world.position, world, id)
    local far = not (okq and x) or (x - px) ^ 2 + (y - py) ^ 2 + (z - pz) ^ 2 > RANGE * RANGE
    if not (cur and max and max > 0) or cur <= 0 or far then
      if C.marks[id] then take_off(id) end
      C.near[id] = nil
    else
      local share = math.floor(cur / max * 100 + 0.5) / 100
      local text = lv and lv > 0 and string.format("%s  Lv %d", name, lv) or name
      local m = C.marks[id]
      if not m or m.share ~= share or m.text ~= text then
        local ok = pcall(emf.marker, "mb" .. id, { entity = id, height = HEIGHT, text = text, colour = COLOUR, shape = "none",
          bar = share, distance = false, max_distance = RANGE })
        if ok then C.marks[id] = { share = share, text = text } end
      end
    end
  end
end

F._state = C
return F
