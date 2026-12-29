"""Draw the original art and sounds for the "Your first game" tutorial (Slime Dodge).

Writes player.png, slime.png, coin.png, arena.png, coin.wav and hit.wav into a folder and
packs them into docs/site/src/images/start/first-game/slime-dodge-art.zip:

    python docs/site/make_first_game_art.py [output folder]

Everything is drawn here from code, so the tutorial needs no third-party assets.
Requires Pillow.
"""
import math
import random
import struct
import sys
import wave
import zipfile
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent
ZIP_PATH = HERE / "src" / "images" / "start" / "first-game" / "slime-dodge-art.zip"
TILE = 16

PALETTE = {
    ".": None,
    "K": (34, 32, 52),      # outline
    "B": (91, 110, 225),    # hood
    "b": (63, 63, 160),     # hood shadow
    "S": (238, 195, 154),   # skin
    "E": (34, 32, 52),      # eyes
    "R": (217, 87, 99),     # tunic
    "r": (172, 50, 50),     # tunic shadow
    "Y": (251, 242, 54),    # belt buckle
    "N": (102, 57, 49),     # boots
}

# The player's head and body; the legs are added per frame.
PLAYER_TOP = [
    "................",
    "......KKKK......",
    "....KKBBBBKK....",
    "...KBBBBBBBBK...",
    "...KBBSSSSBBK...",
    "..KBBSSSSSSBBK..",
    "..KBSSESSESSBK..",
    "..KBSSESSESSBK..",
    "..KbBSSSSSSBbK..",
    "...KbBBBBBBbK...",
    "..KSKRRRRRRKSK..",
    "..KSKRRYYRRKSK..",
    "...KKrRRRRrKK...",
]
PLAYER_LEGS = {
    "stand": ["....KNNKKNNK....", "....KNNKKNNK....", ".....KK..KK....."],
    "step_a": ["...KNNK..KNNK...", "...KNNK...KK....", "....KK.........."],
    "step_b": ["...KNNK..KNNK...", "....KK...KNNK...", "..........KK...."],
}


def draw_rows(image, rows, left, top):
    for y, row in enumerate(rows):
        for x, char in enumerate(row):
            color = PALETTE[char]
            if color is not None:
                image.putpixel((left + x, top + y), color + (255,))


def player_sheet():
    """Four 16 x 16 frames: idle (two breathing frames), then walk (two steps)."""
    sheet = Image.new("RGBA", (TILE * 4, TILE), (0, 0, 0, 0))
    frames = [(0, "stand"), (1, "stand"), (0, "step_a"), (0, "step_b")]
    for index, (bob, legs) in enumerate(frames):
        left = index * TILE
        draw_rows(sheet, PLAYER_TOP, left, bob)
        draw_rows(sheet, PLAYER_LEGS[legs], left, len(PLAYER_TOP))
    return sheet


def ellipse_mask(width, height, cx, cy, rx, ry):
    inside = set()
    for y in range(height):
        for x in range(width):
            dx = (x + 0.5 - cx) / rx
            dy = (y + 0.5 - cy) / ry
            if dx * dx + dy * dy <= 1.0:
                inside.add((x, y))
    return inside


def outline_of(inside):
    edge = set()
    for (x, y) in inside:
        for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
            if (nx, ny) not in inside:
                edge.add((x, y))
    return edge


def slime_frame(sheet, left, rx, ry):
    body = (126, 64, 160)
    shade = (88, 40, 120)
    shine = (214, 160, 240)
    outline = PALETTE["K"]
    bottom = 15
    cy = bottom - ry
    inside = ellipse_mask(TILE, TILE, 8, cy, rx, ry)
    inside = {(x, y) for (x, y) in inside if y < bottom}
    edge = outline_of(inside)
    for (x, y) in inside:
        color = body
        if y >= bottom - 2:
            color = shade
        if (x, y) in edge:
            color = outline
        sheet.putpixel((left + x, y), color + (255,))
    eye_y = int(cy)
    for ex in (5, 10):
        sheet.putpixel((left + ex, eye_y), (255, 255, 255, 255))
        sheet.putpixel((left + ex, eye_y + 1), outline + (255,))
    top = min(y for (x, y) in inside)
    sheet.putpixel((left + 5, top + 2), shine + (255,))
    sheet.putpixel((left + 6, top + 2), shine + (255,))
    sheet.putpixel((left + 5, top + 3), shine + (255,))


