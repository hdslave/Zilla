# SPDX-License-Identifier: MIT
# Renders Zilla's robots with Blender. Normal builds use the packed art/panel.bin.
#   blender -b -P tools/art/robots.py -- build/art/robots intergalactic clockwork classic crystal glass droid planet circuit daft
#   blender -b -P tools/art/console.py -- build/art/console
#   python3 tools/art/bake.py build/art art/panel.bin
import bpy, math, sys
from mathutils import Vector
args = sys.argv[sys.argv.index('--') + 1:]
OUT, NAMES = args[0], args[1:]
SAMPLES = 64

def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    s = bpy.context.scene
    s.render.engine = 'CYCLES'
    p = bpy.context.preferences.addons['cycles'].preferences
    try:
        p.compute_device_type = 'METAL'; p.get_devices()
        for d in p.devices: d.use = True
        s.cycles.device = 'GPU'
    except Exception: pass
    s.cycles.samples = SAMPLES; s.cycles.adaptive_threshold = .03; s.cycles.use_denoising = True
    s.render.resolution_x, s.render.resolution_y = 816, 1080
    s.view_settings.view_transform = 'AgX'; s.view_settings.look = 'AgX - Medium High Contrast'
    s.render.image_settings.file_format = 'PNG'
    return s

def rgb(h, a=1.0):
    v = [int(h[i:i+2], 16) / 255 for i in (0, 2, 4)]
    return tuple(c / 12.92 if c <= .04045 else ((c + .055) / 1.055) ** 2.4 for c in v) + (a,)

def mat(name, color, metal=0.0, rough=.35, coat=0.0, emit=0.0, wear=0.0, trans=0.0, bump=0.0):
    m = bpy.data.materials.new(name); m.use_nodes = True
    n, l = m.node_tree.nodes, m.node_tree.links
    b = n['Principled BSDF']; c = rgb(color)
    b.inputs['Base Color'].default_value = c
    b.inputs['Metallic'].default_value = metal
    b.inputs['Roughness'].default_value = rough
    b.inputs['Coat Weight'].default_value = coat; b.inputs['Coat Roughness'].default_value = .08
    b.inputs['Transmission Weight'].default_value = trans
    if emit:
        b.inputs['Emission Color'].default_value = c; b.inputs['Emission Strength'].default_value = emit
    if wear:  # bare metal where the edges are rubbed
        g = n.new('ShaderNodeNewGeometry'); bev = n.new('ShaderNodeBevel'); bev.inputs['Radius'].default_value = .045
        d = n.new('ShaderNodeVectorMath'); d.operation = 'DOT_PRODUCT'
        l.new(bev.outputs[0], d.inputs[0]); l.new(g.outputs['Normal'], d.inputs[1])
        nz = n.new('ShaderNodeTexNoise'); nz.inputs['Scale'].default_value = 9; nz.inputs['Detail'].default_value = 8
        r = n.new('ShaderNodeMapRange'); r.inputs[1].default_value = .985; r.inputs[2].default_value = .90
        l.new(d.outputs['Value'], r.inputs[0])
        r2 = n.new('ShaderNodeMapRange'); r2.inputs[1].default_value = .42; r2.inputs[2].default_value = .58
        l.new(nz.outputs[0], r2.inputs[0])
        mu = n.new('ShaderNodeMath'); mu.operation = 'MULTIPLY'; l.new(r.outputs[0], mu.inputs[0]); l.new(r2.outputs[0], mu.inputs[1])
        mw = n.new('ShaderNodeMath'); mw.operation = 'MULTIPLY'; mw.inputs[1].default_value = wear; l.new(mu.outputs[0], mw.inputs[0])
        mx = n.new('ShaderNodeMix'); mx.data_type = 'RGBA'; mx.inputs[6].default_value = c; mx.inputs[7].default_value = rgb('b9b2a4')
        l.new(mw.outputs[0], mx.inputs[0]); l.new(mx.outputs[2], b.inputs['Base Color'])
        mm = n.new('ShaderNodeMath'); mm.operation = 'MAXIMUM'; mm.inputs[1].default_value = metal
        l.new(mw.outputs[0], mm.inputs[0]); l.new(mm.outputs[0], b.inputs['Metallic'])
    if bump:
        nz = n.new('ShaderNodeTexNoise'); nz.inputs['Scale'].default_value = 60; nz.inputs['Detail'].default_value = 6
        bp = n.new('ShaderNodeBump'); bp.inputs['Strength'].default_value = bump; bp.inputs['Distance'].default_value = .02
        l.new(nz.outputs[0], bp.inputs['Height']); l.new(bp.outputs[0], b.inputs['Normal'])
    return m

