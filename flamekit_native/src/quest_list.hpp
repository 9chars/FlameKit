// quest_list.hpp (0.15.622-0.15.625): which map markers the game's map draws with its quest mark ("!").
//
// The game keeps tables of journal records in its UI data (the client world's "G38UiPlayData"), one record of kStride
// bytes each: the quests (188 on game build 1313305, from +0x24320 on 2026-12-05) and the item sets (294 from
// +0x6db48). A record starts kPre bytes before its "head" (a u64 8): +0x00 (head - kPre) a u32 that is not 0 for the
// item set the journal has active (2 for "Unique Equipment: Springlands"). From the head:
//   +0x18 + i * 0x50 (i < 8) the quest's steps: +0x00 three u32 naming the step (0: no step), +0x10 the marker the
//         step points at (FNV-1a 32 of the marker's MapMarker.markerId bytes, the place name's text number; 0: none),
//         +0x18 u32 and +0x1c u32: 1 / 1 = the step the quest is at now (2 / 2 or 2 / 1: done)
//   +0x2b0 a u64 the same in every record (a pointer of the game's)
//   +0x2e4 u32 the record's state: low byte 2 or 3 in the quest table, 5 in the item sets, 4 in a third table (26
//         records, no markers); it does not decide the "!"
// Worked out from a dump of the running game (build 1313305, 2026-12-05 11:36, owner's quests "A Nice Day For Fishing"
// -> Fishing Island, a Drak'Dal quest -> Suspicious Drak'Dal Ruin, Glennwood's End, Vukah Ceremony Hill, "Secret
// Brewery" -> Small Brewery, and in his map screenshot of 11:50 Carpentry Camp and an Ancient Obelisk (green: hinted,
// quest states 0x00010102 and 0x01010002): every one is a step at 1 / 1. The item set "!" of that screenshot (near
// Pike's Port, "Unique Equipment: Springlands") is the one hinted place of item set record 70 (first u32 2); its
// other places are unknown to him (visibility 0) and the other item sets (first u32 0) have no "!".
// So the "!": every step at 1 / 1 in any table, and every step of an item set record whose first u32 is not 0; drawn
// only where the game shows the marker at all (hinted or discovered: flamekit_native.cpp). Build 1287369 had the same
// record (the one at +0x34ee0 was read as the only list then).
//
// The tables are looked for, not read from a fixed place: every run of records kStride apart that all have the head,
// sane steps and the same +0x2b0 value, at least kMinRun long, where a step points at a marker the game really has (a
// 32-bit match with a client MapMarker entity's number is the proof; the empty id's number does not count). The game
// keeps more than one such table (2026-12-05: the quests, 188 at +0x24320; 294 records at +0x6db48 with the item sets,
// state low byte 5; 26 at +0x1e0f8 without markers): all are read.
// The game's map draws the "!" on a discovered marker only, in place of its own icon (flamekit_native.cpp draws it so).
// Pure code (no game, no Windows): tests/quest_list_test.cpp.
#pragma once
#include <cstdint>
#include <cstring>
#include <unordered_set>
#include <vector>

