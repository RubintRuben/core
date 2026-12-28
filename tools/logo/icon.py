# Makes core.ico and the small pictures from logo.png:  python tools/logo/icon.py      needs Pillow and numpy
import io, struct, sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageFilter
D = Path(__file__).resolve().parent


def fitted(im):  # what is visible, centred in a square with a thin margin
    im = im.crop(im.getchannel('A').point(lambda a: 255 if a > 12 else 0).getbbox()); s = round(max(im.size) * 1.02)
    out = Image.new('RGBA', (s, s)); out.paste(im, ((s - im.width) // 2, (s - im.height) // 2)); return out


def small(im, s):
    a = np.asarray(im.resize((s, s), Image.LANCZOS)).astype(float) / 255  # small icons need lighter metal, or it disappears on a dark task bar
    lift = np.interp(s, [16, 48, 128], [.42, .25, .08]); rgb, al = a[..., :3], a[..., 3:]; grey = 1 - np.clip((rgb.max(-1, keepdims=True) - rgb.min(-1, keepdims=True)) * 3, 0, 1); rgb = rgb + (np.power(np.clip(rgb, 0, 1), .62) + lift * .35 - rgb) * grey * lift * 2
    out = Image.fromarray((np.clip(np.concatenate([rgb, al], -1), 0, 1) * 255 + .5).astype(np.uint8)); return out.filter(ImageFilter.UnsharpMask(.6, 60, 0)) if s <= 48 else out


logo = fitted(Image.open(D / 'logo.png').convert('RGBA')); sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]; data = []
for s in sizes:
    b = io.BytesIO(); small(logo, s).save(b, 'PNG', optimize=True); data.append(b.getvalue())
at, head = 6 + 16 * len(sizes), struct.pack('<HHH', 0, 1, len(sizes))
for s, d in zip(sizes, data):
    head += struct.pack('<BBBBHHII', s % 256, s % 256, 0, 0, 1, 32, len(d), at); at += len(d)
(D / 'core.ico').write_bytes(head + b''.join(data)); small(logo, 256).save(D / 'core256.png', optimize=True)
