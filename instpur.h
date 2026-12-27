/* instpur.h - fonctions pures de l'installeur (sans Windows, testees avec gcc) : ligne de commande, chemins,
   identifiants de la Facecam, XML des taches planifiees, lignes de commande, fichiers connus de l'essai.
   Chaines larges ; les comparaisons sans casse ne replient que l'ASCII (chemins et identifiants compares a des
   constantes ASCII). */
#ifndef DFC_INSTPUR_H
#define DFC_INSTPUR_H

#include <stddef.h>
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    IP_AUCUN,           /* sans argument ou options --fond, --maj : installation (hors de Program Files) ou appli */
    IP_INSTALLER,       /* /installer [SID] : installation, processus eleve */
    IP_DESINSTALLER,    /* /desinstaller */
    IP_REACTIVER,       /* /reactiver : redeclaration de « Facecam corrigee » */
    IP_RELANCER,        /* /relancer : redemarrage de la Facecam (tache SYSTEM) */
    IP_INCONNU          /* argument inconnu ou en trop : rien n'est fait */
} ip_mode;

typedef struct {
    ip_mode mode;
    const wchar_t *sid;     /* /installer : SID de l'utilisateur qui a lance l'installation (pointe dans argv), ou NULL */
    int fond;               /* IP_AUCUN, --fond : appli sans fenetre (demarrage de Windows, apres une mise a jour) */
    int maj;                /* IP_AUCUN, --maj : lance par la mise a jour (installeur), ou relance apres elle (appli) */
} ip_commande;

/* Analyse argv (argv[0] : l'exe). Les options ne tiennent pas compte de la casse. --fond et --maj, chacune une
   fois au plus et dans n'importe quel ordre, ne se combinent avec aucune autre. */
void ip_analyser(int argc, wchar_t *const *argv, ip_commande *out);

/* 1 si s a la forme d'un SID texte : « S-1- » puis des nombres separes par un tiret. */
int ip_sid_valide(const wchar_t *s);

/* 1 si les deux chemins sont egaux sans tenir compte de la casse (ASCII). */
int ip_meme_chemin(const wchar_t *a, const wchar_t *b);

/* 1 si Windows 11 2022 (build 22621) ou plus recent. */
int ip_windows_ok(unsigned long majeur, unsigned long build);

/* Identifiant d'instance tire du lien symbolique Media Foundation de la camera, comme l'essai :
   \\?\usb#vid_0fd9&pid_0078&mi_00#7&xxx&0&0000#{guid}\global -> USB\VID_0FD9&PID_0078&MI_00\7&XXX&0&0000.
   0, ou -1 (id vide) si le resultat est vide ou ne tient pas dans cap. */
int ip_instance_depuis_lien(const wchar_t *lien, wchar_t *id, size_t cap);

/* 1 si le lien symbolique est celui de la Facecam (vid_0fd9&pid_0078), comme FindLink de l'essai. */
int ip_lien_facecam(const wchar_t *lien);
/* 1 si l'identifiant d'instance est un peripherique de la Facecam (USB\VID_0FD9&PID_0078, ou PID_0077 en USB 2),
   peripherique composite ou l'une de ses fonctions. */
int ip_id_facecam(const wchar_t *id);
/* 1 si l'identifiant d'instance est la fonction camera de la Facecam (USB\VID_0FD9&PID_0078&MI_00\...) ;
   usb2 : PID 0077 au lieu de 0078. */
int ip_id_camera(const wchar_t *id, int usb2);

/* 1 si nom (sans dossier) est un fichier connu de l'essai : FacecamVCam*, pixels.txt, lissage.txt, masquage-off,
   commande.txt, *.log, *.bmp ; jamais un fichier deja mis de cote pour le redemarrage. */
int ip_fichier_essai(const wchar_t *nom);
/* 1 si nom est un fichier du produit dans Program Files (DriverFacecam*, FacecamVCam*), hors fichiers deja mis
   de cote pour le redemarrage. */
