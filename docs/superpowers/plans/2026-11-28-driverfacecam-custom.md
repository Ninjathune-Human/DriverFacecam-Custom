# DriverFacecam Custom, partie 1 : plan de réalisation

> **Pour les agents :** sous-skill requis : superpowers:subagent-driven-development (recommandé) ou superpowers:executing-plans, tâche par tâche. Les étapes utilisent des cases à cocher (`- [ ]`).

**But :** une caméra virtuelle Windows 11, « Facecam corrigée », qui enveloppe la Facecam, masque ses pixels chauds, lisse le fourmillement et règle balance des blancs, luminosité et contraste, avec une petite fenêtre de réglage ouverte à la demande et rien de résident.

**Architecture :** tout le traitement d'image et toute la logique de réglage sont écrits en C pur, sans Windows, et testés avec gcc ici puis avec MSVC en CI : masquage, zoom, lissage, étalonnage, proposition de correction, formats d'échange, chaîne d'images. Autour, deux binaires minces : `FacecamVCam.dll`, une colle COM en C++ (portée de l'essai) chargée par le service caméra, et `DriverFacecam.exe` en C (installeur, réactivation, relance, fenêtre WebView2). Le module est le seul à toucher la caméra : la fenêtre lui parle par fichiers dans `C:\ProgramData\DriverFacecam\`, et ouvre elle-même « Facecam corrigée » quand aucune application ne s'en sert.

**Technologies :** C11, C++17 pour la seule colle COM, Media Foundation (`MFCreateVirtualCamera`, source média, `IKsControl`), SetupAPI, Planificateur de tâches (COM), journal d'événements, WebView2 SDK `Microsoft.Web.WebView2` 1.0.3650.58 (`WebView2LoaderStatic.lib`), HTML, CSS et JS sans dépendance, MSVC en CI (`windows-latest`), gcc et MinGW ici, Playwright et Chrome ici pour la page. Modules repris de DriverSD-Neo Custom (`/home/claude/sdneo`, ou un clone de `Ninjathune-Human/DriverSD-Neo-Custom`) : `json.c`, `sha256.h`, `winutil.h`, `update.c`, `updater.c`, `ui.c`, `tests/check.h`, `tests/run.sh`, `build.cmd`, `release.yml`, `tools/fonts.py`.

**Conception :** `docs/superpowers/specs/2026-11-28-driverfacecam-custom-design.md`

## Contraintes globales

- Nom affiché `DriverFacecam Custom`, titre de fenêtre « DriverFacecam ». Exe `DriverFacecam.exe`, module `FacecamVCam.dll`, tous deux dans `C:\Program Files\DriverFacecam\`. Dépôt `ninjathune-human/DriverFacecam-Custom`.
- Caméra virtuelle « Facecam corrigée » : `MFVirtualCameraType_SoftwareCameraSource`, `MFVirtualCameraLifetime_System`, `MFVirtualCameraAccess_CurrentUser`, associée à la Facecam par `AddDeviceSourceInfo`. CLSID `{CCCBEE15-27EA-4B2E-AA27-F50B106C08FA}`. CLSID de l'essai, à retirer : `{5F3A9C21-7D4E-4B8A-9E61-2C8F0B47D395}`.
- Facecam : VID `0x0FD9`, PID `0x0078` (`0x0077` en USB 2, reconnue aussi pour la présence).
- Données, deux dossiers, propriétaire Administrateurs, droits posés à la création (rien d'hérité de ProgramData) ; aucun processus privilégié (module sous Service local, installeur élevé, relance SYSTEM) n'écrit dans un dossier modifiable par les utilisateurs :
  - dossier du module `C:\ProgramData\DriverFacecam\`, `D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;LS)(A;OICI;0x1200a9;;;BU)` (utilisateurs : lecture) : `journal.log` (et `.old`), `etat.json`, `pixels.txt`, écrits par le module et par l'installeur élevé ;
  - dossier des réglages `C:\ProgramData\DriverFacecam\reglages\`, `D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;BU)(A;OICI;0x1200a9;;;LS)` : `reglages.json`, `commande.json`, `journal-fenetre.log`, écrits par la fenêtre seulement ; le module ne fait qu'y lire, sans suivre de lien et en refusant un fichier qui n'est pas directement dans le dossier ;
  - une commande porte `"id"` = heure Unix en ms ; le module ne modifie jamais `commande.json` et n'exécute une commande qu'une fois (id plus récent que la dernière exécutée, datée de 15 s au plus).
- Tâches planifiées : « DriverFacecam : réactivation » (utilisateur courant, `/reactiver`) et « DriverFacecam : relance » (SYSTEM, `/relancer`). Source du journal d'événements « DriverFacecam », journal Application, événement 1 = gel.
- Windows 11 build 22621 ou plus récent, vérifié par l'installeur (sinon message et arrêt).
- Rien de résident, aucune icône dans la zone de notification. Fermer la fenêtre termine le processus.
- Pas de `.cmd` dans la chaîne d'installation (`build.cmd` ne sert qu'à la CI).
- C : MSVC `/std:c11 /W4 /WX /utf-8 /MT`, exe en `/O1`, module en `/O2`. Colle C++ : `/std:c++17 /EHs-c- /GR-`, `new (std::nothrow)`, aucune bibliothèque standard C++ : aucune exception ne peut exister, donc aucune ne traverse COM. Tout en-tête C porte `extern "C"` sous `__cplusplus`. Tests purs aussi avec `gcc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined`.
- Commentaires en français sans accents, comme DriverJBL-Q Custom et DriverSD-Neo Custom. Textes affichés en français avec accents.
- Exe de moins de 1 Mo (1 048 576 octets), DLL incluse en ressource, refusé au-delà par la CI.
- La caméra virtuelle ne propose aux applications que NV12, YUY2, UYVY et RGB32 (jamais MJPG) : code éprouvé dans `essai/src/vcam_dll.cpp` (descripteur filtré, tour 2 des vérifications).
- Fenêtre : skill `cahier-des-charges-design`, puis `apple-hig-design`. Police Instrument Sans, graisses 400 et 600. Clair ou sombre selon Windows.
- Workflow : compile et teste à chaque poussée, publie seulement depuis `main`, puis déplace le tag `deploye` sur le commit publié.
- Création du dépôt GitHub, poussée vers `main` et publication : seulement avec l'accord explicite de l'utilisateur, demandé à l'étape prévue.

**Décision du plan :** les réglages gardés sont réappliqués par le module à chaque démarrage du flux, et non par la réactivation : celle-ci n'ouvre jamais la Facecam. La conception (§7.2) a été mise à jour en ce sens après les vérifications de la tâche 1 (§5 bis), qui ont aussi supprimé le déclencheur au branchement et ajouté le filtrage des formats.

## Points de vigilance de la relecture

1. **Format ou résolution inattendus** (Teams en 1280 × 720 NV12, OBS en 1920 × 1080 YUY2, une application qui impose malgré tout un type compressé) : les pixels chauds restent masqués à toute résolution, MJPG n'est jamais proposé, et un format compressé ou inconnu passe sans être touché, sans plantage du service caméra. Tests dans les tâches 3 et 7, essai réel dans la tâche 9.
2. **Fichiers de ProgramData abîmés** (`reglages.json` tronqué ou d'un mauvais type, `pixels.txt` vide ou de 10 000 lignes, `etat.json` absent, `commande.json` resté d'une ancienne session) : module et fenêtre continuent avec les valeurs par défaut, et une vieille commande n'est jamais rejouée. Tests dans les tâches 2, 7 et 8.
3. **Facecam débranchée ou flux arrêté pendant un étalonnage ou une proposition** : l'opération finit en échec avec un message, la fenêtre ne reste pas bloquée sur « en cours », et le flux suivant repart avec les réglages gardés. Tests dans les tâches 5, 6, 7 et 11.
4. **Deux applications qui ouvrent « Facecam corrigée » coup sur coup** (aperçu Teams puis réunion, OBS qui relance sa source) : le délai de 2 s s'applique et la Facecam ne gèle pas, ou le gel est détecté et relancé. Essai réel dans la tâche 9.
5. **Mise à jour pendant qu'une application utilise la caméra, ou confirmation Windows refusée** : la fenêtre prévient avant de couper l'image, et un refus laisse l'ancienne version intacte et fonctionnelle. Essai réel dans la tâche 13.

---

### Task 1: vérifications sur le PC (§9 bis de la conception)

Ces vérifications peuvent changer la solution : rien d'autre ne commence avant leur point d'arrêt.

**Fichiers :**
- Modifier : `essai/src/setup.cpp`, `essai/src/vcam_dll.cpp`, `essai/build.sh`
- Modifier : `docs/superpowers/specs/2026-11-28-driverfacecam-custom-design.md` (nouvelle section « 5 bis. Résultats des vérifications »)

**Interfaces :**
- Produit, pour les tâches 3, 8 et 9 (consigné dans la section 5 bis) : la table zoom brut → facteur d'échelle et le centre du zoom ; la cause et la correction de l'erreur 0x80070018 à la lecture du zoom ; plage, pas et valeur par défaut de luminosité, contraste, balance des blancs et zoom ; la requête XPath de l'événement de branchement ; si `pnputil /restart-device` débloque une Facecam gelée et déclenche aussi cet événement ; si le Service local peut écrire dans le journal Application ; si le module règle la Facecam pendant un flux.

- [ ] **Étape 1 : étendre l'outil d'essai.** Nouveau mode par nom de fichier, `FacecamVCam-Verif.exe`, guidé en console (`WaitEnter`), journal dans `C:\ProgramData\FacecamVCam\verif.log` :
  1. *Commandes* : sur la vraie Facecam (`FindLink(L"facecam")`, `MFCreateDeviceSource`, `IKsControl`), pour luminosité, contraste, balance des blancs (valeur et mode auto), zoom et exposition : `KSPROPERTY_TYPE_BASICSUPPORT` (plage, pas, défaut), puis 10 lectures `GET` avec le `HRESULT` et la taille de tampon utilisée.
  2. *Carte du zoom* : « Couvre l'objectif, puis Entrée ». Pour les zooms bruts 1, 2, 3, 4, 6, 8, 12, 16, 24 et le maximum lu : réglage, attente 1,5 s, une image 1920 × 1080 enregistrée en `zoom-<z>.bmp`. Retour au zoom 1.
  3. *Branchement* : « Débranche la Facecam, attends 5 s, rebranche-la, puis Entrée ». Puis copie dans le journal des événements des 3 dernières minutes de `Microsoft-Windows-Kernel-PnP/Configuration` qui citent `VID_0FD9` (`EvtQuery`, identifiant, date, champs).
  4. *Réglage pendant un flux* : « Ouvre l'application Caméra sur Facecam corrigée, puis Entrée ». L'outil écrit `commande.txt` = `luminosite 220`, attend 3 s, réécrit la valeur d'origine, et demande « L'image est-elle devenue plus claire, puis revenue ? (o/n) ».
  5. Mode `FacecamVCam-Relance.exe` (élevé) : enregistre la source d'événements « FacecamVCam-essai » ; provoque un gel par `Cycles` sur la vraie Facecam ; lance `pnputil.exe /restart-device "<identifiant d'instance>"` (`CreateProcessW`, sortie et code retour au journal) ; attend 5 s ; lit des images (`Reader`, chien de garde 6 s) ; recopie les événements Kernel-PnP comme en 3.
  
  Dans `vcam_dll.cpp` : relecture de `commande.txt` avec la configuration (toutes les 500 ms) et application de `luminosite N` par `IKsControl` sur la source interne, `HRESULT` au journal ; un événement « FacecamVCam-essai » d'identifiant 1 à chaque `Start` (`RegisterEventSourceW` et `ReportEventW`, résultat au journal) ; à la lecture du zoom, journal de la taille de tampon et du `HRESULT`.
- [ ] **Étape 2 : compiler avec `essai/build.sh`.** Attendu : sans avertissement. Déposer l'outil et la nouvelle DLL dans `C:\ProgramData\FacecamVCam\` (`device_commit_files`), avec `FacecamVCam-Installer5.exe` pour remplacer la DLL de l'essai.
- [ ] **Étape 3 : faire dérouler à l'utilisateur**, dans l'ordre : `FacecamVCam-Installer5.exe`, `FacecamVCam-Relance.exe`, puis `FacecamVCam-Verif.exe`. Récupérer `verif.log`, `vcam.log`, `setup.log` et les BMP (`device_stage_files`).
- [ ] **Étape 4 : Teams et OBS.** Demander à l'utilisateur d'ouvrir Teams (nouvelle version), Paramètres, Appareils, Caméra : « Facecam corrigée » est-elle listée, et l'image est-elle masquée ? Même chose dans OBS (source « Périphérique de capture vidéo ») ; OBS n'était pas installé pendant l'essai, lui demander de l'installer depuis obsproject.com ou de reporter cette vérification à la tâche 9.
- [ ] **Étape 5 : analyser.** Sur chaque `zoom-<z>.bmp`, repérer les points chauds (seuil 60 au-dessus de la médiane 15 × 15, comme la tâche 5) et chercher le facteur d'échelle et le centre qui les recalent sur `essai/pixels-zoom100.txt`. En déduire `zoom_scale(raw)` (formule si les mesures s'alignent, sinon table interpolée linéairement) et `ZOOM_CX`, `ZOOM_CY`. Pour l'erreur 0x80070018, suivre superpowers:systematic-debugging à partir des tailles journalisées.
- [ ] **Étape 6 : écrire la section 5 bis** de la conception avec chaque résultat, et faire un commit « Vérifications sur le PC ».
- [ ] **Étape 7 : point d'arrêt.** Si Teams ou OBS ne voit pas « Facecam corrigée », ou si le module ne peut pas régler la Facecam pendant un flux, s'arrêter et présenter à l'utilisateur les options avant toute autre tâche. Si `pnputil` ne débloque pas la Facecam, continuer avec le repli prévu par la conception (§7.3), que la tâche 9 décrit.

### Task 2: dépôt, outillage et réglages

**Fichiers :**
- Créer : `reglages.h`, `reglages.c`, `json.h`, `json.c` (copiés de DriverSD-Neo, `extern "C"` ajouté), `tests/check.h`, `tests/run.sh` (copiés, `-fsanitize=address,undefined` ajouté), `tests/pure.list`, `tests/test_reglages.c`, `build.cmd` (partie tests purs de celui de DriverSD-Neo), `.github/workflows/release.yml` (compilation et tests seulement), `.gitignore` (`tests/bin/`, `obj/`, `packages/`, `*.exe`, `*.dll`, sorties de `essai/`), `LICENSE` (MIT, « Ninjathune »), `app.manifest` (copie, `asInvoker`)

**Interfaces :**
- Produit (`reglages.h`, sans Windows) :
  - `#define RG_KELVIN_MIN 2800`, `RG_KELVIN_MAX 12500`, `RG_KELVIN_PAS 100`, `RG_LUM_MAX 255`, `RG_CON_MAX 10`, `RG_LISSAGE_DEFAUT 60`, `PX_MAX 512`, `PX_REF_W 1920`, `PX_REF_H 1080`, et les valeurs par défaut de la Facecam relevées à la tâche 1 : `RG_DEF_AUTO 1`, `RG_DEF_KELVIN 3200`, `RG_DEF_LUM 128`, `RG_DEF_CON 3`.
  - `typedef struct { int x, y, r; } defect;` (coordonnées au zoom 100 %, image 1920 × 1080)
  - `typedef struct { int auto_bb, kelvin, luminosite, contraste; } image_vals;`
  - `typedef struct { int image_gardee; image_vals image; int lissage; int masquage; } reglages;`
  - `void rg_defauts(reglages *r)` : rien de gardé, lissage 60, masquage 1.
  - `int rg_parse(const char *json, size_t len, reglages *r)` : 0, ou -1 si le JSON est illisible (`r` reçoit alors les défauts). Champ absent ou de mauvais type : défaut. Hors bornes : borné. Kelvin arrondi au pas de 100. La section `image` n'est retenue que complète.
  - `char *rg_format(const reglages *r)` : JSON UTF-8 alloué, `{"version":1,"lissage":60,"masquage":true,"image":{"auto":false,"kelvin":5600,"luminosite":128,"contraste":5}}`, sans `image` si rien n'est gardé.
  - `int px_parse(const char *text, size_t len, defect *out, int max)` : lignes `x y r`, `#` en commentaire, lignes invalides ignorées (rayon hors 1 à 8, point hors de l'image 1920 × 1080). Renvoie le nombre retenu, au plus `max`.
  - `char *px_format(const defect *d, int n)` : texte alloué, une ligne d'en-tête `#` puis une ligne par point.

- [ ] **Étape 1 : créer le dépôt local** (`git init` déjà fait, branche `dev` à partir de `main`), copier l'outillage de DriverSD-Neo et adapter les noms.
- [ ] **Étape 2 : écrire les tests qui échouent** (`tests/test_reglages.c`) :

```c
reglages r; rg_defauts(&r);
CHECK(!r.image_gardee && r.lissage == 60 && r.masquage == 1);
CHECK(rg_parse("{\"lissage\":", 11, &r) == -1 && r.lissage == 60);          /* tronque */
CHECK(rg_parse(J("{\"lissage\":150}"), &r) == 0 && r.lissage == 100);
CHECK(rg_parse(J("{\"masquage\":\"oui\"}"), &r) == 0 && r.masquage == 1);  /* mauvais type */
CHECK(rg_parse(J("{\"image\":{\"auto\":false,\"kelvin\":2750,\"luminosite\":300,\"contraste\":5}}"), &r) == 0);
CHECK(r.image_gardee && r.image.kelvin == 2800 && r.image.luminosite == 255);
CHECK(rg_parse(J("{\"image\":{\"auto\":false,\"kelvin\":5649,\"luminosite\":128,\"contraste\":5}}"), &r) == 0 && r.image.kelvin == 5600);
CHECK(rg_parse(J("{\"image\":{\"kelvin\":5600}}"), &r) == 0 && !r.image_gardee);   /* incomplete */
/* aller-retour */ char *s = rg_format(&r); reglages r2; CHECK(rg_parse(s, strlen(s), &r2) == 0 && memcmp(&r, &r2, sizeof r) == 0);
defect d[PX_MAX];
CHECK(px_parse(fichier("essai/pixels-zoom100.txt"), d, PX_MAX) == 54 && d[0].x == 697 && d[0].y == 244 && d[0].r == 3);
CHECK(px_parse("", 0, d, PX_MAX) == 0);
CHECK(px_parse(J("abc\n10 10 3\n5 5 0\n2000 10 2\n"), d, PX_MAX) == 1);
CHECK(px_parse(dix_mille_lignes(), d, PX_MAX) == PX_MAX);
/* aller-retour px_format puis px_parse : 54 points identiques */
```

- [ ] **Étape 3 : lancer `tests/run.sh`.** Attendu : échec (`reglages.c` absent).
- [ ] **Étape 4 : écrire `reglages.c`** avec `json.c`.
- [ ] **Étape 5 : lancer `tests/run.sh`.** Attendu : OK.
- [ ] **Étape 6 : demander à l'utilisateur l'accord pour créer le dépôt public `ninjathune-human/DriverFacecam-Custom` et y pousser `dev`.** Avec son accord : création, poussée, CI. Attendu : tests verts sous MSVC.
- [ ] **Étape 7 : commit** « Outillage et modèle des réglages ».

### Task 3: masquage et zoom

**Fichiers :**
- Créer : `frame.h`, `mask.h`, `mask.c` (portage en C de `essai/src/mask.cpp`), `zoom.h`, `zoom.c`, `tests/test_mask.c`, `tests/test_zoom.c`

**Interfaces :**
- Consomme : `defect`, `PX_REF_W`, `PX_REF_H` (tâche 2) ; table et centre du zoom (tâche 1, section 5 bis).
- Produit (`frame.h`) : `typedef enum { PF_NV12, PF_YUY2, PF_UYVY, PF_RGB32, PF_AUTRE } pixfmt;` et `typedef struct { pixfmt fmt; uint8_t *scan0; long pitch; int w, h, luma_rows; } frame;` (`luma_rows` : lignes du plan Y alloué, NV12 seulement ; `pitch` peut être négatif).
- Produit (`mask.h`) : `void mask_frame(const frame *f, const defect *d, int n)` : comme `MaskFrame` de l'essai (mise à l'échelle depuis 1920 × 1080, rayon chroma horizontal `r/2+1`, vertical `r` en 4:2:2). `PF_AUTRE` : image intacte.
- Produit (`zoom.h`) : `double zoom_scale(int raw)` : `(9 + raw) / 10` (mesuré à la tâche 1), `raw` borné à 1..31 ; `#define ZOOM_CX 959.5`, `ZOOM_CY 539.5` ; `int zoom_apply(const defect *in, int n, double s, defect *out)` : zoom centré sur `ZOOM_CX`, `ZOOM_CY`, `x' = cx + (x - cx) × s` arrondi, `r' = max(r, round(r × s))`, points sortis de l'image retirés ; renvoie le nombre.

