#include "DisplayLocale.h"

#include <display/core/Settings.h>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../eez/fonts.h"

extern "C" {
LV_FONT_DECLARE(gm_ru_font_14)
LV_FONT_DECLARE(gm_ru_font_16)
LV_FONT_DECLARE(gm_ru_font_18)
LV_FONT_DECLARE(gm_ru_font_20)
LV_FONT_DECLARE(gm_ru_font_24)
LV_FONT_DECLARE(gm_ru_font_34)
}

namespace {
struct Translation {
    const char *english;
    const char *russian;
};

constexpr Translation translations[] = {
    {"Selected profile", "Выбранный профиль"},
    {"Confirm", "Подтвердить"},
    {"Steam", "Пар"},
    {"Water", "Горячая вода"},
    {"Grind", "Помол"},
    {"Network", "Сеть"},
    {"Version", "Версия"},
    {"Welcome to", "Добро пожаловать в"},
    {"fork of GaggiMate", "форк GaggiMate"},
    {"Scan the QR Code to start setting up your machine", "Отсканируйте QR-код для настройки кофеварки"},
    {"Adjust Profile", "Правка профиля"},
    {"Brew", "Пролив"},
    {"Off", "Выкл."},
    {"Open WebUI", "Открыть веб-интерфейс"},
    {"Join WiFi", "Подключиться к Wi-Fi"},
    {"Disconnected", "Нет подключения"},
    {"BREW", "Пролив"},
    {"INFUSION", "Предсмачивание"},
    {"Finished", "Пролив завершён"},
    {"Calibrating...", "Калибровка…"},
    {"Updating...", "Обновление…"},
    {"Autotuning...", "Автонастройка…"},
    {"Version mismatch, update display", "Обновите прошивку дисплея"},
    {"Version mismatch, update controller", "Обновите прошивку контроллера"},
    {"Temperature error, restart...", "Ошибка температуры. Перезапустите устройство"},
    {"Unknown error", "Неизвестная ошибка"},
    {"Waiting for controller...", "Ожидание контроллера…"},
    {"Starting...", "Запуск…"},
    {"Pair new controller", "Новый контроллер"},
    {"Looking for a controller...", "Поиск контроллера…"},
    // Warning labels share a 240 px wide, 160 px high box (18 px font) on the brew confirm screen:
    // each must fit one line so several active warnings stay visible. Measure new wording before changing it.
    {"Water tank low", "Мало воды в баке"},
    {"Flush recommended", "Желательна промывка"},
    {"Steam switch is on", "Пар включён"},
    {"Scale not connected", "Весы не подключены"},
    {"Scale battery low", "Весы разряжены"},
    {"Temperature not stable", "Температура не готова"},
    {"Backflush due", "Нужна обр. промывка"},
    {"Descaling due", "Пора удалить накипь"},
};

Settings *settings = nullptr;
lv_event_code_t localeChanged;
bool russian = false;

const Translation *findTranslation(const char *text) {
    for (const auto &entry : translations) {
        if (std::strcmp(text, entry.english) == 0)
            return &entry;
    }
    return nullptr;
}

void updateLocalizedLabel(lv_event_t *event) {
    auto entry = static_cast<const Translation *>(lv_event_get_user_data(event));
    lv_label_set_text_static(lv_event_get_target(event), russian ? entry->russian : entry->english);
}

void updateLanguageButton(lv_event_t *event) {
    lv_label_set_text_static(lv_event_get_target(event), russian ? "English" : "Русский");
}

void refreshLabels(lv_obj_t *object) {
    lv_event_send(object, localeChanged, nullptr);
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(object); ++i)
        refreshLabels(lv_obj_get_child(object, static_cast<int32_t>(i)));
}

void toggleLanguage(lv_event_t *event) {
    russian = !russian;
    settings->setRussianDisplay(russian);
    settings->save(true);
    lv_disp_t *display = lv_obj_get_disp(lv_event_get_target(event));
    for (uint32_t i = 0; i < display->screen_cnt; ++i)
        refreshLabels(display->screens[i]);
}

lv_font_t withFallback(lv_font_t font, const lv_font_t *fallback) {
    font.fallback = fallback;
    return font;
}
} // namespace

extern "C" const lv_font_t gm_display_default_font = withFallback(lv_font_montserrat_14, &gm_ru_font_14);

void gm_display_init_locale(Settings &displaySettings) {
    settings = &displaySettings;
    russian = settings->isRussianDisplay();
    localeChanged = static_cast<lv_event_code_t>(lv_event_register_id());
}

const char *gm_display_tr(const char *text) {
    if (russian) {
        if (const auto *entry = findTranslation(text))
            return entry->russian;
    }
    return text;
}

const char *gm_display_tr_warnings(const char *text, char *buffer, size_t capacity) {
    constexpr char prefix[] = "The following warnings are currently active:\n\n";
    if (!russian || std::strncmp(text, prefix, sizeof(prefix) - 1) != 0)
        return text;
    std::snprintf(buffer, capacity, "Предупреждения:\n\n%s", text + sizeof(prefix) - 1);
    return buffer;
}

