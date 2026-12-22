#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow==11.3.0"]
# ///
"""Draws the app icon in every size iOS and Android need (SPEC-APP SR2).

    ./tool/make_icons.py            writes into ios/ and android/
    ./tool/make_icons.py --preview FILE.png
    ./tool/make_icons.py --proposal FILE.png    the current icon next to a boombox variant that is not in use

The picture: the badge's two LED sticks of 8 pixels, both showing the same level, on black.
"""
import json
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
BG, ACCENT, TEXT, UNLIT = (0, 0, 0), (0xFF, 0x5A, 0x1F), (0xF4, 0xF1, 0xEA), (0x24, 0x24, 0x24)

# Geometry on a 1024 canvas.
PIXELS = 8
PIXEL_W, PIXEL_H, GAP, STICK_GAP, RADIUS = 236, 74, 24, 72, 26
LIT = 5        # from the bottom
PEAK = 6       # index from the bottom of the peak pixel
WIDTH = 2 * PIXEL_W + STICK_GAP
HEIGHT = PIXELS * PIXEL_H + (PIXELS - 1) * GAP


def pixels():
    """(x, y, colour) of every LED on the 1024 canvas, from the bottom up."""
    left, bottom = (1024 - WIDTH) / 2, (1024 + HEIGHT) / 2
    for i in range(PIXELS):
        y = bottom - PIXEL_H - i * (PIXEL_H + GAP)
        colour = ACCENT if i < LIT else TEXT if i == PEAK else UNLIT
        for stick in range(2):
            yield left + stick * (PIXEL_W + STICK_GAP), y, colour


def draw(size: int) -> Image.Image:
    """Opaque RGB: the App Store refuses icons with an alpha channel."""
    s = 2048  # drawn large, then scaled down
    k = s / 1024

    def layer(which):
        image = Image.new("RGB", (s, s), BG)
        d = ImageDraw.Draw(image)
        for x, y, c in pixels():
            if which(c):
                d.rounded_rectangle([x * k, y * k, (x + PIXEL_W) * k, (y + PIXEL_H) * k], RADIUS * k, fill=c)
        return image

    glow = layer(lambda c: c != UNLIT).filter(ImageFilter.GaussianBlur(34 * k)).point(lambda v: int(v * 0.5))
    image = glow
    d = ImageDraw.Draw(image)
    for x, y, c in pixels():
        d.rounded_rectangle([x * k, y * k, (x + PIXEL_W) * k, (y + PIXEL_H) * k], RADIUS * k, fill=c)
    return image.resize((size, size), Image.LANCZOS)


def boombox(size: int) -> Image.Image:
    """A proposal: the badge's silhouette, with only what survives at 29 px."""
    s, big = 2048, 2048 / 1024
    green, dark, yellow, cone = (0x2B, 0x7F, 0x48), (0x0C, 0x0C, 0x0D), (0xE3, 0xBE, 0x3A), (0x2A, 0x2A, 0x2D)
    glow = Image.new("RGB", (s, s), BG)
    image = Image.new("RGB", (s, s), BG)

    def box(target, l, t, r, b, radius, fill):
        ImageDraw.Draw(target).rounded_rectangle([v * big for v in (l, t, r, b)], radius * big, fill=fill)

    def disc(x, y, r, fill):
        ImageDraw.Draw(image).ellipse([v * big for v in (x - r, y - r, x + r, y + r)], fill=fill)

    leds = [(x, 424 + i * 50, UNLIT if i == 0 else TEXT if i == 1 else ACCENT) for x in (112, 862) for i in range(8)]
    box(image, 312, 196, 712, 480, 36, green)      # handle
    box(image, 372, 262, 652, 372, 12, BG)
    box(image, 88, 372, 936, 836, 44, green)       # board
    for left in (174, 634):                        # speakers
        box(image, left, 396, left + 216, 812, 34, dark)
        for y in (504, 704):
            disc(left + 108, y, 84, cone)
            disc(left + 108, y, 36, dark)
    for i in range(3):                             # pads
        disc(452 + i * 60, 426, 20, (0x9A, 0xD7, 0xAE))
    box(image, 406, 600, 618, 780, 18, yellow)     # cassette
    box(image, 428, 630, 596, 710, 10, dark)
    for x in (470, 554):
        disc(x, 670, 26, yellow)
        disc(x, 670, 13, dark)
    box(image, 428, 728, 596, 762, 6, TEXT)
    for x, y, c in leds:
        if c != UNLIT:
            box(glow, x, y, x + 50, y + 40, 12, c)
    halo = glow.filter(ImageFilter.GaussianBlur(26 * big)).point(lambda v: int(v * 0.7))
    image = ImageChops.add(image, halo)
    for x, y, c in leds:
        box(image, x, y, x + 50, y + 40, 12, c)
    return image.resize((size, size), Image.LANCZOS)


