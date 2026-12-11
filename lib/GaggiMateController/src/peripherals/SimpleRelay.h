#ifndef SIMPLERELAY_H
#define SIMPLERELAY_H

#include <Arduino.h>
#include <functional>

class SimpleRelay {
  public:
    using output_t = std::function<void(bool on)>;

    SimpleRelay(int pin, uint8_t onState);
    // A relay switched by someone else, e.g. a valve on the Gemilai stock board.
    explicit SimpleRelay(output_t output);
    ~SimpleRelay() = default;

    void setup();
    void set(bool state);
    inline bool getState() const { return state; }

  private:
    int _pin;
    uint8_t _onState;
    bool state;
    output_t _output;

    const char *LOG_TAG = "SimpleRelay";
};

#endif // SIMPLERELAY_H
