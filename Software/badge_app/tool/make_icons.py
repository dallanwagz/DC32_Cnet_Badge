#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow==11.3.0"]
# ///
"""Draws the app icon in every size iOS and Android need (SPEC-APP SR2).

    ./tool/make_icons.py                     writes into ios/ and android/
    ./tool/make_icons.py --preview FILE.png  the icon at several sizes and under Android's masks

The picture: the badge, a green boombox with its LEDs lit, on black. Below 64 px a simpler drawing with fewer and
larger parts is used. Every file comes from the shapes below.
"""
import json
import math
import re
import sys
from pathlib import Path
from typing import NamedTuple

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent
BLACK, ACCENT, TEXT, UNLIT = (0, 0, 0), (0xFF, 0x5A, 0x1F), (0xF4, 0xF1, 0xEA), (0x24, 0x24, 0x24)
GREEN, DARK, CONE = (0x2B, 0x7F, 0x48), (0x0C, 0x0C, 0x0D), (0x2A, 0x2A, 0x2D)
YELLOW, PAD = (0xE3, 0xBE, 0x3A), (0x9A, 0xD7, 0xAE)
SIMPLE_BELOW = 64  # px
SAFE_RADIUS = 33   # dp, of Android's 108 dp canvas


class Box(NamedTuple):
    left: float
    top: float
    right: float
    bottom: float
    radius: float
    colour: tuple
    glows: bool = False


def disc(x, y, r, colour):
    return Box(x - r, y - r, x + r, y + r, r, colour)


# ---------------------------------------------------------------------------------------------------------------------
# The drawings, on a 1024 canvas, from back to front
# ---------------------------------------------------------------------------------------------------------------------

def detailed():
    yield Box(312, 196, 712, 480, 36, GREEN)  # handle
    yield Box(372, 262, 652, 372, 12, BLACK)
    yield Box(88, 372, 936, 836, 44, GREEN)   # board
    for left in (174, 634):                   # speakers
        yield Box(left, 396, left + 216, 812, 34, DARK)
        for y in (504, 704):
            yield disc(left + 108, y, 84, CONE)
            yield disc(left + 108, y, 36, DARK)
    for i in range(3):                        # pads
        yield disc(452 + i * 60, 426, 20, PAD)
    yield Box(406, 600, 618, 780, 18, YELLOW)  # cassette
    yield Box(428, 630, 596, 710, 10, DARK)
    for x in (470, 554):
        yield disc(x, 670, 26, YELLOW)
        yield disc(x, 670, 13, DARK)
    yield Box(428, 728, 596, 762, 6, TEXT)
    for x in (112, 862):                      # LEDs: a peak above a bar, pixel 0 at the top
        for i in range(8):
            colour = UNLIT if i == 0 else TEXT if i == 1 else ACCENT
            yield Box(x, 424 + i * 50, x + 50, 464 + i * 50, 12, colour, glows=i > 0)


def simple():
    yield Box(262, 140, 762, 480, 60, GREEN)
    yield Box(362, 240, 662, 342, 10, BLACK)
    yield Box(36, 342, 988, 884, 60, GREEN)
    for x in (300, 724):
        yield disc(x, 488, 112, DARK)
        yield disc(x, 738, 112, DARK)
    yield Box(434, 590, 590, 800, 16, YELLOW)
    yield Box(434, 650, 590, 720, 0, DARK)
    for x in (76, 868):
        yield Box(x, 400, x + 80, 490, 14, TEXT, glows=True)
        yield Box(x, 520, x + 80, 826, 14, ACCENT, glows=True)


# ---------------------------------------------------------------------------------------------------------------------
# PNG files
# ---------------------------------------------------------------------------------------------------------------------

def paint(shapes, scale=2.0) -> Image.Image:
    """Opaque RGB: the App Store refuses icons with an alpha channel."""
    side = round(1024 * scale)

    def fill(image, s):
        ImageDraw.Draw(image).rounded_rectangle(
            [s.left * scale, s.top * scale, s.right * scale, s.bottom * scale], s.radius * scale, fill=s.colour)

    image, lights = Image.new("RGB", (side, side), BLACK), Image.new("RGB", (side, side), BLACK)
    for s in shapes:
        fill(lights if s.glows else image, s)
    halo = lights.filter(ImageFilter.GaussianBlur(26 * scale)).point(lambda v: int(v * 0.7))
    image = ImageChops.add(image, halo)
    for s in shapes:
        if s.glows:
            fill(image, s)
    return image


def icon(size: int) -> Image.Image:
    shapes = list(simple() if size < SIMPLE_BELOW else detailed())
    return paint(shapes).resize((size, size), Image.LANCZOS)


# ---------------------------------------------------------------------------------------------------------------------
# Android vectors: 108 dp, the picture inside the safe circle
# ---------------------------------------------------------------------------------------------------------------------

