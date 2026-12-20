#pragma once
// 4:3 RGB565 downscaler for panels smaller than the 480x480 UI (GUITION JC3636W518C: 360x360).
//
// LVGL renders the virtual frame; every flushed area is first rounded out to whole 4x4 blocks
// (alignArea, used as the LVGL rounder), so each 4x4 virtual block maps to exactly 3x3 physical
// pixels and no filter ever reads a pixel outside the flushed buffer. The result of a frame is
// therefore the same however LVGL splits it into dirty areas.
//
// Pure C++: no Arduino, ESP-IDF or LVGL types, so the native tests and the simulator use the same code.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gm_scale43 {

enum class Filter : uint8_t {
    Nearest = 0,  // keeps 3 of every 4 rows/columns: cheapest, drops thin lines
    Bilinear = 1, // pixel-centre bilinear, weights 5:1 / 3:3 / 1:5 (sixths)
    Box = 2,      // area average, weights 3:1 / 2:2 / 1:3 (quarters): every virtual pixel contributes
};

constexpr int BLOCK_IN = 4;
constexpr int BLOCK_OUT = 3;

constexpr int physicalExtent(int virtualExtent) { return virtualExtent / BLOCK_IN * BLOCK_OUT; }

// Physical coordinate of a block-aligned virtual edge.
constexpr int toPhysical(int alignedVirtual) { return alignedVirtual / BLOCK_IN * BLOCK_OUT; }

// Touch: the virtual pixel whose centre lies under the centre of physical pixel p,
// floor((2p + 1) * V / (2P)). Maps 0 -> 0 and P-1 -> V-1; out-of-range input is clamped.
constexpr int toVirtual(int p, int physical, int virtualExtent) {
    if (physical <= 0 || virtualExtent <= 0)
        return 0;
    if (p < 0)
        p = 0;
    if (p > physical - 1)
        p = physical - 1;
    return static_cast<int>((static_cast<int64_t>(2 * p + 1) * virtualExtent) / (2 * static_cast<int64_t>(physical)));
}

// Rounds an inclusive virtual area outward to whole blocks inside [0, width) x [0, height).
// width and height must be multiples of BLOCK_IN. Returns false for an area outside the frame.
inline bool alignArea(int &x1, int &y1, int &x2, int &y2, int width, int height) {
    if (x1 < 0)
        x1 = 0;
    if (y1 < 0)
        y1 = 0;
    if (x2 > width - 1)
        x2 = width - 1;
    if (y2 > height - 1)
        y2 = height - 1;
    if (x1 > x2 || y1 > y2)
        return false;
    x1 &= ~(BLOCK_IN - 1);
    y1 &= ~(BLOCK_IN - 1);
    x2 |= BLOCK_IN - 1;
    y2 |= BLOCK_IN - 1;
    return true;
}

