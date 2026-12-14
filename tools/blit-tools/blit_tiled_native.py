"""Compile decoded host assets to the SDK's serialization-independent BTMPv3."""

import hashlib
import struct

from blit_tiled_reader import LIMITS, ORIENTATIONS, integer, json_bytes, number, require


def color(value, default=0xffffffff):
    if value is None:
        return default
    value = value.lstrip('#')
    require(len(value) in (6, 8) and all(c in '0123456789abcdefABCDEF' for c in value), 'invalid color')
    if len(value) == 6:
        return int(value + 'ff', 16)
    return int(value[2:] + value[:2], 16)


def text(value):
    raw = value.encode('utf-8') if isinstance(value, str) else json_bytes(value)
    require(len(raw) <= 4 * 1024 * 1024, 'native metadata/text exceeds 4 MiB resource cap')
    return struct.pack('<I', len(raw)) + raw


def rect(value):
    return struct.pack('<4i', *value)


class Compiler:
    def __init__(self, reader, root, owner, flags):
        self.reader, self.root, self.owner = reader, root, owner
        self.flags = dict(flags)
        self.outputs = {}
        self.tilesets = []
        self.gids = {}
        self.source_sets = {}
        self.layers = []
        self.objects = []
        self.flag_values = {}
        self.tile_metadata = {}
        self.draw_art = {}
        self.nonvisual_refs = set()

    def asset(self, suffix, content):
        name = 'generated/tiled/' + hashlib.sha256(content).hexdigest()[:32] + suffix
        require(name not in self.outputs or self.outputs[name] == content, 'asset digest collision')
        if name not in self.outputs:
            self.reader.reserve_materialization((0, len(content)))
        self.outputs[name] = content
        return name

    def page(self, image):
        require(0 < image['width'] <= 65535 and 0 < image['height'] <= 65535,
                f'{image["source"]}: native page axis resource limit is 65535 pixels; resize or split the source image')
        page = {'image': self.asset('.png', image['bytes']), 'width': image['width'], 'height': image['height']}
        if 'bake' in image:
            provenance = {**image['bake'], 'image': page['image']}
            if provenance not in self.reader.baker.assets:
                self.reader.baker.assets.append(provenance)
        return page

    def terrains(self, source, mapping):
        result = []
        owner = self.reader.project / source['_owner']

        def local(value, empty=False):
            value = integer(value, 'terrain tile ID', -1 if empty else 0, 268435454)
            if empty and value == -1:
                return 0
            require(value in mapping, f'{owner}: terrain references undefined tile {value}')
            return mapping[value]

        for index, original in enumerate(source.get('wangsets', [])):
            item = self.reader.clone(original)
            modern = item.get('colors', [])
            corners, edges = item.get('cornercolors', []), item.get('edgecolors', [])
            require(not (modern and (corners or edges)), 'cannot mix legacy/current Wang colors')
            kind = item.get('type', 'mixed' if corners and edges else 'corner' if corners else 'edge' if edges else None)
            require(kind in ('corner', 'edge', 'mixed'), 'unsupported or missing Wang type')
            colors, legacy = [], {'corner': [0], 'edge': [0]}
            definitions = [(None, c) for c in modern] if modern else [('corner', c) for c in corners] + [('edge', c) for c in edges]
            for table, entry in definitions:
                rgb = entry.get('color', '#000000')
                rgba = color(rgb)
                if rgba & 255 != 255:
                    self.reader.diagnostic('wang-editor-alpha', owner, 'Wang editor swatch alpha retained in metadata; native terrain swatches display its RGB. Tile art transparency is unchanged.')
                converted = {'name': entry.get('name') or f'Color {len(colors) + 1}',
                             'color': '#' + f'{rgba >> 8:06x}', 'cell': local(entry.get('tile', -1), True)}
                if table and converted in colors:
                    color_id = colors.index(converted) + 1
                else:
                    colors.append(converted)
                    color_id = len(colors)
                if table:
                    legacy[table].append(color_id)
            require(len(colors) <= 255, 'Wang set exceeds 255-color legacy/native limit')
            tiles, seen = [], set()
            for assignment in item.get('wangtiles', []):
                cell = local(assignment.get('tileid'))
                require(cell not in seen, 'duplicate Wang tile assignment')
                seen.add(cell)
                signature = assignment.get('wangid')
                if isinstance(signature, str):
                    if signature.startswith('0x'):
                        packed = int(signature, 16)
                        signature = [(packed >> (4 * slot)) & 15 for slot in range(8)]
                    else:
                        signature = [integer(v.strip(), 'Wang color index', 0, 255) for v in signature.split(',')]
                elif isinstance(signature, int):
                    signature = [(signature >> (4 * slot)) & 15 for slot in range(8)]
                require(isinstance(signature, list) and len(signature) == 8, 'wangid needs exactly eight color indexes')
                converted = []
                for slot, value in enumerate(signature):
                    value = integer(value, 'Wang color index', 0, 255)
                    if not modern:
                        table = legacy['corner' if slot % 2 else 'edge']
                        require(value < len(table), 'Wang ID references undefined legacy color')
                        value = table[value]
                    require(value <= len(colors), 'Wang ID references undefined color')
                    require(kind == 'mixed' or slot % 2 == (1 if kind == 'corner' else 0) or not value,
                            'Wang ID uses inactive corner/edge slot')
                    converted.append(value)
                # Older files could assign transformed tiles. Materialize the signature
                # in the untransformed tile's edge/corner coordinate system.
                coordinates = ((0, -1), (1, -1), (1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1))
                signature = converted
                converted = []
                for x, y in coordinates:
                    if assignment.get('dflip'):
                        x, y = y, x
                    if assignment.get('hflip'):
                        x = -x
                    if assignment.get('vflip'):
                        y = -y
                    converted.append(signature[coordinates.index((x, y))])
                tiles.append({'cell': cell, 'colors': converted})
            result.append({'name': item.get('name') or f'Wang set {index + 1}', 'kind': kind,
                           'cell': local(item.get('tile', -1), True), 'colors': colors, 'tiles': tiles})
        old = source.get('terrains', [])
        if old:
            colors = [{'name': t.get('name') or f'Terrain {i + 1}', 'color': '#808080',
                       'cell': local(t.get('tile', -1), True)} for i, t in enumerate(old)]
            require(len(colors) <= 255, 'legacy terrain exceeds color limit')
            tiles = []
            for tile in source['tiles']:
                if 'terrain' not in tile:
                    continue
                values = tile['terrain']
                if isinstance(values, str):
                    values = [int(v) if v else -1 for v in values.split(',')]
                require(len(values) == 4, 'legacy terrain requires four corners')
                values = [integer(v, 'terrain corner', -1, len(colors) - 1) + 1 for v in values]
                tiles.append({'cell': local(tile['id']), 'colors': [0, values[1], 0, values[3], 0, values[2], 0, values[0]]})
            result.append({'name': 'Legacy terrain', 'kind': 'corner', 'cell': 0, 'colors': colors, 'tiles': tiles})
        def unique_names(items):
            used = set()
            for item in items:
                original, suffix = item['name'], 2
                while item['name'] in used:
                    item['name'] = f'{original} ({suffix})'
                    suffix += 1
                used.add(item['name'])
        unique_names(result)
        for terrain in result:
            unique_names(terrain['colors'])
        return result

    def compile_tilesets(self):
        next_ref = 1
        for set_index, source in enumerate(self.root['tilesets']):
            owner = self.reader.project / source['_owner']
            width = integer(source.get('tilewidth', 0), 'tileset tilewidth', 0, 65535)
            height = integer(source.get('tileheight', 0), 'tileset tileheight', 0, 65535)
            spacing = integer(source.get('spacing', 0), 'tileset spacing', 0, 65535)
            margin = integer(source.get('margin', 0), 'tileset margin', 0, 65535)
            count = integer(source.get('tilecount', 0), 'tileset tilecount', 0, LIMITS['tiles'])
            columns = integer(source.get('columns', 0), 'tileset columns', 0, LIMITS['tiles'])
            base_image = self.reader.image(source, owner)
            pages = []
            art = {}
            defined = {t['id']: t for t in source['tiles']}
            if base_image:
                require(width and height, 'atlas tile dimensions must be positive')
                available_columns = (base_image['width'] - 2 * margin + spacing) // (width + spacing)
                available_rows = (base_image['height'] - 2 * margin + spacing) // (height + spacing)
                columns = columns or available_columns
                require(columns > 0 and columns <= available_columns and available_rows > 0, 'atlas geometry does not fit image')
                count = count or columns * available_rows
                require(count <= columns * available_rows, 'atlas tilecount exceeds image geometry')
                local_ids = list(range(count))
                require(all(i < count for i in defined), 'atlas tile ID exceeds tilecount')
                pages.append(self.page(base_image))
                for local in local_ids:
                    art[str(local + 1)] = {'page': 0, 'source': [(local % columns) * (width + spacing) + margin,
                                                                    (local // columns) * (height + spacing) + margin, width, height]}
            else:
                local_ids = sorted(defined)
                require(count in (0, len(local_ids)), 'image collection tilecount disagrees with tile definitions')
            require(next_ref + len(local_ids) <= LIMITS['tiles'] + 1, 'native tile count exceeds resource cap')
            mapping = {local: index + 1 for index, local in enumerate(local_ids)}
            source['_local_mapping'] = mapping
            source['_first_ref'] = next_ref
            self.source_sets.setdefault(source['_owner'], []).append(source)
            offset = source.get('tileoffset', {})
            offset = [integer(offset.get('x', 0), 'tile offset x'), integer(offset.get('y', 0), 'tile offset y')]
            property_names = set(self.flags)
            assignments, animations = {}, []
            for local in local_ids:
                tile = defined.get(local, {'id': local})
                native = mapping[local]
                image = self.reader.image(tile, owner)
                if image:
                    page = self.page(image)
                    if page not in pages:
                        pages.append(page)
                    x, y = integer(tile.get('x', 0), 'tile subrect x', 0), integer(tile.get('y', 0), 'tile subrect y', 0)
                    w = integer(tile.get('width', image['width']), 'tile subrect width', 1, 65535)
                    h = integer(tile.get('height', image['height']), 'tile subrect height', 1, 65535)
                    require(x + w <= image['width'] and y + h <= image['height'], 'tile subrect exceeds image')
                    art[str(native)] = {'page': pages.index(page), 'source': [x, y, w, h]}
                elif base_image and any(key in tile for key in ('x', 'y', 'width', 'height')):
                    original_rect = art[str(native)]['source']
                    x = integer(tile.get('x', original_rect[0]), 'tile subrect x', 0)
                    y = integer(tile.get('y', original_rect[1]), 'tile subrect y', 0)
                    w = integer(tile.get('width', original_rect[2]), 'tile subrect width', 1, 65535)
                    h = integer(tile.get('height', original_rect[3]), 'tile subrect height', 1, 65535)
                    require(x + w <= base_image['width'] and y + h <= base_image['height'], 'tile subrect exceeds atlas image')
                    art[str(native)]['source'] = [x, y, w, h]
                probability = number(tile.get('probability', 1), 'tile probability')
                require(probability >= 0, 'negative tile probability')
                entry = art.get(str(native))
                if entry is not None:
                    entry['probability'] = probability
                    entry['metadata'] = {k: v for k, v in tile.items() if not k.startswith('_')}
                flags = 0
                for prop in tile.get('properties', []):
                    if prop['type'] == 'bool':
                        property_names.add(prop['name'])
                        if prop['value']:
                            assignments.setdefault(str(native), {})[prop['name']] = True
                            if prop['name'] in self.flags:
                                flags |= 1 << self.flags[prop['name']]
                if flags:
                    self.flag_values[next_ref + native - 1] = flags
                animation = tile.get('animation', [])
                if animation:
                    require(len(animation) <= 1024, 'animation exceeds 1024 frames')
                    frames = []
                    for frame in animation:
                        frame_id = integer(frame.get('tileid'), 'animation frame tile', 0, 268435454)
                        require(frame_id in mapping, 'animation frame references undefined tile')
                        frames.append({'cell': mapping[frame_id], 'duration_ms': integer(frame.get('duration'), 'animation duration', 1, 4294967295)})
                    animations.append({'name': f'tile_{local}', 'cell': native, 'frames': frames})
                gid = source['firstgid'] + local
                require(gid <= 268435455, 'tileset GIDs overlap transform flags')
                require(gid not in self.gids, 'overlapping tileset GID ranges')
                self.gids[gid] = next_ref + native - 1
                self.tile_metadata[next_ref + native - 1] = tile
            width = width or max((a['source'][2] for a in art.values()), default=0)
            height = height or max((a['source'][3] for a in art.values()), default=0)
            require(not pages or width > 0 and height > 0, 'invalid image collection dimensions')
            clips = {clip['cell']: clip for clip in animations}
            for native in mapping.values():
                clip = clips.get(native)
                if clip is not None:
                    candidates = [art.get(str(frame['cell'])) for frame in clip['frames']]
                    if any(entry is None for entry in candidates):
                        self.nonvisual_refs.add(next_ref + native - 1)
                    first_art = next((entry for entry in candidates if entry is not None), None)
                else:
                    first_art = art.get(str(native))
                    if first_art is None:
                        self.nonvisual_refs.add(next_ref + native - 1)
                if first_art is not None:
                    self.draw_art[next_ref + native - 1] = first_art
            rendersize, fill = source.get('tilerendersize', 'tile'), source.get('fillmode', 'stretch')
            require(rendersize in ('tile', 'grid') and fill in ('stretch', 'preserve-aspect-fit'), 'invalid tileset render size/fill mode')
            alignment = source.get('objectalignment', 'unspecified')
            require(alignment in ('unspecified', 'topleft', 'top', 'topright', 'left', 'center', 'right', 'bottomleft', 'bottom', 'bottomright'), 'invalid tile object alignment')
            descriptor = {'version': 2, 'tile_width': width, 'tile_height': height, 'spacing': spacing, 'margin': margin,
                          'tile_offset': offset, 'pages': pages, 'tile_art': art,
                          'properties': sorted(property_names), 'tiles': assignments,
                          'animations': animations, 'terrains': self.terrains(source, mapping),
                          'render_size': rendersize, 'fill_mode': fill, 'object_alignment': alignment,
                          'metadata': {k: v for k, v in source.items() if not k.startswith('_')}}
            descriptor['tile_metadata'] = {str(mapping[local]): {k: v for k, v in tile.items() if not k.startswith('_')}
                                           for local, tile in defined.items()}
            if pages:
                descriptor['image'] = pages[0]['image']
                descriptor['tile_size'] = width
            descriptor_name = self.asset('.tileset.json', json_bytes(descriptor))
            self.tilesets.append({'first_ref': next_ref if local_ids else 0, 'tile_count': len(local_ids), 'source': descriptor_name,
                                  'metadata': {'name': source.get('name', ''), 'source': source['_owner']},
                                  'descriptor': descriptor})
            next_ref += len(local_ids)

    def tile(self, gid):
        gid = integer(gid, 'tile GID', 0, 4294967295)
        raw = gid & 0x0fffffff
        if raw == 0:
            require(gid == 0, 'transform on an empty tile')
            return 0, 0
        require(raw in self.gids, f'tile GID {raw} references undefined tile')
        if self.gids[raw] in self.nonvisual_refs:
            self.reader.diagnostic('nonvisual-tile-art', self.owner,
                                   'A known tile or animation frame has no image. Its native cell/reference/properties are retained and it draws no art; Tiled\'s red missing-image authoring marker is not exported as game artwork. Undefined IDs and missing declared image files remain errors.')
        # Both formats apply diagonal/rotation before H/V reflections. The
        # inverse texture sampler's reversed operation order is not a different
        # forward transform. Bit29 is ignored outside hexagonal maps.
        transform = gid >> 29
        if self.root['orientation'] == 'hexagonal' and gid & 0x10000000:
            transform |= 8
        return self.gids[raw], transform

    def object(self, original):
        obj = self.reader.clone(original)
        x, y = number(obj.get('x', 0), 'object x'), number(obj.get('y', 0), 'object y')
        if self.root['orientation'] == 'isometric':
            x *= self.root['tilewidth'] / self.root['tileheight']
        obj.update(x=x, y=y)
        obj['shape'] = next((name for name in ('point', 'ellipse', 'capsule', 'polygon', 'polyline', 'text') if obj.get(name)), 'rectangle')
        if 'gid' in obj:
            gid = integer(obj['gid'], 'tile object GID', 0, 4294967295)
            if '_template_tileset' in obj:
                sets = self.source_sets.get(obj['_template_tileset'], [])
                require(len(sets) == 1, 'template tileset must occur exactly once in map tilesets')
                source = sets[0]
                gid = ((gid & 0x0fffffff) - obj['_template_firstgid'] + source['firstgid']) | (gid & 0xf0000000)
            obj['tile_ref'], obj['transform'] = self.tile(gid)
            obj['shape'] = 'tile'
            tileset = next(t for t in self.tilesets if t['first_ref'] <= obj['tile_ref'] < t['first_ref'] + t['tile_count'])
            descriptor = tileset['descriptor']
            tile_art = self.draw_art.get(obj['tile_ref'])
            art = tile_art['source'] if tile_art is not None else [0, 0, descriptor['tile_width'], descriptor['tile_height']]
            tile_metadata = self.tile_metadata[obj['tile_ref']]
            obj['properties'] = self.reader.merge_properties(tile_metadata.get('properties', []), obj.get('properties', []))
            if not (obj.get('class') or obj.get('type')):
                obj['type'] = tile_metadata.get('class') or tile_metadata.get('type', '')
            obj['width'] = obj.get('width') or art[2]
            obj['height'] = obj.get('height') or art[3]
            obj['alignment'] = descriptor['object_alignment']
            if obj['alignment'] == 'unspecified':
                obj['alignment'] = 'bottom' if self.root['orientation'] == 'isometric' else 'bottomleft'
        obj.setdefault('visible', True)
        require(type(obj['visible']) is bool, 'object visible requires a bool')
        obj['opacity'] = number(obj.get('opacity', 1), 'object opacity')
        require(0 <= obj['opacity'] <= 1, 'object opacity outside [0,1]')
        for key in ('width', 'height', 'rotation'):
            obj[key] = number(obj.get(key, 0), f'object {key}')
        require(obj['width'] >= 0 and obj['height'] >= 0, 'negative object size')
        if self.root['orientation'] == 'isometric' and obj['shape'] not in ('tile', 'text'):
            ratio = self.root['tilewidth'] / self.root['tileheight']
            obj['width'] *= ratio
            for key in ('polygon', 'polyline'):
                if key in obj:
                    obj[key] = [{'x': number(point['x'], 'point x') * ratio, 'y': number(point['y'], 'point y')} for point in obj[key]]
        if obj['shape'] == 'text':
            baked = self.reader.baker.text(obj, self.owner)
            obj.update(shape='image', image=self.page(baked)['image'], width=baked['width'], height=baked['height'],
                       alignment='topleft', source_object=self.reader.clone(original), bake=baked['bake'])
        return {k: v for k, v in obj.items() if not k.startswith('_') and k not in ('gid', 'template')}

    def compile_layers(self, layers, parent=-1):
        for layer in layers:
            index = len(self.layers)
            require(index < 4096, 'native layer count exceeds 4096')
            metadata = {k: v for k, v in layer.items() if k not in ('data', 'chunks', 'layers', 'objects', 'image_metadata')}
            kind = layer['type']
            dense, chunks = [], []
            if kind == 'tilelayer':
                if 'chunks' in layer:
                    source_chunks = layer['chunks']
                else:
                    source_chunks = [{'x': layer.get('x', 0), 'y': layer.get('y', 0),
                                      'width': layer.get('width', self.root['width']),
                                      'height': layer.get('height', self.root['height']), 'data': layer['data']}]
                for chunk in source_chunks:
                    cells = [self.tile(gid) for gid in chunk['data']]
                    bounds = [int(chunk.get('x', 0)), int(chunk.get('y', 0)), chunk['width'], chunk['height']]
                    if not self.root.get('infinite') and len(source_chunks) == 1 and bounds == [0, 0, self.root['width'], self.root['height']]:
                        dense = cells
                    elif cells:
                        chunks.append((bounds, cells))
            elif kind == 'imagelayer':
                image = self.reader.image(layer, self.owner)
                if image:
                    metadata.update(image=self.page(image)['image'], repeat_x=layer.get('repeatx', False),
                                    repeat_y=layer.get('repeaty', False), x=layer.get('x', 0), y=layer.get('y', 0))
            elif kind == 'objectgroup':
                metadata['draw_order'] = layer.get('draworder', 'topdown')
                require(metadata['draw_order'] in ('topdown', 'index'), 'invalid object draw order')
                metadata['objects'] = [self.object(obj) for obj in layer.get('objects', [])]
                self.objects.extend(metadata['objects'])
                self.reader.diagnostic('object-metadata', self.owner,
                                       'Object shapes/classes/properties are asset metadata, not automatic game entities or physics. Tile objects are visual assets; schema-mapped objects create explicit scene entities.')
            item = {'key': f'layer_{index}', 'name': layer.get('name', ''), 'parent': parent,
                    'kind': kind, 'visible': layer.get('visible', True), 'locked': layer.get('locked', False),
                    'opacity': number(layer.get('opacity', 1), 'layer opacity'),
                    'offset': [number(layer.get('offsetx', 0), 'layer offset x'), number(layer.get('offsety', 0), 'layer offset y')],
                    'parallax': [number(layer.get('parallaxx', 1), 'parallax x'), number(layer.get('parallaxy', 1), 'parallax y')],
                    'tint': color(layer.get('tintcolor')), 'blend': layer.get('mode', 'normal'),
                    'metadata': metadata, 'dense': dense, 'chunks': chunks}
            self.layers.append(item)
            if kind == 'group':
                self.compile_layers(layer.get('layers', []), index)

    def compile(self, schema_hash):
        self.compile_tilesets()
        self.compile_layers(self.root.get('layers', []))
        root = self.root
        bounds = [0, 0, root['width'], root['height']]
        if root.get('infinite'):
            rectangles = [bounds for layer in self.layers for bounds, _ in layer['chunks']]
            if rectangles:
                x, y = min(r[0] for r in rectangles), min(r[1] for r in rectangles)
                right, bottom = max(r[0] + r[2] for r in rectangles), max(r[1] + r[3] for r in rectangles)
                require(right - x <= 2147483647 and bottom - y <= 2147483647, 'sparse map bounds exceed signed cell range')
                bounds = [x, y, right - x, bottom - y]
        origin = [root['height'] * root['tilewidth'] // 2, 0] if root['orientation'] == 'isometric' else [0, 0]
        metadata = {'source': self.reader.relative(self.owner), 'render_order': root.get('renderorder', 'right-down'),
                    'parallax_origin_x': number(root.get('parallaxoriginx', 0), 'parallax origin x'),
                    'parallax_origin_y': number(root.get('parallaxoriginy', 0), 'parallax origin y'),
                    'background': root.get('backgroundcolor', '#00000000'), 'properties': root.get('properties', []),
                    'source_documents': self.reader.sources, 'diagnostics': self.reader.diagnostics}
        order = ('right-down', 'right-up', 'left-down', 'left-up').index(root.get('renderorder', 'right-down'))
        packed = bytearray(struct.pack('<4sHH', b'BTMP', 3, order))
        packed.extend(rect(bounds))
        packed.extend(struct.pack('<IIBBBBIiiff', root['tilewidth'], root['tileheight'], ORIENTATIONS.index(root['orientation']),
                                  0 if root.get('staggeraxis', 'y') == 'x' else 1,
                                  1 if root.get('staggerindex', 'odd') == 'odd' else 0, bool(root.get('infinite', False)),
                                  root.get('hexsidelength', 0), *origin,
                                  number(root.get('skewx', 0), 'skewx'), number(root.get('skewy', 0), 'skewy')))
        packed.extend(text(metadata))
        packed.extend(struct.pack('<I', len(self.tilesets)))
        for tileset in self.tilesets:
            packed.extend(struct.pack('<II', tileset['first_ref'], tileset['tile_count']))
            packed.extend(text(tileset['source']) + text(tileset['metadata']))
        packed.extend(struct.pack('<I', len(self.layers)))
        for index, layer in enumerate(self.layers):
            packed.extend(text(layer['key']) + text(layer['name']))
            packed.extend(struct.pack('<iiBBBB5fI', len(self.layers) - index, layer['parent'],
                                      ('tilelayer', 'imagelayer', 'objectgroup', 'group').index(layer['kind']),
                                      layer['visible'], layer['locked'], 0, layer['opacity'],
                                      *layer['offset'], *layer['parallax'], layer['tint']))
            packed.extend(text(layer['blend']) + text(layer['metadata']))
            packed.extend(struct.pack('<I', len(layer['dense'])))
            self.pack_cells(packed, layer['dense'])
            packed.extend(struct.pack('<I', len(layer['chunks'])))
            for chunk_bounds, cells in layer['chunks']:
                packed.extend(rect(chunk_bounds))
                self.pack_cells(packed, cells)
        require(len(packed) <= 64 * 1024 * 1024, 'native map exceeds 64 MiB cap')
        props = struct.pack('<4sQI', b'BTP2', schema_hash, len(self.flag_values)) + b''.join(
            struct.pack('<II', key, value) for key, value in sorted(self.flag_values.items()))
        association = {'version': 3, 'tilesets': [{k: v for k, v in t.items() if k != 'descriptor'} for t in self.tilesets],
                       'asset_files': sorted(self.reader.relative(path) for path in self.reader.file_assets)}
        return bytes(packed), props, association

    @staticmethod
    def pack_cells(output, cells):
        for ref, _ in cells:
            output.extend(struct.pack('<I', ref))
        output.extend(bytes(transform for _, transform in cells))
