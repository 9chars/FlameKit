-- core/kit.lua: what every feature shares.
--
-- A feature is a Lua file that returns a table:
--   id               "loot_filter"  (letters, digits, _)
--   title            "Auto Junk List"  (its tab in FlameKit's window, F4)
--   enabled_setting  the bool setting in mod.json that switches it on and off (optional)
--   setup(kit)       once, while the mod loads: register events, keys and commands here (wrap them in kit.guard)
--   tick(world)      every step of a world you host (the server world): gameplay changes go here
--   client_tick(world)  every step of your own screen's world (HUD lines)
--   panel(world)     the rows of its tab in FlameKit's window (features/native_ui.lua: heading, text, button,
--                    separator; same_line, selected, disabled, dim, tooltip, color); keys are the feature's own
--   click(world, key)  a click on one of its rows' buttons
--   key(world, name) a key pressed in FlameKit's window while its tab shows (the key's name as EMF's settings write it)
--   setting_changed(key)
--   switched_off()   once when its enabled_setting turns off, and at load if it is off (runs although it is off)
--   connected(world) false while this feature cannot reach its server half on a joined server (then no older-server notice is shown)
-- Every call is protected: a feature that raises an error is switched off until the next reload, the others go on.

local kit = { features = {}, name = "FlameKit", version = "?", author = "" }

kit.store = require("core.store")
kit.items = require("core.items")
kit.bag = require("core.bag")
-- FlameKit's window draws a tab's text this many text heights wide: for features that fit lines of their own. (The old
-- panel that EMF drew, core/hub.lua, was removed in 0.15.26: FlameKit's UI is drawn by FlameKit's DLL only.)
kit.hub = { WIDTH = 46 }

local server_seen = 0  -- os.time() of the last server step: a server world runs only in a game you host

-- True while you host the world (single-player, or friends joined your game). Gameplay changes work only then.
function kit.is_host()
  return os.time() - server_seen <= 2
end

