"""The press photographs of the grave scene's newspapers, for Blender: run by tools/papers.py.
  blender -b --factory-startup -P papers_scene.py -- FOLDER [name ...]     reads papers_models.py's files, writes FOLDER/shot_<name>.png"""
import math, random, sys
import bpy, numpy as np
from mathutils import Vector
A = sys.argv[sys.argv.index('--') + 1:]; IN = A[0]; ONLY = A[1:]
C, D = bpy.context, bpy.data

def clear():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    s = bpy.context.scene; s.render.engine = 'CYCLES'; s.cycles.samples = 64; s.cycles.use_denoising = True
    s.view_settings.view_transform = 'Standard'
    w = D.worlds.new('w'); s.world = w; w.use_nodes = True
    return s, w.node_tree.nodes['Background']

def nodes(name):
    m = D.materials.new(name); m.use_nodes = True; return m, m.node_tree, m.node_tree.nodes['Principled BSDF']

def plain(name, grey, rough=0.8, glow=0.0, bump=0.0, scale=6.0):
    m, t, b = nodes(name); b.inputs['Base Color'].default_value = (grey, grey, grey, 1); b.inputs['Roughness'].default_value = rough
    if glow: b.inputs['Emission Color'].default_value = (1, 1, 1, 1); b.inputs['Emission Strength'].default_value = glow
    if bump:
        n = t.nodes.new('ShaderNodeTexNoise'); n.inputs['Scale'].default_value = scale; n.inputs['Detail'].default_value = 9
        u = t.nodes.new('ShaderNodeBump'); u.inputs['Strength'].default_value = bump; t.links.new(n.outputs[0], u.inputs['Height']); t.links.new(u.outputs[0], b.inputs['Normal'])
        r = t.nodes.new('ShaderNodeMapRange'); r.inputs['To Min'].default_value = grey * 0.45; r.inputs['To Max'].default_value = grey * 1.5
        t.links.new(n.outputs[0], r.inputs[0]); t.links.new(r.outputs[0], b.inputs['Base Color'])
    return m

def body(name, at, turn=0.0, size=1.0, rough=0.55, dark=1.0, floor=None):
    d = np.load(f'{IN}/{name}.npz'); v = d['v'] * size; low = floor * size if floor is not None else v[:, 1].min()
    m = D.meshes.new(name); m.from_pydata([(x, -z, y - low) for x, y, z in v.tolist()], [], d['t'].tolist())
    uv = m.uv_layers.new(name='uv'); at_ = d['uv'][d['t'].ravel()]
    uv.data.foreach_set('uv', np.column_stack([at_[:, 0], 1 - at_[:, 1]]).astype(np.float32).ravel())
    kinds = sorted(set(d['tex'].tolist())); m.polygons.foreach_set('material_index', [kinds.index(k) for k in d['tex'].tolist()]); m.polygons.foreach_set('use_smooth', [True] * len(m.polygons))
    for k in kinds:
        q, t, b = nodes(f'{k:08x}'); i = t.nodes.new('ShaderNodeTexImage'); i.image = D.images.load(f'{IN}/{k:08x}.png')
        h = t.nodes.new('ShaderNodeHueSaturation'); h.inputs['Value'].default_value = dark; t.links.new(i.outputs[0], h.inputs['Color']); t.links.new(h.outputs[0], b.inputs['Base Color'])
        b.inputs['Roughness'].default_value = rough; m.materials.append(q)
    o = D.objects.new(name, m); C.scene.collection.objects.link(o); o.location = at; o.rotation_euler = (0, 0, turn)
    w = o.modifiers.new('w', 'WELD'); w.merge_threshold = 0.0006 * size
    s = o.modifiers.new('s', 'SUBSURF'); s.levels = s.render_levels = 2
    return o

