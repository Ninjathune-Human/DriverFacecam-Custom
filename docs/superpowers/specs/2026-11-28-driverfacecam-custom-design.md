# DriverFacecam Custom : conception de la partie 1 (le cœur)

Conçu avec l'utilisateur le 28/11/2026, après un essai réussi sur son PC. Les points marqués **(Choix de Claude)** sont des propositions qu'il n'a pas tranchées lui-même.

## 1. Intention

Remplacer Elgato Studio par un « driver » maison très léger pour la webcam **Elgato Facecam de première génération** (USB VID 0x0FD9, PID 0x0078), dans l'esprit de DriverSD-Neo Custom et DriverJBL-Q Custom.

L'utilisateur s'en sert pour deux usages : **streams dans OBS** et **réunions Teams**. Il veut :

- une image sans les pixels chauds de son capteur, qui apparaissent en points clairs dans les zones sombres ;
- une image qui ne fourmille pas, sans perte de piqué ;
- régler la balance des blancs, la luminosité et le contraste, avec une **proposition de correction automatique** ;
- rien qui tourne en permanence.

Le produit est une caméra virtuelle Windows, **« Facecam corrigée »**, que Teams, OBS ou toute autre application choisit comme une caméra normale. Une petite fenêtre, ouverte à la demande, sert aux réglages.

## 2. Objectifs, non-objectifs, anti-objectifs

**Objectifs de la partie 1**

1. « Facecam corrigée » fiable : installation, réactivation automatique, protection contre les gels.
2. Masquage des pixels chauds, avec étalonnage en un clic et prise en compte du zoom.
3. Lissage temporel réglable.
4. Balance des blancs, luminosité, contraste, et proposition de correction automatique.
5. Fenêtre de réglage (maquette validée, §8).
6. Dépôt GitHub, compilation et publication automatiques, mises à jour depuis la fenêtre.

