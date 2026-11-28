/* calib.c - etalonnage des pixels chauds : deux images de l'objectif couvert, detection, restauration. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "calib.h"

#define SEUIL_CAND 60       /* ecart minimal a la mediane, et valeur minimale d'un candidat */
#define DEMI_FENETRE 7      /* fenetre 15 x 15 */
#define MEDIANE_MAX_A 40
#define DELAI_A_MS 1000u
#define DELAI_B_MS 1500u
#define LIMITE_MS 10000u

int luma_extract(const frame *f, uint8_t *out)
{
    int x, y;
    if (!f || !out || !f->scan0 || f->w <= 0 || f->h <= 0) return -1;
    for (y = 0; y < f->h; y++) {
        const uint8_t *l = f->scan0 + (long)y * f->pitch;
        uint8_t *o = out + (size_t)y * (size_t)f->w;
        switch (f->fmt) {
        case PF_NV12:
            memcpy(o, l, (size_t)f->w);
            break;
        case PF_YUY2:
            for (x = 0; x < f->w; x++) o[x] = l[2 * x];
            break;
        case PF_UYVY:
            for (x = 0; x < f->w; x++) o[x] = l[2 * x + 1];
            break;
        case PF_RGB32:
            for (x = 0; x < f->w; x++) {
                int b = l[4 * x], g = l[4 * x + 1], r = l[4 * x + 2];
                int v = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
                o[x] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
            }
            break;
        default:
            return -1;
        }
    }
    return 0;
}

/* Mediane de la fenetre 15 x 15 autour de (x, y), fenetre rognee aux bords. */
static int mediane_locale(const uint8_t *p, int w, int h, int x, int y)
{
    int hist[256], x0 = x - DEMI_FENETRE, x1 = x + DEMI_FENETRE, y0 = y - DEMI_FENETRE, y1 = y + DEMI_FENETRE;
    int i, j, n, cible, cumul = 0;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w - 1) x1 = w - 1;
    if (y1 > h - 1) y1 = h - 1;
    memset(hist, 0, sizeof hist);
    for (j = y0; j <= y1; j++)
        for (i = x0; i <= x1; i++) hist[p[(size_t)j * (size_t)w + (size_t)i]]++;
    n = (x1 - x0 + 1) * (y1 - y0 + 1);
    cible = (n + 1) / 2;
    for (i = 0; i < 256; i++) {
        cumul += hist[i];
        if (cumul >= cible) return i;
    }
    return 255;
}

typedef struct { int y, x; } pt;

static int cmp_defect(const void *pa, const void *pb)
{
    const defect *a = (const defect *)pa, *b = (const defect *)pb;
    if (a->y != b->y) return a->y < b->y ? -1 : 1;
    if (a->x != b->x) return a->x < b->x ? -1 : 1;
    return 0;
}

int calib_detect(const uint8_t *a, const uint8_t *b, int w, int h, defect *out, int max)
{
    uint8_t *chaud;
    pt *pile = NULL;
    size_t cap = 0;
    int x, y, n = 0;
    if (!a || !b || !out || w <= 0 || h <= 0 || max <= 0) return 0;
    chaud = (uint8_t *)calloc((size_t)w * (size_t)h, 1);
    if (!chaud) return -1;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            size_t i = (size_t)y * (size_t)w + (size_t)x;
            if (a[i] > SEUIL_CAND && b[i] > SEUIL_CAND
                && a[i] - mediane_locale(a, w, h, x, y) > SEUIL_CAND
                && b[i] - mediane_locale(b, w, h, x, y) > SEUIL_CAND)
                chaud[i] = 1;
        }
    for (y = 0; y < h && n < max; y++)
        for (x = 0; x < w && n < max; x++) {
            size_t sp = 0;
            int minx = x, maxx = x, miny = y, maxy = y, cx = x, cy = y, cv = -1;
            if (chaud[(size_t)y * (size_t)w + (size_t)x] != 1) continue;
            chaud[(size_t)y * (size_t)w + (size_t)x] = 2;
            if (cap < 1) {
                pt *np = (pt *)realloc(pile, 64 * sizeof(pt));
                if (!np) { free(pile); free(chaud); return -1; }
                pile = np; cap = 64;
            }
            pile[sp].x = x; pile[sp].y = y; sp++;
            while (sp > 0) {
                int px, py, dx, dy;
                sp--;
                px = pile[sp].x; py = pile[sp].y;
                if (a[(size_t)py * (size_t)w + (size_t)px] > cv) {
                    cv = a[(size_t)py * (size_t)w + (size_t)px];
                    cx = px; cy = py;
                } else if (a[(size_t)py * (size_t)w + (size_t)px] == cv
                           && (py < cy || (py == cy && px < cx))) {
                    cx = px; cy = py;
                }
                if (px < minx) minx = px;
                if (px > maxx) maxx = px;
                if (py < miny) miny = py;
                if (py > maxy) maxy = py;
                for (dy = -1; dy <= 1; dy++)
                    for (dx = -1; dx <= 1; dx++) {
                        int nx = px + dx, ny = py + dy;
                        size_t k;
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                        k = (size_t)ny * (size_t)w + (size_t)nx;
                        if (chaud[k] != 1) continue;
                        chaud[k] = 2;
                        if (sp == cap) {
                            pt *np = (pt *)realloc(pile, cap * 2 * sizeof(pt));
                            if (!np) { free(pile); free(chaud); return -1; }
                            pile = np; cap *= 2;
                        }
                        pile[sp].x = nx; pile[sp].y = ny; sp++;
                    }
            }
            out[n].x = cx; out[n].y = cy;
            out[n].r = (maxx - minx + 1 >= 5 || maxy - miny + 1 >= 5) ? 3 : 2;
            n++;
        }
    free(pile);
    free(chaud);
    qsort(out, (size_t)n, sizeof(defect), cmp_defect);
    return n;
}

