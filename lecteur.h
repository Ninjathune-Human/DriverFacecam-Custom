/* lecteur.h - lecture de « Facecam corrigee » par la fenetre (Windows), quand aucune application ne l'utilise :
   le module ne recoit des commandes et ne mesure l'image que pendant un flux. 1920 x 1080 par IMFSourceReader
   dans un fil, images jetees. */
#ifndef DFC_LECTEUR_H
#define DFC_LECTEUR_H

#ifdef __cplusplus
extern "C" {
#endif

/* Demarre la lecture (sans attendre la premiere image). 0 si le fil tourne (deja ou maintenant), -1 sinon (fil
   impossible a creer, ou ancien fil encore bloque apres lec_fermer). */
int lec_ouvrir(void);
/* Arrete la lecture et attend la fin du fil (quelques secondes au plus). */
void lec_fermer(void);
/* 1 si le fil de lecture tourne. */
int lec_ouvert(void);

#ifdef __cplusplus
}
#endif

#endif