**Non-objectifs (parties suivantes, déjà convenues avec l'utilisateur)**

- Partie 2 : les autres réglages d'image standard (exposition, zoom, saturation, netteté…).
  - À traiter en priorité dans la partie 2 (demande de l'utilisateur, 28/11 au soir) : **fluidité et piqué dans Teams**. Mesuré : 15 images/s seulement dans Teams en faible lumière (mode 30 i/s, pose allongée par l'exposition automatique), contre 58 i/s en mode 60 i/s. Pistes : réglage « Fluidité » qui garde 30 i/s (priorité d'exposition de la Facecam si elle l'accepte, sinon pose limitée à 1/30 s, compensée par la luminosité) ; zoom 100 % (cran 1) remis à chaque branchement, la Facecam repartant au cran 2. Observé le 29/11 : dans Teams la fluidité baisse avec la lumière, dans l'application Caméra (1080p 60 i/s) elle reste à 60 i/s quelles que soient les conditions, mais l'image fourmille beaucoup (pose courte, gain élevé). Le réglage « Fluidité » doit donc traiter aussi le bruit : plafond de gain, lissage temporel plus fort quand le gain monte. Décidé le 27/12 : débruitage IA de NVIDIA (Maxine Video Effects SDK, filtre « Webcam Denoising », Tensor Cores, compatible Ampere), en option, sur la RTX 3080, en 720p 30 i/s ; coût publié d'environ 0,9 ms par image en 720p sur une carte de même puce, impact sur le jeu à mesurer. Écarté le même jour : oidn3-vulkan (bruit de lancer de rayons, entrées albedo et normales obligatoires, alpha).
- Partie 3 : le canal HID propriétaire (enregistrement des réglages dans la caméra, voyant, réduction de bruit matérielle, mode de transfert USB). Le protocole n'est pas documenté ; USBPcap est déjà installé sur le PC pour l'observer.
- Partie 4, optionnelle : plugin DriverSD-Neo pour piloter des préréglages depuis le Stream Deck.
- Mise à jour du firmware de la Facecam : laissée à Elgato (risque de rendre la caméra inutilisable).
- Autres modèles Elgato (Facecam MK.2, Pro, Neo, 4K).

**Anti-objectifs (ce qui serait un échec même si ça marche)**

- Un processus qui reste en mémoire en permanence, ou une icône dans la zone de notification.
- Un flou visible ou une perte de piqué.
- Une image qui change toute seule en plein stream (luminosité qui « respire », couleurs qui dérivent).
- Une traînée derrière les mouvements.
- Une caméra qui gèle et oblige à débrancher sans que rien ne le signale.

## 3. Contraintes

- **Windows 11, build 22621 ou plus récent.** L'API des caméras associées (`MF_VIRTUALCAMERA_ASSOCIATED_CAMERA_SOURCES`) l'exige. Le PC est en 26100 (24H2).
- **Le module de la caméra virtuelle est chargé par le service caméra de Windows (Frame Server), sous le compte Service local.** Il doit donc être dans un dossier que seul un administrateur peut modifier (`C:\Program Files\DriverFacecam`), et son enregistrement COM est dans HKLM. Installer ou mettre à jour le module demande la confirmation de Windows ; c'est accepté par l'utilisateur.
- **La Facecam gèle d'elle-même** quand on la redémarre plusieurs fois rapidement (mesuré sans la caméra virtuelle : gel au 2e démarrage, à 0,2 s du premier). Seul un débranchement la débloquait pendant l'essai.
- ~~Après un débranchement de la Facecam, « Facecam corrigée » cesse de fonctionner jusqu'à ce qu'on la redéclare.~~ Observé pendant l'essai, mais **démenti par les vérifications** (§5 bis) : après un rebranchement, elle a redonné des images sans redéclaration.
- **La position des pixels chauds dépend du zoom de la caméra**, qui est un zoom numérique fait dans la caméra.
- **Les réglages de la caméra sont perdus au débranchement** tant qu'on ne sait pas les enregistrer dans sa mémoire (partie 3).
- Compilation : l'utilisateur n'a pas Visual Studio. Tout se compile en dehors de son PC (GitHub Actions). L'essai a été compilé avec MinGW-w64 sous Linux, sans dépendance hors système.
- Pas de `.cmd` dans la chaîne d'installation : sur ce PC, chaque lancement de `cmd.exe` affiche « Le chemin d'accès spécifié est introuvable », et la copie d'un script a échoué sans explication. L'installeur est un exe.

## 4. Approches envisagées

| Approche | Principe | Décision |
|---|---|---|
| A. Filtre dans OBS | Plugin OBS qui masque et lisse | Écartée : OBS n'est pas installé, et Teams n'en profiterait qu'en gardant OBS ouvert pendant chaque réunion. |
| **B. Caméra virtuelle Windows 11** | Source média qui enveloppe la vraie Facecam (`MFCreateVirtualCamera`, sur le modèle de l'exemple Microsoft « HWMediaSource ») | **Retenue par l'utilisateur.** Un seul correctif pour toutes les applications, rien de résident. |
| C. Filtre greffé sur le pilote (DMFT) | Transformation insérée dans le pilote de la Facecam | Écartée : exige un paquet de pilote signé par Microsoft. |

Pour la correction d'image, deux options ont été présentées : une correction continue dans le module (style auto-niveaux), ou une **proposition ponctuelle appliquée dans la caméra**. L'utilisateur a retenu la seconde (§7.5).

## 5. Ce que l'essai a établi (28/11/2026)

Sources de l'essai dans `essai/` (C++, MinGW). Mesures sur le PC de l'utilisateur :

- La caméra virtuelle fonctionne : Windows fournit la Facecam au module, en NV12 par tampon GPU (application Caméra) comme en UYVY par tampon mémoire (lecteur Media Foundation). 14 255 images servies en 8 minutes sans incident.
- Masquage : sur une image noire, les deux pixels chauds les plus forts passent de 173 et 170 à 2 et 20 (niveau du bruit). Aucun des 54 pixels repérés ne dépasse 60 avec masquage, contre 11 sans.
- Lissage temporel à force 60 : fourmillement −50 % (écart moyen d'une image à la suivante, de 2,26 à 1,13), détails fins conservés (109 % de l'énergie de l'image moyenne). Sur séquence de synthèse : aucune traînée mesurable en mouvement rapide (6 px/image) ni lent (1 px/image). Coût : environ 2,2 ms par image 1080p (AVX2).
- Zoom : le passage de « 120 % » (affiché par Elgato Studio) à 100 % correspond à un zoom centré de facteur 1,091 ; avec ce modèle, 4 pixels chauds se recalent à moins de 2 px.
- Lecture du zoom par `KSPROPERTY_CAMERACONTROL_ZOOM` : valeur brute 1 au zoom 100 %. La lecture a échoué (0x80070018) dans certaines sessions ; à fiabiliser.
- Le service caméra n'a jamais planté à cause du module (aucun rapport d'erreur Windows).

## 5 bis. Résultats des vérifications (28/11/2026, trois passages sur le PC)

Outils : modes `Verif`, `Relance`, `Verif3` de `essai/src/setup.cpp`, DLL d'essai v6. Journaux relus : `verif.log`, `vcam.log`.

1. **Teams** liste « Facecam corrigée ». Au premier passage, il l'a ouverte en **MJPG 1280 × 720**, format compressé que le module ne peut pas corriger. Avec la DLL qui ne propose que les formats non compressés (NV12, YUY2, UYVY, RGB32 ; 18 formats réduits à 12 sur le flux principal), Teams a choisi **NV12 1280 × 720 à 30 i/s**, masquage et lissage actifs (943 images en 58 s). L'application Caméra prend NV12 1920 × 1080 (tampon GPU). **OBS n'est pas installé : vérification reportée à la tâche 9.**
2. **Réglage pendant un flux** : le module a réglé la luminosité de la Facecam par `IKsControl` sur la source interne pendant que l'application Caméra s'en servait (220, relu 220, puis 128, relu 128), et l'effet était visible. La relecture des fichiers toutes les 500 ms suffit.
3. **Gels** : ils arrivent aussi en usage normal. Un troisième démarrage par l'application Caméra, 11 s après le précédent et sans requête particulière, n'a reçu aucune image (puis `Start` bloqué 5 s). Dix démarrages espacés de 1,3 s, eux, n'ont pas gelé. Le délai de 2 s reste utile mais ne suffit pas : la détection et la relance sont nécessaires. `pnputil /restart-device` sur l'instance `USB\VID_0FD9&PID_0078&MI_00\…` répond 0 et la Facecam redonne des images juste après, **mais l'effet sur une Facecam vraiment gelée n'a pas pu être observé** (à vérifier à la tâche 9). Le Service local peut écrire dans le journal Application (source enregistrée par l'installeur).
4. **Branchement** : sur 1 151 journaux Windows, aucun événement d'arrivée de la Facecam ; seul l'arrachement est noté (`Microsoft-Windows-Kernel-PnP/Device Management`, événement 1010). Mais **après un rebranchement, « Facecam corrigée » a redonné des images sans redéclaration** (253 puis 449 images). Décision : pas de déclencheur au branchement (§7.2).
5. **Zoom** : lu sans erreur dès la première image du flux (lu avant `Start`, il échouait en 0x80070018). La première requête `IKsControl` après ouverture échoue parfois en 0x80070018, la suivante réussit : une nouvelle tentative suffit. **Facteur d'échelle = (9 + zoom brut) / 10**, zoom centré sur le centre de l'image (959,5 ; 539,5) : mesuré pour les crans 2 à 12 à 0,002 près, et 4,02 au cran 31. **Après un rebranchement, la Facecam repart au cran 2** (sa valeur par défaut), soit +10 % : la prise en compte du zoom est indispensable.
6. **Commandes UVC** (plage, pas, défaut) : luminosité 0 à 255, 1, 128 ; contraste 0 à 10, 1, 3 ; balance des blancs 2800 à 12 500 K, 100, 3200, auto par défaut ; zoom 1 à 31, 1, 2 ; exposition −13 à −2, 1, −6, auto par défaut.
7. **Formats natifs** de la Facecam (flux principal) : UYVY, NV12 et MJPG en 1920 × 1080, 1280 × 720 et 960 × 540, à 30 et 60 i/s. Un second flux (photo, 1 i/s) existe jusqu'à 4128 × 3096.

## 6. Architecture

| Élément | Emplacement | Rôle |
|---|---|---|
| `DriverFacecam.exe` | `C:\Program Files\DriverFacecam\` | Fenêtre de réglage, installeur, désinstalleur, réactivation (selon les arguments). |
| `FacecamVCam.dll` | `C:\Program Files\DriverFacecam\` | Source média de « Facecam corrigée », chargée par le service caméra. |
| Journal, état, étalonnage (pixels chauds) | `C:\ProgramData\DriverFacecam\` (dossier du module) | Écrits par le module (Service local) et par l'installeur ; lecture seule pour les utilisateurs. |
| Réglages, commandes, journal de la fenêtre | `C:\ProgramData\DriverFacecam\reglages\` (dossier des réglages) | Écrits par la fenêtre (utilisateur) ; le module ne fait qu'y lire, sans suivre de lien. Aucun processus privilégié n'écrit dans un dossier que les utilisateurs peuvent modifier. |
| Tâche « DriverFacecam : réactivation » | Planificateur de tâches, utilisateur courant | Redéclare la caméra et réapplique les réglages gardés. |
| Tâche « DriverFacecam : relance » | Planificateur de tâches, SYSTEM | Redémarre la Facecam par logiciel quand le module signale un gel. |

**(Choix de Claude)** L'exe est dans Program Files avec la DLL, contrairement à DriverSD-Neo (`%LOCALAPPDATA%`), parce que les tâches planifiées et le module ne doivent lancer ou lire que des fichiers protégés en écriture.

La fenêtre est une interface HTML dans WebView2, comme DriverSD-Neo, pour la même allure et la même technique.

## 7. Fonctionnement

### 7.1 Installation et désinstallation

- **Installation**, au premier lancement de l'exe téléchargé (il demande les droits administrateur) :
  1. copie de l'exe et de la DLL dans `C:\Program Files\DriverFacecam\` (arrêt préalable des services `FrameServerMonitor` et `FrameServer` si la DLL est déjà chargée) ;
  2. enregistrement COM de la DLL ;
  3. dossier `C:\ProgramData\DriverFacecam\` avec ses droits ;
  4. création des deux tâches planifiées et d'une source « DriverFacecam » dans le journal d'événements Windows ;
  5. déclaration de « Facecam corrigée » ;
  6. raccourci dans le menu Démarrer et entrée dans « Applications installées » ;
  7. ouverture de la fenêtre.
- **(Choix de Claude)** L'installation retire d'abord l'essai du 28/11 (caméra virtuelle « Facecam corrigée » de l'essai, CLSID `{5F3A9C21-7D4E-4B8A-9E61-2C8F0B47D395}`, dossiers `C:\Program Files\FacecamVCam` et `C:\ProgramData\FacecamVCam`), pour qu'il n'existe jamais deux caméras du même nom.
- **(Choix de Claude)** La liste de pixels chauds de l'essai (`essai/pixels-zoom100.txt`, 54 points) sert de liste initiale : le masquage marche avant le premier étalonnage.
- **(Choix de Claude)** Caméra virtuelle déclarée pour l'utilisateur courant (`MFVirtualCameraAccess_CurrentUser`), comme pendant l'essai.
- **Désinstallation**, depuis la fenêtre ou « Applications installées » de Windows : retrait de la caméra virtuelle, des tâches, de l'enregistrement COM et des fichiers. La configuration dans ProgramData est proposée à la suppression.
- Rien ne reste en mémoire après l'installation.

### 7.2 Réactivation automatique

- La tâche « réactivation » se déclenche **à l'ouverture de session** seulement. Elle lance `DriverFacecam.exe /reactiver`, qui redéclare « Facecam corrigée » par sécurité et se termine.
- Pas de déclencheur au branchement : Windows n'écrit aucun événement d'arrivée de la Facecam (§5 bis), et la caméra virtuelle fonctionne sans redéclaration après un rebranchement.
- Les réglages gardés sont réappliqués par le module à chaque démarrage du flux (§7.5), ce qui couvre chaque branchement.

### 7.3 Protection contre les gels

- **Délai minimal entre deux démarrages** de la vraie Facecam : 2 s **(Choix de Claude)**. Si une application redémarre la caméra plus vite, le module retarde le démarrage.
- **Détection :** si aucune image n'arrive 4 s après un démarrage, le module écrit un événement dans le journal Windows.
- **Relance :** la tâche « relance » (SYSTEM), déclenchée par cet événement, redémarre la Facecam (`pnputil /restart-device` sur son identifiant d'instance), puis lance la réactivation.
- Il faut **vérifier qu'un redémarrage logiciel débloque la Facecam** comme un débranchement. Sinon, la fenêtre affiche « Facecam gelée : débranche-la et rebranche-la », et rien de plus.
- La fenêtre affiche l'état : « Facecam corrigée active », « Facecam absente », « Facecam gelée ».

### 7.4 Pixels chauds

- **Étalonnage**, bouton « Étalonner » :
  1. la fenêtre demande de couvrir l'objectif ;
  2. elle passe la caméra en zoom 100 % et en exposition automatique le temps de la mesure, puis restaure les réglages ;
  3. elle lit deux images à 1,5 s d'intervalle ;
  4. elle retient les points présents aux mêmes coordonnées dans les deux images, à plus de 60 niveaux au-dessus de la médiane locale (fenêtre 15 × 15) ;
  5. rayon 3 si le point s'étend sur 5 px ou plus, 2 sinon ;
  6. elle enregistre la liste (coordonnées au zoom 100 %) et affiche le nombre trouvé.
- **Masquage** dans le module (algorithme de `essai/src/mask.cpp`) : chaque carré est remplacé par une interpolation depuis les pixels qui l'entourent, sur la luma et la chroma, pour NV12, YUY2, UYVY et RGB32.
- **Formats proposés** : la caméra virtuelle ne propose aux applications que ces quatre formats non compressés (jamais MJPG), pour que la correction s'applique partout (§5 bis, point 1).
- **Zoom :** au démarrage du flux, le module lit le zoom de la caméra et recalcule les positions (zoom centré). La correspondance entre valeur brute de zoom et facteur d'échelle est à établir par mesure ; un point est déjà connu (« 120 % » d'Elgato Studio = facteur 1,091). Si le zoom est illisible, le module garde le dernier zoom connu et le note au journal.
- Interrupteur pour couper le masquage.

### 7.5 Balance des blancs, luminosité, contraste et proposition de correction

- **Curseurs** : balance des blancs (2800 à 12 500 K, pas de 100), luminosité (0 à 255), contraste (0 à 10), plus un interrupteur **Auto** pour la balance des blancs de la caméra. Ce sont les commandes UVC standard de la Facecam : le réglage se fait dans la caméra, sans calcul pour le PC.
- **« Proposer une correction »**, seul bouton principal de la fenêtre :
  - analyse des images en cours, puis réglage des trois valeurs en boucle fermée (2 ou 3 passes, environ 1 s) ;
  - cibles **(Choix de Claude)** : couleur moyenne neutre sur les zones ni sombres ni saturées ; luminance moyenne pondérée au centre autour de 45 % ; étendue entre les centiles 2 et 98 d'environ 85 % de la plage, avec moins de 1 % de pixels écrêtés ;
  - la proposition coupe la balance des blancs automatique ;
  - « Garder » prend la place exacte de « Proposer une correction », « Annuler » à côté ; « Annuler » rétablit les valeurs précédentes, y compris l'état Auto.
- **Ajouts validés le 27/12** (« Oui ») :
  - **Images/s : 30 · 60**, deux boutons en tête de la section Image, **60 par défaut**. « Facecam corrigée » n'annonce plus que les formats à ce rythme ; le changement vaut à la prochaine ouverture de la caméra par l'application (ligne discrète dans la fenêtre : « Pris en compte à la prochaine ouverture de la caméra »).
  - **Teinte** (vert ↔ magenta), de -100 à 100, 0 par défaut, sous la balance des blancs, comme dans StreamLight. La Facecam n'a pas cette commande : le module la calcule sur la chrominance de l'image, après le lissage ; à 0, image strictement inchangée.
  - **« Réinitialiser »** (bouton secondaire, à gauche de « Proposer une correction ») : remet balance des blancs, luminosité, contraste aux valeurs de la caméra (Auto, 128, 3) et la teinte à 0 ; ne touche pas aux images/s.
  - **(Choix de Claude)** Pas de miroir (StreamLight le gère par scène, Teams retourne l'image lui-même) ; fenêtre non résidente, sans icône près de l'horloge.
- **Réglages gardés** : enregistrés dans la configuration et **réappliqués à chaque branchement** par la réactivation. Mention en bas de la fenêtre : « Réappliqués à chaque branchement ».
- Pas d'aperçu dans la fenêtre : l'utilisateur voit l'effet dans OBS ou Teams.

**À trancher par le constructeur**, en le vérifiant tôt : comment la fenêtre règle la caméra et obtient des images pendant qu'une application utilise « Facecam corrigée » (la vraie Facecam est alors réservée à la caméra virtuelle). Pistes, dans l'ordre :

1. `IMFVirtualCamera::SendCameraProperty`, relayé par le module vers la Facecam, avec un jeu de propriétés maison pour lire les statistiques d'image calculées par le module ;
2. un échange par fichiers dans ProgramData, que le module relit deux fois par seconde (méthode éprouvée pendant l'essai) : la fenêtre écrit `reglages.json` et `commande.json` dans le dossier des réglages, que le module lit sans jamais les modifier (une commande porte l'heure de sa demande en ms et n'est exécutée qu'une fois, dans les 15 s) ; le module écrit `etat.json` et `pixels.txt` dans le sien, que la fenêtre lit ;
3. quand aucune application n'utilise la caméra, la fenêtre l'ouvre elle-même le temps de la mesure.

### 7.6 Lissage temporel

- Algorithme de `essai/src/denoise.cpp`, appliqué après le masquage. Chaque échantillon est moyenné avec son historique tant qu'il varie de moins d'un seuil, et repris tel quel au-delà de deux fois ce seuil, avec une transition entre les deux.
- Force de 0 à 100, **60 par défaut** ; seuil de 2 à 10 niveaux ; part de l'image courante de 100 % à 25 %.
- Prise en compte en moins d'une seconde, même pendant un flux.
- Deux versions du calcul : AVX2 si le processeur l'a, SSE2 sinon.

### 7.7 Journal

`C:\ProgramData\DriverFacecam\journal.log` (module et installeur), et `reglages\journal-fenetre.log` pour la fenêtre, limités en taille **(Choix de Claude : 1 Mo, puis l'ancien est renommé `.old`)**. Le module y note les démarrages, le nombre d'images par session, les gels, le zoom et les changements de réglage.

## 8. Fenêtre de réglage

Maquette validée par l'utilisateur :

- **En-tête** : « DriverFacecam » et l'état de la caméra (point de couleur et libellé).
- **Section « Image »**, repliable avec chevron : images/s (30 · 60), balance des blancs (curseur, valeur en K, interrupteur Auto), teinte, luminosité, contraste, ligne de message, puis « Réinitialiser » et « Proposer une correction » à droite (ajouts du 27/12, §7.5).
- **Section « Correction »**, repliable avec chevron : « Pixels chauds » (nombre masqué, zoom de référence, interrupteur), bouton « Étalonner », « Lissage » (curseur 0 à 100).
- **Pied** : numéro de version, « Réappliqués à chaque branchement », et emplacement du bouton de mise à jour quand une version existe.
- Ouverte à la demande depuis le menu Démarrer ; fermer la fenêtre ferme l'application.
- Respect du cahier des charges design de l'utilisateur : boutons pilule, un seul bouton principal, chevrons d'état, commandes qui ne changent jamais de place, souris, clavier et tactile.
- **(Choix de Claude)** Police Instrument Sans et thème clair ou sombre selon Windows, comme DriverSD-Neo.

### 8 bis. Icône dans la zone de notification et mise à jour intégrée (validé le 27/12, 11 h 40)

Remplace la règle « fenêtre non résidente » du §7.5.

- **Appli résidente**, sur le modèle de DriverSD-Neo : un processus par session, droits de l'utilisateur, icône de caméra monochrome dans les icônes cachées, qui suit le thème clair ou sombre et revient après un redémarrage de l'Explorateur (`TaskbarCreated`).
- **Clic gauche** : ouvre la fenêtre de réglage (ou la ramène devant). Fermer la fenêtre libère WebView2 et le lecteur ; l'icône reste.
- **Clic droit** : menu « Mettre à jour vers vX » (seulement si une version est disponible ; grisé « en cours » pendant l'opération), état de la caméra (non cliquable), « Lancer au démarrage de Windows » (case, cochée au premier lancement), « Quitter ».
- **Une seule copie** : relancer l'exe (menu Démarrer) ouvre la fenêtre de la copie déjà lancée et s'arrête. Le lancement au démarrage de Windows n'ouvre pas la fenêtre.
- **Mise à jour**, sur le modèle de StreamLight :
  - recherche 60 s après le démarrage, puis une fois par jour ;
  - version disponible : point sur l'icône, ligne « Mettre à jour vers vX » dans la fenêtre et dans le menu ;
  - pendant l'opération : « Téléchargement… N % », puis « Installation… », commande inactive ;
  - bas de la fenêtre : « Version 1.0.N », bouton « Rechercher une mise à jour », résultat (« DriverFacecam est à jour. », « Mise à jour disponible : vX. », « Recherche impossible : vérifie la connexion à Internet. ») ;
  - caméra utilisée : confirmation actuelle gardée ;
  - après l'installation, l'appli se relance seule (sans ouvrir la fenêtre) et annonce « Mise à jour vers vX faite. » par une notification de l'icône.
- **Désinstallation** : ferme l'appli résidente avant de supprimer les fichiers, et retire le lancement au démarrage.

## 9. Publication et mises à jour

- Dépôt `ninjathune-human/DriverFacecam-Custom`, compilé par GitHub Actions, version `v1.0.N` (N = numéro du workflow). Bannière, `index.html` pour GitHub Pages, README en français.
- Après chaque publication réussie, le workflow déplace le tag `deploye` sur le commit publié.
- **Mises à jour** depuis la fenêtre, comme DriverSD-Neo : vérification à l'ouverture de la fenêtre (elle n'est pas résidente), pastille, téléchargement depuis les releases GitHub, contrôle de l'empreinte SHA-256. Le remplacement des fichiers de Program Files demande la confirmation de Windows.
- **(Choix de Claude)** Remplacer la DLL oblige à arrêter le service caméra. Si une application utilise « Facecam corrigée », la fenêtre prévient que l'image sera coupée quelques secondes et attend la confirmation.

## 9 bis. Points à vérifier en premier

Avant de construire la fenêtre, le plan commence par ces vérifications, car elles peuvent changer la solution :

1. Teams (nouvelle version) et OBS listent et utilisent « Facecam corrigée ».
2. Dialogue fenêtre / module pendant qu'une application utilise la caméra (§7.5).
3. Redémarrage logiciel d'une Facecam gelée (§7.3).
4. Déclencheur de la tâche au branchement (§7.2).
5. Lecture fiable du zoom et correspondance avec le facteur d'échelle (§7.4).

## 10. Laissé au constructeur

- Langage (C ou C++) et outils de compilation, tant que le résultat ne dépend que de DLL système et que la DLL est compilée sans exceptions qui traversent COM.
- Format des fichiers de configuration.
- Mécanisme exact de dialogue fenêtre / module (§7.5).
- Événement déclencheur du branchement (§7.2).
- Correspondance valeur de zoom / facteur d'échelle (§7.4).
- Organisation du code de la fenêtre WebView2.

## 11. Vérifications attendues sur le PC de l'utilisateur

1. Installation par un double-clic, sans script.
2. Teams et OBS voient « Facecam corrigée » ; l'image est masquée et lissée.
3. Débrancher puis rebrancher la Facecam : « Facecam corrigée » revient seule, réglages gardés réappliqués.
4. Redémarrages rapides de la caméra : pas de gel, ou gel détecté et relance automatique.
5. Étalonnage objectif couvert : liste cohérente avec celle de l'essai (54 points au zoom 100 %).
6. Changement de zoom : les pixels chauds restent masqués.
7. « Proposer une correction » puis « Annuler » : retour exact à l'état précédent.
8. Aucun processus DriverFacecam en mémoire une fois la fenêtre fermée.
