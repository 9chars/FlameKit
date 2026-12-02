// core_items.cpp (2026-12-02, EMF replacement part 3): FlameKit's own emf.put / emf.take, the way EMF did them on
// 1273043 - through the game's own inventory transaction - for game build 1313305, where EMF's are off ("the inventory
// transaction is not available on this game build": only its constructor pattern no longer matches). Owner 16:37: the
// companions' chests lost their items; also the Auto Junk List (taking junk out) and chest overflow.
//
// What was found (2026-12-02 17:00-17:40, tools/re; HANDOFF "PART 3"):
//  - The game's programs move items with a transaction: ctor(tx) -> init(tx, setup) -> addItems / removeItems ->
//    commit(tx) or rollback(tx) -> free(tx). tx is about 0x71b0 bytes.
//  - setup (0xf0 bytes) holds the program's accessors, taken from its iterator view: +0 word flags (4 where the program
//    sends InventoryFull, else 0), +8 the view's first qword (the program context), +0x10 g38_items::ItemRegistry,
//    +0x18 BalancingRegistry, +0x28 InventorySetup (read), +0x30 Inventory, +0x38 SlotSelection, +0x40 ItemState,
//    +0x48 OwnerRelationship, +0x50 InventorySetup (write, else 0), +0x58 InventoryEmptyState, +0xa8 the InventoryFull
//    event writer (else 0); the rest 0. The same in actor_pay_usage_cost, interaction_loot_refill,
//    swap_equipment_set_actions and equipment_actions.
//  - The view (update(ctx): IterBegin(ctx, view, size), IterNext(ctx, view, size)) ENDS with one qword per declared
//    singleton read (descriptor +0x98), singleton written (+0xb0), template component (+0xd0), other_read (+0xe0),
//    other_write (+0xf0) and event sent (+0x170), in that order; size = the "mov r8d, size" before IterBegin.
//  - addItems(out, tx, owner, u64 slot (0 any), item, count, opt<u32> level*, opt<u8> rarity*, opt<f32>*): out byte +0
//    = 0 ok, dword +8 = what did not fit. removeItems(out, tx, owner, item, u64 slot (0 any), count): out +8 = what
//    could not be taken. One slot only: lookup(out16, tx, inventory) (+0 status, +8 a handle), then
//    slotRemove(out, tx, &handle, inventory, slot index, item, count).
// FlameKit runs its requests in the game's own program swap_equipment_set_actions (else actor_pay_usage_cost), right
// after it ran (FlameKit's own hook_program, post), with that program's accessors: the game's scheduler gives that
// program those components, so nothing else writes them meanwhile. Its iterator runs only with a player in the world
// (it iterates players). The answers go to the Lua at the next step (drain(), from core_lua's on_tick).
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "core_items.hpp"
#include "emf/emf.hpp"
#include "fk_sig.hpp"
#include "fk_switch.hpp"

