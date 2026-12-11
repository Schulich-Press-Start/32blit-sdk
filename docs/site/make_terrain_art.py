"""Draw meadow.png, the tileset for the "Tilemaps and terrain" tutorial.

    python docs/site/make_terrain_art.py [output.png]

Also writes meadow-preview.png beside it, the same atlas enlarged 4 times for the page.

The atlas has 16 x 16 tiles, 12 columns and 8 rows:

- rows 0-3: three 4 x 4 blocks of two-terrain corner tiles, Grass with Dirt,
  Grass with Water and Dirt with Water. Inside a block, tile n (0-15, left to
  right, top to bottom) has the block's second terrain in the corners whose bit
  is set: 1 top-left, 2 top-right, 4 bottom-left, 8 bottom-right.
- rows 4-6: the 36 tiles that have all three terrains in their corners.
- row 7: props on a transparent background (bush, fence, flowers, rock, lily
  pad, reeds, stump, mushrooms), then four empty tiles.

Rows 0-6 hold every one of the 3 x 3 x 3 x 3 corner combinations, so a corner
terrain set with Grass, Dirt and Water is complete. Everything is drawn here from
code. Requires Pillow.
"""
import itertools
import math
import sys
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent
OUT = HERE / "src" / "images" / "editor" / "tut-tilemap" / "meadow.png"
TILE = 16
COLUMNS = 12
ROWS = 8
PREVIEW_SCALE = 4

GRASS, DIRT, WATER = 0, 1, 2

# Repeating 16 x 16 textures. They wrap at the tile edge, so any two tiles join
# without a seam.
TEXTURE = {
    GRASS: [
        "................",
        "..d.......l.....",
        ".d.d.....l.l....",
        "............d...",
        "....l......d.d..",
        "...l.l..........",
        "..........l.....",
        ".d.......l.l....",
        "d.d.............",
        "......d.........",
        ".....d.d....d...",
        "...........d.d..",
        "..l.............",
        ".l.l......l.....",
        ".........l.l....",
        "................",
    ],
    DIRT: [
        "................",
        "..d........ls...",
        "...........ss...",
        "......d.........",
        "................",
        ".ls.........d...",
        ".ss.............",
        "..........d.....",
        "....d...........",
        "................",
        "........ls......",
        ".d......ss......",
        "..............d.",
        "....d...........",
        "................",
        "...........d....",
    ],
    WATER: [
        "................",
        "................",
        "...lll..........",
        "..l...l.........",
        "................",
        "..........lll...",
        ".........l...l..",
        "................",
        "................",
        "....lll.........",
        "...l...l........",
        "................",
        "................",
        "...........lll..",
        "..........l...l.",
        "................",
    ],
}

COLOURS = {
    GRASS: {".": (93, 163, 58), "d": (68, 128, 44), "l": (130, 196, 84)},
    DIRT: {".": (176, 122, 69), "d": (140, 94, 52), "l": (212, 170, 120), "s": (120, 80, 45)},
    WATER: {".": (58, 120, 200), "l": (150, 200, 245)},
}
GRASS_EDGE = (52, 100, 36)
DIRT_EDGE = (150, 100, 56)
DIRT_WET = (118, 80, 48)
WATER_SHALLOW = (84, 150, 222)
WATER_FOAM = (205, 232, 255)

# Small favours that decide which terrain wins where scores tie (diagonal
# corners): grass joins over dirt, dirt over water.
BIAS = {GRASS: 0.04, DIRT: 0.02, WATER: 0.0}


def wobble(terrain, x, y):
    """A wavy offset per terrain. It repeats every 16 px, like the textures."""
    a, b, phase = {GRASS: (1, 2, 0.3), DIRT: (2, 1, 1.7), WATER: (1, 1, 4.1)}[terrain]
    t = 2 * math.pi * (a * (x + 0.5) + b * (y + 0.5)) / TILE + phase
    return 0.07 * math.sin(t)


def scores(corners, x, y):
    """How strongly each terrain owns pixel (x, y). corners: TL, TR, BL, BR."""
    u, v = x / (TILE - 1), y / (TILE - 1)
    weights = ((1 - u) * (1 - v), u * (1 - v), (1 - u) * v, u * v)
    result = {}
    for terrain, weight in zip(corners, weights):
        result[terrain] = result.get(terrain, 0.0) + weight
    for terrain in result:
        result[terrain] += BIAS[terrain] + wobble(terrain, x, y)
    return result


