/* zoom.h - effet du zoom de la Facecam sur la position des pixels chauds (sans Windows). */
#ifndef DFC_ZOOM_H
#define DFC_ZOOM_H

#include "reglages.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ZOOM_CX 959.5
#define ZOOM_CY 539.5

/* Echelle pour la valeur brute du zoom (bornee a 1..31) : (9 + raw) / 10, mesure sur le PC. */
double zoom_scale(int raw);

/* Zoom centre sur (ZOOM_CX, ZOOM_CY) : x' = cx + (x - cx) * s arrondi (demi loin de zero),
   r' = max(r, arrondi(r * s)). Les points sortis de l'image sont retires. out ne doit pas
   recouvrir in. Renvoie le nombre de points ecrits dans out (au plus n). */
int zoom_apply(const defect *in, int n, double s, defect *out);

#ifdef __cplusplus
}
#endif

#endif
