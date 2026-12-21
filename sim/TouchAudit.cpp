#include "TouchAudit.h"
#include <algorithm>
#include <cstdio>
#include <display/ui/default/eez/eez-flow.h>
#include <display/ui/default/eez/screens.h>
#include <filesystem>
#include <map>
#include <unordered_map>

namespace {
constexpr lv_coord_t UI_SIZE = 480;

bool hasHandler(const lv_obj_t *obj) { return obj->spec_attr != nullptr && obj->spec_attr->event_dsc_cnt > 0; }

const char *className(const lv_obj_t *obj) {
    if (lv_obj_check_type(obj, &lv_btn_class))
        return "btn";
    if (lv_obj_check_type(obj, &lv_imgbtn_class))
        return "imgbtn";
    if (lv_obj_check_type(obj, &lv_img_class))
        return "img";
    if (lv_obj_check_type(obj, &lv_label_class))
        return "label";
    return "obj";
}

// The EEZ name of a generated widget, else its class and position.
std::string nameOf(const lv_obj_t *obj) {
    auto **all = reinterpret_cast<lv_obj_t **>(&objects);
    const size_t count = sizeof(objects) / sizeof(lv_obj_t *);
    for (size_t i = 0; i < count; ++i) {
        if (all[i] == obj) {
            const char *name = eez::flow::getLvglObjectNameFromIndexHook(static_cast<int32_t>(i));
            if (name != nullptr && *name)
                return name;
        }
    }
    char buffer[96];
    const lv_obj_t *parent = lv_obj_get_parent(obj);
    std::snprintf(buffer, sizeof(buffer), "%s@%d,%d[%dx%d in %s]", className(obj), obj->coords.x1, obj->coords.y1,
                  lv_obj_get_width(obj), lv_obj_get_height(obj), parent ? nameOf(parent).c_str() : "-");
    return buffer;
}

void collect(lv_obj_t *obj, lv_obj_t *screen, std::vector<TouchTarget> &targets) {
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN))
        return;
    if (obj != screen && hasHandler(obj) && lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE) && lv_obj_is_visible(obj)) {
        TouchTarget target;
        target.obj = obj;
        target.name = nameOf(obj);
        lv_obj_get_coords(obj, &target.box);
        lv_obj_get_click_area(obj, &target.want);
        target.disabled = lv_obj_has_state(obj, LV_STATE_DISABLED);
        targets.push_back(target);
    }
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(obj); ++i)
        collect(lv_obj_get_child(obj, i), screen, targets);
}

bool on(const lv_area_t &area, lv_coord_t x, lv_coord_t y) {
    return x >= area.x1 && x <= area.x2 && y >= area.y1 && y <= area.y2;
}

// The first ancestor whose box leaves the point out and clips its children to that box.
lv_obj_t *clipper(lv_obj_t *obj, lv_coord_t x, lv_coord_t y) {
    for (lv_obj_t *parent = lv_obj_get_parent(obj); parent != nullptr; parent = lv_obj_get_parent(parent)) {
        if (!on(parent->coords, x, y) && !lv_obj_has_flag(parent, LV_OBJ_FLAG_OVERFLOW_VISIBLE))
            return parent;
    }
    return nullptr;
}
} // namespace

