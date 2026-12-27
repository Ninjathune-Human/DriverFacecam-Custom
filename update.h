/* update.h - mise a jour : numeros de version, lecture de la reponse GitHub, controle d'empreinte. Sans Windows. */
#ifndef DFC_UPDATE_H
#define DFC_UPDATE_H

#include <stddef.h>

#define UPD_API    "https://api.github.com/repos/Ninjathune-Human/DriverFacecam-Custom/releases/latest"
#define UPD_PREFIX "https://github.com/Ninjathune-Human/DriverFacecam-Custom/releases/download/"
#define UPD_ASSET  "DriverFacecam.exe"

typedef struct {
    char version[32];          /* sans le "v" : "1.0.23" */
    char url[512];
    size_t size;
    unsigned char sha[32];
} upd_info;

int ver_parse(const char *s, int v[3]);                    /* "v1.0.22" ou "1.0.22" : 0, sinon -1 */
int ver_cmp(const char *a, const char *b);                 /* -1, 0, 1 ; une version illisible vaut 0.0.0 */
/* Derniere version publiee (reponse de releases/latest) : 0 si l'exe y est, complet et sur ce depot, sinon -1. */
int upd_parse_release(const char *json, size_t len, upd_info *out);
int upd_verify(const unsigned char *data, size_t len, const upd_info *info);   /* 0 si taille et SHA-256 conformes */

#endif
