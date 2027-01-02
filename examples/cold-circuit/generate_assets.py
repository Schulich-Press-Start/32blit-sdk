"""Generate and validate the original Cold Circuit scene with Python's standard library."""

import argparse
import io
import json
from math import cos, exp, hypot, pi, sin, sqrt
from pathlib import Path
import random
import shlex
import struct
import wave
import zlib

ROOT = Path(__file__).resolve().parent
FILES = {}
SCENE = ['scene 1 ColdCircuit']


def text(path, value):
    FILES[path] = value.encode('utf-8')


def document(path, value, compact=False):
    text(path, json.dumps(value, separators=(',', ':') if compact else None,
                          indent=None if compact else 2) + '\n')


def fields(component, **values):
    def fmt(value):
        if isinstance(value, bool):
            return str(value).lower()
        return f'{value:.6g}' if isinstance(value, float) else str(value)
    return ' '.join([component, *(f'{key}={fmt(value)}' for key, value in values.items())])


def transform(x=0, y=0, z=0, **extra):
    return fields('Transform3D', x=x, y=y, z=z, **extra)


def member(room):
    return fields('ZoneMember3D', zone='@' + room)


def entity(name, *components):
    SCENE.extend(['', f'entity {name}', *('  ' + c for c in components)])


def mesh(name, lighting=1, **extra):
    return fields('MeshRenderer3D', mesh=f'assets/{name}.mesh.json', lighting=lighting,
                  texture_mapping=1, textured=False, double_sided=False, **extra)


def box_collider(size, category=0, offset_y=0):
    x, y, z = size
    return fields('Collider3D', size_x=x, size_y=y, size_z=z, category=category, offset_y=offset_y)


def point_light(rgb, reach, intensity, enabled=True):
    return fields('Light3D', kind=1, r=rgb[0], g=rgb[1], b=rgb[2], range=reach,
                  intensity=intensity, enabled=enabled)


def emitter(name, volume, reach=14, loop=False, auto=False, spatial=True):
    return fields('AudioEmitter3D', clip=f'assets/{name}.wav', volume=volume, max_distance=reach,
                  loop=loop, play_on_start=auto, spatial=spatial)


def decal(name, width, height, **extra):
    return fields('Decal3D', texture=f'assets/{name}.png', width=width, height=height,
                  blend=1, **extra)


