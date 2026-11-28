/* denoise.h - lissage temporel adaptatif au mouvement (sans Windows).
   Chaque octet de l'image (Y, U, V ou canal RGB32) est moyenne avec son historique tant qu'il varie peu
   (bruit), et repris tel quel des qu'il varie fortement (mouvement). Aucun flou spatial : le pique de
   l'image est conserve. Algorithme de l'outil d'essai (essai/src/denoise.cpp), reproduit a l'identique. */
#ifndef DFC_DENOISE_H
#define DFC_DENOISE_H

#include <stdint.h>
#include "frame.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct denoiser denoiser;

/* NULL si la memoire manque. Le noyau (AVX2 si le processeur l'a, SSE2 sinon) est choisi ici, une fois. */
denoiser *dn_new(void);
void dn_free(denoiser *d);                  /* NULL accepte */
void dn_reset(denoiser *d);                 /* oublie l'historique ; NULL accepte */

/* Lisse l'image en place. force : 0 a 100 (au-dela : 100).
   Force <= 0, PF_AUTRE ou image invalide : image intacte, etat remis a zero.
   Premiere image, ou changement de format ou de taille : etat initialise sur l'image recue, laissee intacte.
   Allocation impossible : image intacte, etat remis a zero. */
void dn_apply(denoiser *d, const frame *f, int force);

/* Noyaux : n octets p et leur etat s (valeur lissee en 1/16 de niveau, de 0 a 4080), avec les
   parametres d'une force de 0 a 100 :
     t = 32 + force * 16 * 8 / 100,  k = 256 - force * 192 / 100,  c = (256 - k) * (65536 / t).
   Les trois donnent exactement le meme resultat. dn_kernel_avx2 seulement si dn_has_avx2(). */
void dn_kernel_ref(uint8_t *p, uint16_t *s, int n, int t, int k, int c);
void dn_kernel_sse2(uint8_t *p, uint16_t *s, int n, int t, int k, int c);
void dn_kernel_avx2(uint8_t *p, uint16_t *s, int n, int t, int k, int c);
int dn_has_avx2(void);

#ifdef __cplusplus
}
#endif

#endif
