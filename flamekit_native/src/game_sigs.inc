// Every place FlameKit finds in the game's code (fk_sig.hpp; read by tools/gamedata/check_update.py too: keep one
// FK_SIG per entry, its pattern as one or more adjacent "..." strings).
// FK_SIG(id, where: kClient / kServer / kBoth, "what it is", "pattern", offset of the result from the match, follow a rel32 there)
// [..] = a captured number (its 1287369 bytes inside); ?? = any byte.

// ---- the registries' updates (custom_blocks.cpp): the hooks, and the engine offsets read from their code ----
FK_SIG(kItemUpdate, kBoth, "item registry update (blocks)",
       "48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 41 54 41 55 41 56 41 57 48 8B EC 48 83 EC 60 80 B9 [20 03 00 00] 00 "
       "48 8B F1 0F 84 ?? ?? ?? ?? 80 B9 [21 03 00 00] 00", 0, false)
// its reset after loading: the registry's resource (+0x20), resource system (+8), item map (+0x38), resource entries
// map (+0xe8), material map (+0x140)
FK_SIG(kItemRegMaps, kBoth, "item registry: its maps (read)",
       "4C 8B 76 [20] 4D 85 F6 0F 84 ?? ?? ?? ?? 41 8B 5E 04 48 8D 4E [38] 48 8B 16 44 8B C3 41 B1 01 E8 ?? ?? ?? ?? 48 8B 16 48 8D 8E [E8 00 00 00] "
       "41 B1 01 44 8B C3 E8 ?? ?? ?? ?? 48 8B 16 48 8D 8E [40 01 00 00] 41 B1 01 41 B8 00 01 00 00 E8", 0, false)
FK_SIG(kRecipeUpdate, kBoth, "recipe registry update (blocks)",
       "40 57 48 83 EC 70 48 83 79 [20] 00 48 8B F9 0F 85 ?? ?? ?? ?? 48 8B 51 [08] 44 8B 41 10 48 89 51 18", 0, false)
FK_SIG(kRecipeMap, kBoth, "recipe registry: its recipe map (read)", "48 89 AC 24 88 00 00 00 48 8D 6F [48] 48 8B CD 48 89 B4 24 90 00 00 00", 0, false)
FK_SIG(kWorkshopMap, kBoth, "recipe registry: its workshop map (read)", "41 B8 40 00 00 00 4C 89 74 24 58 4C 8D B7 [F8 00 00 00] 49 8B CE 4C 89 64 24 68 E8", 0, false)
FK_SIG(kPoolUpdate, kBoth, "build menu block lists update (blocks)",
       "40 56 48 83 EC 60 48 83 79 [20] 00 48 8B F1 0F 85 ?? ?? ?? ?? 48 8B 51 08 44 8B 41 10 48 89 51 18", 0, false)
FK_SIG(kPoolMap, kBoth, "block lists registry: its map (read)", "48 89 BC 24 80 00 00 00 48 8D 7E [38] 48 8B CF E8", 0, false)
FK_SIG(kShapeUpdate, kBoth, "block shapes update (blocks)",
       "40 56 48 83 EC 50 48 83 79 [20] 00 48 8B F1 0F 85 ?? ?? ?? ?? 48 8B 51 08 44 8B 41 10 48 89 51 18", 0, false)
FK_SIG(kShapeMap, kBoth, "block shapes registry: its map (read)", "48 85 FF 0F 84 ?? ?? ?? ?? 48 89 5C 24 60 48 8D 5E [38] 48 8B CB E8", 0, false)
FK_SIG(kDigUpdate, kBoth, "digging settings update (blocks)",
       "40 55 56 48 81 EC 58 01 00 00 48 83 79 18 00 48 8B EA 48 8B F1 0F 85 ?? ?? ?? ?? 48 8B 51 08 44 8B 41 30", 0, false)
FK_SIG(kDigData, kBoth, "digging settings: its data (read)", "F2 0F 11 44 24 40 48 89 46 [38] E8 ?? ?? ?? ?? 48 85 ED", 0, false)

// ---- the game's own map inserts (their map layout is read too: capacity, values) ----
FK_SIG(kFindItem, kBoth, "item map insert",
       "48 8D 4E [38] 48 8B D7 41 89 46 28 E8 ?? ?? ?? ?? 4C 8B C0 48 3B 46 [48] 73 ?? 48 8B 4E [78]", 12, true)
FK_SIG(kFindMat, kBoth, "material map insert (reads placeVoxelMaterialId)",
       "CE 48 8D 97 [54 04 00 00] E8 ?? ?? ?? ?? 4C 8B C0 49 3B 46 [10] 73 ?? 49 8B 4E [40]", 9, true)
