// list_test.cpp: FlameKit's list test build (2026-12-03, owner 14:12 audit, 14:23 "I only want to put hooks where we
// need them", 14:32 "yes" to a test build for his own game only).
//
// The game has fixed-size lists that stop the game when they are full (two crashes so far: the 64-entry lists of the
// materials on hand, 2026-11-29, and of the materials last picked or made, 2026-12-03). To find EVERY list FlameKit's
// blocks can fill past its room, this build (FK_LIST_TEST 1 in list_test_config.h, never in a release):
//  - hooks every list grow function the audit proved (list_test_table.inc, 933 of them; tools/re/list_audit): when a
//    list would stop the game (full, no allocator, the caller did not allow a failure) the list is written down in
//    list_test.txt (next to the DLL: its room, how many it holds, the game's code that called, FlameKit's blocks found in
//    it) and it gets an allocator of this file's own, so the game goes on and the test can find the next one;
//  - hooks the game's message function (0x1408bb940 in 1313305): the other kinds of full list ("SmallDynamicArray is out
//    of elements", "Cannot increase slice capacity", ...) stop the game right after their message, so the message, its
//    numbers and the code that called are written down first.
// The release build has none of this (FK_LIST_TEST 0: fk_list_test_start does nothing).
#include "list_test_config.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

int fk_block_ids(uint32_t* ids, const char** names, int max);  // custom_blocks.cpp: FlameKit's blocks

#if FK_LIST_TEST
#include <array>
#include <atomic>
#include <mutex>
#include <set>
#include <unordered_set>
#include <utility>
#include "emf/emf.hpp"