namespace fkitems {
namespace {
constexpr const char* kMod = "flamekit core";

struct Out {
    uint8_t status;
    uint8_t pad[3];
    uint32_t a;
    uint32_t left;
    uint32_t pad2;
};
struct OptU32 { uint32_t v; uint8_t has; uint8_t pad[3]; };
struct OptU8 { uint8_t v; uint8_t has; uint8_t pad[6]; };
struct OptF { float v; uint8_t has; uint8_t pad[3]; };

using CtorFn = void (*)(void* tx);
using InitFn = void (*)(void* tx, const void* setup);
using AddFn = Out* (*)(Out* out, void* tx, uint32_t owner, uint64_t slot, uint32_t item, uint32_t count, const OptU32* level,
                      const OptU8* rarity, const OptF* f);
using RemoveFn = Out* (*)(Out* out, void* tx, uint32_t owner, uint32_t item, uint64_t slot, uint32_t count);
using TxFn = void (*)(void* tx);
using LookupFn = Out* (*)(Out* out, void* tx, uint32_t inventory);
using SlotRemoveFn = Out* (*)(Out* out, void* tx, void* handle, uint32_t inventory, uint8_t index, uint32_t item, uint32_t count);
using IterFn = bool (*)(void* ctx, void* view, uint32_t size);

struct Fns {
    CtorFn ctor;
    InitFn init;
    AddFn add;
    RemoveFn remove;
    TxFn commit, rollback, dtor;
    LookupFn lookup;
    SlotRemoveFn slot_remove;
    IterFn begin, next;
} F;

// the host program
std::string g_prog;
uint32_t g_view_size = 0;
int g_off_items = -1, g_off_balancing = -1, g_off_setup_r = -1, g_off_setup_w = -1, g_off_inventory = -1, g_off_slotsel = -1,
    g_off_itemstate = -1, g_off_owner = -1, g_off_empty = -1, g_off_full = -1;
bool g_ok = false;
bool g_checked = false;  // the singletons in the view were compared with the world's once
std::atomic<bool> g_faulted{false};

std::mutex g_mx;
std::deque<Request> g_queue;
struct Done { void* world; uint64_t token; uint32_t done; };
std::vector<Done> g_done;

// ---- the program descriptor ----
const char* text_at(uintptr_t p, uintptr_t lo, uintptr_t hi) {
    if (p < lo || p >= hi) return nullptr;
    const char* s = reinterpret_cast<const char*>(p);
    for (size_t i = 0; i < 96 && p + i < hi; ++i) {
        if (!s[i]) return i > 1 ? s : nullptr;
        if (s[i] < 32 || s[i] > 126) return nullptr;
    }
    return nullptr;
}
struct Image { uintptr_t lo = 0, hi = 0; std::vector<std::pair<uintptr_t, uintptr_t>> data; };
Image image() {
    Image im;
    const auto* base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    im.lo = reinterpret_cast<uintptr_t>(base);
    im.hi = im.lo + nt->OptionalHeader.SizeOfImage;
    const IMAGE_SECTION_HEADER* sh = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        char n[9] = {};
        std::memcpy(n, sh[i].Name, 8);
        if (std::strcmp(n, ".rdata") == 0 || std::strcmp(n, ".data") == 0)
            im.data.push_back({im.lo + sh[i].VirtualAddress, im.lo + sh[i].VirtualAddress + sh[i].Misc.VirtualSize});
    }
    return im;
}
// a descriptor list at desc+off: {entry* data; u64 count}, an entry {const char* name; u64 length}
std::vector<std::string> names_at(const Image& im, uintptr_t desc, int off) {
    std::vector<std::string> out;
    uint64_t p = 0, n = 0;
    std::memcpy(&p, reinterpret_cast<const void*>(desc + off), 8);
    std::memcpy(&n, reinterpret_cast<const void*>(desc + off + 8), 8);
    if (!p || n == 0 || n > 64 || p < im.lo || p + n * 16 > im.hi) return out;
    for (uint64_t i = 0; i < n; ++i) {
        uint64_t s = 0, len = 0;
        std::memcpy(&s, reinterpret_cast<const void*>(p + 16 * i), 8);
        std::memcpy(&len, reinterpret_cast<const void*>(p + 16 * i + 8), 8);
        const char* t = text_at(s, im.lo, im.hi);
        if (!t || std::strlen(t) != len) return {};
        out.emplace_back(t);
    }
    return out;
}
uintptr_t find_descriptor(const Image& im, const char* name) {
    const size_t len = std::strlen(name);
    for (const auto& sec : im.data)
        for (uintptr_t a = sec.first; a + 0x20 <= sec.second; a += 8) {
            uint64_t p, n;
            std::memcpy(&p, reinterpret_cast<const void*>(a), 8);
            std::memcpy(&n, reinterpret_cast<const void*>(a + 8), 8);
            if (n != len || p < im.lo || p >= im.hi) continue;
            const char* t = text_at(p, im.lo, im.hi);
            if (t && std::strcmp(t, name) == 0) return a;
        }
    return 0;
}
int index_of(const std::vector<std::string>& v, const char* s) {
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == s) return static_cast<int>(i);
    return -1;
}