FK_SIG(kFindRecipe, kBoth, "recipe map insert", "04 48 8B CD 48 8D 57 [10] E8 ?? ?? ?? ?? 4C 8B C0 48 3B 45 [10] 73 ?? 48 8B 4D [40]", 9, true)
FK_SIG(kFindShape, kBoth, "shape map insert", "34 07 48 8B CB 49 8B D6 E8 ?? ?? ?? ?? 4C 8B C0 48 3B 43 [10] 73 ?? 48 8B 4B [40]", 9, true)

// ---- removing, names, unlocks, materials on hand ----
FK_SIG(kOwnBit, kBoth, "removing gives the block itself (blocks)", "0F B6 C2 83 E2 3F 48 C1 E8 06 48 8B 44 C1 50 0F B6 CA 48 D3 E8 24 01 C3", 0, false)
FK_SIG(kKeyLookup, kBoth, "resource key lookup (blocks)",
       "40 53 48 83 EC 20 49 8B 40 08 48 8B D9 49 0B 00 75 0B 89 01 48 8B C1 48 83 C4 20 5B C3 48 8B 82 [D8 07 00 00] FF D0", 0, false)
FK_SIG(kLoca, kClient, "item names (blocks)",
       "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 30 33 FF 48 8B F2 48 8B D9 45 85 C0 75 ?? 48 89 79 08 48 8B C1 48 89 79 10 89 79 04 C6 01 12 "
       "48 8B 5C 24 48 48 8B 74 24 50 48 83 C4 30 5F C3 44 3B 42 18 75 ?? 0F 10 05 ?? ?? ?? ?? 89 79 04 48 8B C3 40 88 39 0F 11 41 08 48 8B 5C 24 "
       "48 48 8B 74 24 50 48 83 C4 30 5F C3 48 81 C2 E0 00 00 00 48 89 6C 24 40 48 89 7C 24 20 48 89 7C 24 28 48 39 7A 20 74 ?? 48 8D 4C 24 20 "
       "E8 ?? ?? ?? ?? 84 C0 75 ?? 48 8D 6E 40 39 BE D8 00 00 00 75 ?? 48 8B D5 48 8D 4C 24 20 E8 ?? ?? ?? ?? 84 C0 75 ?? 48 8D 96 90 00 00 00", 0, false)
FK_SIG(kLocaEn, kClient, "item names, own language (blocks)",
       "48 89 5C 24 08 57 48 83 EC 30 33 FF 48 8B D9 45 85 C0 75 1C 48 89 79 08 48 8B C1 48 89 79 10 89 79 04", 0, false)
FK_SIG(kLocaTag, kClient, "item names, text entries (blocks)",
       "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 33 FF 48 8B F2 48 8B D9 45 85 C0 75 1D 48 89 79 08", 0, false)
FK_SIG(kUnlock1, kClient, "recipe unlocked check 1 (blocks)",
       "48 83 EC 08 48 8B 05 ?? ?? ?? ?? 48 8B 90 D0 00 00 00 4C 8B 0A 4D 85 C9 0F 84 ?? ?? ?? ?? 4D 8B 49 38", 0, false)
FK_SIG(kUnlock2, kClient, "recipe unlocked check 2 (blocks)",
       "48 83 EC 08 48 8B D1 48 85 C9 75 07 32 C0 48 83 C4 08 C3 48 8B 05 ?? ?? ?? ?? 48 89 5C 24 10 48 8B 88 D0 00 00 00", 0, false)
FK_SIG(kUnlock3, kClient, "recipe unlocked check 3 (blocks)",
       "48 83 EC 08 48 8B 05 ?? ?? ?? ?? 41 B8 [EC 02 00 00] 48 8B 90 D0 00 00 00 48 83 BA [A8 3A 03 00] 00", 0, false)
FK_SIG(kMatAdd, kClient, "materials on hand (blocks)",
       "48 89 5C 24 08 48 89 6C 24 18 48 89 74 24 20 57 41 56 41 57 48 83 EC 40 48 8B F9 4D 8B F9 48 8D 4C 24 20 41 8B D8 4C 8B F2 E8", 0, false)
// (2026-12-06, 0.15.635) the rebuild of the materials on hand (every tool category's list; enshrouded.exe 0x1404138b0 in
// the Dec 3 build): FlameKit only watches it, to log what its blocks got (custom_blocks.cpp, "materials on hand rebuilt")
FK_SIG(kOnHandRebuild, kClient, "materials on hand: the rebuild (blocks, diagnostics)",
       "48 89 5C 24 08 44 88 44 24 18 48 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57 48 81 EC ?? ?? 00 00 33 ED 4C 8D B9 ?? ?? 00 00 48 8B DA", 0, false)
// (2026-12-03, 0.15.581) the insert into the materials last picked or made (six lists of 4-byte item ids, 64 each, one
// per tool category; its two callers put an item in front, 1313305 0x140412340 / 0x140412d60): found through its call
// in the first caller, after the loop that takes the item out of the list
FK_SIG(kRecentInsert, kClient, "materials last picked or made: the insert (blocks)",
       "48 8B 06 39 1C B8 75 0E 48 8B D7 48 8B CE E8 ?? ?? ?? ?? 48 FF CF 48 FF C7 48 3B 7E 08 72 E1 4C 8D 44 24 40 33 D2 48 8B CE E8", 42, true)

