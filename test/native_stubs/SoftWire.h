// Native-host stand-in for the SoftWire bit-banged I2C master: every transmission ended with a stop goes to
// nativeSoftWireFrames (address first, then the bytes written); reads return nothing.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

inline std::function<void(const std::vector<uint8_t> &frame)> nativeSoftWireFrames;

class SoftWire {
  public:
    SoftWire(uint8_t, uint8_t) {}
    void setTxBuffer(void *, size_t) {}
    void setRxBuffer(void *, size_t) {}
    void setTimeout_ms(uint16_t) {}
    void setDelay_us(uint16_t) {}
    void enablePullups(bool) {}
    void begin() {}
    void end() {}
    void beginTransmission(uint8_t address) { frame.assign(1, address); }
    size_t write(uint8_t data) {
        frame.push_back(data);
        return 1;
    }
    size_t write(const uint8_t *data, size_t length) {
        frame.insert(frame.end(), data, data + length);
        return length;
    }
    uint8_t endTransmission(bool sendStop = true) {
        if (sendStop && nativeSoftWireFrames)
            nativeSoftWireFrames(frame);
        return 0;
    }
    uint8_t requestFrom(uint8_t, uint8_t) { return 0; }
    int read() { return -1; }

  private:
    std::vector<uint8_t> frame;
};