def box(x, y, z, sx, sy, sz, mat, bevel=0.0):
    bpy.ops.mesh.primitive_cube_add(size=1, location=(x, y, z + sz / 2)); o = C.object; o.scale = (sx, sy, sz)
    o.data.materials.append(mat)
    if bevel: b = o.modifiers.new('b', 'BEVEL'); b.width = bevel; b.segments = 3
    return o

def windows(seed, glow, lit=0.25, wall=0.05):
    """a house front with rows of windows, some lit"""
    m, t, b = nodes('house'); g = t.nodes.new('ShaderNodeNewGeometry'); sep = t.nodes.new('ShaderNodeSeparateXYZ'); t.links.new(g.outputs['Position'], sep.inputs[0])
    def op(kind, a, k=None):
        n = t.nodes.new('ShaderNodeMath'); n.operation = kind
        for i, x in enumerate((a, k)):
            if x is None: continue
            if isinstance(x, (int, float)): n.inputs[i].default_value = x
            else: t.links.new(x, n.inputs[i])
        return n.outputs[0]
    u = op('DIVIDE', op('ADD', op('ADD', sep.outputs[0], sep.outputs[1]), 500.3 + seed * 7), 1.5); v = op('DIVIDE', op('ADD', sep.outputs[2], 500), 2.7)
    inside = op('MULTIPLY', op('LESS_THAN', op('ABSOLUTE', op('SUBTRACT', op('FRACT', u), 0.5)), 0.27), op('LESS_THAN', op('ABSOLUTE', op('SUBTRACT', op('FRACT', v), 0.5)), 0.31))
    n = t.nodes.new('ShaderNodeTexWhiteNoise'); n.noise_dimensions = '3D'; c = t.nodes.new('ShaderNodeCombineXYZ')
    t.links.new(op('FLOOR', u), c.inputs[0]); t.links.new(op('FLOOR', v), c.inputs[1]); c.inputs[2].default_value = seed; t.links.new(c.outputs[0], n.inputs[0])
    on = op('MULTIPLY', inside, op('MULTIPLY', op('LESS_THAN', n.outputs[0], lit), op('ADD', op('MULTIPLY', op('FRACT', op('MULTIPLY', n.outputs[0], 97.0)), 0.95), 0.05)))
    pane = t.nodes.new('ShaderNodeMix'); pane.data_type = 'RGBA'; t.links.new(inside, pane.inputs[0]); pane.inputs[6].default_value = (wall, wall, wall, 1); pane.inputs[7].default_value = (wall * 0.3,) * 3 + (1,)
    t.links.new(pane.outputs[2], b.inputs['Base Color']); b.inputs['Emission Color'].default_value = (1, 1, 1, 1); t.links.new(op('MULTIPLY', on, glow), b.inputs['Emission Strength'])
    return m

def city(seed, near, far, base, glow, wall=0.05, lit=0.25, high=1.0, spread=1.0):
    r = random.Random(seed); mats = [windows(k, glow, lit, wall * (0.6 + 0.25 * k)) for k in range(5)]
    for k in range(120):
        y = near + (far - near) * r.random() ** 0.8; x = (r.random() - 0.5) * (y * 1.9 + 40) * spread; w = 9 + 16 * r.random(); h = (18 + 75 * r.random() ** 2.2) * high
        box(x, y, base, w, 9 + 14 * r.random(), h, r.choice(mats))
        if r.random() < 0.35: box(x, y, base + h, w * 0.5, 6, 5 + 8 * r.random(), mats[0])
        if r.random() < 0.18: box(x + w * 0.2, y, base + h, 0.5, 0.5, 14, mats[0])
        if r.random() < 0.3:                      # a water tower
            bpy.ops.mesh.primitive_cylinder_add(radius=2, depth=4, location=(x - w * 0.2, y - 2, base + h + 2)); C.object.data.materials.append(mats[0])
            bpy.ops.mesh.primitive_cone_add(radius1=2.2, depth=1.8, location=(x - w * 0.2, y - 2, base + h + 4.9)); C.object.data.materials.append(mats[0])