class Model:
    def __init__(self):
        self.vertices, self.colors, self.indices, self.skin = [], [], [], []

    def face(self, corners, normal, color, ao, weights):
        first = len(self.vertices)
        for p, uv in zip(corners, ((0, 0), (1, 0), (1, 1), (0, 1))):
            self.vertices.append([*map(lambda n: round(n, 5), p), *normal, *uv])
            dim = (.83 + .17 * min(1., max(0., p[1]) / 3.5)) if ao else 1.
            self.colors.append([round(c * dim) for c in color])
            if weights is not None:
                self.skin.append(weights)
        self.indices.extend(first + i for i in (0, 1, 2, 0, 2, 3))

    def box(self, center, size, color, *, ao=False, weight=None):
        x, y, z = (c - d / 2 for c, d in zip(center, size))
        X, Y, Z = (c + d / 2 for c, d in zip(center, size))
        sides = (
            ([(x, y, Z), (X, y, Z), (X, Y, Z), (x, Y, Z)], (0, 0, 1), 1.),
            ([(X, y, z), (x, y, z), (x, Y, z), (X, Y, z)], (0, 0, -1), .92),
            ([(X, y, Z), (X, y, z), (X, Y, z), (X, Y, Z)], (1, 0, 0), .88),
            ([(x, y, z), (x, y, Z), (x, Y, Z), (x, Y, z)], (-1, 0, 0), .8),
            ([(x, Y, Z), (X, Y, Z), (X, Y, z), (x, Y, z)], (0, 1, 0), 1.05),
            ([(x, y, z), (X, y, z), (X, y, Z), (x, y, Z)], (0, -1, 0), .72),
        )
        for corners, normal, light in sides:
            shade = tuple(min(255, round(c * light)) for c in color) if ao else color
            self.face(corners, normal, shade, ao, weight)

    def gem(self, center, radius, height, color, weight=None, rounded=False):
        """Two six-sided points. A rounded one leans its normals outward, so that a reflection runs across
        each face instead of filling it with one colour."""
        x, y, z = center
        # Rounded because sin and cos differ in their last digit between systems.
        ring = [(x + radius * round(cos(i * pi / 3), 9), y, z + radius * round(sin(i * pi / 3), 9))
                for i in range(6)]
        for i in range(6):
            a, b = ring[i], ring[(i + 1) % 6]
            for cap, p, q in ((y + height / 2, a, b), (y - height / 2, b, a)):
                positions = ((x, cap, z), q, p)
                normal = triangle_normal(*positions)
                first = len(self.vertices)
                for point, uv in zip(positions, ((.5, 0), (0, 1), (1, 1))):
                    lean = normal
                    if rounded:
                        out = [p - c for p, c in zip(point, center)]
                        lean = [.5 * n + .5 * o / sqrt(sum(v * v for v in out)) for n, o in zip(normal, out)]
                        lean = [round(v / sqrt(sum(w * w for w in lean)), 6) for v in lean]
                    self.vertices.append([*map(lambda n: round(n, 5), point), *lean, *uv])
                    self.colors.append(list(color))
                    if weight is not None:
                        self.skin.append(weight)
                self.indices.extend(range(first, first + 3))

    def write(self, name, metal=0):
        """The first `metal` indices form a part of their own, with the material <name>_armour."""
        parts = [dict(name=name, indices=self.indices[metal:])]
        if metal:
            parts.insert(0, dict(name=name + '_armour', indices=self.indices[:metal],
                                 material=f'assets/{name}_armour.material.json'))
        data = dict(version=1, vertices=self.vertices, colors=self.colors, primitives=parts)
        if self.skin:
            data['skin'] = self.skin
        document(f'assets/{name}.mesh.json', data, compact=True)


def triangle_normal(a, b, c):
    x, y, z = (b[i] - a[i] for i in range(3))
    X, Y, Z = (c[i] - a[i] for i in range(3))
    normal = [y * Z - z * Y, z * X - x * Z, x * Y - y * X]
    length = sqrt(sum(n * n for n in normal))
    return [round(n / length, 6) for n in normal]


