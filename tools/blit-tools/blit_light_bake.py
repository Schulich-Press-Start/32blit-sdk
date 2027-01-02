"""Bake a scene's lights into the textures of static MeshRenderer3D entities.

The renderer lights a face once (Flat) or at its corners (Gouraud). Baking evaluates the same
formula for every texel instead, multiplies it into the base texture and draws the result Unlit.
"""

from dataclasses import dataclass, field
import io
import json
import math
from pathlib import Path
import re
import sys
from typing import Dict, List, Optional, Tuple

import numpy as np
from PIL import Image

from blit_tiled import _inside, _relative, _replace, _require


# Renderer limits: create_texture() sides, path_field_size - 1, scene_path_size - 1 and the mesh loader.
MAX_TEXTURE = 2048
MAX_PATH = 63
MAX_SCENE_PATH = 95
MAX_VERTICES = 65535
MAX_PRIMITIVES = 64

# Guard texels around every atlas rectangle. PixelArt reads at most one texel past an edge.
PADDING = 2
# Pages up to this many texels (32 KiB) are never split: another texture and draw costs more than it saves.
SMALL_PAGE = 128 * 128
# Texels evaluated at once, as square tiles so shadow casters far from a tile are rejected early.
TILE = 128

# Pip3D ShadingParams::balanced() and the smoothing widths in Shading, which the SDK never changes.
DIFFUSE_STRENGTH, DIFFUSE_WRAP, DIFFUSE_SMOOTH = 1.10, 0.20, 0.10
HEMI_SCALE, AMBIENT_BASE, HEMI_SMOOTH = 0.22, 0.04, 0.05
EXPOSURE, TONE_KNEE, SATURATION = 1.05, 0.30, 1.18
DEFAULT_AMBIENT = 0.65
# The renderer cuts a point light off at half strength, which a bake would show as a hard-edged disc.
DEFAULT_EDGE_FADE = 0.5

UNLIT, FLAT, GOURAUD = 0, 1, 2
PIXEL_ART = 1

# Components that move, deform or swap a mesh after the scene loads.
_MOVERS = ('Motion3D', 'RigidBody3D', 'CharacterController3D', 'CameraRig3D')
_DYNAMIC_MESH = {
    'Animator3D': 'its vertices move',
    'UvScroll3D': 'its texture coordinates move',
    'Lod3D': 'its other meshes would stay lit at runtime',
}

_BARE = r'[!$-9;<>-\[\]-~]'
_OBJECT = re.compile(rf'(entity|prefab)[ \t]+({_BARE}+)(?:[ \t]*:[ \t]*({_BARE}+))?')
_INCLUDE = re.compile(rf'include[ \t]+("(?:[^"\\]|\\.)*"|{_BARE}+)')
_COMPONENT = re.compile(rf'[ \t]+({_BARE}+)')
_FIELD = re.compile(rf'[ \t]*({_BARE}+)[ \t]*=[ \t]*("(?:[^"\\]|\\.)*"|{_BARE}+)')
_ESCAPE = re.compile(rb'\\(["\\]|[0-3][0-7]{2})')


@dataclass
class SceneObject:
    key: str
    name: str
    base: Optional[str]
    source: str
    line: int
    components: Dict[str, Dict[str, str]] = field(default_factory=dict)
    component_lines: Dict[str, int] = field(default_factory=dict)


def _unquote(token):
    if not token.startswith('"'):
        return token
    raw = _ESCAPE.sub(lambda m: m[1] if m[1] in (b'"', b'\\') else bytes([int(m[1], 8)]), token[1:-1].encode('utf-8'))
    return raw.decode('utf-8')


