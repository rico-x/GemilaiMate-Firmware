#include "ButtonHandler.h"

void ButtonHandler::setConfig(const Config &cfg) {
    std::lock_guard<std::mutex> guard(mutex);
    config = cfg;
}

void ButtonHandler::setSession(uint32_t linkSession) {
    std::lock_guard<std::mutex> guard(mutex);
    changeSession(linkSession);
}

void ButtonHandler::changeSession(uint32_t linkSession) {
    if (linkSession == session)
        return;
    session = linkSession;
    for (auto &s : state)
        dropPress(s);
    if (config.momentary) {
        combo.logical = false;
        comboActive = false;
    }
}

// A press made on the old link: a held-back press is never delivered. A push button acts on release and after a hold,
// both deferred, so its press is dropped too. A latching switch keeps it: turning it off still turns its function off.
void ButtonHandler::dropPress(State &s) {
    if (s.pending) {
        s.pending = false;
        s.stale = true;
    }
    if (config.momentary && (s.logical || s.consumed)) {
        s.logical = false;
        s.consumed = false;
        s.stale = true;
    }
}

void ButtonHandler::onRawState(uint8_t index, bool pressed, unsigned long now, uint32_t edgeSession) {
    if (index >= BUTTON_COUNT)
        return;
    std::vector<Pending> events;
    {
        std::lock_guard<std::mutex> guard(mutex);
        if (static_cast<int32_t>(edgeSession - session) < 0)
            return; // received on a link that has gone since
        changeSession(edgeSession);
        State &s = state[index];
        const bool comboCandidate = config.combo && index < COMBO_BUTTON;
        if (pressed && (s.logical || s.pending || s.consumed || s.stale)) {
            // The controller reports a level: "pressed" again without a release in between, as it reports a held
            // button or a switch left on after a reset, is no new action. Release and press again is.
        } else if (!pressed && s.stale) {
            s.stale = false; // released a button pressed on the old link: nothing to deliver
        } else if (pressed) {
            if (comboCandidate) {
                State &other = state[1 - index];
                if (other.pending) { // both edges inside the window: one virtual third button
                    other.pending = false;
                    s.consumed = other.consumed = true;
                    comboActive = true;
                    press(COMBO_BUTTON, combo, now, events);
                } else {
                    s.pending = true; // hold back until the window passes (see loop)
                    s.pressedAt = now;
                }
            } else {
                press(index, s, now, events);
            }
        } else if (s.pending) { // tap shorter than the window: deliver both edges now
            s.pending = false;
            press(index, s, now, events);
            release(index, s, events);
        } else if (s.consumed) { // first release ends the combo, the other one is swallowed
            s.consumed = false;
            if (comboActive) {
                comboActive = false;
                release(COMBO_BUTTON, combo, events);
            }
        } else {
            release(index, s, events);
        }
    }
    emit(events);
}

void ButtonHandler::loop(unsigned long now) {
    std::vector<Pending> events;
    {
        std::lock_guard<std::mutex> guard(mutex);
        const auto longPress = [&](uint8_t index, State &s) {
            if (s.logical && config.momentary && config.longPress[index] && !s.longFired && !s.clickFired &&
                now - s.pressedAt >= LONG_PRESS_MS) {
                s.longFired = true;
                events.push_back({index, Event::LONG_PRESS, session});
            }
        };
        for (uint8_t i = 0; i < BUTTON_COUNT; i++) {
            State &s = state[i];
            if (s.pending && now - s.pressedAt >= COMBO_WINDOW_MS) {
                s.pending = false;
                press(i, s, s.pressedAt, events);
            }
            longPress(i, s);
        }
        longPress(COMBO_BUTTON, combo);
    }
    emit(events);
}

void ButtonHandler::press(uint8_t index, State &s, unsigned long now, std::vector<Pending> &out) {
    s.logical = true;
    s.pressedAt = now;
    s.longFired = false;
    s.clickFired = false;
    if (!config.momentary) {
        out.push_back({index, Event::PRESS, session});
    } else if (config.clickOnPress[index] || !config.longPress[index]) {
        s.clickFired = true;
        out.push_back({index, Event::CLICK, session});
    }
}

void ButtonHandler::release(uint8_t index, State &s, std::vector<Pending> &out) {
    if (!s.logical)
        return;
    s.logical = false;
    if (!config.momentary) {
        out.push_back({index, Event::RELEASE, session});
    } else if (s.longFired) {
        out.push_back({index, Event::LONG_PRESS_END, session});
    } else if (s.clickFired) {
        out.push_back({index, Event::CLICK_END, session});
    } else {
        out.push_back({index, Event::CLICK, session});
    }
}

void ButtonHandler::emit(const std::vector<Pending> &events) {
    if (!callback)
        return;
    for (const auto &e : events)
        callback(e.index, e.event, e.session);
}
