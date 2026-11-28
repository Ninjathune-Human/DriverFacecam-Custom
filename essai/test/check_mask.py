"""Verifie le masquage : convertit les captures en NV12 / YUY2 / UYVY / RGB32,
passe le banc d'essai natif, reconvertit et mesure.
- image noire : les pixels chauds doivent disparaitre ;
- scene : seuls les carres masques changent, et peu."""
import glob, subprocess, sys
import numpy as np
from PIL import Image
from scipy import ndimage as ndi

EXE = sys.argv[1]
W, H = 1920, 1080
DEF = [(675,218,3),(1552,341,3),(1006,1047,2),(377,952,2),(1096,449,2),
       (1355,776,2),(727,906,2),(651,381,2),(250,651,2),(316,624,2),(1780,895,2)]

def rgb2yuv(a):
    a = a.astype(np.float64); r, g, b = a[..., 0], a[..., 1], a[..., 2]
    y = 16 + 0.1826*r + 0.6142*g + 0.0620*b
    u = 128 - 0.1006*r - 0.3386*g + 0.4392*b
    v = 128 + 0.4392*r - 0.3989*g - 0.0403*b
    return [np.clip(np.rint(c), 0, 255).astype(np.uint8) for c in (y, u, v)]

def yuv2rgb(y, u, v):
    y = y.astype(np.float64) - 16; u = u.astype(np.float64) - 128; v = v.astype(np.float64) - 128
    r = 1.1644*y + 1.7927*v; g = 1.1644*y - 0.2132*u - 0.5329*v; b = 1.1644*y + 2.1124*u
    return np.clip(np.rint(np.stack([r, g, b], -1)), 0, 255).astype(np.uint8)

def pack(fmt, rgb):
    if fmt == 'rgb32':
        o = np.zeros((H, W, 4), np.uint8); o[..., 0] = rgb[..., 2]; o[..., 1] = rgb[..., 1]; o[..., 2] = rgb[..., 0]
        return o.tobytes()
    y, u, v = rgb2yuv(rgb)
    if fmt == 'nv12':
        uu = u.reshape(H//2, 2, W//2, 2).mean((1, 3)).round().astype(np.uint8)
        vv = v.reshape(H//2, 2, W//2, 2).mean((1, 3)).round().astype(np.uint8)
        uv = np.stack([uu, vv], -1).reshape(H//2, W)
        return y.tobytes() + uv.tobytes()
    uu = u.reshape(H, W//2, 2).mean(2).round().astype(np.uint8)
    vv = v.reshape(H, W//2, 2).mean(2).round().astype(np.uint8)
    o = np.zeros((H, W//2, 4), np.uint8)
    if fmt == 'yuy2': o[..., 0], o[..., 1], o[..., 2], o[..., 3] = y[:, 0::2], uu, y[:, 1::2], vv
    else:             o[..., 1], o[..., 0], o[..., 3], o[..., 2] = y[:, 0::2], uu, y[:, 1::2], vv
    return o.tobytes()

def unpack(fmt, data):
    if fmt == 'rgb32':
        o = np.frombuffer(data, np.uint8).reshape(H, W, 4); return o[..., [2, 1, 0]]
    if fmt == 'nv12':
        y = np.frombuffer(data[:W*H], np.uint8).reshape(H, W)
        uv = np.frombuffer(data[W*H:], np.uint8).reshape(H//2, W//2, 2)
        u = uv[..., 0].repeat(2, 0).repeat(2, 1); v = uv[..., 1].repeat(2, 0).repeat(2, 1)
        return yuv2rgb(y, u, v)
    o = np.frombuffer(data, np.uint8).reshape(H, W//2, 4)
    if fmt == 'yuy2': y0, u, y1, v = o[..., 0], o[..., 1], o[..., 2], o[..., 3]
    else:             u, y0, v, y1 = o[..., 0], o[..., 1], o[..., 2], o[..., 3]
    y = np.stack([y0, y1], -1).reshape(H, W)
    return yuv2rgb(y, u.repeat(2, 1), v.repeat(2, 1))

def run(fmt, rgb):
    open('/tmp/in.raw', 'wb').write(pack(fmt, rgb))
    subprocess.run([EXE, fmt, str(W), str(H), '/tmp/in.raw', '/tmp/out.raw'], check=True)
    before = unpack(fmt, open('/tmp/in.raw', 'rb').read())
    after = unpack(fmt, open('/tmp/out.raw', 'rb').read())
    return before, after

box = np.zeros((H, W), bool)
for x, y, r in DEF: box[y-r-3:y+r+4, x-r-3:x+r+4] = True   # marge chroma (NV12 sous-echantillonne en hauteur)

ok = True
dark = np.asarray(Image.open(sorted(glob.glob('/home/claude/dark/*.png'))[0]).convert('RGB'))
scene = np.asarray(Image.open(sorted(glob.glob('/home/claude/frames/*.png'))[0]).convert('RGB'))
for fmt in ('nv12', 'yuy2', 'uyvy', 'rgb32'):
    b, a = run(fmt, dark)
    peak_b = max(int(b[y-4:y+5, x-4:x+5].max()) for x, y, _ in DEF[:5])
    bg = np.median(a)
    peak_a = max(int(a[y-4:y+5, x-4:x+5].max()) for x, y, _ in DEF)
    out_change = int(np.abs(a.astype(int) - b.astype(int))[~box].max())
    b2, a2 = run(fmt, scene)
    d2 = np.abs(a2.astype(int) - b2.astype(int))
    print(f'{fmt:6s} noir: pic avant={peak_b:3d} apres={peak_a:3d} (fond {bg:.0f}) | '
          f'hors zones modifie={out_change} | scene: ecart moyen zones={d2[box].mean():.1f} hors zones={int(d2[~box].max())}')
    ok &= peak_a <= bg + 12 and out_change == 0 and int(d2[~box].max()) == 0
print('OK' if ok else 'ECHEC')
sys.exit(0 if ok else 1)
