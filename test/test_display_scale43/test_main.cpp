// 480x480 -> 360x360 scaling (Scale43.h): partial updates, edges, byte order and buffer bounds;
// touch mapping (TouchTransform.h): corners, rounding, rotation and mirroring.
#include <display/drivers/common/Scale43.h>
#include <display/drivers/common/TouchSample.h>
#include <display/drivers/common/TouchTransform.h>
#include <unity.h>

#include <algorithm>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

using gm_scale43::Filter;

namespace {
constexpr int V = 480;
constexpr int P = 360;
constexpr Filter FILTERS[] = {Filter::Nearest, Filter::Bilinear, Filter::Box};
constexpr uint16_t CANARY = 0xA5C3;

std::vector<uint16_t> randomFrame(uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<uint16_t> f(V * V);
    for (auto &p : f)
        p = static_cast<uint16_t>(rng());
    return f;
}

// What the driver does with one LVGL flush: align, copy the area into a tight buffer (LVGL's
// partial-mode layout), scale it in strips of stripBlocks block rows, write into the physical frame.
void flushArea(const std::vector<uint16_t> &frame, int x1, int y1, int x2, int y2, Filter f, std::vector<uint16_t> &panel,
               int stripBlocks = 4) {
    TEST_ASSERT_TRUE(gm_scale43::alignArea(x1, y1, x2, y2, V, V));
    const int w = x2 - x1 + 1, h = y2 - y1 + 1;
    std::vector<uint16_t> area(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y)
        std::copy_n(&frame[(y1 + y) * V + x1], w, &area[static_cast<size_t>(y) * w]);
    const int pw = w / 4 * 3, px = gm_scale43::toPhysical(x1), py = gm_scale43::toPhysical(y1);
    const int blockRows = h / 4;
    std::vector<uint16_t> strip(static_cast<size_t>(stripBlocks) * 3 * pw + 2, CANARY); // canary after the strip
    for (int br = 0; br < blockRows; br += stripBlocks) {
        const int n = std::min(stripBlocks, blockRows - br);
        std::fill(strip.begin(), strip.end(), CANARY);
        gm_scale43::scaleBlocks(f, false, &area[static_cast<size_t>(br) * 4 * w], w, w, n, strip.data(), pw);
        TEST_ASSERT_EQUAL_HEX16(CANARY, strip[static_cast<size_t>(n) * 3 * pw]);
        for (int r = 0; r < n * 3; ++r)
            std::copy_n(&strip[static_cast<size_t>(r) * pw], pw, &panel[(py + br * 3 + r) * P + px]);
    }
}

std::vector<uint16_t> scaleFull(const std::vector<uint16_t> &frame, Filter f) {
    std::vector<uint16_t> panel(P * P, CANARY);
    gm_scale43::scaleBlocks(f, false, frame.data(), V, V, V / 4, panel.data(), P);
    return panel;
}
} // namespace

void touch_edges_and_rounding() {
    TEST_ASSERT_EQUAL(0, gm_scale43::toVirtual(0, P, V));
    TEST_ASSERT_EQUAL(479, gm_scale43::toVirtual(359, P, V));
    TEST_ASSERT_EQUAL(0, gm_scale43::toVirtual(-5, P, V));
    TEST_ASSERT_EQUAL(479, gm_scale43::toVirtual(360, P, V));
    TEST_ASSERT_EQUAL(479, gm_scale43::toVirtual(10000, P, V));
    TEST_ASSERT_EQUAL(240, gm_scale43::toVirtual(180, P, V));
    int previous = -1;
    for (int p = 0; p < P; ++p) {
        const int v = gm_scale43::toVirtual(p, P, V);
        // Centre of physical pixel p in virtual units: (p + 0.5) * 4 / 3; v is the pixel containing it.
        const double centre = (p + 0.5) * V / P;
        TEST_ASSERT_TRUE(v <= centre && centre < v + 1);
        TEST_ASSERT_TRUE(v > previous); // strictly increasing: every physical pixel reaches its own virtual one
        previous = v;
        // The touched virtual pixel lies in the 4x4 block that produced this physical pixel.
        TEST_ASSERT_EQUAL(p / 3, v / 4);
    }
}