def finish(o, m, bevel, seg=5):
    o.data.materials.append(m)
    if bevel:
        b = o.modifiers.new('b', 'BEVEL'); b.width = bevel; b.segments = seg; b.limit_method = 'ANGLE'; b.angle_limit = .6
    for p in o.data.polygons: p.use_smooth = True
    w = o.modifiers.new('w', 'WEIGHTED_NORMAL'); w.keep_sharp = True
    return o
# x right, z up, y away from the camera (the camera looks along +y)
def box(m, x, y, z, w, d, h, bevel=.06, rot=(0, 0, 0)):
    bpy.ops.mesh.primitive_cube_add(size=1, location=(x, y, z), rotation=rot); o = bpy.context.object
    o.scale = (w, d, h); bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    return finish(o, m, bevel)
def cyl(m, x, y, z, r, d, axis='y', bevel=.03, verts=96, r2=None):
    rot = {'y': (math.pi / 2, 0, 0), 'x': (0, math.pi / 2, 0), 'z': (0, 0, 0)}[axis]
    if r2 is None: bpy.ops.mesh.primitive_cylinder_add(radius=r, depth=d, location=(x, y, z), rotation=rot, vertices=verts)
    else: bpy.ops.mesh.primitive_cone_add(radius1=r, radius2=r2, depth=d, location=(x, y, z), rotation=rot, vertices=verts)
    return finish(bpy.context.object, m, bevel)
def ball(m, x, y, z, r, sx=1, sy=1, sz=1):
    bpy.ops.mesh.primitive_uv_sphere_add(radius=r, location=(x, y, z), segments=96, ring_count=48); o = bpy.context.object
    o.scale = (sx, sy, sz); return finish(o, m, 0)
def ring(m, x, y, z, r, t, axis='y'):
    rot = {'y': (math.pi / 2, 0, 0), 'x': (0, math.pi / 2, 0), 'z': (0, 0, 0)}[axis]
    bpy.ops.mesh.primitive_torus_add(major_radius=r, minor_radius=t, location=(x, y, z), rotation=rot, major_segments=128, minor_segments=24)
    return finish(bpy.context.object, m, 0)
def tube(m, pts, r):
    c = bpy.data.curves.new('t', 'CURVE'); c.dimensions = '3D'; c.bevel_depth = r; c.bevel_resolution = 8
    s = c.splines.new('BEZIER'); s.bezier_points.add(len(pts) - 1)
    for p, q in zip(s.bezier_points, pts):
        p.co = q; p.handle_left_type = p.handle_right_type = 'AUTO'
    o = bpy.data.objects.new('t', c); bpy.context.collection.objects.link(o); c.materials.append(m); return o
def bolts(m, pts, r=.045, y=-.62):
    for x, z in pts:
        cyl(m, x, y, z, r, .05, bevel=.015, verts=24)

def light(x, y, z, sx, sy, power, color, target=(0, 0, 0)):
    d = bpy.data.lights.new('l', 'AREA'); d.shape = 'RECTANGLE'; d.size, d.size_y = sx, sy; d.energy = power; d.color = rgb(color)[:3]
    o = bpy.data.objects.new('l', d); bpy.context.collection.objects.link(o); o.location = (x, y, z)
    o.rotation_euler = (Vector(target) - Vector((x, y, z))).to_track_quat('-Z', 'Y').to_euler()
    return o