// ---- the build menu (the player's game) ----
FK_SIG(kRowFill, kClient, "build menu shape rows (blocks)",
       "4C 89 44 24 18 48 89 54 24 10 55 57 41 54 41 55 41 56 41 57 48 8D 6C 24 D1 48 81 EC A8 00 00 00 48 8B 05 ?? ?? ?? ?? 4C 8B FA 33 FF 4D 8B E0 4C 8B F1", 0, false)
// the row size (imul 0x68) and the row count's stack place (inc [rbp+0x250]); the patch goes at the inc
FK_SIG(kMenuRows, kClient, "build menu rows (FlameKit's own rows patch)",
       "48 6B C8 [68] 48 8B 85 ?? ?? ?? ?? 0F 11 04 01 F2 0F 10 44 24 ?? 0F 11 4C 01 10 0F 11 7C 01 20 0F 11 74 01 30 44 0F 11 44 01 40 "
       "44 0F 11 4C 01 50 F2 0F 11 44 01 60 48 FF 85 [50 02 00 00] 48 83 3F FF 75 07", 54, false)
FK_SIG(kModelGet1, kClient, "preview model getter (blocks)",
       "48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 48 8B EC 48 81 EC 80 00 00 00 33 F6 C7 45 C0 AF FB 3A E5", 0, false)
FK_SIG(kPreviewSteps, kClient, "build preview distance (3-step cap)", "41 BC [03 00 00 00] 0F B6 C8 41 3A CC 44 0F 42 E1", 2, false)
FK_SIG(kPreviewScratch, kClient, "preview scratch size (1 MB)",
       "4C 8B BD E0 05 00 00 8D 46 07 89 45 60 41 B8 [00 00 10 00] 41 8D 45 07 48 89 4D 58", 15, false)
FK_SIG(kPreviewStep, kClient, "preview cells step (blocks)",
       "44 88 4C 24 20 48 89 54 24 10 53 55 56 57 48 83 EC 78 48 8B EA 48 8B F1 48 8D 54 24 48 48 81 C1 A0 04 01 00 49 8B D8 E8", 0, false)
FK_SIG(kPreviewHolder, kClient, "preview holder (blocks)",
       "44 88 4C 24 20 48 89 54 24 10 53 55 56 57 48 83 EC 78 48 8B EA 48 8B F1 48 8D 54 24 48 48 81 C1 A0 04 01 00 49 8B D8 E8", 0x28, true)
// the holder's cell list (+0x20 {data, count, capacity +0x30, grow +0x38, allocator +0x40}, its own room +0x860, 1024 cells)
FK_SIG(kPreviewGrow, kClient, "preview cell list grow (blocks)",
       "48 89 43 [20] 48 8D 05 ?? ?? ?? ?? 48 89 43 [38] 48 8D 83 [60 08 00 00] 48 89 73 [40] 48 89 73 [28] 48 C7 43 [30] [00 04 00 00]", 7, true)

// ---- textures and icons (the player's game) ----
FK_SIG(kStreamRegister, kClient, "renderer texture register (own textures)",
       "48 8B C4 55 56 41 56 41 57 48 8D A8 E8 FE FF FF 48 81 EC F8 01 00 00 83 7A 08 00 4C 8B FA 48 8B", 0, false)
FK_SIG(kBlockTextures, kClient, "drawing table textures (own textures)",
       "4C 89 44 24 18 48 89 54 24 10 55 56 41 54 41 55 41 56 48 8D 6C 24 C9 48 81 EC C0 00 00 00 41 8B 40 10 4D 8B E0 4C 8B E9", 0, false)
FK_SIG(kStreamLookup, kClient, "renderer texture lookup (own textures)",
       "40 53 48 83 EC 20 41 8B 58 08 4D 8B C8 4C 8B D2 4C 8B D9 85 DB 75 0B 89 19 48 8B C1 48 83 C4 20", 0, false)
FK_SIG(kContentTable, kClient, "content index (new textures)",
       "48 89 54 24 10 53 57 41 54 41 56 41 57 48 81 EC A0 00 00 00 4C 8B 31 48 8B F9 48 8B DA 49 8B 4E 08 E8", 0x22, true)
FK_SIG(kItemIcons, kClient, "item icons (blocks)",
       "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 41 54 41 55 41 56 41 57 48 83 EC 20 83 B9 [9C 35 00 00] 00", 0, false)
