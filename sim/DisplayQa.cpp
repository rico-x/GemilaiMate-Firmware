#include "DisplayQa.h"
#include "SdlDriver.h"
#include <SDL.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <display/core/Controller.h>
#include <display/ui/default/i18n/DisplayLocale.h>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

lv_obj_t *findLabel(lv_obj_t *object, const char *text, bool substring = false) {
    if (!object || !lv_obj_is_visible(object))
        return nullptr;
    if (lv_obj_check_type(object, &lv_label_class)) {
        const auto *label = lv_label_get_text(object);
        if (substring ? std::strstr(label, text) != nullptr : std::strcmp(label, text) == 0)
            return object;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(object); ++i) {
        if (auto *match = findLabel(lv_obj_get_child(object, i), text, substring))
            return match;
    }
    return nullptr;
}

void checkCyrillicGlyphs(lv_obj_t *object) {
    if (!lv_obj_is_visible(object))
        return;
    if (lv_obj_check_type(object, &lv_label_class)) {
        const auto *text = lv_label_get_text(object);
        const auto *font = lv_obj_get_style_text_font(object, LV_PART_MAIN);
        for (uint32_t cursor = 0; text[cursor];) {
            const uint32_t cp = _lv_txt_encoded_next(text, &cursor);
            if (cp >= 0x400 && cp <= 0x52f) {
                lv_font_glyph_dsc_t glyph{};
                require(lv_font_get_glyph_dsc(font, &glyph, cp, 0) && !glyph.is_placeholder, "Missing Cyrillic glyph");
            }
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(object); ++i)
        checkCyrillicGlyphs(lv_obj_get_child(object, i));
}

void mouseEdge(uint32_t type, lv_coord_t x, lv_coord_t y) {
    SDL_Event event{};
    event.type = type;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = x;
    event.button.y = y;
    require(SDL_PushEvent(&event) == 1, "Cannot inject the simulated touch");
}
} // namespace

