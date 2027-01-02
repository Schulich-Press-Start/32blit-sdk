"""Baked light against the renderer's formula, the atlas guarantees, and the renderer itself.

Set BLIT_SCENE_CAPTURE to the scene_3d_capture executable to include the rendered comparison;
CTest's Scene3D.LightBake does.
"""

import contextlib
import io
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import blit_light_bake
import blit_tools

AMBIENT = 0.65
CAMERA = ('entity camera\n  Transform3D y=7 z=10 rotation_x=-0.3420201 rotation_w=0.9396926\n'
          '  Camera3D fov=60 far_plane=60\n')
LAMP = 'entity lamp\n  Transform3D x=1 y=1.5 z=-1\n  Light3D kind=1 range=4 intensity=1.5 r=255 g=240 b=200\n'


def renderer_value(point, normal, color, lamp, light_range, intensity, light_color):
    """Shading::calculateLambert() and toneMap3() for one point, written out independently in scalars."""
    def smooth(x, width):
        return 0 if x <= 0 else (x / width) ** 2 * (2 - x / width) * width if x < width else x
    lit = [smooth(normal[1] * 0.22 + 0.08, 0.05) * AMBIENT] * 3
    offset = [l - p for l, p in zip(lamp, point)]
    squared = sum(c * c for c in offset)
    if squared <= light_range ** 2:
        facing = sum(o * n for o, n in zip(offset, normal)) / math.sqrt(squared)
        diffuse = smooth(facing + 0.2, 0.1) * 1.1 / 1.2 * intensity / (1 + squared / light_range ** 2)
        lit = [value + diffuse * c for value, c in zip(lit, light_color)]
    lit = [value * c for value, c in zip(lit, color)]
    lit = [value * 1.05 / (0.3 + value) for value in lit]
    luminance = 0.299 * lit[0] + 0.587 * lit[1] + 0.114 * lit[2]
    return [min(max(value + (value - luminance) * 0.18, 0), 1) for value in lit]


def rgb565(color):
    return [(color[0] >> 3) / 31, (color[1] >> 2) / 63, (color[2] >> 3) / 31]


class LightBakeTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.project = Path(temporary.name).resolve()

    def write(self, path, content):
        target = self.project / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(content.encode('utf-8') if isinstance(content, str) else content)

    def mesh(self, path, vertices, primitives, **extra):
        self.write(path, json.dumps({'version': 1, 'vertices': vertices, 'primitives': primitives, **extra}))

    def floor(self, path='assets/floor.mesh.json', half=8, cells=1, repeats=16, material='assets/floor.material.json'):
        """A square floor at y = 0 facing up, cut into cells x cells quads, with one continuous texture mapping."""
        steps = [half * (2 * i / cells - 1) for i in range(cells + 1)]
        vertices = [[x, 0, z, 0, 1, 0, (x / half + 1) * repeats / 2, (z / half + 1) * repeats / 2] for z in steps for x in steps]
        indices = []
        for row in range(cells):
            for column in range(cells):
                a = row * (cells + 1) + column
                b, c, d = a + 1, a + cells + 1, a + cells + 2
                indices += [a, c, b, b, c, d]
        self.mesh(path, vertices, [{'indices': indices, 'material': material}])

    def texture(self, plain=False):
        pixels = np.full((16, 16, 3), 255 if plain else 200, np.uint8)
        if not plain:
            pixels[:8, :8] = [240, 120, 40]
            pixels[12:, 12:] = [40, 80, 240]
        buffer = io.BytesIO()
        Image.fromarray(pixels).save(buffer, 'PNG')
        self.write('assets/floor.png', buffer.getvalue())
        self.write('assets/floor.material.json', '{"version": 1, "texture": "assets/floor.png"}')
        return pixels

    def scene(self, text, path='scenes/level.scene'):
        self.write(path, 'scene 1 Level\n' + text)

    def bake(self, *entities, **options):
        result = blit_light_bake.bake(self.project, 'scenes/level.scene', entities or ['floor'], **options)
        pages = [np.array(Image.open(self.project / texture['path'])) for texture in result['textures']]
        return result, pages

    def test_floor_matches_the_renderer_formula(self):
        base = self.texture()
        self.floor()
        self.scene('entity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/floor.mesh.json lighting=1\n' + LAMP)
        result, (page,) = self.bake(edge_fade=0)
        # One quad at the base texture's own density, with no texels spent on guards.
        self.assertEqual(page.shape, (256, 256, 3))
        self.assertEqual(result['texture_bytes'], 256 * 256 * 2)

        def expected(column, row):
            point = (column + 0.5) / 16 - 8, 0, (row + 0.5) / 16 - 8
            light = renderer_value(point, (0, 1, 0), (1, 1, 1), (1, 1.5, -1), 4, 1.5, rgb565([255, 240, 200]))
            return [t * l for t, l in zip(rgb565([int(c) for c in base[row % 16, column % 16]]), light)]
        for column in range(3, 256, 11):
            for row in range(5, 256, 11):
                for value, wanted, level in zip(rgb565([int(c) for c in page[row, column]]), expected(column, row), (31, 63, 31)):
                    self.assertAlmostEqual(value, wanted, delta=0.51 / level, msg=f'texel {column},{row}')

        # Walk one base texel's repeats away from the lamp: bright, falling without jumps, then ambient.
        green = [int(page[116, column, 1]) for column in range(154, 256, 16)]
        ambient = int(page[4 + 16 * 15, 10, 1])
        inside = [column for column in range(154, 256, 16) if math.hypot((column + .5) / 16 - 9, (116.5) / 16 - 7, 1.5) <= 4]
        self.assertGreater(green[0], 2 * ambient)
        self.assertEqual(green, sorted(green, reverse=True))
        self.assertEqual(green[len(inside):], [ambient] * (len(green) - len(inside)))

    def test_default_fades_smoothly_to_ambient_at_the_range_and_zero_keeps_the_step(self):
        self.texture(plain=True)
        self.floor(repeats=8)
        self.scene('entity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/floor.mesh.json\n' + LAMP)
        cut, faded = (self.bake(**options)[1][0][56, :, 1].astype(int) for options in ({'edge_fade': 0}, {}))
        distance = np.hypot((np.arange(128) + 0.5) / 8 - 9, 1.5)
        inside = np.flatnonzero(distance < 4)
        self.assertLessEqual(np.abs(np.diff(cut[inside])).max(), 12)
        self.assertLessEqual(np.abs(np.diff(faded)).max(), 12)
        # The renderer stops a light at its range rather than fading it there.
        self.assertGreater(cut[inside[-1]] - cut[inside[-1] + 1], 40)
        near = distance < 2
        np.testing.assert_array_equal(cut[near], faded[near])
        self.assertTrue((faded[distance > 4] == cut[0]).all())
        self.assertLessEqual(faded[inside[-1]] - cut[0], 4)

    def test_every_patch_is_surrounded_by_its_own_colour(self):
        colors = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0), (255, 0, 255), (0, 255, 255)]
        vertices, primitives = [], []
        for face, color in enumerate(colors):
            axis, sign = face // 2, 1 - 2 * (face % 2)
            normal, across = np.eye(3)[axis] * sign, np.eye(3)[(axis + 1) % 3]
            up = np.cross(normal, across)
            start = len(vertices)
            for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                vertices.append([*(normal + a * across + b * up), *normal, 0, 0])
            self.write(f'assets/{face}.material.json', json.dumps({'version': 1, 'color': color}))
            primitives.append({'indices': [start, start + 1, start + 2, start, start + 2, start + 3], 'material': f'assets/{face}.material.json'})
        self.mesh('assets/box.mesh.json', vertices, primitives)
        self.scene('entity box\n  Transform3D\n  MeshRenderer3D mesh=assets/box.mesh.json\n'
                   'entity lamp\n  Transform3D x=9 y=9 z=9\n  Light3D kind=1 range=90 intensity=4\n'
                   'entity lamp2\n  Transform3D x=-9 y=-9 z=-9\n  Light3D kind=1 range=90 intensity=4\n')
        result, (page,) = self.bake('box')
        mesh = json.loads((self.project / result['meshes']['box']).read_text())
        self.assertEqual(len(mesh['primitives']), 1)
        corners = np.array([v[6:8] for v in mesh['vertices']]) * page.shape[1::-1]
        for face, color in enumerate(colors):
            low, high = np.round(corners[face * 4:face * 4 + 4].min(0)).astype(int), np.round(corners[face * 4:face * 4 + 4].max(0)).astype(int)
            self.assertEqual((high - low).tolist(), [16, 16])
            around = page[max(low[1] - 1, 0):high[1] + 1, max(low[0] - 1, 0):high[0] + 1]
            np.testing.assert_array_equal(around > 0, np.broadcast_to(np.array(color) > 0, around.shape))

    def test_separate_tiles_with_whole_texture_repeats_share_one_patch(self):
        self.texture()
        vertices, indices = [], []
        for tile in range(4):
            start = len(vertices)
            vertices += [[tile + x, 0, z, 0, 1, 0, x, z] for x, z in ((0, 0), (1, 0), (1, 1), (0, 1))]
            indices += [start, start + 2, start + 1, start, start + 3, start + 2]
        self.mesh('assets/row.mesh.json', vertices, [{'indices': indices, 'material': 'assets/floor.material.json'}])
        self.scene('entity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/row.mesh.json\n' + LAMP)
        result, (page,) = self.bake()
        self.assertEqual(result['patches'], 1)
        self.assertEqual(page.shape, (16, 64, 3))

    def test_cutout_texture_keeps_its_holes(self):
        pixels = np.full((16, 16, 4), 255, np.uint8)
        pixels[:, 8:, 3] = 0
        buffer = io.BytesIO()
        Image.fromarray(pixels).save(buffer, 'PNG')
        self.write('assets/fence.png', buffer.getvalue())
        self.write('assets/floor.material.json', '{"version": 1, "texture": "assets/fence.png"}')
        self.floor(half=1, repeats=2)
        self.scene('entity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/floor.mesh.json\n' + LAMP)
        result, (page,) = self.bake()
        np.testing.assert_array_equal(page[..., 3], np.tile(pixels[..., 3], (2, 2)))
        self.assertEqual(result['texture_bytes'], 32 * 32 * 3)

    def test_budget_refusal_writes_nothing_and_names_a_density_that_fits(self):
        self.texture()
        self.floor()
        self.scene('entity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/floor.mesh.json\n' + LAMP)
        errors = io.StringIO()
        arguments = ['bake-lights', 'scenes/level.scene', 'floor', '--project-dir', str(self.project), '--budget-kib', '40']
        with contextlib.redirect_stderr(errors):
            self.assertEqual(blit_tools.main(arguments), 1)
        self.assertIn('need 128 KiB, above the 40 KiB budget', errors.getvalue())
        self.assertFalse((self.project / 'assets/baked').exists())
        self.assertFalse((self.project / 'scenes/level_baked.scene').exists())
        suggestion = errors.getvalue().split('; ')[1].split(' needs ')[0].split()
        with contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual(blit_tools.main(arguments + suggestion), 0)
        self.assertIn('texture memory: 32 KiB of 40 KiB', output.getvalue())

    def test_dry_run_reports_the_memory_of_the_bake_and_writes_nothing(self):
        self.texture()
        self.floor()
        self.scene('entity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/floor.mesh.json\n' + LAMP)
        arguments = ['bake-lights', 'scenes/level.scene', 'floor', '--project-dir', str(self.project)]
        memory = []
        for extra in (['--dry-run'], []):
            with contextlib.redirect_stdout(io.StringIO()) as output:
                self.assertEqual(blit_tools.main(arguments + extra), 0)
            memory.append(output.getvalue().splitlines()[-1])
            self.assertEqual((self.project / 'assets/baked').exists(), not extra)
            self.assertEqual((self.project / 'scenes/level_baked.scene').exists(), not extra)
        self.assertEqual(memory[0], memory[1])

    def test_shadows_darken_only_what_the_wall_hides(self):
        self.texture(plain=True)
        self.floor(repeats=8)
        # A wall at x = 2, one metre tall, between the lamp at x = 0 and the floor beyond it.
        self.mesh('assets/wall.mesh.json', [[2, 0, -2, -1, 0, 0, 0, 0], [2, 0, 2, -1, 0, 0, 0, 0], [2, 1, 2, -1, 0, 0, 0, 0], [2, 1, -2, -1, 0, 0, 0, 0]],
                  [{'indices': [0, 1, 2, 0, 2, 3]}])
        self.scene('entity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/floor.mesh.json cast_shadows=true\n'
                   'entity wall\n  Transform3D\n  MeshRenderer3D mesh=assets/wall.mesh.json\n'
                   'entity lamp\n  Transform3D y=2\n  Light3D kind=1 range=20\n')
        images = []
        for shadows in (False, True):
            result, pages = self.bake('floor', 'wall', shadows=shadows)
            mesh = json.loads((self.project / result['meshes']['floor']).read_text())
            page = pages[int(mesh['primitives'][0]['name'].split()[1])]
            low = np.round(np.array([v[6:8] for v in mesh['vertices']]).min(0) * page.shape[1::-1]).astype(int)
            images.append(page[low[1]:low[1] + 128, low[0]:low[0] + 128, 1].astype(int))
        lit, shadowed = images
        x, z = np.meshgrid((np.arange(128) + 0.5) / 8 - 8, (np.arange(128) + 0.5) / 8 - 8)
        # The lamp is twice the wall's height, so the shadow reaches twice the wall's distance.
        hidden = (x > 2) & (x < 4) & (np.abs(z) <= x)
        np.testing.assert_array_equal(shadowed[~hidden], lit[~hidden])
        self.assertLess(shadowed[hidden].max(), lit[hidden].min())
        self.assertEqual(np.unique(shadowed[hidden]).size, 1)
        self.assertNotIn('cast_shadows=true', (self.project / 'scenes/level_baked.scene').read_text())

    def test_scene_copy_changes_only_the_baked_renderer(self):
        self.floor(material='')
        self.write('scenes/prefabs.scene', 'scene 1 Prefabs\nprefab tile\n  Transform3D\n'
                   '  MeshRenderer3D mesh=assets/floor.mesh.json r=255 g=0 b=0 double_sided=false\n')
        text = ('include scenes/prefabs.scene\n# hand-written note\nentity floor : tile group=ground\n  Transform3D scale_x=2\n'
                'entity other : tile\n  Transform3D y=3\nentity door\n  Transform3D\n  Motion3D angular_y=1\n'
                'entity lantern\n  Transform3D y=1\n  Parent3D parent=@door\n  Light3D kind=1\n' + LAMP)
        self.scene(text)
        with self.assertRaisesRegex(ValueError, 'door has Motion3D.*--exclude-light lantern'):
            self.bake()
        result, (page,) = self.bake(exclude_lights=['lantern'])
        # The red tint the prefab sets is in the pixels now, so the copy has to undo it.
        added = '  MeshRenderer3D mesh=assets/baked/level_baked_floor.mesh.json lighting=0 g=255 b=255\n'
        self.assertEqual((self.project / result['scene']).read_text(),
                         ('scene 1 Level\n' + text).replace('group=ground\n', 'group=ground\n' + added))
        self.assertGreater(page[..., 0].max(), 100)
        self.assertEqual(page[..., 1:].max(), 0)

    def test_spot_lights_stay_out_of_the_bake(self):
        self.floor(material='')
        floor = 'entity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/floor.mesh.json\n'
        self.scene(floor + LAMP)
        _, (without,) = self.bake()
        # Moving is fine too, because a spot light shines while the game runs.
        self.scene(floor + LAMP + 'entity torch\n  Transform3D y=2\n  Light3D kind=2 intensity=5\n  Motion3D angular_y=9\n')
        _, (page,) = self.bake()
        np.testing.assert_array_equal(page, without)

    def test_the_sky_sets_the_sun_that_is_baked(self):
        self.floor(material='')
        floor = 'entity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/floor.mesh.json\n'
        up = 'rotation_x=-0.70710678 rotation_w=0.70710678'
        self.scene(floor + f'entity sun\n  Transform3D {up}\n  Light3D r=80 g=120 b=200 intensity=1 ambient=0.4\n')
        _, (wanted,) = self.bake()
        # Authored from the side, bright and white; the sky turns it overhead, blue and half as strong.
        self.scene(floor + 'entity sun\n  Transform3D\n  Light3D intensity=2 ambient=0.8\nentity sky\n  Sky3D time=23\n')
        arguments = ['bake-lights', 'scenes/level.scene', 'floor', '--project-dir', str(self.project)]
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as errors:
            self.assertEqual(blit_tools.main(arguments + '--sky-light 0.000000 -1.000000 0.000000 80 120 200 0.5 0.5'.split()), 0)
            self.assertEqual(errors.getvalue(), '')
            page = np.array(Image.open(self.project / 'assets/baked/level_baked_0.png'))
            np.testing.assert_array_equal(page, wanted)
            self.assertEqual(blit_tools.main(arguments), 0)
        self.assertIn('Sky3D sets the directional light', errors.getvalue())

    def test_moving_or_already_unlit_entities_are_refused(self):
        self.floor(material='')
        for extra, message in (('\n  Motion3D', 'Motion3D'), ('\n  RigidBody3D', 'RigidBody3D'), ('\n  UvScroll3D scroll_u=1', 'UvScroll3D'),
                               (' lighting=0', 'already Unlit'), (' held_in_front=true', 'held in front'), ('\n  Parent3D parent=@lift', 'lift has Motion3D')):
            self.scene(f'entity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/floor.mesh.json{extra}\n'
                       'entity lift\n  Transform3D\n  Motion3D velocity_y=1\n')
            with self.subTest(extra=extra), self.assertRaisesRegex(ValueError, message):
                self.bake()
        self.scene('entity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/floor.mesh.json\n  RigidBody3D mode=0\n' + LAMP)
        self.bake()

    @unittest.skipUnless(os.environ.get('BLIT_SCENE_CAPTURE'), 'needs the scene_3d_capture executable')
    def test_rendered_bake_looks_like_finely_cut_runtime_lighting(self):
        self.texture()
        self.floor()
        self.floor('assets/fine.mesh.json', cells=64)
        entity = 'entity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/{}.mesh.json lighting=1\n'
        self.scene(entity.format('fine') + LAMP + CAMERA, 'scenes/fine.scene')
        self.scene(entity.format('floor') + LAMP + CAMERA)
        self.bake(edge_fade=0)
        frames = {}
        for name in ('fine', 'level', 'level_baked'):
            image = self.project / f'{name}.ppm'
            subprocess.run([os.environ['BLIT_SCENE_CAPTURE'], str(self.project), f'scenes/{name}.scene', str(image)], check=True)
            with Image.open(image) as frame:
                frames[name] = np.array(frame).astype(int)
        baked, coarse = (np.abs(frames[name] - frames['fine']).mean() for name in ('level_baked', 'level'))
        # 8,192 runtime-lit triangles are the renderer's own answer; the two baked triangles must match it.
        self.assertLess(baked, 3)
        self.assertGreater(coarse, 4 * baked)


if __name__ == '__main__':
    unittest.main()
