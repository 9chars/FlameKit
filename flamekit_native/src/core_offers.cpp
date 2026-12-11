// core_offers.cpp (2026-12-02, EMF replacement part 5): FlameKit's own emf.offer (the game's "E <verb>" prompt on an
// entity), for game build 1313305 where EMF's offers are off ("command-buffer layout not checked"). Owner: no E menu on
// a monster companion since the update (a pet still has the game's own petting E).
//
// What was found (2026-12-02 19:10, tools/re, 1313305 server; HANDOFF "PART 5"):
//  - An offer is the components the game adds to its own objects at run time (EMF reference.md v25):
//    keen::ecs::InteractionOfferRuntime (56 bytes: lastAcceptTime +0, defaultSequence +8, overrideSequence +12,
//    defaultVerbId +16, overrideVerbLocaId +20, lastAcceptData +24, offerId +40, isColliderDirty +44, isOffered +45,
//    isDisabled +46, reduceInteractionWeight +47, allowedAsBuildingSpark +48), keen::ecs::ClientInteractionOffer (12)
//    and keen::ecs::CheckPlayerInRange (1: distanceInMeter).
//  - The game's program interaction_player_revive puts the revive offer on a downed player exactly so: through its
//    job's command buffer (core_teleport.cpp), InteractionOfferRuntime with overrideSequence and overrideVerbLocaId set
//    and the rest 0, and a ClientInteractionOffer of zeros; it takes them off with the remove helpers. (19:25 live: the
//    overrides are cleared every step by interaction_override_reset; a game offer such as a chest has its verb and
//    sequence in defaultVerbId / defaultSequence: FlameKit's go there.) The game's
//    helpers: add / remove InteractionOfferRuntime (server 0x1400accb0 / 0x1400ad0c0, game 0x1402c2df0 / 0x1402c3200),
//    add / remove ClientInteractionOffer (0x1400acb40 / 0x1400acfc0, game 0x1402c2c80 / 0x1402c3100). CheckPlayerInRange
//    has no helper: the buffer's own alloc (kind 3, 0x6c + 1 bytes), as the helpers do it.
//  - A player who presses E gets the action sequence, then the server's InteractionAcceptedEvent (guestEntityId the
//    player, hostEntityId the entity): FlameKit's callback (Host::offer_used) on the next step.
// SEH around every call into the game; the helpers only read FlameKit's bytes (the 0x38 / 0xc they copy, from buffers
// of 0x80).
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#include "core_offers.hpp"
#include "core_teleport.hpp"
#include "emf/emf.hpp"
#include "fk_sig.hpp"
#include "fk_switch.hpp"
#include "game_types.hpp"
#include "fk_status.hpp"

