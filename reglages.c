/* reglages.c - modele des reglages et liste des pixels chauds (sans Windows). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "json.h"
#include "reglages.h"

static int borne(double v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return (int)v;
}

/* Entier JSON du champ, borne ; present = 0 si absent ou de mauvais type. */
static int champ_num(const jval *obj, const char *cle, double *out)
{
    const jval *v = json_get(obj, cle);
    if (!v || json_type(v) != J_NUM) return 0;
    *out = json_num(v, 0);
    return 1;
}

void rg_defauts(reglages *r)
{
    memset(r, 0, sizeof *r);
    r->image_gardee = 0;
    r->image.auto_bb = RG_DEF_AUTO;
    r->image.kelvin = RG_DEF_KELVIN;
    r->image.luminosite = RG_DEF_LUM;
    r->image.contraste = RG_DEF_CON;
    r->image.teinte = RG_DEF_TEINTE;
    r->ips = RG_IPS_DEFAUT;
    r->lissage = RG_LISSAGE_DEFAUT;
    r->masquage = 1;
}

int rg_parse(const char *json, size_t len, reglages *r)
{
    rg_defauts(r);
    jval *racine = json_parse(json, len);
    if (!racine) return -1;
    if (json_type(racine) != J_OBJ) { json_free(racine); return -1; }

    double d;
    if (champ_num(racine, "lissage", &d)) r->lissage = borne(d, 0, 100);
    /* 30 ou 60 exactement ; toute autre valeur : 60 */
    if (champ_num(racine, "ips", &d) && d == 30.0) r->ips = 30;
    const jval *m = json_get(racine, "masquage");
    if (m && json_type(m) == J_BOOL) r->masquage = json_bool(m, 1) ? 1 : 0;

    const jval *im = json_get(racine, "image");
    if (im && json_type(im) == J_OBJ) {
        const jval *a = json_get(im, "auto");
        double k, l, c;
        /* section retenue seulement si complete et bien typee */
        if (a && json_type(a) == J_BOOL && champ_num(im, "kelvin", &k)
            && champ_num(im, "luminosite", &l) && champ_num(im, "contraste", &c)) {
            if (k < -1e9) k = -1e9;
            if (k > 1e9) k = 1e9;
            /* arrondi au plus proche du pas de 100, puis bornes */
            double pas = (double)RG_KELVIN_PAS;
            double q = k / pas;
            q = (q >= 0) ? (double)(long long)(q + 0.5) : -(double)(long long)(-q + 0.5);
            r->image.kelvin = borne(q * pas, RG_KELVIN_MIN, RG_KELVIN_MAX);
            r->image.auto_bb = json_bool(a, 0) ? 1 : 0;
            r->image.luminosite = borne(l, 0, RG_LUM_MAX);
            r->image.contraste = borne(c, 0, RG_CON_MAX);
            /* teinte facultative (ancien fichier : 0) */
            if (champ_num(im, "teinte", &d)) {
                if (d < -1e9) d = -1e9;
                if (d > 1e9) d = 1e9;
                r->image.teinte = borne(d, -RG_TEINTE_MAX, RG_TEINTE_MAX);
            }
            r->image_gardee = 1;
        }
    }
    json_free(racine);
    return 0;
}

char *rg_format(const reglages *r)
{
    jbuf b;
    jb_init(&b);
    jb_obj_begin(&b);
    jb_key(&b, "version"); jb_int(&b, 1);
    jb_key(&b, "ips"); jb_int(&b, r->ips == 30 ? 30 : 60);
    jb_key(&b, "lissage"); jb_int(&b, r->lissage);
    jb_key(&b, "masquage"); jb_bool(&b, r->masquage);
    if (r->image_gardee) {
        jb_key(&b, "image");
        jb_obj_begin(&b);
        jb_key(&b, "auto"); jb_bool(&b, r->image.auto_bb);
        jb_key(&b, "kelvin"); jb_int(&b, r->image.kelvin);
        jb_key(&b, "teinte"); jb_int(&b, r->image.teinte);
        jb_key(&b, "luminosite"); jb_int(&b, r->image.luminosite);
        jb_key(&b, "contraste"); jb_int(&b, r->image.contraste);
        jb_obj_end(&b);
    }
    jb_obj_end(&b);
    return jb_take(&b);
}

int rg_types_cadence(const type_cadence *t, int n, int ips, int *garde, int *repli)
{
    int i, k = 0;
    unsigned long long cible = ips == 30 ? 30 : 60;
    if (repli) *repli = 0;
    if (!t || !garde || n <= 0) return 0;
    /* |num / den - cible| <= 0,5  <=>  (2 cible - 1) den <= 2 num <= (2 cible + 1) den, en entiers 64 bits */
    for (i = 0; i < n; i++) {
        unsigned long long num2 = 2ULL * t[i].num, den = t[i].den;
        if (t[i].non_compresse && den && num2 >= (2 * cible - 1) * den && num2 <= (2 * cible + 1) * den)
            garde[k++] = i;
    }
    if (k) return k;
    for (i = 0; i < n; i++)
        if (t[i].non_compresse) garde[k++] = i;
    if (k && repli) *repli = 1;
    return k;
}

/* Lit un entier decimal (signe accepte) en p, sans depasser end. 0 si absent ou trop long. */
static int lire_entier(const char **p, const char *end, int *out)
{
    const char *s = *p;
    int neg = 0, chiffres = 0;
    long v = 0;
    if (s < end && (*s == '-' || *s == '+')) { neg = (*s == '-'); s++; }
    while (s < end && *s >= '0' && *s <= '9') {
        if (++chiffres > 9) return 0;
        v = v * 10 + (*s - '0');
        s++;
    }
    if (!chiffres) return 0;
    *out = (int)(neg ? -v : v);
    *p = s;
    return 1;
}

static const char *saute_blancs(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t')) p++;
    return p;
}

int px_parse(const char *text, size_t len, defect *out, int max)
{
    int n = 0;
    const char *p = text, *fin = text + len;
    while (p < fin && n < max) {
        const char *ligne_fin = p;
        while (ligne_fin < fin && *ligne_fin != '\n') ligne_fin++;
        const char *q = saute_blancs(p, ligne_fin);
        int x, y, r;
        if (q < ligne_fin && *q != '#' && lire_entier(&q, ligne_fin, &x)) {
            q = saute_blancs(q, ligne_fin);
            if (lire_entier(&q, ligne_fin, &y)) {
                q = saute_blancs(q, ligne_fin);
                if (lire_entier(&q, ligne_fin, &r)) {
                    q = saute_blancs(q, ligne_fin);
                    if (q < ligne_fin && *q == '\r') q++;
                    if (q == ligne_fin && r >= 1 && r <= 8
                        && x >= 0 && x < PX_REF_W && y >= 0 && y < PX_REF_H) {
                        out[n].x = x; out[n].y = y; out[n].r = r;
                        n++;
                    }
                }
            }
        }
        p = ligne_fin < fin ? ligne_fin + 1 : fin;
    }
    return n;
}

char *px_format(const defect *d, int n)
{
    static const char entete[] =
        "# Pixels chauds de la Facecam (x y rayon), image 1920x1080, zoom 100 %\n";
    size_t cap = sizeof entete + (size_t)(n > 0 ? n : 0) * 32 + 1;
    char *s = malloc(cap);
    if (!s) return NULL;
    size_t k = (size_t)sprintf(s, "%s", entete);
    for (int i = 0; i < n; i++)
        k += (size_t)sprintf(s + k, "%d %d %d\n", d[i].x, d[i].y, d[i].r);
    return s;
}
