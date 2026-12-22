#ifndef FORGETBLOCKER_H
#define FORGETBLOCKER_H

// What keeps the display from forgetting its paired controller right now. Forgetting drops the link, so nothing that needs the
// controller may be running; an update could be writing to it over that very link.
enum class ForgetBlocker { None, Updating, Autotuning, Process, Steam };

constexpr ForgetBlocker findForgetBlocker(bool updating, bool autotuning, bool processActive, bool steamMode) {
    if (updating)
        return ForgetBlocker::Updating;
    if (autotuning)
        return ForgetBlocker::Autotuning;
    if (processActive)
        return ForgetBlocker::Process;
    // Steam starts by itself once hot, so the mode alone is enough.
    if (steamMode)
        return ForgetBlocker::Steam;
    return ForgetBlocker::None;
}

// "error" of the refused request; the web UI has a text for each.
constexpr const char *forgetBlockerKey(ForgetBlocker blocker) {
    switch (blocker) {
    case ForgetBlocker::Updating:
        return "updating";
    case ForgetBlocker::Autotuning:
        return "autotuning";
    case ForgetBlocker::Process:
        return "process";
    case ForgetBlocker::Steam:
        return "steam";
    default:
        return "";
    }
}

#endif // FORGETBLOCKER_H