def proposal(path: str) -> None:
    """Both icons with the rounded corners a phone gives them, at the sizes people see."""
    sheet = Image.new("RGB", (1240, 700), (0x3A, 0x3A, 0x3E))
    for left, picture in ((60, draw), (660, boombox)):
        x = left
        for size, y in ((520, 40), (120, 0), (80, 0), (58, 0), (40, 0)):
            mask = Image.new("L", (size * 4, size * 4), 0)
            ImageDraw.Draw(mask).rounded_rectangle([0, 0, size * 4 - 1, size * 4 - 1], size * 4 * 0.225, fill=255)
            top = y or 628 - size // 2
            sheet.paste(picture(size), (x, top), mask.resize((size, size), Image.LANCZOS))
            if not y:
                x += size + 40
    sheet.save(path)


def vector(monochrome: bool) -> str:
    """An Android vector drawable for the adaptive icon: 108 dp, the picture inside the 66 dp safe circle."""
    half_diagonal = (WIDTH ** 2 + HEIGHT ** 2) ** 0.5 / 2
    scale = 32.5 / half_diagonal
    paths = []
    for x, y, c in pixels():
        px, py = 54 + (x - 512) * scale, 54 + (y - 512) * scale
        w, h, r = PIXEL_W * scale, PIXEL_H * scale, RADIUS * scale
        data = (f"M{px + r:.2f},{py:.2f}h{w - 2 * r:.2f}a{r:.2f},{r:.2f} 0 0 1 {r:.2f},{r:.2f}v{h - 2 * r:.2f}"
                f"a{r:.2f},{r:.2f} 0 0 1 -{r:.2f},{r:.2f}h-{w - 2 * r:.2f}a{r:.2f},{r:.2f} 0 0 1 -{r:.2f},-{r:.2f}"
                f"v-{h - 2 * r:.2f}a{r:.2f},{r:.2f} 0 0 1 {r:.2f},-{r:.2f}z")
        colour = "#FFFFFF" if monochrome else "#%02X%02X%02X" % c
        alpha = ' android:fillAlpha="0.3"' if monochrome and c == UNLIT else ""
        paths.append(f'    <path android:fillColor="{colour}"{alpha}\n        android:pathData="{data}" />')
    return ('<?xml version="1.0" encoding="utf-8"?>\n<!-- Written by tool/make_icons.py -->\n'
            '<vector xmlns:android="http://schemas.android.com/apk/res/android"\n'
            '    android:width="108dp" android:height="108dp"\n'
            '    android:viewportWidth="108" android:viewportHeight="108">\n' + "\n".join(paths) + "\n</vector>\n")


def main() -> None:
    if len(sys.argv) == 3 and sys.argv[1] == "--preview":
        sheet = Image.new("RGB", (1024 + 40 + 180, 1024), (90, 90, 90))
        sheet.paste(draw(1024), (0, 0))
        y = 0
        for size in (180, 120, 80, 58, 40, 29, 20):
            sheet.paste(draw(size), (1064, y))
            y += size + 24
        sheet.save(sys.argv[2])
        return

    if len(sys.argv) == 3 and sys.argv[1] == "--proposal":
        proposal(sys.argv[2])
        return

    ios = ROOT / "ios/Runner/Assets.xcassets/AppIcon.appiconset"
    for entry in json.loads((ios / "Contents.json").read_text())["images"]:
        points, scale = float(entry["size"].split("x")[0]), int(entry["scale"][0])
        draw(round(points * scale)).save(ios / entry["filename"], optimize=True)

    res = ROOT / "android/app/src/main/res"
    for density, size in {"mdpi": 48, "hdpi": 72, "xhdpi": 96, "xxhdpi": 144, "xxxhdpi": 192}.items():
        draw(size).save(res / f"mipmap-{density}/ic_launcher.png", optimize=True)
    (res / "drawable/ic_launcher_foreground.xml").write_text(vector(monochrome=False))
    (res / "drawable/ic_launcher_monochrome.xml").write_text(vector(monochrome=True))


if __name__ == "__main__":
    main()