def light(kind, at, power, to=None, size=1.0, angle=None):
    l = D.lights.new('l', kind); l.energy = power; o = D.objects.new('l', l); C.scene.collection.objects.link(o); o.location = at
    if kind == 'AREA': l.size = size
    elif kind != 'SUN': l.shadow_soft_size = size
    else: l.angle = size
    if angle: l.spot_size = angle; l.spot_blend = 0.6
    if to is not None: o.rotation_euler = (Vector(to) - Vector(at)).to_track_quat('-Z', 'Y').to_euler()
    return o

def line(points, thick, mat):
    c = D.curves.new('line', 'CURVE'); c.dimensions = '3D'; c.bevel_depth = thick; c.bevel_resolution = 2; s = c.splines.new('NURBS'); s.points.add(len(points) - 1); s.order_u = 3; s.use_endpoint_u = True
    for p, q in zip(s.points, points): p.co = (*q, 1)
    o = D.objects.new('line', c); C.scene.collection.objects.link(o); c.materials.append(mat); return o

def haze(s, density, half=60.0):
    m = D.materials.new('haze'); m.use_nodes = True; t = m.node_tree; t.nodes.remove(t.nodes['Principled BSDF']); v = t.nodes.new('ShaderNodeVolumePrincipled'); v.inputs['Density'].default_value = density
    t.links.new(v.outputs[0], t.nodes['Material Output'].inputs['Volume']); box(0, 0, -5, half * 2, half * 2, 40, m)

def shoot(s, name, at, to, mm, size, roll=0.0, stop=None, focus=None):
    c = D.cameras.new('c'); c.lens = mm; o = D.objects.new('c', c); s.collection.objects.link(o); o.location = at
    q = (Vector(to) - Vector(at)).to_track_quat('-Z', 'Y'); o.rotation_euler = q.to_euler(); o.rotation_euler.rotate_axis('Z', roll); s.camera = o
    if stop: c.dof.use_dof = True; c.dof.aperture_fstop = stop; c.dof.focus_distance = focus or (Vector(to) - Vector(at)).length
    s.render.resolution_x, s.render.resolution_y = size; s.render.filepath = f'{IN}/shot_{name}.png'; bpy.ops.render.render(write_still=True)

def ledge(mat, wide=40.0):
    """a roof's edge: the top at 0, the street beyond"""
    box(0, 0.55, -0.35, wide, 1.3, 0.35, mat, 0.03); box(0, 0.62, -0.62, wide, 1.05, 0.3, mat, 0.03); box(0, 0.75, -7, wide, 0.8, 6.5, mat)

def empty():
    s, sky = clear(); sky.inputs[0].default_value = (0.022, 0.022, 0.022, 1)
    stone = plain('stone', 0.32, 0.85, bump=0.35, scale=3); ledge(stone)
    web = plain('web', 0.95, 0.4, glow=0.5); r = random.Random(4)
    def rope(at, ends, thick, spread):
        for k in range(3): line([p + Vector((thick * 1.5 * math.cos(i * 1.7 + k * 2.1), thick * 1.5 * math.sin(i * 1.7 + k * 2.1), 0)) for i, p in enumerate(at)], thick, web)
        way = (at[-1] - at[-2]).normalized()
        for k in range(ends):
            q = [at[-1]]
            for i in range(5): q.append(q[-1] + way * 0.075 + Vector((r.random() - 0.5, r.random() - 0.5, r.random() - 0.5)) * spread)
            line(q, thick * 0.42, web)
    # it comes from a roof higher up and swings in the wind, torn; what is left of its other end still sticks to the edge
    rope([Vector((-1.75 + 2.35 * t ** 1.5, 0.15, 3.6 - 2.75 * t)) for t in [i / 13 for i in range(14)]], 9, 0.010, 0.13)
    foot = Vector((1.35, 0.05, 0.0))
    rope([foot + Vector((-0.02 * i - 0.018 * i * i, 0.02, 0.085 * i - 0.004 * i * i)) for i in range(6)], 6, 0.009, 0.12)
    for k in range(9):
        a = k * 0.7 + 0.2; line([foot + Vector((0, 0, 0.05)), foot + Vector((math.cos(a) * 0.13, math.sin(a) * 0.07, 0.012)), foot + Vector((math.cos(a) * (0.2 + 0.12 * r.random()), math.sin(a) * 0.15, 0.004))], 0.007, web)
    city(11, 45, 320, -70, 2.2, high=1.05); light('AREA', (-5, -6, 6), 300, (0, 0.3, 0.5), 1.2)
    shoot(s, 'empty', (0.85, -4.6, 1.75), (0.35, 2.0, 1.02), 34, (1500, 900), 0.03, 5.6, 4.9)

