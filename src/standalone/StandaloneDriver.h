#pragma once
#include <display/drivers/Driver.h>

// No pin setup. GPIO39..44 belong to Compact (HX711, ID divider, ADS1115 and Alba).
class StandaloneDriver final : public Driver {
  public:
    bool isCompatible() override { return true; }
    void init() override {}
    void setBrightness(int) override {}
    bool supportsSDCard() override { return false; }
    bool installSDCard() override { return false; }
};
