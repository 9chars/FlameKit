// (0.15.630) src/ground_cache.hpp: the windowed minimap's ground kept between pictures gives exactly what working all of it
// out gives, however the view moves (small pans, big jumps, a resize, a new scale), and only the new cells are worked out.
// g++ -std=c++20 -I src tests/ground_cache_test.cpp -o ground_cache_test && ./ground_cache_test   (from flamekit_native)
#include <cmath>
#include <cstdio>
#include <random>

#include "ground_cache.hpp"

static int fails = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}

int main() {
    float scale = 1.0f;  // the key: a different scale gives other heights
    long samples = 0;
    auto height = [&](int i, int j) {
        ++samples;
        return std::sin(static_cast<float>(i) * 0.013f * scale) * 300.0f + std::cos(static_cast<float>(j) * 0.021f * scale) * 200.0f +
               static_cast<float>((i * 7 + j * 13) % 17);
    };
    auto colour = [](float h, float hr, float hb) {
        const uint32_t band = static_cast<uint32_t>(std::floor((h + 1000.0f) / 40.0f));
        const bool line = std::floor((hr + 1000.0f) / 40.0f) != band || std::floor((hb + 1000.0f) / 40.0f) != band;
        return 0xFF000000u | (band << 8) | (line ? 1u : 0u) | (static_cast<uint32_t>(h + 1000.0f) << 16);
    };
    // the view's cells straight from the functions
    auto same_as_fresh = [&](const GroundCache& g, int i0, int j0, int w, int h) {
        for (int j = j0; j < j0 + h; ++j)
            for (int i = i0; i < i0 + w; ++i) {
                const uint32_t want = colour(height(i, j), height(i + 1, j), height(i, j + 1));
                if (g.at(i, j) != want) {
                    std::printf("     cell %d,%d: %08x, wanted %08x\n", i, j, g.at(i, j), want);
                    return false;
                }
            }
        return true;
    };

    GroundCache g;
    const int w = 320, h = 180;
    int i0 = 1000, j0 = 2000;
    g.cover(height, colour, i0, j0, w, h, 1.0f, 40.0f, true);
    check(g.built == 1 && g.cw == w + 2 * GroundCache::kMargin && g.ch == h + 2 * GroundCache::kMargin, "the first picture: all of it, with the margin");
    check(same_as_fresh(g, i0, j0, w, h), "the first picture is exact");

    long before = samples;
    g.cover(height, colour, i0 + 40, j0 - 30, w, h, 1.0f, 40.0f, true);  // within the margin
    check(samples == before && g.built == 1 && g.strips == 0, "a pan within the margin: nothing worked out");
    samples = 0;
    g.cover(height, colour, i0 + 40, j0 - 30, w, h, 1.0f, 40.0f, true);
    (void)samples;

    // many pans of every size and direction, each checked
    std::mt19937 rnd(7);
    bool all_exact = true;
    long strip_samples = 0, strip_moves = 0;
    for (int k = 0; k < 300; ++k) {
        const int step = k % 10 == 9 ? 400 : 60;  // now and then a jump past everything held
        i0 += static_cast<int>(rnd() % (2 * step + 1)) - step;
        j0 += static_cast<int>(rnd() % (2 * step + 1)) - step;
        const uint64_t strips = g.strips;
        samples = 0;
        g.cover(height, colour, i0, j0, w, h, 1.0f, 40.0f, true);
        if (g.strips > strips) {
            strip_samples += samples;
            ++strip_moves;
        }
        if (!same_as_fresh(g, i0, j0, w, h)) {
            all_exact = false;
            break;
        }
    }
    check(all_exact, "300 pans (moves up to 60 cells, and jumps of 400): every picture exact");
    // a drag as the pointer moves it: a few cells a picture, one way
    const long full = static_cast<long>(w + 2 * GroundCache::kMargin + 1) * (h + 2 * GroundCache::kMargin + 1);
    strip_samples = strip_moves = 0;
    long drag_samples = 0;
    for (int k = 0; k < 200; ++k) {
        i0 += 4;
        j0 -= 1;
        const uint64_t strips = g.strips;
        samples = 0;
        g.cover(height, colour, i0, j0, w, h, 1.0f, 40.0f, true);
        drag_samples += samples;
        if (g.strips > strips) {
            strip_samples += samples;
            ++strip_moves;
        }
    }
    check(same_as_fresh(g, i0, j0, w, h), "after a drag of 800 cells: exact");
    check(strip_moves > 0 && strip_samples / strip_moves < full / 3 && drag_samples / 200 < full / 50,
          "a drag works out a strip now and then (not all of it), next to nothing a picture on average");
    std::printf("     (drag: %ld strip updates of %ld heights on average, %ld a picture on average; all of it: %ld)\n", strip_moves,
                strip_moves ? strip_samples / strip_moves : 0, drag_samples / 200, full);

    // a resize (the window made bigger): the cells already held are kept
    const uint64_t built = g.built;
    g.cover(height, colour, i0 - 50, j0 - 20, w + 300, h + 200, 1.0f, 40.0f, true);
    check(g.built == built && same_as_fresh(g, i0 - 50, j0 - 20, w + 300, h + 200), "a bigger window: exact, from what was held plus strips");

    // a new scale (zoom): all of it again
    scale = 2.0f;
    g.cover(height, colour, i0, j0, w, h, 2.0f, 40.0f, true);
    check(g.built == built + 1 && same_as_fresh(g, i0, j0, w, h), "a new scale: all of it again, exact");
    // another detail: all of it again
    g.cover(height, colour, i0, j0, w, h, 2.0f, 40.0f, false);
    check(g.built == built + 2, "another detail: all of it again");

    std::printf(fails == 0 ? "ALL PASSED (ground cache)\n" : "%d FAILED\n", fails);
    return fails == 0 ? 0 : 1;
}