const char *gm_display_tr_count(const char *text, char *buffer, size_t capacity) {
    char *suffix;
    long count = std::strtol(text, &suffix, 10);
    if (suffix == text || count < 0)
        return text;
    const bool phases = std::strcmp(suffix, " phases") == 0;
    if (!phases && std::strcmp(suffix, " steps") != 0)
        return text;
    const auto lastTwo = count % 100;
    const auto last = count % 10;
    const bool teens = lastTwo >= 11 && lastTwo <= 14;
    const bool one = last == 1 && !teens;
    const bool few = last >= 2 && last <= 4 && !teens;
    const char *noun;
    if (russian)
        noun = phases ? (one ? "фаза" : few ? "фазы" : "фаз") : (one ? "шаг" : few ? "шага" : "шагов");
    else
        noun = phases ? (count == 1 ? "phase" : "phases") : (count == 1 ? "step" : "steps");
    const int written = std::snprintf(buffer, capacity, "%ld %s", count, noun);
    return written >= 0 && static_cast<size_t>(written) < capacity ? buffer : text;
}

const char *gm_display_tr_units(const char *text, char *buffer, size_t capacity) {
    if (!russian || !capacity)
        return text;
    constexpr Translation units[] = {{"ml/s", "мл/с"}, {"bar", "бар"}, {"g", "г"}, {"s", "с"}};
    size_t written = 0;
    const char *cursor = text;
    while (*cursor) {
        if (written == capacity - 1)
            return text;
        const char byte = *cursor++;
        buffer[written++] = byte;
        if (!std::isdigit(static_cast<unsigned char>(byte)))
            continue;
        const char *unit = *cursor == ' ' ? cursor + 1 : cursor;
        for (const auto &entry : units) {
            const size_t length = std::strlen(entry.english);
            if (std::strncmp(unit, entry.english, length) != 0)
                continue;
            const char following = unit[length];
            if (following && following != ' ' && following != '/' && following != '\n')
                continue;
            const size_t translatedLength = std::strlen(entry.russian);
            if (capacity - written < translatedLength + 2)
                return text;
            buffer[written++] = ' ';
            std::memcpy(buffer + written, entry.russian, translatedLength);
            written += translatedLength;
            cursor = unit + length;
            break;
        }
    }
    buffer[written] = '\0';
    return buffer;
}

const lv_font_t *gm_display_localized_font(const lv_font_t *font) {
    static const lv_font_t medium16 = withFallback(lv_font_montserrat_16, &gm_ru_font_16);
    static const lv_font_t medium18 = withFallback(lv_font_montserrat_18, &gm_ru_font_18);
    static const lv_font_t medium20 = withFallback(lv_font_montserrat_20, &gm_ru_font_20);
    static const lv_font_t medium24 = withFallback(lv_font_montserrat_24, &gm_ru_font_24);
    static const lv_font_t medium34 = withFallback(lv_font_montserrat_34, &gm_ru_font_34);
    static const lv_font_t symbols = withFallback(ui_font_montserrat_symbol, &gm_ru_font_16);
    static const lv_font_t cardTitle = withFallback(ui_font_montserrat_24_accented, &gm_ru_font_24);
    const struct {
        const lv_font_t *original;
        const lv_font_t *localized;
    } fonts[] = {
        {&lv_font_montserrat_14, &gm_display_default_font},
        {&lv_font_montserrat_16, &medium16},
        {&lv_font_montserrat_18, &medium18},
        {&lv_font_montserrat_20, &medium20},
        {&lv_font_montserrat_24, &medium24},
        {&lv_font_montserrat_34, &medium34},
        {&ui_font_montserrat_symbol, &symbols},
        {&ui_font_montserrat_24_accented, &cardTitle},
    };
    for (const auto &entry : fonts) {
        if (font == entry.original)
            return entry.localized;
    }
    return font;
}

void gm_display_set_localized_label(lv_obj_t *label, const char *text) {
    if (const auto *entry = findTranslation(text)) {
        lv_obj_add_event_cb(label, updateLocalizedLabel, localeChanged, const_cast<Translation *>(entry));
        lv_event_send(label, localeChanged, nullptr);
    } else {
        lv_label_set_text_static(label, text);
    }
}

lv_obj_t *gm_display_add_fork_note(lv_obj_t *logo) {
    // Centred under the wordmark rather than aligned to it, so a relabelled note stays centred.
    const auto *image = static_cast<const lv_img_dsc_t *>(lv_img_get_src(logo));
    lv_obj_t *label = lv_label_create(lv_obj_get_parent(logo));
    lv_obj_set_style_text_font(label, gm_display_localized_font(&lv_font_montserrat_16), LV_PART_MAIN);
    lv_obj_set_style_text_opa(label, LV_OPA_60, LV_PART_MAIN);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, lv_obj_get_style_y(logo, LV_PART_MAIN) + image->header.h / 2 + 16);
    gm_display_set_localized_label(label, "fork of GaggiMate");
    return label;
}

void gm_display_add_language_button(lv_obj_t *screen) {
    lv_obj_t *button = lv_btn_create(screen);
    lv_obj_set_size(button, 92, 40);
    lv_obj_align(button, LV_ALIGN_CENTER, 137, 67);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x303638), LV_PART_MAIN);
    lv_obj_set_style_radius(button, 20, LV_PART_MAIN);
    lv_obj_set_ext_click_area(button, 15); // 40 px tall: 30 px on the GUITION panel
    lv_obj_add_event_cb(button, toggleLanguage, LV_EVENT_CLICKED, nullptr);

    lv_obj_t *label = lv_label_create(button);
    lv_obj_set_style_text_color(label, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_text_font(label, gm_display_localized_font(&lv_font_montserrat_16), LV_PART_MAIN);
    lv_obj_add_event_cb(label, updateLanguageButton, localeChanged, nullptr);
    lv_event_send(label, localeChanged, nullptr);
    lv_obj_center(label);
}
