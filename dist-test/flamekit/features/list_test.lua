-- features/list_test.lua (2026-12-03, owner 14:32 "yes" to the list test): an admin command for the list test build
-- (list_test.cpp in FlameKit Native). The game has fixed-size lists of building materials (64 kinds): with FlameKit's
-- blocks a player can go past them and the game stops (2026-11-29, 2026-12-03). For the test a player needs every kind
-- at once:
--
--   /flamekit.listtest [n]   (chat or console; admins only) puts n (default 1, at most 10) of EVERY building block and
--     ground material (the game's own and FlameKit's) into loot chests next to you (core/loot_chest.lua: 40 slots each,
--     a new chest when one is full; they go 15 minutes after their last item, or once emptied)
--   /flamekit.listtest rest   (0.15.581) only the ones the last run could not put in a chest
--
-- Nothing else changes. Uses only core modules (HANDOFF rule 0b).

local admins = require("core.admins")
local loot_chest = require("core.loot_chest")
local bag = require("core.bag")

local F = { id = "list_test", title = "List Test" }  -- no panel: not a tab
local kit

-- The game's building blocks and ground materials (build 1313305: tools/gamedata/item_names_1313305.txt), then FlameKit's.
local ITEMS = {
  "Block_Cozy_Wallpaper_WinterSeason01_DLC",
  "Block_Roof_T1_PlantFibre",
  "Block_Roof_T1_StoneShingles_CRAFTING",
  "Block_Roof_T1_Wood_TaredShingles_CRAFTING",
  "Block_Roof_T2_Loam_FiredShingle_CRAFTING",
  "Block_Roof_T3_Straw",
  "Block_Roof_T3_Tarred_Straw",
  "Block_Roof_T4_Desert_Shingles_01_Reward",
  "Block_Roof_T5_Granite_Ornamented",
  "Block_Roof_T5_Granite_Shingles",
  "Block_Roof_T6_Palmleaves",
  "Block_Roof_T6_ShellLime_Castle_WallAndRoof",
  "Block_Roof_T6_ShellLime_LizardTemple_Shingles_REWARD",
  "Block_Roof_T6_Shellime_PirateBay_Shingles_REWARD",
  "Block_T1_Bones_REWARD",
  "Block_T1_Flintstone_Rough_CRAFTING",
  "Block_T1_GlowDirt_Blue_CRAFTING",
  "Block_T1_GlowDirt_Red_FK",
  "Block_T1_GlowDirt_WarmWhite_CRAFTING",
  "Block_T1_HollowHalls_Stone_HallowHalls_REWARD",
  "Block_T1_Metal_Sheets_CRAFTING",
  "Block_T1_Stone_Mycelium_CRAFTING",
  "Block_T1_Stone_Nation01_Basement_REWARD",
  "Block_T1_Stone_Rough_CRAFTING",
  "Block_T1_Wood_Deadwood_CRAFTING",
  "Block_T1_Wood_Rough_CRAFTING",
  "Block_T1_Wood_TarredWood_CRAFTING",
  "Block_T2_Dungeon_Marble_HallowHalls_REWARD",
  "Block_T2_Dungeon_Stone_Catacombs_REWARD",
  "Block_T2_GlowDirt_Green_CRAFTING",
  "Block_T2_Loam_FiredBricks_CRAFTING",
  "Block_T2_Metal_Copper_CRAFTING",
  "Block_T2_Stone_Nation01_Citywall01_REWARD",
  "Block_T2_Stone_Vukah_DungeonWall_REWARD",
  "Block_T2_Stone_Vukah_PlaitedWalll_REWARD",
  "Block_T2_Wood_Deepforest_WoodPlanks_REWARD",
  "Block_T2_Wood_Fancy_CRAFTING",
  "Block_T2_Wood_TimberframeBrick_REWARD",
  "Block_T2_Wood_Timberframe_REWARD",
  "Block_T3_Dungeon_Fancy_REWARD",
  "Block_T3_GreenGlow_HallowHalls_Cairn_REWARD",
  "Block_T3_Metal_Bronze_CRAFTING",
  "Block_T3_Stone_Brittle_MixedSizes_REWARD",
  "Block_T3_Stone_CastleWall_REWARD",
  "Block_T3_Stone_CityWall_REWARD",
  "Block_T3_Stone_Fancy_CRAFTING",
  "Block_T3_Stone_Nation01_Shed_Basement_REWARD",
  "Block_T4_Dungeon_Sandstone_Temple_REWARD",
  "Block_T4_Dungeon_Stone_WellWall_REWARD",
  "Block_T4_Metal_Iron_CRAFTING",
  "Block_T4_SandStone_Polished_REWARD",
  "Block_T4_SandStone_SandstonePlastered_01_CRAFTING",
  "Block_T4_SandStone_Sandstone_Fancy_CRAFTING",
  "Block_T4_Sandstone_Rough_CRAFTING",
  "Block_T4_Stone_HighlyPolished_REWARD",
  "Block_T4_Wood_Palmwood_CRAFTING",
  "Block_T4_YellowGlow_MemorialHall_CRAFTING",
  "Block_T5_Amethyst_FK",
  "Block_T5_Amethyst_Obsidian_FK",
  "Block_T5_Dungeon_HollowHalls_Decoration_REWARD",
  "Block_T5_Ice_FK",
  "Block_T5_Jade_Marble_FK",
  "Block_T5_Stone_Granite",
  "Block_T5_Stone_Granite_CityWall_FK",
  "Block_T5_Stone_Granite_Polished_REWARD",
  "Block_T5_Stone_Obsidian_Polished_REWARD",
  "Block_T5_Stone_StarMaterial_REWARD",
  "Block_T5_Wood_Pine",
  "Block_T6_Fabric_CastleCarpet_REWARD",
  "Block_T6_Stone_Shelllime_Castle_wall_Foundation",
  "Block_T6_Stone_Shelllime_LizardTemple_REWARD",
  "Block_T6_Stone_Shelllime_PirateBay_wall_REWARD",
  "Block_T6_Wood_Bamboo",
  "Block_T6_Wood_Palmwood_Shelllime_PirateBay_REWARD",
  "Block_T7_Stone_Ancient_Dungeon_Basalt_CRAFTING",
  "Block_T7_Stone_Ancient_SunkenCity_REWARD",
  "Build_TerrainMaterial_Amber_FK",
  "Build_TerrainMaterial_Amethyst_FK",
  "Build_TerrainMaterial_Aquamarine_FK",
  "Build_TerrainMaterial_Celesthium_FK",
  "Build_TerrainMaterial_Clay_FK",
  "Build_TerrainMaterial_Coal_FK",
  "Build_TerrainMaterial_Copper_FK",
  "Build_TerrainMaterial_Diamond_FK",
  "Build_TerrainMaterial_Flintstone_FK",
  "Build_TerrainMaterial_Gold_FK",
  "Build_TerrainMaterial_Iron_FK",
  "Build_TerrainMaterial_Lapislazuli_FK",
  "Build_TerrainMaterial_Lava_FK",
  "Build_TerrainMaterial_Obsidian_FK",
  "Build_TerrainMaterial_Salt_FK",
  "Build_TerrainMaterial_Silver_FK",
  "Build_TerrainMaterial_Sulfur_FK",
  "Build_TerrainMaterial_T1_Dirt_Grassland",
  "Build_TerrainMaterial_T1_Dirt_Underwater_mud",
  "Build_TerrainMaterial_T1_Farmsoil",
  "Build_TerrainMaterial_T1_Farmsoil_Flowerbed",
  "Build_TerrainMaterial_T1_FieldStoneWall",
  "Build_TerrainMaterial_T1_GlowDirt_Blue_ActiveMycelium",
  "Build_TerrainMaterial_T1_Grassland_Rubble",
  "Build_TerrainMaterial_T1_Grassland_fertile_Highgrass",
  "Build_TerrainMaterial_T1_Road_Dirt_1",
  "Build_TerrainMaterial_T1_Road_Stone_1",
  "Build_TerrainMaterial_T1_Road_Stone_2",
  "Build_TerrainMaterial_T1_Rubble",
  "Build_TerrainMaterial_T1_Stone",
  "Build_TerrainMaterial_T2_Deepforest_Rubble",
  "Build_TerrainMaterial_T2_Deepforest_fertile_Highgrass",
  "Build_TerrainMaterial_T2_Dirt_DeepForest",
  "Build_TerrainMaterial_T2_Dirt_Talltrees",
  "Build_TerrainMaterial_T2_Stone_DeepForest",
  "Build_TerrainMaterial_T2_Stone_Talltree",
  "Build_TerrainMaterial_T2_TallTree_Bark",
  "Build_TerrainMaterial_T2_TallTree_BoxTree",
  "Build_TerrainMaterial_T2_TallTree_GiantMushroom",
  "Build_TerrainMaterial_T2_TallTree_Inner",
  "Build_TerrainMaterial_T2_TallTree_Rubble",
  "Build_TerrainMaterial_T2_TallTree_TreeHouseHull",
  "Build_TerrainMaterial_T2_Talltree_fertile_Highgrass",
  "Build_TerrainMaterial_T3_Dirt_Steppes",
  "Build_TerrainMaterial_T3_Road_Stone_3",
  "Build_TerrainMaterial_T3_Steppes_Rubble",
  "Build_TerrainMaterial_T3_Steppes_fertile_Highgrass",
  "Build_TerrainMaterial_T3_Stone_Steppes_Limestone",
  "Build_TerrainMaterial_T4_Desert_Rubble",
  "Build_TerrainMaterial_T4_Desert_fertile_Highgrass",
  "Build_TerrainMaterial_T4_Dirt_Desert_fine_sand",
  "Build_TerrainMaterial_T4_Dirt_Desert_sand",
  "Build_TerrainMaterial_T4_Farmsoil_Improved",
  "Build_TerrainMaterial_T4_Sandstone",
  "Build_TerrainMaterial_T5_Dirt_ColdHeights",
  "Build_TerrainMaterial_T5_Farmsoil_ShroudInfused",
  "Build_TerrainMaterial_T5_Granite",
  "Build_TerrainMaterial_T5_Ice",
  "Build_TerrainMaterial_T5_Moss",
  "Build_TerrainMaterial_T5_Road_Granite_Rubble",
  "Build_TerrainMaterial_T5_Snow",
  "Build_TerrainMaterial_T6_Dirt_Wetlands",
  "Build_TerrainMaterial_T6_Dirt_Wetlands_Sand",
  "Build_TerrainMaterial_T6_GlowDirt_Green_Underwater",
  "Build_TerrainMaterial_T6_Road_Stone_4",
  "Build_TerrainMaterial_T6_Wetlands_Gold_Coins",
  "Build_TerrainMaterial_T6_Wetlands_Rubble",
  "Build_TerrainMaterial_T6_Wetlands_Stone_Limestone_Shells",
  "Build_TerrainMaterial_T6_Wetlands_fertile_Highgrass",
  "Build_TerrainMaterial_T7_AncientLand_Rubble",
  "Build_TerrainMaterial_T7_AncientLand_Stone",
  "Build_TerrainMaterial_T7_AncientLand_Stone_Basalt",
  "Build_TerrainMaterial_T7_AncientLand_fertile_Ancientgrass",
  "Build_TerrainMaterial_T7_AncientLand_fertile_Highgrass",
  "Build_TerrainMaterial_T7_Dirt_AncientLand",
  "Build_TerrainMaterial_T7_Dirt_AncientLand_Sand",
  "Build_TerrainMaterial_T7_Farmsoil_Basalt",
  "Build_TerrainMaterial_T7_Road_Stone_5",
  "Build_TerrainMaterial_Tin_FK",
  "_Block_T7_Ancient_Gray_Stone_CRAFTING",
  "_Block_T7_Dark_Circles_Ancient_REWARD",
  "_Block_T7_Full_Gold_Ancient_REWARD",
  "_Block_T7_Stone_Ancient_Moonstone_CRAFTING",
  "_Block_T7_YellowGlow_AncientEnergy_REWARD",
  "Block_T5_Stone_Granite_CityWall_FK",
  "Block_T1_GlowDirt_Red_FK",
  "Build_TerrainMaterial_Lava_FK",
  "Build_TerrainMaterial_Coal_FK",
  "Build_TerrainMaterial_Obsidian_FK",
  "Build_TerrainMaterial_Amber_FK",
  "Build_TerrainMaterial_Salt_FK",
  "Build_TerrainMaterial_Flintstone_FK",
  "Build_TerrainMaterial_Amethyst_FK",
  "Build_TerrainMaterial_Clay_FK",
  "Build_TerrainMaterial_Copper_FK",
  "Build_TerrainMaterial_Tin_FK",
  "Build_TerrainMaterial_Iron_FK",
  "Build_TerrainMaterial_Sulfur_FK",
  "Build_TerrainMaterial_Lapislazuli_FK",
  "Build_TerrainMaterial_Silver_FK",
  "Build_TerrainMaterial_Gold_FK",
  "Build_TerrainMaterial_Aquamarine_FK",
  "Build_TerrainMaterial_Diamond_FK",
  "Build_TerrainMaterial_Celesthium_FK",
  "Block_T5_Ice_FK",
  "Block_T5_Amethyst_FK",
  "Block_T5_Amethyst_Obsidian_FK",
  "Block_T5_Jade_Marble_FK",
  "Block_T5_Diamond_FK",
  "Block_T5_Marijuana_Wallpaper_FK",
  "Block_T5_Victorian_Gold_Wallpaper_FK",
  "Block_T5_Blue_Art_Deco_Wallpaper_FK",
  "Block_T5_Ministry_Magic_FK",
  "Block_T5_Arcane_Speaker_FK",
}

