/* donnees.h - fichiers du dossier de donnees C:\ProgramData\DriverFacecam (Windows), partages par le module
   (FacecamVCam.dll, service camera) et l'application : reglages.json, pixels.txt, commande.json, etat.json.
   Toute ecriture passe par un fichier .tmp remplace par MoveFileExW : un lecteur ne voit jamais de fichier a
   moitie ecrit. La date d'un fichier ecrit ici augmente toujours (au moins d'un tick), meme pour deux
   ecritures dans la meme milliseconde : df_mtime suffit a detecter un changement. */
#ifndef DFC_DONNEES_H
#define DFC_DONNEES_H

#include <stddef.h>
#include <wchar.h>
#include "echange.h"
#include "reglages.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DF_DIR L"C:\\ProgramData\\DriverFacecam"
#define DF_COMMANDE_MAX_MS 15000        /* une commande plus ancienne est supprimee sans etre rendue */

/* Dossier de donnees (pour les tests) ; NULL ou chaine vide : DF_DIR. */
void df_dossier(const wchar_t *dir);
/* Chemin complet de nom dans le dossier de donnees. 0, ou -1 si cap est trop petit. */
int df_chemin(const wchar_t *nom, wchar_t *out, size_t cap);

/* 0 : r est rempli, avec les valeurs par defaut si le fichier est absent ou si son JSON est invalide.
   -1 : fichier present mais impossible a lire (partage refuse, erreur d'entree-sortie), r recoit les valeurs
   par defaut et l'appelant peut reessayer ; ou r vaut NULL. */
int df_lire_reglages(reglages *r);
int df_ecrire_reglages(const reglages *r);

/* Nombre de points lus (au plus max, 0 pour un fichier vide), ou -1 si pixels.txt est absent ou illisible. */
int df_lire_pixels(defect *d, int max);
int df_ecrire_pixels(const defect *d, int n);

int df_ecrire_commande(const commande *c);
/* 1 si une commande est lue (le fichier est alors supprime). 0 sinon : pas de commande, commande illisible
   ou datee de plus de DF_COMMANDE_MAX_MS (le fichier est alors supprime sans etre rendu). */
int df_prendre_commande(commande *c);

/* 0, ou -1 si etat.json est absent ou illisible (e est alors remis a zero). */
int df_lire_etat(etat *e);
int df_ecrire_etat(const etat *e);

/* Date de derniere ecriture (FILETIME en 100 ns), 0 si le fichier est absent. */
unsigned long long df_mtime(const wchar_t *nom);
/* Heure courante en ms depuis le 1er janvier 1970 (UTC), pour etat.maj. */
long long df_unix_ms(void);

#ifdef __cplusplus
}
#endif

#endif