// the UI texture list's "own keys in" byte (+0x36c0) and its entries (+0x3538, 80 B each)
FK_SIG(kIconState, kClient, "UI texture list: its state byte (read)", "40 55 48 83 EC 40 80 B9 [C0 36 00 00] 01 48 8B E9 0F 84 ?? ?? ?? ?? 48 8B 51 18", 0, false)
FK_SIG(kIconEntries, kClient, "UI texture list: its entries (read)", "44 8B 31 4B 8D 3C B6 48 C1 E7 04 48 03 BB [38 35 00 00]", 0, false)
// the renderer's texture map (count +0xfdc, capacity +0xf98, used bits +0xf90, keys +0xfb0: a map at +0xf88)
FK_SIG(kRendererMap, kClient, "renderer texture map (read)",
       "83 BA [DC 0F 00 00] 00 48 89 6C 24 30 48 89 74 24 38 48 89 7C 24 40 48 8B BA [98 0F 00 00] 4C 89 74 24 48 0F 84 ?? ?? ?? ?? "
       "41 8B 70 0C 4C 8D 47 FF 4C 8B B2 [90 0F 00 00]", 0, false)
FK_SIG(kRendererKeys, kClient, "renderer texture map keys (read)", "F6 C2 01 0F 84 ?? ?? ?? ?? 49 8B AA [B0 0F 00 00]", 0, false)
// the game's filling of its UI texture list: the list's place in the UI manager (+0x3548) and its map layout
FK_SIG(kIconFindSlot, kClient, "UI texture list: find slot",
       "48 8D BD [48 35 00 00] 66 90 48 8B D3 48 8B CF E8 ?? ?? ?? ?? 4C 8B C0 48 3B 47 [10] 0F 83 ?? ?? ?? ?? 48 8B 4F [40] 4C 8B C8 "
       "48 8B D0 41 83 E1 3F 48 C1 EA 06 4C 8D 34 81 48 8B 4F [08] 4C 8D 14 D1 41 8B C9 49 8B 12 48 8B C2 48 D3 E8 A8 01 75 28 4C 0F "
       "AB CA 49 89 12 FF 47 [54] 48 8B 47 [28] 0F 10 03 49 C1 E0 05 0F 10 4B 10 42 0F 11 04 00 42 0F 11 4C 00 10 B0 01 EB 02 32 C0 4D "
       "85 F6 74 3D 84 C0 74 0B 48 8B CD E8", 0x10, true)
FK_SIG(kIconNewEntry, kClient, "UI texture list: new entry",
       "48 8D BD 48 35 00 00 66 90 48 8B D3 48 8B CF E8 ?? ?? ?? ?? 4C 8B C0 48 3B 47 10 0F 83 ?? ?? ?? ?? 48 8B 4F 40 4C 8B C8 "
       "48 8B D0 41 83 E1 3F 48 C1 EA 06 4C 8D 34 81 48 8B 4F 08 4C 8D 14 D1 41 8B C9 49 8B 12 48 8B C2 48 D3 E8 A8 01 75 28 4C 0F "
       "AB CA 49 89 12 FF 47 54 48 8B 47 28 0F 10 03 49 C1 E0 05 0F 10 4B 10 42 0F 11 04 00 42 0F 11 4C 00 10 B0 01 EB 02 32 C0 4D "
       "85 F6 74 3D 84 C0 74 0B 48 8B CD E8", 0x86, true)

// ---- build zones, animals, terrain chunks (build_anywhere.cpp) ----
FK_SIG(kZoneStorage, kBoth, "spawn wrapper: entity storage place (read)", "48 83 EC 58 0F 10 02 8B 15 ?? ?? ?? ?? 33 C0 41 0F 10 08 48 81 C1 [C0 79 E1 00]", 22, false)
FK_SIG(kZoneCounter, kBoth, "createEntity: counter place (read)", "B8 01 00 00 00 F0 41 0F C1 84 24 [98 04 00 00]", 11, false)
FK_SIG(kAddZone, kBoth, "build zone (bigger altar areas)", "48 83 EC 78 8B 84 24 A8 00 00 00 4C", 0, false)
// (0.15.566) the game's altar size function getBuildzoneSize (client 0x140eac420, server 0x140944e80 in 1313305): finds
// the altar size list for bigger altar areas
FK_SIG(kAltarSize, kBoth, "altar size function (bigger altar areas)",
       "4C 8B 4A 20 4D 85 C9 74 ?? 41 8B 81 CC 01 00 00 45 0F B6 C0 4C 3B C0 73 ?? 49 81 C1 C8 01 00 00", 0, false)
// (0.15.566) the map's chunk memory: the voxel container create (its pool size, param +0x38) and the chunk store's
// find-or-make-slot step (gives up silently when the pool is full)
FK_SIG(kVoxelCreate, kBoth, "voxel container create (map chunk memory)",
       "48 89 5C 24 18 57 48 83 EC 60 48 8B D9 33 D2 48 8B 09 E8 ?? ?? ?? ?? 0F 10 43 18 41 B1 01 41 B8 00 02 00 00", 0, false)
FK_SIG(kChunkSlot, kBoth, "voxel chunk slot (dropped-chunk watch)",
       "48 89 5C 24 18 48 89 6C 24 20 56 41 54 41 56 48 83 EC 30 48 8B F2 4D 8B E0 49 8B D0 48 8B D9 E8", 0, false)
