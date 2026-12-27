/* install.h - installation, desinstallation, reactivation et relance de DriverFacecam (Windows). Journal (origine
   « appli ») : celui que le processus a choisi (jr_choisir : dossier du module s'il est eleve, journal de la
   fenetre sinon, aucun pour la relance). COM (multithread) doit etre initialise par l'appelant, sauf pour
   inst_lancer_eleve et inst_lancer. */
#ifndef DFC_INSTALL_H
#define DFC_INSTALL_H

#include <stddef.h>
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

#define INST_DIR L"C:\\Program Files\\DriverFacecam"
#define INST_EXE INST_DIR L"\\DriverFacecam.exe"
#define INST_DLL INST_DIR L"\\FacecamVCam.dll"
/* Taches planifiees : « : » est interdit dans un nom de tache (MS-TSCH 2.3.11), d'ou le tiret */
#define INST_TACHE_REACTIVATION L"DriverFacecam - r\u00e9activation"
#define INST_TACHE_RELANCE L"DriverFacecam - relance"

/* Appli residente (une par session, droits de l'utilisateur) : fenetre cachee, que l'installeur et le
   desinstalleur ferment (WM_CLOSE) ; lancement au demarrage de Windows (valeur Run de l'utilisateur, « --fond ») et
   cle de l'utilisateur (premier lancement), retires par le desinstalleur. */
#define INST_CLASSE_APPLI L"DriverFacecamAppli"
#define INST_CLE_RUN L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define INST_VALEUR_RUN L"DriverFacecam"
#define INST_CLE_APPLI L"Software\\DriverFacecam"

#define INST_ANNULE (-1)        /* inst_lancer_eleve : confirmation Windows refusee */
#define INST_ECHEC (-2)         /* inst_lancer_eleve : lancement impossible */

/* Installation complete (processus eleve), dans l'ordre de la conception : Windows 11 2022, retrait de l'essai,
   copie de l'exe et de la DLL, enregistrement COM, dossier du module et dossier des reglages (droits poses a la
   creation), source d'evenements, taches, raccourci et entree de desinstallation. sid : SID texte de l'utilisateur qui a lance l'installation (compte de la tache de
   reactivation), ou NULL pour l'utilisateur du processus. Les erreurs sont affichees. 0 si installe. */
int inst_installer(const wchar_t *sid);

/* Desinstallation (processus eleve) : cameras virtuelles, taches, source d'evenements, enregistrement COM,
   raccourci, entree, fichiers de Program Files (au redemarrage s'ils sont utilises), puis question pour les
   reglages (dossier des reglages puis dossier du module, fichiers supprimes par des poignees verifiees). 0 si
   fait. */
int inst_desinstaller(void);

/* Redeclare « Facecam corrigee » pour l'utilisateur courant. 0 si declaree ou Facecam absente. */
int inst_reactiver(void);

/* Tache SYSTEM declenchee par un gel (evenement 1) : au plus un redemarrage par 2 minutes (HKLM\SOFTWARE\
   DriverFacecam, DerniereRelance), pnputil /restart-device sur la Facecam, puis tache de reactivation. Ne touche
   a aucun des deux dossiers : ses etapes vont au journal Application (evenements 2 et suivants). N'affiche rien.
   0 si fait ou ignore, 1 sinon. */
int inst_relancer(void);

/* Fenetre (non elevee) : 1 si la tache « relance » existe. Elle appartient a SYSTEM et un utilisateur ne peut
   pas la lire : un acces refuse compte comme present ; 0 seulement si le planificateur la dit absente (1 si le
   planificateur est inaccessible). COM doit etre initialise par l'appelant. */
int inst_relance_presente(void);

/* 1 si Windows 11 2022 (build 22621) ou plus recent (verifie avant la demande des droits, puis par l'installeur). */
int inst_windows_ok(void);

/* 1 si l'exe courant est C:\Program Files\DriverFacecam\DriverFacecam.exe. */
int inst_est_installe(void);

/* 1 si le processus a les droits d'administrateur (jeton eleve). */
int inst_eleve(void);

/* SID texte de l'utilisateur du processus. 0, ou -1. */
int inst_sid_courant(wchar_t *sid, size_t cap);

/* Relance l'exe courant en administrateur (ShellExecuteExW « runas ») avec args, et attend sa fin. Code de
   sortie de l'enfant, INST_ANNULE si la confirmation Windows est refusee, INST_ECHEC sinon. */
int inst_lancer_eleve(const wchar_t *args);

/* Lance exe (args peut etre NULL) avec les droits du processus, attend sa fin au plus attente_ms (0 : sans
   attendre) et rend son code dans *code (si code). 0 si lance, -1 sinon. */
int inst_lancer(const wchar_t *exe, const wchar_t *args, DWORD attente_ms, DWORD *code);

/* Boite de message « DriverFacecam » (MB_ICONERROR, MB_ICONWARNING, MB_ICONINFORMATION). */
void inst_message(UINT icone, const wchar_t *texte);

#ifdef __cplusplus
}
#endif

#endif