def room(name, center, depth, outer, steel, floor, seam, accent, light, glow):
    shell, lamps = Model(), Model()
    wall = (steel[0] + 8, steel[1] + 8, steel[2] + 10)
    pale = tuple(min(255, c + 48) for c in accent)
    dim = tuple(round(c * .28) for c in accent)
    entity(name, transform(y=1.75, z=center),
           fields('Zone3D', half_x=4.26, half_y=1.95, half_z=depth / 2),
           fields('AudioZone3D', occlusion_damp=.22 if name == 'vault' else .34))

    def solid(label, p, size, color):
        x, y, z = p
        shell.box((x, y, z - center), size, color, ao=True)
        entity(f'{name}_{label}', transform(*p), box_collider(size))

    def trim(p, size, color):
        shell.box(p, size, color, ao=True)

    # The slab shows between the floor plates as their seams.
    trim((0, -.16, 0), (8.5, .32, depth), seam)
    solid('ceiling', (0, 3.65, center), (8.5, .3, depth), steel)
    solid('left', (-4.12, 1.75, center), (.24, 3.5, depth + .25), wall)
    solid('right', (4.12, 1.75, center), (.24, 3.5, depth + .25), wall)
    solid('endwall', (0, 1.75, outer), (8., 3.5, .25), wall)

    # Panel bays, kick plates and conduits give each wall depth without blocking the walkway.
    for i, z in enumerate((-depth / 2 + 1 + j * 2 for j in range(depth // 2))):
        for side in (-1, 1):
            trim((side * 3.95, 1.28, z), (.10, 2.45, 1.8), wall if i % 2 else steel)
            trim((side * 3.875, .26, z), (.15, .16, 1.83), dim)
            trim((side * 3.92, 3.12, z), (.16, .15, 1.96), dim)
            trim((side * 3.94, 1.68, z + .86), (.11, 3.32, .09), dim)
            if i % 2 == 0:
                trim((side * 3.81, 1.85, z), (.16, .60, .98), (26, 34, 49))
                for column in range(3):
                    lamps.box((side * 3.72, 1.85, z - .29 + column * .29), (.05, .24, .12), pale)
        for x in (-2.85, 2.85):
            trim((x, .008, z), (.07, .016, 1.46), accent)
        trim((0, .005, z), (3.85, .01, 1.89), tuple(c - 7 if i % 2 else c + 8 for c in floor))
        for lane in (-1, 1):
            trim((lane * 2.25, 3.42, z), (.52, .16, 1.46), dim)
            if i % 2 == 0:
                lamps.box((lane * 2.25, 3.31, z), (.28, .10, 1.12), pale)
    if name == 'vault':
        solid('plinth', (0, .33, -8.13), (2.12, .66, 1.54), (99, 68, 96))
        for x in (-1.02, 1.02):
            trim((x, .71, -8.13 - center), (.11, .13, 1.48), accent)
    else:
        shell.box((0, 1.35, 3.81), (3.50, .96, .13), (23, 35, 48), ao=True)
        for i in range(9):
            lamps.box((-1.4 + i * .35, 1.35, 3.715), (.18, .24 if i % 2 else .5, .06), pale)

    shell.write(name)
    lamps.write(name + '_panels')
    entity(name + '_shell', transform(z=center), mesh(name), member(name))
    entity(name + '_panels', transform(z=center), mesh(name + '_panels', 0), member(name))
    entity(name + '_lamp', transform(y=2.55, z=center + 1.1), point_light(light, 5.2, glow), member(name))


def doorway():
    brass, alloy = (139, 117, 78), (74, 86, 107)
    solid = [((-2.64, 1.75, 0), (2.72, 3.5, .32)), ((2.64, 1.75, 0), (2.72, 3.5, .32)),
             ((0, 3.10, 0), (2.56, .8, .32))]
    for i, (p, size) in enumerate(solid):
        entity(f'frame_solid_{i}', transform(*p), box_collider(size))
    for side, zone in ((1, 'intake'), (-1, 'vault')):
        # Each room owns only its own slice of the bulkhead, including the doorway reveal.
        frame, bars = Model(), Model()
        for p, size in solid:
            frame.box((p[0], p[1], side * .08), (size[0], size[1], .16), alloy, ao=True)
        for x in (-1.39, 1.39):
            frame.box((x, 1.4, side * .205), (.22, 2.8, .09), brass, ao=True)
            for y in (.60, 2.08):
                bars.box((x, y, side * .265), (.08, .27, .034), (255, 219, 124))
        frame.box((0, 2.86, side * .205), (2.96, .28, .09), brass, ao=True)
        bars.box((0, 2.86, side * .265), (1.85, .08, .034), (255, 233, 153))
        for i in range(6):
            frame.box((-.95 + i * .38, .009, side * .32), (.18, .018, .22), brass, ao=True)
        base = f'{zone}_bulkhead'
        frame.write(base)
        bars.write(base + '_lamps')
        entity(base, transform(), mesh(base), member(zone))
        entity(base + '_lamps', transform(), mesh(base + '_lamps', 0), member(zone))
    entity('transit_portal', transform(y=1.35),
           fields('Portal3D', zone_a='@intake', zone_b='@vault', width=2.56, height=2.70, open=True))
    # One continuous collision plane across the seam between the two room meshes.
    entity('station_floor', transform(y=-.16, z=-1), box_collider((8.5, .32, 18)))


def warden_bone(name, parent, x=0, y=0, z=0):
    return dict(name=name, parent=parent, rest=[x, y, z, 0, 0, 0, 1, 1, 1, 1])


def actors():
    enemy, gem, energy = Model(), Model(), Model()
    # The clip only turns the gimbal. The arms and pods hang from it for the ragdoll, and the keel and
    # the eye carry no faces: they are the corners a fallen hull rests on.
    document('assets/warden.skel.json', dict(version=1, bones=[
        dict(name='chassis'), warden_bone('gimbal', 0),
        warden_bone('keel', 1, y=-.2), warden_bone('eye', 1, y=.05, z=.35),
        warden_bone('left_arm', 1, x=-.29, y=.02), warden_bone('right_arm', 1, x=.29, y=.02),
        warden_bone('left_pod', 4, x=-.22), warden_bone('right_pod', 5, x=.22)]))
    hull = [0, 105, 1, 150]
    enemy.gem((0, .04, 0), .48, .70, (174, 106, 83), hull, rounded=True)
    enemy.box((0, .05, .315), (.49, .24, .23), (65, 38, 58), ao=True, weight=hull)
    lamps = [((0, .05, .442), (.36, .088, .048), (255, 163, 98), hull)]
    for side, arm, pod in ((-1, [4, 255, 4, 0], [6, 255, 6, 0]), (1, [5, 255, 5, 0], [7, 255, 7, 0])):
        enemy.box((side * .412, .02, 0), (.28, .18, .46), (155, 108, 94), ao=True, weight=arm)
        enemy.box((side * .555, -.09, 0), (.15, .27, .38), (91, 61, 93), ao=True, weight=pod)
        lamps.append(((side * .57, -.095, .201), (.081, .10, .027), (249, 191, 131), pod))
    armour = len(enemy.indices)
    for p, size, color, bone in lamps:
        enemy.box(p, size, color, weight=bone)
    enemy.write('warden', armour)
    # Polished copper over the painted hull. The eye and the lamps keep glowing: they are not metal.
    document('assets/warden_armour.material.json', dict(version=1, color=[255, 255, 255], reflection='Copper',
                                                        reflection_strength=.9))
    keys = [[t, 0, y, 0, 0, 0, round(sin(a), 6), round(cos(a), 6), 1, 1, 1]
            for t, y, a in ((0, 0, 0), (.24, .07, .12), (.48, 0, 0), (.72, -.04, -.12), (.96, 0, 0))]
    document('assets/warden.anim3d.json', dict(version=1, clips=[dict(name='stabilize', duration=.96,
             tracks=[dict(bone=1, keys=keys)])]))
    entity('warden', transform(y=1.46, z=-4.9), mesh('warden', cast_shadows=True), member('vault'),
           fields('Animator3D', skeleton='assets/warden.skel.json', animations='assets/warden.anim3d.json', clip='stabilize'),
           # It lands on the architecture (category 0) and the relay (3). The hull is much thicker than
           # its few bones suggest, and a spread smaller than the hull lets a hit on one side spin it.
           fields('Ragdoll3D', radius=.11, collision_mask=(1 << 0) | (1 << 3), impulse_radius=1.4),
           box_collider((1.28, .77, .98), 2), emitter('warn', .49, reach=15))
    gem.gem((0, 0, 0), .64, 1.50, (216, 205, 255))
    gem.gem((0, 0, 0), .69, .34, (250, 239, 255))
    gem.write('relay')
    entity('relay', transform(y=1.62, z=-8.13), mesh('relay', 0), box_collider((1.25, 1.51, 1.17), 3),
           member('vault'), point_light((200, 156, 255), 6.4, .8), emitter('hum_vault', .50, loop=True, auto=True))
    entity('relay_beam', transform(y=3.10, z=-8.13), member('vault'),
           fields('LightBeam3D', length=3.0, start_width=.6, end_width=2.3, r=222, g=206, b=255, strength=1))
    entity('haze', transform(), fields('Fog3D', start=6, end=30, r=104, g=92, b=168, use_sky_color=False))
    entity('vent', transform(x=-3.6, y=1.1, z=3.1), member('intake'), emitter('hum_intake', .38, loop=True, auto=True))
    entity('shot', transform(), emitter('shot', .65, spatial=False))
    entity('impact', transform(), emitter('impact', .62))
    entity('clear', transform(), emitter('clear', .53, spatial=False))

    energy.gem((0, 0, 0), .082, .32, (224, 252, 255))
    energy.write('pulse')
    for name in ('pulse_0', 'pulse_1', 'pulse_2', 'hostile_pulse'):
        hostile = name.startswith('hostile')
        color = (255, 143, 88) if hostile else (120, 236, 255)
        entity(name, transform(), member('vault' if hostile else 'intake'),
               mesh('pulse', 0, visible=False, r=color[0], g=color[1], b=color[2]),
               point_light(color, 2.4, .94, False))
    for index in range(6):
        entity(f'scorch_{index}', transform(), member('intake'),
               decal('scorch', .58, .58, visible=False, opacity=210, depth_bias=.014))
    # Sparks that wait for a hit: they play once each time the game asks for a burst.
    for index in range(3):
        entity(f'sparks_{index}', transform(), member('intake'),
               fields('ParticleEmitter3D', preset=2, enabled=False, loop=False, size=1.1,
                      own_colors=True, r=255, g=176, b=72, end_r=255, end_g=70, end_b=16, seed=index + 1))


def png(path, size, pixel):
    # Stored, not compressed: zlib versions compress differently, and --check compares bytes.
    def chunk(tag, data):
        return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))
    rows = b''.join(b'\0' + bytes(n for x in range(size) for n in pixel(x, y)) for y in range(size))
    FILES[path] = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, 8, 6, 0, 0, 0))
                   + chunk(b'IDAT', zlib.compress(rows, 0)) + chunk(b'IEND', b''))


