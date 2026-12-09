"""Bounded, host-only Tiled 1.12 source decoding; never used during playback."""

import base64
import binascii
import copy
import hashlib
import io
import json
import math
from pathlib import Path
import re
import stat
import struct
import xml.etree.ElementTree as ET
import zlib
from defusedxml.ElementTree import fromstring as safe_xml
from defusedxml.common import DefusedXmlException
import zstandard


LIMITS = {'file_bytes': 32 * 1024 * 1024, 'total_bytes': 256 * 1024 * 1024,
          'dependencies': 4096, 'depth': 64, 'nodes': 1000000, 'cells': 4000000,
          'tiles': 1000000, 'chunks': 4096, 'image_pixels': 16777216,
          'expanded_nodes': 4000000, 'materialized_bytes': 128 * 1024 * 1024, 'template_instances': 65536}
ORIENTATIONS = ('orthogonal', 'isometric', 'staggered', 'hexagonal', 'oblique')
BLENDS = ('normal', 'add', 'multiply', 'screen', 'overlay', 'darken', 'lighten',
          'color-dodge', 'color-burn', 'hard-light', 'soft-light', 'difference', 'exclusion')
RASTER_FORMATS = frozenset(('PNG', 'JPEG', 'GIF', 'BMP', 'DIB', 'TIFF', 'WEBP', 'PPM', 'ICO', 'TGA',
                          'PCX', 'DCX', 'DDS', 'JPEG2000', 'AVIF', 'QOI', 'SGI', 'SUN', 'XBM', 'XPM', 'PSD', 'PCD'))
LAYERS = {'layer': 'tilelayer', 'objectgroup': 'objectgroup', 'imagelayer': 'imagelayer', 'group': 'group'}
INTS = set('width height tilewidth tileheight tilecount columns spacing margin id firstgid nextlayerid nextobjectid hexsidelength skewx skewy duration tileid pixelsize imagewidth imageheight startx starty compressionlevel'.split())
REALS = set('x y offsetx offsety parallaxx parallaxy parallaxoriginx parallaxoriginy rotation opacity probability'.split())
BOOLS = set('infinite visible locked repeatx repeaty ellipse capsule point wrap bold italic underline strikeout kerning hflip vflip dflip rotate preferuntransformed'.split())


def require(condition, message):
    if not condition:
        raise ValueError(message)


def integer(value, label, low=-2147483648, high=2147483647):
    require(type(value) is int or isinstance(value, str) and re.fullmatch(r'-?[0-9]+', value),
            f'{label}: expected an integer')
    value = int(value)
    require(low <= value <= high, f'{label}: integer outside [{low}, {high}]')
    return value


def number(value, label):
    require(type(value) in (int, float) or isinstance(value, str), f'{label}: expected a number')
    try:
        value = float(value)
    except ValueError:
        raise ValueError(f'{label}: expected a number') from None
    require(math.isfinite(value), f'{label}: non-finite number')
    return value


def boolean(value, label):
    require(type(value) is bool or value in ('0', '1', 'true', 'false'), f'{label}: expected a bool')
    return value is True or value in ('1', 'true')


def pairs(items):
    result = {}
    for key, value in items:
        require(key not in result, f'duplicate JSON key: {key!r}')
        result[key] = value
    return result


def json_bytes(value):
    return (json.dumps(value, ensure_ascii=False, sort_keys=True, indent=2, allow_nan=False) + '\n').encode('utf-8')


