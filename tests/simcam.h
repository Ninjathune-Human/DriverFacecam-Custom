/* simcam.h - camera simulee pour les tests : reglages en memoire (comme fakecam), journal date des reglages,
   et image d'une carte grise texturee rendue a partir de la scene et des reglages en vigueur.
   Modele : Y = borne(128 + (Y_scene - 128) x (0,6 + 0,08 x contraste) + (luminosite - 128) x pente_lum),
            pente_lum = 0,5 par defaut ;
            Cr - Cb = 0,12 x gain x (mired(K_scene) - mired(K_regle)), K_regle = K_scene en auto ; mired(K) = 1e6 / K.
   Un reglage n'agit sur l'image qu'apres latence_ms (get rend tout de suite la valeur demandee). */
#ifndef DFC_SIMCAM_H
#define DFC_SIMCAM_H

#include <math.h>
#include <stdint.h>
#include <string.h>
#include "camops.h"
#include "frame.h"
#include "reglages.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SIM_W 320
#define SIM_H 180
#define SIM_LOG_MAX 64
#define SIM_AMPLITUDE 240.0     /* etendue de la texture de la scene, en niveaux de Y */
#define SIM_LATENCE_MS 300u

typedef struct {
    int v[CTL_NB];                  /* valeurs demandees (rendues par get) */
    int prec[CTL_NB];               /* valeur en vigueur avant le dernier reglage */
    uint64_t t_set[CTL_NB];         /* instant du dernier reglage */
    uint64_t t;                     /* horloge de la simulation (ms), avancee par le test */
    unsigned latence_ms;
    double k_scene;                 /* temperature de la lumiere de la scene (K) */
    double y_scene;                 /* exposition : Y moyen de la scene */
    double amplitude;               /* etendue de la texture (Y_scene va de y - 5/12 a y + 7/12 de l'amplitude) */
    double gain;                    /* gain couleur de la camera, inconnu du code teste */
    double pente_lum;               /* niveaux de Y par pas de luminosite, inconnu du code teste */
    int nset;                       /* nombre d'appels a set (reussis ou non) */
    unsigned fail_get, fail_set;    /* bit c : get ou set de la commande c echoue */
    int log_ctl[SIM_LOG_MAX], log_val[SIM_LOG_MAX];
    uint64_t log_t[SIM_LOG_MAX];
    uint8_t img[SIM_W * SIM_H * 4];
} simcam;

/* Valeur en vigueur pour l'image a l'instant t. */
static inline int sim_eff(const simcam *s, cam_ctl c)
{
    return s->t >= s->t_set[c] + s->latence_ms ? s->v[c] : s->prec[c];
}

static inline int sim_get(void *ctx, cam_ctl c, int *v)
{
    simcam *s = (simcam *)ctx;
    if ((int)c < 0 || c >= CTL_NB || (s->fail_get >> c) & 1u) return -1;
    *v = s->v[c];
    return 0;
}

static inline int sim_set(void *ctx, cam_ctl c, int v)
{
    simcam *s = (simcam *)ctx;
    if (s->nset < SIM_LOG_MAX) {
        s->log_ctl[s->nset] = (int)c; s->log_val[s->nset] = v; s->log_t[s->nset] = s->t;
    }
    s->nset++;
    if ((int)c < 0 || c >= CTL_NB || (s->fail_set >> c) & 1u) return -1;
    s->prec[c] = sim_eff(s, c);
    s->v[c] = v;
    s->t_set[c] = s->t;
    return 0;
}

/* Valeurs par defaut de la Facecam (auto, 3200 K, 128, 3), zoom 1, exposition auto. */
static inline void sim_init(simcam *s, cam_ops *ops, double k_scene, double y_scene, double gain)
{
    memset(s, 0, sizeof *s);
    s->v[CTL_BB_AUTO] = RG_DEF_AUTO;
    s->v[CTL_KELVIN] = RG_DEF_KELVIN;
    s->v[CTL_LUMINOSITE] = RG_DEF_LUM;
    s->v[CTL_CONTRASTE] = RG_DEF_CON;
    s->v[CTL_ZOOM] = 1;
    s->v[CTL_EXPO_AUTO] = 1;
    memcpy(s->prec, s->v, sizeof s->v);
    s->latence_ms = SIM_LATENCE_MS;
    s->k_scene = k_scene;
    s->y_scene = y_scene;
    s->amplitude = SIM_AMPLITUDE;
    s->gain = gain;
    s->pente_lum = 0.5;
    ops->ctx = s;
    ops->get = sim_get;
    ops->set = sim_set;
}

/* Etat initial de la camera, sans journal ni latence. */
static inline void sim_force(simcam *s, cam_ctl c, int v)
{
    s->v[c] = v;
    s->prec[c] = v;
}

static inline image_vals sim_vals(const simcam *s)
{
    image_vals r;
    r.auto_bb = s->v[CTL_BB_AUTO];
    r.kelvin = s->v[CTL_KELVIN];
    r.luminosite = s->v[CTL_LUMINOSITE];
    r.contraste = s->v[CTL_CONTRASTE];
    r.teinte = 0;                   /* pas une commande de la camera */
    return r;
}

