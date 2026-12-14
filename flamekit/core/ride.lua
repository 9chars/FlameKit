-- core/ride.lua (0.15.721): carrying a player with something FlameKit moves (on the server), shared by
-- features/fly_test.lua (its flights, 0.15.682-720 its own carry()) and features/ship.lua (the ships).
--
-- ride.move(world, who, dx, dy, dz, dt, way): moves player `who` by (dx, dy, dz) m done in dt s.
--   way "pos": his CurrentTransform position only.
--   way "net" (fly_test 0.15.684, owner 08:23 / 09:40 "it wasn't bound to the structure"): also his
--     NetworkMovementVelocity {speed, direction}, with which his game guesses where he is between updates: the move's
--     speed added to his own (what this wrote last step taken out again, if the game has not written his own since).
--   way "all": "net" and his LastTransform too.
-- ride.off(world, who): he is off it: the move's speed out of his NetworkMovementVelocity again (if still ours).
-- Errors (a part missing) go to the caller (pcall).

local M = {}
local SCALE = 2 ^ 32  -- the game's position unit per metre

local written = {}  -- who -> { vx, vy, vz (what was written), ax, ay, az (the move's part) }

local function net_speed(n)
  return n.direction.x * n.speed, n.direction.y * n.speed, n.direction.z * n.speed
end

local function set_speed(n, vx, vy, vz)
  local sp = math.sqrt(vx * vx + vy * vy + vz * vz)
  n.speed = sp
  if sp > 1e-6 then n.direction.x, n.direction.y, n.direction.z = vx / sp, vy / sp, vz / sp end
end

function M.move(world, who, dx, dy, dz, dt, way)
  local mx, my, mz = math.floor(dx * SCALE), math.floor(dy * SCALE), math.floor(dz * SCALE)
  local p = world:get("CurrentTransform", who).transform.position
  p.x, p.y, p.z = p.x + mx, p.y + my, p.z + mz
  if way == "net" or way == "all" then
    local n = world:get("NetworkMovementVelocity", who)
    local ox, oy, oz = net_speed(n)
    local w = written[who]
    if w and math.abs(ox - w[1]) < 1e-3 and math.abs(oy - w[2]) < 1e-3 and math.abs(oz - w[3]) < 1e-3 then
      ox, oy, oz = ox - w[4], oy - w[5], oz - w[6]
    end
    local ax, ay, az = dx / dt, dy / dt, dz / dt
    local vx, vy, vz = ox + ax, oy + ay, oz + az
    set_speed(n, vx, vy, vz)
    written[who] = { vx, vy, vz, ax, ay, az }
  else
    written[who] = nil
  end
  if way == "all" then
    local l = world:get("LastTransform", who).transform.position
    l.x, l.y, l.z = l.x + mx, l.y + my, l.z + mz
  end
end

function M.off(world, who)
  local w = written[who]
  if not w then return end
  written[who] = nil
  pcall(function()
    local n = world:get("NetworkMovementVelocity", who)
    local ox, oy, oz = net_speed(n)
    if math.abs(ox - w[1]) < 1e-3 and math.abs(oy - w[2]) < 1e-3 and math.abs(oz - w[3]) < 1e-3 then
      set_speed(n, ox - w[4], oy - w[5], oz - w[6])
    end
  end)
end

return M