def stage(s, rim, back, key='fff1dd'):
    cam = bpy.data.cameras.new('c'); cam.lens = 112; cam.sensor_width = 36; cam.sensor_fit = 'HORIZONTAL'
    co = bpy.data.objects.new('c', cam); bpy.context.collection.objects.link(co)
    co.location = (0, -11.6, -.22); co.rotation_euler = (math.pi / 2, 0, 0); s.camera = co
    w = bpy.data.worlds.new('w'); s.world = w; w.use_nodes = True
    n, l = w.node_tree.nodes, w.node_tree.links
    bg = n['Background']; tc = n.new('ShaderNodeTexCoord'); g = n.new('ShaderNodeSeparateXYZ'); r = n.new('ShaderNodeValToRGB')
    l.new(tc.outputs['Generated'], g.inputs[0]); l.new(g.outputs['Z'], r.inputs[0]); l.new(r.outputs[0], bg.inputs[0])
    r.color_ramp.elements[0].color = (.006, .007, .010, 1); r.color_ramp.elements[0].position = .35
    r.color_ramp.elements[1].color = (.10, .11, .13, 1); r.color_ramp.elements[1].position = 1
    bg.inputs[1].default_value = 1.1
    # wall with a pool of the voice's colour behind the head
    wall = mat('wall', back, rough=.75)
    bpy.ops.mesh.primitive_plane_add(size=14, location=(0, 3.2, 0), rotation=(math.pi / 2, 0, 0)); bpy.context.object.data.materials.append(wall)
    light(0, 1.6, .2, 1.4, 1.4, 60, rim, target=(0, 3.2, .1))
    light(-3.6, -4.2, 4.4, 2.6, 2.6, 520, key)                    # key, top left
    light(3.9, -2.2, .6, .5, 3.6, 190, rim)                       # rim strips either side
    light(-3.9, -.6, .2, .35, 3.6, 150, rim)
    light(0, -.8, 4.6, 4.5, .7, 220, 'ffffff')                    # long softbox above, for the crown
    light(0, -5.5, -3.8, 4, 1, 40, rim)

GLASS = lambda c='06080a': mat('glass', c, rough=.06, coat=1.0)
def mouth(frame, x=0, z=-.52, w=1.62, h=.62, y=-.62, depth=.10, bevel=.07):
    """A recessed black window; the panel draws the voice in it."""
    box(frame, x, y, z, w + .20, depth, h + .20, bevel)
    box(mat('well', '030405', rough=.5), x, y - depth / 2 - .004, z, w, .02, h, .04)
def round_eye(frame, x, z, r=.33, y=-.62, inner='07090b'):
    cyl(frame, x, y - .03, z, r + .09, .20, bevel=.05)
    cyl(mat('dish', inner, rough=.35, metal=.3), x, y - .13, z, r, .03, bevel=.01)
    ring(mat('er', '1a1c1e', metal=1, rough=.3), x, y - .145, z, r * .66, .018)

def intergalactic():
    paint = mat('paint', 'e8dcc0', rough=.38, coat=.6, wear=.9); org = mat('org', 'e2641a', rough=.32, coat=.8, wear=.8)
    steel = mat('steel', 'b9bcbd', metal=1, rough=.24); dark = mat('dark', '24221f', rough=.5)
    box(paint, 0, 0, 0, 2.5, 1.2, 2.0, .26)
    box(org, 0, -.02, .97, 2.02, 1.0, .16, .06)
    box(dark, 0, -.57, .36, 2.06, .10, .92, .14)
    for x in (-.55, .55): round_eye(steel, x, .36)
    mouth(org)
    for s in (-1, 1):
        cyl(steel, s * 1.36, 0, .10, .34, .22, 'x', .05); cyl(org, s * 1.50, 0, .10, .22, .18, 'x', .05); ball(steel, s * 1.62, 0, .10, .09)
    cyl(steel, 0, 0, 1.12, .20, .12, 'z', .03); cyl(steel, 0, 0, 1.20, .035, .16, 'z', .0); ball(org, 0, 0, 1.31, .115)
    bolts(steel, [(-1.08, .84), (1.08, .84), (-1.08, -.84), (1.08, -.84)])
    cyl(steel, 0, .1, -1.12, .55, .30, 'z', .04); cyl(dark, 0, .1, -1.36, .72, .26, 'z', .06)
    return 'ff9a2e', '2a1a0c'