- [ ] **Étape 1 : écrire les tests qui échouent**, en reprenant ce que vérifiait `essai/test/check_mask.py`, sans Python :

```c
/* pour chaque format NV12, YUY2, UYVY, RGB32 : degrade lisse + tache claire sur un defaut */
CHECK(ecart_max_dans_carre(apres, degrade, d) <= 2);
CHECK(identique_hors_carre(apres, avant, d));                 /* rien d'autre ne bouge */
CHECK(pas_de_residu_chroma_vertical(apres_yuy2, d));          /* regression 4:2:2 (residu bleu de l'essai) */
CHECK(octets_identiques(apres_autre, avant_autre));           /* PF_AUTRE (MJPG) : intact */
/* defauts aux bords (0,0), (1919,1079) : pas d'acces hors image (sanitizers) */
/* 1280 x 720 : le defaut (960,540,3) masque autour de (640,360) */
/* pitch negatif (RGB32 de bas en haut) : meme resultat qu'en pitch positif */
CHECK(zoom_scale(1) == 1.0 && fabs(zoom_scale(2) - 1.1) < 1e-9 && fabs(zoom_scale(31) - 4.0) < 1e-9 && zoom_scale(0) == 1.0);
CHECK(zoom_apply(d, n, 1.0, out) == n && memcmp(d, out, n * sizeof *d) == 0);
CHECK(centre_inchange(ZOOM_CX, ZOOM_CY, 1.5));
/* zoom 2 : le point (697,244) va en (cx + (697 - cx) * 1.1, cy + (244 - cy) * 1.1) arrondi, rayon 3 -> 3 ; zoom 31 : rayon 2 -> 8 */
CHECK(point_sorti_retire());
```

