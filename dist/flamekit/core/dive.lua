-- core/dive.lua (0.15.218..0.15.231): Fast Dive. Used by features/experimental.lua (the "Fast Dive" option); kept
-- apart because experimental.lua is at Lua's limit of 200 top-level locals. Server world only.
--
-- Owner, 2026-11-16: in the air (falling, after a jump or a Super B Jump, or gliding), a quick double tap of forward
-- (W, or the stick pushed forward twice) sends the player straight down, much faster than gravity; no fall damage; on
-- landing the game's own boom. The tap uses the player's tap speed (the same setting as Super B Jump, steps of 1/60 s).
-- Each player's own speed, landing boom (on/off) and free-fall dive altitude (opts).
-- (0.15.621, owner 2026-12-05 10:51 "it can keep the boom effect, but I no longer want any of the code left in that does
-- the blast damage or makes the crater") the landing is the boom only: the craters (the game's TNT, 0.15.218..0.15.246),
-- the boom-only-near-bases rule (core/bases.lua, gone) and the blast's damage to monsters (features/experimental.lua,
-- emf.damage, off since game build 1313305) are removed; they are in git up to 0.15.620.
--
-- Found in the 0.15.218..0.15.225 tests (local server, owner):
-- - The push: one Impulse slot pointing down. Its keepAliveMask must name only states the player is in (the game
--   ended a push naming Jumping, Falling and HangGliding at once within 1/4 s): Falling (32), or HangGliding (37) when
--   gliding. One push for SECONDS, ending at the landing; renewing it every 5 s restarted its speed curve ("janky").
--   80 down: about 60 m/s (the game's own top fall speed is 20 m/s).
-- - From the glider the dive keeps the glider open: a nose dive (owner: "looks pretty good"). Writing the movement
--   state to Falling does not close the glider. Out of the glider the pose stays the game's fall, and the landing is
--   the game's own: a head-first pose and a crouched landing were tried every way FlameKit's Lua can (0.15.223..
--   0.15.230) and dropped (owner, 2026-11-16 13:59). See flamekit_native/notes/MOVEMENT.md before trying again.
-- - Landing: Explosion_Player_WeaponGem_MeteoricDescent: a boom, no crater, no damage (the TNT ones made craters;
--   Explosion_Player_Skill_Shockwave: nothing heard).
-- - MovementCollider.results.groundDistance reads the distance only near the ground (3.4e38 high up): the minimum
--   height only stops a dive just above the ground.

local fall_guard = require("core.fall_guard")

local M = {
  WINDOW = 11,           -- steps: the default tap speed (the player's own comes in opts.window)
  STICK = 0.5,           -- forward on the stick at least this far counts as a press of W
  SPEED = 80,            -- the push down at 1x (the impulse's y, negative)
  SECONDS = 120,         -- one push; from the 2480 m ceiling down at about 60 m/s is about 40 s; it ends at the landing
  MIN_HEIGHT = 0,        -- (0.15.263: 10 m above where the player last stood; 0.15.264, owner: "there should just be no minimum for the glider") 0 = the glider dive and its tip at any height
  LANDING_SHIELD = 1.5,
  RISING = 2,            -- m/s upward (Velocity.y) during a dive: the player pulls up (0.15.247)
  AUTO_ABOVE = 1000,     -- (0.15.248) the game's altitude (metres above sea level): a free fall above it dives by itself (opts.auto; 0 = never)
  AUTO_FALL = 20,        -- metres fallen from the highest point first (not after closing the glider)
  BOOM = "896758dd-f2d5-4e26-89f0-a4856f489e77",  -- the landing boom: Explosion_Player_WeaponGem_MeteoricDescent
  KEEP_FALLING = 1 << 32,
  KEEP_GLIDING = 1 << 37,
  broken = false,
}

local ON_GROUND, IN_AIR, GLIDING = 0, 2, 4
-- A number from any game value (the game's 64-bit numbers come as userdata).
local function n(v) return tonumber(tostring(v)) end

-- forward pressed (W / the stick): the input the player's game sends; the host's own player by the key
local function forward_down(world, entity)
  if emf.local_player and emf.local_player() == entity and emf.key_down then
    return emf.key_down("W") == true
  end
  local inp = world:get("PlayerInput", entity)
  return inp ~= nil and (tonumber(inp.fromClient.movementStick.y) or 0) >= M.STICK
end

-- metres to the ground below, as the game's own movement code keeps it (nil when it cannot be read; huge far up)
function M.ground_distance(world, entity)
  local ok, d = pcall(function()
    local mc = world:get("MovementCollider", entity)
    return mc and mc.results and mc.results.m_value and tonumber(mc.results.m_value.groundDistance)
  end)
  return ok and d or nil
end

-- (0.15.262) how high the player is above the last place they stood or swam (s.ground_y), or nil when not known
function M.above_ground(s, y)
  return y and s.ground_y and y - s.ground_y or nil
end

-- (0.15.267, owner: "the S key doesn't barely put enough pull back to stop the dive... the dive never slows down when
-- I pull back") a cancelled dive also ends its push (slot 1, when it is still the dive's own), so the player is not
-- pulled down at dive speed any more: before, only the blast and the notice were cancelled
local function end_push(world, entity, factor)
  pcall(function()
    local imp = world:get("Impulse", entity)
    local slot = imp and imp.impulses[1]
    local now = world:tick() * 50000000 // 3
    if slot and slot.endTime > now and math.abs((tonumber(slot.impulse.y) or 0) + M.SPEED * (factor or 1)) < 0.01 then
      slot.endTime = now
    end
  end)
end

-- Pushes the player straight down through the game's Impulse component (ending other pushes unless keep_others); false when the player has no Impulse.
local function push_down(world, entity, gliding, factor, keep_others)
  local imp = world:get("Impulse", entity)
  if not imp then return false end
  local now = world:tick() * 50000000 // 3
  if not keep_others then
    for k = 1, 4 do  -- end every push still running (a leap's): straight down, nothing else
      if imp.impulses[k].endTime > now then imp.impulses[k].endTime = now end
    end
  end
  local slot = imp.impulses[1]
  slot.impulse.x, slot.impulse.y, slot.impulse.z = 0, -M.SPEED * factor, 0
  slot.type, slot.startTime, slot.endTime, slot.keepAliveMask = 0, now, now + math.floor(M.SECONDS * 1e9),
    gliding and M.KEEP_GLIDING or M.KEEP_FALLING
  return true
end

-- Spawns the landing boom at x, y, z; the spawned entity or nil.
function M.boom(world, x, y, z)
  local ok, id = pcall(emf.spawn, world, M.BOOM, x, y + 0.2, z)
  if not ok then emf.log("fast dive: the landing boom cannot be spawned (" .. tostring(id) .. ")") end
  return ok and id or nil
end

-- A dive's landing: the boom (when the player has it on), kept off the player for LANDING_SHIELD s.
local function landing(world, entity, s)
  s.landed_with = s.boom and "on" or "off"
  if not s.boom then return end
  local x, y, z = world:position(entity)
  if not x then return end
  if M.LANDING_SHIELD > 0 then
    local ok, rule = pcall(emf.hit_rule, { to = entity, cancel = true })
    if ok and rule then
      M.shields = M.shields or {}
      M.shields[#M.shields + 1] = { rule = rule, until_tick = world:tick() + math.floor(M.LANDING_SHIELD * 60) }
    end
  end
  M.boom(world, x, y, z)
end

-- the shields of earlier landings run out (every step, any player)
function M.tick(world)
  if not M.shields then return end
  local t = world:tick()
  for i = #M.shields, 1, -1 do
    if t >= M.shields[i].until_tick then
      pcall(emf.hit_rule_remove, M.shields[i].rule)
      table.remove(M.shields, i)
    end
  end
end

-- Every server step for each player with Fast Dive on. `s` is that player's own table, `opts` the player's own
-- settings: window (steps), speed (factor), boom (0: no landing boom), auto (the free-fall dive altitude), protected.
-- Returns "dive", "low" (asked for below the minimum height), "landed", "cancel" (pulled up) or nil.
function M.step(world, entity, s, opts)
  if M.broken then return nil end
  opts = opts or {}
  local result
  local ok, err = pcall(function()
    local move = world:get("DynamicLocomotion", entity)
    if not move then return end
    local t = world:tick()
    local st = n(move.state)
    s.st = st  -- (0.15.254) for the glider tip (features/experimental.lua)
    local down = forward_down(world, entity)
    local pressed = down and not s.down
    s.down = down
    local _, y = world:position(entity)
    -- (0.15.254, glider tip) the last height the player stood or swam at: the game knows the ground below only about
    -- 1 m before a landing, so the tip counts the height above this
    if y and (st == ON_GROUND or st == 9 or st == 10) then s.ground_y = y end
    if st == ON_GROUND then
      if s.diving then
        s.diving = nil
        landing(world, entity, s)
        result = "landed"
      end
      s.first, s.top, s.glider_closed, s.was_gliding = nil, nil, nil, nil
      return
    end
    if st ~= IN_AIR and st ~= GLIDING then
      -- (0.15.252, owner: a dive into water kept the notice up and blew up on the next landing, out of the water)
      -- water (swimming 9, under water 10) ends a dive at once: no boom. Other states (sliding on a
      -- slope) keep it: the landing on the ground comes next.
      if s.diving and (st == 9 or st == 10) then
        s.diving = nil
        result = "cancel"
        end_push(world, entity, s.factor)
        s.cancel_why = "landed in water"
      end
      s.first, s.top = nil, nil
      return
    end
    -- (0.15.248) the highest point of this time in the air, and whether the glider was just closed
    if st == GLIDING then
      if not s.was_gliding and not s.diving then s.glider_opened = true end  -- (0.15.254) the glider tip
      s.was_gliding, s.top = true, nil
    elseif s.was_gliding then
      s.was_gliding, s.glider_closed, s.top = nil, true, y
    end
    if y and (not s.top or y > s.top) then s.top = y end
    if s.diving then
      -- (0.15.249, owner: "the impact should kill you", "let the natural fall kill the player", "let the glider dive
      -- bomb survive") only a dive started in the glider keeps the fall short; a free-fall dive lands as the game's own
      -- fall (No Fall Damage and Invincible Mode still protect: features/experimental.lua)
      if s.from_glider then fall_guard.step(world, entity) end
      -- (0.15.251, fall probe: the game takes a fall's start height once, when the fall begins; a Super B Jump leap is a
      -- fall from the takeoff on, so the start stayed at the ground and a 516 m dive landed as a 3 m fall) a free-fall
      -- dive holds the game's fall start at the highest point of this time in the air, so the game's own fall damage
      -- sees the whole drop. Not for a player whose fall is protected (opts.protected: No Fall Damage, Invincible Mode).
      if not s.from_glider and not opts.protected and s.top then
        local fd = world:get("DynamicFallDamage", entity)
        local start = fd and tonumber(fd.fallStartAltitude)
        if start and start < s.top then fd.fallStartAltitude = s.top end
      end
      -- (0.15.248, owner) an automatic dive (free fall) is cancelled only by opening the glider
      if s.auto and st == GLIDING then
        s.diving = nil
        result = "cancel"
        end_push(world, entity, s.factor)
        s.cancel_why = "the glider was opened"
        return
      end
      -- (0.15.247, owner: pulling up while gliding "drops the fast descent" but the blast still came) the dive watches its
      -- own push: when the glider's updraft burst replaced it, or the player climbs (rising), the dive is cancelled:
      -- no boom, and a new dive can start. Closing the glider during a dive is not a pull-up: the push
      -- is put back with the keep-alive of the new state (its old one ended it).
      local glide_now = st == GLIDING
      if glide_now ~= s.dive_gliding then
        s.dive_gliding = glide_now
        push_down(world, entity, glide_now, s.factor, true)
        return
      end
      local imp = world:get("Impulse", entity)
      local slot = imp and imp.impulses[1]
      local now = t * 50000000 // 3
      local mine = slot and slot.endTime > now and math.abs((tonumber(slot.impulse.y) or 0) + M.SPEED * s.factor) < 0.01
      local v = world:get("Velocity", entity)
      local rising = v and (tonumber(v.velocity.y) or 0) > M.RISING
      if not mine or rising then
        s.diving = nil
        result = "cancel"
        end_push(world, entity, s.factor)
        s.cancel_why = not mine and "its push was replaced (the updraft burst)" or "the player rose (climbing)"
      end
      return
    end
    local start, auto = false, false
    if st == GLIDING then
      -- (0.15.248, owner: "the W double tap would really only work while you're gliding") the nose dive
      if not pressed then return end
      local window = opts.window or M.WINDOW
      if not (s.first and t - s.first >= 2 and t - s.first <= window) then
        s.first = t
        return
      end
      s.first = nil
      -- (0.15.263, owner, after 0.15.262 tied it to the free-fall height: back to "at any height") only not within
      -- MIN_HEIGHT m above where the player last stood (M.above_ground; the game's ground distance is known only ~1 m
      -- before a landing, so the old minimum height setting hardly ever worked and is gone)
      local above = M.above_ground(s, y)
      s.ground = above
      if M.MIN_HEIGHT > 0 and above and above < M.MIN_HEIGHT then
        result = "low"
        return
      end
      start = true
    else
      -- (0.15.248, owner: "if you're free falling above a certain height you're going to leave a crater") automatic:
      -- falling above the player's height (the game's altitude, metres above sea level), after a fall of AUTO_FALL m
      -- from the highest point (so jumps and small drops on high ground never start one), or at once when the glider
      -- was just closed (owner: "if you close the glider and you start falling, it should be enough")
      -- (0.15.262 counted it above where the player last stood: a 1000 m tower then needed another 1000 m; 0.15.263,
      -- owner: back to the game's altitude, explained better in the setting's name and tooltip. The ground far below
      -- cannot be measured: the game knows it only ~1 m before a landing, and its ground search looks ~10 m around.)
      local above = opts.auto or M.AUTO_ABOVE
      if not (above and above > 0 and y and y > above) then return end
      local v = world:get("Velocity", entity)
      local falling = v and (tonumber(v.velocity.y) or 0) < -1
      if not falling then return end
      if not (s.glider_closed or (s.top and s.top - y >= M.AUTO_FALL)) then return end
      start, auto = true, true
    end
    if start and push_down(world, entity, st == GLIDING, opts.speed or 1) then
      s.diving, s.from_glider, s.boom = true, st == GLIDING, (opts.boom or 1) ~= 0
      s.factor, s.dive_gliding, s.cancel_why, s.auto, s.glider_closed = opts.speed or 1, st == GLIDING, nil, auto, nil
      s.dive_y = y
      result = "dive"
    end
  end)
  if not ok then
    M.broken = true
    emf.log("fast dive: does not work on this game version (" .. tostring(err) .. ")")
  end
  return result
end

return M
