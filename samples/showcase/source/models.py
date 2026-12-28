# Builds the models of the sample. Run: "C:/Program Files/Blender Foundation/Blender 5.0/blender.exe" -b --factory-startup -P source/models.py
import bpy, bmesh, math, os
from mathutils import Vector, Matrix
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets', 'models')
TILE = {'stone': 4, 'brick': 2, 'plaster': 3, 'wood': 2, 'iron': 1, 'gold': 1, 'glass': 1, 'glow': 1, 'marble': 1}
mats = {n: bpy.data.materials.new(n) for n in TILE}

def reset():
    for o in list(bpy.data.objects): bpy.data.objects.remove(o, do_unlink=True)
def add(bm, name, mat, bevel=0, smooth=False, along=None): # box projected UVs in metres; `along` = axis the texture runs along
    if bevel: bmesh.ops.bevel(bm, geom=[e for e in bm.edges if len(e.link_faces) == 2 and e.calc_face_angle(0) > .6], offset=bevel, segments=2, profile=.6, affect='EDGES', clamp_overlap=True)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces); uv = bm.loops.layers.uv.new('UVMap'); s = 1 / TILE[mat]
    for f in bm.faces:
        n = f.normal; a = max(range(3), key=lambda i: abs(n[i])); f.smooth = smooth or bevel > 0
        for l in f.loops:
            c = l.vert.co; p = (c.y, c.z) if a == 0 else (c.x, c.z) if a == 1 else (c.x, c.y)
            if along == 'z' and a != 2 or along == 'y' and a == 2: p = (p[1], p[0])
            l[uv].uv = (p[0] * s, p[1] * s)
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free(); me.materials.append(mats[mat]); o = bpy.data.objects.new(name, me); bpy.context.collection.objects.link(o)
    if bevel or smooth:
        m = o.modifiers.new('n', 'WEIGHTED_NORMAL'); m.keep_sharp = True
    return o
def box(lo, hi):
    bm = bmesh.new(); bmesh.ops.create_cube(bm, size=1); lo, hi = Vector(lo), Vector(hi)
    for v in bm.verts: v.co = Vector([(lo[i] + hi[i]) / 2 + v.co[i] * (hi[i] - lo[i]) for i in range(3)])
    return bm
def merge(bms):
    out = bmesh.new()
    for b in bms: me = bpy.data.meshes.new('t'); b.to_mesh(me); b.free(); out.from_mesh(me); bpy.data.meshes.remove(me)
    return out
def lathe(profile, seg=48):
    bm = bmesh.new(); rings = [[bm.verts.new((r * math.cos(2 * math.pi * k / seg), r * math.sin(2 * math.pi * k / seg), z)) for k in range(seg)] for r, z in profile]
    for a, b in zip(rings, rings[1:]):
        for k in range(seg): bm.faces.new((a[k], a[(k + 1) % seg], b[(k + 1) % seg], b[k]))
    bm.faces.new(rings[0][::-1]); bm.faces.new(rings[-1]); return bm
def arch_wall(x0, x1, y0, y1, h, openings): # wall with arched openings (centre, half width, spring height): polygons between the openings, so no boolean is needed
    faces = []; bm = bmesh.new(); cur = x0; seg = 24
    def quadstrip(top, bottom): # two outlines of equal length in the xz plane, extruded over y
        rows = [[(bm.verts.new((x, y0, z)), bm.verts.new((x, y1, z))) for x, z in line] for line in (bottom, top)]
        for i in range(len(top) - 1):
            a, b, c, d = rows[0][i], rows[0][i + 1], rows[1][i + 1], rows[1][i]
            for q in ((a[0], b[0], c[0], d[0]), (a[1], d[1], c[1], b[1])): bm.faces.new(q)
            bm.faces.new((d[0], c[0], c[1], d[1])); bm.faces.new((a[0], a[1], b[1], b[0]))
        for r in (0, -1): a, b = rows[0][r], rows[1][r]; bm.faces.new((a[0], b[0], b[1], a[1]))
    for c, w, s in openings:
        quadstrip([(cur, h), (c - w, h)], [(cur, 0), (c - w, 0)]); pts = [(c - w * math.cos(math.pi * i / seg), s + w * math.sin(math.pi * i / seg)) for i in range(seg + 1)]; quadstrip([(x, h) for x, z in pts], pts); cur = c + w
    quadstrip([(cur, h), (x1, h)], [(cur, 0), (x1, 0)]); return bm
def trim(c, w, s, y, depth, width): # stone frame around an arch
    path = [(c - w, 0)] + [(c - w * math.cos(math.pi * i / 24), s + w * math.sin(math.pi * i / 24)) for i in range(25)] + [(c + w, 0)]; bm = bmesh.new(); rings = []
    for i, (x, z) in enumerate(path):
        o = Vector((x - c, max(z - s, 0))) if z >= s else Vector((x - c, 0)); o.normalize(); rings.append([bm.verts.new((x + o.x * a, yy, z + o.y * a)) for a, yy in ((-.02, y - depth), (width, y - depth), (width, y + depth), (-.02, y + depth))])
    for a, b in zip(rings, rings[1:]):
        for k in range(4): bm.faces.new((a[k], a[(k + 1) % 4], b[(k + 1) % 4], b[k]))
    bm.faces.new(rings[0]); bm.faces.new(rings[-1][::-1]); return bm
