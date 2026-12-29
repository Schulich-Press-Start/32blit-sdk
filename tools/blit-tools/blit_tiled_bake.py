"""Optional import-time Tiled rasterization. No vector or font runtime is added."""

import gzip
import hashlib
import io
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time
import xml.etree.ElementTree as ET

from defusedxml.ElementTree import fromstring
from defusedxml.common import DefusedXmlException
ET.register_namespace('', 'http://www.w3.org/2000/svg')
ET.register_namespace('xlink', 'http://www.w3.org/1999/xlink')
SVG_REFERENCE_LIMIT = 16384
SVG_NODE_LIMIT = 1000000


def resource_urls(value):
    position = 0
    lower = value.lower()
    while True:
        start = lower.find('url(', position)
        if start < 0:
            return
        end = value.find(')', start + 4)
        if end < 0:
            raise ValueError('malformed SVG resource url: missing closing parenthesis')
        yield value[start + 4:end].strip(' \t\r\n\'"')
        position = end + 1


def discover_rasterizer(explicit=None):
    if explicit is not None:
        path = Path(explicit).resolve()
        if not path.is_file():
            raise ValueError(f'Tiled rasterizer not found: {path}; install Tiled 1.12.2 and pass --rasterizer PATH')
        return path
    candidate = shutil.which('tmxrasterizer')
    if candidate:
        return Path(candidate).resolve()
    if os.name == 'nt':
        for variable in ('ProgramFiles', 'ProgramFiles(x86)'):
            if os.environ.get(variable):
                path = Path(os.environ[variable]) / 'Tiled/tmxrasterizer.exe'
                if path.is_file():
                    return path.resolve()
    return None


def redact_paths(text, places):
    """Replace each (path, label) in renderer output with its label. Diagnostics are stored in the
    project's import manifest, and Qt echoes the temporary bake files, the project and the renderer
    by absolute path. Either separator matches, and case does too on Windows."""
    flags = re.IGNORECASE if os.name == 'nt' else 0
    for path, label in places:
        for variant in {str(path), str(Path(path).resolve())}:
            parts = [re.escape(part) for part in re.split(r'[\\/]+', variant.rstrip('\\/')) if part]
            if parts:
                prefix = '' if variant[:1] not in '\\/' else r'[\\/]'
                text = re.sub(prefix + r'[\\/]+'.join(parts), label, text, flags=flags)
    return text


def rasterizer_dependencies(executable):
    paths = {Path(executable).resolve()}
    for pattern in ('libtiled*', 'Qt*Gui*', 'Qt*Svg*'):
        paths.update(path.resolve() for path in Path(executable).parent.glob(pattern) if path.is_file())
    return paths