# The HUD font for the doubled screen, drawn for this game. Each glyph is a set of pen strokes: points are
# an x digit (0 to 6) and a hexadecimal y digit, 0 at the top of a capital and a on the baseline.
GLYPHS = {
    ' ': '', '!': '00 07;0a 0a', '"': '00 03;30 33', '#': '10 1a;50 5a;03 63;07 67',
    '$': '62 51 11 02 04 15 55 66 68 59 19 08;30 3a', '%': '60 0a;00 10 11 01 00;59 69 6a 5a 59',
    '&': '6a 13 11 20 30 41 42 06 08 1a 3a 66', "'": '00 03', '(': '20 02 08 2a', ')': '00 22 28 0a',
    '*': '32 38;13 57;17 53', '+': '32 38;05 65', ',': '1a 0c', '-': '05 45', '.': '0a 0a', '/': '50 0a',
    '0': '20 40 62 68 4a 2a 08 02 20;34 36', '1': '02 20 2a;0a 4a', '2': '02 20 40 62 63 0a 6a',
    '3': '01 10 40 62 63 45 25;45 67 68 4a 1a 09', '4': '4a 40 07 67', '5': '60 00 04 44 66 68 4a 1a 09',
    '6': '51 40 20 02 08 2a 4a 68 66 44 05', '7': '00 60 62 26 2a',
    '8': '20 40 62 63 45 25 03 02 20;25 07 08 2a 4a 68 67 45', '9': '19 2a 4a 68 62 40 20 02 04 26 65',
    ':': '03 03;09 09', ';': '13 13;1a 0c', '<': '52 05 58', '=': '03 53;07 57', '>': '02 55 08',
    '?': '02 20 40 62 63 36 37;3a 3a', '@': '46 44 24 26 46 66 62 40 20 02 08 2a 5a',
    'A': '0a 02 20 40 62 6a;06 66', 'B': '00 40 62 63 45 05;45 67 68 4a 0a 00', 'C': '62 40 20 02 08 2a 4a 68',
    'D': '00 40 62 68 4a 0a 00', 'E': '60 00 0a 6a;05 45', 'F': '60 00 0a;05 45',
    'G': '62 40 20 02 08 2a 4a 68 65 35', 'H': '00 0a;60 6a;05 65', 'I': '00 40;20 2a;0a 4a', 'J': '60 68 4a 2a 08',
    'K': '00 0a;60 15 6a;05 15', 'L': '00 0a 6a', 'M': '0a 00 34 60 6a', 'N': '0a 00 6a 60',
    'O': '20 40 62 68 4a 2a 08 02 20', 'P': '0a 00 40 62 64 46 06', 'Q': '20 40 62 68 4a 2a 08 02 20;47 6a',
    'R': '0a 00 40 62 64 46 06;36 6a', 'S': '62 40 20 02 03 25 45 67 68 4a 2a 08', 'T': '00 60;30 3a',
    'U': '00 08 2a 4a 68 60', 'V': '00 03 3a 63 60', 'W': '00 0a 36 6a 60', 'X': '00 6a;60 0a', 'Y': '00 35 60;35 3a',
    'Z': '00 60 0a 6a', '[': '30 00 0a 3a', '\\': '00 5a', ']': '00 30 3a 0a', '^': '03 30 63', '_': '0c 6c',
    '`': '00 22', 'a': '13 43 54 5a;56 16 07 09 1a 3a 58', 'b': '00 0a;05 23 43 54 59 4a 2a 08',
    'c': '54 43 13 04 09 1a 4a 59', 'd': '50 5a;55 33 13 04 09 1a 3a 58', 'e': '06 56 54 43 13 04 09 1a 4a 59',
    'f': '40 30 12 1a;04 44', 'g': '53 5c 4d 1d;55 33 13 04 08 19 39 57', 'h': '00 0a;05 23 43 54 5a',
    'i': '00 00;03 0a', 'j': '30 30;33 3c 2d 0d', 'k': '00 0a;53 07;26 5a', 'l': '00 09 1a 2a',
    'm': '0a 03 23 34 3a;34 43 53 64 6a', 'n': '03 0a;05 23 43 54 5a', 'o': '13 43 54 59 4a 1a 09 04 13',
    'p': '03 0d;05 23 43 54 59 4a 2a 08', 'q': '53 5d;55 33 13 04 09 1a 3a 58', 'r': '03 0a;06 23 43',
    's': '53 13 04 05 16 46 57 59 4a 0a', 't': '10 19 2a 4a;03 43', 'u': '03 09 1a 3a 58;53 5a', 'v': '03 2a 53',
    'w': '03 1a 36 5a 63', 'x': '03 5a;53 0a', 'y': '03 2a;53 1d 0d', 'z': '03 53 0a 5a',
    '{': '30 10 14 05 16 1a 3a', '|': '00 0c', '}': '00 20 24 35 26 2a 0a', '~': '06 24 46 64', '\x7f': '',
}


