// (0.15.622-0.15.625) src/quest_list.hpp: the game's quest table found by what it holds, and the markers its map marks "!".
// g++ -std=c++20 -I src tests/quest_list_test.cpp -o quest_list_test && ./quest_list_test tests/data/quest_table_1313305.bin
// (from flamekit_native). The data file: 552 KB of G38UiPlayData (+0x1e000..+0xa8000) from the owner's game (build 1313305, 2026-12-05
// 11:36, quest_dump_1) and the 507 marker numbers of his client's MapMarker entities: "QTBL" u32 offset, u32 size,
// u32 marker count, the bytes, the numbers.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <cstring>
#include <algorithm>
#include <unordered_set>
#include <vector>

#include "quest_list.hpp"

static int fails = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}
using namespace quest_list;

static void put32(uint8_t* p, uint32_t v) { std::memcpy(p, &v, 4); }
static void put64(uint8_t* p, uint64_t v) { std::memcpy(p, &v, 8); }
// a record at `at`: steps { step, marker, now a, now b }, the state, the shared tag
struct Step { uint32_t step, marker, a, b; };
static void record(std::vector<uint8_t>& m, uint64_t at, std::vector<Step> steps, uint32_t state, uint64_t tag = 0x7ff66959c090ull) {
    std::memset(m.data() + at, 0, kStride);
    put64(m.data() + at, 8);
    for (size_t i = 0; i < steps.size(); ++i) {
        uint8_t* e = m.data() + at + kItems + i * kEach;
        put32(e, steps[i].step);
        put32(e + kMarker, steps[i].marker);
        put32(e + kNowA, steps[i].a);
        put32(e + kNowB, steps[i].b);
    }
    put64(m.data() + at + kTag, tag);
    put32(m.data() + at + kState, state);
}

static bool has(const std::vector<uint32_t>& v, uint32_t x) { return std::find(v.begin(), v.end(), x) != v.end(); }

