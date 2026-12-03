-- features/server_version.lua: which FlameKit version the server runs, so the player sees when it is older.
--
-- A player's game asks the server half on the channel "ver" (to = both) once a minute and gets its version back
-- (kit.version, from the server's mod.json). kit.server_note() then gives an orange line in the Messages window (kit.lua
-- server_messages, since 0.15.117; a short notice in 0.15.114, a line in the lower left corner before):
--   the server runs an older FlameKit: "Server runs older FlameKit v0.15.30!"
--   the server's FlameKit has no "ver" channel at all (older than 0.15.45) but other FlameKit channels: "Server runs
--   an older FlameKit!"
-- (No FlameKit on the server at all: kit.connected is false and kit.lua says "FlameKit not supported by server!".)
-- (0.15.138, owner: compatibility) the server answers with its version and then "min <version>": the oldest game it
-- works with (kit.MIN_GAME). The orange line now appears only when the two do not work together:
--   this game is older than the server's minimum: "This server needs FlameKit vX or newer: restart your game to update."
--   the server is older than this game's minimum (kit.MIN_SERVER): "Server runs FlameKit vX, too old for this game: ..."
-- An older server that still works with this game gets only the white "Server runs FlameKit vX." line.
-- Older games ignore the "min" message (it is not a version), older servers send none.
-- Nothing in a world you host.

local F = { id = "server_version", title = "Server version" }

local kit
local CHANNEL = "ver"
local steps = 0
local server_version = nil  -- what the server half answered (this session), nil: no answer yet
local server_min_game = nil  -- (0.15.138) the oldest game the server works with, nil: not said (an older server)

