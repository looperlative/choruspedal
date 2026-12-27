#!/usr/bin/env python3
# Copyright (C) 2026 Robert Amstadt
# SPDX-License-Identifier: GPL-3.0-only
"""Render modgui/screenshot-lv2chorus.png and modgui/thumbnail-lv2chorus.png.

The live pedal UI is drawn by the browser from stylesheet-lv2chorus.css - these
two PNGs are only what mod-ui shows in the plugin browser and the pedalboard
constructor, which cannot run CSS. They are generated rather than hand-drawn so
the geometry below can be kept in step with the stylesheet by editing one place.

If modgui:screenshot / modgui:thumbnail are missing, mod-ui falls back to its own
default pedal image (webserver.py, EffectImage.parse_url_path) - so a stale image
here is a cosmetic bug, never a broken plugin.

    python3 tools/make-modgui-images.py

Needs Pillow on the HOST only; nothing generated here is built or run on device.
"""

import os
import sys

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:
    sys.exit("Pillow is required: pip install --user Pillow")

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "modgui")

# Geometry mirrors stylesheet-lv2chorus.css. Supersampled and downscaled at the
# end, because PIL has no antialiased primitives.
SS = 4
W, H = 230, 431

BODY_TOP = (0x5C, 0x6B, 0x78)
BODY_MID = (0x3C, 0x48, 0x54)
BODY_BOT = (0x2B, 0x34, 0x3D)