namespace {

struct TestGrow {
    uint32_t rva;
    uint8_t kind;   // 0: room inside the list (64 entries inline...), 1: a buffer owned by other code
    uint16_t room;  // kind 0: the list's own room
    uint8_t head[16];
};
#include "list_test_table.inc"
constexpr int kTestCount = sizeof(kTestGrows) / sizeof(kTestGrows[0]);
constexpr int kMax = 1024;
static_assert(kTestCount <= kMax, "more grow functions than detours");

uint8_t* g_base = nullptr;
std::mutex g_mx;
HANDLE g_file = INVALID_HANDLE_VALUE;
std::set<std::string> g_seen;  // one report per list kind and calling code
uint32_t g_fk_ids[64];
const char* g_fk_names[64];
int g_fk_n = 0;

void write_line(const std::string& s) {
    if (g_file == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[32];
    snprintf(stamp, sizeof stamp, "%02u:%02u:%02u.%03u ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    std::string line = stamp + s + "\r\n";
    DWORD n = 0;
    WriteFile(g_file, line.data(), static_cast<DWORD>(line.size()), &n, nullptr);  // straight to the file: a crash right after keeps it
}

// The game's code that called (up to 12 places, as offsets in enshrouded.exe; other modules by name).
std::string stack_text(int skip, std::string* key) {
    void* frames[24] = {};
    const USHORT n = RtlCaptureStackBackTrace(static_cast<DWORD>(skip), 24, frames, nullptr);
    std::string s;
    int game = 0;
    const uint8_t* end = g_base + reinterpret_cast<IMAGE_NT_HEADERS64*>(g_base + reinterpret_cast<IMAGE_DOS_HEADER*>(g_base)->e_lfanew)->OptionalHeader.SizeOfImage;
    for (USHORT i = 0; i < n && game < 12; ++i) {
        const uint8_t* p = static_cast<const uint8_t*>(frames[i]);
        char b[48];
        if (p >= g_base && p < end) {
            snprintf(b, sizeof b, "%s0x%llx", s.empty() ? "" : " <- ", static_cast<unsigned long long>(0x140000000ull + (p - g_base)));
            if (key && game < 4) *key += b;
            ++game;
        } else {
            HMODULE m = nullptr;
            char name[MAX_PATH] = "?";
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCSTR>(p), &m) && m) {
                char full[MAX_PATH];
                if (GetModuleFileNameA(m, full, MAX_PATH)) {
                    const char* slash = strrchr(full, '\\');
                    snprintf(name, sizeof name, "%s+0x%llx", slash ? slash + 1 : full,
                             static_cast<unsigned long long>(p - reinterpret_cast<const uint8_t*>(m)));
                }
            }
            snprintf(b, sizeof b, "%s%s", s.empty() ? "" : " <- ", name);
        }
        s += b;
    }
    return s;
}

// FlameKit's blocks found among the first 16 KB of a list's entries (4-byte item ids); read safely (no C++ objects
// here: __try). `which` gets the index into g_fk_ids of each one found (at most 64).
int fk_ids_scan(const uint8_t* data, size_t bytes, int* which) {
    int found = 0;
    __try {
        for (size_t o = 0; o + 4 <= bytes; o += 4) {
            const uint32_t v = *reinterpret_cast<const uint32_t*>(data + o);
            for (int i = 0; i < g_fk_n; ++i)
                if (v == g_fk_ids[i] && found < 64) which[found++] = i;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return found;
}
int fk_ids_in(const uint8_t* data, size_t bytes, std::string* names) {
    int which[64];
    const int found = fk_ids_scan(data, bytes, which);
    for (int k = 0; k < found; ++k) (*names += " ") += g_fk_names[which[k]];
    return found;
}

// This build's own allocator for the lists it lets grow: it remembers its blocks, so a free of a buffer that belongs to
// other code (kind 1 lists free their old buffer when they move) is left alone.
std::mutex g_amx;
std::unordered_set<void*> g_mine;
void* t_alloc(void*, size_t size, size_t align, uint64_t, uint64_t) {
    void* p = _aligned_malloc(size ? size : 16, align < 16 ? 16 : align);
    std::lock_guard<std::mutex> l(g_amx);
    g_mine.insert(p);
    return p;
}
std::atomic<int> g_foreign{0};
void t_free(void*, void* p, uint64_t) {
    if (!p) return;
    {
        std::lock_guard<std::mutex> l(g_amx);
        if (g_mine.erase(p) == 0) {
            if (g_foreign.fetch_add(1) < 20) {
                std::lock_guard<std::mutex> l2(g_mx);
                write_line("  (a list let go of a buffer that is not this build's: left alone)");
            }
            return;
        }
    }
    _aligned_free(p);
}
void t_unused(void*) {}
const void* const kTVtable[] = {reinterpret_cast<const void*>(&t_unused), reinterpret_cast<const void*>(&t_alloc),
                                reinterpret_cast<const void*>(&t_free), reinterpret_cast<const void*>(&t_unused)};
struct TAlloc {
    const void* const* vtable;
} g_talloc{kTVtable};

using GrowFn = uint8_t (*)(uint8_t* list, uint64_t capacity, uint8_t flag);
GrowFn g_orig[kMax] = {};
std::atomic<int> g_reports{0};

void report(int i, uint8_t* list, uint64_t wanted) {
    const TestGrow& t = kTestGrows[i];
    const uint64_t count = *reinterpret_cast<uint64_t*>(list + 8), cap = *reinterpret_cast<uint64_t*>(list + 0x10);
    std::string key = std::to_string(i);
    const std::string stack = stack_text(3, &key);
    std::string names;
    const int fk = fk_ids_in(*reinterpret_cast<uint8_t**>(list), 16384, &names);
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_seen.insert(key).second) return;
    char b[512];
    snprintf(b, sizeof b, "FULL LIST: grow 0x%llx (%s, room %u), holds %llu of %llu, wanted %llu; FlameKit blocks in it: %d%s",
             0x140000000ull + t.rva, t.kind == 0 ? "room inside the list" : "a buffer of other code", t.room,
             static_cast<unsigned long long>(count), static_cast<unsigned long long>(cap), static_cast<unsigned long long>(wanted), fk,
             names.c_str());
    write_line(std::string(b) + "\r\n    called from " + stack);
    g_reports.fetch_add(1);
}

template <int I>
uint8_t grow_test(uint8_t* list, uint64_t capacity, uint8_t flag) {
    GrowFn orig = g_orig[I];
    if (flag == 0 && list && (*reinterpret_cast<uint64_t*>(list + 0x20) & ~uint64_t(1)) == 0) {
        if (orig(list, capacity, 1)) return 1;  // it fit: done (the same call with "a failure is allowed")
        report(I, list, capacity);              // it would have stopped the game
        *reinterpret_cast<uint64_t*>(list + 0x20) = reinterpret_cast<uint64_t>(&g_talloc) | 1;
        return orig(list, capacity, 0);
    }
    return orig(list, capacity, flag);
}
using GrowDetour = uint8_t (*)(uint8_t*, uint64_t, uint8_t);
template <int... I>
constexpr std::array<GrowDetour, sizeof...(I)> make_detours(std::integer_sequence<int, I...>) {
    return {&grow_test<I>...};
}
const auto kDetours = make_detours(std::make_integer_sequence<int, kMax>{});
char g_names[kMax][48];

// The game's message function (level, format, argument list {u32 type, u32, u64, value*} x n, n).
using MsgFn = uint64_t (*)(uint64_t level, const char* fmt, const uint8_t* args, uint64_t n);
MsgFn g_msg = nullptr;
const char* g_watch[8] = {};
int g_watch_n = 0;
// The message's numbers (at most 3), read safely (no C++ objects here: __try).
int msg_values(const uint8_t* args, uint64_t n, uint64_t* out) {
    int got = 0;
    __try {
        for (uint64_t a = 0; a < n && a < 3; ++a) out[got++] = **reinterpret_cast<const uint64_t* const*>(args + a * 0x18 + 0x10);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return got;
}
uint64_t msg_test(uint64_t level, const char* fmt, const uint8_t* args, uint64_t n) {
    for (int w = 0; w < g_watch_n; ++w) {
        if (fmt != g_watch[w]) continue;
        uint64_t v[3] = {};
        const int got = msg_values(args, n, v);
        std::string vals;
        for (int a = 0; a < got; ++a) vals += " " + std::to_string(static_cast<uint32_t>(v[a]));
        const std::string stack = stack_text(1, nullptr);
        std::lock_guard<std::mutex> l(g_mx);
        write_line(std::string("THE GAME STOPS ITSELF: \"") + fmt + "\"" + (vals.empty() ? "" : " (numbers:" + vals + ")") +
                   "\r\n    called from " + stack);
        g_reports.fetch_add(1);
        break;
    }
    return g_msg(level, fmt, args, n);
}

const char* find_text(const char* s) {
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(g_base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(g_base + dos->e_lfanew);
    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    const size_t len = strlen(s) + 1;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if (std::memcmp(sec->Name, ".rdata", 6) != 0) continue;
        const uint8_t* p = g_base + sec->VirtualAddress;
        const size_t size = sec->Misc.VirtualSize;
        for (size_t o = 0; o + len <= size; ++o)
            if (p[o] == static_cast<uint8_t>(s[0]) && std::memcmp(p + o, s, len) == 0) return reinterpret_cast<const char*>(p + o);
    }
    return nullptr;
}

}  // namespace

// Starts the test (the player's game only). The summary goes into FlameKit's log; the findings into list_test.txt.
int fk_list_test_start(std::string* summary) {
    g_base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    char path[MAX_PATH] = {};
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&fk_list_test_start), &self);
    GetModuleFileNameA(self, path, MAX_PATH);
    if (char* slash = strrchr(path, '\\')) strcpy_s(slash + 1, MAX_PATH - (slash + 1 - path), "list_test.txt");
    g_file = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    g_fk_n = fk_block_ids(g_fk_ids, g_fk_names, 64);
    int hooked = 0, differs = 0;
    for (int i = 0; i < kTestCount; ++i) {
        uint8_t* p = g_base + kTestGrows[i].rva;
        if (std::memcmp(p, kTestGrows[i].head, 16) != 0) {
            ++differs;
            continue;
        }
        snprintf(g_names[i], sizeof g_names[i], "flamekit: list test grow %d", i);
        if (emf::hook_address(g_names[i], p, reinterpret_cast<void*>(kDetours[i]), reinterpret_cast<void**>(&g_orig[i]))) ++hooked;
    }
    // the message function (1313305: 0x1408bb940), checked by its first bytes
    static const uint8_t kMsgHead[16] = {0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7c, 0x24, 0x18, 0x4c};
    const char* texts[] = {"No allocator set in BaseDynamicArray", "SmallDynamicArray is out of elements %,u",
                           "Cannot increase slice capacity %'u to %'u: no change function registered!", "StaticQueue is full %,u",
                           "SmallArray is too small", "Set is out of memory", "Map is out of memory"};
    for (const char* t : texts)
        if (const char* f = find_text(t)) g_watch[g_watch_n++] = f;
    uint8_t* msg = g_base + 0x8bb940;
    const bool msg_ok = std::memcmp(msg, kMsgHead, 16) == 0 &&
                        emf::hook_address("flamekit: list test messages", msg, reinterpret_cast<void*>(&msg_test), reinterpret_cast<void**>(&g_msg));
    char b[400];
    snprintf(b, sizeof b, "LIST TEST BUILD: %d of %d list grow functions hooked (%d differ from build 1313305), the game's message "
             "function %s (%d stop messages watched), %d FlameKit blocks to look for. Findings: list_test.txt next to the DLL",
             hooked, kTestCount, differs, msg_ok ? "hooked" : "NOT hooked", g_watch_n, g_fk_n);
    {
        std::lock_guard<std::mutex> l(g_mx);
        write_line("---- game start ----");
        write_line(b);
    }
    *summary = b;
    return hooked;
}
#else
int fk_list_test_start(std::string*) { return -1; }
#endif
