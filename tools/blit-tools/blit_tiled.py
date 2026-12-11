"""One host converter for Tiled assets, native editor import and build-on-save."""

import hashlib
import json
import math
import os
import re
import stat
import struct
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import Optional, Set

from blit_tiled_reader import Reader, json_bytes
from blit_tiled_native import Compiler


_TYPES = {'bool', 'int32', 'uint32', 'float', 'string', 'path', 'entity'}
_PROPERTY_TYPES = {'bool': 'bool', 'int32': 'int', 'uint32': 'int',
                   'float': 'float', 'string': 'string', 'path': 'string', 'entity': 'object'}
_GEOMETRY = {'$x', '$y', '$width', '$height', '$rotation'}
_IDENT = re.compile(r'[A-Za-z_][A-Za-z_0-9]*\Z')
_DECIMAL = re.compile(r'-?[0-9]+\Z')
_REAL = re.compile(r'-?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?\Z')


def _require(condition, message):
    if not condition:
        raise ValueError(message)


def _relative(source, allow_parent=False):
    _require(isinstance(source, str) and source and not any(
        ord(c) < 32 or ord(c) == 127 or c in '\\:<>|?*"' for c in source),
        f'invalid project-relative path: {source!r}')
    _require(all(part and (part == '..' and allow_parent or not part.endswith(('.', ' ')))
                 for part in source.split('/')), f'invalid project-relative path: {source!r}')
    return Path(source)


def _inside(project, candidate):
    resolved = candidate.resolve()
    try:
        resolved.relative_to(project)
    except ValueError:
        raise ValueError(f'path escapes project: {candidate}') from None
    return resolved


def scene_path(source: str) -> str:
    path = _relative(source)
    _require(path.suffix.lower() in ('.tmx', '.tmj'), f'expected a .tmx or .tmj source: {source!r}')
    scene = 'generated/' + path.with_suffix('.generated.scene').as_posix()
    _require(len(scene.encode('utf-8')) < 96, f'generated scene path is too long: {scene}')
    return scene




def dependencies(project: Path, source: str) -> Set[Path]:
    """Use the converter's resolver, including images and nested object templates."""
    scene_path(source)
    reader = Reader(project)
    root, owner = reader.load(source)
    reader.scan_images(root, owner)
    return reader.paths


def _unique_pairs(pairs):
    result = {}
    for key, value in pairs:
        _require(key not in result, f'duplicate JSON key: {key!r}')
        result[key] = value
    return result


def _read_contract(path, key, *, optional=False):
    _require(path.stat().st_size <= 32 * 1024 * 1024, f'{path}: contract exceeds 32 MiB resource cap')
    with path.open(encoding='utf-8') as stream:
        document = json.load(stream, object_pairs_hook=_unique_pairs)
    _require(isinstance(document, dict) and type(document.get('version')) is int
             and document['version'] == 1,
             f'{path}: expected schema version 1')
    values = document.get(key, {} if optional else None)
    _require(isinstance(values, dict), f'{path}: expected a {key!r} object')
    return values


def _tile_flags(schema):
    flags = _read_contract(schema, 'tile_flags', optional=True)
    bits = set()
    for name, bit in flags.items():
        _require(re.fullmatch(r'[a-z][a-z0-9_]*', name), f'{schema}: invalid tile flag {name!r}')
        _require(type(bit) is int and 0 <= bit < 32 and bit not in bits,
                 f'{schema}: tile flag {name!r} needs a unique bit in 0..31')
        bits.add(bit)
    return sorted(flags.items(), key=lambda entry: entry[1])


def _flag_schema(flags):
    canonical = json.dumps(flags, separators=(',', ':')).encode('ascii')
    return int.from_bytes(hashlib.sha256(canonical).digest()[:8], 'little')


