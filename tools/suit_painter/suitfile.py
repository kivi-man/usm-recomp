"""The .suit file: a painted suit as the game loads it (sdk/runtime/gpu/painted_suit.cpp), from assets/suits/.

SUT2, name (64 bytes, UTF-8), model (16 bytes), numbers of sections and pictures; for each section: what the game's own draw
is known by (vertices, indices, first vertex's position), the picture, numbers of our vertices and indices, the picture
of its finish; for each picture:
width, height, levels, bytes; then the sections' vertices (32 bytes, as the game's, with our texture coordinates) and indices
(uint16, triangles), then the pictures (BC7 with mip levels),
then "ICON" and the picture for the game's costume page (128 x 128, BGRA). A finish picture has the
shine in red, the glow in green, in blue how much the round shading is one of the last picture's halves instead of the game's
(left soft, right ink) and in alpha how much of that is ink. Holds the game's mesh: never share or publish it."""
import ctypes, json, os, struct
import numpy as np
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(os.path.dirname(HERE))

def pack(px):
    """BC7 with all mip levels"""
    dll = ctypes.CDLL(os.path.join(ROOT, 'build', 'bc7pack.dll')); dll.Pack.restype = ctypes.c_int64
    px = np.ascontiguousarray(px); h, w = px.shape[:2]; n = max(w, h).bit_length(); buf = np.empty(w * h * 3 // 2 + 65536, np.uint8)
    size = dll.Pack(px.ctypes.data_as(ctypes.c_void_p), w, h, n, buf.ctypes.data_as(ctypes.c_void_p))
    return w, h, n, buf[:size].tobytes()

def write(path, name, model_dir, colour, finish, icon=None):
    """colour, finish: (size, size, 4) uint8 pictures in our layout; finish's red is the shine, its green the glow, blue and alpha the shading"""
    info = json.load(open(f'{model_dir}/model.json', encoding='utf-8')); blob = open(f'{model_dir}/model.bin', 'rb').read()
    near = colour.copy(); near[..., 3] = 255
    size = near.shape[0]; m = np.fromfile(f'{model_dir}/far.bin', '<f4').reshape(512, 512, 2); pictures = []
    for px, void in ((near, (0, 0, 0, 255)), (finish, (0, 0, 0, 0))):
        # by channel: a picture's own scaling would weigh the colours by the alpha
        small = np.stack([np.asarray(Image.fromarray(px[..., c]).reduce(max(1, size // 1024))) for c in range(4)], -1); s = small.shape[0]
        at = np.clip((m * s).astype(int), 0, s - 1); far = small[at[..., 1], at[..., 0]].copy(); far[m[..., 0] < 0] = void
        pictures += [pack(px if px is near else small), pack(far)]
    balls = [np.asarray(Image.open(os.path.join(os.path.dirname(model_dir), 'spheres', f'us_char_spheremap_{x}.png')).convert('RGBA')) for x in (info.get('soft', 'us_char_spheremap_noink_3')[18:], 'ink')]
    pictures.append(pack(np.concatenate(balls, 1)))
    heads, data = b'', b''; count = 0
    for lod, L in enumerate(info['lods']):
        v = np.frombuffer(blob, np.uint8, L['game'][1], L['game'][0]).reshape(-1, 32); ix = np.frombuffer(blob, '<u4', L['index'][1] // 4, L['index'][0])
        # the game's draws and what is in each: a model that stands in for the game's has several parts in one, and in some none
        draws = [(dict(vertices=x['game_vertices'], indices=x['game_indices'], first=x['first']), [x]) for x in L['sections']]
        if 'draws' in L: draws = [(g, [x for x in L['sections'] if x['into'] == i]) for i, g in enumerate(L['draws'])]
        for g, xs in draws:
            base = np.cumsum([0] + [x['vertices'] for x in xs]); vs = [v[x['vertex']:x['vertex'] + x['vertices']] for x in xs] or [v[:1]]
            part = np.concatenate([ix[x['index']:x['index'] + x['indices']] - x['vertex'] + b for x, b in zip(xs, base)] or [np.zeros(3, int)]); vs = np.concatenate(vs)
            if part.max(initial=0) > 65535: raise ValueError('too many vertices')
            heads += struct.pack('<2I3f4I', g['vertices'], g['indices'], *g['first'], lod, len(vs), len(part), 2 + lod); count += 1
            data += vs.tobytes() + part.astype('<u2').tobytes(); data += b'\0' * (-len(data) % 4)
    out = struct.pack('<4s64s16s2I', b'SUT2', name.encode('utf-8')[:63], info.get('game', info['id']).encode(), count, len(pictures)) + heads
    out += b''.join(struct.pack('<4I', *p[:3], len(p[3])) for p in pictures) + data + b''.join(p[3] for p in pictures)
    if icon: out += b'ICON' + np.frombuffer(icon, np.uint8).reshape(-1, 4)[:, [2, 1, 0, 3]].tobytes()
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + '.tmp', 'wb') as f: f.write(out)
    os.replace(path + '.tmp', path); return len(out)
