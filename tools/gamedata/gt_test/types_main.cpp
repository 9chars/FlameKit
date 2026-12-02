// (2026-12-02) Prints types from the game's reflection data through game_types.cpp's API, with the exe mapped at its
// image base on Linux (as layout_main.cpp): types_dump <exe> <type> [<type> ...]
#include <sys/mman.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "gt_test_win.h"
#include "../../../flamekit_native/src/game_types.hpp"
const void* g_test_base = nullptr;
bool map_exe(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    std::vector<uint8_t> d;
    uint8_t b[1 << 16];
    size_t r;
    while ((r = fread(b, 1, sizeof b, f)) > 0) d.insert(d.end(), b, b + r);
    fclose(f);
    auto* dos = (IMAGE_DOS_HEADER*)d.data();
    auto* nt = (IMAGE_NT_HEADERS64*)(d.data() + dos->e_lfanew);
    uint64_t base = nt->OptionalHeader.ImageBase, size = nt->OptionalHeader.SizeOfImage;
    void* m = mmap((void*)base, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (m != (void*)base) return false;
    memcpy(m, d.data(), 0x1000);
    auto* sh = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        memcpy((uint8_t*)m + sh[i].VirtualAddress, d.data() + sh[i].PointerToRawData,
               std::min(sh[i].SizeOfRawData, sh[i].Misc.VirtualSize ? sh[i].Misc.VirtualSize : sh[i].SizeOfRawData));
    g_test_base = m;
    return true;
}
static const char* kk(uint8_t k) {
    static const char* n[] = {"?", "bool", "u8", "s8", "u16", "s16", "u32", "s32", "u64", "s64", "f32", "f64", "enum", "bits8", "bits16",
                              "bits32", "bits64", "typedef", "struct", "static_array", "ds_array", "ds_string", "ds_optional", "ds_variant",
                              "blob_array", "blob_string", "blob_optional", "blob_variant", "object_ref", "guid"};
    return k < 30 ? n[k] : "?";
}
static std::string nm(gt::Type t) { size_t n = 0; const char* s = gt::qname(t, &n); return s ? std::string(s, n) : "?"; }
static void dump(gt::Type t, int indent, int depth) {
    const uint32_t nf = gt::count_fields(t);
    for (uint32_t i = 0; i < nf; ++i) {
        const char* fname; size_t len; uint32_t off; gt::Type ft;
        if (!gt::field_at(t, i, &fname, &len, &off, &ft)) { printf("%*s(field %u unreadable)\n", indent, "", i); continue; }
        printf("%*s+%-4u %.*s: %s %s size %u", indent, "", off, (int)len, fname, kk(gt::kind(ft)), nm(ft).c_str(), gt::size(ft));
        if (gt::kind(ft) == gt::kTypedef || gt::kind(ft) == gt::kEnum || gt::kind(ft) == gt::kStaticArray || gt::kind(ft) == gt::kBlobArray)
            printf(" -> %s %s%s", kk(gt::kind(gt::inner(ft))), nm(gt::inner(ft)).c_str(),
                   gt::kind(ft) == gt::kStaticArray ? (" [" + std::to_string(gt::elements(ft)) + "]").c_str() : "");
        printf("\n");
        gt::Type r = gt::resolve(ft);
        if (gt::kind(r) == gt::kStaticArray) r = gt::resolve(gt::inner(r));
        if (gt::kind(r) == gt::kStruct && depth < 4) dump(r, indent + 4, depth + 1);
    }
}
int main(int argc, char** argv) {
    if (argc < 3 || !map_exe(argv[1])) { printf("usage / mapping failed\n"); return 1; }
    printf("registry groups: %s\n", gt::groups() ? "found" : "not found (inheritance)");
    printf("types: %u\n", gt::init() ? gt::count() : 0);
    for (int a = 2; a < argc; ++a) {
        const gt::Type t = gt::find(argv[a]);
        if (!t) { printf("\n%s: not found\n", argv[a]); continue; }
        printf("\n%s = %s: %s, size %u, hash %08x, component %d, event %d\n", argv[a], nm(t).c_str(), kk(gt::kind(t)), gt::size(t), gt::hash(t),
               gt::is_component(t), gt::is_event(t));
        if (gt::kind(t) == gt::kTypedef || gt::kind(t) == gt::kEnum) printf("  -> %s %s\n", kk(gt::kind(gt::inner(t))), nm(gt::inner(t)).c_str());
        dump(t, 2, 0);
    }
}