namespace detail {

// The per-pixel helpers must inline: the ESP32-S3 build (-Os framework defaults) otherwise calls them per pixel,
// which measured 30 % slower on the device.
#define GM_SCALE43_INLINE inline __attribute__((always_inline))

// RGB565 spread so that R, G and B each get headroom for a weighted sum of 16:
// B in bits 0..4 (+6 spare), R in 11..15 (+5 spare), G moved to 21..26 (+5 spare).
constexpr uint32_t SPREAD_MASK = 0x07E0F81Fu;
GM_SCALE43_INLINE uint32_t spread(uint16_t c) { return (c | (static_cast<uint32_t>(c) << 16)) & SPREAD_MASK; }
// Divides a spread sum of total weight 16 with rounding and packs it back to RGB565.
GM_SCALE43_INLINE uint16_t pack16(uint32_t sum) {
    const uint32_t v = ((sum + 0x01004008u) >> 4) & SPREAD_MASK;
    return static_cast<uint16_t>(v | (v >> 16));
}

template <bool Swap> GM_SCALE43_INLINE uint16_t order(uint16_t c) {
    if constexpr (Swap)
        return static_cast<uint16_t>((c >> 8) | (c << 8));
    else
        return c;
}

// Two pixels at a time; the source is 4-pixel aligned, memcpy compiles to one 32-bit load.
GM_SCALE43_INLINE void load4(const uint16_t *p, uint16_t out[4]) {
    uint32_t lo, hi;
    std::memcpy(&lo, p, 4);
    std::memcpy(&hi, p + 2, 4);
    out[0] = static_cast<uint16_t>(lo);
    out[1] = static_cast<uint16_t>(lo >> 16);
    out[2] = static_cast<uint16_t>(hi);
    out[3] = static_cast<uint16_t>(hi >> 16);
}

struct Rgb {
    int r, g, b;
};
GM_SCALE43_INLINE Rgb unpack(uint16_t c) { return {c >> 11, (c >> 5) & 0x3F, c & 0x1F}; }

template <bool Swap>
inline void nearestBlockRow(const uint16_t *src, size_t srcStride, int blocks, uint16_t *dst, size_t dstStride) {
    for (int row = 0; row < BLOCK_OUT; ++row) {
        const uint16_t *s = src + row * srcStride;
        uint16_t *d = dst + row * dstStride;
        for (int b = 0; b < blocks; ++b, s += BLOCK_IN, d += BLOCK_OUT) {
            uint16_t px[4];
            load4(s, px);
            d[0] = order<Swap>(px[0]);
            d[1] = order<Swap>(px[1]);
            d[2] = order<Swap>(px[2]);
        }
    }
}

template <bool Swap> inline void boxBlockRow(const uint16_t *src, size_t srcStride, int blocks, uint16_t *dst, size_t dstStride) {
    uint16_t *d0 = dst, *d1 = dst + dstStride, *d2 = dst + 2 * dstStride;
    for (int b = 0; b < blocks; ++b, src += BLOCK_IN) {
        uint32_t h[4][3];
        for (int r = 0; r < 4; ++r) {
            uint16_t px[4];
            load4(src + r * srcStride, px);
            const uint32_t a = spread(px[0]), bb = spread(px[1]), c = spread(px[2]), dd = spread(px[3]);
            h[r][0] = 3 * a + bb;
            h[r][1] = 2 * (bb + c);
            h[r][2] = c + 3 * dd;
        }
        for (int col = 0; col < 3; ++col) {
            *d0++ = order<Swap>(pack16(3 * h[0][col] + h[1][col]));
            *d1++ = order<Swap>(pack16(2 * (h[1][col] + h[2][col])));
            *d2++ = order<Swap>(pack16(h[2][col] + 3 * h[3][col]));
        }
    }
}

// Same result as boxBlockRow in register-friendly orders; Cols is the one in use (see BoxKernel below).
// Rows: one output row at a time from its two source rows (vertical weights wa:wb), few live values.
template <bool Swap, uint32_t WA, uint32_t WB>
inline void boxOutputRow(const uint16_t *ra, const uint16_t *rb, int blocks, uint16_t *d) {
    for (int b = 0; b < blocks; ++b, ra += BLOCK_IN, rb += BLOCK_IN, d += BLOCK_OUT) {
        const uint32_t v0 = WA * spread(ra[0]) + WB * spread(rb[0]);
        const uint32_t v1 = WA * spread(ra[1]) + WB * spread(rb[1]);
        const uint32_t v2 = WA * spread(ra[2]) + WB * spread(rb[2]);
        const uint32_t v3 = WA * spread(ra[3]) + WB * spread(rb[3]);
        d[0] = order<Swap>(pack16(3 * v0 + v1));
        d[1] = order<Swap>(pack16(2 * (v1 + v2)));
        d[2] = order<Swap>(pack16(v2 + 3 * v3));
    }
}

template <bool Swap>
inline void boxBlockRowRows(const uint16_t *src, size_t srcStride, int blocks, uint16_t *dst, size_t dstStride) {
    boxOutputRow<Swap, 3, 1>(src, src + srcStride, blocks, dst);
    boxOutputRow<Swap, 2, 2>(src + srcStride, src + 2 * srcStride, blocks, dst + dstStride);
    boxOutputRow<Swap, 1, 3>(src + 2 * srcStride, src + 3 * srcStride, blocks, dst + 2 * dstStride);
}

// Columns: each source column folded vertically once, the horizontal sum streamed column by column.
template <bool Swap>
inline void boxBlockRowCols(const uint16_t *src, size_t srcStride, int blocks, uint16_t *dst, size_t dstStride) {
    const uint16_t *s1 = src + srcStride, *s2 = src + 2 * srcStride, *s3 = src + 3 * srcStride;
    uint16_t *d0 = dst, *d1 = dst + dstStride, *d2 = dst + 2 * dstStride;
    for (int b = 0; b < blocks; ++b) {
        uint32_t p0 = spread(*src++), p1 = spread(*s1++), p2 = spread(*s2++), p3 = spread(*s3++);
        uint32_t a0 = 3 * p0 + p1, a1 = 2 * (p1 + p2), a2 = p2 + 3 * p3; // column 0, per output row
        p0 = spread(*src++), p1 = spread(*s1++), p2 = spread(*s2++), p3 = spread(*s3++);
        uint32_t c0 = 3 * p0 + p1, c1 = 2 * (p1 + p2), c2 = p2 + 3 * p3; // column 1
        *d0++ = order<Swap>(pack16(3 * a0 + c0));
        *d1++ = order<Swap>(pack16(3 * a1 + c1));
        *d2++ = order<Swap>(pack16(3 * a2 + c2));
        p0 = spread(*src++), p1 = spread(*s1++), p2 = spread(*s2++), p3 = spread(*s3++);
        a0 = 3 * p0 + p1, a1 = 2 * (p1 + p2), a2 = p2 + 3 * p3; // column 2
        *d0++ = order<Swap>(pack16(2 * (c0 + a0)));
        *d1++ = order<Swap>(pack16(2 * (c1 + a1)));
        *d2++ = order<Swap>(pack16(2 * (c2 + a2)));
        p0 = spread(*src++), p1 = spread(*s1++), p2 = spread(*s2++), p3 = spread(*s3++);
        c0 = 3 * p0 + p1, c1 = 2 * (p1 + p2), c2 = p2 + 3 * p3; // column 3
        *d0++ = order<Swap>(pack16(a0 + 3 * c0));
        *d1++ = order<Swap>(pack16(a1 + 3 * c1));
        *d2++ = order<Swap>(pack16(a2 + 3 * c2));
    }
}

template <bool Swap>
inline void bilinearBlockRow(const uint16_t *src, size_t srcStride, int blocks, uint16_t *dst, size_t dstStride) {
    static constexpr int W[3][2] = {{5, 1}, {3, 3}, {1, 5}}; // sixths, applied to pixels (0,1), (1,2), (2,3)
    for (int b = 0; b < blocks; ++b, src += BLOCK_IN) {
        Rgb px[4][4];
        for (int r = 0; r < 4; ++r) {
            uint16_t raw[4];
            load4(src + r * srcStride, raw);
            for (int c = 0; c < 4; ++c)
                px[r][c] = unpack(raw[c]);
        }
        for (int oy = 0; oy < 3; ++oy) {
            uint16_t *d = dst + oy * dstStride + b * BLOCK_OUT;
            for (int ox = 0; ox < 3; ++ox) {
                int r = 18, g = 18, bl = 18; // rounding of the division by 36
                for (int j = 0; j < 2; ++j) {
                    for (int i = 0; i < 2; ++i) {
                        const int w = W[oy][j] * W[ox][i];
                        const Rgb &p = px[oy + j][ox + i];
                        r += w * p.r;
                        g += w * p.g;
                        bl += w * p.b;
                    }
                }
                d[ox] = order<Swap>(static_cast<uint16_t>(((r / 36) << 11) | ((g / 36) << 5) | (bl / 36)));
            }
        }
    }
}

} // namespace detail