def wood():
    m = mat('wood', '6b3a1c', rough=.38, coat=.5); n, l = m.node_tree.nodes, m.node_tree.links
    tc = n.new('ShaderNodeTexCoord'); mp = n.new('ShaderNodeMapping'); mp.inputs['Scale'].default_value = (5, 5, .7)
    nz = n.new('ShaderNodeTexNoise'); nz.inputs['Scale'].default_value = 5; nz.inputs['Detail'].default_value = 9; nz.inputs['Distortion'].default_value = 1.2
    r = n.new('ShaderNodeValToRGB'); r.color_ramp.elements[0].color = rgb('351808'); r.color_ramp.elements[1].color = rgb('a8622d')
    r.color_ramp.elements[0].position = .35; r.color_ramp.elements[1].position = .68
    l.new(tc.outputs['Object'], mp.inputs[0]); l.new(mp.outputs[0], nz.inputs[0]); l.new(nz.outputs[0], r.inputs[0])
    l.new(r.outputs[0], n['Principled BSDF'].inputs['Base Color']); return m

def clockwork():
    w = wood(); black = mat('black', '1b1b1c', rough=.55, bump=.25); brass = mat('brass', 'd8a24a', metal=1, rough=.25); steel = mat('steel', 'c4c6c6', metal=1, rough=.22)
    knob = mat('knob', '101010', rough=.35, coat=.4)
    box(black, 0, 0, 0, 2.2, 1.2, 2.0, .05)
    for s in (-1, 1): box(w, s * 1.20, -.06, 0, .30, 1.36, 2.16, .06)
    box(steel, 0, -.58, .86, 2.1, .08, .03, .01); box(steel, 0, -.58, -.90, 2.1, .08, .03, .01)
    for x in (-.52, .52): round_eye(brass, x, .30, .32)
    mouth(steel, bevel=.03)
    for i in range(6):
        x = -.875 + i * .35; cyl(steel, x, -.62, .87, .085, .06, bevel=.02); cyl(mat('hole', '020202'), x, -.655, .87, .045, .02, bevel=0)
    for s in (-1, 1):
        cyl(knob, s * 1.50, 0, .12, .36, .30, 'x', .04, 20); cyl(steel, s * 1.665, 0, .12, .24, .03, 'x', .01)
    red = mat('cable', 'd5451c', rough=.45, coat=.3)
    tube(red, [(-.875, -.66, .87), (-.80, -1.02, 1.02), (-.35, -1.12, 1.28), (.22, -1.02, 1.10), (.175, -.66, .87)], .042)
    tube(mat('cable2', 'e8b23a', rough=.45, coat=.3), [(.525, -.66, .87), (.70, -1.0, 1.12), (1.15, -.9, 1.24), (1.52, -.4, .95), (1.50, -.05, .50)], .042)
    cyl(steel, 0, .1, -1.14, .50, .26, 'z', .03); cyl(knob, 0, .1, -1.36, .74, .24, 'z', .05)
    return 'ffb04a', '26180c'