def export_tile_flags(schema, output):
    flags = _tile_flags(schema)
    lines = ['#pragma once', '#include <cstdint>', '', 'namespace sdk {',
             '  enum class TileFlag : std::uint32_t {']
    lines.extend(f'    is_{name} = 0x{1 << bit:08x}u,' for name, bit in flags)
    lines.extend(['  };', f'  inline constexpr std::uint64_t tile_flag_schema = 0x{_flag_schema(flags):016x}ULL;', '}', ''])
    _replace(output, '\n'.join(lines).encode('ascii'))


def _bare_key(key):
    return isinstance(key, str) and 0 < len(key) < 64 and all(
        32 < ord(c) < 127 and c not in '"\\=#:' for c in key)


def _contract(schema, registry):
    components = _read_contract(registry, 'components')
    for component, fields in components.items():
        _require(_IDENT.fullmatch(component) and isinstance(fields, dict),
                 f'invalid registry component: {component!r}')
        for field, kind in fields.items():
            _require(_IDENT.fullmatch(field) and isinstance(kind, str) and kind in _TYPES,
                     f'invalid registry field: {component}.{field}')
    classes = _read_contract(schema, 'classes')
    for name, spec in classes.items():
        _require(name and isinstance(spec, dict) and
                 not (spec.keys() - {'shape', 'prefab', 'fields', 'components', 'defaults'}),
                 f'invalid schema class: {name!r}')
        shape = spec.get('shape')
        _require(shape in ('point', 'rectangle'), f'{name}: expected point or rectangle shape')
        if 'prefab' in spec:
            _require(_bare_key(spec['prefab']), f'{name}: invalid prefab key')
        added = spec.get('components', [])
        _require(isinstance(added, list), f'{name}: components must be a list')
        seen = set()
        for component in added:
            _require(isinstance(component, str) and component != 'Name' and component in components,
                     f'{name}: unknown or reserved component {component!r}')
            _require(component not in seen, f'{name}: duplicate component {component!r}')
            seen.add(component)
        mapped = spec.get('fields', {})
        _require(isinstance(mapped, dict), f'{name}: fields must be an object')
        defaults = spec.get('defaults', {})
        _require(isinstance(defaults, dict), f'{name}: defaults must be an object')
        unused_defaults = set(defaults)
        for key, value in mapped.items():
            component, _, field = key.partition('.')
            _require(component != 'Name' and field in components.get(component, {}),
                     f'{name}: unknown or reserved field {key!r}')
            _require(isinstance(value, str) and value, f'{name}: invalid mapping for {key}')
            if value.startswith('$'):
                _require(value in _GEOMETRY and (shape == 'rectangle' or value not in ('$width', '$height'))
                         and components[component][field] in ('float', 'int32', 'uint32'),
                         f'{name}: incompatible geometry mapping {key}={value}')
            elif value in defaults:
                unused_defaults.discard(value)
                kind = components[component][field]
                label = f'{name}: default for {value!r} ({key})'
                text = _default_text(kind, defaults[value], label)
                if kind == 'entity':
                    # Check existence only once the map's object IDs are known.
                    _integer(text, 0, 0xFFFFFFFF, label)
                else:
                    _scalar(kind, text, label, {})
        _require(not unused_defaults, f'{name}: defaults for unmapped properties {sorted(unused_defaults)!r}')
    return classes, components


def _integer(text, low, high, label):
    _require(text is not None and _DECIMAL.fullmatch(text), f'{label}: expected an integer')
    value = int(text)
    _require(low <= value <= high, f'{label}: integer outside [{low}, {high}]')
    return value


def _real(text, label):
    _require(text is not None and _REAL.fullmatch(text), f'{label}: expected a number')
    value = float(text)
    _require(math.isfinite(value), f'{label}: non-finite number')
    return value




def _quoted(text):
    parts = ['"']
    for byte in text.encode('utf-8'):
        if byte in (34, 92):
            parts.append('\\' + chr(byte))
        elif byte < 32 or byte >= 127:
            parts.append(f'\\{byte:03o}')
        else:
            parts.append(chr(byte))
    return ''.join(parts) + '"'