- [ ] **Étape 2 : lancer `tests/run.sh`.** Attendu : échec.
- [ ] **Étape 3 : écrire `mask.c` et `zoom.c`.**
- [ ] **Étape 4 : lancer `tests/run.sh`.** Attendu : OK. Pousser `dev`, CI verte.
- [ ] **Étape 5 : commit** « Masquage des pixels chauds et prise en compte du zoom ».

### Task 4: lissage temporel

**Fichiers :**
- Créer : `denoise.h`, `denoise.c` (référence scalaire, parcours des lignes, choix du noyau), `denoise_sse2.c`, `denoise_avx2.c` (intrinsèques ; `#pragma GCC target("avx2")` sous gcc, rien à ajouter sous MSVC), `tests/test_denoise.c`

**Interfaces :**
- Consomme : `frame`, `pixfmt` (tâche 3).
- Produit :
  - `typedef struct denoiser denoiser;` `denoiser *dn_new(void);` `void dn_free(denoiser *d);` `void dn_reset(denoiser *d);`
  - `void dn_apply(denoiser *d, const frame *f, int force)` : force 0 à 100. Force 0 ou `PF_AUTRE` : image intacte, état remis à zéro. Changement de format ou de taille : état réinitialisé sur l'image reçue. Allocation impossible : image intacte.
  - `void dn_kernel_ref(uint8_t *p, uint16_t *s, int n, int t, int k, int c)`, `dn_kernel_sse2`, `dn_kernel_avx2` (même signature), `int dn_has_avx2(void)`.
- Algorithme : celui de l'essai, à reproduire à l'identique (`essai/src/denoise.cpp`, macro `DENOISE_BODY` et paramètres `t = 32 + force × 16 × 8 / 100`, `k = 256 − force × 192 / 100`, `c = (256 − k) × (65536 / t)`, état en 1/16 de niveau). Tous les plans sont traités (luma et chroma).

- [ ] **Étape 1 : écrire les tests qui échouent** (reprend `essai/test/check_denoise.py`) :

```c
/* noyaux SSE2 et AVX2 identiques a la reference, octet pour octet, n de 1 a 100 (restes), force de 0 a 100 */
CHECK(memcmp(p_sse2, p_ref, n) == 0 && memcmp(s_sse2, s_ref, 2 * n) == 0);
if (dn_has_avx2()) CHECK(memcmp(p_avx2, p_ref, n) == 0 && memcmp(s_avx2, s_ref, 2 * n) == 0);
/* scene fixe texturee + bruit gaussien sigma 3, 60 images, force 60 */
CHECK(fourmillement(lisse) <= 0.6 * fourmillement(brut));     /* ecart moyen d'une image a la suivante */
CHECK(energie_details(moyenne(lisse)) >= 0.95 * energie_details(moyenne(brut)));   /* laplacien */
/* bord qui se deplace de 6 px puis 1 px par image : derriere le bord, ecart <= 2 niveaux des l'image suivante */
CHECK(trainee_max(lisse_rapide) <= 2 && trainee_max(lisse_lent) <= 2);
CHECK(force0_identique() && autre_format_identique() && changement_taille_sans_trainee());
```

- [ ] **Étape 2 : lancer `tests/run.sh`.** Attendu : échec.
- [ ] **Étape 3 : écrire les trois fichiers.**
- [ ] **Étape 4 : lancer `tests/run.sh`.** Attendu : OK. Ajouter à la fin du test une mesure du temps par image NV12 1920 × 1080 pour chaque noyau, affichée (pas de seuil en CI ; le module journalise le temps réel sur le PC, cible ≤ 3 ms).
- [ ] **Étape 5 : commit** « Lissage temporel ».

### Task 5: étalonnage des pixels chauds

**Fichiers :**
- Créer : `camops.h`, `calib.h`, `calib.c`, `tests/test_calib.c`, `tests/fakecam.h` (caméra factice : valeurs en mémoire, journal des réglages demandés)

