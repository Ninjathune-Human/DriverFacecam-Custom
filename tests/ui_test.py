"""Tests de la page de reglage (ui/index.html) dans Chrome, avec le pont simule.

Lancer : python3 tests/ui_test.py  (Playwright + Chrome installes)
"""
import copy
import pathlib
import sys

from playwright.sync_api import sync_playwright

ROOT = pathlib.Path(__file__).resolve().parent.parent
PAGE = ROOT / "ui" / "index.html"
echecs = []
LONG = "La cam\u00e9ra ne r\u00e9pond pas : v\u00e9rifie le c\u00e2ble USB, ferme les autres applications qui utilisent la Facecam, puis r\u00e9essaie dans quelques secondes"
LONG_T = LONG

BASE = {"t": "etat", "statut": "active", "flux": False, "version": "1.0.12",
        "image": {"auto": False, "kelvin": 5600, "teinte": 0, "luminosite": 128, "contraste": 5},
        "ips": 60, "lissage": 60, "masquage": True, "pixels": 54, "relance": True, "op": None, "maj": None,
        "recherche": {"en_cours": False, "texte": ""}}
MAJ = {"version": "1.0.13", "libelle": "Mettre \u00e0 jour vers v1.0.13", "actif": True}
TELECH = {"version": "1.0.13", "libelle": "T\u00e9l\u00e9chargement\u2026 42\u00a0%", "actif": False}


def check(cond, msg):
    if not cond:
        echecs.append(msg)
        print("ECHEC :", msg)


def etat(**kw):
    e = copy.deepcopy(BASE)
    img = kw.pop("image", None)
    if img:
        e["image"].update(img)
    e.update(kw)
    return e


def op(typ, et, message=None, **kw):
    o = {"type": typ, "etat": et}
    if message is not None:
        o["message"] = message
    return etat(op=o, **kw)


