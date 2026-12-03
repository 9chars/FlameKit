// fk_hook.cpp: see fk_hook.hpp.
#include "fk_hook.hpp"

#include <windows.h>
#include <tlhelp32.h>

#include <cstdio>
#include <cstring>
#include <mutex>

#include "fk_x64.hpp"

namespace fkhook {
namespace {

constexpr int kMaxHooks = 256;
constexpr int kRelay = 0;   // page offset: jmp [rip+0] -> detour (14 bytes)
constexpr int kTramp = 32;  // page offset: the moved instructions, then jmp [rip+0] -> the rest of the function

struct Rec {
    char name[96];
    uintptr_t target, detour, page;
    Plan plan;
};
Rec g_recs[kMaxHooks];
int g_count = 0;
Timing g_last{};
std::mutex g_mutex;

// jmp qword ptr [rip+0] followed by the 8-byte address: 14 bytes, reaches anywhere.
void write_abs_jmp(uint8_t* at, uintptr_t to) {
    at[0] = 0xFF;
    at[1] = 0x25;
    std::memset(at + 2, 0, 4);
    std::memcpy(at + 6, &to, 8);
}

bool fits32(int64_t v) { return v >= INT32_MIN && v <= INT32_MAX; }

// (2026-12-03, owner 08:19 "make sure the delay on server and client startups are not related to the game mod") Asked
// Windows about the memory 64 KB at a time (VirtualQuery per step) outward from the function: through the game's own
// image that is thousands of questions per hook, each one waiting while the game's loading threads allocate. Windows 10
// 1803+ (Server 2019+) finds free space inside an address range in one call: VirtualAlloc2 with
// MemExtendedParameterAddressRequirements (closest above first, then closest below). The step walk stays only for a
// Windows without VirtualAlloc2.
struct AddrReq { void* lowest; void* highest; SIZE_T alignment; };          // MEM_ADDRESS_REQUIREMENTS
struct ExtParam { DWORD64 type_and_reserved; union { DWORD64 u64; void* ptr; }; };  // MEM_EXTENDED_PARAMETER
using VirtualAlloc2Fn = void*(WINAPI*)(HANDLE, void*, SIZE_T, ULONG, ULONG, ExtParam*, ULONG);
VirtualAlloc2Fn virtual_alloc2() {
    static const VirtualAlloc2Fn f = [] {
        HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
        return kb ? reinterpret_cast<VirtualAlloc2Fn>(GetProcAddress(kb, "VirtualAlloc2")) : nullptr;
    }();
    return f;
}
uint8_t* system_page_in(uintptr_t lo, uintptr_t hi, uintptr_t gran, bool top_down) {
    VirtualAlloc2Fn va2 = virtual_alloc2();
    if (!va2) return nullptr;
    lo = (lo + gran - 1) & ~(gran - 1);
    hi &= ~(gran - 1);
    if (lo < gran) lo = gran;
    if (hi <= lo) return nullptr;
    AddrReq req{reinterpret_cast<void*>(lo), reinterpret_cast<void*>(hi - 1), 0};
    ExtParam p{};
    p.type_and_reserved = 1;  // MemExtendedParameterAddressRequirements
    p.ptr = &req;
    return static_cast<uint8_t*>(
        va2(GetCurrentProcess(), nullptr, 0x1000, MEM_RESERVE | MEM_COMMIT | (top_down ? MEM_TOP_DOWN : 0), PAGE_READWRITE, &p, 1));
}

// A 4 KB read-write page within +-2 GB of near.
uint8_t* page_near(uintptr_t near_addr) {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    const uintptr_t lo_lim = near_addr > 0x7FF00000ull ? near_addr - 0x7FF00000ull : reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    const uintptr_t hi_lim = near_addr + 0x7FF00000ull;
    if (uint8_t* p = system_page_in(near_addr, hi_lim, gran, false)) return p;
    if (uint8_t* p = system_page_in(lo_lim, near_addr, gran, true)) return p;
    const uintptr_t start = near_addr & ~(gran - 1);
    for (uintptr_t step = gran; step < 0x7FF00000ull; step += gran) {
        for (int dir = 0; dir < 2; ++dir) {
            const uintptr_t a = dir ? start + step : start - step;
            if (a < lo_lim || a > hi_lim || a < reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress)) continue;
            MEMORY_BASIC_INFORMATION mbi{};
            if (!VirtualQuery(reinterpret_cast<void*>(a), &mbi, sizeof mbi) || mbi.State != MEM_FREE) continue;
            if (void* p = VirtualAlloc(reinterpret_cast<void*>(a), 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))
                return static_cast<uint8_t*>(p);
        }
    }
    return nullptr;
}

// Every other thread of the process, paused while the function's first bytes change. Handles in a fixed array: no heap
// use while threads are paused (one of them might hold the heap lock).
struct Freeze {
    HANDLE h[1024];
    int n = 0;
    Freeze() {
        const DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap == INVALID_HANDLE_VALUE) return;
        THREADENTRY32 te{};
        te.dwSize = sizeof te;
        for (BOOL ok = Thread32First(snap, &te); ok && n < 1024; ok = Thread32Next(snap, &te)) {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
            HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, te.th32ThreadID);
            if (!t) continue;
            if (SuspendThread(t) == static_cast<DWORD>(-1)) {
                CloseHandle(t);
                continue;
            }
            h[n++] = t;
        }
        CloseHandle(snap);
    }
    // A paused thread whose next instruction is among the moved ones continues in the trampoline instead (same offsets:
    // the moved instructions keep their lengths).
    void move_threads(uintptr_t from, uintptr_t len, uintptr_t to) {
        for (int i = 0; i < n; ++i) {
            CONTEXT c{};
            c.ContextFlags = CONTEXT_CONTROL;
            if (!GetThreadContext(h[i], &c)) continue;
            if (c.Rip >= from && c.Rip < from + len) {
                c.Rip = to + (c.Rip - from);
                SetThreadContext(h[i], &c);
            }
        }
    }
    ~Freeze() {
        for (int i = 0; i < n; ++i) {
            ResumeThread(h[i]);
            CloseHandle(h[i]);
        }
    }
};

}  // namespace