int ip_fichier_produit(const wchar_t *nom);
/* 1 si nom finit par « .supprime » : fichier utilise, renomme puis supprime au prochain redemarrage. */
int ip_deja_supprime(const wchar_t *nom);
/* DLL du module chargee par le service camera Frame Server : on arrete FrameServerMonitor puis FrameServer avant
   de la supprimer ou de la remplacer, pour que Frame Server lache l'ancien code.
   ip_dll_module : 1 si nom (sans dossier) est FacecamVCam.dll ; a la desinstallation, si elle est utilisee.
   ip_dll_mise_de_cote : 1 si nom est une DLL mise de cote pour le redemarrage, « FacecamVCam.dll.*.supprime »
   (desinstallation ou mise a jour precedente sans redemarrage), peut-etre encore chargee ; a l'installation. */
int ip_dll_module(const wchar_t *nom);
int ip_dll_mise_de_cote(const wchar_t *nom);

/* Relance (tache SYSTEM) : au plus un redemarrage de la Facecam par IP_RELANCE_INTERVALLE_MS. 1 si un
   redemarrage est permis a maintenant_ms, le dernier datant de derniere_ms (0 : jamais ; une date dans le futur,
   horloge reculee, ne bloque pas). Heures en ms depuis 1970. */
#define IP_RELANCE_INTERVALLE_MS 120000ULL
int ip_relance_permise(unsigned long long maintenant_ms, unsigned long long derniere_ms);

/* Evenements du journal Application, source « DriverFacecam ». 1 est ecrit par le module (gel) et declenche la
   tache de relance : la relance n'ecrit jamais que les suivants. */
#define IP_EV_GEL 1
#define IP_EV_RELANCE 2             /* redemarrage demande */
#define IP_EV_PNPUTIL 3             /* reponse de pnputil */
#define IP_EV_PNPUTIL_LONG 4        /* pnputil toujours en cours apres 30 s */
#define IP_EV_IGNOREE 5             /* redemarrage ignore : le precedent date de moins de 2 minutes */
#define IP_EV_INTROUVABLE 6         /* Facecam introuvable */
#define IP_EV_REACTIVATION 7        /* tache de reactivation lancee */
/* 1 si la relance peut ecrire l'evenement id (jamais IP_EV_GEL). */
int ip_evenement_permis(unsigned long id);

/* 1 si chemin (chemin final d'un fichier) est directement dans dossier (chemin final du dossier), sans tenir
   compte de la casse (ASCII) : ni ailleurs, ni dans un sous-dossier. */
int ip_directement_sous(const wchar_t *dossier, const wchar_t *chemin);

/* Nom d'un dossier mis de cote : <base>.ancien-AAAAMMJJ-HHMMSS (base : DriverFacecam ou reglages). 0, ou -1
   (out vide). */
int ip_nom_ancien(wchar_t *out, size_t cap, const wchar_t *base, int an, int mois, int jour, int heure, int minute,
                  int seconde);

/* Textes alloues (a liberer avec free), NULL si un argument est vide ou si la memoire manque. */
/* XML de la tache « reactivation » : ouverture de session de compte, compte en jeton interactif, droits
   minimaux, IgnoreNew, 1 min au plus, exe /reactiver. compte : DOMAINE\nom ou SID. */
wchar_t *ip_xml_reactivation(const wchar_t *exe, const wchar_t *compte);
/* XML de la tache « relance » : evenement 1 de la source DriverFacecam du journal Application, SYSTEM, droits
   les plus eleves, IgnoreNew, exe /relancer. */
wchar_t *ip_xml_relance(const wchar_t *exe);
/* "<systeme>\pnputil.exe" /restart-device "<id>" ; NULL si id contient un guillemet. */
wchar_t *ip_commande_pnputil(const wchar_t *systeme, const wchar_t *id);
/* "<exe>" /desinstaller (UninstallString). */
wchar_t *ip_desinstallation(const wchar_t *exe);
/* "<exe>" suivi de " <args>" si args n'est ni NULL ni vide (ligne de commande de CreateProcessW). */
wchar_t *ip_ligne_exe(const wchar_t *exe, const wchar_t *args);

#ifdef __cplusplus
}
#endif

#endif