class Scene:
    """The authored text of a scene and its includes, with prefab inheritance resolved on read."""

    def __init__(self, project, path):
        self.project, self.path = project, path
        self.entities: Dict[str, SceneObject] = {}
        self.prefabs: Dict[str, SceneObject] = {}
        self.lines: List[str] = []
        self._seen = set()
        self._read(path)

    def _read(self, path):
        _require(path not in self._seen, f'{path}: scene is included twice')
        self._seen.add(path)
        text = _inside(self.project, self.project / _relative(path)).read_bytes().decode('utf-8')
        lines = text.split('\n')
        if path == self.path:
            self.lines = lines
        current = None
        header = False
        for index, line in enumerate(lines):
            line = line.rstrip('\r')
            if not line.strip(' \t') or line.lstrip(' \t').startswith('#'):
                continue
            where = f'{path}:{index + 1}'
            if not header:
                _require(line.startswith('scene 1 '), f'{where}: expected an authored "scene 1" file')
                header = True
            elif line[0] in ' \t':
                _require(current is not None, f'{where}: component outside an entity or prefab')
                self._component(current, line, index, where)
            elif line.startswith('include'):
                match = _INCLUDE.match(line)
                _require(match, f'{where}: invalid include')
                self._read(_unquote(match[1]))
                current = None
            else:
                match = _OBJECT.match(line)
                _require(match, f'{where}: expected include, prefab or entity')
                options = {m[1]: _unquote(m[2]) for m in _FIELD.finditer(line, match.end())}
                current = SceneObject(match[2], options.get('name', match[2]), match[3], path, index)
                objects = self.prefabs if match[1] == 'prefab' else self.entities
                _require(match[2] not in objects, f'{where}: duplicate {match[1]} {match[2]}')
                objects[match[2]] = current

    @staticmethod
    def _component(owner, line, index, where):
        match = _COMPONENT.match(line)
        _require(match and match[1] not in owner.components, f'{where}: invalid component')
        fields, position = {}, match.end()
        while True:
            item = _FIELD.match(line, position)
            if not item:
                break
            fields[item[1]] = _unquote(item[2])
            position = item.end()
        rest = line[position:].strip(' \t')
        _require(not rest or rest.startswith('#'), f'{where}: invalid field near {rest!r}')
        owner.components[match[1]] = fields
        owner.component_lines[match[1]] = index

    def component(self, entity, name):
        """Fields of a component with the prefab's values under the entity's, or None."""
        base = self.prefabs.get(entity.base) if entity.base else None
        _require(not entity.base or base, f'{entity.source}:{entity.line + 1}: unknown prefab {entity.base}')
        inherited = base.components.get(name) if base else None
        own = entity.components.get(name)
        return None if inherited is None and own is None else {**(inherited or {}), **(own or {})}

    def find(self, name):
        found = self.entities.get(name) or next((e for e in self.entities.values() if e.name == name), None)
        _require(found, f'{self.path}: no entity named {name!r}')
        return found

    def ancestry(self, entity):
        """The entity and its Parent3D chain, child first."""
        chain = []
        while entity is not None:
            _require(entity not in chain, f'{entity.key}: Parent3D cycle')
            chain.append(entity)
            parent = (self.component(entity, 'Parent3D') or {}).get('parent', 'null')
            entity = self.find(parent[1:]) if parent.startswith('@') else None
        return chain

    def world(self, entity):
        """Row-major 3x4 world matrix, as sdk::affine3d() and affine3d_multiply() build it."""
        result = np.eye(4)
        for node in self.ancestry(entity):
            pose = self.component(node, 'Transform3D')
            _require(pose is not None, f'{node.key}: needs a Transform3D')
            x, y, z, w = (float(pose.get('rotation_' + axis, axis == 'w')) for axis in 'xyzw')
            length = math.sqrt(x * x + y * y + z * z + w * w)
            _require(length > 0, f'{node.key}: Transform3D rotation is zero')
            x, y, z, w = x / length, y / length, z / length, w / length
            local = np.eye(4)
            local[:3, :3] = np.array([
                [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
            ]) * [float(pose.get('scale_' + axis, 1)) for axis in 'xyz']
            local[:3, 3] = [float(pose.get(axis, 0)) for axis in 'xyz']
            result = local @ result
        return result[:3]

    def mover(self, entity):
        """Why the entity moves at runtime, or None."""
        for node in self.ancestry(entity):
            for name in _MOVERS:
                fields = self.component(node, name)
                if fields is None or not _flag(fields, 'enabled', True):
                    continue
                if name == 'RigidBody3D' and fields.get('mode') == '0':
                    continue
                return f'{node.key} has {name}'
        return None


def _flag(fields, name, default):
    value = fields.get(name, 'true' if default else 'false')
    _require(value in ('true', '1', 'false', '0'), f'{name}: expected true or false, not {value!r}')
    return value in ('true', '1')


def _rgb565(color):
    """A colour as the renderer stores it: truncated to 5, 6 and 5 bits, then read back as 0..1."""
    color = np.asarray(color, dtype=np.int64)
    return (color >> [3, 2, 3]) / [31.0, 63.0, 31.0]


@dataclass
class Light:
    """A world-space light. position is None for a directional light, whose to_light is a unit vector."""
    color: np.ndarray
    intensity: float
    position: Optional[np.ndarray] = None
    range: float = 10.0
    to_light: Optional[np.ndarray] = None


@dataclass
class SkyLight:
    """What a Sky3D with drive_light makes of the directional light: sdk::day_state3d() and set_clouds3d() at its time."""
    direction: np.ndarray
    color: np.ndarray
    strength: float
    ambient: float

    @classmethod
    def parse(cls, values):
        """From the eight numbers of --sky-light."""
        direction = np.array(values[:3], dtype=float)
        _require(np.isfinite(values).all() and np.linalg.norm(direction) > 0 and min(values[3:]) >= 0 and max(values[3:6]) <= 255,
                 '--sky-light needs a direction, a colour from 0 to 255, a strength and an ambient level')
        return cls(direction / np.linalg.norm(direction), _rgb565([round(value) for value in values[3:6]]), values[6], values[7])


def _smooth_positive(value, width):
    u = value / width
    return np.where(value <= 0, 0, np.where(value < width, u * u * (2 - u) * width, value))


def shade(points, normals, base, lights, ambient, edge_fade=0.0, visible=None):
    """Lit colour of a white texel: Pip3D Shading::calculateLambert() at every point.

    visible(light) optionally returns a 0/1 array per point. edge_fade fades a point light over that
    fraction of its range; the renderer itself cuts the light off at its range.
    """
    lit = np.repeat((_smooth_positive(normals[:, 1] * HEMI_SCALE + 2 * AMBIENT_BASE, HEMI_SMOOTH) * ambient)[:, None], 3, 1)
    for light in lights:
        if light.position is None:
            facing, strength = normals @ light.to_light, light.intensity
        else:
            offset = light.position - points
            squared = np.einsum('ij,ij->i', offset, offset)
            inside = squared <= light.range ** 2
            if not inside.any():
                continue
            facing = np.einsum('ij,ij->i', offset, normals) / np.sqrt(np.maximum(squared, 1e-8))
            strength = light.intensity * inside / (1 + squared / light.range ** 2)
            if edge_fade > 0:
                t = np.clip((1 - np.sqrt(squared) / light.range) / edge_fade, 0, 1)
                strength = strength * t * t * (3 - 2 * t)
        diffuse = _smooth_positive(facing + DIFFUSE_WRAP, DIFFUSE_SMOOTH) * strength * DIFFUSE_STRENGTH / (1 + DIFFUSE_WRAP)
        if visible is not None:
            diffuse = diffuse * visible(light)
        lit += diffuse[:, None] * light.color
    lit = lit * base
    lit = lit * EXPOSURE / (TONE_KNEE + lit)
    luminance = lit @ [0.299, 0.587, 0.114]
    return np.clip(lit + (lit - luminance[:, None]) * (SATURATION - 1), 0, 1)


class Occluders:
    """Every baked triangle as shadow volumes, tested against whole tiles of points."""

    def __init__(self, triangles):
        self.triangles = triangles
        self.normals = np.cross(triangles[:, 1] - triangles[:, 0], triangles[:, 2] - triangles[:, 0])
        self.normals /= np.linalg.norm(self.normals, axis=1)[:, None]
        # A receiver on or next to an occluder's plane must not shadow itself.
        self.bias = max(np.ptp(triangles.reshape(-1, 3), axis=0).max() * 1e-5, 1e-5)
        self._volumes = {}

    def _volume(self, light):
        """Four inward planes per triangle: three through the light and an edge, one behind the triangle."""
        key = id(light)
        if key not in self._volumes:
            a = self.triangles
            ray = np.broadcast_to(light.to_light, a.shape) if light.position is None else light.position - a
            height = np.einsum('ij,ij->i', self.normals, ray[:, 0])
            kept = np.abs(height) > self.bias
            a, ray, height = a[kept], ray[kept], height[kept]
            behind = self.normals[kept] * -np.sign(height)[:, None]
            normals, offsets = [behind], [-np.einsum('ij,ij->i', behind, a[:, 0]) - self.bias]
            for i in range(3):
                j, k = (i + 1) % 3, (i + 2) % 3
                side = np.cross(a[:, j] - a[:, i], ray[:, i])
                side /= np.maximum(np.linalg.norm(side, axis=1), 1e-30)[:, None]
                side *= np.sign(np.einsum('ij,ij->i', side, a[:, k] - a[:, i]))[:, None]
                normals.append(side)
                # The small allowance closes the seam between triangles that share an edge.
                offsets.append(-np.einsum('ij,ij->i', side, a[:, i]) + 1e-7)
            self._volumes[key] = np.stack(normals), np.stack(offsets)
        return self._volumes[key]

    def visible(self, points, light):
        normals, offsets = self._volume(light)
        low, high = points.min(0), points.max(0)
        # The farthest box corner along each plane decides whether the tile can be inside it.
        reach = np.where(normals > 0, high, low)
        candidates = np.flatnonzero((np.einsum('pti,pti->pt', normals, reach) + offsets >= 0).all(0))
        lit = np.ones(len(points), bool)
        for start in range(0, len(candidates), 64):
            chosen = candidates[start:start + 64]
            inside = np.ones((len(points), len(chosen)), bool)
            for plane in range(4):
                inside &= points @ normals[plane, chosen].T + offsets[plane, chosen] >= 0
            lit &= ~inside.any(1)
        return lit


@dataclass(eq=False)
class Texture:
    path: str
    rgb: np.ndarray
    covered: Optional[np.ndarray]


@dataclass(eq=False)
class Source:
    """One entity's mesh, in world space and per triangle."""
    entity: SceneObject
    rows: list
    triangles: np.ndarray
    positions: np.ndarray
    normals: np.ndarray
    face_normals: np.ndarray
    uv: np.ndarray
    colors: Optional[np.ndarray]
    surfaces: List[Tuple[Optional[Texture], tuple]]
    smooth: bool
    pixel_art: bool


@dataclass(eq=False)
class Patch:
    """Coplanar triangles with one continuous texture mapping, and their atlas rectangle.

    Chart coordinates are texels of the baked image: chart = to_chart @ world + chart_offset.
    """
    source: Source
    members: np.ndarray
    texture: Optional[Texture]
    base: np.ndarray
    to_uv: np.ndarray
    uv_offset: np.ndarray
    to_chart: np.ndarray
    chart_offset: np.ndarray
    to_world: np.ndarray
    world_offset: np.ndarray
    origin: np.ndarray
    size: Tuple[int, int]
    planar: bool
    page: int = 0
    place: Tuple[int, int] = (0, 0)
    pad: Tuple[int, int] = (PADDING, PADDING)


class Loader:
    def __init__(self, project, scene):
        self.project, self.scene = project, scene
        self.textures = {}

    def json(self, path):
        raw = _inside(self.project, self.project / _relative(path)).read_bytes()
        try:
            value = json.loads(raw)
        except ValueError as exc:
            raise ValueError(f'{path}: {exc}') from None
        _require(isinstance(value, dict) and value.get('version') == 1, f'{path}: expected a version 1 3D asset')
        return value

    def texture(self, path):
        if path not in self.textures:
            with Image.open(_inside(self.project, self.project / _relative(path))) as image:
                pixels = np.array(image.convert('RGBA'))
            height, width = pixels.shape[:2]
            _require(all(0 < side <= MAX_TEXTURE and side & (side - 1) == 0 for side in (width, height)),
                     f'{path}: 3D texture sides must be powers of two up to {MAX_TEXTURE}')
            covered = pixels[..., 3] >= 128
            self.textures[path] = Texture(path, _rgb565(pixels[..., :3]), None if covered.all() else covered)
        return self.textures[path]

    def surface(self, path, renderer):
        material = self.json(path) if path else {}
        tint = [int(renderer.get(channel, 255)) for channel in 'rgb']
        # Scene3D's draw_color(): the material colour times the tint, rounded per channel.
        base = tuple((c * t + 127) // 255 for c, t in zip(material.get('color', [255, 255, 255]), tint))
        texture = renderer.get('texture') or material.get('texture')
        return self.texture(texture) if texture and _flag(renderer, 'textured', True) else None, base

    def source(self, entity):
        scene, key = self.scene, entity.key
        _require(entity.source == scene.path,
                 f'{key}: defined in the included scene {entity.source}; move it to {scene.path} or bake that scene')
        renderer = scene.component(entity, 'MeshRenderer3D')
        _require(renderer is not None and renderer.get('mesh'), f'{key}: has no MeshRenderer3D with a mesh')
        lighting = int(renderer.get('lighting', GOURAUD))
        _require(lighting != UNLIT, f'{key}: is already Unlit')
        for name, reason in _DYNAMIC_MESH.items():
            _require(scene.component(entity, name) is None, f'{key}: cannot bake a mesh with {name}; {reason}')
        _require(not _flag(renderer, 'held_in_front', False), f'{key}: only static geometry can be baked, and it is held in front of the camera')
        moving = scene.mover(entity)
        _require(moving is None, f'{key}: only static geometry can be baked, and {moving}')

        path = renderer['mesh']
        mesh = self.json(path)
        _require('skin' not in mesh, f'{path}: skinned meshes cannot be baked')
        try:
            rows = mesh['vertices']
            vertices = np.array(rows, dtype=np.float64).reshape(len(rows), 8)
            triangles = [np.array(p['indices'], dtype=np.int64).reshape(-1, 3) for p in mesh['primitives']]
            surfaces = []
            for primitive, faces in zip(mesh['primitives'], triangles):
                surfaces += [self.surface(renderer.get('material') or primitive.get('material'), renderer)] * len(faces)
            triangles = np.concatenate(triangles)
            _require(triangles.min() >= 0 and triangles.max() < len(rows), f'{path}: index outside the vertex list')
            colors = np.array(mesh['colors'], dtype=np.float64).reshape(len(rows), 3) / 255 if 'colors' in mesh else None
        except (KeyError, TypeError) as exc:
            raise ValueError(f'{path}: not a valid version 1 mesh ({exc})') from None
        if not _flag(renderer, 'vertex_colors', True):
            colors = None

        world = scene.world(entity)
        positions = vertices[:, :3] @ world[:, :3].T + world[:, 3]
        normals = vertices[:, 3:6] @ np.linalg.inv(world[:, :3])
        normals /= np.linalg.norm(normals, axis=1)[:, None]
        corners = positions[triangles]
        faces = np.cross(corners[:, 1] - corners[:, 0], corners[:, 2] - corners[:, 0])
        lengths = np.linalg.norm(faces, axis=1)
        _require((lengths > 0).all(), f'{path}: has a degenerate triangle')
        return Source(entity, rows, triangles, positions, normals, faces / lengths[:, None], vertices[:, 6:8], colors,
                      surfaces, lighting == GOURAUD, int(renderer.get('filter', 0)) == PIXEL_ART)

    def lights(self, excluded, sky=None):
        skipped = {self.scene.find(name).key for name in excluded}
        lights, ambient, sun = [], DEFAULT_AMBIENT, None
        for entity in self.scene.entities.values():
            values = self.scene.component(entity, 'Light3D')
            if values is None or not _flag(values, 'enabled', True):
                continue
            # A spot light shines on baked meshes at runtime, so baking it would light them twice.
            if values.get('kind', '0') == '2':
                continue
            if values.get('kind', '0') == '0':
                _require(sun is None, f'{entity.key}: the scene already has the directional light {sun}')
                sun, ambient = entity.key, float(values.get('ambient', DEFAULT_AMBIENT))
            if entity.key in skipped:
                continue
            moving = self.scene.mover(entity)
            _require(moving is None, f'light {entity.key} moves ({moving}); leave it out with --exclude-light {entity.key}')
            world = self.scene.world(entity)
            color = _rgb565([int(values.get(channel, 255)) for channel in 'rgb'])
            light = Light(color, float(values.get('intensity', 1)))
            if values.get('kind', '0') == '0' and sky:
                light.color, light.to_light = sky.color, -sky.direction
                light.intensity *= sky.strength
            elif values.get('kind', '0') == '0':
                light.to_light = world[:, 2] / np.linalg.norm(world[:, 2])
            else:
                light.position, light.range = world[:, 3], float(values.get('range', 10))
            if light.intensity > 0:
                lights.append(light)
        return lights, ambient * sky.ambient if sky else ambient

    def sky_drives_light(self):
        skies = (self.scene.component(entity, 'Sky3D') for entity in self.scene.entities.values())
        return any(sky is not None and _flag(sky, 'enabled', True) and _flag(sky, 'drive_light', True) for sky in skies)


def _neighbours(source):
    """Triangles sharing a welded edge, as a list per triangle."""
    extent = max(np.ptp(source.positions, axis=0).max(), 1e-6)
    _, welded = np.unique(np.round(source.positions / (extent * 1e-5)), axis=0, return_inverse=True)
    edges = {}
    for index, corner in enumerate(welded.reshape(-1)[source.triangles].tolist()):
        for a, b in zip(corner, corner[1:] + corner[:1]):
            edges.setdefault((min(a, b), max(a, b)), []).append(index)
    result = [set() for _ in source.triangles]
    for sharing in edges.values():
        for index in sharing:
            result[index].update(sharing)
    return result


def make_patches(source, density, min_density):
    neighbours = _neighbours(source)
    extent = max(np.ptp(source.positions, axis=0).max(), 1e-6)
    assigned = np.zeros(len(source.triangles), bool)
    patches = []
    for seed in range(len(source.triangles)):
        if assigned[seed]:
            continue
        texture, base = source.surfaces[seed]
        size = np.array([1, 1] if texture is None else texture.rgb.shape[1::-1], dtype=float)
        corners, uv = source.positions[source.triangles[seed]], source.uv[source.triangles[seed]]
        edges = (corners[1:] - corners[0]).T
        to_uv = (uv[1:] - uv[0]).T @ np.linalg.pinv(edges)
        uv_offset = uv[0] - to_uv @ corners[0]
        normal = source.face_normals[seed]

        assigned[seed] = True
        members, queue = [], [seed]
        while queue:
            current = queue.pop()
            members.append(current)
            for other in neighbours[current]:
                if assigned[other] or source.surfaces[other] != source.surfaces[seed]:
                    continue
                points = source.positions[source.triangles[other]]
                if source.face_normals[other] @ normal < 0.99999 or np.abs((points - corners[0]) @ normal).max() > extent * 1e-4:
                    continue
                if texture is not None:
                    # A whole number of repeats samples the same texels, so tiled grids merge too.
                    shift = source.uv[source.triangles[other]] - (points @ to_uv.T + uv_offset)
                    if (np.abs(shift - np.round(shift[0])) * size).max() > 0.05:
                        continue
                assigned[other] = True
                queue.append(other)
        members = np.array(members)
        points = source.positions[source.triangles[members]].reshape(-1, 3)

        # Keep the base texture's own texel grid where there is one, so density 1 copies texels exactly.
        to_chart, offset = to_uv * size[:, None], uv_offset * size
        per_metre = np.linalg.norm(to_chart, axis=1)
        skew = np.linalg.norm(np.cross(to_chart[0], to_chart[1]))
        planar = texture is None or skew < 0.2 * per_metre[0] * per_metre[1] or per_metre.min() < 1e-6
        if planar:
            # Lay the chart along whichever edge wastes the least atlas space, not along a quad's diagonal.
            charts = []
            for across in (corners[1] - corners[0], corners[2] - corners[1], corners[0] - corners[2]):
                across = across / np.linalg.norm(across)
                axes = np.stack([across, np.cross(normal, across)]) * min_density
                charts.append((np.ptp(points @ axes.T, axis=0).prod(), len(charts), axes))
            to_chart = min(charts, key=lambda chart: chart[:2])[2]
            offset = -(points @ to_chart.T).min(0)
        else:
            scale = density * np.maximum(np.ceil(min_density / (per_metre * density) - 1e-6), 1)
            to_chart, offset = to_chart * scale[:, None], offset * scale
        to_world = np.linalg.pinv(to_chart)
        chart = points @ to_chart.T + offset
        # Rounding keeps a quad that spans exactly 512 texels from asking for 513.
        origin = np.floor(chart.min(0) + 1e-3)
        extent_texels = np.maximum(np.ceil(chart.max(0) - 1e-3) - origin, 1)
        anchor = points[0] - to_world @ chart[0]
        patches.append(Patch(source, members, texture, _rgb565(base), to_uv, uv_offset, to_chart, offset,
                             to_world, anchor, origin, (int(extent_texels[0]), int(extent_texels[1])), planar))
    return patches


def _place(sizes, width, height, complete=False):
    """Skyline packing in the given order: {index: (x, y, pad_x, pad_y)} for the rectangles that fit.

    complete gives up at the first rectangle that does not fit, for callers that need all of them on one page.
    """
    skyline = [(0, 0, width)]
    placed = {}
    for index, (w, h) in sizes:
        # A rectangle as wide or tall as the page has no neighbour on that axis and needs no guard.
        pad_x, pad_y = (0 if w == width else PADDING), (0 if h == height else PADDING)
        w, h = w + 2 * pad_x, h + 2 * pad_y
        best = None
        for start, (x, _, _) in enumerate(skyline):
            if x + w > width:
                break
            y = 0
            # A spot no better than the best so far cannot win, so stop as soon as the skyline is that high.
            limit = height - h if best is None else min(height - h, best[0] - h - 1)
            for position in range(start, len(skyline)):
                left, top, _ = skyline[position]
                if left >= x + w:
                    break
                if top > y:
                    y = top
                    if y > limit:
                        break
            if y + h <= height and (best is None or (y + h, x) < best[:2]):
                best = y + h, x, y
        if best is None:
            if complete:
                break
            continue
        top, x, y = best
        placed[index] = x + pad_x, y + pad_y, pad_x, pad_y
        updated = []
        for left, old, span in skyline:
            right = left + span
            if left < x:
                updated.append((left, old, min(right, x) - left))
            if left <= x < right:
                updated.append((x, top, w))
            if right > x + w:
                updated.append((max(left, x + w), old, right - max(left, x + w)))
        skyline = updated
    return placed


def _smallest_page(sizes):
    area = sum(w * h for _, (w, h) in sizes)
    sides = [1 << bit for bit in range(MAX_TEXTURE.bit_length())]
    pages = sorted(((w, h) for w in sides for h in sides if w * h >= area), key=lambda p: (p[0] * p[1], max(p), p[1]))
    for page in pages:
        placed = _place(sizes, *page, complete=True)
        if len(placed) == len(sizes):
            return page, placed
    return None


def _pack(sizes):
    """Pages as ((width, height), placements), preferring less memory and then fewer pages."""
    if not sizes:
        return []
    single = _smallest_page(sizes)
    largest = _smallest_page([max(sizes, key=lambda item: item[1][0] * item[1][1])])
    page = largest[0] if single else (MAX_TEXTURE, MAX_TEXTURE)
    area = single[0][0] * single[0][1] if single else 0
    # One size up doubles a page, so a page of its own for the largest patch often halves the memory.
    # Much smaller patches are left together: each page is another texture and draw.
    if single and (area <= SMALL_PAGE or not area / 16 <= page[0] * page[1] <= area / 2):
        return [single]
    placed = _place(sizes, *page)
    split = [(page, placed)] + _pack([item for item in sizes if item[0] not in placed])
    return [single] if single and sum(w * h for (w, h), _ in split) >= area else split


def pack_patches(patches):
    """Assign every patch a page; returns [(width, height, cutout)]."""
    pages = []
    for cutout in (False, True):
        # Cutout pages store coverage and draw slower, so opaque patches never share them.
        chosen = [(i, p.size) for i, p in enumerate(patches) if (p.texture is not None and p.texture.covered is not None) == cutout]
        chosen.sort(key=lambda item: (-item[1][1], -item[1][0]))
        for (width, height), placed in _pack(chosen):
            for index, (x, y, pad_x, pad_y) in placed.items():
                patches[index].page, patches[index].place, patches[index].pad = len(pages), (x, y), (pad_x, pad_y)
            pages.append((width, height, cutout))
    return pages


def texture_bytes(pages):
    """What the renderer charges: RGB565, plus a coverage byte for cutout pages."""
    return sum(width * height * (3 if cutout else 2) for width, height, cutout in pages)


def _plan(sources, density, min_density):
    patches = [patch for source in sources for patch in make_patches(source, density, min_density)]
    largest = max(max(patch.size) for patch in patches)
    return patches, None if largest > MAX_TEXTURE else pack_patches(patches), largest


def plan_atlas(sources, density, min_density, budget):
    """Patches and pages within the budget in bytes, or an error naming a density that would fit."""
    patches, pages, largest = _plan(sources, density, min_density)
    if pages is not None and texture_bytes(pages) <= budget:
        return patches, pages
    problem = (f'one surface needs {largest} texels on a side, above the {MAX_TEXTURE} limit' if pages is None else
               f'the baked textures need {texture_bytes(pages) / 1024:g} KiB, above the {budget / 1024:g} KiB budget')
    lower, minimum = density, min_density
    while lower > density / 64:
        lower, minimum = lower / 2, minimum / 2
        pages = _plan(sources, lower, minimum)[1]
        if pages is not None and texture_bytes(pages) <= budget:
            raise ValueError(f'{problem}; --density {lower:g} --min-density {minimum:g} needs {texture_bytes(pages) / 1024:g} KiB')
    raise ValueError(f'{problem}; bake fewer entities')


class PatchGeometry:
    """Per-triangle chart lookups for one patch."""

    def __init__(self, patch):
        source = patch.source
        self.indices = source.triangles[patch.members]
        self.corners = source.positions[self.indices] @ patch.to_chart.T + patch.chart_offset
        edges = np.stack([self.corners[:, 1] - self.corners[:, 0], self.corners[:, 2] - self.corners[:, 0]], axis=2)
        self.inverse = np.linalg.inv(edges)
        self.normals = source.normals[self.indices] if source.smooth else None
        self.face_normal = source.face_normals[patch.members[0]]
        self.colors = None if source.colors is None else source.colors[self.indices]
        if self.colors is not None and not source.smooth:
            # Flat shading uses one average colour per face.
            self.colors = np.repeat(self.colors.mean(1, keepdims=True), 3, 1)
        edge_owner = {}
        for triangle in range(len(self.indices)):
            for corner in range(3):
                a, b = self.corners[triangle, corner], self.corners[triangle, (corner + 1) % 3]
                key = tuple(sorted((tuple(np.round(a, 2)), tuple(np.round(b, 2)))))
                edge_owner.setdefault(key, []).append((triangle, corner))
        self.boundary = np.array([owners[0] for owners in edge_owner.values() if len(owners) == 1])

    def locate(self, patch, chart_x, chart_y):
        """The triangle each texel centre lies in, and that centre moved onto the patch if outside it."""
        owner = np.full((len(chart_y), len(chart_x)), -1, np.int32)
        for index, (corners, inverse) in enumerate(zip(self.corners, self.inverse)):
            low, high = corners.min(0), corners.max(0)
            columns = slice(*np.searchsorted(chart_x, [low[0] - 1e-3, high[0] + 1e-3]))
            rows = slice(*np.searchsorted(chart_y, [low[1] - 1e-3, high[1] + 1e-3]))
            dx, dy = chart_x[columns][None, :] - corners[0, 0], chart_y[rows][:, None] - corners[0, 1]
            s, t = inverse[0, 0] * dx + inverse[0, 1] * dy, inverse[1, 0] * dx + inverse[1, 1] * dy
            inside = (s >= -1e-6) & (t >= -1e-6) & (s + t <= 1 + 1e-6)
            owner[rows, columns][inside] = index
        owner = owner.reshape(-1)
        centres = np.stack(np.meshgrid(chart_x, chart_y), axis=-1).reshape(-1, 2)
        outside = np.flatnonzero(owner < 0)
        starts = self.corners[self.boundary[:, 0], self.boundary[:, 1]]
        spans = self.corners[self.boundary[:, 0], (self.boundary[:, 1] + 1) % 3] - starts
        step = max(1, (1 << 20) // len(starts))
        for first in range(0, len(outside), step):
            chosen = outside[first:first + step]
            relative = centres[chosen][:, None] - starts
            along = np.clip((relative * spans).sum(2) / np.maximum((spans * spans).sum(1), 1e-12), 0, 1)
            nearest = starts + along[..., None] * spans
            best = ((centres[chosen][:, None] - nearest) ** 2).sum(2).argmin(1)
            centres[chosen] = nearest[np.arange(len(chosen)), best]
            owner[chosen] = self.boundary[best, 0]
        return owner, centres

    def interpolate(self, values, owner, chart):
        st = np.einsum('nij,nj->ni', self.inverse[owner], chart - self.corners[owner, 0])
        weights = np.column_stack([1 - st.sum(1), st])
        return np.einsum('nc,ncv->nv', weights, values[owner])


def _sample(patch, centres, clamped):
    """Base texture under each texel: one exact texel, or the average when several shrink into one."""
    if patch.texture is None:
        return np.ones((len(centres), 3)), None
    texture, size = patch.texture, np.array(patch.texture.rgb.shape[1::-1])
    chart = clamped if patch.planar else centres
    # Base texels one baked texel spans on each chart axis.
    spans = np.abs((patch.to_uv @ patch.to_world) * size[:, None]).max(0)
    taps = np.clip(np.ceil(spans - 1e-3), 1, 16).astype(int)
    total, covered = np.zeros((len(chart), 3)), np.zeros(len(chart))
    for i in range(taps[0]):
        for j in range(taps[1]):
            point = chart + [(i + 0.5) / taps[0] - 0.5, (j + 0.5) / taps[1] - 0.5]
            uv = (point @ patch.to_world.T + patch.world_offset) @ patch.to_uv.T + patch.uv_offset
            texel = np.floor(uv * size + 1e-4).astype(np.int64) % size
            weight = 1.0 if texture.covered is None else texture.covered[texel[:, 1], texel[:, 0]]
            total += texture.rgb[texel[:, 1], texel[:, 0]] * np.reshape(weight, (-1, 1))
            covered += weight
    color = total / np.maximum(covered, 1)[:, None]
    return color, None if texture.covered is None else covered * 2 >= taps[0] * taps[1]


def bake_patch(patch, image, coverage, lights, ambient, edge_fade, occluders):
    """Write one patch and its guard texels into its page."""
    geometry = PatchGeometry(patch)
    (width, height), (pad_x, pad_y) = patch.size, patch.pad
    left, top = patch.place[0] - pad_x, patch.place[1] - pad_y
    corners = patch.source.positions[geometry.indices].reshape(-1, 3)
    low, high = corners.min(0), corners.max(0)
    near = [light for light in lights if light.position is None or
            np.linalg.norm(light.position - np.clip(light.position, low, high)) <= light.range]
    levels = np.array([31.0, 63.0, 31.0])
    for row in range(0, height + 2 * pad_y, TILE):
        for column in range(0, width + 2 * pad_x, TILE):
            columns = np.arange(column, min(column + TILE, width + 2 * pad_x))
            rows = np.arange(row, min(row + TILE, height + 2 * pad_y))
            chart_x, chart_y = patch.origin[0] + columns - pad_x + 0.5, patch.origin[1] + rows - pad_y + 0.5
            owner, clamped = geometry.locate(patch, chart_x, chart_y)
            centres = np.stack(np.meshgrid(chart_x, chart_y), axis=-1).reshape(-1, 2)
            points = clamped @ patch.to_world.T + patch.world_offset
            if geometry.normals is None:
                normals = np.broadcast_to(geometry.face_normal, points.shape)
            else:
                normals = geometry.interpolate(geometry.normals, owner, clamped)
                normals = normals / np.maximum(np.linalg.norm(normals, axis=1), 1e-12)[:, None]
            base = patch.base
            if geometry.colors is not None:
                base = base * geometry.interpolate(geometry.colors, owner, clamped)
            visible = None if occluders is None else (lambda light, points=points: occluders.visible(points, light))
            color, covered = _sample(patch, centres, clamped)
            color = color * shade(points, normals, base, near, ambient, edge_fade, visible)
            packed = np.floor(color * levels + 0.5).astype(np.uint8)
            # Loading truncates to 565, so store bytes whose high bits are exactly these levels.
            rgb = np.stack([packed[:, 0] << 3 | packed[:, 0] >> 2, packed[:, 1] << 2 | packed[:, 1] >> 4,
                            packed[:, 2] << 3 | packed[:, 2] >> 2], axis=1)
            target = np.s_[top + rows[0]:top + rows[-1] + 1, left + columns[0]:left + columns[-1] + 1]
            image[target] = rgb.reshape(len(rows), len(columns), 3)
            if covered is not None:
                coverage[target] = covered.reshape(len(rows), len(columns)) * np.uint8(255)


def _mesh_json(source, patches, pages, materials):
    vertices, primitives, lookup = [], {}, {}
    for patch in patches:
        width, height, _ = pages[patch.page]
        indices = primitives.setdefault(patch.page, [])
        # Only an axis without guard texels could wrap to the opposite edge of the page.
        edge = 0.5 if source.pixel_art else 1 / 16
        inset = np.array([0 if pad else edge for pad in patch.pad])
        for corner in source.triangles[patch.members].reshape(-1).tolist():
            key = id(patch), corner
            if key not in lookup:
                texel = patch.to_chart @ source.positions[corner] + patch.chart_offset - patch.origin
                texel = np.clip(texel, inset, np.array(patch.size) - inset) + patch.place
                lookup[key] = len(vertices)
                vertices.append(source.rows[corner][:6] + [round(texel[0] / width, 8), round(texel[1] / height, 8)])
            indices.append(lookup[key])
    key = source.entity.key
    _require(len(vertices) <= MAX_VERTICES, f'{key}: the baked mesh needs {len(vertices)} vertices, above {MAX_VERTICES}; split the mesh')
    _require(len(primitives) <= MAX_PRIMITIVES, f'{key}: the baked mesh needs {len(primitives)} textures; lower --density')
    return {'version': 1, 'vertices': vertices, 'primitives': [
        {'name': f'baked {page}', 'material': materials[page], 'indices': indices} for page, indices in sorted(primitives.items())]}


def _baked_scene(scene, meshes, shadows):
    """The scene's own text with only the baked entities' MeshRenderer3D lines replaced."""
    lines = list(scene.lines)
    inserted = {}
    for key, mesh in meshes.items():
        entity = scene.entities[key]
        # The material colour, tint, texture and vertex colours are in the baked pixels now.
        wanted = {'mesh': mesh, 'material': '', 'lighting': str(UNLIT), 'texture': '', 'textured': 'true',
                  'r': '255', 'g': '255', 'b': '255'}
        defaults = {'material': '', 'texture': '', 'textured': 'true', 'r': '255', 'g': '255', 'b': '255'}
        if shadows:
            # Baked casters already darken the baked ground; a planar shadow would do it twice.
            wanted['cast_shadows'] = defaults['cast_shadows'] = 'false'
        base = scene.prefabs[entity.base].components.get('MeshRenderer3D', {}) if entity.base else {}
        fields = {k: v for k, v in entity.components.get('MeshRenderer3D', {}).items() if k not in wanted}
        fields = {**{k: v for k, v in wanted.items() if base.get(k, defaults.get(k)) != v}, **fields}
        text = '  MeshRenderer3D ' + ' '.join(f'{k}={v if v else chr(34) * 2}' for k, v in fields.items())
        index = entity.component_lines.get('MeshRenderer3D')
        newline = '\r' if lines[entity.line].endswith('\r') else ''
        if index is None:
            inserted[entity.line] = text + newline
        else:
            lines[index] = text + newline
    for index in sorted(inserted, reverse=True):
        lines.insert(index + 1, inserted[index])
    return '\n'.join(lines)


def _asset_path(directory, name):
    path = f'{directory}/{name}'
    _require(len(path.encode('utf-8')) <= MAX_PATH, f'asset path is longer than {MAX_PATH} bytes: {path}; use a shorter --assets-dir')
    return path


def bake(project, scene_path, entities, output=None, assets_dir='assets/baked', density=1.0, min_density=8.0,
         budget_kib=1024, shadows=False, edge_fade=DEFAULT_EDGE_FADE, exclude_lights=(), dry_run=False, sky_light=None):
    """Bake the named entities and publish the assets, then the scene. Returns what was written.

    dry_run makes every check and lays out the textures, then stops before baking or writing them.
    """
    for value, name, high in ((density, '--density', 16), (min_density, '--min-density', 1024), (budget_kib, '--budget-kib', 1 << 20)):
        _require(0 < value <= high, f'{name} must be above 0 and at most {high}')
    _require(0 <= edge_fade <= 1, '--edge-fade must be from 0 to 1')
    project = Path(project).resolve()
    scene = Scene(project, scene_path)
    stem = Path(scene_path).stem
    output = output or Path(scene_path).with_name(stem + '_baked.scene').as_posix()
    target = _inside(project, project / _relative(output))
    _require(target.suffix == '.scene' and len(output.encode('utf-8')) <= MAX_SCENE_PATH,
             f'the output must be a .scene path of at most {MAX_SCENE_PATH} bytes')
    _require(target not in {(project / source).resolve() for source in scene._seen}, 'the output scene would overwrite an input scene')
    _relative(assets_dir)
    _require(re.fullmatch(f'{_BARE}+', assets_dir), '--assets-dir cannot contain spaces or non-ASCII characters')

    loader = Loader(project, scene)
    chosen = list({entity.key: entity for entity in map(scene.find, entities)}.values())
    sources = [loader.source(entity) for entity in chosen]
    sky = SkyLight.parse(sky_light) if sky_light else None
    if not sky and loader.sky_drives_light():
        print("warning: this scene's Sky3D sets the directional light, but the bake uses the light's own values. "
              'Bake in the editor, which works out the light for the time of day, or pass --sky-light.', file=sys.stderr)
    lights, ambient = loader.lights(exclude_lights, sky)
    patches, pages = plan_atlas(sources, density, min_density, budget_kib * 1024)
    summary = {'scene': output, 'texture_bytes': texture_bytes(pages), 'patches': len(patches), 'lights': len(lights)}
    if dry_run:
        return {**summary, 'meshes': {source.entity.key: None for source in sources}, 'textures': []}
    occluders = Occluders(np.concatenate([s.positions[s.triangles] for s in sources])) if shadows else None

    images = [np.zeros((height, width, 3), np.uint8) for width, height, _ in pages]
    # Unused texels stay covered so an opaque page never needs a coverage plane.
    coverages = [np.full((height, width), 255, np.uint8) if cutout else None for width, height, cutout in pages]
    for patch in patches:
        bake_patch(patch, images[patch.page], coverages[patch.page], lights, ambient, edge_fade, occluders)

    files, textures, materials = {}, [], []
    label = re.sub(r'[^A-Za-z0-9_-]', '_', Path(output).stem)
    for index, (image, coverage) in enumerate(zip(images, coverages)):
        pixels = image if coverage is None else np.dstack([image, coverage])
        encoded = io.BytesIO()
        Image.fromarray(pixels).save(encoded, 'PNG', optimize=True)
        textures.append(_asset_path(assets_dir, f'{label}_{index}.png'))
        materials.append(_asset_path(assets_dir, f'{label}_{index}.material.json'))
        files[textures[-1]] = encoded.getvalue()
        files[materials[-1]] = (json.dumps({'version': 1, 'texture': textures[-1]}) + '\n').encode('utf-8')
    meshes = {}
    for source in sources:
        key = source.entity.key
        path = _asset_path(assets_dir, f'{label}_{re.sub(r"[^A-Za-z0-9_-]", "_", key)}.mesh.json')
        _require(path not in files, f'{key}: another baked entity has the same file name {path}')
        mesh = _mesh_json(source, [p for p in patches if p.source is source], pages, materials)
        files[path] = (json.dumps(mesh, separators=(',', ':')) + '\n').encode('utf-8')
        meshes[key] = path
    for path, content in files.items():
        _replace(_inside(project, project / path), content)
    # The scene goes last, so an interrupted bake never leaves one that names missing files.
    _replace(target, _baked_scene(scene, meshes, shadows).encode('utf-8'))
    return {**summary, 'meshes': meshes, 'textures': [
        {'path': path, 'width': width, 'height': height, 'bytes': texture_bytes([(width, height, cutout)])}
        for path, (width, height, cutout) in zip(textures, pages)]}


def add_arguments(parser):
    parser.add_argument('scene', help='project-relative .scene path')
    parser.add_argument('entities', nargs='+', metavar='ENTITY', help='static MeshRenderer3D entities to bake')
    parser.add_argument('--project-dir', type=Path, default=Path.cwd())
    parser.add_argument('--output', metavar='SCENE', help='scene copy to write (default: NAME_baked.scene beside the input)')
    parser.add_argument('--assets-dir', default='assets/baked', metavar='DIR', help='folder for baked assets (default: assets/baked)')
    parser.add_argument('--density', type=float, default=1, metavar='SCALE',
                        help='baked texels per base-texture texel; 0.5 uses a quarter of the memory (default: 1)')
    parser.add_argument('--min-density', type=float, default=8, metavar='TEXELS',
                        help='fewest baked texels per metre, and the density of untextured surfaces (default: 8)')
    parser.add_argument('--budget-kib', type=float, default=1024, help='refuse to write more texture memory than this (default: 1024)')
    parser.add_argument('--shadows', action='store_true', help='cast shadows between the baked entities')
    parser.add_argument('--edge-fade', type=float, default=DEFAULT_EDGE_FADE, metavar='FRACTION',
                        help='fade point lights to nothing over this last part of their range; '
                             '0 matches the renderer exactly, with a hard edge at the range (default: 0.5)')
    parser.add_argument('--exclude-light', action='append', default=[], metavar='ENTITY',
                        help='leave out a light that moves, flickers or switches (repeatable)')
    parser.add_argument('--sky-light', type=float, nargs=8, metavar=('X', 'Y', 'Z', 'R', 'G', 'B', 'STRENGTH', 'AMBIENT'),
                        help="what the scene's Sky3D makes of the directional light: the direction it shines, its colour, "
                             'and what to multiply its intensity and ambient by (the editor passes this)')
    parser.add_argument('--dry-run', action='store_true', help='check the scene and print the texture memory without writing anything')


def run(args):
    result = bake(args.project_dir, args.scene, args.entities, args.output, args.assets_dir, args.density, args.min_density,
                  args.budget_kib, args.shadows, args.edge_fade, args.exclude_light, args.dry_run, args.sky_light)
    for texture in result['textures']:
        print(f'{texture["path"]}: {texture["width"]}x{texture["height"]}, {texture["bytes"] / 1024:g} KiB')
    print(f'{result["scene"]}: {len(result["meshes"])} entities, {result["lights"]} lights, {result["patches"]} patches')
    print(f'texture memory: {result["texture_bytes"] / 1024:g} KiB of {args.budget_kib:g} KiB')
    return 0