void align_area_rounds_outward_and_clips() {
    int x1 = 5, y1 = 6, x2 = 9, y2 = 6;
    TEST_ASSERT_TRUE(gm_scale43::alignArea(x1, y1, x2, y2, V, V));
    TEST_ASSERT_EQUAL(4, x1);
    TEST_ASSERT_EQUAL(4, y1);
    TEST_ASSERT_EQUAL(11, x2);
    TEST_ASSERT_EQUAL(7, y2);
    x1 = -10, y1 = -3, x2 = 900, y2 = 479;
    TEST_ASSERT_TRUE(gm_scale43::alignArea(x1, y1, x2, y2, V, V));
    TEST_ASSERT_EQUAL(0, x1);
    TEST_ASSERT_EQUAL(0, y1);
    TEST_ASSERT_EQUAL(479, x2);
    TEST_ASSERT_EQUAL(479, y2);
    x1 = 478, y1 = 478, x2 = 478, y2 = 478; // single last pixel
    TEST_ASSERT_TRUE(gm_scale43::alignArea(x1, y1, x2, y2, V, V));
    TEST_ASSERT_EQUAL(476, x1);
    TEST_ASSERT_EQUAL(479, x2);
    x1 = 480, y1 = 0, x2 = 500, y2 = 3; // entirely outside
    TEST_ASSERT_FALSE(gm_scale43::alignArea(x1, y1, x2, y2, V, V));
    x1 = 10, y1 = 0, x2 = 9, y2 = 3; // empty
    TEST_ASSERT_FALSE(gm_scale43::alignArea(x1, y1, x2, y2, V, V));
    TEST_ASSERT_EQUAL(0, gm_scale43::toPhysical(0));
    TEST_ASSERT_EQUAL(3, gm_scale43::toPhysical(4));
    TEST_ASSERT_EQUAL(360, gm_scale43::toPhysical(480));
    TEST_ASSERT_EQUAL(360, gm_scale43::physicalExtent(480));
}

// Any set of dirty areas, odd sizes and strip heights included, gives exactly the full-frame result.
void partial_updates_match_full_frame() {
    const auto frame = randomFrame(1);
    std::mt19937 rng(7);
    for (Filter f : FILTERS) {
        const auto full = scaleFull(frame, f);
        std::vector<uint16_t> panel(P * P, CANARY);
        // Tile the frame with random odd-sized areas until every block is covered.
        std::vector<bool> covered((V / 4) * (V / 4));
        size_t left = covered.size();
        while (left) {
            const int x1 = rng() % V, y1 = rng() % V;
            const int x2 = std::min(V - 1, x1 + static_cast<int>(rng() % 37)); // widths 1..37, odd and even
            const int y2 = std::min(V - 1, y1 + static_cast<int>(rng() % 23));
            flushArea(frame, x1, y1, x2, y2, f, panel, 1 + rng() % 5);
            for (int by = y1 / 4; by <= y2 / 4; ++by)
                for (int bx = x1 / 4; bx <= x2 / 4; ++bx)
                    if (!covered[by * (V / 4) + bx]) {
                        covered[by * (V / 4) + bx] = true;
                        --left;
                    }
        }
        TEST_ASSERT_EQUAL_HEX16_ARRAY(full.data(), panel.data(), P * P);
    }
}

// Edge strips: the first/last row and column, and single pixels in the corners.
void edge_areas_match_full_frame() {
    const auto frame = randomFrame(2);
    const int areas[][4] = {{0, 0, 479, 0}, {0, 479, 479, 479},   {0, 0, 0, 479},   {479, 0, 479, 479},
                            {0, 0, 0, 0},   {479, 479, 479, 479}, {479, 0, 479, 0}, {0, 479, 0, 479}};
    for (Filter f : FILTERS) {
        const auto full = scaleFull(frame, f);
        for (const auto &a : areas) {
            std::vector<uint16_t> panel = full;
            int x1 = a[0], y1 = a[1], x2 = a[2], y2 = a[3];
            gm_scale43::alignArea(x1, y1, x2, y2, V, V);
            // Blank the physical rectangle this area covers, then repaint it from the area alone.
            for (int y = gm_scale43::toPhysical(y1); y < gm_scale43::toPhysical(y2 + 1); ++y)
                for (int x = gm_scale43::toPhysical(x1); x < gm_scale43::toPhysical(x2 + 1); ++x)
                    panel[y * P + x] = CANARY;
            flushArea(frame, a[0], a[1], a[2], a[3], f, panel);
            TEST_ASSERT_EQUAL_HEX16_ARRAY(full.data(), panel.data(), P * P);
        }
    }
}

