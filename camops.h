/* camops.h - acces abstrait aux reglages de la camera (reel ou factice dans les tests). */
#ifndef DFC_CAMOPS_H
#define DFC_CAMOPS_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { CTL_BB_AUTO, CTL_KELVIN, CTL_LUMINOSITE, CTL_CONTRASTE, CTL_ZOOM, CTL_EXPO_AUTO, CTL_NB } cam_ctl;

/* get et set renvoient 0 si l'operation a reussi. */
typedef struct {
    void *ctx;
    int (*get)(void *ctx, cam_ctl c, int *v);
    int (*set)(void *ctx, cam_ctl c, int v);
} cam_ops;

typedef enum { OP_EN_COURS, OP_FINI, OP_ECHEC } op_etat;

#ifdef __cplusplus
}
#endif

#endif
