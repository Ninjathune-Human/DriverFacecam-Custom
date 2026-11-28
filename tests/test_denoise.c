/* test_denoise.c - lissage temporel : noyaux SSE2 / AVX2 identiques a la reference, fourmillement,
   details, trainee (reprend essai/test/check_denoise.py), parcours des plans par format, cas limites,
   temps par image. */
#include <math.h>
#include <stdlib.h>
#include <time.h>
#include "check.h"
#include "denoise.h"

#if defined(__SANITIZE_ADDRESS__)
/* le test d'allocation impossible demande une taille enorme : l'allocateur doit rendre NULL */
const char *__asan_default_options(void);
const char *__asan_default_options(void) { return "allocator_may_return_null=1"; }
#endif

#define PI 3.14159265358979323846
#define APLAT_Y 125   /* bande unie du test de trainee */
#define APLAT_U 90
#define APLAT_V 160

typedef void (*noyau_fn)(uint8_t *, uint16_t *, int, int, int, int);

/* parametres d'une force, tels que decrits dans denoise.h */
static void params(int force, int *t, int *k, int *c)
{
    *t = 32 + force * 16 * 8 / 100;
    *k = 256 - force * 192 / 100;
    *c = (256 - *k) * (65536 / *t);
}

/* ---- hasard deterministe ---- */

static uint64_t graine = 12345;

static uint32_t alea(void)
{
    graine = graine * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(graine >> 32);
}

static int alea_n(int n) { return (int)(alea() % (uint32_t)n); }

/* loi normale centree reduite (Box-Muller) */
static double gauss(void)
{
    static int dispo = 0;
    static double reserve = 0;
    if (dispo) { dispo = 0; return reserve; }
    double u1 = ((double)alea() + 1.0) / 4294967296.0;    /* ]0, 1] */
    double u2 = (double)alea() / 4294967296.0;
    double r = sqrt(-2.0 * log(u1));
    reserve = r * sin(2 * PI * u2);
    dispo = 1;
    return r * cos(2 * PI * u2);
}

static uint8_t sat(double v)
{
    long r = lround(v);
    return (uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r);
}

/* ---- images ---- */

typedef struct { frame f; uint8_t *base; size_t taille; } img;

static const char *nom_fmt(pixfmt fmt)
{
    switch (fmt) {
    case PF_NV12: return "NV12";
    case PF_YUY2: return "YUY2";
    case PF_UYVY: return "UYVY";
    case PF_RGB32: return "RGB32";
    default: return "autre";
    }
}

static long octets_ligne(pixfmt fmt, int w) { return fmt == PF_RGB32 ? 4L * w : fmt == PF_NV12 ? (long)w : 2L * w; }

/* pad : octets de bourrage en fin de ligne ; neg : lignes de bas en haut (pitch negatif) ;
   NV12 : deux lignes de bourrage entre le plan Y et le plan UV */
static void img_new(img *m, pixfmt fmt, int w, int h, long pad, int neg)
{
    long pitch = octets_ligne(fmt, w) + pad;
    int lr = fmt == PF_NV12 ? h + 2 : h;
    long lignes = fmt == PF_NV12 ? lr + h / 2 : h;
    m->taille = (size_t)(pitch * lignes);
    m->base = (uint8_t *)malloc(m->taille);
    memset(m->base, 0x5A, m->taille);                      /* octets de bourrage reconnaissables */
    m->f.fmt = fmt; m->f.w = w; m->f.h = h; m->f.luma_rows = lr;
    m->f.pitch = neg ? -pitch : pitch;
    m->f.scan0 = neg ? m->base + pitch * (lignes - 1) : m->base;
}

static void img_free(img *m) { free(m->base); m->base = NULL; }

/* lignes traitees, ecrites ici sans passer par denoise.c : plan Y (ou unique), puis plan UV en NV12 */
static int nb_lignes(const frame *f) { return f->fmt == PF_NV12 ? f->h + f->h / 2 : f->h; }

static uint8_t *ligne(const frame *f, int r)
{
    if (f->fmt == PF_NV12 && r >= f->h)
        return f->scan0 + f->pitch * (long)f->luma_rows + (long)(r - f->h) * f->pitch;
    return f->scan0 + (long)r * f->pitch;
}

