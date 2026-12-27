"""Dessine banner.png (1280 x 640) : titre, accroche et la Facecam, dans le style de la page.

Usage : python3 tools/banner.py CHEMIN_DU_DEPOT_instrument-sans
(depot : https://github.com/Instrument/instrument-sans, polices fonts/ttf)
Dessin au double de la taille puis reduction, pour des bords lisses (Pillow ne lisse pas les formes).
"""
import pathlib
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "banner.png"
W, H, S = 1280, 640, 2  # taille finale, facteur de sur-echantillonnage

PAPER = (242, 241, 238)
INK = (27, 27, 26)
MUTED = (95, 93, 88)
LINE = (214, 211, 205)
DEVICE = (30, 30, 31)
RING = (58, 58, 61)
GLASS = (14, 14, 15)
OK = (46, 125, 79)
PANEL = (255, 255, 255)


def main():
    fonts = pathlib.Path(sys.argv[1]) / "fonts" / "ttf"
    semi = lambda px: ImageFont.truetype(str(fonts / "InstrumentSans-SemiBold.ttf"), px * S)
    reg = lambda px: ImageFont.truetype(str(fonts / "InstrumentSans-Regular.ttf"), px * S)

    img = Image.new("RGB", (W * S, H * S), PAPER)
    d = ImageDraw.Draw(img)
    s = lambda *v: [x * S for x in v]

    # Titre et accroche
    x0 = 88
    title = semi(82)
    d.text(s(x0, 162), "DriverFacecam", font=title, fill=INK)
    d.text(s(x0, 244), "Custom", font=title, fill=INK)
    lead = reg(30)
    for i, line in enumerate(("La Facecam d'Elgato sans", "Elgato Studio : sans pixels", "chauds, sans fourmillement.")):
        d.text(s(x0, 378 + i * 42), line, font=lead, fill=MUTED)

    # La Facecam vue de face : corps arrondi, objectif en anneaux, voyant
    cx, cy = 1000, 270
    bw, bh = 336, 196
    d.rounded_rectangle(s(cx - bw / 2, cy - bh / 2, cx + bw / 2, cy + bh / 2), radius=56 * S, fill=DEVICE)
    for r, col in ((78, RING), (72, DEVICE), (58, RING), (52, GLASS)):
        d.ellipse(s(cx - r, cy - r, cx + r, cy + r), fill=col)
    d.ellipse(s(cx - 24, cy - 30, cx - 10, cy - 16), fill=(70, 70, 74))  # reflet
    d.ellipse(s(cx + bw / 2 - 40, cy - bh / 2 + 28, cx + bw / 2 - 30, cy - bh / 2 + 38), fill=(70, 70, 74))

    # Pied et pince
    d.rounded_rectangle(s(cx - 30, cy + bh / 2, cx + 30, cy + bh / 2 + 22), radius=6 * S, fill=DEVICE)
    d.rounded_rectangle(s(cx - 90, cy + bh / 2 + 22, cx + 90, cy + bh / 2 + 34), radius=6 * S, fill=DEVICE)

    # Etat, comme dans la fenetre : point vert et « Facecam corrigée »
    label = reg(24)
    text = "Facecam corrigée"
    tw = d.textlength(text, font=label) / S
    pw, ph = 28 + 10 + 14 + tw + 22, 52
    px, py = cx - pw / 2, 470
    d.rounded_rectangle(s(px, py, px + pw, py + ph), radius=15 * S, fill=PANEL, outline=LINE, width=int(1.5 * S))
    d.ellipse(s(px + 22, py + ph / 2 - 5, px + 32, py + ph / 2 + 5), fill=OK)
    d.text(s(px + 46, py + ph / 2), text, font=label, fill=INK, anchor="lm")

    img.resize((W, H), Image.LANCZOS).save(OUT)
    print(f"{OUT.name} : {OUT.stat().st_size} octets")


if __name__ == "__main__":
    main()
