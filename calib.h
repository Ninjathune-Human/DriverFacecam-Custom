/* calib.h - etalonnage des pixels chauds (sans Windows). */
#ifndef DFC_CALIB_H
#define DFC_CALIB_H

#include <stdint.h>
#include "camops.h"
#include "frame.h"
#include "reglages.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Plan de luminance w x h octets dans out. -1 pour PF_AUTRE (ou parametres invalides), 0 sinon. */
int luma_extract(const frame *f, uint8_t *out);

/* Pixels chauds communs a a et b (plus de 60 niveaux au-dessus de la mediane 15 x 15), taches 8-connexes,
   tries par y puis x. Renvoie le nombre trouve (au plus max), ou -1 si la memoire manque. */
int calib_detect(const uint8_t *a, const uint8_t *b, int w, int h, defect *out, int max);

typedef struct {
    op_etat etat;
    int phase;                  /* 0 attente de A, 1 attente de B, 2 termine */
    uint64_t t_debut, t_a;
    int zoom0, expo0, zoom_lu, expo_lu;
    int w, h;
    uint8_t *a;                 /* copie de la luminance de A (liberee a la fin) */
    defect defauts[PX_MAX];
    int n;
    char message[160];          /* UTF-8 */
} calib_op;

/* Memorise zoom et exposition auto, passe en zoom 1 (100 %) et exposition auto. */
void calib_begin(calib_op *op, const cam_ops *cam, uint64_t now_ms);
/* A une image apres 1 s, B 1,5 s apres A ; restaure le zoom et l'exposition quelle que soit l'issue. */
op_etat calib_frame(calib_op *op, const frame *f, uint64_t now_ms, const cam_ops *cam);
/* Restaure les reglages et termine en echec « Interrompu ». Sans effet si deja termine. */
void calib_abort(calib_op *op, const cam_ops *cam);

#ifdef __cplusplus
}
#endif

#endif
