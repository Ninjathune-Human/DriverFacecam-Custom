/* propose.c - proposition de correction : mesures sur l'image, pas de reglage (kelvin en mireds, luminosite,
   contraste), deroulement en 3 passes au plus avec pentes reestimees par la secante. */
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "propose.h"

#define Y_CIBLE 115.0
#define Y_TOL 8.0
#define ETENDUE_CIBLE 217
#define ETENDUE_TOL 15
#define ECRETES_MAX 0.01
#define CHAUD_TOL 2.0
#define Y_ECRETE_BAS 5
#define Y_ECRETE_HAUT 250
#define Y_NEUTRE_MIN 40
#define Y_NEUTRE_MAX 220
#define CHROMA_NEUTRE_MAX 40

#define G_COUL_NOM 0.12         /* (Cr - Cb) par mired : pente nominale */
#define G_LUM_NOM 0.5           /* niveaux de Y par pas de luminosite : pente nominale */
#define G_RAPPORT_MAX 4.0       /* une pente estimee est gardee entre nominale / 4 et nominale x 4 */
#define SECANTE_MIRED_MIN 5.0   /* ecart minimal entre deux mesures pour estimer une pente */
#define SECANTE_LUM_MIN 4.0

#define DELAI_MESURE_MS 400u
#define LIMITE_MS 5000u
#define PASSES_MAX 3