FK_SIG(kZoneDiff, kBoth, "build zone diff (free build areas left out)",
       "48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 41 54 41 55 41 56 41 57 48 8B EC 48 83 EC 70 45 33 C9 48 8D 71 10 4C 8B F1 45 8B F9 4C 39 89 E0", 0, false)
FK_SIG(kGather, kBoth, "build zone gathering (free build areas left out)",
       "48 8B C4 48 89 58 08 48 89 68 10 48 89 70 18 57 41 56 41 57 48 81 EC 80 00 00 00 0F 29 70 D8 33 F6 0F 29 78 C8 4D 8B F0", 0, false)
FK_SIG(kGather2, kBoth, "build zone gathering 2 (free build areas left out)",
       "48 8B C4 48 89 58 08 48 89 68 10 48 89 70 18 57 41 56 41 57 48 81 EC 80 00 00 00 0F 29 70 D8 45 33 FF 0F 29 78 C8 49 8B E8 48 C7 42 08 00 00 00 00 48 8B DA 48 8B F9 "
       "44 0F 29 40 B8 44 0F 29 48 A8 4D 39 78 18", 0, false)
FK_SIG(kPathCreate, kServer, "path request create (animal hold)",
       "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 30 41 8B 00 49 8B D8 48 8B FA 89 44 24 20 48 8D 51 10 41 B0 05 41 B9 28 01 00", 0, false)
FK_SIG(kPathUpdate, kServer, "path request update (animal hold)",
       "48 89 5C 24 08 57 48 83 EC 30 41 8B 00 49 8B F8 8B DA 89 44 24 20 48 8D 51 10 41 B0 06 41 B9 28 01 00 00 E8", 0, false)
FK_SIG(kUnpack, kServer, "terrain chunk unpack (counter)",
       "48 89 6C 24 18 48 89 74 24 20 48 89 4C 24 08 57 41 54 41 55 41 56 41 57 49 8B 30 48 8B FA 49 8B 68 08 45 33 D2 45 33 C9", 0, false)

// (2026-12-02) PHASE 1 OF REPLACING EMF (core_shadow.cpp): the game's ECS sim step (storage, ticked) and the world's
// offsets read from code: getComponent's storage offset, WorldUpdate's tick offset and storage offset (EMF's
// ENGINE_MAP 1.1/1.2, MIT; 1269579 values 0xE15DC0 / 0xE1629C, 1287369 inside the brackets, 1313305 0xE195C0 / 0xE19A9C)
FK_SIG(kSimStep, kBoth, "ECS sim step (own game access)",
       "40 55 53 56 41 55 48 8D AC 24 F8 FF FD FF B8 08 01 02 00 E8", 0, false)
FK_SIG(kGetComponent, kBoth, "getComponent (world storage offset)",
       "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8D BA [C0 79 E1 00] 44 89", 0, false)
FK_SIG(kWorldUpdate, kBoth, "world update (tick offset)",
       "40 53 55 56 57 41 56 48 83 EC 50 8B A9 [9C 7E E1 00] 48 8D 99 [C0 79 E1 00]", 0, false)
// (2026-12-02 10:10) the other caller of the sim step: "(world)": if world+0 == 2 and the byte at world + C == 0, runs the
// sim step on world + storage (1313305: server 0x1406cc960, client 0x140a32be0, same bytes; C = 0x15F71CC). The dedicated
// server ticks its world through this one, not through kWorldUpdate (seen 10:04: the world update hook saw 0 updates).
FK_SIG(kWorldStep, kBoth, "world step (own world discovery)",
       "40 53 57 48 83 EC 38 80 39 02 48 8B F9 0F 94 C0 33 D2 38 91 [CC 71 5F 01] 0F B6 C0 0F 44 D0 84 D2", 0, false)
// (2026-12-02 09:20) the singleton map's place in the world, from registerSingleton (0x1409e8ef0 in 1313305): mov r9,[rdi+map+0x10];
// cmp [rdi+map+0x54],esi; je; mov r11,[rdi+map+0x08] (map = 0x7462F8 in 1269579, 1287369 and 1313305)
FK_SIG(kSingletonMap, kBoth, "singleton map (own game access)",
       "4C 8B 8F [08 63 74 00] 39 B7 [4C 63 74 00] 74 ?? 4C 8B 9F [00 63 74 00]", 0, false)

