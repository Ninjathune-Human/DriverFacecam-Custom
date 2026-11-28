/* test_mask.c - masquage NV12 / YUY2 / UYVY / RGB32 sur degrade lisse + taches claires. */
#include <stdlib.h>
#include "check.h"
#include "mask.h"

typedef struct { frame f; uint8_t *base; size_t taille; } img;

/* nombre de plans et dimensions d'un plan */
static int nplans(pixfmt fmt) { (void)fmt; return 3; }

static void dims(const frame *f, int p, int *pw, int *ph)
{
    *pw = f->w; *ph = f->h;
    if (p == 0 || f->fmt == PF_RGB32) return;
    *pw = f->w / 2;
    if (f->fmt == PF_NV12) *ph = f->h / 2;
}

static uint8_t *sp(const frame *f, int p, int x, int y)
{
    long l = f->pitch;
    switch (f->fmt) {
    case PF_NV12:
        if (p == 0) return f->scan0 + y * l + x;
        return f->scan0 + l * (long)f->luma_rows + y * l + 2L * x + (p - 1);
    case PF_YUY2:
        return f->scan0 + y * l + (p == 0 ? 2L * x : 4L * x + (p == 1 ? 1 : 3));
    case PF_UYVY:
        return f->scan0 + y * l + (p == 0 ? 2L * x + 1 : 4L * x + (p == 1 ? 0 : 2));
    default:
        return f->scan0 + y * l + 4L * x + p;
    }
}

/* pitch_abs : octets par ligne (>= largeur utile) ; neg : RGB32 de bas en haut */
static void img_new(img *m, pixfmt fmt, int w, int h, long pitch_abs, int neg)
{
    int lr = fmt == PF_NV12 ? h + 3 : h;
    long rows = fmt == PF_NV12 ? lr + h / 2 : h;
    m->taille = (size_t)(pitch_abs * rows);
    m->base = (uint8_t *)malloc(m->taille);
    memset(m->base, 0x5A, m->taille);                      /* octets de bourrage reconnaissables */
    m->f.fmt = fmt; m->f.w = w; m->f.h = h; m->f.luma_rows = lr;
    m->f.pitch = neg ? -pitch_abs : pitch_abs;
    m->f.scan0 = neg ? m->base + pitch_abs * (rows - 1) : m->base;
}

static long pitch_min(pixfmt fmt, int w) { return fmt == PF_RGB32 ? 4L * w : fmt == PF_NV12 ? w : 2L * w; }

/* degrade lisse, different par plan */
static void remplir_degrade(img *m)
{
    for (int p = 0; p < nplans(m->f.fmt); ++p) {
        int pw, ph; dims(&m->f, p, &pw, &ph);
        for (int y = 0; y < ph; ++y)
            for (int x = 0; x < pw; ++x)
                *sp(&m->f, p, x, y) = (uint8_t)(40 + 30 * p + (x * 90L) / pw + (y * 60L) / ph);
    }
}

/* boite remplie par le masque pour un defaut, sur un plan (echelle 1920 x 1080 -> w x h) */
static int dans_boite(const frame *f, int p, int x, int y, const defect *d)
{
    int cx = (int)((long long)d->x * f->w / PX_REF_W), cy = (int)((long long)d->y * f->h / PX_REF_H);
    int r = (d->r * f->w + PX_REF_W - 1) / PX_REF_W;
    if (r < 1) r = 1;
    int rc = r / 2 + 1;
    if (p == 0 || f->fmt == PF_RGB32) return abs(x - cx) <= r && abs(y - cy) <= r;
    if (f->fmt == PF_NV12) return abs(x - cx / 2) <= rc && abs(y - cy / 2) <= rc;
    return abs(x - cx / 2) <= rc && abs(y - cy) <= r;      /* 4:2:2 : verticalement r */
}

static int dans_une_boite(const frame *f, int p, int x, int y, const defect *d, int n)
{
    for (int i = 0; i < n; ++i) if (dans_boite(f, p, x, y, &d[i])) return 1;
    return 0;
}

/* pose les taches claires : toute la boite de chaque defaut passe a 255 */
static void poser_taches(img *m, const defect *d, int n)
{
    for (int p = 0; p < nplans(m->f.fmt); ++p) {
        int pw, ph; dims(&m->f, p, &pw, &ph);
        for (int y = 0; y < ph; ++y)
            for (int x = 0; x < pw; ++x)
                if (dans_une_boite(&m->f, p, x, y, d, n)) *sp(&m->f, p, x, y) = 255;
    }
}

