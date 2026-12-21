#ifndef GUITIONDRIVER_H
#define GUITIONDRIVER_H
// GUITION JC3636W518C_I_Y: ESP32-S3R8, 1.8" 360x360 ST77916 (QSPI), CST816 touch, microSD.
// Built only into env:display-guition-jc3636w518c; no detection, no other panel's GPIO is touched.
// The 480x480 UI is scaled to the panel by gm_display::ScaledLvglDisplay.

#include "Driver.h"
#include <display/drivers/GuitionJC3636W518C/Cst816.h>
#include <display/drivers/GuitionJC3636W518C/St77916Qspi.h>
#include <display/drivers/common/ScaledLvglDisplay.h>

class GuitionDriver : public Driver {
  public:
    bool isCompatible() override { return true; } // the firmware image is built for this board only
    void init() override;
    void setBrightness(int brightness) override;
    bool supportsSDCard() override { return true; }
    bool installSDCard() override;
    bool supportsFlip() override { return true; }
    void setFlipped(bool flipped) override { lvglDisplay.setFlipped(flipped); }
    bool touchDiagnostics(gm_display::TouchDiagnostics &out) override;

    static GuitionDriver *getInstance() {
        if (instance == nullptr)
            instance = new GuitionDriver();
        return instance;
    }

  private:
    GuitionDriver() = default;
    static gm_display::TouchSample readTouch(void *ctx, int16_t &x, int16_t &y, uint32_t &contactMs);
    static void diagTimer(lv_timer_t *timer);
    void setBacklight(int level);
    void applyBrightness();
    static void servicePanel(lv_timer_t *timer);

    static GuitionDriver *instance;
    guition::St77916Qspi panel;
    guition::Cst816 touch;
    gm_display::ScaledLvglDisplay lvglDisplay;
    bool touchOk = false;
    bool panelOk = false;
    bool needsWake = false;
    bool wakeArmed = false;
    bool preview = false;
    uint32_t previewStart = 0;
    int previousLevel = 1;
    int requestedLevel = 0;
    int brightness = -1; // nothing applied yet: backlight stays off until the UI sets it after the first frame
};

#endif // GUITIONDRIVER_H
