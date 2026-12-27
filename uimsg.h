/* uimsg.h - modele de la fenetre de reglage (sans Windows) : messages de la page (ui/index.html), operations
   demandees au module (proposer, annuler, etalonner) et message « etat » envoye a la page ; mise a jour de
   l'appli residente (ligne de la page et du menu de l'icone, recherche a la main, icone).

   La fenetre lit reglages.json a l'ouverture, puis etat.json et la presence de la Facecam toutes les 500 ms
   (champs etat, etat_ok, facecam), et appelle um_tick. Chaque message de la page passe par um_appliquer, qui
   rend l'action a faire : ecrire reglages.json, ou ecrire commande.json (apres avoir ouvert « Facecam corrigee »
   si aucun flux n'est frais, pour que le module recoive des images).

   Seules les operations demandees par cette fenetre sont affichees (etat.op.id == op_id) : une proposition
   laissee par une fenetre precedente n'apparait pas. */
#ifndef DFC_UIMSG_H
#define DFC_UIMSG_H

#include <stddef.h>
#include "echange.h"
#include "reglages.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UM_DELAI_MS 12000           /* operation sans reponse : echec « La camera ne repond pas » */
#define UM_RECHERCHE_PREMIERE_MS 60000u     /* recherche d'une mise a jour 60 s apres le demarrage... */
#define UM_RECHERCHE_JOUR_MS 86400000u      /* ... puis une fois par jour */

typedef enum { UM_MAJ_PRETE, UM_MAJ_TELECHARGEMENT, UM_MAJ_INSTALLATION } um_phase;
/* Recherche lancee depuis la page et son resultat (les recherches automatiques n'affichent rien). */
typedef enum { UM_RECH_AUCUNE, UM_RECH_EN_COURS, UM_RECH_A_JOUR, UM_RECH_DISPONIBLE, UM_RECH_IMPOSSIBLE } um_recherche;

typedef struct {
    char version[32];       /* version disponible, vide sinon */
    um_phase phase;
    int pourcent;           /* telechargement : 0 a 100, -1 inconnu */
    um_recherche recherche;
} um_maj;
#define UM_LECTEUR_APRES_MS 1000    /* lecteur ferme 1 s apres la fin de l'operation */

typedef struct {
    reglages reg;
    etat etat;
    int etat_ok;            /* etat.json lu */
    int facecam;            /* Facecam branchee */
    int pixels;             /* nombre de points de pixels.txt, relu apres un etalonnage reussi */
    int relance;            /* 1 si la tache « relance » existe */
    char version[32];
    um_maj maj;             /* garde par l'appli quand la fenetre se ferme */
    long long op_id;        /* derniere commande envoyee (0 : aucune) */
    long long op_depuis;    /* heure de son envoi (ms Unix) */
    int op_lecteur;         /* le lecteur a ete ouvert pour une operation et n'est pas encore ferme */
    /* suivi de l'operation */
    cmd_type op_type;       /* type de op_id */
    int op_delai;           /* 1 : echec local, op_message (pas de reponse en UM_DELAI_MS, ou um_echec), affiche
                               tant que le module n'a pas fini */
    char op_message[96];    /* message de l'echec local */
    long long lecteur_ferme;/* heure de la derniere fermeture du lecteur (0 : jamais) */
    int op_close;           /* 1 : proposition gardee ou remplacee par un reglage, plus affichee */
    int op_terminee;        /* 1 : le module a rendu la fin (fini ou echec) de op_id */
    long long op_fin;       /* heure de fin de l'operation (0 : en cours, ou proposition en attente de Garder) */
    long long derniere_id;  /* plus grand id connu (envoye ou lu dans etat.json) : les id croissent strictement */
    int relire_pixels;      /* 1 : etalonnage reussi, pixels.txt a relire (remis a 0 par la fenetre) */
    unsigned long long vu;  /* empreinte du dernier etat affiche (um_tick) */
} um_modele;

typedef enum { UA_RIEN, UA_REGLAGES, UA_COMMANDE, UA_MAJ, UA_RECHERCHER, UA_HAUTEUR } ua_type;