namespace quest_list {
constexpr uint64_t kItems = 0x18, kEach = 0x50, kMarker = 0x10, kNowA = 0x18, kNowB = 0x1c, kCount = 8;
constexpr uint64_t kTag = 0x2b0, kState = 0x2e4, kStride = 0x310;
constexpr uint64_t kPre = 0x20;  // the record's start before its head
constexpr size_t kMinRun = 8;
constexpr size_t kMaxRun = 4096;

// The FNV-1a 32 number of a marker id's bytes (the number the steps keep).
inline uint32_t marker_number(const uint8_t* bytes, size_t n) {
    uint32_t h = 0x811c9dc5u;
    for (size_t i = 0; i < n; ++i) h = (h ^ bytes[i]) * 0x01000193u;
    return h;
}
// The number of an empty marker id (16 zero bytes): many markers have it, so it proves nothing.
inline uint32_t empty_number() {
    const uint8_t zero[16] = {};
    return marker_number(zero, 16);
}

inline uint32_t u32_at(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
inline uint64_t u64_at(const uint8_t* p) { uint64_t v; std::memcpy(&v, p, 8); return v; }

// Whether the kStride bytes at `p` are a quest record with the shared value `tag`: the head, no marker without a
// step. `proven` is set when a step points at a marker in `known`.
inline bool record_ok(const uint8_t* p, uint64_t tag, const std::unordered_set<uint32_t>* known, bool* proven) {
    if (u64_at(p) != kCount || u64_at(p + kTag) != tag) return false;
    for (uint64_t i = 0; i < kCount; ++i) {
        const uint8_t* e = p + kItems + i * kEach;
        const uint32_t step = u32_at(e), marker = u32_at(e + kMarker);
        if (!step && marker) return false;
        if (known && proven && step && marker && known->count(marker)) *proven = true;
    }
    return true;
}

// How many records follow each other from `first` in `bytes` (all with the first one's tag).
inline size_t run_length(const uint8_t* bytes, size_t size, uint64_t first) {
    if (first + kStride > size) return 0;
    const uint64_t tag = u64_at(bytes + first + kTag);
    if (!tag) return 0;
    size_t n = 0;
    for (uint64_t at = first; at + kStride <= size && n < kMaxRun; at += kStride, ++n)
        if (!record_ok(bytes + at, tag, nullptr, nullptr)) break;
    return n;
}

struct Found {
    uint64_t first = 0;  // the first record's head
    size_t count = 0;    // records
};
// Every run of records in `bytes` at least kMinRun long and proven by `known` (the game keeps more than one table of
// these records: the quests, its item sets, ...), in the order they stand.
inline std::vector<Found> find(const uint8_t* bytes, size_t size, const std::unordered_set<uint32_t>& known) {
    std::vector<Found> runs;
    for (uint64_t off = kPre; off + kStride <= size; off += 8) {
        if (u64_at(bytes + off) != kCount) continue;
        const size_t n = run_length(bytes, size, off);
        if (n < kMinRun) continue;
        bool proven = false;
        const uint64_t tag = u64_at(bytes + off + kTag);
        for (size_t k = 0; k < n && !proven; ++k) record_ok(bytes + off + k * kStride, tag, &known, &proven);
        if (proven) runs.push_back(Found{off, n});
        off += (n - 1) * kStride;  // past this run (the loop adds the last 8)
    }
    return runs;
}

// The markers the game's map marks "!", from `count` records whose first head is at `p` (added to `out`; the kPre
// bytes before `p` must be readable): every step the record is at now (1 / 1), and every step of an active item set.
inline void marks(const uint8_t* p, size_t count, std::vector<uint32_t>& out) {
    for (size_t k = 0; k < count; ++k) {
        const uint8_t* r = p + k * kStride;
        const bool active_set = u32_at(r - kPre) != 0 && (u32_at(r + kState) & 0xff) == 5;
        for (uint64_t i = 0; i < kCount; ++i) {
            const uint8_t* e = r + kItems + i * kEach;
            const uint32_t step = u32_at(e), marker = u32_at(e + kMarker);
            if (step && marker && (active_set || (u32_at(e + kNowA) == 1 && u32_at(e + kNowB) == 1))) out.push_back(marker);
        }
    }
}

// Where marker numbers of `known` stand in `bytes` (4-byte steps): how many, the first 12 in `at` (the log, when the
// table is not found).
inline size_t numbers_at(const uint8_t* bytes, size_t size, const std::unordered_set<uint32_t>& known, std::vector<uint64_t>& at) {
    size_t count = 0;
    at.clear();
    for (uint64_t off = 0; off + 4 <= size; off += 4) {
        const uint32_t v = u32_at(bytes + off);
        if (v && known.count(v)) {
            ++count;
            if (at.size() < 12) at.push_back(off);
        }
    }
    return count;
}
}  // namespace quest_list