def terrain_tile(corners):
    tile = Image.new("RGBA", (TILE, TILE))
    for y in range(TILE):
        for x in range(TILE):
            ranked = sorted(scores(corners, x, y).items(), key=lambda item: -item[1])
            winner, best = ranked[0]
            colour = COLOURS[winner][TEXTURE[winner][y][x]]
            if len(ranked) > 1:
                other, second = ranked[1]
                margin = best - second
                if winner == WATER:
                    if margin < 0.11:
                        colour = WATER_FOAM
                    elif margin < 0.3:
                        colour = WATER_SHALLOW if TEXTURE[WATER][y][x] == "." else colour
                elif margin < 0.11:
                    if winner == GRASS:
                        colour = GRASS_EDGE
                    elif other == WATER:
                        colour = DIRT_WET
                    else:
                        colour = DIRT_EDGE
            tile.putpixel((x, y), colour + (255,))
    return tile


def corners_of(first, second, code):
    """Corners TL, TR, BL, BR of tile `code` in a two-terrain block."""
    return tuple(second if code & bit else first for bit in (1, 2, 4, 8))


def three_terrain_corners():
    """Every corner combination that uses all three terrains, in counting order."""
    combos = []
    for corners in itertools.product((GRASS, DIRT, WATER), repeat=4):
        if len(set(corners)) == 3:
            combos.append(corners)
    return combos


def sprite(rows, palette):
    tile = Image.new("RGBA", (TILE, TILE))
    assert len(rows) == TILE, rows
    for y, row in enumerate(rows):
        assert len(row) == TILE, row
        for x, key in enumerate(row):
            if key != ".":
                tile.putpixel((x, y), palette[key] + (255,))
    return tile


