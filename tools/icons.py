"""Dessine les icones de l'appli (Pillow) : python3 tools/icons.py [dossier]

Dans le dossier (par defaut la racine du depot) :
- DriverFacecam.ico : objectif de camera stylise sur une tuile sombre, en 16, 24, 32, 48 et 256 px. Bague
  claire, verre sombre, iris bleu et un reflet ; le reflet disparait en 16 px, ou il ne serait qu'un point flou.
- tray-dark.ico / tray-light.ico : zone de notification, barre des taches sombre / claire : camera video
  monochrome (boitier et objectif), en 16, 20, 24 et 32 px, au pixel pres.
- tray-dark-update.ico / tray-light-update.ico : les memes avec le point rouge d'une mise a jour.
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


WHITE = (255, 255, 255, 255)    # barre des taches sombre
INK = (27, 27, 26, 255)         # barre des taches claire
RED = (229, 72, 77, 255)        # #E5484D : point de mise a jour, comme DriverSD-Neo
TRAY_SIZES = (16, 20, 24, 32)
# Camera au pixel pres : boitier (x0, y0, x1, y1, rayon), objectif (x0, x1, demi-hauteur a x0, a x1), en px
TRAY = {16: ((1, 4, 10, 12, 2), (11, 15, 1, 4)),
        20: ((1, 5, 13, 15, 2), (14, 19, 1, 5)),
        24: ((1, 6, 15, 18, 3), (16, 23, 2, 6)),
        32: ((2, 8, 21, 24, 4), (22, 30, 2, 8))}


def draw_tray(size, color, dot=False):
    (bx0, by0, bx1, by1, br), (lx0, lx1, h0, h1) = TRAY[size]
    n = size * SS
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([bx0 * SS, by0 * SS, bx1 * SS - 1, by1 * SS - 1], radius=br * SS, fill=color)
    cy = (by0 + by1) / 2 * SS
    d.polygon([(lx0 * SS, cy - h0 * SS), (lx1 * SS, cy - h1 * SS), (lx1 * SS, cy + h1 * SS), (lx0 * SS, cy + h0 * SS)],
              fill=color)
    if dot:   # point rouge en haut a droite, detoure d'un anneau transparent
        r = n * 0.2
        cx, cyd = n - r, r
        ring = r + max(1, size // 16) * SS
        mask = Image.new("L", im.size, 0)
        ImageDraw.Draw(mask).ellipse([cx - ring, cyd - ring, cx + ring, cyd + ring], fill=255)
        im.paste((0, 0, 0, 0), (0, 0), mask)
        ImageDraw.Draw(im).ellipse([cx - r, cyd - r, cx + r, cyd + r], fill=RED)
    return im.resize((size, size), Image.Resampling.BOX)


def save_ico(path, frames):
    frames[-1].save(path, format="ICO", sizes=[f.size for f in frames], append_images=frames[:-1])
    print(f"icone ecrite : {path}")


def main():
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT
    save_ico(out / "DriverFacecam.ico", [draw(s) for s in SIZES])
    for name, color in (("dark", WHITE), ("light", INK)):
        save_ico(out / f"tray-{name}.ico", [draw_tray(s, color) for s in TRAY_SIZES])
        save_ico(out / f"tray-{name}-update.ico", [draw_tray(s, color, True) for s in TRAY_SIZES])


if __name__ == "__main__":
    main()
