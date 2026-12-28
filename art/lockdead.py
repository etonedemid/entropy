#!/usr/bin/env python3
"""The two pictures Hyprland itself draws while the screen is locked and nobody else draws it: our dump, a title and what to do.

    python3 art/lockdead.py pkgs/entropy-hud/files/usr/share/entropy/overlay/usr/share/hypr

lockdead.png  the lock screen's program stopped; Hyprland writes a line of its own in the top left corner
lockdead2.png the lock screen lives and has not drawn this monitor yet
"""
import pathlib, random, sys
from PIL import Image, ImageDraw, ImageFont

FONT = pathlib.Path(__file__).resolve().parent.parent / "build/font/out/EntropyMono-Regular.ttf"
W, H, CW, CH = 1920, 1080, 10, 20
BOX, TEXT, PALE, DIM, FAINT, HOT = "#040202", "#ff6a60", "#ffe8e0", "#a83c3a", "#5c1f22", "#e01414"
INK, LIT = "#690a0a", "#a09189"              # of the bytes: Hud/Dump.qml at full strength
font = {times: ImageFont.truetype(str(FONT), CH * times) for times in (1, 2, 4)}


def write(d, x, y, text, color, times=1): d.text((x, y), text, fill=color, font=font[times])


def dashes(d, x, y, w, seed, keep, color):
    r = random.Random(seed)
    while w > 0:
        n = min(w, CW * r.randint(2, 7))
        if r.random() < keep: d.rectangle((x, y, x + n - CW // 2 - 1, y + 1), fill=color)
        x += n; w -= n


def dump(d, seed):
    r = random.Random(seed)
    for y in range(0, H, CH):
        for x in range(0, W, CW * 3): write(d, x, y, f"{r.randrange(256):02X}", LIT if r.random() < 0.043 else INK)


def title(d, x, y, text, times):
    d.rectangle((x, y, x + CW * times * (len(text) + 1) - 1, y + CH * times - 1), fill=HOT)
    write(d, x + CW * times // 2, y, text, BOX, times)


def picture(seed, rows=()):
    im = Image.new("RGB", (W, H), BOX); d = ImageDraw.Draw(im); d.fontmode = "1"
    dump(d, seed)
    w, h = CW * 78, CH * (len(rows) + 4) if rows else 0
    x, y = (W - w) // 2 // (CW * 3) * (CW * 3), (H - h) // 2 // CH * CH
    if rows:
        d.rectangle((0, 0, CW * 24 - 1, CH - 1), fill=BOX)
        d.rectangle((x, y, x + w - 1, y + h - 1), fill=BOX)
        dashes(d, x, y, w, seed + 1, 0.7, DIM)
        for n, row in enumerate(rows):
            at = x + CW * 2
            for text, color in row:
                if text == "---": dashes(d, at, y + CH * (n + 3) + 9, w - CW * 4, seed + 2, 0.75, FAINT)
                else: write(d, at, y + CH * (n + 3), text, color); at += CW * len(text)
    title(d, x + CW * 2, y - CH * 2, "locked", 4)
    return im.quantize(32, dither=Image.Dither.NONE)


out = pathlib.Path(sys.argv[1]); out.mkdir(parents=True, exist_ok=True)
picture(4, [
    [("[FAILED]", PALE), (" the lock screen stopped", PALE)],
    [("[  OK  ]", TEXT), (" the desktop stays locked", PALE)],
    [("[***   ]", HOT), (" starting the lock screen again", PALE)],
    [("---", FAINT)],
    [("If this picture stays, open a console and log in there:", TEXT)],
    [("$ ", HOT), ("ctrl alt f3", PALE)],
    [("> ", HOT), ("entropy-restart-shell", PALE)],
    [("Then come back:", TEXT)],
    [("$ ", HOT), ("ctrl alt f1", PALE)],
]).save(out / "lockdead.png", optimize=True)
picture(9).save(out / "lockdead2.png", optimize=True)
