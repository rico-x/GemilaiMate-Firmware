#!/usr/bin/env python3
"""Render the GemilaiMate wordmark for the display (standby and welcome screens).

Writes the bitmap into the EEZ project, eez-ui/icons/logo.png and the generated LVGL image, so a later EEZ
export keeps the same logo. Needs Pillow; the font is the pinned Montserrat used by build_ru_fonts.sh.
"""
import argparse
import base64
import hashlib
import io
import re
import tempfile
import urllib.request
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
PROJECT = ROOT / "eez-ui/gaggimate.eez-project"
ICON = ROOT / "eez-ui/icons/logo.png"
IMAGE = ROOT / "src/display/ui/default/eez/images/ui_image_logo.c"
FONT_URL = ("https://raw.githubusercontent.com/google/fonts/4662aa00aa3cbe69de11428b65ead922c2ab9683"
            "/ofl/montserrat/Montserrat%5Bwght%5D.ttf")
FONT_SHA256 = "0f7b311b2f3279e4eef9b2f968bcdbab6e28f4daeb1f049f4f278a902bcd82f7"

# Same look as the GaggiMate wordmark: a medium first word, a light "MATE", tight tracking.
PARTS = (("GEMILAI", 500), ("MATE", 300))
CAP_HEIGHT = 40  # px; keeps the wordmark well inside the round panel on the welcome screen
TRACKING = -0.06  # of the font size, between glyphs
MARGIN = 3


def load_font(path):
    data = Path(path).read_bytes() if path else urllib.request.urlopen(FONT_URL, timeout=60).read()
    if hashlib.sha256(data).hexdigest() != FONT_SHA256:
        raise SystemExit("Unexpected Montserrat font, pass the pinned Montserrat[wght].ttf")
    file = tempfile.NamedTemporaryFile(suffix=".ttf", delete=False)
    file.write(data)
    file.close()
    return file.name


def render(font_path):
    def font(weight, size):
        result = ImageFont.truetype(font_path, size)
        result.set_variation_by_axes([weight])
        return result

    # Size the font so the capitals are CAP_HEIGHT pixels tall.
    probe = font(500, 100).getbbox("H")
    size = round(100 * CAP_HEIGHT / (probe[3] - probe[1]))
    glyphs = [(char, font(weight, size)) for word, weight in PARTS for char in word]
    top = min(f.getbbox(c)[1] for c, f in glyphs)
    bottom = max(f.getbbox(c)[3] for c, f in glyphs)
    width = sum(f.getlength(c) for c, f in glyphs) + TRACKING * size * (len(glyphs) - 1)
    image = Image.new("L", (round(width) + 2 * MARGIN, bottom - top + 2 * MARGIN), 0)
    draw = ImageDraw.Draw(image)
    x = MARGIN
    for char, glyph in glyphs:
        draw.text((x, MARGIN - top), char, font=glyph, fill=255)
        x += glyph.getlength(char) + TRACKING * size
    left, _, right, _ = image.getbbox()
    return image.crop((left - MARGIN, 0, right + MARGIN, image.height))


def png(alpha):
    rgba = Image.new("RGBA", alpha.size, (0, 0, 0, 0))
    rgba.putalpha(alpha)
    buffer = io.BytesIO()
    rgba.save(buffer, format="PNG", optimize=True)
    return buffer.getvalue()


def lvgl_image(alpha, original):
    data = alpha.tobytes()
    rows = [", ".join(f"0x{byte:02x}" for byte in data[i:i + 21]) for i in range(0, len(data), 21)]
    body = "".join(f"    {row},\n" for row in rows)
    start = original.index("img_logo_map[] = {\n") + len("img_logo_map[] = {\n")
    end = original.index("};\n", start)
    text = original[:start] + body + original[end:]
    text = re.sub(r"\.header\.w = \d+", f".header.w = {alpha.width}", text)
    text = re.sub(r"\.header\.h = \d+", f".header.h = {alpha.height}", text)
    return re.sub(r"\.data_size = \d+", f".data_size = {len(data)}", text)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--font", help="local copy of the pinned Montserrat[wght].ttf (downloaded otherwise)")
    parser.add_argument("--preview", type=Path, help="also save a preview PNG here")
    args = parser.parse_args()
    alpha = render(load_font(args.font))
    encoded = png(alpha)

    project = PROJECT.read_text(encoding="utf-8")
    pattern = re.compile(r'("name": "logo",\s*"image": "data:image/png;base64,)[^"]*(")')
    if len(pattern.findall(project)) != 1:
        raise SystemExit("Cannot find the logo bitmap in the EEZ project")
    project = pattern.sub(lambda m: m.group(1) + base64.b64encode(encoded).decode() + m.group(2), project)
    PROJECT.write_text(project, encoding="utf-8")
    ICON.write_bytes(encoded)
    IMAGE.write_text(lvgl_image(alpha, IMAGE.read_text(encoding="utf-8")), encoding="utf-8")
    if args.preview:
        args.preview.write_bytes(encoded)
    print(f"Logo {alpha.width}x{alpha.height}")


if __name__ == "__main__":
    main()
