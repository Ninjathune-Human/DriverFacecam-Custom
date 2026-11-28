/* donnees.h - fichiers de DriverFacecam (Windows), dans deux dossiers. Aucun processus privilegie (module du
   service camera sous Service local, installeur eleve, relance SYSTEM) n'ecrit dans un dossier modifiable par les
   utilisateurs :
   - dossier du module, C:\ProgramData\DriverFacecam (lecture seule pour les utilisateurs) : journal.log, etat.json,
     pixels.txt, ecrits par le module et par l'installeur eleve ;
   - dossier des reglages, C:\ProgramData\DriverFacecam\reglages (modifiable par les utilisateurs) : reglages.json,
     commande.json, journal-fenetre.log, ecrits par la fenetre seulement. Le module ne fait qu'y lire, par une
     poignee qui ne suit aucun lien, refuse un point de reanalyse et un fichier qui n'est pas directement dans le
     dossier (jonction posee a la place du dossier).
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

#define DF_DIR L"C:\\ProgramData\\DriverFacecam"                 /* dossier du module */
#define DF_DIR_REGLAGES DF_DIR L"\\reglages"                       /* dossier des reglages (fenetre) */

/* Dossier du module (pour les tests), le dossier des reglages etant son sous-dossier « reglages » ; NULL ou
   chaine vide : DF_DIR. */
void df_dossier(const wchar_t *dir);
/* Chemin complet de nom dans le dossier du module, ou dans celui des reglages. 0, ou -1 si cap est trop petit. */
int df_chemin(const wchar_t *nom, wchar_t *out, size_t cap);
int df_chemin_reglages(const wchar_t *nom, wchar_t *out, size_t cap);

/* reglages.json (dossier des reglages). 0 : r est rempli, avec les valeurs par defaut si le fichier est absent,
   refuse (lien, point de reanalyse, hors du dossier) ou si son JSON est invalide. -1 : fichier present mais
   impossible a lire (partage refuse, erreur d'entree-sortie), r recoit les valeurs par defaut et l'appelant peut
   reessayer ; ou r vaut NULL. */
int df_lire_reglages(reglages *r);
/* Fenetre seulement. */
int df_ecrire_reglages(const reglages *r);

/* pixels.txt (dossier du module). Nombre de points lus (au plus max, 0 pour un fichier vide), ou -1 si le fichier
   est absent ou illisible. */
int df_lire_pixels(defect *d, int max);
int df_ecrire_pixels(const defect *d, int n);

/* commande.json (dossier des reglages), ecrit par la fenetre avec id = heure Unix en ms. */
int df_ecrire_commande(const commande *c);
/* 1 si commande.json contient une commande a executer (cmd_a_executer : id plus recent que derniere_id, la
   derniere executee par l'appelant, et date de CMD_VALIDITE_MS au plus) ; l'appelant la note alors comme
   executee. 0 sinon : pas de commande, fichier refuse, JSON invalide, commande deja executee ou trop ancienne.
   -1 : fichier present mais impossible a lire (partage refuse...), a relire. Le fichier n'est jamais modifie. */
int df_prendre_commande(commande *c, long long derniere_id);

/* etat.json (dossier du module). 0, ou -1 si le fichier est absent ou illisible (e est alors remis a zero). */
int df_lire_etat(etat *e);
int df_ecrire_etat(const etat *e);

/* Date de derniere ecriture (FILETIME en 100 ns) de nom dans son dossier, 0 si le fichier est absent. */
unsigned long long df_mtime(const wchar_t *nom);
/* Heure courante en ms depuis le 1er janvier 1970 (UTC), pour etat.maj. */
long long df_unix_ms(void);

#ifdef __cplusplus
}
#endif

#endif