/* echantillon du plan p (0 : Y, 1 : U, 2 : V) au point (x, y) de ce plan (NV12, YUY2, UYVY) */
static uint8_t *ech(const frame *f, int p, int x, int y)
{
    long l = f->pitch;
    switch (f->fmt) {
    case PF_NV12:
        if (p == 0) return f->scan0 + y * l + x;
        return f->scan0 + l * (long)f->luma_rows + y * l + 2L * x + (p - 1);
    case PF_YUY2:
        return f->scan0 + y * l + (p == 0 ? 2L * x : 4L * x + (p == 1 ? 1 : 3));
    default:
        return f->scan0 + y * l + (p == 0 ? 2L * x + 1 : 4L * x + (p == 1 ? 0 : 2));
    }
}

static void remplir_alea(const frame *f)
{
    int ol = (int)octets_ligne(f->fmt, f->w);
    for (int r = 0; r < nb_lignes(f); ++r) {
        uint8_t *l = ligne(f, r);
        for (int i = 0; i < ol; ++i) l[i] = (uint8_t)alea_n(256);
    }
}

/* ajoute a chaque octet une variation de -amp a +amp */
static void bouger(const frame *f, int amp)
{
    int ol = (int)octets_ligne(f->fmt, f->w);
    for (int r = 0; r < nb_lignes(f); ++r) {
        uint8_t *l = ligne(f, r);
        for (int i = 0; i < ol; ++i) {
            int v = l[i] + alea_n(2 * amp + 1) - amp;
            l[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
    }
}

/* ---- scene de synthese ---- */

/* scene fixe texturee, 30 a 220 : sinusoides lentes et fines, et bords francs (damier) */
static int texture(int x, int y)
{
    double v = 125 + 45 * sin(2 * PI * x / 23.0) * cos(2 * PI * y / 17.0)
                   + 22 * sin(2 * PI * (x + 2 * y) / 5.3)
                   + (((x / 16 + y / 12) & 1) ? 20 : -20);
    return v < 30 ? 30 : v > 220 ? 220 : (int)lround(v);
}

/* image propre : la bande [g, d[ est un aplat */
static int propre_y(int x, int y, int g, int d) { return x >= g && x < d ? APLAT_Y : texture(x, y); }

/* ecrit la scene (NV12, YUY2 ou UYVY) avec un bruit gaussien d'ecart type sy (luma) et sc (chroma) */
static void scene(const frame *f, double sy, double sc, int g, int d)
{
    for (int y = 0; y < f->h; ++y)
        for (int x = 0; x < f->w; ++x) {
            double v = propre_y(x, y, g, d);
            if (sy > 0) v += sy * gauss();
            *ech(f, 0, x, y) = sat(v);
        }
    int cw = f->w / 2, ch = f->fmt == PF_NV12 ? f->h / 2 : f->h;
    for (int y = 0; y < ch; ++y)
        for (int x = 0; x < cw; ++x) {
            int bande = 2 * x >= g && 2 * x < d;
            double u = bande ? APLAT_U : 128 + 20 * sin(2 * PI * x / 11.0);
            double v = bande ? APLAT_V : 128 + 15 * cos(2 * PI * y / 9.0);
            if (sc > 0) { u += sc * gauss(); v += sc * gauss(); }
            *ech(f, 1, x, y) = sat(u);
            *ech(f, 2, x, y) = sat(v);
        }
}

static void copier_luma(const frame *f, uint8_t *dst)
{
    for (int y = 0; y < f->h; ++y)
        for (int x = 0; x < f->w; ++x) dst[(size_t)y * (size_t)f->w + (size_t)x] = *ech(f, 0, x, y);
}

/* ecart moyen d'une image a la suivante, images [de, a[ d'une suite de npix pixels par image */
static double fourmillement(const uint8_t *seq, size_t npix, int de, int a)
{
    double s = 0;
    for (int i = de; i + 1 < a; ++i) {
        const uint8_t *u = seq + (size_t)i * npix, *v = u + npix;
        for (size_t j = 0; j < npix; ++j) s += abs(v[j] - u[j]);
    }
    return s / ((double)npix * (a - de - 1));
}

/* energie des details fins (laplacien) de l'image moyenne des images [de, a[ */
static double energie_details(const uint8_t *seq, int w, int h, int de, int a)
{
    size_t npix = (size_t)w * (size_t)h;
    double *m = (double *)calloc(npix, sizeof *m), e = 0;
    for (int i = de; i < a; ++i)
        for (size_t j = 0; j < npix; ++j) m[j] += seq[(size_t)i * npix + j];
    for (size_t j = 0; j < npix; ++j) m[j] /= (a - de);
    for (int y = 1; y + 1 < h; ++y)
        for (int x = 1; x + 1 < w; ++x) {
            size_t c = (size_t)y * (size_t)w + (size_t)x;
            double l = 4 * m[c] - m[c - 1] - m[c + 1] - m[c - (size_t)w] - m[c + (size_t)w];
            e += l * l;
        }
    free(m);
    return e;
}

/* ---- noyaux ---- */

/* quelques valeurs calculees a la main (force 60 : t 108, k 141, c 69690) */
static void test_valeurs_connues(void)
{
    uint8_t p[4] = { 100, 90, 101, 200 };
    uint16_t s[4] = { 90 << 4, 100 << 4, 100 << 4, 100 << 4 };
    int t = 0, k = 0, c = 0;
    params(60, &t, &k, &c);
    CHECK(t == 108 && k == 141 && c == 69690);
    dn_kernel_ref(p, s, 4, t, k, c);
    CHECK(p[0] == 98 && s[0] == 1562);          /* transition, d > 0 */
    CHECK(p[1] == 92 && s[1] == 1477);          /* transition, d < 0 : decalage arithmetique */
    CHECK(p[2] == 101 && s[2] == 1608);         /* bruit : part k seulement */
    CHECK(p[3] == 200 && s[3] == 3193);         /* mouvement : presque toute la valeur courante */
}

/* tous les couples (p, s) possibles, pour chaque force de 0 a 100 */
static void test_noyaux_exhaustif(void)
{
    const size_t n = 256 * 4081;
    uint8_t *p0 = (uint8_t *)malloc(n), *pr = (uint8_t *)malloc(n), *pv = (uint8_t *)malloc(n);
    uint16_t *s0 = (uint16_t *)malloc(2 * n), *sr = (uint16_t *)malloc(2 * n), *sv = (uint16_t *)malloc(2 * n);
    const int avx2 = dn_has_avx2();
    int ok_sse2 = 1, ok_avx2 = 1, borne = 1;
    for (size_t i = 0; i < n; ++i) { p0[i] = (uint8_t)(i & 255); s0[i] = (uint16_t)(i >> 8); }
    for (int force = 0; force <= 100; ++force) {
        int t = 0, k = 0, c = 0;
        params(force, &t, &k, &c);
        memcpy(pr, p0, n); memcpy(sr, s0, 2 * n);
        dn_kernel_ref(pr, sr, (int)n, t, k, c);
        for (size_t i = 0; i < n; ++i) if (sr[i] > 4080) borne = 0;
        memcpy(pv, p0, n); memcpy(sv, s0, 2 * n);
        dn_kernel_sse2(pv, sv, (int)n, t, k, c);
        if (memcmp(pv, pr, n) != 0 || memcmp(sv, sr, 2 * n) != 0) ok_sse2 = 0;
        if (avx2) {
            memcpy(pv, p0, n); memcpy(sv, s0, 2 * n);
            dn_kernel_avx2(pv, sv, (int)n, t, k, c);
            if (memcmp(pv, pr, n) != 0 || memcmp(sv, sr, 2 * n) != 0) ok_avx2 = 0;
        }
    }
    CHECK(borne);                                /* l'etat reste dans 0..4080 */
    CHECK(ok_sse2);
    if (avx2) CHECK(ok_avx2);
    free(p0); free(pr); free(pv); free(s0); free(sr); free(sv);
}

/* n de 1 a 100 (restes), force de 0 a 100, depart non aligne, tampons a la taille exacte */
static void test_noyaux_restes(void)
{
    const int avx2 = dn_has_avx2();
    int ok_sse2 = 1, ok_avx2 = 1;
    for (int n = 1; n <= 100; ++n)
        for (int force = 0; force <= 100; ++force) {
            int t = 0, k = 0, c = 0, dec = (n + force) % 3;
            size_t tot = (size_t)(n + dec);
            params(force, &t, &k, &c);
            uint8_t *bp0 = (uint8_t *)malloc(tot), *bpr = (uint8_t *)malloc(tot), *bpv = (uint8_t *)malloc(tot);
            uint16_t *bs0 = (uint16_t *)malloc(2 * tot), *bsr = (uint16_t *)malloc(2 * tot), *bsv = (uint16_t *)malloc(2 * tot);
            uint8_t *p0 = bp0 + dec, *pr = bpr + dec, *pv = bpv + dec;
            uint16_t *s0 = bs0 + dec, *sr = bsr + dec, *sv = bsv + dec;
            for (int i = 0; i < n; ++i) { p0[i] = (uint8_t)alea_n(256); s0[i] = (uint16_t)alea_n(4081); }
            memcpy(pr, p0, (size_t)n); memcpy(sr, s0, 2 * (size_t)n);
            dn_kernel_ref(pr, sr, n, t, k, c);
            memcpy(pv, p0, (size_t)n); memcpy(sv, s0, 2 * (size_t)n);
            dn_kernel_sse2(pv, sv, n, t, k, c);
            if (memcmp(pv, pr, (size_t)n) != 0 || memcmp(sv, sr, 2 * (size_t)n) != 0) ok_sse2 = 0;
            if (avx2) {
                memcpy(pv, p0, (size_t)n); memcpy(sv, s0, 2 * (size_t)n);
                dn_kernel_avx2(pv, sv, n, t, k, c);
                if (memcmp(pv, pr, (size_t)n) != 0 || memcmp(sv, sr, 2 * (size_t)n) != 0) ok_avx2 = 0;
            }
            free(bp0); free(bpr); free(bpv); free(bs0); free(bsr); free(bsv);
        }
    CHECK(ok_sse2);
    if (avx2) CHECK(ok_avx2);
}

/* ---- qualite (reprend essai/test/check_denoise.py) ---- */

/* scene fixe texturee + bruit gaussien (sigma 3 luma, 2 chroma), 60 images, force 60, mesure sur la luma */
static void test_qualite(pixfmt fmt)
{
    const int W = 160, H = 120, N = 60, DE = 10;
    const size_t npix = (size_t)W * (size_t)H;
    img m;
    img_new(&m, fmt, W, H, 8, 0);
    uint8_t *brut = (uint8_t *)malloc((size_t)N * npix), *lisse = (uint8_t *)malloc((size_t)N * npix);
    denoiser *d = dn_new();
    CHECK(d != NULL);
    for (int i = 0; i < N; ++i) {
        scene(&m.f, 3.0, 2.0, 0, 0);
        copier_luma(&m.f, brut + (size_t)i * npix);
        dn_apply(d, &m.f, 60);
        copier_luma(&m.f, lisse + (size_t)i * npix);
    }
    double fb = fourmillement(brut, npix, DE, N), fl = fourmillement(lisse, npix, DE, N);
    double eb = energie_details(brut, W, H, DE, N), el = energie_details(lisse, W, H, DE, N);
    CHECK(fl <= 0.6 * fb);
    CHECK(el >= 0.95 * eb);
    printf("lissage %s force 60 : fourmillement %.2f -> %.2f (x %.2f), details de l'image moyenne %.1f %%\n",
           nom_fmt(fmt), fb, fl, fl / fb, 100 * el / eb);
    dn_free(d);
    free(brut); free(lisse);
    img_free(&m);
}

/* Bande unie de 40 px qui avance de v px par image sur la scene fixe (NV12, sans bruit, force 60).
   Renvoie le plus grand ecart a l'image propre derriere ses bords (bord avant : dans la bande ;
   bord arriere : fond decouvert), a plus de 2 px du bord, des l'image qui suit son passage. */
static int trainee_max(int v, int n_images)
{
    const int W = 160, H = 120, LARG = 40;
    img m;
    img_new(&m, PF_NV12, W, H, 0, 0);
    int chg[160];                               /* derniere image ou la colonne a change (-1 : jamais) */
    for (int x = 0; x < W; ++x) chg[x] = -1;
    denoiser *d = dn_new();
    int pire = 0;
    for (int i = 0; i < n_images; ++i) {
        int g = 4 + v * i, dr = g + LARG;
        if (i > 0) {
            int gp = g - v, dp = gp + LARG;
            for (int x = 0; x < W; ++x)
                if ((x >= g && x < dr) != (x >= gp && x < dp)) chg[x] = i;
        }
        scene(&m.f, 0, 0, g, dr);
        dn_apply(d, &m.f, 60);
        for (int x = 0; x < W; ++x) {
            if (chg[x] < 1 || chg[x] > i - 1) continue;   /* jamais touchee, ou touchee par cette image */
            if (x > dr - 3) continue;                       /* a moins de 2 px derriere le bord avant */
            if (x < g && x > g - 3) continue;               /* a moins de 2 px derriere le bord arriere */
            for (int y = 0; y < H; ++y) {
                int e = abs(*ech(&m.f, 0, x, y) - propre_y(x, y, g, dr));
                if (e > pire) pire = e;
            }
        }
    }
    dn_free(d);
    img_free(&m);
    return pire;
}

static void test_trainee(void)
{
    int rapide = trainee_max(6, 30), lent = trainee_max(1, 60);
    CHECK(rapide <= 2 && lent <= 2);
    printf("lissage force 60 : trainee %d niveau(x) a 6 px par image, %d a 1 px par image\n", rapide, lent);
}

/* ---- parcours des plans : dn_apply = dn_kernel_ref ligne par ligne, bourrage intact ---- */

static void test_formats(void)
{
    const pixfmt fmts[4] = { PF_NV12, PF_YUY2, PF_UYVY, PF_RGB32 };
    const int forces[5] = { 60, 250, 100, 37, 1 };            /* 250 : traite comme 100 */
    for (int fi = 0; fi < 4; ++fi) {
        img m;
        img_new(&m, fmts[fi], 38, 10, 3, fmts[fi] == PF_RGB32);    /* 38 : lignes avec restes */
        const int nl = nb_lignes(&m.f), ol = (int)octets_ligne(fmts[fi], 38);
        const size_t tot = (size_t)nl * (size_t)ol;
        uint8_t *modele = (uint8_t *)malloc(tot), *attendu = (uint8_t *)malloc(m.taille);
        uint16_t *etat = (uint16_t *)malloc(2 * tot);
        denoiser *d = dn_new();
        int ok = 1;
        remplir_alea(&m.f);
        for (int j = 0; j < 6; ++j) {
            int force = j == 0 ? 60 : forces[j - 1];
            if (j > 0) bouger(&m.f, 40);           /* lissage, transition et reprise */
            for (int r = 0; r < nl; ++r) memcpy(modele + (size_t)r * (size_t)ol, ligne(&m.f, r), (size_t)ol);
            if (j == 0) {
                for (size_t i = 0; i < tot; ++i) etat[i] = (uint16_t)(modele[i] << 4);
            } else {
                int t = 0, k = 0, c = 0;
                params(force > 100 ? 100 : force, &t, &k, &c);
                for (int r = 0; r < nl; ++r)
                    dn_kernel_ref(modele + (size_t)r * (size_t)ol, etat + (size_t)r * (size_t)ol, ol, t, k, c);
            }
            memcpy(attendu, m.base, m.taille);
            for (int r = 0; r < nl; ++r)
                memcpy(attendu + (ligne(&m.f, r) - m.base), modele + (size_t)r * (size_t)ol, (size_t)ol);
            dn_apply(d, &m.f, force);
            if (memcmp(m.base, attendu, m.taille) != 0) ok = 0;
        }
        CHECK(ok);
        if (!ok) printf("  format %s\n", nom_fmt(fmts[fi]));
        dn_free(d);
        free(modele); free(attendu); free(etat);
        img_free(&m);
    }
}

/* ---- cas limites ---- */

static int identique(const img *m, const uint8_t *copie) { return memcmp(m->base, copie, m->taille) == 0; }

/* applique le lissage et dit si l'image est restee intacte */
static int intacte_apres(denoiser *d, img *m, int force, uint8_t *copie)
{
    memcpy(copie, m->base, m->taille);
    dn_apply(d, &m->f, force);
    return identique(m, copie);
}

static void test_cas_limites(void)
{
    img a;
    img_new(&a, PF_NV12, 64, 48, 4, 0);
    uint8_t *copie = (uint8_t *)malloc(a.taille);
    denoiser *d = dn_new();
    CHECK(d != NULL);
    remplir_alea(&a.f);
    CHECK(intacte_apres(d, &a, 60, copie));                    /* premiere image : intacte */
    bouger(&a.f, 3);
    CHECK(!intacte_apres(d, &a, 60, copie));                   /* le lissage agit */

    /* force 0 (ou negative) : image intacte, etat oublie */
    bouger(&a.f, 3);
    CHECK(intacte_apres(d, &a, 0, copie));
    bouger(&a.f, 3);
    CHECK(intacte_apres(d, &a, 60, copie));                    /* repart de cette image */
    bouger(&a.f, 3);
    CHECK(!intacte_apres(d, &a, 60, copie));
    bouger(&a.f, 3);
    CHECK(intacte_apres(d, &a, -5, copie));
    bouger(&a.f, 3);
    CHECK(intacte_apres(d, &a, 60, copie));
    bouger(&a.f, 3);
    CHECK(!intacte_apres(d, &a, 250, copie));                  /* au-dela de 100 : 100 */

    /* PF_AUTRE : image intacte, etat oublie */
    a.f.fmt = PF_AUTRE;
    bouger(&a.f, 3);
    CHECK(intacte_apres(d, &a, 60, copie));
    a.f.fmt = PF_NV12;
    bouger(&a.f, 3);
    CHECK(intacte_apres(d, &a, 60, copie));

    /* changement de taille a nombre d'echantillons egal (64 x 48 -> 96 x 32 en NV12), puis de format
       (YUY2 48 x 48) : etat reinitialise sur l'image recue, aucune trainee de la precedente */
    for (int i = 0; i < 10; ++i) { bouger(&a.f, 3); dn_apply(d, &a.f, 60); }
    img b, y2;
    img_new(&b, PF_NV12, 96, 32, 4, 0);
    img_new(&y2, PF_YUY2, 48, 48, 4, 0);
    uint8_t *copie_b = (uint8_t *)malloc(b.taille), *copie_y2 = (uint8_t *)malloc(y2.taille);
    int ok_b = 1, ok_y2 = 1;
    for (int i = 0; i < 3; ++i) {
        scene(&b.f, 0, 0, 0, 0);
        if (!intacte_apres(d, &b, 60, copie_b)) ok_b = 0;
    }
    for (int i = 0; i < 3; ++i) {
        scene(&y2.f, 0, 0, 0, 0);
        if (!intacte_apres(d, &y2, 60, copie_y2)) ok_y2 = 0;
    }
    CHECK(ok_b);
    CHECK(ok_y2);
    bouger(&y2.f, 3);
    CHECK(!intacte_apres(d, &y2, 60, copie_y2));               /* le lissage reprend sur le nouveau format */

    /* image invalide : intacte, etat oublie */
    bouger(&a.f, 3);
    dn_apply(d, &a.f, 60);                                      /* etat sur a (apres le YUY2) */
    bouger(&a.f, 3);
    dn_apply(d, &a.f, 60);
    frame f = a.f;
    f.luma_rows = f.h - 1;                                      /* plan UV dans le plan Y */
    bouger(&a.f, 3);
    memcpy(copie, a.base, a.taille);
    dn_apply(d, &f, 60);
    CHECK(identique(&a, copie));
    bouger(&a.f, 3);
    CHECK(intacte_apres(d, &a, 60, copie));
    f = a.f; f.w = 0;
    dn_apply(d, &f, 60);
    f = a.f; f.h = -1;
    dn_apply(d, &f, 60);
    f = a.f; f.scan0 = NULL;
    dn_apply(d, &f, 60);
    dn_apply(d, NULL, 60);
    CHECK(identique(&a, copie));

    /* allocation impossible : image intacte, etat oublie, puis reprise normale */
    bouger(&a.f, 3);
    dn_apply(d, &a.f, 60);                                      /* un etat existe */
    uint8_t petit[64], petit_copie[64];
    for (int i = 0; i < 64; ++i) petit[i] = (uint8_t)(i * 7);
    memcpy(petit_copie, petit, sizeof petit);
    frame enorme;
    enorme.fmt = PF_RGB32; enorme.scan0 = petit; enorme.w = 1 << 28; enorme.h = 1 << 12;
    enorme.pitch = 4L << 28; enorme.luma_rows = enorme.h;
#if defined(__SANITIZE_ADDRESS__)
    printf("allocation impossible provoquee (8 To) : l'avertissement de l'allocateur qui suit est attendu\n");
    fflush(stdout);
#endif
    dn_apply(d, &enorme, 60);                                   /* 2^42 echantillons : allocation refusee */
    CHECK(memcmp(petit, petit_copie, sizeof petit) == 0);
    bouger(&a.f, 3);
    CHECK(intacte_apres(d, &a, 60, copie));
    bouger(&a.f, 3);
    CHECK(!intacte_apres(d, &a, 60, copie));

    /* NULL accepte */
    CHECK(intacte_apres(NULL, &a, 60, copie));
    dn_reset(NULL);
    dn_free(NULL);
    dn_reset(d);
    bouger(&a.f, 3);
    CHECK(intacte_apres(d, &a, 60, copie));                    /* apres dn_reset : repart de zero */

    dn_free(d);
    free(copie); free(copie_b); free(copie_y2);
    img_free(&a); img_free(&b); img_free(&y2);
}

/* ---- temps par image (indicatif : pas de seuil) ---- */

static double secondes(void) { return (double)clock() / CLOCKS_PER_SEC; }

static void test_temps(void)
{
    const char *noms[3] = { "ref", "sse2", "avx2" };
    const noyau_fn noyaux[3] = { dn_kernel_ref, dn_kernel_sse2, dn_kernel_avx2 };
    const int avx2 = dn_has_avx2();
    img m;
    img_new(&m, PF_NV12, 1920, 1080, 0, 0);
    remplir_alea(&m.f);
    const int nl = nb_lignes(&m.f), ol = 1920;
    uint16_t *etat = (uint16_t *)malloc(2 * (size_t)nl * (size_t)ol);
    int t = 0, k = 0, c = 0;
    params(60, &t, &k, &c);
    for (int j = 0; j < 3; ++j) {
        if (j == 2 && !avx2) { printf("temps par image NV12 1920 x 1080, noyau avx2 : processeur sans AVX2\n"); break; }
        for (int r = 0; r < nl; ++r) {
            const uint8_t *l = ligne(&m.f, r);
            for (int i = 0; i < ol; ++i) etat[(size_t)r * (size_t)ol + (size_t)i] = (uint16_t)(l[i] << 4);
        }
        int nb = 0;                                 /* au moins 3 images et 0,2 s par noyau */
        double t0 = secondes(), dt = 0;
        do {
            for (int r = 0; r < nl; ++r) noyaux[j](ligne(&m.f, r), etat + (size_t)r * (size_t)ol, ol, t, k, c);
            ++nb;
            dt = secondes() - t0;
        } while (nb < 3 || dt < 0.2);
        double ms = 1000 * dt / nb;
        printf("temps par image NV12 1920 x 1080, noyau %s : %.2f ms%s\n", noms[j], ms,
               (j == 2 && avx2) || (j == 1 && !avx2) ? " (celui de dn_apply)" : "");
    }
    free(etat);
    img_free(&m);
}

int main(void)
{
    test_valeurs_connues();
    test_noyaux_exhaustif();
    test_noyaux_restes();
    test_qualite(PF_NV12);
    test_qualite(PF_UYVY);
    test_trainee();
    test_formats();
    test_cas_limites();
    test_temps();
    FIN("test_denoise");
}
