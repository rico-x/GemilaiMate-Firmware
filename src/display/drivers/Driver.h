#ifndef DRIVER_H
#define DRIVER_H

#include <cstdint>
#include <display/drivers/common/TouchDiagnostics.h>

// Pins of a wired controller link, from the display's point of view.
struct UartConf {
    uint8_t txPin;
    uint8_t rxPin;
};

class Driver {
  public:
    virtual ~Driver() = default;

    virtual bool isCompatible();
    virtual void init();
    virtual void setBrightness(int brightness);
    virtual bool supportsSDCard();
    virtual bool installSDCard();
    // Boards wired straight to the controller PCB report their UART pins here.
    virtual bool supportsUART() { return false; }
    virtual UartConf getUARTConf() { return {}; }
    // Panels that can show the UI turned 180 degrees, for a screen mounted upside down.
    virtual bool supportsFlip() { return false; }
    virtual void setFlipped(bool /*flipped*/) {}
    // Touch counters since boot for Settings -> Diagnostics; false where the panel does not count them.
    virtual bool touchDiagnostics(gm_display::TouchDiagnostics & /*out*/) { return false; }
};

#endif // DRIVER_H