def slime_sheet():
    """Two 16 x 16 frames: tall, then squashed."""
    sheet = Image.new("RGBA", (TILE * 2, TILE), (0, 0, 0, 0))
    slime_frame(sheet, 0, 6.5, 5.5)
    slime_frame(sheet, TILE, 7.5, 4.5)
    return sheet


def coin_sheet():
    """Four 16 x 16 frames of a spinning coin."""
    sheet = Image.new("RGBA", (TILE * 4, TILE), (0, 0, 0, 0))
    gold = (251, 200, 54)
    dark = (200, 128, 32)
    light = (255, 246, 170)
    outline = (120, 64, 24)
    for index, half_width in enumerate((5.5, 3.5, 1.5, 3.5)):
        left = index * TILE
        inside = ellipse_mask(TILE, TILE, 8, 8, half_width, 6.5)
        edge = outline_of(inside)
        for (x, y) in inside:
            color = gold
            if x > 8 and half_width > 2:
                color = dark
            if (x, y) in edge:
                color = outline
            sheet.putpixel((left + x, y), color + (255,))
        if half_width > 2:
            sheet.putpixel((left + 7, 5), light + (255,))
            sheet.putpixel((left + 7, 6), light + (255,))
    return sheet


def grass_tile(image, left, rng):
    base = (106, 190, 48)
    blade = (75, 150, 40)
    tip = (153, 229, 80)
    for y in range(TILE):
        for x in range(TILE):
            image.putpixel((left + x, y), base + (255,))
    for _ in range(9):
        x = rng.randrange(0, TILE)
        y = rng.randrange(1, TILE)
        image.putpixel((left + x, y), blade + (255,))
        image.putpixel((left + x, y - 1), tip + (255,))


def flower_tile(image, left, rng):
    grass_tile(image, left, rng)
    petals = [(255, 255, 255), (251, 242, 54), (215, 123, 186)]
    for (cx, cy), color in zip(((4, 4), (11, 7), (6, 12)), petals):
        for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            image.putpixel((left + cx + dx, cy + dy), color + (255,))
        image.putpixel((left + cx, cy), (223, 113, 38, 255))


def wall_tile(image, left):
    mortar = (69, 40, 60)
    stone = (155, 173, 183)
    light = (203, 219, 252)
    dark = (105, 106, 106)
    for y in range(TILE):
        for x in range(TILE):
            image.putpixel((left + x, y), mortar + (255,))
    rows = [(0, 0), (8, 4)]
    for top, shift in rows:
        for brick in range(-1, 3):
            x0 = brick * 8 + shift
            for y in range(top + 1, top + 7):
                for x in range(x0 + 1, x0 + 7):
                    if 0 <= x < TILE:
                        color = stone
                        if y == top + 1 or x == x0 + 1:
                            color = light
                        if y == top + 6 or x == x0 + 6:
                            color = dark
                        image.putpixel((left + x, y), color + (255,))


def dirt_tile(image, left, rng):
    base = (180, 120, 72)
    speck = (143, 86, 59)
    for y in range(TILE):
        for x in range(TILE):
            image.putpixel((left + x, y), base + (255,))
    for _ in range(10):
        image.putpixel((left + rng.randrange(TILE), rng.randrange(TILE)), speck + (255,))


