![DriverFacecam Custom](banner.png)

# DriverFacecam Custom

**FR.** Remplace Elgato Studio pour la Facecam d'Elgato de première génération. Une caméra virtuelle Windows, « Facecam corrigée », que Teams, OBS ou toute autre application choisit comme une caméra normale : sans pixels chauds, sans fourmillement, sans perte de piqué, avec une simple icône près de l'horloge.

**EN.** A replacement for Elgato Studio for the first-generation Elgato Facecam. A Windows virtual camera, "Facecam corrigée", that Teams, OBS or any other app picks like a regular camera: no hot pixels, no shimmering noise, no loss of sharpness, with just a tray icon near the clock.

## Principes / How it works

- **FR.** Le service caméra de Windows charge un petit module qui enveloppe la vraie Facecam, masque ses pixels chauds (étalonnés en un clic, recalés selon le zoom), puis lisse le bruit d'une image à l'autre sans traînée. Balance des blancs, luminosité et contraste se règlent dans la caméra elle-même, avec une proposition de correction automatique. Une icône dans les icônes cachées ouvre une petite fenêtre de réglage et installe les mises à jour, cherchées chaque jour ; fermée, la fenêtre libère sa mémoire. Installation par un double-clic : [mode d'emploi](https://ninjathune-human.github.io/DriverFacecam-Custom/) ([index.html](index.html)).
- **EN.** Windows' camera service loads a small module that wraps the real Facecam, masks its hot pixels (one-click calibration, adjusted for zoom), then smooths frame-to-frame noise without ghosting. White balance, brightness and contrast are set in the camera itself, with an automatic correction proposal. A tray icon opens a small settings window and installs updates, checked daily; once closed, the window frees its memory. One double-click to install: [guide (French)](https://ninjathune-human.github.io/DriverFacecam-Custom/) ([index.html](index.html)).

Windows 11 22H2 ou plus récent / or later. Facecam de première génération uniquement / first generation only.

## Licences / Licenses

- DriverFacecam Custom : [MIT](LICENSE), © 2026 Ninjathune.
- Instrument Sans (fenêtre, page, bannière / window, page, banner) : © 2022 The Instrument Sans Project Authors, [SIL Open Font License 1.1](https://openfontlicense.org).
- Caméra virtuelle d'après l'exemple Microsoft « HWMediaSource » / virtual camera based on Microsoft's "HWMediaSource" sample ([Windows-Camera](https://github.com/microsoft/Windows-Camera), MIT).

Elgato et Facecam sont des marques de leur propriétaire ; projet indépendant, non affilié à Elgato. / Elgato and Facecam are trademarks of their owner; independent project, not affiliated with Elgato.