def classic():
    ham = mat('ham', '7f8f93', metal=.55, rough=.34, coat=.4, wear=.8, bump=.35); dark = mat('dark', '1c1f20', rough=.5); steel = mat('steel', 'c9cccc', metal=1, rough=.2)
    am = mat('am', 'e8a02c', rough=.35, coat=.7, wear=.6)
    box(ham, 0, 0, -.03, 2.36, 1.2, 1.94, .10); box(ham, 0, .02, 1.02, 1.7, .95, .26, .08)
    for i in range(7): box(dark, -.60 + i * .20, -.46, 1.02, .10, .06, .15, .02)
    box(am, 0, -.60, .80, 2.0, .06, .07, .02)
    for x in (-.55, .55):
        round_eye(steel, x, .30, .30); box(ham, x, -.74, .63, .86, .30, .12, .04, (-.25, 0, 0))
    mouth(steel, bevel=.04)
    for s in (-1, 1):
        cyl(dark, s * 1.30, 0, .10, .46, .20, 'x', .05); cyl(steel, s * 1.42, 0, .10, .40, .08, 'x', .03, r2=.40); cyl(dark, s * 1.47, 0, .10, .30, .06, 'x', .02); ball(am, s * 1.50, 0, .10, .13)
    bolts(steel, [(-1.05, .66), (1.05, .66), (-1.05, -.88), (1.05, -.88)])
    for x in (-.35, .35): cyl(steel, x, .1, -1.16, .13, .34, 'z', .02)
    box(dark, 0, .1, -1.38, 1.5, 1.0, .20, .06)
    return 'ffab3e', '1f1a12'

def visor(shell_dark, x=0, z=.36, w=2.02, h=.52):
    g = mat('visor', '03070a', rough=.05, coat=1); o = box(g, x, -.60, z, w, .22, h, .20, ); return o

def crystal():
    ice = mat('ice', '8fe6f5', metal=.85, rough=.10, coat=.6); frame = mat('frame', 'dff8ff', metal=1, rough=.12); dark = mat('dk', '0b1a22', rough=.3, coat=.8)
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=2, radius=1.32, location=(0, .28, .02)); o = bpy.context.object
    o.scale = (1.02, .72, .92); o.data.materials.append(ice)
    for v in o.data.vertices:
        k = math.sin(v.co.x * 9.1 + v.co.z * 5.3) * .035; v.co *= 1 + k
    visor(dark, w=2.06); box(frame, 0, -.56, .36, 2.20, .16, .66, .24)
    mouth(frame, bevel=.10)
    for s in (-1, 1):
        for i, (dx, dz, r, t) in enumerate(((1.34, .30, .13, .35), (1.50, .02, .10, .9), (1.30, .72, .10, .05))):
            bpy.ops.mesh.primitive_cone_add(vertices=6, radius1=r, radius2=.01, depth=.95 - i * .18, location=(s * dx, .1, dz + .12), rotation=(0, s * t, 0)); bpy.context.object.data.materials.append(ice)
    for x, h in ((-.34, .36), (0, .52), (.34, .36)):
        bpy.ops.mesh.primitive_cone_add(vertices=6, radius1=.15, radius2=.01, depth=h, location=(x, .1, 1.18 + h * .25), rotation=(0, x * .5, 0)); bpy.context.object.data.materials.append(ice)
    cyl(dark, 0, .2, -1.24, .52, .30, 'z', .05); cyl(ice, 0, .2, -1.42, .82, .16, 'z', .05, 8)
    return '38dcf0', '07202b'

def glass():
    white = mat('white', 'f2f6f8', rough=.12, coat=1); dark = mat('dk', '0a1216', rough=.25, coat=1); chrome = mat('ch', 'd6e4ea', metal=1, rough=.08); cy = mat('cy', '45e2ee', emit=3.2)
    bpy.ops.mesh.primitive_uv_sphere_add(radius=1, segments=128, ring_count=64, location=(0, .24, .02)); o = bpy.context.object
    for v in o.data.vertices:
        for i, k in enumerate((1.30, .92, 1.10)):
            c = v.co[i]; v.co[i] = math.copysign(abs(c) ** .62, c) * k
    finish(o, white, 0)
    visor(dark, w=2.10, h=.58); mouth(white, bevel=.10)
    ring(chrome, 0, -.02, .06, 0.001, .001)
    for s in (-1, 1):
        cyl(chrome, s * 1.34, .1, .20, .38, .14, 'x', .05); cyl(white, s * 1.44, .1, .20, .31, .12, 'x', .05); ring(cy, s * 1.505, .1, .20, .20, .022, 'x')
        cyl(chrome, s * 1.44, .1, .86, .022, .90, 'z', 0); ball(cy, s * 1.44, .1, 1.33, .055)
    box(cy, 0, -.50, .98, .62, .04, .035, .01)
    cyl(dark, 0, .2, -1.20, .60, .30, 'z', .05); cyl(chrome, 0, .2, -1.40, .84, .16, 'z', .05)
    return '45e2ee', '0a1b26'