def export(name):
    bpy.ops.object.select_all(action='SELECT'); bpy.ops.export_scene.gltf(filepath=os.path.join(OUT, name + '.glb'), export_format='GLB', export_yup=True, export_apply=True, export_materials='EXPORT', export_tangents=False); reset()

reset(); L, W, H = 14, 5, 6.2; arches = [(x, 1.35, 2.9) for x in (-10.4, -5.2, 0, 5.2, 10.4)]
add(box((-L - 5, -W - 9, -.4), (L + 5, W + .5, 0)), 'Floor', 'stone')
add(arch_wall(-L, L, -W - .6, -W, H, arches), 'ArchWall', 'plaster')
add(box((-L, W, 0), (L, W + .5, H)), 'BrickWall', 'brick')
for s in (-1, 1): bm = arch_wall(-W - .6, W + .5, 0, .5, H, [(0, 1.1, 2.4)]); bmesh.ops.rotate(bm, verts=bm.verts, matrix=Matrix.Rotation(math.pi / 2, 3, 'Z')); bmesh.ops.translate(bm, verts=bm.verts, vec=(s * L + (.5 if s > 0 else 0), 0, 0)); add(bm, 'EndWall', 'plaster')
add(merge([trim(c, w, s, -W - .3, .38, .24) for c, w, s in arches]), 'Trims', 'stone', .02)
add(merge([box((x - .16, -W, H - .62), (x + .16, W, H - .18)) for x in range(-12, 13, 3)]), 'Beams', 'wood', .015, along='y')
add(box((-L - .5, -W - .9, H - .18), (L + .5, W + .8, H)), 'Roof', 'wood')
prof = [(.44, 0), (.44, .16), (.40, .2), (.36, .24), (.36, .3), (.30, .36), (.27, .42), (.25, 2.2), (.235, 4.6), (.235, 4.66), (.29, 4.72), (.30, 4.8), (.38, 5.0), (.42, 5.06), (.42, 5.58)]
cols = []
for x in (-7.8, -2.6, 2.6, 7.8): b = lathe(prof, 40); bmesh.ops.translate(b, verts=b.verts, vec=(x, 2.6, 0)); cols.append(b)
o = add(merge(cols), 'Columns', 'marble', smooth=True)
add(merge([box((-L, W - .06, 0), (L, W, .28)), box((-L, W - .09, 1.18), (L, W, 1.3))]), 'Skirting', 'wood', .01)
export('hall')
s, f = .4, .07; bars = [box((-s, -s, -s), (s, s, s))]; slabs = []
for a in (-1, 1):
    for b in (-1, 1): bars.append(box((min(a * s, a * (s - f)), min(b * s, b * (s - f)), -s - .012), (max(a * s, a * (s - f)), max(b * s, b * (s - f)), s + .012)))
inner = box((-s + .03, -s + .03, -s + .03), (s - .03, s - .03, s - .03)); bars[0].free(); frame = [inner]
for ax in range(3):
    for a in (-1, 1):
        for b in (-1, 1): lo, hi = [-s] * 3, [s] * 3; i, j = [k for k in range(3) if k != ax]; lo[i], hi[i] = sorted((a * s, a * (s - f))); lo[j], hi[j] = sorted((b * s, b * (s - f))); frame.append(box(lo, hi))
for b in bars[1:]: b.free()
add(merge(frame), 'Crate', 'wood', .006); export('crate')
add(lathe([(.42, 0), (.42, .1), (.36, .14), (.33, .2), (.33, .86), (.36, .92), (.42, .96), (.42, 1.06)], 48), 'Pedestal', 'marble', smooth=True); export('pedestal')
bpy.ops.mesh.primitive_monkey_add(size=.9); o = bpy.context.object; m = o.modifiers.new('s', 'SUBSURF'); m.levels = 3; o.data.materials.append(mats['gold']); bpy.ops.object.shade_smooth(); export('statue')
add(lathe([(.02, .03), (.13, .03), (.21, .16), (.23, .3), (.18, .46), (.10, .6), (.085, .7), (.13, .8), (.14, .8), (.095, .7), (.11, .6), (.19, .46), (.24, .3), (.22, .15), (.14, 0), (.02, 0)], 64), 'Vase', 'glass', smooth=True); export('vase')
cage = [lathe([(.02, .30), (.13, .27), (.15, .25), (.15, .235), (.02, .235)], 24), lathe([(.02, -.22), (.14, -.22), (.14, -.24), (.02, -.26)], 24), box((-.01, -.01, .29), (.01, .01, 1.3))]
for k in range(6): a = math.pi / 3 * k; cage.append(box((.13 * math.cos(a) - .006, .13 * math.sin(a) - .006, -.23), (.13 * math.cos(a) + .006, .13 * math.sin(a) + .006, .25)))
add(merge(cage), 'Cage', 'iron'); bm = bmesh.new(); bmesh.ops.create_uvsphere(bm, u_segments=24, v_segments=16, radius=.075); add(bm, 'Bulb', 'glow', smooth=True); export('lantern')
add(merge([box((-1.1, -.22, .42), (1.1, .22, .48)), box((-.95, -.18, 0), (-.87, .18, .42)), box((.87, -.18, 0), (.95, .18, .42)), box((-.87, -.03, .16), (.87, .03, .22))]), 'Bench', 'wood', .008); export('bench')
print('MODELS DONE')