bool install(const char* name, void* target, void* detour, void** original) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!target || !detour || !original || g_count >= kMaxHooks) return false;
    Plan pl;
    if (!plan(target, pl)) return false;
    const uintptr_t t = reinterpret_cast<uintptr_t>(target);
    g_last = Timing{};
    const ULONGLONG t0 = GetTickCount64();
    uint8_t* page = page_near(t);
    g_last.page_ms = static_cast<uint32_t>(GetTickCount64() - t0);
    if (!page) return false;
    // the relay to the detour
    write_abs_jmp(page + kRelay, reinterpret_cast<uintptr_t>(detour));
    // the trampoline: the moved instructions, relative parts fixed up for their new address
    uint8_t* tr = page + kTramp;
    int off = 0;
    while (off < pl.steal) {
        fkx64::Insn in;
        fkx64::decode(reinterpret_cast<const uint8_t*>(t + off), in);
        std::memcpy(tr + off, reinterpret_cast<const void*>(t + off), in.len);
        const int64_t shift = static_cast<int64_t>(t + off) - static_cast<int64_t>(reinterpret_cast<uintptr_t>(tr + off));
        for (int k = 0; k < 2; ++k) {
            const uint8_t at = k == 0 ? (in.rip_rel ? in.disp_off : 0) : (in.rel_size == 4 ? in.rel_off : 0);
            if (!at) continue;
            int32_t v;
            std::memcpy(&v, tr + off + at, 4);
            const int64_t nv = static_cast<int64_t>(v) + shift;
            if (!fits32(nv)) {
                VirtualFree(page, 0, MEM_RELEASE);
                return false;
            }
            const int32_t w = static_cast<int32_t>(nv);
            std::memcpy(tr + off + at, &w, 4);
        }
        off += in.len;
    }
    if (!pl.ends) write_abs_jmp(tr + pl.steal, t + pl.steal);
    DWORD old = 0;
    if (!VirtualProtect(page, 0x1000, PAGE_EXECUTE_READ, &old)) {
        VirtualFree(page, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), page, 0x1000);
    *original = tr;  // before the patch: the detour may run at once
    // the patch: jmp rel32 to the relay, the rest of the moved bytes int3
    uint8_t patch[16];
    patch[0] = 0xE9;
    const int32_t rel = static_cast<int32_t>(reinterpret_cast<intptr_t>(page + kRelay) - static_cast<intptr_t>(t + kPatchLen));
    std::memcpy(patch + 1, &rel, 4);
    std::memset(patch + kPatchLen, 0xCC, sizeof patch - kPatchLen);
    bool done = false;
    {
        const ULONGLONG f0 = GetTickCount64();
        Freeze fz;
        g_last.threads = fz.n;
        g_last.freeze_ms = static_cast<uint32_t>(GetTickCount64() - f0);
        if (VirtualProtect(target, pl.steal, PAGE_EXECUTE_READWRITE, &old)) {
            std::memcpy(target, patch, pl.steal);
            DWORD tmp = 0;
            VirtualProtect(target, pl.steal, old, &tmp);
            FlushInstructionCache(GetCurrentProcess(), target, pl.steal);
            fz.move_threads(t, pl.steal, reinterpret_cast<uintptr_t>(tr));
            done = true;
        }
    }
    if (!done) {
        *original = nullptr;
        VirtualFree(page, 0, MEM_RELEASE);
        return false;
    }
    Rec& r = g_recs[g_count++];
    std::snprintf(r.name, sizeof r.name, "%s", name ? name : "?");
    r.target = t;
    r.detour = reinterpret_cast<uintptr_t>(detour);
    r.page = reinterpret_cast<uintptr_t>(page);
    r.plan = pl;
    return true;
}

int count() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_count;
}

Timing last_timing() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_last;
}

std::string report() {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::string out;
    char line[256];
    for (int i = 0; i < g_count; ++i) {
        const Rec& r = g_recs[i];
        std::snprintf(line, sizeof line, "%-48s at %p: %u bytes (%u instructions)%s%s, page %p\n", r.name, reinterpret_cast<void*>(r.target),
                      r.plan.steal, r.plan.count, r.plan.relocates ? ", relocated" : "", r.plan.chained ? ", chained in front of another hook" : "",
                      reinterpret_cast<void*>(r.page));
        out += line;
    }
    return out;
}

}  // namespace fkhook
