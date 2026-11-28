/* echange.h - formats d'echange entre le module camera (service Windows) et l'application : etat et commandes
   en JSON UTF-8 (sans Windows). */
#ifndef DFC_ECHANGE_H
#define DFC_ECHANGE_H

#include <stddef.h>
#include "camops.h"
#include "reglages.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { CMD_AUCUNE, CMD_PROPOSER, CMD_ANNULER, CMD_ETALONNER } cmd_type;

typedef struct { long long id; cmd_type type; } commande;

/* 0, ou -1 si le JSON est illisible, si "id" manque ou si "op" est inconnu. */
int cmd_parse(const char *json, size_t len, commande *c);
/* {"id":12,"op":"proposer"}. NULL pour CMD_AUCUNE ou si la memoire manque ; a liberer avec free. */
char *cmd_format(const commande *c);

/* La fenetre ecrit chaque commande avec id = heure Unix en ms ; le module ne modifie jamais le fichier et
   n'execute une commande qu'une fois : 1 si c est a executer, c'est-a-dire si son id est plus recent que derniere_id
   (la derniere executee) et s'il date de CMD_VALIDITE_MS au plus (dans un sens ou dans l'autre de now_ms). */
#define CMD_VALIDITE_MS 15000
int cmd_a_executer(const commande *c, long long derniere_id, long long now_ms);

typedef struct {
    long long maj;              /* ms Unix, renseigne par l'appelant a l'ecriture */
    int flux;
    long long images;
    char format[32];            /* « NV12 1920x1080 » */
    double ms_image;
    int zoom;                   /* valeur brute */
    int gel;
    int camera_ok;              /* les quatre valeurs de camera sont connues */
    image_vals camera;
    struct {
        long long id;
        cmd_type type;          /* CMD_AUCUNE : aucune operation depuis le debut */
        op_etat etat;
        char message[160];      /* UTF-8 */
        int a_avant;
        image_vals avant;
        int a_prop;
        image_vals proposition;
        int pixels;
    } op;
} etat;

/* JSON alloue (free), NULL si la memoire manque. "camera" est omis si camera_ok vaut 0, "op" si op.type
   vaut CMD_AUCUNE, "avant" et "proposition" si a_avant et a_prop valent 0. */
char *etat_format(const etat *e);
/* 0, ou -1 si illisible (e est alors remis a zero). Les champs absents valent 0. */
int etat_parse(const char *json, size_t len, etat *e);

typedef enum { ST_ACTIVE, ST_ABSENTE, ST_GELEE } cam_statut;

/* Absente si la Facecam n'est pas branchee ; gelee si e signale un gel date de moins de 60 s ; active sinon.
   e peut etre NULL. */
cam_statut etat_statut(const etat *e, int facecam_presente, long long now_ms);
/* 1 si flux et now - maj < 1500 ms. */
int etat_frais(const etat *e, long long now_ms);

#ifdef __cplusplus
}
#endif

#endif