/* ecart max entre deux images, dans les boites de defauts seulement */
static int ecart_max_dans_carre(const img *a, const img *b, const defect *d, int n)
{
    int e = 0;
    for (int p = 0; p < nplans(a->f.fmt); ++p) {
        int pw, ph; dims(&a->f, p, &pw, &ph);
        for (int y = 0; y < ph; ++y)
            for (int x = 0; x < pw; ++x)
                if (dans_une_boite(&a->f, p, x, y, d, n)) {
                    int v = abs((int)*sp(&a->f, p, x, y) - (int)*sp(&b->f, p, x, y));
                    if (v > e) e = v;
                }
    }
    return e;
}

/* rien d'autre ne bouge : on recopie les echantillons des boites de "apres" dans une copie de
   "avant", puis on compare tous les octets (bourrage et alpha compris) */
static int identique_hors_carre(const img *apres, const img *avant, const defect *d, int n)
{
    uint8_t *cp = (uint8_t *)malloc(avant->taille);
    memcpy(cp, avant->base, avant->taille);
    img t = *avant; t.base = cp;
    t.f.scan0 = cp + (avant->f.scan0 - avant->base);
    for (int p = 0; p < nplans(apres->f.fmt); ++p) {
        int pw, ph; dims(&apres->f, p, &pw, &ph);
        for (int y = 0; y < ph; ++y)
            for (int x = 0; x < pw; ++x)
                if (dans_une_boite(&apres->f, p, x, y, d, n)) *sp(&t.f, p, x, y) = *sp(&apres->f, p, x, y);
    }
    int ok = memcmp(cp, apres->base, apres->taille) == 0;
    free(cp);
    return ok;
}

static void copie(img *dst, const img *src)
{
    *dst = *src;
    dst->base = (uint8_t *)malloc(src->taille);
    memcpy(dst->base, src->base, src->taille);
    dst->f.scan0 = dst->base + (src->f.scan0 - src->base);
}

/* meme image logique (tous les echantillons des plans) */
static int memes_echantillons(const img *a, const img *b)
{
    for (int p = 0; p < nplans(a->f.fmt); ++p) {
        int pw, ph; dims(&a->f, p, &pw, &ph);
        for (int y = 0; y < ph; ++y)
            for (int x = 0; x < pw; ++x)
                if (*sp(&a->f, p, x, y) != *sp(&b->f, p, x, y)) return 0;
    }
    return 1;
}

static const char *nom(pixfmt f)
{
    return f == PF_NV12 ? "NV12" : f == PF_YUY2 ? "YUY2" : f == PF_UYVY ? "UYVY" : "RGB32";
}

static void test_format(pixfmt fmt)
{
    const int W = 1920, H = 1080;
    defect d[4] = { {675, 218, 3}, {1552, 341, 3}, {1006, 1047, 2}, {250, 651, 2} };
    img deg, avant, apres;
    img_new(&deg, fmt, W, H, pitch_min(fmt, W) + 64, 0);          /* pitch avec bourrage */
    remplir_degrade(&deg);
    copie(&avant, &deg);
    poser_taches(&avant, d, 4);
    copie(&apres, &avant);
    mask_frame(&apres.f, d, 4);
    int e = ecart_max_dans_carre(&apres, &deg, d, 4);
    if (e > 2) printf("  %s : ecart %d\n", nom(fmt), e);
    CHECK(e <= 2);
    CHECK(identique_hors_carre(&apres, &avant, d, 4));
    free(deg.base); free(avant.base); free(apres.base);
}

/* regression 4:2:2 : residu chroma sur les rangees r (et pas seulement rc) autour du defaut */
static void test_residu_chroma_vertical(pixfmt fmt)
{
    defect d = { 675, 218, 3 };
    img deg, a;
    img_new(&deg, fmt, 1920, 1080, pitch_min(fmt, 1920), 0);
    remplir_degrade(&deg);
    copie(&a, &deg);
    poser_taches(&a, &d, 1);
    mask_frame(&a.f, &d, 1);
    int cx = d.x / 2, pire = 0;
    for (int p = 1; p <= 2; ++p)
        for (int dy = -d.r; dy <= d.r; ++dy)
            for (int dx = -2; dx <= 2; ++dx) {
                int v = abs((int)*sp(&a.f, p, cx + dx, d.y + dy) - (int)*sp(&deg.f, p, cx + dx, d.y + dy));
                if (v > pire) pire = v;
            }
    CHECK(pire <= 2);
    free(deg.base); free(a.base);
}

