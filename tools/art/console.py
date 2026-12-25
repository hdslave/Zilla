# SPDX-License-Identifier: MIT
# Renders the console around the robot, one unit per 100 panel pixels, in three passes of light:
# base.png in neutral light, frames.png with what the voice's colour lights, and ring.png with the tube of one dial.
import bpy, math, sys, os
target = sys.argv[sys.argv.index('--') + 1]
exec(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'robots.py')).read().split("BOTS = dict")[0])
OUT = target
W, H = 780, 285
X = lambda px: px / 100 - 3.9
Z = lambda py: 1.425 - py / 100
HERO, STAGE = (6, 6, 194, 228, 12), (208, 48, 566, 186, 10)
TABS = [(208 + 77 * i, 6, 74, 36, 7) for i in range(6)] + [(674, 6, 76, 36, 7)]
WELLS = [28, 143, 280, 417, 554, 687]; WELL_Y, WELL_R = 260, 21   # a small knob, with its name and value on the right
GROOVES = [115, 252, 389, 526, 663]

def loop(curve, pts):
    s = curve.splines.new('POLY'); s.points.add(len(pts) - 1); s.use_cyclic_u = True
    for p, (x, z) in zip(s.points, pts): p.co = (x, z, 0, 1)
def rounded(px, py, w, h, r, n=12):
    out = []
    for cx, cy, a0 in ((px + w - r, py + r, 0), (px + r, py + r, 90), (px + r, py + h - r, 180), (px + w - r, py + h - r, 270)):
        for i in range(n + 1):
            a = math.radians(a0 + 90 * i / n); out.append((X(cx + r * math.cos(a)), Z(cy - r * math.sin(a))))
    return out
def circle(px, py, r, n=96):
    return [(X(px + r * math.cos(2 * math.pi * i / n)), Z(py - r * math.sin(2 * math.pi * i / n))) for i in range(n)]
def sheet(m, loops, y, extrude, bevel):
    c = bpy.data.curves.new('s', 'CURVE'); c.dimensions = '2D'; c.fill_mode = 'BOTH'; c.extrude = extrude; c.bevel_depth = bevel; c.bevel_resolution = 4
    for l in loops: loop(c, l)
    o = bpy.data.objects.new('s', c); bpy.context.collection.objects.link(o); o.rotation_euler = (math.pi / 2, 0, 0); o.location = (0, y, 0); c.materials.append(m); return o
def neon(m, pts, y, r, cyclic=True):
    c = bpy.data.curves.new('n', 'CURVE'); c.dimensions = '3D'; c.bevel_depth = r; c.bevel_resolution = 3
    s = c.splines.new('POLY'); s.points.add(len(pts) - 1); s.use_cyclic_u = cyclic
    for p, (x, z) in zip(s.points, pts): p.co = (x, y, z, 1)
    o = bpy.data.objects.new('n', c); bpy.context.collection.objects.link(o); c.materials.append(m); return o

def build(part):
    glow = part != 'base'
    s = reset(); s.cycles.samples = 128
    s.render.resolution_x, s.render.resolution_y = W * 2, H * 2
    s.view_settings.view_transform = 'Standard'; s.view_settings.look = 'None'
    face = mat('face', '56585c', metal=.85, rough=.42, bump=.05); dark = mat('dark', '101113', rough=.5); glassy = mat('glassy', '050607', rough=.09, coat=1)
    cap = mat('cap', '1b1c1f', metal=.5, rough=.34, coat=.35); steel = mat('steel', 'b9bcbf', metal=1, rough=.24); key = mat('key', '2b2d31', metal=.55, rough=.38, coat=.2)
    n, l = face.node_tree.nodes, face.node_tree.links     # brushed along x
    tc = n.new('ShaderNodeTexCoord'); mp = n.new('ShaderNodeMapping'); mp.inputs['Scale'].default_value = (.7, 60, 60)
    nz = n.new('ShaderNodeTexNoise'); nz.inputs['Scale'].default_value = 3; nz.inputs['Detail'].default_value = 5
    mr = n.new('ShaderNodeMapRange'); mr.inputs[3].default_value = .34; mr.inputs[4].default_value = .52
    l.new(tc.outputs['Object'], mp.inputs[0]); l.new(mp.outputs[0], nz.inputs[0]); l.new(nz.outputs[0], mr.inputs[0]); l.new(mr.outputs[0], n['Principled BSDF'].inputs['Roughness'])
    outer = [(-5, -2.4), (5, -2.4), (5, 2.4), (-5, 2.4)]
    holes = [rounded(*HERO), rounded(*STAGE)] + [rounded(*t) for t in TABS] + [circle(x, WELL_Y, WELL_R) for x in WELLS]
    sheet(face, [outer] + holes, 0, .07, .022)
    box(dark, 0, .30, 0, 10, .1, 5, 0)
    sheet(glassy, [rounded(200, 40, 580, 200, 10)], .10, .01, 0)
    for t in TABS: sheet(key, [rounded(t[0] + 2, t[1] + 2, t[2] - 4, t[3] - 4, 5)], .02, .05, .02)
    for x in WELLS:
        cyl(dark, X(x), .12, Z(WELL_Y), .24, .04, bevel=0)
        cyl(cap, X(x), .02, Z(WELL_Y), .14, .16, bevel=.03); ring(steel, X(x), -.045, Z(WELL_Y), .134, .005)
    # ornament: vents beside HOLD, screws, and grooves between the dials
    for i in range(4): box(dark, X(765), -.09, Z(12 + 8 * i), .16, .06, .035, .01)
    for x, y in ((7, 241), (7, 279), (773, 241), (773, 279)): cyl(steel, X(x), -.095, Z(y), .038, .03, bevel=.01, verts=32); box(dark, X(x), -.114, Z(y), .05, .01, .010, 0, (0, .7, 0))
    for x in GROOVES: box(dark, X(x), -.088, Z(260), .014, .02, .38, 0)
    if part == 'frames':
        em = mat('em', 'ffffff', emit=3.2)
        neon(em, rounded(210.5, 50.5, 561, 181, 8), .02, .010); neon(em, rounded(8.5, 8.5, 189, 223, 10), .02, .010)
        light(-5, -3, 2.6, .5, 4, 60, 'ffffff', target=(-1, 0, 0)); light(5, -3, -2.6, .5, 4, 60, 'ffffff', target=(1, 0, 0))
    if part == 'ring':
        neon(mat('em', 'ffffff', emit=5), circle(WELLS[2], WELL_Y, 17.5), .05, .019)
    cam = bpy.data.cameras.new('c'); cam.type = 'ORTHO'; cam.ortho_scale = 7.8
    co = bpy.data.objects.new('c', cam); bpy.context.collection.objects.link(co); co.location = (0, -10, 0); co.rotation_euler = (math.pi / 2, 0, 0); s.camera = co
    w = bpy.data.worlds.new('w'); s.world = w; w.use_nodes = True; bg = w.node_tree.nodes['Background']
    bg.inputs[0].default_value = (.05, .055, .06, 1); bg.inputs[1].default_value = 0 if glow else 1
    if not glow:
        light(-2.6, -5, 5, 6, 1.4, 430, 'fff4e6', target=(0, 0, .2)); light(3.4, -6, 3.2, 1.2, 3, 90, 'e8f0ff'); light(0, -7, -4, 7, 1, 40, 'ffffff')
    s.render.filepath = f"{OUT}/{part}.png"; bpy.ops.render.render(write_still=True)
for part in ('base', 'frames', 'ring'): build(part)
