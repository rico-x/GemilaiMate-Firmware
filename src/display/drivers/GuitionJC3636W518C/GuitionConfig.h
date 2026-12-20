#pragma once
// Build-time options of the GUITION JC3636W518C driver; override with -D in build_flags or PLATFORMIO_BUILD_FLAGS.

// ST77916 vendor init: 2 = Demo_Arduino_V2.0 list (byte-for-byte the one in the factory firmware of a unit read
// back in December 2026), 1 = the ESP32_Display_Panel library default used by Demo_Arduino_V1.0.
#ifndef GUITION_PANEL_INIT
#define GUITION_PANEL_INIT 2
#endif

// QSPI clock. The SPI master divides 80 MHz, so 40 MHz is exact; the factory demo asks for 50 MHz and gets 40.
#ifndef GUITION_QSPI_HZ
#define GUITION_QSPI_HZ 40000000
#endif

// UI rotation on the panel, 90 degree steps clockwise, as the factory demo's setRotation(): 0..3.
#ifndef GUITION_ROTATION
#define GUITION_ROTATION 0
#endif

// Touch controller against the panel, before rotation (the factory demo needs none of these at rotation 0).
#ifndef GUITION_TOUCH_SWAP_XY
#define GUITION_TOUCH_SWAP_XY 0
#endif
#ifndef GUITION_TOUCH_MIRROR_X
#define GUITION_TOUCH_MIRROR_X 0
#endif
#ifndef GUITION_TOUCH_MIRROR_Y
#define GUITION_TOUCH_MIRROR_Y 0
#endif

// 480 -> 360 filter: 0 nearest, 1 bilinear, 2 box (area average). Box measured best on quality and speed
// (scripts/bench_scale43.cpp); the others stay for comparison on the bench.
#ifndef GUITION_SCALE_FILTER
#define GUITION_SCALE_FILTER 2
#endif

// Physical rows per DMA strip (multiple of 3). Two strips of 360 px live in internal DMA RAM: 12 rows = 2 x 8640 B.
#ifndef GUITION_STRIP_ROWS
#define GUITION_STRIP_ROWS 12
#endif

// Backlight PWM (LEDC). 20 kHz is above hearing; 8 bits give the 16 brightness steps room.
#ifndef GUITION_BL_PWM_HZ
#define GUITION_BL_PWM_HZ 20000
#endif
#ifndef GUITION_BL_LEDC_CHANNEL
#define GUITION_BL_LEDC_CHANNEL 0
#endif

// microSD bus width: 1 or 4 (all four data lines are wired). The other boards run 1-bit.
#ifndef GUITION_SD_BUS_WIDTH
#define GUITION_SD_BUS_WIDTH 1
#endif

// Period of the display/touch/heap log in ms, 0 = off. Bench builds: -DGUITION_DISPLAY_DIAG_MS=5000
#ifndef GUITION_DISPLAY_DIAG_MS
#define GUITION_DISPLAY_DIAG_MS 0
#endif

// Bench only, measures the frame rate with the real UI: 1 keeps redrawing the whole screen (worst case),
// 2 a centred 160x160 area (one gauge or readout changing).
#ifndef GUITION_DISPLAY_BENCH
#define GUITION_DISPLAY_BENCH 0
#endif

#if GUITION_STRIP_ROWS % 3 != 0 || GUITION_STRIP_ROWS < 3
#error "GUITION_STRIP_ROWS must be a positive multiple of 3"
#endif
#if GUITION_ROTATION < 0 || GUITION_ROTATION > 3
#error "GUITION_ROTATION must be 0..3"
#endif
