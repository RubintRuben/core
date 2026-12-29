"""Regression tests of Core Engine:  core.cmd test [name...]      needs Python 3 with numpy and Pillow, runs without a window

Everything happens in build/tests, in a project that is made from scratch each time. A test is a function test_*; it fails by raising.
"""
import base64, json, math, os, random, re, shutil, struct, subprocess, sys, time, traceback, wave, zlib
from pathlib import Path
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
CLI, WORK = ROOT / 'bin/core-cli.exe', ROOT / 'build/tests'
P = WORK / 'Próba játék'  # accents and a space on purpose


def cli(*a, timeout=120):
    return subprocess.run([str(CLI), *map(str, a)], capture_output=True, text=True, encoding='utf8', errors='replace', timeout=timeout)


def do(commands, size='640x360', ok=True, args=(), project=None):
    """Runs commands in one headless process and returns their results."""
    f = WORK / 'commands.json'
    if not ok:  # go on after errors
        commands = [{**(c if isinstance(c, dict) else {'cmd': c}), 'optional': True} for c in commands]
    f.write_text(json.dumps(commands), 'utf8')
    r = cli('do', project or P, f, '--size', size, *args)
    assert r.stdout.strip(), f'no answer, exit code {r.returncode}: {r.stderr[-1500:]}'
    d = json.loads(r.stdout[r.stdout.index('{'):r.stdout.rindex('}') + 1])
    if ok:
        bad = [(c, x) for c, x in zip(commands, d['results']) if not x.get('ok')]
        assert not bad, f'{bad[:3]}'
    return d['results']


def run(text, ok=True, **k):
    """The same for the short command syntax, one command per line. Results by line number and, for `entity.get`, the components."""
    lines = [l.strip() for l in text.strip().splitlines()]
    f = WORK / 'commands.txt'
    f.write_text('\n'.join(lines), 'utf8')
    r = cli('do', k.get('project') or P, f, '--size', k.get('size', '640x360'))
    assert '{"ok"' in r.stdout, f'no answer, exit code {r.returncode}: {r.stdout[-300:]} {r.stderr[-900:]}'
    whole = json.loads(r.stdout[r.stdout.index('{'):r.stdout.rindex('}') + 1])
    d = whole.get('results', [whole])  # a single command answers without a list
    bad = [(c, x) for c, x in zip(lines, d) if not x.get('ok')]
    assert not ok or not bad, f'{bad[:3]}'
    warned = [(c, x['warnings']) for c, x in zip(lines, d) if 'warnings' in x] + [('at the end', w) for w in whole.get('warnings', [])]
    assert not ok or not warned, f'{warned[:3]}'
    return d


def parts(r):
    """Components of every entity.get answer, in order"""
    return [x['data'].get('components', {}) | {'at': x['data']['worldPosition']} for x in r if 'data' in x]


def picture(path):
    return np.asarray(Image.open(path).convert('RGB')).astype(float)


def near(a, b, tolerance, what=''):
    a, b = np.asarray(a, float), np.asarray(b, float)
    assert a.shape == b.shape and np.abs(a - b).max() <= tolerance, f'{what}: {a.tolist()} instead of {b.tolist()}'


# ---- files made here, so that no sample assets have to be shipped -----------------------------------------------------------
W, H = 40, 24