def _short_string(value, label):
    _require('\x00' not in value and len(value.encode('utf-8')) < 24,
             f'{label}: expected at most 23 UTF-8 bytes and no NUL')
    return _quoted(value)


def _default_text(kind, value, label):
    types = {'bool': (bool,), 'string': (str,), 'path': (str,), 'float': (int, float)}.get(kind, (int,))
    _require(type(value) in types, f'{label}: expected a {kind} default')
    if kind == 'bool':
        return 'true' if value else 'false'
    return str(value)


def _scalar(kind, text, label, keys, geometry=False):
    if kind == 'string':
        return _short_string(text, label)
    if kind == 'path':
        _require(len(text.encode('utf-8')) < 64, f'{label}: path too long (max 63 UTF-8 bytes)')
        _require(not text or (not any(ord(c) < 32 or ord(c) == 127 or c in '\\:' for c in text)
                              and all(part not in ('', '.', '..') for part in text.split('/'))),
                 f'{label}: expected a project-relative path using /')
        return _quoted(text)
    if kind == 'bool':
        _require(text in ('true', 'false', '1', '0'), f'{label}: invalid bool')
        return 'true' if text in ('true', '1') else 'false'
    if kind == 'entity':
        target = _integer(text, 0, 0xFFFFFFFF, label)
        _require(not target or target in keys, f'{label}: unknown object reference {target}')
        return '@' + keys[target] if target else 'null'
    if kind == 'float':
        value = _real(text, label)
        try:
            value32, = struct.unpack('<f', struct.pack('<f', value))
        except OverflowError:
            raise ValueError(f'{label}: float32 overflow') from None
        _require(math.isfinite(value32) and (value == 0 or value32 != 0),
                 f'{label}: number outside float32 range')
        return format(value32, '.9g')
    low, high = (0, 0xFFFFFFFF) if kind == 'uint32' else (-0x80000000, 0x7FFFFFFF)
    if geometry:
        value = _real(text, label)
        _require(value.is_integer() and low <= value <= high, f'{label}: geometry does not fit {kind}')
        return str(int(value))
    return str(_integer(text, low, high, label))




def _entity(obj, key, label, keys, classes, registry):
    class_name = obj.get('class') or obj.get('type')
    _require(not (obj.get('class') and obj.get('type') and obj.get('class') != obj.get('type')),
             f'{label}: conflicting class and type')
    _require(class_name in classes, f'{label}: unknown Tiled class {class_name!r}')
    spec = classes[class_name]
    points = obj.findall('point')
    _require(len(points) == (1 if spec['shape'] == 'point' else 0),
             f'{label}: expected {spec["shape"]} geometry')
    geometry = {'$' + name: obj.get(name, '0') for name in ('x', 'y', 'width', 'height', 'rotation')}
    numbers = {name: _real(value, f'{label} {name}') for name, value in geometry.items()}
    if points:
        _require(not len(points[0]) and numbers['$width'] == 0 and numbers['$height'] == 0,
                 f'{label}: invalid point geometry')
    else:
        _require(numbers['$width'] > 0 and numbers['$height'] > 0, f'{label}: invalid rectangle dimensions')
    properties = _properties(obj, label)
    defaults = spec.get('defaults', {})
    components = {component: [] for component in spec.get('components', [])}
    for target, mapping in spec.get('fields', {}).items():
        component, field = target.split('.')
        kind = registry[component][field]
        field_label = f'{label} {target}'
        if mapping in geometry:
            value = _scalar(kind, geometry[mapping], field_label, keys, geometry=True)
        elif mapping in properties:
            prop_type, raw = properties[mapping]
            _require(prop_type == _PROPERTY_TYPES[kind],
                     f'{field_label}: property {mapping!r} must have Tiled type {_PROPERTY_TYPES[kind]}')
            value = _scalar(kind, raw, field_label, keys)
        else:
            _require(mapping in defaults, f'{field_label}: missing property {mapping!r}')
            value = _scalar(kind, _default_text(kind, defaults[mapping], field_label), field_label, keys)
        components.setdefault(component, []).append(f'{field}={value}')
    prefab = f' : {spec["prefab"]}' if 'prefab' in spec else ''
    name = _short_string(obj.get('name', ''), f'{label} name')
    return [f'entity {key}{prefab} name={name}'] + [
        '  ' + ' '.join([component, *fields]) for component, fields in components.items()]