class Reader:
    def __init__(self, project, rasterizer=None, acknowledge_fonts=False):
        self.project = Path(project).resolve()
        self.paths = set()
        self.file_assets = set()
        self.sources = {}
        self.documents = {}
        self.input_stamps = {}
        self.images = {}
        self.total_bytes = 0
        self.cells = 0
        self.nodes = 0
        self.expanded_nodes = 0
        self.materialized_bytes = 0
        self.document_costs = {}
        self.template_instances = 0
        self.diagnostics = []
        self.active_templates = set()
        self.chunks = 0
        self.image_pixels = 0
        self.host_dependencies = set()
        from blit_tiled_bake import Baker
        self.baker = Baker(self, rasterizer, acknowledge_fonts)

    def diagnostic(self, code, source, message):
        item = {'severity': 'warning', 'code': code, 'source': self.relative(source), 'message': message}
        if item not in self.diagnostics:
            self.diagnostics.append(item)

    def relative(self, path):
        return Path(path).relative_to(self.project).as_posix()

    def reference(self, owner, text):
        require(isinstance(text, str) and text and not any(ord(c) < 32 or c in '\\:<>|?*"' for c in text),
                f'{owner}: unsafe external reference {text!r}')
        require(not text.startswith('/') and all(p and not p.endswith((' ', '.')) or p in ('.', '..')
                for p in text.split('/')), f'{owner}: unsafe external reference {text!r}')
        path = (Path(owner).parent / text).resolve()
        require(path.is_relative_to(self.project), f'{owner}: path escapes project: {text}')
        return path

    def read_bytes(self, path):
        path = Path(path).resolve()
        require(path.is_relative_to(self.project), f'path escapes project: {path}')
        state = path.stat()
        require(stat.S_ISREG(state.st_mode), f'{path}: expected a regular asset file')
        stamp = state.st_mtime_ns, state.st_ctime_ns, state.st_size
        require(state.st_size <= LIMITS['file_bytes'], f'{path}: file exceeds resource cap')
        if path not in self.paths:
            require(len(self.paths) < LIMITS['dependencies'], 'dependency count exceeds resource cap')
            self.total_bytes += state.st_size
            require(self.total_bytes <= LIMITS['total_bytes'], 'total input exceeds resource cap')
            self.paths.add(path)
            self.input_stamps[path] = stamp
        require(self.input_stamps[path] == stamp, f'{path}: source changed while importing')
        with path.open('rb') as stream:
            raw = stream.read(LIMITS['file_bytes'] + 1)
        require(len(raw) <= LIMITS['file_bytes'], f'{path}: file exceeds resource cap')
        return raw

    def verify_inputs(self):
        for path, stamp in self.input_stamps.items():
            state = path.stat()
            require((state.st_mtime_ns, state.st_ctime_ns, state.st_size) == stamp,
                    f'{path}: source changed while importing; retry the import')

    def validate_tree(self, value, depth=0):
        require(depth <= LIMITS['depth'], 'document nesting exceeds resource cap')
        self.nodes += 1
        require(self.nodes <= LIMITS['nodes'], 'document node count exceeds resource cap')
        if isinstance(value, dict):
            for item in value.values():
                self.validate_tree(item, depth + 1)
        elif isinstance(value, list):
            for item in value:
                self.validate_tree(item, depth + 1)
        elif isinstance(value, float):
            require(math.isfinite(value), 'non-finite JSON number')

    def xml_node(self, element, depth=0):
        require(depth <= LIMITS['depth'], 'XML nesting exceeds resource cap')
        result = dict(element.attrib)
        for key, value in list(result.items()):
            if key in INTS:
                result[key] = integer(value, f'<{element.tag}> {key}', high=4294967295)
            elif key in REALS:
                result[key] = (integer(value, f'<{element.tag}> {key}')
                               if key in ('x', 'y') and element.tag in ('chunk', 'layer', 'tile', 'tileoffset')
                               else number(value, f'<{element.tag}> {key}'))
            elif key in BOOLS:
                result[key] = boolean(value, f'<{element.tag}> {key}')
        if element.tag in LAYERS:
            result['type'] = LAYERS[element.tag]
        if element.tag in ('property', 'item'):
            kind = result.get('type', 'string')
            default = {'file': '.', 'color': '#00000000'}.get(kind, '')
            raw = element.get('value', element.text if element.text is not None else default)
            if kind in ('int', 'object'):
                raw = integer(raw or '0', 'property value', high=4294967295)
            elif kind == 'float':
                raw = number(raw or '0', 'property value')
            elif kind == 'bool':
                raw = boolean(raw or 'false', 'property value')
            elif kind == 'class':
                raw = {}
            elif kind == 'list':
                raw = []
            result['value'] = raw
        if element.tag in ('polygon', 'polyline'):
            points = []
            for pair in element.get('points', '').split():
                coordinates = pair.split(',')
                require(len(coordinates) == 2, 'invalid polygon/polyline point')
                points.append(dict(zip(('x', 'y'), (number(v, 'point') for v in coordinates))))
            return points
        for child in element:
            tag = child.tag
            if tag == 'data':
                result.update(child.attrib)
                if list(child):
                    if child[0].tag == 'chunk':
                        result['chunks'] = [self.xml_node(c, depth + 1) for c in child]
                    else:
                        require(all(c.tag == 'tile' for c in child), 'invalid XML layer data child')
                        result['data'] = [integer(c.get('gid', '0'), 'tile gid', 0, 4294967295) for c in child]
                else:
                    result['data'] = child.text or ''
            elif tag == 'properties':
                properties = [self.xml_node(c, depth + 1) for c in child]
                if element.tag in ('property', 'item') and result.get('type') == 'class':
                    result['value'] = {p['name']: p['value'] for p in properties}
                    result['members'] = properties
                else:
                    result['properties'] = properties
            elif tag == 'item' and element.tag in ('property', 'item'):
                require(result.get('type') == 'list', 'property items require list type')
                item = self.xml_node(child, depth + 1)
                result.setdefault('items', []).append(item)
                result['value'].append(item['value'])
            elif tag in LAYERS and element.tag in ('map', 'group'):
                result.setdefault('layers', []).append(self.xml_node(child, depth + 1))
            elif tag in ('tileset', 'tile', 'object', 'frame', 'terrain', 'wangset', 'wangcolor', 'wangcornercolor', 'wangedgecolor', 'wangtile'):
                key = {'tileset': 'tilesets', 'tile': 'tiles', 'object': 'objects', 'frame': 'animation',
                       'terrain': 'terrains', 'wangset': 'wangsets', 'wangcolor': 'colors',
                       'wangcornercolor': 'cornercolors', 'wangedgecolor': 'edgecolors', 'wangtile': 'wangtiles'}[tag]
                if element.tag == 'template' and tag in ('object', 'tileset'):
                    require(tag not in result, f'duplicate <{tag}>')
                    result[tag] = self.xml_node(child, depth + 1)
                else:
                    result.setdefault(key, []).append(self.xml_node(child, depth + 1))
            elif tag in ('animation', 'terraintypes', 'wangsets'):
                nested = self.xml_node(child, depth + 1)
                for key, value in nested.items():
                    require(key not in result, f'duplicate <{tag}>')
                    result[key] = value
            elif tag == 'image':
                require('image' not in result, 'duplicate <image>')
                image = self.xml_node(child, depth + 1)
                result['image'] = image.pop('source', None)
                for old, new in (('width', 'imagewidth'), ('height', 'imageheight'), ('trans', 'transparentcolor')):
                    if old in image:
                        result[new] = image.pop(old)
                if image:
                    result['image_metadata'] = image
            elif tag in ('point', 'ellipse', 'capsule'):
                result[tag] = True
            elif tag == 'text':
                result['text'] = {**self.xml_node(child, depth + 1), 'text': child.text or ''}
            elif tag in ('polygon', 'polyline', 'tileoffset', 'grid', 'transformations', 'objectgroup'):
                require(tag not in result, f'duplicate <{tag}>')
                result[tag] = self.xml_node(child, depth + 1)
            else:
                result.setdefault('unknown_xml', []).append({'tag': tag, 'attributes': dict(child.attrib),
                                                            'xml': ET.tostring(child, encoding='unicode')})
        if element.tag == 'chunk' and 'data' not in result:
            if list(element):
                require(all(c.tag == 'tile' for c in element), 'invalid chunk child')
                result['data'] = [integer(c.get('gid', '0'), 'tile gid', 0, 4294967295) for c in element]
                result.pop('tiles', None)
            else:
                result['data'] = element.text or ''
        return result

    def materialization_cost(self, value):
        nodes, size = 0, 0
        stack = [(value, 0)]
        while stack:
            item, depth = stack.pop()
            require(depth <= LIMITS['depth'], 'expanded document nesting exceeds resource cap')
            nodes += 1
            if isinstance(item, dict):
                size += 128 + 8 * len(item)
                for key, child in item.items():
                    key = str(key)
                    size += 64 + 6 * (len(key) if key.isascii() else len(key.encode('utf-8')))
                    stack.append((child, depth + 1))
            elif isinstance(item, (list, tuple)):
                size += 64 + 8 * len(item)
                stack.extend((child, depth + 1) for child in item)
            elif isinstance(item, str):
                size += 64 + 6 * (len(item) if item.isascii() else len(item.encode('utf-8')))
            else:
                size += 32
            require(nodes <= LIMITS['expanded_nodes'] and size <= LIMITS['materialized_bytes'],
                    'document materialization exceeds resource cap')
        return nodes, size

    def reserve_materialization(self, cost):
        nodes, size = cost
        require(self.expanded_nodes + nodes <= LIMITS['expanded_nodes'], 'expanded document nodes exceed resource cap')
        require(self.materialized_bytes + size <= LIMITS['materialized_bytes'], 'document materialization bytes exceed resource cap')
        self.expanded_nodes += nodes
        self.materialized_bytes += size

    def clone(self, value, cost=None):
        self.reserve_materialization(self.materialization_cost(value) if cost is None else cost)
        return copy.deepcopy(value)

    def document(self, path, expected):
        path = Path(path).resolve()
        if path in self.documents:
            document, kind = self.documents[path]
            require(kind == expected, f'{path}: expected {expected}')
            return self.clone(document, self.document_costs[path])
        raw = self.read_bytes(path)
        try:
            if path.suffix.lower() in ('.tmx', '.tsx', '.tx'):
                try:
                    element = safe_xml(raw, forbid_dtd=True, forbid_entities=True, forbid_external=True)
                except DefusedXmlException as exc:
                    raise ValueError(f'{path}: DTD/entities are forbidden: {exc}') from exc
                require(element.tag == expected, f'{path}: expected <{expected}>')
                document = self.xml_node(element)
            else:
                document = json.loads(raw, object_pairs_hook=pairs,
                                      parse_constant=lambda value: (_ for _ in ()).throw(ValueError('non-finite JSON number')))
                require(isinstance(document, dict) and document.get('type', expected) == expected,
                        f'{path}: expected a {expected} object')
            self.validate_tree(document)
            cost = self.materialization_cost(document)
            self.reserve_materialization(cost)
            if path.suffix.lower() in ('.tmx', '.tsx', '.tx'):
                self.reserve_materialization((1, 128 + 4 * ((len(raw) + 2) // 3)))
                self.sources[self.relative(path)] = {'format': 'xml', 'encoding': 'base64',
                                                    'document': base64.b64encode(raw).decode('ascii')}
            else:
                self.sources[self.relative(path)] = {'format': 'json', 'document': self.clone(document, cost)}
        except (ET.ParseError, UnicodeError, json.JSONDecodeError, RecursionError) as exc:
            raise ValueError(f'{path}: malformed document: {exc}') from exc
        self.documents[path] = self.clone(document, cost), expected
        self.document_costs[path] = cost
        return document

    def properties(self, node, owner):
        properties = node.get('properties', [])
        if isinstance(properties, dict):
            types = node.get('propertytypes', {})
            properties = [{'name': k, 'type': types.get(k, 'string'), 'value': v} for k, v in properties.items()]
        require(isinstance(properties, list), f'{owner}: properties must be an array')
        names = set()
        for prop in properties:
            require(isinstance(prop, dict) and isinstance(prop.get('name'), str) and prop['name'] not in names,
                    f'{owner}: invalid or duplicate property name')
            names.add(prop['name'])
            kind = prop.setdefault('type', 'string')
            value = prop.get('value')
            if kind == 'file' and value:
                resolved = self.reference(owner, value)
                prop['resolved'] = self.relative(resolved)
                if resolved.is_file():
                    self.read_bytes(resolved)
                    self.file_assets.add(resolved)
            elif kind == 'int':
                prop['value'] = integer(value, f'{owner}: property {prop["name"]}', -2147483648, 4294967295)
            elif kind == 'object':
                prop['value'] = integer(value, f'{owner}: object property', 0, 4294967295)
            elif kind == 'float':
                prop['value'] = number(value, f'{owner}: float property')
            elif kind == 'bool':
                require(type(value) is bool, f'{owner}: boolean property requires bool value')
            elif kind == 'class':
                require(isinstance(value, dict), f'{owner}: class property requires object value')
                if 'members' in prop:
                    self.properties({'properties': prop['members']}, owner)
            elif kind == 'list':
                require(isinstance(value, list), f'{owner}: list property requires array value')
                entries = prop.get('items', value)
                for item in entries:
                    if isinstance(item, dict) and 'type' in item and 'value' in item:
                        self.properties({'properties': [{'name': '', **item}]}, owner)
            elif kind not in ('string', 'color', 'file'):
                self.diagnostic('inert-property-type', owner, f'Property type {kind!r} preserved as inert data')
        node['properties'] = properties
        return properties

    def tile_data(self, node, count, owner, encoding=None, compression=None):
        self.cells += count
        require(count >= 0 and self.cells <= LIMITS['cells'], f'{owner}: decoded cell count exceeds resource cap')
        data = node.get('data', [])
        encoding = node.get('encoding', encoding)
        compression = node.get('compression', compression)
        if isinstance(data, list):
            require(not compression and encoding in (None, '', 'csv'), f'{owner}: compression requires base64')
            require(len(data) == count, f'{owner}: expected {count} tile IDs')
            return [integer(v, f'{owner}: tile ID', 0, 4294967295) for v in data]
        require(isinstance(data, str), f'{owner}: invalid tile data')
        if encoding == 'csv':
            require(not compression, f'{owner}: compression requires base64')
            values = data.strip().rstrip(',').split(',') if data.strip() else []
            require(len(values) == count, f'{owner}: expected {count} CSV tile IDs')
            return [integer(v.strip(), f'{owner}: tile ID', 0, 4294967295) for v in values]
        require(encoding == 'base64', f'{owner}: expected XML tiles, CSV, JSON array or base64')
        raw = self.decode_blob(data, compression, count * 4, owner)
        require(len(raw) == count * 4, f'{owner}: expected {count * 4} tile data bytes')
        return [v for v, in struct.iter_unpack('<I', raw)]

    def decode_blob(self, data, compression, cap, owner):
        try:
            raw = base64.b64decode(''.join(data.split()), validate=True)
            if compression in ('zlib', 'gzip'):
                decoder = zlib.decompressobj(31 if compression == 'gzip' else 15)
                raw = decoder.decompress(raw, cap + 1)
                require(decoder.eof and not decoder.unused_data and not decoder.unconsumed_tail,
                        f'{owner}: invalid {compression} stream or decoded size')
            elif compression == 'zstd':
                require(zstandard.frame_content_size(raw) in (-1, 18446744073709551615) or
                        zstandard.frame_content_size(raw) <= cap, f'{owner}: zstd output exceeds resource cap')
                decoder = zstandard.ZstdDecompressor(max_window_size=32768)
                raw = decoder.decompress(raw, max_output_size=cap + 1, allow_extra_data=False)
            else:
                require(compression in (None, ''), f'{owner}: unsupported compression {compression!r}')
            require(len(raw) <= cap, f'{owner}: decoded data exceeds resource cap')
            return raw
        except (binascii.Error, zlib.error, zstandard.ZstdError) as exc:
            raise ValueError(f'{owner}: invalid base64/{compression or "raw"} data: {exc}') from exc

    def image(self, node, owner):
        source = node.get('image')
        embedded = node.get('image_metadata', {})
        baked = None
        if source:
            path = self.reference(owner, source)
            raw = self.read_bytes(path)
            name = self.relative(path)
            if path.suffix.lower() in ('.svg', '.svgz'):
                baked = self.baker.svg(path, node)
                raw = baked['bytes']
        elif 'data' in embedded:
            require(embedded.get('encoding') == 'base64', f'{owner}: embedded image requires base64')
            raw = self.decode_blob(embedded['data'], embedded.get('compression'), LIMITS['file_bytes'], owner)
            name = f'{self.relative(owner)}#embedded'
            if embedded.get('format', '').lower() in ('svg', 'svgz'):
                baked = self.baker.svg(owner, node, embedded=raw)
                raw = baked['bytes']
        else:
            return None
        key = (hashlib.sha256(raw).digest(), node.get('transparentcolor', ''))
        if key in self.images:
            return self.images[key]
        try:
            from PIL import Image, ImageChops, UnidentifiedImageError
        except ImportError:
            raise ValueError('raster import requires installed sps-blit-tools dependency Pillow') from None
        try:
            with Image.open(io.BytesIO(raw)) as original:
                require(original.format in RASTER_FORMATS,
                        f'{owner}: unsupported raster format {original.format!r}; use a supported non-interpreter raster or approved SVG baking')
                width, height = original.size
                require(width <= 65535 and height <= 65535, f'{owner}: native page axis resource limit is 65535 pixels; resize or split the source image')
                require(width > 0 and height > 0 and width * height <= LIMITS['image_pixels'], f'{owner}: image exceeds pixel cap')
                self.image_pixels += width * height
                require(self.image_pixels <= 67108864, 'aggregate image pixels exceed 64 Mi-pixel cap')
                image = original.convert('RGBA')
                transparent = node.get('transparentcolor', '').lstrip('#')
                if transparent:
                    require(re.fullmatch('[0-9a-fA-F]{6}', transparent), f'{owner}: invalid transparent color')
                    rgb = tuple(bytes.fromhex(transparent))
                    mask = image.getchannel('R').point([255 if i == rgb[0] else 0 for i in range(256)])
                    for channel, component in (('G', rgb[1]), ('B', rgb[2])):
                        mask = ImageChops.multiply(mask, image.getchannel(channel).point([255 if i == component else 0 for i in range(256)]))
                    image.putalpha(ImageChops.subtract(image.getchannel('A'), mask))
                output = io.BytesIO()
                image.save(output, format='PNG', optimize=False)
        except (UnidentifiedImageError, OSError, Image.DecompressionBombError) as exc:
            raise ValueError(f'{owner}: invalid raster image: {exc}') from exc
        value = {'width': width, 'height': height, 'bytes': output.getvalue(), 'source': name}
        self.images[key] = value
        if baked is not None:
            value['bake'] = baked['bake']
        return value

    def merge_properties(self, base, overrides):
        def members(first, second):
            value = self.clone(first)
            for key, item in second.items():
                value[key] = members(value[key], item) if isinstance(value.get(key), dict) and isinstance(item, dict) else self.clone(item)
            return value
        result = {prop['name']: self.clone(prop) for prop in base}
        for prop in overrides:
            previous = result.get(prop['name'])
            if previous and previous.get('type') == prop.get('type') == 'class':
                prop = {**prop, 'value': members(previous.get('value', {}), prop.get('value', {}))}
            result[prop['name']] = prop
        return list(result.values())

    def resolve_object(self, obj, owner):
        require(isinstance(obj, dict), f'{owner}: expected an object record')
        obj = self.clone(obj)
        if 'template' in obj:
            self.template_instances += 1
            require(self.template_instances <= LIMITS['template_instances'], 'template instance count exceeds resource cap')
            path = self.reference(owner, obj['template'])
            require(path not in self.active_templates, f'{owner}: cyclic object template {path}')
            require(len(self.active_templates) < LIMITS['depth'], 'template nesting exceeds resource cap')
            self.active_templates.add(path)
            try:
                template = self.document(path, 'template')
                require(isinstance(template.get('object'), dict), f'{path}: template requires one object')
                base = self.resolve_object(template['object'], path)
                shapes = ('point', 'ellipse', 'capsule', 'polygon', 'polyline', 'text', 'gid')
                if any(key in obj for key in shapes):
                    for key in (*shapes, '_template_tileset', '_template_firstgid'):
                        base.pop(key, None)
                if 'gid' in base and 'gid' not in obj and '_template_tileset' not in base:
                    reference = template.get('tileset')
                    require(reference and 'source' in reference, f'{path}: tile template requires external tileset')
                    base['_template_tileset'] = self.relative(self.reference(path, reference['source']))
                    base['_template_firstgid'] = reference.get('firstgid', 1)
                inherited = self.merge_properties(base.get('properties', []), self.properties(obj, owner))
                obj = {**base, **obj, 'properties': inherited}
            finally:
                self.active_templates.remove(path)
        if 'template' not in obj:
            self.properties(obj, owner)
        return obj

    def tileset(self, reference, path):
        require(isinstance(reference, dict), f'{path}: expected a tileset reference object')
        first = integer(reference.get('firstgid'), 'tileset firstgid', 1, 268435455)
        owner = self.reference(path, reference['source']) if 'source' in reference else path
        require(owner.suffix.lower() in ('.tsx', '.tsj', '.tmx', '.tmj'), f'{owner}: expected Tiled tileset source')
        tileset = self.document(owner, 'tileset') if owner != path else self.clone(reference)
        tileset['_owner'] = self.relative(owner)
        tileset['firstgid'] = first
        self.properties(tileset, owner)
        for terrain in tileset.get('terrains', []):
            self.properties(terrain, owner)
        for wang in tileset.get('wangsets', []):
            self.properties(wang, owner)
            for key in ('colors', 'cornercolors', 'edgecolors'):
                for definition in wang.get(key, []):
                    self.properties(definition, owner)
        tiles = tileset.get('tiles', [])
        require(isinstance(tiles, (list, dict)), f'{owner}: expected tiles array')
        if isinstance(tiles, dict):
            tiles = [{'id': integer(key, 'legacy tile ID', 0), **value} for key, value in tiles.items()]
        require(all(isinstance(tile, dict) and 'id' in tile for tile in tiles), f'{owner}: invalid tile definition')
        by_id = {t['id']: t for t in tiles}
        require(len(by_id) == len(tiles), f'{owner}: duplicate tile ID')
        for key, value in tileset.get('tileproperties', {}).items():
            local = integer(key, 'legacy tile property ID', 0)
            tile = by_id.setdefault(local, {'id': local})
            tile['properties'] = value
            tile['propertytypes'] = tileset.get('tilepropertytypes', {}).get(key, {})
        tileset['tiles'] = list(by_id.values())
        for tile in tileset['tiles']:
            integer(tile['id'], 'local tile ID', 0, 268435454)
            self.properties(tile, owner)
            if 'objectgroup' in tile:
                self.properties(tile['objectgroup'], owner)
                tile['objectgroup']['objects'] = [self.resolve_object(obj, owner) for obj in tile['objectgroup'].get('objects', [])]
        return tileset

    def scan_images(self, value, owner):
        """Resolve only asset image fields, never similarly named user metadata."""
        if value.get('_owner'):
            owner = self.project / value['_owner']
        if isinstance(value.get('image'), str):
            path = self.reference(owner, value['image'])
            self.read_bytes(path)
            if path.suffix.lower() in ('.svg', '.svgz'):
                acknowledged = self.baker.acknowledge_fonts
                self.baker.acknowledge_fonts = True
                try:
                    self.baker.svg_dependencies(path)
                finally:
                    self.baker.acknowledge_fonts = acknowledged
        for key in ('tilesets', 'tiles', 'layers'):
            for child in value.get(key, []):
                self.scan_images(child, owner)

    def load(self, source):
        path = self.reference(self.project / '_project_', source)
        require(path.suffix.lower() in ('.tmx', '.tmj'), 'expected .tmx or .tmj map source')
        root = self.document(path, 'map')
        require(root.get('orientation') in ORIENTATIONS, f'{path}: unsupported orientation {root.get("orientation")!r}')
        for dimension in ('tilewidth', 'tileheight'):
            root[dimension] = integer(root.get(dimension), f'{path}: {dimension}', 1, 65535)
        for dimension in ('width', 'height'):
            root[dimension] = integer(root.get(dimension, 0), f'{path}: {dimension}', 0, 2147483647)
        require(root.get('renderorder', 'right-down') in ('right-down', 'right-up', 'left-down', 'left-up'), 'invalid render order')
        if root['orientation'] in ('staggered', 'hexagonal'):
            require(root.get('staggeraxis') in ('x', 'y') and root.get('staggerindex') in ('odd', 'even'), 'invalid stagger axis/index')
        if root['orientation'] == 'hexagonal':
            side = integer(root.get('hexsidelength', 0), 'hex side length', 0, 65535)
            require(side <= root['tilewidth' if root['staggeraxis'] == 'x' else 'tileheight'], 'hex side exceeds cell extent')
        self.properties(root, path)
        references = root.get('tilesets', [])
        require(isinstance(references, list) and len(references) <= 4096, 'tileset reference count exceeds resource cap')
        tilesets = [self.tileset(reference, path) for reference in references]
        tilesets.sort(key=lambda t: t['firstgid'])
        require(len({t['firstgid'] for t in tilesets}) == len(tilesets), 'duplicate tileset firstgid')
        root['tilesets'] = tilesets
        ids = set()
        object_ids = set()

        def visit(layers, depth=0):
            require(depth <= LIMITS['depth'], 'layer nesting exceeds resource cap')
            for layer in layers:
                require(isinstance(layer, dict), f'{path}: expected a layer object')
                kind = layer.get('type')
                require(kind in LAYERS.values(), f'{path}: unsupported layer kind {kind!r}')
                layer_id = integer(layer.get('id', 0), 'layer ID', 0, 4294967295)
                if layer_id:
                    require(layer_id not in ids, 'duplicate layer ID')
                    ids.add(layer_id)
                self.properties(layer, path)
                for key in ('visible', 'locked', 'repeatx', 'repeaty'):
                    require(key not in layer or type(layer[key]) is bool, f'{path}: layer {key} requires bool')
                opacity = number(layer.get('opacity', 1), 'layer opacity')
                require(0 <= opacity <= 1, 'layer opacity outside [0,1]')
                require(layer.get('mode', 'normal') in BLENDS, f'unsupported layer blend {layer.get("mode")!r}')
                if kind == 'group':
                    visit(layer.get('layers', []), depth + 1)
                elif kind == 'tilelayer':
                    if 'chunks' in layer:
                        require(root.get('infinite', False), 'chunks require infinite map')
                        rectangles = []
                        self.chunks += len(layer['chunks'])
                        require(self.chunks <= LIMITS['chunks'], 'chunk count exceeds resource cap')
                        for chunk in layer['chunks']:
                            width = integer(chunk.get('width'), 'chunk width', 1, 65535)
                            height = integer(chunk.get('height'), 'chunk height', 1, 65535)
                            x, y = integer(chunk.get('x'), 'chunk x'), integer(chunk.get('y'), 'chunk y')
                            require(x + width <= 2147483647 and y + height <= 2147483647, 'chunk extent overflow')
                            require(not any(x < rx + rw and rx < x + width and y < ry + rh and ry < y + height
                                            for rx, ry, rw, rh in rectangles), 'overlapping infinite chunks')
                            rectangles.append((x, y, width, height))
                            chunk['data'] = self.tile_data(chunk, width * height, path, layer.get('encoding'), layer.get('compression'))
                    else:
                        width = integer(layer.get('width', root['width']), 'layer width', 0)
                        height = integer(layer.get('height', root['height']), 'layer height', 0)
                        layer['data'] = self.tile_data(layer, width * height, path)
                elif kind == 'objectgroup':
                    objects = []
                    for obj in layer.get('objects', []):
                        obj = self.resolve_object(obj, path)
                        oid = integer(obj.get('id', 0), 'object ID', 0, 4294967295)
                        require(not oid or oid not in object_ids, 'duplicate object ID')
                        object_ids.add(oid)
                        objects.append(obj)
                    layer['objects'] = objects
        visit(root.get('layers', []))
        # Templates can introduce external tilesets not used by map cells.
        def template_sets(layers):
            for layer in layers:
                yield from (obj['_template_tileset'] for obj in layer.get('objects', []) if '_template_tileset' in obj)
                yield from template_sets(layer.get('layers', []))
        for name in dict.fromkeys(template_sets(root.get('layers', []))):
            if any(t['_owner'] == name for t in tilesets):
                continue
            next_gid = max((t['firstgid'] + max([t.get('tilecount', 0) - 1] + [v['id'] for v in t['tiles']]) + 1 for t in tilesets), default=1)
            tilesets.append(self.tileset({'firstgid': next_gid, 'source': name}, self.project / '_project_'))
            require(len(tilesets) <= 4096, 'tileset count exceeds resource cap')
        return root, path
