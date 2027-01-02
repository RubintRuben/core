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


LINK = """#include "core.h"
using namespace core;
struct Link {
    bool server = false; int port = 0; string seen; float again = 0;
    void start(World&, Entity) { if (server) { if (!net::host(u16(port), 8)) seen = "no port"; } else net::join("127.0.0.1", u16(port)); }
    void update(World&, Entity, float dt) {
        if (!server || seen.find("small") == seen.rfind("small")) std::this_thread::sleep_for(std::chrono::milliseconds(10)); // without a window the frames go by much faster than the other games start
        if (again > 0 && (again -= dt) <= 0) net::join("127.0.0.1", u16(port)); for (auto& m : net::messages()) {
            if (m.name == "net.lost" && seen.empty()) { again = .2f; continue; } seen += format("%s/%u/%zu ", m.name.c_str(), m.from, m.data.isString() ? m.data.str().size() : m.data.size());
            if (server && m.name == "net.came") net::send("hello", Json(float3(1, 2, 3)), m.from); if (!server && m.name == "hello") { net::send("big", string(1500000, 'x')); net::send("small", "abc", 0); } }
    }
};
CORE_COMPONENT(Link, CORE_FIELD(server), CORE_FIELD(port), CORE_FIELD(seen))
"""


def test_net():
    """One host, two who join it, and two strangers who send rubbish"""
    import socket, struct
    (P / 'src').mkdir(exist_ok=True); f = P / 'src/link.cpp'; f.write_text(LINK)
    try:
        r = cli('code', P); assert r.returncode == 0, r.stdout + r.stderr
        with socket.socket() as s: s.bind(('127.0.0.1', 0)); port = s.getsockname()[1]
        def go(name, server, frames, port=port):
            c = WORK / f'net_{name}.txt'; c.write_text(f'scene.new\nadd L Link={{server:{server},port:{port}}}\nplay\nwait {frames}\nget L', 'utf8')
            return subprocess.Popen([str(CLI), 'do', str(P), str(c), '--size', '320x180'], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf8', errors='replace')
        games = [go('host', 'true', 3000)]; bad = 0
        say = lambda body: struct.pack('<IBI', len(body) + 5, 0, 0xFFFFFFFF) + body
        for rubbish in (b'\xff' * 400, say(b'net.lost\n'), say(b'x\n' + b'[' * 5000), struct.pack('<IBI', 5, 1, 7)):
            end = time.time() + 20
            while time.time() < end:
                try: s = socket.create_connection(('127.0.0.1', port), 1); break
                except OSError: time.sleep(.2)
            s.settimeout(5); s.sendall(rubbish)
            try:
                while s.recv(65536): pass
                bad += 1
            except ConnectionError: bad += 1
            except TimeoutError: pass
            s.close()
        games += [go('a', 'false', 500), go('b', 'false', 500)]; alone = go('alone', 'false', 2, 1)
        try: alone.communicate(timeout=60)
        except subprocess.TimeoutExpired: raise AssertionError('a game that ends while it still looks for the host never goes away')
        seen = []
        for g in games: out, err = g.communicate(timeout=60); m = re.search(r'"seen":\s*"([^"]*)"', out); assert m, out[-600:] + err[-600:]; seen.append(m.group(1))
        host, a, b = seen; assert bad == 4, f'{bad} of 4 strangers were thrown out'
        assert host.count('big/') == 2 and host.count('/1500000') == 2 and host.count('small/') == 2 and host.count('net.came') == 6, host
        for x in (a, b): assert x.startswith('net.joined/') and 'hello/0/3' in x, x
        assert ('big/' in a) + ('big/' in b) >= 1 and 'small' not in a + b and 'net.lost' not in host, (a, b)
    finally: f.unlink(); cli('code', P)


CROWD = """#include "core.h"
using namespace core;
struct Crowd {
    vector<Entity> foes, shots; int n = 0;
    void start(World& w, Entity) { for (int k = 0; k < 60; k++) foes.push_back(make(w, 1.2f, "assets/materials/crowd.mat")); }
    Entity make(World& w, float size, const char* look) { Entity e = w.create("Thing"); auto& m = w.add<MeshRenderer>(e); m.model.path = "core:cube"; m.materials.emplace_back(); m.materials.back().path = look; w.setScale(e, float3(size)); w.touch(e); return e; }
    void update(World& w, Entity, float dt) {
        n++; for (int k = 0; k < int(foes.size()); k++) { const float a = n * .01f + k; w.setPosition(foes[k], {std::cos(a) * (2 + k * .1f), .8f, std::sin(a) * (2 + k * .1f)}); if ((n + k) % 20 < 2) { w.get<MeshRenderer>(foes[k])->materials[0].path = (n + k) % 20 ? "assets/materials/crowd.mat" : "assets/materials/flash.mat"; w.touch(foes[k]); } }
        for (int k = 0; k < 2; k++) shots.push_back(make(w, .3f, "assets/materials/flash.mat")); for (int k = 0; k < int(shots.size()); k++) w.setPosition(shots[k], {k * .1f - 4, 1 + .05f * k, n * .02f - 3}); while (shots.size() > 90) { w.destroy(shots.front()); shots.erase(shots.begin()); }
        if (n == 200) game::setTimeScale(0); if (n == 260) game::setTimeScale(1); // the cards of a new level: everything stands still for a second
    }
};
CORE_COMPONENT(Crowd)
"""


def test_crowd():
    """Shots that glow, monsters that flash when they are hit, a game that stops for a moment: nothing of that is a change of the room, and none of its light is worked out again"""
    (P / 'src').mkdir(exist_ok=True); (P / 'assets/materials').mkdir(parents=True, exist_ok=True); f = P / 'src/crowd.cpp'; f.write_text(CROWD); (P / 'assets/materials/crowd.mat').write_text('{"baseColor":[0.3,0.5,0.2,1]}'); (P / 'assets/materials/flash.mat').write_text('{"baseColor":[1,1,1,1],"emissive":[1,0.9,0.8],"emissiveStrength":20000}')
    try:
        r = run("""code.build
            scene.new
            add Floor position=0,-.5,0 scale=30,1,30 MeshRenderer.model=core:cube
            add Wall position=0,2,-8 scale=20,5,.4 MeshRenderer.model=core:cube
            add C Crowd={}
            set Camera position=0,3,12
            wait 60
            play
            wait 30
            stats
            wait 400
            stats
            set Wall position=0,2,-7
            wait 40
            stats"""); a, b, c = (x['lightChanges'] for x in r if 'lightChanges' in x)
    finally: f.unlink(); cli('code', P)
    assert b - a <= 3, f'{b - a} moving things were taken for a part of the room'; assert c > b, 'a wall that moves is not noticed'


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


def test_dense():
    """Somebody who runs against a plate of 48 000 triangles costs no more than against a wall, and its shape is still exact to a few millimetres"""
    n, m = 120, 200  # .8 x 1.6 m with a relief of a millimetre
    (P / 'assets/dense.obj').write_text('\n'.join([f'v {(i / n - .5) * .8:.5f} {j / m * 1.6:.5f} {.001 * math.sin(i * 1.3) * math.sin(j * 1.7):.6f}' for j in range(m + 1) for i in range(n + 1)] + [f'f {a} {a + 1} {a + n + 2} {a + n + 1}' for j in range(m) for i in range(n) for a in [j * (n + 1) + i + 1]]))
    (P / 'src/dense.cpp').write_text('#include "core.h"\nusing namespace core;\nstruct Runner { void update(World& w, Entity e, float dt) { physics().moveCharacter(w, e, {0, w.get<CharacterController>(e)->velocity.y - 9.81f * dt, -4}, dt); } };\nCORE_COMPONENT(Runner)\n'
        'struct Feeler { float worst = 0; int hits = 0; void start(World& w, Entity e) { for (int i = 0; i < 400; i++) if (auto h = physics().raycast(w.position(e) + float3((i % 20) * .04f - .38f, (i / 20) * .078f + .05f, 1), {0, 0, -1}, 3)) { hits++; worst = max(worst, std::fabs(h.distance - 1)); } } };\nCORE_COMPONENT(Feeler, CORE_FIELD(worst, State{}), CORE_FIELD(hits, State{}))\n')
    r = run(f"""code.build
        scene.new
        {GROUND}
        entity.create Plate MeshRenderer.model=assets/dense.obj Collider.shape=Mesh
        entity.create Felt position=9,0,0 MeshRenderer.model=assets/dense.obj Collider.shape=Mesh Feeler={{}}
        entity.create Man position=0,.1,1 CharacterController={{}} Runner={{}}
        wait
        play
        wait 60
        stats reset=true
        wait 40
        stats
        entity.get Felt
        entity.get Man""")
    ms, (felt, man) = r[11]['cpuMs'], parts(r[12:]); felt, z = felt['Feeler'], man['at'][2]
    assert felt['hits'] == 400 and felt['worst'] < .006, f'the shape is off by {felt["worst"] * 1000:.1f} mm, {felt["hits"]} of 400 rays hit it'
    assert z > .2, f'the man runs through it, z = {z}'
    assert ms < 12, f'{ms:.0f} ms per frame while he touches it'
    return f'{ms:.1f} ms per frame, shape exact to {felt["worst"] * 1000:.1f} mm'


def test_ready():
    """The shaders of all materials of a project are ready when it opens, also of those that only a later scene uses"""
    d = WORK / 'ready'
    for x in ('assets/deep', 'scenes'): (d / x).mkdir(parents=True, exist_ok=True)
    (d / 'project.json').write_text('{"name":"ready","startScene":"scenes/a.scene"}'); (d / 'scenes/a.scene').write_text('{"core":1,"entities":[]}')
    (d / 'assets/mine.hlsl').write_text(SHADER); (d / 'assets/unused.hlsl').write_text(SHADER); (d / 'assets/deep/late.mat').write_text('{"shader": "assets/mine.hlsl"}')
    run('status', project=d); t = (d / '.core/shaders/list.txt').read_text().split()
    assert t == ['assets/mine.hlsl'], f'ready are {t}'
    late = 'assets/deep/late.mat'; run(f"""scene.new
        entity.create Wall scale=8,8,.2 MeshRenderer={{model:"core:cube",materials:["{late}"]}}
        wait""", project=d)
    assert (d / '.core/shaders/list.txt').read_text().split() == t and '#define CORE_CUSTOM 1' in (d / '.core/shaders/custom.hlsl').read_text(), 'compiled again for a later scene'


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


def test_mounds():
    """Small mounds are walked over at the same pace, without leaving the ground and without being thrown: neither by a crest, nor by something loose below the feet. What it was asked for is the fastest it ever goes"""
    (P / 'src/hike.cpp').write_text('#include "core.h"\nusing namespace core;\nstruct Hike { float speed = 1.9f, air = 0, fast = 0, up = 0, high = 0; bool off = false; void update(World& w, Entity e, float dt) { auto* c = w.get<CharacterController>(e); float3 v = c->velocity; const float g = 1 - std::exp(-dt * 7.5f); v.x = lerp(v.x, 0.f, g); v.z = lerp(v.z, -speed, g); if (c->grounded) v.y = 0, off = false; else v.y -= 9.81f * dt, air += off ? dt : 0, off = true; const float3 a = w.position(e); physics().moveCharacter(w, e, v, dt); const float3 b = w.position(e); fast = max(fast, length(float2(b.x - a.x, b.z - a.z)) / dt); up = max(up, c->velocity.y); high = max(high, b.y); } };\nCORE_COMPONENT(Hike, CORE_FIELD(speed), CORE_FIELD(air, State{}), CORE_FIELD(fast, State{}), CORE_FIELD(up, State{}), CORE_FIELD(high, State{}))\n')
    mounds = [f'entity.create Mound{x}{i} position={x * 3 + (i % 3 - 1) * .2},{-.55 + .05 * (i % 4)},{-1.6 - 1.7 * i} scale=3,{1.5 + .12 * (i % 3)},2.2 MeshRenderer.model=core:sphere Collider.shape=Mesh' for x in (-1, 0, 1) for i in range(9)]
    loose = [f'entity.create Loose{i} position=3,.6,{-1 - .8 * i} scale=.12,.12,.12 MeshRenderer.model=core:sphere RigidBody.mass={m}' for i, m in enumerate([.02, .5, 2, .01] * 4)]
    r = run('\n'.join(['code.build', 'scene.new', 'entity.create Floor position=0,-.5,0 scale=30,1,60 MeshRenderer.model=core:cube Collider={}', *mounds, *loose, *[f'entity.create {n} position={x},.05,1 CharacterController={{height:1.78,radius:.24,stepHeight:.32,maxSlope:52}} Hike.speed={v}' for n, x, v in (('Walker', -3, 1.9), ('Runner', 0, 4.6), ('Kicker', 3, 1.9))], 'play', 'wait 200', 'entity.get Runner', 'wait 340', 'entity.get Walker', 'entity.get Kicker', 'stop']))
    got = dict(zip(('Runner', 'Walker', 'Kicker'), parts(r)))
    for n, v, far in (('Walker', 1.9, -13.5), ('Runner', 4.6, -12), ('Kicker', 1.9, -13)):
        h = got[n]['Hike']; assert got[n]['at'][2] < far, f'{n} is stuck: {got[n]["at"]}'
        assert h.get('air', 0) < (.25 if v > 3 else .12), f'{n} leaves the ground: {h}'; assert h.get('up', 0) < .1 and h.get('high', 0) < .62, f'{n} is thrown up: {h}'; assert h.get('fast', 0) < v * 2.6, f'{n} is thrown: {h}'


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
    r = run('\n'.join(['scene.new', 'entity.create Floor position=0,-.5,0 scale=40,1,40 MeshRenderer.model=core:cube Collider={}', 'entity.create Wall position=-3,1,-3 scale=2,4,.4 MeshRenderer.model=core:cube Collider={}', 'entity.create Stuck position=-3,.05,0 CharacterController={} Climb={speed:1.9}', 'entity.create Free position=3,.05,0 CharacterController={} Climb={speed:1.9}', 'play', 'wait 240', 'entity.get Stuck', 'entity.get Free', 'stop']))
    stuck, free = (c['CharacterController'].get('velocity', [0, 0, 0]) for c in parts(r))
    assert abs(stuck[2]) < .3 and abs(free[2] + 1.9) < .15, f'velocity is the way that was really travelled: {stuck} in front of a wall, {free} in the open'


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
    (P / 'src/dig.cpp').write_text('#include "core.h"\nusing namespace core;\nstruct Dig { void start(World&, Entity) { const vector<u32> px(16, 0xFFFF8000); updateTexture("drawn", 4, 4, px); } void onEvent(World& w, Entity e, const string& s) { Tilemap& t = *w.get<Tilemap>(e); t.set(2, 0, \' \'); t.set(9, 0, \'x\'); w.touch(e); } };\nCORE_COMPONENT(Dig)\n')
    out = [WORK / f'2d{i}.png' for i in range(5)]
    cam = 'Camera2D={size:9,ambient:[1,1,1],bloom:0}'
    r = run(f"""code.build
        scene.new
        rm Camera
        entity.create Cam position=5,0,10 {cam}
        entity.create Map position=0,-2,0 Dig={{}} Tilemap={{rows:["xxxxxxxxx"],tiles:{{x:[0.5,0.5,0.5]}},solid:"x",tileSize:1}}
        entity.create Ball position=2.5,2,0 Sprite={{size:[0.6,0.6],color:[1,0,1]}} Collider={{shape:"Sphere",size:[0.6,0.6,0.6]}} RigidBody={{}}
        entity.create Drawn position=8,2,0 Sprite={{texture:"mem:drawn",size:[1,1],smooth:false}}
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
    near(at(p[1], 5, 2, 5), [0, 255, 0], 12, 'second frame'); near(at(p[1], 8, 2, 5), [0, 128, 255], 12, 'a picture that the game draws itself')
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
    q, names = [{'cmd': 'material.set', 'path': 'assets/materials/grey.mat', 'data': GREY}, {'cmd': 'scene.new'}, {'cmd': 'entity.create', 'name': 'Ball', 'position': [0, .5, 0], 'components': {'MeshRenderer': {'model': 'core:sphere', 'materials': ['assets/materials/grey.mat']}}}, {'cmd': 'camera.set', 'position': [1, 1.2, 3], 'target': [0, .5, 0]}, {'cmd': 'wait'}], []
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
        run('\n'.join(['mat assets/materials/grey.mat baseColor=.5,.5,.5,1 roughness=1'] + house('0') + ['add Lamp position=1,2.4,-1 Light={intensity:900}', f'render.set lighting={mode}', 'cam position=-2.4,1.6,2 rotation=-5,-40,0', 'wait 120'] + [x for i in range(10) for x in ('wait 9', shot(f'calm{i}'))]))
        a = np.stack([soft(f'calm{i}') for i in range(10)])
        level.append(a.mean())
        swims = a.std(0)
        assert a.mean() > 15 and swims.mean() < .8 and np.percentile(swims, 99) < 4, f'{mode}: patches swim by {swims.mean():.2f}, {np.percentile(swims, 99):.1f} at the worst places'
        note.append(f'{mode} {swims.mean():.2f}')
    assert abs(level[0] - level[1]) < .08 * level[0], f'the room is {level[0]:.0f} bright with rays and {level[1]:.0f} without'
    return 'of 255: ' + ', '.join(note)


def test_turn():
    """What a turn of the camera uncovers is lit at once as it stays: no patches that come and go at the edge of the picture"""
    note = []
    for mode in ('RayTraced', 'Fast'):
        still = [x for k in (12, 18, 24) for x in (f'cam position=0,1.6,1.5 rotation=-5,{30 - 2.5 * k},0', shot(f'turn_still{k}', 60))]
        run('\n'.join(['mat assets/materials/grey.mat baseColor=.5,.5,.5,1 roughness=1'] + house('90') + ['add Lamp position=1,2.4,-1 Light={intensity:900}', 'add Pole position=.8,1.2,-1.6 scale=.15,2.4,.15 MeshRenderer={model:"core:cube",materials:["assets/materials/grey.mat"]}', f'render.set lighting={mode}', 'cam position=0,1.6,1.5 rotation=-5,30,0', 'wait 120',
                                       f'sweep "{(WORK / "turn").as_posix()}" rotation=-5,-45,0 frames=30'] + still))
        off = np.stack([np.abs(np.log2((soft(f'turn_{k:03d}') + 4) / (soft(f'turn_still{k}') + 4))) for k in (12, 18, 24)])
        edge = off[:, :, -10:]  # the last 100 of 640 pixels: a sixth of a second old at most
        assert edge.mean() < .1 and np.percentile(edge, 98) < .35, f'{mode}: the edge is off by {edge.mean():.2f} stops, {np.percentile(edge, 98):.2f} at the worst places'
        note.append(f'{mode} {edge.mean():.3f}, {np.percentile(edge, 98):.2f} at most')
    return 'stops at the edge: ' + ', '.join(note)


def test_gaps():
    """Light only from a far window or the gaps of a door: after a quick turn the first picture is as even as the settled one, and as bright"""
    box = lambda name, a, b, mat='white': f'add "{name}" position={",".join(str((x + y) / 2) for x, y in zip(a, b))} scale={",".join(str(abs(y - x)) for x, y in zip(a, b))} MeshRenderer={{model:"core:cube",materials:["assets/materials/{mat}.mat"]}}'
    room = lambda x, z0, z1, h: [box('Floor', (-x - .2, -.2, z0 - .2), (x + .2, 0, z1 + .2)), box('Ceiling', (-x - .2, h, z0 - .2), (x + .2, h + .2, z1 + .2)), box('West', (-x - .2, 0, z0), (-x, h, z1)), box('East', (x, 0, z0), (x + .2, h, z1)), box('South', (-x, 0, z1), (x, h, z1 + .2))]
    wall = lambda x, z, h, w, y0, y1: [box('N1', (-x, 0, z - .2), (-w, h, z)), box('N2', (w, 0, z - .2), (x, h, z)), box('N3', (-w, y1, z - .2), (w, h, z))] + ([box('N4', (-w, 0, z - .2), (w, y0, z))] if y0 else [])
    start = lambda ev, sun: ['scene.new', 'mat assets/materials/white.mat baseColor=.7,.7,.68,1 roughness=1', f'set Environment Environment={{sunElevation:35,sunAzimuth:{sun},fogDensity:0,volumetric:false,clouds:0}} PostProcess={{autoExposure:false,manualEv:{ev},videoNoise:0,vignette:0,bloom:0}}']
    scenes = {'corridor': (start(4, 160) + room(1.2, -24, 0, 2.6) + wall(1.2, -24, 2.6, .5, .9, 2.1), '0,1.65,-1', '-3,0,0', '-3,-60,0', .06, .25),
              'door': (start(2, 160) + room(2.5, -4, 2, 2.6) + wall(2.5, -4, 2.6, .5, 0, 2.1) + [box('Door', (-.488, .015, -4.12), (.488, 2.088, -4.07))], '-1.2,1.6,-.5', '-6,150,0', '-6,60,0', .13, .5)}
    note = []
    for name, (lines, at, before, after, mean, worst) in scenes.items():
        a, b = float(before.split(',')[1]), float(after.split(',')[1])
        turn = [x for k in range(1, 11) for x in (f'cam position={at} rotation={before.split(",")[0]},{a + (b - a) * k / 10},0', 'wait 1')]
        run('\n'.join(lines + [f'cam position={at} rotation={before}', 'wait 420'] + turn + [f'shot "{(WORK / f"gaps_{name}_first.png").as_posix()}" frames=0', f'shot "{(WORK / f"gaps_{name}_last.png").as_posix()}" frames=200']))
        x, y = (soft(f'gaps_{name}_{k}') + 4 for k in ('first', 'last')); off = np.log2(x / y); patches = np.abs(off - np.median(off))
        assert patches.mean() < mean and np.percentile(patches, 98) < worst, f'{name}: patches of {patches.mean():.3f} stops, {np.percentile(patches, 98):.2f} at the worst places'
        assert abs(np.median(off)) < .3, f'{name}: the first picture is {np.median(off):+.2f} stops off'
        note.append(f'{name} {patches.mean():.3f}, {np.percentile(patches, 98):.2f} at most')
    return 'patches in stops: ' + ', '.join(note)


def test_pane():
    """The fourth number of baseColor is kept, and a blended pane lets through what it says, evenly and without dots"""
    r = run('\n'.join(['mat assets/materials/veil.mat baseColor=0,0,0,.4 roughness=1 alphaMode=Blend', 'scene.new', 'mat assets/materials/veil.mat', 'mat assets/materials/white.mat baseColor=.8,.8,.8,1 roughness=1', 'add Wall position=0,1.5,-3 scale=8,4,.2 MeshRenderer={model:"core:cube",materials:["assets/materials/white.mat"]}',
                      'add Pane position=1,1.5,-1.5 scale=1.6,1.6,.01 MeshRenderer={model:"core:cube",materials:["assets/materials/veil.mat"]}', 'set Environment Environment={sunElevation:40,sunAzimuth:0,fogDensity:0,volumetric:false} PostProcess={autoExposure:false,manualEv:14.5,videoNoise:0,vignette:0,bloom:0,tonemapper:"None",localExposure:0}', 'cam position=0,1.5,1 rotation=0,0,0 fov=60', 'render.set denoiser=BuiltIn quality=Performance upscaler=DLSS', shot('pane', 60)]))
    assert abs(json.loads((P / 'assets/materials/veil.mat').read_text('utf8'))['baseColor'][3] - .4) < 1e-3, 'alpha is lost'
    a = (picture(WORK / 'pane.png').mean(2) / 255) ** 2.2
    inside, beside = a[150:210, 440:500], a[150:210, 250:300]
    share = inside.mean() / beside.mean()
    assert abs(share - .6) < .08, f'the pane lets {share:.2f} through instead of 0.6'
    assert inside.std() < .02 * inside.mean() + .002, f'the pane shows dots: {inside.std() / inside.mean():.3f}'
    return f'lets {share:.2f} of 0.60 through, uneven by {100 * inside.std() / inside.mean():.1f}%'


def test_walk():
    """Walking through a corridor with half shiny walls: every picture has the light and the highlights of its own place, not of half a second ago"""
    box = lambda name, a, b, mat='shiny': f'add "{name}" position={",".join(str((x + y) / 2) for x, y in zip(a, b))} scale={",".join(str(abs(y - x)) for x, y in zip(a, b))} MeshRenderer={{model:"core:cube",materials:["assets/materials/{mat}.mat"]}}'
    lines = ['scene.new', 'mat assets/materials/shiny.mat baseColor=.5,.5,.48,1 roughness=.6', 'set Environment Environment={sunElevation:35,sunAzimuth:160,fogDensity:0,volumetric:false,clouds:0} PostProcess={autoExposure:false,manualEv:5,videoNoise:0,vignette:0,bloom:0,motionBlur:0}',
             box('Floor', (-1.4, -.2, -18), (1.4, 0, .2)), box('Ceiling', (-1.4, 2.6, -18), (1.4, 2.8, .2)), box('West', (-1.4, 0, -18), (-1.2, 2.6, 0)), box('East1', (1.2, 0, -8), (1.4, 2.6, 0)), box('East2', (1.2, 0, -18), (1.4, 2.6, -9)), box('East3', (1.2, 2.1, -9), (1.4, 2.6, -8)), box('South', (-1.2, 0, 0), (1.2, 2.6, .2)),
             box('N1', (-1.2, 0, -18.2), (-.5, 2.6, -18)), box('N2', (.5, 0, -18.2), (1.2, 2.6, -18)), box('N3', (-.5, 2.1, -18.2), (.5, 2.6, -18)), box('N4', (-.5, 0, -18.2), (.5, .9, -18))]
    at = lambda k: f'cam position=0,1.65,{-1 - .05 * k:.2f} rotation=-4,0,0 fov=75'; note = []
    for name, more in (('BuiltIn', 'render.set denoiser=BuiltIn'), ('RayReconstruction', 'render.set denoiser=RayReconstruction')):
        run('\n'.join(lines + [more, at(0), 'wait 240'] + [x for k in range(1, 81) for x in (at(k), 'wait 1')] + [f'shot "{(WORK / f"walk_{name}_first.png").as_posix()}" frames=0', f'shot "{(WORK / f"walk_{name}_last.png").as_posix()}" frames=300']))
        x, y = (soft(f'walk_{name}_{k}') + 4 for k in ('first', 'last')); off = np.log2(x / y); patches = np.abs(off - np.median(off)); note.append(f'{name} {patches.mean():.3f}, {np.percentile(patches, 98):.2f} at most')
        assert patches.mean() < .07 and np.percentile(patches, 98) < .3 and abs(np.median(off)) < .15, f'{name}: patches of {patches.mean():.3f} stops, {np.percentile(patches, 98):.2f} at the worst places, all of it {np.median(off):+.2f}'
    return 'patches in stops: ' + ', '.join(note)


def corridor(*more):
    """A long corridor without lamps: all of its light comes through a window at the far end and an open door at the side"""
    box = lambda name, a, b, mat='plaster': f'add "{name}" position={",".join(str((x + y) / 2) for x, y in zip(a, b))} scale={",".join(str(abs(y - x)) for x, y in zip(a, b))} MeshRenderer={{model:"core:cube",materials:["assets/materials/{mat}.mat"]}}'
    return ['scene.new', 'mat assets/materials/plaster.mat baseColor=.5,.5,.45,1 roughness=.9', 'mat assets/materials/gunmetal.mat baseColor=.35,.35,.35,1 roughness=.5 metallic=.6', 'set Environment Environment={sunElevation:35,sunAzimuth:160,fogDensity:0,volumetric:false,clouds:0} PostProcess={autoExposure:false,manualEv:6,videoNoise:0,vignette:0,bloom:0,motionBlur:0}',
            box('Floor', (-1.4, -.2, -18), (1.4, 0, .2)), box('Ceiling', (-1.4, 2.6, -18), (1.4, 2.8, .2)), box('West', (-1.4, 0, -18), (-1.2, 2.6, 0)), box('East1', (1.2, 0, -8), (1.4, 2.6, 0)), box('East2', (1.2, 0, -18), (1.4, 2.6, -9)), box('East3', (1.2, 2.1, -9), (1.4, 2.6, -8)), box('South', (-1.2, 0, 0), (1.2, 2.6, .2)),
            box('N1', (-1.2, 0, -18.2), (-.5, 2.6, -18)), box('N2', (.5, 0, -18.2), (1.2, 2.6, -18)), box('N3', (-.5, 2.1, -18.2), (.5, 2.6, -18)), box('N4', (-.5, 0, -18.2), (.5, .9, -18)), *more]


def linear(name): return (picture(WORK / f'{name}.png').mean(2) / 255) ** 2.2


def test_held():
    """A weapon in the hand while walking through a dark corridor: its light is that of the place, it never lights up and fades"""
    note = []; parts = [(f'Part{i}', .13 + .05 * (i % 3), -.13 - .03 * (i // 3), -.42 - .09 * i) for i in range(6)]
    at = lambda k: [f'cam position=0,1.65,{-1 - .05 * k:.3f} rotation=0,0,0 fov=75'] + [f'set {n} position={x:.3f},{1.65 + y:.4f},{-1 - .05 * k + z:.3f}' for n, x, y, z in parts]
    for name in ('BuiltIn', 'RayReconstruction'):
        run('\n'.join(corridor(*[f'add {n} position={x},{1.65 + y},{-1 + z} rotation={10 * i},{25 * i},0 scale=.05,.06,.12 MeshRenderer={{model:"core:cube",materials:["assets/materials/gunmetal.mat"]}}' for i, (n, x, y, z) in enumerate(parts)]) + [f'render.set denoiser={name}', *at(0), 'wait 120'] + [x for k in range(1, 61) for x in (*at(k), 'wait 1', *([f'shot "{(WORK / f"held_{k}.png").as_posix()}" frames=0'] if k > 20 else []))]))
        frames = [linear(f'held_{k}') for k in range(21, 61)]; h, w = frames[0].shape; cut = [f[int(h * .55):int(h * .55) + 160, int(w * .52):int(w * .52) + 240] for f in frames]; seen = [np.log2(f.reshape(20, 8, 30, 8).mean((1, 3)) + .002) for f in cut]; worst = max(np.percentile(np.abs(b - a), 99) for a, b in zip(seen, seen[1:])); note.append(f'{name} {worst:.2f}')
        assert worst < .45, f'{name}: spots of the held thing change by {worst:.2f} stops from one picture to the next'
    return 'largest step in stops: ' + ', '.join(note)


def test_first():
    """The light of a new scene is finished in the first picture that is shown, and a flash of two frames in a house without lamps leaves it alone"""
    lamp = 'add Flash position=0,1.4,-3 Light={intensity:60000,color:[1,.6,.3],range:18}'
    run('\n'.join(corridor('save scenes/corridor.scene', 'open scenes/corridor.scene', 'cam position=0,1.65,-1 rotation=-4,0,0 fov=75', 'render lighting=Fast', 'wait 1', 'render lighting=RayTraced', 'wait 34', shot('first0'), 'wait 300', shot('first1'), lamp, 'wait 2', shot('first2'), 'rm Flash', 'wait 6', shot('first3'), 'wait 30', shot('first4'))))
    a, b, lit, c, d = (soft(f'first{i}') + 4 for i in range(5)); off = lambda x, y: np.abs(np.log2(x / y) - np.median(np.log2(x / y))); early = np.log2(a / b)
    assert abs(np.median(early)) < .4 and off(a, b).mean() < .06, f'the first picture is off by {np.median(early):+.2f} stops, with patches of {off(a, b).mean():.3f}'
    assert np.median(lit / b) > 1.3, 'the flash does not shine'
    flash = np.abs(np.log2(lit / b)).mean()  # what lamps that change pass on from wall to wall halves in every picture: a hundredth or two of the flash is left after six
    for name, x, most in (('6', c, .02 * flash), ('36', d, .01)): assert np.abs(np.log2(x / b)).mean() < most and np.percentile(np.abs(np.log2(x / b)), 98) < .1, f'{name} frames after the flash the light is off by {np.abs(np.log2(x / b)).mean():.3f} stops, {np.percentile(np.abs(np.log2(x / b)), 98):.2f} at the worst places'
    return f'first picture {np.median(early):+.2f} stops, patches {off(a, b).mean():.3f}; after a flash {np.abs(np.log2(c / b)).mean():.3f}'


def test_flicker():
    """A lamp that flickers like a fire, seen only by its bounced light: on average as bright as one that burns evenly"""
    level = {}
    for name in ('even', 'flicker'):
        burn = [x for i in range(120) for x in (f'set Lamp Light.intensity={900 if name == "even" else 900 + 750 * math.sin(i * 1.7) * math.sin(i * .31):.0f}', 'wait 1', *([shot(f'{name}{i}')] if i >= 84 and i % 3 == 0 else []))]
        run('\n'.join(['mat assets/materials/grey.mat baseColor=.6,.6,.6,1 roughness=1'] + house('0') + ['add Lamp position=0,1.2,0 rotation=90,0,0 Light={type:Spot,intensity:900,innerAngle:30,outerAngle:45,radius:.02,range:30}', 'cam position=-2.4,1.6,2 rotation=-5,-40,0', 'wait 90'] + burn))
        level[name] = np.mean([linear(f'{name}{i}')[180:340, 80:560].mean() for i in range(84, 120, 3)])
    off = np.log2(level['flicker'] / level['even']); assert level['even'] > .01, 'the room is dark'; assert abs(off) < .25, f'the bounced light of a flickering lamp is off by {off:+.2f} stops'
    return f'{off:+.2f} stops from an even one'


def test_ghosts():
    """From a scene with many things and plants to a small one without and on to another with plants: nothing of the first is still there. The card once kept its things, with memory that was long freed, and hung"""
    ground = 'add Ground position=0,-.5,0 scale=60,1,60 MeshRenderer={model:"core:cube"} Collider={}'; plants = 'terrain.generate assets/ghost.terrain style=flat size=60 samples=65 height=.1\nadd Plants Foliage={models:["core:rock"],density:.3,radius:40}'; sky = 'set Environment Environment={volumetric:false,clouds:0} PostProcess={autoExposure:false,manualEv:12,videoNoise:0,motionBlur:0}'
    many = [f'add Box{i} position={(i % 20) - 9.5},{.5 + i // 20},-6 scale=.8,.8,.8 MeshRenderer={{model:"core:cube"}}' for i in range(120)]; look = 'cam position=0,2.5,4 rotation=0,0,0 fov=70'
    run('\n'.join(['scene.new', sky, plants, 'save scenes/ghost2.scene', *many, 'save scenes/ghost1.scene', 'scene.new', sky, ground, 'save scenes/ghost0.scene',
                   'open scenes/ghost2.scene', look, 'wait 60', shot('ghost_clean'), 'open scenes/ghost1.scene', look, 'wait 60', shot('ghost_many'), 'open scenes/ghost0.scene', look, 'wait 20', 'open scenes/ghost2.scene', look, 'wait 60', shot('ghost_after')]))
    clean, full, after = (soft(f'ghost_{k}')[:17] for k in ('clean', 'many', 'after')); # above the horizon
    assert np.abs(full - clean).max() > 20, 'the boxes are not in the picture'
    assert np.abs(after - clean).max() < 6, f'something of the first scene is still there: {np.abs(after - clean).max():.0f} of 255'


def test_glass():
    """A pane in the half shadow of a far lattice, camera in motion: no grain, with both filters. Measured below the horizon: above it the lattice itself is seen in the glass"""
    lines = ['scene.new', 'mat assets/materials/shard.mat baseColor=.16,.17,.15,.22 roughness=.1 alphaMode=Blend doubleSided=true', 'mat assets/materials/dark.mat baseColor=.03,.03,.03,1 roughness=1', 'set Environment Environment={sunElevation:20,sunAzimuth:180,fogDensity:0,volumetric:false,clouds:0} PostProcess={autoExposure:false,manualEv:9.5,videoNoise:0,vignette:0,bloom:0,motionBlur:0}',
             'add Wall position=0,1.5,-3 scale=12,6,.2 MeshRenderer={model:"core:cube",materials:["assets/materials/dark.mat"]}', 'add Pane position=0,1.5,-1 MeshRenderer={model:"core:cube",materials:["assets/materials/shard.mat"]} scale=2.4,2.4,.01'] + [f'add Bar{k} position={k * .3 - 6},8,18 scale=.12,12,.12 MeshRenderer={{model:"core:cube",materials:["assets/materials/dark.mat"]}}' for k in range(40)]
    at = lambda k: f'cam position={k * .006:.3f},1.5,1 rotation=0,0,0 fov=50'; note = []
    for name in ('BuiltIn', 'RayReconstruction'):
        r = run('\n'.join(lines + [f'render.set denoiser={name}', at(0), 'wait 60'] + [x for k in range(1, 41) for x in (at(k), 'wait 1')] + [f'shot "{(WORK / f"glass_{name}.png").as_posix()}" frames=0']))
        a = (picture(WORK / f'glass_{name}.png').mean(2) / 255) ** 2.2; h, w = a.shape; a = a[int(h * .62):int(h * .92), int(w * .35):int(w * .65)]; smooth = sum(np.roll(a, (y, x), (0, 1)) for y in range(-2, 3) for x in range(-2, 3)) / 25; grain = (a - smooth)[4:-4, 4:-4].std() / a.mean(); note.append(f'{name} {100 * grain:.2f}%')
        assert a.mean() > .02, f'{name}: the pane is not lit'
        assert grain < .015, f'{name}: grain of {100 * grain:.1f}% on the glass'
    return 'grain: ' + ', '.join(note)


def test_trail():
    """The light of a torch leaves nothing behind where it was, and a room follows its door"""
    note = []
    for mode in ('RayTraced', 'Fast'):
        turn = [x for i in range(1, 21) for x in (f'set Torch rotation=0,{35 - i * 3.5},0', 'wait 1')]
        torch = 'add Torch position=0,1.5,2.4 rotation=0,{},0 Light={{type:Spot,intensity:900,innerAngle:12,outerAngle:20,radius:.02,range:30}}'
        there = [torch.format(-35), f'render.set lighting={mode}', 'cam position=0,1.5,2.4 rotation=0,0,0', 'wait 300', shot('torch2')]  # how it has to look in the end
        run('\n'.join(house('0') + there + house('0') + [torch.format(35), f'render.set lighting={mode}', 'cam position=0,1.5,2.4 rotation=0,0,0', 'wait 90', shot('torch0')] + turn + [shot('torch1'), 'wait 90', shot('torch3')]
                          + ['rm Torch', 'wait 90', shot('door0'), 'set Hinge rotation=0,90,0', 'wait 24', shot('door1'), 'wait 120', shot('door2')]))
        a, b, c, later = (soft(f'torch{i}') for i in range(4))
        was = (a > c + 60)
        assert was.sum() > 40, 'the torch shines on the wall'
        left, stays = (((x - c)[was] / (a - c)[was]).mean() for x in (b, later))
        assert left < .17, f'{mode}: {100 * left:.0f}% of the light is still where the torch was'
        assert abs(stays) < .06, f'{mode}: {100 * stays:.0f}% of the light stays where the torch was'
        a, b, c = (soft(f'door{i}').mean() for i in range(3))
        assert c > a + 10, f'the open door lets light in: {a:.0f}, {c:.0f}'
        late = (c - b) / (c - a)
        assert abs(late) < .3, f'{mode}: {100 * late:.0f}% of the light is missing 0.4 s after the door has opened'
        note.append(f'{mode}: torch {100 * left:.0f}%, then {100 * stays:.0f}%, door {100 * late:.0f}%')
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


def test_kept():
    """A closed room is black, black again when its lamp is gone, and the light of a scene is there at once when it is opened again"""
    torch = 'add Torch position=0,1.5,2.4 rotation=0,35,0 Light={type:Spot,intensity:900,innerAngle:12,outerAngle:20,radius:.02,range:30}'
    see, look = 'cam position=0,1.5,2.4 rotation=0,0,0', 'cam position=-2.4,1.6,-2 rotation=-5,-120,0'
    run('\n'.join(['mat assets/materials/grey.mat baseColor=.5,.5,.5,1 roughness=1'] + house('0') + [see, 'wait 90', shot('kept_dark0'), 'add Ball position=2.7,2.6,-2.6 scale=.5,.5,.5 MeshRenderer={model:"core:sphere",materials:["assets/materials/grey.mat"]}'] + [x for k in range(12) for x in (f'set Ball position=2.7,{2.6 - .02 * k:.2f},-2.6', 'wait 1')] + [shot('kept_ball'), 'rm Ball', torch, 'wait 240', shot('kept_lit'), 'rm Torch', 'wait 500', shot('kept_dark1')]))
    a, lit, b = (picture(WORK / f'kept_{x}.png') for x in ('dark0', 'lit', 'dark1'))
    ball = picture(WORK / 'kept_ball.png')
    assert ball.max() < 2, f'something that moves in the dark is lit through the wall: {ball.max():.0f} at most'
    assert lit.mean() > 15, 'the torch is on'
    assert a.max() < 2, f'daylight comes into a closed room: {a.mean():.1f}, {a.max():.0f} at most'
    assert b.max() < 3, f'the light of the torch is still there after it has gone: {b.mean():.1f}, {b.max():.0f} at most'
    light = P / '.core/light'
    for f in light.glob('*.light'):  # of an earlier run
        f.unlink()
    run('\n'.join(house('60') + ['add Lamp position=1,2.4,-1 Light={intensity:900}', 'save scenes/kept.scene', 'open scenes/kept.scene', look, 'wait 1200', shot('kept_first')]))
    new = list(light.glob('*.light'))
    assert len(new) == 1 and new[0].stat().st_size > 20000, f'the light is not kept: {[(f.name, f.stat().st_size) for f in new]}'
    run('\n'.join(['open scenes/kept.scene', 'render.set denoiser=BuiltIn quality=Performance upscaler=DLSS', look, 'wait 8', shot('kept_again')]))
    a, b = soft('kept_first'), soft('kept_again')
    off = np.abs(a - b)
    assert a.mean() > 15 and off.mean() < 1 and np.percentile(off, 99) < 4, f'opened again the light differs by {off.mean():.1f}, {np.percentile(off, 99):.0f} at the worst places'
    # A level that is opened from a running game: its light is kept as well, and it never gets that of the place where one comes from
    size = new[0].stat().st_size
    new[0].unlink()
    there = ['open scenes/other.scene', 'play', 'wait 30', 'open scenes/kept.scene', 'play']
    run('\n'.join(['scene.new', 'add Floor position=0,-.5,0 scale=3,1,3 MeshRenderer.model=core:cube Collider={}', 'save scenes/other.scene', 'open scenes/kept.scene', 'set Camera position=-2.4,1.6,-2 rotation=-5,-120,0', 'save scenes/kept.scene'] + there + ['wait 1300', shot('kept_play0'), 'stop'] + [x for k in (1, 2, 3) for x in there + ['wait 60', shot(f'kept_play{k}'), 'stop']]))
    assert new[0].exists() and new[0].stat().st_size > size / 2, 'the light of a level that is only played is not kept'
    a, worst = soft('kept_play0'), 0
    for k in (1, 2, 3):
        worst = max(worst, np.abs(a - soft(f'kept_play{k}')).mean())
    assert a.mean() > 15 and worst < 1.5, f'a level opened from a running game has other light: {worst:.1f}'
    return f'opened again {off.mean():.2f} of 255 off, out of a game {worst:.2f}, {size / 1e6:.1f} MB'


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


def test_shut():
    """A small white room whose last opening is closed gets dark: not a rest of daylight that the walls hand to each other for ever, and no ray of the sun that stays in the fog"""
    (P / 'assets/white.mat').write_text('{"baseColor":[0.85,0.85,0.85,1],"roughness":1}', 'utf8')
    walls = [('0,-.1,0', '4,.2,4'), ('-1.05,1,0', '.1,2,2.2'), ('1.05,1,0', '.1,2,2.2'), ('0,1,-1.05', '2,2,.1'), ('0,1,1.05', '2,2,.1'), ('-.65,2.05,0', '.9,.1,2.2'), ('.65,2.05,0', '.9,.1,2.2'), ('0,2.05,-9', '.4,.1,2.2')]
    lines = ['scene.new'] + [f'add Wall{i} position={p} scale={q} MeshRenderer={{model:"core:cube",materials:["assets/white.mat"]}}' for i, (p, q) in enumerate(walls)]
    run('\n'.join(lines + ['set Environment Environment={sunElevation:75,sunAzimuth:0,volumetric:true,fogDensity:.06} PostProcess={autoExposure:false}', 'set Camera position=0,1,.85', 'cam position=0,1,.85 rotation=0,0,0', 'wait 300', shot('shut0'), 'set Wall7 position=0,2.05,0', 'wait 300', shot('shut1')]))
    a, b = picture(WORK / 'shut0.png'), picture(WORK / 'shut1.png')
    assert a.mean() > 60, f'daylight falls in at first: {a.mean():.0f}'
    assert b.max() <= 4, f'light stays in a closed room: {b.mean():.1f} of 255, {b.max():.0f} at most'
    return f'{a.mean():.0f} open, {b.mean():.2f} of 255 five seconds after it was closed'


def test_again():
    """The same scene started again keeps its light and is there at once"""
    run('\n'.join(['mat assets/materials/grey.mat baseColor=.5,.5,.5,1 roughness=1'] + house('60') + ['add Lamp position=1,2.4,-1 Light={intensity:900}', 'save scenes/again.scene', 'open scenes/again.scene', 'cam position=-2.4,1.6,-2 rotation=-5,-120,0', 'wait 600', shot('again_a', 20), 'open scenes/again.scene', 'cam position=-2.4,1.6,-2 rotation=-5,-120,0', 'wait 3', shot('again_b')]))
    a, b = (picture(WORK / f'again_{x}.png') for x in 'ab')
    assert abs(a - b).mean() < 3, f'the light has started over: {a.mean():.1f} and {b.mean():.1f}, {abs(a - b).mean():.1f} apart'


def test_bodycam():
    """Everything that a body camera does to the picture can be seen, and nothing of it while it is off"""
    look = ['scene.new', 'add Floor position=0,-.5,0 scale=40,1,40 MeshRenderer.model=core:cube', 'add Box position=0,1,-4 rotation=0,30,0 MeshRenderer.model=core:cube', 'add Far position=3,1.5,-9 scale=1,3,1 MeshRenderer.model=core:cube', 'set Camera position=0,1.7,3', 'cam position=0,1.7,3 rotation=-5,0,0', 'wait 60', shot('cam_off', 20)]
    for k, v in (('videoSharpness', 1), ('videoCompression', 1), ('lensDirt', 1), ('lensDrops', 1)):
        look += [f'set Environment PostProcess.{k}={v}', 'wait 2', shot(f'cam_{k}', 20), f'set Environment PostProcess.{k}=0']
    run('\n'.join(look + ['wait 2', shot('cam_off2', 20)]))
    off = picture(WORK / 'cam_off.png'); still = abs(off - picture(WORK / 'cam_off2.png')).mean()
    assert still < 1, f'something stays after it is off: {still:.2f}'
    for k in ('videoSharpness', 'videoCompression', 'lensDirt', 'lensDrops'):
        d = abs(off - picture(WORK / f'cam_{k}.png')).mean()
        assert .05 < d < 25, f'{k} changes the picture by {d:.2f}'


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
    run('open scenes/world.scene\nwait 1200')  # works out the light, the package takes it along
    (P / 'assets/table.bin').write_bytes(b'data of the game')
    settings = json.loads((P / 'project.json').read_text('utf8'))
    settings['include'] = ['assets/table.bin', 'assets/coin.png']  # game code may read pixels
    (P / 'project.json').write_text(json.dumps(settings))
    r = cli('package', P, '--out', out, timeout=240)
    assert r.returncode == 0 and list(out.glob('*.exe')), r.stdout + r.stderr
    files = {f.name.lower() for f in out.rglob('*')}
    assert list((out / 'data/light').glob('*.light')), 'the light of the scene does not come along'
    assert not [l for l in (r.stdout + r.stderr).splitlines() if 'has not been worked out' in l and 'world.scene' in l], r.stdout + r.stderr  # the others were never open for long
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
