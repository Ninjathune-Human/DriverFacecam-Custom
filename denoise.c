/* denoise.c - lissage temporel (port en C de TemporalDenoiser de l'outil d'essai) :
   noyau de reference, parcours des lignes de chaque format, choix du noyau. */
#include <limits.h>
#include <stddef.h>
#include <stdlib.h>
#include "denoise.h"

#if defined(_MSC_VER)
#include <intrin.h>
#include <immintrin.h>
#endif

struct denoiser {
    uint16_t *etat;     /* valeur lissee de chaque octet traite, 4 bits de fraction */
    size_t n;           /* echantillons dans etat (0 : pas d'historique) */
    pixfmt fmt;
    int w, h;
    int avx2;           /* noyau AVX2 utilisable (lu une fois, a la creation) */
};

typedef void (*dn_noyau)(uint8_t *, uint16_t *, int, int, int, int);

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

/* Pour chaque echantillon (en 1/16 de niveau) :
     d = valeur courante - valeur lissee
     |d| <= seuil       : on n'avance que d'une fraction k (lissage)
     |d| >= 2 x seuil   : on prend la valeur courante (mouvement, pas de trainee)
     entre les deux     : transition progressive
   Corps de DENOISE_BODY de l'essai. Les decalages a droite de valeurs negatives sont arithmetiques
   (gcc, clang, MSVC), comme dans l'essai. */
void dn_kernel_ref(uint8_t *p, uint16_t *s, int n, int t, int k, int c)
{
    for (int i = 0; i < n; ++i) {
        int cur = p[i] << 4;
        int d = cur - s[i];
        int a = d < 0 ? -d : d;
        int ex = imin(imax(a - t, 0), t);
        int wq = k + ((ex * c) >> 16);
        int v = s[i] + ((d * wq) >> 8);
        s[i] = (uint16_t)v;
        p[i] = (uint8_t)((v + 8) >> 4);
    }
}

/* Le processeur et le systeme permettent-ils l'AVX2 (registres YMM sauvegardes par le systeme) ?
   Compile sans AVX : appelable sur tout processeur x64. */
#if defined(_MSC_VER)
int dn_has_avx2(void)
{
    int r[4];
    __cpuid(r, 0);
    if (r[0] < 7) return 0;
    __cpuid(r, 1);
    if ((r[2] & (1 << 27)) == 0 || (r[2] & (1 << 28)) == 0) return 0;     /* OSXSAVE et AVX */
    if ((_xgetbv(0) & 6) != 6) return 0;                                  /* etats XMM et YMM actives */
    __cpuidex(r, 7, 0);
    return (r[1] & (1 << 5)) != 0;                                        /* EBX bit 5 : AVX2 */
}
#elif defined(__GNUC__)
int dn_has_avx2(void)
{
    __builtin_cpu_init();
    return __builtin_cpu_supports("avx2") != 0;                           /* verifie aussi XGETBV */
}
#else
int dn_has_avx2(void) { return 0; }
#endif

denoiser *dn_new(void)
{
    denoiser *d = (denoiser *)calloc(1, sizeof *d);
    if (!d) return NULL;
    d->fmt = PF_AUTRE;
    d->avx2 = dn_has_avx2();
    return d;
}

void dn_reset(denoiser *d)
{
    if (!d) return;
    free(d->etat);
    d->etat = NULL;
    d->n = 0;
    d->fmt = PF_AUTRE;
    d->w = d->h = 0;
}

void dn_free(denoiser *d)
{
    if (!d) return;
    free(d->etat);
    free(d);
}

/* Lignes traitees : NV12, w octets sur h lignes Y puis h / 2 lignes UV ; YUY2 et UYVY, 2 w octets
   sur h lignes ; RGB32, 4 w octets sur h lignes. Renvoie 0 si l'image est inutilisable. */
static int geometrie(const frame *f, int *octets, int *lignes)
{
    if (!f->scan0 || f->w <= 0 || f->h <= 0 || f->w > INT_MAX / 4 || f->h > INT_MAX / 2) return 0;
    switch (f->fmt) {
    case PF_NV12:
        if (f->luma_rows < f->h) return 0;                                /* plan UV dans le plan Y */
        *octets = f->w;
        *lignes = f->h + f->h / 2;
        return 1;
    case PF_YUY2:
    case PF_UYVY:
        *octets = 2 * f->w;
        *lignes = f->h;
        return 1;
    case PF_RGB32:
        *octets = 4 * f->w;
        *lignes = f->h;
        return 1;
    default:
        return 0;
    }
}

/* ligne r : plan Y (ou unique), puis en NV12 plan UV, qui commence a scan0 + pitch * luma_rows */
static uint8_t *ligne(const frame *f, int r)
{
    if (f->fmt == PF_NV12 && r >= f->h)
        return f->scan0 + (ptrdiff_t)f->pitch * f->luma_rows + (ptrdiff_t)(r - f->h) * f->pitch;
    return f->scan0 + (ptrdiff_t)r * f->pitch;
}

void dn_apply(denoiser *d, const frame *f, int force)
{
    int octets = 0, lignes = 0;
    if (!d) return;
    if (force <= 0 || !f || !geometrie(f, &octets, &lignes)) { dn_reset(d); return; }
    if (force > 100) force = 100;
    if ((size_t)lignes > SIZE_MAX / sizeof(uint16_t) / (size_t)octets) { dn_reset(d); return; }
    const size_t taille = (size_t)lignes * (size_t)octets;

    if (!d->etat || d->n != taille || d->fmt != f->fmt || d->w != f->w || d->h != f->h) {
        /* premiere image, ou format ou taille changes : l'etat repart de l'image recue, laissee intacte */
        uint16_t *e = (uint16_t *)realloc(d->etat, taille * sizeof *e);
        if (!e) { dn_reset(d); return; }
        d->etat = e;
        d->n = taille;
        d->fmt = f->fmt;
        d->w = f->w;
        d->h = f->h;
        for (int r = 0; r < lignes; ++r) {
            const uint8_t *l = ligne(f, r);
            uint16_t *s = e + (size_t)r * (size_t)octets;
            for (int i = 0; i < octets; ++i) s[i] = (uint16_t)(l[i] << 4);
        }
        return;
    }

    /* Parametres (en 1/16 de niveau) : force 50 -> seuil 6 niveaux, image courante comptee a 62 % */
    const int t = 32 + force * 16 * 8 / 100;            /* seuil : 2 a 10 niveaux */
    const int k = 256 - force * 192 / 100;              /* part de l'image courante : 1 a 0,25 (sur 256) */
    const int c = (256 - k) * (65536 / t);              /* pente de la transition */
    const dn_noyau noyau = d->avx2 ? dn_kernel_avx2 : dn_kernel_sse2;    /* AVX2 seulement si dn_has_avx2() */
    for (int r = 0; r < lignes; ++r)
        noyau(ligne(f, r), d->etat + (size_t)r * (size_t)octets, octets, t, k, c);
}