static int borne(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int prop_stats(const frame *f, img_stats *s)
{
    uint32_t hist[256], n = 0, n_ecr = 0, n_neu = 0;
    uint64_t somme_y = 0, poids = 0, cumul = 0;
    int64_t somme_d = 0;
    const uint8_t *uv = NULL;
    int x, y, x0, x1, y0, y1, i, p2 = -1, p98 = -1;

    if (!f || !s || !f->scan0 || f->w < 2 || f->h < 2) return -1;
    switch (f->fmt) {
    case PF_NV12: case PF_YUY2: case PF_UYVY: case PF_RGB32: break;
    default: return -1;
    }
    if (f->fmt == PF_NV12) {
        if (f->luma_rows < f->h) return -1;
        uv = f->scan0 + (ptrdiff_t)f->pitch * f->luma_rows;
    }
    memset(hist, 0, sizeof hist);
    x0 = f->w / 4; x1 = (int)((3LL * f->w) / 4);
    y0 = f->h / 4; y1 = (int)((3LL * f->h) / 4);
    /* premier pixel de chaque bloc 2 x 2 entier : x + 1 < w et y + 1 < h, chroma comprise */
    for (y = 0; y + 1 < f->h; y += 2) {
        const uint8_t *l = f->scan0 + (ptrdiff_t)y * f->pitch;
        const uint8_t *c = uv ? uv + (ptrdiff_t)(y / 2) * f->pitch : NULL;
        int ligne_centre = y >= y0 && y < y1;
        for (x = 0; x + 1 < f->w; x += 2) {
            int yy, cb, cr, w8 = ligne_centre && x >= x0 && x < x1 ? 2 : 1;
            switch (f->fmt) {
            case PF_NV12: yy = l[x]; cb = c[x]; cr = c[x + 1]; break;
            case PF_YUY2: yy = l[2 * x]; cb = l[2 * x + 1]; cr = l[2 * x + 3]; break;
            case PF_UYVY: yy = l[2 * x + 1]; cb = l[2 * x]; cr = l[2 * x + 2]; break;
            default: {
                /* BT.601 pleine echelle ; numerateurs toujours positifs (decalage 128 x 256 + 128) */
                int b = l[4 * x], g = l[4 * x + 1], r = l[4 * x + 2];
                yy = (77 * r + 150 * g + 29 * b + 128) >> 8;
                cb = (-43 * r - 85 * g + 128 * b + 32896) >> 8;
                cr = (128 * r - 107 * g - 21 * b + 32896) >> 8;
                if (cb > 255) cb = 255;
                if (cr > 255) cr = 255;
                break;
            }
            }
            hist[yy]++;
            n++;
            somme_y += (uint64_t)yy * (uint64_t)w8;
            poids += (uint64_t)w8;
            if (yy <= Y_ECRETE_BAS || yy >= Y_ECRETE_HAUT) n_ecr++;
            if (yy >= Y_NEUTRE_MIN && yy <= Y_NEUTRE_MAX && abs(cb - 128) + abs(cr - 128) <= CHROMA_NEUTRE_MAX) {
                n_neu++;
                somme_d += cr - cb;
            }
        }
    }
    /* centile q : plus petite valeur v telle qu'au moins q % des pixels soient <= v */
    for (i = 0; i < 256; i++) {
        cumul += hist[i];
        if (p2 < 0 && cumul * 100 >= (uint64_t)n * 2) p2 = i;
        if (cumul * 100 >= (uint64_t)n * 98) { p98 = i; break; }
    }
    s->y_centre = (double)somme_y / (double)poids;
    s->p2 = p2;
    s->p98 = p98;
    s->ecretes = (double)n_ecr / (double)n;
    s->n_neutres = (int)n_neu;
    s->chaud = n_neu ? (double)somme_d / (double)n_neu : 0.0;
    return 0;
}

/* Gain du contraste dans le modele nominal (pivot sur 128). */
static double gain_contraste(int c) { return 0.6 + 0.08 * borne(c, 0, RG_CON_MAX); }

/* Kelvin au pas de 100 le plus proche de m mireds, borne. */
static int kelvin_de_mired(double m)
{
    double k;
    if (!(m > 1e6 / RG_KELVIN_MAX)) return RG_KELVIN_MAX;
    k = 1e6 / m;
    if (k <= RG_KELVIN_MIN) return RG_KELVIN_MIN;
    return borne((int)floor(k / RG_KELVIN_PAS + 0.5) * RG_KELVIN_PAS, RG_KELVIN_MIN, RG_KELVIN_MAX);
}

static int luminosite_de(double l)
{
    if (!(l > 0.0)) return 0;
    if (l >= RG_LUM_MAX) return RG_LUM_MAX;
    return (int)floor(l + 0.5);
}

/* Pas de reglage avec les pentes g_coul ((Cr - Cb) par mired) et g_lum (Y par pas de luminosite).
   Chaque valeur hors tolerance est visee au centre de sa cible ; une valeur dans la tolerance ne bouge pas,
   sauf la luminosite qui compense le deplacement de y_centre prevu quand le contraste change.
   couleur 0 : balance des blancs hors des cibles, kelvin et auto laisses tels quels. */
static int etape(const img_stats *s, const image_vals *cur, image_vals *next, double g_coul, double g_lum,
                 int couleur)
{
    int etendue = s->p98 - s->p2;
    int ecrete = !(s->ecretes < ECRETES_MAX);
    int ok_coul = !couleur || s->n_neutres <= 0 || fabs(s->chaud) <= CHAUD_TOL;
    int ok_lum = fabs(s->y_centre - Y_CIBLE) <= Y_TOL;
    int ok_con = abs(etendue - ETENDUE_CIBLE) <= ETENDUE_TOL && !ecrete;
    int con = cur->contraste;

    *next = *cur;
    if (couleur) next->auto_bb = 0;
    if (ok_coul && ok_lum && ok_con) return 1;

    /* chaud = g x (mired(scene) - mired(reglage)) : chaud > 0 -> plus de mireds -> moins de kelvins */
    if (!ok_coul) {
        double m = 1e6 / borne(cur->kelvin, RG_KELVIN_MIN, RG_KELVIN_MAX) + s->chaud / g_coul;
        next->kelvin = kelvin_de_mired(m);
    }

    /* contraste par pas de 1 vers l'etendue cible ; pas de hausse tant que l'image est ecretee (exposition
       a corriger d'abord) ; ecretee avec une bonne exposition : baisse */
    if (etendue > ETENDUE_CIBLE + ETENDUE_TOL) con--;
    else if (etendue < ETENDUE_CIBLE - ETENDUE_TOL) { if (!ecrete) con++; }
    else if (ecrete && ok_lum) con--;
    next->contraste = borne(con, 0, RG_CON_MAX);

    /* y = 128 + scene x gain_contraste + g_lum x (luminosite - 128) */
    if (!ok_lum || next->contraste != cur->contraste) {
        double r = gain_contraste(next->contraste) / gain_contraste(cur->contraste);
        double scene = s->y_centre - 128.0 - g_lum * (cur->luminosite - 128);
        next->luminosite = luminosite_de(128.0 + (Y_CIBLE - 128.0 - r * scene) / g_lum);
    }
    return 0;
}

int prop_step(const img_stats *s, const image_vals *cur, image_vals *next)
{
    if (!s || !cur || !next) return 0;
    return etape(s, cur, next, G_COUL_NOM, G_LUM_NOM, 1);
}

void prop_restore(const image_vals *v, const cam_ops *cam)
{
    if (!v || !cam || !cam->set) return;
    /* auto coupe d'abord (le kelvin est alors accepte), ou remis en dernier */
    if (!v->auto_bb) cam->set(cam->ctx, CTL_BB_AUTO, v->auto_bb);
    cam->set(cam->ctx, CTL_KELVIN, v->kelvin);
    cam->set(cam->ctx, CTL_LUMINOSITE, v->luminosite);
    cam->set(cam->ctx, CTL_CONTRASTE, v->contraste);
    if (v->auto_bb) cam->set(cam->ctx, CTL_BB_AUTO, v->auto_bb);
}

static void termine_echec(prop_op *op, const char *msg)
{
    op->proposition = op->avant;
    op->etat = OP_ECHEC;
    op->termine = 1;
    snprintf(op->message, sizeof op->message, "%s", msg);
}

void prop_begin(prop_op *op, const cam_ops *cam, uint64_t now_ms)
{
    int v, kelvin_lu = 0, lu = 0;
    if (!op) return;
    memset(op, 0, sizeof *op);
    op->etat = OP_EN_COURS;
    op->t_debut = op->t_reglage = now_ms;
    op->g_coul = G_COUL_NOM;
    op->g_lum = G_LUM_NOM;
    op->avant.auto_bb = RG_DEF_AUTO;
    op->avant.kelvin = RG_DEF_KELVIN;
    op->avant.luminosite = RG_DEF_LUM;
    op->avant.contraste = RG_DEF_CON;
    if (cam && cam->get) {
        if (cam->get(cam->ctx, CTL_BB_AUTO, &v) == 0) { op->avant.auto_bb = v; lu++; }
        if (cam->get(cam->ctx, CTL_KELVIN, &v) == 0) { op->avant.kelvin = v; kelvin_lu = 1; }
        if (cam->get(cam->ctx, CTL_LUMINOSITE, &v) == 0) { op->avant.luminosite = v; lu++; }
        if (cam->get(cam->ctx, CTL_CONTRASTE, &v) == 0) { op->avant.contraste = v; lu++; }
    }
    /* sans auto, luminosite ou contraste, avant ne pourrait pas etre remis : rien n'est encore regle */
    if (lu < 3) {
        termine_echec(op, "Réglage de la caméra impossible");
        return;
    }
    op->cur = op->avant;
    op->cur.auto_bb = 0;
    op->cur.kelvin = borne(op->avant.kelvin, RG_KELVIN_MIN, RG_KELVIN_MAX);
    /* l'auto d'abord : certaines cameras refusent le kelvin tant que l'auto est actif */
    if (!cam || !cam->set || cam->set(cam->ctx, CTL_BB_AUTO, 0) != 0) {
        op->erreur_reglage = 1;
        return;
    }
    if (!kelvin_lu || op->cur.kelvin != op->avant.kelvin)
        if (cam->set(cam->ctx, CTL_KELVIN, op->cur.kelvin) != 0) op->erreur_reglage = 1;
}

static op_etat echec(prop_op *op, const cam_ops *cam, const char *msg)
{
    prop_restore(&op->avant, cam);
    termine_echec(op, msg);
    return OP_ECHEC;
}

void prop_abort(prop_op *op)
{
    if (!op || op->termine) return;
    termine_echec(op, "Interrompu");
}

static op_etat fini(prop_op *op)
{
    op->proposition = op->cur;
    op->etat = OP_FINI;
    op->termine = 1;
    snprintf(op->message, sizeof op->message, "Proposition : %d K, luminosité %d, contraste %d%s",
             op->cur.kelvin, op->cur.luminosite, op->cur.contraste,
             op->sans_couleur ? " ; balance des blancs inchangée (aucune zone neutre)" : "");
    return OP_FINI;
}

/* Pentes reelles estimees par la secante entre la mesure precedente et celle-ci ; gardees si plausibles. */
static void estime_pentes(prop_op *op, const img_stats *s)
{
    const img_stats *p = &op->st_prec;
    const image_vals *a = &op->v_prec, *b = &op->cur;
    if (!op->a_prec) return;
    if (!op->sans_couleur && p->n_neutres > 0 && s->n_neutres > 0) {
        double dm = 1e6 / borne(b->kelvin, RG_KELVIN_MIN, RG_KELVIN_MAX)
                  - 1e6 / borne(a->kelvin, RG_KELVIN_MIN, RG_KELVIN_MAX);
        if (fabs(dm) >= SECANTE_MIRED_MIN) {
            double g = -(s->chaud - p->chaud) / dm;
            if (g >= G_COUL_NOM / G_RAPPORT_MAX && g <= G_COUL_NOM * G_RAPPORT_MAX) op->g_coul = g;
        }
    }
    /* aussi sur une image ecretee (y_centre reste monotone en luminosite) ; le contraste change est retire avec
       le modele nominal */
    {
        double r = gain_contraste(b->contraste) / gain_contraste(a->contraste);
        double den = (b->luminosite - 128) - r * (a->luminosite - 128);
        if (fabs(den) >= SECANTE_LUM_MIN) {
            double g = (s->y_centre - 128.0 - r * (p->y_centre - 128.0)) / den;
            if (g >= G_LUM_NOM / G_RAPPORT_MAX && g <= G_LUM_NOM * G_RAPPORT_MAX) op->g_lum = g;
        }
    }
}

/* Balance des blancs remise comme avant (kelvin, puis auto), seulement ce qui change ; -1 si refuse. */
static int remet_balance(prop_op *op, const cam_ops *cam)
{
    if (!cam || !cam->set) return -1;
    if (op->cur.kelvin != op->avant.kelvin) {
        if (cam->set(cam->ctx, CTL_KELVIN, op->avant.kelvin) != 0) return -1;
        op->cur.kelvin = op->avant.kelvin;
    }
    if (op->cur.auto_bb != op->avant.auto_bb) {
        if (cam->set(cam->ctx, CTL_BB_AUTO, op->avant.auto_bb) != 0) return -1;
        op->cur.auto_bb = op->avant.auto_bb;
    }
    return 0;
}

/* Applique les valeurs qui changent ; -1 si la camera en refuse une. */
static int applique(prop_op *op, const cam_ops *cam, const image_vals *next)
{
    if (!cam || !cam->set) return -1;
    if (next->kelvin != op->cur.kelvin) {
        if (cam->set(cam->ctx, CTL_KELVIN, next->kelvin) != 0) return -1;
        op->cur.kelvin = next->kelvin;
    }
    if (next->luminosite != op->cur.luminosite) {
        if (cam->set(cam->ctx, CTL_LUMINOSITE, next->luminosite) != 0) return -1;
        op->cur.luminosite = next->luminosite;
    }
    if (next->contraste != op->cur.contraste) {
        if (cam->set(cam->ctx, CTL_CONTRASTE, next->contraste) != 0) return -1;
        op->cur.contraste = next->contraste;
    }
    return 0;
}

op_etat prop_frame(prop_op *op, const frame *f, uint64_t now_ms, const cam_ops *cam)
{
    img_stats st;
    image_vals next;
    int atteint;
    if (!op) return OP_ECHEC;
    if (op->termine) return op->etat;
    if (op->erreur_reglage) return echec(op, cam, "Réglage de la caméra impossible");
    if (now_ms > op->t_debut && now_ms - op->t_debut > LIMITE_MS)
        return echec(op, cam, "La caméra ne répond pas");
    if (!f || !f->scan0 || f->fmt == PF_AUTRE) return echec(op, cam, "Format d'image non pris en charge");
    if (now_ms < op->t_reglage + DELAI_MESURE_MS) return OP_EN_COURS;
    if (prop_stats(f, &st) != 0) return echec(op, cam, "Format d'image non pris en charge");

    op->passes++;
    /* premiere mesure avec moins de 1 % de pixels neutres : la couleur ne peut pas etre jugee (dominante
       peut-etre creee par la coupure de l'auto) ; balance des blancs remise, puis exclue des cibles */
    if (op->passes == 1 && (long long)st.n_neutres * 100 < (long long)(f->w / 2) * (f->h / 2)) {
        op->sans_couleur = 1;
        if (remet_balance(op, cam) != 0) return echec(op, cam, "Réglage de la caméra impossible");
        op->t_reglage = now_ms;
    }
    estime_pentes(op, &st);
    atteint = etape(&st, &op->cur, &next, op->g_coul, op->g_lum, !op->sans_couleur);
    if (atteint || op->passes >= PASSES_MAX || memcmp(&next, &op->cur, sizeof next) == 0) return fini(op);
    op->st_prec = st;
    op->v_prec = op->cur;
    op->a_prec = 1;
    if (applique(op, cam, &next) != 0) return echec(op, cam, "Réglage de la caméra impossible");
    op->t_reglage = now_ms;
    return OP_EN_COURS;
}
