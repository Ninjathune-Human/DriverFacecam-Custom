/* teinte.h - teinte vert / magenta calculee sur l'image (sans Windows). La Facecam n'a pas cette commande. */
#ifndef DFC_TEINTE_H
#define DFC_TEINTE_H

#include "frame.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Teinte de -100 (vert) a 100 (magenta), bornee ; en place, sur NV12, YUY2, UYVY et RGB32 (autre format : rien).
   0 : image strictement inchangee. YUV : U et V decales dans le meme sens (magenta : en hausse), bornes a
   16..240, luma intacte. RGB32 : gain du vert (magenta : vert attenue) ou du rouge et du bleu (vert), environ
   65 % a +-100. Une table par appel, aucun calcul flottant par pixel. */
void te_appliquer(frame *f, int teinte);

#ifdef __cplusplus
}
#endif

#endif