/* lecteur a 1 : ouvrir « Facecam corrigee » avant d'ecrire la commande, car aucun flux n'est frais. */
/* hauteur, vue : UA_HAUTEUR, hauteur du contenu de la page et hauteur visible actuelle (window.innerHeight), en
   px CSS (hauteur 200 a 4000 ; vue 0 si absente, message ignore si vue est nulle, negative ou non numerique). Leur rapport donne la hauteur voulue sans dependre de l'echelle. */
typedef struct { ua_type type; commande cmd; int lecteur; int hauteur; int vue; } um_action;

/* Modele vide : reglages par defaut, relance 1, aucune operation. version peut etre NULL. */
void um_init(um_modele *m, const char *version);

/* Applique un message de la page. image (teinte comprise), ips (30 ou 60), reinitialiser (RG_DEF_*, ips
   inchange), garder (proposition finie de cette fenetre, teinte gardee), masquage, lissage : UA_REGLAGES, la
   section image etant gardee (image_gardee = 1) pour image, reinitialiser et garder. proposer, etalonner (sans
   operation en cours) et annuler (proposition de cette fenetre en cours ou finie) : UA_COMMANDE avec un nouvel id
   (heure en ms, ou plus grand id connu + 1). maj : UA_MAJ si une version est annoncee et qu'aucune operation
   n'est en cours. hauteur (px, vue) : UA_HAUTEUR, la fenetre s'y ajuste. rechercher : UA_RECHERCHER (recherche passee en cours) si aucune n'est deja en cours. Message
   inconnu, illisible ou sans effet : UA_RIEN.
   Renvoie 0, ou -1 si m ou out vaut NULL. */
int um_appliquer(um_modele *m, const char *json, size_t len, long long now_ms, um_action *out);

/* A appeler apres chaque lecture d'etat.json : fin des operations, echec « La camera ne repond pas » apres
   UM_DELAI_MS sans reponse. Renvoie 1 si l'etat affiche (um_etat_json) a change depuis l'appel precedent. */
int um_tick(um_modele *m, long long now_ms);

/* 1 si le lecteur ouvert pour une operation doit etre ferme (UM_LECTEUR_APRES_MS apres sa fin) ; la fenetre
   le ferme et remet op_lecteur a 0. */
int um_lecteur_a_fermer(const um_modele *m, long long now_ms);

/* La fenetre a ferme le lecteur a now_ms : op_lecteur repasse a 0, et pendant 1,5 s un flux qui parait frais
   dans etat.json est encore le sien (le lecteur sera rouvert pour une nouvelle operation). */
void um_lecteur_ferme(um_modele *m, long long now_ms);

/* Echec local de l'operation en cours (lecteur impossible a ouvrir, commande impossible a ecrire) : affiche avec
   message, comme le delai depasse. Sans operation en cours : rien. */
void um_echec(um_modele *m, long long now_ms, const char *message);

/* Message « etat » de la page (JSON UTF-8 alloue, a liberer avec free), NULL si la memoire manque. maj : null ou
   {version, libelle, actif} ; recherche : {en_cours, texte}. */
char *um_etat_json(const um_modele *m, long long now_ms);

/* Ligne de mise a jour (page et menu), UTF-8 : « Mettre a jour vers vX », « Telechargement... N % » (sans N si
   inconnu), « Installation... » ; vide sans version. Toujours terminee (coupee si cap est court). */
void um_maj_libelle(const um_maj *u, char *buf, size_t cap);

/* Resultat de la recherche a la main (UTF-8), vide sans resultat. */
void um_recherche_texte(const um_maj *u, char *buf, size_t cap);

/* Fin d'une recherche : ok a 0 si elle a echoue ; nouvelle : version plus recente, ou NULL. La version est notee
   si aucune operation n'est en cours ; le resultat n'est affiche que pour une recherche a la main. */
void um_recherche_finie(um_maj *u, int ok, const char *nouvelle);

/* Icone de la zone de notification (ressource) : barre des taches claire ou sombre, point d'une mise a jour. */
int um_icone(int barre_claire, int point);

#ifdef __cplusplus
}
#endif

#endif