_OUTPUT_LIMIT = 64 * 1024 * 1024
_MANIFEST_LIMIT = 4 * 1024 * 1024


def _read_output(path, cap=_OUTPUT_LIMIT):
    try:
        state = path.stat()
    except FileNotFoundError:
        return None
    _require(stat.S_ISREG(state.st_mode), f'refusing to read nonregular output: {path}')
    _require(state.st_size <= cap, f'existing output exceeds snapshot resource cap: {path}')
    descriptor = os.open(path, os.O_RDONLY | getattr(os, 'O_NONBLOCK', 0) | getattr(os, 'O_NOFOLLOW', 0))
    with os.fdopen(descriptor, 'rb') as stream:
        state = os.fstat(stream.fileno())
        _require(stat.S_ISREG(state.st_mode), f'refusing to read nonregular output: {path}')
        _require(state.st_size <= cap, f'existing output exceeds snapshot resource cap: {path}')
        content = stream.read(cap + 1)
    _require(len(content) <= cap, f'existing output exceeds snapshot resource cap: {path}')
    return content


def _output_digest(path):
    descriptor = os.open(path, os.O_RDONLY | getattr(os, 'O_NONBLOCK', 0) | getattr(os, 'O_NOFOLLOW', 0))
    digest, size = hashlib.sha256(), 0
    with os.fdopen(descriptor, 'rb') as stream:
        value = os.fstat(stream.fileno())
        _require(stat.S_ISREG(value.st_mode) and value.st_size <= _OUTPUT_LIMIT,
                 f'existing output exceeds regular-file resource cap: {path}')
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            size += len(block)
            _require(size <= _OUTPUT_LIMIT, f'existing output exceeds resource cap: {path}')
            digest.update(block)
    return digest.hexdigest()


def _replace(path, content):
    if _read_output(path) == content:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
            temporary = Path(stream.name)
            stream.write(content)
        os.replace(temporary, path)
    finally:
        if temporary is not None and temporary.exists():
            temporary.unlink()


def _dep_word(path):
    # CMake consumes GCC-style make depfiles. Keep slash separators including on Windows.
    return (path.as_posix().replace('$', '$$').replace('#', r'\#')
            .replace(' ', r'\ ').replace('\t', '\\\t'))


def _mapped_entities(compiler, source, classes, registry):
    keys = {obj['id']: 'tiled_' + hashlib.sha256(f'{source}\0{obj["id"]}'.encode('utf-8')).hexdigest()[:32]
            for obj in compiler.objects if obj.get('id') and (obj.get('class') or obj.get('type')) in classes}
    lines = []
    for obj in compiler.objects:
        class_name = obj.get('class') or obj.get('type')
        if class_name not in classes:
            continue
        label = f'object {obj.get("id", 0)} ({class_name})'
        _require(obj.get('id') in keys, f'{label}: mapped objects need a positive ID')
        _require(obj['shape'] == classes[class_name]['shape'], f'{label}: schema shape does not match object')
        element = ET.Element('object', {key: str(obj.get(key, 0)) for key in ('id', 'x', 'y', 'width', 'height', 'rotation')})
        element.set('class', class_name)
        element.set('name', obj.get('name', ''))
        if obj['shape'] == 'point':
            ET.SubElement(element, 'point')
        properties = ET.SubElement(element, 'properties')
        mapped = set(classes[class_name].get('fields', {}).values())
        for prop in obj.get('properties', []):
            if prop['name'] not in mapped:
                continue
            value = prop.get('value', '')
            if type(value) is bool:
                value = 'true' if value else 'false'
            ET.SubElement(properties, 'property', {'name': prop['name'], 'type': prop.get('type', 'string'), 'value': str(value)})
        lines.extend(_entity(element, keys[obj['id']], label, keys, classes, registry))
    return lines