bool choose(const Image& im, const char* name, std::string* why) {
    const uintptr_t desc = find_descriptor(im, name);
    if (!desc) {
        *why = std::string(name) + ": no descriptor";
        return false;
    }
    uint64_t upd = 0;
    std::memcpy(&upd, reinterpret_cast<const void*>(desc + 0x10), 8);
    // the view's size: "mov r8d, size" (41 B8 imm32) at the update function's start
    uint32_t size = 0;
    const auto* code = reinterpret_cast<const uint8_t*>(upd);
    for (int i = 0; upd && i < 0x60 && !size; ++i)
        if (code[i] == 0x41 && code[i + 1] == 0xB8) std::memcpy(&size, code + i + 2, 4);
    const auto sr = names_at(im, desc, 0x98), sw = names_at(im, desc, 0xb0), tm = names_at(im, desc, 0xd0), orr = names_at(im, desc, 0xe0),
               ow = names_at(im, desc, 0xf0), ev = names_at(im, desc, 0x170);
    const size_t tail = sr.size() + sw.size() + tm.size() + orr.size() + ow.size() + ev.size();
    if (!size || size > 0x400 || size % 8 || tail * 8 > size) {
        *why = std::string(name) + ": its view is not as expected";
        return false;
    }
    const int start = static_cast<int>(size - tail * 8);
    auto at = [&](size_t list_start, int idx) { return idx < 0 ? -1 : start + static_cast<int>(8 * (list_start + idx)); };
    const size_t s_sr = 0, s_sw = sr.size(), s_tm = s_sw + sw.size(), s_or = s_tm + tm.size(), s_ow = s_or + orr.size(), s_ev = s_ow + ow.size();
    g_off_items = at(s_sr, index_of(sr, "g38_items::ItemRegistry"));
    g_off_balancing = at(s_sr, index_of(sr, "BalancingRegistry"));
    g_off_setup_r = at(s_or, index_of(orr, "InventorySetup"));
    g_off_setup_w = at(s_ow, index_of(ow, "InventorySetup"));
    if (g_off_setup_r < 0) g_off_setup_r = g_off_setup_w;
    g_off_inventory = at(s_ow, index_of(ow, "Inventory"));
    g_off_slotsel = at(s_ow, index_of(ow, "SlotSelection"));
    g_off_itemstate = at(s_ow, index_of(ow, "ItemState"));
    g_off_owner = at(s_ow, index_of(ow, "OwnerRelationship"));
    g_off_empty = at(s_ow, index_of(ow, "InventoryEmptyState"));
    g_off_full = at(s_ev, index_of(ev, "InventoryFull"));
    const int need[] = {g_off_items, g_off_balancing, g_off_setup_r, g_off_inventory, g_off_slotsel, g_off_itemstate, g_off_owner, g_off_empty};
    for (int o : need)
        if (o < 0) {
            *why = std::string(name) + ": it does not declare every component the transaction needs";
            return false;
        }
    g_prog = name;
    g_view_size = size;
    return true;
}

// ---- running the requests (SEH: a fault turns the feature off, nothing else) ----
struct Setup { uint8_t b[0xf0]; };
constexpr size_t kTxSize = 0x7400;  // the transaction (the game's own frames give it about 0x71e0 bytes)
alignas(16) uint8_t g_tx[kTxSize];   // one at a time: only the host program's job runs these

