/* propose.h - proposition de correction d'image : mesures sur l'image, puis reglage de la balance des blancs,
   de la luminosite et du contraste de la camera en boucle fermee (sans Windows). */
#ifndef DFC_PROPOSE_H
#define DFC_PROPOSE_H

#include <stdint.h>
#include "camops.h"
#include "frame.h"
#include "reglages.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Mesures en YCbCr sur 0..255 (RGB32 converti en BT.601 pleine echelle).
   y_centre : moyenne de Y, poids 2 dans le quart central ; p2, p98 : centiles de Y ;
   ecretes : part (0 a 1) des pixels a Y <= 5 ou Y >= 250 ; chaud : moyenne de Cr - Cb sur les n_neutres
   pixels neutres (40 <= Y <= 220 et |Cb - 128| + |Cr - 128| <= 40), 0 s'il n'y en a pas. */
typedef struct { double y_centre; int p2, p98; double ecretes; double chaud; int n_neutres; } img_stats;

/* Mesure un pixel sur deux, une ligne sur deux (le premier pixel de chaque bloc 2 x 2) : travail borne,
   et la chroma sous-echantillonnee (NV12, YUY2, UYVY) est lue sans depasser le tampon, meme en taille impaire.
   Renvoie 0, ou -1 pour PF_AUTRE ou une image invalide (aucun pixel mesurable). */
int prop_stats(const frame *f, img_stats *s);

/* Cibles : |chaud| <= 2 (atteinte sans pixel neutre) ; y_centre = 115 +/- 8 ; p98 - p2 = 217 +/- 15 avec
   ecretes < 1 %. Renvoie 1 si les trois sont atteintes (next = cur), 0 sinon (next = reglage suivant).
   next->auto_bb vaut toujours 0. Modele nominal : chaud = 0,12 x (mired(scene) - mired(reglage)), donc image
   trop chaude -> kelvin baisse, trop froide -> monte (au pas de 100, borne) ; Y monte de 0,5 par pas de
   luminosite ; contraste par pas de 1, pivot sur 128 avec un gain 0,6 + 0,08 x contraste. */
int prop_step(const img_stats *s, const image_vals *cur, image_vals *next);

typedef struct {
    op_etat etat;
    int termine;                /* 1 apres OP_FINI ou OP_ECHEC */
    int erreur_reglage;         /* la coupure de l'auto a echoue dans prop_begin */
    int sans_couleur;           /* moins de 1 % de pixels neutres a la premiere mesure : balance remise */
    uint64_t t_debut, t_reglage;
    image_vals cur;             /* valeurs appliquees a la camera */
    int a_prec;                 /* une mesure precedente existe (pour les pentes) */
    img_stats st_prec;
    image_vals v_prec;          /* valeurs en vigueur lors de la mesure precedente */
    double g_coul, g_lum;       /* pentes estimees : (Cr - Cb) par mired, Y par pas de luminosite */
    int passes;                 /* mesures suivies d'une decision */
    image_vals avant, proposition;
    char message[160];          /* UTF-8 */
} prop_op;

/* Lit avant (auto compris) et coupe l'auto. Auto, luminosite ou contraste illisible : OP_ECHEC immediat
   « Réglage de la caméra impossible », rien n'est regle. Kelvin illisible : la proposition part de
   RG_DEF_KELVIN, regle explicitement. */
void prop_begin(prop_op *op, const cam_ops *cam, uint64_t now_ms);

/* Une mesure sur la premiere image 400 ms au moins apres chaque reglage, 3 passes au plus, 5 s au plus depuis
   prop_begin. Premiere mesure avec moins de 1 % de pixels neutres : balance des blancs remise comme avant
   (kelvin puis auto), exclue des cibles ensuite, et message suffixe de « ; balance des blancs inchangée
   (aucune zone neutre) ». OP_FINI : proposition = valeurs appliquees, laissees dans la camera (Garder ou
   Annuler). OP_ECHEC : avant remis par prop_restore. Une fois termine, renvoie l'etat final sans rien faire. */
op_etat prop_frame(prop_op *op, const frame *f, uint64_t now_ms, const cam_ops *cam);

/* Termine une operation en cours en OP_ECHEC « Interrompu », sans toucher la camera. Sans effet si deja
   terminee. */
void prop_abort(prop_op *op);

/* Remet exactement v : auto coupe en premier si v->auto_bb vaut 0 ; puis kelvin, luminosite, contraste ;
   auto remis en dernier si v->auto_bb vaut 1. Un reglage refuse n'empeche pas les suivants. */
void prop_restore(const image_vals *v, const cam_ops *cam);

#ifdef __cplusplus
}
#endif

#endif
