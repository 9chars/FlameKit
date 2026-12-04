// (2026-12-04) Checks the fields core_orders.cpp finds by name: orders_test <exe>. Build: g++ -std=c++20 -O2 -DGT_TEST -I. -I<src> -o orders_test orders_main.cpp <src>/game_types.cpp
#include <sys/mman.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>
#include "gt_test_win.h"
#include "../../../flamekit_native/src/game_types.hpp"
const void* g_test_base = nullptr;
bool map_exe(const char* path) {
    FILE* f = fopen(path, "rb"); if (!f) return false;
    std::vector<uint8_t> d; uint8_t b[1 << 16]; size_t r;
    while ((r = fread(b, 1, sizeof b, f)) > 0) d.insert(d.end(), b, b + r);
    fclose(f);
    auto* dos = (IMAGE_DOS_HEADER*)d.data(); auto* nt = (IMAGE_NT_HEADERS64*)(d.data() + dos->e_lfanew);
    uint64_t base = nt->OptionalHeader.ImageBase, size = nt->OptionalHeader.SizeOfImage;
    void* m = mmap((void*)base, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (m != (void*)base) return false;
    memcpy(m, d.data(), 0x1000);
    auto* sh = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        memcpy((uint8_t*)m + sh[i].VirtualAddress, d.data() + sh[i].PointerToRawData, std::min(sh[i].SizeOfRawData, sh[i].Misc.VirtualSize ? sh[i].Misc.VirtualSize : sh[i].SizeOfRawData));
    g_test_base = m; return true;
}
int main(int, char** argv) {
    if (!map_exe(argv[1]) || !gt::init()) { puts("map/init failed"); return 1; }
    auto h = [](const char* q){ gt::Type t = gt::find(q); return t ? gt::hash(t) : 0u; };
    printf("hashes aggro %08x sel %08x state %08x ct %08x boss %08x bossbar %08x tame %08x\n", h("keen::ecs::DynamicAggro"), h("keen::ecs::SelectedTargets"),
        h("keen::ecs::DynamicEnemy01BehaviorState"), h("keen::ecs::CurrentTransform"), h("keen::ecs::Boss"), h("keen::ecs::BossHealthBar"), h("keen::ecs::IsTame"));
    printf("sel.targets %d ti size %u target %d root %d\n", gt::field("keen::ecs::SelectedTargets","targets"), gt::size(gt::find("keen::ecs::TargetInfo")),
        gt::field("keen::ecs::TargetInfo","targetEntityId"), gt::field("keen::ecs::TargetInfo","targetRootEntityId"));
    printf("ag.targets %d switch %d at size %u entity %d state %d aggro %d bs.state %d\n", gt::field("keen::ecs::DynamicAggro","targets"),
        gt::field("keen::ecs::DynamicAggro","allowTargetSwitches"), gt::size(gt::find("keen::ecs::AggroTarget")), gt::field("keen::ecs::AggroTarget","entityId"),
        gt::field("keen::ecs::AggroTarget","state"), gt::field("keen::ecs::AggroTarget","aggro"), gt::field("keen::ecs::DynamicEnemy01BehaviorState","state"));
    gt::Type ag = gt::find("keen::ecs::DynamicAggro"); uint32_t off = 0; gt::Type ft = 0;
    if (gt::member(ag, "targets", 7, &off, &ft)) printf("ag count %u\n", gt::elements(gt::resolve(ft)));
    gt::Type st = gt::find("keen::ecs::SelectedTargets");
    if (gt::member(st, "targets", 7, &off, &ft)) printf("sel count %u\n", gt::elements(gt::resolve(ft)));
    return 0;
}