-- (0.15.581) the names the last run could not put in a chest: /flamekit.listtest rest gives them. Kept in REST_FILE
-- beside the Lua part too, so a reload of the Lua part does not forget them.
local REST_FILE = "list_test_rest.txt"
local function rest_path() return emf.dir .. "\\" .. REST_FILE end
local function load_missing()
  local out, f = {}, io.open(rest_path(), "r")
  if not f then return out end
  for line in f:lines() do
    line = line:gsub("%s+$", "")
    if line ~= "" then out[#out + 1] = line end
  end
  f:close()
  return out
end
local function save_missing(list)
  local f = io.open(rest_path(), "w")
  if not f then emf.log("list test: " .. REST_FILE .. " cannot be written") return end
  for _, name in ipairs(list) do f:write(name, "\n") end
  f:close()
end

-- The command: checks the admin, then puts n of every item into chests beside the player who typed it, ONE AFTER
-- ANOTHER (0.15.581: all 184 at once went to the same first chest; what did not fit there and in one more was lost:
-- 94 of 184 on 2026-12-03 14:51). Each put starts when the one before it is done, so the chests fill in turn and a new
-- one comes when one is full.
local function command(world, args)
  local who = emf.sender()
  local player, account = nil, nil
  if who and who.chat then player, account = who.entity, who.account
  else
    player = emf.local_player()
    local ok, a = pcall(world.account, world, player)
    account = ok and a or nil
  end
  if not admins.is(account, who) then emf.reply("Only FlameKit admins can use flamekit.listtest.") return end
  if not player or player == 0 then emf.reply("flamekit.listtest: no player to put the items beside.") return end
  local x, y, z = world:position(player)
  if not x then emf.reply("flamekit.listtest: your position cannot be read.") return end
  local rest = tostring(args[1] or ""):lower() == "rest"
  local n = rest and 1 or math.max(1, math.min(10, math.floor(tonumber(args[1]) or 1)))
  local names = rest and load_missing() or ITEMS
  if #names == 0 then emf.reply("flamekit.listtest rest: nothing is missing from the last run.") return end
  local todo, unknown = {}, {}
  for _, name in ipairs(names) do
    local ok, id = pcall(emf.item, name)
    if ok and id then todo[#todo + 1] = { name = name, id = id } else unknown[#unknown + 1] = name end
  end
  local now_missing, k = {}, 0
  local function next_put()
    k = k + 1
    local it = todo[k]
    if not it then
      save_missing(now_missing)
      emf.log(string.format("list test: done: %d of %d put in chests%s", #todo - #now_missing, #todo,
        #now_missing > 0 and ("; not put (/flamekit.listtest rest gives them): " .. table.concat(now_missing, ", ")) or ""))
      pcall(emf.net.send_to, world, player, "chat", emf.json.encode({ t = string.format("List test: %d of %d items are in the chests beside you%s.",
        #todo - #now_missing, #todo, #now_missing > 0 and string.format("; %d did not fit: type /flamekit.listtest rest", #now_missing) or ""),
        c = "n", nc = "#8cd2ff", ns = 30 }))
      return
    end
    loot_chest.put(world, "listtest:" .. tostring(account), x + 2, y, z, it.id, n, 0, 0, function(added)
      if (tonumber(added) or 0) < n then now_missing[#now_missing + 1] = it.name end
      next_put()
    end)
  end
  emf.log(string.format("list test: %d of %d items go into chests beside player %s, one after another (%d each)%s", #todo, #names,
    tostring(player), n, #unknown > 0 and ("; not known to this server: " .. table.concat(unknown, ", ")) or ""))
  emf.reply(string.format("flamekit.listtest: %d kinds of building blocks and ground materials, %d of each, go into chests beside you%s.",
    #todo, n, #unknown > 0 and string.format(" (%d names not known here: see the server log)", #unknown) or ""))
  next_put()
end

-- Every server step: the loot chests' own step (spawning, putting, and taking emptied chests away; once per step
-- however many features call it).
function F.tick(world)
  if world:is_server() then loot_chest.tick(world, bag) end
end

-- Registers the command (chat and console).
function F.setup(k)
  kit = k
  pcall(emf.command, "listtest", "[n]: puts n of every building block and ground material into chests beside you (admins; the list test)",
    kit.guard(F, command, "the listtest command"), { players = true })
end

return F
