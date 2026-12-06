#!/usr/bin/env python3
#
# Checks the Russian display localization (see docs/development.md, «Русский язык»).
#
# EEZ Studio regenerates src/display/ui/default/eez/screens.c and silently drops the hand-applied
# localization hooks, and lv_font_conv only renders the code points listed in build_ru_fonts.sh.
# Runs standalone (`python3 scripts/check_display_i18n.py`) and as a PlatformIO pre-build hook,
# so a lost hook or a translation glyph missing from every display font fails the build.
#
import os
import re
import sys

# Code points of LVGL's built-in Montserrat fonts (lv_font_montserrat_*), the primary display fonts.
BUILTIN = set(range(0x20, 0x7F)) | {0xB0, 0x2022}
RU_SIZES = (14, 16, 18, 20, 24, 34)


def project_dir():
    try:
        Import("env")  # noqa: F821 -- provided by PlatformIO/SCons
        return env["PROJECT_DIR"]  # noqa: F821
    except NameError:
        return os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def font_code_points(path):
    """Code points covered by an lv_font_conv output file."""
    text = open(path, encoding="utf-8").read()
    lists = {name: [int(v, 16) for v in re.findall(r"0x[0-9a-fA-F]+", body)]
             for name, body in re.findall(r"static const uint16_t (unicode_list_\d+)\[\] = \{([^}]*)\}", text)}
    points = set()
    for start, length, unicode_list in re.findall(
            r"\.range_start = (\d+), \.range_length = (\d+),.*?\.unicode_list = (\w+)", text, re.S):
        start, length = int(start), int(length)
        if unicode_list == "NULL":
            points |= set(range(start, start + length))
        else:
            points |= {start + offset for offset in lists[unicode_list]}
    return points


def check(root):
    errors = []
    i18n = os.path.join(root, "src/display/ui/default/i18n")
    locale = open(os.path.join(i18n, "DisplayLocale.cpp"), encoding="utf-8").read()
    screens = open(os.path.join(root, "src/display/ui/default/eez/screens.c"), encoding="utf-8").read()

    # Every glyph of every non-ASCII literal must exist in each Cyrillic fallback size or the built-in font.
    literals = [s for s in re.findall(r'"((?:[^"\\\n]|\\.)*)"', locale) if any(ord(c) > 0x7E for c in s)]
    used = {ord(c) for s in literals for c in s if c not in "\\n"}
    for size in RU_SIZES:
        missing = sorted(used - BUILTIN - font_code_points(os.path.join(i18n, f"fonts/gm_ru_font_{size}.c")))
        if missing:
            errors.append(f"gm_ru_font_{size}.c lacks " + ", ".join(f"U+{cp:04X} {chr(cp)!r}" for cp in missing)
                          + " -- add the range to scripts/build_ru_fonts.sh and regenerate")

    # Hooks in the generated screens.
    required = {
        '#include "../i18n/DisplayLocale.h"': 1,
        "#define lv_obj_set_style_text_font(obj, font, selector)": 1,
        "gm_display_add_language_button(objects.welcome_screen)": 1,
        "gm_display_add_language_button(objects.info_screen)": 1,
        "gm_display_tr_warnings(": 1,
        "gm_display_tr_count(": 2,
        "gm_display_tr(evalTextProperty(": 3,
        "gm_display_set_localized_label(obj, ": 9,
    }
    for snippet, count in required.items():
        found = screens.count(snippet)
        if found < count:
            errors.append(f"screens.c: expected {count}x `{snippet}`, found {found}")
    for english, _ in re.findall(r'\{"([^"]*)", "([^"]*)"\}', locale):
        if f'lv_label_set_text_static(obj, "{english}")' in screens:
            errors.append(f'screens.c: "{english}" is static again -- use gm_display_set_localized_label')
    return errors


errors = check(project_dir())
if errors:
    print("Display localization check failed (EEZ regeneration or font generator?):", file=sys.stderr)
    for error in errors:
        print("  - " + error, file=sys.stderr)
    sys.exit(1)
