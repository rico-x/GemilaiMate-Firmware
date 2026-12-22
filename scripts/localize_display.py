#!/usr/bin/env python3
"""Apply the GemilaiMate localization hooks after exporting EEZ Studio screens."""
import argparse
from pathlib import Path
import re

SCREENS = Path(__file__).resolve().parents[1] / "src/display/ui/default/eez/screens.c"
FONT_HOOK = """#include "../i18n/DisplayLocale.h"

// Keep the generated screen layout and apply glyph fallback to its fonts.
#define lv_obj_set_style_text_font(obj, font, selector) \\
    lv_obj_set_style_text_font((obj), gm_display_localized_font(font), (selector))
"""
STATIC_TEXT = (
    "Selected profile", "Confirm", "Steam", "Water", "Grind", "Network", "Version", "Welcome to",
    "Scan the QR Code to start setting up your machine", "Pair new controller",
)
UNIT_LABELS = (
    "objects.weight_label", "objects.target_weight_1", "objects.process_volume", "objects.target_weight_2",
    "objects.phase_progress", "objects.phase_progress_chart", "objects.process_volume_1",
    "objects.chart_legend_pressure", "objects.chart_legend_flow", "objects.chart_legend_weight",
    "objects.obj18", "objects.target_duration3_1", "objects.obj30", "objects.obj34",
    "((lv_obj_t **)&objects)[startWidgetIndex + 7]",  # pressureText inside the shared dials widget
)


def replace_once(text, source, replacement):
    if text.count(replacement) == 1:
        return text
    if text.count(source) != 1:
        raise ValueError(f"expected a single EEZ anchor for {source!r}")
    return text.replace(source, replacement, 1)


def label_hook(text, target, function, capacity=None):
    anchor = f"        const char *cur_val = lv_label_get_text({target});"
    if text.count(anchor) != 1:
        raise ValueError(f"expected a single EEZ label for {target}")
    start = text.rfind("    {\n", 0, text.index(anchor))
    end = text.index(anchor)
    block = text[start:end]
    if f" = {function}(" in block:
        return text
    match = re.fullmatch(r"    \{\n        const char \*new_val = (evalTextProperty\([^\n]*\));\n", block)
    if not match:
        raise ValueError(f"unrecognized EEZ label expression for {target}")
    expression = match[1]
    if capacity:
        comment = ""
        if function == "gm_display_tr_warnings":
            comment = "        // Static: keeps the buffer off the ~6 KB UI task stack; lv_label_set_text copies it.\n"
        assignment = (
            comment +
            f"        static char localized[{capacity}];\n"
            f"        const char *new_val = {function}(\n"
            f"            {expression}, localized, sizeof(localized));\n"
        )
    else:
        assignment = f"        const char *new_val = {function}({expression});\n"
    return text[:start] + "    {\n" + assignment + text[end:]


def localize(text):
    text = replace_once(text, '#include "vars.h"\n', '#include "vars.h"\n' + FONT_HOOK)
    for label in STATIC_TEXT:
        text = replace_once(text, f'lv_label_set_text_static(obj, "{label}");',
                            f'gm_display_set_localized_label(obj, "{label}");')
    for screen in ("info_screen", "welcome_screen"):
        anchor = f"    tick_screen_{screen}();\n}}"
        text = replace_once(text, anchor, f"    gm_display_add_language_button(objects.{screen});\n{anchor}")
    for target in ("objects.obj6", "objects.target_temp2", "objects.obj24"):
        text = label_hook(text, target, "gm_display_tr")
    text = label_hook(text, "objects.obj12", "gm_display_tr_warnings", 640)
    for target in ("objects.obj31", "objects.obj32"):
        text = label_hook(text, target, "gm_display_tr_count", 32)
    for target in UNIT_LABELS:
        text = label_hook(text, target, "gm_display_tr_units", 64)
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", type=Path, default=SCREENS)
    parser.add_argument("--check", action="store_true", help="fail if the file needs localization")
    args = parser.parse_args()
    original = args.input.read_text(encoding="utf-8")
    try:
        localized = localize(original)
    except ValueError as error:
        parser.exit(1, f"Display localization: {error}. Review scripts/localize_display.py after the EEZ export.\n")
    if localized != original:
        if args.check:
            parser.exit(1, "Apply the EEZ localization with python3 scripts/localize_display.py\n")
        args.input.write_text(localized, encoding="utf-8")


if __name__ == "__main__":
    main()