**Interfaces :**
- Consomme : `frame` (tâche 3), `defect`, `PX_MAX` (tâche 2).
- Produit (`camops.h`) : `typedef enum { CTL_BB_AUTO, CTL_KELVIN, CTL_LUMINOSITE, CTL_CONTRASTE, CTL_ZOOM, CTL_EXPO_AUTO, CTL_NB } cam_ctl;` `typedef struct { void *ctx; int (*get)(void *ctx, cam_ctl c, int *v); int (*set)(void *ctx, cam_ctl c, int v); } cam_ops;` (0 si réussi) ; `typedef enum { OP_EN_COURS, OP_FINI, OP_ECHEC } op_etat;`
- Produit (`calib.h`) :
  - `int luma_extract(const frame *f, uint8_t *out)` : plan Y de `w × h` octets (RGB32 converti en BT.601) ; -1 pour `PF_AUTRE`.
  - `int calib_detect(const uint8_t *a, const uint8_t *b, int w, int h, defect *out, int max)` : pixel chaud = plus de 60 niveaux au-dessus de la médiane 15 × 15. La médiane n'est calculée que pour les pixels de plus de 60. Points chauds aux mêmes coordonnées dans `a` et `b`, regroupés en taches (8-connexité). Centre = pixel le plus clair, rayon 3 si la tache s'étend sur 5 px ou plus, 2 sinon. Tri par y puis x. Renvoie le nombre.
  - `typedef struct { ... ; defect defauts[PX_MAX]; int n; char message[160]; } calib_op;` (champs internes libres)
  - `void calib_begin(calib_op *op, const cam_ops *cam, uint64_t now_ms)` : mémorise zoom et exposition auto, passe en zoom 1 et exposition auto.
  - `op_etat calib_frame(calib_op *op, const frame *f, uint64_t now_ms, const cam_ops *cam)` : image A 1 s après le début, image B 1,5 s après A, détection, puis restauration du zoom et de l'exposition, quelle que soit l'issue. Échecs : image autre que 1920 × 1080 (« L'étalonnage demande une image 1920 × 1080 »), médiane de A au-dessus de 40 (« Objectif non couvert »), format `PF_AUTRE`, plus de 10 s écoulées (« La caméra ne répond pas »).
  - `void calib_abort(calib_op *op, const cam_ops *cam)` : restauration et échec « Interrompu ».
  - Message de réussite : « 54 pixels chauds trouvés ».

- [ ] **Étape 1 : écrire les tests qui échouent** :

```c
/* image noire 1920x1080, bruit 16 +/- 3, les 54 points de essai/pixels-zoom100.txt en taches 5x5 (r 3) ou 3x3 (r 2), dans A et B, plus 5 taches dans A seulement */
CHECK(calib_detect(a, b, 1920, 1080, out, PX_MAX) == 54 && memes_points(out, essai, 54));
/* deroulement complet avec fakecam : debut zoom 8, expo auto 0 */
calib_begin(&op, &cam, 0);
CHECK(fake.v[CTL_ZOOM] == 1 && fake.v[CTL_EXPO_AUTO] == 1);
CHECK(calib_frame(&op, &noire, 500, &cam) == OP_EN_COURS);
CHECK(calib_frame(&op, &noire, 1000, &cam) == OP_EN_COURS);        /* A */
CHECK(calib_frame(&op, &noire, 2600, &cam) == OP_FINI && op.n == 54);
CHECK(fake.v[CTL_ZOOM] == 8 && fake.v[CTL_EXPO_AUTO] == 0);         /* restaure */
CHECK(echec_avec(&op, image_claire_mediane_120, "Objectif non couvert") && zoom_restaure());
CHECK(echec_avec(&op, image_1280x720, "L'étalonnage demande une image 1920 × 1080"));
CHECK(echec_avec(&op, image_mjpg, NULL));
CHECK(echec_si_premiere_image_apres_10s() && calib_abort_restaure());
```

- [ ] **Étape 2 : lancer `tests/run.sh`.** Attendu : échec.
- [ ] **Étape 3 : écrire `calib.c`.**
- [ ] **Étape 4 : lancer `tests/run.sh`.** Attendu : OK.
- [ ] **Étape 5 : commit** « Étalonnage des pixels chauds ».

### Task 6: proposition de correction

**Fichiers :**
- Créer : `propose.h`, `propose.c`, `tests/test_propose.c`, `tests/simcam.h` (caméra simulée qui fabrique une image à partir d'une scène et des réglages)

**Interfaces :**
- Consomme : `frame` (tâche 3), `cam_ops`, `op_etat` (tâche 5), `image_vals` et bornes (tâche 2).
- Produit :
  - `typedef struct { double y_centre; int p2, p98; double ecretes; double chaud; int n_neutres; } img_stats;`
  - `int prop_stats(const frame *f, img_stats *s)` : tous les formats ramenés en YCbCr (RGB32 en BT.601). `y_centre` : moyenne de Y, poids 2 dans le quart central (`w/4` à `3w/4`, `h/4` à `3h/4`), 1 ailleurs. `p2`, `p98` : centiles de Y. `ecretes` : part des pixels à Y ≤ 5 ou Y ≥ 250. Pixels neutres : 40 ≤ Y ≤ 220 et |Cb − 128| + |Cr − 128| ≤ 40. `chaud` : moyenne de Cr − Cb sur les neutres. Renvoie -1 pour `PF_AUTRE`.
  - `int prop_step(const img_stats *s, const image_vals *cur, image_vals *next)` : 1 si les trois cibles sont atteintes, 0 sinon ; `next->auto_bb = 0`. Cibles : |chaud| ≤ 2 ; `y_centre` = 115 ± 8 ; `p98 − p2` = 217 ± 15 avec `ecretes` < 1 %. Image trop chaude : kelvin baissé ; trop froide : monté (calcul en mireds, résultat au pas de 100 et borné). Contraste par pas de 1. Sans pixel neutre, kelvin inchangé.
  - `typedef struct { ... ; int passes; image_vals avant, proposition; char message[160]; } prop_op;` (champs internes libres)
  - `void prop_begin(prop_op *op, const cam_ops *cam, uint64_t now_ms)` : lit `avant` (auto compris), coupe l'auto.
  - `op_etat prop_frame(prop_op *op, const frame *f, uint64_t now_ms, const cam_ops *cam)` : une mesure 400 ms après chaque réglage, 3 passes au plus, 5 s au plus. Message de réussite : « Proposition : 5600 K, luminosité 132, contraste 6 ».
  - `void prop_restore(const image_vals *v, const cam_ops *cam)` : remet exactement `v`, auto compris.
- `simcam.h` (tests seulement) : `Y = borne(128 + (Y_scène − 128) × (0,6 + 0,08 × contraste) + (luminosité − 128) × 0,5)` ; `Cr − Cb = 0,12 × gain × (mired(K_scène) − mired(K_réglé))`, et `K_réglé = K_scène` en auto.

- [ ] **Étape 1 : écrire les tests qui échouent** :

```c
/* scenes : carte grise texturee sous 3200 K, 5000 K et 6500 K ; sous-exposee, normale, surexposee ; gain 0,5, 1 et 2 */
prop_begin(&op, &cam, 0); CHECK(sim.v[CTL_BB_AUTO] == 0);
/* on fournit les images de simcam toutes les 33 ms jusqu'a OP_FINI */
CHECK(etat == OP_FINI && op.passes <= 3 && t_fin <= 1500);
CHECK(fabs(st.chaud) <= 2 || kelvin_en_butee(&op.proposition));
CHECK(fabs(st.y_centre - 115) <= 8 || luminosite_en_butee(&op.proposition));
CHECK((abs(st.p98 - st.p2 - 217) <= 15 && st.ecretes < 0.01) || contraste_en_butee(&op.proposition));
prop_restore(&op.avant, &cam); CHECK(memcmp(&sim.vals, &avant_auto_1, sizeof avant_auto_1) == 0);   /* auto compris */
CHECK(prop_frame(&op, &image_mjpg, 40, &cam) == OP_ECHEC);
CHECK(echec_si_plus_de_5s());
CHECK(prop_step(&stats_parfaites, &cur, &next) == 1);
```

- [ ] **Étape 2 : lancer `tests/run.sh`.** Attendu : échec.
- [ ] **Étape 3 : écrire `propose.c`.**
- [ ] **Étape 4 : lancer `tests/run.sh`.** Attendu : OK.
- [ ] **Étape 5 : commit** « Proposition de correction ».

### Task 7: formats d'échange et chaîne d'images

**Fichiers :**
- Créer : `echange.h`, `echange.c`, `pipeline.h`, `pipeline.c`, `tests/test_echange.c`, `tests/test_pipeline.c`

**Interfaces :**
- Consomme : tâches 2 à 6.
- Produit (`echange.h`) :
  - `typedef enum { CMD_AUCUNE, CMD_PROPOSER, CMD_ANNULER, CMD_ETALONNER } cmd_type;` `typedef struct { long long id; cmd_type type; } commande;` ; `int cmd_parse(const char *json, size_t len, commande *c);` `char *cmd_format(const commande *c);` Format : `{"id":12,"op":"proposer"}` (`"annuler"`, `"etalonner"`).
  - `typedef struct { long long maj; int flux; long long images; char format[32]; double ms_image; int zoom; int gel; int camera_ok; image_vals camera; struct { long long id; cmd_type type; op_etat etat; char message[160]; int a_avant; image_vals avant; int a_prop; image_vals proposition; int pixels; } op; } etat;`
  - `char *etat_format(const etat *e);` `int etat_parse(const char *json, size_t len, etat *e);` (-1 si illisible). Format : `{"version":1,"maj":<ms Unix>,"flux":true,"images":14255,"format":"NV12 1920x1080","ms_image":2.4,"zoom":1,"gel":false,"camera":{"auto":true,"kelvin":5000,"luminosite":128,"contraste":5},"op":{"id":12,"type":"proposer","etat":"fini","message":"…","avant":{…},"proposition":{…},"pixels":54}}`.
  - `typedef enum { ST_ACTIVE, ST_ABSENTE, ST_GELEE } cam_statut;` `cam_statut etat_statut(const etat *e, int facecam_presente, long long now_ms);` : absente si la Facecam n'est pas branchée ; gelée si `e` signale un gel daté de moins de 60 s ; active sinon (`e` peut être NULL).
  - `int etat_frais(const etat *e, long long now_ms);` : 1 si `flux` et `now − maj < 1500`.
- Produit (`pipeline.h`) :
  - `typedef struct pipeline pipeline;` `pipeline *pl_new(void);` `void pl_free(pipeline *p);`
  - `void pl_reglages(pipeline *p, const reglages *r, const cam_ops *cam)` : `cam` NULL hors flux ; pendant un flux, une image gardée qui change est appliquée à la caméra.
  - `void pl_defauts(pipeline *p, const defect *d, int n)` : liste au zoom 100 %.
  - `void pl_debut(pipeline *p, const cam_ops *cam, uint64_t now_ms)` : nouveau flux ; abandonne une opération en cours (`calib_abort`, ou échec « Interrompu » pour une proposition). Ne touche pas la caméra : avant la première image, la lecture du zoom échoue (tâche 1).
  - À la première image, `pl_image` lit le zoom (échec : nouvel essai aux images suivantes, 3 au plus, puis dernier zoom connu, et `pl_zoom_lu` le dit au journal), lit les valeurs de la caméra et applique l'image gardée.
  - `void pl_commande(pipeline *p, const commande *c, const cam_ops *cam, uint64_t now_ms)` : proposer, annuler (`prop_restore` de `avant`), étalonner.
  - `int pl_image(pipeline *p, const frame *f, const cam_ops *cam, uint64_t now_ms)` : dans cet ordre, étape d'étalonnage sur l'image brute, masquage (liste passée par `zoom_apply`, sauf si `masquage` vaut 0), lissage, étape de proposition. Renvoie 1 si l'état de l'opération a changé.
  - `void pl_fin(pipeline *p);` `void pl_etat(const pipeline *p, etat *out);` (sans `maj`) ; `int pl_zoom_lu(const pipeline *p);`
  - `int pl_prendre_pixels(pipeline *p, defect *out, int max)` : après un étalonnage réussi, la nouvelle liste (déjà utilisée pour masquer) est rendue une fois pour être enregistrée ; -1 sinon.

- [ ] **Étape 1 : écrire les tests qui échouent** :

```c
/* echange */
CHECK(aller_retour_etat() && aller_retour_commande());
CHECK(etat_parse("{\"version\":1,\"maj\":", 18, &e) == -1);
CHECK(etat_statut(NULL, 0, now) == ST_ABSENTE && etat_statut(NULL, 1, now) == ST_ACTIVE);
CHECK(etat_statut(&gel_recent, 1, now) == ST_GELEE && etat_statut(&gel_ancien, 1, now) == ST_ACTIVE);
CHECK(etat_frais(&maj_il_y_a_1s, now) && !etat_frais(&maj_il_y_a_2s, now) && !etat_frais(&flux_false, now));
/* pipeline, avec fakecam */
pl_reglages(p, &garde_5600, NULL); pl_debut(p, &cam, 0); CHECK(fake.nb_set == 0); pl_image(p, &img, &cam, 33);
CHECK(fake.v[CTL_KELVIN] == 5600 && fake.v[CTL_BB_AUTO] == 0 && fake.nb_set == 4);
CHECK(debut_sans_image_gardee_ne_regle_rien());
CHECK(zoom_illisible_garde_le_dernier() && !pl_zoom_lu(p));
CHECK(image_autre_intacte());                                          /* vigilance 1 */
CHECK(defaut_masque_apres_zoom(zoom_de_la_tache_1));
CHECK(lissage_change_prend_effet_a_l_image_suivante());
CHECK(proposer_puis_annuler_revient_a_avant());                         /* auto compris */
CHECK(etalonner_sur_images_noires() && pl_prendre_pixels(p, out, PX_MAX) == 54 && pl_prendre_pixels(p, out, PX_MAX) == -1);
CHECK(debut_pendant_operation_donne_interrompu());                      /* vigilance 3 */
```

- [ ] **Étape 2 : lancer `tests/run.sh`.** Attendu : échec.
- [ ] **Étape 3 : écrire `echange.c` et `pipeline.c`.**
- [ ] **Étape 4 : lancer `tests/run.sh`.** Attendu : OK. Pousser `dev`, CI verte.
- [ ] **Étape 5 : commit** « Formats d'échange et chaîne d'images ».

### Task 8: module de la caméra virtuelle

**Fichiers :**
- Créer : `vcam.cpp` (à partir de `essai/src/vcam_dll.cpp`), `vcam_decls.h` (copie de l'essai), `FacecamVCam.def`, `uvc.h`, `uvc.c`, `donnees.h`, `donnees.c`, `journal.h`, `journal.c`, `tests/test_win.c`, `tools/check-mingw.sh`. Modifier : `build.cmd`

**Interfaces :**
- Consomme : tâches 2 à 7.
- Produit (`journal.h`, Windows) : `void jr_ecrire(const char *origine, const char *fmt, ...)` : ligne horodatée dans `journal.log` du dossier de données, ouverture en ajout, partage lecture et écriture, fermeture ; au-delà de 1 Mo, `journal.log` devient `journal.log.old`. `origine` : `"module"` ou `"appli"`.
- Produit (`donnees.h`, Windows, utilisé par l'exe et la DLL) : `#define DF_DIR L"C:\\ProgramData\\DriverFacecam"` ; `void df_dossier(const wchar_t *dir)` (pour les tests) ; `int df_lire_reglages(reglages *r)` (défauts si absent ou illisible) ; `int df_ecrire_reglages(const reglages *r)` ; `int df_lire_pixels(defect *d, int max)` ; `int df_ecrire_pixels(const defect *d, int n)` ; `int df_ecrire_commande(const commande *c)` ; `int df_prendre_commande(commande *c, long long derniere_id)` (1 si `commande.json` contient une commande à exécuter : id plus récent que `derniere_id` et daté de 15 s au plus ; le fichier n'est jamais modifié ; révisé à la tâche 9) ; `int df_lire_etat(etat *e)` ; `int df_ecrire_etat(const etat *e)` ; `unsigned long long df_mtime(const wchar_t *nom)`. Toute écriture passe par un `.tmp` puis `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)`.
- Produit (`uvc.h`) : `void uvc_cam_ops(IKsControl *ks, cam_ops *out)` : `cam_ops` sur `PROPSETID_VIDCAP_VIDEOPROCAMP` (luminosité, contraste, balance des blancs avec drapeau auto ou manuel) et `PROPSETID_VIDCAP_CAMERACONTROL` (zoom, exposition avec drapeau auto), propriété et tampon de la taille de `KSPROPERTY_VIDEOPROCAMP_S` (40 octets, validée à la tâche 1). Une requête en échec est refaite une fois (la première après ouverture échoue parfois en 0x80070018).
- Produit : `FacecamVCam.dll`, exports `DllGetClassObject`, `DllCanUnloadNow`, `DllRegisterServer`, `DllUnregisterServer` (ces deux derniers écrivent ou retirent `HKLM\SOFTWARE\Classes\CLSID\{CCCBEE15-…}\InprocServer32`, `ThreadingModel` = `Both`).

Comportements de `vcam.cpp`, en plus du relais de l'essai (`Activate`, `Source`, `Stream`, `IKsControl`, `IMFSampleAllocatorControl`) :
- `Source::Start` : si le dernier arrêt de la source interne date de moins de 2 s, `Sleep` du reste ; puis `Start` interne ; `uvc_cam_ops` sur la source interne, `pl_debut`. Descripteur de présentation filtré (formats non compressés seulement), repris de `essai/src/vcam_dll.cpp` : `Start` reporte le type choisi sur le descripteur interne. Minuteur unique de 4 s (`CreateTimerQueueTimer`) : sans image, `ReportEventW` (source « DriverFacecam », erreur, événement 1, « Facecam gelée : aucune image 4 s après le démarrage »), `gel` dans l'état, journal.
- Chaque image : toutes les 100 ms, rechargement de `reglages.json` et `pixels.txt` si leur date a changé, puis `df_prendre_commande` ; verrouillage du tampon comme l'essai ; `pl_image` ; état écrit toutes les 500 ms et dès qu'une opération change ; `pl_prendre_pixels` puis `df_ecrire_pixels` ; temps moyen par image mesuré.
- `Stop` et `Shutdown` : heure d'arrêt, `pl_fin`, `flux` à 0 dans l'état, journal du nombre d'images.
- Journal : chaque démarrage (format, zoom lu), chaque gel, chaque changement de réglage rechargé, chaque opération et son issue.
- Tout échec (allocation, verrouillage, format) laisse passer l'image telle quelle.

- [ ] **Étape 1 : écrire `tests/test_win.c`** (dossier temporaire par `df_dossier`) :

```c
CHECK(df_lire_reglages(&r) == 0 && r.lissage == 60);                     /* fichier absent */
CHECK(ecrire_brut(L"reglages.json", "{\"lis") && df_lire_reglages(&r) == 0 && r.lissage == 60);
CHECK(df_ecrire_reglages(&r1) == 0 && df_lire_reglages(&r2) == 0 && meme(r1, r2));
CHECK(df_ecrire_commande(&c) == 0 && df_prendre_commande(&c2) == 1 && c2.id == c.id && df_prendre_commande(&c2) == 0);
CHECK(commande_datee_de_20s_supprimee_sans_etre_rendue());                /* vigilance 2 */
CHECK(journal_au_dela_de_1Mo_devient_old() && taille(L"journal.log") < 1048576);
```

- [ ] **Étape 2 : écrire `journal.c`, `donnees.c`, `uvc.c`, puis `vcam.cpp`.** Ajouter à `build.cmd` : `test_win.exe` (et son exécution), puis `FacecamVCam.dll` (`cl /LD`, C en `/std:c11 /O2 /MT`, `vcam.cpp` en `/std:c++17 /EHs-c- /GR- /O2 /MT`, `/DEF:FacecamVCam.def`, `mfplat.lib mf.lib mfuuid.lib ole32.lib oleaut32.lib advapi32.lib`). `tools/check-mingw.sh` : compilation MinGW des modules Windows et de `vcam.cpp`, sans avertissement.
- [ ] **Étape 3 : `tools/check-mingw.sh`, pousser `dev`, CI.** Attendu : tests verts, DLL produite, taille affichée, vérification que la DLL n'importe que des DLL système (`dumpbin /dependents` dans `build.cmd`).
- [ ] **Étape 4 : commit** « Module de la caméra virtuelle ».

### Task 9: installation, réactivation, relance, désinstallation

**Fichiers :**
- Créer : `install.h`, `install.c`, `vcamreg.h`, `vcamreg.c`, `facecam.h`, `facecam.c`, `DriverFacecam.c`, `DriverFacecam.rc`, `DriverFacecam.ico`, `tools/icons.py`, `res/pixels-zoom100.txt` (copie de `essai/pixels-zoom100.txt`). Modifier : `build.cmd`, `release.yml` (artefact `DriverFacecam.exe` sur `dev`)

**Interfaces :**
- Consomme : `donnees.h`, `journal.h` (tâche 8), `FacecamVCam.dll` (ressource).
- Produit (`vcamreg.h`) : `#define VC_NOM L"Facecam corrigée"`, `VC_CLSID`, `VC_ESSAI_CLSID` ; `HRESULT vc_declarer(void)` (S_FALSE si la Facecam est absente) ; `HRESULT vc_retirer(const wchar_t *clsid)`. Même appel que `CreateVcam` et `Install` de l'essai.
- Produit (`facecam.h`) : `int fc_presente(void)` ; `int fc_instance(wchar_t *id, size_t cap)` (SetupAPI, 0 si trouvée) ; `int fc_lien(wchar_t *lien, size_t cap)` (lien symbolique Media Foundation, comme `FindLink`).
- Produit (`install.h`) : `int inst_installer(void)` (élevé) ; `int inst_desinstaller(void)` (élevé) ; `int inst_reactiver(void)` ; `int inst_relancer(void)` (SYSTEM) ; `int inst_est_installe(void)` (l'exe courant est `C:\Program Files\DriverFacecam\DriverFacecam.exe`).
- Ligne de commande de `DriverFacecam.exe` :
  - sans argument, hors de Program Files : relance d'elle-même élevée avec `/installer` (`ShellExecuteExW` `runas`, attente de la fin) ; puis, non élevée, `C:\Program Files\DriverFacecam\DriverFacecam.exe /reactiver`, puis ouverture de la fenêtre par l'exe installé. Confirmation Windows refusée : rien n'est changé, message « Installation annulée ».
  - `/installer` : `inst_installer`. `/desinstaller` : se relance élevée au besoin, puis `inst_desinstaller`. `/reactiver` et `/relancer` : la fonction, puis fin.
  - sans argument, depuis Program Files : la fenêtre (tâche 11 ; d'ici là, fin immédiate).
- Ressources : icône 1, `RCDATA` 102 `FacecamVCam.dll`, `RCDATA` 103 `res\pixels-zoom100.txt`, informations de version (`APP_VERSION`), manifeste.

`inst_installer`, dans l'ordre :
1. Build Windows ≥ 22621 (`RtlGetVersion`), sinon « DriverFacecam demande Windows 11 2022 ou plus récent ».
2. Retrait de l'essai : `vc_retirer(VC_ESSAI_CLSID)`, clé CLSID de l'essai, puis dans `C:\Program Files\FacecamVCam`, `C:\Program Files\FacecamVCam-essai-v2` et `C:\ProgramData\FacecamVCam`, seulement les fichiers connus de l'essai (`FacecamVCam*`, `pixels.txt`, `lissage.txt`, `masquage-off`, `commande.txt`, `*.log`, `*.bmp`), puis le dossier s'il est vide.
3. Copie : attente jusqu'à 10 s que l'ancien exe soit libre (mise à jour) ; extraction de la DLL ; si la copie échoue pour partage, arrêt de `FrameServerMonitor` puis `FrameServer` (SCM), nouvel essai.
4. `DllRegisterServer` par `LoadLibraryW` et `GetProcAddress`.
5. `C:\ProgramData\DriverFacecam\` avec ses droits ; `pixels.txt` de la ressource 103 s'il n'existe pas ; `reglages.json` laissé tel quel s'il existe.
6. Source d'événements : `HKLM\SYSTEM\CurrentControlSet\Services\EventLog\Application\DriverFacecam`, `EventMessageFile` = `%SystemRoot%\Microsoft.NET\Framework64\v4.0.30319\EventLogMessages.dll`, `TypesSupported` = 7.
7. Tâches (`ITaskService`, `RegisterTask` avec un XML) : « réactivation » : déclencheur ouverture de session de l'utilisateur seulement (aucun événement d'arrivée n'existe, et la redéclaration n'est pas nécessaire après un rebranchement, tâche 1), utilisateur courant, `InteractiveToken`, `LeastPrivilege`, `IgnoreNew`, durée maximale 1 min. « relance » : déclencheur `*[System[Provider[@Name='DriverFacecam'] and EventID=1]]` du journal Application, SYSTEM, `HighestAvailable`, `IgnoreNew`. La tâche 1 n'a pas pu observer `pnputil` sur une Facecam vraiment gelée : la relance est construite et vérifiée à l'étape 4 ; si elle ne débloque pas la Facecam, la tâche « relance » est retirée de l'installeur et la fenêtre dit « Facecam gelée : débranche-la et rebranche-la ».
8. Raccourci « DriverFacecam » dans `%ProgramData%\Microsoft\Windows\Start Menu\Programs` (`IShellLinkW`), entrée `HKLM\…\Uninstall\DriverFacecam` (`DisplayName` « DriverFacecam Custom », `DisplayVersion`, `Publisher` « Ninjathune », `DisplayIcon`, `UninstallString` `"…\DriverFacecam.exe" /desinstaller`, `NoModify`, `NoRepair`, `EstimatedSize`).

`inst_relancer` : `fc_instance`, `pnputil.exe /restart-device "<id>"` (`CreateProcessW`, attente 30 s au plus), journal, puis `IRegisteredTask::Run` de la tâche « réactivation ». `inst_desinstaller` : `vc_retirer(VC_CLSID)`, tâches, source d'événements, `DllUnregisterServer`, raccourci, entrée de désinstallation, fichiers de Program Files (un fichier encore utilisé, l'exe lui-même ou la DLL chargée, est supprimé au redémarrage par `MOVEFILE_DELAY_UNTIL_REBOOT`), puis « Supprimer aussi les réglages et l'étalonnage ? » (Oui / Non) pour ProgramData.

- [ ] **Étape 1 : écrire `tools/icons.py`** (Pillow : objectif stylisé, sobre, 16, 24, 32, 48 et 256 px) et l'exécuter.
- [ ] **Étape 2 : écrire les modules, `DriverFacecam.c` et le `.rc`.** `build.cmd` : la DLL avant l'exe, puis l'exe (`/SUBSYSTEM:WINDOWS`, `taskschd` par COM, `setupapi.lib`, `mfplat.lib`, `mf.lib`, `mfuuid.lib`, `ole32.lib`, `oleaut32.lib`, `shell32.lib`, `advapi32.lib`, `user32.lib`, `ntdll.lib` pour `RtlGetVersion`).
- [ ] **Étape 3 : `tools/check-mingw.sh`, pousser `dev`, CI.** Attendu : exe de moins de 1 048 576 octets, artefact disponible.
- [ ] **Étape 4 : essais réels.** Envoyer l'exe à l'utilisateur (`SendUserFile`). Il le lance par un double-clic. Vérifier, avec le journal et les captures (`device_stage_files` sur `C:\ProgramData\DriverFacecam`) :
  1. installation sans script, essai retiré (une seule « Facecam corrigée » dans la liste des caméras) ;
  2. application Caméra, Teams et OBS (à installer) sur « Facecam corrigée » : format non compressé au journal, image masquée et lissée, y compris en 1280 × 720 objectif couvert, temps par image au journal ≤ 3 ms ;
  3. débrancher puis rebrancher : la caméra revient seule ;
  4. aperçu Teams puis réunion, et cinq ouvertures coup sur coup (outil d'essai `Cycles` sur la caméra virtuelle) : pas de gel, ou gel au journal, relance et retour de l'image (vigilance 4) ;
  5. aucun processus DriverFacecam en mémoire après coup (`tasklist` dans le journal de l'outil d'essai, ou le Gestionnaire des tâches par l'utilisateur) ;
  6. désinstallation depuis « Applications installées », puis réinstallation.
  
  Corriger ce qui échoue en partant d'un test qui reproduit le problème quand c'est possible.
- [ ] **Étape 5 : commit** « Installation, réactivation, relance et désinstallation ».

### Task 9 bis: images/s et teinte dans le module (ajout du 27/12)

**Fichiers :**
- Modifier : `reglages.h`, `reglages.c`, `tests/test_reglages.c`, `vcam.cpp` (descripteur filtré), `pipeline.c`, `tests/test_pipeline.c` (ou le test existant de la chaîne)
- Créer : `teinte.h`, `teinte.c`, `tests/test_teinte.c` (ajoutés à `tests/pure.list`, `build.cmd`, `tools/build-mingw.sh`, `tools/check-mingw.sh` comme les autres modules purs du module)

**Interfaces :**
- Produit (`reglages.h`) : champs `int ips;` (30 ou 60, **60 par défaut**, autre valeur lue → 60) et `int teinte;` dans `image_vals` (-100 à 100, 0 par défaut, borné) ; JSON `"ips":60` à la racine et `"teinte":0` dans l'objet image ; un ancien `reglages.json` sans ces champs se lit sans erreur ; `#define RG_DEF_TEINTE 0`, `#define RG_IPS_DEFAUT 60`.
- Produit (`teinte.h`) : `void te_appliquer(frame *f, int teinte);` sur NV12, YUY2, UYVY et RGB32 (types de `frame.h`) : à 0 l'image n'est pas touchée ; positif tire vers le magenta, négatif vers le vert, à ±100 l'écart reste modéré (même ordre que StreamLight : canal atténué gardant environ 65 %). En YUV, décalage des deux chrominances dans le même sens (magenta : U et V augmentent ; vert : diminuent), borné à 16..240 ; en RGB32, gain du vert (magenta : vert atténué ; vert : rouge et bleu atténués). Table précalculée par valeur de teinte, pas de calcul flottant par pixel.
- Module : `pipeline.c` applique `te_appliquer` après le lissage, avec la teinte des réglages relus (prise en compte en moins d'une seconde, comme le lissage). `vcam.cpp` : le descripteur filtré ne garde que les types dont la cadence vaut `ips` (à 0,5 i/s près), lu dans les réglages à la création de la source ; si aucun type ne correspond, garder tous les types non compressés (jamais de caméra sans format) et le journaliser.

- [ ] Tests d'abord (gcc) : aller-retour JSON avec `ips` et `teinte` ; ancien JSON → 60 et 0 ; `ips` 45 → 60 ; `teinte` 150 → 100. `te_appliquer` à 0 : image identique octet pour octet sur les quatre formats ; +100 sur un gris NV12 : U et V augmentent, Y inchangé ; -100 : diminuent ; bornes 16..240 respectées ; RGB32 +100 : vert < rouge = bleu sur un gris. Choix du descripteur : fonction pure de sélection des types par cadence (liste de types en entrée, indices gardés en sortie), avec le cas « aucun ne correspond ».
- [ ] `tests/run.sh`, `tools/check-mingw.sh`, CI verte. Commit « Images/s et teinte dans le module ».

### Task 10: page de réglage

**Fichiers :**
- Créer : `ui/index.html`, `tools/fonts.py` (copie de DriverSD-Neo), `tests/ui_test.py`

**Interfaces :**
- Produit, messages de la page vers l'exe (consommés par la tâche 11) :
  - `{"t":"pret"}` au chargement ;
  - `{"t":"image","auto":false,"kelvin":5600,"teinte":0,"luminosite":128,"contraste":5}` : pendant le glissé au plus toutes les 150 ms, et au lâcher ;
  - `{"t":"ips","valeur":30|60}` ; `{"t":"reinitialiser"}` (ajouts du 27/12) ;
  - `{"t":"proposer"}`, `{"t":"garder"}`, `{"t":"annuler"}`, `{"t":"etalonner"}` ;
  - `{"t":"masquage","actif":true}`, `{"t":"lissage","force":60}` (même cadence que `image`) ;
  - `{"t":"maj"}`, `{"t":"desinstaller"}`.
- Produit, message de l'exe vers la page : `{"t":"etat","statut":"active"|"absente"|"gelee","flux":true,"version":"1.0.12","image":{"auto":false,"kelvin":5600,"teinte":0,"luminosite":128,"contraste":5},"ips":60,"lissage":60,"masquage":true,"pixels":54,"relance":true,"op":null | {"type":"proposer"|"etalonner","etat":"en_cours"|"fini"|"echec","message":"…"},"maj":null | {"version":"1.0.13"}}`.
- Pont simulé hors WebView2 : `window.__sent` reçoit les messages envoyés, `window.__recv(msg)` injecte un message de l'exe, état de démonstration au chargement.

Page selon la maquette validée (§8 de la conception) :
- En-tête « DriverFacecam », point de couleur et libellé : « Facecam corrigée active », « Facecam absente », « Facecam gelée » (suivi de « débranche-la et rebranche-la » si `relance` vaut false).
- Section « Image », repliable avec chevron : « Images/s » en deux boutons segmentés 30 · 60 (bouton pressé = valeur en cours) avec la ligne discrète « Pris en compte à la prochaine ouverture de la caméra », balance des blancs (curseur 2800 à 12 500 K au pas de 100, valeur en K, interrupteur Auto qui désactive le curseur), teinte (-100 à 100, double-clic ou double toucher : retour à 0), luminosité (0 à 255), contraste (0 à 10), ligne de message, « Réinitialiser » (secondaire) puis « Proposer une correction » à droite, seul bouton principal. Opération en cours : bouton en `aria-busy`. Fini : « Garder » prend la place exacte de « Proposer une correction », « Annuler » à côté, curseurs sur les valeurs proposées. Échec : message, bouton rétabli.
- Section « Correction », repliable avec chevron : « Pixels chauds » (nombre masqué, « référence zoom 100 % », interrupteur), « Étalonner » (confirmation dans la page « Couvre l'objectif, puis Étalonner »), « Lissage » (curseur 0 à 100).
- Pied : version, « Réappliqués à chaque branchement », place du bouton « Mettre à jour (1.0.13) » quand une version existe ; si `flux`, confirmation dans la page « L'image de Facecam corrigée sera coupée quelques secondes ». « Désinstaller » (variante destructive, toujours visible, confirmation dans la page) : il n'était pas sur la maquette, le montrer à l'utilisateur à l'étape 6.

- [ ] **Étape 1 : charger les skills `cahier-des-charges-design` et `apple-hig-design`.** `tools/fonts.py` : Instrument Sans 400 et 600 en woff2 base64, réduite aux caractères latins et français.
- [ ] **Étape 2 : écrire les tests qui échouent** (`tests/ui_test.py`, Playwright et Chrome, `file://…/ui/index.html`, souris puis émulation tactile) :

```python
assert page.locator('header').inner_text().startswith('DriverFacecam')
recv({'t':'etat','statut':'absente', ...}); assert visible('text=Facecam absente')
k = page.locator('#kelvin'); assert (k.get_attribute('min'), k.get_attribute('max'), k.get_attribute('step')) == ('2800','12500','100')
set_range('#luminosite', 140); assert sent()[-1] == {'t':'image','auto':False,'kelvin':5600,'luminosite':140,'contraste':5}
page.click('#auto'); assert page.locator('#kelvin').is_disabled() and sent()[-1]['auto'] is True
b = box('text=Proposer une correction'); page.click('text=Proposer une correction'); assert sent()[-1] == {'t':'proposer'}
assert page.locator('.btn[data-variant=principal], .btn:not([data-variant])').count() == 1      # un seul principal
recv(op('proposer','fini','Proposition : 5600 K, luminosité 132, contraste 6'))
assert box('text=Garder')['x'] == b['x'] and visible('text=Annuler')                                # meme place
page.click('text=Annuler'); assert sent()[-1] == {'t':'annuler'}
recv(op('proposer','en_cours')); recv(op('proposer','echec','La caméra ne répond pas')); assert visible('text=Proposer une correction')
page.click('text=Étalonner'); assert visible('text=Couvre l\'objectif'); confirmer(); assert sent()[-1] == {'t':'etalonner'}
page.click('[aria-controls=section-image]'); assert page.get_attribute('[aria-controls=section-image]','aria-expanded') == 'false'
assert visible('text=Réappliqués à chaque branchement') and not visible('text=Mettre à jour')
recv(etat(maj={'version':'1.0.13'}, flux=True)); page.click('text=Mettre à jour'); assert confirm_visible()
assert box('.btn').height == 36 and box_touch('.btn').height == 44
assert visible('text=Désinstaller')                                         # jamais au survol
assert console_errors() == []
```

- [ ] **Étape 3 : lancer `python3 tests/ui_test.py`.** Attendu : échec (page absente).
- [ ] **Étape 4 : écrire `ui/index.html`** : un seul `<script>`, polices en `@font-face` base64, clair et sombre par `prefers-color-scheme`, `prefers-reduced-motion` respecté.
- [ ] **Étape 5 : lancer `python3 tests/ui_test.py`.** Attendu : OK. Capturer la page en clair et en sombre, la regarder, puis dérouler les critères de vérification du chapitre « Bouton » du cahier.
- [ ] **Étape 6 : montrer la page à l'utilisateur** (prévisualisation en pont simulé), en signalant « Désinstaller » ajouté au pied, et intégrer ses retours.
- [ ] **Étape 7 : commit** « Page de réglage ».

### Task 11: la fenêtre

**Fichiers :**
- Créer : `ui.h`, `ui.c` (copie de DriverSD-Neo, titre « DriverFacecam », 480 × 680 à 96 dpi, minimum 420 × 560), `winutil.h` (copie), `uimsg.h`, `uimsg.c`, `lecteur.h`, `lecteur.c`, `tests/test_uimsg.c`. Modifier : `DriverFacecam.c`, `DriverFacecam.rc` (`RCDATA` 101 `ui/index.html`), `build.cmd`, `tests/pure.list`

**Interfaces :**
- Consomme : messages de la tâche 10, `donnees.h`, `echange.h`, `facecam.h`.
- Produit (`uimsg.h`, sans Windows) :
  - `typedef struct { reglages reg; etat etat; int etat_ok; int facecam; int pixels; int relance; char version[32]; char maj[32]; long long op_id; long long op_depuis; int op_lecteur; } um_modele;` (`facecam` : Facecam branchée ; `pixels` : nombre de points de `pixels.txt`, relu après un étalonnage réussi ; `relance` : 1 si la tâche « relance » existe)
  - `typedef enum { UA_RIEN, UA_REGLAGES, UA_COMMANDE, UA_MAJ, UA_DESINSTALLER } ua_type;` `typedef struct { ua_type type; commande cmd; int lecteur; } um_action;` (`lecteur` à 1 : ouvrir « Facecam corrigée » avant d'écrire la commande, car aucun flux n'est frais)
  - `int um_appliquer(um_modele *m, const char *json, size_t len, long long now_ms, um_action *out)` : `image` met à jour `reg.image` (teinte comprise) avec `image_gardee = 1` ; `ips` met à jour `reg.ips` ; `reinitialiser` remet `reg.image` aux valeurs `RG_DEF_*` (teinte 0) avec `image_gardee = 1`, sans toucher `ips` ; ces deux donnent `UA_REGLAGES` ; `garder` copie `etat.op.proposition` dans `reg.image` ; `masquage` et `lissage` modifient `reg` ; ces quatre donnent `UA_REGLAGES`. `proposer`, `annuler`, `etalonner` donnent `UA_COMMANDE` avec un nouvel `id` (horloge en ms). Message inconnu ou illisible : `UA_RIEN`.
  - `int um_tick(um_modele *m, long long now_ms)` : une opération sans réponse depuis 12 s passe en échec « La caméra ne répond pas » ; renvoie 1 si l'état affiché a changé.
  - `char *um_etat_json(const um_modele *m, long long now_ms)` : le message `etat` de la tâche 10.
- Produit (`lecteur.h`) : `int lec_ouvrir(void)` (lecture de « Facecam corrigée » en 1920 × 1080 par `IMFSourceReader` dans un fil, images jetées) ; `void lec_fermer(void)` ; `int lec_ouvert(void)`.
- Fonctionnement de la fenêtre : à l'ouverture, `df_lire_reglages`. Minuteur de 500 ms : `df_lire_etat`, `fc_presente`, `um_tick`, `ui_post` si l'état a changé. `UA_REGLAGES` : `df_ecrire_reglages`. `UA_COMMANDE` : `lec_ouvrir` si demandé, puis `df_ecrire_commande` ; lecteur fermé 1 s après la fin ou l'échec de l'opération. `UA_DESINSTALLER` : `/desinstaller` (élevé), puis fermeture. Fermer la fenêtre : `lec_fermer`, fin du processus.

- [ ] **Étape 1 : écrire les tests qui échouent** (`tests/test_uimsg.c`) :

```c
CHECK(um_appliquer(&m, J("{\"t\":\"image\",\"auto\":false,\"kelvin\":5600,\"luminosite\":140,\"contraste\":5}"), 0, &a) == 0);
CHECK(a.type == UA_REGLAGES && m.reg.image_gardee && m.reg.image.luminosite == 140);
CHECK(proposer_sans_flux_frais_demande_le_lecteur() && proposer_avec_flux_frais_ne_le_demande_pas());
CHECK(garder_copie_la_proposition());
CHECK(um_appliquer(&m, J("{\"t\":"), 0, &a) == 0 && a.type == UA_RIEN);
CHECK(um_tick(&m, op_depuis + 12001) == 1 && strstr(um_etat_json(&m, now), "La caméra ne répond pas"));   /* vigilance 3 */
CHECK(etat_json_statut_absente_si_facecam_debranchee());
```

- [ ] **Étape 2 : lancer `tests/run.sh`.** Attendu : échec.
- [ ] **Étape 3 : écrire `uimsg.c`, `lecteur.c`, `ui.c`, et relier la fenêtre dans `DriverFacecam.c`.**
- [ ] **Étape 4 : lancer `tests/run.sh`, `tools/check-mingw.sh`, pousser `dev`, CI.** Attendu : verts, exe de moins de 1 Mo.
- [ ] **Étape 5 : essais réels** (Teams ou Caméra ouverte, puis sans application) : curseurs pris en compte en moins d'une seconde ; « Proposer une correction » puis « Annuler » : retour exact, Auto compris ; « Garder », débrancher, rebrancher : réglages réappliqués ; étalonnage objectif couvert : liste cohérente avec celle de l'essai (54 points au zoom 100 %) ; zoom changé avec l'outil d'essai, puis objectif couvert : aucun point chaud visible ; Facecam débranchée pendant une proposition : échec affiché en moins de 13 s.
- [ ] **Étape 6 : commit** « Fenêtre de réglage ».

### Task 12: mises à jour

**Fichiers :**
- Créer : `update.h`, `update.c` (copie, constantes `UPD_API` `https://api.github.com/repos/Ninjathune-Human/DriverFacecam-Custom/releases/latest`, `UPD_PREFIX` `https://github.com/Ninjathune-Human/DriverFacecam-Custom/releases/download/`, `UPD_ASSET` `DriverFacecam.exe`), `updater.h`, `updater.c` (copie sans `upd_place` ni `upd_claim_run`), `sha256.h` (copie), `tests/test_update.c` (copie adaptée). Modifier : `DriverFacecam.c`, `uimsg.c`

**Interfaces :**
- Consomme : de DriverSD-Neo, `upd_fetch_latest`, `upd_download`, `upd_check_async`, `upd_install_async`, `WM_APP_UPDATE`, `WM_APP_UPDATE_DONE`.
- Produit : `int upd_lancer(const unsigned char *data, size_t len)` : écrit `%TEMP%\DriverFacecam-maj\DriverFacecam.exe` et le lance non élevé ; 0 si lancé. La fenêtre se ferme aussitôt ; l'exe temporaire suit le parcours d'installation de la tâche 9 (qui attend que l'ancien exe soit libre).
- Fonctionnement : vérification à l'ouverture de la fenêtre, `maj` dans le message `etat`, `{"t":"maj"}` déclenche téléchargement, contrôle de taille et d'empreinte, puis `upd_lancer`.

- [ ] **Étape 1 : adapter `tests/test_update.c`** (réponse GitHub avec l'actif `DriverFacecam.exe`, actif d'un autre dépôt refusé, empreinte fausse refusée), lancer, voir l'échec, adapter `update.c`, relancer. Attendu : OK.
- [ ] **Étape 2 : écrire `upd_lancer` et le relier.** Pousser `dev`, CI.
- [ ] **Étape 3 : commit** « Mises à jour depuis la fenêtre ». L'essai réel a lieu à la tâche 13, quand deux versions sont publiées.

### Task 13: publication et essais d'acceptation

**Fichiers :**
- Créer : `README.md`, `index.html`, `banner.png`, `tools/banner.py`. Modifier : `release.yml` (publication et tag)

- [ ] **Étape 1 : `release.yml`**, sur le modèle de DriverSD-Neo : version `1.0.${{ github.run_number }}` inscrite dans l'exe et vérifiée, taille inférieure à 1 048 576 octets, publication depuis `main` seulement (`gh release create v1.0.N DriverFacecam.exe --latest`, notes : Windows 11 2022 ou plus récent, Facecam de première génération, double-clic pour installer), puis `git tag -f deploye "$GITHUB_SHA"` et `git push -f origin refs/tags/deploye`.
- [ ] **Étape 2 : README, page et bannière**, sur le modèle de DriverSD-Neo : ce que fait DriverFacecam, installation (double-clic, confirmation Windows), choisir « Facecam corrigée » dans Teams et OBS, étalonnage, proposition de correction, lissage, ce qui est installé et où, désinstallation, dépannage (Facecam gelée, journal), parties à venir, crédits (exemple Microsoft « HWMediaSource », Instrument Sans). Page et bannière vérifiées sur ordinateur et sur iPhone (captures).
- [ ] **Étape 3 : demander à l'utilisateur l'accord pour fusionner `dev` dans `main` et publier.** Avec son accord : fusion, poussée. Attendu : version publiée avec `DriverFacecam.exe`, tag `deploye` déplacé (vérifié par `gh api` et `git ls-remote`).
- [ ] **Étape 4 : essais d'acceptation par l'utilisateur**, les 8 vérifications du §11 de la conception, sur l'exe publié. Puis un commit mineur publié en v1.0.N+1 : mise à jour depuis la fenêtre, une fois avec Teams ouvert (avertissement), une fois en refusant la confirmation Windows (ancienne version intacte, vigilance 5). Corriger ce qui échoue, en partant d'un test qui reproduit le problème quand c'est possible.

### Task 14: icône dans la zone de notification et mise à jour intégrée (ajout du 27/12)

Conception : §8 bis. Modèles : `DriverSD-Neo-Custom.c` (icône, menu, `TaskbarCreated`, lancement au démarrage, thème) et `crates/app/src/update.rs` + `ui/src/main/main.ts` de StreamLight (ligne de mise à jour, recherche manuelle, avancement).

**Fichiers :** `DriverFacecam.c`, `ui.c`/`ui.h`, `uimsg.c`/`uimsg.h`, `updater.c`/`updater.h`, `install.c`, `instpur.h`/`instpur.c`, `ui/index.html`, `DriverFacecam.rc` (icônes claire/sombre, avec point), tests existants (`tests/ui_test.py`, `tests/test_*.c`), `index.html` et `README.md` (ce qui est installé : valeur Run de l'utilisateur ; usage de l'icône).

- [ ] **Étape 1 : tests d'abord** pour la logique pure : analyse des nouveaux arguments, choix de l'icône (thème × point), libellés de mise à jour selon la phase et le pourcentage, résultat de la recherche manuelle, valeur Run attendue, échéances de recherche (60 s puis 24 h).
- [ ] **Étape 2 : appli résidente** : fenêtre cachée ordinaire (pas `HWND_MESSAGE`), icône, menu, une seule copie (la deuxième demande l'ouverture à la première puis s'arrête), fermeture de la fenêtre sans arrêt du processus, minuteur 500 ms et lecteur seulement pendant que la fenêtre est ouverte, lancement au démarrage (HKCU Run, `--fond` sans fenêtre, coché au premier lancement).
- [ ] **Étape 3 : mise à jour** : recherche 60 s puis chaque jour, recherche manuelle depuis la page, avancement du téléchargement envoyé à la page et au menu, point sur l'icône, confirmation gardée si la caméra est utilisée ; après installation, relance de l'appli résidente sans fenêtre et notification « Mise à jour vers vX faite. ».
- [ ] **Étape 4 : installation et désinstallation** : l'installation ferme l'appli résidente de l'utilisateur avant de remplacer l'exe et la relance ensuite (fenêtre ouverte lors d'une première installation, sans fenêtre après une mise à jour) ; la désinstallation la ferme et retire la valeur Run de l'utilisateur qui a installé (SID déjà connu à l'installation).
- [ ] **Étape 5 : page** : ligne « Mettre à jour vers vX » (avec avancement) et bas de page « Version 1.0.N » + « Rechercher une mise à jour » + résultat, selon le cahier des charges design ; captures ordinateur et iPhone.
- [ ] **Étape 6 : vérifications** : CI verte (MSVC /W4 /WX, taille < 1 Mo), exe MinGW de test livré à l'utilisateur.