static void fixe_message(calib_op *op, const char *m)
{
    snprintf(op->message, sizeof op->message, "%s", m);
}

static void restaure(calib_op *op, const cam_ops *cam)
{
    if (cam && cam->set) {
        if (op->zoom_lu) cam->set(cam->ctx, CTL_ZOOM, op->zoom0);
        if (op->expo_lu) cam->set(cam->ctx, CTL_EXPO_AUTO, op->expo0);
    }
}

/* Termine l'operation : libere les copies, restaure les reglages. */
static op_etat termine(calib_op *op, const cam_ops *cam, op_etat etat, const char *msg)
{
    free(op->a);
    op->a = NULL;
    restaure(op, cam);
    op->etat = etat;
    op->phase = 2;
    fixe_message(op, msg);
    return etat;
}

void calib_begin(calib_op *op, const cam_ops *cam, uint64_t now_ms)
{
    int v;
    memset(op, 0, sizeof *op);
    op->etat = OP_EN_COURS;
    op->t_debut = now_ms;
    if (!cam) return;
    if (cam->get && cam->get(cam->ctx, CTL_ZOOM, &v) == 0) { op->zoom0 = v; op->zoom_lu = 1; }
    if (cam->get && cam->get(cam->ctx, CTL_EXPO_AUTO, &v) == 0) { op->expo0 = v; op->expo_lu = 1; }
    if (cam->set) {
        cam->set(cam->ctx, CTL_ZOOM, 1);
        cam->set(cam->ctx, CTL_EXPO_AUTO, 1);
    }
}

static int mediane_histo(const uint8_t *p, size_t n)
{
    size_t hist[256], i, cumul = 0;
    memset(hist, 0, sizeof hist);
    for (i = 0; i < n; i++) hist[p[i]]++;
    for (i = 0; i < 256; i++) {
        cumul += hist[i];
        if (cumul * 2 >= n) return (int)i;
    }
    return 255;
}

op_etat calib_frame(calib_op *op, const frame *f, uint64_t now_ms, const cam_ops *cam)
{
    size_t npx;
    if (op->phase == 2) return op->etat;
    if (now_ms > op->t_debut && now_ms - op->t_debut > LIMITE_MS)
        return termine(op, cam, OP_ECHEC, "La caméra ne répond pas");
    if (!f || f->fmt == PF_AUTRE || !f->scan0)
        return termine(op, cam, OP_ECHEC, "Format d'image non pris en charge");
    if (f->w != PX_REF_W || f->h != PX_REF_H)
        return termine(op, cam, OP_ECHEC, "L'étalonnage demande une image 1920 × 1080");
    npx = (size_t)f->w * (size_t)f->h;

    if (op->phase == 0) {
        if (now_ms < op->t_debut + DELAI_A_MS) return OP_EN_COURS;
        op->a = (uint8_t *)malloc(npx);
        if (!op->a) return termine(op, cam, OP_ECHEC, "Mémoire insuffisante");
        if (luma_extract(f, op->a) != 0)
            return termine(op, cam, OP_ECHEC, "Format d'image non pris en charge");
        if (mediane_histo(op->a, npx) > MEDIANE_MAX_A)
            return termine(op, cam, OP_ECHEC, "Objectif non couvert");
        op->w = f->w; op->h = f->h;
        op->t_a = now_ms;
        op->phase = 1;
        return OP_EN_COURS;
    } else {
        uint8_t *b;
        int n;
        char msg[160];
        if (now_ms < op->t_a + DELAI_B_MS) return OP_EN_COURS;
        b = (uint8_t *)malloc(npx);
        if (!b) return termine(op, cam, OP_ECHEC, "Mémoire insuffisante");
        if (luma_extract(f, b) != 0) {
            free(b);
            return termine(op, cam, OP_ECHEC, "Format d'image non pris en charge");
        }
        n = calib_detect(op->a, b, op->w, op->h, op->defauts, PX_MAX);
        free(b);
        if (n < 0) return termine(op, cam, OP_ECHEC, "Mémoire insuffisante");
        op->n = n;
        if (n == 0) snprintf(msg, sizeof msg, "Aucun pixel chaud trouvé");
        else if (n == 1) snprintf(msg, sizeof msg, "1 pixel chaud trouvé");
        else snprintf(msg, sizeof msg, "%d pixels chauds trouvés", n);
        return termine(op, cam, OP_FINI, msg);
    }
}

void calib_abort(calib_op *op, const cam_ops *cam)
{
    if (op->phase == 2) return;
    termine(op, cam, OP_ECHEC, "Interrompu");
}
