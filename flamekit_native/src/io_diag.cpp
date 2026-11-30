// io_diag.cpp: TEMPORARY diagnostic (2026-11-30, owner 16:51: an Amethyst Geode block with a texture FlameKit makes).
// A texture that is not in the game's files must be handed to the game from memory (no game file changes on disk). To
// know where to do that: how the player's game reads textures from enshrouded_NNN.dat (I/O ring or plain reads, whole
// textures or one mip at a time, which game code asks). Logs the game's first reads of the .dat files and every read of
// the Ice Block's albedo texture (coldheights ice1 base albedo, enshrouded_033.dat at 0x11829000, 2048 px BC7, 12 mips:
// 5592432 bytes), each with the calling code. Nothing is changed. Remove once the texture loading is built.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

#include "emf/emf.hpp"
#include "fk_log.hpp"

namespace {

struct RingHandleRef { int kind; uint64_t value; };  // IORING_HANDLE_REF: Kind (0 raw handle, 1 registered), Handle/Index
struct RingBufferRef { int kind; uint64_t value; };  // IORING_BUFFER_REF: Kind (0 address, 1 registered), Address/{index, offset}
using BuildRead = HRESULT(WINAPI*)(void* ring, RingHandleRef file, RingBufferRef buffer, UINT32 bytes, UINT64 offset,
                                   UINT_PTR user, int flags);
using RegisterFiles = HRESULT(WINAPI*)(void* ring, UINT32 count, const HANDLE* handles, UINT_PTR user);
using ReadF = BOOL(WINAPI*)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
using ReadEx = BOOL(WINAPI*)(HANDLE, LPVOID, DWORD, LPOVERLAPPED, LPOVERLAPPED_COMPLETION_ROUTINE);

BuildRead g_build_read = nullptr;
RegisterFiles g_register_files = nullptr;
ReadF g_read = nullptr;
ReadEx g_read_ex = nullptr;

std::mutex g_mx;
std::unordered_map<uint64_t, int> g_dat_of;   // handle -> .dat number, -1 another file
std::unordered_map<uint64_t, HANDLE> g_registered;  // registered file index -> handle (BuildIoRingRegisterFileHandles)
std::atomic<int> g_logged{0}, g_ice_logged{0}, g_counts[3];

constexpr int kIceDat = 33;
constexpr uint64_t kIceAt = 0x11829000, kIceSize = 5592432;

int dat_number(HANDLE h) {
    {
        std::lock_guard<std::mutex> l(g_mx);
        auto it = g_dat_of.find(reinterpret_cast<uint64_t>(h));
        if (it != g_dat_of.end()) return it->second;
    }
    wchar_t path[1024];
    int n = -1;
    // only files on disk (GetFinalPathNameByHandle can wait on a pipe)
    const DWORD len = GetFileType(h) == FILE_TYPE_DISK ? GetFinalPathNameByHandleW(h, path, 1024, 0) : 0;
    if (len && len < 1024) {
        const wchar_t* f = wcsrchr(path, L'\\');
        f = f ? f + 1 : path;
        int d = 0;
        if (swscanf_s(f, L"enshrouded_%d.dat", &d) == 1 && wcsstr(f, L".dat") && !wcsstr(f, L".kfc")) n = d;
    }
    std::lock_guard<std::mutex> l(g_mx);
    g_dat_of[reinterpret_cast<uint64_t>(h)] = n;
    return n;
}

std::string stack_text() {
    void* frames[14] = {};
    const USHORT got = RtlCaptureStackBackTrace(2, 14, frames, nullptr);
    const uintptr_t exe = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    std::string s;
    for (USHORT i = 0; i < got; ++i) {
        char b[96];
        HMODULE m = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCWSTR>(frames[i]), &m);
        if (reinterpret_cast<uintptr_t>(m) == exe)
            snprintf(b, sizeof b, " 0x%llx", static_cast<unsigned long long>(0x140000000ull + (reinterpret_cast<uintptr_t>(frames[i]) - exe)));
        else {
            char name[MAX_PATH] = "?";
            if (m) GetModuleFileNameA(m, name, MAX_PATH);
            const char* f = strrchr(name, '\\');
            snprintf(b, sizeof b, " %s+0x%llx", f ? f + 1 : name,
                     static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(frames[i]) - reinterpret_cast<uintptr_t>(m)));
        }
        s += b;
    }
    return s;
}