def _properties(obj, label):
    return {prop.get('name'): (prop.get('type', 'string'), prop.get('value', prop.text or ''))
            for prop in obj.findall('properties/property')}


def _signature(path):
    try:
        value = path.stat()
    except FileNotFoundError:
        return None
    _require(stat.S_ISREG(value.st_mode), f'expected a regular import dependency/output: {path}')
    return [value.st_mtime_ns, value.st_ctime_ns, value.st_size, value.st_ino, value.st_dev]


def _converter_fingerprint():
    digest = hashlib.sha256()
    directory = Path(__file__).resolve().parent
    for name in ('blit_tools.py', 'blit_tiled.py', 'blit_tiled_reader.py', 'blit_tiled_native.py',
                 'blit_tiled_bake.py', 'blit_tiled_project.py'):
        digest.update(name.encode('ascii'))
        digest.update(_read_output(directory / name, 1024 * 1024) or b'')
    return digest.hexdigest()


def _record_name(project, path):
    """Name a path in the ownership manifest, which travels with the project: project-relative inside
    the project; outside it (a build tree's depfile) an opaque digest. A relative path out of the
    project could spell the user's folders, and none exists across drives. Callers always hold the
    real path, so a record is matched, never resolved, by recomputing this name."""
    path = Path(path)
    if path.is_relative_to(project):
        return path.relative_to(project).as_posix()
    return 'external:' + hashlib.sha256(str(path).encode('utf-8')).hexdigest()


def _unchanged_import(project, source, options, fingerprint, rasterizer, paths):
    manifest_path = _inside(project, (project / scene_path(source)).with_suffix('.import.json'))
    raw = _read_output(manifest_path, _MANIFEST_LIMIT)
    if raw is None:
        return None
    try:
        manifest = json.loads(raw, object_pairs_hook=_unique_pairs)
    except (UnicodeError, ValueError, RecursionError) as exc:
        raise ValueError(f'invalid import ownership manifest {manifest_path}: {exc}') from exc
    _require(isinstance(manifest, dict) and manifest.get('version') == 1 and manifest.get('source') == source
             and isinstance(manifest.get('outputs'), dict), f'invalid import ownership manifest: {manifest_path}')
    state = manifest.get('build_check')
    if not isinstance(state, dict) or state.get('version') != 1 or state.get('options') != options or state.get('converter') != fingerprint:
        return None
    inputs, outputs = state.get('inputs'), state.get('outputs')
    _require(isinstance(inputs, dict) and source in inputs and len(inputs) <= 4096
             and isinstance(outputs, dict) and len(outputs) <= 16384, 'invalid unchanged-import dependency record')
    _require(all(isinstance(signature, list) and len(signature) == 5 and all(type(value) is int for value in signature)
                 for signature in (*inputs.values(), *outputs.values())), 'invalid unchanged-import file signatures')
    for name, signature in inputs.items():
        path = _inside(project, project / _relative(name, allow_parent=False))
        if _signature(path) != signature:
            return None
    for key in ('schema', 'registry'):
        path = paths[key]
        if state.get('contracts', {}).get(key) != (_signature(path) if path is not None else None):
            return None
    # Renderer files are recorded by name, never host path; their signatures still pin the exact files.
    host = state.get('host', {})
    _require(isinstance(host, dict) and len(host) <= 4096, 'invalid unchanged-import host dependencies')
    trusted = set()
    if host:
        from blit_tiled_bake import discover_rasterizer, rasterizer_dependencies
        executable = discover_rasterizer(rasterizer)
        if executable is None:
            return None
        trusted = rasterizer_dependencies(executable)
        if set(host) != {path.name for path in trusted}:
            return None
        if any(_signature(path) != host[path.name] for path in trusted):
            return None
    for name, signature in outputs.items():
        _require(name in manifest['outputs'], 'unchanged-import output lacks ownership')
        if name.startswith('external:'):
            _require(paths['depfile'] is not None and name == _record_name(project, paths['depfile']),
                     'unapproved external unchanged-import output')
            path = paths['depfile']
        else:
            path = _inside(project, project / _relative(name))
        if _signature(path) != signature:
            return None
        if _output_digest(path) != manifest['outputs'][name]:
            return None
    scene = scene_path(source)
    _require(scene in outputs and scene[:-6] + '.map' in outputs and scene[:-6] + '.map.json' in outputs,
             'unchanged-import record omits native outputs')
    result = state.get('result')
    _require(isinstance(result, dict) and result.get('scene') == scene and result.get('map') == scene[:-6] + '.map'
             and result.get('sidecar') == scene[:-6] + '.map.json', 'invalid unchanged-import result paths')
    return {**result, 'host_dependencies': sorted(map(str, trusted))}