/* Hachage deterministe vers [0, 1). */
static inline double sim_alea(uint32_t x, uint32_t y, uint32_t graine)
{
    uint32_t h = x * 0x8da6b343u ^ y * 0xd8163841u ^ graine * 0xcb1ab31fu;
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
    return (double)(h >> 8) * (1.0 / 16777216.0);
}

static inline uint8_t sim_octet(double v)
{
    if (v <= 0.0) return 0;
    if (v >= 255.0) return 255;
    return (uint8_t)(v + 0.5);
}

/* Y (non arrondi) du pixel (x, y) avec les reglages en vigueur. Texture (u + u^2) / 2 : moyenne 5/12,
   plus de tons sombres que de hautes lumieres, comme une image ordinaire. */
static inline double sim_y(const simcam *s, int x, int y)
{
    double u = sim_alea((uint32_t)x, (uint32_t)y, 1u);
    double ys = s->y_scene + s->amplitude * ((u + u * u) / 2.0 - 5.0 / 12.0);
    double k = 0.6 + 0.08 * sim_eff(s, CTL_CONTRASTE);
    double v = 128.0 + (ys - 128.0) * k + (sim_eff(s, CTL_LUMINOSITE) - 128.0) * s->pente_lum;
    return v < 0.0 ? 0.0 : v > 255.0 ? 255.0 : v;
}

/* Cb et Cr (non arrondis) du bloc 2 x 2 (bx, by), avec un bruit de +/- 1,5 niveau. */
static inline void sim_chroma(const simcam *s, int bx, int by, double *cb, double *cr)
{
    double kr = sim_eff(s, CTL_BB_AUTO) ? s->k_scene : (double)sim_eff(s, CTL_KELVIN);
    double d = 0.12 * s->gain * (1e6 / s->k_scene - 1e6 / kr);
    *cr = 128.0 + d / 2.0 + 3.0 * sim_alea((uint32_t)bx, (uint32_t)by, 2u) - 1.5;
    *cb = 128.0 - d / 2.0 + 3.0 * sim_alea((uint32_t)bx, (uint32_t)by, 3u) - 1.5;
}

/* Image SIM_W x SIM_H dans s->img, au format fmt (RGB32 en BT.601 pleine echelle, de bas en haut si
   bas_en_haut). PF_AUTRE : tampon quelconque, comme une image MJPG. */
static inline void sim_render(simcam *s, pixfmt fmt, int bas_en_haut, frame *f)
{
    int x, y;
    f->fmt = fmt;
    f->w = SIM_W;
    f->h = SIM_H;
    f->luma_rows = SIM_H;
    f->scan0 = s->img;
    f->pitch = SIM_W;
    switch (fmt) {
    case PF_NV12: {
        uint8_t *uv = s->img + SIM_W * SIM_H;
        for (y = 0; y < SIM_H; y++)
            for (x = 0; x < SIM_W; x++) s->img[y * SIM_W + x] = sim_octet(sim_y(s, x, y));
        for (y = 0; y < SIM_H / 2; y++)
            for (x = 0; x < SIM_W / 2; x++) {
                double cb, cr;
                sim_chroma(s, x, y, &cb, &cr);
                uv[y * SIM_W + 2 * x] = sim_octet(cb);
                uv[y * SIM_W + 2 * x + 1] = sim_octet(cr);
            }
        break;
    }
    case PF_YUY2:
    case PF_UYVY:
        f->pitch = 2 * SIM_W;
        for (y = 0; y < SIM_H; y++)
            for (x = 0; x < SIM_W; x += 2) {
                uint8_t *p = s->img + y * 2 * SIM_W + 2 * x;
                double cb, cr;
                sim_chroma(s, x / 2, y / 2, &cb, &cr);
                if (fmt == PF_YUY2) {
                    p[0] = sim_octet(sim_y(s, x, y)); p[1] = sim_octet(cb);
                    p[2] = sim_octet(sim_y(s, x + 1, y)); p[3] = sim_octet(cr);
                } else {
                    p[0] = sim_octet(cb); p[1] = sim_octet(sim_y(s, x, y));
                    p[2] = sim_octet(cr); p[3] = sim_octet(sim_y(s, x + 1, y));
                }
            }
        break;
    case PF_RGB32:
        f->pitch = 4 * SIM_W;
        if (bas_en_haut) {
            f->scan0 = s->img + (SIM_H - 1) * 4 * SIM_W;
            f->pitch = -4 * SIM_W;
        }
        for (y = 0; y < SIM_H; y++)
            for (x = 0; x < SIM_W; x++) {
                uint8_t *p = f->scan0 + (long)y * f->pitch + 4 * x;
                double yy = sim_y(s, x, y), cb, cr;
                sim_chroma(s, x / 2, y / 2, &cb, &cr);
                p[0] = sim_octet(yy + 1.772 * (cb - 128.0));
                p[1] = sim_octet(yy - 0.344136 * (cb - 128.0) - 0.714136 * (cr - 128.0));
                p[2] = sim_octet(yy + 1.402 * (cr - 128.0));
                p[3] = 255;
            }
        break;
    default:
        for (x = 0; x < SIM_W * SIM_H; x++) s->img[x] = (uint8_t)((unsigned)x * 7u);
        break;
    }
}

#ifdef __cplusplus
}
#endif

#endif