void seen(const char* how, int dat, uint64_t offset, uint64_t bytes, uint64_t buffer) {
    const bool ice = dat == kIceDat && offset < kIceAt + kIceSize && offset + bytes > kIceAt;
    const bool first = g_logged.fetch_add(1) < 120;
    if (!first && !(ice && g_ice_logged.fetch_add(1) < 60)) return;
    FK_LOG(fklog::kInfo, "io diag: %s%s enshrouded_%03d.dat offset 0x%llx bytes %llu (to %p); called from%s", how,
           ice ? " ICE ALBEDO" : "", dat, static_cast<unsigned long long>(offset), static_cast<unsigned long long>(bytes),
           reinterpret_cast<void*>(buffer), stack_text().c_str());
}

HRESULT WINAPI build_read_detour(void* ring, RingHandleRef file, RingBufferRef buffer, UINT32 bytes, UINT64 offset, UINT_PTR user,
                                 int flags) {
    HANDLE h = nullptr;
    if (file.kind == 0) h = reinterpret_cast<HANDLE>(file.value);
    else {
        std::lock_guard<std::mutex> l(g_mx);
        auto it = g_registered.find(static_cast<uint32_t>(file.value));
        if (it != g_registered.end()) h = it->second;
    }
    const int dat = h ? dat_number(h) : -2;
    g_counts[0].fetch_add(1);
    if (dat >= 0) {
        char how[64];
        snprintf(how, sizeof how, "I/O ring read (buffer kind %d)", buffer.kind);
        seen(how, dat, offset, bytes, buffer.value);
    }
    return g_build_read(ring, file, buffer, bytes, offset, user, flags);
}

HRESULT WINAPI register_files_detour(void* ring, UINT32 count, const HANDLE* handles, UINT_PTR user) {
    {
        std::lock_guard<std::mutex> l(g_mx);
        for (UINT32 i = 0; i < count && handles; ++i) g_registered[i] = handles[i];
    }
    FK_LOG(fklog::kInfo, "io diag: the game registered %u file handles with its I/O ring", count);
    return g_register_files(ring, count, handles, user);
}

uint64_t offset_of(HANDLE h, LPOVERLAPPED o) {
    if (o) return (static_cast<uint64_t>(o->OffsetHigh) << 32) | o->Offset;
    LARGE_INTEGER z{}, cur{};
    SetFilePointerEx(h, z, &cur, FILE_CURRENT);
    return static_cast<uint64_t>(cur.QuadPart);
}

BOOL WINAPI read_detour(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, LPOVERLAPPED o) {
    const int dat = dat_number(h);
    if (dat >= 0) {
        g_counts[1].fetch_add(1);
        seen(o ? "ReadFile (overlapped)" : "ReadFile", dat, offset_of(h, o), n, reinterpret_cast<uint64_t>(buf));
    }
    return g_read(h, buf, n, got, o);
}

BOOL WINAPI read_ex_detour(HANDLE h, LPVOID buf, DWORD n, LPOVERLAPPED o, LPOVERLAPPED_COMPLETION_ROUTINE done) {
    const int dat = dat_number(h);
    if (dat >= 0) {
        g_counts[2].fetch_add(1);
        seen("ReadFileEx", dat, offset_of(h, o), n, reinterpret_cast<uint64_t>(buf));
    }
    return g_read_ex(h, buf, n, o, done);
}

template <class F>
bool hook(HMODULE m, const char* fn, void* detour, F* original) {
    void* at = m ? reinterpret_cast<void*>(GetProcAddress(m, fn)) : nullptr;
    const bool ok = at && emf::hook_address((std::string("flamekit: io diag ") + fn).c_str(), at, detour, reinterpret_cast<void**>(original));
    FK_LOG(ok ? fklog::kInfo : fklog::kWarn, "io diag: %s %s", fn, ok ? "watched" : at ? "NOT hooked" : "not in this Windows");
    return ok;
}

}  // namespace

// Called once from the player's game's load (not on a dedicated server).
void fk_io_diag_load() {
    HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
    hook(kb, "BuildIoRingReadFile", reinterpret_cast<void*>(&build_read_detour), &g_build_read);
    hook(kb, "BuildIoRingRegisterFileHandles", reinterpret_cast<void*>(&register_files_detour), &g_register_files);
    hook(kb, "ReadFile", reinterpret_cast<void*>(&read_detour), &g_read);
    hook(kb, "ReadFileEx", reinterpret_cast<void*>(&read_ex_detour), &g_read_ex);
    std::thread([] {
        for (int i = 0; i < 20; ++i) {
            Sleep(30000);
            FK_LOG(fklog::kInfo, "io diag: reads so far: I/O ring %d (all files), ReadFile %d (.dat), ReadFileEx %d (.dat)",
                   g_counts[0].load(), g_counts[1].load(), g_counts[2].load());
        }
    }).detach();
}
