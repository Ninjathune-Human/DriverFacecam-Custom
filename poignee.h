/* poignee.h - fichiers et dossiers par poignee (Windows), pour l'installeur et le desinstalleur : garde d'un
   dossier, suppression et renommage par des poignees ouvertes sans suivre de lien. Partage avec tests/test_win.c. */
#ifndef DFC_POIGNEE_H
#define DFC_POIGNEE_H

#include <stddef.h>
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PG_REFUS_DOSSIER ERROR_BAD_PATHNAME  /* pg_garder_dossier : jonction ou fichier a la place du dossier */

/* 1 si le code d'erreur signale un fichier utilise (partage, verrou, image projetee, droits). */
int pg_en_usage(DWORD e);

/* Garde d'un dossier pendant une operation precise (droits, suppressions) : poignee qui liste le dossier (acces de
   lecture, donc soumis au partage), partagee en lecture seulement, sans suivre de point de reanalyse : tant qu'elle
   reste ouverte, personne ne peut renommer ni supprimer le dossier. Elle n'empeche pas d'en faire une jonction
   s'il est vide (FSCTL_SET_REPARSE_POINT avec le seul droit d'ecrire ses attributs) : aucune ecriture n'est donc
   faite par chemin dans un dossier modifiable par les utilisateurs, chaque fichier y est ouvert sans suivre de lien
   et son chemin final verifie. Une jonction ou un fichier a la place du dossier est refuse (PG_REFUS_DOSSIER).
   plus : droits en plus (securite du dossier). A lacher avant toute attente ou boite de message.
   INVALID_HANDLE_VALUE si refuse (GetLastError). */
HANDLE pg_garder_dossier(const wchar_t *dossier, DWORD plus);
void pg_lacher_dossier(HANDLE h);

/* Chemin final (\\?\C:\...) de la poignee. 0, ou -1. */
int pg_chemin_final(HANDLE h, wchar_t *out, DWORD cap);

/* Supprime le fichier de la poignee (ouverte avec DELETE) : suppression POSIX, lecture seule ignoree ; a defaut
   (systeme de fichiers sans FileDispositionInfoEx), suppression classique. */
BOOL pg_disposer(HANDLE h);

/* Renomme le fichier ou le dossier de la poignee (ouverte avec DELETE) dans son propre dossier, quel que soit le
   dossier courant du processus et sans suivre de lien : nom simple (ni dossier ni flux), renommage simple du noyau
   (aucun chemin resolu, aucun dossier cible ouvert : marche aussi pendant la garde du dossier). Un nom deja pris
   n'est pas remplace. FALSE si refuse (GetLastError). */
BOOL pg_renommer(HANDLE h, const wchar_t *nom);

/* Supprime nom, fichier du dossier garde dont le chemin final est final_dossier : ouvert sans suivre de lien,
   verifie directement dans ce dossier, supprime par sa poignee. report (Program Files seulement) : un fichier
   utilise (exe en cours, DLL chargee) est renomme a cote en « .supprime » (pg_renommer) puis supprime au prochain
   redemarrage, inscrit pour son chemin final verifie ; son nom est libre aussitot, une reinstallation avant le
   redemarrage n'est pas effacee. 0 supprime ou absent,
   1 au redemarrage, 2 laisse (utilise), -1 refuse ou echec. */
int pg_supprimer_dans(const wchar_t *dossier, const wchar_t *final_dossier, const wchar_t *nom, int report);

/* Renomme a cote, par une poignee qui ne suit pas de lien, ce qui occupe la place de dossier (dossier d'un autre
   proprietaire, jonction ou fichier) : <base>.ancien-<horodatage>, nom rendu dans nom. 0, ou le code. */
DWORD pg_mettre_de_cote(const wchar_t *dossier, const wchar_t *base, wchar_t *nom, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