def font(path):
    # Packed 32blit font: a header, the advance of each character, then each glyph column from left to right
    # with its top pixel in the lowest bit.
    width, height, line_gap, space = 8, 16, 2, 6
    advances, bitmaps = bytearray(), bytearray()
    for code in range(32, 128):
        pixels = set()
        for stroke in filter(None, GLYPHS[chr(code)].split(';')):
            points = [(int(p[0]), int(p[1], 16)) for p in stroke.split()]
            for (x0, y0), (x1, y1) in zip(points, points[1:]):
                steps = max(abs(x1 - x0), abs(y1 - y0), 1)
                for step in range(steps + 1):
                    # Rounded to the nearest pixel in whole numbers, then drawn with a pen two pixels wide.
                    x = x0 + (2 * step * (x1 - x0) + steps) // (2 * steps)
                    y = y0 + (2 * step * (y1 - y0) + steps) // (2 * steps)
                    pixels |= {(x + i, y + j) for i in range(2) for j in range(2)}
        assert all(0 <= x < width and 0 <= y < height for x, y in pixels), chr(code)
        advances.append(max((x for x, _ in pixels), default=space - 3) + 3)
        for x in range(width):
            bitmaps += sum(1 << y for y in range(height) if (x, y) in pixels).to_bytes((height + 7) // 8, 'little')
    FILES[path] = b'FONT' + bytes((96, width, height, line_gap)) + bytes(advances) + bytes(bitmaps)


def scorch(x, y):
    x, y = (x - 15.5) / 15.5, (y - 15.5) / 15.5
    radius = hypot(x, y)
    noise = (.55 + .45 * sin(x * 47 + y * 31) * cos(y * 39 - x * 21))
    alpha = min(1, max(0, 1.18 - radius * 1.38) * noise)
    rim = max(0, 1 - abs(radius - .52) * 7) * noise
    return (28 + int(118 * rim), 20 + int(35 * rim), 30 + int(9 * rim), round(255 * alpha))


def write_wav(name, duration, signal):
    output = io.BytesIO()
    rate = 22050
    with wave.open(output, 'wb') as wav:
        wav.setparams((1, 2, rate, 0, 'NONE', 'not compressed'))
        samples = [round(30000 * signal(i / rate)) for i in range(round(duration * rate))]
        wav.writeframes(struct.pack(f'<{len(samples)}h', *samples))
    FILES[f'assets/{name}.wav'] = output.getvalue()


def original_audio():
    tau = 2 * pi
    rng = random.Random(2026)
    write_wav('hum_intake', 1, lambda t: .20 * sin(tau * 56 * t) + .09 * sin(tau * 112 * t) * sin(tau * 7 * t))
    write_wav('hum_vault', 1, lambda t: .31 * sin(tau * 68 * t) + .16 * sin(tau * 102 * t) * (.8 + .2 * cos(tau * 4 * t)))
    write_wav('shot', .16, lambda t: exp(-33*t) * (.62 * sin(tau * (830*t - 1800*t*t)) + .23 * rng.uniform(-1, 1)))
    write_wav('impact', .23, lambda t: exp(-18*t) * (.44 * sin(tau * (490*t - 680*t*t)) + .40 * rng.uniform(-1, 1)))
    write_wav('warn', .40, lambda t: .42 * sin(tau * 333*t) * sin(pi*t/.40) ** 2 * (.62 + .38 * cos(tau*12*t)))
    write_wav('clear', .72, lambda t: .48 * sin(tau * (440 if t < .23 else 660) * t) * sin(pi*t/.72) ** 2)


def generate():
    room('intake', 4, 8, 8.125, (59, 83, 106), (59, 83, 106), (59, 83, 106), (65, 185, 218), (130, 219, 255), 1.25)
    # The relay lights the vault as well, and bloom spreads whatever passes its threshold. Dark floor
    # plates and low lights keep the surfaces under it, so only the lamps and the relay glow.
    room('vault', -5, 10, -10.125, (84, 67, 103), (46, 35, 60), (20, 14, 29), (186, 128, 222), (205, 149, 255), .55)
    doorway()
    entity('key', transform(rotation_x=-.60, rotation_y=.09, rotation_w=.795),
           fields('Light3D', kind=0, ambient=.75, intensity=.50, r=194, g=214, b=246,
                  cast_shadows=True, shadow_opacity=.30))
    entity('operator', transform(z=6.6), fields('CharacterController3D', radius=.30, height=1.70,
           step_height=.18, collision_mask=13),
           fields('Collider3D', shape=2, radius=.30, half_height=.52, offset_y=.82, category=1))
    entity('visor', transform(y=1.46, z=6.6), fields('Camera3D', fov=59, near_plane=.08, far_plane=30),
           fields('CameraRig3D', target='@operator', eye_height=1.46, smoothing=0,
                  min_pitch=-70, max_pitch=70, collide_walls=False),
           fields('PostFx3D', bloom_enabled=True, bloom_threshold=.65, bloom_intensity=.74,
                  exposure=1.10, vignette=.23, tint_r=232, tint_g=247, tint_b=255))
    actors()
    png('assets/scorch.png', 32, scorch)
    font('assets/hud.font')
    original_audio()
    text('scenes/main.scene', '\n'.join(SCENE) + '\n')


def verify_scene():
    manifest = json.loads((ROOT / 'blit-project.json').read_text(encoding='utf-8'))
    registry = json.loads((ROOT / manifest['registry']).read_text(encoding='utf-8'))
    scene = FILES[manifest['scene']].decode().splitlines()
    assert scene[0].startswith('scene 1 ')
    objects = {}
    for line in scene[1:]:
        if line.startswith('entity '):
            current = line.split()[1]
            assert current not in objects, current
            objects[current] = {}
        elif line.strip():
            component, *args = shlex.split(line)
            assert component not in objects[current], (current, component)
            objects[current][component] = dict(arg.split('=', 1) for arg in args)
    cameras = [name for name, parts in objects.items()
               if 'Camera3D' in parts and parts['Camera3D'].get('active', 'true') == 'true']
    portals = [parts['Portal3D'] for parts in objects.values() if 'Portal3D' in parts]
    assert cameras == ['visor'] and len(portals) == 1 and portals[0]['open'] == 'true'
    assert sum('Zone3D' in parts for parts in objects.values()) == 2
    assert {portals[0]['zone_a'], portals[0]['zone_b']} == {'@intake', '@vault'}
    radius = float(objects['operator']['CharacterController3D']['radius'])
    assert float(portals[0]['width']) > 2 * radius
    assert float(portals[0]['height']) > float(objects['operator']['CharacterController3D']['height'])
    reference_types = {('CameraRig3D', 'target'): 'CharacterController3D', ('ZoneMember3D', 'zone'): 'Zone3D',
                       ('Portal3D', 'zone_a'): 'Zone3D', ('Portal3D', 'zone_b'): 'Zone3D'}
    for name, components in objects.items():
        assert 'Transform3D' in components, name
        for component, values in components.items():
            for field, value in values.items():
                kind = registry['components'][component][field]
                if kind == 'path':
                    assert value in FILES, (name, value)
                if kind == 'entity':
                    assert value.startswith('@') and reference_types[component, field] in objects[value[1:]], (name, value)
                if kind == 'float':
                    assert abs(float(value)) < 1e6, (name, field, value)
                if kind == 'uint32':
                    assert 0 <= int(value) <= 0xffffffff, (name, field, value)
                if kind == 'bool':
                    assert value in ('true', 'false'), (name, field, value)
            if component in ('MeshRenderer3D', 'Decal3D'):
                assert 'ZoneMember3D' in components, name
            if component == 'Animator3D':
                bones = json.loads(FILES[values['skeleton']])['bones']
                clips = json.loads(FILES[values['animations']])['clips']
                skin = json.loads(FILES[components['MeshRenderer3D']['mesh']])['skin']
                assert all(a < len(bones) and b < len(bones) and wa + wb == 255 for a, wa, b, wb in skin)
                clip = next(c for c in clips if c['name'] == values['clip'])
                for track in clip['tracks']:
                    times = [k[0] for k in track['keys']]
                    assert sorted(set(times)) == times and times[-1] <= clip['duration']
    for name, data in FILES.items():
        if name.endswith('.mesh.json'):
            model = json.loads(data)
            verts, colors = model['vertices'], model['colors']
            assert 3 <= len(verts) == len(colors) <= 65535, name
            assert all(len(v) == 8 for v in verts) and all(0 <= c <= 255 for rgb in colors for c in rgb), name
            for part in model['primitives']:
                indices = part['indices']
                assert len(indices) % 3 == 0 and min(indices) >= 0 and max(indices) < len(verts), name
                for i in range(0, len(indices), 3):
                    a, b, c = (verts[index] for index in indices[i:i+3])
                    n = triangle_normal(a, b, c)
                    assert sum(n[j] * a[3+j] for j in range(3)) > (.6 if name.startswith('assets/warden') else .99), (name, i)
        if name.endswith('.wav'):
            with wave.open(io.BytesIO(data), 'rb') as wav:
                assert wav.getnchannels() == 1 and wav.getsampwidth() == 2 and wav.getframerate() == 22050
                assert len(wav.readframes(wav.getnframes())) > 0, name
    return len(objects)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true', help='validate and compare without changing any files')
    opts = parser.parse_args()
    generate()
    objects = verify_scene()
    for name, data in FILES.items():
        path = ROOT / name
        if opts.check:
            if not path.is_file() or path.read_bytes() != data:
                parser.exit(1, f'Stale or missing generated file: {name}\n')
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
    print(f'Validated {objects} scene entities and {len(FILES) - 1} asset files; '
          + ('generated files match.' if opts.check else 'generated files written.'))


if __name__ == '__main__':
    main()