static void test_autre(void)
{
    img a, b;
    img_new(&a, PF_AUTRE, 1920, 1080, 3000, 0);
    for (size_t i = 0; i < a.taille; ++i) a.base[i] = (uint8_t)(i * 7 + (i >> 9));
    copie(&b, &a);
    defect d[2] = { {675, 218, 3}, {0, 0, 2} };
    mask_frame(&a.f, d, 2);
    CHECK(memcmp(a.base, b.base, a.taille) == 0);
    free(a.base); free(b.base);
}

/* defauts aux bords : pas d'acces hors image (sanitizers), le reste identique */
static void test_bords(pixfmt fmt)
{
    defect d[4] = { {0, 0, 3}, {1919, 1079, 3}, {0, 1079, 2}, {1919, 0, 2} };
    img avant, apres;
    img_new(&avant, fmt, 1920, 1080, pitch_min(fmt, 1920), 0);
    remplir_degrade(&avant);
    poser_taches(&avant, d, 4);
    copie(&apres, &avant);
    mask_frame(&apres.f, d, 4);
    CHECK(identique_hors_carre(&apres, &avant, d, 4));
    int pw, ph; dims(&apres.f, 0, &pw, &ph);
    CHECK(*sp(&apres.f, 0, 0, 0) < 255 && *sp(&apres.f, 0, 1919, 1079) < 255);
    free(avant.base); free(apres.base);
}

/* 1280 x 720 : le defaut (960,540,3) masque autour de (640,360) */
static void test_petite_image(pixfmt fmt)
{
    defect d = { 960, 540, 3 };
    img deg, a;
    img_new(&deg, fmt, 1280, 720, pitch_min(fmt, 1280), 0);
    remplir_degrade(&deg);
    copie(&a, &deg);
    poser_taches(&a, &d, 1);
    CHECK(*sp(&a.f, 0, 640, 360) == 255);
    mask_frame(&a.f, &d, 1);
    CHECK(ecart_max_dans_carre(&a, &deg, &d, 1) <= 2);
    CHECK(*sp(&a.f, 0, 960, 540) == *sp(&deg.f, 0, 960, 540));  /* pas de masquage a la position non mise a l'echelle */
    free(deg.base); free(a.base);
}

/* RGB32 de bas en haut (pitch negatif) : meme resultat qu'en pitch positif */
static void test_pitch_negatif(void)
{
    defect d[2] = { {675, 218, 3}, {1900, 1070, 2} };
    img p, n;
    img_new(&p, PF_RGB32, 1920, 1080, 4L * 1920 + 32, 0);
    img_new(&n, PF_RGB32, 1920, 1080, 4L * 1920 + 32, 1);
    remplir_degrade(&p); remplir_degrade(&n);
    poser_taches(&p, d, 2); poser_taches(&n, d, 2);
    CHECK(memes_echantillons(&p, &n));
    mask_frame(&p.f, d, 2);
    mask_frame(&n.f, d, 2);
    CHECK(memes_echantillons(&p, &n));
    free(p.base); free(n.base);
}

static void test_entrees_invalides(void)
{
    mask_frame(NULL, NULL, 0);
    frame f = { PF_RGB32, NULL, 0, 10, 10, 10 };
    defect d = { 1, 1, 1 };
    mask_frame(&f, &d, 1);
    uint8_t buf[4 * 4 * 4];
    memset(buf, 9, sizeof buf);
    frame g = { PF_RGB32, buf, 16, 4, 4, 4 };
    defect gros = { 100000, -50000, 100000 };
    mask_frame(&g, &gros, 1);
    mask_frame(&g, &d, 0);
}

int main(void)
{
    pixfmt fmts[4] = { PF_NV12, PF_YUY2, PF_UYVY, PF_RGB32 };
    for (int i = 0; i < 4; ++i) {
        test_format(fmts[i]);
        test_residu_chroma_vertical(fmts[i]);
        test_bords(fmts[i]);
        test_petite_image(fmts[i]);
    }
    test_autre();
    test_pitch_negatif();
    test_entrees_invalides();
    FIN("test_mask");
}