def roof_door(x, y, mat, dark):
    """the hut over a stairway: its door is 2.05 m high, for the size of who is beside it"""
    box(x, y + 1.1, 0, 2.3, 2.2, 2.75, mat, 0.02); box(x, y + 1.05, 2.75, 2.6, 2.5, 0.12, mat, 0.02); box(x, y - 0.02, 0, 1.04, 0.06, 2.12, plain('frame', 0.30)); box(x, y - 0.05, 0, 0.90, 0.06, 2.05, dark)

def swinging():
    """Peter by day, above a street, light, on his line"""
    s, sky = clear(); sky.inputs[0].default_value = (0.85, 0.85, 0.85, 1)
    o = body('peter_swing', (0, 0, 0), math.radians(-28), 0.90, 0.5, 0.62, floor=0.0); hands = np.load(f'{IN}/peter_swing.npz')['hands'] * 0.9
    x, y, z = hands[int(hands[1][1] > hands[0][1])]; c, n = math.cos(o.rotation_euler.z), math.sin(o.rotation_euler.z); hand = Vector((x * c + y * 0 + z * n, x * n - z * c, y))
    web = plain('web', 0.10, 0.6); line([hand + Vector((-0.02, 0, -0.05)), hand + Vector((0.5, 0.12, 1.5)), hand + Vector((2.6, 0.6, 7.0))], 0.010, web)
    # houses along a street far below, one of them near
    near = windows(3, 0.0, 0, 0.42); box(-8.6, 9, -40, 9, 14, 52, near); city(8, 45, 260, -60, 0.0, wall=0.55, high=0.95)
    light('SUN', (4, -5, 7), 2.6, (0, 0, 0), 0.02)
    shoot(s, 'peter', (0.1, -5.6, -0.75), (0.05, 0, 0.12), 55, (980, 1040), 0.10, 5.6, 5.6)

def looming():
    """the other one by night, on a roof's edge, looking this way"""
    s, sky = clear(); sky.inputs[0].default_value = (0.016,) * 3 + (1,)
    stone = plain('stone', 0.25, 0.85, bump=0.35, scale=3); box(0, 0, -0.35, 40, 1.1, 0.35, stone, 0.03); box(0, 0.1, -8, 40, 0.8, 7.7, stone); box(0, 12, -0.6, 40, 24, 0.3, stone)
    body('big_loom', (-0.25, 0.10, -0.015), 0.10, 0.99, 0.5, 0.8)
    wall = plain('wall', 0.20, 0.9, bump=0.5, scale=9); roof_door(1.75, 1.7, wall, plain('door', 0.055, 0.5))
    lamp = plain('lamp', 1, glow=9); bpy.ops.mesh.primitive_uv_sphere_add(radius=0.085, location=(1.75, 1.58, 2.42)); C.object.data.materials.append(lamp); light('POINT', (1.75, 1.40, 2.40), 20, None, 0.08)
    iron = plain('iron', 0.09, 0.5)
    for k in range(7): box(-1.35 - 0.55 * k, 0.9, -0.3, 0.045, 0.045, 1.35, iron)
    for h in (0.45, 1.02): box(-3.2, 0.9, h, 4.0, 0.05, 0.05, iron)
    city(5, 40, 300, -45, 2.0, wall=0.035)
    light('AREA', (-3.4, 2.6, 2.8), 300, (0, 0, 0.8), 0.8); light('AREA', (1.2, -5, 1.5), 150, (-0.2, 0, 0.75), 0.25)
    shoot(s, 'big', (0.45, -4.9, 0.72), (0.30, 0, 0.92), 50, (980, 1040), 0.05, 3.2, 4.8)

