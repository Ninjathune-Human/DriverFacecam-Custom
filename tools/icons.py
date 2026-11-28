"""Dessine l'icone de l'appli (Pillow) : python3 tools/icons.py [sortie.ico]

DriverFacecam.ico (par defaut a la racine du depot) : objectif de camera stylise sur une tuile sombre,
en 16, 24, 32, 48 et 256 px. Bague claire, verre sombre, iris bleu et un reflet ; le reflet disparait
en 16 px, ou il ne serait qu'un point flou.
"""
import pathlib
import sys

from PIL import Image, ImageDraw

ROOT = pathlib.Path(__file__).resolve().parent.parent
SS = 8                          # sur-echantillonnage : bords lisses a la taille finale
SIZES = (16, 24, 32, 48, 256)

TILE = (30, 30, 31, 255)        # #1E1E1F, comme DriverSD-Neo
RING = (237, 237, 234, 255)     # #EDEDEA, bague de l'objectif
GLASS = (17, 18, 20, 255)       # verre
IRIS = (59, 107, 224, 255)      # #3B6BE0, accent de DriverSD-Neo
SHINE = (255, 255, 255, 235)

# Rayons en fraction de la taille : bague, verre, iris, pupille, reflet
R_RING, R_GLASS, R_IRIS, R_PUPIL, R_SHINE = 0.39, 0.30, 0.19, 0.09, 0.055


def disc(d, cx, cy, r, fill):
    d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=fill)


def draw(size):
    n = size * SS
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, n - 1, n - 1], radius=n * 22 // 100, fill=TILE)
    c = n / 2
    disc(d, c, c, n * R_RING, RING)
    disc(d, c, c, n * R_GLASS, GLASS)
    disc(d, c, c, n * R_IRIS, IRIS)
    disc(d, c, c, n * R_PUPIL, GLASS)
    if size > 16:
        off = n * 0.11
        disc(d, c - off, c - off, n * R_SHINE, SHINE)
    return im.resize((size, size), Image.Resampling.BOX)


def main():
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "DriverFacecam.ico"
    frames = [draw(s) for s in SIZES]
    frames[-1].save(out, format="ICO", sizes=[f.size for f in frames], append_images=frames[:-1])
    print(f"icone ecrite : {out}")


if __name__ == "__main__":
    main()
