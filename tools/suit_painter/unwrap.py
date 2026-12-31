"""Run inside Blender by extract.py: lays the pieces of a model out flat, upright and without overlaps."""
import sys
import bpy, bmesh
import numpy as np
tmp = sys.argv[sys.argv.index('--') + 1]
z = np.load(tmp + '/in.npz'); P, T, comp, part, own = z['P'], z['T'], z['comp'], z['part'], z['own']

def cross(a, b): return a[..., 0] * b[..., 1] - a[..., 1] * b[..., 0]

def mesh_of(P, T, comp):
    """each piece with vertices of its own"""
    key = comp[:, None].astype(np.int64) * (len(P) + 1) + T; u, inv = np.unique(key, return_inverse=True); inv = inv.reshape(-1, 3)
    me = bpy.data.meshes.new('m'); me.from_pydata(P[u % (len(P) + 1)].tolist(), [], inv.tolist()); me.validate()
    if len(me.polygons) != len(T): raise SystemExit('triangles lost')
    ob = bpy.data.objects.new('m', me); bpy.context.collection.objects.link(ob); bpy.context.view_layer.objects.active = ob; ob.select_set(True)
    me.uv_layers.new(name='uv'); return ob
def get(ob):
    a = np.empty(len(ob.data.loops) * 2, np.float32); ob.data.uv_layers[0].uv.foreach_get('vector', a); return a.reshape(-1, 3, 2).astype(float)
def put(ob, uv): ob.data.uv_layers[0].uv.foreach_set('vector', uv.astype(np.float32).ravel())
def op(ob, f, **k):
    bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT'); bpy.context.scene.tool_settings.use_uv_select_sync = True
    f(**k); bpy.ops.object.mode_set(mode='OBJECT')

def overlaps(uv, size=1024):
    """how much of a piece lies on itself or is turned over"""
    a = cross(uv[:, 1] - uv[:, 0], uv[:, 2] - uv[:, 0]) / 2; s = np.sign(a.sum()) or 1
    return -np.minimum(a * s, 0).sum() / max(np.abs(a).sum(), 1e-12)

bpy.ops.wm.read_factory_settings(use_empty=True)
ob = mesh_of(P, T, comp)
op(ob, bpy.ops.uv.unwrap, method='MINIMUM_STRETCH', fill_holes=True, no_flip=True, iterations=60, margin=0.001) if 'no_flip' in bpy.ops.uv.unwrap.get_rna_type().properties else op(ob, bpy.ops.uv.unwrap, method='ANGLE_BASED', margin=0.001)
uv = get(ob)
def stretch(c, uv):
    """how unevenly a piece's surface is spread over the picture: the ratio of its dense to its thin places, by surface"""
    k = comp == c; q = uv[k]; e = np.linalg.norm(np.cross(P[T[k][:, 1]] - P[T[k][:, 0]], P[T[k][:, 2]] - P[T[k][:, 0]]), axis=1)
    r = np.abs(cross(q[:, 1] - q[:, 0], q[:, 2] - q[:, 0])) / np.maximum(e, 1e-12); o = np.argsort(r); w = np.cumsum(e[o]) / max(e.sum(), 1e-12)
    return r[o][min(np.searchsorted(w, .95), len(o) - 1)] / max(r[o][np.searchsorted(w, .05)], 1e-12) + 100 * (overlaps(q) > 0.01)
first = {c: stretch(c, uv) for c in np.unique(comp)}
op(ob, bpy.ops.uv.unwrap, method='ANGLE_BASED', fill_holes=False, margin=0.001); other = get(ob); better = 0
for c, r in first.items():
    if r > 4 and stretch(c, other) < r: uv[comp == c] = other[comp == c]; better += 1; first[c] = stretch(c, other)
print('worst', sorted((round(float(r), 1), int((comp == c).sum())) for c, r in first.items() if (comp == c).sum() > 20)[-4:], 'laid out again', better)
E3 = np.linalg.norm(np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]]), axis=1) / 2
nrm = np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]])
bad = 0
for c in np.unique(comp):
    k = comp == c; q = uv[k]
    # upright: the direction in the picture that goes up on the body (outwards on the arms) points up; seen from outside
    p3 = P[T[k]]; a = cross(q[:, 1] - q[:, 0], q[:, 2] - q[:, 0]) / 2
    if a.sum() < 0: q[..., 0] *= -1; a = -a
    bad += overlaps(q) > 0.01
    h = p3[..., 1] if part[k][0] not in (2, 3, 4, 5) else np.abs(p3[..., 0]) * -1
    if part[k][0] in (8, 9): h = -p3[..., 2]
    A = np.concatenate([q.reshape(-1, 2), np.ones((q.size // 2, 1))], 1); g = np.linalg.lstsq(A, h.reshape(-1), rcond=None)[0][:2]
    if np.hypot(*g) > 1e-9:
        g /= np.hypot(*g); R = np.array([[g[1], g[0]], [-g[0], g[1]]]); q = q @ R
    size = E3[k].sum(); s = np.sqrt(size / max(np.abs(cross(q[:, 1] - q[:, 0], q[:, 2] - q[:, 0])).sum() / 2, 1e-12))
    # eyes and the head get more of the picture
    q = (q - q.reshape(-1, 2).min(0)) * s * (1.9 if own[k][0] >= 100 else 1.45 if part[k][0] == 1 else 1)
    uv[k] = q + [0, 0]
x = 0
for c in np.unique(comp): k = comp == c; uv[k] += [x, 0]; x += np.ptp(uv[k].reshape(-1, 2)[:, 0]) + 0.02
put(ob, uv / x)
op(ob, bpy.ops.uv.pack_islands, rotate=False, scale=True, margin_method='FRACTION', margin=0.0035, shape_method='CONCAVE')
uv = get(ob); uv[..., 1] = 1 - uv[..., 1]                # the game's v goes down
a = np.abs(cross(uv[:, 1] - uv[:, 0], uv[:, 2] - uv[:, 0])).sum() / 2
print('pieces', len(np.unique(comp)), 'folded', bad, 'used', round(float(a), 3), 'range', uv.min(), uv.max())
np.savez(tmp + '/out.npz', uv=uv)
