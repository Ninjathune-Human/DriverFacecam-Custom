/* mask.c - masquage des pixels chauds (port en C de MaskFrame de l'outil d'essai). */
#include "mask.h"

#define R_MAX 4096   /* garde-fou : evite tout debordement d'entier sur un defaut absurde */

typedef struct { uint8_t *base; long pitch; int step; int w; int h; } plane;

static uint8_t *at(const plane *p, int x, int y)
{
    return p->base + (long)y * p->pitch + (long)x * p->step;
}

static int imax(int a, int b) { return a > b ? a : b; }
static int imin(int a, int b) { return a < b ? a : b; }

/* Remplit le carre [cx-rx, cx+rx] x [cy-ry, cy+ry] par la moyenne d'une interpolation
   horizontale et d'une interpolation verticale entre les pixels situes juste a l'exterieur. */
static void fill_box(const plane *p, int cx, int cy, int rx, int ry)
{
    int x0 = cx - rx, x1 = cx + rx, y0 = cy - ry, y1 = cy + ry;
    if (x1 < 0 || y1 < 0 || x0 >= p->w || y0 >= p->h) return;
    x0 = imax(x0, 0); y0 = imax(y0, 0);
    x1 = imin(x1, p->w - 1); y1 = imin(y1, p->h - 1);
    const int L = x0 - 1, R = x1 + 1, T = y0 - 1, B = y1 + 1;
    const int hl = L >= 0, hr = R < p->w, vt = T >= 0, vb = B < p->h;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            double sum = 0;
            int n = 0;
            if (hl && hr) {
                double t = (double)(x - L) / (double)(R - L);
                sum += *at(p, L, y) * (1 - t) + *at(p, R, y) * t; ++n;
            } else if (hl) { sum += *at(p, L, y); ++n; }
            else if (hr) { sum += *at(p, R, y); ++n; }
            if (vt && vb) {
                double t = (double)(y - T) / (double)(B - T);
                sum += *at(p, x, T) * (1 - t) + *at(p, x, B) * t; ++n;
            } else if (vt) { sum += *at(p, x, T); ++n; }
            else if (vb) { sum += *at(p, x, B); ++n; }
            if (n) {
                int v = (int)(sum / n + 0.5);
                *at(p, x, y) = (uint8_t)imax(0, imin(v, 255));
            }
        }
    }
}

void mask_frame(const frame *f, const defect *d, int n)
{
    if (!f || !d || n <= 0 || !f->scan0 || f->w <= 0 || f->h <= 0) return;
    if (f->fmt != PF_NV12 && f->fmt != PF_YUY2 && f->fmt != PF_UYVY && f->fmt != PF_RGB32) return;
    const int w = f->w, h = f->h;
    uint8_t *s0 = f->scan0;
    const long pitch = f->pitch;
    for (int i = 0; i < n; ++i) {
        /* mise a l'echelle depuis l'image de reference 1920 x 1080 */
        long long cxl = (long long)d[i].x * w / PX_REF_W;
        long long cyl = (long long)d[i].y * h / PX_REF_H;
        if (cxl < -R_MAX || cxl > R_MAX + w || cyl < -R_MAX || cyl > R_MAX + h) continue;
        int dr = d[i].r > R_MAX ? R_MAX : d[i].r;
        int cx = (int)cxl, cy = (int)cyl;
        int r = (int)(((long long)dr * w + PX_REF_W - 1) / PX_REF_W);
        if (r < 1) r = 1;
        int rc = r / 2 + 1;                               /* rayon sur les plans chroma */
        switch (f->fmt) {
        case PF_NV12: {
            plane y = { s0, pitch, 1, w, h };
            uint8_t *uv = s0 + pitch * (long)f->luma_rows;
            plane u = { uv, pitch, 2, w / 2, h / 2 }, v = { uv + 1, pitch, 2, w / 2, h / 2 };
            fill_box(&y, cx, cy, r, r);
            fill_box(&u, cx / 2, cy / 2, rc, rc);
            fill_box(&v, cx / 2, cy / 2, rc, rc);
            break;
        }
        case PF_YUY2:
        case PF_UYVY: {
            int oy = f->fmt == PF_YUY2 ? 0 : 1, ou = f->fmt == PF_YUY2 ? 1 : 0;
            plane y = { s0 + oy, pitch, 2, w, h };
            plane u = { s0 + ou, pitch, 4, w / 2, h }, v = { s0 + ou + 2, pitch, 4, w / 2, h };
            /* 4:2:2 : chroma a demi-resolution horizontale seulement, meme hauteur que la luma */
            fill_box(&y, cx, cy, r, r);
            fill_box(&u, cx / 2, cy, rc, r);
            fill_box(&v, cx / 2, cy, rc, r);
            break;
        }
        default:
            for (int c = 0; c < 3; ++c) {
                plane pc = { s0 + c, pitch, 4, w, h };
                fill_box(&pc, cx, cy, r, r);
            }
            break;
        }
    }
}