// ---- (2026-12-02 16:30) hits before they land (core_hits.cpp: FlameKit's own EMF hit rules) ----
// applyHitToEntity(ctx, ?, accessors, keen::ecs::HitCandidate*): called by the program impact_hit_conclusion (3 call
// sites in 1313305: 0x140199ce9, ...fbe, ...1f0). EMF 0.6.19's own function pattern (it still matches on 1313305, server
// 0x140194190, game file 0x3f4250; EMF's CALL-SITE pattern no longer does: the caller's frame moved).
FK_SIG(kApplyHit, kBoth, "apply hit to entity (hit rules)",
       "4C 89 44 24 18 48 89 54 24 10 55 57 41 54 41 55 41 56 41 57 48 8D AC 24 78 FF FF FF 48 81 EC 88 01 00 00 49 8B 38 "
       "4C 8B E1 49 8B 48 38 4D 8B E9 48 89 7C 24 60 4D 8B F8 4C 8B F2 E8 ?? ?? ?? ?? 84 C0 75 ?? 0F 10 05 ?? ?? ?? ?? 45 33 C9", 0, false)

// ---- (2026-12-02 16:40) the floating names on chests (companions_server.cpp: a companion's chest with his name) ----
// CustomPlayerStringsSystem setString(out, sys, oldKey, text): was a fixed RVA (0x915b80, 2026-11-20 build); on 1313305
// it moved (server 0x140926e60, game file 0xe8e3f0) with the same code and the same map offsets (+0x198 .. +0x1e4)
FK_SIG(kSetString, kBoth, "custom player string set (chest names)",
       "48 89 5C 24 10 55 56 57 41 54 41 57 48 83 EC 30 4D 8B 59 08 45 33 E4 49 8B 39 4D 8B F9 48 8B EA 48 8B F1 48 BB 25 23 22 84 E4 9C F2 CB", 0, false)
// the game's ray cast (companions: chest ground, fkcomp.ground): was the fixed RVA 0x9300b0; the call in the program
// check_line_above_sensor (1313305 server: call at 0x1400f2f33 -> 0x1409413a0; game -> 0x140ea9390)
FK_SIG(kRayCast, kBoth, "ray cast (companions: ground under chests)",
       "44 24 70 0F 28 C5 0F 14 C3 F2 0F 11 45 80 F3 0F 11 54 24 78 E8", 21, true)
// the walkable-ground search (fkcomp.walk): was the fixed RVA 0x175a20; the call in the teleport program's ground search
// (1313305 server: call at 0x140092c1a -> 0x140178a60; game -> 0x1403d9940)
FK_SIG(kWalkSearch, kBoth, "walkable ground search (companions: fkcomp.walk)",
       "40 01 00 00 F3 0F 11 7C 24 74 F3 0F 11 74 24 78 88 44 24 20 E8", 21, true)

// ---- (2026-12-02 17:40) the game's inventory transaction (core_items.cpp: FlameKit's own emf.put / emf.take) ----
// EMF 0.6.19's patterns (all still match on 1313305 but the constructor, which gained 4 stores at its start), and two
// calls inside removeItems: the inventory lookup and the one-slot remove (server: ctor 0x14003fb40, init 0x1401bc540,
// add 0x1401b51a0, remove 0x1401b3fd0, commit 0x1401b2aa0, rollback 0x1401bb550, dtor 0x14003fc90, lookup 0x1401b91e0,
// slot remove 0x1401b42b0; IterBegin 0x140667760, IterNext 0x140662220)
FK_SIG(kInvTxCtor, kBoth, "inventory transaction: constructor",
       "33 D2 48 8D 81 18 01 00 00 88 91 8C 00 00 00 88 91 B0 00 00 00 48 89 91 E0 00 00 00 48 89 11 48 89 51 08", 0, false)
FK_SIG(kInvTxInit, kBoth, "inventory transaction: init", "C6 81 A8 71 00 00 00 48 8B 42 08 48", 0, false)
FK_SIG(kInvAdd, kBoth, "inventory transaction: add items",
       "4C 89 4C 24 20 48 89 54 24 10 48 89 4C 24 08 55 53 56 57 41 54 41 55 41 56 48 8D AC 24 60 FF FF", 0, false)
FK_SIG(kInvRemove, kBoth, "inventory transaction: remove items",
       "48 89 5C 24 08 48 89 74 24 18 48 89 7C 24 20 48 89 54 24 10 55 41 54 41 55 41 56 41 57 48 8D AC 24 20 FF FF", 0, false)
FK_SIG(kInvCommit, kBoth, "inventory transaction: commit", "40 55 53 41 55 48 8D AC 24 30 FC FF", 0, false)
FK_SIG(kInvRollback, kBoth, "inventory transaction: rollback", "4C 8B DC 55 56 41 55 41 56 41 57 49", 0, false)
FK_SIG(kInvTxDtor, kBoth, "inventory transaction: free", "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F9 45 33 C0 48 81 C1 40 71 00 00", 0, false)
FK_SIG(kInvLookup, kBoth, "inventory transaction: an inventory (exact slot)",
       "C0 74 72 44 8B 44 24 40 48 8D 4C 24 60 49 8B D6 E8", 17, true)
FK_SIG(kInvSlotRemove, kBoth, "inventory transaction: remove from one slot (exact slot)",
       "44 89 7C 24 30 49 8B D6 89 7C 24 28 88 44 24 20 E8", 17, true)