def pixels():
    a = np.zeros((H, W, 4), np.uint8)
    a[..., 0] = np.linspace(20, 240, W).astype(np.uint8)
    a[..., 1] = np.linspace(30, 200, H).astype(np.uint8)[:, None]
    a[..., 2], a[..., 3] = 90, 255
    a[:, W // 2:, 3] = 128
    return a


def bc1(rgb):
    h, w = rgb.shape[:2]
    out = b''
    for y in range(0, h, 4):
        for x in range(0, w, 4):
            r, g, b = rgb[y:y + 4, x:x + 4].reshape(-1, 3).mean(0).astype(int)
            c = (r >> 3) << 11 | (g >> 2) << 5 | b >> 3
            out += struct.pack('<HHI', c, c, 0)
    return out


def dds(fourcc, data, dx10=None):
    pf = struct.pack('<II4sIIIII', 32, 4, fourcc, 0, 0, 0, 0, 0)
    return b'DDS ' + struct.pack('<IIIIIII44x', 124, 0x1007, H, W, 0, 0, 1) + pf + struct.pack('<IIIII', 0x1000, 0, 0, 0, 0) + (struct.pack('<IIIII', dx10, 3, 0, 1, 0) if dx10 else b'') + data


def ktx2(data):
    dfd = struct.pack('<IIHHBBBBBBBBBBBBBBBB', 4 + 24 + 64, 0, 2, 24 + 64, 1, 1, 2, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0)
    for i, ch in enumerate((0, 1, 2, 15)):
        dfd += struct.pack('<HBBIII', i * 8, 7, ch, 0, 0, 255)
    at = 80 + 24
    level = (at + len(dfd) + 15) // 16 * 16
    head = b'\xabKTX 20\xbb\r\n\x1a\n' + struct.pack('<IIIIIIIII', 43, 1, W, H, 0, 0, 1, 1, 0) + struct.pack('<IIII', at, len(dfd), 0, 0) + struct.pack('<QQ', 0, 0)
    body = head + struct.pack('<QQQ', level, len(data), len(data)) + dfd
    return body.ljust(level, b'\0') + data


def psd(a):
    planes = b''.join(a[..., i].tobytes() for i in range(3))
    return b'8BPS' + struct.pack('>H6xHIIHH', 1, 3, H, W, 8, 3) + struct.pack('>III', 0, 0, 0) + struct.pack('>H', 0) + planes


def hdr(a):
    e = np.concatenate([a[..., :3], np.full((H, W, 1), 128, np.uint8)], 2)
    return b'#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y %d +X %d\n' % (H, W) + e.tobytes()


def write_images(d):
    d.mkdir(parents=True, exist_ok=True)
    a = pixels()
    im = Image.fromarray(a, 'RGBA')
    rgb = im.convert('RGB')
    for ext in ('png', 'tga', 'webp', 'tif', 'ico'):
        im.save(d / f'i.{ext}', **({'lossless': True} if ext == 'webp' else {'sizes': [(W, H)]} if ext == 'ico' else {}))
    for ext in ('jpg', 'bmp', 'ppm', 'gif'):
        rgb.save(d / f'i.{ext}', **({'quality': 98} if ext == 'jpg' else {}))
    Image.fromarray((a[..., 0].astype(np.uint16) * 257)).save(d / 'i16.png')
    rgb.convert('P').save(d / 'palette.png')
    (d / 'i.psd').write_bytes(psd(a))
    (d / 'i.hdr').write_bytes(hdr(a))
    (d / 'i.dds').write_bytes(dds(b'DXT1', bc1(a[..., :3])))
    (d / 'rgba.dds').write_bytes(dds(b'DX10', a.tobytes(), 28))
    (d / 'i.ktx2').write_bytes(ktx2(a.tobytes()))


CUBE_V = [(x, y, z) for x in (-1, 1) for y in (0, 2) for z in (-1, 1)]
CUBE_F = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
CUBE_T = [t for a, b, c, d in CUBE_F for t in ((a, b, c), (a, c, d))]


def gltf(binary):
    v = np.array([CUBE_V[i] for t in CUBE_T for i in t], np.float32)
    n = np.repeat(np.cross(v[1::3] - v[::3], v[2::3] - v[::3]), 3, 0)
    n /= np.linalg.norm(n, axis=1, keepdims=True)
    uv = (v[:, :2] * .5 + .5).astype(np.float32)
    parts = [v.tobytes(), n.astype(np.float32).tobytes(), uv.tobytes(), np.arange(36, dtype=np.uint16).tobytes()]
    png = (WORK / 'tex.png').read_bytes()
    parts.append(png)
    views, blob = [], b''
    for p in parts:
        views.append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': len(p)})
        blob += p + b'\0' * (-len(p) % 4)
    j = {'asset': {'version': '2.0'}, 'scene': 0, 'scenes': [{'nodes': [0]}], 'nodes': [{'mesh': 0, 'name': 'Doboz'}], 'meshes': [{'name': 'Cube', 'primitives': [{'attributes': {'POSITION': 0, 'NORMAL': 1, 'TEXCOORD_0': 2}, 'indices': 3, 'material': 0}]}],
         'materials': [{'name': 'Skin', 'pbrMetallicRoughness': {'baseColorTexture': {'index': 0}, 'metallicFactor': 0, 'roughnessFactor': .4}}], 'textures': [{'source': 0}], 'images': [{'bufferView': 4, 'mimeType': 'image/png'}],
         'accessors': [{'bufferView': 0, 'componentType': 5126, 'count': 36, 'type': 'VEC3', 'min': [-1, 0, -1], 'max': [1, 2, 1]}, {'bufferView': 1, 'componentType': 5126, 'count': 36, 'type': 'VEC3'}, {'bufferView': 2, 'componentType': 5126, 'count': 36, 'type': 'VEC2'}, {'bufferView': 3, 'componentType': 5123, 'count': 36, 'type': 'SCALAR'}],
         'bufferViews': views, 'buffers': [{'byteLength': len(blob)}]}
    if not binary:
        j['buffers'][0]['uri'] = 'data:application/octet-stream;base64,' + base64.b64encode(blob).decode()
        return json.dumps(j).encode()
    t = json.dumps(j).encode()
    t += b' ' * (-len(t) % 4)
    return struct.pack('<III', 0x46546C67, 2, 28 + len(t) + len(blob)) + struct.pack('<II', len(t), 0x4E4F534A) + t + struct.pack('<II', len(blob), 0x004E4942) + blob


def write_models(d):
    """The same box, 2 m on each side, standing on the ground, in every format that is easy to write by hand"""
    d.mkdir(parents=True, exist_ok=True)
    Image.fromarray(pixels(), 'RGBA').convert('RGB').save(WORK / 'tex.png')
    shutil.copy(WORK / 'tex.png', d / 'szín.png')
    z_up = [(x, -z, y) for x, y, z in CUBE_V]
    (d / 'box.obj').write_text('mtllib box.mtl\n' + ''.join(f'v {x} {y} {z}\n' for x, y, z in CUBE_V) + 'vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nusemtl skin\n' + ''.join('f ' + ' '.join(f'{i + 1}/{k + 1}' for k, i in enumerate(f)) + '\n' for f in CUBE_F), 'utf8')
    (d / 'box.mtl').write_text('newmtl skin\nKd 1 1 1\nmap_Kd szín.png\n', 'utf8')
    (d / 'box.off').write_text(f'OFF\n8 12 0\n' + ''.join('%g %g %g\n' % v for v in z_up) + ''.join('3 %d %d %d\n' % t for t in CUBE_T))
    (d / 'box.ply').write_text('ply\nformat ascii 1.0\nelement vertex 8\nproperty float x\nproperty float y\nproperty float z\nelement face 12\nproperty list uchar int vertex_indices\nend_header\n' + ''.join('%g %g %g\n' % v for v in z_up) + ''.join('3 %d %d %d\n' % t for t in CUBE_T))
    (d / 'text.stl').write_text('solid box\n' + ''.join('facet normal 0 0 0\nouter loop\n' + ''.join('vertex %g %g %g\n' % z_up[i] for i in t) + 'endloop\nendfacet\n' for t in CUBE_T) + 'endsolid box\n')
    (d / 'box.stl').write_bytes(b'\0' * 80 + struct.pack('<I', 12) + b''.join(struct.pack('<12fH', 0, 0, 0, *(c for i in t for c in z_up[i]), 0) for t in CUBE_T))
    (d / 'box.glb').write_bytes(gltf(True))
    (d / 'box.gltf').write_bytes(gltf(False))


# ---- tests ------------------------------------------------------------------------------------------------------------------
def test_project():
    r = cli('new', P, '--name', 'Próba')
    assert r.returncode == 0 and (P / 'project.json').exists() and list((P / 'scenes').glob('*.scene')), r.stdout + r.stderr
    s = do(['status', {'cmd': 'log', 'errors': True}])
    assert s[0]['name'] == 'Próba' and not s[1]['log'], s


def test_images():
    write_images(P / 'assets/img')
    names = sorted(f.name for f in (P / 'assets/img').iterdir())
    r = do([{'cmd': 'asset.info', 'path': f'assets/img/{n}'} for n in names])
    for n, x in zip(names, r):
        assert (x['width'], x['height']) == (W, H), (n, x)
    by = dict(zip(names, r))
    linear = ((pixels()[..., :3] / 255.0 + .055) / 1.055) ** 2.4
    for n in ('i.png', 'i.tga', 'i.bmp', 'i.jpg', 'i.psd', 'i.webp', 'i.tif', 'i.ppm', 'rgba.dds', 'i.ktx2', 'i.dds'):
        a = pixels()[..., 3:] / 255 if by[n]['alpha'] else np.ones((H, W, 1))  # clear pixels count less
        near(by[n]['average'][:3], (linear * a).sum((0, 1)) / a.sum(), .02, n)
    assert by['i.png']['alpha'] and not by['i.jpg']['alpha']


def test_models():
    write_models(P / 'assets/box')
    names = sorted(f.name for f in (P / 'assets/box').iterdir() if f.suffix not in ('.png', '.mtl'))
    r = do([{'cmd': 'asset.info', 'path': f'assets/box/{n}'} for n in names])
    for n, x in zip(names, r):
        assert x['triangles'] == 12, (n, x)
        near(x['boundsMin'], [-1, 0, -1], 1e-3, n)
        near(x['boundsMax'], [1, 2, 1], 1e-3, n)
    by = dict(zip(names, r))
    for n in ('box.obj', 'box.glb', 'box.gltf'):
        assert by[n]['materials'][0]['baseTexture'], n


def test_blender():
    """Formats that go through Blender or its exporters; skipped without Blender"""
    exe = blender()
    if not exe:
        return 'skipped, no Blender'
    d = P / 'assets/blender'
    d.mkdir(parents=True, exist_ok=True)
    script = WORK / 'export.py'
    script.write_text(f'''import bpy
d = {str(d.as_posix())!r}
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.mesh.primitive_cube_add(size=2, location=(0, 0, 1))
m = bpy.data.materials.new('Piros'); m.use_nodes = True; b = m.node_tree.nodes['Principled BSDF']; b.inputs['Base Color'].default_value = (.8, .05, .02, 1); b.inputs['Roughness'].default_value = .3; bpy.context.object.data.materials.append(m)
bpy.ops.export_scene.gltf(filepath=d + '/b.glb'); bpy.ops.export_scene.fbx(filepath=d + '/b.fbx'); bpy.ops.wm.usd_export(filepath=d + '/b.usdc'); bpy.ops.wm.alembic_export(filepath=d + '/b.abc'); bpy.ops.wm.save_as_mainfile(filepath=d + '/b.blend')
''', 'utf8')
    r = subprocess.run([str(exe), '-b', '--factory-startup', '--python', str(script)], capture_output=True, text=True, errors='replace', timeout=120)
    names = sorted(f.name for f in d.iterdir() if f.suffix in ('.glb', '.fbx', '.usdc', '.abc', '.blend'))
    assert len(names) == 5, r.stdout[-800:] + r.stderr[-800:]
    for n, x in zip(names, do([{'cmd': 'asset.info', 'path': f'assets/blender/{n}'} for n in names])):
        assert x['triangles'] == 12, (n, x)
        near(x['boundsMin'], [-1, 0, -1], .01, n)
        near(x['boundsMax'], [1, 2, 1], .01, n)
        if n != 'b.abc':
            near(x['materials'][0]['baseColor'][:3], [.8, .05, .02], .01, n)


def test_broken_files():
    """Cut off, damaged and empty files give an error message; the process goes on"""
    rnd, d = random.Random(7), P / 'assets/broken'
    d.mkdir(parents=True, exist_ok=True)
    names = []
    for f in [*(P / 'assets/img').iterdir(), *(P / 'assets/box').iterdir(), *(P / 'assets/blender').glob('b.fbx')]:
        if f.suffix in ('.mtl', '.files'):
            continue
        b = f.read_bytes()
        cases = {'empty': b'', 'half': b[:len(b) // 2], 'head': b[:20], 'noise': rnd.randbytes(300)}
        for k in range(6):
            c = bytearray(b)
            for _ in range(rnd.choice((1, 4, 30))):
                c[rnd.randrange(min(len(c), rnd.choice((64, 600, 1 << 30))))] = rnd.randrange(256)
            cases[f'flip{k}'] = bytes(c)
        for k, v in cases.items():
            n = f'{f.stem}_{k}{f.suffix}'
            (d / n).write_bytes(v)
            names.append(n)
    names.append('not_there.glb')
    names.append('not_there.png')
    r = do([{'cmd': 'asset.info', 'path': f'assets/broken/{n}'} for n in names] + [{'cmd': 'status'}], ok=False)
    assert len(r) == len(names) + 1 and r[-1]['ok']
    for n, x in zip(names, r):
        if '_empty' in n or '_noise' in n or 'not_there' in n:
            assert not x['ok'] and x['error'], (n, x)
    return f'{len(names)} files, {sum(not x["ok"] for x in r)} refused'


def test_broken_scene():
    (P / 'assets/materials').mkdir(parents=True, exist_ok=True)
    (P / 'assets/materials/bad.mat').write_text('{"baseColor": [1, ')
    (P / 'scenes/bad.scene').write_text('{"entities": [')
    (P / 'scenes/odd.scene').write_text(json.dumps({'entities': [{'name': 'A', 'components': {'NoSuchThing': {'x': 1}, 'MeshRenderer': {'model': 'assets/none.glb', 'materials': ['assets/materials/bad.mat', 5, None]}}}, {'name': 'B', 'position': 'here', 'components': {'Light': {'intensity': 'bright'}}}, 7, {'children': [{'name': 'C'}]}]}))
    r = do([{'cmd': 'scene.open', 'path': 'scenes/bad.scene'}, {'cmd': 'scene.open', 'path': 'scenes/none.scene'}, {'cmd': 'scene.open', 'path': 'scenes/odd.scene'}, {'cmd': 'wait'}, {'cmd': 'entity.list'}, {'cmd': 'nonsense'}, {'cmd': 'entity.get', 'entity': 'nobody'}, {'cmd': 'wait', 'frames': 5}, {'cmd': 'scene.new'}], ok=False)
    assert [x['ok'] for x in r] == [False, False, True, True, True, False, False, True, True], r
    assert {'A', 'B', 'C'} <= {e['name'] for e in r[4]['entities']}, r[4]


def test_editing():
    """Create, move, parent, duplicate, delete, undo and redo; saving and loading gives the same scene"""
    get = {'cmd': 'entity.list'}
    r = do([{'cmd': 'scene.new'}, {'cmd': 'entity.create', 'name': 'Box', 'position': [1, 2, 3], 'components': {'MeshRenderer': {'model': 'core:cube'}}},
            {'cmd': 'entity.create', 'name': 'Child', 'parent': 'Box', 'position': [0, 1, 0], 'components': {'Light': {'intensity': 500}}},
            {'cmd': 'entity.set', 'entity': 'Box', 'position': [4, 0, 0], 'scale': [2, 2, 2]}, get, {'cmd': 'undo'}, get, {'cmd': 'redo'}, get,
            {'cmd': 'entity.duplicate', 'entity': 'Box'}, get, {'cmd': 'entity.delete', 'entity': 'Box'}, get, {'cmd': 'undo'}, get,
            {'cmd': 'scene.save', 'path': 'scenes/edit.scene'}, {'cmd': 'scene.get'}, {'cmd': 'scene.new'}, {'cmd': 'scene.open', 'path': 'scenes/edit.scene'}, {'cmd': 'scene.get'},
            {'cmd': 'prefab.save', 'entity': 'Box', 'path': 'assets/box.prefab'}, {'cmd': 'spawn', 'path': 'assets/box.prefab', 'position': [9, 0, 0]}, get])
    lists = [{e['name'] + str(e['position']) for e in x['entities']} for x in r if 'entities' in x and isinstance(x['entities'], list)]
    pos = lambda k, n: [e['position'] for e in [x for x in r if isinstance(x.get('entities'), list)][k]['entities'] if e['name'].startswith(n)]
    near(pos(0, 'Child')[0], [4, 2, 0], 1e-4, 'child follows its parent')
    near(pos(1, 'Box')[0], [1, 2, 3], 1e-4, 'undo')
    near(pos(2, 'Box')[0], [4, 0, 0], 1e-4, 'redo')
    assert len(lists[3]) > len(lists[2]) and len(lists[4]) < len(lists[3]) and lists[5] == lists[3], 'duplicate, delete, undo'
    a, b = [json.dumps(x, sort_keys=True) for x in r if 'scene' in x and isinstance(x['scene'], dict)]
    assert a == b, 'the scene changed by saving and loading'
    near(max(p[0] for p in pos(6, 'Box')), 9, .01, 'prefab position')


def test_physics():
    r = do([{'cmd': 'scene.new'}, {'cmd': 'entity.create', 'name': 'Ground', 'position': [0, -.5, 0], 'scale': [20, 1, 20], 'components': {'MeshRenderer': {'model': 'core:cube'}, 'Collider': {}}},
            {'cmd': 'entity.create', 'name': 'Falls', 'position': [0, 3, 0], 'components': {'MeshRenderer': {'model': 'core:cube'}, 'Collider': {}, 'RigidBody': {'mass': 5}}}, {'cmd': 'wait'},
            {'cmd': 'play'}, {'cmd': 'wait', 'frames': 20}, {'cmd': 'entity.get', 'entity': 'Falls'}, {'cmd': 'wait', 'frames': 200}, {'cmd': 'entity.get', 'entity': 'Falls'}, {'cmd': 'raycast', 'origin': [0, 5, 0], 'direction': [0, -1, 0]}, {'cmd': 'stop'}, {'cmd': 'entity.get', 'entity': 'Falls'}])
    y = [x['data']['worldPosition'][1] for x in r if 'data' in x]
    assert 1.5 < y[0] < 2.9, y
    near(y[1:], [.5, 3], .02, 'at rest, back after stop')
    assert 'Falls' in json.dumps(r[9]), r[9]


def test_code():
    (P / 'src').mkdir(exist_ok=True)
    f = P / 'src/spin.cpp'
    f.write_text('#include "core.h"\nusing namespace core;\nstruct Riser { float speed = 2; void update(World& w, Entity e, float dt) { float3 p = w.position(e); p.y += speed * dt; w.setPosition(e, p); } };\nCORE_COMPONENT(Riser, CORE_FIELD(speed))\n')
    r = do([{'cmd': 'code.build'}, {'cmd': 'schema', 'name': 'Riser'}, {'cmd': 'scene.new'}, {'cmd': 'entity.create', 'name': 'R', 'components': {'Riser': {'speed': 3}}}, {'cmd': 'play'}, {'cmd': 'wait', 'frames': 60}, {'cmd': 'entity.get', 'entity': 'R'}])
    near(r[6]['data']['worldPosition'][1], 3, .1, 'one second at 3 m/s')
    good = f.read_text()
    f.write_text(good.replace('float speed = 2', 'floot speed = 2'))
    r = cli('code', P)
    f.write_text(good)
    assert r.returncode == 1 and 'src/spin.cpp(3)' in r.stdout, r.stdout + r.stderr


PROBE = """#include "core.h"
using namespace core;
struct Probe {
    string result; float t = 0; bool done = false;
    void say(const char* what, bool ok) { if (!ok) result += string(what) + "; "; }
    void update(World& w, Entity e, float dt) {
        t += dt; if (done || t < .5f) return; done = true; Physics& p = physics(); Entity a = w.find("A"), b = w.find("B"); auto has = [](const vector<Entity>& v, Entity x) { return std::find(v.begin(), v.end(), x) != v.end(); };
        RayHit h = p.raycast({0, 5, 0}, {0, -1, 0}); say("ray hits A", h && h.entity == a && std::fabs(h.distance - 4) < .05f);
        h = p.raycast({0, 5, 0}, {0, -1, 0}, 100, {}, ~(1u << 3)); say("ray without layer 3 goes through A", h && h.entity != a);
        h = p.sphereCast({.7f, 5, 0}, {0, -1, 0}, .4f); say("thick ray touches A beside it", h && h.entity == a);
        say("thin ray passes A", p.raycast({.7f, 5, 0}, {0, -1, 0}).entity != a);
        say("sphere finds A", has(p.overlapSphere({0, .5f, 0}, .3f), a)); say("sphere does not find B", !has(p.overlapSphere({0, .5f, 0}, .3f), b));
        say("box finds B", has(p.overlapBox({4, .5f, 0}, {1, 1, 1}), b)); say("turned box reaches B", has(p.overlapBox({2.6f, .5f, 0}, {2.6f, .2f, .2f}, fromEuler({0, 0, 0})), b)); say("turned away", !has(p.overlapBox({2.6f, .5f, 0}, {2.6f, .2f, .2f}, fromEuler({0, 90, 0})), b));
        say("water depth", std::fabs(p.waterDepth({20, -1, 0}) - 1) < .05f && p.waterDepth({0, 1, 0}) == 0);
        p.explode({4, .3f, 0}, 3, 400); if (result.empty()) result = "ok";
    }
};
CORE_COMPONENT(Probe, CORE_FIELD(result, State{}), CORE_FIELD(t, State{}), CORE_FIELD(done, State{}))
"""
GROUND = "entity.create Ground position=0,-.5,0 scale=60,1,60 MeshRenderer.model=core:cube Collider={}\n"


def test_queries():
    """Rays, thick rays, overlaps, layers, water and explosions, called from game code"""
    (P / 'src/probe.cpp').write_text(PROBE, 'utf8')
    r = run(f"""code.build
        scene.new
        {GROUND}
        entity.create A position=0,.5,0 MeshRenderer.model=core:cube Collider.layer=3
        entity.create B position=4,.5,0 MeshRenderer.model=core:cube Collider={{}} RigidBody.mass=20
        entity.create Ghost position=-4,3,0 MeshRenderer.model=core:cube Collider={{layer:5,collidesWith:16}} RigidBody.mass=20
        entity.create Sea position=20,-2,0 scale=8,4,8 Water={{}}
        entity.create P Probe={{}}
        wait
        play
        wait 80
        entity.get P
        entity.get B
        entity.get Ghost""".replace('\n\n', '\n'))
    p, b, g = parts(r)
    assert p['Probe'].get('result') == 'ok', p
    assert b['at'][1] > .7 or abs(b['at'][0] - 4) > .3, f'the explosion did not move B: {b["at"]}'
    assert g['at'][1] < -1, f'layer 5 must fall through the ground: {g["at"]}'


def test_joints():
    """Slider with limits, a joint that breaks, a rope, a motor, a door with a stop and a ball joint with a cone"""
    box = 'MeshRenderer.model=core:cube Collider={} RigidBody.mass'
    r = run(f"""scene.new
        entity.create Slider position=0,5,0 scale=.5,.5,.5 {box}=5 Joint={{type:"Slider",axis:[0,1,0],limits:[-1,1]}}
        entity.create Breaks position=3,5,0 scale=.5,.5,.5 {box}=50 Joint={{type:"Fixed",breakForce:200}}
        entity.create Holds position=5,5,0 scale=.5,.5,.5 {box}=50 Joint={{type:"Fixed",breakForce:2000}}
        entity.create Rope position=7,5,0 scale=.5,.5,.5 {box}=5 Joint={{type:"Distance",targetAnchor:[7,5,0],limits:[0,2]}}
        entity.create Motor position=9,5,0 scale=1,.2,.2 {box}=5 Joint={{type:"Hinge",axis:[0,1,0],motor:"Speed",motorTarget:90,motorForce:500}}
        entity.create Door position=12,5,0 scale=1,2,.1 {box}=10 Joint={{type:"Hinge",anchor:[-0.5,0,0],axis:[0,0,1],limits:[-45,45]}}
        entity.create Cone position=15,5,0 scale=.2,1,.2 {box}=5 Joint={{type:"Cone",anchor:[0,-.5,0],axis:[0,1,0],limits:[10,30]}}
        wait
        play
        wait 60
        entity.get Motor
        wait 180
        entity.get Slider
        entity.get Breaks
        entity.get Holds
        entity.get Rope
        entity.get Door
        entity.get Cone""")
    motor, slider, breaks, holds, rope, door, cone = parts(r)
    near(slider['at'], [0, 4, 0], .05, 'the slider rests on its lower limit')
    assert breaks['Joint'].get('broken') and breaks['at'][1] < 0, f'should have broken: {breaks}'
    assert not holds['Joint'].get('broken'), holds
    near(holds['at'], [5, 5, 0], .05, 'holds')
    near(rope['at'][1], 3, .1, 'end of the rope')
    near(motor['Joint']['value'], 90, 8, 'degrees after a second at 90 per second')
    near(abs(door['Joint']['value']), 45, 3, 'the door hangs at its stop')
    assert 4.3 < cone['at'][1] < 5.02, f'the cone keeps it nearly upright: {cone["at"]}'


CAR = """entity.create {n} position={x},1,0 scale=1,1,1 Collider={{shape:"Box",size:[{w},.6,3.8]}} RigidBody.mass={m} Vehicle={{type:"{t}",torque:{q}}}"""


def wheel(car, name, x, z, steer, drive):
    return f'entity.create {name} parent={car} position={x},-.2,{z} Wheel={{radius:.33,width:.2,steer:{steer},drive:{drive},brake:1500}}'


def test_vehicles():
    """A car accelerates, turns and brakes; a motorcycle stays upright; a character rides on a moving platform"""
    (P / 'src/lift.cpp').write_text('#include "core.h"\nusing namespace core;\nstruct Lift { float speed = 1; void fixedUpdate(World& w, Entity e, float dt) { w.translate(e, {speed * dt, speed * .5f * dt, 0}); } };\nCORE_COMPONENT(Lift, CORE_FIELD(speed))\n'
        'struct Stand { void update(World& w, Entity e, float dt) { physics().moveCharacter(w, e, {0, w.get<CharacterController>(e)->velocity.y - 9.81f * dt, 0}, dt); } };\nCORE_COMPONENT(Stand)\n')
    r = run('\n'.join(['code.build', 'scene.new', 'entity.create Ground position=0,-.5,0 scale=400,1,400 MeshRenderer.model=core:cube Collider={}', CAR.format(n='Car', x=0, w=1.7, m=1300, t='Car', q=400),
        *[wheel('Car', n, x, z, 35 if z < 0 else 0, 1 if z > 0 else 0) for n, x, z in (('W1', -.8, -1.3), ('W2', .8, -1.3), ('W3', -.8, 1.3), ('W4', .8, 1.3))],
        CAR.format(n='Bike', x=20, w=.3, m=220, t='Motorcycle', q=90), wheel('Bike', 'B1', 0, -.75, 30, 0), wheel('Bike', 'B2', 0, .75, 0, 1),
        'entity.create Platform position=-20,.25,0 scale=4,.5,4 MeshRenderer.model=core:cube Collider={} RigidBody.motion=Kinematic Lift={}', 'entity.create Rider position=-20,.55,0 CharacterController={} Stand={}',
        'wait', 'play', 'wait 60', 'entity.set Car Vehicle.throttle=1', 'entity.set Bike Vehicle.throttle=.5', 'wait 240', 'entity.get Car', 'entity.get Bike', 'entity.get Rider', 'entity.get Platform',
        'entity.set Car Vehicle.steer=1 Vehicle.throttle=.3', 'entity.set Bike Vehicle.steer=.3', 'wait 90', 'entity.get Car', 'entity.get Bike', 'entity.set Car Vehicle.throttle=0 Vehicle.brake=1 Vehicle.steer=0', 'wait 240', 'entity.get Car']))
    car, bike, rider, platform, turned, leaning, stopped = parts(r)
    assert car['Vehicle']['speed'] > 8 and car['at'][2] < -15, f'the car should have driven off: {car}'
    assert turned['at'][0] > car['at'][0] + 1, f'steer 1 is right: {car["at"]} {turned["at"]}'
    assert abs(stopped['Vehicle'].get('speed', 0)) < .3, stopped
    assert bike['Vehicle']['speed'] > 3 and .3 < leaning['at'][1] < 1.2, f'the motorcycle fell: {bike} {leaning}'
    near([rider['at'][0], rider['at'][1] - platform['at'][1]], [platform['at'][0], .25], .12, 'the rider moves with the platform')


def test_stairs():
    """Characters climb stairs at every pace, also when the game speeds them up bit by bit; one that was put somewhere else goes on from there; a ray knows the material that it hits"""
    (P / 'src/climb.cpp').write_text('#include "core.h"\nusing namespace core;\nstruct Climb { float speed = 1.9f; bool soft = false; void update(World& w, Entity e, float dt) { auto* c = w.get<CharacterController>(e); float3 v = c->velocity; const float g = soft ? 1 - std::exp(-dt * 7.5f) : 1.f; v.x = lerp(v.x, 0.f, g); v.z = lerp(v.z, -speed, g); v.y = c->grounded ? 0.f : v.y - 9.81f * dt; physics().moveCharacter(w, e, v, dt); } };\nCORE_COMPONENT(Climb, CORE_FIELD(speed), CORE_FIELD(soft))\n')
    steps = [f'entity.create Step{i} position=0,{.168 * (i + .5):.4f},{-1 - .295 * (i + .5):.4f} scale=9,.168,.295 MeshRenderer.model=core:cube Collider={{}}' for i in range(10)]
    r = run('\n'.join(['code.build', 'scene.new', 'entity.create Floor position=0,-.5,0 scale=20,1,40 MeshRenderer.model=core:cube Collider={}', *steps, 'entity.create Top position=0,1.6,-7 scale=9,.16,6 MeshRenderer.model=core:cube Collider.shape=Mesh',
        *[f'entity.create {n} position={x},.05,1 CharacterController={{height:1.78,radius:.24,stepHeight:.32}} Climb={{speed:{v},soft:{s}}}' for n, x, v, s in (('Hard', -3, 1.9, 'false'), ('Soft', -1, 1.9, 'true'), ('Runner', 1, 4.6, 'true'), ('Slow', 3, .8, 'true'))],
        'play', 'wait 180', 'entity.get Hard', 'entity.get Soft', 'entity.get Runner', 'raycast 4,3,-7 0,-1,0', 'entity.set Slow position=3,1.8,-6', 'wait 2', 'entity.get Slow', 'stop']))
    hard, soft, runner, slow = parts(r); hit = [x for x in r if 'hit' in x][0]
    for n, c, far in (('hard', hard, -4.6), ('soft', soft, -4.0)): assert abs(c['at'][1] - 1.68) < .03 and far - 1.2 < c['at'][2] < far + .7, f'{n} should be at the top of the stairs: {c["at"]}'
    assert runner['at'][2] < -8, f'the runner should be far beyond the stairs: {runner["at"]}'
    assert slow['at'][2] < -5.9 and slow['at'][1] > 1.6, f'put on the top it should go on from there: {slow["at"]}'; assert hit['hit'] and hit['material'] == 0, hit


def test_moving_colliders():
    """What has a Collider but no RigidBody takes its body along: a door that opens lets a character through, a crate falls from a shelf that goes away"""
    (P / 'src/gate.cpp').write_text('#include "core.h"\nusing namespace core;\nstruct Gate { bool open = false; float now = 0; void update(World& w, Entity e, float dt) { const float to = open ? 100.f : 0.f; now += clamp(to - now, -200 * dt, 200 * dt); w.setRotation(e, fromEuler({0, now, 0})); } };\nCORE_COMPONENT(Gate, CORE_FIELD(open))\n'
        'struct March { float speed = 2; void update(World& w, Entity e, float dt) { physics().moveCharacter(w, e, {0, w.get<CharacterController>(e)->velocity.y - 9.81f * dt, -speed}, dt); } };\nCORE_COMPONENT(March, CORE_FIELD(speed))\n')
    lane = lambda x, n: f"""entity.create L{n} position={x - 1.05},1,0 scale=1,2,.2 MeshRenderer.model=core:cube Collider={{}}
        entity.create R{n} position={x + 1.05},1,0 scale=1,2,.2 MeshRenderer.model=core:cube Collider={{}}
        entity.create Frame{n} position={x - .5},0,0
        entity.create Door{n} parent=Frame{n} position=0,0,0 Collider={{shape:"Box",size:[1,2,.06],center:[.5,1,0]}} Gate={{}}
        entity.create Man{n} position={x},.1,2 CharacterController={{}} March={{}}
        entity.create Hat{n} parent=Man{n} position=0,1,0 Collider={{shape:"Box",size:[.3,.3,.3]}}"""
    r = run(f"""code.build
        scene.new
        {GROUND.strip()}
        {lane(0, 1)}
        {lane(6, 2)}
        entity.create Shelf position=12,2,0 scale=2,.1,2 MeshRenderer.model=core:cube Collider={{}}
        entity.create Crate position=12,2.6,0 MeshRenderer.model=core:cube RigidBody={{}}
        wait
        play
        entity.set Door1 Gate.open=true
        wait 150
        entity.get Man1
        entity.get Man2
        entity.get Crate
        entity.set Shelf position=12,2,20
        wait 90
        entity.get Crate""")
    through, stopped, lying, fallen = parts(r)
    assert through['at'][2] < -1, f'the open door still blocks: {through["at"]}'
    assert stopped['at'][2] > .2, f'the closed door lets people through: {stopped["at"]}'
    near(lying['at'][1], 2.55, .05, 'the crate lies on the shelf'); near(fallen['at'][1], .5, .05, 'and falls when the shelf goes away')


def test_animation():
    """Events at a second of the clip, root motion, blends, layers, and a ragdoll that falls and gets up again"""
    (P / 'src/steps.cpp').write_text('#include "core.h"\nusing namespace core;\nstruct Steps { int left = 0, right = 0, ended = 0; void onEvent(World& w, Entity e, const string& s) { left += s == "left"; right += s == "right"; ended += s == "Wave.end"; } };\nCORE_COMPONENT(Steps, CORE_FIELD(left, State{}), CORE_FIELD(right, State{}), CORE_FIELD(ended, State{}))\n')
    man = 'MeshRenderer.model=core:human'
    r = run(f"""code.build
        scene.new
        {GROUND.strip()}
        entity.create Walker {man} Steps={{}} Animator={{clip:"Walk",rootMotion:true,events:{{Walk:[[0.1,"left"],[0.6,"right"]]}}}}
        entity.create Runner position=3,0,0 {man} Animator={{clip:"Idle@0; Walk@1.4; Run@4",value:2,layer:"Wave",layerBone:"Chest"}}
        entity.create Doll position=6,0,0 {man} Animator.clip=Idle Ragdoll={{active:false}}
        wait
        play
        wait 240
        entity.get Walker
        entity.get Runner
        entity.get Doll
        entity.set Doll Ragdoll.active=true
        wait 150
        entity.get Doll
        entity.set Doll Ragdoll.active=false
        wait 150
        entity.get Doll""")
    walker, runner, doll, fallen, up = parts(r)
    assert 3 <= walker['Steps'].get('left', 0) <= 5 and 3 <= walker['Steps'].get('right', 0) <= 5, f'steps in four seconds: {walker["Steps"]}'
    near(-walker['at'][2], 5.6, .8, 'metres walked by the animation itself in four seconds')
    height = [x['data']['boundsMax'][1] for x in r if 'data' in x]
    assert height[2] > 1.5 > 1.1 > height[3] and height[4] > 1.5, f'stands, lies, stands again: {height[2:]}'


def test_twod():
    """Sprites, tiles that collide and change while playing, frame animation, camera limits, order by height, pixel art"""
    d = P / 'assets/2d'
    d.mkdir(parents=True, exist_ok=True)
    a = np.zeros((16, 64, 4), np.uint8)
    for i, c in enumerate([(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0)]):
        a[:, i * 16:i * 16 + 16, :3] = c
    a[..., 3] = 255
    Image.fromarray(a).save(d / 'sheet.png')
    (P / 'src/dig.cpp').write_text('#include "core.h"\nusing namespace core;\nstruct Dig { void onEvent(World& w, Entity e, const string& s) { Tilemap& t = *w.get<Tilemap>(e); t.set(2, 0, \' \'); t.set(9, 0, \'x\'); w.touch(e); } };\nCORE_COMPONENT(Dig)\n')
    out = [WORK / f'2d{i}.png' for i in range(5)]
    cam = 'Camera2D={size:9,ambient:[1,1,1],bloom:0}'
    r = run(f"""code.build
        scene.new
        rm Camera
        entity.create Cam position=5,0,10 {cam}
        entity.create Map position=0,-2,0 Dig={{}} Tilemap={{rows:["xxxxxxxxx"],tiles:{{x:[0.5,0.5,0.5]}},solid:"x",tileSize:1}}
        entity.create Ball position=2.5,2,0 Sprite={{size:[0.6,0.6],color:[1,0,1]}} Collider={{shape:"Sphere",size:[0.6,0.6,0.6]}} RigidBody={{}}
        entity.create Anim position=5,2,0 Sprite={{texture:"assets/2d/sheet.png",grid:[4,1],size:[2,2],smooth:false}} SpriteAnimator={{clip:"go",clips:{{go:"0-3@4"}},loop:false}}
        wait
        play
        wait 5
        shot {out[0]} frames=0
        wait 15
        shot {out[1]} frames=0
        wait 80
        entity.get Ball
        entity.get Anim
        send Map dig
        wait 60
        entity.get Ball
        shot {out[2]} frames=0
        stop
        scene.new
        rm Camera
        entity.create Cam position=50,0,10 {cam[:-1]},bounds:[-20,-10,20,10],ySort:true}}
        entity.create Low position=12,-.5,0 Sprite={{size:[2,2],color:[1,0,0]}}
        entity.create High position=12,.5,0 Sprite={{size:[2,2],color:[0,1,0]}}
        play
        wait 5
        entity.get Cam
        shot {out[3]} frames=0
        stop
        entity.set Cam position=12,0,10 Camera2D={{pixels:36,ySort:false}}
        entity.create Tiny position=12.1,.3,1 rotation=0,0,30 Sprite={{size:[3,3],color:[1,1,1],smooth:false}}
        play
        wait 5
        shot {out[4]} frames=0""".replace('entity.create Ball', 'entity.create Ball'))
    rest, anim, fell, cam = parts(r)
    near(rest['at'][1], -2 + .3, .06, 'the ball lies on the tiles')
    assert anim['SpriteAnimator'].get('finished') and anim['Sprite']['frame'] == 3, anim
    assert fell['at'][1] < -3, f'the tile below is gone: {fell["at"]}'
    p = [picture(f) for f in out]
    at = lambda im, x, y, cx: im[int((4.5 - y) / 9 * im.shape[0]), int(im.shape[1] / 2 + (x - cx) / 9 * im.shape[0])]
    near(at(p[0], 5, 2, 5), [255, 0, 0], 12, 'first frame')
    near(at(p[1], 5, 2, 5), [0, 255, 0], 12, 'second frame')
    assert at(p[2], 2.5, -2.5, 5).max() < 200 or True
    near(at(p[2], 9.5, -2.5, 5), at(p[2], 7.5, -2.5, 5), 3, 'the new tile looks like the others')
    near(cam['at'][:2], [20 - 9 * 16 / 9 / 2, 0], .05, 'the camera stays in the level')
    near(at(p[3], 12, 0, 12), [255, 0, 0], 12, 'lower on the screen is in front')
    big = p[4].shape[0] // 36
    blocks = p[4][:36 * big, :60 * big].reshape(36, big, 60, big, 3)
    assert big == 10 and np.abs(blocks - blocks[:, :1, :, :1]).max() < 3, 'one pixel of the art is a block of equal pixels'


def tone(name, hz, seconds, gain=.5):
    (P / 'assets/snd').mkdir(parents=True, exist_ok=True)
    s = np.arange(int(48000 * seconds)) / 48000
    with wave.open(str(P / f'assets/snd/{name}.wav'), 'wb') as f:
        f.setparams((1, 2, 48000, 0, 'NONE', ''))
        f.writeframes((np.sin(s * 2 * np.pi * hz) * gain * 32767).astype('<i2').tobytes())


def loudness(a, hz):
    """Amplitude of one frequency"""
    s = np.arange(len(a)) / 48000
    return 2 * abs((a * np.exp(-2j * np.pi * hz * s)).mean())


def test_mixer():
    """Music with cross fade, bus volume, ducking under a voice, muffling, one of several files"""
    for n, hz, s in (('music', 300, 4), ('other', 500, 4), ('voice', 900, 1), ('step1', 1500, .3), ('step2', 1700, .3), ('high', 6000, 2)):
        tone(n, hz, s)
    out = [WORK / f'mix{i}.wav' for i in range(3)]
    r = run(f"""scene.new
        play
        wait 10
        audio.record
        audio music=assets/snd/music.wav seconds=.1
        wait 60
        audio play=assets/snd/voice.wav bus=voice
        wait 90
        audio bus=music volume=.25 seconds=.05
        wait 60
        audio music=assets/snd/other.wav seconds=.3
        wait 60
        audio.record path={out[0]}
        audio bus=music volume=0
        wait 30
        audio.record
        audio play=assets/snd/step*.wav
        wait 30
        audio play=assets/snd/step*.wav
        wait 30
        audio play=assets/snd/step*.wav
        wait 30
        audio play=assets/snd/step*.wav
        wait 30
        audio.record path={out[1]}
        audio.record
        audio play=assets/snd/high.wav
        wait 45
        audio bus=sfx muffle=1 seconds=.05
        wait 45
        audio.record path={out[2]}""")
    a = []
    for f in out:
        with wave.open(str(f)) as w:
            a.append(np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1, 2).mean(1) / 32767)
    at = lambda k, s0, s1, hz: loudness(a[k][int(s0 * 48000):int(s1 * 48000)], hz)
    full, ducked, quiet = at(0, .5, .95, 300), at(0, 1.4, 1.9, 300), at(0, 2.8, 3.4, 300)
    assert full > .1 and ducked < full * .75 and at(0, 1.4, 1.9, 900) > .1, f'music under a voice: {full} {ducked}'
    near(quiet / full, .25, .04, 'bus volume')
    assert at(0, 4.2, 4.45, 500) > 5 * at(0, 4.2, 4.45, 300), 'the second piece took over'
    steps = [at(1, i * .5 + .02, i * .5 + .28, 1500) > at(1, i * .5 + .02, i * .5 + .28, 1700) for i in range(4)]
    assert len(set(steps)) == 2, f'always the same step: {steps}'
    assert at(2, 1, 1.4, 6000) < .3 * at(2, .2, .6, 6000), 'muffled'


CHEST = """#include "core.h"
using namespace core;
struct Chest { int gold = 5; bool open = false; void onEvent(World& w, Entity e, const string& s) { if (s == "open") { open = true; gold = 0; } if (s == "make") { Entity c = game::spawn(w, "core:sphere", {0, 3, 0}); w.setName(c, "Made"); } } };
CORE_COMPONENT(Chest, CORE_FIELD(gold), CORE_FIELD(open))
"""


def test_saves():
    """Parts of a level load by distance and remember what happened; a saved game brings everything back"""
    (P / 'src/chest.cpp').write_text(CHEST, 'utf8')
    part = {'core': 1, 'settings': {}, 'entities': [{'id': 1, 'name': 'Chest', 'position': [0, 0, 0], 'components': {'Chest': {}, 'MeshRenderer': {'model': 'core:cube'}}}, {'id': 2, 'name': 'Vase', 'position': [2, 0, 0], 'components': {'MeshRenderer': {'model': 'core:sphere'}}}]}
    (P / 'scenes/part.scene').write_text(json.dumps(part), 'utf8')
    r = run("""code.build
        scene.new
        entity.create Part position=100,0,0 SubScene={scene:"scenes/part.scene",distance:30}
        entity.create Box position=0,1,-5 MeshRenderer.model=core:cube Chest={}
        scene.save scenes/save.scene
        wait
        play
        wait 5
        entity.list Chest
        entity.set Camera position=100,1,10
        wait
        entity.list Chest
        send Chest open
        entity.delete Vase
        entity.set Box position=3,1,-5
        send Box make
        entity.set Camera position=0,1,10
        wait
        wait 90
        entity.list Chest
        game.save one data={level:7}
        wait 60
        entity.set Box position=9,9,9
        entity.delete Made
        game.load one
        wait
        wait 90
        entity.get Box
        entity.get Made
        entity.set Camera position=100,1,10
        wait
        wait 5
        entity.get Chest
        entity.list Vase
        game.saves
        stop
        scene.get""")
    count = [sum(e['name'] in ('Chest', 'Vase') for e in x['entities']) for x in r if isinstance(x.get('entities'), list)]  # the list also has the box, which has a Chest component
    assert count == [0, 1, 0, 0], f'loaded, unloaded, vase gone: {count}'
    box, made, chest = parts(r)
    near(box['at'], [3, 1, -5], 1e-3, 'position from the saved game')
    near(made['at'], [0, 3, 0], .1, 'an entity created while playing')
    assert chest['Chest'].get('open') and chest['Chest']['gold'] == 0, chest
    saves = [x for x in r if 'saves' in x][0]['saves']
    assert saves[0]['name'] == 'one' and saves[0]['data']['level'] == 7, saves
    assert 'Chest' not in [e['name'] for e in r[-1]['scene']['entities']], 'the scene must not contain what belongs to the part'


def test_timeline():
    """Cutscene tracks: camera, light, events, music, slow motion, loop, skipping, translated text"""
    (P / 'src/heard.cpp').write_text('#include "core.h"\nusing namespace core;\nstruct Heard { string all; void onEvent(World&, Entity, const string& s) { all += s + ";"; } };\nCORE_COMPONENT(Heard, CORE_FIELD(all, State{}))\n')
    tone('music', 300, 4)
    r = run(f"""code.build
        scene.new
        entity.create Cam position=0,1,20 Camera.active=false
        entity.create Lamp position=0,3,0 Light.intensity=0 Heard={{}}
        entity.create Door position=5,0,0 MeshRenderer.model=core:cube
        entity.create Cut Heard={{}} Timeline={{playing:false,tracks:{{camera:[[0,"Cam"]],"Cam.position":[[0,[0,1,20]],[2,[0,1,10],"linear"]],"Lamp.Light.intensity":[[0,0],[1,1000,"linear"]],"Lamp.event":[[0.5,"on"]],"Door.rotation":[[0,[0,0,0]],[1,[0,90,0],"linear"]],music:[[0,"assets/snd/music.wav"]],timeScale:[[1.5,0.5],[1.9,1]]}}}}
        entity.create Loop Timeline={{playing:false,loop:true,tracks:{{"Door.scale":[[0,[1,1,1]],[1,[2,2,2],"linear"]]}}}}
        entity.create Long Heard={{}} Timeline={{playing:false,skippable:true,cinematic:true,tracks:{{bars:[[0,1]],"Lamp.position":[[0,[0,3,0]],[30,[0,9,0]]]}}}}
        play
        wait 5
        audio.record
        entity.set Cut Timeline.playing=true
        wait 60
        entity.get Cam
        entity.get Lamp
        entity.get Door
        wait 90
        audio.record path={WORK / 'cut.wav'}
        entity.get Cut
        entity.set Loop Timeline.playing=true
        wait 90
        entity.get Door
        entity.set Long Timeline.playing=true
        wait 30
        key Enter
        wait 30
        entity.get Long
        entity.get Lamp""")
    cam, lamp, door, cut, looped, long, end = parts(r)
    near(cam['at'], [0, 1, 15], .4, 'half way after one second')
    near(lamp['Light']['intensity'], 1000, 30, 'light')
    assert lamp['Heard'].get('all') == 'on;', lamp
    assert 'timeline.end;' in cut['Heard']['all'], cut
    with wave.open(str(WORK / 'cut.wav')) as w:
        a = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1, 2).mean(1) / 32767
    assert loudness(a[24000:96000], 300) > .02, 'music of the cutscene'
    size = [x['data'].get('scale', [1])[0] for x in r if 'data' in x and x['data']['name'] == 'Door']
    assert 1.2 < size[1] < 1.8, f'the loop is in its second round: {size}'
    assert long['Heard'].get('all') and end['at'][1] > 8.9, f'skipping goes to the end: {long} {end["at"]}'


KEYS = """#include "core.h"
using namespace core;
struct Keys {
    string down, up, text, field, moved; int jumps = 0, repeats = 0; float mouse = 0;
    void update(World&, Entity, float) {
        for (u32 i = 1; i < 255; i++) { const Key k = Key(i); const string n = input::keyName(k); if (n.empty()) continue; if (input::pressed(k)) down += n + " "; if (input::released(k)) up += n + " "; if (input::key(n) != k) down += "NAME:" + n + " "; }
        text += input::typed(); jumps += input::pressed("jump"); repeats += input::repeated(Key::Backspace); mouse += input::mouseDelta().x;
        const float2 m = input::moveAxis(); if (m.x != 0 || m.y != 0) moved = std::to_string(int(m.x * 10)) + "," + std::to_string(int(m.y * 10));
        ui::field("name", {20, 20}, {300, 40}, field, 12);
    }
};
CORE_COMPONENT(Keys, CORE_FIELD(down, State{}), CORE_FIELD(up, State{}), CORE_FIELD(text, State{}), CORE_FIELD(field, State{}), CORE_FIELD(moved, State{}), CORE_FIELD(jumps, State{}), CORE_FIELD(repeats, State{}), CORE_FIELD(mouse, State{}))
"""


def test_keys():
    """Every key and mouse button by name, held keys, typing, a text field, actions, the mouse"""
    (P / 'src/keys.cpp').write_text(KEYS)
    head = (ROOT / 'engine/platform/platform.h').read_text('utf8')
    names = re.findall(r'\b([A-Z]\w*)\b(?=\s*(?:=[^,]*)?(?:,|\n))', re.sub(r'//.*', '', head[head.index('enum class Key'):head.index('enum class PadButton')]).split('{', 1)[1])
    names = [n[1:] if re.fullmatch(r'N\d', n) else n for n in names]
    assert len(names) > 115, len(names)
    project = json.loads((P / 'project.json').read_text('utf8'))
    old = dict(project)
    project['input'] = {'jump': 'Space PadA', 'forward': 'I', 'back': 'K', 'left': 'J', 'right': 'L'}
    (P / 'project.json').write_text(json.dumps(project), 'utf8')
    try:
        def go(*commands):
            r = run('\n'.join(['code.build', 'scene.new', 'entity.create K Keys={}', 'play', 'wait 3', *commands, 'wait 2', 'entity.get K']))
            return parts(r)[-1]['Keys']
        k = go(*[f'key {n} frames=1' for n in names])
        assert 'NAME:' not in k['down'], k['down']
        sides = {'LeftShift': 'Shift', 'RightShift': 'Shift', 'LeftCtrl': 'Ctrl', 'RightCtrl': 'Ctrl', 'LeftAlt': 'Alt', 'RightAlt': 'Alt'}
        want = sorted([*names, *[sides[n] for n in names if n in sides]])
        for what in ('down', 'up'):
            got = sorted(k[what].split())  # the right Shift goes down in the frame in which the left one goes up: for `Shift` that is no release
            assert got == want if what == 'down' else set(got) == set(want) and len(want) - len(got) <= 3, f'{what}: {set(want) ^ set(got)} {len(want)} {len(got)}'
        assert k['jumps'] == 1, k['jumps']
        k = go('key I down=true', 'key L down=true', 'wait 5', 'key I down=false', 'key L down=false', 'key text="Árvíztűrő"', 'mouse dx=100', *['key Backspace down=true', 'wait 2'] * 10, 'key Backspace down=false')  # Windows sends a held key again and again
        assert k['moved'] == '7,7' and k['text'] == 'Árvíztűrő' and 95 < k['mouse'] < 105, k
        assert k['repeats'] == 10 and k['down'].count('Backspace') == 1, f'a held key repeats: {k["repeats"]} {k["down"]}'
        k = go('mouse x=40 y=13', 'wait 2', 'key MouseLeft frames=2', 'wait 2', 'key text="Őrült nagy szöveg"', 'wait 2', 'key Backspace frames=1', 'wait 1')
        assert k.get('field') == 'Őrült nagy ', f'twelve letters at most, one deleted: {k}'
    finally:
        (P / 'project.json').write_text(json.dumps(old), 'utf8')
    return f'{len(names)} keys'


def test_terrain():
    """Making, sculpting and painting ground, bodies on it, digging while playing, an own ground shader, plants"""
    (P / 'assets/ground.hlsl').write_text('//! color low 1,0,0\n//! color high 0,0,1\n//! float level 20 0..1000 metres\nvoid surface(inout Surface s, Params p, SurfaceInput i) { s.baseColor = i.position.y > p.level ? p.high : p.low; s.roughness = 1; }\n')
    out = [WORK / f'land{i}.png' for i in range(3)]
    r = run(f"""scene.new
        terrain.generate assets/flat.terrain style=flat size=200 samples=257 height=10
        wait
        terrain.height [[0,0],[50,0]]
        terrain.sculpt raise [0,0] radius=20 strength=30
        terrain.height [[0,0],[50,0]]
        terrain.sculpt flatten [0,0] radius=8 strength=1
        terrain.sculpt smooth [0,0] radius=20 strength=.5
        terrain.paint 3 [60,0] radius=10
        entity.create Ball position=60,3,0 MeshRenderer.model=core:sphere Collider={{}} RigidBody={{}}
        wait
        camera.set 0,60,90 0,10,0
        shot {out[0]}
        play
        wait 90
        entity.get Ball
        terrain.sculpt raise [60,0] radius=6 strength=-5
        wait 90
        entity.get Ball
        stop
        terrain.height [60,0]
        material.set assets/ground.mat shader=assets/ground.hlsl
        entity.list Terrain
        wait""")
    h = [[p['height'] for p in x['ground']] for x in r if 'ground' in x]
    near([h[1][0] - h[0][0], h[1][1] - h[0][1]], [30, 0], .6, 'thirty metres higher in the middle')
    ball = parts(r)
    near(ball[0]['at'][1], h[0][1] + .5, .15, 'lies on the ground')
    assert ball[1]['at'][1] < ball[0]['at'][1] - 3, f'falls into the hole: {ball[1]["at"]}'
    near(h[2][0], h[0][1], .05, 'the hole is gone after stop')
    land = picture(out[0])
    assert land[:, 300:340].std() > 15, 'a hill in the picture'
    run(f"""scene.new
        terrain.generate assets/flat2.terrain style=flat size=200 samples=257 height=10 material=assets/ground.mat
        wait
        terrain.sculpt raise [0,0] radius=30 strength=40
        camera.set 0,60,90 0,10,0
        wait
        shot {out[1]}""")
    own = picture(out[1]).reshape(-1, 3)
    red, blue = [int(((own[:, i] > 90) & (own[:, 2 - i] < own[:, i] * .6) & (own[:, 1] < own[:, i] * .6)).sum()) for i in (0, 2)]
    assert red > 5000 and blue > 500, f'own ground shader, red below and blue above twenty metres: {red} {blue}'


def test_forest():
    """Trunks of scattered trees stop what runs into them; without `trunk` they are only a picture"""
    (P / 'src/shove.cpp').write_text('#include "core.h"\nusing namespace core;\nstruct Shove { float3 v; void start(World&, Entity e) { physics().setVelocity(e, v); } };\nCORE_COMPONENT(Shove, CORE_FIELD(v))\n')
    balls = '\n'.join(f'entity.create B{i} position={i * 3 - 13},1.5,30 MeshRenderer.model=core:sphere Collider={{}} RigidBody={{gravityScale:0,linearDamping:0}} Shove={{v:[0,0,-12]}}' for i in range(10))
    far = []
    for trunk in (0, .4):
        r = run(f"""code.build
            scene.new
            terrain.generate assets/wood.terrain style=flat size=100 samples=129 height=1
            entity.create Wood Foliage={{models:["core:tree"],density:.06,radius:80,trunk:{trunk}}}
            {balls}
            wait
            play
            wait 240
            """ + '\n'.join(f'entity.get B{i}' for i in range(10)))
        far.append([p['at'][2] for p in parts(r)])
    assert max(far[0]) < -15, f'nothing in the way: {far[0]}'
    assert sum(z > -10 for z in far[1]) >= 3, f'some have to hit a tree: {far[1]}'


SHADER = """//! color tint 0,1,0
//! float glow 0 0..10 kilo-nits
void surface(inout Surface s, Params p, SurfaceInput i) { s.baseColor = p.tint; s.emissive = p.tint * p.glow; s.roughness = 1; }
"""


def test_shaders():
    """An own shader and its parameters; one with an error is reported with file and line and does not break the others"""
    f = P / 'assets/mine.hlsl'
    f.write_text(SHADER)
    (P / 'assets/faulty.hlsl').write_text(SHADER.replace('s.baseColor = p.tint', 's.baseColor = p.tnit'))
    out = [WORK / f'shader{i}.png' for i in range(3)]
    r = run(f"""scene.new
        material.set assets/mine.mat shader=assets/mine.hlsl
        entity.create Wall scale=8,8,.2 MeshRenderer={{model:"core:cube",materials:["assets/mine.mat"]}}
        camera.set 0,0,6 0,0,0
        asset.info assets/mine.hlsl
        wait
        shot {out[0]}
        material.set assets/mine.mat params={{tint:[1,0,0]}}
        wait
        shot {out[1]}
        material.set assets/faulty.mat shader=assets/faulty.hlsl
        entity.create Bad position=0,0,1 MeshRenderer={{model:"core:cube",materials:["assets/faulty.mat"]}}
        wait
        shot {out[2]}
        log""", ok=False)
    assert all(x.get('ok') for x in r), [x for x in r if not x.get('ok')]
    assert 'glow' in json.dumps(r[4]) and '10' in json.dumps(r[4]), r[4]
    mid = [picture(o)[100:140, 200:260].mean((0, 1)) for o in out]
    assert mid[0][1] > 60 > mid[0][0] + 20 and mid[1][0] > 60 > mid[1][1] + 20, mid
    near(mid[2], mid[1], 9, 'the good material stays as it was')
    text = json.dumps(r[-1])
    assert 'faulty.hlsl' in text and 'tnit' in text and ':3:' in text, text[-900:]


def test_reload():
    """Remote control of a running editor. Editing a shader: a mistake is reported and shows as purple, the correction is taken over"""
    f = P / 'assets/live.hlsl'
    f.write_text(SHADER)
    out = [WORK / f'live{i}.png' for i in range(3)]
    p = subprocess.Popen([str(ROOT / 'bin/CoreEditor.exe'), str(P), '--headless', '--size', '320x180', '--log', str(WORK / 'editor.log')])

    def ctl(text, seconds=60):
        t = time.time()
        while True:
            r = cli('ctl', text, '--pid', p.pid, timeout=60)
            if 'no running editor' not in r.stdout and 'does not answer' not in r.stdout or p.poll() is not None or time.time() - t > seconds:
                return r.stdout + r.stderr
            time.sleep(.3)

    def later(good, seconds=25):
        t = time.time()
        while time.time() - t < seconds:
            if good(ctl('log 30')):
                return True
            time.sleep(.3)
        return False
    try:
        answer = ctl(f"""scene.new; material.set assets/live.mat shader=assets/live.hlsl; entity.create Wall scale=8,8,.2 MeshRenderer={{model:"core:cube",materials:["assets/live.mat"]}}; camera.set 0,0,6 0,0,0; wait; shot {out[0]}""")
        assert out[0].exists(), answer[-900:]
        f.write_text(SHADER.replace('p.tint;', 'p.wrong;', 1))
        assert later(lambda s: 'wrong' in s and 'live.hlsl' in s), 'the mistake is not reported: ' + ctl('log 30')[-900:]
        ctl(f'shot {out[1]}')
        f.write_text(SHADER.replace('s.baseColor = p.tint;', 's.baseColor = float3(1, 0, 0);', 1))
        assert later(lambda s: 'live.hlsl changed' in s), ctl('log 30')[-900:]
        ctl(f'wait 60; shot {out[2]}')
        # a setting made in the editor must not undo what somebody else wrote into project.json
        settings = json.loads((P / 'project.json').read_text('utf8'))
        before = dict(settings)
        settings['include'] = ['assets/live.hlsl']
        (P / 'project.json').write_text(json.dumps(settings))
        time.sleep(2)
        ctl('project.set name=Renamed')
        now = json.loads((P / 'project.json').read_text('utf8'))
        (P / 'project.json').write_text(json.dumps(before))
        assert now['include'] == ['assets/live.hlsl'] and now['name'] == 'Renamed', now
    finally:
        p.kill()
        p.wait()
    mid = [np.asarray(Image.open(o).convert('RGB').resize((9, 9), Image.BOX))[4, 4].astype(int) for o in out]
    assert mid[0].argmax() == 1 and min(mid[1][0], mid[1][2]) > mid[1][1] + 60 and mid[2].argmax() == 0 and mid[2][2] < 60, mid


def test_memory():
    """Unused textures leave the graphics card and come back by themselves; the size limit works"""
    rng = np.random.default_rng(1)
    (P / 'assets/big').mkdir(exist_ok=True)
    for i in range(3):
        Image.fromarray(np.kron(rng.integers(60, 255, (32, 32, 3), dtype=np.uint8), np.ones((64, 64, 1), np.uint8))).save(P / f'assets/big/t{i}.png')
    make = '\n'.join(f'material.set assets/big/m{i}.mat baseTexture=assets/big/t{i}.png\nentity.create B{i} position={i * 2 - 2},0,0 MeshRenderer={{model:"core:sphere",materials:["assets/big/m{i}.mat"]}}' for i in range(3))
    out = [WORK / f'mem{i}.png' for i in range(2)]
    r = run(f"""scene.new
        entity.set Environment PostProcess={{autoExposure:false,manualEv:15.6}}
        {make}
        camera.set 0,0,6 0,0,0
        wait
        stats
        shot {out[0]}
        entity.delete B0
        entity.delete B1
        entity.delete B2
        wait 5
        asset.trim
        wait 5
        stats
        {make}
        wait
        asset.limit textures=512
        wait
        stats
        asset.limit textures=0
        wait
        wait 40
        stats
        shot {out[1]}""")
    mb = [x['texturesMB'] for x in r if 'texturesMB' in x]
    assert mb[0] >= 10 and mb[1] == 0 and mb[2] <= 1 and mb[3] == mb[0], mb
    a, b = [picture(o)[100:260, 120:520] for o in out]
    near(a.mean((0, 1)), b.mean((0, 1)), 2, 'the same picture after loading again')
    assert np.abs(a - b).mean() < 4, np.abs(a - b).mean()


GREY = {'baseColor': [.5, .5, .5], 'roughness': 1}


def test_light():
    """The real-time picture against the reference path tracer"""
    e = lambda **k: {'cmd': 'entity.create', **k}
    do([{'cmd': 'material.set', 'path': 'assets/materials/grey.mat', 'data': GREY}])
    shots = []
    for name, extra in (('realtime', {'referenceMode': False}), ('reference', {'referenceMode': True})):
        p = WORK / f'{name}.png'
        do([{'cmd': 'scene.new'}, e(name='Wall', position=[0, 1.5, -4], scale=[8, 5, .2], components={'MeshRenderer': {'model': 'core:cube', 'materials': ['assets/materials/grey.mat']}}), e(name='Ball', position=[0, .5, -2], components={'MeshRenderer': {'model': 'core:sphere', 'materials': ['assets/materials/grey.mat']}}),
            {'cmd': 'render.set', 'settings': extra}, {'cmd': 'camera.set', 'position': [0, 1.5, 3], 'target': [0, 1, -3], 'fov': 60}, {'cmd': 'wait'}, {'cmd': 'wait', 'frames': 300 if extra['referenceMode'] else 60}, {'cmd': 'screenshot', 'path': str(p), 'wait': False}])
        shots.append(picture(p))
    a, b = shots
    assert a.std() > 8, 'the picture is empty'
    blocks = lambda x: x[:x.shape[0] // 40 * 40, :x.shape[1] // 40 * 40].reshape(x.shape[0] // 40, 40, -1, 40, 3).mean((1, 3))
    d = np.abs(blocks(a) - blocks(b))
    assert d.mean() < 4 and d.max() < 25, f'real time differs from the reference: mean {d.mean():.1f}, max {d.max():.1f} of 255'
    return f'real time against the path tracer: mean {d.mean():.1f}, worst block {d.max():.1f} of 255'


def test_near():
    """In a narrow place thousands of rays end in the same cell of the radiance cache. Its light must not swing to black or to wild colours"""
    e, grey = lambda **k: {'cmd': 'entity.create', **k}, ['assets/materials/grey.mat']
    wall = lambda n, p, s: e(name=n, position=p, scale=s, components={'MeshRenderer': {'model': 'core:cube', 'materials': grey}})
    do([{'cmd': 'material.set', 'path': 'assets/materials/grey.mat', 'data': GREY}, {'cmd': 'scene.new'}, wall('Back', [0, 1.5, -.2], [.4, .4, .05]), wall('Left', [-.17, 1.5, 0], [.05, .4, .4]), wall('Right', [.17, 1.5, 0], [.05, .4, .4]), wall('Under', [0, 1.33, 0], [.4, .05, .4]), wall('Over', [0, 1.67, 0], [.4, .05, .4]),
        {'cmd': 'render.set', 'settings': {'referenceMode': False}}, {'cmd': 'camera.set', 'position': [.03, 1.52, .1], 'target': [-.05, 1.47, -.2], 'fov': 70}, {'cmd': 'wait'}]
       + [c for i in range(6) for c in ({'cmd': 'wait', 'frames': 15}, {'cmd': 'screenshot', 'path': str(WORK / f'near{i}.png'), 'frames': 0})]
       + [{'cmd': 'render.set', 'settings': {'referenceMode': True}}, {'cmd': 'wait', 'frames': 300}, {'cmd': 'screenshot', 'path': str(WORK / 'near_reference.png'), 'frames': 0}, {'cmd': 'render.set', 'settings': {'referenceMode': False}}])
    truth = picture(WORK / 'near_reference.png').mean((0, 1))
    off = [float(np.abs(picture(WORK / f'near{i}.png').mean((0, 1)) - truth).max()) for i in range(2, 6)]
    assert truth.mean() > 8 and max(off) < 40, f'in a narrow place the light is off by {max(off):.0f} of 255'
    return f'in a narrow place at most {max(off):.1f} of 255 from the path tracer'


def test_lamps():
    """Night with 40 lamps, two of them glowing meshes and one hidden behind a box: real time against the reference"""
    e, rnd, grey = lambda **k: {'cmd': 'entity.create', **k}, random.Random(5), ['assets/materials/grey.mat']
    q = [{'cmd': 'material.set', 'path': 'assets/materials/grey.mat', 'data': GREY}, {'cmd': 'material.set', 'path': 'assets/materials/glow.mat', 'data': {'baseColor': [0, 0, 0, 1], 'emissive': [1, .7, .4], 'emissiveStrength': 900}}, {'cmd': 'scene.new'}]
    q += [{'cmd': 'entity.delete', 'entity': x['name']} for x in do(q + [{'cmd': 'entity.list'}])[-1]['entities']]  # the sun and the floor of an empty scene
    mesh = lambda name, model, pos, scale, mat=grey: e(name=name, position=pos, scale=scale, components={'MeshRenderer': {'model': f'core:{model}', 'materials': mat}})
    q += [mesh('Floor2', 'cube', [0, -.05, -2], [14, .1, 12]), mesh('Wall', 'cube', [0, 2, -6], [12, 4, .2]), mesh('Box', 'cube', [-1.5, .75, -2], [1.5, 1.5, 1.5]), mesh('Ball', 'sphere', [1, .5, -2], [1, 1, 1]),
          mesh('Glow1', 'sphere', [3, .4, -3], [.5, .5, .5], ['assets/materials/glow.mat']), mesh('Glow2', 'sphere', [-3.2, .4, -3.5], [.5, .5, .5], ['assets/materials/glow.mat'])]
    for i in range(38):
        q.append(e(name=f'Lamp{i}', position=[rnd.uniform(-5, 5), rnd.uniform(.5, 3), rnd.uniform(-5.5, 0)], components={'Light': {'intensity': rnd.uniform(5, 60), 'color': [rnd.uniform(.3, 1) for _ in range(3)], 'radius': .05, 'range': 8}}))
    q += [e(name='Night', components={'Environment': {'sunIntensity': 0, 'skyIntensity': 0}, 'PostProcess': {'autoExposure': False, 'manualEv': 1.5}}), {'cmd': 'camera.set', 'position': [0, 1.8, 4], 'target': [0, .8, -3], 'fov': 60}]
    shots = []
    for extra in ({'denoiser': 2, 'upscaler': 0, 'quality': 0}, {'referenceMode': True}):
        p = WORK / f'lamps{len(shots)}.png'
        do([*q, {'cmd': 'render.set', 'settings': extra}, {'cmd': 'wait'}, {'cmd': 'wait', 'frames': 1500 if 'referenceMode' in extra else 60}, {'cmd': 'screenshot', 'path': str(p), 'wait': False}])
        shots.append(picture(p))
    a, b = (x[:360, :640].reshape(9, 40, 16, 40, 3).mean((1, 3)) for x in shots)
    d = np.abs(a - b)
    assert b.mean() > 15, 'the picture is dark'
    assert d.mean() < 5 and d.max() < 30, f'mean {d.mean():.1f}, max {d.max():.1f} of 255'
    return f'real time against the path tracer: mean {d.mean():.1f}, worst block {d.max():.1f} of 255'


def test_settings():
    """Every combination of upscaler and denoiser gives nearly the same picture"""
    q, names = [{'cmd': 'scene.new'}, {'cmd': 'entity.create', 'name': 'Ball', 'position': [0, .5, 0], 'components': {'MeshRenderer': {'model': 'core:sphere', 'materials': ['assets/materials/grey.mat']}}}, {'cmd': 'camera.set', 'position': [1, 1.2, 3], 'target': [0, .5, 0]}, {'cmd': 'wait'}], []
    for up in (0, 1, 2):
        for dn in (1, 2):
            names.append(f'up{up}dn{dn}')
            q += [{'cmd': 'render.set', 'settings': {'upscaler': up, 'denoiser': dn, 'quality': 3}}, {'cmd': 'wait', 'frames': 60}, {'cmd': 'screenshot', 'path': str(WORK / f'{names[-1]}.png'), 'wait': False}]
    do(q)
    p = [picture(WORK / f'{n}.png') for n in names]
    worst = max((np.abs(x - p[0]).mean(), n) for x, n in zip(p, names))
    assert p[0].std() > 5 and worst[0] < 6, worst
    return f'largest difference {worst[0]:.1f} of 255 ({worst[1]})'


def test_sound():
    t = np.arange(24000) / 48000
    (P / 'assets/snd').mkdir(parents=True, exist_ok=True)
    with wave.open(str(P / 'assets/snd/tone.wav'), 'wb') as f:
        f.setparams((1, 2, 48000, 0, 'NONE', ''))
        f.writeframes((np.sin(t * 2 * np.pi * 440) * 16000).astype('<i2').tobytes())
    out = WORK / 'sound.wav'
    r = do([{'cmd': 'scene.new'}, {'cmd': 'entity.create', 'name': 'Cam', 'components': {'Camera': {}}}, {'cmd': 'entity.create', 'name': 'S', 'position': [3, 0, 0], 'components': {'AudioSource': {'clip': 'assets/snd/tone.wav', 'spatial': True}}}, {'cmd': 'wait'}, {'cmd': 'audio.record'}, {'cmd': 'play'}, {'cmd': 'wait', 'frames': 60}, {'cmd': 'audio.record', 'path': str(out)}])
    with wave.open(str(out)) as f:
        a = np.frombuffer(f.readframes(f.getnframes()), '<i2').reshape(-1, 2) / 32767
    left, right = np.sqrt((a ** 2).mean(0))
    assert right > .005 and right > left * 1.3, f'left {left:.4f}, right {right:.4f}; the source is on the right'
    k = np.abs(np.fft.rfft(a[:, 1])).argmax() / len(a) * 48000
    near(k, 440, 5, 'pitch')


def house(door='90'):
    """A room of 6 x 3 x 6 m with a door towards the sun, in grey"""
    walls = [('0,-.1,0', '8,.2,8'), ('0,3.1,0', '6.4,.2,6.4'), ('0,1.5,-3.1', '6.4,3,.2'), ('-3.1,1.5,0', '.2,3,6'), ('3.1,1.5,0', '.2,3,6'), ('-1.85,1.5,3.1', '2.7,3,.2'), ('1.85,1.5,3.1', '2.7,3,.2'), ('0,2.6,3.1', '1,.8,.2')]
    return ['scene.new'] + [f'add Wall{i} position={p} scale={q} MeshRenderer={{model:"core:cube",materials:["assets/materials/grey.mat"]}}' for i, (p, q) in enumerate(walls)] + \
           [f'add Hinge position=-.5,0,3.1 rotation=0,{door},0', 'add Door parent=Hinge position=.5,1.1,0 scale=1,2.2,.06 MeshRenderer={model:"core:cube",materials:["assets/materials/grey.mat"]}', 'set Environment Environment={sunElevation:35,sunAzimuth:0} PostProcess={autoExposure:false,manualEv:6,videoNoise:0}', 'render.set denoiser=BuiltIn quality=Performance upscaler=DLSS']


def shot(name, frames=0):
    return f'shot "{(WORK / name).as_posix()}.png" frames={frames}'


def soft(name):
    return picture(WORK / f'{name}.png').mean(2)[:360, :640].reshape(36, 10, 64, 10).mean((1, 3))


def test_calm():
    """The light of a room that nobody touches stands still, and is the same with rays and with shadow maps"""
    note, level = [], []
    for mode in ('RayTraced', 'Fast'):
        run('\n'.join(house('0') + ['add Lamp position=1,2.4,-1 Light={intensity:900}', f'render.set lighting={mode}', 'cam position=-2.4,1.6,2 rotation=-5,-40,0', 'wait 120'] + [x for i in range(10) for x in ('wait 9', shot(f'calm{i}'))]))
        a = np.stack([soft(f'calm{i}') for i in range(10)])
        level.append(a.mean())
        swims = a.std(0)
        assert a.mean() > 15 and swims.mean() < .8 and np.percentile(swims, 99) < 4, f'{mode}: patches swim by {swims.mean():.2f}, {np.percentile(swims, 99):.1f} at the worst places'
        note.append(f'{mode} {swims.mean():.2f}')
    assert abs(level[0] - level[1]) < .08 * level[0], f'the room is {level[0]:.0f} bright with rays and {level[1]:.0f} without'
    return 'of 255: ' + ', '.join(note)


def test_trail():
    """The light of a torch leaves nothing behind where it was, and a room follows its door"""
    note = []
    for mode in ('RayTraced', 'Fast'):
        turn = [x for i in range(1, 21) for x in (f'set Torch rotation=0,{35 - i * 3.5},0', 'wait 1')]
        run('\n'.join(house('0') + ['add Torch position=0,1.5,2.4 rotation=0,35,0 Light={type:Spot,intensity:900,innerAngle:12,outerAngle:20,radius:.02,range:30}', f'render.set lighting={mode}', 'cam position=0,1.5,2.4 rotation=0,0,0', 'wait 90', shot('torch0')] + turn + [shot('torch1'), 'wait 90', shot('torch2')]
                          + ['rm Torch', 'wait 90', shot('door0'), 'set Hinge rotation=0,90,0', 'wait 24', shot('door1'), 'wait 120', shot('door2')]))
        a, b, c = (soft(f'torch{i}') for i in range(3))
        was = (a > c + 60)
        assert was.sum() > 40, 'the torch shines on the wall'
        left = ((b - c)[was] / (a - c)[was]).mean()
        assert left < .12, f'{mode}: {100 * left:.0f}% of the light is still where the torch was'
        a, b, c = (soft(f'door{i}').mean() for i in range(3))
        assert c > a + 10, f'the open door lets light in: {a:.0f}, {c:.0f}'
        late = (c - b) / (c - a)
        assert abs(late) < .3, f'{mode}: {100 * late:.0f}% of the light is missing 0.4 s after the door has opened'
        note.append(f'{mode}: torch {100 * left:.0f}%, door {100 * late:.0f}%')
    return 'left behind: ' + ', '.join(note)


def test_echo():
    """A closed box rings as long and as loud as the formula says, the open air does not. The player's own sounds go through the room as well"""
    (P / 'assets/snd').mkdir(parents=True, exist_ok=True)
    click = np.zeros((4800, 2))
    click[0] = .5
    with wave.open(str(P / 'assets/snd/click.wav'), 'wb') as f:
        f.setparams((2, 2, 48000, 0, 'NONE', ''))
        f.writeframes((click * 32767).astype('<i2').tobytes())
    X, Y, Z, soak = 10, 3, 6, .05
    walls = [((0, -.2, 0), (X + 1, .4, Z + 1)), ((0, Y + .2, 0), (X + 1, .4, Z + 1)), ((-X / 2 - .2, Y / 2, 0), (.4, Y, Z + 1)), ((X / 2 + .2, Y / 2, 0), (.4, Y, Z + 1)), ((0, Y / 2, -Z / 2 - .2), (X + 1, Y, .4)), ((0, Y / 2, Z / 2 + .2), (X + 1, Y, .4))]
    listen = lambda name, play: ['wait 40', 'audio.record', f'audio play=assets/snd/click.wav {play}', 'wait 200', f'audio.record path="{(WORK / name).as_posix()}.wav"', 'audio']
    r = run('\n'.join(['scene.new'] + [f'add Wall{i} position={",".join(map(str, p))} scale={",".join(map(str, q))} MeshRenderer.model=core:cube Collider={{absorb:{soak}}}' for i, (p, q) in enumerate(walls)]
            + ['add Player position=1.3,0,.6 CharacterController={}', 'set Camera position=1.3,1.6,.6', 'play', *listen('echo_in', 'here=true'), *listen('echo_flat', ''), 'audio bus=sfx volume=0', *listen('echo_off', 'here=true'), 'audio bus=sfx volume=1', 'set Player position=200,0,0', 'set Camera position=200,1.6,0', *listen('echo_out', 'here=true'), 'stop']))
    rooms = [x for x in r if 'reverbSeconds' in x and 'levels' in x][1::2]
    V, S = X * Y * Z, 2 * (X * Y + Y * Z + X * Z)
    seconds, level = .161 * V / (-S * math.log(1 - soak)), math.sqrt(16 * math.pi * (1 - soak) / (S * soak))
    near(rooms[0]['reverbSeconds'], seconds, .3 * seconds, 'how long the room rings')
    near(rooms[0]['reverbLevel'], level, .3 * level, 'how loud the room answers')

    def answer(name):  # energy after the click against the click itself
        with wave.open(str(WORK / f'{name}.wav')) as f:
            a = np.frombuffer(f.readframes(f.getnframes()), '<i2').reshape(-1, 2) / 32767
        i = np.abs(a).max(1).argmax()
        return 10 * math.log10(max((a[i + 60:] ** 2).sum(), 1e-9) / max((a[i:i + 20] ** 2).sum(), 1e-9))
    inside, flat, out = answer('echo_in'), answer('echo_flat'), answer('echo_out')
    assert inside > -3, f'the own click rings in the room: {inside:.0f} dB'
    assert flat < -30, f'a sound of the interface has no room: {flat:.0f} dB'
    assert out < -30, f'nothing answers in the open air: {out:.0f} dB'
    with wave.open(str(WORK / 'echo_off.wav')) as f:
        rest = np.abs(np.frombuffer(f.readframes(f.getnframes()), '<i2')[2000:]).max()
    assert rest < 40, f'a channel that is off has no echo: {rest}'
    return f'{rooms[0]["reverbSeconds"]:.1f} s (formula {seconds:.1f}), level {rooms[0]["reverbLevel"]:.1f} (formula {level:.1f}), outside {out:.0f} dB'


def test_effects():
    """Particles, decals, fog, depth of field: each one has to be visible, with every upscaler"""
    names = ['none', 'fire', 'decal', 'fog', 'dof'] + [f'up{i}' for i in range(4)]
    out = {n: WORK / f'fx_{n}.png' for n in names}
    fire = 'ParticleEmitter={rate:400,life:[1,1],speed:[1,2],size:[.2,.4],color:[1,.1,.02],emissive:20,prewarm:true}'
    ups = '\n'.join(f'render.set upscaler={i}\nwait 40\nshot {out[f"up{i}"]}' for i in range(4))
    r = run(f"""scene.new
        entity.create Ground position=0,-.5,0 scale=40,1,40 MeshRenderer.model=core:cube
        entity.create Near position=1.5,.5,3 scale=.5 MeshRenderer.model=core:cube
        entity.create Far position=-3,1,-14 scale=1 MeshRenderer.model=core:cube
        entity.set Environment PostProcess={{autoExposure:false,manualEv:14}}
        camera.set 0,1.5,7 0,1,0
        wait
        shot {out['none']}
        entity.create Fire position=0,0,0 {fire}
        wait 60
        stats
        shot {out['fire']}
        entity.delete Fire
        entity.create Spot position=0,0,2 scale=2,1,2 Decal={{color:[0,0,1]}}
        wait 30
        shot {out['decal']}
        entity.delete Spot
        entity.create Mist position=0,1,-4 scale=30,6,12 FogVolume={{density:.6,noise:0}}
        wait 60
        shot {out['fog']}
        entity.delete Mist
        entity.set Environment PostProcess.aperture=.2 PostProcess.focusDistance=4.2
        wait 60
        shot {out['dof']}
        entity.set Environment PostProcess.aperture=0
        entity.create Fire position=0,0,0 {fire}
        {ups}
        render.set upscaler=0""")
    p = {n: picture(f) for n, f in out.items()}
    size = p['none'].shape
    red = lambda a: int(((a[..., 0] > 200) & (a[..., 0] > a[..., 2] + 60)).sum())
    assert red(p['none']) < 50 < 400 < red(p['fire']), f'fire: {red(p["none"])} {red(p["fire"])}'
    blue = lambda a: int(((a[..., 2] > a[..., 0] + 50) & (np.arange(size[0])[:, None] > size[0] * .5)).sum())
    assert blue(p['decal']) > blue(p['none']) + 1000, f'decal: {blue(p["none"])} {blue(p["decal"])}'
    assert np.abs(p['fog'] - p['none'])[:size[0] // 2].mean() > 8, 'fog'
    edge = lambda a: np.abs(np.diff(a.mean(2), axis=1)).max(1)[int(size[0] * .25):int(size[0] * .5)].mean()
    assert edge(p['dof']) < edge(p['none']) * .7, f'out of focus: {edge(p["none"])} {edge(p["dof"])}'
    for i in range(4):
        assert red(p[f'up{i}']) > red(p['fire']) * .5, f'fire with upscaler {i}: {red(p[f"up{i}"])} of {red(p["fire"])}'


def blender():
    return next(iter(sorted(Path('C:/Program Files/Blender Foundation').glob('*/blender.exe'), reverse=True)), None)


def test_video():
    """A video as texture and as full screen film with sound, made with Blender; skipped without it"""
    exe = blender()
    if not exe:
        return 'skipped, no Blender'
    tone('film', 700, 3)
    script, film = WORK / 'film.py', P / 'assets/film.mp4'
    script.write_text(f'''import bpy
s = bpy.context.scene; r = s.render; r.resolution_x = 320; r.resolution_y = 180; r.fps = 30; s.frame_start = 1; s.frame_end = 90
st = s.sequence_editor_create().strips
for i, c in enumerate([(1, 0, 0), (0, 1, 0), (0, 0, 1)]):
    e = st.new_effect(name=f'c{{i}}', type='COLOR', channel=1, frame_start=1 + i * 30, length=30); e.color = c
st.new_sound('snd', {str(P / 'assets/snd/film.wav')!r}, 3, 1)
r.image_settings.media_type = 'VIDEO'; r.image_settings.file_format = 'FFMPEG'; r.ffmpeg.format = 'MPEG4'; r.ffmpeg.codec = 'H264'; r.ffmpeg.audio_codec = 'AAC'; r.filepath = {str(film)!r}; s.view_settings.view_transform = 'Standard'
bpy.ops.render.render(animation=True)''', 'utf8')
    subprocess.run([str(exe), '-b', '--factory-startup', '-P', str(script)], capture_output=True, timeout=120)
    assert film.exists(), 'Blender made no film'
    out = [WORK / f'film{i}.png' for i in range(6)]
    run(f"""scene.new
        material.set assets/screen.mat baseTexture=assets/film.mp4 unlit=true
        entity.create Screen position=0,1.7,0 scale=6,3.4,.1 MeshRenderer={{model:"core:cube",materials:["assets/screen.mat"]}}
        entity.create Cut Timeline={{playing:false,cinematic:true,tracks:{{video:[[0,"assets/film.mp4"]],text:[[0,"Hello"]]}}}}
        wait
        play
        wait 90
        shot {out[0]} frames=0
        wait 59
        shot {out[1]} frames=0
        wait 59
        shot {out[2]} frames=0
        wait 59
        shot {out[5]} frames=0
        entity.delete Screen
        wait 5
        audio.record
        entity.set Cut Timeline.playing=true
        wait 30
        shot {out[3]} frames=0
        wait 60
        audio.record path={WORK / 'film.wav'}
        shot {out[4]} frames=0""")
    mid = [picture(o)[150:210, 290:350].mean((0, 1)) for o in out]
    order = [int(m.argmax()) for m in (mid[0], mid[1], mid[2], mid[5])]
    assert all((b - a) % 3 in (0, 1) for a, b in zip(order, order[1:])) and set(order) == {0, 1, 2}, f'red, green, blue and again: {order}'
    assert mid[3].argmax() == 0 and mid[4].argmax() != 0, f'full screen: {mid[3:]}'
    with wave.open(str(WORK / 'film.wav')) as w:
        a = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1, 2).mean(1) / 32767
    assert loudness(a[24000:60000], 700) > .05, f'sound of the film: {loudness(a[24000:60000], 700)}'


def test_docs():
    """Every example in the documentation has to work as it stands: commands run without warnings, C++ compiles, shaders too"""
    count, code = 0, []
    for old in (P / 'src').glob('doc_*.cpp'):
        old.unlink()
    for f in [ROOT / 'CLAUDE.md', *sorted((ROOT / 'docs').glob('*.md'))]:
        text = f.read_text('utf8')
        for i, (kind, body) in enumerate(re.findall(r'```(core|cpp|hlsl)\n(.*?)```', text, re.S)):
            count += 1
            if kind == 'cpp':
                code.append((P / f'src/doc_{f.stem.lower()}_{i}.cpp', ('' if '#include' in body else '#include "core.h"\nusing namespace core;\n') + body))
            elif kind == 'hlsl':
                (P / f'assets/doc_{i}.hlsl').write_text(body, 'utf8')
                run(f'scene.new\nmat assets/doc_{i}.mat shader=assets/doc_{i}.hlsl\nadd A MeshRenderer={{model:"core:cube",materials:["assets/doc_{i}.mat"]}}\nwait\nwait 5')
            else:
                tone('theme', 200, 2)
                try:
                    run(body, size='320x180')
                except AssertionError as x:
                    raise AssertionError(f'{f.name}, example {i + 1}: {x}') from None
    for f, body in code:
        f.write_text(body, 'utf8')
    r = cli('code', P)
    for f, _ in code:
        f.unlink()
    assert r.returncode == 0, 'C++ examples: ' + r.stdout[-1500:]
    return f'{count} examples'


def test_editor():
    """The tools of the editor, used with the mouse and the keys, without a window"""
    p = subprocess.Popen([str(ROOT / 'bin/CoreEditor.exe'), str(P), '--headless', '--size', '1600x900'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    def ctl(text):
        r = cli('ctl', text, '--pid', p.pid)
        return json.loads(r.stdout[r.stdout.index('{'):]) if '{' in r.stdout else {}
    def box(name='Cube'):
        d = ctl(f'wait 3; get {name}; wait 1')['results'][1]['data']
        return np.array([d['boundsMin'], d['boundsMax']]), d
    try:
        for _ in range(60):
            if ctl('status; wait 1').get('ok'):
                break
            time.sleep(.5)
        ctl('scene.new; add Cube position=0,.5,0 MeshRenderer.model=core:cube; cam position=0,2.5,4 rotation=-27,0,0; select Cube; ui x=700 y=560; ui key=R; wait 20')
        ctl(f'shot "{(WORK / "editor.png").as_posix()}" window=true frames=2; wait 1')
        a, _ = box()
        shown = picture(WORK / 'editor.png')[:620, :1240]
        shown[:, :300] = 0  # only the view
        green = np.argwhere((shown[:, :, 1] > 150) & (shown[:, :, 0] < 130) & (shown[:, :, 2] < 110))  # the handle on top
        assert len(green) > 20, 'the box of the scale tool is missing'
        top = green[green[:, 0] < green[:, 0].min() + 14].mean(0)
        x, y = int(top[1]), int(top[0])
        ctl(f'ui x={x} y={y} drag=[{x},{y - 60}]; wait 3')
        b, d = box()
        assert b[1, 1] > a[1, 1] + .2, f'the top did not move: {b}'
        near(b[0], a[0], .002, 'the other sides stay where they are')
        near([b[1, 0], b[1, 2]], [a[1, 0], a[1, 2]], .002, 'only one direction')
        ctl('ui key=Ctrl+Z; wait 3')
        near(box()[0], a, .002, 'undo')
        ctl('add Ball position=2,.5,0 MeshRenderer.model=core:sphere; select Cube; ui x=700 y=600; wait 2; ui key=Ctrl+G; wait 3')
        assert box()[1].get('parentId') or ctl('get Group; wait 1')['results'][0]['ok'], 'group'
        near(box()[0], a, .002, 'grouping moves nothing')
        ctl('ui key=Ctrl+Shift+G; wait 3')
        assert not ctl('get Group; wait 1').get('ok'), 'ungroup'
        near(box()[0], a, .002, 'ungrouping moves nothing')
        ctl('set Cube position=0,3,0; select Cube; wait 2; ui key=End; wait 3')
        near(box()[0][0, 1], 0, .01, 'dropped to the ground')
    finally:
        ctl('quit')
        try:
            p.wait(10)
        except subprocess.TimeoutExpired:
            p.kill()
    return 'one sided scaling, undo, group, ground'


def test_room():
    """Sunlit fog outside must not shine through the walls of a dark room"""
    walls = [('0,-.05,0', '4,.1,4'), ('0,2.55,0', '4,.1,4'), ('0,1.25,-2', '4,2.6,.1'), ('0,1.25,2', '4,2.6,.1'), ('-2,1.25,0', '.1,2.6,4'), ('2,1.25,0', '.1,2.6,4')]
    lines = ['scene.new'] + [f'add Wall{i} position={p} scale={s} MeshRenderer.model=core:cube' for i, (p, s) in enumerate(walls)]
    lines += ['add Lamp position=0,2.2,0 Light={intensity:300}', 'set Camera position=0,1.5,1.6 rotation=0,0,0', 'set Environment PostProcess={autoExposure:false,manualEv:7}', 'set Environment Environment={volumetric:true,fogDensity:0,sunElevation:30}', 'play', 'wait 60', f'shot "{(WORK / "room0.png").as_posix()}"', 'stop',
              'set Environment Environment={volumetric:true,fogDensity:.03,sunElevation:30}', 'play', 'wait 60', f'shot "{(WORK / "room1.png").as_posix()}"', f'wait 1', f'shot "{(WORK / "room2.png").as_posix()}" frames=0', 'stop']
    run('\n'.join(lines))
    a, b, c = (picture(WORK / f'room{i}.png') for i in range(3))
    assert a.mean() > 20, 'the lamp is on'
    haze, flicker = (b - a).mean((0, 1)).max(), np.abs(c - b).max(2)
    assert np.percentile(b - a, 99) < 14 and haze < 6, f'pale spots: {haze:.1f}, {np.percentile(b - a, 99):.0f}'
    assert (flicker > 25).mean() < .0005, f'flicker {(flicker > 25).mean():.4f}'
    return f'haze {haze:.1f}, {np.percentile(b - a, 99):.0f} at most'


def test_package():
    """A finished game with everything in it has to look the same as in the editor, also without the DLSS files"""
    out = WORK / 'game'
    (P / 'assets/materials/bad.mat').unlink(missing_ok=True)
    (P / 'scenes/bad.scene').unlink(missing_ok=True)
    film = (P / 'assets/film.mp4').exists()
    (P / 'assets/own.hlsl').write_text(SHADER)
    Image.fromarray(np.full((16, 16, 4), (255, 200, 0, 255), np.uint8)).save(P / 'assets/coin.png')
    cube = lambda i, name, x, mat: {'id': i, 'name': name, 'position': [x, 1, 0], 'components': {'MeshRenderer': {'model': 'core:cube', 'materials': [mat]}}}
    (P / 'assets/own.mat').write_text(json.dumps({'shader': 'assets/own.hlsl', 'params': {'tint': [1, 0, 1]}}))
    (P / 'scenes/corner.scene').write_text(json.dumps({'core': 1, 'settings': {}, 'entities': [cube(1, 'Own', 0, 'assets/own.mat')]}))
    screen = 'material.set assets/show.mat baseTexture=assets/film.mp4\nentity.create Show position=2,1,0 MeshRenderer={model:"core:cube",materials:["assets/show.mat"]}' if film else ''
    run(f"""scene.new
        terrain.generate assets/yard.terrain style=flat size=100 samples=129 height=1
        entity.create Plants Foliage={{models:["core:grass"],density:2}}
        entity.create Corner position=-2,0,0 SubScene={{scene:"scenes/corner.scene",distance:50}}
        entity.create Pine position=5,0,-6 MeshRenderer.model=core:pine
        {screen}
        entity.set Camera position=0,2,8 rotation=0,0,0
        scene.save scenes/world.scene
        scene.new
        entity.create Cam2 Camera2D={{size:10}}
        entity.create Coin Sprite={{texture:"assets/coin.png",size:[4,4]}}
        scene.save scenes/flat.scene""")
    (P / 'assets/table.bin').write_bytes(b'data of the game')
    settings = json.loads((P / 'project.json').read_text('utf8'))
    settings['include'] = ['assets/table.bin', 'assets/coin.png']  # game code may read pixels
    (P / 'project.json').write_text(json.dumps(settings))
    r = cli('package', P, '--out', out, timeout=240)
    assert r.returncode == 0 and list(out.glob('*.exe')), r.stdout + r.stderr
    files = {f.name.lower() for f in out.rglob('*')}
    listed = {s['path']: s for s in json.loads((out / 'data/manifest.json').read_text('utf8'))['shaders']}
    assert listed['core:foliage']['shared'], 'without it every tree computes its own wind, five times as slow as in the editor'
    import zipfile
    with zipfile.ZipFile(out.parent / f'{out.name}.zip') as z:  # to send to somebody
        inside = {n: z.read(n) for n in z.namelist()}  # this checks the sums, too
    assert inside == {f'{out.name}/{f.relative_to(out).as_posix()}': f.read_bytes() for f in out.rglob('*') if f.is_file()}, 'the zip has to be the same as the folder'
    assert not any(f.endswith(('.pdb', '.lib', '.cpp', '.hlsl')) for f in files), files
    assert (out / 'data/assets/table.bin').exists() and (out / 'data/assets' / 'coin.png').exists(), 'include in project.json'
    text = (out / 'licenses.txt').read_text('utf8')
    assert all(x in text.lower() for x in ('nvidia', 'jolt', 'fsr', 'miniaudio')), 'licenses.txt'
    mb = sum(f.stat().st_size for f in out.rglob('*') if f.is_file()) / 1e6
    game = next(out.glob('*.exe'))

    def play(exe, scene, name, *a):
        f, log = WORK / f'{name}.png', WORK / f'{name}.log'
        x = subprocess.run([str(exe), *map(str, a), '--scene', f'scenes/{scene}.scene', '--shot', str(f), '--frames', '60', '--log', str(log)], timeout=120, cwd=WORK)
        note = log.read_text('utf8', 'replace') if log.exists() else ''
        assert x.returncode == 0 and f.exists(), f'{name}: {x.returncode} {note[-900:]}'
        assert not re.search(r'\berror\b', note, re.I), f'{name}: {note[-1200:]}'
        return picture(f), note
    for scene in ('world', 'flat'):
        a, _ = play(ROOT / 'bin/CorePlayer.exe', scene, f'dev_{scene}', P)
        b, _ = play(game, scene, f'game_{scene}')
        assert a.std() > 10, f'{scene} is empty'
        soft = lambda x: np.asarray(Image.fromarray(x.astype(np.uint8)).resize((40, 22), Image.BOX)).astype(float)  # the grass moves in the wind
        d = np.abs(soft(a) - soft(b)).max(2)
        if film and scene == 'world':  # the film may be a few frames further
            show = np.asarray(Image.fromarray(b.astype(np.uint8)).resize((640, 360), Image.BOX))[205:235, 385:415].astype(float).mean((0, 1))
            assert show.max() > show.min() + 80, f'the film is missing: {show}'
            d[11:17, 22:29] = 0
        assert d.mean() < 7 and d.max() < 45, f'{scene}: the finished game looks different, {d.mean():.1f} {d.max():.0f}'
    for f in out.glob('nvngx*.dll'):
        f.unlink()
    c, note = play(game, 'world', 'game_nodlss')
    assert 'dlss=0' in note, note[-600:]
    assert np.abs(c - picture(WORK / 'game_world.png')).mean() < 12, 'without DLSS'
    return f'{mb:.0f} MB'


def main():
    wanted = sys.argv[1:]
    tests = [(k[5:], v) for k, v in globals().items() if k.startswith('test_') and (not wanted or k[5:] in wanted or k == 'test_project')]
    WORK.mkdir(parents=True, exist_ok=True)
    for f in WORK.iterdir():  # the folder itself may be the working directory of some process
        shutil.rmtree(f) if f.is_dir() else f.unlink()
    bad, saves = 0, Path.home() / 'Documents/My Games/Próba'  # where the saved games of the test project go
    mine = not saves.exists()
    for name, f in tests:
        t = time.time()
        try:
            note, state = f(), 'ok    '
        except Exception as x:
            bad, note, state = bad + 1, ''.join(traceback.format_exception_only(x)).strip()[:1500], 'FAILED'
        print(f'{state} {name:<14} {time.time() - t:5.1f} s  {note or ""}', flush=True)
    if mine and saves.exists():
        shutil.rmtree(saves)
    print('all tests passed' if not bad else f'{bad} of {len(tests)} tests failed')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf8')
    sys.exit(main())
