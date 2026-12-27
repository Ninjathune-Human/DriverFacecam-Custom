"""Inclut Instrument Sans (OFL) dans ui/index.html, reduite aux caracteres latins et francais.

Usage : python3 tools/fonts.py CHEMIN_DU_DEPOT_instrument-sans [PAGE...]
(depot : https://github.com/Instrument/instrument-sans ; PAGE : ui/index.html par defaut, index.html pour la page)
Remplace le contenu de <style id="fonts">...</style> par deux @font-face (400 et 600) en woff2 base64.
"""
import base64
import io
import pathlib
import re
import sys

from fontTools import subset
from fontTools.ttLib import TTFont

ROOT = pathlib.Path(__file__).resolve().parent.parent
PAGE = ROOT / "ui" / "index.html"
UNICODES = "U+0020-007E,U+00A0-00FF,U+0152-0153,U+0178,U+02C6,U+02DC,U+2013-2014,U+2018-201E,U+2022,U+2026,U+2039-203A,U+20AC,U+2190-2193,U+2212"


def woff2_subset(path):
    opts = subset.Options()
    opts.flavor = "woff2"
    opts.layout_features = ["kern", "liga", "calt", "tnum", "case"]
    opts.name_IDs = [1, 2]
    font = TTFont(path)
    sub = subset.Subsetter(opts)
    sub.populate(unicodes=subset.parse_unicodes(UNICODES))
    sub.subset(font)
    out = io.BytesIO()
    font.flavor = "woff2"
    font.save(out)
    return out.getvalue()


def main():
    src = pathlib.Path(sys.argv[1]) / "fonts" / "webfonts"
    faces = []
    for weight, name in ((400, "InstrumentSans-Regular.woff2"), (600, "InstrumentSans-SemiBold.woff2")):
        data = woff2_subset(src / name)
        b64 = base64.b64encode(data).decode()
        faces.append("@font-face{font-family:\"Instrument Sans\";font-style:normal;font-weight:%d;font-display:block;"
                     "src:url(data:font/woff2;base64,%s) format(\"woff2\");}" % (weight, b64))
        print(f"{name} : {len(data)} octets")
    pages = [ROOT / a for a in sys.argv[2:]] or [PAGE]
    for page in pages:
        html = page.read_text(encoding="utf-8")
        html, n = re.subn(r'<style id="fonts">.*?</style>',
                          lambda m: '<style id="fonts">/* Instrument Sans, SIL Open Font License 1.1 */' + "".join(faces) + "</style>",
                          html, count=1, flags=re.S)
        if n != 1:
            sys.exit(f"balise <style id=\"fonts\"> introuvable dans {page.name}")
        page.write_text(html, encoding="utf-8")


if __name__ == "__main__":
    main()
