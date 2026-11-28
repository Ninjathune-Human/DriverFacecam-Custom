"""Mesure le lissage temporel sur une sequence synthetique realiste :
image reelle de la Facecam + bruit temporel, d'abord fixe (20 images) puis en mouvement
(decalage de 6 px par image). Mesure : bruit restant, nettete conservee, trainee au mouvement."""
import subprocess, sys
import numpy as np
from PIL import Image
from scipy import ndimage as ndi

EXE, SRC = sys.argv[1], sys.argv[2]
W, H, N, STILL = 1920, 1080, 40, 20
rgb = np.asarray(Image.open(SRC).convert('RGB')).astype(np.float64)
r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
Y = 16 + 0.1826*r + 0.6142*g + 0.0620*b
U = 128 - 0.1006*r - 0.3386*g + 0.4392*b
V = 128 + 0.4392*r - 0.3989*g - 0.0403*b
rng = np.random.default_rng(1)

def frame(i):
    sh = 0 if i < STILL else (i - STILL + 1) * 6           # mouvement horizontal apres 20 images
    y, u, v = (np.roll(c, sh, axis=1) for c in (Y, U, V))
    y = y + rng.normal(0, 4.0, y.shape)                      # bruit temporel ~ celui observe
    u = u + rng.normal(0, 2.5, u.shape); v = v + rng.normal(0, 2.5, v.shape)
    y, u, v = (np.clip(np.rint(c), 0, 255).astype(np.uint8) for c in (y, u, v))
    uu = u.reshape(H, W//2, 2).mean(2).round().astype(np.uint8); vv = v.reshape(H, W//2, 2).mean(2).round().astype(np.uint8)
    o = np.zeros((H, W//2, 4), np.uint8)
    o[..., 0], o[..., 1], o[..., 2], o[..., 3] = uu, y[:, 0::2], vv, y[:, 1::2]
    return o.tobytes(), np.roll(Y, sh, axis=1)

clean = []
with open('/tmp/seq.raw', 'wb') as f:
    for i in range(N):
        data, c = frame(i); f.write(data); clean.append(c)

def luma(data):
    o = np.frombuffer(data, np.uint8).reshape(H, W//2, 4)
    return np.stack([o[..., 1], o[..., 3]], -1).reshape(H, W).astype(np.float64)

def hp(img):      # details fins : image moins sa version floutee
    return img - ndi.gaussian_filter(img, 1.5)

def detail_kept(out, ref):   # part des details fins d'origine retrouves (1 = intacts), insensible au bruit
    a, b = hp(out), hp(ref)
    return float((a * b).sum() / (b * b).sum())

for force in (0, 30, 50, 80):
    out = subprocess.run([EXE, str(force), str(N), '/tmp/seq.raw', '/tmp/out.raw'], capture_output=True, text=True).stdout.strip()
    raw = open('/tmp/out.raw', 'rb').read(); fs = W*H*2
    Ys = [luma(raw[i*fs:(i+1)*fs]) for i in range(N)]
    still = np.stack(Ys[10:STILL])                            # images fixes, filtre stabilise
    noise = np.mean([np.abs(Ys[i] - clean[i]).mean() for i in range(10, STILL)])
    flick = np.abs(np.diff(still, axis=0)).mean()             # fourmillement : variation d'une image a l'autre
    detail = np.mean([detail_kept(Ys[i], clean[i]) for i in range(10, STILL)])
    # trainee : erreur sur les images en mouvement (au-dela de celle du bruit)
    ghost = np.mean([np.abs(Ys[i] - clean[i]).mean() for i in range(STILL + 2, N)])
    print(f'force {force:3d} : ecart au vrai {noise:4.2f} | fourmillement {flick:4.2f} | details {detail*100:5.1f} % | en mouvement {ghost:4.2f} | {out}')
