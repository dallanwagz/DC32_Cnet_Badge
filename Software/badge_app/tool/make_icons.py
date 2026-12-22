#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow==11.3.0"]
# ///
"""Draws the app icon in every size iOS and Android need (SPEC-APP SR2).

    ./tool/make_icons.py            writes into ios/ and android/
    ./tool/make_icons.py --preview FILE.png

The picture: the badge's two LED sticks of 8 pixels, both showing the same level, on black.
"""
import json
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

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
