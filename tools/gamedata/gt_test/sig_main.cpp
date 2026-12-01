// Runs fk_sig.cpp's scanner (with its Windows parts stubbed) against an exe mapped at its image base and prints the report.
#include <sys/mman.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include "gt_test_win.h"
#include "../../../flamekit_native/src/fk_sig.hpp"
const void* g_test_base = nullptr;
int main(int argc, char** argv) {
    FILE* f = fopen(argv[1], "rb"); std::vector<uint8_t> d; uint8_t b[1 << 16]; size_t r;
    while ((r = fread(b, 1, sizeof b, f)) > 0) d.insert(d.end(), b, b + r); fclose(f);
    auto* dos = (IMAGE_DOS_HEADER*)d.data(); auto* nt = (IMAGE_NT_HEADERS64*)(d.data() + dos->e_lfanew);
    uint64_t base = nt->OptionalHeader.ImageBase, size = nt->OptionalHeader.SizeOfImage;
    void* m = mmap((void*)base, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (m != (void*)base) { printf("mmap failed\n"); return 1; }
    memcpy(m, d.data(), 0x1000);
    auto* sh = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        memcpy((uint8_t*)m + sh[i].VirtualAddress, d.data() + sh[i].PointerToRawData, std::min(sh[i].SizeOfRawData, sh[i].Misc.VirtualSize ? sh[i].Misc.VirtualSize : sh[i].SizeOfRawData));
    g_test_base = m;
    sig::set_server(argc > 2);
    printf("%s", sig::report().c_str());
    for (int i = 0; i < sig::kCount; ++i) printf("ADDR %d 0x%llx\n", i, (unsigned long long)sig::addr((sig::Id)i));
}