// Scales blockRows x (srcWidth / 4) whole blocks.
//  src:   first pixel of a block-aligned virtual area, srcStride pixels per row (>= srcWidth)
//  dst:   physical output, dstStride pixels per row (>= srcWidth / 4 * 3), blockRows * 3 rows
//  Swap:  write big-endian RGB565 (QSPI/SPI panels) instead of the native little-endian order
template <Filter F, bool Swap>
void scaleBlocks(const uint16_t *src, size_t srcStride, int srcWidth, int blockRows, uint16_t *dst, size_t dstStride) {
    const int blocks = srcWidth / BLOCK_IN;
    for (int br = 0; br < blockRows; ++br) {
        const uint16_t *s = src + static_cast<size_t>(br) * BLOCK_IN * srcStride;
        uint16_t *d = dst + static_cast<size_t>(br) * BLOCK_OUT * dstStride;
        if constexpr (F == Filter::Nearest)
            detail::nearestBlockRow<Swap>(s, srcStride, blocks, d, dstStride);
        else if constexpr (F == Filter::Bilinear)
            detail::bilinearBlockRow<Swap>(s, srcStride, blocks, d, dstStride);
        else // column order: fastest on the ESP32-S3 (GUITION_DISPLAY_BENCH), same bits as the others
            detail::boxBlockRowCols<Swap>(s, srcStride, blocks, d, dstStride);
    }
}

