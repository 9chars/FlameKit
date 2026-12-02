// core_items.hpp (2026-12-02, EMF replacement part 3): FlameKit's own emf.put / emf.take through the game's inventory
// transaction (EMF's put_items_ex / take_items are off on 1313305: "the inventory transaction is not available").
#pragma once
#include <cstdint>
#include <functional>

namespace fkitems {

struct Request {
    bool take = false;
    uint32_t entity = 0, item = 0, count = 0, level = 0;
    int rarity = -1;     // -1: the game's default
    uint64_t slot = 0;   // take: an InventorySlotId (inventory entity low 32 bits, slot index bits 32..39); 0 = any
    bool exact = false;  // take: only from `slot`
    uint64_t token = 0;
    void* world = nullptr;
};

// Hooks the host program (once). False: logged why (then EMF's functions are used, where they work).
bool install();
bool available();
// Queues a request for the next server step; its answer comes through drain().
bool queue(const Request& r);
// The answers that came (on the world's step thread, after the program ran): fn(world, token, done).
void drain(void* world, const std::function<void(void* world, uint64_t token, uint32_t done)>& fn);

}  // namespace fkitems
