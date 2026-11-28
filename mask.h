/* mask.h - masquage des pixels chauds : interpolation depuis les pixels voisins (sans Windows). */
#ifndef DFC_MASK_H
#define DFC_MASK_H

#include "frame.h"
#include "reglages.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Remplace un petit carre autour de chacun des n defauts (coordonnees 1920 x 1080 au zoom 100 %,
   mises a l'echelle de l'image). PF_AUTRE : image intacte. */
void mask_frame(const frame *f, const defect *d, int n);

#ifdef __cplusplus
}
#endif

#endif
