#pragma once
// Touch point from panel pixels to UI pixels: optional swap/mirror of the touch controller against the panel,
// then the UI rotation on the panel, then scaling to the UI resolution. Every step clamps, so a controller that
// reports one pixel past the edge still lands on the edge.

#include "Scale43.h"
#include <cstdint>

namespace gm_display {

struct TouchTransform {
    bool swapXY = false;  // applied first, in panel orientation
    bool mirrorX = false; // then mirroring
    bool mirrorY = false;
    uint8_t rotation = 0; // then the UI rotation on the panel, 90 degree steps clockwise (as the panel MADCTL)
};

inline int clampCoord(int v, int extent) { return v < 0 ? 0 : (v >= extent ? extent - 1 : v); }

// physicalW x physicalH: panel pixels the controller reports (0..W-1); virtualW x virtualH: UI pixels.
// For a square panel the rotation keeps the extents; a non-square panel swaps them at 90 and 270 degrees.
inline void mapTouch(int16_t &x, int16_t &y, int physicalW, int physicalH, int virtualW, int virtualH, const TouchTransform &t) {
    int px = clampCoord(x, physicalW), py = clampCoord(y, physicalH);
    int w = physicalW, h = physicalH;
    if (t.swapXY) {
        const int tmp = px;
        px = py;
        py = tmp;
        w = physicalH;
        h = physicalW;
    }
    if (t.mirrorX)
        px = w - 1 - px;
    if (t.mirrorY)
        py = h - 1 - py;
    int ux = px, uy = py, uw = w, uh = h;
    switch (t.rotation & 3) {
    case 1: // UI turned 90 degrees clockwise: its top edge runs down the panel's right edge
        ux = py;
        uy = w - 1 - px;
        uw = h;
        uh = w;
        break;
    case 2:
        ux = w - 1 - px;
        uy = h - 1 - py;
        break;
    case 3:
        ux = h - 1 - py;
        uy = px;
        uw = h;
        uh = w;
        break;
    default:
        break;
    }
    x = static_cast<int16_t>(gm_scale43::toVirtual(ux, uw, virtualW));
    y = static_cast<int16_t>(gm_scale43::toVirtual(uy, uh, virtualH));
}

} // namespace gm_display
