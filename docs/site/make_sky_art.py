"""Draw the images of the "Sky" sections: sky-teal.png, a painted sky, and the cloud shapes
cloud-puffs.png and cloud-streaks.png.

    python docs/site/make_sky_art.py [output.png] [--no-clouds]

It is a panorama of 1024 x 512 pixels: once around from left to right, straight up at the
top, the horizon in the middle and straight down at the bottom. Everything repeats at the
left and right edges, so they meet without a seam.

The cloud shapes are 256 x 256 pixels, drawn at 64 x 64 and enlarged, and repeat in both directions. Black is clear sky, light
grey a cloud's lit rim and white its shaded middle. They are written beside the sky.

Everything is drawn here from code. Requires Pillow and NumPy.
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image

OUT = Path(__file__).resolve().parent / "src" / "images" / "start" / "3d" / "sky-teal.png"
WIDTH, HEIGHT = 1024, 512
TURN = 2 * np.pi

# Elevation in degrees and colour, from straight up to straight down.
GRADIENT = [(90, (10, 52, 72)), (55, (16, 92, 104)), (28, (42, 148, 142)), (12, (128, 200, 168)), (3, (246, 214, 150)),
            (0, (255, 196, 120)), (-3, (44, 92, 96)), (-25, (22, 62, 72)), (-90, (12, 38, 50))]
# The sun's place, in turns to the right of the middle and degrees up.
SUN = (0.06, 9)


def paint(clouds=True):
    random = np.random.default_rng(4)
    around = (np.arange(WIDTH) + 0.5) / WIDTH
    up = 90 - (np.arange(HEIGHT) + 0.5) * 180 / HEIGHT
    u, e = np.meshgrid(around, up)
    stops = np.array([stop for stop, _ in GRADIENT][::-1], float)
    colors = np.array([color for _, color in GRADIENT][::-1], float)
    picture = np.stack([np.interp(e, stops, colors[:, i]) for i in range(3)], -1)

    def blend(color, amount):
        amount = np.clip(amount, 0, 1)[..., None]
        picture[:] = picture * (1 - amount) + np.array(color, float) * amount

    def apart(center):
        return (u - center + 0.5) % 1 - 0.5

    # Distance from the sun in degrees.
    sun = np.hypot(apart(0.5 + SUN[0]) * 360 * np.cos(np.radians(e)), e - SUN[1])
    blend((255, 226, 150), 0.75 * np.exp(-(sun / 16) ** 2) * (e > 0))
    blend((255, 246, 214), (sun < 3.2) * 1.0)

    # Banks of round clouds. Each has a flat base, a lit top and a shadow below; far banks come first.
    for base, size, count, light, shade in [(4, 2.4, 46, (250, 176, 110), (214, 122, 92)), (10, 4.2, 30, (255, 160, 78), (196, 92, 74)),
                                            (21, 7, 15, (255, 146, 60), (170, 74, 72)), (40, 10, 8, (246, 132, 62), (128, 66, 78))] if clouds else []:
        for _ in range(count):
            center, level = random.random(), base + random.normal(0, size * 0.35)
            stretch = 1 / np.cos(np.radians(level))
            inside = np.zeros_like(e)
            height = np.full_like(e, -99.0)
            for _ in range(9):
                offset = random.normal(0, size * 1.5)
                radius = size * random.uniform(0.35, 0.8) * np.exp(-(offset / (size * 3)) ** 2)
                x = apart(center + offset * stretch / 360) * 360 / stretch
                y = e - level
                reach = radius ** 2 - x ** 2 - np.maximum(y, 0) ** 2 - (np.minimum(y, 0) * 3.2) ** 2
                inside = np.maximum(inside, np.clip(reach / (radius * 0.5), 0, 1))
                height = np.maximum(height, np.where(reach > 0, y / radius, -99.0))
            # Three flat tones, as if painted with a wide brush.
            tone = np.select([height > 0.55, height > 0.15], [1.0, 0.55], 0.0)[..., None]
            color = np.array(shade, float) * (1 - tone) + np.array(light, float) * tone
            amount = (inside * (e > 0.3))[..., None] * 0.94
            picture[:] = picture * (1 - amount) + color * amount

    # Two rows of distant hills on the horizon.
    for color, tall, waves in [((92, 142, 132), 3.4, (3, 7, 13)), ((40, 96, 100), 2.0, (5, 9, 17))]:
        ridge = sum(np.sin(TURN * (wave * u + random.random())) / (i + 1.4) for i, wave in enumerate(waves))
        blend(color, ((e < tall * (0.45 + 0.35 * ridge)) & (e > -3)) * 1.0)
    return Image.fromarray(np.clip(picture + 0.5, 0, 255).astype(np.uint8))


def repeating(size=64):
    """Distances along both axes from a point, the short way around the edges."""
    y, x = np.mgrid[0:size, 0:size] + 0.5
    return lambda cx, cy: ((x - cx + size / 2) % size - size / 2, (y - cy + size / 2) % size - size / 2)


def puffs():
    """Heaps of round blobs. The level rises from the rim to the middle, which gives two tones."""
    away = repeating()
    level = np.zeros((64, 64))
    for cx, cy, radius in [(14, 16, 9), (23, 19, 7), (6, 20, 6), (30, 22, 4), (44, 44, 10), (54, 48, 7), (35, 48, 6), (46, 52, 7), (50, 10, 4), (55, 12, 3)]:
        x, y = away(cx, cy)
        level = np.maximum(level, 1.25 - np.hypot(x, y) / radius)
    return Image.fromarray((np.clip(level, 0, 1) * 255 + 0.5).astype(np.uint8))


def streaks():
    """Long thin strokes with soft ends, as of high wind."""
    random = np.random.default_rng(3)
    away = repeating()
    level = np.zeros((64, 64))
    for _ in range(16):
        x, y = away(random.uniform(0, 64), random.uniform(0, 64))
        long, thin = random.uniform(10, 24), random.uniform(1, 2.6)
        bow = y - 1.5 * np.sin(x / 11 + random.uniform(0, TURN))
        level = np.maximum(level, random.uniform(0.75, 1) * np.exp(-(x / long) ** 4 - (bow / thin) ** 2))
    return Image.fromarray((np.clip(level, 0, 1) * 255 + 0.5).astype(np.uint8))


if __name__ == "__main__":
    names = [argument for argument in sys.argv[1:] if argument != "--no-clouds"]
    target = Path(names[0]) if names else OUT
    target.parent.mkdir(parents=True, exist_ok=True)
    paint("--no-clouds" not in sys.argv).save(target, optimize=True)
    puffs().resize((256, 256), Image.Resampling.BICUBIC).save(target.with_name("cloud-puffs.png"), optimize=True)
    streaks().resize((256, 256), Image.Resampling.BICUBIC).save(target.with_name("cloud-streaks.png"), optimize=True)
    print(target)
