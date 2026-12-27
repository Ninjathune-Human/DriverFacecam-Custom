/* pipeline.h - chaine d'images de la camera virtuelle : etalonnage, masquage, lissage, proposition, teinte
   (sans Windows). Appelee a chaque image par le service camera de Windows.

   Fils : le pipeline n'est pas thread-safe. L'appelant serialise tous les appels pl_* avec un seul verrou. */
#ifndef DFC_PIPELINE_H
#define DFC_PIPELINE_H

#include <stdint.h>
#include "camops.h"
#include "echange.h"
#include "frame.h"
#include "reglages.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pipeline pipeline;

/* NULL si la memoire manque. */
pipeline *pl_new(void);
void pl_free(pipeline *p);                  /* NULL accepte */

/* Memorise les reglages. cam NULL hors flux : rien d'autre. Pendant un flux (apres la premiere image), une
   image gardee qui change est appliquee a la camera (auto coupe d'abord, remis en dernier). Lissage et
   masquage prennent effet a l'image suivante. */
void pl_reglages(pipeline *p, const reglages *r, const cam_ops *cam);

/* Liste des pixels chauds au zoom 100 %. */
void pl_defauts(pipeline *p, const defect *d, int n);

/* Nouveau flux. Abandonne une operation en cours (etalonnage : calib_abort ; proposition : prop_abort),
   echec « Interrompu ». Ne touche PAS la camera (cam est ignore) : avant la premiere image, la lecture du
   zoom echoue. */
void pl_debut(pipeline *p, const cam_ops *cam, uint64_t now_ms);

/* Commande : proposer, annuler, etalonner. Ignoree si une autre operation est en cours (annuler : seulement
   une proposition en cours ou terminee avec succes). */
void pl_commande(pipeline *p, const commande *c, const cam_ops *cam, uint64_t now_ms);

/* Traite une image, en place. A la premiere : lit le zoom (jusqu'a 3 essais sur les images suivantes, puis
   dernier zoom connu, 1 au depart), lit les valeurs de la camera (chaque lecture reessayee une fois) et
   applique l'image gardee. Ensuite, dans cet ordre : etape d'etalonnage sur l'image brute, masquage (liste
   transformee par le zoom, sauf si masquage vaut 0 ou PF_AUTRE), lissage, etape de proposition, teinte (celle
   des reglages, meme non gardes : 0 alors ; ce n'est pas une commande de la camera).
   Renvoie 1 si l'etat de l'operation a change. */
int pl_image(pipeline *p, const frame *f, const cam_ops *cam, uint64_t now_ms);

/* Fin du flux : une operation en cours est abandonnee comme dans pl_debut. */
void pl_fin(pipeline *p);

/* Etat courant. maj, ms_image et gel sont laisses a 0 : l'appelant les renseigne. flux vaut 1 entre pl_debut
   et pl_fin. */
void pl_etat(const pipeline *p, etat *out);

/* 1 si le zoom a ete lu dans ce flux, 0 si le dernier zoom connu est utilise (a noter au journal). */
int pl_zoom_lu(const pipeline *p);

/* Apres un etalonnage reussi : la nouvelle liste (zoom 100 %, deja utilisee pour masquer), rendue une seule
   fois pour etre enregistree. Renvoie son nombre de points (au plus max), ou -1 s'il n'y en a pas. */
int pl_prendre_pixels(pipeline *p, defect *out, int max);

/* Pour les tests : nombre de recalculs de la liste transformee par le zoom. */
int pl_nb_zoom_calculs(const pipeline *p);

#ifdef __cplusplus
}
#endif

#endif
