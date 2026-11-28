/* fakecam.h - camera factice pour les tests : valeurs en memoire, compteur et journal des reglages. */
#ifndef DFC_FAKECAM_H
#define DFC_FAKECAM_H

#include <string.h>
#include "camops.h"

#define FAKE_LOG_MAX 64

typedef struct {
    int v[CTL_NB];
    int nset;                       /* nombre d'appels a set (reussis ou non) */
    unsigned fail_get;              /* bit c : get de la commande c echoue */
    unsigned fail_set;              /* bit c : set de la commande c echoue */
    int log_ctl[FAKE_LOG_MAX];      /* journal des reglages demandes */
    int log_val[FAKE_LOG_MAX];
} fakecam;

static inline int fake_get(void *ctx, cam_ctl c, int *v)
{
    fakecam *f = (fakecam *)ctx;
    if ((int)c < 0 || c >= CTL_NB || (f->fail_get >> c) & 1u) return -1;
    *v = f->v[c];
    return 0;
}

static inline int fake_set(void *ctx, cam_ctl c, int v)
{
    fakecam *f = (fakecam *)ctx;
    if (f->nset < FAKE_LOG_MAX) { f->log_ctl[f->nset] = (int)c; f->log_val[f->nset] = v; }
    f->nset++;
    if ((int)c < 0 || c >= CTL_NB || (f->fail_set >> c) & 1u) return -1;
    f->v[c] = v;
    return 0;
}

static inline void fake_init(fakecam *f, cam_ops *ops)
{
    memset(f, 0, sizeof *f);
    ops->ctx = f;
    ops->get = fake_get;
    ops->set = fake_set;
}

#endif
