-- A mock of EMF's Lua API, enough to run Flamekit's logic outside the game.
-- Usage: texlua run.lua <mod folder> <tmp dir> host|joined
--   host:   the world runs in this game (single-player): both halves in one game, called directly.
--   joined: a dedicated server with Flamekit, and a player's game with Flamekit: the halves talk over emf.net.
--           (Both halves run in this one Lua state; `side` says whose code is running, as emf.local_player() differs.)
local MOD, TMP, MODE = arg[1], arg[2], arg[3] or "host"
package.path = MOD .. "/?.lua;" .. MOD .. "/?/init.lua"
-- (0.15.368) features/companions.lua loads its parts from emf.dir (the mod's folder in the game): copy them there
do
  local lfs = require("lfs")
  lfs.mkdir(TMP .. "/features"); lfs.mkdir(TMP .. "/features/companions")
  for name in lfs.dir(MOD .. "/features/companions") do
    if name:match("%.lua$") then
      local i = assert(io.open(MOD .. "/features/companions/" .. name, "rb")); local t = i:read("a"); i:close()
      local o = assert(io.open(TMP .. "/features/companions/" .. name, "wb")); o:write(t); o:close()
    end
  end
end
local JOINED = MODE == "joined"

local ITEMS = { Material_T1_Twigs = 0x11, Material_T1_Wood_Logs = 0x22, Weapon_T1_Sword = 0x33, Material_T1_Stone = 0x44,
  Tool_T1_Torch = 0x55, NPC_Crafter_Farmer01 = 0x66, Material_T2_String = 0x77, Blueprint_Voxel_Block_Ceiling_4m = 0x88 }
local NAMES = {}
for n, id in pairs(ITEMS) do NAMES[id] = n end
local PLAYER, ACCOUNT = 100, "0x00000000000000aa"
local clock = 1000  -- the mod's wall clock (os.time), moved by hand
os.time = function() return clock end

local function stack(id, count, pide) return { id = id or 0, data = { count = count or 0, pide = pide or 0 } } end
local function inv(list)
  local slots = {}
  for i = 1, 8 do slots[i] = list[i] or stack() end
  return { slots = slots }
end
local comps
local function reset_world()
  comps = {
    DynamicLocomotion = {}, Velocity = {}, Impulse = {},  -- nobody is gliding yet
    InventorySetup = { [PLAYER] = { linksEntities = { 201, 202, 203, 0 }, linksCategories = { 4, 4, 2, 0 } } },
    SlotSelection = { [PLAYER] = { actionbarEntityIds = { 202, 0 } } },
    PlayerInput = { [PLAYER] = { fromClientSettings = { flags = 0x1000 } } },
    Faction = { [PLAYER] = { faction = 7 } },  -- 7: Player
    DynamicAggro = {}, SelectedTargets = {},
    -- the building cursor (zero outside build mode): kit.lua's build mode
    ClientPlayerInput = { [PLAYER] = { data = { mask = 0, cursorInput = { primaryTransform = { position = { x = 0, y = 0, z = 0 } } } } } },
    ItemState = { [900] = { itemRarityUi = 2, itemLevelUi = 12, baseDamageUi = 34, itemState = 0 },
                  [901] = { itemRarityUi = 4, itemLevelUi = 30, baseDamageUi = 0, itemState = 0 } },
    WeaponGemSlot = { [900] = { weaponGem = { id = 0x44 } } },
    Inventory = {
      [201] = inv({ stack(0x11, 30), stack(0x22, 50), stack(0x33, 1, 900), stack(0x11, 7), stack(0x55, 1),
                    stack(0x66, 1), stack(0x77, 3), stack(0x88, 1) }),  -- backpack
      [202] = inv({ stack(0x11, 5) }),                                                            -- action bar
      [203] = inv({ stack(0x33, 1, 901) }),                                                       -- equipment
    },
  }
end
reset_world()

local pos, moving = { 0, 0, 0 }, false
local function make_world(server)
  local w = {}
  function w:position(id) if id == PLAYER then return pos[1], pos[2], pos[3] end end
  function w:entities() return { 900, 901, PLAYER } end
  function w:tick() world_tick = (world_tick or 1000) + 1 return world_tick end
  function w:is_server() return server end
  function w:is_client() return not server end
  function w:get(c, id)
    if not comps[c] then error("no component " .. c) end
    return comps[c][id]
  end
  function w:account(id)
    assert(server, "world:account is for the server world")
    return id == PLAYER and ACCOUNT or nil
  end
  return w
end
local SW, CW = make_world(true), make_world(false)
local side = "client"  -- whose code runs now (joined mode)

local settings = { ui_hide_build = true, lf_show_all = false, open_on_start = false, window_key = "F4", pointer_key = "right_alt", map_clock = true, map_size = 300, map_opacity = 50, map_toggle_key = "F10", map_show = true, map_shape = "circle", map_full = false, map_solid = false, map_full_key = "", sn_enabled = true, mb_enabled = true, mb_name = true, mb_bar = true, mb_companions = true, mb_dot_range = 75, chests_enabled = true, chests_overlay = true, chests_range = 150, show_label = true, lf_enabled = true, lf_auto = true,
  lf_action = "delete", lf_dump_key = "", lf_keep_hotbar = true, map_hide = "-", auto_loot = "game" }
local ticks, events, keys, commands, notes, replies, pending, tells = {}, {}, {}, {}, {}, {}, {}, {}
local to_server, to_client, channel, pdata, sender = {}, {}, nil, {}, nil
local teleports = {}
local prefs_up = {}  -- (0.15.376) the player's choices a joined game sent (core/player_prefs.lua)
local bodies_tp = {}  -- (0.15.140) teleports of test monsters onto the ground
left_fns = {}
died_fns = {}  -- the leaderboard's emf.on_player_died
hit_fns = {}   -- emf.on_hit (experimental: the PvP cool-down, 0.15.134)
joined_fns = {}  -- EMF reports the players already there (the test player) after the world data
SESSION_TOKEN = "run-1"
held_key = nil
spawned, destroyed, emitted, chat_fn, broadcasts = {}, {}, {}, nil, 0
local channels, exp_up, exp_down, hit_rules, next_rule, ADMIN, casts = {}, {}, {}, {}, 0, false, {}
local window, gives, next_pickup = nil, {}, 5000
local emf_hud = {}  -- what the mod asked EMF to show (nothing since 0.15.14: FlameKit draws its own lines)
-- The lower-left lines as the DLL would draw them: ui_hud.dat in the mod's folder (kit.lua writes it).
-- status: the newest message in FlameKit's Messages window (ui_messages.dat, kit.note), messages: how many there are
local hud = setmetatable({}, { __index = function(_, key)
  local t = { label = nil, status = "", status_colour = nil, messages = 0, newest = 0, build = false,
              loot = "", loot_colour = nil, loot_newest = 0 }  -- (0.15.378) the Loot tab: ui_loot.dat
  local lf = io.open(TMP .. "\\ui_loot.dat", "r")
  if lf then
    for line in lf:lines() do
      local n, rgb, text = line:match("^m (%d+) (%x%x%x%x%x%x) (.*)$")
      if n then t.loot, t.loot_colour, t.loot_newest = text, "#" .. rgb, tonumber(n) end
    end
    lf:close()
  end
  local f = io.open(TMP .. "\\ui_hud.dat", "r")
  if f then
    for line in f:lines() do
      local label = line:match("^label (.*)$")
      if label then t.label = label end
      if line == "build 1" then t.build = true end
    end
    f:close()
  end
  f = io.open(TMP .. "\\ui_messages.dat", "r")
  if f then
    for line in f:lines() do
      local n, rgb, text = line:match("^m (%d+) (%x%x%x%x%x%x) (.*)$")
      if n then t.status, t.status_colour, t.messages, t.newest = text, "#" .. rgb, t.messages + 1, tonumber(n) end
      local pn, who, ptext = line:match("^p (%d+) ([^\t]*)\t(.*)$")  -- a player's chat line (0.15.112)
      if pn then t.status, t.status_colour, t.messages, t.newest = ptext, "player:" .. who, t.messages + 1, tonumber(pn) end
    end
    f:close()
  end
  return t[key]
end })
local ROW_FIELDS = {}
for _, f in ipairs({ "heading", "text", "button", "row", "slot", "bar", "separator", "value", "count", "tooltip", "color",
  "same_line", "selected", "disabled", "dim", "empty", "locked", "image", "icon", "fps", "height", "key", "label", "options" }) do ROW_FIELDS[f] = true end
local function check_def(def)
  assert(def.place == "right" or def.place == "left" or def.place == "centre")
  assert(#def.rows <= 256, "too many rows")
  for i, r in ipairs(def.rows) do
    for k in pairs(r) do assert(ROW_FIELDS[k], "row " .. i .. ": unknown field " .. tostring(k)) end
    local key = r.button or r.row or r.slot
    if key then assert(#key >= 1 and #key <= 48, "bad key length") end
    assert(r.heading or r.text or r.separator, "row " .. i .. " has no kind")
    assert(#(r.text or "") <= 256 and #(r.tooltip or "") <= 512, "text too long")
  end
end

local function enc(v)
  if type(v) == "table" then
    if #v > 0 then
      local p = {}
      for i, x in ipairs(v) do p[i] = enc(x) end
      return "[" .. table.concat(p, ",") .. "]"
    end
    local p = {}
    for k, x in pairs(v) do p[#p + 1] = string.format("%q:%s", k, enc(x)) end
    table.sort(p)
    return "{" .. table.concat(p, ",") .. "}"
  elseif type(v) == "string" then return string.format("%q", v) end
  return tostring(v)
end

local logged = {}  -- emf.log lines
local last_ask  -- the last request for test players sent to the server half
local ptest_up = {}  -- requests for test players, from the player's game to the server half
local party_down = {}  -- party lists the server half sent to the player's game
emf = {
  id = "flamekit", dir = TMP,
  host = "FlameKit",  -- (0.15.569) main.lua runs FlameKit only on FlameKit's own Lua host (unless "off lua_host")
  log = function(...) logged[#logged + 1] = table.concat({ ... }, " "); print("[log]", ...) end,
  notify = function(t) notes[#notes + 1] = t end,
  hud = function(id, text, place, colour)
    assert(text == "" or place == "bottom_left", "hud place of " .. id)
    emf_hud[id], emf_hud[id .. "_colour"] = text, colour
  end,
  reply = function(t) replies[#replies + 1] = t end,
  tell = function(w, p, t) tells[#tells + 1] = t; return true end,
  on_tick = function(fn) ticks[#ticks + 1] = fn end,
  on_event = function(name, fn, kind) assert(kind == "server"); events[name] = fn end,
  on_key = function(key, fn) keys[key] = fn end,
  on_setting_changed = function() end,
  on_world_data = function() end,
  on_player_left = function(fn) left_fns[#left_fns + 1] = fn; return true end,
  session_token = function() return SESSION_TOKEN end,
  on_player_joined = function(fn) joined_fns[#joined_fns + 1] = fn; return true end,
  on_player_died = function(fn) died_fns[#died_fns + 1] = fn; return true end,
  on_hit = function(fn) hit_fns[#hit_fns + 1] = fn; return true end,
  -- buffs (Lua 1.24): the player is Wet (812.4 s left) and has a buff without a timer and one the game hides
  buffs = function(w, id)
    if id ~= PLAYER then return {} end
    return { { type = 0xAC13C6C3, slot = "debuff", seconds_left = 812.4 }, { type = 0x1234, slot = "buff" },
             { type = 0x9999, slot = "buff", seconds_left = 5 }, { type = 0x5555, slot = "food", seconds_left = 9, cleansed = true } }
  end,
  buff_type = function(w, id)
    local names = { [0xAC13C6C3] = "Wet", [0x1234] = "Blessing", [0x9999] = "Secret", [0x5555] = "Stew" }
    return names[id] and { id = id, name = names[id], hidden = id == 0x9999 } or nil
  end,
  command = function(name, help, fn, opts) commands[name] = fn end,
  sender = function() return sender end,
  local_player = function() return (JOINED and side == "server") and 0 or PLAYER end,
  session = function() return 1 end,
  spawn = function(w, guid, x, y, z, c) spawned[#spawned + 1] = { guid = guid, x = x, y = y, z = z, c = c }; return 950 + #spawned end,
  destroy = function(w, id) destroyed[#destroyed + 1] = id; return true end,
  emits = function(names, kind) assert(type(names) == "table", "emf.emits takes a list"); return true end,
  emit = function(kind, name, fields) emitted[#emitted + 1] = { kind = kind, name = name, f = fields }; return true end,
  setting = function(k) assert(settings[k] ~= nil, "unknown setting " .. k); return settings[k] end,
  set_setting = function(k, v) assert(settings[k] ~= nil); settings[k] = v end,
  item = function(n)
    if ITEMS[n] then return ITEMS[n] end
    -- (0.15.142) the loot items (core/item_db.lua): a made-up id each
    if type(n) == "string" and (n:match("^Material_T%d_Token_WeaponUpgrade_Rune") or n:match("^Weapon_T") or n:match("^Armor_T")
        or n:match("^Ring_T") or n:match("^Vanity_T") or n:match("^T%d_Gem_") or n:match("^Shield_T") or n:match("^Ward_T")
        or n:match("^NO_Vanity_")) then  -- (0.15.371-0.15.374: shields, wards, every cosmetic)
      local h = 0
      for i = 1, #n do h = (h * 31 + n:byte(i)) % 0x7fffffff end
      return 0x10000000 + h % 0x0fffffff
    end
    return nil
  end,
  item_info = function(id) return NAMES[id] and { id = id, name = NAMES[id] } or nil end,
  item_name = function(x)
    local n = type(x) == "number" and NAMES[x] or (ITEMS[x] and x)
    if not n then return nil, false end
    return n, false
  end,
  player_data = function(a) assert(a == ACCOUNT); return pdata[a] or "" end,
  save_player_data = function(a, t) assert(a == ACCOUNT); pdata[a] = t; return true end,
  json = {
    encode = enc,
    decode = function(t)
      local src = t:gsub('("[^"]*"):', "[%1]="):gsub("%[", "{"):gsub("%]", "}"):gsub('{("[^"]*")}=', "[%1]=")
      local f = load("return " .. src)
      if not f then return nil, "bad json" end
      return f()
    end,
  },
  net = {
    channel = function(name, def)
      assert(def.version == 1)
      -- (0.15.610) EMF's rule: 1-32 of a-z 0-9 _ . - (a "flamekit/mbnames" was refused in the game, 20:36)
      assert(#name >= 1 and #name <= 32 and not name:find("[^a-z0-9_%.%-]"), "a channel name EMF refuses: " .. name)
      if name == "mbnames" then assert(def.to == "players") channels[name] = def return true end
      if name == "chests" then assert(def.to == "players") channels[name] = def return true end
      if name == "map" or name == "party" or name == "chat" or name == "board" or name == "travel" or name == "feed" then assert(def.to == "players") elseif name == "party_test" or name == "prefs" or name == "overflow" then assert(def.to == "server") elseif name == "ver" or name == "npcwheel" or name == "roster" or name == "build" or name == "nodes" or name == "jukebox" then assert(def.to == "both"); assert(not channels[name], "a channel registered twice: " .. name) else assert((name == "lf" or name == "exp" or name == "upd" or name == "srv") and def.to == "both") end
      channels[name] = def
      if name == "lf" then channel = def end
      return true
    end,
    peer = function(w, player, name) return JOINED and 1 or 0 end,
    send = function(name, data)
      assert(JOINED and side == "client", "emf.net.send is for a joined game here")
      assert(#data <= 16384)
      if name == "exp" then exp_up[#exp_up + 1] = data; return true end
      if name == "prefs" then prefs_up[#prefs_up + 1] = data; return true end  -- (0.15.376)
      if name == "party_test" then ptest_up[#ptest_up + 1] = data; last_ask = data; return true end
      if name == "ver" then ver_asks = (ver_asks or 0) + 1; return true end
      to_server[#to_server + 1] = data
      return true
    end,
    send_to = function(w, player, name, data)
      if not JOINED then return false end
      assert(player == PLAYER and w:is_server())
      if name == "exp" then exp_down[#exp_down + 1] = data; return true end
      if name == "party" then party_down[#party_down + 1] = data; return true end
      if name == "chat" then channels.chat.on_player(CW, {}, data); return true end
      if name == "board" then channels.board.on_player(CW, {}, data); return true end
      to_client[#to_client + 1] = data
      return true
    end,
  },
  teleport = function(w, id, x, y, z, opts, fn)
    if bodies_tp and id ~= PLAYER then bodies_tp[#bodies_tp + 1] = { id = id, x = x, y = y, z = z, opts = opts, fn = fn } return true end
    teleports[#teleports + 1] = opts.spawn_point or 'ground'; last_tp = { x = x, y = y, z = z, opts = opts, fn = fn, w = w }; return true end,
  key_down = function(k) return held_key == k end,
  hit_rule = function(r) next_rule = next_rule + 1; hit_rules[next_rule] = r; return next_rule end,
  hit_rule_remove = function(id) local had = hit_rules[id] ~= nil; hit_rules[id] = nil; return had end,
  on_chat = function(fn) chat_fn = fn; return true end,
  broadcast = function(t, opts) assert(type(t) == "string" and (opts == nil or type(opts) == "table"), "emf.broadcast takes (text [, opts])"); casts[#casts + 1] = t; return true end,
  take = function(w, entity, item, count, fn, opts)
    assert(w:is_server(), "emf.take needs the server world")
    assert((entity == PLAYER or entity >= 7000) and opts and opts.exact and opts.slot)  -- the player, or a test body (0.15.142)
    pending[#pending + 1] = function()
      local inv_id, s = opts.slot & 0xFFFFFFFF, (opts.slot >> 32) + 1
      local st = comps.Inventory[inv_id].slots[s]
      local taken = 0
      if st.id == item and st.data.count >= count then
        taken = count
        st.data.count = st.data.count - count
        if st.data.count == 0 then st.id, st.data.pide = 0, 0 end
      end
      fn(SW, taken)
    end
    return true
  end,
  give = function(w, player, item, count)
    assert(w:is_server() and player == PLAYER)
    next_pickup = next_pickup + 1
    gives[#gives + 1] = { id = next_pickup, item = item, count = count }
    return next_pickup
  end,
  put = function() error("put not expected") end,
  window = function(id, def, fn) check_def(def); window = { def = def, fn = fn }; return true end,
  window_update = function(id, def) check_def(def); if not window then return false end; window.def = def; return true end,
  window_close = function(id) local w = window; window = nil; if w then w.fn(nil, { kind = "closed", reason = "mod" }) end; return w ~= nil end,
}

-- (0.15.621) saved Fast Dive crater settings from before: Off (0) keeps the boom off, the rest goes (experimental.lua load_saved)
do local e = io.open(TMP .. "\\experimental.json", "w")
  e:write('{"0x00000000000000bb":{"sbj_diveland":0,"sbj_divebase":1},"0x00000000000000cc":{"sbj_diveland":6,"fall":true}}'); e:close() end
do local m = io.open(TMP .. "\\mod.json", "w"); m:write('{"version":"9.9.9","authors":["Tester"],"settings":['
  .. '{"key":"pointer_key","type":"select","default":"right_alt","label":"Pointer key","group":"FlameKit","options":[{"value":"right_alt","label":"Right Alt"},{"value":"right_ctrl","label":"Right Ctrl"}]},'
  .. '{"key":"auto_loot","type":"select","default":"game","label":"Where a monster\'s loot goes","group":"Auto Loot","options":[{"value":"bag","label":"Auto loot to main bag"},{"value":"companion","label":"Auto loot to companion bag"},{"value":"ground","label":"Let loot drop to ground"},{"value":"game","label":"Follow original loot drop behavior"}]},'
  .. '{"key":"map_show","type":"bool","default":true,"label":"Minimap","group":"Minimap"},'
  .. '{"key":"lf_enabled","type":"bool","default":true,"label":"Auto Junk List","group":"Auto Junk List"},'
  .. '{"key":"lf_dump_key","type":"keybind","default":"","label":"Dump key","group":"Auto Junk List"},'
  .. '{"key":"map_toggle_key","type":"keybind","default":"F10","label":"Key that shows and hides the minimap","group":"Minimap"},'
  .. '{"key":"map_size","type":"slider","min":120,"max":480,"step":20,"default":300,"label":"Size","group":"Minimap"},'
  .. '{"key":"map_hide","type":"text","default":"-","label":"Hidden kinds","group":"Minimap"},'
  .. '{"key":"lf_keep_hotbar","type":"bool","default":true,"label":"Never touch the action bar","group":"Auto Junk List"},'
  .. '{"key":"lf_show_all","type":"bool","default":false,"label":"Show all bag items","group":"Auto Junk List"},'
  .. '{"key":"map_clock","type":"bool","default":true,"label":"Show the clock under the minimap","group":"Minimap"}]}'); m:close() end
dofile(MOD .. "/main.lua")
local function join_all() for _, fn in ipairs(joined_fns) do fn(SW, { player = PLAYER, account = ACCOUNT, host = not JOINED }) end end
join_all()
local server = require("features.loot_filter.server")

local UI = JOINED and CW or SW  -- the world keys and the window run in
lose_next_sync = false
local function step(n)
  for _ = 1, n or 1 do
    side = "server"
    local msgs = to_server
    to_server = {}
    for _, data in ipairs(msgs) do
      if lose_next_sync and data:find('"op":"sync"', 1, true) then lose_next_sync = false  -- lost on the way (a test)
      else channel.on_server(SW, { player = PLAYER, account = ACCOUNT }, data) end
    end
    local run = pending
    pending = {}
    for _, f in ipairs(run) do f() end
    if moving then pos[1] = pos[1] + 0.2 end
    local ups = exp_up
    exp_up = {}
    for _, data in ipairs(ups) do channels.exp.on_server(SW, { player = PLAYER, account = ACCOUNT, admin = ADMIN }, data) end
    local pups = prefs_up  -- (0.15.376) the player's choices (core/player_prefs.lua)
    prefs_up = {}
    for _, data in ipairs(pups) do channels.prefs.on_server(SW, { player = PLAYER, account = ACCOUNT }, data) end
    local asks = ptest_up
    ptest_up = {}
    for _, data in ipairs(asks) do channels.party_test.on_server(SW, { player = PLAYER, account = ACCOUNT }, data) end
    if JOINED then server.tick(SW); require("features.experimental").tick(SW); require("features.party").tick(SW); require("features.server_save").tick(SW); require("features.leaderboard").tick(SW); require("features.loot_drop").tick(SW); require("features.chat").tick(SW) else for _, f in ipairs(ticks) do f(SW) end end
    side = "client"
    msgs = to_client
    to_client = {}
    for _, data in ipairs(msgs) do channel.on_player(CW, {}, data) end
    local downs = exp_down
    exp_down = {}
    for _, data in ipairs(downs) do channels.exp.on_player(CW, {}, data) end
    for _, f in ipairs(ticks) do f(CW) end
  end
end
local function pickup(e)
  side = "server"
  events.PickupEvent(SW, e)
  side = "client"
end
local function count(inv_id, item)
  local n = 0
  for _, s in ipairs(comps.Inventory[inv_id].slots) do if s.id == item then n = n + s.data.count end end
  return n
end
-- The panel as the tests use it: the features' tabs (panel / click), as FlameKit's window shows them (the Auto Junk
-- List has its own view instead: ui_list.dat, tested through junk_view). (EMF's panel,
-- core/hub.lua, was removed in 0.15.26; these tests keep its "tab:<n>" and "f<n>:<key>" keys.)
local panel_tab = 1
local function panel_list()
  local kit = require("core.kit")
  local list = {}
  for _, f in ipairs(kit.features) do if f.panel and kit.enabled(f) and f.id ~= "changes" then list[#list + 1] = f end end  -- (What's New: not used here)
  return list
end
local function panel_rows()
  local kit = require("core.kit")
  local list, rows = panel_list(), {}
  if panel_tab > #list then panel_tab = 1 end
  for i, f in ipairs(list) do rows[#rows + 1] = { button = "tab:" .. i, text = f.title, same_line = i > 1, selected = i == panel_tab } end
  rows[#rows + 1] = { separator = true }
  local own = kit.call(list[panel_tab], "panel", UI) or {}
  for _, r in ipairs(own) do
    local c = {}
    for k, v in pairs(r) do c[k] = v end
    for _, fld in ipairs({ "button", "row", "slot", "key" }) do if type(c[fld]) == "string" then c[fld] = "f" .. panel_tab .. ":" .. c[fld] end end
    rows[#rows + 1] = c
  end
  check_def({ place = "centre", rows = rows })
  return rows
end
local function toggle_panel()
  if window then window = nil return end
  local kit = require("core.kit")
  window = {
    def = setmetatable({}, { __index = function(_, k)
      if k == "rows" then return panel_rows() end
      if k == "title" then return string.format("%s v%s by %s", kit.name, kit.version, kit.author) end
    end }),
    fn = function(w, ev)
      local tab = ev.key:match("^tab:(%d+)$")
      if tab then panel_tab = tonumber(tab) return end
      local n, own = ev.key:match("^f(%d+):(.+)$")
      local f = n and panel_list()[tonumber(n)]
      if f then kit.call(f, "click", w, own, false) end
    end,
  }
end
-- The Experimental window's rows (0.15.74: Fast Travel, PvP, the test bodies moved there from the F4 tab). find_row
-- looks in the F4 window first, then there; a button of the Experimental window has the key "W:<key>".
local function exp_rows()
  local out = {}
  for _, r in ipairs(require("features.experimental").window_rows(UI) or {}) do
    local c = {}
    for k, v in pairs(r) do c[k] = v end
    if c.button then c.button = "W:" .. c.button end
    out[#out + 1] = c
  end
  return out
end
local function click(key)
  if key:sub(1, 2) == "W:" then
    local kit = require("core.kit")
    for _, f in ipairs(kit.features) do if f.id == "experimental" then kit.call(f, "click", UI, key:sub(3)) end end
    return
  end
  window.fn(UI, { kind = "click", key = key })
end
local function find_row(pattern, key)
  for _, r in ipairs(window.def.rows) do
    if (r.text or r.heading or ""):find(pattern) and (not key or (r.button or ""):find(key, 1, true)) then return r end
  end
  for _, r in ipairs(exp_rows()) do
    if (r.text or r.heading or ""):find(pattern) and (not key or (r.button or ""):find(key, 1, true)) then return r end
  end
end
local function check(cond, what) if not cond then error("FAILED: " .. what, 2) end print("ok   " .. what) end
do  -- (0.15.76) FlameKit's announcements go to the Messages window (features/chat.lua), no longer the game's chat:
  -- `casts` now collects them there, and emf.broadcast must not be used any more
  local chat = require("features.chat")
  local real = chat.announce
  chat.announce = function(w, t, k, n) casts[#casts + 1] = t; return real(w, t, k, n) end
  local real_broadcast = emf.broadcast
  emf.broadcast = function(...) broadcasts = broadcasts + 1; return real_broadcast(...) end
end
local SYNC = JOINED and 40 or 3  -- steps until a change has reached the server half

step(3)

-- FlameKit's window, the Auto Junk List's own view: what it shows comes from ui_list.dat (features/native_ui.lua), its
-- clicks go back through ui_actions.txt ("<n> junk|keep <debug name>", "dump -", "auto 1|0", "action drop|delete")
local action_n = 9000000000000
local action_lines = {}
local function ui_action(what, arg)
  action_n = action_n + 1
  action_lines[#action_lines + 1] = action_n .. " " .. what .. " " .. arg
  local f = io.open(TMP .. "\\ui_actions.txt", "w"); f:write(table.concat(action_lines, "\n") .. "\n"); f:close()
end
local function junk_view()
  step(11)  -- native_ui reads the clicks every 3 steps and writes the view every 10
  local f = io.open(TMP .. "\\ui_list.dat", "r")
  local t = f and f:read("a") or ""
  if f then f:close() end
  local v = { bag = {}, junk = {}, text = t }
  for line in t:gmatch("[^\n]+") do
    local auto, action = line:match("^O (%d) (%a+)$")
    if auto then v.auto, v.action = auto == "1", action end
    v.warning = v.warning or line:match("^W\t(.*)$")
    local fl = {}
    for field in (line .. "\t"):gmatch("([^\t]*)\t") do fl[#fl + 1] = field end
    if fl[1] == "B" or fl[1] == "J" then
      table.insert(fl[1] == "B" and v.bag or v.junk, { id = tonumber(fl[2], 16), count = tonumber(fl[3]), debug = fl[4],
        rarity = tonumber(fl[5]), level = fl[6], type = fl[7], name = fl[8] })
    end
  end
  return v
end
local function tile(list, pattern)
  for _, e in ipairs(list) do if e.name:find(pattern) then return e end end
end

-- mark Twigs as junk by clicking its tile in the bag
local v = junk_view()
check(v.text:find("\nend\n$") ~= nil, "ui_list.dat is written, complete")
local twigs = tile(v.bag, "^Twigs")
check(twigs and twigs.debug == "Material_T1_Twigs" and tile(v.junk, "^Twigs") == nil, "a bag tile for Twigs, not junk yet")
check(twigs.type == "Material, tier 1" and twigs.count == 42, "a material's tile: its type, and how many you carry (" .. tostring(twigs.count) .. ")")
check(tile(v.bag, "^Sword") == nil and tile(v.bag, "^Torch") == nil and tile(v.bag, "Farmer") == nil,
  "weapons, tools and summoning items are not offered")
check(tile(v.bag, "Ceiling") == nil, "a building blueprint is not offered")
check(tile(v.bag, "^String") ~= nil, "a material whose name merely contains 'ring' is offered")
ui_action("junk", "Material_T1_Twigs")
v = junk_view()
check(tile(v.junk, "^Twigs") ~= nil and tile(v.bag, "^Twigs") == nil, "after the click Twigs is on the junk list, not among the bag's tiles")
step(SYNC)
check(count(201, 0x11) == 37, "marking does not remove anything by itself")
local f = io.open(TMP .. "\\junk_list.json"); local saved = f:read("a"); f:close()
check(saved:find("Material_T1_Twigs", 1, true) ~= nil, "junk_list.json holds the debug name")
check((pdata[ACCOUNT] or ""):find("Material_T1_Twigs", 1, true) ~= nil, "the server half saved the player's list with the world")

-- auto: a pickup of a junk item removes the junk stacks a few steps later
pickup({ itemId = 0x22, itemCount = 5, pickedUpByEntityId = PLAYER, pickedUpFromEntityId = 0 })
step(10)
check(count(201, 0x11) == 37, "a pickup of something else removes nothing")
pickup({ itemId = 0x11, itemCount = 3, pickedUpByEntityId = 999, pickedUpFromEntityId = 0 })
step(10)
check(count(201, 0x11) == 37, "another player's pickup removes nothing of yours")
pickup({ itemId = 0x11, itemCount = 3, pickedUpByEntityId = PLAYER, pickedUpFromEntityId = 0 })
step(10)
check(count(201, 0x11) == 0, "your pickup of junk empties the backpack of it")
check(count(202, 0x11) == 0, "(0.15.189, owner) the action bar is emptied of junk too")
check(count(201, 0x22) == 50, "other items are untouched")
step(16)  -- (0.15.378) the Loot tab's file is written 4 times a second
check(hud.loot == "Junk discarded: Twigs x42", "(0.15.378, owner: junk lines go to the Loot tab) the Loot tab says what was discarded: " .. tostring(hud.loot))
check(hud.loot_colour == "#ff4a3d", "the line is red")
check(hud.label == "FlameKit v9.9.9", "the label line carries the version while show_label is on (the DLL uses it for the main screen): " .. tostring(hud.label))
step(500)
check(hud.messages >= 1, "the message stays in the Messages window's list")
settings.show_label = false
step(1)
check(hud.label == "FlameKit v9.9.9", "(0.15.196) the label cannot be switched off")
settings.show_label = true
-- build mode: ClientPlayerInput.data.mask's two low bits (the building cursors) are set while the building tool is out
check(hud.build == false, "not building: no build line")
comps.ClientPlayerInput[PLAYER].data.mask = 3
step(2)
check(hud.build == true, "the building tool is out (mask 3): ui_hud.dat says build 1, all of FlameKit hides")
settings.ui_hide_build = false
step(2)
check(hud.build == false, "with the setting off, nothing is hidden")
settings.ui_hide_build = true
comps.ClientPlayerInput[PLAYER].data.mask = 0
comps.ClientPlayerInput[PLAYER].data.cursorInput.primaryTransform.position.x = 12345  -- stays after build mode (measured)
step(2)
check(hud.build == false, "the tool is put away (mask 0, the cursor where it was): the line goes, FlameKit comes back")
comps.ClientPlayerInput[PLAYER].data.mask = 256
step(2)
check(hud.build == false, "mask 256 (seen while playing normally) is not build mode")
local newest_before = hud.loot_newest
comps.Inventory[201].slots[1] = stack(0x11, 4)
pickup({ itemId = 0x11, itemCount = 4, pickedUpByEntityId = PLAYER, pickedUpFromEntityId = 0 })
step(10)
step(16)
check(count(201, 0x11) == 0 and hud.loot_newest > newest_before, "junk goes, and the Loot tab always says so (0.15.106: no setting to switch it off)")
check(next(emf_hud) == nil, "nothing is drawn by EMF: no emf.hud line")

-- gear, tools and summoning items are never junk, whatever a list or a command says
reset_world()
step(30)
side = "server"
channel.on_server(SW, { player = PLAYER, account = ACCOUNT }, emf.json.encode({ op = "sync",
  items = { "Material_T1_Twigs", "Weapon_T1_Sword", "Tool_T1_Torch", "NPC_Crafter_Farmer01" }, opts = { auto = false, action = "delete" } }))
side = "client"
check(pdata[ACCOUNT]:find("Twigs") ~= nil, "the server keeps the list (kept kinds stay on it, but are never removed: below)")
ui_action("auto", "0")
check(junk_view().auto == false and settings.lf_auto == false, "the Auto button switches the setting, and the view shows it")
step(SYNC)
pickup({ itemId = 0x11, itemCount = 3, pickedUpByEntityId = PLAYER, pickedUpFromEntityId = 0 })
step(10)
check(count(201, 0x11) == 37, "with auto off a pickup removes nothing")
check(tile(junk_view().junk, "^Twigs") ~= nil, "the view follows the bag by itself")
ui_action("dump", "-")
step(10)
check(count(201, 0x11) == 0, "dump removes the junk in the backpack")
check(count(201, 0x33) == 1 and count(201, 0x55) == 1 and count(201, 0x66) == 1, "sword, torch and summoning item are still there")
check(count(203, 0x33) == 1, "worn equipment is never touched")
-- Show all bag items (lf_show_all): the sword is offered, can be put on the list, and goes on a dump
check(tile(junk_view().bag, "^Sword") == nil, "the sword is not offered while Show all bag items is off")
ui_action("opt", "b:lf_show_all")
step(6)
check(settings.lf_show_all == true, "Show All Bag Items is switched on from the view: " .. tostring(settings.lf_show_all))
check(tile(junk_view().bag, "^Sword") ~= nil, "with Show all bag items on, the sword is offered")
ui_action("junk", "Weapon_T1_Sword")
step(SYNC + 40)
ui_action("dump", "-")
step(10)
check(count(201, 0x33) == 0, "and a dump removes it")
check(count(203, 0x33) == 1, "worn equipment is still never touched")
ui_action("opt", "b:lf_show_all")
step(SYNC + 40)
check(settings.lf_show_all == false, "and off again")
ui_action("dump", "-")
step(5)
check(hud.status == "No junk in your bag.", "a dump with nothing to do says so: " .. tostring(hud.status))

-- drop mode: put on the ground at once (core/ground_loot.lua: the game's pickup, in this game's layout); a drop the game's
-- auto loot takes straight back gets one warning
reset_world()
settings.lf_auto = true
ui_action("action", "drop")
check(junk_view().action == "drop" and settings.lf_action == "drop", "the Drop/Delete choice switches to drop")
step(SYNC)
local spawned_before = #spawned
local function drops()
  local list = {}
  for i = spawned_before + 1, #spawned do
    local d = spawned[i].c and spawned[i].c.DynamicRuntimePickupItem and spawned[i].c.DynamicRuntimePickupItem.data
    if d then list[#list + 1] = { id = 950 + i, item = d.itemId, count = d.pickupAmount } end
  end
  return list
end
pickup({ itemId = 0x11, itemCount = 3, pickedUpByEntityId = PLAYER, pickedUpFromEntityId = 0 })
step(10)
local dropped = 0
for _, g in ipairs(drops()) do if g.item == 0x11 then dropped = dropped + g.count end end
-- (0.15.189) the 5 on the action bar go too: 42 in 3 stacks
check(dropped == 42 and count(201, 0x11) == 0 and count(202, 0x11) == 0 and #drops() == 3 and #gives == 0,
  "drop mode puts the taken stacks on the ground as the game's pickups (never emf.give: 2026-12-03)")
local n_drops = #drops()
comps.Inventory[201].slots[1] = stack(0x11, 30)
pickup({ itemId = 0x11, itemCount = 30, pickedUpByEntityId = PLAYER, pickedUpFromEntityId = drops()[1].id })
step(10)
check(count(201, 0x11) == 30 and #drops() == n_drops, "a drop that came back stays in the bag (no loop)")
-- (2026-12-03, owner: "one of the items in my bag is flickering. It's Sulfer") a drop the game refuses: the stack goes
-- back into the bag once and stays there; its put-back (a pickup) never starts the same drop again
do
  comps.Inventory[201].slots[1] = stack()
  local real_spawn, real_put = emf.spawn, emf.put
  local puts, tries = {}, 0
  emf.spawn = function() tries = tries + 1 return nil end
  emf.put = function(w, who, item, n, fn, opts)
    puts[#puts + 1] = { who = who, item = item, n = n }
    comps.Inventory[201].slots[1] = stack(item, n)
    pickup({ itemId = item, itemCount = n, pickedUpByEntityId = PLAYER, pickedUpFromEntityId = 0 })
    return true
  end
  comps.Inventory[201].slots[1] = stack(0x11, 12)
  pickup({ itemId = 0x11, itemCount = 12, pickedUpByEntityId = PLAYER, pickedUpFromEntityId = 0 })
  step(60)
  emf.spawn, emf.put = real_spawn, real_put
  check(#puts == 1 and puts[1].item == 0x11 and puts[1].n == 12 and count(201, 0x11) == 12,
    "a refused drop goes back into the bag once and stays (puts " .. #puts .. ", tries " .. tries .. ")")
  comps.Inventory[201].slots[1] = stack(0x11, 30)
end
for i = #spawned, spawned_before + 1, -1 do table.remove(spawned, i) end  -- the monster tests below count their own
-- the game's auto loot is on (the mock's flags have bit 12): a notice stays on screen while junk is set to drop
step(70)
local function notice()
  local f = io.open(TMP .. "\\ui_notices.dat", "r")
  if not f then return nil end
  local t = f:read("a")
  f:close()
  return t:match("\nn autoloot ff5a50 ([^\n]*)") or t:match("^n autoloot ff5a50 ([^\n]*)"), t
end
local function yells()
  local n = 0
  local f = io.open(TMP .. "\\ui_messages.dat", "r")
  if not f then return 0 end
  for line in f:lines() do if line:find("Auto%-Collect Scattered Loot") then n = n + 1 end end
  f:close()
  return n
end
local text, whole = notice()
check(text and text:find("Auto%-Collect Scattered Loot") and whole:find("\nend\n$"), "auto loot on and junk dropped: a red notice in ui_notices.dat (the Notices window)")
check(yells() == 1, "and (0.15.278, owner: every status notice also goes to Messages) once in the Messages window")
check((junk_view().warning or ""):find("Auto%-Collect Scattered Loot") ~= nil, "and the window's Auto Junk List view shows the warning over the bag")
check((hud.autoloot or "") == "", "no extra line is left on the screen")
ui_action("action", "delete")
check(junk_view().action == "delete" and junk_view().warning == nil and notice() == nil, "junk set to delete: the notice and the line go")
ui_action("action", "drop")
check(junk_view().action == "drop" and junk_view().warning ~= nil and notice() ~= nil, "back to drop: both are back")
step(SYNC)
comps.PlayerInput[PLAYER].fromClientSettings.flags = 0x0853
step(70)
check(notice() == nil and junk_view().warning == nil, "auto loot switched off in the game: the notice and the line go")
comps.Inventory[201].slots[1] = stack()

-- the chat command runs on the server half and the player's own game follows
local function cmd(words)
  side = "server"
  sender = JOINED and { chat = true, entity = PLAYER, account = ACCOUNT } or nil
  commands.junk(SW, words)
  side = "client"
end
cmd({ "add", "Material", "T1", "Stone" })
check(replies[#replies]:find("is junk now"), "junk add finds an item typed with spaces")
cmd({ "add", "Weapon_T1_Sword" })
check(replies[#replies]:find("cannot be junk"), "junk add refuses a weapon: " .. replies[#replies])
cmd({ "add", "nonsense" })
check(replies[#replies]:find("no item named"), "junk add refuses an unknown item")
step(31)
check(tile(junk_view().junk, "^Stone") ~= nil, "the view's junk list shows Stone, added by the command")
f = io.open(TMP .. "\\junk_list.json"); saved = f:read("a"); f:close()
check(saved:find("Material_T1_Stone", 1, true) ~= nil, "and junk_list.json has it")
ui_action("keep", "Material_T1_Stone")
check(tile(junk_view().junk, "^Stone") == nil, "clicking a junk tile takes it off the list")
step(SYNC)
check(not pdata[ACCOUNT]:find("Material_T1_Stone", 1, true), "and off the server half's list")
cmd({ "list" })
cmd({ "clear" })
cmd({ "clear", "yes" })
step(31)
check(#junk_view().junk == 0, "junk clear yes empties the list")
if JOINED then  -- a list lost on the way (the server's link may drop the first message while the game loads)
  lose_next_sync = true
  ui_action("junk", "Material_T1_Stone")
  step(60)
  check(not (pdata[ACCOUNT] or ""):find("Material_T1_Stone", 1, true), "the list was lost on the way: the server does not have it")
  step(320)
  check((pdata[ACCOUNT] or ""):find("Material_T1_Stone", 1, true) ~= nil, "unconfirmed, the game sends it again within about 5 s: now the server has it")
  ui_action("keep", "Material_T1_Stone")
  step(SYNC + 20)
end
-- a list that comes while the player is connected but not in the world yet (EMF: entity 0) waits for their join
do
  side = "server"
  channel.on_server(SW, { player = 0, account = ACCOUNT }, emf.json.encode({ op = "sync", items = { "Material_T1_Moss" },
    opts = { auto = true, action = "drop" } }))
  local before = (pdata[ACCOUNT] or ""):find("Material_T1_Moss", 1, true)
  for _, fn in ipairs(joined_fns) do fn(SW, { player = PLAYER, account = ACCOUNT }) end
  side = "client"
  check(not before and (pdata[ACCOUNT] or ""):find("Material_T1_Moss", 1, true) ~= nil,
    "a list sent before the player was in the world is taken the moment they join")
  step(SYNC + 40)  -- the player's own list again
end

toggle_panel()  -- the other features' tabs (panel rows), as the tests drive them
-- the Minimap tab's marker filters
click("tab:1")
step(2)
click(find_row("Ancient Spires", "f:sp").button)
step(2)
check(settings.map_hide == "sp" and not find_row("Ancient Spires", "f:sp").selected, "a marker filter switched off is written to map_hide")
click(find_row("Hide all").button)
step(2)
check(#settings.map_hide > 60 and settings.map_hide:find("m9", 1, true), "Hide all lists every filter")
click(find_row("Show all").button)
step(2)
check(settings.map_hide == "-" and find_row("Ancient Spires", "f:sp").selected, "Show all clears the list")

-- the Experimental tab: the host's (or the server's) switches
local function rule_count() local n = 0; for _ in pairs(hit_rules) do n = n + 1 end; return n end
click("tab:2")
step(JOINED and 310 or 2)
local sw = find_row("Shroud Damage", "sw:shroud")
check(sw ~= nil and not sw.selected and rule_count() == 0, "the Experimental tab lists the shroud switch, off, and no rule is set")
click(find_row("Shroud Damage", "sw:shroud").button)
step(3)
sw = find_row("Shroud Damage", "sw:shroud")
local r = select(2, next(hit_rules)) or {}
check(sw.selected == true and rule_count() == 1 and r.kinds == "shroud" and r.to == PLAYER and r.cancel == true,
  "switched on: one rule cancels shroud damage for this player only")
local ef = io.open(TMP .. "\\experimental.json"); local etext = ef:read("a"); ef:close()
check(etext:find('"shroud":true', 1, true) ~= nil, "experimental.json keeps it")
if not JOINED then
  check(not etext:find("sbj_diveland", 1, true) and not etext:find("sbj_divebase", 1, true), "(0.15.621) the old crater settings are gone from experimental.json")
  check(etext:find('"0x00000000000000bb":{[^}]*"sbj_diveboom":0') ~= nil, "a saved landing of Off keeps the boom off")
  check(etext:find('"0x00000000000000cc":{[^}]*"fall":true') ~= nil and not etext:find('"0x00000000000000cc":{[^}]*sbj_diveboom'), "a saved crater: the boom on (the default), the rest kept")
end
check(#casts == 1 and casts[1] == "a player turned ON no shroud damage.", "everyone is told in the chat when a player switches an option on: " .. tostring(casts[1]))
step(JOINED and SYNC + 5 or 5)
do  -- (0.15.139, owner) also in everyone's Notices window, orange, about 10 seconds
  local nf = io.open(TMP .. "\\ui_notices.dat", "r"); local nt = nf and nf:read("a") or ""; if nf then nf:close() end
  check(nt:find("n announce_%d+ ff9632 a player turned ON no shroud damage%.") ~= nil,
    "and orange in the Notices window (0.15.139, owner): " .. nt:gsub("\n", "|"))
end
step(JOINED and 700 - SYNC - 5 or 0)
check(rule_count() == 1, "the rule stays while the player is here")
click(find_row("Shroud Damage", "sw:shroud").button)
step(3)
check(rule_count() == 0 and not find_row("Shroud Damage", "sw:shroud").selected, "switched off: the rule is gone")
-- PvP (0.15.65): faction 1 (HitAll) while on, 7 again when off; one rule scales player-on-player hits
do  -- the Experimental window's file (0.15.74): Fast Travel first, then PvP, then the test monsters
  step(12)
  local ef2 = io.open(TMP .. "\\ui_exp.dat")
  local t = ef2 and ef2:read("a") or ""
  if ef2 then ef2:close() end
  local a, b, c = t:find("Fast Travel", 1, true), t:find("PvP (free-for-all)", 1, true), t:find("Test monsters", 1, true)
  -- (hosted: the test's client world has no player accounts, so the file only says "Asking the server..." there)
  check(t:match("^gen\t%d+\n") and t:match("end\n$") and (not JOINED or (a and b and c and a < b and b < c)),
    "ui_exp.dat holds the Experimental window: Fast Travel, then PvP, then the test monsters")
  check(not find_row("PvP", "sw:pvp").button:find("^f"), "PvP is no longer in the F4 tab")
end
local pv = find_row("PvP", "sw:pvp")
check(pv ~= nil and not pv.selected and comps.Faction[PLAYER].faction == 7, "the PvP switch is listed, off, and the player is faction 7")
click(pv.button)
step(3)
r = select(2, next(hit_rules)) or {}
check(find_row("PvP", "sw:pvp").selected == true and comps.Faction[PLAYER].faction == 1, "PvP on: the player has faction 1 (HitAll)")
check(rule_count() == 1 and r.from == PLAYER and r.to == "objects" and r.cancel == true,
  "and one rule: the PvP player's hits never damage buildings (0.15.130); no damage scaling (0.15.128)")
check(casts[#casts] == "a player joined PvP!", "everyone is told: " .. tostring(casts[#casts]))
do  -- (0.15.134, owner) hit by another PvP player: PvP cannot be left for 60 s
  local X = require("features.experimental")
  local OTHER = 102
  X._online_test(OTHER, "0x00000000000000cc", true)  -- another player with PvP on, for the test
  -- (0.15.136, owner) a heal, a buff (0 damage) or regeneration from another PvP player does not start it
  for _, fn in ipairs(hit_fns) do fn(SW, { kind = "hit", attacker = OTHER, target = PLAYER, amount = -25, healing = true }) end
  for _, fn in ipairs(hit_fns) do fn(SW, { kind = "hit", attacker = OTHER, target = PLAYER, amount = 0 }) end
  check(require("features.experimental").pvp_lock_left(ACCOUNT) == 0, "a heal or a buff from a PvP player: no cool-down")
  for _, fn in ipairs(hit_fns) do fn(SW, { kind = "hit", attacker = OTHER, target = PLAYER, amount = 10 }) end
  check(require("features.experimental").pvp_lock_left(ACCOUNT) == 60, "damage from a PvP player: 60 s")
  click(find_row("PvP", "sw:pvp").button)
  step(SYNC)
  check(find_row("PvP", "sw:pvp").selected == true and find_row("you can leave PvP in") ~= nil,
    "hit by a PvP player: switching PvP off is refused, with the seconds left")
  step(35)  -- (0.15.134, owner) the Party list shows everyone the cool-down
  local plist
  if JOINED then plist = party_down[#party_down] or "" else local pf = io.open(TMP .. "\\ui_party.dat", "r"); plist = pf and pf:read("a") or ""; if pf then pf:close() end end
  check(plist:find("\nv\tpvp\nv\tlock\t%d+") ~= nil, "the Party list carries the PvP cool-down's seconds: " .. plist:gsub("\n", "|"):sub(1, 160))
  X._online_test(OTHER, nil)
  require("features.experimental")._pvp_hit_reset(ACCOUNT)  -- the cool-down over (no clock jump: a joined player would time out)
end
do  -- (0.15.136, owner) dying with PvP on ends PvP, cool-down or not
  for _, fn in ipairs(hit_fns) do fn(SW, { kind = "hit", attacker = 999, target = PLAYER, amount = 10 }) end
  for _, fn in ipairs(died_fns) do fn(SW, { player = PLAYER, account = ACCOUNT, name = "Ninechars", killer = 0 }) end
  step(SYNC)
  check(find_row("PvP", "sw:pvp").selected ~= true and casts[#casts] == "a player has left PvP.",
    "died with PvP on: PvP is off and everyone is told: " .. tostring(casts[#casts]))
  casts[#casts] = nil
  click(find_row("PvP", "sw:pvp").button)  -- on again for the tests below
  step(SYNC)
  casts[#casts] = nil
  check(find_row("PvP", "sw:pvp").selected == true, "and it can be switched on again")
  -- killed by another player: the kill line says it all, no "has left PvP" line too (0.15.136, owner)
  local old_acc = SW.account
  SW.account = function(w, id) if id == 777 then return "0x00000000000000dd" end return old_acc(w, id) end
  local before = #casts
  for _, fn in ipairs(died_fns) do fn(SW, { player = PLAYER, account = ACCOUNT, name = "Ninechars", killer = 777 }) end
  step(SYNC)
  local left_line = false
  for i = before + 1, #casts do if casts[i]:find("has left PvP", 1, true) then left_line = true end end
  check(find_row("PvP", "sw:pvp").selected ~= true and not left_line, "killed by a player: PvP off, and only the kill line goes out")
  for i = #casts, before + 1, -1 do casts[i] = nil end
  SW.account = old_acc
  if commands.board_reset then commands.board_reset(SW, {}) end  -- that death went on the PvP Leaderboard: cleared again
  os.remove(TMP .. "\\leaderboard.json")
  click(find_row("PvP", "sw:pvp").button)
  step(SYNC)
  casts[#casts] = nil
end
do  -- (0.15.132, owner) pets and farm animals near a PvP player take no damage from players
  comps.IsTame = { [900] = {} }
  local pos_pet = SW.position
  SW.position = function(self, id) if id == 900 then return 3, 0, 4 end return pos_pet(self, id) end
  require("features.experimental")._scan_max(1)  -- (0.15.137) one entity per call: the pass must go on over the next steps
  step(125)
  local found
  for _, x in pairs(hit_rules) do if x.to == 900 and x.from == "players" and x.cancel then found = true end end
  check(found, "a pet near a PvP player: a rule, no damage from players")
  SW.position = pos_pet
  step(125)
  found = false
  for _, x in pairs(hit_rules) do if x.to == 900 then found = true end end
  check(not found, "the pet is no longer near: its rule is gone")
  require("features.experimental")._scan_max(6000)
  comps.IsTame = nil
end
do  -- (0.15.121, owner) in orange in the Messages window
  local mf = io.open(TMP .. "\\ui_messages.dat", "r")
  local mt = mf and mf:read("a") or ""
  if mf then mf:close() end
  check(JOINED or mt:find("ff9632 a player joined PvP!", 1, true) ~= nil, "the PvP line is orange in Messages")
end
if not JOINED then  -- (0.15.109) the party list says who has PvP on (host: the list is written right here)
  step(35)
  local pf = io.open(TMP .. "\\ui_party.dat", "r")
  local pt = pf and pf:read("a") or ""
  if pf then pf:close() end
  check(pt:find("\nv\tpvp\n", 1, true) ~= nil, "the party list marks a player with PvP on: " .. pt:gsub("\n", "|"):sub(1, 200))
else
  local before = #party_down
  step(35)
  check(#party_down > before and party_down[#party_down]:find("\nv\tpvp", 1, true) ~= nil, "the party list sent to players marks PvP on")
end
comps.Faction[PLAYER].faction = 7  -- the game sets it back (a death, say)
step(2)
check(comps.Faction[PLAYER].faction == 1, "a faction the game set back is written again")
-- monsters ignore faction 1 players by themselves: each monster near a PvP player is told it is threatened by them
comps.DynamicEnemy01BehaviorState = { [901] = {} }
local function aslot() return { state = 0, entityId = 0, targetId = 0, faction = 0, aggro = 0 } end
comps.DynamicAggro[901] = { targets = { aslot(), aslot(), aslot(), aslot(), aslot(), aslot() } }
comps.DynamicAggro[901].targets[1] = { state = 3, entityId = 777, targetId = 777, faction = 3, aggro = 50 }  -- the game's own candidate
comps.NetworkHealth = comps.NetworkHealth or {}
comps.Faction[901] = { faction = 3 }  -- a Vukah
local pos0 = SW.position
SW.position = function(self, id) if id == 901 then return 5, 0, 5 end return pos0(self, id) end
step(125)
local th = emitted[#emitted] or { f = {} }
check(th.kind == "server" and th.name == "AddThreatTargetEvent" and th.f.attackerId == 901 and th.f.targetId == PLAYER,
  "a monster near a PvP player is pointed at them (AddThreatTargetEvent)")
step(2)
local ag = comps.DynamicAggro[901].targets
check(ag[1].entityId == 777 and ag[2].entityId == PLAYER and ag[2].state == 3 and ag[2].faction == 7 and ag[2].aggro > 40,
  "and the PvP player is put in a free slot of its threat table (Alarmed, faction 7), the game's own candidate stays")
ag[2].aggro = 75
step(2)
check(ag[2].aggro == 75, "after that the game's own aggro is left alone")
ag[2].aggro = 3
step(2)
check(ag[2].aggro == 20, "it is only kept from falling to nothing while the player is near")
SW.position = pos0
comps.DynamicEnemy01BehaviorState, comps.Faction[901], comps.DynamicAggro = {}, nil, {}
ef = io.open(TMP .. "\\experimental.json"); etext = ef:read("a"); ef:close()
check(not etext:find("pvp", 1, true), "PvP is never saved: it is off again next time")
click(find_row("PvP", "sw:pvp").button)
step(3)
check(comps.Faction[PLAYER].faction == 7 and rule_count() == 0 and not find_row("PvP", "sw:pvp").selected,
  "PvP off: faction 7 again and no rule left")
check(casts[#casts] == "a player has left PvP.", "everyone is told it is off: " .. tostring(casts[#casts]))
casts[#casts], casts[#casts - 1] = nil, nil  -- the glider test below counts the shroud lines only
do  -- (0.15.118, owner: no cheating in PvP) PvP holds every other option off, except the glider; they come back after
  local casts_before = #casts
  local function fall_rules() local n = 0; for _, x in pairs(hit_rules) do if x.kinds == "fall" then n = n + 1 end end; return n end
  click(find_row("Fall Damage", "sw:fall").button)
  step(3)
  check(fall_rules() == 1 and find_row("Fall Damage", "sw:fall").selected, "No Fall Damage on before PvP")
  click(find_row("PvP", "sw:pvp").button)
  step(3)
  local fr = find_row("Fall Damage", "sw:fall")
  check(fall_rules() == 0 and not fr.selected and fr.disabled and fr.text:find("off in PvP", 1, true),
    "PvP on: No Fall Damage is off, greyed out, and says so")
  local gr = find_row("Glider", "sw:fly")
  check(gr and not gr.disabled, "the Enhanced Glider stays usable in PvP")
  click(fr.button)
  step(3)
  check(fall_rules() == 0, "a click on a held option does nothing")
  local ef3 = io.open(TMP .. "\\experimental.json"); local et3 = ef3:read("a"); ef3:close()
  check(et3:find('"fall":true', 1, true) ~= nil, "the player's choice stays saved")
  click(find_row("PvP", "sw:pvp").button)
  step(3)
  check(fall_rules() == 1 and find_row("Fall Damage", "sw:fall").selected and not find_row("Fall Damage", "sw:fall").disabled,
    "PvP off: No Fall Damage works again")
  click(find_row("Fall Damage", "sw:fall").button)
  step(3)
  check(rule_count() == 0, "and off again for the tests below")
  for i = #casts, casts_before + 1, -1 do casts[i] = nil end
end
-- PvP test bodies (0.15.66): the duelist gets faction 1, a rule against buildings and one per animal near it
comps.NetworkHealth = { [951] = { health = 100 } }
comps.Faction[951] = { faction = 3 }
comps.Faction[900] = { faction = 5 }  -- an animal (Wildlife) next to it
comps.CurrentTransform = { [PLAYER] = { transform = { orientation = { x = 0, y = 0, z = 0, w = 1 } } } }
local real_position = SW.position
local function near(self, id) if id == 951 or id == 900 or id == 901 then return 1, 0, 3 end return real_position(self, id) end
SW.position = near
local rb = rule_count()
click(find_row("^Spawn Monsters$").button)
step(40)
local function non_boss(g)
  for _, m in ipairs(require("core.monsters")) do if m[3] == g then return not m[4] end end
  return false
end
check(#spawned == 1 and non_boss(spawned[1].guid) and spawned[1].z == 3, "the duelist (Random, the default: 0.15.139) is a non-boss monster, 3 m in front of the player")
check(comps.Faction[951].faction == 1, "and given faction 1 (HitAll)")
check(rule_count() == rb and find_row("^Spawn Monsters$").selected, "no protection rules for test monsters (0.15.137, owner)")
click(find_row("Remove").button)
step(40)
check(destroyed[1] == 951 and rule_count() == rb and not find_row("^Spawn Monsters$").selected, "Remove: the duelist and its rules are gone")
-- the duelist's kind and level (0.15.70): picked in the tab, sent with the spawn
comps.Level = { [952] = { dataStorage = { 1, 0 } } }
comps.DynamicEnemyScaling = { [952] = { nextUpdateTime = { value = 99 } } }
comps.NetworkHealth[952] = { health = 100 }
comps.Faction[952] = { faction = 6 }
local dd
for _, r in ipairs(exp_rows()) do if r.options then dd = r end end
check(dd ~= nil and dd.text == "Random" and not dd.options[1].heading and dd.options[1].text == "Random" and dd.options[1].selected
  and dd.options[1].key == "dbg:what:random", "the duelist drop-down: Random on top, chosen by default (0.15.139): " .. tostring(dd and dd.text))
local heads, wolf = 0, nil
for _, o in ipairs(dd.options) do
  if o.heading then heads = heads + 1 end
  if o.text == "Wolf" then wolf = o end
end
check(heads == 7 and #dd.options == 189 + 7 + 1 and wolf ~= nil, "with every monster under 7 group headings")
click("W:" .. wolf.key)
step(12)
click(find_row("^25$").button)
step(12)
dd = nil
for _, r in ipairs(exp_rows()) do if r.options then dd = r end end
check(dd.text == "Beasts: Wolf" and find_row("^25$").selected and find_row("^>$") == nil and find_row("^<$") == nil,
  "the drop-down shows the pick, level 25 is lit, no < > stepper any more (0.15.136)")
click(find_row("^Spawn Monsters$").button)
step(40)
check(#spawned == 2 and spawned[2].guid == "478381c5-585f-4264-b373-dbb1ea596eca", "the duelist is the picked creature")
check(comps.Level[952].dataStorage[1] == 25 and comps.DynamicEnemyScaling[952].nextUpdateTime.value == 0, "at the picked level")
click(find_row("Remove").button)
step(40)
-- (0.15.81) the dummy is picked the same way, from its own drop-down (the first one), and gets faction 7 (harmless)
do
  local ddum
  for _, r in ipairs(exp_rows()) do if r.options and not ddum then ddum = r end end
  check(ddum and ddum.text == "Dummy: Player-like" and ddum.options[1].heading and ddum.options[1].text == "Dummy",
    "the dummy has its own drop-down, the player-like body first")
  local boar
  for _, o in ipairs(ddum.options) do if o.text == "Boar" then boar = o end end
  click("W:" .. boar.key)
  step(12)
  comps.Faction[953] = { faction = 6 }
  comps.NetworkHealth[953] = { health = 100 }
  comps.Level[953] = { dataStorage = { 1, 0 } }
  click(find_row("^Spawn Dummy$").button)
  step(40)
  check(comps.Level[953].dataStorage[1] == 50, "the dummy is level 50 (0.15.129, owner: 100 was too high)")
  check(spawned[3] and spawned[3].guid == boar.key:match("dbg:dwhat:(.+)$") and comps.Faction[953].faction == 3,
    "the dummy is the picked monster, with the monsters' faction 3: anyone can hit it (0.15.134)")
  local harmless
  for _, x in pairs(hit_rules) do if x.from == 953 and x.cancel and x.to == nil then harmless = true end end
  check(harmless, "and a rule cancels all of its own hits: it never hurts anyone")
  -- (0.15.139, owner: it must not attack back) its threat table and target are emptied every step
  comps.DynamicAggro[953] = { targets = { { state = 3, entityId = 100, targetId = 100, faction = 7, aggro = 90 },
    { state = 0 }, { state = 0 }, { state = 0 }, { state = 0 }, { state = 0 } } }
  comps.SelectedTargets[953] = { targets = { { targetEntityId = { id = 100 } } } }
  step(2)
  check(comps.DynamicAggro[953].targets[1].state == 0 and comps.SelectedTargets[953].targets[1].targetEntityId.id == 0,
    "the dummy never picks anyone to fight: its threat table and target are emptied")
  click(find_row("Remove").button)
  step(40)
  -- (0.15.97) "Player-like" spawns a random human-looking body, never the Vukah fake player
  click("W:" .. ddum.options[2].key)
  step(12)
  local before = #spawned
  comps.Faction[954] = { faction = 6 }
  comps.NetworkHealth[954] = { health = 100 }
  click(find_row("^Spawn Dummy$").button)
  step(40)
  local g = spawned[before + 1] and spawned[before + 1].guid
  check(g and g ~= "9543cfb0-b4d7-408e-905c-ccb79a15136d" and (g == "4227fee0-b8e6-4518-9dc6-358472b3957b" or require("core.monsters")[1] ~= nil),
    "Player-like spawns a human-looking body: " .. tostring(g))
  local dd2
  for _, r in ipairs(exp_rows()) do if r.options and not dd2 then dd2 = r end end
  check(dd2.tooltip:find("Anyone can hit it", 1, true) ~= nil, "the dummy's tooltip: anyone can hit it (0.15.134)")
  check(find_row("Spawn Dummy").tooltip:find("Anyone can hit it", 1, true) ~= nil, "so does Spawn dummy's")
  for _, r in ipairs(exp_rows()) do check(not (r.dim and (r.text or ""):find("never hurts")), "no block of text above the dummy's drop-down") end
  click(find_row("Remove").button)
  step(40)
end
do  -- (0.15.119, owner: a monster could throw a fight) no spawning in PvP; a duelist spawned before goes when PvP goes on
  local casts_before = #casts
  local nid = 950 + #spawned + 1
  comps.Faction[nid] = { faction = 6 }
  comps.NetworkHealth[nid] = { health = 100 }
  click(find_row("^Spawn Monsters$").button)
  step(40)
  check(#spawned == nid - 950 and find_row("^Spawn Monsters$").selected, "a duelist before PvP")
  local d0 = #destroyed
  click(find_row("PvP", "sw:pvp").button)
  step(3)
  check(#destroyed == d0 + 1 and destroyed[#destroyed] == nid and not find_row("^Spawn Monsters$").selected,
    "PvP on: the player's duelist is removed")
  check(find_row("^Spawn Monsters$").disabled and find_row("^Spawn Dummy$").disabled
    and find_row("^Spawn Dummy$").tooltip:find("Off while you are in PvP", 1, true), "both spawn buttons are greyed out and say why")
  local dds = 0
  for _, r in ipairs(exp_rows()) do if r.options then dds = dds + (r.disabled and 1 or 0) end end
  check(dds == 2 and find_row("^25$").disabled and find_row("^50$").disabled, "the two monster drop-downs and the level buttons too (0.15.120)")
  local n = #spawned
  click(find_row("^Spawn Monsters$").button)
  step(40)
  click(find_row("^Spawn Dummy$").button)
  step(40)
  check(#spawned == n, "and the server spawns nothing while PvP is on")
  click(find_row("PvP", "sw:pvp").button)
  step(3)
  check(not find_row("^Spawn Monsters$").disabled, "PvP off: spawning is back")
  -- (0.15.126, owner) a killed test monster's body goes by itself; Remove also clears dead ones left near the player
  local kid = 950 + #spawned + 1
  local pos_before = SW.position
  SW.position = function(self, id) if id == kid then return 2, 0, 2 end return pos_before(self, id) end
  comps.Faction[kid] = { faction = 6 }
  comps.NetworkHealth[kid] = { health = 100 }
  check(find_row("^Off$", "dbg:loot:off").selected, "(0.15.183, owner) Reward loot is off by default")
  click(find_row("^On$", "dbg:loot:on").button)  -- the reward loot test below
  step(3)
  click(find_row("^Spawn Monsters$").button)
  step(40)
  local puts, put_before = {}, emf.put  -- (0.15.154) the loot goes into bags and chests: record the puts
  emf.put = function(w, ent, item, n, fn, opts)
    if type(fn) == "table" then fn, opts = nil, fn end
    puts[#puts + 1] = { ent = ent, item = item, n = n, opts = opts }
    if fn then fn(w, n) end
    return true
  end
  comps.NetworkHealth[kid].health = 0
  step(65)
  emf.put = put_before
  local gone = false
  for _, d in ipairs(destroyed) do if d == kid then gone = true end end
  check(not find_row("^Spawn Monsters$").selected and gone, "(0.15.162, owner: no corpse) killed: its body is destroyed at the next check")
  do  -- (0.15.154, owner) runes into the killer's bag (here: the spawner), the legendary item into a spawned chest
    local runes, lruns, item, chest = nil, nil, nil, nil
    for _, sp in ipairs(spawned) do if sp.guid == "0c667e7e-0fbd-4cb9-b58d-c3a20df7eaec" then chest = true end end
    for _, pt in ipairs(puts) do
      if pt.item == emf.item("Material_T1_Token_WeaponUpgrade_Rune01") then runes = pt
      elseif pt.item == emf.item("Material_T2_Token_WeaponUpgrade_Rune02") then lruns = pt
      elseif pt.opts and pt.opts.rarity == "legendary" then item = pt end
    end
    check(runes and (runes.n == 10 or runes.n == 15) and lruns and (lruns.n == 5 or lruns.n == 10)
      and runes.ent == lruns.ent and item and item.n == 1 and item.ent ~= runes.ent and chest,
      "a killed test monster: 10 or 15 runes and 5 or 10 legendary runes into the bag, one legendary item into a spawned chest")
  end
  do  -- (0.15.183, owner) Reward loot off: a kill gives nothing
    click(find_row("^Off$", "dbg:loot:off").button)
    step(3)
    local oid = 950 + #spawned + 1
    local pos_b = SW.position
    SW.position = function(self, id) if id == oid then return 3, 0, 3 end return pos_b(self, id) end
    comps.Faction[oid] = { faction = 6 }
    comps.NetworkHealth[oid] = { health = 100 }
    click(find_row("^Spawn Monsters$").button)
    step(40)
    local puts2, pb = {}, emf.put
    emf.put = function(w, ent, item, n, fn, opts) puts2[#puts2 + 1] = item if type(fn) == "function" then fn(w, n) end return true end
    comps.NetworkHealth[oid].health = 0
    step(65)
    emf.put = pb
    SW.position = pos_b
    local gone = false
    for _, d in ipairs(destroyed) do if d == oid then gone = true end end
    check(#puts2 == 0 and gone, "Reward loot off: a killed test monster gives nothing (its body goes)")
  end
  -- (0.15.141, production log) a fresh monster reads as dead until the game sets its health: not killed, kept
  local fid = 950 + #spawned + 1
  SW.position = function(self, id) if id == fid then return 2, 0, 2 end return pos_before(self, id) end
  comps.Faction[fid] = { faction = 6 }
  comps.NetworkHealth[fid] = { health = 0 }
  local d2 = #destroyed
  click(find_row("^Spawn Monsters$").button)
  step(65)
  clock = clock + 9
  step(35)
  check(#destroyed == d2 and find_row("^Spawn Monsters$").selected, "a just-spawned monster whose health is not set yet is not taken for dead")
  comps.NetworkHealth[fid].health = 100
  step(35)
  comps.NetworkHealth[fid].health = 0
  step(35)
  clock = clock + 9
  step(35)
  check(destroyed[#destroyed] == fid, "once it was alive, a kill counts again")
  SW.position = pos_before
  comps.NetworkHealth[901] = { health = 0 }
  local f901 = comps.Faction[901]
  comps.Faction[901] = { faction = 1 }
  check(not find_row("Remove").disabled, "Remove is there without a test monster of your own")
  click(find_row("Remove").button)
  step(40)
  local got901 = false  -- (0.15.166) a loot chest (and its glow) may be cleaned up in the same steps
  for k = math.max(1, #destroyed - 4), #destroyed do if destroyed[k] == 901 then got901 = true end end
  check(got901 and find_row("Removed 1 test monster") ~= nil,
    "Remove clears a dead test monster's body left behind (one from before 0.15.126)")
  -- (0.15.136, owner) Remove reaches every test monster in the world: a live duelist nobody keeps, far away
  comps.NetworkHealth[901] = { health = 500 }
  comps.Faction[901] = { faction = 1 }
  local far_pos = SW.position
  SW.position = function(self, id) if id == 901 then return 9000, 0, 9000 end return far_pos(self, id) end
  click(find_row("Remove").button)
  step(40)
  check(destroyed[#destroyed] == 901, "Remove clears a test monster nobody keeps, far away")
  SW.position = far_pos
  comps.NetworkHealth[901], comps.Faction[901] = nil, f901
  -- (0.15.134, owner) several duelists at once: side by side
  for _, t in ipairs(bodies_tp) do t.fn(true) end  -- the earlier ones landed
  click("W:dbg:cnt:15")
  local n0, r0 = #spawned, rule_count()
  click(find_row("^Spawn Monsters$").button)
  step(40)
  local tp0 = #bodies_tp
  step(130)
  local on_ground = 0
  for i = tp0 + 1, #bodies_tp do
    if bodies_tp[i].opts.ground == true and bodies_tp[i].fn then on_ground = on_ground + 1 end
  end
  check(#bodies_tp >= tp0 and on_ground == #bodies_tp - tp0 and on_ground >= 15,
    "about 2 s after the spawn every monster is moved onto the ground (game's ground search) (0.15.140): " .. on_ground)
  for i = tp0 + 1, #bodies_tp do bodies_tp[i].fn(true) end
  local close, behind = 0, 0
  for i = n0 + 1, n0 + 15 do
    if spawned[i].x ^ 2 + spawned[i].z ^ 2 < 4 - 0.01 then behind = behind + 1 end  -- (now: too close to the player)
    for j = i + 1, n0 + 15 do
      if (spawned[i].x - spawned[j].x) ^ 2 + (spawned[i].z - spawned[j].z) ^ 2 < 4 - 0.01 then close = close + 1 end
    end
  end
  check(#spawned == n0 + 15 and close == 0 and behind == 0 and find_row("^Quantity$") ~= nil,
    "Quantity 15: fifteen monsters on a hexagonal grid around the player, none within 2 m of another or of the player (0.15.141, owner)")
  check(rule_count() - r0 <= 1 + 30, "and the hit rules do not grow with them (one shared shield)")
  step(200)  -- out of sight (not placed in this test): kept for Remove since 0.15.136
  local d0 = #destroyed
  click(find_row("Remove").button)
  step(40)
  check(#destroyed - d0 >= 15, "Remove destroys all 15, also the ones out of sight (" .. (#destroyed - d0) .. ")")
  -- (0.15.137, production: 100 at once paused all of FlameKit) a big spawn comes 20 a step, not all in one go
  click("W:dbg:cnt:50")
  local n1 = #spawned
  click(find_row("^Spawn Monsters$").button)
  step(1)
  local after_one = #spawned - n1
  step(SYNC + 5)
  check(after_one <= 40 and #spawned - n1 == 50, "50 monsters: a few at a time, all 50 in the end (" .. after_one .. " at first)")
  click(find_row("Remove").button)
  step(40)
  -- (0.15.139, owner) Random: a different monster each, no bosses
  click("W:dbg:what:random")
  click("W:dbg:cnt:50")
  local n2 = #spawned
  click(find_row("^Spawn Monsters$").button)
  step(SYNC + 5)
  local kinds, bosses = {}, 0
  for i = n2 + 1, #spawned do
    kinds[spawned[i].guid] = true
    if not non_boss(spawned[i].guid) then bosses = bosses + 1 end
  end
  local nk = 0
  for _ in pairs(kinds) do nk = nk + 1 end
  check(#spawned - n2 == 50 and nk >= 10 and bosses == 0, "Random x50: 50 monsters, " .. nk .. " kinds, no bosses")
  local l0 = #logged
  click(find_row("Remove").button)
  step(40)
  local per, sums = 0, 0
  for i = l0 + 1, #logged do
    if logged[i]:find("nobody keeps (entity", 1, true) or logged[i]:find("its body removed", 1, true) then per = per + 1 end
    if logged[i]:find("experimental: Remove by player", 1, true) then sums = sums + 1 end
  end
  check(per == 0 and sums >= 1, "Remove of 50: one summary line, not a line per monster (0.15.140, owner)")
  -- (0.15.141, owner) the cap is 1000 again: no 5000 button, and the server caps a bigger request
  -- (0.15.370, owner 20:12/20:13) no 1000 button any more, but the server still takes 1000 ("don't limit it")
  check(find_row("^5000$") == nil and find_row("^1000$") == nil and find_row("^500$") ~= nil, "Quantity: 500 is the biggest button, no 1000")
  click("W:dbg:cnt:1000")
  local n3, d3 = #spawned, #destroyed
  click(find_row("^Spawn Monsters$").button)
  step(1000 / 20 + SYNC + 40)
  check(#spawned - n3 == 1000, "1000 monsters spawned (" .. (#spawned - n3) .. ")")
  require("features.experimental")._scan_max(300)  -- as if the clock ran out: 300 a call, the rest over the next steps
  click(find_row("Remove").button)
  for _ = 1, 200 do if #destroyed > d3 then break end step(1) end  -- the first step that removes any
  local part = #destroyed - d3
  step(SYNC + 40)
  require("features.experimental")._scan_max(6000)
  check(part < 1000 and #destroyed - d3 >= 1000, "Remove takes all 1000, a part per step (" .. part .. " at first)")
  click("W:dbg:cnt:1")
  click("W:dbg:cnt:1")
-- (0.15.370, owner 20:08/20:16) teams: Team 1 then Team 2, spawned one after the other: both stay (a Spawn adds a
-- group), each with its team's faction (Vukah 3, Scavenger 4), kept when the game sets another; Remove takes both
do
  check(find_row("^Free%-for%-all$", "dbg:team:0").selected and find_row("^4$", "dbg:team:4") ~= nil and find_row("^5$", "dbg:team:5") == nil,
    "the Team row: Free-for-all (lit by default) and teams 1-4")
  local a, b = 950 + #spawned + 1, 950 + #spawned + 2
  local pos0 = SW.position
  SW.position = function(self, id) if id == a or id == b then return 2, 0, 3 end return pos0(self, id) end
  comps.NetworkHealth[a] = { health = 100 } comps.NetworkHealth[b] = { health = 100 }
  comps.Faction[a] = { faction = 6 } comps.Faction[b] = { faction = 6 }
  local d0 = #destroyed
  click("W:dbg:team:1")
  step(12)
  click(find_row("^Spawn Monsters$").button)
  step(40)
  click("W:dbg:team:2")
  step(12)
  check(find_row("^2$", "dbg:team:2").selected and not find_row("^1$", "dbg:team:1").selected, "Team 2 is lit")
  click(find_row("^Spawn Monsters$").button)
  step(40)
  check(#destroyed == d0 and comps.Faction[a].faction == 3 and comps.Faction[b].faction == 4,
    "Team 1 (faction " .. tostring(comps.Faction[a].faction) .. ") is still there beside Team 2 (faction " .. tostring(comps.Faction[b].faction) .. ")")
  comps.Faction[a].faction = 6
  step(400)
  check(comps.Faction[a].faction == 3, "a team monster whose faction the game changed gets its team's back")
  click(find_row("Remove").button)
  step(40)
  local gone = {}
  for i = d0 + 1, #destroyed do gone[destroyed[i]] = true end
  check(gone[a] and gone[b], "Remove takes both teams")
  SW.position = pos0
  click("W:dbg:team:0")
  step(12)
end
  for i = #casts, casts_before + 1, -1 do casts[i] = nil end
end
SW.position = real_position
comps.Faction[900] = nil
comps.Faction[PLAYER].faction = 1  -- left over from a crash: PvP is off, the faction is not
step(65)
check(comps.Faction[PLAYER].faction == 7, "a player without PvP found with faction 1 gets faction 7 back within a second")
comps.CurrentTransform = {}
comps.PlayerSpawnPoint = { [900] = { target = 1 }, [901] = { target = 2 } }
click(find_row("^Flame Altar$").button)
step(3)
check(#teleports == 1 and teleports[1] == 901, "the rescue button sends the player to a flame altar, not to a travel point")
local ia, ib = require("features.experimental")._marker_ids("c1e5524a-95f2-4b2f-b11d-c8fd0cd008ef")
check(ia == 445222884 and ib == 3431657214, "a marker type's number is worked out from its GUID")
comps.MapMarker = {}
click(find_row("^Ancient Spire$").button)
step(40)
check(find_row("knows no Ancient Spire") ~= nil and #teleports == 1, "no spire known: the tab says so and nobody is moved")
comps.MapMarker = { [900] = { markerType = "c1e5524a-95f2-4b2f-b11d-c8fd0cd008ef" } }
comps.CurrentTransform = { [900] = { transform = { position = { x = 50, y = 5, z = 60 } } } }
local SP = require("features.experimental")._spires
SP[445222884] = true
click(find_row("^Ancient Spire$").button)
step(40)
check(#teleports == 2 and teleports[2] == 900, "a spire is known: the player lands on the travel pad beside it")
SP[445222884] = nil
-- the map waypoint (0.15.60): read in the player's game, sent to the server half, a move onto the ground there
comps.PlayerWaypoint = { [PLAYER] = { enabled = false, waypointPosition = { x = 0, y = 0, z = 0 } } }
click(find_row("Map Waypoint").button)
step(40)
check(find_row("Set a waypoint on your map first") ~= nil and #teleports == 2, "no waypoint set: the tab says so and nobody is moved")
comps.PlayerWaypoint[PLAYER] = { enabled = true, waypointPosition = { x = 5000 * 2 ^ 32, y = 120 * 2 ^ 32, z = 6000 * 2 ^ 32 } }
local rules_before = rule_count()
click(find_row("Map Waypoint").button)
step(40)
check(#teleports == 3 and last_tp.x == 5000 and last_tp.y == 121.5 and last_tp.z == 6000 and last_tp.opts.ground == false,
  "a waypoint set on the game's map, far away: straight there, 1.5 m above its height (0.15.133)")
last_tp.fn(true, 5000, 120, 6000, { status = "moved" }, last_tp.w)
check(rule_count() == rules_before + 1, "and fall damage is off for them for a while")
clock = clock + 31
step(2)
check(rule_count() == rules_before, "30 s later the fall protection is gone again")
do  -- (0.15.119, owner) no fast travel in PvP: the buttons are greyed out and the server refuses a move anyway
  local casts_before = #casts
  click(find_row("PvP", "sw:pvp").button)
  step(3)
  check(find_row("^Flame Altar$").disabled and find_row("^Ancient Spire$").disabled and find_row("Map Waypoint").disabled,
    "PvP on: the three fast travel buttons are greyed out")
  local n = #teleports
  click(find_row("^Flame Altar$").button)  -- a click that gets through anyway
  step(3)
  click(find_row("Map Waypoint").button)
  step(40)
  check(#teleports == n, "and the server moves nobody while PvP is on")
  click(find_row("PvP", "sw:pvp").button)
  step(3)
  check(not find_row("^Flame Altar$").disabled, "PvP off: fast travel is back")
  for i = #casts, casts_before + 1, -1 do casts[i] = nil end
end
do  -- (0.15.139, owner) the Minimap tab has no Location section any more: its Reset is in the Windows tab
  local okp, rows = pcall(require("features.minimap").panel, UI)
  local loc, reset, size = false, false, false
  for _, r in ipairs(okp and rows or {}) do
    if r.heading == "Location" then loc = true end
    if r.heading == "Shape" then size = true end  -- (0.15.195) "Shape" heads the section, "Size" is gone
    if r.heading == "Size" then loc = true end
    if r.heading == "What it shows" then loc = true end
    if r.button == "reset" or r.text == "Reset Default Position" then reset = true end
  end
  check(okp and size and not loc and not reset, "the Minimap tab: no Location section, no Reset Default Position (" .. tostring(okp and "" or rows) .. ")")
end
do  -- (0.15.628, owner 13:15) Windowed: no size buttons; Full screen / Back to window switches map_full
  local mm = require("features.minimap")
  local function tab()
    local out = { sizes = 0 }
    for _, r in ipairs(mm.panel(UI) or {}) do
      if type(r.button) == "string" and r.button:sub(1, 5) == "size:" then out.sizes = out.sizes + 1 end
      if r.button == "full" then out.full = r.text end
      if r.text and r.text:find("Full screen (windowed minimap)", 1, true) == nil and r.text:find("full screen", 1, true) then out.how = true end
    end
    return out
  end
  local t = tab()
  check(t.sizes == 4 and not t.full, "a circle: the four size buttons, no full screen button")
  settings.map_shape = "window"
  t = tab()
  check(t.sizes == 0 and t.full == "Full screen" and t.how, "windowed: no size buttons, a Full screen button and how to move and size it")
  mm.click(UI, "full")
  check(settings.map_full == true and tab().full == "Back to window", "Full screen clicked: map_full on, the button says Back to window")
  mm.click(UI, "full")
  check(settings.map_full == false, "Back to window clicked: map_full off")
  settings.map_shape = "circle"
end
-- (0.15.75) a click on a minimap marker: the server writes the player's own waypoint there, a second click clears it
require("features.experimental").minimap_waypoint(UI, "1234.5,2345.5")
step(40)
local wpc = comps.PlayerWaypoint[PLAYER]
check(wpc.enabled == true and wpc.waypointPosition.x == math.floor(1234.5 * 2 ^ 32) and wpc.waypointPosition.z == math.floor(2345.5 * 2 ^ 32),
  "a minimap marker click sets the waypoint there")
require("features.experimental").minimap_waypoint(UI, "clear")
step(40)
check(wpc.enabled == false, "and the clear click takes it away")
do  -- (0.15.127, owner) a click on an undiscovered place: no waypoint, and the player is told why
  require("features.experimental").minimap_waypoint(UI, "undiscovered")
  step(40)
  local mf = io.open(TMP .. "\\ui_messages.dat", "r"); local mt = mf and mf:read("a") or ""; if mf then mf:close() end
  check(wpc.enabled == false and mt:find("only be set on places you have discovered", 1, true) ~= nil,
    "an undiscovered place: no waypoint, and Messages says why")
end
do  -- (0.15.125, production log) a minimap waypoint has the marker's height; a far move goes straight there, no ground search
  local X = require("features.experimental")
  X.minimap_waypoint(UI, "1234.5,80.0,2345.5")
  step(40)
  check(wpc.enabled and wpc.waypointPosition.y == math.floor(80 * 2 ^ 32), "a marker click with a height: the waypoint has the marker's height")
  local n = #teleports
  click(find_row("Map Waypoint").button)
  step(40)
  check(#teleports == n + 1 and last_tp.opts.ground == false and last_tp.y == 81.5 and last_tp.x == 1234.5,
    "far away: straight there, 1.5 m above the marker, without the game's ground search")
  click(find_row("Map Waypoint").button)
  step(40)
  check(#teleports == n + 1 and find_row("one move at a time") ~= nil, "a second click meanwhile: told, not sent again")
  last_tp.fn(true, 1234.5, 80, 2345.5, { status = "moved" }, last_tp.w)
  -- near (within 64 m): the ground search; when it gives up, once more straight there
  X.minimap_waypoint(UI, "20.0,5.0,30.0")
  step(40)
  click(find_row("Map Waypoint").button)
  step(40)
  check(#teleports == n + 2 and last_tp.opts.ground == true, "near: the ground search, as before")
  last_tp.fn(false, 0, 0, 0, { status = "failed" }, last_tp.w)
  step(35)
  check(#teleports == n + 3 and last_tp.opts.ground == false and last_tp.y == 6.5, "the ground search gave up: once more, straight there")
  last_tp.fn(true, 20, 5, 30, { status = "moved" }, last_tp.w)
  -- a waypoint without a known height (set in the game's map) whose ground search gives up: the player is told
  X.minimap_waypoint(UI, "clear")
  step(40)
  comps.PlayerWaypoint[PLAYER] = { enabled = true, waypointPosition = { x = 3000 * 2 ^ 32, y = 0, z = 3000 * 2 ^ 32 } }
  wpc = comps.PlayerWaypoint[PLAYER]
  click(find_row("Map Waypoint").button)
  step(40)
  check(#teleports == n + 4 and last_tp.opts.ground == true, "a height not known: the ground search")
  last_tp.fn(false, 0, 0, 0, { status = "failed" }, last_tp.w)
  step(40)
  check(#teleports == n + 4 and find_row("could not find ground") ~= nil, "it gave up: the player is told what to do")
  for k, r in pairs(hit_rules) do if r.kinds == "fall" then hit_rules[k] = nil end end  -- the moves' fall protection
  wpc.enabled = false
end
comps.DynamicLocomotion = { [PLAYER] = { state = 4, flags = 0 } }
local function slot() return { impulse = { x = 0, y = 0, z = 0 }, type = 0, startTime = 0, endTime = 0, keepAliveMask = 0 } end
comps.Impulse = { [PLAYER] = { impulses = { slot(), slot(), slot(), slot() } } }
comps.CurrentTransform[PLAYER] = { transform = { orientation = { x = 0, y = 0, z = 0, w = 1 } } }
comps.Velocity = { [PLAYER] = { velocity = { x = 3, y = -4.5, z = 0 } } }
check(find_row("Enhanced Glider Mode").selected == true, "the glider option is on without anyone switching it on")
click(find_row("Enhanced Glider Mode").button)
step(JOINED and 10 or 3)
held_key = "S"
step(5)
check(comps.Velocity[PLAYER].velocity.y == -4.5 and not find_row("Enhanced Glider Mode").selected, "glider option switched off, S held: the glide is left alone")
local gtext = io.open(TMP .. "\\experimental.json"); local gsaved = gtext:read("a"); gtext:close()
check(gsaved:find('"fly":false', 1, true) ~= nil, "and that it is off is kept")
click(find_row("Enhanced Glider Mode").button)
step(70)
check(#casts == 2 and casts[2] == "a player turned OFF no shroud damage.", "and when they switch it off; nobody is told about the glider option")
check(broadcasts == 0, "FlameKit's announcements are never chat lines")
do  -- the announcement and a player's chat line both reach the Messages window
  local mf = io.open(TMP .. "\\ui_messages.dat")
  local mt = mf and mf:read("a") or ""
  if mf then mf:close() end
  check(mt:find("a player turned OFF no shroud damage.", 1, true) ~= nil, "an announcement is in the Messages window")
  check(type(chat_fn) == "function", "FlameKit reads the players' chat (emf.on_chat)")
  chat_fn(SW, ACCOUNT, PLAYER, "hello there")
  step(SYNC + 5)
  mf = io.open(TMP .. "\\ui_messages.dat")
  mt = mf and mf:read("a") or ""
  if mf then mf:close() end
  check(mt:find(": hello there", 1, true) ~= nil, "a player's chat line is copied into the Messages window")
  local who, said = mt:match("\np %d+ ([^\t\n]+)\t([^\n]-): hello there")
  check(who ~= nil and who == said,
    "with the player's name for the DLL to colour it like their Party symbol (0.15.112): " .. tostring(who))
end
check(comps.Velocity[PLAYER].velocity.y == 12 and comps.Velocity[PLAYER].velocity.z >= 10 and comps.Velocity[PLAYER].velocity.x == 0, "switch on, gliding, S held: the player climbs and keeps flying forward")
comps.Velocity[PLAYER].velocity.y = -4.5
comps.DynamicLocomotion[PLAYER].state = 0
step(5)
check(comps.Velocity[PLAYER].velocity.y == -4.5, "not gliding: nothing is written")
comps.DynamicLocomotion[PLAYER].state = 4
held_key = nil
step(5)
do  -- (0.15.200, owner) the glider speed: a drop-down in the Experimental tab, kept for the player
  local gl = find_row("^1%.0x$")
  check(gl and gl.options and #gl.options == 14, "the Experimental tab has the glider speed drop-down at 1.0x")
  local function glide_at(choice)
    click("W:gs:" .. choice)  -- (a drop-down entry's click reaches the feature's click as its key)
    step(JOINED and 10 or 3)
    comps.Velocity[PLAYER].velocity = { x = 18.7, y = -4.5, z = 0 }
    step(1)
    local v = comps.Velocity[PLAYER].velocity
    return math.sqrt(v.x * v.x + v.z * v.z), v.y
  end
  local h, y = glide_at("2")
  check(math.abs(h - 37.4) < 0.01 and y == -4.5, "glider speed 2x: twice the cruising speed, sinking as before (" .. h .. ")")
  h = glide_at("0.5")
  check(math.abs(h - 9.35) < 0.01, "glider speed 0.5x: half (" .. h .. ")")
  local jf = io.open(TMP .. "\\experimental.json"); local js = jf and jf:read("a") or ""; if jf then jf:close() end
  check(js:find('"glide_speed":0.5', 1, true) ~= nil, "the glider speed is kept for the player")
  h = glide_at("1")
  check(h == 18.7, "glider speed 1x: the game's own speed, nothing written")
end
do  -- (0.15.205, owner) the damage bonus: a drop-down, a hit rule against creatures with the player's scale
  local dr = find_row("^Off %(%+0%%%)$")
  check(dr and dr.options and #dr.options == 28, "the Experimental tab has the damage bonus drop-down, off")
  local function rule()
    for _, r in pairs(hit_rules) do if r.from == PLAYER and r.to == "creatures" and r.scale then return r end end
  end
  click("W:dmg:200")
  step(JOINED and 10 or 3)
  local r = rule()
  check(r and r.scale == 3, "damage bonus +200%: a rule from the player to creatures, three times the damage")
  click("W:dmg:50")
  step(JOINED and 10 or 3)
  r = rule()
  local n = 0
  for _, x in pairs(hit_rules) do if x.from == PLAYER and x.to == "creatures" then n = n + 1 end end
  check(r and r.scale == 1.5 and n == 1, "+50%: one rule, 1.5 times")
  click("W:dmg:9900")  -- (0.15.561) the top step: EMF's scale limit 100
  step(JOINED and 10 or 3)
  r = rule()
  check(r and r.scale == 100, "+9900%: a rule 100 times the damage (EMF's most)")
  click("W:dmg:50")
  step(JOINED and 10 or 3)
  local jf = io.open(TMP .. "\\experimental.json"); local js = jf and jf:read("a") or ""; if jf then jf:close() end
  check(js:find('"damage_pct":50', 1, true) ~= nil, "the damage bonus is kept for the player")
  click("W:dmg:0")
  step(JOINED and 10 or 3)
  check(rule() == nil, "off: the rule is gone")
end
comps.Velocity[PLAYER].velocity.y = -4.5
step(5)
check(comps.Velocity[PLAYER].velocity.y == -4.5, "S let go: the climb stops at once")
held_key = "Space"
step(5)
held_key = nil
step(5)
check(comps.Impulse[PLAYER].impulses[2].endTime == 0, "the first burst of a flight is left to the game")
comps.DynamicLocomotion[PLAYER].flags = 64
step(3)
check(comps.DynamicLocomotion[PLAYER].flags == 0, "the game's note of a used burst is taken away")
held_key = "Space"
step(5)
held_key = nil
check(comps.Impulse[PLAYER].impulses[2].impulse.y == 9.78 and comps.Impulse[PLAYER].impulses[2].endTime > comps.Impulse[PLAYER].impulses[1].endTime,
  "a later press of the burst key lifts the player again")
-- every option is remembered when the player leaves
click(find_row("No Fall Damage").button)
step(5)
check(rule_count() == 1, "an option switched on makes its rule")
side = "server"
for _, fn in ipairs(left_fns) do fn(SW, { player = PLAYER, account = ACCOUNT }) end
side = "client"
check(rule_count() == 0, "the player leaves: their rule goes")
local pl = require("core.players")
check(#pl.ids(SW) == 0, "the player left: core/players.lua no longer lists them")
join_all()  -- and comes back
check(#pl.ids(SW) == 1 and pl.ids(SW)[1] == PLAYER, "EMF reports the player joined: core/players.lua lists their entity id")
do  -- (0.15.205, owner) "<name> joined the server!" / "left the server!": yellow, in the Notices window only
  step(200)
  local nf = io.open(TMP .. "\\ui_notices.dat", "r"); local nt = nf and nf:read("a") or ""; if nf then nf:close() end
  check(nt:find("ffe14d [^\n]*joined the server!") ~= nil, "a join: a yellow notice 'joined the server!'")
  local mf = io.open(TMP .. "\\ui_messages.dat", "r"); local mt = mf and mf:read("a") or ""; if mf then mf:close() end
  check(mt:find("ffe14d [^\n]*joined the server!") ~= nil, "(0.15.206, owner) and a yellow line in the Messages window")
end
local vt = io.open(TMP .. "\\experimental.json"); local visit = vt:read("a"); vt:close()
check(visit:find('"fall":true', 1, true) ~= nil, "but the option stays saved")
step(JOINED and 320 or 40)
check(find_row("No Fall Damage").selected == true and rule_count() == 1, "and it is on again when they are back")
click(find_row("No Fall Damage").button)
step(5)
click("tab:1")
step(2)

-- closing with the same key does not reopen
toggle_panel()
check(window == nil, "the panel closes")
-- the debug level (debug.txt), read by the Lua part as by the DLL
local kit = require("core.kit")
local function lines_with(word)
  local n = 0
  for _, l in ipairs(logged) do if l:find(word, 1, true) then n = n + 1 end end
  return n
end
check(kit.debug_level(true) == "normal", "no debug.txt: the level is normal")
local df = io.open(TMP .. "\\debug.txt", "w"); df:write("full\n"); df:close()
check(kit.debug_level(true) == "full", "debug.txt full: the level is full")
kit.debug("debug", "test detail %d", 7)
check(lines_with("DEBUG test detail 7") == 1, "at full a detail line is written")
df = io.open(TMP .. "\\debug.txt", "w"); df:write("off"); df:close()
check(kit.debug_level(true) == "off", "debug.txt off: the level is off")
kit.debug("info", "test info")
kit.debug("warn", "test warning")
check(lines_with("INFO test info") == 0 and lines_with("WARN test warning") == 1, "at off only warnings and errors are written")
os.remove(TMP .. "\\debug.txt")
-- FlameKit's own window: the tab list, the rows of the tab shown, a click on one of its buttons (native_ui.lua)
local function read_tabs()
  local f = io.open(TMP .. "\\ui_tabs.dat", "r")
  local t = f and f:read("a") or ""
  if f then f:close() end
  return t
end
step(12)
check(read_tabs():find("tab\tminimap\tMinimap", 1, true) ~= nil, "ui_tabs.dat lists the Minimap tab")
check(read_tabs():find("\nview\t", 1, true) == nil, "no rows while the window shows no generic tab")
ui_action("view", "minimap")
step(12)
local tabs_text = read_tabs()
local gen = tabs_text:match("view\tminimap\t(%d+)")
check(gen ~= nil, "the Minimap tab's rows are written once the window shows it")
local number
for line in tabs_text:gmatch("[^\n]+") do
  local f = {}
  for field in (line .. "\t"):gmatch("([^\t]*)\t") do f[#f + 1] = field end
  if f[1] == "r" and f[2] == "b" and f[9] == "Ancient Spires" then number = f[8] end
end
check(number ~= nil, "the marker filter Ancient Spires is a button")
local before = settings.map_hide
ui_action("tab", "minimap/" .. gen .. "/" .. number)
step(6)
local after = settings.map_hide
check(after ~= before and after:find("sp", 1, true) ~= nil, "a click in FlameKit's window does what the panel's button does")
ui_action("tab", "minimap/0/" .. number)
step(6)
check(settings.map_hide == after, "a click for rows the window no longer shows is dropped")
ui_action("view", "-")
step(12)
check(read_tabs():find("\nview\t", 1, true) == nil, "no rows once the window is closed")
-- the party window's data (party.lua): you are in the list, marked
step(40)
for _, data in ipairs(party_down) do channels.party.on_player(nil, { player = 0 }, data) end
local pf = io.open(TMP .. "\\ui_party.dat", "r")
local party = pf and pf:read("a") or ""
if pf then pf:close() end
check(party:find("^source %a+\n") ~= nil and party:find("\nend\n$") ~= nil, "ui_party.dat is written, complete")
check(party:find("\np\t1\t", 1, true) ~= nil, "you are in the party list, marked as you")
check(not party:find("\nw\t", 1, true), "(0.15.632) the players' heights (w lines) stay out of ui_party.dat")
if JOINED then
  local sent_text = ""
  for _, data in ipairs(party_down) do sent_text = sent_text .. data end
  check(sent_text:find("\np\t1\t[^\n]*\nw\t%-?[%d%.]+", 1) ~= nil or sent_text:find("^p\t1\t[^\n]*\nw\t%-?[%d%.]+") ~= nil,
    "(0.15.632) the server sends each player's height after his line: " .. sent_text:gsub("\n", "|"):sub(1, 120))
end
check(party:find("\tPlayer\nb\tac13c6c3\t2\t812\tWet\nb\t1234\t1\t-1\tBlessing\n", 1, true) ~= nil,
  "your buffs follow your line: type, slot, seconds left (-1: none), name in your language")
check(not party:find("Secret", 1, true) and not party:find("Stew", 1, true), "buffs the game hides, and one being removed, are left out")
-- test players (core/test_players.lua): asked for in the Party tab, sent back by the server half like real players
local function party_text()
  for _, data in ipairs(party_down) do channels.party.on_player(nil, { player = 0 }, data) end
  party_down = {}
  local f = io.open(TMP .. "\\ui_party.dat", "r")
  local t = f and f:read("a") or ""
  if f then f:close() end
  return t
end
ui_action("view", "experimental")
step(12)
tabs_text = read_tabs()
local pgen = tabs_text:match("view\texperimental\t(%d+)")
check(pgen ~= nil, "the Experimental tab's rows are written")
local three
for line in tabs_text:gmatch("[^\n]+") do
  local f = {}
  for field in (line .. "\t"):gmatch("([^\t]*)\t") do f[#f + 1] = field end
  if f[1] == "r" and f[2] == "b" and f[9] == "3" then three = f[8] end
end
check(three ~= nil, "the Experimental tab's Debug section has a button for 3 test players")
ui_action("tab", "experimental/" .. pgen .. "/" .. three)
step(70)
local tp = require("core.test_players")
if JOINED then
  check(last_ask == "3", "the request for 3 test players is sent to the server half")
  print("note: the list itself is checked in host mode")
else
  check(tp.count(PLAYER) == 3, "3 test players are set for you")
  party = party_text()
  check(party:find("source server", 1, true) and party:find("\tTest Ayla\n", 1, true) and party:find("\tTest Cora\n", 1, true)
    and not party:find("Test Dain", 1, true), "3 test players come back from the server half in the party list")
  check(party:find("\np\t1\t", 1, true) ~= nil, "you are still in the list, marked as you")
  check(party:find("\tTest Ayla\nb\t%x+\t%d\t%d+\t") ~= nil, "a test player has buffs too, with a timer")
  local ayla = party:match("\n(p\t0\t[^\n]*\tTest Ayla)\n")
  local _, tabs = (ayla or ""):gsub("\t", "")
  local ax, az = (ayla or ""):match("^p\t0\t[^\t]*\t[^\t]*\t[^\t]*\t[^\t]*\t[^\t]*\t(%-?%d+)\t(%-?%d+)\t")
  check(tabs == 9 and tonumber(ax) and tonumber(ax) >= 0 and tonumber(az) >= 0, "each player's line has a place (x and z) before the name")
  local names = {}
  for _, p in ipairs(tp.list(SW, PLAYER)) do names[#names + 1] = p.x and p.name end
  check(#names == 3, "the test players have places around you (for the minimap)")
end
ui_action("view", "-")
step(12)
ui_action("view", "experimental")
step(12)
tabs_text = read_tabs()
pgen = tabs_text:match("view\texperimental\t(%d+)")
local off
for line in tabs_text:gmatch("[^\n]+") do
  local f = {}
  for field in (line .. "\t"):gmatch("([^\t]*)\t") do f[#f + 1] = field end
  if f[1] == "r" and f[2] == "b" and f[9] == "Off" and not off then off = f[8] end  -- the first Off: the test players' (the log level's comes later)
end
ui_action("tab", "experimental/" .. pgen .. "/" .. off)
step(70)
check(not party_text():find("Test ", 1, true) and tp.count(PLAYER) == 0 and (not JOINED or last_ask == "0"), "Off: the test players are gone")
-- the Settings tab (features/settings.lua): a switch, a slider, a choice and a key, as FlameKit's window clicks them
do
  toggle_panel()
  local tab
  for _, r in ipairs(window.def.rows) do if r.text == "Settings" then tab = r.button end end
  check(tab ~= nil, "FlameKit's window has a Settings tab")
  click(tab)
  check(find_row("Show the clock") == nil and find_row("Key that shows and hides the minimap") == nil, "the Settings tab has no feature's settings")
  click(find_row("^Right Ctrl$").button)
  check(settings.pointer_key == "right_ctrl", "a choice sets the option's value")
  click("tab:1")  -- the Minimap tab has the minimap's keys
  click(find_row("^Change$", ":set:k:map_toggle_key:").button)
  check(find_row("press a key now") ~= nil, "Change waits for a key")
  require("features.settings").key(UI, "F9")
  check(settings.map_toggle_key == "F9", "the next key pressed in the window becomes the key")
  click(find_row("^No key$", ":set:k:map_toggle_key:").button)
  check(settings.map_toggle_key == "", "No key clears it")
  toggle_panel()
end
-- the Auto Junk List's own settings are buttons on its view (ui_list.dat P lines, clicks as "opt"); the log level in Debug
do
  step(12)
  local f = io.open(TMP .. "\\ui_list.dat", "r")
  local list_text = f and f:read("a") or ""
  if f then f:close() end
  -- (0.15.189, owner) Exclude Action Bar is gone; Show All Bag Items is still a button
  check(not list_text:find("lf_keep_hotbar", 1, true) and list_text:find("\nP b:lf_show_all ", 1, true) ~= nil,
    "the Auto Junk List's view has no action bar switch any more, and still its Show All Bag Items switch")
  local b_line = list_text:match("\n(B\t[^\n]*)")
  local _, n_tabs = (b_line or ""):gsub("\t", "")
  check(n_tabs == 7 and b_line:find("\tMaterial, tier %d\t") ~= nil, "a bag item comes as an item tile: id, count, command name, rarity, level, type, name")
  local was = settings.lf_show_all == true
  ui_action("opt", "b:lf_show_all")
  step(6)
  check((settings.lf_show_all == true) ~= was, "clicking it switches the setting")
  ui_action("opt", "b:lf_show_all")
  step(6)
  check((settings.lf_show_all == true) == was, "and back")
  toggle_panel()
  local tab
  for _, r in ipairs(window.def.rows) do if r.text == "Experimental" then tab = r.button end end
  click(tab)
  click(find_row("^Full$", ":dbg:log:full").button)
  check(require("core.kit").debug_level(true) == "full", "the Debug section sets the log level")
  click(find_row("^Normal$", ":dbg:log:normal").button)
  check(require("core.kit").debug_level(true) == "normal", "and back to normal")
  toggle_panel()
end
-- (0.15.188, owner) after an update FlameKit's window is NOT opened on What's New any more (open_on_start is off here)
do
  local f = io.open(TMP .. "\\ui_open.dat", "r")
  local what = f and f:read("a") or ""
  if f then f:close() end
  check(what ~= "changes", "after an update FlameKit's window does not open by itself on What's New")
end
check(require("core.items").is_keeper("_Material_TX_Trophy_Wolf_Heavy_head"), "a trophy is kept: not offered in the bag list")
-- the server's FlameKit version (features/server_version.lua), the server's state and a new update (0.15.117): lines in
-- the Messages window, never in the lower left corner
local function messages_text()
  local f = io.open(TMP .. "\\ui_messages.dat", "r")
  local t = f and f:read("a") or ""
  if f then f:close() end
  return t
end
if JOINED then
  step(3700)
  local real_session = emf.session
  emf.session = function() return 2 end  -- a new game session: told again
  step(2)
  check(messages_text():find("m %d+ ffffff FlameKit v9.9.9 connected to server!") ~= nil,
    "a joined game with FlameKit on the server: \"FlameKit v9.9.9 connected to server!\" in white, in Messages")
  check((ver_asks or 0) >= 1, "the player's game asks the server for its FlameKit version")
  channels.ver.on_player(CW, {}, "0.15.30")
  step(2)
  check(messages_text():find("ffffff Server runs FlameKit v0.15.30.", 1, true) ~= nil, "then the server's version")
  check(messages_text():find("ff9632 Server runs FlameKit v0.15.30, too old for this game", 1, true) ~= nil,
    "a server older than this game's minimum (0.15.138): an orange line")
  channels.ver.on_player(CW, {}, "0.15.31")  -- (0.15.137, owner) the server was updated while you play
  step(2)
  check(messages_text():find("ffffff Server updated to FlameKit v0.15.31.", 1, true) ~= nil and select(2, messages_text():gsub("ffffff Server runs FlameKit", "")) == 1,
    "the server updated meanwhile: \"Server updated to FlameKit v0.15.31.\", the join line not again")
  -- (0.15.138, owner) the server says the oldest game it works with: a game older than that is told to update
  channels.ver.on_player(CW, {}, "min 99.0.0")
  step(2)
  check(messages_text():find("ff9632 This server needs FlameKit v99.0.0 or newer", 1, true) ~= nil, "a game too old for the server: told to update")
  channels.ver.on_player(CW, {}, "min 0.15.124")
  channels.ver.on_player(CW, {}, "0.15.130")  -- a newer, still compatible server: only the white line
  step(2)
  check(messages_text():find("ffffff Server updated to FlameKit v0.15.130.", 1, true) ~= nil, "a compatible server: only the white line")
  local hf = io.open(TMP .. "\\ui_hud.dat", "r")
  local hud_text = hf and hf:read("a") or ""
  if hf then hf:close() end
  check(not hud_text:find("notice", 1, true), "nothing for the lower left corner")
  check(not (io.open(TMP .. "\\ui_notices.dat", "r") or { read = function() return "" end }):read("a"):gsub("[^\n|]*the server!", ""):find("server", 1, true),
    "and nothing about the server in the Notices window (0.15.205: but the joins and leaves)")
  emf.session = real_session
end
do  -- a new update downloaded (update_status.txt from the DLL's updater): a green line in Messages, once
  local f = io.open(TMP .. "\\update_status.txt", "w"); f:write("ready|Update v9.9.10 is ready: restart the game"); f:close()
  step(130)
  local t = messages_text()
  check(t:find("5adc6e FlameKit v9.9.10 update downloaded!", 1, true) ~= nil, "a downloaded update: a green line in Messages")
  local _, n1 = t:gsub("update downloaded", "")
  step(130)
  local _, n2 = messages_text():gsub("update downloaded", "")
  check(n1 == n2, "only once per version")
  os.remove(TMP .. "\\update_status.txt")
end
-- a world save on request from the restart helper (features/server_save.lua)
do
  local f = io.open(TMP .. "\\save_now.request", "w"); f:write("1234\n"); f:close()
  step(40)
  local d = io.open(TMP .. "\\save_now.done", "r")
  local done_text = d and d:read("a") or ""
  if d then d:close() end
  check(done_text == "1234", "a save request from the restart helper is answered with its number")
end
-- the PvP Leaderboard (features/leaderboard.lua, 0.15.95)
do
  local function board_text()
    local f = io.open(TMP .. "\\ui_board.dat", "r")
    local t = f and f:read("a") or ""
    if f then f:close() end
    return t
  end
  join_all()  -- the test player left earlier: back in the world
  check(#died_fns >= 1, "the leaderboard asks EMF for player deaths (experimental too, since 0.15.136)")
  local KILLER = 101
  local old_account = SW.account
  SW.account = function(w, id) if id == KILLER then return "0x00000000000000bb" end return old_account(w, id) end
  SW.name = function(w, id) return id == KILLER and "Rival" or id == PLAYER and "Ninechars" or nil end
  for _, fn in ipairs(died_fns) do fn(SW, { player = PLAYER, account = ACCOUNT, name = "Ninechars", killer = KILLER }) end
  step(3)
  local t = board_text()
  check(t:find("source server\nr\t1\t1\t0\t0\tRival\nr\t2\t0\t1\t1\tNinechars\nend\n", 1, true) ~= nil,
    "a kill by another player: the killer first with 1 kill, you second with 1 death, your row marked: " .. t:gsub("\n", "|"))
  check(casts[#casts] == "Rival brutally murdered Ninechars in PvP.", "the kill line (0.15.134): " .. tostring(casts[#casts]))
  if not JOINED then  -- in your own game the line is written at once: red in Messages, orange in Notices
    local mf = io.open(TMP .. "\\ui_messages.dat", "r"); local mt = mf and mf:read("a") or ""; if mf then mf:close() end
    local nf = io.open(TMP .. "\\ui_notices.dat", "r"); local nt = nf and nf:read("a") or ""; if nf then nf:close() end
    check(mt:find("ff4040 Rival brutally murdered Ninechars in PvP.", 1, true) ~= nil, "red in the Messages window")
    check(nt:find("n announce_%d+ ff4040 Rival brutally murdered Ninechars in PvP%.") ~= nil, "and red in the Notices window (0.15.136)")
  end
  for _, fn in ipairs(died_fns) do fn(SW, { player = PLAYER, account = ACCOUNT, name = "Ninechars", killer = 950 }) end
  for _, fn in ipairs(died_fns) do fn(SW, { player = PLAYER, account = ACCOUNT, name = "Ninechars", killer = 0 }) end
  step(3)
  check(board_text() == t, "a death to a monster or to nothing is not on the PvP board")
  for _, fn in ipairs(died_fns) do fn(SW, { player = KILLER, account = "0x00000000000000bb", name = "Rival", killer = PLAYER }) end
  for _, fn in ipairs(died_fns) do fn(SW, { player = KILLER, account = "0x00000000000000bb", name = "Rival", killer = PLAYER }) end
  step(3)
  t = board_text()
  check(t:find("r\t1\t2\t1\t1\tNinechars\nr\t2\t1\t2\t0\tRival\n", 1, true) ~= nil, "more kills rank first: " .. t:gsub("\n", "|"))
  if not JOINED then  -- (0.15.134, owner) two kills: both notices are up; each goes after 30 s (or its x)
    local function notices_text() local f = io.open(TMP .. "\\ui_notices.dat", "r"); local x = f and f:read("a") or ""; if f then f:close() end; return x end
    local _, n = notices_text():gsub("brutally murdered", "")
    check(n >= 2, "two kills close together: both in the Notices window (" .. n .. ")")
    clock = clock + 100
    step(70)
    local _, n1 = notices_text():gsub("brutally murdered", "")
    check(n1 >= 2, "still up after 100 s (0.15.136: 2 minutes)")
    clock = clock + 21
    step(70)
    local _, n2 = notices_text():gsub("brutally murdered", "")
    check(n2 == 0, "2 minutes later they are gone")
  end
  local jf = io.open(TMP .. "\\leaderboard.json", "r")
  check(jf ~= nil, "the board is kept in leaderboard.json")
  if jf then jf:close() end
  commands.board_reset(SW, {})
  step(3)
  check(board_text() == "source server\nend\n", "flamekit.board_reset clears it")
  SW.account, SW.name = old_account, nil
end
do  -- (0.15.108) chat lines carry the character name, not the account's connection name
  SW.name = function(w, id) return id == PLAYER and "AccountName" or nil end
  SW.character_name = function(w, id) return id == PLAYER and "HeroChar" or nil end
  chat_fn(SW, ACCOUNT, PLAYER, "name check")
  step(SYNC + 5)
  local mf = io.open(TMP .. "\\ui_messages.dat")
  local mt = mf and mf:read("a") or ""
  if mf then mf:close() end
  check(mt:find("HeroChar: name check", 1, true) ~= nil and not mt:find("AccountName: name check", 1, true), "a chat line shows the character name")
  SW.name, SW.character_name = nil, nil
end
do  -- (0.15.112) the minimap has an on/off switch in the Settings tab's Features, with the Auto Junk List's
  local rows = require("features.settings").panel(UI)
  local seen_features, mm, lf = false, nil, nil
  for _, r in ipairs(rows) do
    if r.heading == "Features" then seen_features = true end
    if seen_features and (r.button or ""):find("map_show", 1, true) then mm = r end
    if seen_features and (r.button or ""):find("lf_enabled", 1, true) then lf = r end
  end
  check(mm ~= nil and lf ~= nil, "Features lists Minimap and Auto Junk List")
end
do  -- (0.15.112) keys that act in the game (dump, minimap zoom) only on F1-F12 or the numpad: typing in chat never fires them
  local st = require("features.settings")
  check(st.key_allowed("F5") and st.key_allowed("F12") and st.key_allowed("Numpad7") and st.key_allowed("NumpadAdd"),
    "F-keys and numpad keys can be game keys")
  check(not st.key_allowed("G") and not st.key_allowed("F13") and not st.key_allowed("Space") and not st.key_allowed(nil),
    "letters, F13 and up and other keys cannot")
  st.click(UI, "k:lf_dump_key:c")
  local before = settings.lf_dump_key
  st.key(UI, "G")
  check(settings.lf_dump_key == before and st.capturing() == nil, "choosing G for the dump key is refused (and the wait ends)")
  st.click(UI, "k:lf_dump_key:c")
  st.key(UI, "F8")
  check(settings.lf_dump_key == "F8", "F8 is taken")
  settings.lf_dump_key = before
end
do  -- (0.15.116) the Debug section's test data for the PvP Leaderboard (this game only)
  local function board_text()
    local f = io.open(TMP .. "\\ui_board.dat", "r")
    local t = f and f:read("a") or ""
    if f then f:close() end
    return t
  end
  local before = board_text()
  local function fake_row()
    for _, r in ipairs(require("features.experimental").panel(UI) or {}) do
      if r.button == "dbg:fakeboard" then return r end
    end
  end
  local row = fake_row()
  check(row ~= nil and not row.selected, "the Debug section has a Test leaderboard data switch, off")
  click("W:dbg:fakeboard")
  local t = board_text()
  local n = select(2, t:gsub("\nr\t", ""))
  check(n >= 10 and t:find("Lady Ashenvale the Unyielding", 1, true) and t:find("\t1\tYou (test)", 1, true),
    "on: a dozen made-up players, a long name, your own row marked")
  check(fake_row().selected, "the switch is lit while it is on")
  click("W:dbg:fakeboard")
  check(board_text() == before or board_text():find("source", 1, true) == 1, "off: the real board again")
end
do  -- (0.15.124, owner) the update channel in the Debug section: update_channel.txt, and a look for updates at once
  local function row(k) for _, r in ipairs(require("features.experimental").panel(UI) or {}) do if r.button == k then return r end end end
  local function read(n) local f = io.open(TMP .. "\\" .. n, "r"); local t = f and f:read("a"); if f then f:close() end; return t end
  os.remove(TMP .. "\\update_channel.txt")
  check(row("dbg:chan:stable") and row("dbg:chan:stable").selected and not row("dbg:chan:test").selected, "no file: Stable is lit")
  click("W:dbg:chan:test")
  check(read("update_channel.txt") == "test\n" and read("ui_update_check.request") ~= nil and row("dbg:chan:test").selected,
    "Development: update_channel.txt says test, and the DLL is asked to look now")
  os.remove(TMP .. "\\ui_update_check.request")
  click("W:dbg:chan:stable")
  check(read("update_channel.txt") == "stable\n" and row("dbg:chan:stable").selected, "Stable again: the file no longer says test")
  os.remove(TMP .. "\\update_channel.txt")
  os.remove(TMP .. "\\ui_update_check.request")
end
do  -- (0.15.96) the Experimental window's button for the PvP Leaderboard window
  os.remove(TMP .. "\\ui_layout.txt")
  local function board_row() for _, r in ipairs(exp_rows()) do if r.button == "W:board" then return r end end end
  local br = board_row()
  check(br ~= nil and br.text == "Leaderboard" and not br.selected, "the Experimental window has a Leaderboard button: " .. tostring(br and br.text))
  local lf = io.open(TMP .. "\\ui_layout.txt", "w"); lf:write("party 1 2 300 0 0 0\nboard 10 10 300 0 0 0\n"); lf:close()
  br = board_row()
  check(br.text == "Leaderboard" and br.selected, "lit while the window is shown (ui_layout.txt)")
  os.remove(TMP .. "\\ui_board_toggle.request")
  click(br.button)
  local rf = io.open(TMP .. "\\ui_board_toggle.request", "r")
  check(rf ~= nil, "a click asks the DLL to show or hide it (ui_board_toggle.request)")
  if rf then rf:close() end
  os.remove(TMP .. "\\ui_layout.txt")
end
do  -- (0.15.142, owner) core/item_db.lua: the gear tier for a monster's level, and a pick from it
  local db = require("core.item_db")
  check(db.tier_for_level(1) == 1 and db.tier_for_level(25) == 4 and db.tier_for_level(45) == 7 and db.tier_for_level(80) == 7,
    "item database: the tier for a monster level")
  local w = db.pick("weapon", 25, function(n) return 1 end)
  -- (0.15.168) gems only from the legendary-by-type ones: a level-1 monster gets the nearest, a tier 4 gem
  check(w and w:match("^Weapon_T4_") and db.pick("gem", 1):match("^T4_Gem_") and db.pick_cosmetic():match("Vanity_"),
    "item database: a level-25 weapon is tier 4; a level-1 gem is the nearest legendary one; cosmetics: " .. tostring(w))
end
do  -- (0.15.376, owner 2026-11-21 09:35) the Settings tab: the Auto Loot section above Features, the game's own by default
  local st = require("features.settings")
  local rows = st.panel(UI)
  local at_auto, at_feat, sel = nil, nil, nil
  for i, r in ipairs(rows) do
    if r.heading == "Auto Loot" then at_auto = i end
    if r.heading == "Features" then at_feat = i end
    if r.button == "s:auto_loot:4" then sel = r.selected end
  end
  check(at_auto and at_feat and at_auto < at_feat and sel == true, "Settings: the Auto Loot section is above Features; Follow original loot drop behavior is lit by default")
  local server_tab = false
  for _, f in ipairs(require("core.kit").features) do if f.id == "server_tab" or f.title == "Server" then server_tab = true end end
  check(not server_tab, "the Server tab is gone")
end
do  -- (0.15.142, owner) Loot Drop: a monster that dies has its loot put on the ground (same quality and level),
    -- its body removed 8 s later; a piece with a socketed gem stays in the body (and the body with it)
  local BODY = 7001
  -- (0.15.376) Auto Loot: the killing blows come from the player (emf.on_hit), whose choice is the ground
  comps.PlayerState = comps.PlayerState or {}
  comps.PlayerState[PLAYER] = {}
  local function killed(body) for _, fn in ipairs(hit_fns) do fn(SW, { killed = true, target = body, attacker = PLAYER }) end end
  -- the player's choice is his Settings tab's (features/settings.lua sends it: core/player_prefs.lua)
  local stt = require("features.settings")
  local function choose(i) stt.click(UI, "s:auto_loot:" .. i) step(1900) end
  choose(4)
  do  -- the game's own (the default): the body keeps its loot
    local G = 6999
    comps.Faction[G] = { faction = 6 }
    comps.InventorySetup[G] = { linksEntities = { G, 0 }, linksCategories = { 4, 0 } }
    comps.Inventory[G] = inv({ stack(0x11, 2) })
    local pb = SW.position
    SW.position = function(self, id) if id == G then return 5, 0, 5 end return pb(self, id) end
    local n = #spawned
    killed(G)
    events["EntityDiedEvent"](SW, { deadEntityId = G })
    step(40)
    check(#spawned == n and comps.Inventory[G].slots[1].id == 0x11, "Auto Loot: the game's own way leaves the loot in the body")
    SW.position = pb
  end
  choose(3)  -- Let loot drop to ground
  comps.Faction[BODY] = { faction = 6 }
  comps.InventorySetup[BODY] = { linksEntities = { BODY, 0 }, linksCategories = { 4, 0 } }
  comps.ItemState[7500] = { itemRarityUi = 3, itemLevelUi = 22, baseDamageUi = 1, itemState = 0 }
  comps.Inventory[BODY] = inv({ stack(0x11, 4), stack(0x33, 1, 7500) })
  local pos_before = SW.position
  SW.position = function(self, id) if id == BODY then return 5, 0, 5 end return pos_before(self, id) end
  local n0, d0 = #spawned, #destroyed
  killed(BODY)
  events["EntityDiedEvent"](SW, { deadEntityId = BODY })
  step(35)
  local got = {}
  for i = n0 + 1, #spawned do local c = spawned[i].c; local p = c and ((c.DynamicRuntimePickupItem and c.DynamicRuntimePickupItem.data) or c.PickupItem);  -- (0.15.569: 1313305's layout)
    if p then got[p.itemId] = p end end
  check(got[0x11] and got[0x11].pickupAmount == 4 and got[0x33] and got[0x33].rarity == 3 and got[0x33].level == 22
    and comps.Inventory[BODY].slots[1].id == 0, "Loot Drop: the body's loot is on the ground, the gear piece epic level 22 as it was")
  clock = clock + 9
  step(8 * 60 + 40)
  local gone = false
  for i = d0 + 1, #destroyed do if destroyed[i] == BODY then gone = true end end
  check(gone, "Loot Drop: the body is removed 8 s after the death")
  -- (0.15.143, local server: a bird's body was empty 0.5 s after its death and was removed with its loot) a body
  -- filled later is looked at again; an empty one is never removed
  local B2, B3 = 7002, 7003
  for _, b in ipairs({ B2, B3 }) do
    comps.Faction[b] = { faction = 6 }
    comps.InventorySetup[b] = { linksEntities = { b, 0 }, linksCategories = { 4, 0 } }
    comps.Inventory[b] = inv({})
  end
  SW.position = function(self, id) if id == B2 or id == B3 then return 6, 0, 6 end return pos_before(self, id) end
  local n1, d1b = #spawned, #destroyed
  killed(B2) killed(B3)
  events["EntityDiedEvent"](SW, { deadEntityId = B2 })
  events["EntityDiedEvent"](SW, { deadEntityId = B3 })
  step(40)
  comps.Inventory[B2].slots[1] = stack(0x22, 3)  -- the game fills B2 a little later; B3 stays empty
  step(70)
  local found = false
  for i = n1 + 1, #spawned do local c = spawned[i].c; local p = c and ((c.DynamicRuntimePickupItem and c.DynamicRuntimePickupItem.data) or c.PickupItem);  -- (0.15.569: 1313305's layout)
    if p and p.itemId == 0x22 and p.pickupAmount == 3 then found = true end end
  check(found, "Loot Drop: a body filled after the first look still has its loot put on the ground")
  step(400)
  clock = clock + 20
  step(8 * 60 + 40)
  local b3_gone = false
  for i = d1b + 1, #destroyed do if destroyed[i] == B3 then b3_gone = true end end
  check(not b3_gone, "Loot Drop: a body that stays empty is never removed (left to the game)")
  -- (0.15.198, owner: in a fight some monsters kept their loot) a death after another one's first look is not kept
  -- waiting behind that one's later looks; and its body losing its Faction after the death does not skip it
  local B4, B5 = 7004, 7005
  for _, b in ipairs({ B4, B5 }) do
    comps.Faction[b] = { faction = 6 }
    comps.InventorySetup[b] = { linksEntities = { b, 0 }, linksCategories = { 4, 0 } }
    comps.Inventory[b] = inv({})
  end
  SW.position = function(self, id) if id == B4 or id == B5 then return 7, 0, 7 end return pos_before(self, id) end
  local n2 = #spawned
  killed(B4) killed(B5)
  events["EntityDiedEvent"](SW, { deadEntityId = B4 })  -- stays empty: looked at at 0.5, 1.5, 3 and 6 s
  step(35)
  events["EntityDiedEvent"](SW, { deadEntityId = B5 })  -- its first look is due at 0.5 s, before B4's second (1.5 s)
  comps.Faction[B5] = nil  -- the game takes the Faction as it fills the body
  comps.Inventory[B5].slots[1] = stack(0x44, 2)
  step(40)
  local b5 = false
  for i = n2 + 1, #spawned do local c = spawned[i].c; local p = c and ((c.DynamicRuntimePickupItem and c.DynamicRuntimePickupItem.data) or c.PickupItem);  -- (0.15.569: 1313305's layout)
    if p and p.itemId == 0x44 and p.pickupAmount == 2 then b5 = true end end
  check(b5, "Loot Drop: a death right after another one has its loot on the ground in time")
  step(600)
  SW.position = pos_before
end
print("ALL PASSED (" .. MODE .. ")")