FK_SIG(kIterBegin, kBoth, "program iterator begin", "48 89 5C 24 10 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 60 4C 8B 09 48", 0, false)
FK_SIG(kIterNext, kBoth, "program iterator next", "40 57 48 83 EC 20 4C 8B 01 48 8B FA 8B 41 08 4C 8B C9 49 3B 80 ?? 08 00", 0, false)

// ---- (2026-12-02 17:45) the game's attribute add (core_attrs.cpp: FlameKit's own emf.attribute_add) ----
// add(component*, impact::AttributeRegistry*, int delta, u32 attribute id): the last of its 4 calls in applyHitToEntity
// (1313305 server: call at 0x1401947cb -> 0x1401939f0; game -> 0x1403f46b0). The same code is also at server 0x14003ddf0.
FK_SIG(kAttrAdd, kBoth, "attribute add (stamina, mana)", "44 8B 0D ?? ?? ?? ?? 48 8D 4C 24 70 44 8B C3 48 8B D7 E8", 19, true)

// ---- (2026-12-02 18:55) the game's Teleport helpers (core_teleport.cpp: FlameKit's own emf.teleport) ----
// add Teleport(commandBuffer, entity, const Teleport*): a command "add component" (kind 3, 0xbc bytes) with the Teleport's
// hash 0x23384d40 and its 0x50 bytes (server 0x14006e070, game 0x14025c870); remove Teleport(commandBuffer, entity):
// kind 4, 0x4c bytes (server 0x1400477a0, game 0x14022ba20). The hash and sizes are part of the patterns.
FK_SIG(kTeleportAdd, kBoth, "add Teleport (teleport)",
       "40 53 48 83 EC 30 8B C2 49 8B D8 48 8D 51 10 89 44 24 20 41 B0 03 41 B9 BC 00 00 00 E8 ?? ?? ?? ?? 48 85 C0 75 06 48 83 C4 30 5B C3 "
       "C7 40 0C 40 4D 38 23 66 C7 40 4C 50 00", 0, false)
FK_SIG(kTeleportRemove, kBoth, "remove Teleport (teleport)",
       "48 83 EC 38 8B C2 41 B9 4C 00 00 00 48 8D 51 10 89 44 24 20 41 B0 04 E8 ?? ?? ?? ?? 48 85 C0 75 05 48 83 C4 38 C3 C7 40 0C 40 4D 38 23", 0, false)

// ---- (2026-12-02 19:15) the game's offer helpers (core_offers.cpp: FlameKit's own emf.offer, E prompts) ----
// add / remove InteractionOfferRuntime (hash 0x78ee0f23, 0x38 bytes; server 0x1400accb0 / 0x1400ad0c0, game 0x1402c2df0 /
// 0x1402c3200) and ClientInteractionOffer (0x8598ad86, 0xc; 0x1400acb40 / 0x1400acfc0, game 0x1402c2c80 / 0x1402c3100), as
// the game's interaction_player_revive uses them (the revive offer on a downed player)
FK_SIG(kOfferAdd, kBoth, "add InteractionOfferRuntime (E prompts)",
       "40 53 48 83 EC 30 8B C2 49 8B D8 48 8D 51 10 89 44 24 20 41 B0 03 41 B9 A4 00 00 00 E8 ?? ?? ?? ?? 48 85 C0 75 06 48 83 C4 30 5B C3 "
       "C7 40 0C 23 0F EE 78 66 C7 40 4C 38 00", 0, false)
FK_SIG(kOfferRemove, kBoth, "remove InteractionOfferRuntime (E prompts)",
       "48 83 EC 38 8B C2 41 B9 4C 00 00 00 48 8D 51 10 89 44 24 20 41 B0 04 E8 ?? ?? ?? ?? 48 85 C0 75 05 48 83 C4 38 C3 C7 40 0C 23 0F EE 78", 0, false)
FK_SIG(kClientOfferAdd, kBoth, "add ClientInteractionOffer (E prompts)",
       "40 53 48 83 EC 30 8B C2 49 8B D8 48 8D 51 10 89 44 24 20 41 B0 03 41 B9 78 00 00 00 E8 ?? ?? ?? ?? 48 8B C8 48 85 C0 75 06 48 83 C4 30 "
       "5B C3 C7 40 0C 86 AD 98 85 66 C7 40 4C 0C 00", 0, false)
FK_SIG(kClientOfferRemove, kBoth, "remove ClientInteractionOffer (E prompts)",
       "48 83 EC 38 8B C2 41 B9 4C 00 00 00 48 8D 51 10 89 44 24 20 41 B0 04 E8 ?? ?? ?? ?? 48 85 C0 75 05 48 83 C4 38 C3 C7 40 0C 86 AD 98 85", 0, false)

