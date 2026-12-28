#!/usr/bin/env python3
"""Where the start-up log's letters go when it whirls into the desktop: the galaxy wallpaper as text, a letter to a cell.

`python3 whirl_map.py 0-galaxy.png whirl.bin [PREVIEW.png]` writes one record a letter, brightest first: x and y in the
picture (0..65535), how bright it is (1..6). The cells are 8 x 16 px on a 1920 x 1080 screen."""
import struct, sys
import numpy as np
from PIL import Image

COLS, ROWS, CW, CH = 240, 67, 8, 16
im = np.asarray(Image.open(sys.argv[1]).convert("RGB").resize((COLS * CW, 1080), Image.BOX), np.float32)[:ROWS * CH] / 255
light = im @ np.array([.55, .3, .15], np.float32)                         # the picture is red: weigh it that way
cell = light.reshape(ROWS, CH, COLS, CW); mean = cell.mean((1, 3)); peak = np.sort(cell.transpose(0, 2, 1, 3).reshape(ROWS, COLS, -1), 2)[:, :, -20:].mean(2)
v = .62 * mean + .38 * peak
yy, xx = np.mgrid[0:ROWS, 0:COLS]; dx, dy = (xx + .5) / COLS - .6083, ((yy + .5) * CH / 1080 - .4778) * 9 / 16
a = np.radians(-21); u, w = dx * np.cos(a) + dy * np.sin(a), (-dx * np.sin(a) + dy * np.cos(a)) / .55; r = np.hypot(u, w)      # in the plane of its disk
v = v * (r < .44) * (np.hypot((xx + .5) / COLS - .85, ((yy + .5) * CH / 1080 - .2) * 9 / 16) > .13)      # the galaxy alone, without its companion
near = np.random.default_rng(3).random(v.shape)
on = v > .085 + .16 * near                                                # sparse where it is faint, full where it is bright
level = np.clip(np.digitize(v, [.12, .2, .3, .42, .6]) + 1, 1, 6)
pts = sorted(((-float(v[j, i]) + .12 * float(near[i % ROWS, j]), i, j) for j, i in zip(*np.nonzero(on))))
with open(sys.argv[2], "wb") as f:
    for _, i, j in pts: f.write(struct.pack("<HHB", round((i + .5) / COLS * 65535), round((j + .5) * CH / 1080 * 65535), int(level[j, i])))
print(len(pts), "letters")
if len(sys.argv) > 3:
    ramp = np.array([[0, 0, 0], [0x3a, 0x0f, 0x12], [0x6e, 0x22, 0x24], [0xa0, 0x20, 0x28], [0xe0, 0x14, 0x14], [0xff, 0x6a, 0x60], [0xff, 0xe8, 0xe0]], np.uint8)
    Image.fromarray(ramp[level * on].repeat(16, 0).repeat(8, 1)).save(sys.argv[3])
