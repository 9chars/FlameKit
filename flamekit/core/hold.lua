-- core/hold.lua (0.15.724): in the player's own game, FlameKit's moving structures (a ship's cubes; a fly test's
-- pieces) are drawn as one rigid thing at an even pace. Replaces fly_test's smoothing (0.15.710-712, rule 0n).
--
-- Why (owner 2026-12-14 07:59 "the blocks fly apart like the screen shot when it moves", 08:01 "they all come back
-- together into one piece again" when it stops; 08:14 with each cube's NetworkMovementVelocity set (0.15.722) "blocks
-- still fly a apart"): every cube is its own entity and its updates reach the player's game at their own times, and
-- 0.15.710-712's smoothing drew only some of them (those it found, 68 to 97 of the ship's 87; his log 08:08) 3 ticks
-- late. Here one pose (place and turn) of the whole structure is worked out from all its pieces' updates, and every
-- piece is drawn from it.
--
-- HOW, each step of his game (hold.step(world), called by features/ship.lua's client_tick):
--   PIECES: entities with ScaleComponent, ModelComponent and RenderTransform within NEAR m of him (looked for a part
--     each step: SCAN_STEP entities), not players. Each one's updates are kept by their tick (RenderTransform
--     interpolationNewestTick; interpolationTarget = that update: place, turn about y).
--   THE REFERENCE: the one kept while it is there, else the piece he stands on (MovementCollider attachment), else a
--     moving piece.
--   RIGID: a piece's place in the reference's frame (its update less the pose at that update's tick, between two
--     known poses) that stays within 5 cm over two of its updates, with the same turn: it moves with the reference.
--     Others are left to the game.
--   THE POSE at a tick: the reference's own update, or any rigid piece's update less its place in the frame.
--   DRAWING: a drawing tick D LAG ticks behind the newest pose, moved on evenly (fly_test 0.15.710's way); the pose at
--     D (between the poses around it; on at the last pace for at most 2 gaps) and every rigid piece and the reference
--     drawn there (RenderTransform transform, interpolationSource and interpolationTarget: 0.15.712 found the engine
--     has already taken the step's update and worked out the drawn transform before FlameKit's step). He, standing on
--     one, is drawn at his place on it (his newest update less the pose at its tick) at the drawn pose.
--   Only while the structure moves (a pose change in the last STILL ticks, and a new pose in the last QUIET s: the
--     server sends nothing for a piece that stopped); a still one is the game's.
-- Only the drawing changes: CurrentTransform (where things are, what is stood on) stays the server's.

local M = {}
local SCALE = 2 ^ 32
local LAG = 3          -- ticks behind the newest pose
local SCAN_STEP = 400
local NEAR = 80        -- m
local KEEP = 12        -- updates kept per piece
local STILL = 30       -- ticks without a pose change: still
local RIGID_M = 0.05
local QUIET = 0.3      -- s without a new pose: stopped

local S = { pieces = {}, scan = nil, scan_at = -1, ref = nil, poses = {}, D = nil, rate = 2, lastN = nil,
            me_raw = nil, said = {} }
M._S = S  -- (tests)

local function say(key, text)
  if S.said[key] then return end
  S.said[key] = true
  emf.log("hold: " .. text)
end

local function has(world, comp, id)
  local ok, v = pcall(world.get, world, comp, id)
  return ok and v ~= nil
end

local function yaw_of(q) return 2 * math.atan(q.y, q.w) end

local function wrap(a)
  while a > math.pi do a = a - 2 * math.pi end
  while a < -math.pi do a = a + 2 * math.pi end
  return a
end

-- the frame of a pose: world offset (dx, dz) of a place (lx, lz) in it, and back (the server's ship.lua to_world)
local function rot(yaw, lx, lz)
  local c, s = math.cos(yaw), math.sin(yaw)
  return lx * c + lz * s, -lx * s + lz * c
end
local function unrot(yaw, dx, dz)
  local c, s = math.cos(yaw), math.sin(yaw)
  return dx * c - dz * s, dx * s + dz * c
end

local function scan(world, now, me, mx, mz)
  if not S.scan then
    if now < S.scan_at then return end
    local ok, list = pcall(world.entities, world)
    if not ok or type(list) ~= "table" then
      S.scan_at = now + 1
      say("list", "the world's entities cannot be listed here: " .. tostring(list))
      return
    end
    S.scan = { list = list, i = 0, found = {} }
  end
  local sc = S.scan
  local last = math.min(#sc.list, sc.i + SCAN_STEP)
  for k = sc.i + 1, last do
    local id = sc.list[k]
    if id ~= me and id > 0x3ff then  -- (players are 1..0x3ff)
      local ok, r = pcall(world.get, world, "RenderTransform", id)
      if ok and r then
        local p = r.interpolationTarget.position
        if math.abs(p.x / SCALE - mx) < NEAR and math.abs(p.z / SCALE - mz) < NEAR
            and has(world, "ScaleComponent", id) and has(world, "ModelComponent", id) then
          sc.found[id] = S.pieces[id] or { samples = {} }
        end
      end
    end
  end
  sc.i = last
  if last < #sc.list then return end
  S.pieces, S.scan, S.scan_at = sc.found, nil, now + 0.5
end

-- this step's update of each piece, kept by its tick
local function read(world)
  local N
  for id, pc in pairs(S.pieces) do
    local ok, r = pcall(world.get, world, "RenderTransform", id)
    if ok and r then
      pc.r = r
      local t = r.interpolationNewestTick
      local sm = pc.samples
      if t and (#sm == 0 or t > sm[#sm].t) then
        local p, q = r.interpolationTarget.position, r.interpolationTarget.orientation
        sm[#sm + 1] = { t = t, x = p.x / SCALE, y = p.y / SCALE, z = p.z / SCALE, yaw = yaw_of(q) }
        if #sm > KEEP then table.remove(sm, 1) end
      end
      if t and (not N or t > N) then N = t end
    else
      S.pieces[id] = nil
      if S.ref == id then S.ref = nil end
    end
  end
  return N
end

local function at(sm, t)  -- a piece's update at tick t, or nil
  for k = #sm, 1, -1 do
    if sm[k].t == t then return sm[k] end
    if sm[k].t < t then return nil end
  end
end

local function moving(pc)
  local sm = pc.samples
  local n = #sm
  if n < 2 then return false end
  local a, b = sm[n - 1], sm[n]
  return a.x ~= b.x or a.y ~= b.y or a.z ~= b.z or a.yaw ~= b.yaw
end

local function pick_ref(under)
  if S.ref and S.pieces[S.ref] then return end  -- (kept while it is there: a new one starts the poses over)
  S.ref, S.poses, S.D = nil, {}, nil
  if under ~= 0 and S.pieces[under] then S.ref = under end
  for id, pc in pairs(S.pieces) do
    pc.off = nil
    if not S.ref and moving(pc) then S.ref = id end
  end
end

-- the reference's pose at each tick: its own update, or a rigid piece's less its place
local function poses(ref)
  local P = S.poses
  for _, s in ipairs(ref.samples) do P[s.t] = { x = s.x, y = s.y, z = s.z, yaw = s.yaw } end
  for id, pc in pairs(S.pieces) do
    local o = pc.off
    if id ~= S.ref and o and o.steady >= 1 then
      for _, s in ipairs(pc.samples) do
        if not P[s.t] then
          local dx, dz = rot(s.yaw, o.x, o.z)
          P[s.t] = { x = s.x - dx, y = s.y - o.y, z = s.z - dz, yaw = s.yaw }
        end
      end
    end
  end
  local ticks = {}
  for t in pairs(P) do ticks[#ticks + 1] = t end
  table.sort(ticks)
  while #ticks > 24 do P[table.remove(ticks, 1)] = nil end
  return ticks
end

local function between(ticks, t)  -- the pose at tick t between two poses, or nil
  local P, n = S.poses, #ticks
  if n == 0 or t < ticks[1] or t > ticks[n] then return nil end
  for k = 1, n do
    if ticks[k] == t then return P[t] end
    if ticks[k] > t then
      local a, b = P[ticks[k - 1]], P[ticks[k]]
      local f = (t - ticks[k - 1]) / (ticks[k] - ticks[k - 1])
      return { x = a.x + (b.x - a.x) * f, y = a.y + (b.y - a.y) * f, z = a.z + (b.z - a.z) * f, yaw = a.yaw + wrap(b.yaw - a.yaw) * f }
    end
  end
end

-- each piece's place in the reference's frame (its newest update less the pose at that tick: updates of different
-- pieces come with different ticks), and whether it stays
local function offsets(ticks)
  for id, pc in pairs(S.pieces) do
    if id ~= S.ref then
      local sm = pc.samples
      for k = #sm, 1, -1 do
        local a = sm[k]
        if pc.off and a.t <= pc.off.t then break end
        local b = between(ticks, a.t)
        if b then
          local same_turn = math.abs(wrap(a.yaw - b.yaw)) < 0.01
          local lx, lz = unrot(b.yaw, a.x - b.x, a.z - b.z)
          local ly = a.y - b.y
          local o = pc.off
          if o and same_turn and math.abs(o.x - lx) < RIGID_M and math.abs(o.y - ly) < RIGID_M and math.abs(o.z - lz) < RIGID_M then
            o.steady, o.t = o.steady + 1, a.t
          else
            pc.off = { x = lx, y = ly, z = lz, t = a.t, steady = same_turn and 0 or -1 }
          end
          break
        end
      end
    end
  end
end

local function pose_at(ticks, D)
  local P, n = S.poses, #ticks
  if n == 0 then return nil end
  if D <= ticks[1] then return P[ticks[1]] end
  for k = 2, n do
    if D <= ticks[k] then
      local a, b = P[ticks[k - 1]], P[ticks[k]]
      local f = (D - ticks[k - 1]) / (ticks[k] - ticks[k - 1])
      return { x = a.x + (b.x - a.x) * f, y = a.y + (b.y - a.y) * f, z = a.z + (b.z - a.z) * f, yaw = a.yaw + wrap(b.yaw - a.yaw) * f }
    end
  end
  if n >= 2 then  -- past the newest: on at the last pace (at most 2 gaps)
    local a, b = P[ticks[n - 1]], P[ticks[n]]
    local f = math.min((D - ticks[n]) / (ticks[n] - ticks[n - 1]), 2)
    return { x = b.x + (b.x - a.x) * f, y = b.y + (b.y - a.y) * f, z = b.z + (b.z - a.z) * f, yaw = b.yaw + wrap(b.yaw - a.yaw) * f }
  end
  return P[ticks[n]]
end

local function still(ticks)
  local n = #ticks
  if n < 2 then return true end
  local P = S.poses
  local b = P[ticks[n]]
  for k = n - 1, 1, -1 do
    if ticks[n] - ticks[k] > STILL then break end
    local a = P[ticks[k]]
    if math.abs(a.x - b.x) > 1e-4 or math.abs(a.y - b.y) > 1e-4 or math.abs(a.z - b.z) > 1e-4 or math.abs(wrap(a.yaw - b.yaw)) > 1e-5 then
      return false
    end
  end
  return ticks[n] - ticks[1] >= STILL or n >= 24
end

local function write(r, x, y, z, yaw)
  local qy, qw = math.sin(yaw / 2), math.cos(yaw / 2)
  local X, Y, Z = math.floor(x * SCALE), math.floor(y * SCALE), math.floor(z * SCALE)
  for _, t in ipairs({ r.transform, r.interpolationSource, r.interpolationTarget }) do
    t.position.x, t.position.y, t.position.z = X, Y, Z
    t.orientation.x, t.orientation.y, t.orientation.z, t.orientation.w = 0, qy, 0, qw
  end
end

function M.step(world)
  if not emf.local_player then return end
  local me = emf.local_player()
  if not me then return end
  local now = os.clock()
  local mx, my, mz
  local okm, mr = pcall(world.get, world, "RenderTransform", me)
  if okm and mr then
    local p = mr.interpolationTarget.position
    mx, mz = p.x / SCALE, p.z / SCALE
    local t = mr.interpolationNewestTick
    if t and (not S.me_raw or t > S.me_raw.t) then S.me_raw = { t = t, x = p.x, y = p.y, z = p.z } end
  else
    return
  end
  scan(world, now, me, mx, mz)
  local N = read(world)
  if not N then return end
  local under = 0
  pcall(function()
    local r = world:get("MovementCollider", me).results
    if r.m_isSet then under = r.m_value.attachmentEntityId end
  end)
  pick_ref(under)
  local ref = S.ref and S.pieces[S.ref]
  if not ref then return end
  offsets(poses(ref))
  local ticks = poses(ref)
  local Np = ticks[#ticks]
  if Np and Np ~= S.newest then S.newest, S.newest_at = Np, now end
  if still(ticks) or now - (S.newest_at or now) > QUIET then S.D = nil return end
  if S.lastN and Np > S.lastN then S.rate = S.rate * 0.95 + (Np - S.lastN) * 0.05 end
  S.lastN = Np
  if not S.D or math.abs(Np - LAG - S.D) > 12 then S.D = Np - LAG
  else S.D = S.D + S.rate + 0.1 * ((Np - LAG) - (S.D + S.rate)) end
  local pose = pose_at(ticks, S.D)
  if not pose then return end
  local n, on = 0, false
  for id, pc in pairs(S.pieces) do
    local o = pc.off
    local x, y, z
    if id == S.ref then x, y, z = pose.x, pose.y, pose.z
    elseif o and o.steady >= 1 and pc.r then
      local dx, dz = rot(pose.yaw, o.x, o.z)
      x, y, z = pose.x + dx, pose.y + o.y, pose.z + dz
    end
    if x and pc.r then
      pcall(write, pc.r, x, y, z, pose.yaw)
      n = n + 1
      if id == under then on = true end
    end
  end
  local pm = on and S.me_raw and pose_at(ticks, S.me_raw.t)
  if pm then  -- him, on it: his place on it (his newest update less the pose at its tick) drawn at the pose
    pcall(function()
      local lx, lz = unrot(pm.yaw, S.me_raw.x / SCALE - pm.x, S.me_raw.z / SCALE - pm.z)
      local dx, dz = rot(pose.yaw, lx, lz)
      local X = math.floor((pose.x + dx) * SCALE)
      local Y = math.floor((pose.y + S.me_raw.y / SCALE - pm.y) * SCALE)
      local Z = math.floor((pose.z + dz) * SCALE)
      for _, f in ipairs({ mr.transform.position, mr.interpolationSource.position, mr.interpolationTarget.position }) do
        f.x, f.y, f.z = X, Y, Z
      end
    end)
  end
  if n ~= S.n_said and (S.n_says or 0) < 12 then
    S.n_said, S.n_says = n, (S.n_says or 0) + 1
    emf.log(string.format("hold: %d pieces drawn as one (of %d near), drawing %.1f ticks behind, %.2f ticks a step", n, (function()
      local c = 0 for _ in pairs(S.pieces) do c = c + 1 end return c end)(), Np - S.D, S.rate))
  end
end

return M
