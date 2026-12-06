#pragma once

#include <lvgl.h>
#include <stddef.h>

#ifdef __cplusplus
class Settings;
void gm_display_init_locale(Settings &settings);

extern "C" {
#endif

const char *gm_display_tr(const char *text);
const char *gm_display_tr_warnings(const char *text, char *buffer, size_t capacity);
const char *gm_display_tr_count(const char *text, char *buffer, size_t capacity);
const char *gm_display_tr_units(const char *text, char *buffer, size_t capacity);
const lv_font_t *gm_display_localized_font(const lv_font_t *font);
void gm_display_set_localized_label(lv_obj_t *label, const char *text);
void gm_display_add_language_button(lv_obj_t *screen);

#ifdef __cplusplus
}
#endif