def square_eye(frame, x, z, w=.70, h=.44):
    box(frame, x, -.66, z, w + .14, .16, h + .14, .05); box(mat('sq', '060404', rough=.2, coat=1), x, -.745, z, w, .02, h, .03)

def droid():
    red = mat('red', 'c93016', rough=.36, coat=.6, wear=1.0); gun = mat('gun', '3c4145', metal=.9, rough=.38, wear=.5); blk = mat('blk', '141516', rough=.5); steel = mat('st', 'b9bdbf', metal=1, rough=.25)
    box(gun, 0, .02, 0, 2.34, 1.16, 1.98, .10); box(red, 0, -.08, .40, 2.52, 1.12, 1.10, .10); box(red, 0, -.02, 1.02, 1.5, .90, .22, .06)
    for x in (-.56, .56): square_eye(blk, x, .40)
    box(red, 0, -.68, .82, 1.95, .26, .16, .04, (-.3, 0, 0))
    mouth(gun, bevel=.04)
    for s in (-1, 1):
        box(gun, s * 1.40, 0, .10, .26, .80, .92, .06)
        for i in range(4): box(blk, s * 1.42, -.40, -.18 + i * .19, .20, .06, .08, .02)
        cyl(steel, s * 1.12, -.05, -.98, .09, .50, 'z', .02)
    bolts(steel, [(-1.02, -.18), (1.02, -.18), (-1.02, -.86), (1.02, -.86)], .05, -.60)
    cyl(steel, .82, .1, 1.18, .028, .40, 'z', 0); ball(mat('tip', 'ff4a20', emit=2), .82, .1, 1.38, .06)
    box(blk, 0, .1, -1.30, 1.7, 1.0, .36, .08)
    return 'ff5a28', '240e08'

def planet():
    ch = mat('ch', 'c3c8cc', metal=1, rough=.13); blk = mat('blk', '08090a', rough=.12, coat=1); red = mat('red', 'b8230f', rough=.3, coat=.8)
    bpy.ops.mesh.primitive_uv_sphere_add(radius=1.24, segments=128, ring_count=64, location=(0, .20, .18)); o = bpy.context.object; o.scale = (1, .70, .88); finish(o, ch, 0)
    cyl(ch, 0, .20, -.42, 1.24, 1.16, 'z', .06); o = bpy.context.object; o.scale = (1, .66, 1)
    box(ch, 0, -.50, .36, 2.40, .22, .54, .12); box(mat('slit', '020203', rough=.6), 0, -.62, .36, 2.12, .10, .32, .10)
    mouth(ch, bevel=.05); box(ch, 0, -.42, 1.02, .16, .70, .56, .06); box(red, 0, -.60, .98, .05, .50, .50, .02)
    for s in (-1, 1): cyl(ch, s * 1.30, .15, .10, .32, .18, 'x', .05); cyl(red, s * 1.42, .15, .10, .22, .10, 'x', .04); cyl(ch, s * 1.49, .15, .10, .08, .10, 'x', .02)
    for i in range(3): cyl(blk if i % 2 else ch, 0, .2, -1.10 - i * .12, .74 + i * .05, .10, 'z', .03)
    light(-1.6, -6.5, 1.6, 1.2, 3.2, 170, 'ffe9e0'); light(2.4, -6.5, -.4, .7, 2.6, 60, 'ff6a4a')
    return 'ff3b28', '1c0b0a'

