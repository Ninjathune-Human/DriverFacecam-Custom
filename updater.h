/* updater.h - mise a jour depuis GitHub : recherche et telechargement (WinHTTP charge depuis System32, dans un
   fil), puis lancement du nouvel exe, qui suit le parcours d'installation. */
#ifndef DFC_UPDATER_H
#define DFC_UPDATER_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "update.h"

#define WM_APP_UPDATE      (WM_APP + 9)    /* lParam : upd_info* alloue si une version plus recente existe, sinon NULL */
#define UPD_CHECK_DONE   0   /* wParam de WM_APP_UPDATE : recherche faite (lParam : upd_info* si plus recente, sinon 0) */
#define UPD_CHECK_FAILED 1   /* wParam de WM_APP_UPDATE : recherche impossible (reseau, reponse refusee) */
#define WM_APP_UPDATE_DONE (WM_APP + 10)   /* wParam 0 : installation finie, lParam = code de sortie du nouvel exe
                                              (si elle a reussi, l'installeur a deja ferme l'appli) ;
                                              wParam 1 : lParam = message UTF-8 alloue */
#define WM_APP_UPDATE_PROGRESS (WM_APP + 11)  /* wParam : telechargement en % (0 a 100), ou UPD_INSTALLATION */
#define UPD_INSTALLATION 1000                 /* nouvel exe lance : installation en cours */

int upd_fetch_latest(upd_info *out);       /* 0 ; -1 reseau ; -2 statut HTTP ; -3 reponse refusee */
/* 0 si telecharge et verifie ; -3 empreinte. notify (peut etre NULL) recoit l'avancement (WM_APP_UPDATE_PROGRESS). */
int upd_download(const upd_info *info, unsigned char **data, size_t *len, HWND notify);
/* Ecrit %TEMP%\DriverFacecam-maj\DriverFacecam.exe et le lance avec --maj et les droits du processus (non
   eleve) : l'installation demande elle-meme les droits. data : contenu deja verifie. Attend la fin du nouvel exe
   et rend son code dans *code. 0 si lance, -1 sinon. */
int upd_lancer(const unsigned char *data, size_t len, DWORD *code);
/* 0 : recherche lancee, WM_APP_UPDATE suivra ; -1 : rien n'est lance (aucun message ne viendra). */
int upd_check_async(HWND notify, const char *current);
/* 0 : telechargement lance, WM_APP_UPDATE_PROGRESS puis WM_APP_UPDATE_DONE suivront ; -1 : rien n'est lance. */
int upd_install_async(HWND notify, const upd_info *info);

#endif
