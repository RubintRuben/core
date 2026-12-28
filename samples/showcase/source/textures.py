# Generates the tiling PBR textures of the sample (base colour, occlusion/roughness/metallic, OpenGL normal). Run: python source/textures.py
import os, numpy as np
from PIL import Image
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets', 'textures'); N = 1024
rng = np.random.default_rng(7); v, u = np.mgrid[0:N, 0:N] / N

def noise(cells, seed=0): # tiling value noise with smooth interpolation, 0..1; cells may be (x, y)
    cx, cy = (cells, cells) if np.isscalar(cells) else cells; g = np.random.default_rng(seed).random((cy, cx)); x, y = u * cx, v * cy; i, j = x.astype(int), y.astype(int); f, h = x - i, y - j; f, h = f * f * (3 - 2 * f), h * h * (3 - 2 * h)
    a = g[j % cy, i % cx] * (1 - f) + g[j % cy, (i + 1) % cx] * f; b = g[(j + 1) % cy, i % cx] * (1 - f) + g[(j + 1) % cy, (i + 1) % cx] * f; return a * (1 - h) + b * h
def fbm(cells, octaves=5, seed=0, gain=.5):
    s, w, t = 0, 1, 0
    for o in range(octaves): c = cells * 2 ** o if np.isscalar(cells) else (cells[0] * 2 ** o, cells[1] * 2 ** o); s = s + noise(c, seed + o * 17) * w; t += w; w *= gain
    return s / t
def smooth(a, b, x): t = np.clip((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t)
def mix(a, b, t): return a * (1 - t[..., None]) + b * t[..., None]
def save(name, base, rough, height, metres, depth, ao=None, metal=0): # height 0..1 spans `depth` metres over a tile `metres` wide
    px = metres / N; dx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) * depth / (2 * px); dy = (np.roll(height, -1, 0) - np.roll(height, 1, 0)) * depth / (2 * px)
    n = np.stack([-dx, dy, np.ones_like(dx)], -1); n /= np.linalg.norm(n, axis=-1, keepdims=True); ao = np.ones_like(rough) if ao is None else ao
    for suffix, img in ('', np.clip(base, 0, 1)), ('_orm', np.stack([ao, np.clip(rough, .03, 1), np.full_like(rough, metal)], -1)), ('_n', n * .5 + .5): Image.fromarray((img * 255 + .5).astype(np.uint8)).save(f'{OUT}/{name}{suffix}.png', optimize=True)

def cells(cols, rows, gap, offset=.5, wobble=0.): # brick / tile layout: distance to the joint and an id per stone
    y = v * rows + (fbm(8, 3, 91) - .5) * wobble; r = np.floor(y).astype(int); x = u * cols + (r % 2) * offset + (fbm(8, 3, 95) - .5) * wobble; c = np.floor(x).astype(int) % cols; fx, fy = x - np.floor(x), y - np.floor(y)
    d = np.minimum(np.minimum(fx, 1 - fx) / cols, np.minimum(fy, 1 - fy) / rows); ids = (r % rows) * cols + c; return smooth(gap * .35, gap, d), ids
def per(ids, seed, n=4096): return np.random.default_rng(seed).random(n)[ids % n]

# polished stone floor, tile 4 m, slabs 1 m
m, i = cells(4, 4, .0018, 0); vein = np.abs(fbm(3, 6, 5) - .5) * 2; vein = smooth(.0, .09, vein); cloud = fbm(4, 6, 40); base = mix(np.array([.30, .27, .235]), np.array([.50, .465, .41]), cloud); base = base * (.86 + .28 * per(i, 1))[..., None]; base = mix(np.array([.66, .63, .58]), base, .45 + .55 * vein); base = mix(np.array([.17, .155, .14]), base, m)
wear = fbm(6, 6, 77); save('stone', base, .16 + .26 * smooth(.42, .72, wear) + .5 * (1 - m), m * .85 + .02 * fbm(24, 4, 3), 4, .004, .55 + .45 * m)
# old brick wall, tile 2 m
m, i = cells(8, 25, .0062, .5, .05); tone = per(i, 2); base = mix(np.array([.36, .145, .095]), np.array([.56, .30, .205]), tone * .8 + .2 * fbm(16, 4, 8)); base *= (.72 + .5 * fbm(10, 6, 12))[..., None]; mortar = np.array([.47, .44, .395]) * (.75 + .4 * fbm(40, 4, 14))[..., None]; base = base * m[..., None] + mortar * (1 - m)[..., None]; soot = smooth(.5, .8, fbm(3, 5, 33)); base = mix(base, base * .62, soot)
save('brick', base, .78 + .14 * fbm(20, 4, 21) + .04 * (1 - m), m * (.7 + .3 * per(i, 4)) + .22 * fbm(48, 4, 9), 2, .012, .5 + .5 * m)
# plaster, tile 3 m
c = fbm(3, 7, 50); fine = fbm(64, 4, 51); base = mix(np.array([.60, .555, .48]), np.array([.735, .70, .635]), c); save('plaster', base, .84 + .1 * fine, .6 * fbm(12, 5, 52) + .25 * fine, 3, .006)
# oak planks, tile 2 m, planks along u
rows = 10; r = np.floor(v * rows).astype(int); fy = v * rows - r; shift = per(r, 60) ; x = (u + shift) % 1; joint = np.minimum(np.minimum(fy, 1 - fy) / rows, np.minimum(x, 1 - x) * .5); m = smooth(.0006, .0022, joint)
grain = np.zeros((N, N))
for k in range(rows): s = fbm((3, 90), 4, 100 + k * 7); warp = fbm((4, 12), 3, 300 + k); t = np.sin((v * rows * 9 + warp * 9) * 2 * np.pi) * .5 + .5; grain = np.where(r == k, np.roll(s * .65 + t * .35, int(shift[k * N // rows, 0] * N), 1), grain)
base = mix(np.array([.245, .135, .068]), np.array([.51, .325, .185]), grain); base *= (.78 + .4 * per(r, 61))[..., None]; base = mix(np.array([.045, .03, .02]), base, m); save('wood', base, .42 + .25 * (1 - grain) + .2 * (1 - m), m * .8 + .14 * grain, 2, .004, .5 + .5 * m)
print('textures written')