int main(int argc, char** argv) {
    // ---- made-up memory ----
    const uint32_t fishing = 0x1a387e7e, ruin = 0x7b99ca8b, vukah = 0xa08b4ed2, unknown = 0xdeadbeef;
    std::unordered_set<uint32_t> known = {fishing, ruin, vukah};
    check(empty_number() == 0x69691905u, "the empty id's number is 0x69691905 (seen on 288 markers)");
    std::vector<uint8_t> mem(0x10000 + 20 * kStride, 0);
    const uint64_t first = 0x8000;
    for (int k = 0; k < 12; ++k) record(mem, first + k * kStride, {{0x11u + k, 0, 2, 2}}, 0x00010102);
    record(mem, first + 3 * kStride, {{1, 0, 2, 2}, {2, 0, 2, 2}, {3, fishing, 1, 1}}, 0x01010003);      // "!" at Fishing Island
    record(mem, first + 4 * kStride, {{1, ruin, 2, 2}, {2, ruin, 1, 1}}, 0x01010003);                     // "!" at the ruin
    record(mem, first + 5 * kStride, {{1, vukah, 2, 2}, {2, vukah, 1, 1}}, 0x00000003);                   // "!" too (in progress)
    record(mem, first + 6 * kStride, {{1, unknown, 2, 2}}, 0x01010102);                                   // done: none
    record(mem, 0x1000, {{1, fishing, 1, 1}}, 0x01010003);  // a lone record elsewhere: not a table
    std::vector<Found> runs = find(mem.data(), mem.size(), known);
    check(runs.size() == 1 && runs[0].first == first && runs[0].count == 12, "the table: 12 records from its first, the lone one left out");
    std::vector<uint32_t> out;
    marks(mem.data() + runs[0].first, runs[0].count, out);
    check(out.size() == 3 && has(out, fishing) && has(out, ruin) && has(out, vukah),
          "marks: every step at 1 / 1 (whatever the quest's state), not the done steps");

    std::vector<uint8_t> broken = mem;
    put32(broken.data() + first + 7 * kStride + kItems + kEach * 2 + kMarker, fishing);  // a marker without a step
    check(run_length(broken.data(), broken.size(), first) == 7, "a broken record ends the run there");
    std::vector<uint8_t> other = mem;
    put64(other.data() + first + 9 * kStride + kTag, 0x1234);
    check(run_length(other.data(), other.size(), first) == 9, "another shared value ends the run there");

    std::unordered_set<uint32_t> none = {0x11111111};
    check(find(mem.data(), mem.size(), none).empty(), "no step points at a marker the game has: not found");
    check(find(mem.data(), first + 5 * kStride, known).empty(), "5 records (fewer than kMinRun): not a table");
    std::vector<uint8_t> two = mem;  // a second table (as the game's item sets): both found
    for (int k = 0; k < 9; ++k) record(two, 0x2000 + k * kStride, {{0x99u, k == 4 || k == 6 ? vukah : 0, 0, 0}}, 0x00010005);
    put32(two.data() + 0x2000 + 6 * kStride - kPre, 2);  // record 6: the active item set
    runs = find(two.data(), two.size(), known);
    check(runs.size() == 2 && runs[0].first == 0x2000 && runs[0].count == 9 && runs[1].first == first, "two tables: both, in order");
    out.clear();
    marks(two.data() + runs[0].first, runs[0].count, out);
    check(out.size() == 1 && out[0] == vukah, "item sets: the steps of the active set only (record 4 has the same place, inactive)");

    // ---- the owner's game (build 1313305) ----
    const char* path = argc > 1 ? argv[1] : "tests/data/quest_table_1313305.bin";
    std::ifstream in(path, std::ios::binary);
    const std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    check(file.size() > 16 && std::memcmp(file.data(), "QTBL", 4) == 0, "the data file of the owner's game is there");
    if (file.size() > 16) {
        uint32_t base, size, nk;
        std::memcpy(&base, file.data() + 4, 4);
        std::memcpy(&size, file.data() + 8, 4);
        std::memcpy(&nk, file.data() + 12, 4);
        const uint8_t* bytes = file.data() + 16;
        std::unordered_set<uint32_t> game;
        for (uint32_t i = 0; i < nk; ++i) {
            uint32_t v;
            std::memcpy(&v, bytes + size + i * 4, 4);
            if (v != empty_number()) game.insert(v);
        }
        runs = find(bytes, size, game);
        for (const Found& t : runs)
            std::printf("     (table at +0x%llx, %zu records)\n", static_cast<unsigned long long>(base + t.first), t.count);
        check(runs.size() == 2 && base + runs[0].first == 0x24320 && runs[0].count == 188 && base + runs[1].first == 0x6db48 &&
                  runs[1].count == 294,
              "found: the 188 quests from +0x24320 and the 294 item set records from +0x6db48 (the 26 without markers: not)");
        out.clear();
        for (const Found& t : runs) marks(bytes + t.first, t.count, out);
        check(has(out, 0x1a387e7e), "Fishing Island (\"A Nice Day For Fishing\") has the mark");
        check(has(out, 0x7b99ca8b), "Suspicious Drak'Dal Ruin has the mark");
        check(has(out, 0x951619d4), "Glennwood's End (owner 11:39: \"I see Glennwood's End\")");
        check(has(out, 0xa08b4ed2), "Vukah Ceremony Hill (owner 11:41: \"Vukan Ceremony Hill with an !\")");
        check(has(out, 0x1a008b56), "Small Brewery (owner 11:45: \"Secret Brewery also has a !\", the quest's name)");
        check(has(out, 0x9ad19d9c), "Carpentry Camp (11:50 screenshot: green \"!\"; quest state 0x00010102)");
        check(has(out, 0xb1c28eff), "the Ancient Obelisk at 3180 3419 (11:50 screenshot: green \"!\"; state 0x01010002)");
        check(has(out, 0x8a2922b9), "the hint near Pike's Port (11:50 screenshot; item set record 70, \"Unique Equipment: Springlands\")");
        check(!has(out, 0x2b8e7df1) && !has(out, 0x185b42cd) && !has(out, 0xc1bc1918),
              "not Flame Shrine, the Abandoned Hunter Camp or Alchemist Tower of other item sets (no \"!\" in the screenshot)");
        check(!has(out, 0x951619d4 + 1) && out.size() == 14,
              "14 in all: 9 quest steps at 1 / 1 and record 70's 5 places (the minimap draws the hinted or discovered ones)");
    }
    std::printf(fails == 0 ? "ALL PASSED (quest list)\n" : "%d FAILED\n", fails);
    return fails == 0 ? 0 : 1;
}