// Output depends only on the area: pixels around it (in a larger frame) are never read,
// and nothing is written past the destination rows.
void reads_and_writes_stay_in_bounds() {
    constexpr int W = 12, H = 8, STRIDE = 20, PW = W / 4 * 3, DSTRIDE = PW + 3;
    for (Filter f : FILTERS) {
        std::vector<uint16_t> a(STRIDE * (H + 2), 0), b(STRIDE * (H + 2), 0xFFFF);
        std::mt19937 rng(3);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                a[(y + 1) * STRIDE + 4 + x] = b[(y + 1) * STRIDE + 4 + x] = static_cast<uint16_t>(rng());
        std::vector<uint16_t> outA(DSTRIDE * (H / 4 * 3) + 8, CANARY), outB = outA;
        gm_scale43::scaleBlocks(f, false, &a[STRIDE + 4], STRIDE, W, H / 4, outA.data(), DSTRIDE);
        gm_scale43::scaleBlocks(f, false, &b[STRIDE + 4], STRIDE, W, H / 4, outB.data(), DSTRIDE);
        TEST_ASSERT_EQUAL_HEX16_ARRAY(outA.data(), outB.data(), outA.size());
        for (int r = 0; r < H / 4 * 3; ++r)
            for (int x = PW; x < DSTRIDE; ++x)
                TEST_ASSERT_EQUAL_HEX16(CANARY, outA[r * DSTRIDE + x]); // stride padding untouched
        for (size_t i = DSTRIDE * (H / 4 * 3); i < outA.size(); ++i)
            TEST_ASSERT_EQUAL_HEX16(CANARY, outA[i]);
    }
}

void swapped_output_is_big_endian() {
    const auto frame = randomFrame(4);
    for (Filter f : FILTERS) {
        std::vector<uint16_t> native(P * 3), swapped(P * 3);
        gm_scale43::scaleBlocks(f, false, frame.data(), V, V, 1, native.data(), P);
        gm_scale43::scaleBlocks(f, true, frame.data(), V, V, 1, swapped.data(), P);
        for (size_t i = 0; i < native.size(); ++i) {
            const uint8_t *bytes = reinterpret_cast<const uint8_t *>(&swapped[i]);
            TEST_ASSERT_EQUAL_HEX8(native[i] >> 8, bytes[0]); // MSB first on the wire
            TEST_ASSERT_EQUAL_HEX8(native[i] & 0xFF, bytes[1]);
        }
    }
}

// Flat colours stay exact (no channel bleed or overflow), including all-white and pure channels.
void flat_colours_are_exact() {
    const uint16_t colours[] = {0x0000, 0xFFFF, 0xF800, 0x07E0, 0x001F, 0x8410, 0x7BEF, 0x0821};
    for (uint16_t c : colours) {
        std::vector<uint16_t> src(16 * 8, c), dst(12 * 6);
        for (Filter f : FILTERS) {
            gm_scale43::scaleBlocks(f, false, src.data(), 16, 16, 2, dst.data(), 12);
            for (uint16_t d : dst)
                TEST_ASSERT_EQUAL_HEX16(c, d);
        }
    }
}

// Exact weights on one block, per channel.
void block_weights() {
    // Columns 0..3 of every row: blue 31, 0, 0, 0 -> box: 3/4*31 = 23.25 -> 23, 0, 0; nearest: 31, 0, 0.
    uint16_t src[16] = {};
    for (int r = 0; r < 4; ++r)
        src[r * 4] = 0x001F;
    uint16_t out[9];
    gm_scale43::scaleBlocks<Filter::Box, false>(src, 4, 4, 1, out, 3);
    for (int r = 0; r < 3; ++r) {
        TEST_ASSERT_EQUAL_HEX16(23, out[r * 3]);
        TEST_ASSERT_EQUAL_HEX16(0, out[r * 3 + 1]);
        TEST_ASSERT_EQUAL_HEX16(0, out[r * 3 + 2]);
    }
    gm_scale43::scaleBlocks<Filter::Bilinear, false>(src, 4, 4, 1, out, 3);
    TEST_ASSERT_EQUAL_HEX16(26, out[0]); // 5/6 * 31 = 25.8
    TEST_ASSERT_EQUAL_HEX16(0, out[1]);
    gm_scale43::scaleBlocks<Filter::Nearest, false>(src, 4, 4, 1, out, 3);
    TEST_ASSERT_EQUAL_HEX16(31, out[0]);
    // Green 63 in the single pixel (1,1): box gives (1/4 h) * (1/4 v)... pixel (0,0) gets 1/16 -> 3.94 -> 4.
    uint16_t g[16] = {};
    g[5] = 0x07E0;
    gm_scale43::scaleBlocks<Filter::Box, false>(g, 4, 4, 1, out, 3);
    TEST_ASSERT_EQUAL_HEX16(4 << 5, out[0]);
    TEST_ASSERT_EQUAL_HEX16(8 << 5, out[1]);  // 1/4 * 2/4 = 2/16 * 63 = 7.9 -> 8
    TEST_ASSERT_EQUAL_HEX16(16 << 5, out[4]); // 2/4 * 2/4 = 4/16 * 63 = 15.75 -> 16
    TEST_ASSERT_EQUAL_HEX16(0, out[2]);
    TEST_ASSERT_EQUAL_HEX16(0, out[8]);
}

