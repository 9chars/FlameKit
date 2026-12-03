// emf_more.hpp (2026-12-02): the part of EMF 0.6.19's native table (emf_api.h, API v47/v48) that FlameKit's build does
// not have: it compiles against the EMF 0.6.6 SDK, whose EmfApi ends where 0.6.19's appended functions start
// (marker_set at offset 864 = sizeof(0.6.6 EmfApi); checked with both headers 2026-12-02). The structs and the order of
// the function pointers are EMF 0.6.19's, copied from its emf_api.h; only the ones FlameKit calls have their types.
// Read the table EMF handed to emf_mod_load (fk_core_emf_api(), not FlameKit's 0.6.6-sized copy) and check its `size`
// before each call: emf_more::get(table, &Table::field).
#pragma once
#include <cstddef>
#include <cstdint>

#include "emf/emf_api.h"

namespace emf_more {

struct Marker {  // EmfMarker
    uint32_t size;
    uint32_t entity;
    const char* id;
    double x, y, z;
    const char* text;
    float height;
    float max_distance;
    uint32_t rgba;
    uint32_t icon;
    uint32_t flags;
    uint8_t shape;
    uint8_t pad[3];
    uint32_t game_icon;
    float bar;
};
static_assert(sizeof(Marker) == 80, "EmfMarker is 80 bytes in EMF 0.6.19");

struct PathQuery {  // EmfPathQuery
    uint32_t size;
    uint32_t owner;
    float from[3];
    float to[3];
    uint16_t moves;
    uint8_t max_jump_up;
    uint8_t max_jump_down;
    float width;
    float height;
    uint8_t closest;
    uint8_t pad[3];
    uint32_t max_nodes;
};
static_assert(sizeof(PathQuery) == 52, "EmfPathQuery is 52 bytes in EMF 0.6.19");
struct PathPoint { float x, y, z; uint32_t move; };
struct PathResult {  // EmfPathResult
    uint32_t size;
    uint32_t status;
    uint8_t reaches;
    uint8_t pad[3];
    uint32_t count;
    float length;
    const uint32_t* doors;  // API v42, when size covers it
};
typedef void (*PathCallback)(EmfWorld* world, uint32_t id, const PathResult* result, const PathPoint* points, void* user);

struct EnemyOrder {  // EmfEnemyOrder
    uint32_t size;
    uint32_t enemy;
    uint32_t target;
    uint32_t flags;
    float seconds;
    int32_t damage;
    char why[96];
};
static_assert(sizeof(EnemyOrder) == 120, "EmfEnemyOrder is 120 bytes in EMF 0.6.19");

struct BreakBlocks {  // EmfBreakBlocks
    uint32_t size;
    uint32_t flags;
    float x, y, z;
    float radius;
    float height;
    int32_t damage[5];
    uint32_t material_count;
    const uint8_t* materials;
    char why[96];
};
static_assert(sizeof(BreakBlocks) == 160, "EmfBreakBlocks is 160 bytes in EMF 0.6.19");
struct BreakResult { uint32_t size, status, damaged, removed, dropped; };
typedef void (*BreakCallback)(EmfWorld* world, uint32_t id, const BreakResult* result, void* user);

struct BlockInfo {  // EmfBlockInfo
    uint32_t size;
    uint32_t kind;
    uint32_t material;
    uint32_t fill;
    uint32_t hardness;
    int32_t health;
    int32_t damage;
    float x, y, z;
    int32_t world;
};
static_assert(sizeof(BlockInfo) == 44, "EmfBlockInfo is 44 bytes in EMF 0.6.19");

// EmfApi from marker_set on (0.6.19's order)
struct Table {
    bool (*marker_set)(const Marker* m);
    bool (*marker_remove)(const char* id);
    uint32_t (*marker_clear)(void);
    void* marker_types;
    void* world_to_screen;
    uint32_t (*marker_send)(uint32_t player, const Marker* m, uint32_t count);
    uint32_t (*marker_unsend)(uint32_t player, const char* id);
    void* map_cursor;
    void* on_map_click;
    void* map_action;
    void* ground_at;
    void* player_view;
    void* fog_at;
    void* map_markers;
    void* canvas_set;
    void* canvas_draw;
    void* remove_building;
    uint32_t (*path_find)(EmfWorld* world, const PathQuery* q, PathCallback cb, void* user);
    bool (*path_cancel)(uint32_t id);
    void* door_state;
    void* door_set;
    void* door_lock;
    uint32_t (*enemy_order)(EmfWorld* world, EnemyOrder* order);
    bool (*enemy_order_cancel)(uint32_t id);
    uint32_t (*enemy_target)(EmfWorld* world, uint32_t enemy);
    void* enemy_move;
    void* enemy_move_cancel;
    void* enemy_moving;
    void* player_permissions;
    uint32_t (*break_blocks)(EmfWorld* world, BreakBlocks* req, BreakCallback cb, void* user);
    bool (*block_at)(EmfWorld* world, float x, float y, float z, BlockInfo* out);
    bool (*find_wall)(EmfWorld* world, const float from[3], const float to[3], BlockInfo* out);
    void* villager_move;
    void* villager_move_cancel;
    void* villager_moving;
    bool (*find_wall_ex)(EmfWorld* world, const float from[3], const float to[3], uint32_t flags, BlockInfo* out);
    void* spawn_facing;
};
static_assert(sizeof(Table) == 37 * 8, "EMF 0.6.19 appends 37 functions to 0.6.6's EmfApi");
constexpr size_t kStart = sizeof(EmfApi);  // 864 with the 0.6.6 SDK
static_assert(kStart == 864, "build against the EMF 0.6.6 SDK (its EmfApi is 864 bytes; 0.6.19's marker_set is there)");

// the function `f` of EMF's table, or nullptr when that EMF is older (its table ends before it)
template <class F>
F get(const EmfApi* api, F Table::*f) {
    if (!api) return nullptr;
    const Table* t = reinterpret_cast<const Table*>(reinterpret_cast<const char*>(api) + kStart);
    const size_t at = kStart + static_cast<size_t>(reinterpret_cast<const char*>(&(t->*f)) - reinterpret_cast<const char*>(t));
    if (api->size < at + sizeof(F)) return nullptr;
    return t->*f;
}

}  // namespace emf_more