class Baker:
    def __init__(self, reader, rasterizer=None, acknowledge_fonts=False):
        self.reader = reader
        self.explicit = rasterizer
        self.acknowledge_fonts = acknowledge_fonts
        self.executable = None
        self.identity = None
        self.version = None
        self.cache = {}
        self.assets = []
        self.started = None
        self.pixel_count = 0
        self.calls = 0
        self.svg_completed = {}
        self.svg_visits = 0
        self.svg_nodes = 0

    def prepare(self):
        if self.executable is not None:
            return
        self.executable = discover_rasterizer(self.explicit)
        if self.executable is None:
            raise ValueError('This asset requires import-time text/SVG baking. Install Tiled 1.12.2 (including tmxrasterizer) or pass --rasterizer PATH; no runtime vector/font substitute is used.')
        help_result = self.run(['--help'])
        if '--hide-object-layers' not in help_result.stdout or '--no-smoothing' not in help_result.stdout:
            raise ValueError(f'{self.executable}: missing required Tiled rasterizer capabilities; use Tiled 1.12.2')
        version_lines = (self.run(['--version']).stdout or '').strip().splitlines()
        self.version = version_lines[0] if version_lines else 'unknown'
        digest = hashlib.sha256()
        # Font matching is controlled by Qt and cannot be inferred from these
        # executable/library identities; normal manual import always rebakes.
        for dependency in sorted(rasterizer_dependencies(self.executable)):
            if dependency.is_file():
                with dependency.open('rb') as stream:
                    for block in iter(lambda: stream.read(1024 * 1024), b''):
                        digest.update(block)
                self.reader.host_dependencies.add(dependency)
        self.identity = digest.hexdigest()

    def run(self, args):
        environment = os.environ.copy()
        if os.name != 'nt' and not environment.get('DISPLAY') and not environment.get('WAYLAND_DISPLAY'):
            environment.setdefault('QT_QPA_PLATFORM', 'offscreen')
        try:
            result = subprocess.run([str(self.executable), *map(str, args)],
                                    stdin=subprocess.DEVNULL, capture_output=True, text=True,
                                    encoding='utf-8', errors='replace', timeout=10, env=environment,
                                    creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        except (OSError, subprocess.TimeoutExpired) as exc:
            raise ValueError(f'Tiled rasterizer failed: {exc}') from exc
        if result.returncode:
            raise ValueError(f'Tiled rasterizer failed ({result.returncode}): {(result.stderr or result.stdout)[-4096:]}')
        return result

    def font_warning(self, owner):
        if not self.acknowledge_fonts:
            raise ValueError('Text baking uses this host\'s actual Tiled/Qt font resolution. Inspect/install the original fonts, then pass --acknowledge-local-fonts and preview the imported result; font substitution cannot be detected by tmxrasterizer.')
        self.reader.diagnostic('host-font-resolution', owner,
                               'Text baked using the importing host Tiled/Qt font resolution; original-family/glyph fallback availability is not validated. Preview the baked result. Install/change fonts or renderer, then reimport to regenerate PNGs.')

    def svg_dependencies(self, path, active=None, raw=None):
        if self.started is None:
            self.started = time.monotonic()
        self.svg_visits += 1
        if self.svg_visits > SVG_REFERENCE_LIMIT or time.monotonic() - self.started > 60:
            raise ValueError('SVG dependency traversal exceeds resource cap')
        active = set() if active is None else active
        if path in active or len(active) >= 32:
            raise ValueError(f'{path}: cyclic or excessively nested SVG reference')
        validation_key = (path, hashlib.sha256(raw).digest() if raw is not None else None, self.acknowledge_fonts)
        if validation_key in self.svg_completed:
            return self.svg_completed[validation_key]
        active.add(path)
        raw = self.reader.read_bytes(path) if raw is None else raw
        self.reader.reserve_materialization((0, len(raw)))
        if path.suffix.lower() == '.svgz' or raw.startswith(b'\x1f\x8b'):
            try:
                with gzip.GzipFile(fileobj=io.BytesIO(raw)) as stream:
                    raw = stream.read(32 * 1024 * 1024 + 1)
            except OSError as exc:
                raise ValueError(f'{path}: malformed SVGZ: {exc}') from exc
            if len(raw) > 32 * 1024 * 1024:
                raise ValueError(f'{path}: SVGZ output exceeds resource cap')
        try:
            root = fromstring(raw, forbid_dtd=True, forbid_entities=True, forbid_external=True)
        except (DefusedXmlException, ET.ParseError) as exc:
            raise ValueError(f'{path}: unsafe or malformed SVG: {exc}') from exc
        if root.tag.rsplit('}', 1)[-1] != 'svg':
            raise ValueError(f'{path}: expected an SVG root')
        for key in ('width', 'height'):
            value = root.get(key, '')
            if value:
                match = re.fullmatch(r'\s*([0-9]+(?:\.[0-9]*)?)\s*(px|pt|pc|mm|cm|in|%)?\s*', value)
                if not match:
                    raise ValueError(f'{path}: SVG {key} must be a bounded absolute dimension')
                amount = float(match[1]) * {'in': 96, 'cm': 96 / 2.54, 'mm': 96 / 25.4, 'pt': 96 / 72, 'pc': 16}.get(match[2], 1)
                if amount <= 0 or amount > 4096:
                    raise ValueError(f'{path}: SVG dimensions exceed 4096px axis resource cap')
        if not root.get('width') or not root.get('height'):
            viewbox = root.get('viewBox', '').replace(',', ' ').split()
            if len(viewbox) == 4:
                try:
                    extents = [float(v) for v in viewbox]
                except ValueError:
                    raise ValueError(f'{path}: invalid SVG viewBox') from None
                if not all(math.isfinite(v) for v in extents) or not all(0 < v <= 4096 for v in extents[2:]):
                    raise ValueError(f'{path}: SVG natural viewport exceeds resource cap')
        node_count = sum(1 for _ in root.iter())
        self.svg_nodes += node_count
        if node_count > 100000 or self.svg_nodes > SVG_NODE_LIMIT:
            raise ValueError(f'{path}: aggregate SVG node count exceeds resource cap')
        for element in root.iter():
            if element.tag.rsplit('}', 1)[-1] in ('text', 'tspan', 'textPath'):
                self.font_warning(path)
            values = list(element.attrib.values()) + ([element.text] if element.text else [])
            refs = []
            for key, value in element.attrib.items():
                if key == '{http://www.w3.org/XML/1998/namespace}base':
                    raise ValueError(f'{path}: SVG xml:base is unsafe; use contained explicit resource references')
                if key.rsplit('}', 1)[-1] == 'href':
                    refs.append(value)
            for value in values:
                refs.extend(resource_urls(value))
                if '@import' in value.lower():
                    raise ValueError(f'{path}: SVG CSS imports are unsafe; embed styles/resources before import')
            for reference in refs:
                if not reference or reference.startswith('#'):
                    continue
                if reference.startswith('data:'):
                    # Embedded SVG images could contain their own external
                    # references. Restrict data URLs to self-contained rasters.
                    if not re.match(r'data:image/(?:png|jpeg|gif|webp);base64,', reference, re.I):
                        raise ValueError(f'{path}: only embedded raster data URLs are authorized')
                    continue
                dependency = self.reader.reference(path, reference.split('#', 1)[0])
                self.reader.read_bytes(dependency)
                if dependency.suffix.lower() in ('.svg', '.svgz'):
                    self.svg_dependencies(dependency, active)
        active.remove(path)
        self.svg_completed[validation_key] = raw
        return raw

    def render(self, document, owner, kind, key_data, expected_size=None, svg_payload=None):
        self.prepare()
        if self.started is None:
            self.started = time.monotonic()
        if self.calls >= 64 or time.monotonic() - self.started > 60:
            raise ValueError('rasterization exceeds 64 assets / 60 second import resource cap')
        request = json.dumps([key_data, self.identity], sort_keys=True, ensure_ascii=False).encode('utf-8')
        key = hashlib.sha256(request).hexdigest()
        if key in self.cache:
            return self.cache[key]
        self.calls += 1
        with tempfile.TemporaryDirectory(prefix='blit-tiled-bake-') as directory:
            directory = Path(directory)
            source, output = directory / 'bake.tmj', directory / 'bake.png'
            if svg_payload is not None:
                image_source = directory / 'image.svg'
                image_source.write_bytes(svg_payload)
                document['layers'][0]['image'] = image_source.as_posix()
            source.write_text(json.dumps(document, ensure_ascii=False), encoding='utf-8')
            result = self.run(['--no-smoothing', source, output])
            if not output.is_file() or output.stat().st_size > 32 * 1024 * 1024:
                raise ValueError('Tiled rasterizer did not produce a bounded PNG')
            from PIL import Image
            try:
                with Image.open(output) as image:
                    width, height = image.size
                    if image.format != 'PNG':
                        raise ValueError('Tiled rasterizer output is not PNG')
                    if width > 65535 or height > 65535:
                        raise ValueError('Tiled raster output exceeds the native page axis resource limit of 65535 pixels; resize or split the source asset')
                    if not width or not height or width * height > 16777216:
                        raise ValueError('Tiled raster output exceeds 16 Mi-pixel cap')
                    if expected_size is not None and (width, height) != expected_size:
                        raise ValueError(f'Tiled rasterizer returned unexpected canvas {(width, height)}, expected {expected_size}')
                    image.verify()
                with Image.open(output) as image:
                    image.load()
                    transparent = image.convert('RGBA').getchannel('A').getbbox() is None
                raw = output.read_bytes()
            except (OSError, SyntaxError, Image.DecompressionBombError) as exc:
                raise ValueError(f'Tiled rasterizer produced an incomplete or corrupt PNG: {exc}') from exc
            if transparent:
                self.reader.diagnostic('transparent-raster-output', owner,
                                       'Tiled produced a complete fully transparent PNG. This is valid for empty/whitespace/alpha-zero content; preview to confirm it matches the intended asset. No substitute image was generated.')
            self.pixel_count += width * height
            if self.pixel_count > 33554432:
                raise ValueError('aggregate baked pixels exceed 32 Mi-pixel cap')
        # Bake records travel with the project, so they name the renderer program and
        # version, never its host path; renderer_digest identifies the exact build.
        provenance = {'kind': kind, 'source': self.reader.relative(owner), 'renderer': self.executable.name,
                      'renderer_version': self.version, 'renderer_digest': self.identity,
                      'cache_key': hashlib.sha256(request + raw).hexdigest()}
        if kind == 'text':
            provenance['font_resolution'] = 'host Tiled/Qt'
        self.reader.diagnostic('import-rasterization', owner,
                               f'{kind} baked to a native PNG by {self.executable.name} ({self.version}); install the same Tiled/Qt build and fonts for reproducible reimports. Preview the imported asset; reimport after source/font/renderer changes.')
        if result.stderr.strip():
            message = redact_paths(result.stderr.strip(), [(directory, '<bake>'), (self.reader.project, '<project>'),
                                                           (self.executable.parent, '<renderer>')])
            self.reader.diagnostic('rasterizer-message', owner, message[-4096:])
        value = {'width': width, 'height': height, 'bytes': raw, 'source': self.reader.relative(owner), 'bake': provenance}
        self.cache[key] = value
        return value

    def svg(self, path, node, embedded=None):
        raw = self.svg_dependencies(path, raw=embedded)
        root = fromstring(raw, forbid_dtd=True, forbid_entities=True, forbid_external=True)
        def absolute(reference):
            if not reference or reference.startswith(('#', 'data:')):
                return reference
            filename, marker, fragment = reference.partition('#')
            return self.reader.reference(path, filename).as_posix() + (marker + fragment if marker else '')
        def urls(value):
            return re.sub(r'url\(([^)]+)\)', lambda match: 'url("' + absolute(match[1].strip(' \t\r\n\'"')) + '")', value, flags=re.I)
        for element in root.iter():
            for key, value in list(element.attrib.items()):
                element.set(key, absolute(value) if key.rsplit('}', 1)[-1] == 'href' else urls(value))
            if element.text:
                element.text = urls(element.text)
        payload = ET.tostring(root, encoding='utf-8')
        # A 1px empty map expands to the natural image-layer bounds in Tiled.
        # No tile flips/offsets/scales are baked into the source page.
        document = {'type': 'map', 'version': '1.12', 'orientation': 'orthogonal', 'width': 1, 'height': 1,
                    'tilewidth': 1, 'tileheight': 1, 'layers': [{'id': 1, 'type': 'imagelayer', 'name': 'Bake',
                    'image': path.as_posix(), 'visible': True, 'opacity': 1}], 'tilesets': []}
        return self.render(document, path, 'svg', [self.reader.relative(path), hashlib.sha256(raw).hexdigest()], svg_payload=payload)

    def text(self, obj, owner):
        self.font_warning(owner)
        width, height = float(obj.get('width', 0)), float(obj.get('height', 0))
        if not math.isfinite(width) or not math.isfinite(height) or width < 0 or height < 0:
            raise ValueError(f'{owner}: text baking requires a nonnegative finite object frame')
        size = max(1, math.ceil(width)), max(1, math.ceil(height))
        if size[0] * size[1] > 16777216:
            raise ValueError('text bake frame exceeds pixel resource cap')
        text_object = {'id': 1, 'name': 'Bake', 'x': 0, 'y': 0, 'width': width, 'height': height,
                       'rotation': 0, 'visible': True, 'opacity': 1, 'text': self.reader.clone(obj['text'])}
        document = {'type': 'map', 'version': '1.12', 'orientation': 'orthogonal', 'width': size[0], 'height': size[1],
                    'tilewidth': 1, 'tileheight': 1, 'tilesets': [],
                    'layers': [{'id': 1, 'type': 'objectgroup', 'name': 'Bake', 'visible': True, 'opacity': 1, 'objects': [text_object]}]}
        return self.render(document, owner, 'text', text_object, size)