// A one-pixel line survives the box filter at every phase; nearest loses one phase in four.
void thin_lines() {
    for (int phase = 0; phase < 4; ++phase) {
        std::vector<uint16_t> src(16 * 16, 0x0000), box(12 * 12), nearest(12 * 12);
        for (int x = 0; x < 16; ++x)
            src[(4 + phase) * 16 + x] = 0xFFFF;
        gm_scale43::scaleBlocks<Filter::Box, false>(src.data(), 16, 16, 4, box.data(), 12);
        gm_scale43::scaleBlocks<Filter::Nearest, false>(src.data(), 16, 16, 4, nearest.data(), 12);
        const auto lit = [](const std::vector<uint16_t> &img) {
            int brightest = 0;
            for (uint16_t c : img)
                brightest = std::max(brightest, c >> 11);
            return brightest;
        };
        TEST_ASSERT_TRUE(lit(box) >= 15); // at least half intensity
        TEST_ASSERT_EQUAL(phase == 3 ? 0 : 31, lit(nearest));
    }
}

// Panel corners land on the UI corners for every rotation, each step clamps, and the transform is a bijection on
// corners (no rotation sends two corners to one).
void touch_transform_corners_and_rotation() {
    using gm_display::TouchTransform;
    const auto map = [](int x, int y, TouchTransform t) {
        int16_t mx = static_cast<int16_t>(x), my = static_cast<int16_t>(y);
        gm_display::mapTouch(mx, my, P, P, V, V, t);
        return std::make_pair(static_cast<int>(mx), static_cast<int>(my));
    };
    TouchTransform t;
    TEST_ASSERT_TRUE(map(0, 0, t) == std::make_pair(0, 0));
    TEST_ASSERT_TRUE(map(359, 359, t) == std::make_pair(479, 479));
    TEST_ASSERT_TRUE(map(-3, 400, t) == std::make_pair(0, 479)); // out of range clamps
    TEST_ASSERT_TRUE(map(180, 90, t) == std::make_pair(240, 120));
    // Rotation 1 (UI turned 90 degrees clockwise): the UI's top-left is the panel's top-right.
    t.rotation = 1;
    TEST_ASSERT_TRUE(map(359, 0, t) == std::make_pair(0, 0));
    TEST_ASSERT_TRUE(map(359, 359, t) == std::make_pair(479, 0));
    TEST_ASSERT_TRUE(map(0, 0, t) == std::make_pair(0, 479));
    t.rotation = 2;
    TEST_ASSERT_TRUE(map(359, 359, t) == std::make_pair(0, 0));
    TEST_ASSERT_TRUE(map(0, 0, t) == std::make_pair(479, 479));
    t.rotation = 3;
    TEST_ASSERT_TRUE(map(0, 359, t) == std::make_pair(0, 0));
    TEST_ASSERT_TRUE(map(359, 359, t) == std::make_pair(0, 479));
    // Rotation 1 equals the factory demo's touch setup for it (swapXY + mirrorX in ESP32_Display_Panel, which
    // mirrors first: x = max - x, then swaps), i.e. (x, y) -> (y, max - x).
    TouchTransform r1;
    r1.rotation = 1;
    for (int y = 0; y < P; y += 7)
        for (int x = 0; x < P; x += 11)
            TEST_ASSERT_TRUE(map(x, y, r1) == map(y, P - 1 - x, TouchTransform{}));
    // Mirroring alone flips one axis exactly.
    TouchTransform mx;
    mx.mirrorX = true;
    TEST_ASSERT_TRUE(map(0, 10, mx) == std::make_pair(479, gm_scale43::toVirtual(10, P, V)));
    TouchTransform sw;
    sw.swapXY = true;
    TEST_ASSERT_TRUE(map(10, 300, sw) == std::make_pair(gm_scale43::toVirtual(300, P, V), gm_scale43::toVirtual(10, P, V)));
}

