"""assets/suit_face.bin: the part of Peter's face seen through the broken lens (sdk/runtime/gpu/suit_damage.cpp).

    python -I tools/suit_face.py H:/Oyun dist-retail/assets/suit_face.bin

Reads the browser game's own cut of it (public/models/spiderman/peter_face.json, made there by tools/spidey_damage_face.py
from the game's unmasked model) and its two textures. Game content: never publish the file.
SFC1, the left lens in the mesh's units (centre, x, y, normal, the eye in x y: 14 floats), the number of parts, then for
each: vertices, picture's width and height; vertices as triangles (position, normal, texture); the picture, RGBA.
"""
import json
import struct
import sys
from pathlib import Path

from PIL import Image


def main():
    models, out = Path(sys.argv[1]) / 'public' / 'models', Path(sys.argv[2])
    face = json.loads((models / 'spiderman' / 'peter_face.json').read_text(encoding='utf-8'))
    lens = face['lens']
    data = b'SFC1' + struct.pack('<14f', *lens['c'], *lens['ex'], *lens['ey'], *lens['n'], *lens['eye'])
    data += struct.pack('<I', len(face['subs']))
    for sub in face['subs']:
        picture = Image.open(models / 'spiderman_maskesiz' / (sub['texture'] + '.png')).convert('RGBA')
        data += struct.pack('<3I', len(sub['index']), *picture.size)
        for i in sub['index']:
            data += struct.pack('<8f', *sub['position'][i * 3:i * 3 + 3], *sub['normal'][i * 3:i * 3 + 3], *sub['uv'][i * 2:i * 2 + 2])
        data += picture.tobytes()
    out.write_bytes(data)
    print(out, len(data), 'bytes,', len(face['subs']), 'parts')


if __name__ == '__main__':
    main()