int runDisplayQa(Controller &controller, SdlDriver &driver, const std::function<void()> &pump, const char *output,
                 bool russian, bool verifyRestart) {
    const auto wait = [&](unsigned long duration) {
        const auto start = millis();
        do {
            pump();
        } while (millis() - start < duration && !driver.shouldQuit());
    };
    const auto await = [&](const std::function<bool()> &predicate, const char *message) {
        const auto start = millis();
        while (!predicate() && millis() - start < 8000 && !driver.shouldQuit())
            pump();
        require(predicate(), message);
    };
    const auto capture = [&](const char *name) {
        checkCyrillicGlyphs(lv_scr_act());
        const auto file = std::filesystem::path(output) / (std::string(name) + ".bmp");
        driver.screenshot(file.string().c_str());
        require(std::filesystem::file_size(file) > 400'000, "Screenshot is incomplete");
        std::printf("Captured %s\n", file.filename().string().c_str());
    };

    try {
        std::filesystem::create_directories(output);
        await([&] { return controller.getSystemState() == SYSTEM_READY; }, "Controller did not connect");
        auto &ui = *controller.getUI();
        await([] { return lv_disp_get_default()->scr_to_load == nullptr; }, "Startup fade did not finish");
        const auto show = [&](ScreensEnum id) {
            ui.changeScreen(id);
            await([&] { return lv_scr_act() == ((lv_obj_t **)&objects)[id - 1]; }, "Requested LVGL screen did not open");
            wait(350);
        };
        if (verifyRestart) {
            require(controller.getSettings().isRussianDisplay() == russian, "Language was not restored from storage");
            show(SCREEN_ID_INFO_SCREEN);
            require(findLabel(lv_scr_act(), russian ? "Сеть" : "Network"), "Restarted UI has the wrong language");
            capture("after-restart");
            return 0;
        }

        auto &profiles = *controller.getProfileManager();
        Profile profile = profiles.getSelectedProfile();
        profile.label = russian ? "Длинное название профиля для светлой обжарки, 18 граммов, утренний рецепт"
                                : "A very long light-roast espresso profile with a single shot and a 1:2 ratio";
        require(profiles.saveProfile(profile), "Cannot seed the long profile");
        require(profiles.selectProfile(profile.id), "Cannot select the long profile");
        wait(150);

        const char *units = russian ? "1.5 г / 2 с / 3 бар / 4 мл/с" : "1.5g / 2s / 3 bar / 4 ml/s";
        char buffer[96];
        require(!std::strcmp(gm_display_tr_units("1.5g / 2s / 3 bar / 4 ml/s", buffer, sizeof(buffer)), units),
                "Incorrect localized units");
        struct Count {
            const char *input;
            const char *english;
            const char *russian;
        };
        const Count counts[] = {{"1 phases", "1 phase", "1 фаза"}, {"2 phases", "2 phases", "2 фазы"},
                                {"11 phases", "11 phases", "11 фаз"}, {"21 steps", "21 steps", "21 шаг"},
                                {"24 steps", "24 steps", "24 шага"}, {"25 steps", "25 steps", "25 шагов"}};
        for (const auto &count : counts)
            require(!std::strcmp(gm_display_tr_count(count.input, buffer, sizeof(buffer)),
                                 russian ? count.russian : count.english), "Incorrect localized count");

        struct Screen {
            ScreensEnum id;
            const char *file;
            const char *marker;
        };
        const Screen screens[] = {
            {SCREEN_ID_STANDBY_SCREEN, "standby", "fork of GaggiMate"},
            {SCREEN_ID_MENU_SCREEN_NEW, "menu", nullptr},
            {SCREEN_ID_BREW_SCREEN, "brew", "Selected profile"},
            {SCREEN_ID_STATUS_SCREEN, "brew-status", nullptr},
            {SCREEN_ID_STEAM_SCREEN, "steam", "Steam"},
            {SCREEN_ID_WATER_SCREEN, "water", "Water"},
            {SCREEN_ID_GRIND_SCREEN, "grind", "Grind"},
            {SCREEN_ID_NEW_PROFILE_SCREEN, "profiles", nullptr},
            {SCREEN_ID_INFO_SCREEN, "information", "Network"},
            {SCREEN_ID_WELCOME_SCREEN, "welcome", "Welcome to"},
        };
        for (const auto &screen : screens) {
            show(screen.id);
            if (screen.marker)
                require(findLabel(lv_scr_act(), gm_display_tr(screen.marker)), screen.marker);
            if (screen.id == SCREEN_ID_BREW_SCREEN) {
                auto *name = findLabel(lv_scr_act(), profile.label.c_str());
                require(name, "Selected profile name lost text");
                require(lv_obj_get_width(name) < 480 && lv_label_get_long_mode(name) == LV_LABEL_LONG_SCROLL_CIRCULAR,
                        "Long profile name does not scroll within its label");
                require(findLabel(lv_scr_act(), russian ? " бар" : " bar", true), "Brew dials are missing pressure units");
            }
            capture(screen.file);
        }

        show(SCREEN_ID_INFO_SCREEN);
        auto *language = findLabel(lv_scr_act(), russian ? "English" : "Русский");
        require(language, "Cannot find language toggle");
        lv_area_t coords;
        lv_obj_get_coords(language, &coords);
        for (int click = 0; click < 2; ++click) {
            mouseEdge(SDL_MOUSEBUTTONDOWN, (coords.x1 + coords.x2) / 2, (coords.y1 + coords.y2) / 2);
            wait(100);
            mouseEdge(SDL_MOUSEBUTTONUP, (coords.x1 + coords.x2) / 2, (coords.y1 + coords.y2) / 2);
            // Relabelling every screen can outlast a fixed delay on a busy runner: wait for the setting instead.
            const bool expected = click == 0 ? !russian : russian;
            await([&] { return controller.getSettings().isRussianDisplay() == expected; },
                  "Language touch did not update settings");
            wait(150);
        }

        show(SCREEN_ID_BREW_SCREEN);
        ui.setBrewConfirmVisible(true);
        wait(500);
        auto warnings = WarningsValue(eez::flow::getGlobalVariable(FLOW_GLOBAL_VARIABLE_WARNINGS));
        const char *const warningLabels[] = {"Water tank low", "Scale not connected", "Temperature not stable"};
        std::string warningText;
        for (const auto *warning : warningLabels) {
            if (!warningText.empty())
                warningText += '\n';
            warningText += gm_display_tr(warning);
        }
        warnings.labels(warningText.c_str());
        tick_screen_brew_screen();
        // Flush the injected warning text before the next controller tick replaces the fixture.
        lv_refr_now(lv_disp_get_default());
        auto *warningLabel = objects.obj11;
        for (const auto *warning : warningLabels)
            require(findLabel(lv_scr_act(), gm_display_tr(warning), true), "Simultaneous warning is missing");
        lv_area_t warningArea;
        lv_obj_get_content_coords(warningLabel, &warningArea);
        const auto *font = lv_obj_get_style_text_font(warningLabel, LV_PART_MAIN);
        lv_point_t textSize;
        lv_txt_get_size(&textSize, lv_label_get_text(warningLabel), font, 0, 0, lv_area_get_width(&warningArea), LV_TEXT_FLAG_NONE);
        require(textSize.y <= lv_area_get_height(&warningArea), "Simultaneous warnings are clipped");
        capture("brew-warnings");
        ui.setBrewConfirmVisible(false);

        auto *link = controller.getClientController();
        link->setLinkAvailable(false);
        await([&] { return controller.getSystemState() == SYSTEM_WAITING_CONTROLLER; }, "BLE disconnect not reflected");
        ui.changeScreen(SCREEN_ID_STANDBY_SCREEN);
        wait(500);
        require(findLabel(lv_scr_act(), gm_display_tr("Waiting for controller...")), "Missing BLE wait message");
        capture("ble-disconnected");
        link->setLinkAvailable(true);
        await([&] { return controller.getSystemState() == SYSTEM_READY; }, "BLE did not reconnect");
        wait(500);
        require(!findLabel(lv_scr_act(), gm_display_tr("Waiting for controller...")), "BLE wait message did not clear");
        capture("ble-reconnected");
        return 0;
    } catch (const std::exception &error) {
        driver.screenshot((std::filesystem::path(output) / "failure.bmp").string().c_str());
        std::fprintf(stderr, "Display QA: %s\n", error.what());
        return 1;
    }
}

int runDocsScreens(Controller &controller, SdlDriver &driver, const std::function<void()> &pump, const char *output) {
    const auto wait = [&](unsigned long duration) {
        const auto start = millis();
        do {
            pump();
        } while (millis() - start < duration && !driver.shouldQuit());
    };
    const auto await = [&](const std::function<bool()> &predicate, const char *message, unsigned long timeout = 8000) {
        const auto start = millis();
        while (!predicate() && millis() - start < timeout && !driver.shouldQuit())
            pump();
        require(predicate(), message);
    };
    const auto onScreen = [](ScreensEnum id) { return lv_scr_act() == ((lv_obj_t **)&objects)[id - 1]; };
    const auto capture = [&](const char *name) {
        const auto file = std::filesystem::path(output) / (std::string(name) + ".bmp");
        driver.screenshot(file.string().c_str());
        std::printf("Captured %s\n", file.filename().string().c_str());
    };

    try {
        std::filesystem::create_directories(output);
        await([&] { return controller.getSystemState() == SYSTEM_READY; }, "Controller did not connect");
        auto &ui = *controller.getUI();
        await([] { return lv_disp_get_default()->scr_to_load == nullptr; }, "Startup fade did not finish");
        const auto show = [&](ScreensEnum id) {
            ui.changeScreen(id);
            await([&] { return onScreen(id); }, "Requested LVGL screen did not open");
            wait(350);
        };
        // The mock boiler settles with a 12 s time constant, so a mode change takes up to a minute.
        const auto heat = [&](int mode) {
            controller.setMode(mode);
            await([&] { return std::fabs(controller.getCurrentTemp() - controller.getTargetTemp()) < 0.5f; },
                  "Boiler did not reach its target", 180000);
        };

        controller.activateStandby();
        wait(1500);
        capture("standby");
        controller.deactivateStandby();
        show(SCREEN_ID_MENU_SCREEN_NEW);
        capture("menu");
        heat(MODE_BREW);
        show(SCREEN_ID_BREW_SCREEN);
        capture("brew");
        show(SCREEN_ID_NEW_PROFILE_SCREEN);
        capture("profiles");
        show(SCREEN_ID_BREW_SCREEN);

        controller.activate(true);
        await([&] { return onScreen(SCREEN_ID_STATUS_SCREEN); }, "Shot did not open the status screen");
        wait(15000);
        capture("brew-running");
        await([&] { return !controller.isActive(); }, "Shot did not finish", 180000);
        wait(1500);
        capture("brew-done");
        controller.clear();

        heat(MODE_STEAM);
        show(SCREEN_ID_STEAM_SCREEN);
        capture("steam");
        heat(MODE_WATER);
        show(SCREEN_ID_WATER_SCREEN);
        capture("water");
        controller.setMode(MODE_GRIND);
        show(SCREEN_ID_GRIND_SCREEN);
        capture("grind");
        return 0;
    } catch (const std::exception &error) {
        driver.screenshot((std::filesystem::path(output) / "failure.bmp").string().c_str());
        std::fprintf(stderr, "Docs screens: %s\n", error.what());
        return 1;
    }
}
