#!/usr/bin/env python3
"""Paint Amberwell's evening sky (Python 3.9+, stdlib only): python paint_sky.py

It writes assets/texture/evening.png, a panorama of hills under a low sun, and assets/texture/cloud_puffs.png,
the shape of the clouds that drift in front of it. It takes about a minute."""

import math
from pathlib import Path
import struct
import zlib

TAU = 2 * math.pi
# HEIGHT counts the rows above the horizon; the meadows below it take as many again.
WIDTH, HEIGHT = 1024, 256
# Where the scene's light comes from: Sky3D time=17.5 and sunset_yaw=26 put the sun 30 degrees left of -Z,
# which is the middle of the picture, and 6.5 degrees above the horizon, which is halfway down.
SUN_TURN, SUN_UP = .5 - 29.8 / 360, 6.5
CLOUD_SIZE = 64

# Degrees above the horizon, and the colour there.
DUSK = [(0, (250, 200, 142)), (4, (248, 188, 130)), (11, (240, 163, 120)), (21, (226, 143, 127)),
        (35, (172, 112, 137)), (54, (112, 88, 134)), (90, (74, 68, 118))]
# Distant first: height in degrees, hills around the picture, seed, colour, and how many trees stand on the ridge.
HILLS = [(13, 7, 3, (214, 142, 138), 0), (9.6, 9, 8, (172, 108, 126), 0),
         (6.8, 7, 15, (134, 90, 112), 30), (4.6, 5, 24, (96, 70, 94), 40)]
# Evening mist at the foot of the hills.
MIST = (202, 142, 130)
# Degrees from one row of the picture to the next.
ROW = 90 / HEIGHT

def mix(a, b, t):
    t = min(1, max(0, t))
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def chance(*key):
    """A number from 0 to 1 that is always the same for the same key."""
    n = 2166136261
    for k in key:
        n = ((n ^ (k & 0xffff)) * 16777619) & 0xffffffff
        n ^= n >> 13
    return (n * 2654435761 & 0xffffffff) / 2 ** 32


def wave(turn, count, seed):
    """Smooth noise with `count` hills around the picture, from 0 to 1. Its ends meet."""
    at = (turn % 1) * count
    i, t = int(at), at % 1
    t = t * t * (3 - 2 * t)
    return chance(i % count, seed) * (1 - t) + chance((i + 1) % count, seed) * t


def sky_color(up):
    for (low, a), (high, b) in zip(DUSK, DUSK[1:]):
        if up <= high:
            return mix(a, b, (up - low) / (high - low))
    return DUSK[-1][1]