-- (0.15.462, owner 2026-11-22 20:29 "#2 why aren't we fixing this now?") A message to the server goes out only once the
-- server has welcomed this game and has that channel (emf.net.peer is not 0). Before that EMF refuses it and logs
-- "net_to_server refused (lua): no server has welcomed this game yet", and features that try again every step (the
-- player's settings, core/player_prefs.lua) then also hit the channel's rate ("over the channel's rate (30 in 10 s)"):
-- seen at every join, about 9 s before the welcome. Every feature already treats a send that answered false as not sent
-- and tries again later, so held back here it simply goes after the welcome. Not in a game you host (its server world is
-- in this game: nothing to wait for).
do
  local raw_send = emf.net and emf.net.send
  if raw_send then
    emf.net.send = function(channel, data, ...)
      if not kit.is_host() then
        local ok, version = pcall(emf.net.peer, nil, 0, channel)
        if ok and (version or 0) == 0 then return false end
      end
      return raw_send(channel, data, ...)
    end
  end
end

-- (0.15.138, owner: keep track of compatibility) The oldest FlameKit on the other side this one still works with.
-- Raise one of them only when a change breaks the older side (HANDOFF "Compatibility"): MIN_SERVER is checked in a
-- player's game against the server's version, MIN_GAME is sent by the server and checked in each player's game.
kit.MIN_SERVER = "0.15.124"  -- the first Stable release
kit.MIN_GAME = "0.15.569"  -- (2026-12-03) 0.15.569 moved FlameKit to its own Lua host: an older game does not work with this server (changes.txt 0.15.569)

-- True when version text `a` ("0.15.2") is newer than `b`.
function kit.newer(a, b)
  local x, y = {}, {}
  for n in tostring(a):gmatch("%d+") do x[#x + 1] = tonumber(n) end
  for n in tostring(b):gmatch("%d+") do y[#y + 1] = tonumber(n) end
  if #x == 0 then return false end
  for i = 1, math.max(#x, #y) do
    local p, q = x[i] or 0, y[i] or 0
    if p ~= q then return p > q end
  end
  return false
end

-- Writes a line to EMF's log (emf_core.log).
function kit.log(...)
  emf.log(...)
end

-- The debug level, from debug.txt in the mod's folder (FlameKit's DLL reads the same file; Ctrl+Shift+F12 in the game
-- changes it): "off", "normal" (also when the file is missing) or "full". Read again every 2 seconds (fresh: now).
local level_name, level_checked = "normal", -10
-- The debug level now ("off", "normal", "full"); `fresh` reads debug.txt at once.
function kit.debug_level(fresh)
  local now = os.time()
  if fresh or now - level_checked >= 2 then
    level_checked = now
    local f = io.open(emf.dir .. "\\debug.txt", "r")
    local word = f and f:read("l") or ""
    if f then f:close() end
    word = (word or ""):lower():match("^%s*(%a+)") or ""
    level_name = (word == "off" or word == "full") and word or "normal"
  end
  return level_name
end

-- A line for the log (EMF's log, which FlameKit's DLL copies into FlameKit's own log). level: "error" and "warn" are
-- always written, "info" at normal and full, "debug" only at full. fmt and the rest as for string.format.
function kit.debug(level, fmt, ...)
  if level == "info" and kit.debug_level() == "off" then return end
  if level == "debug" and kit.debug_level() ~= "full" then return end
  local text = select("#", ...) > 0 and string.format(fmt, ...) or tostring(fmt)
  emf.log(string.upper(level) .. " " .. text)
end

-- A setting's value, or `default` where this EMF does not know the key yet (mod.json is read at game start).
function kit.setting(key, default)
  local ok, value = pcall(emf.setting, key)
  if ok and value ~= nil then return value end
  return default
end

local messages = {}       -- the last messages, oldest first: {n, colour, text}
local message_n = 0       -- the number of the newest message (they only grow; a new number shows the Messages window)
local messages_dirty = false
local hud_written = nil   -- ui_hud.dat as last written
local MOST_MESSAGES = 100  -- (0.15.105) the Messages window can be sized to show many, chat included

-- A message in FlameKit's Messages window (drawn by FlameKit's DLL; it shows itself for a few seconds when a message
-- comes, and with the last ones while the pointer key is held): what a feature just did ("Junk discarded: Twigs x3"),
-- in `colour` ("#rrggbb"; orange without). Always shown (0.15.106, owner: the setting notify that switched them off is
-- gone; `always` is kept for the callers). Also written to the log. emf\mods\flamekit\ui_messages.dat:
--   m <number> <rrggbb> <text>     (the last 100, oldest first)
--   p <number> <player name>\t<text>   (a player's chat line: in that player's colour, worked out by the DLL)
--   end                            (a file without it is half written: the DLL reads it again later)
function kit.note(text, colour, always, who)
  emf.log(tostring(text))
  message_n = message_n + 1
  messages[#messages + 1] = { n = message_n, colour = (type(colour) == "string" and colour:match("^#?(%x%x%x%x%x%x)$")) or "ffb060",
    text = (tostring(text):gsub("[%c]", " ")), who = type(who) == "string" and who ~= "" and (who:gsub("[%c]", " ")) or nil }
  if #messages > MOST_MESSAGES then table.remove(messages, 1) end
  messages_dirty = true
end

-- (0.15.377, owner 2026-11-21 09:35) the Messages window's Battle and Loot tabs: a line in tab "battle" or "loot"
-- (core/msg_feed.lua brings them from the server), written to emf\mods\flamekit\ui_battle.dat and ui_loot.dat in the
-- same "m <number> <rrggbb> <text>" form, then "end"; at most TAB_MOST lines each, written at most 4 times a second.
-- Not in the log (a big fight would flood it).
local TAB_MOST = { battle = 1000, loot = 300 }
local tabs = { battle = { list = {}, n = 0, dirty = false }, loot = { list = {}, n = 0, dirty = false } }
local tab_steps = 0
-- Adds a line to one of FlameKit's message tabs (`tab`), keeping only its newest TAB_MOST[tab] lines.
function kit.note_tab(tab, text, colour)
  local t = tabs[tab]
  if not t then return end
  t.n = t.n + 1
  t.list[#t.list + 1] = { n = t.n, colour = (type(colour) == "string" and colour:match("^#?(%x%x%x%x%x%x)$")) or "ffb060",
    text = (tostring(text):gsub("[%c]", " ")) }
  if #t.list > TAB_MOST[tab] then
    local keep = {}
    for i = #t.list - TAB_MOST[tab] + 1, #t.list do keep[#keep + 1] = t.list[i] end
    t.list = keep
  end
  t.dirty = true
end

-- Writes the message tabs that changed to ui_<tab>.dat for FlameKit Native (4 times a second at most).
local function write_tabs()
  tab_steps = tab_steps + 1
  if tab_steps % 15 ~= 0 then return end  -- (every 15 steps of your own world: 4 times a second)
  for tab, t in pairs(tabs) do
    if t.dirty then
      local lines = {}
      for _, m in ipairs(t.list) do lines[#lines + 1] = string.format("m %d %s %s", m.n, m.colour, m.text) end
      lines[#lines + 1] = "end"
      local f = io.open(emf.dir .. "\\ui_" .. tab .. ".dat", "w")
      if f then
        f:write(table.concat(lines, "\n") .. "\n")
        f:close()
        t.dirty = false
      end
    end
  end
end

-- Notices (since 0.15.54): warnings that stay on screen in FlameKit's Notices window until the feature takes them back,
-- written into emf\mods\flamekit\ui_notices.dat: "n <tag> <rrggbb> <text>" lines, then "end" (DLL: NoticeLayer).
-- kit.notice(tag, text, colour) puts one up (or changes it), kit.notice(tag) takes it back. The file is written at the
-- next step; after a reload of FlameKit it is written again (empty until the features say otherwise).
local notices = {}        -- tag -> { colour, text, order }
local notice_order = 0
local notices_dirty = true

-- (0.15.114, owner) `seconds`: the notice goes away by itself after that long (short news such as "connected to
-- server"); without it, it stays until the feature takes it back. The player can also close any notice with its x.
-- (owner 2026-11-18 07:35: "anytime a message goes to the Status window, it also needs to put that same text to the
-- Messages window") a notice that comes up (a new tag) is also written to the Messages window, in its colour, here in
-- one place for every feature. Changing the text of a notice that is already up (a live distance, say) does not write
-- again. `opts.noted = true`: the caller already wrote the line itself (chat.lua's announcements).
function kit.notice(tag, text, colour, seconds, opts)
  if type(tag) ~= "string" or not tag:match("^[%w_%.]+$") then return end
  if text == nil then
    if notices[tag] then
      notices[tag] = nil
      notices_dirty = true
    end
    return
  end
  local c = (type(colour) == "string" and colour:match("^#?(%x%x%x%x%x%x)$")) or "ff5a50"
  local t = (tostring(text):gsub("[%c]", " "))
  local had = notices[tag]
  local expires = tonumber(seconds) and os.time() + tonumber(seconds) or nil
  if had and had.text == t and had.colour == c then
    had.expires = expires
    return
  end
  if not had then notice_order = notice_order + 1 end
  notices[tag] = { colour = c, text = t, order = had and had.order or notice_order, expires = expires }
  notices_dirty = true
  if not had and not (type(opts) == "table" and opts.noted) then kit.note(t, "#" .. c, true) end
end

-- Short notices whose time is up go (each step of your own screen's world).
local function expire_notices()
  local now = os.time()
  for tag, n in pairs(notices) do
    if n.expires and now >= n.expires then
      notices[tag] = nil
      notices_dirty = true
    end
  end
end

-- Writes the notices (the lines that stay until they are taken away) to ui_notices.dat for FlameKit Native, when they changed.
local function write_notices()
  if not notices_dirty then return end
  local list = {}
  for tag, n in pairs(notices) do list[#list + 1] = { tag = tag, n = n } end
  table.sort(list, function(a, b) return a.n.order < b.n.order end)
  local lines = {}
  for _, e in ipairs(list) do lines[#lines + 1] = string.format("n %s %s %s", e.tag, e.n.colour, e.n.text) end
  lines[#lines + 1] = "end"
  local f = io.open(emf.dir .. "\\ui_notices.dat", "w")
  if not f then
    kit.debug("warn", "notices: ui_notices.dat could not be written")
    return
  end
  f:write(table.concat(lines, "\n") .. "\n")
  f:close()
  notices_dirty = false
  kit.debug("info", "notices: %d on screen", #list)
end

-- Writes the message feed to ui_messages.dat for FlameKit Native, when it changed (players' lines marked "p").
local function write_messages()
  if not messages_dirty then return end
  local lines = {}
  for _, m in ipairs(messages) do
    if m.who then  -- a player's line (0.15.112): the DLL colours it like the player's symbol (player_style)
      lines[#lines + 1] = string.format("p %d %s\t%s", m.n, m.who, m.text)
    else
      lines[#lines + 1] = string.format("m %d %s %s", m.n, m.colour, m.text)
    end
  end
  lines[#lines + 1] = "end"
  local f = io.open(emf.dir .. "\\ui_messages.dat", "w")
  if not f then
    kit.debug("warn", "messages: ui_messages.dat could not be written")
    return
  end
  f:write(table.concat(lines, "\n") .. "\n")
  f:close()
  messages_dirty = false
  kit.debug("debug", "messages: ui_messages.dat written (%d message(s), newest %d)", #messages, message_n)
end

-- True when every feature that talks to a server half can reach it (always in a world you host).
function kit.connected(world)
  if kit.is_host() then return true end
  for _, f in ipairs(kit.features) do
    if f.connected and kit.enabled(f) and kit.call(f, "connected", world) == false then return false end
  end
  return true
end

-- Each step of your own screen's world: emf\mods\flamekit\ui_hud.dat for FlameKit's DLL (not EMF), written when it changes:
--   label <text>              ("" when the player switched show_label off: then the DLL shows no version on the game's
--                              main screen; in a world the DLL shows no label since 0.15.113, owner: screen space)
--   notice <text>             (orange, in the lower left corner: the server runs an older FlameKit)
--   build 1                   (0.15.59: the player is in build mode and ui_hide_build is on: the DLL hides all of
--                              FlameKit's UI but FlameKit's window, these lines too since 0.15.61)
--   travel 1                  (0.15.281: a fast travel's animation and loading screen, as the server's FlameKit tells
--                              it, features/travel_hide.lua: the DLL hides ALL of FlameKit's UI)
--   end                       (a file without it is half written: the DLL reads it again later)
-- The updater's line under the label comes from the DLL itself. ui_hud.dat is a runtime file: never deployed.
-- Build mode: ClientPlayerInput.data.mask of your own player, in your game's world. Measured in the owner's game
-- (0.15.62, two rounds of building): 3 for exactly as long as the building tool is out, 0 or 256 otherwise; its two
-- low bits are most likely the two building cursors (primary, secondary). The cursor's position (0.15.59) is no
-- signal: it stays where it was when build mode ends, and FlameKit stayed hidden.
local build_was = nil
-- Whether the local player is in build mode (ClientPlayerInput mask), logged when it changes; false where it cannot be read.
local function in_build_mode(world)
  local me = emf.local_player()
  if not me or me == 0 then return false end
  local ok, on = pcall(function()
    local input = world:get("ClientPlayerInput", me)
    return input ~= nil and (input.data.mask & 3) ~= 0
  end)
  if not ok and build_was == nil then kit.debug("info", "build mode: cannot be read here (%s)", tostring(on)) end
  on = ok and on == true
  if on ~= build_was then
    build_was = on
    kit.debug("info", "build mode: %s", on and "on" or "off")
  end
  return on
end

-- (0.15.117, owner) The server's state as lines in the Messages window (0.15.114 had short notices; before, a line in
-- the lower left corner): once per game session, in a game that joined a server. "Connected" at once when the server's
-- FlameKit answers, then the server's version when it is known; "not supported" only after 20 s without an answer (a
-- joining game needs a few seconds for it); an older FlameKit on the server once per version it reports.
local conn = { session = nil, state = nil, steps = 0, older = nil, told = nil }
-- Tells the player which FlameKit version the server runs (and when it is updated), the server's note, and that the server has no FlameKit when none answers within 1200 steps.
local function server_messages(world, connected)
  local okS, session = pcall(emf.session)
  if conn.session ~= session then conn = { session = session, state = nil, steps = 0, older = nil, told = nil } end
  conn.steps = conn.steps + 1
  if kit.is_host() then return end  -- your own world: there is no server to tell about
  if connected then
    if conn.state ~= "yes" then
      conn.state = "yes"
      kit.note(string.format("%s v%s connected to server!", kit.name, kit.version), "#ffffff", true)
    end
    local v = kit.server_version and kit.server_version()
    if v and v ~= conn.told then
      -- (0.15.137, owner) the first time in a session: which version the server runs; later, when it changes while you
      -- play (a hot-fix upload): that the server was updated
      if conn.told == nil then
        kit.note(string.format("Server runs FlameKit v%s.", v), "#ffffff", true)
      else
        kit.note(string.format("Server updated to FlameKit v%s.", v), "#ffffff", true)
      end
      conn.told = v
    end
    local note = kit.server_note and kit.server_note(world)
    if note and note ~= conn.older then
      conn.older = note
      kit.note(note, "#ff9632", true)
    end
  elseif conn.state == nil and conn.steps >= 1200 then
    conn.state = "no"
    kit.note("FlameKit not supported by server!", "#ff9632", true)
  end
end

-- (0.15.117, owner) A new update downloaded: a green line in the Messages window (FlameKit's DLL also opens its update
-- window). Read from update_status.txt (the DLL's updater writes it), every 2 s, once per version.
local update_told, update_told_emf, update_steps = nil, nil, 0
local function update_message()
  update_steps = update_steps + 1
  if update_steps % 120 ~= 0 then return end
  local f = io.open(emf.dir .. "\\update_status.txt", "r")
  local line = f and f:read("l") or ""
  if f then f:close() end
  local v = line:match("^ready|Update v([%d%.]+)")
  if v and v ~= update_told then
    update_told = v
    kit.note(string.format("%s v%s update downloaded!", kit.name, v), "#5adc6e", true)
  end
  -- (0.15.456) the Enshrouded Modding Framework's own update (web_update.hpp / emf_update.hpp): its own line, once
  local e = line:match("^ready|.*%(EMF%) v([%d%.]+)")
  if e and e ~= update_told_emf then
    update_told_emf = e
    kit.note(string.format("Enshrouded Modding Framework (EMF) v%s update downloaded!", e), "#5adc6e", true)
  end
end

-- (0.15.458, owner 2026-11-22 19:22 "when the game mod loads up, it needs to add a message to the "Chat" tab displaying
-- the current running EMF version. It should look like: Enshrouded Modding Framework (EMF): v0.6.19") once when the Lua
-- part starts: FlameKit Native writes the version of the EMF this game runs to emf_version.txt at the game's start
-- (nothing with an older FlameKit Native: no file).
local emf_version_told = false
local function emf_version_message()
  if emf_version_told then return end
  emf_version_told = true
  local f = io.open(emf.dir .. "\\emf_version.txt", "r")
  local v = f and f:read("l")
  if f then f:close() end
  v = v and v:match("^%s*([%d%.]+)%s*$")
  if v then kit.note("Enshrouded Modding Framework (EMF): v" .. v, "#ffffff", true) end
end

-- Every step of the player's own world: writes the feed, the tabs, the notices and the HUD label for FlameKit Native.
local function hud_tick(world)
  emf_version_message()  -- (0.15.458) once
  write_messages()
  write_tabs()  -- (0.15.377)
  expire_notices()
  write_notices()
  local label = ""
  local connected = kit.connected(world)
  label = string.format("%s v%s", kit.name, kit.version)  -- (0.15.196, owner) always: the show_label setting is gone
  local lines = { "label " .. label }
  server_messages(world, connected)
  update_message()
  if kit.setting("ui_hide_build", true) and in_build_mode(world) then lines[#lines + 1] = "build 1" end
  if kit.travelling then lines[#lines + 1] = "travel 1" end  -- (0.15.281) features/travel_hide.lua
  lines[#lines + 1] = "end"
  local text = table.concat(lines, "\n") .. "\n"
  if text == hud_written then return end
  local f = io.open(emf.dir .. "\\ui_hud.dat", "w")
  if not f then
    kit.debug("warn", "hud: ui_hud.dat could not be written")
    return
  end
  f:write(text)
  f:close()
  hud_written = text
  kit.debug("debug", "hud: ui_hud.dat written: label '%s'", label)
end

-- The version and author come from mod.json, so the label never disagrees with the file.
local function read_manifest()
  local f = io.open(emf.dir .. "\\mod.json", "r")
  if not f then return end
  local text = f:read("a") or ""
  f:close()
  local data = emf.json.decode((text:gsub("^\239\187\191", "")))
  if type(data) ~= "table" then return end
  if type(data.version) == "string" then kit.version = data.version end
  if type(data.authors) == "table" and type(data.authors[1]) == "string" then kit.author = data.authors[1] end
end

-- Whether feature `f` runs: not stopped by an error and not switched off by its setting.
function kit.enabled(f)
  if f.broken then return false end
  if f.enabled_setting and emf.setting(f.enabled_setting) == false then return false end
  return true
end

-- (0.15.640, owner 2026-12-08 18:00 G-Portal: "super jump on the g-portal server doesn't work") The host's 250 ms stop
-- (fk_lua_host.cpp: wall-clock time, checked every 1000 instructions) ends THAT call and the mod goes on, by design
-- (owner 2026-12-02). A pause of the whole server counts too: G-Portal 17:57:02, one call of Experimental's message
-- handler was stopped on a line that does nothing slow (experimental.lua:424, is_on), the same step "flamekit_native.dll
-- took 301 ms", the only one in weeks. Stopping the feature for good over that took Experimental away from every player
-- (Super B Jump, Invincible, No Fall Damage...) until the next start. So a stop by time counts against the feature, and
-- only a feature that keeps running into it (a real endless loop: every call) is stopped: TIME_STOPS within
-- TIME_STOPS_S seconds. Any other error stops the feature at once, as before.
local TIME_STOP_TEXT = "the script ran longer than "  -- fk_lua_internal.hpp kStopText
local TIME_STOPS, TIME_STOPS_S = 3, 600

-- Stops feature `f` after an error in `where`: logged and told to the player; the rest of FlameKit goes on.
local function fail(f, where, err)
  if tostring(err):find(TIME_STOP_TEXT, 1, true) then
    local now, recent = os.time(), {}
    for _, t in ipairs(f.time_stops or {}) do
      if now - t < TIME_STOPS_S then recent[#recent + 1] = t end
    end
    recent[#recent + 1] = now
    f.time_stops = recent
    if #recent < TIME_STOPS then
      kit.debug("error", "feature %s: one call stopped by the time limit in %s (%d of %d in %d min before it is stopped; "
        .. "the feature goes on): %s", f.id, where, #recent, TIME_STOPS, TIME_STOPS_S // 60, tostring(err))
      return
    end
  end
  f.broken = tostring(err)
  kit.debug("error", "feature %s stopped in %s: %s", f.id, where, f.broken)
  if kit.write_features then pcall(kit.write_features) end
  kit.note(kit.name .. ": " .. f.title .. " stopped after an error (see FlameKit's log). Save a file to reload.", "#ff5a50")
end

-- Wraps a callback of feature `f` (an event, a key, a command): skipped while the feature is off, and an error stops
-- only this feature.
function kit.guard(f, fn, where)
  return function(...)
    if not kit.enabled(f) then return end
    local ok, err = pcall(fn, ...)
    if not ok then fail(f, where or "a callback", err) end
  end
end

-- Calls `method` of feature `f` when it is on; returns what it returned, or nil.
function kit.call(f, method, ...)
  local fn = f[method]
  if not fn or not kit.enabled(f) then return nil end
  local ok, a, b = pcall(fn, ...)
  if not ok then
    fail(f, method, a)
    return nil
  end
  return a, b
end

-- Calls `method` of every feature (through kit.call: skipped when off, errors caught).
local function each(method, ...)
  for _, f in ipairs(kit.features) do kit.call(f, method, ...) end
end

-- (0.15.550) switched_off(): called once when a feature's enabled_setting turns off (and at load for a feature that is
-- off), so it can let go of what it left active. Runs although the feature is off (kit.call would skip it).
-- `key`: the setting that changed, or nil at load (every feature that is off).
local function switched_off(key)
  for _, f in ipairs(kit.features) do
    if f.switched_off and f.enabled_setting and (key == nil or key == f.enabled_setting)
      and emf.setting(f.enabled_setting) == false then
      local ok, err = pcall(f.switched_off)
      if not ok then emf.log("feature " .. tostring(f.id) .. ": switched_off: " .. tostring(err)) end
    end
  end
end

-- (2026-12-03, owner 08:42: the load screen "not telling me anything new like ... what it enabled") The features'
-- states for FlameKit's load screen (FlameKit's DLL reads it): emf\mods\flamekit\ui_features.dat, one line each,
-- "<id>\t<title>\t<on|off|stopped|not loaded>". A runtime file: never deployed.
local not_loaded = {}
function kit.write_features()
  local f = io.open(emf.dir .. "\\ui_features.dat", "w")
  if not f then return end
  for _, ft in ipairs(kit.features) do
    local state = ft.broken and "stopped" or (kit.enabled(ft) and "on" or "off")
    f:write(tostring(ft.id), "\t", tostring(ft.title), "\t", state, "\n")
  end
  for _, name in ipairs(not_loaded) do f:write(name, "\t", name, "\tnot loaded\n") end
  f:close()
end

-- Loads the features (module names as require takes them) and wires up the game's callbacks.
function kit.start(modules)
  read_manifest()
  for _, name in ipairs(modules) do
    local ok, f = pcall(require, name)
    if ok and type(f) == "table" and f.id and f.title then
      kit.features[#kit.features + 1] = f
    else
      emf.log("feature " .. name .. " was not loaded: " .. tostring(ok and "it must return a table with id and title" or f))
      not_loaded[#not_loaded + 1] = tostring(name):gsub("^features%.", "")
    end
  end

  -- setup runs now, in the mod's first run: events have to be asked for before the game starts its world
  for _, f in ipairs(kit.features) do
    if f.setup then
      local ok, err = pcall(f.setup, kit)
      if not ok then fail(f, "setup", err) end
    end
  end

  -- (0.15.557, owner 2026-11-24 21:46 G-Portal: EMF paused FlameKit again, "the script ran longer than 250 ms", and no
  -- line said what ran) on the server each feature's tick is timed: once the step has used SLOW_AT s, the feature about
  -- to run is logged BEFORE it runs (so a pause still shows which one it was), and any feature tick over SLOW_AT is logged
  -- with its time after. At most SLOW_LINES lines a load.
  local clk_ok, clk = pcall(function() return os.clock end)
  if not (clk_ok and type(clk) == "function" and pcall(clk)) then clk = nil end
  local SLOW_AT, SLOW_LINES, slow_said = 0.05, 300, 0
  -- (0.15.562) THE HEARTBEAT for FlameKit Native: on the server every 300 steps (~5 s) alive_server.txt gets the time.
  -- A dedicated server's FlameKit Native sees it go stale when EMF paused this script and wakes it (core/wake.lua).
  local beat_steps = 0
  emf.on_tick(function(world)
    if world:is_server() then
      server_seen = os.time()
      beat_steps = beat_steps + 1
      if beat_steps % 300 == 1 then
        local f = io.open(emf.dir .. "\\alive_server.txt", "w")
        if f then f:write(tostring(os.time()), "\n") f:close() end
      end
      if not clk then each("tick", world)
      else
        local t0 = clk()
        for _, f in ipairs(kit.features) do
          if f.tick and kit.enabled(f) then
            local t1 = clk()
            if t1 - t0 > SLOW_AT and slow_said < SLOW_LINES then
              slow_said = slow_said + 1
              emf.log(string.format("slow step: %.0f ms used, now %s's tick", (t1 - t0) * 1000, tostring(f.id)))
            end
            kit.call(f, "tick", world)
            local t2 = clk()
            if t2 - t1 > SLOW_AT and slow_said < SLOW_LINES then
              slow_said = slow_said + 1
              emf.log(string.format("slow step: %s's tick took %.0f ms", tostring(f.id), (t2 - t1) * 1000))
            end
          end
        end
      end
    else
      each("client_tick", world)
      hud_tick(world)
    end
  end)

  emf.on_setting_changed(function(key)
    each("setting_changed", key)
    switched_off(key)
    pcall(kit.write_features)
  end)
  switched_off(nil)

  emf.log(string.format("%d feature(s) loaded", #kit.features))
  pcall(kit.write_features)
end

return kit
