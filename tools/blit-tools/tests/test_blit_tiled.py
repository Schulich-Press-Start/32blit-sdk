"""Consumer-visible native asset import coverage using original generated art."""

import base64
import contextlib
import copy
import gzip
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import blit_tiled
import blit_tiled_reader
import blit_tools
import blit_tiled_bake
import zstandard
from PIL import Image

FIXTURE = Path(__file__).parent / 'fixtures' / 'tiled12'
spec = importlib.util.spec_from_file_location('fixture_art', FIXTURE / 'make_art.py')
art = importlib.util.module_from_spec(spec)
spec.loader.exec_module(art)


def decode_map(raw):
    """Independent consumer decoder of the documented SDK wire contract."""
    offset = 0
    def take(fmt):
        nonlocal offset
        value = struct.unpack_from('<' + fmt, raw, offset)
        offset += struct.calcsize('<' + fmt)
        return value[0] if len(value) == 1 else value
    def text():
        nonlocal offset
        count = take('I')
        value = raw[offset:offset + count].decode('utf-8')
        offset += count
        return value
    def cells(count):
        refs = [take('I') for _ in range(count)]
        transforms = [take('B') for _ in range(count)]
        return refs, transforms
    magic, version, order = take('4sHH')
    if magic != b'BTMP' or version != 3 or order > 3:
        raise AssertionError('not SDK BTMPv3')
    result = {'render_order': order, 'bounds': take('4i'), 'cell_size': take('II')}
    result['projection'], result['axis'], result['index'], result['infinite'] = take('4B')
    result['hex_side'], result['origin'], result['skew'] = take('I'), take('ii'), take('ff')
    result['metadata'] = json.loads(text())
    result['tilesets'] = []
    for _ in range(take('I')):
        first, count = take('II')
        result['tilesets'].append({'first_ref': first, 'tile_count': count, 'source': text(), 'metadata': json.loads(text())})
    result['layers'] = []
    for _ in range(take('I')):
        layer = {'key': text(), 'name': text()}
        layer['order'], layer['parent'] = take('ii')
        layer['kind'], layer['visible'], layer['locked'], reserved = take('4B')
        if reserved:
            raise AssertionError('reserved layer byte')
        layer['opacity'] = take('f')
        layer['offset'], layer['parallax'], layer['tint'] = take('ff'), take('ff'), take('I')
        layer['blend'], layer['metadata'] = text(), json.loads(text())
        layer['refs'], layer['transforms'] = cells(take('I'))
        layer['chunks'] = []
        for _ in range(take('I')):
            bounds = take('4i')
            refs, transforms = cells(bounds[2] * bounds[3])
            layer['chunks'].append({'bounds': bounds, 'refs': refs, 'transforms': transforms})
        result['layers'].append(layer)
    if offset != len(raw):
        raise AssertionError('trailing SDK bytes')
    return result


class TiledImportTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.project = Path(self.temporary.name) / 'project'
        art.prepare(self.project)

    def document(self, name):
        return json.loads((self.project / name).read_text(encoding='utf-8'))

    def save(self, name, value):
        (self.project / name).write_text(json.dumps(value), encoding='utf-8')

    def imported(self, source='isometric.tmj', **kwargs):
        result = blit_tiled.import_map(self.project, source, **kwargs)
        native = decode_map((self.project / result['map']).read_bytes())
        descriptors = [self.document(t['source']) for t in native['tilesets']]
        return result, native, descriptors

    def outputs(self):
        return {p.relative_to(self.project).as_posix(): p.read_bytes()
                for p in (self.project / 'generated').rglob('*') if p.is_file()} if (self.project / 'generated').exists() else {}

    def simple(self, **changes):
        value = self.document('oblique.tmj')
        value.update(orientation='orthogonal', layers=[value['layers'][0]])
        value.update(changes)
        self.save('test.tmj', value)
        return value

    def test_multiple_atlas_and_sparse_image_collection_native_art(self):
        result, native, descriptors = self.imported()
        atlas, collection = descriptors
        ground = native['layers'][2]
        self.assertEqual(ground['refs'], [1, 2, 3, 4])
        self.assertEqual([(t['first_ref'], t['tile_count']) for t in native['tilesets']], [(1, 2), (3, 2)])
        self.assertEqual(native['cell_size'], (20, 10))
        self.assertEqual(atlas['tile_art']['2']['source'], [12, 1, 10, 7])
        self.assertEqual([a + b for a, b in zip(atlas['tile_offset'], atlas['tile_art']['1'].get('offset', [0, 0]))], [-3, 2])
        self.assertEqual(collection['tile_art']['2']['source'], [1, 2, 7, 8])
        self.assertEqual((collection['render_size'], collection['fill_mode']), ('grid', 'preserve-aspect-fit'))
        with Image.open(self.project / atlas['pages'][0]['image']) as image:
            self.assertEqual(image.getpixel((12, 1)), ((12 * 37 + 11) & 255, (12 * 13 + 31) & 255, (12 * 7 + 19) & 255, 255))
        self.assertEqual(result['map'], 'generated/isometric.generated.map')

    def test_group_order_offsets_tint_blends_and_image_repeat(self):
        _, native, _ = self.imported()
        background, group, ground, objects = native['layers']
        self.assertEqual([l['parent'] for l in native['layers']], [-1, -1, 1, 1])
        self.assertEqual([l['order'] for l in native['layers']], [4, 3, 2, 1])
        self.assertEqual((group['opacity'], group['tint'], group['offset']), (0.5, 0xffffff80, (3.0, 0.0)))
        self.assertEqual(ground['blend'], 'multiply')
        self.assertEqual(background['parallax'], (0.5, 1.0))
        self.assertTrue(background['metadata']['repeat_x'])
        self.assertTrue((self.project / background['metadata']['image']).is_file())
        self.assertEqual(objects['metadata']['draw_order'], 'index')
        self.assertEqual(native['metadata']['parallax_origin_x'], 3)

    def test_templates_typed_class_list_properties_and_tile_objects(self):
        _, native, _ = self.imported()
        point, tile = native['layers'][3]['metadata']['objects']
        self.assertEqual((point['shape'], point['x'], point['y']), ('point', 20.0, 20.0))
        self.assertEqual({p['name']: p['value'] for p in point['properties']}, {'health': 5, 'label': 'override'})
        self.assertEqual((tile['shape'], tile['tile_ref'], tile['alignment']), ('tile', 4, 'center'))
        self.assertAlmostEqual(tile['opacity'], 0.6)
        props = native['metadata']['properties']
        self.assertEqual(props[1]['propertytype'], 'Theme')
        self.assertEqual(props[2]['value'][1], {'type': 'int', 'value': 7})
        self.assertIn('marker.tj', native['metadata']['source_documents'])

    def test_negative_infinite_chunks_do_not_flatten_empty_extents(self):
        _, native, descriptors = self.imported('sparse.tmx')
        self.assertEqual((native['projection'], native['axis'], native['index'], native['hex_side']), (3, 0, 0, 4))
        self.assertEqual(native['bounds'], (-100000, -3, 200001, 8))
        layer = native['layers'][0]
        self.assertEqual(layer['refs'], [])
        self.assertEqual(layer['chunks'][0], {'bounds': (-100000, -3, 2, 1), 'refs': [1, 2], 'transforms': [0, 8]})
        self.assertEqual(layer['chunks'][1]['transforms'], [1])
        self.assertLess((self.project / 'generated/sparse.generated.map').stat().st_size, 20000)
        self.assertEqual(len(descriptors[0]['terrains']), 2)
        self.assertEqual(descriptors[0]['terrains'][1]['tiles'][0]['colors'], [0, 1, 0, 1, 0, 1, 0, 1])
        tile_props = descriptors[0]['tile_art']['1']['metadata']['properties']
        self.assertEqual(tile_props[0]['value'], {'enabled': True})
        self.assertEqual(tile_props[1]['value'], ['a', 2])

    def test_all_standard_projections_and_stagger_parameters(self):
        for orientation in blit_tiled_reader.ORIENTATIONS:
            with self.subTest(orientation=orientation):
                self.simple(orientation=orientation, staggeraxis='y', staggerindex='odd', hexsidelength=3)
                _, native, _ = self.imported('test.tmj')
                self.assertEqual(native['projection'], blit_tiled_reader.ORIENTATIONS.index(orientation))
                self.assertEqual(native['origin'], (5, 0) if orientation == 'isometric' else (0, 0))
                self.assertEqual(native['skew'], (4.0, -2.0))
                self.assertEqual((native['axis'], native['index']), (1, 1))

    def test_all_blend_modes_and_duplicate_display_names_keep_unique_keys(self):
        value = self.simple()
        base = value['layers'][0]
        value['layers'] = [{**base, 'id': i + 1, 'name': 'same', 'mode': blend} for i, blend in enumerate(blit_tiled_reader.BLENDS)]
        self.save('test.tmj', value)
        _, native, _ = self.imported('test.tmj')
        self.assertEqual([l['blend'] for l in native['layers']], list(blit_tiled_reader.BLENDS))
        self.assertEqual(len({l['key'] for l in native['layers']}), len(value['layers']))

    def test_xml_csv_base64_zlib_gzip_zstd_all_orthogonal_transforms(self):
        gids = [1 | (flags << 29) for flags in range(8)]
        expected = list(range(8))
        for encoding, compression in ((None, None), ('csv', None), ('base64', None), ('base64', 'zlib'), ('base64', 'gzip'), ('base64', 'zstd')):
            with self.subTest(encoding=encoding, compression=compression):
                root = ET.Element('map', orientation='orthogonal', width='8', height='1', tilewidth='10', tileheight='7')
                ET.SubElement(root, 'tileset', firstgid='1', source='legacy.tsx')
                layer = ET.SubElement(root, 'layer', name='Transforms', width='8', height='1')
                data = ET.SubElement(layer, 'data')
                if encoding is None:
                    for gid in gids:
                        ET.SubElement(data, 'tile', gid=str(gid))
                elif encoding == 'csv':
                    data.set('encoding', 'csv')
                    data.text = ','.join(map(str, gids))
                else:
                    data.set('encoding', 'base64')
                    raw = struct.pack('<8I', *gids)
                    if compression:
                        data.set('compression', compression)
                        raw = {'zlib': zlib.compress, 'gzip': gzip.compress, 'zstd': zstandard.ZstdCompressor().compress}[compression](raw)
                    data.text = base64.b64encode(raw).decode('ascii')
                ET.ElementTree(root).write(self.project / 'encoded.tmx', encoding='utf-8')
                _, native, _ = self.imported('encoded.tmx')
                self.assertEqual(native['layers'][0]['refs'], [1] * 8)
                self.assertEqual(native['layers'][0]['transforms'], expected)

    def test_all_hex_rotations_and_nonhex_unused_bit_clear(self):
        value = self.simple(width=16, orientation='hexagonal', staggeraxis='x', staggerindex='even', hexsidelength=3)
        value['layers'][0].update(width=16, data=[1 | (flags << 28) for flags in range(16)])
        self.save('test.tmj', value)
        _, native, _ = self.imported('test.tmj')
        self.assertEqual(native['layers'][0]['transforms'], [((flags >> 1) | (8 if flags & 1 else 0)) for flags in range(16)])
        value['orientation'] = 'orthogonal'
        self.save('test.tmj', value)
        _, native, _ = self.imported('test.tmj')
        self.assertEqual(native['layers'][0]['transforms'][0:2], [0, 0])

    def test_more_than_255_tiles_and_sparse_flag_codec(self):
        art.png(self.project / 'wide.png', 300, 1)
        value = self.simple(width=2)
        value['tilesets'] = [{'firstgid': 1, 'tilewidth': 1, 'tileheight': 1, 'tilecount': 300, 'columns': 300,
                              'image': 'wide.png', 'tiles': [{'id': 299, 'properties': [{'name': 'solid', 'type': 'bool', 'value': True}]}]}]
        value['layers'][0]['data'] = [255, 300]
        self.save('test.tmj', value)
        schema, registry = self.project / 'schema.json', self.project / 'registry.json'
        schema.write_text(json.dumps({'version': 1, 'classes': {}, 'tile_flags': {'solid': 4}}))
        registry.write_text(json.dumps({'version': 1, 'components': {}}))
        result, native, descriptors = self.imported('test.tmj', schema=schema, registry=registry)
        self.assertEqual(native['layers'][0]['refs'], [255, 300])
        self.assertEqual(descriptors[0]['tiles'], {'300': {'solid': True}})
        raw = (self.project / (result['map'] + '.props')).read_bytes()
        self.assertEqual(struct.unpack_from('<4sQIII', raw)[0::2], (b'BTP2', 1, 16))
        self.assertEqual(struct.unpack_from('<II', raw, 16), (300, 16))

    def test_tile_template_can_introduce_tileset_and_remap_gid(self):
        value = self.simple(tilesets=[], layers=[{'type': 'objectgroup', 'objects': [{'id': 1, 'template': 'tile.tj', 'x': 20, 'y': 30}]}])
        self.save('tile.tj', {'type': 'template', 'tileset': {'firstgid': 3, 'source': 'collection.tsj'}, 'object': {'gid': 12}})
        _, native, _ = self.imported('test.tmj')
        tile = native['layers'][0]['metadata']['objects'][0]
        self.assertEqual((tile['tile_ref'], tile['width'], tile['height'], tile['alignment']), (2, 7.0, 8.0, 'center'))

    def test_embedded_raster_image_and_transparent_color(self):
        raw = (self.project / 'small.png').read_bytes()
        (self.project / 'embedded.tmx').write_text('<map orientation="orthogonal" width="1" height="1" tilewidth="5" tileheight="7"><tileset firstgid="1" tilewidth="5" tileheight="7" tilecount="1" columns="1"><image format="png" trans="000000"><data encoding="base64">' + base64.b64encode(raw).decode('ascii') + '</data></image></tileset><layer width="1" height="1"><data><tile gid="1"/></data></layer></map>')
        _, native, descriptors = self.imported('embedded.tmx')
        with Image.open(self.project / descriptors[0]['pages'][0]['image']) as image:
            self.assertEqual(image.getpixel((0, 0)), (0, 0, 0, 0))
            self.assertEqual(image.getpixel((1, 0))[3], 255)
        self.assertEqual(native['layers'][0]['refs'], [1])

    def test_unknown_metadata_capsule_and_exact_source_preserved(self):
        _, native, _ = self.imported('oblique.tmj')
        source = native['metadata']['source_documents']['oblique.tmj']['document']
        self.assertEqual(source['pluginData'], {'retained': True})
        capsule = native['layers'][1]['metadata']['objects'][0]
        self.assertEqual((capsule['shape'], capsule['width'], capsule['height']), ('capsule', 8.0, 12.0))
        self.assertAlmostEqual(capsule['opacity'], 0.4)

    def test_text_baking_requires_font_acknowledgement(self):
        self.simple(layers=[{'type': 'objectgroup', 'objects': [{'id': 1, 'x': 1, 'y': 2, 'width': 80, 'height': 24,
                                                              'text': {'text': 'Original', 'fontfamily': 'Exact Font'}}]}])
        with self.assertRaisesRegex(ValueError, 'acknowledge-local-fonts'):
            self.imported('test.tmj')
        self.assertEqual(self.outputs(), {})

    @unittest.skipUnless(blit_tiled_bake.discover_rasterizer(), 'requires real Tiled tmxrasterizer')
    def test_real_text_svg_bakes_preserve_pixels_bounds_and_apply_rotation_once(self):
        result, native, descriptors = self.imported('baked.tmj', acknowledge_fonts=True)
        tile_page = self.project / descriptors[0]['pages'][0]['image']
        with Image.open(tile_page) as image:
            self.assertEqual(image.size, (12, 8))
            self.assertEqual(image.getpixel((0, 0))[3], 0)
            self.assertEqual(image.getpixel((2, 2)), (255, 0, 0, 255))
            self.assertEqual(image.getpixel((7, 3)), (0, 0, 255, 255))
        obj = native['layers'][1]['metadata']['objects'][0]
        self.assertEqual((obj['shape'], obj['x'], obj['y'], obj['width'], obj['height'], obj['rotation'], obj['opacity']),
                         ('image', 20.0, 30.0, 80, 24, 37.0, 0.5))
        with Image.open(self.project / obj['image']) as image:
            self.assertEqual(image.size, (80, 24))
            self.assertIsNotNone(image.getchannel('A').getbbox())
            self.assertEqual(image.getchannel('A').getextrema()[1], 255)
        value = self.document('baked.tmj')
        value['layers'][1]['objects'][0].update(rotation=0, opacity=1)
        self.save('baked.tmj', value)
        _, second, _ = self.imported('baked.tmj', acknowledge_fonts=True)
        self.assertEqual(second['layers'][1]['metadata']['objects'][0]['image'], obj['image'])
        self.assertEqual({item['kind'] for item in result['baked_assets']}, {'text', 'svg'})
        self.assertIn('host-font-resolution', [item['code'] for item in result['diagnostics']])
        self.assertTrue(all((self.project / item['image']).is_file() for item in result['baked_assets']))

    def test_bake_dependency_failure_and_unsafe_svg_do_not_publish(self):
        with self.assertRaisesRegex(ValueError, 'rasterizer not found'):
            self.imported('baked.tmj', rasterizer=self.project / 'missing.exe', acknowledge_fonts=True)
        self.assertEqual(self.outputs(), {})
        (self.project / 'original.svg').write_text('<svg xmlns="http://www.w3.org/2000/svg" width="12" height="8"><image href="https://invalid/image.png"/></svg>')
        with self.assertRaisesRegex(ValueError, 'unsafe external reference'):
            self.imported('baked.tmj', acknowledge_fonts=True)
        self.assertEqual(self.outputs(), {})

    def test_dependencies_and_cli_result_track_resolved_assets(self):
        result_path = Path(self.temporary.name) / 'result.json'
        depfile = Path(self.temporary.name) / 'import.d'
        with contextlib.redirect_stderr(io.StringIO()):
            status = blit_tools.main(['import', 'isometric.tmj', '--project-dir', str(self.project), '--result-json', str(result_path), '--depfile', str(depfile)])
        self.assertEqual(status, 0)
        result = json.loads(result_path.read_text())
        expected = {'isometric.tmj', 'atlas.tsj', 'collection.tsj', 'marker.tj', 'atlas.png', 'small.png', 'large.png'}
        self.assertEqual(set(result['dependencies']), expected)
        self.assertEqual({p.relative_to(self.project).as_posix() for p in blit_tiled.dependencies(self.project, 'isometric.tmj')}, expected)
        for path in expected:
            self.assertIn(path, depfile.read_text())
        self.assertEqual(decode_map((self.project / result['map']).read_bytes())['layers'][2]['refs'], [1, 2, 3, 4])

    def test_modified_generated_assets_and_unowned_scene_are_not_overwritten(self):
        result, _, _ = self.imported()
        path = self.project / result['scene']
        path.write_text('authored edits')
        before = self.outputs()
        with self.assertRaisesRegex(ValueError, 'authored/unowned or modified'):
            self.imported()
        self.assertEqual(self.outputs(), before)
        shutil.rmtree(self.project / 'generated')
        path.parent.mkdir(parents=True)
        path.write_text('authored scene')
        with self.assertRaisesRegex(ValueError, 'authored/unowned or modified'):
            self.imported()
        self.assertEqual(path.read_text(), 'authored scene')

    def test_failed_publication_rolls_back_old_generation(self):
        self.imported()
        before = self.outputs()
        value = self.document('isometric.tmj')
        value['layers'][1]['layers'][0]['data'][0] = 2
        self.save('isometric.tmj', value)
        replace = blit_tiled.os.replace
        failed = False
        def fail_scene(source, target):
            nonlocal failed
            if str(target).endswith('.scene') and not failed:
                failed = True
                raise OSError('simulated disk failure')
            return replace(source, target)
        with patch.object(blit_tiled.os, 'replace', side_effect=fail_scene):
            with self.assertRaisesRegex(OSError, 'disk failure'):
                self.imported()
        self.assertEqual(self.outputs(), before)

    def test_deterministic_reimport_preserves_authored_files(self):
        authored = self.project / 'authored.scene'
        authored.write_text('scene 1 Authored\n')
        self.imported()
        before = self.outputs()
        self.imported()
        self.assertEqual(self.outputs(), before)
        self.assertEqual(authored.read_text(), 'scene 1 Authored\n')

    def test_schema_mapping_remains_explicit_and_unmapped_objects_stay_metadata(self):
        value = self.simple(layers=[{'type': 'objectgroup', 'objects': [{'id': 7, 'type': 'Spawn', 'name': 'Hero', 'point': True, 'x': 12.5, 'y': 24,
                                                                      'properties': [{'name': 'target', 'type': 'object', 'value': 8}]},
                                                                     {'id': 8, 'type': 'Other', 'point': True, 'x': 2, 'y': 3}]}])
        schema, registry = self.project / 'schema.json', self.project / 'registry.json'
        schema.write_text(json.dumps({'version': 1, 'classes': {'Spawn': {'shape': 'point', 'fields': {'Position.x': '$x', 'Position.y': '$y'}}}}))
        registry.write_text(json.dumps({'version': 1, 'components': {'Position': {'x': 'float', 'y': 'float'}}}))
        result, native, _ = self.imported('test.tmj', schema=schema, registry=registry)
        scene = (self.project / result['scene']).read_text()
        key = 'tiled_' + hashlib.sha256(b'test.tmj\x007').hexdigest()[:32]
        self.assertIn(f'entity {key} name="Hero"\n  Position x=12.5 y=24', scene)
        self.assertEqual(scene.count('\nentity '), 1)
        self.assertEqual(len(native['layers'][0]['metadata']['objects']), 2)

    def test_malformed_compression_never_changes_published_assets(self):
        self.simple()
        self.imported('test.tmj')
        before = self.outputs()
        raw = struct.pack('<2I', 1, 2)
        for compression, data in ((None, b'not base64!'), ('zlib', zlib.compress(raw)[:-1]), ('zlib', zlib.compress(raw) + b'extra'),
                                  ('gzip', gzip.compress(raw + b'overflow')), ('zstd', zstandard.ZstdCompressor().compress(raw) + b'extra')):
            value = self.document('test.tmj')
            value['layers'][0].update(encoding='base64', compression=compression, data=data.decode('ascii') if compression is None else base64.b64encode(data).decode('ascii'))
            self.save('test.tmj', value)
            with self.subTest(compression=compression):
                with self.assertRaises(ValueError):
                    self.imported('test.tmj')
                self.assertEqual(self.outputs(), before)

    def test_unsafe_refs_dtd_cycles_and_resource_caps_fail_before_publication(self):
        cases = []
        value = self.simple()
        bad = copy.deepcopy(value)
        bad['tilesets'][0]['image'] = '../outside.png'
        cases.append(('path escapes', bad))
        bad = copy.deepcopy(value)
        bad['layers'][0]['data'] = [999, 1]
        cases.append(('undefined tile', bad))
        bad = copy.deepcopy(value)
        bad['layers'][0]['data'] = [2147483648, 1]
        cases.append(('empty tile', bad))
        for message, bad in cases:
            self.save('test.tmj', bad)
            with self.subTest(message=message):
                with self.assertRaisesRegex(ValueError, message):
                    self.imported('test.tmj')
                self.assertEqual(self.outputs(), {})
        (self.project / 'unsafe.tmx').write_bytes('<?xml version="1.0" encoding="UTF-16"?><!DOCTYPE map [<!ENTITY x "boom">]><map>&x;</map>'.encode('utf-16'))
        with self.assertRaisesRegex(ValueError, 'DTD/entities'):
            self.imported('unsafe.tmx')
        self.save('cycle.tj', {'type': 'template', 'object': {'template': 'cycle.tj'}})
        self.simple(layers=[{'type': 'objectgroup', 'objects': [{'id': 1, 'template': 'cycle.tj'}]}])
        with self.assertRaisesRegex(ValueError, 'cyclic'):
            self.imported('test.tmj')
        self.simple()
        with patch.dict(blit_tiled_reader.LIMITS, {'cells': 1}):
            with self.assertRaisesRegex(ValueError, 'resource cap'):
                self.imported('test.tmj')
        self.assertEqual(self.outputs(), {})

    def test_overlapping_chunks_and_invalid_animation_are_transactional(self):
        self.imported('sparse.tmx')
        before = self.outputs()
        path = self.project / 'sparse.tmx'
        root = ET.parse(path).getroot()
        root.find('layer/data/chunk').set('x', '100000')
        root.find('layer/data/chunk').set('y', '4')
        ET.ElementTree(root).write(path)
        with self.assertRaisesRegex(ValueError, 'overlapping'):
            self.imported('sparse.tmx')
        self.assertEqual(self.outputs(), before)
        value = self.document('atlas.tsj')
        value['tiles'][1]['animation'][0]['duration'] = 0
        self.save('atlas.tsj', value)
        with self.assertRaisesRegex(ValueError, 'animation duration'):
            self.imported()
        self.assertEqual(self.outputs(), before)

    def test_invalid_json_and_nonfinite_attributes_are_rejected(self):
        (self.project / 'test.tmj').write_text('{"type":"map","type":"map"}')
        with self.assertRaisesRegex(ValueError, 'duplicate JSON key'):
            self.imported('test.tmj')
        value = self.simple()
        value['layers'][0]['offsetx'] = float('nan')
        self.save('test.tmj', value)
        with self.assertRaisesRegex(ValueError, 'non-finite'):
            self.imported('test.tmj')

    def test_long_animations_subrects_and_inherited_tile_properties(self):
        atlas = self.document('atlas.tsj')
        atlas['tiles'][0].update(x=2, y=1, width=4, height=3, type='ArtClass')
        atlas['tiles'][1]['animation'][0]['duration'] = 123456
        self.save('atlas.tsj', atlas)
        value = self.document('isometric.tmj')
        value['layers'][1]['layers'][1]['objects'][1]['gid'] = 1
        self.save('isometric.tmj', value)
        _, native, descriptors = self.imported()
        self.assertEqual(descriptors[0]['tile_art']['1']['source'], [2, 1, 4, 3])
        self.assertEqual(descriptors[0]['animations'][0]['frames'][0]['duration_ms'], 123456)
        obj = native['layers'][3]['metadata']['objects'][1]
        self.assertEqual((obj['type'], obj['width'], obj['height']), ('ArtClass', 4.0, 3.0))
        self.assertEqual(obj['properties'], [{'name': 'solid', 'type': 'bool', 'value': True}])

    def test_nested_class_template_overrides_and_metadata_image_keys(self):
        self.save('class.tj', {'type': 'template', 'object': {'point': True, 'properties': [
            {'name': 'config', 'type': 'class', 'propertytype': 'Config', 'value': {'nested': {'a': 1, 'b': 2}, 'image': '../../inert-data'}}]}})
        self.simple(layers=[{'type': 'objectgroup', 'objects': [{'id': 1, 'template': 'class.tj', 'properties': [
            {'name': 'config', 'type': 'class', 'propertytype': 'Config', 'value': {'nested': {'b': 9}}}]}]}])
        _, native, _ = self.imported('test.tmj')
        config = native['layers'][0]['metadata']['objects'][0]['properties'][0]['value']
        self.assertEqual(config, {'nested': {'a': 1, 'b': 9}, 'image': '../../inert-data'})
        self.assertIn(self.project / 'class.tj', blit_tiled.dependencies(self.project, 'test.tmj'))

    def test_source_change_during_import_does_not_publish_stale_generation(self):
        compile_map = blit_tiled.Compiler.compile
        def changed(compiler, schema_hash):
            result = compile_map(compiler, schema_hash)
            with compiler.owner.open('a') as stream:
                stream.write(' ')
            return result
        with patch.object(blit_tiled.Compiler, 'compile', changed):
            with self.assertRaisesRegex(ValueError, 'source changed while importing'):
                self.imported()
        self.assertEqual(self.outputs(), {})

    def test_renderer_process_failure_does_not_publish(self):
        executable = blit_tiled_bake.discover_rasterizer()
        if executable is None:
            self.skipTest('requires installed optional renderer for failure injection')
        self.imported()
        before = self.outputs()
        with patch.object(blit_tiled_bake.Baker, 'run', side_effect=ValueError('simulated rasterizer process failure')):
            with self.assertRaisesRegex(ValueError, 'rasterizer process failure'):
                self.imported('baked.tmj', rasterizer=executable, acknowledge_fonts=True)
        self.assertEqual(self.outputs(), before)

    @unittest.skipUnless(blit_tiled_bake.discover_rasterizer(), 'requires real Tiled tmxrasterizer')
    def test_real_embedded_svg_and_legitimate_transparent_svg(self):
        raw = (self.project / 'original.svg').read_bytes()
        (self.project / 'embedded.tmx').write_text('<map orientation="orthogonal" width="1" height="1" tilewidth="12" tileheight="8"><tileset firstgid="1" tilewidth="12" tileheight="8" tilecount="1" columns="1"><image format="svg"><data encoding="base64">' + base64.b64encode(raw).decode('ascii') + '</data></image></tileset><layer width="1" height="1"><data><tile gid="1"/></data></layer></map>')
        _, _, descriptors = self.imported('embedded.tmx')
        with Image.open(self.project / descriptors[0]['pages'][0]['image']) as image:
            self.assertEqual((image.size, image.getpixel((7, 3))), ((12, 8), (0, 0, 255, 255)))
        (self.project / 'original.svg').write_text('<svg xmlns="http://www.w3.org/2000/svg" width="12" height="8"/>')
        result, _, descriptors = self.imported('baked.tmj', acknowledge_fonts=True)
        self.assertIn('transparent-raster-output', [item['code'] for item in result['diagnostics']])
        with Image.open(self.project / descriptors[0]['pages'][0]['image']) as image:
            self.assertEqual(image.getchannel('A').getextrema(), (0, 0))

    def test_all_orthogonal_render_orders_use_native_header(self):
        for expected, name in enumerate(('right-down', 'right-up', 'left-down', 'left-up')):
            with self.subTest(order=name):
                self.simple(renderorder=name)
                _, native, _ = self.imported('test.tmj')
                self.assertEqual(native['render_order'], expected)
                self.assertEqual(native['layers'][0]['refs'], [1, 2])

    @unittest.skipUnless(blit_tiled_bake.discover_rasterizer(), 'requires real Tiled tmxrasterizer')
    def test_real_empty_whitespace_and_alpha_zero_text(self):
        objects = [{'id': 1, 'width': 0, 'height': 0, 'text': {'text': ''}},
                   {'id': 2, 'width': 20, 'height': 8, 'text': {'text': '   \t'}},
                   {'id': 3, 'width': 80, 'height': 24, 'text': {'text': 'Transparent', 'color': '#00000000'}}]
        self.simple(tilesets=[], layers=[{'type': 'objectgroup', 'objects': objects}])
        result, native, _ = self.imported('test.tmj', acknowledge_fonts=True)
        prepared = native['layers'][0]['metadata']['objects']
        for original, obj in zip(objects, prepared):
            self.assertEqual(obj['source_object']['text'], original['text'])
            with Image.open(self.project / obj['image']) as image:
                self.assertEqual(image.getchannel('A').getextrema(), (0, 0))
                self.assertEqual(image.size, (max(1, original['width']), max(1, original['height'])))
        self.assertEqual(sum(item['code'] == 'transparent-raster-output' for item in result['diagnostics']), 1)

    def test_missing_stale_or_corrupt_renderer_output_never_publishes(self):
        from types import SimpleNamespace
        self.imported()
        before = self.outputs()
        art.png(self.project / 'stale.png', 1, 1)
        for mode in ('missing', 'corrupt'):
            def failed_output(baker, args):
                if args == ['--help']:
                    return SimpleNamespace(stdout='--hide-object-layers --no-smoothing', stderr='')
                if args == ['--version']:
                    return SimpleNamespace(stdout='TmxRasterizer 1.0', stderr='')
                if mode == 'corrupt':
                    Path(args[-1]).write_bytes(b'\x89PNG\r\n\x1a\ncorrupt')
                return SimpleNamespace(stdout='', stderr='')
            with self.subTest(mode=mode), patch.object(blit_tiled_bake, 'discover_rasterizer', return_value=Path(sys.executable)), patch.object(blit_tiled_bake.Baker, 'run', failed_output):
                with self.assertRaisesRegex(ValueError, 'bounded PNG|corrupt PNG'):
                    self.imported('baked.tmj', acknowledge_fonts=True)
            self.assertEqual(self.outputs(), before)

    def test_empty_and_unused_metadata_only_tilesets_have_no_fake_pages(self):
        sets = [{'firstgid': 1, 'name': 'Empty', 'tilecount': 0, 'columns': 0, 'tilewidth': 0, 'tileheight': 0,
                 'properties': [{'name': 'note', 'type': 'string', 'value': 'retained'}]},
                {'firstgid': 2, 'name': 'Metadata only', 'tilecount': 1, 'columns': 0, 'tilewidth': 0, 'tileheight': 0,
                 'tiles': [{'id': 0, 'properties': [{'name': 'solid', 'type': 'bool', 'value': True}]}]}]
        self.simple(tilesets=sets, layers=[])
        _, native, descriptors = self.imported('test.tmj')
        self.assertEqual([(t['first_ref'], t['tile_count']) for t in native['tilesets']], [(0, 0), (1, 1)])
        for descriptor in descriptors:
            self.assertEqual((descriptor['pages'], descriptor['tile_art'], descriptor['tile_width'], descriptor['tile_height']), ([], {}, 0, 0))
            self.assertNotIn('image', descriptor)
        self.assertEqual(descriptors[1]['tiles'], {'1': {'solid': True}})
        self.assertIn('1', descriptors[1]['tile_metadata'])
        self.assertEqual(descriptors[0]['metadata']['properties'][0]['value'], 'retained')
        self.assertEqual(list((self.project / 'generated').rglob('*.png')), [])

    def test_imageless_animated_base_preserves_nonvisual_frames(self):
        sets = [{'firstgid': 1, 'tilecount': 2, 'columns': 0, 'tilewidth': 0, 'tileheight': 0,
                 'tiles': [{'id': 0, 'properties': [{'name': 'solid', 'type': 'bool', 'value': True}],
                            'animation': [{'tileid': 7, 'duration': 90}]},
                           {'id': 7, 'image': 'small.png'}]}]
        value = self.simple(width=1, tilesets=sets, layers=[{'type': 'tilelayer', 'width': 1, 'height': 1, 'data': [1]},
                   {'type': 'objectgroup', 'objects': [{'id': 1, 'gid': 1}]}])
        _, native, descriptors = self.imported('test.tmj')
        self.assertNotIn('1', descriptors[0]['tile_art'])
        self.assertIn('2', descriptors[0]['tile_art'])
        self.assertEqual(native['layers'][0]['refs'], [1])
        obj = native['layers'][1]['metadata']['objects'][0]
        self.assertEqual((obj['tile_ref'], obj['width'], obj['height']), (1, 5.0, 7.0))
        value['tilesets'][0]['tiles'][0]['animation'] = [{'tileid': 0, 'duration': 100}, {'tileid': 7, 'duration': 100}]
        self.save('test.tmj', value)
        result, native, descriptors = self.imported('test.tmj')
        self.assertEqual(native['layers'][0]['refs'], [1])
        self.assertEqual(descriptors[0]['animations'][0]['frames'], [{'cell': 1, 'duration_ms': 100}, {'cell': 2, 'duration_ms': 100}])
        self.assertIn('nonvisual-tile-art', [item['code'] for item in result['diagnostics']])
        value['tilesets'][0]['tiles'][0].pop('animation')
        self.save('test.tmj', value)
        _, native, descriptors = self.imported('test.tmj')
        self.assertEqual(native['layers'][0]['refs'], [1])
        self.assertIn('1', descriptors[0]['tile_metadata'])
        before = self.outputs()
        value['layers'][0]['data'] = [2]
        self.save('test.tmj', value)
        with self.assertRaisesRegex(ValueError, 'undefined tile'):
            self.imported('test.tmj')
        self.assertEqual(self.outputs(), before)

    def test_infinite_flat_input_is_canonical_native_chunks(self):
        self.simple(infinite=True, width=0, height=0,
                    layers=[{'type': 'tilelayer', 'width': 2, 'height': 1, 'x': -3, 'y': 5, 'data': [1, 2]}])
        _, native, _ = self.imported('test.tmj')
        layer = native['layers'][0]
        self.assertEqual((native['infinite'], layer['refs']), (1, []))
        self.assertEqual(layer['chunks'], [{'bounds': (-3, 5, 2, 1), 'refs': [1, 2], 'transforms': [0, 0]}])

    def test_explicit_template_shape_overrides_replace_inherited_shape(self):
        self.save('shape.tj', {'type': 'template', 'object': {'point': True}})
        shapes = [{'ellipse': True}, {'capsule': True}, {'polygon': [{'x': 0, 'y': 0}, {'x': 2, 'y': 0}, {'x': 1, 'y': 2}]},
                  {'polyline': [{'x': 0, 'y': 0}, {'x': 2, 'y': 1}]}, {'point': False}]
        self.simple(tilesets=[], layers=[{'type': 'objectgroup', 'objects': [
            {'id': i + 1, 'template': 'shape.tj', 'width': 4, 'height': 6, **shape} for i, shape in enumerate(shapes)]}])
        _, native, _ = self.imported('test.tmj')
        self.assertEqual([obj['shape'] for obj in native['layers'][0]['metadata']['objects']], ['ellipse', 'capsule', 'polygon', 'polyline', 'rectangle'])

    @unittest.skipUnless(blit_tiled_bake.discover_rasterizer(), 'requires real Tiled tmxrasterizer')
    def test_text_instance_replaces_point_template_and_really_bakes(self):
        self.save('shape.tj', {'type': 'template', 'object': {'point': True}})
        self.simple(tilesets=[], layers=[{'type': 'objectgroup', 'objects': [
            {'id': 1, 'template': 'shape.tj', 'width': 80, 'height': 24, 'text': {'text': 'Visible'}}]}])
        result, native, _ = self.imported('test.tmj', acknowledge_fonts=True)
        obj = native['layers'][0]['metadata']['objects'][0]
        self.assertEqual(obj['shape'], 'image')
        with Image.open(self.project / obj['image']) as image:
            self.assertIsNotNone(image.getchannel('A').getbbox())
        self.assertEqual(result['baked_assets'][0]['kind'], 'text')

    def test_explicit_gid_override_discards_nested_template_tileset_provenance(self):
        self.save('a.tsj', {'type': 'tileset', 'tilecount': 1, 'columns': 0, 'tilewidth': 9, 'tileheight': 11,
                            'tiles': [{'id': 0, 'image': 'large.png'}]})
        self.save('b.tsj', {'type': 'tileset', 'tilecount': 1, 'columns': 0, 'tilewidth': 5, 'tileheight': 7,
                            'tiles': [{'id': 0, 'image': 'small.png'}]})
        self.save('base.tj', {'type': 'template', 'tileset': {'firstgid': 1, 'source': 'a.tsj'}, 'object': {'gid': 1}})
        self.save('middle.tj', {'type': 'template', 'object': {'template': 'base.tj'}})
        self.simple(tilesets=[{'firstgid': 1, 'source': 'b.tsj'}, {'firstgid': 10, 'source': 'a.tsj'}],
                    layers=[{'type': 'objectgroup', 'objects': [{'id': 1, 'template': 'middle.tj', 'gid': 2147483649}]}])
        _, native, descriptors = self.imported('test.tmj')
        obj = native['layers'][0]['metadata']['objects'][0]
        self.assertEqual((obj['tile_ref'], obj['transform'], obj['width'], obj['height']), (1, 4, 5.0, 7.0))
        with Image.open(self.project / descriptors[0]['pages'][0]['image']) as image:
            self.assertEqual(image.size, (5, 7))

    def test_unrepresentable_page_axis_fails_before_publication(self):
        self.simple()
        self.imported('test.tmj')
        before = self.outputs()
        art.png(self.project / 'too-wide.png', 65536, 1)
        value = self.document('test.tmj')
        value['tilesets'] = [{'firstgid': 1, 'tilewidth': 1, 'tileheight': 1, 'tilecount': 1, 'columns': 1, 'image': 'too-wide.png'}]
        value['layers'][0]['data'] = [1, 1]
        self.save('test.tmj', value)
        with self.assertRaisesRegex(ValueError, 'axis resource limit.*65535'):
            self.imported('test.tmj')
        self.assertEqual(self.outputs(), before)

    def test_all_standard_tileset_property_locations_track_safe_file_dependencies(self):
        atlas = self.document('atlas.tsj')
        atlas['terrains'] = [{'name': 'Legacy', 'tile': 0}]
        nodes = [atlas['wangsets'][0], atlas['wangsets'][0]['colors'][0], atlas['terrains'][0], atlas['tiles'][0]['objectgroup']]
        names = ('wang.dat', 'color.dat', 'terrain.dat', 'collision.dat')
        for node, name in zip(nodes, names):
            (self.project / name).write_text('owned rule data')
            node['properties'] = [{'name': 'rules', 'type': 'file', 'value': name}]
        self.save('atlas.tsj', atlas)
        depfile = Path(self.temporary.name) / 'properties.d'
        result, _, _ = self.imported(depfile=depfile)
        self.assertTrue(set(names) <= set(result['dependencies']))
        self.assertTrue({self.project / name for name in names} <= blit_tiled.dependencies(self.project, 'isometric.tmj'))
        for name in names:
            self.assertIn(name, depfile.read_text())
        before = self.outputs()
        for node, name in zip(nodes, names):
            node['properties'][0]['value'] = '../escape.dat'
            self.save('atlas.tsj', atlas)
            with self.subTest(location=name), self.assertRaisesRegex(ValueError, 'path escapes project'):
                self.imported(depfile=depfile)
            self.assertEqual(self.outputs(), before)
            node['properties'][0]['value'] = name

    def test_interpreter_backed_format_is_rejected_before_image_loading(self):
        self.simple(layers=[{'type': 'imagelayer', 'image': 'disguised.png'}])
        (self.project / 'disguised.png').write_bytes(b'%!PS-Adobe-3.0 EPSF-3.0\n%%BoundingBox: 0 0 1 1\n%%EndComments\n1 0 0 setrgbcolor 0 0 1 1 rectfill\nshowpage\n%%EOF\n')
        with patch('PIL.EpsImagePlugin.EpsImageFile.load', side_effect=AssertionError('interpreter-backed loader must never run')):
            with self.assertRaisesRegex(ValueError, 'unsupported raster format.*EPS'):
                self.imported('test.tmj')
        self.assertEqual(self.outputs(), {})

    def test_shared_svg_dag_is_bounded_and_cycles_are_still_rejected(self):
        self.imported()
        before = self.outputs()
        self.simple(layers=[{'type': 'imagelayer', 'image': 'dag0.svg'}])
        for index in range(8):
            child = f'<image href="dag{index + 1}.svg"/><image href="dag{index + 1}.svg"/>' if index < 7 else '<rect width="1" height="1"/>'
            (self.project / f'dag{index}.svg').write_text('<svg xmlns="http://www.w3.org/2000/svg" width="1" height="1">' + child + '</svg>')
        with patch.object(blit_tiled_bake, 'SVG_REFERENCE_LIMIT', 32):
            dependencies = blit_tiled.dependencies(self.project, 'test.tmj')
            self.assertTrue({self.project / f'dag{i}.svg' for i in range(8)} <= dependencies)
            (self.project / 'dag7.svg').write_text('<svg xmlns="http://www.w3.org/2000/svg" width="1" height="1"><image href="dag0.svg"/></svg>')
            with self.assertRaisesRegex(ValueError, 'cyclic'):
                self.imported('test.tmj')
        self.assertEqual(self.outputs(), before)

    def test_repeated_external_documents_are_charged_before_expansion(self):
        self.imported()
        before = self.outputs()
        properties = [{'name': 'items', 'type': 'list', 'value': [
            {'type': 'class', 'value': {'label': 'owned'}} for _ in range(80)]}]
        self.save('repeat.tsj', {'type': 'tileset', 'tilecount': 1, 'columns': 0, 'tilewidth': 0, 'tileheight': 0,
                                 'tiles': [{'id': 0, 'properties': properties}]})
        self.simple(tilesets=[{'firstgid': i + 1, 'source': 'repeat.tsj'} for i in range(20)], layers=[])
        with patch.dict(blit_tiled_reader.LIMITS, {'expanded_nodes': 5000}):
            with self.assertRaisesRegex(ValueError, 'expanded.*nodes|materialization'):
                self.imported('test.tmj')
        self.assertEqual(self.outputs(), before)
        self.save('repeat.tj', {'type': 'template', 'object': {'point': True, 'properties': properties}})
        self.simple(tilesets=[], layers=[{'type': 'objectgroup', 'objects': [{'id': i + 1, 'template': 'repeat.tj'} for i in range(20)]}])
        with patch.dict(blit_tiled_reader.LIMITS, {'expanded_nodes': 5000}):
            with self.assertRaisesRegex(ValueError, 'expanded.*nodes|materialization'):
                self.imported('test.tmj')
        self.assertEqual(self.outputs(), before)

    def test_repeated_large_strings_have_a_materialization_byte_budget(self):
        self.save('strings.tsj', {'type': 'tileset', 'tilecount': 1, 'columns': 0, 'tilewidth': 0, 'tileheight': 0,
                                  'tiles': [{'id': 0, 'properties': [{'name': 'large', 'type': 'string', 'value': 'x' * 4096}]}]})
        self.simple(tilesets=[{'firstgid': i + 1, 'source': 'strings.tsj'} for i in range(20)], layers=[])
        with patch.dict(blit_tiled_reader.LIMITS, {'materialized_bytes': 200000}):
            with self.assertRaisesRegex(ValueError, 'materialization'):
                self.imported('test.tmj')
        self.assertEqual(self.outputs(), {})

    def test_tileset_reference_limit_precedes_external_file_expansion(self):
        self.simple(tilesets=[{'firstgid': i + 1, 'source': 'must-not-open.tsj'} for i in range(4097)], layers=[])
        with self.assertRaisesRegex(ValueError, 'tileset reference count'):
            self.imported('test.tmj')
        self.assertEqual(self.outputs(), {})

    def test_sidecar_symlinks_cannot_read_outside_the_project(self):
        self.simple()
        outside = Path(self.temporary.name) / 'outside.txt'
        outside.write_text('outside content remains private')
        (self.project / 'generated').mkdir(exist_ok=True)
        real_open = blit_tiled.os.open
        def guarded_open(path, *args, **kwargs):
            if Path(path).resolve() == outside.resolve():
                raise AssertionError('outside file must not be opened')
            return real_open(path, *args, **kwargs)
        for suffix in ('.props', '.json'):
            link = self.project / ('generated/test.generated.map' + suffix)
            try:
                link.symlink_to(outside)
            except OSError as exc:
                self.skipTest(f'host cannot create file symlinks: {exc}')
            try:
                with patch.object(blit_tiled.os, 'open', guarded_open):
                    with self.assertRaisesRegex(ValueError, 'path escapes project'):
                        self.imported('test.tmj')
                self.assertTrue(link.is_symlink())
                self.assertFalse((self.project / 'generated/test.generated.scene').exists())
            finally:
                link.unlink()
        self.assertEqual(outside.read_text(), 'outside content remains private')

    def test_large_unowned_output_and_manifest_are_rejected_before_reads(self):
        self.simple()
        generated = self.project / 'generated'
        generated.mkdir()
        scene = generated / 'test.generated.scene'
        with scene.open('wb') as stream:
            stream.truncate(blit_tiled._OUTPUT_LIMIT + 1)
        real_snapshot = blit_tiled._read_output
        def no_unowned_read(path, *args, **kwargs):
            if path == scene:
                raise AssertionError('unowned output must be rejected before snapshot')
            return real_snapshot(path, *args, **kwargs)
        with patch.object(blit_tiled, '_read_output', no_unowned_read):
            with self.assertRaisesRegex(ValueError, 'authored/unowned'):
                self.imported('test.tmj')
        self.assertEqual(scene.stat().st_size, blit_tiled._OUTPUT_LIMIT + 1)
        scene.unlink()
        manifest = generated / 'test.generated.import.json'
        with manifest.open('wb') as stream:
            stream.truncate(blit_tiled._MANIFEST_LIMIT + 1)
        real_open = blit_tiled.os.open
        def no_large_manifest_read(path, *args, **kwargs):
            if Path(path) == manifest:
                raise AssertionError('oversized manifest must be rejected before opening')
            return real_open(path, *args, **kwargs)
        with patch.object(blit_tiled.os, 'open', no_large_manifest_read):
            with self.assertRaisesRegex(ValueError, 'snapshot resource cap'):
                self.imported('test.tmj')
        self.assertFalse(scene.exists())

    def test_cli_watch_and_cmake_imports_keep_auxiliary_depfile_ownership(self):
        value = self.simple()
        first = Path(self.temporary.name) / 'first-build.d'
        second = Path(self.temporary.name) / 'second-build.d'
        self.imported('test.tmj', depfile=first)
        self.imported('test.tmj')
        value['layers'][0]['data'] = [2, 1]
        self.save('test.tmj', value)
        _, native, _ = self.imported('test.tmj', depfile=first)
        self.assertEqual(native['layers'][0]['refs'], [2, 1])
        self.imported('test.tmj', depfile=second)
        self.imported('test.tmj')
        self.imported('test.tmj', depfile=first)
        before = self.outputs()
        second_bytes = second.read_bytes()
        first.write_text('authored depfile edits must not be adopted')
        with self.assertRaisesRegex(ValueError, 'authored/unowned or modified'):
            self.imported('test.tmj', depfile=first)
        self.assertEqual(first.read_text(), 'authored depfile edits must not be adopted')
        self.assertEqual(second.read_bytes(), second_bytes)
        self.assertEqual(self.outputs(), before)

    def test_native_sidecar_declares_real_file_payloads_for_generic_staging(self):
        payload = self.project / 'authoring/rules.bin'
        expected = b'BLIT-original-rule-payload\x00\x01\x80\xff'
        depfile = Path(self.temporary.name) / 'payload.d'
        result, _, descriptors = self.imported('file-payload.tmj', schema=self.project / 'file-payload.schema.json',
                                               registry=self.project / 'file-payload.registry.json', depfile=depfile)
        sidecar = self.document(result['sidecar'])
        prop = descriptors[0]['tile_metadata']['1']['properties'][1]
        self.assertEqual(sidecar['asset_files'], ['authoring/rules.bin', 'authoring/rules.txt', 'authoring/rules;extra.txt'])
        self.assertEqual((self.project / sidecar['asset_files'][1]).read_bytes(), b'Original authoring rule text.\n')
        self.assertEqual((self.project / sidecar['asset_files'][2]).read_bytes(), b'Original semicolon-named payload.\n')
        for name in sidecar['asset_files']:
            self.assertIn(name, depfile.read_text())
        self.assertEqual(prop['resolved'], 'authoring/rules.bin')
        self.assertEqual((self.project / prop['resolved']).read_bytes(), expected)
        self.assertEqual(payload.read_bytes(), expected)
        self.assertIn('authoring/rules.bin', depfile.read_text())
        raw = (self.project / (result['map'] + '.props')).read_bytes()
        self.assertEqual(struct.unpack_from('<4s', raw)[0], b'BTP2')
        self.assertEqual(struct.unpack_from('<II', raw, 16), (1, 1))
        payload.write_bytes(expected + b'updated')
        self.imported('file-payload.tmj', schema=self.project / 'file-payload.schema.json', registry=self.project / 'file-payload.registry.json')
        self.assertEqual((self.project / self.document(result['sidecar'])['asset_files'][0]).read_bytes(), expected + b'updated')
        before = self.outputs()
        source = self.document('file-payload.tmj')
        source['tilesets'][0]['tiles'][0]['properties'][1]['value'] = '../outside.bin'
        self.save('file-payload.tmj', source)
        with self.assertRaisesRegex(ValueError, 'path escapes project'):
            self.imported('file-payload.tmj')
        self.assertEqual(self.outputs(), before)

    def test_unchanged_build_preserves_all_asset_and_manifest_timestamps(self):
        result, _, _ = self.imported('isometric.tmj', if_changed=True)
        before = {path: (path.stat().st_mtime_ns, path.stat().st_ctime_ns, path.read_bytes())
                  for path in (self.project / 'generated').rglob('*') if path.is_file()}
        second, _, _ = self.imported('isometric.tmj', if_changed=True)
        self.assertEqual(second, result)
        for path, state in before.items():
            self.assertEqual((path.stat().st_mtime_ns, path.stat().st_ctime_ns, path.read_bytes()), state)

    def test_unchanged_build_rechecks_dependencies_and_introduced_semicolon_payloads(self):
        self.simple()
        self.imported('test.tmj', if_changed=True)
        source = self.document('test.tmj')
        payload = self.project / 'authoring/new;rules.txt'
        payload.write_bytes(b'Original added payload')
        source['properties'] = [{'name': 'new-rules', 'type': 'file', 'value': 'authoring/new;rules.txt'}]
        self.save('test.tmj', source)
        result, _, _ = self.imported('test.tmj', if_changed=True)
        self.assertEqual(self.document(result['sidecar'])['asset_files'], ['authoring/new;rules.txt'])
        manifest = self.project / 'generated/test.generated.import.json'
        state = manifest.stat().st_mtime_ns
        payload.write_bytes(b'Changed payload only')
        self.imported('test.tmj', if_changed=True)
        self.assertNotEqual(manifest.stat().st_mtime_ns, state)
        self.assertEqual(payload.read_bytes(), b'Changed payload only')

    def test_unchanged_build_repairs_missing_assets_but_refuses_authored_edits(self):
        result, _, descriptors = self.imported('isometric.tmj', if_changed=True)
        page = self.project / descriptors[0]['pages'][0]['image']
        expected = page.read_bytes()
        page.unlink()
        self.imported('isometric.tmj', if_changed=True)
        self.assertEqual(page.read_bytes(), expected)
        scene = self.project / result['scene']
        original_time = scene.stat().st_mtime_ns
        scene.write_bytes(scene.read_bytes().replace(b'scene 1 Tiled', b'scene 1 User!'))
        blit_tiled.os.utime(scene, ns=(original_time, original_time))
        before = self.outputs()
        with self.assertRaisesRegex(ValueError, 'authored/unowned or modified'):
            self.imported('isometric.tmj', if_changed=True)
        self.assertEqual(self.outputs(), before)

    def test_unchanged_build_requires_ownership_and_matching_flag_contract(self):
        schema, registry = self.project / 'file-payload.schema.json', self.project / 'file-payload.registry.json'
        result, _, _ = self.imported('file-payload.tmj', schema=schema, registry=registry, if_changed=True)
        flag_schema = self.document(schema.name)
        flag_schema['tile_flags']['solid'] = 3
        self.save(schema.name, flag_schema)
        result, _, _ = self.imported('file-payload.tmj', schema=schema, registry=registry, if_changed=True)
        self.assertEqual(struct.unpack_from('<II', (self.project / (result['map'] + '.props')).read_bytes(), 16), (1, 8))
        (self.project / 'generated/file-payload.generated.import.json').unlink()
        before = self.outputs()
        with self.assertRaisesRegex(ValueError, 'authored/unowned'):
            self.imported('file-payload.tmj', schema=schema, registry=registry, if_changed=True)
        self.assertEqual(self.outputs(), before)

    @unittest.skipUnless(blit_tiled_bake.discover_rasterizer(), 'requires real Tiled tmxrasterizer')
    def test_unchanged_text_build_reuses_owned_raster_but_normal_import_is_fresh(self):
        result, _, _ = self.imported('baked.tmj', acknowledge_fonts=True, if_changed=True)
        manifest = self.project / 'generated/baked.generated.import.json'
        times = {path: path.stat().st_mtime_ns for path in (self.project / 'generated').rglob('*') if path.is_file()}
        self.imported('baked.tmj', acknowledge_fonts=True, if_changed=True)
        self.assertEqual({path: path.stat().st_mtime_ns for path in times}, times)
        self.imported('baked.tmj', acknowledge_fonts=True)
        self.assertNotEqual(manifest.stat().st_mtime_ns, times[manifest])
        self.assertTrue(all((self.project / item['image']).is_file() for item in result['baked_assets']))

    def assert_no_host_paths(self):
        workspace = Path(self.temporary.name).name.encode('utf-8')
        for name, content in self.outputs().items():
            self.assertNotIn(workspace, content, name)

    def test_bake_records_name_the_renderer_never_its_host_path(self):
        from types import SimpleNamespace
        host = Path(self.temporary.name) / 'host-only-tools'
        host.mkdir()
        renderer = host / 'tmxrasterizer.exe'
        renderer.write_bytes(b'fake renderer build')

        def fake_run(baker, args):
            if args == ['--help']:
                return SimpleNamespace(stdout='--hide-object-layers --no-smoothing', stderr='')
            if args == ['--version']:
                return SimpleNamespace(stdout='TmxRasterizer 1.0\n', stderr='')
            document = json.loads(Path(args[1]).read_text(encoding='utf-8'))
            Image.new('RGBA', (document['width'], document['height']), (255, 255, 255, 255)).save(args[-1])
            return SimpleNamespace(stdout='', stderr='')

        self.simple(tilesets=[], layers=[{'type': 'objectgroup', 'objects': [{'id': 1, 'width': 20, 'height': 8, 'text': {'text': 'Hi'}}]}])
        depfile = Path(self.temporary.name) / 'build' / 'test.d'
        with patch.object(blit_tiled_bake.Baker, 'run', fake_run):
            result, _, _ = self.imported('test.tmj', rasterizer=renderer, acknowledge_fonts=True, depfile=depfile, if_changed=True)
            manifest = self.project / 'generated/test.generated.import.json'
            written = manifest.stat().st_mtime_ns
            unchanged, _, _ = self.imported('test.tmj', rasterizer=renderer, acknowledge_fonts=True, depfile=depfile, if_changed=True)
        self.assertEqual(manifest.stat().st_mtime_ns, written)
        self.assertEqual([(item['renderer'], item['renderer_version']) for item in result['baked_assets']],
                         [('tmxrasterizer.exe', 'TmxRasterizer 1.0')])
        self.assertIn(str(renderer.resolve()), result['host_dependencies'])
        self.assertEqual(unchanged['host_dependencies'], result['host_dependencies'])
        self.assert_no_host_paths()

    def test_manifest_names_schema_registry_and_depfile_without_host_paths(self):
        schema, registry = self.project / 'file-payload.schema.json', self.project / 'file-payload.registry.json'
        depfile = Path(self.temporary.name) / 'build' / 'payload.d'
        self.imported('file-payload.tmj', schema=schema, registry=registry, depfile=depfile, if_changed=True)
        manifest = self.project / 'generated/file-payload.generated.import.json'
        options = json.loads(manifest.read_text(encoding='utf-8'))['build_check']['options']
        self.assertEqual((options['schema'], options['registry']), ('file-payload.schema.json', 'file-payload.registry.json'))
        self.assertTrue(options['depfile'].startswith('external:'))
        self.assert_no_host_paths()
        written = manifest.stat().st_mtime_ns
        self.imported('file-payload.tmj', schema=schema, registry=registry, depfile=depfile, if_changed=True)
        self.assertEqual(manifest.stat().st_mtime_ns, written)
        # A manifest from before portable names keyed the depfile by its absolute path; it keeps ownership.
        record = json.loads(manifest.read_text(encoding='utf-8'))
        external = next(name for name in record['outputs'] if name.startswith('external:'))
        record['outputs'][str(depfile.resolve())] = record['outputs'].pop(external)
        record['auxiliary_outputs'] = [str(depfile.resolve())]
        manifest.write_text(json.dumps(record), encoding='utf-8')
        self.imported('file-payload.tmj', schema=schema, registry=registry, depfile=depfile)
        self.assert_no_host_paths()

    def test_renderer_messages_name_no_host_paths(self):
        from types import SimpleNamespace
        host = Path(self.temporary.name) / 'host-only-tools'
        host.mkdir()
        renderer = host / 'tmxrasterizer.exe'
        renderer.write_bytes(b'fake renderer build')
        project = self.project

        def chatty_run(baker, args):
            if args == ['--help']:
                return SimpleNamespace(stdout='--hide-object-layers --no-smoothing', stderr='')
            if args == ['--version']:
                return SimpleNamespace(stdout='TmxRasterizer 1.0\n', stderr='')
            source = Path(args[1])
            document = json.loads(source.read_text(encoding='utf-8'))
            Image.new('RGBA', (document['width'], document['height']), (255, 255, 255, 255)).save(args[-1])
            stderr = (f'qt.svg: cannot read {source}\nqt.svg: see file:///{source.parent.as_posix()}/image.svg\n'
                      f'font lookup near {project / "fonts"} by {renderer}\n')
            return SimpleNamespace(stdout='', stderr=stderr)

        self.simple(tilesets=[], layers=[{'type': 'objectgroup', 'objects': [{'id': 1, 'width': 20, 'height': 8, 'text': {'text': 'Hi'}}]}])
        with patch.object(blit_tiled_bake.Baker, 'run', chatty_run):
            result, _, _ = self.imported('test.tmj', rasterizer=renderer, acknowledge_fonts=True, if_changed=True)
        messages = [item['message'] for item in result['diagnostics'] if item['code'] == 'rasterizer-message']
        self.assertEqual(len(messages), 1)
        self.assertIn('<bake>', messages[0])
        self.assertIn('file:///<bake>/image.svg', messages[0])
        self.assertIn('<project>', messages[0])
        self.assertIn('<renderer>', messages[0])
        self.assertNotIn('blit-tiled-bake-', messages[0])
        self.assert_no_host_paths()
        manifest = (self.project / 'generated/test.generated.import.json').read_bytes()
        self.assertNotIn(b'blit-tiled-bake-', manifest)


if __name__ == '__main__':
    unittest.main()