def skyline():
    """The height of each ridge in each column, with trees and one small village, and of the ground below them."""
    lines, grounds = [], []
    for height, count, seed, _, trees in HILLS:
        line = []
        for x in range(WIDTH):
            turn = (x + .5) / WIDTH
            # The valley under the sun is low, so that the sun stands clear of the hills.
            away = abs(turn - SUN_TURN)
            away = min(1, min(away, 1 - away) * 7)
            valley = .3 + .7 * away * away * (3 - 2 * away)
            line.append(height * valley * (.35 + .55 * wave(turn, count, seed) + .25 * wave(turn, count * 2 + 1, seed + 1)))
        ground = line[:]
        for i in range(trees):
            # Bushy trees grow in clumps of five that overlap.
            at = (chance(i // 5, seed, 1) + .0045 * (i % 5) + .002 * chance(i, seed, 4)) * WIDTH
            half = 2.5 + 2.5 * chance(i, seed, 3)
            for x in range(round(at - half), round(at + half) + 1):
                bow = 1 - ((x - at) / half) ** 2
                if bow > 0:
                    line[x % WIDTH] = max(line[x % WIDTH], ground[x % WIDTH] + .3 * half * math.sqrt(bow))
        lines.append(line)
        grounds.append(ground)
    # A village: a bell tower with a pointed roof, and a few houses beside it.
    tower = round((SUN_TURN + .085) * WIDTH)
    foot = lines[2][tower]
    for dx, top in ((-9, .6), (-8, .9), (-7, 1.2), (-6, .9), (-5, .6), (-1, 2.2), (0, 3.2), (1, 2.2),
                    (3, .7), (4, 1), (5, 1.4), (6, 1), (7, .7)):
        lines[2][tower + dx] = max(lines[2][tower + dx], foot + top)
    return lines, grounds


def far_clouds():
    """Painted bands of cloud: for each column, the base and the size of each band in degrees."""
    bands = []
    for base, thick, length, seed in ((9.5, 1.5, 7, 31), (14, 2.6, 6, 47), (20.5, 3.3, 5, 59), (30, 4.6, 4, 71)):
        band = []
        for x in range(WIDTH):
            turn = (x + .5) / WIDTH
            # A band is a row of long lenses: a flat underside and a soft, billowing top.
            size = thick * (2.1 * wave(turn, length * 2, seed + 1) + .45 * wave(turn, length * 8, seed + 2) +
                            .28 * wave(turn, length * 23, seed + 3) - 1.05)
            band.append((base + 1.6 * (wave(turn, 5, seed) - .5), size))
        bands.append(band)
    return bands


def panorama():
    """Rows of (r, g, b) from straight up down to the horizon."""
    (lines, grounds), bands = skyline(), far_clouds()
    rows, dice = [], 1
    strokes = []
    for y in range(HEIGHT):
        up = 90 - (y + .5) * ROW
        base, row = sky_color(up), []
        squeeze, cool = math.cos(math.radians(up)), .34 * math.exp(-up / 60)
        if y % 3 == 0:
            strokes = [5 * (wave((x + .5) / WIDTH, 90, y + 200) - .5) for x in range(WIDTH)]
        for x in range(WIDTH):
            away = abs((x + .5) / WIDTH - SUN_TURN)
            away = min(away, 1 - away) * 360
            distance = math.hypot(away * squeeze, up - SUN_UP)
            near = math.exp(-distance / 20)
            # The far side of the sky is cooler.
            color = mix(base, (126, 104, 148), cool * min(1, away / 150))
            color = mix(color, (255, 200, 120), .7 * near)
            for band in bands:
                low, size = band[x]
                if size > 0 and -size * .28 < up - low < size:
                    height = (up - low) / size
                    solid = min(1, size / .6, (height + .28) * 6 if height < 0 else (1 - height) * 3.2)
                    lit = 1 - max(0, min(1, (height + .2) / .9))
                    shade = mix((150, 100, 134), (222, 138, 126), near * 1.6)
                    color = mix(color, mix(shade, (255, 203, 142), lit * (.55 + .45 * near)), .85 * solid)
            # Three flat rings, as if cut from paper.
            if distance < 7.2:
                for size, paint, strength in ((7.2, (255, 212, 134), .35), (4.6, (255, 222, 150), .5), (2.7, (255, 244, 206), 1)):
                    color = mix(color, paint, strength * min(1, max(0, (size - distance) * 3)))
            for line, ground, (_, _, _, hill, _), haze in zip(lines, grounds, HILLS, (.4, .36, .32, .28)):
                cover = min(1, (line[x] - up) / ROW + .5)
                if cover > 0:
                    # Haze gathers at the foot of each hill, and the sun warms its edge.
                    depth = max(0, ground[x] - up)
                    land = mix(hill, (255, 206, 148), .5 * near + haze * min(1, depth / 5))
                    if 0 < depth < 2 * ROW:
                        land = mix(land, (255, 214, 150), .42 * near + .08)
                    color = mix(color, land, cover)
            color = mix(color, MIST, .75 - up / 1.6)
            # Brush strokes: long, flat and faint.
            dice = (dice * 1664525 + 1013904223) & 0xffffffff
            grain = (strokes[x] + 1.5 * (dice / 2 ** 32 - .5)) * min(1, up / 1.5)
            row.append(tuple(round(min(255, max(0, c + grain))) for c in color))
        rows.append(row)
    return rows


def meadows():
    """Rows from the horizon straight down: soft, rolling meadows between the mist and the courtyard."""
    paints = ((158, 112, 104), (140, 104, 92), (122, 92, 88), (108, 82, 84), (96, 74, 78))
    rows = []
    for y in range(HEIGHT):
        down = (y + .5) * ROW
        # Each meadow is nearer, and so taller, than the one behind it.
        strip = math.log2(1 + down / 1.6) * 1.5
        row = []
        for x in range(WIDTH):
            turn = (x + .5) / WIDTH
            away = abs(turn - SUN_TURN)
            away = min(away, 1 - away) * 360
            at = strip + 1.1 * wave(turn, 9, 301) + .4 * wave(turn, 19, 302)
            number = min(int(at), len(paints) - 1)
            # The crest of a meadow catches the light; its foot lies in the shade.
            crest = 1 - min(1, at - number)
            color = mix(paints[number], (236, 164, 128), .34 * crest * crest)
            color = mix(color, MIST, .75 * math.exp(-down / 1.6))
            color = mix(color, (255, 196, 126), .4 * math.exp(-math.hypot(away / 1.6, down) / 11))
            row.append(tuple(round(c) for c in color))
        rows.append(row)
    return rows


def cloud_shape():
    """Rows of grey: black is clear sky, light grey a cloud's lit rim, white its shaded middle. Both directions
    repeat. The clouds lie overhead like a ceiling, so they are seen from below: heaps of round puffs."""
    size = CLOUD_SIZE
    puffs = []
    # Big and small clouds, and two thin streaks made of puffs too small to touch the thick middle.
    for cloud, (cx, cy, length, fat, turn) in enumerate(((15, 15, 19, 1, .3), (47, 24, 24, .8, -.2), (20, 45, 15, .75, -.5),
                                                         (53, 53, 12, .6, .5), (36, 5, 20, .3, .1), (37, 39, 18, .28, -.1))):
        for i in range(9):
            along = (i / 8 - .5) * length
            side = fat * 9 * (chance(cloud, i, 9) - .5)
            radius = fat * (2.4 + 5.2 * chance(cloud, i, 12) * math.sin(math.pi * (i + 1) / 10) + 1.6)
            puffs.append((cx + along * math.cos(turn) - side * math.sin(turn), cy + along * math.sin(turn) + side, radius))
    def near(a, b):
        return (a - b + size / 2) % size - size / 2
    rows = []
    for y in range(size):
        row = []
        for x in range(size):
            gap = 1
            for px, py, radius in puffs:
                d = math.hypot(near(x, px), near(y, py)) / radius
                # Puffs melt into their neighbours.
                gap *= 1 - .9 * math.exp(-1.9 * d * d)
            # Only the middle of a big cloud is white, which the sky paints in the shaded colour.
            row.append(round(235 * (1 - gap) ** 1.5))
        rows.append(row)
    return rows


def save(name, rows, color_type):
    def chunk(tag, data):
        return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))
    # Each row holds its difference from the row above, which packs better.
    data, above = b'', bytes(len(rows[0]))
    for row in rows:
        data += b'\2' + bytes((a - b) & 255 for a, b in zip(row, above))
        above = row
    width = len(rows[0]) // (3 if color_type else 1)
    path = Path(__file__).resolve().parent / 'assets' / 'texture' / name
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, len(rows), 8, color_type, 0, 0, 0)) +
                     chunk(b'IDAT', zlib.compress(data, 9)) + chunk(b'IEND', b''))
    print(f'Wrote {path.name}, {path.stat().st_size // 1024} KB.')


if __name__ == '__main__':
    save('evening.png', [bytes(c for color in row for c in color) for row in panorama() + meadows()], 2)
    save('cloud_puffs.png', [bytes(row) for row in cloud_shape()], 0)