def run(browser, touch):
    ctx = browser.new_context(viewport={"width": 480, "height": 680}, has_touch=touch, is_mobile=False)
    page = ctx.new_page()
    errors = []
    page.on("console", lambda m: errors.append(m.text) if m.type == "error" else None)
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.goto(PAGE.as_uri())
    page.wait_for_selector("#proposer")
    mode = "tactile" if touch else "souris"

    def sent():
        return page.evaluate("window.__sent")

    def last():
        s = sent()
        return s[-1] if s else None

    def recv(m):
        page.evaluate("m => window.__recv(m)", m)

    def visible(sel):
        loc = page.locator(sel)
        return any(loc.nth(i).is_visible() for i in range(loc.count()))

    def box(sel):
        return page.locator(sel).first.bounding_box()

    def set_range(sel, v):
        page.evaluate("""([s, v]) => { const r = document.querySelector(s); r.value = v;
            r.dispatchEvent(new Event('input', { bubbles: true })); r.dispatchEvent(new Event('change', { bubbles: true })); }""",
                      [sel, v])

    def confirmer():
        page.click("dialog[open] #dlg-oui")

    def principaux():
        return page.evaluate("""() => [...document.querySelectorAll('.btn[data-variant=principal], .btn:not([data-variant])')]
            .filter(b => b.checkVisibility({ visibilityProperty: true })).map(b => b.id)""")

    # chargement : le pont simule recoit "pret", l'etat de demonstration est affiche
    check(sent()[:1] == [{"t": "pret"}], f"{mode} : pret au chargement : {sent()[:1]}")
    page.evaluate("window.__mock = false")   # le pont simule ne repond plus : les etats viennent du test
    check(page.locator("header").inner_text().startswith("DriverFacecam"), "en-tete DriverFacecam")
    check(visible("text=Facecam corrig\u00e9e active"), "etat de demonstration : active")

    # hauteur des boutons (cahier, 2.3) et zone de toucher des interrupteurs
    h = box("#proposer")["height"]
    check(h == (44 if touch else 36), f"{mode} : hauteur de bouton {h}")
    for sw in ("#auto", "#masquage"):
        b = box(sw)
        x, y = b["x"] + b["width"] / 2, b["y"] + b["height"] / 2
        hit = page.evaluate(f"(() => {{ const e = document.elementFromPoint({x}, {y - 21}); return !!(e && e.closest('{sw}')); }})()")
        check(hit, f"{mode} : zone de toucher de {sw} >= 44 px")

    if touch:
        # double toucher sur la teinte : retour a 0 ; un seul toucher ne remet pas a 0
        cdp = ctx.new_cdp_session(page)

        def tap(x, y):
            cdp.send("Input.dispatchTouchEvent", {"type": "touchStart", "touchPoints": [{"x": x, "y": y}]})
            cdp.send("Input.dispatchTouchEvent", {"type": "touchEnd", "touchPoints": []})

        set_range("#teinte", 30)
        page.wait_for_timeout(400)
        tb = box("#teinte")
        tx, ty = tb["x"] + tb["width"] * 0.75, tb["y"] + tb["height"] / 2
        tap(tx, ty)
        page.wait_for_timeout(450)
        check(page.eval_on_selector("#teinte", "e => e.value") != "0", "tactile : un toucher ne remet pas la teinte a 0")
        tap(tx, ty)
        page.wait_for_timeout(80)
        tap(tx, ty)
        page.wait_for_timeout(250)
        check(page.eval_on_selector("#teinte", "e => e.value") == "0", "tactile : double toucher remet la teinte a 0")
        check(last().get("t") == "image" and last().get("teinte") == 0, f"tactile : teinte 0 envoyee : {last()}")
        check(page.locator("#desinstaller").count() == 0, "tactile : pas de Desinstaller")
        for rg in ("#kelvin", "#teinte", "#luminosite", "#contraste", "#lissage"):
            hr = box(rg)["height"]
            check(hr >= 44, f"tactile : hauteur du curseur {rg} {hr}")
        ctx.close()
        return errors

    # etats de la camera
    recv(etat(statut="absente"))
    check(visible("text=Facecam absente"), "Facecam absente")
    recv(etat(statut="gelee", relance=False))
    check(visible("text=Facecam gel\u00e9e") and visible("text=d\u00e9branche-la et rebranche-la"), "gelee, relance impossible")
    recv(etat(statut="gelee", relance=True))
    check(visible("text=Facecam gel\u00e9e") and not visible("text=d\u00e9branche-la"), "gelee, relance automatique")
    recv(etat())

    # bornes des curseurs
    def bornes(sel):
        loc = page.locator(sel)
        return (loc.get_attribute("min"), loc.get_attribute("max"), loc.get_attribute("step"))
    check(bornes("#kelvin") == ("2800", "12500", "100"), f"kelvin : {bornes('#kelvin')}")
    check(bornes("#teinte") == ("-100", "100", "1"), f"teinte : {bornes('#teinte')}")
    check(bornes("#luminosite")[:2] == ("0", "255"), f"luminosite : {bornes('#luminosite')}")
    check(bornes("#contraste")[:2] == ("0", "10"), f"contraste : {bornes('#contraste')}")
    check(bornes("#lissage")[:2] == ("0", "100"), f"lissage : {bornes('#lissage')}")
    check(page.locator("#kelvin-v").inner_text() == "5600 K", f"valeur en K : {page.locator('#kelvin-v').inner_text()}")

    # message image : toutes les valeurs, teinte comprise
    set_range("#luminosite", 140)
    check(last() == {"t": "image", "auto": False, "kelvin": 5600, "teinte": 0, "luminosite": 140, "contraste": 5},
          f"image : {last()}")

    # cadence : pendant le glisse au plus toutes les 150 ms, puis au lacher
    page.wait_for_timeout(200)
    n = len(sent())
    page.evaluate("""() => { const r = document.querySelector('#contraste');
        for (const v of [6, 7, 8, 9, 8, 7]) { r.value = v; r.dispatchEvent(new Event('input', { bubbles: true })); } }""")
    pendant = [m for m in sent()[n:] if m["t"] == "image"]
    check(len(pendant) == 1 and pendant[0]["contraste"] == 6, f"cadence : un seul envoi immediat : {pendant}")
    page.wait_for_timeout(220)
    pendant = [m for m in sent()[n:] if m["t"] == "image"]
    check(len(pendant) == 2 and pendant[-1]["contraste"] == 7, f"cadence : envoi differe avec la derniere valeur : {pendant}")
    page.evaluate("() => document.querySelector('#contraste').dispatchEvent(new Event('change', { bubbles: true }))")
    check(last() == {"t": "image", "auto": False, "kelvin": 5600, "teinte": 0, "luminosite": 140, "contraste": 7},
          f"au lacher : {last()}")

    # teinte : comprise dans image, double-clic : retour a 0
    set_range("#teinte", 30)
    check(last().get("teinte") == 30 and last().get("t") == "image", f"teinte 30 : {last()}")
    check(page.locator("#teinte-v").inner_text() == "+30", f"valeur de teinte : {page.locator('#teinte-v').inner_text()}")
    page.dblclick("#teinte")
    check(page.eval_on_selector("#teinte", "e => e.value") == "0", "double-clic : teinte a 0")
    check(last().get("t") == "image" and last().get("teinte") == 0, f"double-clic envoie teinte 0 : {last()}")
    check(page.locator("#teinte-v").inner_text() == "0", "valeur de teinte 0")

    # images/s
    check(page.get_attribute('[data-ips="60"]', "aria-pressed") == "true", "60 images/s par defaut")
    check(page.get_attribute('[data-ips="30"]', "aria-pressed") == "false", "30 non presse")
    check(visible("text=Pris en compte \u00e0 la prochaine ouverture de la cam\u00e9ra"), "ligne discrete images/s")
    s30 = box('[data-ips="30"]')
    hit = page.evaluate(f"document.elementFromPoint({s30['x'] + s30['width'] - 2}, {s30['y'] + s30['height'] / 2}).closest('.btn').dataset.ips")
    check(hit == "30", f"le bord droit de 30 reste sur 30 : {hit}")
    page.click('[data-ips="30"]')
    check(last() == {"t": "ips", "valeur": 30}, f"ips 30 : {last()}")
    recv(etat(ips=30))
    check(page.get_attribute('[data-ips="30"]', "aria-pressed") == "true", "etat : 30 presse")
    check(page.get_attribute('[data-ips="60"]', "aria-pressed") == "false", "etat : 60 non presse")
    page.click('[data-ips="60"]')
    check(last() == {"t": "ips", "valeur": 60}, f"ips 60 : {last()}")
    recv(etat())

    # Auto
    page.click("#auto")
    check(page.locator("#kelvin").is_disabled() and last().get("auto") is True, f"Auto : {last()}")
    check(page.get_attribute("#auto", "aria-checked") == "true", "Auto coche")
    page.click("#auto")
    check(not page.locator("#kelvin").is_disabled() and last().get("auto") is False, f"Auto coupe : {last()}")
    recv(etat())

    # un seul bouton principal
    check(principaux() == ["proposer"], f"un seul principal : {principaux()}")

    # Reinitialiser : secondaire, a gauche de Proposer une correction
    r = box("#reinitialiser")
    b = box("#proposer")
    check(page.get_attribute("#reinitialiser", "data-variant") == "secondaire", "Reinitialiser secondaire")
    check(r["x"] + r["width"] <= b["x"] - 8 and abs(r["y"] - b["y"]) < 0.5, f"Reinitialiser a gauche : {r} {b}")
    page.click("#reinitialiser")
    check(last() == {"t": "reinitialiser"}, f"reinitialiser : {last()}")
    recv(etat(image={"auto": True, "luminosite": 128, "contraste": 3, "teinte": 0}))
    check(page.locator("#kelvin").is_disabled() and page.eval_on_selector("#contraste", "e => e.value") == "3",
          "etat reinitialise affiche")
    recv(etat())

    # proposer une correction
    set_range("#teinte", 30)
    page.click("#proposer")
    check(last() == {"t": "proposer"}, f"proposer : {last()}")
    recv(op("proposer", "en_cours"))
    check(page.get_attribute("#proposer", "aria-busy") == "true", "proposer occupe")
    check(abs(box("#proposer")["width"] - b["width"]) < 0.5, "largeur constante en chargement")
    n = len(sent())
    page.click("#proposer", force=True)
    check(len(sent()) == n, "clic ignore pendant l'analyse")
    page.evaluate("document.querySelector('#proposer').focus()")
    recv(op("proposer", "fini", "Proposition : 5600 K, luminosit\u00e9 132, contraste 6",
            image={"luminosite": 132, "contraste": 6, "teinte": 0}))
    check(page.evaluate("document.activeElement.id") == "garder", "le focus passe a Garder")
    check(page.get_attribute("#proposer", "aria-hidden") == "true" and page.get_attribute("#garder", "aria-hidden") is None,
          "aria-hidden=true sur le bouton cache")
    g = box("#garder")
    check(page.locator("#garder").is_visible() and not page.locator("#proposer").is_visible(), "Garder remplace Proposer")
    check(all(abs(g[k] - b[k]) < 0.5 for k in ("x", "y", "width", "height")), f"Garder a la meme place : {g} {b}")
    check(visible("#annuler") and visible("text=Proposition : 5600 K"), "Annuler et message visibles")
    a = box("#annuler")
    check(a["x"] + a["width"] <= g["x"] - 8 and a["x"] >= r["x"] + r["width"] + 8, f"Annuler entre les deux : {a}")
    check(all(abs(box("#reinitialiser")[k] - r[k]) < 0.5 for k in ("x", "y")), "Reinitialiser ne bouge pas")
    check(page.eval_on_selector("#luminosite", "e => e.value") == "132", "curseurs sur les valeurs proposees")
    check(page.eval_on_selector("#teinte", "e => e.value") == "30", "la teinte garde sa valeur")
    check(principaux() == ["garder"], f"un seul principal pendant la proposition : {principaux()}")
    page.click("#annuler")
    check(last() == {"t": "annuler"}, f"annuler : {last()}")
    recv(op("proposer", "fini", "Proposition : 5600 K, luminosit\u00e9 132, contraste 6", image={"luminosite": 132}))
    page.click("#garder")
    check(last() == {"t": "garder"}, f"garder : {last()}")
    recv(etat(image={"luminosite": 132}))
    check(page.evaluate("document.activeElement.id") == "proposer", "le focus revient a Proposer")
    check(page.locator("#proposer").is_visible() and not visible("#annuler"), "retour a Proposer apres Garder")
    check(page.locator("#msg-image").inner_text() == "", "message de proposition efface apres Garder")
    recv(op("proposer", "en_cours"))
    recv(op("proposer", "echec", "La cam\u00e9ra ne r\u00e9pond pas"))
    check(page.locator("#proposer").is_visible() and page.get_attribute("#proposer", "aria-busy") != "true",
          "echec : bouton retabli")
    check(visible("text=La cam\u00e9ra ne r\u00e9pond pas"), "echec : message")
    check(all(abs(box("#proposer")[k] - b[k]) < 0.5 for k in ("x", "y")), "Proposer ne bouge pas")
    # teinte de l'etat appliquee apres un echec
    recv(op("proposer", "echec", "La cam\u00e9ra ne r\u00e9pond pas", image={"teinte": -20}))
    check(page.eval_on_selector("#teinte", "e => e.value") == "-20", "teinte de l'etat appliquee apres un echec")
    recv(etat())
    # un message long ne deplace aucune commande
    av = {s: box(s) for s in ("#reinitialiser", "#proposer", "#etalonner", "#lissage", "[aria-controls=section-correction]")}
    recv(op("proposer", "echec", LONG))
    check(page.get_attribute("#msg-image", "title") == LONG_T,
          "message long : texte complet en infobulle")
    for s_, b0 in av.items():
        check(abs(box(s_)["y"] - b0["y"]) < 0.5, f"message long (image) : {s_} ne bouge pas")
    recv(op("etalonner", "echec", LONG))
    check(page.get_attribute("#msg-correction", "title") == LONG_T, "message long de correction : infobulle")
    for s_, b0 in av.items():
        check(abs(box(s_)["y"] - b0["y"]) < 0.5, f"message long (correction) : {s_} ne bouge pas")
    recv(etat())

    # correction : masquage, etalonnage, lissage
    check(visible("text=54") and visible("text=r\u00e9f\u00e9rence zoom 100 %"), "pixels chauds et zoom de reference")
    page.click("#masquage")
    check(last() == {"t": "masquage", "actif": False}, f"masquage : {last()}")
    check(page.get_attribute("#masquage", "aria-checked") == "false", "masquage coupe")
    recv(etat())
    n = len(sent())
    page.click("#etalonner")
    check(visible("text=Couvre l'objectif"), "confirmation de l'etalonnage")
    check(len(sent()) == n, "rien d'envoye avant la confirmation")
    confirmer()
    check(last() == {"t": "etalonner"}, f"etalonner : {last()}")
    recv(op("etalonner", "en_cours"))
    check(page.get_attribute("#etalonner", "aria-busy") == "true", "etalonner occupe")
    recv(op("etalonner", "fini", "54 pixels chauds trouv\u00e9s"))
    check(visible("text=54 pixels chauds trouv\u00e9s"), "fin de l'etalonnage")
    recv(etat())
    set_range("#lissage", 40)
    check(last() == {"t": "lissage", "force": 40}, f"lissage : {last()}")

    # sections repliables
    page.click("[aria-controls=section-image]")
    check(page.get_attribute("[aria-controls=section-image]", "aria-expanded") == "false", "section Image repliee")
    check(not page.locator("#section-image").is_visible(), "contenu de la section Image cache")
    page.click("[aria-controls=section-image]")
    check(page.get_attribute("[aria-controls=section-image]", "aria-expanded") == "true", "section Image depliee")
    page.click("[aria-controls=section-correction]")
    check(page.get_attribute("[aria-controls=section-correction]", "aria-expanded") == "false", "section Correction repliee")
    page.click("[aria-controls=section-correction]")
    check(page.locator(".sec-t .chevron").count() == 2, "chevrons sur les deux sections")

    # pied : version, mise a jour ; pas de desinstallation dans la page
    check(page.get_attribute("header .state", "title") == "R\u00e9glages r\u00e9appliqu\u00e9s \u00e0 chaque branchement",
          "explication en infobulle de l'etat")
    # pied sur la grille des sections : version dans la colonne des libelles, recherche comme Etalonner
    check(abs(box("#version")["x"] - box("text=Pixels chauds")["x"]) < 0.5, "version alignee sur les libelles")
    check(abs(box("#rechercher")["x"] - box("#etalonner")["x"]) < 0.5, "recherche alignee sur Etalonner")
    check(abs(box("#rechercher")["height"] - box("#etalonner")["height"]) < 0.5, "recherche de la taille d'Etalonner")
    # hierarchie : titres de section 18 px, libelles en couleur secondaire
    check(page.evaluate("getComputedStyle(document.querySelector('.sec-t')).fontSize") == "18px", "titre de section 18 px")
    check(page.evaluate("getComputedStyle(document.querySelector('.r > .l')).color")
          != page.evaluate("getComputedStyle(document.querySelector('.sec-t')).color"), "libelles en retrait des titres")
    check(not visible("text=Mettre \u00e0 jour"),
          "pied sans mise a jour")
    check(visible("text=1.0.12"), "version")
    check("\u00b7" not in page.inner_text("footer"), "pied sans point median")
    check(page.locator("#desinstaller").count() == 0 and not visible("text=D\u00e9sinstaller"), "pas de Desinstaller")
    check(visible("text=Rechercher une mise \u00e0 jour"), "bouton de recherche")
    rech = box("#rechercher")
    recv(etat(maj=MAJ, flux=False))
    check(visible("text=Mettre \u00e0 jour vers v1.0.13"), "ligne de mise a jour")
    check(abs(box("#etalonner")["y"] - av["#etalonner"]["y"]) < 0.5, "la mise a jour ne deplace pas les commandes")
    check(box("#rechercher") == rech, "la ligne de mise a jour ne deplace pas la recherche")
    largeur = box("#maj")["width"]
    page.click("#maj")
    check(last() == {"t": "maj"} and page.locator("dialog[open]").count() == 0, f"maj sans flux : {last()}")
    # pendant le telechargement : avancement, commande inactive, meme largeur
    recv(etat(maj=TELECH))
    check(visible("text=T\u00e9l\u00e9chargement\u2026 42\u00a0%"), "avancement du telechargement")
    check(page.get_attribute("#maj", "aria-disabled") == "true", "maj inactive pendant le telechargement")
    check(abs(box("#maj")["width"] - largeur) < 0.5, "largeur de la ligne de mise a jour inchangee")
    n = len(sent())
    page.click("#maj", force=True)
    check(len(sent()) == n, "maj inactive : rien n'est envoye")
    recv(etat(maj=dict(TELECH, libelle="Installation\u2026")))
    check(visible("text=Installation\u2026"), "installation")
    # recherche a la main : envoi, occupee, resultat a cote du bouton
    recv(etat())
    page.click("#rechercher")
    check(last() == {"t": "rechercher"}, f"rechercher : {last()}")
    recv(etat(recherche={"en_cours": True, "texte": ""}))
    check(page.get_attribute("#rechercher", "aria-busy") == "true", "recherche en cours")
    check(abs(box("#rechercher")["width"] - rech["width"]) < 0.5, "largeur de la recherche inchangee")
    recv(etat(recherche={"en_cours": False, "texte": "DriverFacecam est \u00e0 jour."}))
    check(page.get_attribute("#rechercher", "aria-busy") is None and visible("text=DriverFacecam est \u00e0 jour."),
          "resultat de la recherche")
    check(box("#rechercher") == rech, "le resultat ne deplace pas la recherche")
    recv(etat(maj=MAJ, flux=True))
    n = len(sent())
    page.click("#maj")
    check(visible("text=L'image de Facecam corrig\u00e9e sera coup\u00e9e quelques secondes"), "confirmation maj pendant le flux")
    check(len(sent()) == n, "maj : rien avant la confirmation")
    confirmer()
    check(last() == {"t": "maj"}, f"maj confirme : {last()}")
    recv(etat())
    # confirmation annulee : rien n'est envoye
    n = len(sent())
    page.click("#etalonner")
    check(page.locator("dialog[open]").count() == 1, "confirmation ouverte")
    page.click("dialog[open] #dlg-non")
    check(len(sent()) == n and page.locator("dialog[open]").count() == 0, "confirmation annulee")
    check("desinstaller" not in PAGE.read_text(encoding="utf-8"), "aucun message desinstaller dans la page")

    # clavier : fleche sur un curseur, Espace sur un interrupteur
    page.focus("#luminosite")
    page.keyboard.press("ArrowRight")
    page.wait_for_timeout(200)
    check(last().get("t") == "image" and last().get("luminosite") == 129, f"clavier sur la luminosite : {last()}")
    page.focus("#masquage")
    page.keyboard.press("Space")
    check(last() == {"t": "masquage", "actif": False}, f"clavier sur le masquage : {last()}")

    # textes : pas de tiret cadratin
    html = PAGE.read_text(encoding="utf-8")
    check("\u2014" not in html, "aucun tiret cadratin")

    ctx.close()
    return errors


