"""Prepare original geometric fixture art in a disposable project directory."""

from pathlib import Path
import shutil
import struct
import sys
import zlib


def png(path, width, height, palette=None):
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for x in range(width):
            rows.extend(palette[x] if palette is not None else
                        ((x * 37 + y * 11) & 255, (x * 13 + y * 31) & 255, (x * 7 + y * 19) & 255, 255))
    def chunk(kind, value):
        return struct.pack('>I', len(value)) + kind + value + struct.pack('>I', zlib.crc32(kind + value))
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)) +
                     chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))


def prepare(destination):
    destination = Path(destination)
    destination.mkdir(parents=True, exist_ok=True)
    for path in Path(__file__).parent.iterdir():
        if path.suffix in ('.tmj', '.tsj', '.tmx', '.tsx', '.tx', '.tj', '.svg') or path.name in ('file-payload.schema.json', 'file-payload.registry.json'):
            shutil.copyfile(path, destination / path.name)
    for name, width, height in (('atlas.png', 23, 9), ('small.png', 5, 7), ('large.png', 9, 11), ('fit.png', 3, 2)):
        png(destination / name, width, height)
    png(destination / 'groups.png', 3, 1, ((100, 160, 220, 255), (200, 40, 80, 255), (40, 200, 120, 255)))
    (destination / 'authoring').mkdir(exist_ok=True)
    (destination / 'authoring/rules.bin').write_bytes(b'BLIT-original-rule-payload\x00\x01\x80\xff')
    (destination / 'authoring/rules.txt').write_bytes(b'Original authoring rule text.\n')
    (destination / 'authoring/rules;extra.txt').write_bytes(b'Original semicolon-named payload.\n')


def raster_reference(destination, stem):
    """Produce inspectable primary-renderer pixels, not a reimplemented blend."""
    import json
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
    from blit_tiled_reader import Reader
    from PIL import Image
    destination = Path(destination).resolve()
    reader = Reader(destination)
    reader.baker.prepare()
    output = destination / (stem + '.tiled.png')
    reader.baker.run(['--no-smoothing', destination / (stem + '.tmj'), output])
    with Image.open(output) as image:
        rgba = image.convert('RGBA')
        report = {'renderer': reader.baker.executable.name, 'renderer_version': reader.baker.version, 'renderer_digest': reader.baker.identity,
                  'source': stem + '.tmj', 'size': list(image.size),
                  'pixels': [list(rgba.getpixel((x, y))) for y in range(image.height) for x in range(image.width)],
                  'nontransparent_pixels': [[x, y, *rgba.getpixel((x, y))] for y in range(image.height) for x in range(image.width) if rgba.getpixel((x, y))[3]]}
    (destination / (stem + '.rgba.json')).write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    return report


if __name__ == '__main__':
    prepare(sys.argv[1])
    if '--reference' in sys.argv[2:]:
        import json
        print(json.dumps(raster_reference(sys.argv[1], 'group-reference'), indent=2))
    if '--fit-reference' in sys.argv[2:]:
        import json
        print(json.dumps(raster_reference(sys.argv[1], 'fit-reference'), indent=2))