def reach(shapes, cy):
    """The largest distance of any shape from (512, cy), corners rounded."""
    far = 0
    for s in shapes:
        for x in (s.left + s.radius, s.right - s.radius):
            for y in (s.top + s.radius, s.bottom - s.radius):
                far = max(far, math.hypot(x - 512, y - cy) + s.radius)
    return far


def placement():
    """Centre and scale that make the boombox as large as the safe circle allows."""
    shapes = list(detailed())
    cy = min(range(400, 640), key=lambda y: reach(shapes, y))
    scale = (SAFE_RADIUS - 0.25) / reach(shapes, cy)
    assert reach(shapes, cy) * scale <= SAFE_RADIUS
    return cy, scale


class Path108:
    """Path data in dp, from positions on the 1024 canvas."""

    def __init__(self):
        self.cy, self.k = placement()

    def at(self, x, y):
        return f"{54 + (x - 512) * self.k:.2f},{54 + (y - self.cy) * self.k:.2f}"

    def box(self, s) -> str:
        r = s.radius * self.k
        arc = f"A{r:.2f},{r:.2f} 0 0 1 "
        return (f"M{self.at(s.left + s.radius, s.top)}L{self.at(s.right - s.radius, s.top)}"
                f"{arc}{self.at(s.right, s.top + s.radius)}L{self.at(s.right, s.bottom - s.radius)}"
                f"{arc}{self.at(s.right - s.radius, s.bottom)}L{self.at(s.left + s.radius, s.bottom)}"
                f"{arc}{self.at(s.left, s.bottom - s.radius)}L{self.at(s.left, s.top + s.radius)}"
                f"{arc}{self.at(s.left + s.radius, s.top)}Z")

    def silhouette(self) -> str:
        """Handle and board as one outline, with holes for the grip, the drivers, the LEDs and the cassette."""
        def corner(x, y, r):
            return f"A{r * self.k:.2f},{r * self.k:.2f} 0 0 1 {self.at(x, y)}"

        outline = (f"M{self.at(132, 372)}L{self.at(312, 372)}L{self.at(312, 232)}{corner(348, 196, 36)}"
                   f"L{self.at(676, 196)}{corner(712, 232, 36)}L{self.at(712, 372)}L{self.at(892, 372)}"
                   f"{corner(936, 416, 44)}L{self.at(936, 792)}{corner(892, 836, 44)}L{self.at(132, 836)}"
                   f"{corner(88, 792, 44)}L{self.at(88, 416)}{corner(132, 372, 44)}Z")
        cut = [Box(384, 268, 640, 372, 12, None)]
        for x in (282, 742):
            for y in (494, 714):
                cut += [disc(x, y, 92, None), disc(x, y, 40, None)]  # the inner one is filled again
        cut += [Box(x, 424, x + 44, 784, 14, None) for x in (120, 860)]
        cut += [Box(412, 610, 612, 750, 16, None), disc(466, 680, 30, None), disc(558, 680, 30, None)]
        return outline + "".join(self.box(s) for s in cut)


def drawable(paths) -> str:
    return ('<?xml version="1.0" encoding="utf-8"?>\n<!-- Written by tool/make_icons.py -->\n'
            '<vector xmlns:android="http://schemas.android.com/apk/res/android"\n'
            '    android:width="108dp" android:height="108dp"\n'
            '    android:viewportWidth="108" android:viewportHeight="108">\n' + "\n".join(paths) + "\n</vector>\n")


def foreground() -> str:
    p = Path108()
    return drawable(f'    <path android:fillColor="#{"%02X%02X%02X" % s.colour}"\n        android:pathData="{p.box(s)}" />'
                    for s in detailed())


def monochrome() -> str:
    return drawable([f'    <path android:fillColor="#FFFFFF" android:fillType="evenOdd"\n'
                     f'        android:pathData="{Path108().silhouette()}" />'])


# ---------------------------------------------------------------------------------------------------------------------
# Preview
# ---------------------------------------------------------------------------------------------------------------------

def render(xml: str, side: int) -> Image.Image:
    """A drawable written above, as an RGBA picture of [side] px. Reads the finished text, so it shows what ships."""
    big = side * 4
    k = big / 108
    image = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    for colour, data in re.findall(r'fillColor="(#\w{6})".*?pathData="([^"]*)"', xml, re.S):
        mask = Image.new("1", (big, big), 0)
        for contour in data.split("Z")[:-1]:
            points = []
            for command, args in re.findall(r"([MLA])([^MLA]*)", contour):
                n = [float(v) for v in re.split(r"[ ,]", args.strip())]
                end = (n[-2], n[-1])
                if command == "A" and n[0] > 0:
                    points += quarter(points[-1], end, n[0])
                points.append(end)
            one = Image.new("1", (big, big), 0)
            ImageDraw.Draw(one).polygon([(x * k, y * k) for x, y in points], fill=1)
            mask = ImageChops.logical_xor(mask, one)
        image.paste(Image.new("RGBA", (big, big), colour), (0, 0), mask)
    return image.resize((side, side), Image.LANCZOS)


