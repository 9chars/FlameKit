-- features/fly_test.lua (the fly test, 0.15.680): admins only; a deck and n cubes spawned beside the player, a few a
-- step; nothing moves while boarding; then every piece's CurrentTransform follows the path (rise, circle), the pieces
-- keeping their places; a log line every 300 steps; "off" removes them all.
-- texlua flamekit_native/notes/tests/fly_test_test.lua flamekit
local mod = arg[1] or "flamekit"
package.path = mod .. "/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end

local M = 2 ^ 32
local logs, replies, tells, spawned, destroyed, sender = {}, {}, {}, {}, {}, nil
local trans, lasts, frames = {}, {}, {}  -- id -> CurrentTransform / LastTransform / InertialFrame views
local next_id = 100
local cmd, chan, net_sent = nil, nil, {}
local me = 7
emf = {
  local_player = function() return me end,
  net = {
    channel = function(name, def) chan = def return true end,
    send_to = function(w, id, ch, text) net_sent[#net_sent + 1] = { id = id, ch = ch, text = text } return true end,
  },
  log = function(t) logs[#logs + 1] = t end,
  reply = function(t) replies[#replies + 1] = t end,
  tell = function(w, id, t) tells[#tells + 1] = t end,
  sender = function() return sender end,
  command = function(name, help, fn) cmd = fn end,
  spawn = function(w, guid, x, y, z)
    next_id = next_id + 1
    spawned[#spawned + 1] = { id = next_id, guid = guid, x = x, y = y, z = z }
    trans[next_id] = { transform = { position = { x = math.floor(x * M), y = math.floor(y * M), z = math.floor(z * M) } } }
    lasts[next_id] = { transform = { position = { x = 0, y = 0, z = 0 } }, velocity = { x = 0, y = 0, z = 0 } }
    frames[next_id] = { lastDeltaPosition = { x = 0, y = 0, z = 0 } }
    return next_id
  end,
  destroy = function(w, id) destroyed[#destroyed + 1] = id trans[id] = nil return true end,
}
package.loaded["core.admins"] = { is = function(account, from) return type(from) == "table" and from.admin == true end }
local W = {
  position = function(_, id) if id == 7 then return 100, 20, -50 end end,
  get = function(_, comp, id)
    local t = comp == "CurrentTransform" and trans or comp == "LastTransform" and lasts or comp == "InertialFrame" and frames
    return assert(assert(t, comp)[id], "no entity " .. id)
  end,
}
local F = dofile(mod .. "/features/fly_test.lua")
F.setup({ guard = function(_, fn) return fn end })
check(cmd ~= nil and chan ~= nil and chan.on_player ~= nil, "the command and the channel are registered")

sender = { chat = true, entity = 7, admin = false }
cmd(W, { "10" })
check(#spawned == 0 and replies[#replies]:find("admins", 1, true), "not an admin: refused")

sender = { chat = true, entity = 7, admin = true }
cmd(W, { "10" })
check(replies[#replies]:find("10 cubes", 1, true), "the answer: a deck and 10 cubes")
check(net_sent[#net_sent].id == 7 and net_sent[#net_sent].text == "on", "his game told: on")
F.tick(W)
check(#spawned == 11 and spawned[1].guid:find("^8e0b45c4") and spawned[2].guid:find("^b3af71d1"), "one step: the deck and 10 cubes spawned (20 a step at most)")
check(spawned[1].x == 106 and spawned[1].y == 20 and spawned[1].z == -50, "the deck 6 m east of the player, at his feet")
local deck_cells = true
for k = 2, #spawned do
  local dx, dz = spawned[k].x - 106, spawned[k].z + 50
  if math.abs(dx) < 4 and math.abs(dz) < 4 then deck_cells = false end
  if (dx - 1) % 2 ~= 0 or (dz - 1) % 2 ~= 0 then deck_cells = false end
end
check(deck_cells, "the cubes on a 2 m grid around the 8 m deck, none on it")
check(tells[#tells]:find("15 s to step on", 1, true), "told: the pieces are out, 15 s to step on")
for _ = 1, 60 * 14 do F.tick(W) end
check(trans[101].transform.position.y == math.floor(20 * M), "boarding: nothing moved")
for _ = 1, 60 * 5 do F.tick(W) end
local y = trans[101].transform.position.y / M
check(y > 21 and y < 24, "rising after boarding: the deck at " .. y)
local c = spawned[2]
check(math.abs(trans[c.id].transform.position.y / M - y) < 1e-6, "a cube at the deck's height")
for _ = 1, 60 * 30 do F.tick(W) end
local dx = trans[c.id].transform.position.x / M - trans[101].transform.position.x / M
local dz = trans[c.id].transform.position.z / M - trans[101].transform.position.z / M
check(math.abs(dx - (c.x - 106)) < 1e-6 and math.abs(dz - (c.z + 50)) < 1e-6, "flying: the cube keeps its place on the deck")
check(math.abs(trans[101].transform.position.x / M - 106) > 1, "flying: the deck has moved across")
local logged = false
for _, l in ipairs(logs) do if l:find("11 pieces (0 not moved): Lua", 1, true) then logged = true end end
check(logged, "the log: pieces and the Lua time of a step")
cmd(W, { "off" })
check(#destroyed == 11 and replies[#replies]:find("11 pieces removed", 1, true), "off: all 11 removed")
check(net_sent[#net_sent].text == "off", "his game told: off")
F.tick(W)
check(#destroyed == 11, "nothing after off")
check(frames[101].lastDeltaPosition.x == 0 and lasts[101].velocity.x == 0, "plain: the frame not written")
cmd(W, { "4", "frame" })
check(replies[#replies]:find("for riders", 1, true), "frame: the answer says so")
for _ = 1, 60 * 15 + 1 + 60 * 20 do F.tick(W) end
local d = spawned[#spawned - 4]
local before = { x = trans[d.id].transform.position.x, y = trans[d.id].transform.position.y, z = trans[d.id].transform.position.z }
F.tick(W)
local f, l, now = frames[d.id].lastDeltaPosition, lasts[d.id], trans[d.id].transform.position
check(l.transform.position.x == before.x and l.transform.position.y == before.y, "frame: LastTransform is where it was")
check(math.abs(f.x - (now.x - before.x) / M) < 1e-3 and math.abs(f.z - (now.z - before.z) / M) < 1e-3, "frame: InertialFrame's delta is the step's move")
check(math.abs(l.velocity.x - f.x * 60) < 1e-3, "frame: LastTransform's velocity is the delta a second")
cmd(W, { "off" })
cmd(W, { "500" })
check(replies[#replies]:find("0 to 400", 1, true), "more than 400: refused")

-- the player's game: carried by the platform he stands on, by its move on his screen
local cw = {}
local comps = {
  MovementCollider = { [7] = { results = { m_isSet = true, m_value = { attachmentEntityId = 300 } } } },
  MovingPlatform = { [300] = {} },
  RenderTransform = { [300] = { transform = { position = { x = 10 * M, y = 5 * M, z = 0 } } } },
  CurrentTransform = { [7] = { transform = { position = { x = 10 * M, y = 6 * M, z = 0 } } }, [300] = { transform = { position = { x = 0, y = 0, z = 0 } } } },
  InertialFrame = { [300] = { lastDeltaPosition = { x = 0, y = 0, z = 0 } } },
  LastTransform = { [300] = { velocity = { x = 0, y = 0, z = 0 } } },
}
cw.entities = function() return { 7, 300, 400 } end
cw.position = function(_, id) if id == 7 then return 10, 6, 0 elseif id == 300 then return comps.RenderTransform[300].transform.position.x / M, 5, 0 end end
cw.get = function(_, comp, id) local t = comps[comp] and comps[comp][id] if not t then error("no " .. comp) end return t end
F.client_tick(cw)
check(comps.CurrentTransform[7].transform.position.x == 10 * M, "off: not carried")
chan.on_player(cw, {}, "on")
F.client_tick(cw)
check(comps.CurrentTransform[7].transform.position.x == 10 * M, "on, the first step on it: only where it is noted")
comps.RenderTransform[300].transform.position.x = 10 * M + math.floor(0.05 * M)
F.client_tick(cw)
check(comps.CurrentTransform[7].transform.position.x == 10 * M + math.floor(0.05 * M), "on: moved as far as the platform did")
comps.RenderTransform[300].transform.position.x = 10 * M + math.floor(9 * M)
F.client_tick(cw)
check(comps.CurrentTransform[7].transform.position.x == 10 * M + math.floor(0.05 * M), "a jump of 9 m: not followed")
comps.MovementCollider[7].results.m_value.attachmentEntityId = 400
comps.RenderTransform[300].transform.position.x = 10 * M + math.floor(9.1 * M)
F.client_tick(cw)
check(comps.CurrentTransform[7].transform.position.x == 10 * M + math.floor(0.05 * M), "standing on something not a moving platform: not carried")
local glog = false
for _, l in ipairs(logs) do if l:find("fly_test (game): on", 1, true) then glog = true end end
check(glog, "his game logs what he stands on")
local clog = false
for _, l in ipairs(logs) do if l:find("1 moving platforms within 100 m", 1, true) then clog = true end end
check(clog, "his game counts the moving platforms near him")

print(fails == 0 and "ALL PASSED" or (fails .. " FAILED"))
os.exit(fails == 0 and 0 or 1)