def circuit():
    pcb = mat('pcb', '0c3b2a', rough=.32, coat=.7); gold = mat('gold', 'e0ae4a', metal=1, rough=.25); blk = mat('blk', '121314', rough=.42); steel = mat('st', 'c0c4c6', metal=1, rough=.22); red = mat('red', 'c8321a', rough=.3, coat=.8)
    box(blk, 0, .12, 0, 2.40, .94, 2.06, .10); box(pcb, 0, -.42, 0, 2.26, .10, 1.92, .03)
    for x in (-.56, .56): square_eye(blk, x, .36, .66, .46)
    mouth(blk, bevel=.03)
    for i in range(9):  # traces
        z = .90 - (i % 3) * .07
        x = -1.0 + i * .25; box(gold, x, -.475, z, .20, .02, .02, 0); box(gold, x + .10, -.475, z - .06, .02, .02, .14, 0)
    for s in (-1, 1):
        for i in range(5): box(gold, s * (1.02 - (i % 2) * .05), -.475, -.05 - i * .17, .18, .02, .022, 0); cyl(gold, s * (.94 - (i % 2) * .05), -.475, -.05 - i * .17, .032, .03, bevel=0, verts=24)
        for i in range(8): box(steel, s * 1.25, -.30, .72 - i * .20, .16, .05, .07, .01)
        cyl(steel, s * .30, -.10, 1.18, .15, .42, 'z', .03); cyl(blk if s > 0 else red, s * .30, -.10, 1.15, .155, .30, 'z', .01)
    box(blk, 0, -.52, .40, .26, .10, .62, .02)
    for i in range(5):
        for s in (-1, 1): box(steel, s * .155, -.50, .63 - i * .115, .06, .04, .04, 0)
    bolts(steel, [(-1.03, .86), (1.03, .86), (-1.03, -.86), (1.03, -.86)], .05, -.49)
    for x in (-.45, -.15, .15, .45): cyl(gold, x, .1, -1.16, .05, .34, 'z', .0)
    box(blk, 0, .1, -1.38, 1.5, .9, .20, .05)
    return '5cf08a', '0a1a10'

def daft():
    vio = mat('vio', '8d5fd6', metal=.75, rough=.18, coat=1); pearl = mat('pearl', 'efe6f7', rough=.18, coat=1); ch = mat('ch', 'dccff0', metal=1, rough=.10); blk = mat('blk', '100c16', rough=.35, coat=.6); lit = mat('lit', 'c98fff', emit=2.6)
    bpy.ops.mesh.primitive_uv_sphere_add(radius=1, segments=128, ring_count=64, location=(0, .28, .04)); o = bpy.context.object
    for v in o.data.vertices:
        z = v.co.z
        for i, k in enumerate((1.20, .94, 1.16)):
            c = v.co[i]; v.co[i] = math.copysign(abs(c) ** .74, c) * k
        if z < 0: v.co.x *= 1 + z * .10
    finish(o, pearl, 0)
    box(vio, 0, .16, .70, .34, 1.52, .96, .16)
    for x in (-.50, .50): round_eye(ch, x, .32, .30, y=-.60, inner='0c0812')
    mouth(ch, w=1.42, bevel=.12)
    tube(vio, [(-1.32, .2, .28), (-1.20, .2, .98), (0, .2, 1.42), (1.20, .2, .98), (1.32, .2, .28)], .085)
    for s in (-1, 1): cyl(blk, s * 1.26, .15, .20, .44, .20, 'x', .08); cyl(vio, s * 1.38, .15, .20, .37, .16, 'x', .06); ring(lit, s * 1.465, .15, .20, .24, .024, 'x')
    tube(ch, [(1.42, -.05, .02), (1.44, -.55, -.42), (1.22, -.95, -.78), (.92, -1.06, -.92)], .030); ball(blk, .86, -1.06, -.93, .105, 1.35, 1, 1)
    cyl(ch, 0, .25, -1.22, .40, .30, 'z', .04); cyl(vio, 0, .25, -1.42, .78, .18, 'z', .07)
    return 'c98fff', '190f26'

BOTS = dict(intergalactic=intergalactic, clockwork=clockwork, classic=classic, crystal=crystal, glass=glass, droid=droid, planet=planet, circuit=circuit, daft=daft)
if __name__ == '__main__':
    for n in NAMES:
        s = reset(); rim, back = BOTS[n](); stage(s, rim, back)
        s.render.filepath = f'{OUT}/{n}.png'; bpy.ops.render.render(write_still=True)
