// ground_cache.hpp (0.15.630): the windowed minimap's ground, kept from one picture to the next.
//
// Owner 2026-12-05 13:34 "anyway to make the map scroll smoother with the click and drag? ... at full screen it feels low
// FPS": at full screen draw_dial took ~75 ms a picture (2 million height samples, colours and contour lines, every
// picture). The ground of a north-up map only shifts as the middle moves, so it is kept for the world's pixel cells
// around the view (kMargin more on each side) and only the cells newly in view are worked out (a strip as the map pans
// or the player walks); all of it again only when the key (scale, detail) changes.
//
// Cell (i, j) is the world square [i, i+1) x [j, j+1) of pixels; height(i, j) is the height at its middle, and its
// colour comes from its own height and those of the next cells to the right and below (colour(h, h_right, h_below)),
// as draw_dial's pixels did. Pure code: tests/ground_cache_test.cpp checks that a cache moved about gives exactly what
// working all of it out gives.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

struct GroundCache {
    static constexpr int kMargin = 96;
    std::vector<uint32_t> px;              // the colours, cw x ch cells
    int ci0 = 0, cj0 = 0, cw = 0, ch = 0;  // the first cell it holds and how many
    float key_a = 0, key_b = 0;            // what the colours depend on besides the cell (scale, contour step)
    bool key_c = false, valid = false;     // (detail)
    uint64_t built = 0, strips = 0;        // how often all of it, how often only the new cells (the timing log)
    std::vector<float> heights;

    // The colours of cells [i0, i0 + w) x [j0, j0 + h) into dst (a row every ds cells).
    template <class Height, class Colour>
    void work_out(Height& height, Colour& colour, int i0, int j0, int w, int h, uint32_t* dst, int ds) {
        if (w <= 0 || h <= 0) return;
        const size_t row = static_cast<size_t>(w) + 1;
        heights.resize(row * (static_cast<size_t>(h) + 1));
        for (int y = 0; y <= h; ++y)
            for (int x = 0; x <= w; ++x) heights[static_cast<size_t>(y) * row + x] = height(i0 + x, j0 + y);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t at = static_cast<size_t>(y) * row + x;
                dst[static_cast<size_t>(y) * ds + x] = colour(heights[at], heights[at + 1], heights[at + row]);
            }
    }

    // Makes sure cells [i0, i0 + w) x [j0, j0 + h) are held for this key, working out only what is new. Then cell (i, j)
    // is px[(j - cj0) * cw + (i - ci0)].
    template <class Height, class Colour>
    void cover(Height&& height, Colour&& colour, int i0, int j0, int w, int h, float a, float b, bool c) {
        const bool same = valid && a == key_a && b == key_b && c == key_c;
        if (same && i0 >= ci0 && j0 >= cj0 && i0 + w <= ci0 + cw && j0 + h <= cj0 + ch) return;  // all there
        const int ni0 = i0 - kMargin, nj0 = j0 - kMargin, nw = w + 2 * kMargin, nh = h + 2 * kMargin;
        std::vector<uint32_t> next(static_cast<size_t>(nw) * nh);
        // the cells the old and the new share are copied (none when the key changed), in the new cells' numbers
        int ox0 = 0, oy0 = 0, ox1 = 0, oy1 = 0;
        if (same) {
            ox0 = std::max(ni0, ci0) - ni0;
            oy0 = std::max(nj0, cj0) - nj0;
            ox1 = std::min(ni0 + nw, ci0 + cw) - ni0;
            oy1 = std::min(nj0 + nh, cj0 + ch) - nj0;
            if (ox1 <= ox0 || oy1 <= oy0) ox0 = oy0 = ox1 = oy1 = 0;
            for (int y = oy0; y < oy1; ++y)
                std::memcpy(&next[static_cast<size_t>(y) * nw + ox0], &px[static_cast<size_t>(nj0 + y - cj0) * cw + (ni0 + ox0 - ci0)],
                            static_cast<size_t>(ox1 - ox0) * 4);
        }
        key_a = a;
        key_b = b;
        key_c = c;
        if (ox1 <= ox0) {  // nothing shared: all of it
            work_out(height, colour, ni0, nj0, nw, nh, next.data(), nw);
            ++built;
        } else {  // the bands above and below the shared cells, then the strips beside them
            work_out(height, colour, ni0, nj0, nw, oy0, next.data(), nw);
            work_out(height, colour, ni0, nj0 + oy1, nw, nh - oy1, &next[static_cast<size_t>(oy1) * nw], nw);
            work_out(height, colour, ni0, nj0 + oy0, ox0, oy1 - oy0, &next[static_cast<size_t>(oy0) * nw], nw);
            work_out(height, colour, ni0 + ox1, nj0 + oy0, nw - ox1, oy1 - oy0, &next[static_cast<size_t>(oy0) * nw + ox1], nw);
            ++strips;
        }
        px.swap(next);
        ci0 = ni0;
        cj0 = nj0;
        cw = nw;
        ch = nh;
        valid = true;
    }

    // Cell (i, j)'s colour (it must be held).
    uint32_t at(int i, int j) const { return px[static_cast<size_t>(j - cj0) * cw + (i - ci0)]; }
};