def _publish(project, outputs, mutable, manifest_file, source, inputs, external_outputs=(), build_check=None):
    """Resolve every destination before bounded ownership/snapshot reads."""
    external_outputs = set(external_outputs)
    def destination(path):
        return path.resolve() if path in external_outputs else _inside(project, path)
    normalized = {}
    for path, content in outputs.items():
        resolved = destination(path)
        _require(resolved not in normalized, f'generated outputs alias the same destination: {resolved}')
        _require(len(content) <= _OUTPUT_LIMIT, f'generated output exceeds 64 MiB cap: {resolved}')
        normalized[resolved] = content
    outputs = normalized
    mutable = {destination(path) for path in mutable}
    manifest_file = _inside(project, manifest_file)
    _require(manifest_file not in inputs | set(outputs), f'import ownership output conflicts with another path: {manifest_file}')
    manifest_bytes = _read_output(manifest_file, _MANIFEST_LIMIT)
    previous = {}
    auxiliary = {}
    if manifest_bytes is not None:
        try:
            manifest = json.loads(manifest_bytes, object_pairs_hook=_unique_pairs)
        except (UnicodeError, ValueError, RecursionError) as exc:
            raise ValueError(f'invalid import ownership manifest {manifest_file}: {exc}') from exc
        _require(isinstance(manifest, dict) and manifest.get('version') == 1 and manifest.get('source') == source and isinstance(manifest.get('outputs'), dict),
                 f'invalid import ownership manifest: {manifest_file}')
        names = manifest.get('auxiliary_outputs', [])
        _require(isinstance(names, list) and all(isinstance(name, str) for name in names),
                 f'invalid auxiliary output ownership: {manifest_file}')
        # Records written before portable names keyed outside outputs by absolute path.
        def portable(name):
            return _record_name(project, Path(name)) if Path(name).is_absolute() else name
        previous = {portable(name): digest for name, digest in manifest['outputs'].items()}
        names = [portable(name) for name in names]
        _require(all(name in previous and isinstance(previous[name], str) and re.fullmatch('[0-9a-f]{64}', previous[name])
                     for name in names), f'invalid auxiliary output ownership: {manifest_file}')
        auxiliary = {name: previous[name] for name in names}
    snapshots = {}
    for path, content in outputs.items():
        _require(path not in inputs, f'generated output conflicts with input: {path}')
        name = _record_name(project, path)
        if path in mutable and name not in previous and path.exists():
            raise ValueError(f'refusing to overwrite authored/unowned or modified import output: {path}; move it aside or import under a new source name')
        existing = _read_output(path)
        snapshots[path] = existing
        if existing is None:
            continue
        if path in mutable:
            _require(name in previous and hashlib.sha256(existing).hexdigest() == previous[name],
                     f'refusing to overwrite authored/unowned or modified import output: {path}; move it aside or import under a new source name')
        else:
            _require(existing == content, f'content-addressed asset has unexpected contents: {path}')
    record_names = {path: _record_name(project, path) for path in outputs}
    current_hashes = {record_names[path]: hashlib.sha256(content).hexdigest() for path, content in outputs.items()}
    auxiliary.update({record_names[path]: current_hashes[record_names[path]] for path in external_outputs})
    manifest_data = {'version': 1, 'source': source, 'outputs': {**auxiliary, **current_hashes},
                     'auxiliary_outputs': sorted(auxiliary)}
    if build_check is not None:
        manifest_data['build_check'] = build_check
    snapshots[manifest_file] = manifest_bytes
    outputs[manifest_file] = json_bytes(manifest_data)
    _require(len(outputs[manifest_file]) <= _MANIFEST_LIMIT, 'import ownership manifest exceeds resource cap')
    staged, published = {}, []
    try:
        for path, content in outputs.items():
            if snapshots[path] == content:
                continue
            path.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
                staged[path] = Path(stream.name)
                stream.write(content)
                stream.flush()
                os.fsync(stream.fileno())
        for path, temporary in staged.items():
            if path == manifest_file and build_check is not None:
                build_check['outputs'] = {name: _signature(path) for path, name in record_names.items()}
                manifest_content = json_bytes(manifest_data)
                _require(len(manifest_content) <= _MANIFEST_LIMIT, 'import ownership manifest exceeds resource cap')
                with temporary.open('wb') as stream:
                    stream.write(manifest_content)
                    stream.flush()
                    os.fsync(stream.fileno())
            _require(_read_output(path) == snapshots[path], f'output changed while importing: {path}')
            os.replace(temporary, path)
            published.append(path)
    except BaseException:
        for path in reversed(published):
            if snapshots[path] is None:
                path.unlink()
            else:
                _replace(path, snapshots[path])
        raise
    finally:
        for temporary in staged.values():
            if temporary.exists():
                temporary.unlink()


