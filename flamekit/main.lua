-- FlameKit: one mod, many features.
--
-- This file only lists the features. Each one lives in features/<name>.lua and is plugged into the shared core
-- (core/kit.lua): one settings page, one panel with a tab per feature, one set of console commands.
--
-- To add a feature: copy features/_template.lua, give it an id, add its line below and its settings to mod.json.
-- Save any file while the game runs and EMF reloads the mod within a second.

-- (2026-12-02, EMF replacement phase 2) FlameKit's own Lua host (in flamekit_native.dll, core_lua.cpp) runs FlameKit;
-- since 0.15.569 by default (owner 20:12), "off lua_host" in ..\flamekit_native\fk_switches.txt goes back to EMF's
-- lua.dll. EMF's lua.dll still loads this file, and must leave FlameKit out unless that line is there, or it would run
-- twice. Only FlameKit's host has emf.host.
do
  local own_host = true
  local f = io.open(emf.dir .. "\\..\\flamekit_native\\fk_switches.txt", "r")
  if f then
    for line in f:lines() do
      if line:gsub("#.*", ""):match("^%s*off%s+lua_host%s*$") then own_host = false end
    end
    f:close()
  end
  if own_host and rawget(emf, "host") ~= "FlameKit" then
    pcall(emf.log, "switches (fk_switches.txt): FlameKit's own Lua host runs FlameKit (no \"off lua_host\"), EMF's Lua host leaves it out")
    return
  end
end

local kit = require("core.kit")
pcall(require, "core.wake")  -- (0.15.562) FlameKit Native rewrites it to wake FlameKit after EMF paused it

-- (2026-12-01, owner 10:07 "we need to build a better process in for trouble-shooting") Feature switches: a line
-- "off lua.<feature>" (or "off lua.all") in ..\flamekit_native\fk_switches.txt leaves that feature out (EMF reloads this
-- file's mod when a file changes; the switch file is read at each load).
local function switched_off()
  local off = {}
  local f = io.open(emf.dir .. "\\..\\flamekit_native\\fk_switches.txt", "r")
  if not f then return off end
  for line in f:lines() do
    local name = line:gsub("#.*", ""):match("^%s*off%s+lua%.(%S+)")
    if name then off[name] = true end
  end
  f:close()
  return off
end

local function only_on(list)
  local off, out, left = switched_off(), {}, {}
  for _, m in ipairs(list) do
    local short = m:match("^features%.(.+)$") or m
    if off.all or off[short] then left[#left + 1] = short else out[#out + 1] = m end
  end
  if #left > 0 then pcall(emf.log, "switches (fk_switches.txt): Lua features off: " .. table.concat(left, ", ")) end
  return out
end

kit.start(only_on({
  "features.changes",       -- the update message (no tab since 0.15.193). The tabs of FlameKit's window come in this order (then the DLL's own Windows and About tabs)
  "features.loot_filter",
  "features.minimap",
  "features.experimental",  -- its Debug section has the party's test players
  "features.building",      -- (0.15.452) the Building tab: Free build, Bigger altar areas, remembered spots
  "features.spawn_nodes",   -- (0.15.476) the Spawn Nodes tab (admins): nodes in groups that spawn monsters on a trigger
  "features.settings",
  "features.party",         -- no tab of its own
  "features.native_ui",
  "features.server_save",
  "features.server_version",  -- the notice when the server's FlameKit is older
  "features.chat",            -- chat copied into the Messages window, FlameKit's announcements there
  "features.leaderboard",     -- the PvP Leaderboard (kills and deaths between players)
  "features.loot_drop",       -- (0.15.142) a killed monster's loot; since 0.15.376 by the killer's Auto Loot setting
  "features.loose_loot",      -- (0.15.389, 0.15.390) loose drops of what a tool breaks or a kill leaves, by the player's Auto Loot setting
  "features.chest_overflow",  -- (0.15.410) what a full bag refuses from a loot chest goes to the companions
  "features.travel_hide",     -- (0.15.281) FlameKit's UI hides during a fast travel (the server tells the game when)
  "features.npc_wheel_probe",  -- the companion system, the player's end: the wheel, the Companion Roster window (2026-11-17)
  "features.msg_tabs",         -- (0.15.377) the Messages window's Battle and Loot tabs (the server's half and the channel)
  "features.water_debug",      -- (0.15.450) /flamekit.water [radius]: the water entities near you into the server's log (admins)
  "features.list_test",        -- (0.15.580) /flamekit.listtest [n]: every building block and ground material into chests beside you (admins; the list test)
  "features.give",             -- (0.15.653) /flamekit.give <item> [n] [player]: items straight into a player's bag (admins)
  "features.admins_cmd",       -- (0.15.690) /flamekit.admin list|add|remove: FlameKit's admins on the server (admins.txt)
  "features.jukebox",          -- (0.15.659) the Juke Box: its music, its E window (fk_audio.cpp plays it)
  "features.fly_test",         -- (0.15.680) /flamekit.flytest [n]|off: a deck and n cubes that fly a circle (admins; a test)
  "features.ship",             -- (0.15.713) /flamekit.ship probe: flying ships built from cubes (step 1: what a player's game sends)
  "features.monster_bars",     -- (0.15.593) every monster near you: its name, level and a red health bar in FlameKit's overlay
  "features.chests",           -- (0.15.618) Chest Finder: the gold and blue chests you have been near, on the minimap and in the overlay
  "features.companions",       -- the companion system, the server end (0.15.362; in the release since 0.15.368, owner
                               -- 2026-11-20 19:05). Both share their channels through core/companion_net
  -- "features.my_next_feature",
}))
