#pragma once

namespace gm_display {

// Idle is a skipped poll, not proof that the finger was lifted.
enum class TouchSample { Idle, Pressed, Released, Cancel };

class TouchGuard {
  public:
    void block() { blocked = true; }

    TouchSample filter(TouchSample sample, bool visible) {
        if (!visible || sample == TouchSample::Cancel)
            blocked = true;
        else if (sample == TouchSample::Released)
            blocked = false;
        return blocked ? TouchSample::Cancel : sample;
    }

  private:
    bool blocked = true; // require a real finger-up report after boot too
};

} // namespace gm_display
