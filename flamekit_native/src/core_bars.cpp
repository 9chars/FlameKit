// core_bars.cpp (2026-12-04): every monster's health bar stays up. See core_bars.hpp.
#include <windows.h>

#include <cstdint>
#include <vector>

#include "core_bars.hpp"
#include "emf/emf.hpp"
#include "fk_status.hpp"
#include "fk_switch.hpp"
#include "game_types.hpp"

namespace fkbars {
namespace {

constexpr const char* kMod = "flamekit core";
constexpr uint8_t kDead = 3;  // keen::enemy01::State::Dead

bool g_ok = false;
uint32_t g_h_bar = 0, g_h_state = 0;
int g_bar_time = -1, g_state = -1;
uint64_t g_last = 0, g_summary_at = 0;
bool g_said_units = false;

// Sets the bar's time; false when the entity is no living monster. *was: the time it had (for the first log).
bool keep(EmfWorld* w, uint32_t e, int64_t now, int64_t* was) {
    __try {
        auto* hb = static_cast<uint8_t*>(emf::api()->get_component(w, g_h_bar, e, nullptr));
        if (!hb) return false;
        const auto* bs = static_cast<const uint8_t*>(emf::api()->get_component(w, g_h_state, e, nullptr));
        if (!bs || bs[g_state] == kDead) return false;
        int64_t* t = reinterpret_cast<int64_t*>(hb + g_bar_time);
        *was = *t;
        *t = now;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

bool install() {
    static bool tried = false;
    if (tried) return g_ok;
    tried = true;
    if (fksw::off("core.bars")) {
        fkstat::set("Monster health bars", false, fkstat::kSwitchedOff);
        EMF_LOG(kMod, "health bars: OFF (\"off core.bars\"): monsters' bars fade as the game does it");
        return false;
    }
    const gt::Type bar = gt::find("keen::ecs::HealthBar"), st = gt::find("keen::ecs::DynamicEnemy01BehaviorState");
    g_h_bar = bar ? gt::hash(bar) : 0;
    g_h_state = st ? gt::hash(st) : 0;
    g_bar_time = gt::field("keen::ecs::HealthBar", "lastChange");
    g_state = gt::field("keen::ecs::DynamicEnemy01BehaviorState", "state");
    if (!g_h_bar || !g_h_state || g_bar_time < 0 || g_state < 0 || gt::size(bar) < static_cast<uint32_t>(g_bar_time) + 8 || !emf::api() ||
        !emf::api()->get_component || !emf::api()->for_each_entity || !emf::api()->ecs_time_ns || !emf::api()->server_world) {
        fkstat::set("Monster health bars", false, fkstat::kNotAsExpected);
        EMF_LOG(kMod, "health bars: OFF: HealthBar / DynamicEnemy01BehaviorState not as expected (fields by name) or EMF's calls missing");
        return false;
    }
    g_ok = true;
    fkstat::set("Monster health bars", true, "kept up");
    EMF_LOG(kMod, "health bars: ON (HealthBar.lastChange +0x%x, kept at the world's time once a second for every living monster)", g_bar_time);
    return true;
}

void step(void* world) {
    if (!g_ok || !world || emf::api()->server_world() != world) return;
    const uint64_t ms = GetTickCount64();
    if (ms - g_last < 1000) return;
    g_last = ms;
    auto* w = static_cast<EmfWorld*>(world);
    const int64_t now = emf::api()->ecs_time_ns(w);
    if (now <= 0) return;
    std::vector<uint32_t> ids;
    ids.reserve(4096);
    emf::api()->for_each_entity(w, [](uint32_t e, void* u) { static_cast<std::vector<uint32_t>*>(u)->push_back(e); }, &ids);
    uint32_t kept = 0;
    for (uint32_t e : ids) {
        int64_t was = 0;
        if (!keep(w, e, now, &was)) continue;
        ++kept;
        if (!g_said_units) {  // once: the bar's time next to the world's, to check they are the same clock
            g_said_units = true;
            EMF_LOG(kMod, "health bars: monster %u: lastChange was %lld, the world's time %lld (%.1f s apart)", e, static_cast<long long>(was),
                    static_cast<long long>(now), static_cast<double>(now - was) / 1e9);
        }
    }
    if (ms - g_summary_at >= 60000) {
        g_summary_at = ms;
        EMF_LOG(kMod, "health bars: %u living monster(s) of %zu entities keep their bar up", kept, ids.size());
    }
}

}  // namespace fkbars