def killed():
    """the Goblin's great body across the whole picture, and behind it, small beside it, the man who did it"""
    s, sky = clear(); sky.inputs[0].default_value = (0.012, 0.012, 0.012, 1)
    road, t, b = nodes('road'); n = t.nodes.new('ShaderNodeTexNoise'); n.inputs['Scale'].default_value = 0.55; n.inputs['Detail'].default_value = 8
    r = t.nodes.new('ShaderNodeMapRange'); r.inputs['From Min'].default_value = 0.42; r.inputs['From Max'].default_value = 0.6; r.inputs['To Min'].default_value = 0.12; r.inputs['To Max'].default_value = 0.65
    t.links.new(n.outputs[0], r.inputs[0]); t.links.new(r.outputs[0], b.inputs['Roughness']); b.inputs['Base Color'].default_value = (0.05, 0.05, 0.05, 1)
    f = t.nodes.new('ShaderNodeTexNoise'); f.inputs['Scale'].default_value = 60; u = t.nodes.new('ShaderNodeBump'); u.inputs['Strength'].default_value = 0.12; t.links.new(f.outputs[0], u.inputs['Height']); t.links.new(u.outputs[0], b.inputs['Normal'])
    bpy.ops.mesh.primitive_plane_add(size=160); ground = C.object; ground.data.materials.append(road)
    goblin = body('goblin_lie', (0.35, 0.0, 0.0), math.radians(-84), 1.18, 0.55, 1.35, floor=-0.345)
    body('big_stand', (-0.45, 2.15, 0), math.radians(10), 0.99, 0.6, 0.22)
    wall = windows(2, 0.9, 0.16, 0.05)
    box(-13, 16, 0, 9, 40, 30, wall); box(13.5, 16, 0, 9, 40, 34, wall); box(0, 48, 0, 60, 8, 40, windows(3, 0.8, 0.16, 0.04))
    lamp = plain('lamp', 1, glow=60)
    for x, y in ((5.8, 11.5), (-6.2, 18), (5.8, 28)):
        box(x, y, 0, 0.12, 0.12, 5.4, plain('iron', 0.05)); bpy.ops.mesh.primitive_uv_sphere_add(radius=0.17, location=(x, y, 5.5)); C.object.data.materials.append(lamp); light('POINT', (x, y - 0.3, 5.4), 900, None, 0.2)
    light('SPOT', (0.5, 17, 1.1), 5200, (-0.3, 0.6, 0.9), 0.35, 0.9); light('SPOT', (-2.3, 17, 1.1), 4600, (-0.3, 0.6, 0.9), 0.35, 0.9)      # a car's lamps
    only = D.collections.new('lit'); [only.objects.link(o) for o in (goblin, ground)]                        # what a flash would show: the body, not him
    for l in (light('AREA', (4.5, -3.2, 3.4), 330, (0.8, 0, 0.6), 1.2), light('AREA', (-5.0, -1.5, 3.0), 150, (-0.6, 0, 0.5), 1.2)): l.light_linking.receiver_collection = only
    haze(s, 0.0055, 45)
    shoot(s, 'killed', (0.35, -6.6, 1.95), (0.10, 1.0, 1.02), 40, (1500, 900), -0.03, 5.6, 6.8)

S = {'empty': empty, 'peter': swinging, 'big': looming, 'killed': killed}
for k in ONLY or S: S[k]()
