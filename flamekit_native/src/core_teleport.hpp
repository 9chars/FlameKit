// core_teleport.hpp (2026-12-02, EMF replacement part 4): FlameKit's own emf.teleport, the way the game's fast travel
// moves an entity (EMF's teleport is off on game build 1313305: "the command-buffer layout is not checked").
#pragma once
#include <cstdint>
#include <functional>
#include <string>

namespace fktp {

struct Request {
    void* world = nullptr;      // the server world (EmfWorld*)
    uint32_t entity = 0;
    bool has_pos = false;       // x, y, z given (metres); else spawn_point must be
    double x = 0, y = 0, z = 0;
    bool ground = false;        // the game's ground search (searchBestSpawnPosition)
    bool has_yaw = false;
    double yaw_deg = 0;
    uint32_t spawn_point = 0;   // an entity with PlayerSpawnPoint: land on it as a respawn does
    uint64_t token = 0;
};
struct Result {
    void* world = nullptr;
    uint64_t token = 0;
    uint32_t entity = 0;
    bool moved = false;
    double x = 0, y = 0, z = 0;  // where the entity is now (when known)
    double distance = 0;         // from the target (moved)
    bool off_target = false;     // more than 1 m from the target (25 m with a spawn point)
    std::string reason;          // why it failed
};

// Finds the game's Teleport helpers and hooks its teleport program (once). False: logged why.
bool install();
bool available();
// Queues a teleport for the next server step; false when refused at once (`why` says why).
bool queue(const Request& r, std::string* why);
// Runs fn(command buffer) right after the game's actor_teleport ran on the server world next (its job's buffer: commands
// such as adding or removing a component go there). fn returns false to be run again at the next run. Other modules
// (core_offers) use it; fn must guard its own calls into the game (SEH).
bool queue_command(std::function<bool(void* buffer)> fn);
// On the server world's thread, each step: the answers that came (moved or failed).
void drain(void* world, const std::function<void(const Result&)>& fn);

}  // namespace fktp