// The mapping is applied once: mapping the result again would move every point off the diagonal, so the virtual
// point of a physical one must be exactly toVirtual per axis at rotation 0.
void touch_transform_is_single_scaling() {
    for (int p = 0; p < P; ++p) {
        int16_t x = static_cast<int16_t>(p), y = static_cast<int16_t>(P - 1 - p);
        gm_display::mapTouch(x, y, P, P, V, V, gm_display::TouchTransform{});
        TEST_ASSERT_EQUAL(gm_scale43::toVirtual(p, P, V), x);
        TEST_ASSERT_EQUAL(gm_scale43::toVirtual(P - 1 - p, P, V), y);
    }
}

// The register-friendly box kernels measured on the device give the same bits as the reference one.
void box_kernel_variants_match() {
    const auto frame = randomFrame(9);
    using gm_scale43::BoxKernel;
    for (bool swap : {false, true}) {
        std::vector<uint16_t> ref(P * P), used(P * P, CANARY), rows(P * P, CANARY), cols(P * P, CANARY);
        gm_scale43::scaleBlocks(Filter::Box, swap, frame.data(), V, V, V / 4, used.data(), P);
        if (swap) {
            gm_scale43::scaleBoxWith<BoxKernel::Blocks, true>(frame.data(), V, V, V / 4, ref.data(), P);
            gm_scale43::scaleBoxWith<BoxKernel::Rows, true>(frame.data(), V, V, V / 4, rows.data(), P);
            gm_scale43::scaleBoxWith<BoxKernel::Cols, true>(frame.data(), V, V, V / 4, cols.data(), P);
        } else {
            gm_scale43::scaleBoxWith<BoxKernel::Blocks, false>(frame.data(), V, V, V / 4, ref.data(), P);
            gm_scale43::scaleBoxWith<BoxKernel::Rows, false>(frame.data(), V, V, V / 4, rows.data(), P);
            gm_scale43::scaleBoxWith<BoxKernel::Cols, false>(frame.data(), V, V, V / 4, cols.data(), P);
        }
        TEST_ASSERT_EQUAL_HEX16_ARRAY(ref.data(), used.data(), P * P);
        TEST_ASSERT_EQUAL_HEX16_ARRAY(ref.data(), rows.data(), P * P);
        TEST_ASSERT_EQUAL_HEX16_ARRAY(ref.data(), cols.data(), P * P);
    }
}

void touch_error_cancels_until_confirmed_release() {
    using gm_display::TouchSample;
    gm_display::TouchGuard gate;
    TEST_ASSERT_TRUE(gate.filter(TouchSample::Released, true) == TouchSample::Released);
    TEST_ASSERT_TRUE(gate.filter(TouchSample::Pressed, true) == TouchSample::Pressed);
    for (auto sample : {TouchSample::Cancel, TouchSample::Cancel, TouchSample::Idle, TouchSample::Pressed})
        TEST_ASSERT_TRUE(gate.filter(sample, true) == TouchSample::Cancel);
    TEST_ASSERT_TRUE(gate.filter(TouchSample::Released, true) == TouchSample::Released);
    TEST_ASSERT_TRUE(gate.filter(TouchSample::Pressed, true) == TouchSample::Pressed);
}

void touch_after_panel_failure_needs_frame_and_release() {
    using gm_display::TouchSample;
    gm_display::TouchGuard gate;
    TEST_ASSERT_TRUE(gate.filter(TouchSample::Pressed, true) == TouchSample::Cancel);
    TEST_ASSERT_TRUE(gate.filter(TouchSample::Released, false) == TouchSample::Cancel);
    TEST_ASSERT_TRUE(gate.filter(TouchSample::Pressed, true) == TouchSample::Cancel);
    TEST_ASSERT_TRUE(gate.filter(TouchSample::Released, true) == TouchSample::Released);
    TEST_ASSERT_TRUE(gate.filter(TouchSample::Pressed, true) == TouchSample::Pressed);
    gate.block();
    TEST_ASSERT_TRUE(gate.filter(TouchSample::Pressed, true) == TouchSample::Cancel);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(touch_error_cancels_until_confirmed_release);
    RUN_TEST(touch_after_panel_failure_needs_frame_and_release);
    RUN_TEST(box_kernel_variants_match);
    RUN_TEST(touch_transform_corners_and_rotation);
    RUN_TEST(touch_transform_is_single_scaling);
    RUN_TEST(touch_edges_and_rounding);
    RUN_TEST(align_area_rounds_outward_and_clips);
    RUN_TEST(partial_updates_match_full_frame);
    RUN_TEST(edge_areas_match_full_frame);
    RUN_TEST(reads_and_writes_stay_in_bounds);
    RUN_TEST(swapped_output_is_big_endian);
    RUN_TEST(flat_colours_are_exact);
    RUN_TEST(block_weights);
    RUN_TEST(thin_lines);
    return UNITY_END();
}
