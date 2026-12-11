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
// program those components, so nothing else writes them meanwhile. Only IterBegin is called (it fills the accessors:
// see iter_first). The answers go to the Lua at the next step (drain(), from core_lua's on_tick).
#include <windows.h>

#include <atomic>
#include <cstddef>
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
#include "fk_status.hpp"

namespace fkitems {
namespace {
constexpr const char* kMod = "flamekit core";

struct Out {  // add / remove / slotRemove write +0 .. +0xc (checked in their code); room to spare
    uint8_t status;
    uint8_t pad[3];
    uint32_t a;
    uint32_t left;
    uint32_t pad2;
    uint8_t spare[0x30];
};
// (2026-12-02 18:10, the crash) the lookup writes +0 .. +0x37 (status, then three 16-byte stores at +8, +0x18, +0x28):
// with the 16-byte Out it overran run_one's stack and the server ended at once (no dump: the stack check fails fast).
// The handle slotRemove wants is its +8.
struct LookOut {
    uint8_t status;
    uint8_t pad[7];
    uint8_t handle[0x30];
    uint8_t spare[0x40];
};
static_assert(sizeof(LookOut) >= 0x38 && offsetof(LookOut, handle) == 8, "the game's lookup answer");
struct OptU32 { uint32_t v; uint8_t has; uint8_t pad[3]; };
struct OptU8 { uint8_t v; uint8_t has; uint8_t pad[6]; };
struct OptF { float v; uint8_t has; uint8_t pad[3]; };

using CtorFn = void (*)(void* tx);
using InitFn = void (*)(void* tx, const void* setup);
using AddFn = Out* (*)(Out* out, void* tx, uint32_t owner, uint64_t slot, uint32_t item, uint32_t count, const OptU32* level,
                      const OptU8* rarity, const OptF* f);
using RemoveFn = Out* (*)(Out* out, void* tx, uint32_t owner, uint32_t item, uint64_t slot, uint32_t count);
using TxFn = void (*)(void* tx);
using LookupFn = LookOut* (*)(LookOut* out, void* tx, uint32_t inventory);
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

// a host program: its name, view size and where each accessor is in its view
struct Host {
    std::string prog;
    uint32_t view_size = 0;
    int items = -1, balancing = -1, setup_r = -1, setup_w = -1, inventory = -1, slotsel = -1, itemstate = -1, owner = -1, empty = -1, full = -1,
        pickup = -1;  // the PickupEvent writer (a host that sends PickupEvent)
    bool checked = false;  // its singletons were compared with the world's once
    bool bad = false;      // (22:08) they were not: this host is left out (the others go on)
    bool proven = false;   // (22:25) one of the hosts used since part 3 (everything may run there)
    std::atomic<uint64_t> runs{0}, views{0};
};
Host g_hosts[8];
int g_nhosts = 0;
bool g_ok = false;
std::atomic<bool> g_faulted{false};

std::mutex g_mx;
std::deque<Request> g_queue;
struct Done { void* world; uint64_t token; uint32_t done; bool shown; };  // shown: with the game's PickupEvent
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

bool choose(const Image& im, const char* name, Host& H, std::string* why) {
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
    H.items = at(s_sr, index_of(sr, "g38_items::ItemRegistry"));
    H.balancing = at(s_sr, index_of(sr, "BalancingRegistry"));
    H.setup_r = at(s_or, index_of(orr, "InventorySetup"));
    H.setup_w = at(s_ow, index_of(ow, "InventorySetup"));
    if (H.setup_r < 0) H.setup_r = H.setup_w;
    H.inventory = at(s_ow, index_of(ow, "Inventory"));
    H.slotsel = at(s_ow, index_of(ow, "SlotSelection"));
    H.itemstate = at(s_ow, index_of(ow, "ItemState"));
    H.owner = at(s_ow, index_of(ow, "OwnerRelationship"));
    H.empty = at(s_ow, index_of(ow, "InventoryEmptyState"));
    H.full = at(s_ev, index_of(ev, "InventoryFull"));
    H.pickup = at(s_ev, index_of(ev, "PickupEvent"));
    const int need[] = {H.items, H.balancing, H.setup_r, H.inventory, H.slotsel, H.itemstate, H.owner, H.empty};
    for (int o : need)
        if (o < 0) {
            *why = std::string(name) + ": it does not declare every component the transaction needs";
            return false;
        }
    H.prog = name;
    H.view_size = size;
    return true;
}

// ---- running the requests (SEH: a fault turns the feature off, nothing else) ----
struct Setup { uint8_t b[0xf0]; };
constexpr size_t kTxSize = 0x7400;  // the transaction (the game's own frames give it about 0x71e0 bytes)
alignas(16) uint8_t g_tx[kTxSize];   // one at a time (g_tx_mx: two host programs may run on two threads)
std::mutex g_tx_mx;
// (0.15.637, owner 2026-12-06 "a lot of bugs with handling items") Until 0.15.636 only the first 40 puts and takes of a
// run were logged, so later ones (Unlimited blocks, loot, junk) left no trace. Now a put or take that does less than
// asked is logged at once (at most 20 a minute, the rest counted), and once a minute one line sums up all of them.
struct TxMinute {
    uint32_t puts = 0, takes = 0, short_ones = 0, short_unsaid = 0;
    uint64_t put_asked = 0, put_done = 0, take_asked = 0, take_done = 0;
};
TxMinute g_tx_minute;  // under g_tx_mx (the transactions run one at a time)
uint64_t g_tx_minute_due = 0;
void tx_note(bool take, uint32_t asked, uint32_t done, uint32_t item, uint32_t entity, const char* prog, bool pickup) {
    TxMinute& m = g_tx_minute;
    if (take) { ++m.takes; m.take_asked += asked; m.take_done += done; }
    else { ++m.puts; m.put_asked += asked; m.put_done += done; }
    if (done < asked) {
        ++m.short_ones;
        if (m.short_ones <= 20)
            EMF_LOG(kMod, "items: %s %u x item %08x %s %u in %s: only %u done%s", take ? "take" : "put", asked, item, take ? "from" : "into", entity,
                    prog, done, pickup ? " (with the game's PickupEvent)" : "");
        else
            ++m.short_unsaid;
    }
    const uint64_t now = GetTickCount64();
    if (g_tx_minute_due == 0) g_tx_minute_due = now + 60000;
    if (now < g_tx_minute_due) return;
    EMF_LOG(kMod, "items, the last minute: %u put(s) (%llu asked, %llu done), %u take(s) (%llu asked, %llu done); %u did less than asked%s",
            m.puts, static_cast<unsigned long long>(m.put_asked), static_cast<unsigned long long>(m.put_done), m.takes,
            static_cast<unsigned long long>(m.take_asked), static_cast<unsigned long long>(m.take_done), m.short_ones,
            m.short_unsaid ? " (not all of them logged)" : "");
    m = TxMinute{};
    g_tx_minute_due = now + 60000;
}

// the program's view as IterBegin fills it (1, or -1: a fault). (17:13 live: after the program ran, IterNext never gave
// a chunk again - 154,124 runs, 0 views - but IterBegin alone already writes everything the transaction needs: view+0
// = the context, then it copies the program's singletons, template, other-entity accessors and event writers from the
// program into the view's tail; IterNext only fills the per-chunk component arrays in front of them.)
int iter_first(void* ctx, uint8_t* view, uint32_t size) {
    __try {
        F.begin(ctx, view, size);
        return 1;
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
            LookOut look{};
            const uint32_t inv = static_cast<uint32_t>(r.slot);
            const uint8_t index = static_cast<uint8_t>(r.slot >> 32);
            F.lookup(&look, tx, inv);
            if (look.status == 0) {
                F.slot_remove(&out, tx, look.handle /* +8: the handle */, inv, index, r.item, r.count);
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

// requests waiting since (GetTickCount64): one that waits more than 2 s is answered with 0 (EMF: "0 when ... the
// core's emf_inventory program has not run in that world for 2 s")
std::deque<uint64_t> g_queued_at;
constexpr uint64_t kPickupWaitMs = 600;  // a put into a player waits this long for a host with a PickupEvent writer
std::atomic<uint64_t> g_last_said{0};

void post(void* ctx, void* user) {
    Host& H = g_hosts[reinterpret_cast<uintptr_t>(user)];
    ++H.runs;
    if (!g_ok || g_faulted.load()) return;
    std::vector<Request> todo;
    {
        std::lock_guard<std::mutex> l(g_mx);
        if (g_queue.empty()) return;
    }
    {  // (12-02) only the server world's run of the program (a game that hosts runs it for its own client world too):
       // the job (ctx +0), its storage (job +0), the storage's kind (+8: 0 server), as loot_news.cpp reads it
        auto* job = ctx ? *static_cast<uint8_t**>(ctx) : nullptr;
        const uint8_t* storage = job ? *reinterpret_cast<uint8_t**>(job) : nullptr;
        if (!storage || storage[8] != 0) return;
    }
    alignas(16) uint8_t view[0x400];
    std::memset(view, 0, sizeof view);
    const int it = iter_first(ctx, view, H.view_size);
    if (it < 0) {
        g_faulted = true;
        EMF_LOG(kMod, "items: the iterator of %s FAULTED: FlameKit's put / take are off until the game restarts", H.prog.c_str());
        return;
    }
    if (it == 0) return;  // no entity of this program this step: another host program, or later
    ++H.views;
    auto q = [&](int off) { uint64_t v = 0; if (off >= 0) std::memcpy(&v, view + off, 8); return v; };
    if (H.bad) return;
    if (!H.checked) {  // the view's singletons must be the world's own (else the layout is not what was found)
        // (2026-12-02 22:08: loot_pickup_item's view had them one slot off, and that turned put / take off for every host
        // until a restart: the runes and the loot chests got nothing) a host whose view is not as found is left out
        // alone, before it takes any request
        H.checked = true;
        EmfWorld* w = emf::api() && emf::api()->server_world ? emf::api()->server_world() : nullptr;
        const uint64_t items = reinterpret_cast<uint64_t>(w && emf::api()->singleton ? emf::api()->singleton(w, "g38_items::ItemRegistry") : nullptr);
        const uint64_t bal = reinterpret_cast<uint64_t>(w && emf::api()->singleton ? emf::api()->singleton(w, "BalancingRegistry") : nullptr);
        const bool ok = items && q(H.items) == items && q(H.balancing) == bal;
        EMF_LOG(kMod, "items: %s's view (%u bytes): ItemRegistry %llx (world %llx), BalancingRegistry %llx (world %llx): %s", H.prog.c_str(),
                H.view_size, (unsigned long long)q(H.items), (unsigned long long)items, (unsigned long long)q(H.balancing),
                (unsigned long long)bal, ok ? "as found, used" : "NOT as found: this host program is left out (the others go on)");
        if (!ok) {
            H.bad = true;
            return;
        }
    }
    {
        // (2026-12-02 21:56, owner: still no pickup on screen: every put ran in swap_equipment_set_actions, item_state never
        // had a view) a put into a player waits up to kPickupWaitMs for a host that sends PickupEvent; the others take
        // everything else at once, and such a put once it waited that long (it is not lost, only shown without the pickup)
        const uint64_t now = GetTickCount64();
        std::lock_guard<std::mutex> l(g_mx);
        std::deque<Request> keep;
        std::deque<uint64_t> keep_at;
        while (!g_queue.empty()) {
            const Request r = g_queue.front();
            const uint64_t at = g_queued_at.front();
            g_queue.pop_front();
            g_queued_at.pop_front();
            // (22:25, owner 22:22: loot left in the bodies, and the log: chest items "came out rarity 0, not legendary"
            // since the new hosts) the new hosts (PickupEvent) take ONLY plain puts into a player (runes, materials: no
            // level, no rarity); takes, puts into chests and puts with a level or rarity run in the proven hosts only, as
            // before tonight. A plain put into a player waits kPickupWaitMs for a PickupEvent host, then a proven one.
            const bool plain_to_player = !r.take && r.entity >= 1 && r.entity <= 0x3FF && r.level == 0 && r.rarity < 0;
            const bool fits = H.proven ? (!plain_to_player || H.pickup >= 0 || now - at >= kPickupWaitMs) : (plain_to_player && H.pickup >= 0);
            if (todo.size() < 32 && fits) {
                todo.push_back(r);
            } else {
                keep.push_back(r);
                keep_at.push_back(at);
            }
        }
        g_queue.swap(keep);
        g_queued_at.swap(keep_at);
        if (todo.empty()) return;
    }
    Setup s{};
    auto put = [&](int at, uint64_t v) { std::memcpy(s.b + at, &v, 8); };
    const uint16_t flags = H.full >= 0 ? 4 : 0;
    std::memcpy(s.b, &flags, 2);
    put(0x08, q(0));
    put(0x10, q(H.items));
    put(0x18, q(H.balancing));
    put(0x28, q(H.setup_r));
    put(0x30, q(H.inventory));
    put(0x38, q(H.slotsel));
    put(0x40, q(H.itemstate));
    put(0x48, q(H.owner));
    put(0x50, q(H.setup_w));
    put(0x58, q(H.empty));
    put(0xa8, q(H.full));
    std::lock_guard<std::mutex> one(g_tx_mx);  // one transaction buffer
    for (const Request& r : todo) {
        uint32_t done = 0;
        static std::atomic<int> traced{0};  // (17:50: the server stopped after the first take; which call was last) BEFORE it runs
        if (traced.fetch_add(1) < 6)
            EMF_LOG(kMod, "items: running %s %u x item %08x %s entity %u (slot %llx%s) in %s, thread %lu", r.take ? "take" : "put", r.count, r.item,
                    r.take ? "from" : "into", r.entity, static_cast<unsigned long long>(r.slot), r.exact ? ", exact" : "", H.prog.c_str(),
                    GetCurrentThreadId());
        // (2026-12-02 21:20) the game's PickupEvent for a put into a player (1313305 server 0x1401bba60, from the transaction's
        // commit: setup byte +0 bit 0 and the writer at +0xa0 send it for each stack added to an inventory of the entity at
        // +0xc8, "from" +0xcc; bit 1 = hideInUi): itemId, count, the slot it went to, as for a pickup
        Setup rs = s;
        const bool to_player = !r.take && r.entity >= 1 && r.entity <= 0x3FF && r.level == 0 && r.rarity < 0 && H.pickup >= 0 && q(H.pickup);
        if (to_player) {
            rs.b[0] |= 1;
            const uint64_t w = q(H.pickup);
            std::memcpy(rs.b + 0xa0, &w, 8);
            const uint32_t by = r.entity, from = 0;
            std::memcpy(rs.b + 0xc8, &by, 4);
            std::memcpy(rs.b + 0xcc, &from, 4);
        }
        if (run_one(r, rs, &done) != 0) {
            g_faulted = true;
            EMF_LOG(kMod, "items: the game's inventory transaction FAULTED (%s %u x item %08x, entity %u): FlameKit's put / take are off "
                          "until the game restarts", r.take ? "take" : "put", r.count, r.item, r.entity);
        }
        tx_note(r.take, r.count, done, r.item, r.entity, H.prog.c_str(), to_player);
        std::lock_guard<std::mutex> l(g_mx);
        g_done.push_back({r.world, r.token, done, to_player && done > 0});
        if (g_faulted.load()) break;
    }
}

}  // namespace

bool install() {
    static bool tried = false;
    if (tried) return g_ok;
    tried = true;
    if (fksw::off("core.items")) {
        fkstat::set("Item put / take", false, fkstat::kSwitchedOff);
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
        fkstat::set("Item put / take", false, fkstat::kNotFound);
        EMF_LOG(kMod, "items: FlameKit's own put / take OFF: a part of the game's inventory transaction was not found");
        return false;
    }
    const Image im = image();
    std::string why;
    // (2026-12-02 21:20, owner 21:14 "I didn't see the graphic display showing me I got them") item_state first: it sends
    // PickupEvent, so a put into a player's bag gets the game's own PickupEvent (the pickup on screen, FlameKit's Loot
    // line), as EMF's put did; the others (no PickupEvent) when it is not there
    // (21:56) more of the game's programs that send PickupEvent (one of them should have an entity every step: which
    // ones do is logged once a minute for the first minutes, "items: host programs:")
    for (const char* name : {"swap_equipment_set_actions", "actor_pay_usage_cost", "interaction_loot_refill", "item_state", "inventory_actions",
                              "loot_pickup_in_range", "immediate_loot_action", "loot_pickup_item"}) {
        if (g_nhosts >= static_cast<int>(sizeof g_hosts / sizeof g_hosts[0])) break;
        Host& H = g_hosts[g_nhosts];
        std::string w1;
        if (!choose(im, name, H, &w1)) {
            why += (why.empty() ? "" : "; ") + w1;
            continue;
        }
        if (!emf::api() || !emf::api()->hook_program ||
            !emf::api()->hook_program(name, nullptr, post, reinterpret_cast<void*>(static_cast<uintptr_t>(g_nhosts)))) {
            why += (why.empty() ? "" : "; ") + std::string(name) + ": not hooked";
            continue;
        }
        H.proven = std::strcmp(name, "swap_equipment_set_actions") == 0 || std::strcmp(name, "actor_pay_usage_cost") == 0 ||
                   std::strcmp(name, "interaction_loot_refill") == 0;
        EMF_LOG(kMod, "items: host program %s (view %u bytes; ItemRegistry +0x%x, Inventory +0x%x, InventorySetup +0x%x/+0x%x, InventoryFull %d, "
                      "PickupEvent %d)", name, H.view_size, H.items, H.inventory, H.setup_r, H.setup_w, H.full, H.pickup);
        ++g_nhosts;
    }
    if (!g_nhosts) {
        fkstat::set("Item put / take", false, "no host program");
        EMF_LOG(kMod, "items: FlameKit's own put / take OFF: no host program (%s)", why.c_str());
        return false;
    }
    for (sig::Id id : {sig::kInvTxCtor, sig::kInvTxInit, sig::kInvAdd, sig::kInvRemove, sig::kInvCommit, sig::kInvRollback, sig::kInvTxDtor,
                       sig::kInvLookup, sig::kInvSlotRemove, sig::kIterBegin, sig::kIterNext})
        sig::note_used(id, true);
    g_ok = true;
    fkstat::set("Item put / take", true, std::to_string(g_nhosts) + " host programs");
    EMF_LOG(kMod, "items: FlameKit's own put / take ON: the game's inventory transaction, run after %d host program(s)%s%s", g_nhosts,
            why.empty() ? "" : "; not: ", why.c_str());
    return true;
}

bool available() { return g_ok && !g_faulted.load(); }

bool queue(const Request& r) {
    if (!available() || r.count == 0 || r.count > 65535 || !r.item || (!r.entity && !(r.take && r.exact && r.slot))) return false;
    std::lock_guard<std::mutex> l(g_mx);
    if (g_queue.size() >= 256) return false;
    g_queue.push_back(r);
    g_queued_at.push_back(GetTickCount64());
    return true;
}

void drain(void* world, const std::function<void(void*, uint64_t, uint32_t, bool)>& fn) {
    {  // (21:56) which host programs run, and with a view (an entity), once a minute for the first 5 minutes
        static uint64_t first = 0, last = 0;
        static int said = 0;
        const uint64_t t = GetTickCount64();
        if (!first) first = last = t;
        if (said < 5 && t - last >= 60000) {
            last = t;
            ++said;
            std::string line;
            for (int i = 0; i < g_nhosts; ++i) {
                char b[160];
                std::snprintf(b, sizeof b, "%s%s %llu runs, %llu with an entity%s", i ? "; " : "", g_hosts[i].prog.c_str(),
                              (unsigned long long)g_hosts[i].runs.load(), (unsigned long long)g_hosts[i].views.load(),
                              g_hosts[i].pickup >= 0 ? " (PickupEvent)" : "");
                line += b;
            }
            EMF_LOG(kMod, "items: host programs: %s", line.c_str());
        }
    }
    std::vector<Done> now;
    {
        std::lock_guard<std::mutex> l(g_mx);
        const uint64_t t = GetTickCount64();
        while (!g_queue.empty() && t - g_queued_at.front() > 2000) {  // no host program ran with a view for 2 s
            g_done.push_back({g_queue.front().world, g_queue.front().token, 0, false});
            g_queue.pop_front();
            g_queued_at.pop_front();
            if (t - g_last_said.load() > 60000) {
                g_last_said = t;
                uint64_t runs = 0, views = 0;
                for (int i = 0; i < g_nhosts; ++i) { runs += g_hosts[i].runs.load(); views += g_hosts[i].views.load(); }
                EMF_LOG(kMod, "items: a request waited 2 s: answered 0 (the host programs ran %llu times, %llu with a view; said at most "
                              "once a minute)", (unsigned long long)runs, (unsigned long long)views);
            }
        }
        for (auto it = g_done.begin(); it != g_done.end();) {
            if (it->world == world) {
                now.push_back(*it);
                it = g_done.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (const Done& d : now) fn(d.world, d.token, d.done, d.shown);
}

}  // namespace fkitems
