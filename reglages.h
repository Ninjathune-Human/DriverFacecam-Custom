/* reglages.h - modele des reglages de DriverFacecam Custom et liste des pixels chauds (sans Windows). */
#ifndef DFC_REGLAGES_H
#define DFC_REGLAGES_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RG_KELVIN_MIN 2800
#define RG_KELVIN_MAX 12500
#define RG_KELVIN_PAS 100
#define RG_LUM_MAX 255
#define RG_CON_MAX 10
#define RG_LISSAGE_DEFAUT 60

#define PX_MAX 512
#define PX_REF_W 1920
#define PX_REF_H 1080

/* Valeurs par defaut de la Facecam (releves a la tache 1). */
#define RG_DEF_AUTO 1
#define RG_DEF_KELVIN 3200
#define RG_DEF_LUM 128
#define RG_DEF_CON 3

/* Pixel chaud : coordonnees au zoom 100 %, image 1920 x 1080. */
typedef struct { int x, y, r; } defect;

typedef struct { int auto_bb, kelvin, luminosite, contraste; } image_vals;

typedef struct {
    int image_gardee;   /* 1 si des reglages d'image sont a reappliquer */
    image_vals image;
    int lissage;        /* 0 a 100 */
    int masquage;       /* 0 ou 1 */
} reglages;

/* Rien de garde, lissage 60, masquage 1. */
void rg_defauts(reglages *r);
/* 0, ou -1 si le JSON est illisible (r recoit alors les defauts). */
int rg_parse(const char *json, size_t len, reglages *r);
/* JSON UTF-8 alloue (a liberer avec free), NULL si memoire insuffisante. */
char *rg_format(const reglages *r);

/* Lignes "x y r", '#' en commentaire, lignes invalides ignorees. Renvoie le nombre retenu (au plus max). */
int px_parse(const char *text, size_t len, defect *out, int max);
/* Texte alloue : une ligne d'en-tete '#' puis une ligne par point. */
char *px_format(const defect *d, int n);

#ifdef __cplusplus
}
#endif

#endif