def _convert_map(project: Path, source: str, schema: Optional[Path], registry: Optional[Path],
                 depfile: Optional[Path], dep_target: Optional[Path], rasterizer: Optional[Path],
                 acknowledge_fonts: bool, options, fingerprint):
    """Convert once, refusing modified outputs; return project-relative editor assets."""
    scene = scene_path(source)
    project = project.resolve()
    _require((schema is None) == (registry is None), '--schema and --registry must be supplied together')
    reader = Reader(project, rasterizer, acknowledge_fonts)
    root, owner = reader.load(source)
    classes, components = _contract(schema, registry) if schema is not None else ({}, {})
    flags = _tile_flags(schema) if schema is not None else []
    compiler = Compiler(reader, root, owner, flags)
    try:
        packed, props, association = compiler.compile(_flag_schema(flags))
        lines = _mapped_entities(compiler, source, classes, components)
    except (ValueError, OverflowError, struct.error) as exc:
        raise ValueError(f'{source}: {exc}') from exc
    stem = Path(source).with_suffix('').as_posix()
    association_text = json_bytes(association)
    generation = hashlib.sha256(packed)
    generation.update(props)
    generation.update(association_text)
    map_name = 'generated/' + stem + '-' + generation.hexdigest()[:32] + '.map'
    native_name = scene[:-6] + '.map'
    native_map = _inside(project, project / native_name)
    scene_file = _inside(project, project / scene)
    manifest_file = _inside(project, scene_file.with_suffix('.import.json'))
    native_props = _inside(project, Path(str(native_map) + '.props'))
    native_sidecar = _inside(project, Path(str(native_map) + '.json'))
    atlas = next((page['image'] for tileset in compiler.tilesets for page in tileset['descriptor']['pages']), '')
    scene_text = '\n'.join(['scene 1 Tiled', '# blit-map ' + map_name,
                            '# blit-atlas ' + json.dumps([atlas, '', source], ensure_ascii=False), *lines, '']).encode('utf-8')
    outputs = {_inside(project, project / name): content for name, content in compiler.outputs.items()}
    outputs.update({_inside(project, project / map_name): packed,
                    _inside(project, project / (map_name + '.props')): props,
                    _inside(project, project / (map_name + '.json')): association_text,
                    native_map: packed, native_props: props, native_sidecar: association_text, scene_file: scene_text})
    mutable = {native_map, native_props, native_sidecar, scene_file}
    inputs = set(reader.paths) | reader.host_dependencies
    if schema is not None:
        inputs.update((schema.resolve(), registry.resolve()))
    if depfile is not None:
        depfile = depfile.resolve()
        _require(depfile not in inputs | set(outputs) | {manifest_file}, 'depfile conflicts with import path')
        target = dep_target.resolve() if dep_target is not None else scene_file
        outputs[depfile] = (_dep_word(target) + ': ' + ' '.join(map(_dep_word, sorted(inputs))) + '\n').encode('utf-8')
        mutable.add(depfile)
    reader.verify_inputs()
    result = {'version': 1, 'scene': scene, 'map': native_name, 'sidecar': native_name + '.json',
              'diagnostics': reader.diagnostics, 'dependencies': sorted(reader.relative(path) for path in reader.paths),
              'host_dependencies': sorted(map(str, reader.host_dependencies)), 'baked_assets': reader.baker.assets}
    build_check = {'version': 1, 'converter': fingerprint, 'options': options,
                   'inputs': {reader.relative(path): _signature(path) for path in reader.paths},
                   'contracts': {key: _signature(path.resolve()) if path is not None else None
                                 for key, path in (('schema', schema), ('registry', registry))},
                   'host': {path.name: _signature(path) for path in reader.host_dependencies},
                   'result': {**result, 'host_dependencies': sorted(path.name for path in reader.host_dependencies)}}
    _publish(project, outputs, mutable, manifest_file, source, inputs,
             (depfile,) if depfile is not None else (), build_check)
    return result


