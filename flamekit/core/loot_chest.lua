-- core/loot_chest.lua (0.15.154, owner: "all other loot that drops needs to go into a large chest that you spawn and
-- store there"; "if a chest becomes full, you spawn another chest"): loot stored in storage chests FlameKit spawns.
-- (0.15.155, owner: players run around, "put it into the next nearest chest. even chests spawned from other player
-- kills could be used") loot goes into the nearest of FlameKit's chests that is not full, anyone's, within NEAR_M of
-- where the loot comes from; none there: a new chest at that spot. A chest a put did not fit into counts as full from
-- then on, and the rest goes into the next one. A chest is removed only once it was used and is empty again (owner: "the
-- chest cant despawn until the users get a chance to empty it"). Spawned entities are not saved by the game (EMF
-- re_villages.md): a server restart loses the chests.
-- (0.15.160) No tag on the chest any more: a chest spawned with a ScaleComponent (0.15.157-0.15.159) refused every put
-- ("put_items: the game refused a request (error 0x15)"). FlameKit remembers its chests in loot_chests.dat instead (with
-- the server session, so a restart's new entities are never taken for old chests), and a new chest gets PUT_WAIT steps
-- before the first put, with RETRIES tries, instead of being taken as full at once (that made a second chest).
-- Shared core code (HANDOFF rule 0b): any feature may use it; it uses no feature.

local M = {}

-- 0.15.154's Prop_Decoration_T4_Storage_56 looked like "a magical chest designed to be used inside a base" (owner);
-- 0.15.157's treasure chest (Base_LootChest_Animgraph2_Random) refused every put.
M.CHEST = "0c667e7e-0fbd-4cb9-b58d-c3a20df7eaec"  -- Prop_Decoration_T5_Storage_40_Chest (40 slots)
M.NEAR_M = 50
M.MAX_CHESTS = 100  -- all owners together
local PUT_WAIT = 30  -- steps (0.5 s) between a chest's spawn and the first put into it
local RETRIES = 3    -- a refused put into a chest under 5 s old is tried again this often before the chest counts as full
local FILE = "loot_chests.dat"
-- (0.15.185, owner: "drop it down to 15 minutes if the timer starts when the last item enters the chest") a chest goes,
-- with what is still in it, KEEP_S after the last item was put into it
M.KEEP_S = 15 * 60
-- (0.15.166, owner: "make the chests glow ... to make them stand out") an effect on each chest's spot, removed with it;
-- untested what it looks like
-- (0.15.168, owner: the chest was "not glowing": VFX_SubEntity_Prop_Light_Source_Glow, 04f1fbc2-..., shows nothing on
-- its own) the game's grave flame, seen working on loot in 0.15.152
M.GLOW = "2c2c4511-0173-40ee-85a3-2f9383d14b72"  -- VFX_SubEntity_Player_LootCorpse_Tombstone_Flame

local chests = {}   -- chest id -> { x, y, z, born = os.time(), step, filled = true once items were in it, full = true }
local count = 0
local steps = 0
local pending = {}  -- puts waiting for a new chest: { at, chest, item, n, got, opts, x, y, z, done, again, tries }
local loaded = false

-- The file the loot chests are kept in (beside the Lua part).
local function path() return emf.dir .. "\\" .. FILE end

-- (0.15.165, owner: "those chests took damage during the fight ... set not to take damage") an EMF hit rule per chest
-- cancels every hit on it (lua.md "Hits": `to` = an entity id). EMF allows 64 rules for the whole script (PvP and the
-- test monsters use some), so at most GUARD_MAX chests are protected at once; the rule goes with the chest.
local GUARD_MAX = 24
local guarded = 0
-- Gives chest `id` an EMF hit rule that cancels every hit on it (at most GUARD_MAX chests).
local function guard(id)
  local c = chests[id]
  if not c or c.rule or guarded >= GUARD_MAX then return end
  local ok, r = pcall(emf.hit_rule, { to = id, cancel = true })
  if ok and r then c.rule, guarded = r, guarded + 1
  else emf.log("loot chest: no hit rule for chest " .. tostring(id) .. " (" .. tostring(r) .. "): it can be damaged") end
end
-- Takes a chest's hit rule away.
local function unguard(c)
  if c and c.rule then pcall(emf.hit_rule_remove, c.rule) c.rule, guarded = nil, guarded - 1 end
end

-- Writes the loot chests (id, place, filled, age, glow) to the file, with this server run's session.
local function save()
  local f = io.open(path(), "w")
  if not f then return end
  f:write("session ", tostring(emf.session()), "\n")
  for id, c in pairs(chests) do
    f:write(string.format("%d %.2f %.2f %.2f %d %d %d %d\n", id, c.x, c.y, c.z, c.filled and 1 or 0, c.born or 0, c.fx or 0,
      c.last_put or 0))
  end
  f:close()
end

-- Reads the loot chests back after a reload of the Lua part (only those of this server run).
local function load(world)
  loaded = true
  local f = io.open(path(), "r")
  if not f then return end
  local first = f:read("*l")
  if first ~= "session " .. tostring(emf.session()) then f:close() return end  -- another server run: those are gone
  local n = 0
  for line in f:lines() do
    local id, x, y, z, filled, born, fx, last_put = line:match("^(%d+) (%S+) (%S+) (%S+) (%d) (%d+) ?(%d*) ?(%d*)")
    id = tonumber(id)
    if id and not chests[id] then
      local okp, px = pcall(world.position, world, id)
      if okp and px then
        chests[id] = { x = tonumber(x), y = tonumber(y), z = tonumber(z), filled = filled == "1", born = tonumber(born),
                       fx = tonumber(fx) ~= 0 and tonumber(fx) or nil,
                       last_put = tonumber(last_put) ~= 0 and tonumber(last_put) or nil }
        count, n = count + 1, n + 1
        guard(id)  -- a reload took the script's hit rules away
      end
    end
  end
  f:close()
  if n > 0 then emf.log(string.format("loot chest: %d chest(s) known again after a reload", n)) end
end

-- An item id from an id or an item name.
local function item_id(item)
  if type(item) == "string" then
    local ok, id = pcall(emf.item, item)
    return ok and id or nil
  end
  return item
end

-- Spawns a loot chest (M.CHEST) at x, y, z, guarded and with its glow; the chest's id, or nil (refused or too many).
local function spawn_chest(world, x, y, z)
  if count >= M.MAX_CHESTS then return nil end
  -- (2026-12-02, owner 21:23 "a lot of old orphaned treasure chests with loot in them some empty ... stuck on the map")
  -- on game build 1313305 the world's save KEEPS spawned entities (seen with the companions' chests the same day), and
  -- after a restart FlameKit no longer knows them (another session): the chest and its glow carry the game's DoNotSave
  -- (what its own monster loot piles carry), so the save leaves them out, as before the update
  local ok, id = pcall(emf.spawn, world, M.CHEST, x, y, z, { DoNotSave = {} })
  if not ok or not id or id == 0 then
    emf.log("loot chest: the chest with DoNotSave was refused (" .. tostring(id) .. "): spawned without it")
    ok, id = pcall(emf.spawn, world, M.CHEST, x, y, z)
  end
  if not ok or not id or id == 0 then
    emf.log("loot chest: the game refused a chest (" .. tostring(id) .. ")")
    return nil
  end
  chests[id], count = { x = x, y = y, z = z, born = os.time(), step = steps }, count + 1
  guard(id)
  local okf, fx = pcall(emf.spawn, world, M.GLOW, x, y + 0.5, z, { DoNotSave = {} })
  if not okf or not fx or fx == 0 then okf, fx = pcall(emf.spawn, world, M.GLOW, x, y + 0.5, z) end
  if okf and fx and fx ~= 0 then chests[id].fx = fx else emf.log("loot chest: the glow was refused (" .. tostring(fx) .. ")") end
  save()
  return id
end

-- (0.15.164, owner: "make sure it doesnt put a new chest on top of the previously spawned chests") a new chest's spot:
-- the first of rings of spots around the loot's place (1.5 m, then 3, 4.5, 6 m out, 8 spots each) that is at least
-- APART m from every chest FlameKit knows. FlameKit knows only its own chests, not what players built there.
local APART = 2.5
-- A spot near x, z at least APART m from every other loot chest (rings 1.5 m apart); 7.5 m away when all are taken.
local function free_spot(x, z)
  for r = 1, 4 do
    local dist = 1.5 * r
    for k = 0, 7 do
      local a = k * math.pi / 4
      local sx, sz = x + math.cos(a) * dist, z + math.sin(a) * dist
      local ok = true
      for _, c in pairs(chests) do
        if (c.x - sx) ^ 2 + (c.z - sz) ^ 2 < APART * APART then ok = false break end
      end
      if ok then return sx, sz end
    end
  end
  return x + 7.5, z  -- every spot taken: beyond the last ring
end

-- The loot chest to put loot in near x, y, z: the nearest one that is not full within NEAR_M, else a new one.
local function chest_for(world, x, y, z)
  local best, bd = nil, M.NEAR_M * M.NEAR_M
  for id, c in pairs(chests) do
    local d = (c.x - x) ^ 2 + (c.z - z) ^ 2
    if not c.full and d <= bd then best, bd = id, d end
  end
  if best then return best end
  local sx, sz = free_spot(x, z)
  return spawn_chest(world, sx, y, sz)
end

local into  -- below

-- one put into p.chest; what does not fit goes on to the next chest (once); a fresh chest is given RETRIES tries first
into = function(world, p)
  local chest = p.chest
  if not chest then
    emf.log("loot chest: no chest for the loot (" .. tostring(p.n) .. " of item " .. tostring(p.item) .. " lost)")
    if p.done then p.done(p.got) end
    return
  end
  local c = chests[chest]
  if c and c.step and steps - c.step < PUT_WAIT then  -- a new chest: its inventory is set up a moment later
    p.at = c.step + PUT_WAIT
    pending[#pending + 1] = p
    return
  end
  local ok = pcall(emf.put, world, chest, p.item, p.n, function(w, added)
    added = tonumber(added) or 0
    local cc = chests[chest]
    if added > 0 and cc then cc.filled, cc.last_put = true, os.time() save() end  -- (0.15.185) the 15 minutes start again
    if added >= p.n then
      if p.done then p.done(p.got + added, chest) end
      return
    end
    p.got, p.n = p.got + added, p.n - added
    if added == 0 and cc and os.time() - (cc.born or 0) < 5 and p.tries < RETRIES then
      p.tries, p.at = p.tries + 1, steps + PUT_WAIT  -- a fresh chest refused: try again in a moment
      pending[#pending + 1] = p
    elseif p.again then
      if cc then cc.full = true end
      p.again, p.tries, p.chest = false, 0, chest_for(w, p.x, p.y, p.z)  -- full: the next nearest one, or a new one
      into(w, p)
    else
      emf.log(string.format("loot chest: %d of item %s did not fit anywhere (lost)", p.n, tostring(p.item)))
      if p.done then p.done(p.got, chest) end
    end
  end, p.opts)
  if not ok then
    emf.log("loot chest: emf.put refused")
    if p.done then p.done(p.got) end
  end
end

-- Puts `n` of `item` (id or name) into the nearest chest near x, y, z (`key` is no longer used), with `level` and
-- `rarity` for gear. `done(added, chest)` (optional) after the game answered.
function M.put(world, key, x, y, z, item, n, level, rarity, done)
  if not loaded then load(world) end
  item = item_id(item)
  if not item or not x or (n or 0) <= 0 then if done then done(0) end return end
  into(world, { chest = chest_for(world, x, y, z), item = item, n = n, got = 0, opts = { level = level, rarity = rarity },
                x = x, y = y, z = z, done = done, again = true, tries = 0 })
end

-- Waiting puts, and removal: a chest that was used and is empty again goes (looked at every 2 s; "used" = the game
-- took items into it, or items were seen in it); one that never got items 30 s after it was put there goes too.
-- Whether a removed chest is really gone is checked 2 s later and logged. Call from a feature's server tick.
local removed = {}  -- chest id -> os.time() it was destroyed
-- Every server step: puts waiting loot in; every 120 steps takes chests away that are gone, emptied, never filled within 30 s, or KEEP_S after their last item.
local last_tick = nil  -- (0.15.547) the world step last ticked: Experimental and core/reward_loot.lua both call it
function M.tick(world, bag)
  local okt, t = pcall(world.tick, world)
  if okt and t ~= nil then
    if t == last_tick then return end  -- (0.15.547) once per world step, however many callers
    last_tick = t
  end
  steps = steps + 1
  if not loaded then pcall(load, world) end
  if #pending > 0 then
    local due, keep = {}, {}
    for _, p in ipairs(pending) do if p.at <= steps then due[#due + 1] = p else keep[#keep + 1] = p end end
    pending = keep
    for _, p in ipairs(due) do pcall(into, world, p) end
  end
  if steps % 120 ~= 0 then return end
  local now, changed = os.time(), false
  for id, at in pairs(removed) do
    if now - at >= 2 then
      removed[id] = nil
      local okp, x = pcall(world.position, world, id)
      emf.log(string.format("loot chest: chest %s %s", tostring(id), (okp and x) and "is STILL THERE after emf.destroy" or "is gone"))
    end
  end
  for id, c in pairs(chests) do
    local okp, px = pcall(world.position, world, id)
    local gone = not okp or px == nil
    local n = gone and 0 or #bag.entity_stacks(world, id)
    if n > 0 and not c.filled then c.filled, changed = true, true end
    local never = not c.filled and now - (c.born or now) >= 30
    local old = c.filled and now - (c.last_put or c.born or now) >= M.KEEP_S  -- (0.15.185) 15 min after its last item
    if gone or (c.filled and n == 0) or never or old then
      unguard(c)
      if c.fx then pcall(emf.destroy, world, c.fx) end  -- (0.15.166) its glow goes with it
      chests[id], count, changed = nil, count - 1, true
      if not gone then
        local okd, r = pcall(emf.destroy, world, id)
        removed[id] = now
        emf.log(string.format("loot chest: chest %s %s: destroy %s", tostring(id),
          never and "never got items" or (n > 0 and string.format("%d min after its last item, %d stack(s) still in it", M.KEEP_S // 60, n)) or "empty",
          okd and tostring(r) or ("error " .. tostring(r))))
      else
        emf.log(string.format("loot chest: chest %s gone (removed by the game or a player)", tostring(id)))
      end
    end
  end
  if changed then save() end
end

-- (2026-12-02, owner 21:23 "anyways to clear these out?") The loot chests earlier server runs left (kept by the world's
-- save on 1313305, see spawn_chest). Without M.CHEST's template id to go by, a left chest is told by what FlameKit gave
-- it: a container (InventorySetup; no Health, Faction or PlayerState) with its glow - another entity, no container,
-- 0.5 m straight above its spot (within 0.15 m) - that is none of this run's loot chests. A chest a player built has no
-- entity there. clear = false: only listed in emf_core.log (each with its stacks, glow, DoNotSave and a few components,
-- to check the rule); true: removed, with its glow and what is in it. Returns found, removed, and the lines.
local function comp(world, name, id)
  local ok, v = pcall(world.get, world, name, id)
  return ok and v ~= nil
end
function M.leftovers(world, clear, bag)
  if not loaded then pcall(load, world) end
  local ents = world:entities()
  local mine = {}
  for id, c in pairs(chests) do mine[id] = true if c.fx then mine[c.fx] = true end end
  -- every entity's place, by a coarse cell (1 m), to find what stands 0.5 m above a container
  local cells, pos = {}, {}
  for _, id in ipairs(ents) do
    local okp, x, y, z = pcall(world.position, world, id)
    if okp and x then
      pos[id] = { x, y, z }
      local k = math.floor(x) .. ":" .. math.floor(z)
      local list = cells[k]
      if not list then list = {} cells[k] = list end
      list[#list + 1] = id
    end
  end
  local found, removed, lines = 0, 0, {}
  for _, id in ipairs(ents) do
    local p = pos[id]
    if p and not mine[id] and comp(world, "InventorySetup", id) and not comp(world, "Health", id) and not comp(world, "Faction", id)
      and not comp(world, "PlayerState", id) then
      local glow
      for dx = -1, 1 do
        for dz = -1, 1 do
          for _, o in ipairs(cells[(math.floor(p[1]) + dx) .. ":" .. (math.floor(p[3]) + dz)] or {}) do
            local q = pos[o]
            if o ~= id and not glow and math.abs(q[1] - p[1]) < 0.15 and math.abs(q[3] - p[3]) < 0.15 and math.abs(q[2] - p[2] - 0.5) < 0.15
              and not comp(world, "InventorySetup", o) then glow = o end
          end
        end
      end
      if glow then
        found = found + 1
        local stacks = bag and #bag.entity_stacks(world, id) or -1
        local parts = {}
        for _, c in ipairs({ "DoNotSave", "OwnerRelationship", "SpawnTime", "Destructible", "DismantleOverride", "CustomPlayerString" }) do
          if comp(world, c, id) then parts[#parts + 1] = c end
        end
        local done = ""
        if clear then
          local okd = pcall(emf.destroy, world, id)
          pcall(emf.destroy, world, glow)
          removed = removed + (okd and 1 or 0)
          done = okd and ": removed" or ": could NOT be removed"
        end
        lines[#lines + 1] = string.format("left chest %s at %.1f %.1f %.1f (glow %s), %d stack(s), %s%s", tostring(id), p[1], p[2], p[3],
          tostring(glow), stacks, #parts > 0 and table.concat(parts, " ") or "no DoNotSave / owner / spawn time", done)
      end
    end
  end
  return found, removed, lines
end

-- (2026-12-02 21:35: "list" found 0 with the glow rule) What the containers within `r` m of entity `around` are made of,
-- for the log: each container's components (every component name FlameKit knows, features/npc_fields.lua) and the
-- entities within 1.5 m of it with their offset and components - to tell a left loot chest from a built one.
function M.near(world, around, r, bag)
  local names = {}
  local okn, fields = pcall(require, "features.npc_fields")
  if okn and type(fields) == "table" then for n in pairs(fields) do names[#names + 1] = n end end
  table.sort(names)
  local function comps(id)
    local out = {}
    for _, n in ipairs(names) do if comp(world, n, id) then out[#out + 1] = n end end
    return table.concat(out, " ")
  end
  local ax, ay, az = world:position(around)
  if not ax then return { "no position for entity " .. tostring(around) } end
  local ents, pos = world:entities(), {}
  for _, id in ipairs(ents) do
    local okp, x, y, z = pcall(world.position, world, id)
    if okp and x and (x - ax) ^ 2 + (z - az) ^ 2 <= (r + 2) ^ 2 then pos[id] = { x, y, z } end
  end
  local lines = {}
  for id, p in pairs(pos) do
    if (p[1] - ax) ^ 2 + (p[3] - az) ^ 2 <= r * r and comp(world, "InventorySetup", id) and not comp(world, "Health", id)
      and not comp(world, "PlayerState", id) then
      lines[#lines + 1] = string.format("near: container %d at %.2f %.2f %.2f (%.0f m), %d stack(s)%s: %s", id, p[1], p[2], p[3],
        math.sqrt((p[1] - ax) ^ 2 + (p[3] - az) ^ 2), bag and #bag.entity_stacks(world, id) or -1, chests[id] and " (a loot chest of this run)" or "", comps(id))
      for o, q in pairs(pos) do
        if o ~= id and math.abs(q[1] - p[1]) <= 1.5 and math.abs(q[3] - p[3]) <= 1.5 and math.abs(q[2] - p[2]) <= 3 then
          lines[#lines + 1] = string.format("near:   by it: %d at %+.2f %+.2f %+.2f: %s", o, q[1] - p[1], q[2] - p[2], q[3] - p[3], comps(o))
        end
      end
    end
  end
  return lines
end

-- (0.15.547) Whether entity `id` is one of these loot chests (Spawn Nodes: never a raid monster).
function M.is(id) return id ~= nil and chests[id] ~= nil end

-- (0.15.167) what every loot chest holds, for the log (console "flamekit.chests": item, count, rarity, level)
function M.describe(world, bag)
  local lines = {}
  for id, c in pairs(chests) do
    local parts = {}
    for _, st in ipairs(bag.entity_stacks(world, id)) do
      local okn, name = pcall(emf.item_name, st.item)
      parts[#parts + 1] = string.format("%s x%d rarity %s level %s", okn and name or tostring(st.item), st.count or 0,
        tostring(st.rarity), tostring(st.level))
    end
    lines[#lines + 1] = string.format("chest %s (glow %s): %d stack(s): %s", tostring(id), tostring(c.fx), #parts, table.concat(parts, "; "))
  end
  if #lines == 0 then lines[1] = "no loot chests" end
  return lines
end

return M