def lerp(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def body_gradient(draw, w, h):
    """Vertical three-stop gradient, matching the CSS 0% / 46% / 100% stops."""
    for y in range(h):
        t = y / (h - 1)
        if t < 0.46:
            colour = lerp(BODY_TOP, BODY_MID, t / 0.46)
        else:
            colour = lerp(BODY_MID, BODY_BOT, (t - 0.46) / 0.54)
        draw.line([(0, y), (w, y)], fill=colour)


def rounded_mask(w, h, radius):
    mask = Image.new("L", (w, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, w - 1, h - 1], radius, fill=255)
    return mask


def font(size, bold=False):
    """Best-effort system font. Falls back to PIL's bitmap font, which is ugly
    but keeps the script working on a machine with no DejaVu installed."""
    names = (
        ["DejaVuSans-Bold.ttf", "LiberationSans-Bold.ttf"]
        if bold
        else ["DejaVuSans.ttf", "LiberationSans-Regular.ttf"]
    )
    for name in names:
        for root in ("/usr/share/fonts/truetype/dejavu", "/usr/share/fonts/truetype/liberation",
                     "/usr/share/fonts/TTF", "/usr/share/fonts"):
            path = os.path.join(root, name)
            if os.path.exists(path):
                return ImageFont.truetype(path, size)
    try:
        return ImageFont.truetype(names[0], size)
    except OSError:
        return ImageFont.load_default()


def centred(draw, y, text, fnt, fill, w):
    box = draw.textbbox((0, 0), text, font=fnt)
    draw.text(((w - (box[2] - box[0])) / 2 - box[0], y), text, font=fnt, fill=fill)


def knob(draw, cx, cy, r, angle_deg):
    """Chrome cap with a pointer, matching .mod-knob-image + .mod-knob-pointer."""
    import math

    # Drop shadow, then the cap as a light-to-dark vertical ramp of arcs.
    draw.ellipse([cx - r, cy - r + 2 * SS, cx + r, cy + r + 2 * SS], fill=(0x1F, 0x26, 0x2D))
    for i in range(r, 0, -1):
        t = 1 - (i / r)
        draw.ellipse(
            [cx - i, cy - i, cx + i, cy + i],
            fill=lerp((0x59, 0x63, 0x6D), (0xE9, 0xEE, 0xF2), t ** 0.7),
        )

    theta = math.radians(angle_deg - 90)
    x0 = cx + math.cos(theta) * (r * 0.30)
    y0 = cy + math.sin(theta) * (r * 0.30)
    x1 = cx + math.cos(theta) * (r * 0.82)
    y1 = cy + math.sin(theta) * (r * 0.82)
    draw.line([(x0, y0), (x1, y1)], fill=(0x1D, 0x24, 0x2B), width=max(1, round(3 * SS / 2)))


def render():
    w, h = W * SS, H * SS
    img = Image.new("RGB", (w, h), BODY_BOT)
    draw = ImageDraw.Draw(img)

    body_gradient(draw, w, h)

    # Corner screws
    for x in (18 * SS, w - 18 * SS):
        for y in (16 * SS, h - 16 * SS):
            draw.ellipse([x - 4 * SS, y - 4 * SS, x + 4 * SS, y + 4 * SS], fill=(0x1B, 0x21, 0x29))

    # Knob row. Angles are the defaults: Rate 1 Hz on a log 0.1-9 scale sits low,
    # Depth 70 % and Mix 50 % where the stylesheet's -135..+135 sweep puts them.
    import math

    for cx_css, angle in ((41, -135 + 270 * (math.log(1.0 / 0.1) / math.log(9.0 / 0.1))),
                          (115, -135 + 270 * 0.70),
                          (189, -135 + 270 * 0.50)):
        knob(draw, cx_css * SS, 53 * SS, 27 * SS, angle)

    label = font(10 * SS, bold=True)
    for cx_css, text in ((41, "RATE"), (115, "DEPTH"), (189, "MIX")):
        box = draw.textbbox((0, 0), text, font=label)
        draw.text((cx_css * SS - (box[2] - box[0]) / 2, 85 * SS), text,
                  font=label, fill=(0xD8, 0xDE, 0xE3))

    # Brand plate. Unspaced: "LOOPERLATIVE" is twice the character count of the
    # old "PEDALS", and letter-spacing it the way the CSS used to would push the
    # plate to ~206px inside a 230px pedal. Measured 125px of glyphs here.
    brand = font(15 * SS, bold=True)
    text = "LOOPERLATIVE"
    box = draw.textbbox((0, 0), text, font=brand)
    tw, th = box[2] - box[0], box[3] - box[1]
    bx, by = (w - tw) / 2, 142 * SS
    draw.rounded_rectangle(
        [bx - 11 * SS, by - 5 * SS, bx + tw + 11 * SS, by + th + 8 * SS],
        9 * SS, outline=(0x9A, 0xA6, 0xB0), width=2 * SS,
    )
    draw.text((bx - box[0], by - box[1]), text, font=brand, fill=(0xB8, 0xC2, 0xCA))

    # Bypass light, lit
    draw.ellipse([w / 2 - 7 * SS, 205 * SS, w / 2 + 7 * SS, 219 * SS], fill=(0xE8, 0x3B, 0x3B))
    draw.ellipse([w / 2 - 3 * SS, 208 * SS, w / 2 + 3 * SS, 214 * SS], fill=(0xFF, 0xB0, 0xB0))

    # Footswitch
    fx, fy, fr = w / 2, 303 * SS, 33 * SS
    draw.ellipse([fx - fr, fy - fr, fx + fr, fy + fr], fill=(0x20, 0x27, 0x2E))
    draw.ellipse([fx - fr + 5 * SS, fy - fr + 4 * SS, fx + fr - 5 * SS, fy + fr - 6 * SS],
                 fill=(0x8D, 0x98, 0xA2))
    draw.ellipse([fx - fr + 11 * SS, fy - fr + 9 * SS, fx + fr - 11 * SS, fy + fr - 13 * SS],
                 fill=(0xC6, 0xCE, 0xD4))

    centred(draw, 348 * SS, "Chorus", font(20 * SS), (0xF2, 0xF5, 0xF7), w)

    img = img.resize((W, H), Image.LANCZOS)
    img = img.convert("RGBA")
    img.putalpha(rounded_mask(W, H, 16))
    return img


def main():
    os.makedirs(OUT, exist_ok=True)
    shot = render()

    screenshot = os.path.join(OUT, "screenshot-lv2chorus.png")
    thumbnail = os.path.join(OUT, "thumbnail-lv2chorus.png")

    shot.save(screenshot)
    # 64px tall, same aspect - the size mod-ui's own default thumbnail uses.
    shot.resize((round(W * 64 / H), 64), Image.LANCZOS).save(thumbnail)

    for path in (screenshot, thumbnail):
        print("  wrote %s (%d bytes)" % (os.path.relpath(path, HERE), os.path.getsize(path)))


if __name__ == "__main__":
    main()
