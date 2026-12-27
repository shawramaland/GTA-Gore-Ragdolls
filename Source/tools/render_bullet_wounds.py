"""Render exported bullet-wound meshes for material QA, not native-game QA.
Usage: bullet_wound_test mask.ppm mesh.json
       python tools/render_bullet_wounds.py mesh.json output.png
Requires Pillow and NumPy. Reads the exact embedded atlas bytes.
"""
import json
import sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFont

root = Path(__file__).resolve().parents[1]
plan = json.loads(Path(sys.argv[1]).read_text())
data = (root / 'src/WoundAtlasData.inl').read_text().split('{', 1)[1].split('}', 1)[0]
atlas = np.fromstring(data.replace('\n', ''), dtype=np.uint8, sep=',').reshape(512, 512, 3).astype(np.float32) / 255
size = 420
yy, xx = np.mgrid[:size, :size]
background = np.ones((size, size, 3), dtype=np.float32) * np.array([.58, .58, .55])
background *= (1 + np.sin(xx * 2.3) * np.sin(yy * 2.4) * .007)[..., None]


def render(detailed):
    canvas = background.copy()
    for layer in plan['layers']:
        if layer['detail'] and not detailed:
            continue
        vertices = np.array(layer['vertices'], dtype=np.float32)
        points = np.stack(((vertices[:, 0] + 1.1) / 2.2 * (size - 1),
                           (1.1 - vertices[:, 1]) / 2.2 * (size - 1)), axis=1)
        # Shared triangle edges are covered once, as in a native top-left fill.
        painted = np.zeros((size, size), dtype=bool)
        for tri in np.array(layer['indices']).reshape(-1, 3):
            p = points[tri]
            xmin = max(0, int(np.floor(p[:, 0].min())))
            xmax = min(size - 1, int(np.ceil(p[:, 0].max())))
            ymin = max(0, int(np.floor(p[:, 1].min())))
            ymax = min(size - 1, int(np.ceil(p[:, 1].max())))
            if xmin > xmax or ymin > ymax:
                continue
            a, b, c = p
            ab, ac = b - a, c - a
            det = ab[0] * ac[1] - ab[1] * ac[0]
            if abs(det) < 1e-7:
                continue
            ys, xs = np.mgrid[ymin:ymax + 1, xmin:xmax + 1]
            dx, dy = xs + .5 - a[0], ys + .5 - a[1]
            w1 = (dx * ac[1] - dy * ac[0]) / det
            w2 = (ab[0] * dy - ab[1] * dx) / det
            w0 = 1 - w1 - w2
            done = painted[ymin:ymax + 1, xmin:xmax + 1]
            mask = (w0 >= -1e-6) & (w1 >= -1e-6) & (w2 >= -1e-6) & ~done
            weights = np.stack((w0, w1, w2), axis=-1)
            rgba = weights @ (vertices[tri, 9:13] / 255)
            rgb, alpha = rgba[..., :3], rgba[..., 3:4]
            if layer['detail']:
                uv = np.clip(weights @ vertices[tri, 2:4], 0, 1) * 511
                u0 = np.floor(uv[..., 0]).astype(int)
                v0 = np.floor(uv[..., 1]).astype(int)
                u1, v1 = np.minimum(u0 + 1, 511), np.minimum(v0 + 1, 511)
                fu, fv = (uv[..., 0] - u0)[..., None], (uv[..., 1] - v0)[..., None]
                tex = ((atlas[v0, u0] * (1 - fu) + atlas[v0, u1] * fu) * (1 - fv)
                       + (atlas[v1, u0] * (1 - fu) + atlas[v1, u1] * fu) * fv)
                rgb = rgb * tex
            view = canvas[ymin:ymax + 1, xmin:xmax + 1]
            view[mask] = (rgb * alpha + view * (1 - alpha))[mask]
            done[mask] = True
    return Image.fromarray(np.uint8(np.clip(canvas, 0, 1) * 255))


output = Image.new('RGB', (916, 536), '#161a1c')
font_path = '/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf'
try:
    font = ImageFont.truetype(font_path, 20)
    small = ImageFont.truetype(font_path, 13)
except OSError:
    font = small = ImageFont.load_default()
draw = ImageDraw.Draw(output)
for x, label, detailed in ((24, 'v0.51 colour mark', False), (472, 'v0.52 tissue detail', True)):
    draw.text((x, 18), label, font=font, fill='#f0ece5')
    output.paste(render(detailed), (x, 58))
draw.text((24, 499), 'Actual mesh / atlas / vertex colours at 8 seconds. CPU material preview, not an in-game screenshot.',
          font=small, fill='#b7c2c4')
output.save(sys.argv[2])
print(sys.argv[2])