def hauteur_fenetre(browser, echelle=1, marge=0):
    """La page envoie la hauteur de son contenu et sa hauteur visible ; l'hote (simule) regle la fenetre au
    rapport des deux, en une ou deux passes : plus d'ascenseur, quelles que soient l'echelle et les marges."""
    ctx = browser.new_context(viewport={"width": 480, "height": 500}, device_scale_factor=echelle)
    page = ctx.new_page()
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.goto(PAGE.as_uri())
    if marge:
        page.add_style_tag(content=f"main > section {{ margin-bottom: {marge}px; }}")
    page.wait_for_selector("#proposer")
    nom = f"echelle {echelle}, marge {marge}"

    def hote(minimum=0):
        """Applique les messages en attente comme ui_hauteur (borne basse minimum, comme ptMinTrackSize) ; rend le
        nombre de messages recus."""
        recus = 0
        for _ in range(6):
            page.wait_for_timeout(150)
            msgs = page.evaluate("window.__hauteurs.splice(0)")
            if not msgs:
                break
            recus += len(msgs)
            m = msgs[-1]
            vue = page.viewport_size["height"]
            voulue = max(minimum, -(-vue * m["px"] // m["vue"]))
            if voulue != vue:
                page.set_viewport_size({"width": 480, "height": voulue})
        page.wait_for_timeout(600)                       # la seconde passe a expire
        return recus + len(page.evaluate("window.__hauteurs.splice(0)"))

    def sans_ascenseur():
        return page.evaluate("(() => { const m = document.querySelector('main'); return m.scrollHeight <= m.clientHeight; })()")

    # gouttiere reservee : bord droit des sections aligne sur l'en-tete
    ecart = page.evaluate("""(() => { const v = document.getElementById('kelvin-v').getBoundingClientRect().right;
        const e = document.querySelector('header .state').getBoundingClientRect().right; return Math.abs(v - e); })()""")
    check(ecart < 1, f"{nom} : colonne de droite alignee sur l'en-tete (ecart {ecart})")
    passes = hote()
    check(1 <= passes <= 2 and sans_ascenseur(), f"{nom} : aucun ascenseur apres {passes} passe(s)")
    h = page.viewport_size["height"]
    check(h > 500, f"{nom} : fenetre agrandie ({h})")
    # redimensionnement a la main : jamais defait
    for autre in (h + 150, h - 100):
        page.set_viewport_size({"width": 480, "height": autre})
        page.wait_for_timeout(700)
        check(page.evaluate("window.__hauteurs.splice(0)") == [], f"{nom} : redimensionnement a la main garde ({autre})")
    page.set_viewport_size({"width": 480, "height": h})
    page.wait_for_timeout(200)
    page.evaluate("window.__hauteurs.splice(0)")
    page.evaluate("m => window.__recv(m)", etat(maj=MAJ))
    hote()
    check(sans_ascenseur() and page.viewport_size["height"] > h, f"{nom} : ligne de mise a jour sans ascenseur")
    plus = page.viewport_size["height"]
    page.click("[aria-controls=section-image]")
    hote()
    check(page.viewport_size["height"] < plus, f"{nom} : section repliee, fenetre plus basse")
    # hauteur bornee par l'hote (minimum 560) : deux messages au plus, puis plus rien, meme apres un agrandissement
    page.click("[aria-controls=section-correction]")
    recus = hote(minimum=560)
    check(1 <= recus <= 2 and page.viewport_size["height"] == 560, f"{nom} : hauteur bornee, {recus} message(s)")
    page.set_viewport_size({"width": 480, "height": 700})
    page.wait_for_timeout(700)
    check(page.evaluate("window.__hauteurs.splice(0)") == [], f"{nom} : hauteur bornee, aucune boucle")
    check(page.evaluate("window.__sent").count({"t": "hauteur"}) == 0, "hauteur hors de la liste des envois")
    ctx.close()
    return errors


def premier_etat(browser):
    """Dans WebView2 (pont factice) : le premier etat applique la teinte meme pendant une proposition."""
    ctx = browser.new_context(viewport={"width": 480, "height": 680})
    ctx.add_init_script("""window.chrome = { webview: { _h: null, out: [],
        postMessage(m) { this.out.push(m); }, addEventListener(t, f) { this._h = f; } } };""")
    page = ctx.new_page()
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.goto(PAGE.as_uri())
    page.wait_for_selector("#proposer")
    out = page.evaluate("window.chrome.webview.out")
    check([m for m in out if m.get("t") != "hauteur"] == [{"t": "pret"}], f"webview : pret envoye a l'exe : {out}")
    page.wait_for_timeout(200)
    check(any(m.get("t") == "hauteur" and m.get("px", 0) > 0 for m in page.evaluate("window.chrome.webview.out")),
          "webview : hauteur envoyee a l'exe")
    send = lambda m: page.evaluate("m => window.chrome.webview._h({ data: m })", m)
    send(op("proposer", "en_cours", image={"teinte": 40}))
    check(page.eval_on_selector("#teinte", "e => e.value") == "40", "premier etat pendant une proposition : teinte appliquee")
    send(op("proposer", "en_cours", image={"teinte": 0}))
    check(page.eval_on_selector("#teinte", "e => e.value") == "40", "etats suivants pendant la proposition : teinte gardee")
    ctx.close()
    return errors


with sync_playwright() as p:
    # vrais ascenseurs, qui prennent de la place, comme dans WebView2
    browser = p.chromium.launch(channel="chrome", headless=True, ignore_default_args=["--hide-scrollbars"])
    errs = (run(browser, False) + run(browser, True) + premier_etat(browser) + hauteur_fenetre(browser)
            + hauteur_fenetre(browser, 1.25, 12))
    browser.close()

check(errs == [], f"erreurs console : {errs}")
print("ui_test :", "ECHEC" if echecs else "OK")
sys.exit(1 if echecs else 0)