namespace fkoffers {
namespace {
constexpr const char* kMod = "flamekit core";

using AddFn = bool (*)(void* buffer, uint32_t entity, const void* data);
using RemoveFn = bool (*)(void* buffer, uint32_t entity);
using AllocFn = uint8_t* (*)(void* buffer, void* list, uint8_t kind, uint32_t size, uint32_t entity);
AddFn g_add_ior = nullptr, g_add_cio = nullptr;
RemoveFn g_rm_ior = nullptr, g_rm_cio = nullptr;
AllocFn g_alloc = nullptr;
bool g_ok = false;
std::atomic<bool> g_faulted{false};
std::function<void(void*, uint32_t, uint32_t)> g_used;

uint32_t g_h_ior = 0, g_h_cio = 0, g_h_range = 0, g_h_player = 0, g_h_ct = 0, g_h_dismantle = 0;
int o_dm_override = -1, o_dm_method = -1;
uint32_t g_dm_size = 0;  // DismantleOverride (6 bytes on 1313305)
int o_default_seq = -1, o_default_verb = -1, o_override_seq = -1, o_override_verb = -1, o_reduce = -1, o_build = -1, o_range = -1, o_guest = -1, o_host = -1;
constexpr uint32_t kIorSize = 0x38, kCioSize = 0xc;

struct Offer { Options opts; bool added_range = false; bool added_dismantle = false; bool pushed = false; uint64_t pushed_ms = 0; bool looked = false; };
uint32_t g_h_inrange = 0;
int g_ct_pos = -1;  // CurrentTransform.transform.position.x
std::mutex g_mx;
std::map<uint32_t, Offer> g_offers;  // entity -> FlameKit's offer on it
std::atomic<int> g_logged{0};

void* comp(uint32_t hash, uint32_t entity) {
    EmfWorld* w = emf::api() && emf::api()->server_world ? emf::api()->server_world() : nullptr;
    return w && hash && entity && emf::api()->get_component ? emf::api()->get_component(w, hash, entity, nullptr) : nullptr;
}

// A component added through the job's buffer (the alloc's add, kind 3: hash at +0xc, size at +0x4c, the bytes at +0x6c), as
// the game's own helpers do it; false: the buffer is full.
bool add_component(void* buf, uint32_t e, uint32_t hash, const uint8_t* data, uint16_t size) {
    uint8_t* entry = g_alloc(buf, static_cast<uint8_t*>(buf) + 0x10, 3, 0x6c + size, e);
    if (!entry) return false;
    std::memcpy(entry + 0xc, &hash, 4);
    std::memcpy(entry + 0x4c, &size, 2);
    std::memcpy(entry + 0x6c, data, size);
    return true;
}
// A component removed (kind 4: the hash at +0xc).
void remove_component(void* buf, uint32_t e, uint32_t hash) {
    uint8_t* entry = g_alloc(buf, static_cast<uint8_t*>(buf) + 0x10, 4, 0x4c, e);
    if (entry) std::memcpy(entry + 0xc, &hash, 4);
}

int add_parts(void* buf, uint32_t e, const uint8_t* ior, const uint8_t* cio, bool range, uint8_t meters, bool dismantle, bool* ok) {  // 0 ok, 1 a fault
    __try {
        *ok = g_add_ior(buf, e, ior) && g_add_cio(buf, e, cio);
        if (*ok && range) *ok = add_component(buf, e, g_h_range, &meters, 1);
        if (*ok && dismantle) {  // (kTakesE) the game's Pick Up / Dismantle off: method None
            uint8_t dm[16] = {};
            dm[o_dm_override] = 1;
            dm[o_dm_method] = 0;
            *ok = add_component(buf, e, g_h_dismantle, dm, static_cast<uint16_t>(g_dm_size));
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
}
int remove_parts(void* buf, uint32_t e, bool range, bool dismantle) {
    __try {
        g_rm_ior(buf, e);
        g_rm_cio(buf, e);
        if (range) remove_component(buf, e, g_h_range);
        if (dismantle) remove_component(buf, e, g_h_dismantle);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
}

// the server's InteractionAcceptedEvent: a player pressed E on an entity; FlameKit's own offer -> the callback
void on_accepted(EmfWorld* w, const void* ev, uint32_t size, void*) {
    if (!ev || size < static_cast<uint32_t>(o_host + 4)) return;
    uint32_t guest = 0, host = 0;
    std::memcpy(&guest, static_cast<const uint8_t*>(ev) + o_guest, 4);
    std::memcpy(&host, static_cast<const uint8_t*>(ev) + o_host, 4);
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (!g_offers.count(host)) return;
    }
    if (g_logged.fetch_add(1) < 12) EMF_LOG(kMod, "offers: player %u pressed E on %u (FlameKit's offer)", guest, host);
    if (g_used) g_used(w, guest, host);
}
}  // namespace

bool install(const std::function<void(void* world, uint32_t player, uint32_t entity)>& used) {
    static bool tried = false;
    if (tried) return g_ok;
    tried = true;
    g_used = used;
    if (fksw::off("core.offers")) {
        fkstat::set("E prompts", false, fkstat::kSwitchedOff);
        EMF_LOG(kMod, "offers: FlameKit's own E prompts off (\"off core.offers\")");
        return false;
    }
    if (!fktp::available()) {
        fkstat::set("E prompts", false, "needs Teleport");
        EMF_LOG(kMod, "offers: FlameKit's own E prompts OFF: they need FlameKit's teleport program hook (core_teleport), which is off");
        return false;
    }
    g_add_ior = reinterpret_cast<AddFn>(sig::addr(sig::kOfferAdd));
    g_rm_ior = reinterpret_cast<RemoveFn>(sig::addr(sig::kOfferRemove));
    g_add_cio = reinterpret_cast<AddFn>(sig::addr(sig::kClientOfferAdd));
    g_rm_cio = reinterpret_cast<RemoveFn>(sig::addr(sig::kClientOfferRemove));
    // the command buffer's alloc: the call in the game's add Teleport helper (E8 at +0x1c)
    const auto* tp = reinterpret_cast<const uint8_t*>(sig::addr(sig::kTeleportAdd));
    if (tp && tp[0x1c] == 0xE8) {
        int32_t rel = 0;
        std::memcpy(&rel, tp + 0x1d, 4);
        g_alloc = reinterpret_cast<AllocFn>(const_cast<uint8_t*>(tp + 0x21 + rel));
    }
    if (!g_add_ior || !g_rm_ior || !g_add_cio || !g_rm_cio || !g_alloc) {
        fkstat::set("E prompts", false, fkstat::kNotFound);
        EMF_LOG(kMod, "offers: FlameKit's own E prompts OFF: a part of the game's offer helpers was not found");
        return false;
    }
    const gt::Type ior = gt::find("keen::ecs::InteractionOfferRuntime"), cio = gt::find("keen::ecs::ClientInteractionOffer"),
                   rng = gt::find("keen::ecs::CheckPlayerInRange"), ps = gt::find("keen::ecs::PlayerState"),
                   ct = gt::find("keen::ecs::CurrentTransform");
    o_default_seq = gt::field("keen::ecs::InteractionOfferRuntime", "defaultSequence");
    o_default_verb = gt::field("keen::ecs::InteractionOfferRuntime", "defaultVerbId");
    o_override_seq = gt::field("keen::ecs::InteractionOfferRuntime", "overrideSequence");
    o_override_verb = gt::field("keen::ecs::InteractionOfferRuntime", "overrideVerbLocaId");
    o_reduce = gt::field("keen::ecs::InteractionOfferRuntime", "reduceInteractionWeight");
    o_build = gt::field("keen::ecs::InteractionOfferRuntime", "allowedAsBuildingSpark");
    o_range = gt::field("keen::ecs::CheckPlayerInRange", "distanceInMeter");
    o_guest = gt::field("keen::ecs::InteractionAcceptedEvent", "guestEntityId");
    o_host = gt::field("keen::ecs::InteractionAcceptedEvent", "hostEntityId");
    if (!ior || !cio || !rng || !ps || !ct || gt::size(ior) != kIorSize || gt::size(cio) != kCioSize || gt::size(rng) != 1 || o_default_seq < 0 || o_default_verb < 0 || o_override_seq < 0 ||
        o_override_verb < 0 || o_reduce < 0 || o_build < 0 || o_range != 0 || o_guest < 0 || o_host < 0) {
        fkstat::set("E prompts", false, fkstat::kNotAsExpected);
        EMF_LOG(kMod, "offers: FlameKit's own E prompts OFF: the game's offer components are not as on 1313305");
        return false;
    }
    g_h_ior = gt::hash(ior);
    g_h_cio = gt::hash(cio);
    g_h_range = gt::hash(rng);
    g_h_player = gt::hash(ps);
    g_h_ct = gt::hash(ct);
    g_h_inrange = gt::hash(gt::find("keen::ecs::PlayerInRange"));
    g_ct_pos = gt::field("keen::ecs::CurrentTransform", "transform.position.x");
    // (0.15.660, kTakesE) DismantleOverride {overrideMethod, method (DismantleMethod: 0 None), ...}: without it an offer
    // with kTakesE is refused, the rest works
    if (const gt::Type dm = gt::find("keen::ecs::DismantleOverride")) {
        o_dm_override = gt::field("keen::ecs::DismantleOverride", "overrideMethod");
        o_dm_method = gt::field("keen::ecs::DismantleOverride", "method");
        g_dm_size = gt::size(dm);
        if (o_dm_override >= 0 && o_dm_method >= 0 && g_dm_size > 0 && g_dm_size <= 16) g_h_dismantle = gt::hash(dm);
    }
    if (!g_h_dismantle) EMF_LOG(kMod, "offers: keen::ecs::DismantleOverride is not as on 1313305: an offer cannot take E from the game's Pick Up");
    const gt::Type ev = gt::find("keen::ecs::InteractionAcceptedEvent");
    if (!ev || !emf::api() || !emf::api()->on_event || !emf::api()->on_event(EMF_WORLD_SERVER, "InteractionAcceptedEvent", gt::size(ev), on_accepted, nullptr)) {
        fkstat::set("E prompts", false, "an event cannot be heard");
        EMF_LOG(kMod, "offers: FlameKit's own E prompts OFF: the server's InteractionAcceptedEvent cannot be heard");
        return false;
    }
    for (sig::Id id : {sig::kOfferAdd, sig::kOfferRemove, sig::kClientOfferAdd, sig::kClientOfferRemove}) sig::note_used(id, true);
    g_ok = true;
    fkstat::set("E prompts", true);
    EMF_LOG(kMod, "offers: FlameKit's own E prompts ON (the game's offer helpers, in the server's teleport program's command buffer)");
    return true;
}

bool available() { return g_ok && !g_faulted.load(); }

bool offer(uint32_t entity, const Options& o, std::string* why) {
    if (!available()) { *why = "FlameKit's E prompts are off (see \"offers:\" in the log)"; return false; }
    if (!entity || comp(g_h_player, entity)) { *why = "not on a player"; return false; }
    if (!comp(g_h_ct, entity)) { *why = "the entity has no position"; return false; }
    {
        std::lock_guard<std::mutex> l(g_mx);
        auto it = g_offers.find(entity);
        if (it != g_offers.end()) {
            const Options& a = it->second.opts;
            if (a.verb == o.verb && a.sequence == o.sequence && a.range == o.range && a.flags == o.flags) return true;  // the same: kept
            *why = "this mod's offer with other options is there (offer_remove it first)";
            return false;
        }
    }
    if (comp(g_h_ior, entity)) { *why = "the entity has an offer of the game's own (or of another mod)"; return false; }
    if ((o.flags & kTakesE) && !g_h_dismantle) { *why = "the game's DismantleOverride is not known on this build"; return false; }
    // an entity with a DismantleOverride already: refused, unless it is the one this flag puts on (method None), still
    // there from before (if the world kept it: then it is taken over, not added twice)
    bool dm_there = false;
    if (o.flags & kTakesE) {
        if (const auto* dm = static_cast<const uint8_t*>(comp(g_h_dismantle, entity))) {
            if (!(dm[o_dm_override] == 1 && dm[o_dm_method] == 0)) { *why = "the entity has a DismantleOverride of its own"; return false; }
            dm_there = true;
        }
    }
    Offer off;
    off.opts = o;
    off.added_range = comp(g_h_range, entity) == nullptr;
    off.added_dismantle = (o.flags & kTakesE) != 0;
    alignas(16) uint8_t ior[0x80] = {}, cio[0x80] = {};
    const uint32_t seq = o.sequence ? o.sequence : 0x3E5189BFu;  // Interaction_TouchDevice
    const uint32_t verb = o.verb ? o.verb : 0x26437C13u;         // "Use"
    // (19:25 live) the game's interaction_override_reset clears the override fields every step: an offer of the game's
    // own (a chest: isOffered 1) has its verb in defaultVerbId and its sequence in defaultSequence, the overrides 0
    std::memcpy(ior + o_default_seq, &seq, 4);
    std::memcpy(ior + o_default_verb, &verb, 4);
    ior[o_reduce] = (o.flags & 1) ? 1 : 0;
    ior[o_build] = (o.flags & 2) ? 1 : 0;
    const uint8_t meters = static_cast<uint8_t>(o.range ? o.range : 32);
    const bool range = off.added_range, dismantle = off.added_dismantle && !dm_there;
    std::vector<uint8_t> a(ior, ior + sizeof ior), b(cio, cio + sizeof cio);
    {
        std::lock_guard<std::mutex> l(g_mx);
        g_offers[entity] = off;
    }
    const bool queued = fktp::queue_command([entity, a, b, range, meters, dismantle](void* buf) {
        {
            std::lock_guard<std::mutex> l(g_mx);
            if (!g_offers.count(entity)) return true;  // removed before it was pushed
        }
        if (comp(g_h_ior, entity)) return true;  // one came meanwhile (not ours): nothing
        bool ok = false;
        if (add_parts(buf, entity, a.data(), b.data(), range, meters, dismantle, &ok) != 0) {
            g_faulted = true;
            EMF_LOG(kMod, "offers: the game's offer helpers FAULTED: FlameKit's E prompts are off until the game restarts");
            return true;
        }
        if (!ok) return false;  // the job's buffer was full: the next run
        {
            std::lock_guard<std::mutex> l(g_mx);
            auto it = g_offers.find(entity);
            if (it != g_offers.end()) {
                it->second.pushed = true;
                it->second.pushed_ms = GetTickCount64();
            }
        }
        if (g_logged.fetch_add(1) < 12)
            EMF_LOG(kMod, "offers: E prompt put on %u%s%s", entity, range ? " (with CheckPlayerInRange)" : "",
                    dismantle ? " (the game's own Pick Up / Dismantle taken off: DismantleOverride, method None)" : "");
        return true;
    });
    if (!queued) {
        std::lock_guard<std::mutex> l(g_mx);
        g_offers.erase(entity);
        *why = "too many commands waiting";
        return false;
    }
    return true;
}

bool remove(uint32_t entity) {
    bool range = false, dismantle = false;
    {
        std::lock_guard<std::mutex> l(g_mx);
        auto it = g_offers.find(entity);
        if (it == g_offers.end()) return false;
        range = it->second.added_range;
        dismantle = it->second.added_dismantle;
        g_offers.erase(it);
    }
    if (!available()) return true;
    fktp::queue_command([entity, range, dismantle](void* buf) {
        if (!comp(g_h_ior, entity)) return true;  // gone already
        if (remove_parts(buf, entity, range, dismantle) != 0) {
            g_faulted = true;
            EMF_LOG(kMod, "offers: the game's offer remove FAULTED: FlameKit's E prompts are off until the game restarts");
        }
        return true;
    });
    return true;
}

bool offered(uint32_t entity) {
    {
        std::lock_guard<std::mutex> l(g_mx);
        auto it = g_offers.find(entity);
        if (it == g_offers.end()) return false;
        if (!it->second.pushed) return true;  // on its way
    }
    if (comp(g_h_ior, entity)) return true;
    std::lock_guard<std::mutex> l(g_mx);  // dropped (the entity is gone or lost it): forgotten, as EMF did
    g_offers.erase(entity);
    return false;
}

void tick() {
    if (!g_ok) return;
    std::vector<uint32_t> look;
    {
        std::lock_guard<std::mutex> l(g_mx);
        const uint64_t t = GetTickCount64();
        for (auto& [e, o] : g_offers)
            if (o.pushed && !o.looked && t - o.pushed_ms > 3000 && look.size() < 4) {
                o.looked = true;
                look.push_back(e);
            }
    }
    static std::atomic<int> said{0};
    for (uint32_t e : look) {
        if (said.fetch_add(1) >= 8) return;
        const auto* ior = static_cast<const uint8_t*>(comp(g_h_ior, e));
        const auto* cio = static_cast<const uint8_t*>(comp(g_h_cio, e));
        const auto* rng = static_cast<const uint8_t*>(comp(g_h_range, e));
        const bool inr = comp(g_h_inrange, e) != nullptr;
        uint32_t ov = 0, os = 0, cv = 0;
        if (ior) { std::memcpy(&os, ior + o_default_seq, 4); std::memcpy(&ov, ior + o_default_verb, 4); }
        if (cio) std::memcpy(&cv, cio, 4);
        EMF_LOG(kMod, "offers: %u 3 s later: InteractionOfferRuntime %s (default verb %08x, sequence %08x, isOffered %d, isDisabled %d), "
                      "ClientInteractionOffer %s (verb %08x, isOffered %d), CheckPlayerInRange %s (%d m), PlayerInRange %s", e,
                ior ? "yes" : "NO", ov, os, ior ? ior[45] : -1, ior ? ior[46] : -1, cio ? "yes" : "NO", cv, cio ? cio[8] : -1, rng ? "yes" : "NO",
                rng ? rng[0] : -1, inr ? "yes" : "NO");
    }
}

}  // namespace fkoffers
