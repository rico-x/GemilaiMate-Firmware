#pragma once

#include <lvgl.h>
#include <string>
#include <vector>

// Where a press on the active screen lands. LVGL hands a press to the widget lv_indev_search_obj finds; a parent
// clips its children's click area to its own box unless it lets the overflow through, so a widget's extended click
// area is no promise that it gets those presses.
struct TouchTarget {
    std::string name;
    lv_obj_t *obj = nullptr;
    lv_area_t box{};        // what the widget draws in
    lv_area_t want{};       // box plus its extended click area
    lv_area_t got{};        // bounding box of the points that reach it
    uint32_t boxPoints = 0; // points of the box
    uint32_t boxGot = 0;    // points of the box that reach it
    uint32_t wantPoints = 0;
    uint32_t wantGot = 0;
    uint32_t toOther = 0;  // points of want that reach another target
    bool disabled = false; // measured as if enabled: a disabled widget takes no press
    std::string clippedBy; // the ancestor that cut most of want, if any
    std::string coveredBy; // the widget without a handler that took most of want, if any
};

// Measures every widget with an event handler on the active screen, disabled ones as if enabled. With dir set, writes
// <dir>/<screen>.hits: one uint16 per UI pixel (480x480), the index + 1 into the result of the target a press there reaches, 0
// for none.
std::vector<TouchTarget> auditTouchTargets(const char *screen, const char *dir);

// One line per target, in UI pixels and in panel pixels for the given panel size.
void printTouchTargets(const char *screen, const std::vector<TouchTarget> &targets, int panelSize);
