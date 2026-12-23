#pragma once

// Paces the search for the home network while the device runs its own access point. The router may still be starting after
// a power cut, or the network was missed once at boot.
class HomeNetworkSearch {
  public:
    static constexpr unsigned long INTERVAL_MS = 30000;
    static constexpr unsigned long MAX_INTERVAL_MS = 300000;

    HomeNetworkSearch() = default;
    explicit HomeNetworkSearch(unsigned long now) : last(now) {}

    bool elapsed(unsigned long now) const { return now - last >= interval; }

    // Whether to look now. busy skips this turn. refused: the last attempt found the network but could not join it, most
    // likely a changed password, so the access point needed to fix it is disturbed less and less often.
    bool next(unsigned long now, bool busy, bool refused) {
        if (!elapsed(now))
            return false;
        last = now;
        if (busy)
            return false;
        if (!tried || !refused)
            interval = INTERVAL_MS;
        else
            interval = interval * 2 < MAX_INTERVAL_MS ? interval * 2 : MAX_INTERVAL_MS;
        tried = true;
        return true;
    }

  private:
    unsigned long last = 0;
    unsigned long interval = INTERVAL_MS;
    bool tried = false;
};