// the iterator's first chunk into view (1: there is one, 0: none, -1: a fault)
int iter_first(void* ctx, uint8_t* view) {
    __try {
        F.begin(ctx, view, g_view_size);
        return F.next(ctx, view, g_view_size) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

int run_one(const Request& r, const Setup& s, uint32_t* done) {  // 0 ok, 1 a fault
    __try {
        uint8_t* tx = g_tx;
        std::memset(tx, 0, kTxSize);
        F.ctor(tx);
        F.init(tx, &s);
        Out out{};
        bool ok = false;
        if (!r.take) {
            OptU32 lv{r.level, static_cast<uint8_t>(r.level ? 1 : 0), {}};
            OptU8 ra{static_cast<uint8_t>(r.rarity < 0 ? 0 : r.rarity), static_cast<uint8_t>(r.rarity >= 0 ? 1 : 0), {}};
            OptF fl{0.0f, 0, {}};
            F.add(&out, tx, r.entity, 0, r.item, r.count, &lv, &ra, &fl);
            ok = out.status == 0 && out.left < r.count;
            *done = ok ? r.count - out.left : 0;
        } else if (r.exact && r.slot) {
            Out look{};
            const uint32_t inv = static_cast<uint32_t>(r.slot);
            const uint8_t index = static_cast<uint8_t>(r.slot >> 32);
            F.lookup(&look, tx, inv);
            if (look.status == 0) {
                F.slot_remove(&out, tx, &look.left /* +8: the handle */, inv, index, r.item, r.count);
                ok = out.status == 0 && out.left == 0;
            }
            *done = ok ? r.count : 0;
        } else {
            F.remove(&out, tx, r.entity, r.item, r.slot, r.count);
            ok = out.status == 0 && out.left == 0;  // all or nothing
            *done = ok ? r.count : 0;
        }
        if (ok) F.commit(tx);
        else F.rollback(tx);
        F.dtor(tx);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
}

void post(void* ctx, void*) {
    if (!g_ok || g_faulted.load()) return;
    std::vector<Request> todo;
    {
        std::lock_guard<std::mutex> l(g_mx);
        for (int i = 0; i < 32 && !g_queue.empty(); ++i) {
            todo.push_back(g_queue.front());
            g_queue.pop_front();
        }
    }
    if (todo.empty()) return;
    alignas(16) uint8_t view[0x400];
    std::memset(view, 0, sizeof view);
    const int it = iter_first(ctx, view);
    const bool have = it == 1;
    if (it < 0) {
        g_faulted = true;
        EMF_LOG(kMod, "items: the iterator of %s FAULTED: FlameKit's put / take are off until the game restarts", g_prog.c_str());
        std::lock_guard<std::mutex> l(g_mx);
        for (const Request& r : todo) g_done.push_back({r.world, r.token, 0});
        return;
    }
    if (!have) {  // no player in the world this step: later
        std::lock_guard<std::mutex> l(g_mx);
        for (auto it = todo.rbegin(); it != todo.rend(); ++it) g_queue.push_front(*it);
        return;
    }
    auto q = [&](int off) { uint64_t v = 0; if (off >= 0) std::memcpy(&v, view + off, 8); return v; };
    if (!g_checked) {  // the view's singletons must be the world's own (else the layout is not what was found)
        g_checked = true;
        EmfWorld* w = static_cast<EmfWorld*>(todo[0].world);
        const uint64_t items = reinterpret_cast<uint64_t>(w && emf::api()->singleton ? emf::api()->singleton(w, "g38_items::ItemRegistry") : nullptr);
        const uint64_t bal = reinterpret_cast<uint64_t>(w && emf::api()->singleton ? emf::api()->singleton(w, "BalancingRegistry") : nullptr);
        EMF_LOG(kMod, "items: %s's view (%u bytes): ItemRegistry %llx (world %llx), BalancingRegistry %llx (world %llx)", g_prog.c_str(), g_view_size,
                (unsigned long long)q(g_off_items), (unsigned long long)items, (unsigned long long)q(g_off_balancing), (unsigned long long)bal);
        if (!items || q(g_off_items) != items || q(g_off_balancing) != bal) {
            g_faulted = true;
            EMF_LOG(kMod, "items: the view does NOT hold the world's registries where expected: FlameKit's put / take are off");
            std::lock_guard<std::mutex> l(g_mx);
            for (const Request& r : todo) g_done.push_back({r.world, r.token, 0});
            return;
        }
    }
    Setup s{};
    auto put = [&](int at, uint64_t v) { std::memcpy(s.b + at, &v, 8); };
    const uint16_t flags = g_off_full >= 0 ? 4 : 0;
    std::memcpy(s.b, &flags, 2);
    put(0x08, q(0));
    put(0x10, q(g_off_items));
    put(0x18, q(g_off_balancing));
    put(0x28, q(g_off_setup_r));
    put(0x30, q(g_off_inventory));
    put(0x38, q(g_off_slotsel));
    put(0x40, q(g_off_itemstate));
    put(0x48, q(g_off_owner));
    put(0x50, q(g_off_setup_w));
    put(0x58, q(g_off_empty));
    put(0xa8, q(g_off_full));
    for (const Request& r : todo) {
        uint32_t done = 0;
        if (run_one(r, s, &done) != 0) {
            g_faulted = true;
            EMF_LOG(kMod, "items: the game's inventory transaction FAULTED (%s %u x item %08x, entity %u): FlameKit's put / take are off "
                          "until the game restarts", r.take ? "take" : "put", r.count, r.item, r.entity);
        }
        std::lock_guard<std::mutex> l(g_mx);
        g_done.push_back({r.world, r.token, done});
        if (g_faulted.load()) break;
    }
}

}  // namespace

bool install() {
    static bool tried = false;
    if (tried) return g_ok;
    tried = true;
    if (fksw::off("core.items")) {
        EMF_LOG(kMod, "items: FlameKit's own put / take off (\"off core.items\")");
        return false;
    }
    F.ctor = reinterpret_cast<CtorFn>(sig::addr(sig::kInvTxCtor));
    F.init = reinterpret_cast<InitFn>(sig::addr(sig::kInvTxInit));
    F.add = reinterpret_cast<AddFn>(sig::addr(sig::kInvAdd));
    F.remove = reinterpret_cast<RemoveFn>(sig::addr(sig::kInvRemove));
    F.commit = reinterpret_cast<TxFn>(sig::addr(sig::kInvCommit));
    F.rollback = reinterpret_cast<TxFn>(sig::addr(sig::kInvRollback));
    F.dtor = reinterpret_cast<TxFn>(sig::addr(sig::kInvTxDtor));
    F.lookup = reinterpret_cast<LookupFn>(sig::addr(sig::kInvLookup));
    F.slot_remove = reinterpret_cast<SlotRemoveFn>(sig::addr(sig::kInvSlotRemove));
    F.begin = reinterpret_cast<IterFn>(sig::addr(sig::kIterBegin));
    F.next = reinterpret_cast<IterFn>(sig::addr(sig::kIterNext));
    if (!F.ctor || !F.init || !F.add || !F.remove || !F.commit || !F.rollback || !F.dtor || !F.lookup || !F.slot_remove || !F.begin || !F.next) {
        EMF_LOG(kMod, "items: FlameKit's own put / take OFF: a part of the game's inventory transaction was not found");
        return false;
    }
    const Image im = image();
    std::string why1, why2;
    if (!choose(im, "swap_equipment_set_actions", &why1) && !choose(im, "actor_pay_usage_cost", &why2)) {
        EMF_LOG(kMod, "items: FlameKit's own put / take OFF: no host program (%s; %s)", why1.c_str(), why2.c_str());
        return false;
    }
    if (!emf::api() || !emf::api()->hook_program || !emf::api()->hook_program(g_prog.c_str(), nullptr, post, nullptr)) {
        EMF_LOG(kMod, "items: FlameKit's own put / take OFF: %s could not be hooked", g_prog.c_str());
        return false;
    }
    for (sig::Id id : {sig::kInvTxCtor, sig::kInvTxInit, sig::kInvAdd, sig::kInvRemove, sig::kInvCommit, sig::kInvRollback, sig::kInvTxDtor,
                       sig::kInvLookup, sig::kInvSlotRemove, sig::kIterBegin, sig::kIterNext})
        sig::note_used(id, true);
    g_ok = true;
    EMF_LOG(kMod, "items: FlameKit's own put / take ON: the game's inventory transaction, run after the program %s (view %u bytes; "
                  "ItemRegistry +0x%x, Inventory +0x%x, InventorySetup +0x%x/+0x%x, InventoryFull %d)", g_prog.c_str(), g_view_size, g_off_items,
            g_off_inventory, g_off_setup_r, g_off_setup_w, g_off_full);
    return true;
}

bool available() { return g_ok && !g_faulted.load(); }

bool queue(const Request& r) {
    if (!available() || r.count == 0 || r.count > 65535 || !r.item || (!r.entity && !(r.take && r.exact && r.slot))) return false;
    std::lock_guard<std::mutex> l(g_mx);
    if (g_queue.size() >= 256) return false;
    g_queue.push_back(r);
    return true;
}

void drain(void* world, const std::function<void(void*, uint64_t, uint32_t)>& fn) {
    std::vector<Done> now;
    {
        std::lock_guard<std::mutex> l(g_mx);
        for (auto it = g_done.begin(); it != g_done.end();) {
            if (it->world == world) {
                now.push_back(*it);
                it = g_done.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (const Done& d : now) fn(d.world, d.token, d.done);
}

}  // namespace fkitems