def import_map(project: Path, source: str, schema: Optional[Path] = None, registry: Optional[Path] = None,
               depfile: Optional[Path] = None, dep_target: Optional[Path] = None,
               rasterizer: Optional[Path] = None, acknowledge_fonts: bool = False, if_changed: bool = False):
    """Use one transaction/ownership lock for manual and stat-checked builds."""
    scene_path(source)
    project = project.resolve()
    _require((schema is None) == (registry is None), '--schema and --registry must be supplied together')
    paths = {key: path.resolve() if path is not None else None for key, path in
             (('schema', schema), ('registry', registry), ('depfile', depfile), ('dep_target', dep_target))}
    # The manifest is project data: it records these by portable name, and the renderer by program name.
    options = {key: _record_name(project, path) if path is not None else None for key, path in paths.items()}
    options['acknowledge_fonts'] = acknowledge_fonts
    options['rasterizer'] = rasterizer.name if rasterizer is not None else None
    generated = _inside(project, project / 'generated')
    generated.mkdir(parents=True, exist_ok=True)
    lock = _inside(project, generated / '.tiled-import.lock')
    try:
        descriptor = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
    except FileExistsError:
        raise ValueError(f'import already running or interrupted; inspect/remove stale lock: {lock}') from None
    try:
        os.close(descriptor)
        fingerprint = _converter_fingerprint()
        if if_changed:
            result = _unchanged_import(project, source, options, fingerprint, rasterizer, paths)
            if result is not None:
                return result
        return _convert_map(project, source, schema, registry, depfile, dep_target,
                            rasterizer, acknowledge_fonts, options, fingerprint)
    finally:
        lock.unlink()