def quarter(a, b, r):
    """Points of a clockwise quarter circle from a to b."""
    mx, my = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2
    cx, cy = mx - (b[1] - a[1]) / 2, my + (b[0] - a[0]) / 2
    start = math.atan2(a[1] - cy, a[0] - cx)
    return [(cx + r * math.cos(start + i * math.pi / 32), cy + r * math.sin(start + i * math.pi / 32))
            for i in range(1, 16)]


def preview(path: str) -> None:
    sheet = Image.new("RGB", (1240, 1180), (0x3A, 0x3A, 0x3E))
    d = ImageDraw.Draw(sheet)
    font = ImageFont.truetype(str(ROOT / "assets/fonts/Inter-400.ttf"), 19)

    def label(x, y, text):
        d.text((x, y), text, font=font, fill=TEXT)

    def cut(image, radius):
        w = image.width
        mask = Image.new("L", (w * 4, w * 4), 0)
        ImageDraw.Draw(mask).rounded_rectangle([0, 0, w * 4 - 1, w * 4 - 1], w * 4 * radius, fill=255)
        return mask.resize((w, w), Image.LANCZOS)

    def put(image, x, y, radius=0.225):
        sheet.paste(image, (x, y), cut(image, radius))

    label(40, 24, "iOS, 1024 px")
    put(icon(1024).resize((440, 440), Image.LANCZOS), 40, 60)
    label(520, 24, "Real size in px: 180, 120, 87, 80, then the simple drawing: 60, 58, 40, 29, 20")
    x = 520
    for size in (180, 120, 87, 80):
        put(icon(size), x, 60)
        x += size + 24
    x = 520
    for size in (60, 58, 40, 29, 20):
        put(icon(size), x, 262)
        x += size + 24
    label(520, 340, "40, 29 and 20 px, enlarged")
    x = 520
    for size in (40, 29, 20):
        put(icon(size).resize((130, 130), Image.NEAREST), x, 370)
        x += 154

    side = 324  # 108 dp at 3 px each; launchers show the middle 72 dp
    layer = Image.new("RGBA", (side, side), BLACK + (255,))
    layer.alpha_composite(render(foreground(), side))
    window = (54, 54, side - 54, side - 54)
    shown = layer.convert("RGB").crop(window)
    label(40, 536, "Android adaptive icon: circle, squircle, rounded square, square")
    for i, radius in enumerate((0.5, 0.36, 0.2, 0)):
        put(shown, 40 + i * 240, 572, radius)
    label(1000, 536, "Safe zone, 66 dp")
    guide = layer.convert("RGB")
    ImageDraw.Draw(guide).ellipse([side / 2 - 99, side / 2 - 99, side / 2 + 99, side / 2 + 99], outline=(0xFF, 0x40, 0xFF), width=2)
    sheet.paste(guide.crop(window), (984, 572))

    label(40, 824, "Themed icon (monochrome), and at 48 px")
    mono = render(monochrome(), side).getchannel("A").crop(window)
    for i, (back, ink) in enumerate((((0x20, 0x33, 0x4A), (0xC9, 0xE0, 0xFF)), ((0xD6, 0xE8, 0xCF), (0x22, 0x3B, 0x1E)))):
        tile = Image.new("RGB", mono.size, back)
        tile.paste(Image.new("RGB", mono.size, ink), (0, 0), mono)
        put(tile, 40 + i * 240, 860, 0.5)
        put(tile.resize((48, 48), Image.LANCZOS), 40 + i * 240 + 84, 1096, 0.5)
    label(520, 824, "Android 7 launcher files: 192, 96, 72, 48 px")
    x = 520
    for size in (192, 96, 72, 48):
        put(icon(size), x, 860, 0)
        x += size + 24
    label(520, 1070, "Adaptive icon at 48 px")
    put(shown.resize((48, 48), Image.LANCZOS), 520, 1100, 0.5)
    sheet.save(path, optimize=True)


def main() -> None:
    if len(sys.argv) == 3 and sys.argv[1] == "--preview":
        preview(sys.argv[2])
        return
    if len(sys.argv) > 1:
        sys.exit(__doc__)

    ios = ROOT / "ios/Runner/Assets.xcassets/AppIcon.appiconset"
    for entry in json.loads((ios / "Contents.json").read_text())["images"]:
        points, scale = float(entry["size"].split("x")[0]), int(entry["scale"][0])
        icon(round(points * scale)).save(ios / entry["filename"], optimize=True)

    res = ROOT / "android/app/src/main/res"
    for density, size in {"mdpi": 48, "hdpi": 72, "xhdpi": 96, "xxhdpi": 144, "xxxhdpi": 192}.items():
        icon(size).save(res / f"mipmap-{density}/ic_launcher.png", optimize=True)
    (res / "drawable/ic_launcher_foreground.xml").write_text(foreground())
    (res / "drawable/ic_launcher_monochrome.xml").write_text(monochrome())


if __name__ == "__main__":
    main()
