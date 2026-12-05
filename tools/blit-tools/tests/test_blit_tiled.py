"""Behavioral Tiled import coverage; uses original generated geometric PNG art."""

import base64
import contextlib
import hashlib
import io
import json
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import blit_tiled
import blit_tools


FIXTURE = Path(__file__).parent / 'fixtures' / 'terrains'
SWATCHES = ((170, 102, 51), (34, 68, 170), (204, 170, 102), (119, 119, 119),
            (68, 136, 68), (204, 170, 102), (136, 187, 68), (64, 128, 192))


def write_atlas(path, columns=4, count=8):
    """Write an original RGB PNG, without imaging packages or borrowed assets."""
    width, height = columns * 8, (count // columns) * 8
    rows = bytearray()
    for y in range(height):
        rows.append(0)  # PNG filter: none
        for x in range(width):
            cell = (y // 8) * columns + x // 8
            rows.extend(SWATCHES[cell % len(SWATCHES)])

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))

    path.write_bytes(b'\x89PNG\r\n\x1a\n' +
                     chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) +
                     chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


def decode_map(data):
    magic, version, width, height, count = struct.unpack_from('<4sHHHH', data)
    if magic != b'BTMP' or version != 2:
        raise AssertionError('expected native BTMP version 2')
    offset, layers = 12, []
    for _ in range(count):
        size = data[offset]
        offset += 1
        name = data[offset:offset + size].decode('utf-8')
        offset += size
        order, = struct.unpack_from('<i', data, offset)
        offset += 4
        cells = width * height
        tiles = data[offset:offset + cells]
        transforms = data[offset + cells:offset + 2 * cells]
        offset += 2 * cells
        layers.append((name, order, tiles, transforms))
    if offset != len(data):
        raise AssertionError('unexpected trailing native map bytes')
    return width, height, layers


class TiledImportTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.project = Path(self.temporary.name)
        shutil.copytree(FIXTURE, self.project, dirs_exist_ok=True)
        write_atlas(self.project / 'assets' / 'atlas.png')
        self.source = 'maps/terrain.tmx'
        self.schema = self.project / 'authoring.schema.json'
        self.registry = self.project / 'registry.json'
        self.tmx = self.project / self.source
        self.tsx = self.project / 'assets' / 'terrain.tsx'
        self.scene = self.project / 'generated/maps/terrain.generated.scene'

    def import_map(self, **kwargs):
        blit_tiled.import_map(self.project, self.source, self.schema, self.registry, **kwargs)

    def outputs(self):
        generated = self.project / 'generated'
        return {path.relative_to(self.project).as_posix(): path.read_bytes()
                for path in generated.rglob('*') if path.is_file()} if generated.exists() else {}

    def native(self):
        map_path = self.scene.with_suffix('.map')
        association = json.loads(Path(str(map_path) + '.json').read_text(encoding='utf-8'))
        descriptor = json.loads((self.project / association['tileset']).read_text(encoding='utf-8'))
        return map_path, descriptor

    def edit_tileset(self, change):
        root = ET.parse(self.tsx).getroot()
        change(root)
        ET.ElementTree(root).write(self.tsx, encoding='utf-8', xml_declaration=True)

    def edit_map(self, change):
        root = ET.parse(self.tmx).getroot()
        change(root)
        ET.ElementTree(root).write(self.tmx, encoding='utf-8', xml_declaration=True)

    def test_all_wang_kinds_and_native_atlas_art_mapping(self):
        self.import_map()
        map_path, descriptor = self.native()
        self.assertEqual(decode_map(map_path.read_bytes()),
                         (8, 1, [('Ground', 2, bytes(range(1, 9)), bytes(8)),
                                 ('Detail', 1, bytes((0, 0, 0, 0, 5, 0, 0, 0)), bytes((0, 0, 0, 0, 3, 0, 0, 0)))]))
        self.assertEqual(descriptor['image'], 'assets/atlas.png')
        self.assertEqual(descriptor['tile_size'], 8)
        self.assertEqual(descriptor['transparent'], 'ff00ff')
        corner, edge, mixed = descriptor['terrains']
        self.assertEqual([item['kind'] for item in (corner, edge, mixed)], ['corner', 'edge', 'mixed'])
        self.assertEqual(corner, {'name': 'Ground corners', 'kind': 'corner', 'cell': 3,
                                 'colors': [{'name': 'Dirt', 'color': '#aa6633', 'cell': 1},
                                            {'name': 'Water', 'color': '#2244aa', 'cell': 8}],
                                 'tiles': [{'cell': 1, 'colors': [0, 1, 0, 1, 0, 1, 0, 1]},
                                           {'cell': 2, 'colors': [0, 2, 0, 2, 0, 2, 0, 2]},
                                           {'cell': 3, 'colors': [0, 1, 0, 2, 0, 2, 0, 1]}]})
        self.assertEqual(edge['colors'], [{'name': 'Road', 'color': '#777777', 'cell': 4},
                                          {'name': 'Grass', 'color': '#448844', 'cell': 0}])
        self.assertEqual(edge['tiles'], [{'cell': 4, 'colors': [1, 0, 1, 0, 1, 0, 1, 0]},
                                         {'cell': 5, 'colors': [1, 0, 2, 0, 1, 0, 2, 0]}])
        self.assertEqual(mixed['tiles'][-1], {'cell': 8, 'colors': [1, 2, 1, 2, 2, 1, 2, 1]})
        self.assertEqual([item['cell'] for item in mixed['colors']], [6, 7])
        # Sample actual original PNG pixels using the native ID and row-major grid.
        png = (self.project / descriptor['image']).read_bytes()
        offset, compressed = 8, bytearray()
        while offset < len(png):
            size, = struct.unpack_from('>I', png, offset)
            if png[offset + 4:offset + 8] == b'IDAT':
                compressed.extend(png[offset + 8:offset + 8 + size])
            offset += 12 + size
        pixels = zlib.decompress(compressed)
        for terrain in descriptor['terrains']:
            for tile in terrain['tiles']:
                local = tile['cell'] - 1
                x, y = (local % 4) * 8, (local // 4) * 8
                pixel = y * (1 + 32 * 3) + 1 + x * 3
                self.assertEqual(tuple(pixels[pixel:pixel + 3]), SWATCHES[local])
        self.assertEqual(list((self.project / 'generated').rglob('*.png')), [])

    def test_entities_defaults_overrides_references_and_authored_include(self):
        authored = (self.project / 'authored.scene').read_bytes()
        self.import_map()
        hero = 'tiled_' + hashlib.sha256(b'maps/terrain.tmx\x007').hexdigest()[:32]
        gate = 'tiled_' + hashlib.sha256(b'maps/terrain.tmx\x008').hexdigest()[:32]
        text = self.scene.read_text(encoding='utf-8')
        self.assertIn(f'entity {hero} : pilot name="Hero"\n  Transform2D x=12.5 y=24\n  Link target=@{gate}', text)
        self.assertIn('  Config enabled=false label="Gate" asset="assets/walk.sprite"', text)
        self.assertIn(f'entity {gate} name="Gate"\n  Transform2D x=80 y=40\n  Box width=16 height=8\n  Link target=@{hero}', text)
        self.assertEqual((self.project / 'authored.scene').read_bytes(), authored)
        self.edit_map(lambda root: [obj.set('type', obj.attrib.pop('class')) for obj in root.findall('.//object')])
        self.import_map()
        self.assertEqual(self.scene.read_text(encoding='utf-8'), text)

    def test_boolean_properties_and_animations_preserved(self):
        self.import_map()
        map_path, descriptor = self.native()
        self.assertEqual(descriptor['properties'], ['decorative', 'ladder', 'solid'])
        self.assertEqual(descriptor['tiles'], {'1': {'decorative': True, 'solid': True}, '2': {'ladder': True}})
        self.assertEqual(descriptor['animations'], [{'name': 'water_cycle', 'cell': 8,
                                                     'frames': [{'cell': 7, 'duration_ms': 90},
                                                                {'cell': 8, 'duration_ms': 110}]}])
        props = Path(str(map_path) + '.props').read_bytes()
        magic, schema, *values = struct.unpack('<4sQ256I', props)
        self.assertEqual(magic, b'BTP1')
        expected_schema = int.from_bytes(hashlib.sha256(b'[["solid",0],["ladder",1]]').digest()[:8], 'little')
        self.assertEqual(schema, expected_schema)
        self.assertEqual(values, [0, 1, 2] + [0] * 253)

    def test_prior_map_scene_and_property_bytes_unchanged_by_terrain_metadata(self):
        self.edit_tileset(lambda root: root.remove(root.find('wangsets')))
        self.import_map()
        before = self.outputs()
        self.tsx.write_bytes((FIXTURE / 'assets/terrain.tsx').read_bytes())
        self.import_map()
        for name, data in before.items():
            if name.endswith(('.map', '.props', '.scene')):
                self.assertEqual((self.project / name).read_bytes(), data)

    def test_deterministic_import_and_metadata_only_update(self):
        self.import_map()
        before = self.outputs()
        self.import_map()
        self.assertEqual(self.outputs(), before)
        map_path, descriptor = self.native()
        packed = map_path.read_bytes()
        self.edit_tileset(lambda root: root.find('.//wangcolor').set('color', '#123456'))
        self.import_map()
        self.assertEqual(map_path.read_bytes(), packed)
        self.assertEqual(self.native()[1]['terrains'][0]['colors'][0]['color'], '#123456')
        self.assertNotEqual(self.native()[1], descriptor)

    def test_legacy_hex_wang_ids_and_separate_color_tables(self):
        self.tsx.write_bytes((FIXTURE / 'assets/legacy.tsx').read_bytes())
        self.import_map()
        corner, edge, mixed = self.native()[1]['terrains']
        self.assertEqual([item['kind'] for item in (corner, edge, mixed)], ['corner', 'edge', 'mixed'])
        self.assertEqual(corner['tiles'], [{'cell': 1, 'colors': [0, 1, 0, 1, 0, 1, 0, 1]}])
        self.assertEqual(edge['tiles'], [{'cell': 2, 'colors': [1, 0, 1, 0, 1, 0, 1, 0]}])
        self.assertEqual(mixed['tiles'], [{'cell': 3, 'colors': [2, 1, 2, 1, 2, 1, 2, 1]}])
        self.assertEqual([color['name'] for color in mixed['colors']], ['Grass', 'Road'])

    def test_legacy_shared_edge_corner_colors_merge_without_reindexing_errors(self):
        self.tsx.write_bytes((FIXTURE / 'assets/legacy.tsx').read_bytes())
        def shared(root):
            edge = root.findall('.//wangset')[-1].find('wangedgecolor')
            edge.set('name', 'Grass')
            edge.set('color', '#448844')
            edge.set('tile', '2')
        self.edit_tileset(shared)
        self.import_map()
        mixed = self.native()[1]['terrains'][-1]
        self.assertEqual(len(mixed['colors']), 1)
        self.assertEqual(mixed['tiles'][0]['colors'], [1] * 8)

    def test_inline_tileset_import(self):
        tileset = ET.parse(self.tsx).getroot()
        tileset.find('image').set('source', '../assets/atlas.png')
        def inline(root):
            reference = root.find('tileset')
            tileset.set('firstgid', reference.get('firstgid'))
            root.remove(reference)
            root.insert(0, tileset)
        self.edit_map(inline)
        self.import_map()
        self.assertEqual(self.native()[1]['image'], 'assets/atlas.png')
        self.assertEqual(len(self.native()[1]['terrains']), 3)

    def test_csv_base64_zlib_and_all_transform_flags(self):
        gids = [17 | (flags << 29) for flags in range(8)]
        for compression in (None, 'zlib'):
            with self.subTest(compression=compression):
                def encode(root):
                    data = root.find('layer/data')
                    data.set('encoding', 'base64')
                    raw = struct.pack('<8I', *gids)
                    if compression:
                        data.set('compression', compression)
                        raw = zlib.compress(raw)
                    else:
                        data.attrib.pop('compression', None)
                    data.text = base64.b64encode(raw).decode('ascii')
                self.edit_map(encode)
                self.import_map()
                _, _, layers = decode_map(self.native()[0].read_bytes())
                self.assertEqual(layers[0][2], bytes([1] * 8))
                self.assertEqual(layers[0][3], bytes((0, 1, 2, 5, 4, 3, 6, 7)))

    def test_cli_and_depfile_track_tsx(self):
        depfile = self.project / 'import.d'
        error = io.StringIO()
        with contextlib.redirect_stderr(error):
            result = blit_tools.main(['import', self.source, '--project-dir', str(self.project),
                                      '--schema', str(self.schema), '--registry', str(self.registry),
                                      '--depfile', str(depfile)])
        self.assertEqual(result, 0, error.getvalue())
        self.assertTrue(self.scene.exists())
        self.assertIn('assets/terrain.tsx', depfile.read_text())
        self.assertEqual(blit_tiled.dependencies(self.project, self.source), {self.tmx.resolve(), self.tsx.resolve()})

    def test_malformed_wang_metadata_is_transactional(self):
        valid = self.tsx.read_bytes()
        cases = [
            ('unsupported.*Wang type', lambda r: r.find('.//wangset').set('type', 'hexagonal')),
            ('missing Wang type', lambda r: r.find('.//wangset').attrib.pop('type')),
            ('nonempty name', lambda r: r.find('.//wangset').set('name', '')),
            ('duplicate set name', lambda r: r.findall('.//wangset')[1].set('name', 'Ground corners')),
            ('duplicate color name', lambda r: r.findall('.//wangcolor')[1].set('name', 'Dirt')),
            ('color must be', lambda r: r.find('.//wangcolor').set('color', '#80663322')),
            ('representative tile.*outside', lambda r: r.find('.//wangcolor').set('tile', '8')),
            ('exactly eight', lambda r: r.find('.//wangtile').set('wangid', '0,1')),
            ('expected an integer', lambda r: r.find('.//wangtile').set('wangid', '0,one,0,1,0,1,0,1')),
            ('undefined color', lambda r: r.find('.//wangtile').set('wangid', '0,3,0,1,0,1,0,1')),
            ('must be zero', lambda r: r.find('.//wangtile').set('wangid', '1,1,0,1,0,1,0,1')),
            ('integer outside', lambda r: r.find('.//wangtile').set('wangid', '0,256,0,1,0,1,0,1')),
            ('Wang tile.*outside', lambda r: r.find('.//wangtile').set('tileid', '-1')),
            ('duplicate tile assignment', lambda r: r.findall('.//wangtile')[1].set('tileid', '0')),
            ('transformed legacy Wang tiles', lambda r: r.find('.//wangtile').set('hflip', '1')),
            ('automatic Wang hflip variants', lambda r: ET.SubElement(r, 'transformations', {'hflip': '1'})),
            ('duplicate wangsets', lambda r: ET.SubElement(r, 'wangsets')),
            ('duplicate transformations', lambda r: (ET.SubElement(r, 'transformations'), ET.SubElement(r, 'transformations'))),
            ('unsupported <bad>', lambda r: ET.SubElement(r.find('wangsets'), 'bad')),
        ]
        self.import_map()
        published = self.outputs()
        for message, change in cases:
            with self.subTest(message=message):
                self.tsx.write_bytes(valid)
                self.edit_tileset(change)
                with self.assertRaisesRegex(ValueError, message):
                    self.import_map()
                self.assertEqual(self.outputs(), published)
        shutil.rmtree(self.project / 'generated')
        with self.assertRaisesRegex(ValueError, 'unsupported <bad>'):
            self.import_map()
        self.assertFalse((self.project / 'generated').exists())

    def test_tile_id_254_is_native_255_and_255_is_not_addressable(self):
        def boundary(root):
            root.set('tilecount', '256')
            root.set('columns', '16')
            root.find('image').set('width', '128')
            root.find('image').set('height', '128')
            root.find('.//wangtile').set('tileid', '254')
            root.find('.//wangcolor').set('tile', '254')
        self.edit_tileset(boundary)
        write_atlas(self.project / 'assets/atlas.png', columns=16, count=256)
        self.import_map()
        corner = self.native()[1]['terrains'][0]
        self.assertEqual(corner['tiles'][0]['cell'], 255)
        self.assertEqual(corner['colors'][0]['cell'], 255)
        published = self.outputs()
        self.edit_tileset(lambda r: r.find('.//wangtile').set('tileid', '255'))
        with self.assertRaisesRegex(ValueError, 'exceeds the 8-bit runtime limit'):
            self.import_map()
        self.assertEqual(self.outputs(), published)

    def test_invalid_layers_entities_and_animation_do_not_publish(self):
        self.import_map()
        published = self.outputs()
        valid_map, valid_tileset = self.tmx.read_bytes(), self.tsx.read_bytes()
        cases = [
            ('tile GID 16 outside atlas', 'map', lambda r: setattr(r.find('layer/data'), 'text', '16,18,19,20,21,22,23,24')),
            ('expected 8 CSV', 'map', lambda r: setattr(r.find('layer/data'), 'text', '17,18')),
            ('hexagonal rotation', 'map', lambda r: setattr(r.find('layer/data'), 'text', '268435473,18,19,20,21,22,23,24')),
            ('transform on an empty tile', 'map', lambda r: setattr(r.find('layer/data'), 'text', '2147483648,18,19,20,21,22,23,24')),
            ('unknown object', 'map', lambda r: r.find('.//property[@name="target"]').set('value', '999')),
            ('frame duration', 'tileset', lambda r: r.find('.//frame').set('duration', '0')),
            ('animation frame.*outside', 'tileset', lambda r: r.find('.//frame').set('tileid', '8')),
            ('legacy terrain attributes', 'tileset', lambda r: r.find('tile').set('terrain', '0,0,0,0')),
        ]
        for message, kind, change in cases:
            with self.subTest(message=message):
                self.tmx.write_bytes(valid_map)
                self.tsx.write_bytes(valid_tileset)
                (self.edit_map if kind == 'map' else self.edit_tileset)(change)
                with self.assertRaisesRegex(ValueError, message):
                    self.import_map()
                self.assertEqual(self.outputs(), published)

    def test_malformed_base64_and_zlib_rejected_before_publication(self):
        self.import_map()
        published = self.outputs()
        packed = struct.pack('<8I', *range(17, 25))
        cases = [(None, 'not-base64!'),
                 (None, base64.b64encode(packed[:-1]).decode('ascii')),
                 ('zlib', base64.b64encode(zlib.compress(packed)[:-1]).decode('ascii')),
                 ('zlib', base64.b64encode(zlib.compress(packed) + b'trailing').decode('ascii')),
                 ('zlib', base64.b64encode(zlib.compress(packed + b'extra')).decode('ascii'))]
        for compression, text in cases:
            with self.subTest(compression=compression, text=text):
                def malformed(root):
                    data = root.find('layer/data')
                    data.set('encoding', 'base64')
                    data.attrib.pop('compression', None)
                    if compression:
                        data.set('compression', compression)
                    data.text = text
                self.edit_map(malformed)
                with self.assertRaises(ValueError):
                    self.import_map()
                self.assertEqual(self.outputs(), published)

    def test_disabled_wang_transformations_are_accepted(self):
        self.edit_tileset(lambda r: ET.SubElement(r, 'transformations',
                                                 {'hflip': '0', 'vflip': 'false', 'rotate': '0', 'preferuntransformed': '1'}))
        self.import_map()
        self.assertEqual(len(self.native()[1]['terrains']), 3)

    def test_corrupt_content_addressed_props_rejected_before_new_map(self):
        self.import_map()
        native_map, _ = self.native()
        changed = bytearray(native_map.read_bytes())
        changed[12 + 1 + len('Ground') + 4 + 7] = 7
        props = Path(str(native_map) + '.props').read_bytes()
        digest = hashlib.sha256(changed + props).hexdigest()[:32]
        pending = self.project / f'generated/maps/terrain-{digest}.map'
        Path(str(pending) + '.props').write_bytes(b'corrupt')
        before = self.outputs()
        self.edit_map(lambda r: setattr(r.find('layer/data'), 'text', '17,18,19,20,21,22,23,23'))
        with self.assertRaisesRegex(ValueError, 'content-addressed asset has unexpected contents'):
            self.import_map()
        self.assertFalse(pending.exists())
        self.assertEqual(self.outputs(), before)


if __name__ == '__main__':
    unittest.main()
