#ifndef BUTTONHANDLER_H
#define BUTTONHANDLER_H

#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

// Turns raw press/release edges from the controller board into button actions
class ButtonHandler {
  public:
    static constexpr uint8_t BUTTON_COUNT = 3; // brew, steam, and a third input (the water button on GaggiMate Max)
    static constexpr uint8_t COMBO_BUTTON = 2; // index reported for brew + steam together, shared with the third input
    static constexpr unsigned long LONG_PRESS_MS = 400;
    static constexpr unsigned long COMBO_WINDOW_MS = 200;

    enum class Event {
        PRESS,          // latching switch flipped on
        RELEASE,        // latching switch flipped off
        CLICK,          // momentary: normal action (on release, or on press when clickOnPress is set)
        LONG_PRESS,     // momentary: held for LONG_PRESS_MS
        CLICK_END,      // momentary: released after a click that fired on press
        LONG_PRESS_END, // momentary: released after a long press
    };

    struct Config {
        bool momentary = false;               // push buttons instead of latching switches
        bool combo = false;                   // detect brew + steam as COMBO_BUTTON
        bool longPress[BUTTON_COUNT] = {};    // a long-press action is configured for this button
        bool clickOnPress[BUTTON_COUNT] = {}; // fire CLICK on press instead of release
    };

    // `session` is the link session the event was decided on (see setSession()): a link change between the decision and
    // the callback must not let an event of the old link act on the new one.
    using Callback = std::function<void(uint8_t index, Event event, uint32_t session)>;

    void setCallback(Callback cb) { callback = std::move(cb); }
    void setConfig(const Config &cfg);
    // Controller link session (changes on every link up or down). Call before onRawState() and loop(). On a change,
    // presses made on the old link fire nothing more: no held-back combo press, no long press, no click on release.
    // A push button held through the change stays ignored until it is released; a latching switch still reports off.
    void setSession(uint32_t session);
    // Raw edge from the controller (index 0 = brew, 1 = steam, 2 = third input), received on link `session`. Safe to
    // call from any task. An edge of an earlier link is ignored; one of a newer link first acts as setSession(). A
    // button that is already down ignores a repeated "pressed", as the controller reports it again after a reset.
    void onRawState(uint8_t index, bool pressed, unsigned long now, uint32_t session);
    // Emits deferred presses and long presses; call frequently (every ~50 ms).
    void loop(unsigned long now);

  private:
    struct Pending {
        uint8_t index;
        Event event;
        uint32_t session;
    };
    struct State {
        bool logical = false;  // press delivered and not yet released
        bool pending = false;  // raw press held back for the combo window
        bool consumed = false; // raw release belongs to a combo, do not deliver
        bool stale = false;    // pressed on an earlier link session: ignored until released
        bool longFired = false;
        bool clickFired = false;
        unsigned long pressedAt = 0;
    };

    void press(uint8_t index, State &s, unsigned long now, std::vector<Pending> &out);
    void release(uint8_t index, State &s, std::vector<Pending> &out);
    void changeSession(uint32_t linkSession);
    void dropPress(State &s);
    void emit(const std::vector<Pending> &events);

    std::mutex mutex;
    Config config;
    Callback callback;
    State state[BUTTON_COUNT]; // physical inputs
    State combo;               // the virtual brew + steam button, reported as COMBO_BUTTON like the third input
    bool comboActive = false;
    uint32_t session = 0;
};

#endif // BUTTONHANDLER_H