-- (2026-12-03, owner 11:34 "is there a way to warn users without the mod that this server required FlameKit for the
-- best experience") The server's end: a player whose game has FlameKit asks the version above ("?") 2 s after their
-- world is there and once a minute after that. A player who has not asked WARN_AFTER after joining has no FlameKit (or
-- a FlameKit too old to ask): the game's own chat tells them, since their game shows nothing of FlameKit's (emf.tell,
-- a system line only they see). Told again once at WARN_AGAIN; never once their game asked. A hosted game warns the
-- friends who join it the same way (never the host).
local WARN_AFTER, WARN_AGAIN = 300, 1200  -- seconds after joining (11:49 test: the owner's game asked 79 s after the join event: a slower PC must not be told)
-- (owner 11:39: no download place for players yet: no link in it)
local WARN_TEXT = "This server runs FlameKit. Without it, parts of bases on this map can look broken or missing and " ..
  "many features are not there."
local asked = {}    -- entity id -> true: this player's game has FlameKit (it asked for the version)
local joined = {}   -- entity id -> os.time() of the join, while not asked
local warned = {}   -- entity id -> how many times told

local session_seen = nil
-- The player's game: asks the server for its FlameKit version 2 s after the world is there, then once a minute.
function F.client_tick(world)
  local okS, session = pcall(emf.session)
  if session ~= session_seen then  -- another game session (maybe another server): its version is asked again
    session_seen = session
    server_version, server_min_game = nil, nil
    steps = 0
  end
  steps = steps + 1
  if kit.is_host() or steps % 3600 ~= 120 then return end  -- 2 s after the world is there, then once a minute
  pcall(emf.net.send, CHANNEL, "?")
end

-- The short orange notice (kit.lua server_notices), or nil when the server's FlameKit is as new as this one (or unknown yet).
local function server_note(world)
  if kit.is_host() then return nil end
  if server_min_game and kit.newer(server_min_game, kit.version) then
    return string.format("This server needs FlameKit v%s or newer: restart your game to update.", server_min_game)
  end
  if server_version then
    if kit.newer(kit.MIN_SERVER, server_version) then
      return string.format("Server runs FlameKit v%s, too old for this game: some features will not work. Ask the server's owner to update it.", server_version)
    end
    return nil
  end
  local ok, has = pcall(emf.net.peer, nil, 0, CHANNEL)
  if ok and (has or 0) == 0 and kit.connected(world) and steps > 600 then
    return "Server runs an older FlameKit!"
  end
  return nil
end

-- Opens the version channel: the server answers with its version, the player's game keeps it (kit.server_version, kit.server_note).
function F.setup(k)
  kit = k
  kit.server_note = server_note
  kit.server_version = function() return server_version end  -- (0.15.117) for the "Server runs FlameKit vX." message
  local ok = emf.net.channel(CHANNEL, {
    version = 1, to = "both", max = 32, per_10s = 10,
    on_server = kit.guard(F, function(world, from, data)
      if type(from) == "table" and from.player and from.player ~= 0 then
        if not asked[from.player] then kit.debug("info", "server version: player %s has FlameKit", tostring(from.player)) end
        asked[from.player], joined[from.player] = true, nil
        pcall(emf.net.send_to, world, from.player, CHANNEL, kit.version)
        pcall(emf.net.send_to, world, from.player, CHANNEL, "min " .. kit.MIN_GAME)  -- (0.15.138)
      end
    end, "a version question"),
    on_player = kit.guard(F, function(world, from, data)
      local min = type(data) == "string" and data:match("^min (%d+%.%d+[%.%d]*)$")
      if min then server_min_game = min return end
      if type(data) == "string" and data:match("^%d+%.%d+[%.%d]*$") then
        if data ~= server_version then kit.debug("info", "server version: the server runs FlameKit v%s (here v%s)", data, kit.version) end
        server_version = data
      end
    end, "the server's version"),
  })
  if not ok then kit.debug("warn", "server version: the channel flamekit/ver was refused") end
  -- flamekit.fkplayers (server console, or an admin in chat): which players' games have FlameKit; "warn <id>" tells
  -- that player now (the same line as after WARN_AFTER)
  pcall(emf.command, "fkplayers", "[warn <player id>]: which players have FlameKit; warn tells one now (admins)",
    kit.guard(F, function(world, args)
      local who = emf.sender()
      if who and who.chat and not require("core.admins").is(who.account, who) then
        emf.reply("Only FlameKit admins can use flamekit.fkplayers.") return
      end
      if tostring(args[1] or ""):lower() == "warn" then
        local id = math.floor(tonumber(args[2]) or 0)
        local ok, sent = pcall(emf.tell, world, id, WARN_TEXT, { system = true })
        emf.reply(string.format("flamekit.fkplayers: player %d %s", id, ok and sent and "told" or "could NOT be told"))
        return
      end
      local players = require("core.players")
      local lines = {}
      for _, id in ipairs(players.ids(world)) do
        lines[#lines + 1] = string.format("%d %s: %s", id, players.name(world, id),
          asked[id] and "FlameKit" or ("no FlameKit seen yet" .. (warned[id] and warned[id] > 0 and string.format(" (told %d x)", warned[id]) or "")))
      end
      emf.reply(#lines > 0 and ("flamekit.fkplayers: " .. table.concat(lines, "; ")) or "flamekit.fkplayers: no players")
    end, "the fkplayers command"), { players = true })
  pcall(emf.on_player_joined, kit.guard(F, function(world, p)
    if type(p) ~= "table" or not p.player or p.player == 0 or p.host then return end
    asked[p.player], warned[p.player] = nil, 0
    joined[p.player] = os.time()
  end, "a player joining"))
  pcall(emf.on_player_left, kit.guard(F, function(world, p)
    if type(p) ~= "table" or not p.player then return end
    asked[p.player], joined[p.player], warned[p.player] = nil, nil, nil
  end, "a player leaving"))
end

-- The server: tells a player without FlameKit, WARN_AFTER and WARN_AGAIN seconds after they joined (checked every 5 s).
local check_steps = 0
function F.tick(world)
  check_steps = check_steps + 1
  if check_steps % 300 ~= 0 then return end
  local now = os.time()
  for id, at in pairs(joined) do
    local n = warned[id] or 0
    local due = (n == 0 and now - at >= WARN_AFTER) or (n == 1 and now - at >= WARN_AGAIN)
    if due and not asked[id] then
      local ok, sent = pcall(emf.tell, world, id, WARN_TEXT, { system = true })
      warned[id] = n + 1
      kit.debug(ok and sent and "info" or "warn", "server version: player %s has not asked for the version %d s after joining: %s",
        tostring(id), now - at, ok and sent and "told them this server runs FlameKit" or "could NOT tell them (emf.tell)")
      if warned[id] >= 2 then joined[id] = nil end
    end
  end
end

return F
