#pragma once
// GUITION JC3636W518C_I_Y (ESP32-S3R8, 16 MB flash, ST77916 360x360 QSPI, CST816 touch).
// Sources: factory archive JC3636W518EN.zip, schematic 2_S3R8 / 4_LCD / 1_P1 and
// Demo_Arduino_V1.0 + V2.0 ST77916_LVGL_DEMO/pincfg.h (identical except the microphone clock).
// See docs/displays/guition-jc3636w518c.md for the full table and what is not confirmed.

#include <cstdint>

namespace guition {

// ST77916 over QSPI (schematic LCD_QSPI_*), reset and backlight (N-MOSFET AO3400A, high = on)
constexpr int8_t LCD_CS = 10;
constexpr int8_t LCD_SCK = 9;
constexpr int8_t LCD_D0 = 11;
constexpr int8_t LCD_D1 = 12;
constexpr int8_t LCD_D2 = 13;
constexpr int8_t LCD_D3 = 14;
constexpr int8_t LCD_RST = 47;
constexpr int8_t LCD_BL = 15;
// LCD_TE reaches the FPC but no ESP32 pin on the schematic: tearing sync is not available.

// CST816 on I2C (schematic TP_*)
constexpr int8_t TP_SDA = 7;
constexpr int8_t TP_SCL = 8;
constexpr int8_t TP_RST = 40;
constexpr int8_t TP_INT = 41;
constexpr uint8_t TP_ADDR = 0x15;

// microSD (schematic SDMMC_*, pull-ups RN1/R3 on the board, no card-detect line)
constexpr int8_t SD_CLK = 3;
constexpr int8_t SD_CMD = 4;
constexpr int8_t SD_D0 = 2;
constexpr int8_t SD_D1 = 1;
constexpr int8_t SD_D2 = 6;
constexpr int8_t SD_D3 = 5;

// Microphone. The schematic shows an I2S MSM261S4030H0R with its clock on 42, but the unit measured in December 2026 has a
// PDM one: clock on MIC_WS, data on MIC_SD, right channel. In I2S mode it reads all zeros. Demo V2.0 has no MIC_SCK either.
constexpr int8_t MIC_SCK = 42; // I2S mode only
constexpr int8_t MIC_WS = 45;
constexpr int8_t MIC_SD = 46;

// Not used by GemilaiMate, listed so nothing else claims them:
// I2S DAC PCM5100A: MCK 21, BCK 18, LRCK 16, DIN 17, XSMT (mute, low = mute) 48
// USB D-/D+ 19/20, BOOT button 0, connector CN2: 5V, GPIO39, GPIO38, GND

} // namespace guition
