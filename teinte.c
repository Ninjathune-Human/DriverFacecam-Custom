/* teinte.c - teinte vert / magenta sur la chrominance de l'image (sans Windows). */
#include <limits.h>
#include <stddef.h>
#include "teinte.h"

#define TEINTE_MAX 100
#define DECALAGE_MAX 16         /* decalage de U et V a +-100, en niveaux */
#define ATTENUATION_MAX 90      /* sur 256 : gain 166 / 256, environ 65 % a +-100 */
#define CHROMA_MIN 16
#define CHROMA_MAX 240

/* Table de la chrominance : c + decalage, bornee a 16..240. */
static void table_chroma(uint8_t *t, int teinte)
{
    int d = (teinte * DECALAGE_MAX + (teinte >= 0 ? 50 : -50)) / TEINTE_MAX, c;
    for (c = 0; c < 256; c++) {
        int v = c + d;
        if (v < CHROMA_MIN) v = CHROMA_MIN;
        if (v > CHROMA_MAX) v = CHROMA_MAX;
        t[c] = (uint8_t)v;
    }
}

/* Table du gain applique au canal attenue. */
static void table_gain(uint8_t *t, int teinte)
{
    int a = teinte >= 0 ? teinte : -teinte, c;
    int g = 256 - (a * ATTENUATION_MAX + TEINTE_MAX / 2) / TEINTE_MAX;
    for (c = 0; c < 256; c++) t[c] = (uint8_t)((c * g + 128) >> 8);
}

void te_appliquer(frame *f, int teinte)
{
    uint8_t t[256];
    int r, x, w, h;
    if (!f || !f->scan0 || f->w <= 0 || f->h <= 0 || f->w > INT_MAX / 4 || teinte == 0) return;
    if (teinte > TEINTE_MAX) teinte = TEINTE_MAX;
    if (teinte < -TEINTE_MAX) teinte = -TEINTE_MAX;
    w = f->w; h = f->h;
    switch (f->fmt) {
    case PF_NV12: {
        /* plan UV apres luma_rows lignes Y : h / 2 lignes de paires U, V */
        int octets = w & ~1;
        if (f->luma_rows < h) return;
        table_chroma(t, teinte);
        for (r = 0; r < h / 2; r++) {
            uint8_t *l = f->scan0 + (ptrdiff_t)f->pitch * f->luma_rows + (ptrdiff_t)r * f->pitch;
            for (x = 0; x < octets; x++) l[x] = t[l[x]];
        }
        break;
    }
    case PF_YUY2:
    case PF_UYVY: {
        /* macropixels de 4 octets : Y0 U Y1 V (YUY2) ou U Y0 V Y1 (UYVY) */
        int o = f->fmt == PF_YUY2 ? 1 : 0, n = w / 2;
        table_chroma(t, teinte);
        for (r = 0; r < h; r++) {
            uint8_t *l = f->scan0 + (ptrdiff_t)r * f->pitch + o;
            for (x = 0; x < n; x++) {
                l[4 * x] = t[l[4 * x]];
                l[4 * x + 2] = t[l[4 * x + 2]];
            }
        }
        break;
    }
    case PF_RGB32: {
        /* octets B, G, R, A : magenta, G attenue ; vert, B et R attenues */
        table_gain(t, teinte);
        for (r = 0; r < h; r++) {
            uint8_t *l = f->scan0 + (ptrdiff_t)r * f->pitch;
            if (teinte > 0)
                for (x = 0; x < w; x++) l[4 * x + 1] = t[l[4 * x + 1]];
            else
                for (x = 0; x < w; x++) { l[4 * x] = t[l[4 * x]]; l[4 * x + 2] = t[l[4 * x + 2]]; }
        }
        break;
    }
    default:
        break;
    }
}