def transition_tile(corners, rng):
    """One 16 x 16 grass and dirt tile. corners = (top-left, top-right, bottom-left, bottom-right), 1 for dirt.

    Each pixel blends the four corners bilinearly and is dirt above one half, so neighbouring tiles that
    share two corners meet along the same edge."""
    grass = Image.new("RGBA", (TILE, TILE))
    dirt = Image.new("RGBA", (TILE, TILE))
    grass_tile(grass, 0, rng)
    dirt_tile(dirt, 0, rng)
    edge = (120, 82, 50, 255)
    tile = Image.new("RGBA", (TILE, TILE))
    top_left, top_right, bottom_left, bottom_right = corners
    amount = {}
    for y in range(TILE):
        for x in range(TILE):
            fx = (x + 0.5) / TILE
            fy = (y + 0.5) / TILE
            top = top_left * (1 - fx) + top_right * fx
            bottom = bottom_left * (1 - fx) + bottom_right * fx
            amount[(x, y)] = top * (1 - fy) + bottom * fy
    for (x, y), value in amount.items():
        if value > 0.5:
            color = dirt.getpixel((x, y))
            for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
                if (nx, ny) in amount and amount[(nx, ny)] <= 0.5:
                    color = edge
        else:
            color = grass.getpixel((x, y))
        tile.putpixel((x, y), color)
    return tile


def arena_sheet():
    """Tiles of 16 x 16 pixels, four per row. Row 0: grass, grass with flowers, stone wall, dirt.

    Rows 1 to 4: the 16 grass and dirt corner combinations a terrain set needs. Tile n of these rows has
    dirt in its top-left corner when bit 1 of n is set, top-right for bit 2, bottom-left for 4 and
    bottom-right for 8."""
    rng = random.Random(7)
    sheet = Image.new("RGBA", (TILE * 4, TILE * 5), (0, 0, 0, 255))
    grass_tile(sheet, 0, rng)
    flower_tile(sheet, TILE, rng)
    wall_tile(sheet, TILE * 2)
    dirt_tile(sheet, TILE * 3, rng)
    for number in range(16):
        corners = (number & 1, (number >> 1) & 1, (number >> 2) & 1, (number >> 3) & 1)
        tile = transition_tile(corners, rng)
        sheet.paste(tile, ((number % 4) * TILE, (1 + number // 4) * TILE))
    return sheet


RATE = 22050


def square(phase):
    if phase % 1.0 < 0.5:
        return 1.0
    return -1.0


def coin_samples():
    """Two short rising square-wave notes."""
    samples = []
    for frequency, length in ((988, 0.06), (1319, 0.16)):
        count = int(RATE * length)
        for i in range(count):
            fade = 1.0 - i / count
            samples.append(0.35 * fade * square(frequency * i / RATE))
    return samples


def hit_samples():
    """A falling tone mixed with noise."""
    rng = random.Random(3)
    samples = []
    count = int(RATE * 0.35)
    phase = 0.0
    for i in range(count):
        t = i / count
        frequency = 320 - 260 * t
        phase += frequency / RATE
        fade = (1.0 - t) ** 2
        value = 0.55 * square(phase) + 0.35 * (rng.random() * 2 - 1)
        samples.append(0.5 * fade * value)
    return samples


def write_wav(path, samples):
    with wave.open(str(path), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(RATE)
        frames = b"".join(struct.pack("<h", int(max(-1.0, min(1.0, s)) * 32767)) for s in samples)
        out.writeframes(frames)


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE / "build" / "first-game-art"
    out.mkdir(parents=True, exist_ok=True)
    files = {
        "player.png": player_sheet(),
        "slime.png": slime_sheet(),
        "coin.png": coin_sheet(),
        "arena.png": arena_sheet(),
    }
    for name, image in files.items():
        image.save(out / name)
    write_wav(out / "coin.wav", coin_samples())
    write_wav(out / "hit.wav", hit_samples())
    names = list(files) + ["coin.wav", "hit.wav"]
    ZIP_PATH.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(ZIP_PATH, "w", zipfile.ZIP_DEFLATED) as archive:
        for name in names:
            info = zipfile.ZipInfo(name, date_time=(2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(info, (out / name).read_bytes())
    print(f"wrote {len(names)} files to {out} and {ZIP_PATH}")


if __name__ == "__main__":
    main()