// Box kernel orders, all with the same output (test_display_scale43); scaleBlocks<Filter::Box> uses Cols.
// Full 480x480 frame on the ESP32-S3 at 240 MHz, measured December 2026 from PSRAM / internal RAM:
// Blocks 29.0 / 24.0 ms, Rows 21.5 / 16.1 ms, Cols 21.2 / 14.5 ms (nearest 11.3 / 7.6 ms, bilinear 88 / 83 ms).
enum class BoxKernel : uint8_t { Blocks, Rows, Cols };
template <BoxKernel K, bool Swap>
void scaleBoxWith(const uint16_t *src, size_t srcStride, int srcWidth, int blockRows, uint16_t *dst, size_t dstStride) {
    const int blocks = srcWidth / BLOCK_IN;
    for (int br = 0; br < blockRows; ++br) {
        const uint16_t *s = src + static_cast<size_t>(br) * BLOCK_IN * srcStride;
        uint16_t *d = dst + static_cast<size_t>(br) * BLOCK_OUT * dstStride;
        if constexpr (K == BoxKernel::Rows)
            detail::boxBlockRowRows<Swap>(s, srcStride, blocks, d, dstStride);
        else if constexpr (K == BoxKernel::Cols)
            detail::boxBlockRowCols<Swap>(s, srcStride, blocks, d, dstStride);
        else
            detail::boxBlockRow<Swap>(s, srcStride, blocks, d, dstStride);
    }
}

// Runtime dispatch for the simulator, the tests and the benchmark; firmware picks a template at build time.
inline void scaleBlocks(Filter filter, bool swap, const uint16_t *src, size_t srcStride, int srcWidth, int blockRows,
                        uint16_t *dst, size_t dstStride) {
    switch (filter) {
    case Filter::Nearest:
        swap ? scaleBlocks<Filter::Nearest, true>(src, srcStride, srcWidth, blockRows, dst, dstStride)
             : scaleBlocks<Filter::Nearest, false>(src, srcStride, srcWidth, blockRows, dst, dstStride);
        break;
    case Filter::Bilinear:
        swap ? scaleBlocks<Filter::Bilinear, true>(src, srcStride, srcWidth, blockRows, dst, dstStride)
             : scaleBlocks<Filter::Bilinear, false>(src, srcStride, srcWidth, blockRows, dst, dstStride);
        break;
    case Filter::Box:
    default:
        swap ? scaleBlocks<Filter::Box, true>(src, srcStride, srcWidth, blockRows, dst, dstStride)
             : scaleBlocks<Filter::Box, false>(src, srcStride, srcWidth, blockRows, dst, dstStride);
        break;
    }
}

constexpr const char *filterName(Filter f) {
    return f == Filter::Nearest ? "nearest" : f == Filter::Bilinear ? "bilinear" : "box";
}

} // namespace gm_scale43