// ---- (2026-12-03) the game's IoRing file reads (custom_blocks.cpp: FlameKit's pictures on Windows 11) ----
// (owner 12:58 "the build menu graphics look like this to the user"; 12:59 the Amethyst Obsidian Block "just comes out
// black"; 13:00 the Jade Marble Block crashed his game) The game reads its data files with IoRing where Windows has it
// (Windows 11: "Using IoRing for async io"), else with ReadFile + a completion port (Windows 10: read_detour/gqcs_detour).
// On IoRing FlameKit never saw a read, so its icons and textures came out as the file's own bytes. These are the game's
// IoRing read (its file handles and buffers are registered: indices), the registration (where the object keeps them)
// and its completion pop (the API table's slot FlameKit puts its own pop into).
// the read: (out, ring object, buffer index, file index, ?, bytes, file offset, user data); ring +0x10, API table +8, read fn +0x48
FK_SIG(kIoRingRead, kClient, "IoRing file read (pictures on Windows 11)",
       "40 53 48 83 EC 60 8B 84 24 90 00 00 00 4C 8B DA 89 44 24 4C 48 8B D9 33 C0 44 89 4C 24 48 44 8B 8C 24 98 00 00 00 49 8B 4B [10] "
       "89 44 24 5C 48 8B 42 [08] 48 8D 54 24 50 44 89 44 24 58 4C 8D 44 24 40 C7 44 24 40 01 00 00 00 0F 28 44 24 40 4C 8B 50 [48]", 0, false)
// the registration at the ring's start (read): register files fn, handles, count, register buffers fn, buffers, count
FK_SIG(kIoRingFiles, kClient, "IoRing: its file handles and buffers (read)",
       "49 8B 45 [50] 45 33 C9 4C 8B 47 [20] 8B 57 [28] 48 8B 0E FF D0 85 C0 78 ?? 49 8B 45 [58] 45 33 C9 4C 8B 47 [38] 8B 57 [40] 48 8B 0E FF D0", 0, false)
// the completion pop (read): API table +8, ring +0x10, pop fn +0x38
FK_SIG(kIoRingPop, kClient, "IoRing: its completion pop (read)",
       "48 89 5C 24 08 56 48 81 EC 90 00 00 00 49 8B 40 [08] 48 8B F2 48 8B D9 48 8D 54 24 20 49 8B 48 [10] 4C 8B 48 [38] 41 FF D1 85 C0 79", 0, false)
// (2026-12-03 13:40, the Windows 11 player's log: kIoRingRead never ran, "0 MB read") the queues submit their reads in
// batches here (each builds every read itself through the API table): hooked to find each queue's ring object (system +0x78)
FK_SIG(kIoRingSubmit, kClient, "IoRing: a queue's read batch (pictures on Windows 11)",
       "48 8B C4 48 89 58 20 57 48 81 EC 80 00 00 00 48 83 79 [78] 00 48 8B FA 48 8B D9 0F 84 ?? ?? ?? ?? 48 89 68 10 33 ED 48 89 70 18 8B F5 39 6A 08", 0, false)
FK_SIG(kIoRingSubmit2, kClient, "IoRing: a queue's read batch 2 (pictures on Windows 11)",
       "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 81 EC 80 00 00 00 48 8B 01 48 8B FA 48 8B D9 80 78 30 00 0F 84 ?? ?? ?? ?? 48 8D B1 C8 00 00 00 48 8B CE E8", 0, false)
// (2026-12-13, owner 16:29 "yes go ahead": FlameKit's own flying cube template) The world's template list is made as
// the world loads (client 0x1409d2910 / server 0x14066b8a0 in 1313305): every TemplateResource of the game is looked
// up, resolved and handed to the add-a-template function (client 0x1409d1ed0 / server 0x14066ae60) with the list at
// world +0xe195c0. fk_cube_template.cpp adds FlameKit's cube there, after the game's.
FK_SIG(kTplLoadAll, kBoth, "world load: the template list (FlameKit's cube)",
       "40 55 41 55 48 8D 6C 24 E8 48 81 EC 18 01 00 00 48 8B 91 [68 95 E1 00] 4C 8B E9 44 8B 05 ?? ?? ?? ?? 48 8D 4D A0 45 33 C9 E8", 0, false)
FK_SIG(kTplAdd, kBoth, "add a template (FlameKit's cube)", "45 33 C9 49 8D 8D [C0 95 E1 00] 4C 8B C3 48 8B D7 E8", 17, true)
// (0.15.698) a spawn (server) and a replicated entity (player's game) get the template's data through this, by GUID,
// from the resource system (client 0x14095ea60 / server 0x1405f7590: (holder {system, data, size, handle}, system,
// GUID)), not from the world's list: FlameKit's cube is answered with the 2 m platform's resource and its own data.
FK_SIG(kTplHolder, kBoth, "a template's data by GUID (FlameKit's cube)",
       "48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 48 8B EC 48 81 EC 80 00 00 00 33 F6 48 C7 45 C0 75 87 76 39", 0, false)