std::vector<TouchTarget> auditTouchTargets(const char *screen, const char *dir) {
    lv_obj_t *active = lv_scr_act();
    std::vector<TouchTarget> targets;
    collect(active, active, targets);
    std::unordered_map<const lv_obj_t *, size_t> index;
    for (size_t i = 0; i < targets.size(); ++i)
        index[targets[i].obj] = i;

    for (auto &target : targets) {
        if (target.disabled)
            lv_obj_clear_state(target.obj, LV_STATE_DISABLED);
    }
    std::vector<uint16_t> map(static_cast<size_t>(UI_SIZE) * UI_SIZE, 0);
    std::vector<lv_obj_t *> raw(map.size(), nullptr);
    for (lv_coord_t y = 0; y < UI_SIZE; ++y) {
        for (lv_coord_t x = 0; x < UI_SIZE; ++x) {
            lv_point_t point{x, y};
            // The order lv_indev uses: system layer, top layer, then the screen.
            lv_obj_t *hit = lv_indev_search_obj(lv_layer_sys(), &point);
            if (hit == nullptr)
                hit = lv_indev_search_obj(lv_layer_top(), &point);
            if (hit == nullptr)
                hit = lv_indev_search_obj(active, &point);
            raw[static_cast<size_t>(y) * UI_SIZE + x] = hit;
            // Events of a widget without a handler of its own bubble up only if it says so.
            while (hit != nullptr && index.count(hit) == 0 && lv_obj_has_flag(hit, LV_OBJ_FLAG_EVENT_BUBBLE))
                hit = lv_obj_get_parent(hit);
            const auto found = hit != nullptr ? index.find(hit) : index.end();
            if (found != index.end())
                map[static_cast<size_t>(y) * UI_SIZE + x] = static_cast<uint16_t>(found->second + 1);
        }
    }

    for (auto &target : targets) {
        if (target.disabled)
            lv_obj_add_state(target.obj, LV_STATE_DISABLED);
    }
    const auto most = [](const std::map<lv_obj_t *, uint32_t> &counts) {
        return std::max_element(counts.begin(), counts.end(), [](const auto &a, const auto &b) { return a.second < b.second; })
            ->first;
    };

    for (size_t i = 0; i < targets.size(); ++i) {
        auto &target = targets[i];
        target.got = {LV_COORD_MAX, LV_COORD_MAX, LV_COORD_MIN, LV_COORD_MIN};
        std::map<lv_obj_t *, uint32_t> clipped, covered;
        const lv_coord_t x1 = std::max<lv_coord_t>(target.want.x1, 0), x2 = std::min<lv_coord_t>(target.want.x2, UI_SIZE - 1);
        const lv_coord_t y1 = std::max<lv_coord_t>(target.want.y1, 0), y2 = std::min<lv_coord_t>(target.want.y2, UI_SIZE - 1);
        for (lv_coord_t y = y1; y <= y2; ++y) {
            for (lv_coord_t x = x1; x <= x2; ++x) {
                const uint16_t owner = map[static_cast<size_t>(y) * UI_SIZE + x];
                const bool inBox = on(target.box, x, y);
                ++target.wantPoints;
                target.boxPoints += inBox;
                if (owner == i + 1) {
                    ++target.wantGot;
                    target.boxGot += inBox;
                } else if (owner != 0) {
                    ++target.toOther;
                } else if (auto *cut = clipper(target.obj, x, y)) {
                    ++clipped[cut];
                } else if (auto *over = raw[static_cast<size_t>(y) * UI_SIZE + x]) {
                    ++covered[over];
                }
            }
        }
        for (lv_coord_t y = 0; y < UI_SIZE; ++y) {
            for (lv_coord_t x = 0; x < UI_SIZE; ++x) {
                if (map[static_cast<size_t>(y) * UI_SIZE + x] != i + 1)
                    continue;
                target.got.x1 = std::min(target.got.x1, x);
                target.got.y1 = std::min(target.got.y1, y);
                target.got.x2 = std::max(target.got.x2, x);
                target.got.y2 = std::max(target.got.y2, y);
            }
        }
        if (!clipped.empty())
            target.clippedBy = nameOf(most(clipped));
        if (!covered.empty())
            target.coveredBy = nameOf(most(covered));
    }

    if (dir != nullptr) {
        std::filesystem::create_directories(dir);
        const auto file = std::filesystem::path(dir) / (std::string(screen) + ".hits");
        if (FILE *out = std::fopen(file.string().c_str(), "wb")) {
            std::fwrite(map.data(), sizeof(uint16_t), map.size(), out);
            std::fclose(out);
        }
        const auto names = std::filesystem::path(dir) / (std::string(screen) + ".targets");
        if (FILE *out = std::fopen(names.string().c_str(), "w")) {
            for (size_t i = 0; i < targets.size(); ++i) {
                const auto &t = targets[i];
                std::fprintf(out, "%zu %s %d %d %d %d %d %d %d %d\n", i + 1, t.name.c_str(), t.box.x1, t.box.y1, t.box.x2,
                             t.box.y2, t.want.x1, t.want.y1, t.want.x2, t.want.y2);
            }
            std::fclose(out);
        }
    }
    return targets;
}

void printTouchTargets(const char *screen, const std::vector<TouchTarget> &targets, int panelSize) {
    const auto panel = [panelSize](lv_coord_t ui) { return ui * panelSize / UI_SIZE; };
    for (const auto &t : targets) {
        const bool reached = t.got.x1 <= t.got.x2;
        const lv_coord_t gw = reached ? t.got.x2 - t.got.x1 + 1 : 0, gh = reached ? t.got.y2 - t.got.y1 + 1 : 0;
        std::printf("touch %s %s%s: box %dx%d, asks %dx%d, reach %dx%d (panel %dx%d px); box %u%%, asked %u%%, "
                    "to others %u%%%s%s%s%s\n",
                    screen, t.name.c_str(), t.disabled ? " (disabled)" : "", lv_area_get_width(&t.box),
                    lv_area_get_height(&t.box), lv_area_get_width(&t.want), lv_area_get_height(&t.want), gw, gh, panel(gw),
                    panel(gh), t.boxPoints ? 100 * t.boxGot / t.boxPoints : 0, t.wantPoints ? 100 * t.wantGot / t.wantPoints : 0,
                    t.wantPoints ? 100 * t.toOther / t.wantPoints : 0, t.clippedBy.empty() ? "" : ", clipped by ",
                    t.clippedBy.c_str(), t.coveredBy.empty() ? "" : ", covered by ", t.coveredBy.c_str());
    }
}
