# Writes the materials, sounds and the scene of the sample. Run: python source/scene.py
import json, math, os, random, struct, wave
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
def put(path, data): open(os.path.join(R, path), 'w', encoding='utf8', newline='\n').write(json.dumps(data, indent=1) + '\n')
def pbr(n, **k): return {'baseTexture': f'assets/textures/{n}.png', 'ormTexture': f'assets/textures/{n}_orm.png', 'normalTexture': f'assets/textures/{n}_n.png', 'roughness': 1, **k}
M = {'stone': pbr('stone'), 'brick': pbr('brick'), 'plaster': pbr('plaster'), 'wood': pbr('wood'), 'crate': pbr('wood', baseColor=[1.35, 1.2, 1, 1]), 'marble': {'baseColor': [.72, .69, .63, 1], 'roughness': .32},
     'iron': {'baseColor': [.09, .085, .08, 1], 'metallic': 1, 'roughness': .42}, 'gold': {'baseColor': [1, .77, .34, 1], 'metallic': 1, 'roughness': .16}, 'chrome': {'baseColor': [.9, .9, .92, 1], 'metallic': 1, 'roughness': .05},
     'glass': {'baseColor': [.75, .93, .88, 1], 'roughness': .02, 'transmission': 1, 'ior': 1.5}, 'lamp': {'baseColor': [1, .8, .6, 1], 'emissive': [1, .62, .3], 'emissiveStrength': 9000}, 'ball_red': {'baseColor': [.62, .035, .03, 1], 'roughness': .3, 'clearcoat': 1}, 'ball_blue': {'baseColor': [.03, .13, .55, 1], 'roughness': .35}}
for n, m in M.items(): put(f'assets/materials/{n}.mat', m)
mat = lambda *n: [f'assets/materials/{x}.mat' for x in n]

def sound(name, seconds, f):
    w = wave.open(os.path.join(R, 'assets/sounds', name), 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(48000); w.writeframes(b''.join(struct.pack('<h', int(max(-1, min(1, f(i / 48000))) * 30000)) for i in range(int(seconds * 48000)))); w.close()
rnd = random.Random(3); state = [0.] * 4
def low(k, i=0): state[i] += (rnd.uniform(-1, 1) - state[i]) * k; return state[i]
sound('knock.wav', .35, lambda t: math.exp(-t * 26) * (.55 * math.sin(2 * math.pi * 210 * t) + .3 * math.sin(2 * math.pi * 437 * t) * math.exp(-t * 20) + 1.6 * low(.3) * math.exp(-t * 60)))
sound('step.wav', .22, lambda t: math.exp(-t * 30) * min(t * 400, 1) * (2.2 * low(.09, 1) + .35 * math.sin(2 * math.pi * 92 * t)))
sound('throw.wav', .25, lambda t: math.sin(math.pi * min(t / .25, 1)) ** 2 * 1.1 * low(.12 + t * .5, 2))

E = []; ident = [0]
def add(name, comps, pos=(0, 0, 0), rot=(0, 0, 0), scale=None, children=None, into=True):
    ident[0] += 1; e = {'id': ident[0], 'name': name}
    if any(pos): e['position'] = [round(v, 3) for v in pos]
    if any(rot): e['rotation'] = list(rot)
    if scale: e['scale'] = scale if isinstance(scale, list) else [scale] * 3
    e['components'] = comps
    if children: e['children'] = children
    if into: E.append(e)
    return e
mesh = lambda p, *m, **k: {'MeshRenderer': {'model': p if ':' in p else f'assets/models/{p}.glb', **({'materials': mat(*m)} if m else {}), **k}}
add('Environment', {'Environment': {'sunAzimuth': 205, 'sunElevation': 27, 'haze': 1.6, 'groundAlbedo': [.2, .18, .14]}, 'PostProcess': {'bloom': .06, 'exposureCompensation': .25}})
cam = add('Camera', {'Camera': {'fov': 68}}, (0, 1.65, 0), into=False); add('Player', {'CharacterController': {'height': 1.8, 'radius': .3}, 'FirstPerson': {}}, (-11.6, 0, .4), (0, -90, 0), children=[cam])
add('Hall', {**mesh('hall', 'stone', 'plaster', 'brick', 'wood', 'marble'), 'Collider': {'shape': 5}})
n = 0
for x, z in ((3.4, 1.5), (4.3, 1.55), (5.2, 1.45)): add('Crate', {**mesh('crate', 'crate'), 'RigidBody': {'mass': 22}, 'Collider': {'shape': 1, 'size': [.8, .8, .8]}, 'Crate': {}}, (x, .402, z), (0, (n * 7) % 11 - 5, 0)); n += 1
for x, z in ((3.85, 1.5), (4.75, 1.5)): add('Crate', {**mesh('crate', 'crate'), 'RigidBody': {'mass': 22}, 'Collider': {'shape': 1, 'size': [.8, .8, .8]}, 'Crate': {}}, (x, 1.206, z), (0, (n * 7) % 11 - 5, 0)); n += 1
add('Crate', {**mesh('crate', 'crate'), 'RigidBody': {'mass': 22}, 'Collider': {'shape': 1, 'size': [.8, .8, .8]}, 'Crate': {}}, (4.3, 2.01, 1.5), (0, 24, 0))
add('Crate', {**mesh('crate', 'crate'), 'RigidBody': {'mass': 22}, 'Collider': {'shape': 1, 'size': [.8, .8, .8]}, 'Crate': {}}, (-6.4, .402, 3.2), (0, 33, 0))
for name, x, z, item, m, y, s, r in (('Statue', 0, -3.2, 'statue', 'gold', 1.475, .95, 0), ('Vase', -5.2, -3.4, 'vase', 'glass', 1.06, 1, 0), ('Chrome sphere', 5.2, -3.4, 'core:sphere', 'chrome', 1.4, .68, 0)):
    add(name + ' pedestal', {**mesh('pedestal', 'marble'), 'Collider': {}}, (x, 0, z)); add(name, {**mesh(item, m), 'Collider': {}}, (x, y, z), (0, r, 0), s if s != 1 else None)
for x in (-9.6, 9.8): add('Bench', {**mesh('bench', 'wood'), 'Collider': {'shape': 5}}, (x, 0, -4.1))
for i, x in enumerate((-10.5, -4.5, 1.5, 7.5)):
    light = add('Light', {'Light': {'color': [1, .62, .32], 'intensity': 1400, 'radius': .08, 'range': 14}}, (0, 0, 0), into=False); lamp = add('Lantern', {**mesh('lantern', 'iron', 'lamp')}, (0, -1.3, 0), into=False, children=[light])
    add(f'Lantern {i + 1}', {'Swing': {'amplitude': 1.6}}, (x, 5.6, -1.2), children=[lamp])
put('scenes/main.scene', {'core': 1, 'settings': {}, 'entities': E})
put('project.json', {'name': 'Core Showcase', 'engine': '0.1.0', 'startScene': 'scenes/main.scene', 'window': {'width': 1600, 'height': 900, 'fullscreen': False, 'vsync': True}, 'render': {}, 'include': ['assets/sounds', 'assets/materials']})
print(len(E), 'entities')