def disc(cx, cy, rx, ry, fill, shade, light, outline, notch=None):
    """A shaded ellipse with a one-pixel outline, for the bush, rock and lily pad."""
    inside = set()
    for y in range(TILE):
        for x in range(TILE):
            dx, dy = (x + 0.5 - cx) / rx, (y + 0.5 - cy) / ry
            if dx * dx + dy * dy <= 1 and not (notch and notch(x, y)):
                inside.add((x, y))
    tile = Image.new("RGBA", (TILE, TILE))
    for x, y in inside:
        edge = any((x + ox, y + oy) not in inside for ox, oy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
        dx, dy = (x + 0.5 - cx) / rx, (y + 0.5 - cy) / ry
        if edge:
            colour = outline
        elif dx + dy > 0.55:
            colour = shade
        elif dx + dy < -0.7:
            colour = light
        else:
            colour = fill
        tile.putpixel((x, y), colour + (255,))
    return tile


def bush():
    tile = disc(8, 8.5, 6.5, 6, (58, 120, 48), (40, 92, 38), (92, 160, 70), (26, 58, 30))
    for x, y in ((5, 6), (9, 5), (10, 10), (6, 11), (12, 7)):
        tile.putpixel((x, y), (214, 58, 64, 255))
    return tile


def rock():
    tile = disc(8, 9, 6.5, 4.5, (150, 152, 160), (112, 114, 124), (196, 198, 206), (70, 72, 82))
    for x, y in ((6, 9), (7, 10), (10, 8)):
        tile.putpixel((x, y), (112, 114, 124, 255))
    return tile


def lily_pad():
    def notch(x, y):
        return x >= 8 and abs(y - 8) <= (x - 8) // 2
    tile = disc(8, 8, 6, 5.5, (78, 160, 70), (56, 126, 52), (120, 196, 96), (36, 88, 40), notch)
    for x, y, c in ((4, 6, (240, 150, 190)), (5, 6, (250, 190, 215)), (4, 7, (250, 190, 215)), (5, 7, (240, 230, 120))):
        tile.putpixel((x, y), c + (255,))
    return tile


WOOD = {"k": (70, 42, 26), "w": (138, 88, 50), "h": (176, 122, 72)}

FENCE = [
    "................",
    "................",
    "..kkk......kkk..",
    "..khk......khk..",
    "kkkwkkkkkkkkwkkk",
    "hhhhhhhhhhhhhhhh",
    "wwwwwwwwwwwwwwww",
    "kkkwkkkkkkkkwkkk",
    "..kwk......kwk..",
    "kkkwkkkkkkkkwkkk",
    "hhhhhhhhhhhhhhhh",
    "wwwwwwwwwwwwwwww",
    "kkkwkkkkkkkkwkkk",
    "..kwk......kwk..",
    "..kkk......kkk..",
    "................",
]

STUMP = [
    "................",
    "................",
    "................",
    "....kkkkkkkk....",
    "...khhhhhhhhk...",
    "..khhwwwwwwhhk..",
    "..khwhhhhhhwhk..",
    "..khwhwwwwhwhk..",
    "..khwhhhhhhwhk..",
    "..kkhhwwwwhhkk..",
    "..kwkkkkkkkkwk..",
    "..kwwkwwwkwwwk..",
    "..kwwkwwwkwwwk..",
    ".kkwwkwwwkwwwkk.",
    ".kkkkkkkkkkkkkk.",
    "................",
]

FLOWERS = [
    "................",
    "................",
    "...y............",
    "..yoy.......p...",
    "...y.......pop..",
    "...g........p...",
    "...g........g...",
    "....g......g....",
    "................",
    "......w.........",
    ".....wow........",
    "......w.....y...",
    "......g....yoy..",
    "......g.....y...",
    ".....g......g...",
    "................",
]
FLOWER_COLOURS = {"y": (250, 214, 64), "p": (236, 120, 170), "w": (245, 245, 240), "o": (240, 160, 40), "g": (50, 110, 40)}

REEDS = [
    "................",
    "....b......b....",
    "....b...b..b....",
    "....b...b..b....",
    "...gb...b..bg...",
    "...g.g..b.g.g...",
    "...g.g..bg..g...",
    "..g..g..g...g...",
    "..g..g..g...g...",
    "..g..g..g..g....",
    "..g..g..g..g....",
    "...g.g..g..g....",
    "...g.g..g.g.....",
    "...gggggggg.....",
    "....kkkkkk......",
    "................",
]
REED_COLOURS = {"b": (120, 76, 40), "g": (88, 150, 60), "k": (52, 96, 40)}

MUSHROOMS = [
    "................",
    "................",
    "................",
    "................",
    "......rrrr......",
    ".....rwrrrr.....",
    "....rrrrrwrr....",
    "....kkkkkkkk....",
    "......ssss..rrr.",
    "......ssss.rwrrr",
    "......ssss.kkkkk",
    "......ssss..ss..",
    "......ssss..ss..",
    ".....kkkkkk.kkk.",
    "................",
    "................",
]
MUSHROOM_COLOURS = {"r": (206, 52, 52), "w": (250, 240, 230), "k": (96, 60, 40), "s": (236, 222, 196)}


def props():
    return [
        bush(),
        sprite(FENCE, WOOD),
        sprite(FLOWERS, FLOWER_COLOURS),
        rock(),
        lily_pad(),
        sprite(REEDS, REED_COLOURS),
        sprite(STUMP, WOOD),
        sprite(MUSHROOMS, MUSHROOM_COLOURS),
    ]


def atlas():
    image = Image.new("RGBA", (COLUMNS * TILE, ROWS * TILE))
    blocks = ((GRASS, DIRT), (GRASS, WATER), (DIRT, WATER))
    for block, (first, second) in enumerate(blocks):
        for code in range(16):
            x, y = block * 4 + code % 4, code // 4
            image.paste(terrain_tile(corners_of(first, second, code)), (x * TILE, y * TILE))
    for index, corners in enumerate(three_terrain_corners()):
        x, y = index % COLUMNS, 4 + index // COLUMNS
        image.paste(terrain_tile(corners), (x * TILE, y * TILE))
    for index, tile in enumerate(props()):
        image.paste(tile, (index * TILE, 7 * TILE))
    return image


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else OUT
    image = atlas()
    image.save(out)
    preview = out.with_name(out.stem + "-preview.png")
    image.resize((image.width * PREVIEW_SCALE, image.height * PREVIEW_SCALE), Image.NEAREST).save(preview)
    print(f"wrote {out} and {preview}")


if __name__ == "__main__":
    main()
