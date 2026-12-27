/* test_propose.c - proposition de correction : mesures sur l'image, pas de reglage, deroulement sur camera simulee.
   Option -v : affiche le tableau des essais. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "check.h"
#include "propose.h"
#include "simcam.h"

static simcam sim;
static int verbeux = 0;

static int kelvin_en_butee(const image_vals *v) { return v->kelvin <= RG_KELVIN_MIN || v->kelvin >= RG_KELVIN_MAX; }
static int luminosite_en_butee(const image_vals *v) { return v->luminosite <= 0 || v->luminosite >= RG_LUM_MAX; }
static int contraste_en_butee(const image_vals *v) { return v->contraste <= 0 || v->contraste >= RG_CON_MAX; }

static image_vals vals(int a, int k, int l, int c)
{
    image_vals v;
    v.auto_bb = a; v.kelvin = k; v.luminosite = l; v.contraste = c; v.teinte = 0;
    return v;
}

static int memes_vals(const image_vals *a, const image_vals *b) { return memcmp(a, b, sizeof *a) == 0; }

static img_stats stats(double y, int p2, int p98, double ecr, double chaud, int neutres)
{
    img_stats s;
    s.y_centre = y; s.p2 = p2; s.p98 = p98; s.ecretes = ecr; s.chaud = chaud; s.n_neutres = neutres;
    return s;
}

static frame frame_de(pixfmt fmt, uint8_t *buf, int w, int h, long pitch)
{
    frame f;
    f.fmt = fmt; f.scan0 = buf; f.pitch = pitch; f.w = w; f.h = h; f.luma_rows = h;
    return f;
}

/* ---------- prop_stats ---------- */

static void test_stats(void)
{
    static uint8_t buf[16 * 16 * 2];
    uint8_t *p;
    frame f;
    img_stats s;
    int x, y;

    /* uniforme : Y 100, chroma neutre ; 8 x 8 -> 16 echantillons */
    memset(buf, 100, 64); memset(buf + 64, 128, 32);
    f = frame_de(PF_NV12, buf, 8, 8, 8);
    CHECK(prop_stats(&f, &s) == 0);
    CHECK(fabs(s.y_centre - 100) < 1e-9 && s.p2 == 100 && s.p98 == 100);
    CHECK(s.ecretes == 0 && s.chaud == 0 && s.n_neutres == 16);

    /* poids 2 dans le quart central : 200 au centre, 100 ailleurs -> (16*2*200 + 48*100) / 80 = 140 */
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) buf[y * 16 + x] = (uint8_t)(x >= 4 && x < 12 && y >= 4 && y < 12 ? 200 : 100);
    memset(buf + 256, 128, 128);
    f = frame_de(PF_NV12, buf, 16, 16, 16);
    CHECK(prop_stats(&f, &s) == 0 && fabs(s.y_centre - 140) < 1e-9);

    /* centiles et ecretes : 100 echantillons 0, 2, ..., 198 */
    p = (uint8_t *)malloc(200 * 2 + 200);
    for (x = 0; x < 200; x++) { p[x] = (uint8_t)x; p[200 + x] = (uint8_t)x; }
    memset(p + 400, 128, 200);
    f = frame_de(PF_NV12, p, 200, 2, 200);
    CHECK(prop_stats(&f, &s) == 0 && s.p2 == 2 && s.p98 == 194);
    CHECK(fabs(s.ecretes - 0.03) < 1e-9);                       /* 0, 2 et 4 */
    for (x = 0; x < 200; x++) p[x] = (uint8_t)(x < 20 ? 0 : x < 40 ? 255 : 128);
    CHECK(prop_stats(&f, &s) == 0 && fabs(s.ecretes - 0.2) < 1e-9);
    free(p);

    /* neutres et chaud (YUY2, 8 x 2 : 4 paires) : Cr - Cb = 20 neutre, Cr 200 non neutre, Y 30 non neutre */
    { uint8_t q[] = { 100, 118, 100, 138,   100, 118, 100, 138,   100, 128, 100, 200,   30, 118, 30, 138,
                      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
      f = frame_de(PF_YUY2, q, 8, 2, 16);
      CHECK(prop_stats(&f, &s) == 0 && s.n_neutres == 2 && fabs(s.chaud - 20) < 1e-9);
      /* UYVY : memes valeurs reordonnees */
      { uint8_t u[32]; int i;
        for (i = 0; i < 32; i += 4) { u[i] = q[i + 1]; u[i + 1] = q[i]; u[i + 2] = q[i + 3]; u[i + 3] = q[i + 2]; }
        f = frame_de(PF_UYVY, u, 8, 2, 16);
        CHECK(prop_stats(&f, &s) == 0 && s.n_neutres == 2 && fabs(s.chaud - 20) < 1e-9); } }

    /* aucun neutre : chaud 0 */
    { uint8_t q[8] = { 100, 128, 100, 220, 0, 0, 0, 0 };
      f = frame_de(PF_YUY2, q, 2, 2, 4);
      CHECK(prop_stats(&f, &s) == 0 && s.n_neutres == 0 && s.chaud == 0); }

    /* RGB32 en BT.601 pleine echelle : blanc 255, noir 0, gris 128 neutre, rouge-gris chaud > 0 */
    { uint8_t q[4 * 4] = { 255, 255, 255, 0,   0, 0, 0, 0,   128, 128, 128, 0,   0, 0, 0, 0 };
      f = frame_de(PF_RGB32, q, 2, 2, 8);
      CHECK(prop_stats(&f, &s) == 0 && s.p2 == 255 && s.ecretes == 1.0);
      q[0] = q[1] = q[2] = 0;
      CHECK(prop_stats(&f, &s) == 0 && s.p2 == 0 && s.ecretes == 1.0);
      q[0] = q[1] = q[2] = 128;
      CHECK(prop_stats(&f, &s) == 0 && s.p2 == 128 && s.n_neutres == 1 && fabs(s.chaud) <= 1);
      q[0] = 110; q[1] = 128; q[2] = 150;               /* B G R */
      CHECK(prop_stats(&f, &s) == 0 && s.n_neutres == 1 && s.chaud > 20); }

    /* formats inconnus ou invalides */
    f = frame_de(PF_AUTRE, buf, 8, 8, 8);
    CHECK(prop_stats(&f, &s) == -1);
    CHECK(prop_stats(NULL, &s) == -1);
    f = frame_de(PF_NV12, buf, 1, 8, 8);
    CHECK(prop_stats(&f, &s) == -1);                    /* aucun echantillon */
    f = frame_de(PF_NV12, buf, 8, 8, 8); f.luma_rows = 4;
    CHECK(prop_stats(&f, &s) == -1);

    /* tailles impaires, tampons au plus juste (ASan) */
    { uint8_t *t = (uint8_t *)malloc(2 * 5 * 3);
      memset(t, 128, 2 * 5 * 3);
      f = frame_de(PF_YUY2, t, 5, 3, 10);
      CHECK(prop_stats(&f, &s) == 0);
      f.fmt = PF_UYVY;
      CHECK(prop_stats(&f, &s) == 0);
      free(t); }
    { uint8_t *t = (uint8_t *)malloc(5 * 3 + 5 * 1);
      memset(t, 128, 5 * 3 + 5);
      f = frame_de(PF_NV12, t, 5, 3, 5);
      CHECK(prop_stats(&f, &s) == 0 && s.p2 == 128);
      free(t); }
    { uint8_t *t = (uint8_t *)malloc(4 * 5 * 3);
      memset(t, 128, 4 * 5 * 3);
      f = frame_de(PF_RGB32, t + 4 * 5 * 2, 5, 3, -20);
      CHECK(prop_stats(&f, &s) == 0 && s.p2 == 128);
      free(t); }
}

/* La meme scene dans les quatre formats donne les memes mesures. */
static void test_stats_formats(void)
{
    cam_ops cam;
    frame f;
    img_stats r, s;
    pixfmt fmts[3] = { PF_YUY2, PF_UYVY, PF_RGB32 };
    int i;
    sim_init(&sim, &cam, 6500, 100, 1);         /* auto coupe : 3200 K sous 6500 K, Cr - Cb = -19 */
    sim_force(&sim, CTL_BB_AUTO, 0);
    sim_render(&sim, PF_NV12, 0, &f);
    CHECK(prop_stats(&f, &r) == 0);
    CHECK(fabs(r.chaud + 19.0) < 1.0 && r.n_neutres > 5000);
    for (i = 0; i < 4; i++) {
        sim_render(&sim, i < 3 ? fmts[i] : PF_RGB32, i == 3, &f);
        CHECK(prop_stats(&f, &s) == 0);
        CHECK(fabs(s.y_centre - r.y_centre) < 1.0 && abs(s.p2 - r.p2) <= 2 && abs(s.p98 - r.p98) <= 2);
        CHECK(fabs(s.ecretes - r.ecretes) < 0.005 && fabs(s.chaud - r.chaud) < 1.0);
        CHECK(abs(s.n_neutres - r.n_neutres) <= r.n_neutres / 50);
    }
}

/* ---------- prop_step ---------- */

static void test_step(void)
{
    img_stats parfaites = stats(115, 10, 227, 0, 0, 1000), s;
    image_vals cur = vals(1, 5600, 132, 6), next;
    int i;

    CHECK(prop_step(&parfaites, &cur, &next) == 1);
    CHECK(next.auto_bb == 0 && next.kelvin == 5600 && next.luminosite == 132 && next.contraste == 6);
    /* bords des tolerances */
    s = stats(107, 10, 227, 0, 2, 1000);      CHECK(prop_step(&s, &cur, &next) == 1);
    s = stats(123, 20, 252, 0.0099, -2, 1);   CHECK(prop_step(&s, &cur, &next) == 1);
    s = stats(115, 20, 222, 0, 5, 0);         CHECK(prop_step(&s, &cur, &next) == 1);   /* sans neutre */
    s = stats(115, 10, 227, 0.01, 0, 1000);   CHECK(prop_step(&s, &cur, &next) == 0);
    s = stats(106.9, 10, 227, 0, 0, 1000);    CHECK(prop_step(&s, &cur, &next) == 0);
    s = stats(115, 10, 243, 0, 0, 1000);      CHECK(prop_step(&s, &cur, &next) == 0);
    s = stats(115, 10, 227, 0, 2.1, 1000);    CHECK(prop_step(&s, &cur, &next) == 0);

    /* trop chaude : kelvin baisse ; trop froide : monte ; pas de 100, borne ; luminosite et contraste intacts */
    cur = vals(0, 5600, 132, 6);
    s = parfaites; s.chaud = 10;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.kelvin < 5600 && next.kelvin % 100 == 0);
    CHECK(next.luminosite == 132 && next.contraste == 6 && next.auto_bb == 0);
    s.chaud = -10;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.kelvin > 5600 && next.kelvin % 100 == 0);
    s.chaud = -200;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.kelvin == RG_KELVIN_MAX);
    s.chaud = 200;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.kelvin == RG_KELVIN_MIN);
    s.chaud = 10; s.n_neutres = 0;
    CHECK(prop_step(&s, &cur, &next) == 1 && next.kelvin == 5600);        /* sans neutre : couleur non jugee */
    s.y_centre = 60;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.kelvin == 5600 && next.luminosite > 132);   /* kelvin inchange */
    for (i = -60; i <= 60; i += 3) {
        s = parfaites; s.chaud = i;
        prop_step(&s, &cur, &next);
        CHECK(next.kelvin % 100 == 0 && next.kelvin >= RG_KELVIN_MIN && next.kelvin <= RG_KELVIN_MAX);
        CHECK(i > 2 ? next.kelvin < 5600 : i < -2 ? next.kelvin > 5600 : next.kelvin == 5600);
    }
    /* la teinte n'est pas une commande de la camera : la proposition la laisse telle quelle */
    cur = vals(0, 5600, 132, 6); cur.teinte = -40;
    s = parfaites; s.chaud = 10; s.y_centre = 60;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.teinte == -40 && next.kelvin < 5600);
    CHECK(prop_step(&parfaites, &cur, &next) == 1 && next.teinte == -40);
    /* modele de simcam au gain 1 : 3200 K regle sous 5000 K -> Cr - Cb = 0,12 x (200 - 312,5) = -13,5 */
    cur = vals(0, 3200, 128, 3);
    s = parfaites; s.chaud = -13.5;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.kelvin == 5000);

    /* luminosite */
    cur = vals(0, 5600, 132, 6);
    s = parfaites; s.y_centre = 60;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.luminosite > 132 && next.contraste == 6 && next.kelvin == 5600);
    s.y_centre = 180;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.luminosite < 132);
    cur.luminosite = 255; s.y_centre = 30;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.luminosite == 255);
    cur.luminosite = 0; s.y_centre = 250;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.luminosite == 0);

    /* contraste par pas de 1 */
    cur = vals(0, 5600, 132, 6);
    s = parfaites; s.p98 = s.p2 + 150;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.contraste == 7);
    s.p98 = s.p2 + 250;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.contraste == 5);
    s.p98 = s.p2 + 150; s.ecretes = 0.05;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.contraste == 6);        /* ecretee : pas plus de contraste */
    s.p98 = s.p2 + 217; s.ecretes = 0.05;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.contraste == 5);        /* etendue bonne mais ecretee */
    cur.contraste = 10; s.p98 = s.p2 + 150; s.ecretes = 0;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.contraste == 10);
    cur.contraste = 0; s.p98 = s.p2 + 250;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.contraste == 0);
    /* contraste change : la luminosite compense le deplacement prevu, meme si y_centre est dans la tolerance
       (contraste pivotant sur 128 : 115 -> 128 - 13 x 0,92 / 0,84 = 113,8 ; 110 -> 108,3) */
    cur = vals(0, 5600, 128, 3);
    s = parfaites; s.y_centre = 115.0; s.p98 = s.p2 + 150;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.contraste == 4 && next.luminosite > 128);
    s.y_centre = 110.0;
    CHECK(prop_step(&s, &cur, &next) == 0 && next.contraste == 4 && next.luminosite == 141);
}

/* ---------- deroulement ---------- */

typedef struct { int passes; uint64_t t_fin; img_stats st; image_vals prop; } resultat;

/* Fournit les images de simcam toutes les 33 ms jusqu'a la fin de l'operation ; renvoie l'etat final. */
static op_etat derouler(prop_op *op, const cam_ops *cam, pixfmt fmt, uint64_t *t_fin)
{
    op_etat etat = OP_EN_COURS;
    uint64_t t;
    frame f;
    for (t = 0; t <= 6000 && etat == OP_EN_COURS; t += 33) {
        sim.t = t;
        sim_render(&sim, fmt, fmt == PF_RGB32, &f);
        etat = prop_frame(op, &f, t, cam);
        *t_fin = t;
    }
    return etat;
}

/* Journal : chaque reglage change la valeur ; les groupes de reglages sont espaces d'au moins 400 ms. */
static int journal_correct(int debut, const image_vals *initial)
{
    int dernier[CTL_NB], i, ok = 1;
    uint64_t t_groupe = 0;
    memset(dernier, 0, sizeof dernier);
    dernier[CTL_BB_AUTO] = initial->auto_bb; dernier[CTL_KELVIN] = initial->kelvin;
    dernier[CTL_LUMINOSITE] = initial->luminosite; dernier[CTL_CONTRASTE] = initial->contraste;
    for (i = 0; i < sim.nset && i < SIM_LOG_MAX; i++) {
        int c = sim.log_ctl[i];
        if (c < 0 || c > CTL_CONTRASTE) return 0;
        if (sim.log_val[i] == dernier[c]) ok = 0;
        dernier[c] = sim.log_val[i];
        if (i >= debut && sim.log_t[i] != t_groupe) {
            if (sim.log_t[i] < t_groupe + 400) ok = 0;
            t_groupe = sim.log_t[i];
        }
    }
    return ok;
}

/* Niveaux de verification : cibles strictes (scenes faites pour etre atteintes sans butee) ; verifications de la
   tache seulement (butees admises) ; sans le contraste (limite connue, voir test_matrice). */
enum { NIV_STRICT, NIV_TACHE, NIV_SANS_CONTRASTE };

static void essai(const char *nom, double k_scene, double y_scene, double gain, double amplitude, double pente_lum,
                  pixfmt fmt, int niveau, resultat *res)
{
    cam_ops cam;
    prop_op op;
    image_vals avant_auto_1 = vals(1, 3200, 128, 3), v;
    uint64_t t_fin = 0;
    op_etat etat;
    frame f;
    img_stats st;
    char attendu[160];
    int n0;

    sim_init(&sim, &cam, k_scene, y_scene, gain);
    sim.amplitude = amplitude;
    sim.pente_lum = pente_lum;
    prop_begin(&op, &cam, 0);
    CHECK(sim.v[CTL_BB_AUTO] == 0);
    CHECK(memes_vals(&op.avant, &avant_auto_1));
    CHECK(sim.nset == 1);                               /* l'auto seulement : kelvin lu, garde */
    n0 = sim.nset;
    etat = derouler(&op, &cam, fmt, &t_fin);
    CHECK(etat == OP_FINI && op.passes <= 3 && t_fin <= 1500);
    v = sim_vals(&sim);
    CHECK(memes_vals(&v, &op.proposition) && op.proposition.auto_bb == 0);
    CHECK(journal_correct(n0, &avant_auto_1));
    snprintf(attendu, sizeof attendu, "Proposition : %d K, luminosit\xc3\xa9 %d, contraste %d",
             op.proposition.kelvin, op.proposition.luminosite, op.proposition.contraste);
    CHECK_STR(op.message, attendu);

    sim.t = t_fin + 1000;
    sim_render(&sim, fmt, fmt == PF_RGB32, &f);
    CHECK(prop_stats(&f, &st) == 0);
    CHECK(fabs(st.chaud) <= 2 || kelvin_en_butee(&op.proposition));
    CHECK(fabs(st.y_centre - 115) <= 8 || luminosite_en_butee(&op.proposition));
    if (niveau != NIV_SANS_CONTRASTE) {
        CHECK((abs(st.p98 - st.p2 - 217) <= 15 && st.ecretes < 0.01) || contraste_en_butee(&op.proposition));
    } else {
        /* le premier pas de luminosite (pente nominale) depasse ou bute : la passe 2 est encore ecretee, le
           contraste n'y monte pas et reste a sa valeur de depart ; exposition corrigee ou en butee */
        CHECK(op.proposition.contraste == RG_DEF_CON);
        CHECK(st.ecretes < 0.01 || luminosite_en_butee(&op.proposition));
    }
    if (niveau == NIV_STRICT) {
        CHECK(fabs(st.chaud) <= 2 && fabs(st.y_centre - 115) <= 8);
        CHECK(abs(st.p98 - st.p2 - 217) <= 15 && st.ecretes < 0.01);
    }
    { int nset = sim.nset;
      CHECK(prop_frame(&op, &f, t_fin + 66, &cam) == OP_FINI && sim.nset == nset); }   /* termine : rien */
    prop_restore(&op.avant, &cam);
    v = sim_vals(&sim);
    CHECK(memcmp(&v, &avant_auto_1, sizeof avant_auto_1) == 0);   /* auto compris */
    CHECK(sim.nset > 0 && sim.nset <= SIM_LOG_MAX
          && sim.log_ctl[sim.nset - 1] == CTL_BB_AUTO && sim.log_val[sim.nset - 1] == 1);

    if (res) { res->passes = op.passes; res->t_fin = t_fin; res->st = st; res->prop = op.proposition; }
    if (verbeux)
        printf("%-28s %5.0f K %6.1f  gain %.1f  pente %.2f  %s | %d passes, %4llu ms | %5d K lum %3d con %2d"
               " | chaud %5.2f  y %6.2f  etendue %3d  ecretes %.4f\n",
               nom, k_scene, y_scene, gain, pente_lum, fmt == PF_NV12 ? "NV12 " : fmt == PF_RGB32 ? "RGB32" :
               fmt == PF_YUY2 ? "YUY2 " : "UYVY ", op.passes, (unsigned long long)t_fin,
               op.proposition.kelvin, op.proposition.luminosite, op.proposition.contraste,
               st.chaud, st.y_centre, st.p98 - st.p2, st.ecretes);
}

/* scenes : carte grise texturee sous 3200 K, 5000 K et 6500 K ; sous-exposee, normale, surexposee ; gain 0,5, 1 et 2 */
static void test_matrice(void)
{
    static const double kelvins[3] = { 3200, 5000, 6500 };
    static const double expos[3] = { 62, 118.5, 178 };
    static const char *noms[3] = { "sous-exposee", "normale", "surexposee" };
    static const double gains[3] = { 0.5, 1, 2 };
    pixfmt fmts[2] = { PF_NV12, PF_RGB32 };
    int i, j, k, m;
    for (m = 0; m < 2; m++)
        for (i = 0; i < 3; i++)
            for (j = 0; j < 3; j++)
                for (k = 0; k < 3; k++)
                    essai(noms[j], kelvins[i], expos[j], gains[k], SIM_AMPLITUDE, 0.5, fmts[m], NIV_STRICT, NULL);
    /* YUY2 et UYVY sur quelques cas */
    essai("normale", 6500, 118.5, 2, SIM_AMPLITUDE, 0.5, PF_YUY2, NIV_STRICT, NULL);
    essai("sous-exposee", 5000, 62, 0.5, SIM_AMPLITUDE, 0.5, PF_UYVY, NIV_STRICT, NULL);
    /* scene tres contrastee : le contraste baisse */
    for (k = 0; k < 3; k++) {
        resultat r;
        essai("tres contrastee", 5000, 118.5, gains[k], 300, 0.5, PF_NV12, NIV_STRICT, &r);
        CHECK(r.prop.contraste < RG_DEF_CON);
    }
    /* pente de la luminosite de la camera differente de la nominale (0,5) : 0,25 et 1. La secante la
       retrouve, image ecretee comprise : exposition corrigee (ou luminosite en butee a 0,25). Limite connue :
       sous- ou surexposee, le contraste ne monte pas dans les 3 passes (passe 2 encore ecretee). */
    { resultat r;
      essai("pente 0,25 sous-exposee", 5000, 62, 1, SIM_AMPLITUDE, 0.25, PF_NV12, NIV_TACHE, &r);
      CHECK(r.prop.luminosite == RG_LUM_MAX);
      essai("pente 0,25 normale", 5000, 118.5, 1, SIM_AMPLITUDE, 0.25, PF_NV12, NIV_STRICT, NULL);
      essai("pente 0,25 surexposee", 5000, 178, 1, SIM_AMPLITUDE, 0.25, PF_NV12, NIV_SANS_CONTRASTE, &r);
      CHECK(r.prop.luminosite == 0);
      essai("pente 1 sous-exposee", 5000, 62, 1, SIM_AMPLITUDE, 1.0, PF_NV12, NIV_SANS_CONTRASTE, &r);
      CHECK(fabs(r.st.y_centre - 115) <= 8 && r.st.ecretes < 0.01);
      essai("pente 1 normale", 5000, 118.5, 1, SIM_AMPLITUDE, 1.0, PF_NV12, NIV_STRICT, NULL);
      essai("pente 1 surexposee", 5000, 178, 1, SIM_AMPLITUDE, 1.0, PF_NV12, NIV_SANS_CONTRASTE, &r);
      CHECK(fabs(r.st.y_centre - 115) <= 8 && r.st.ecretes < 0.01);
      essai("pente 1 sous-exposee 6500 g2", 6500, 62, 2, SIM_AMPLITUDE, 1.0, PF_RGB32, NIV_STRICT, NULL); }
}

/* Scene deja juste : une seule mesure, message exact. */
static void test_deja_juste(void)
{
    cam_ops cam;
    prop_op op;
    uint64_t t_fin = 0;
    image_vals v;
    sim_init(&sim, &cam, 5600, 114.1, 1);
    sim.amplitude = 209.3;
    sim_force(&sim, CTL_KELVIN, 5600); sim_force(&sim, CTL_LUMINOSITE, 132); sim_force(&sim, CTL_CONTRASTE, 6);
    prop_begin(&op, &cam, 0);
    CHECK(derouler(&op, &cam, PF_NV12, &t_fin) == OP_FINI);
    CHECK(op.passes == 1 && t_fin >= 400 && t_fin < 500 && sim.nset == 1);
    CHECK_STR(op.message, "Proposition : 5600 K, luminosité 132, contraste 6");
    v = vals(0, 5600, 132, 6);
    CHECK(memes_vals(&op.proposition, &v));
    v = vals(1, 5600, 132, 6);
    CHECK(memes_vals(&op.avant, &v));
}

static void test_echecs(void)
{
    cam_ops cam;
    prop_op op;
    frame f, image_mjpg;
    uint64_t t_fin = 0;
    image_vals v, avant_auto_1 = vals(1, 3200, 128, 3);

    /* image MJPG (format non pris en charge) : echec immediat, avant remis */
    sim_init(&sim, &cam, 5000, 118.5, 1);
    prop_begin(&op, &cam, 0);
    sim.t = 40;
    sim_render(&sim, PF_AUTRE, 0, &image_mjpg);
    CHECK(prop_frame(&op, &image_mjpg, 40, &cam) == OP_ECHEC);
    CHECK_STR(op.message, "Format d'image non pris en charge");
    v = sim_vals(&sim);
    CHECK(memes_vals(&v, &avant_auto_1));
    sim_render(&sim, PF_NV12, 0, &f);
    CHECK(prop_frame(&op, &f, 500, &cam) == OP_ECHEC);
    CHECK(prop_frame(&op, NULL, 600, &cam) == OP_ECHEC);

    /* image absente */
    sim_init(&sim, &cam, 5000, 118.5, 1);
    prop_begin(&op, &cam, 0);
    CHECK(prop_frame(&op, NULL, 40, &cam) == OP_ECHEC);
    v = sim_vals(&sim);
    CHECK(memes_vals(&v, &avant_auto_1));

    /* plus de 5 s */
    sim_init(&sim, &cam, 5000, 118.5, 1);
    sim_force(&sim, CTL_LUMINOSITE, 90);
    prop_begin(&op, &cam, 1000);
    sim.t = 6001;
    sim_render(&sim, PF_NV12, 0, &f);
    CHECK(prop_frame(&op, &f, 6001, &cam) == OP_ECHEC);
    CHECK_STR(op.message, "La caméra ne répond pas");
    v = sim_vals(&sim);
    avant_auto_1.luminosite = 90;
    CHECK(memes_vals(&v, &avant_auto_1));
    avant_auto_1.luminosite = 128;
    /* juste a 5 s : pas encore */
    sim_init(&sim, &cam, 5000, 118.5, 1);
    prop_begin(&op, &cam, 1000);
    sim.t = 6000;
    sim_render(&sim, PF_NV12, 0, &f);
    CHECK(prop_frame(&op, &f, 6000, &cam) == OP_EN_COURS && op.passes == 1);

    /* reglage du kelvin refuse : echec a la premiere correction, avant remis */
    sim_init(&sim, &cam, 6500, 118.5, 1);
    sim.fail_set = 1u << CTL_KELVIN;
    prop_begin(&op, &cam, 0);
    CHECK(derouler(&op, &cam, PF_NV12, &t_fin) == OP_ECHEC && t_fin >= 400 && t_fin < 500);
    CHECK_STR(op.message, "Réglage de la caméra impossible");
    v = sim_vals(&sim);
    CHECK(memes_vals(&v, &avant_auto_1));

    /* coupure de l'auto refusee : echec a la premiere image */
    sim_init(&sim, &cam, 6500, 118.5, 1);
    sim.fail_set = 1u << CTL_BB_AUTO;
    prop_begin(&op, &cam, 0);
    sim_render(&sim, PF_NV12, 0, &f);
    CHECK(prop_frame(&op, &f, 0, &cam) == OP_ECHEC);
    CHECK_STR(op.message, "Réglage de la caméra impossible");
    v = sim_vals(&sim);
    CHECK(memes_vals(&v, &avant_auto_1));

    /* kelvin illisible : depart de RG_DEF_KELVIN, regle explicitement apres la coupure de l'auto */
    sim_init(&sim, &cam, 5000, 118.5, 1);
    sim_force(&sim, CTL_KELVIN, 4500);
    sim.fail_get = 1u << CTL_KELVIN;
    prop_begin(&op, &cam, 0);
    CHECK(sim.v[CTL_BB_AUTO] == 0 && sim.v[CTL_KELVIN] == RG_DEF_KELVIN && op.avant.kelvin == RG_DEF_KELVIN);
    CHECK(sim.nset == 2 && sim.log_ctl[0] == CTL_BB_AUTO && sim.log_ctl[1] == CTL_KELVIN);
    CHECK(derouler(&op, &cam, PF_NV12, &t_fin) == OP_FINI && op.passes <= 3);

    /* auto, luminosite ou contraste illisible : echec immediat, rien n'est regle */
    { cam_ctl illisibles[3] = { CTL_BB_AUTO, CTL_LUMINOSITE, CTL_CONTRASTE };
      int i;
      for (i = 0; i < 3; i++) {
          sim_init(&sim, &cam, 5000, 118.5, 1);
          sim.fail_get = 1u << illisibles[i];
          prop_begin(&op, &cam, 0);
          CHECK(op.etat == OP_ECHEC && sim.nset == 0);
          CHECK_STR(op.message, "Réglage de la caméra impossible");
          sim_render(&sim, PF_NV12, 0, &f);
          CHECK(prop_frame(&op, &f, 500, &cam) == OP_ECHEC && sim.nset == 0);
          v = sim_vals(&sim);
          CHECK(memes_vals(&v, &avant_auto_1));
      } }
    /* sans fonction get : idem */
    { cam_ops sans_get;
      sim_init(&sim, &sans_get, 5000, 118.5, 1);
      sans_get.get = NULL;
      prop_begin(&op, &sans_get, 0);
      CHECK(op.etat == OP_ECHEC && sim.nset == 0); }
}

static void test_abort(void)
{
    cam_ops cam;
    prop_op op;
    uint64_t t;
    frame f;
    int nset;
    sim_init(&sim, &cam, 6500, 118.5, 1);
    prop_begin(&op, &cam, 0);
    for (t = 0; t <= 500; t += 33) {               /* une premiere correction appliquee */
        sim.t = t; sim_render(&sim, PF_NV12, 0, &f);
        CHECK(prop_frame(&op, &f, t, &cam) == OP_EN_COURS);
    }
    nset = sim.nset;
    CHECK(nset > 1);
    prop_abort(&op);
    CHECK(op.etat == OP_ECHEC && sim.nset == nset);   /* sans toucher la camera */
    CHECK_STR(op.message, "Interrompu");
    CHECK(prop_frame(&op, &f, 900, &cam) == OP_ECHEC && sim.nset == nset);
    prop_abort(&op);
    CHECK(op.etat == OP_ECHEC && sim.nset == nset);
    CHECK_STR(op.message, "Interrompu");
    prop_abort(NULL);
    /* deja terminee : sans effet */
    sim_init(&sim, &cam, 5600, 114.1, 1);
    sim.amplitude = 209.3;
    sim_force(&sim, CTL_KELVIN, 5600); sim_force(&sim, CTL_LUMINOSITE, 132); sim_force(&sim, CTL_CONTRASTE, 6);
    prop_begin(&op, &cam, 0);
    CHECK(derouler(&op, &cam, PF_NV12, &t) == OP_FINI);
    prop_abort(&op);
    CHECK(op.etat == OP_FINI);
    CHECK_STR(op.message, "Proposition : 5600 K, luminosité 132, contraste 6");
}

/* Image NV12 200 x 100 (5000 echantillons), Y 115 ; k blocs neutres, les autres a forte dominante. */
static void image_neutres(uint8_t *buf, int k, frame *f)
{
    int i;
    memset(buf, 115, 200 * 100);
    for (i = 0; i < 100 * 50; i++) {
        buf[200 * 100 + 2 * i] = (uint8_t)(i < k ? 128 : 100);
        buf[200 * 100 + 2 * i + 1] = (uint8_t)(i < k ? 128 : 180);
    }
    *f = frame_de(PF_NV12, buf, 200, 100, 200);
}

static void test_sans_neutre(void)
{
    static uint8_t buf[200 * 100 + 200 * 50];
    cam_ops cam;
    prop_op op;
    frame f;
    uint64_t t_fin = 0;
    img_stats st;
    image_vals v, avant_auto_1 = vals(1, 3200, 128, 3);
    int i;

    /* auto actif, kelvin manuel perime 3200, scene 6500 K, gain couleur 3 : Cr - Cb = -57, aucun pixel neutre */
    sim_init(&sim, &cam, 6500, 118.5, 3);
    prop_begin(&op, &cam, 0);
    CHECK(sim.v[CTL_BB_AUTO] == 0);
    CHECK(derouler(&op, &cam, PF_NV12, &t_fin) == OP_FINI && op.passes <= 3 && t_fin <= 1500);
    CHECK(sim.v[CTL_BB_AUTO] == 1 && sim.v[CTL_KELVIN] == 3200);
    CHECK(op.proposition.auto_bb == 1 && op.proposition.kelvin == 3200);
    v = sim_vals(&sim);
    CHECK(memes_vals(&v, &op.proposition));
    CHECK(strstr(op.message, " ; balance des blancs inchangée (aucune zone neutre)") != NULL);
    { char attendu[160];
      snprintf(attendu, sizeof attendu, "Proposition : 3200 K, luminosit\xc3\xa9 %d, contraste %d ; balance des blancs"
               " inchang\xc3\xa9" "e (aucune zone neutre)", op.proposition.luminosite, op.proposition.contraste);
      CHECK_STR(op.message, attendu); }
    for (i = 0; i < sim.nset && i < SIM_LOG_MAX; i++) CHECK(sim.log_ctl[i] != CTL_KELVIN);
    CHECK(journal_correct(1, &avant_auto_1));
    sim.t = t_fin + 1000;
    sim_render(&sim, PF_NV12, 0, &f);
    CHECK(prop_stats(&f, &st) == 0 && fabs(st.chaud) <= 2 && fabs(st.y_centre - 115) <= 8);
    CHECK(abs(st.p98 - st.p2 - 217) <= 15 && st.ecretes < 0.01);
    prop_restore(&op.avant, &cam);
    v = sim_vals(&sim);
    CHECK(memes_vals(&v, &avant_auto_1));

    /* meme scene, gain 2 : Cr - Cb = -38, pixels neutres -> comportement inchange */
    sim_init(&sim, &cam, 6500, 118.5, 2);
    prop_begin(&op, &cam, 0);
    CHECK(derouler(&op, &cam, PF_NV12, &t_fin) == OP_FINI);
    CHECK(op.proposition.auto_bb == 0 && op.proposition.kelvin == 6500 && sim.v[CTL_BB_AUTO] == 0);
    CHECK(strstr(op.message, "balance") == NULL);

    /* seuil : 49 neutres sur 5000 (< 1 %) -> balance remise ; 50 -> jugee */
    sim_init(&sim, &cam, 6500, 118.5, 1);
    prop_begin(&op, &cam, 0);
    image_neutres(buf, 49, &f);
    sim.t = 429;
    CHECK(prop_frame(&op, &f, 429, &cam) == OP_EN_COURS && op.passes == 1);
    CHECK(sim.v[CTL_BB_AUTO] == 1 && op.cur.auto_bb == 1);
    sim_init(&sim, &cam, 6500, 118.5, 1);
    prop_begin(&op, &cam, 0);
    image_neutres(buf, 50, &f);
    sim.t = 429;
    CHECK(prop_frame(&op, &f, 429, &cam) == OP_EN_COURS && op.passes == 1);
    CHECK(sim.v[CTL_BB_AUTO] == 0 && op.cur.auto_bb == 0);
    /* plus tard, sans neutre : la balance n'est plus remise (regle de la premiere mesure seulement) */
    image_neutres(buf, 0, &f);
    sim.t = 900;
    prop_frame(&op, &f, 900, &cam);
    CHECK(sim.v[CTL_BB_AUTO] == 0);

    /* remise refusee par la camera : echec, avant remis */
    sim_init(&sim, &cam, 6500, 118.5, 3);
    prop_begin(&op, &cam, 0);
    sim.fail_set = 1u << CTL_BB_AUTO;
    CHECK(derouler(&op, &cam, PF_NV12, &t_fin) == OP_ECHEC);
    CHECK_STR(op.message, "Réglage de la caméra impossible");
}

static void test_restore(void)
{
    cam_ops cam;
    image_vals v = vals(1, 4000, 100, 5), w;
    sim_init(&sim, &cam, 5000, 118.5, 1);
    sim_force(&sim, CTL_BB_AUTO, 0);
    prop_restore(&v, &cam);                     /* auto 1 : remis en dernier */
    w = sim_vals(&sim);
    CHECK(memes_vals(&w, &v) && sim.nset == 4);
    CHECK(sim.log_ctl[0] == CTL_KELVIN && sim.log_ctl[1] == CTL_LUMINOSITE && sim.log_ctl[2] == CTL_CONTRASTE);
    CHECK(sim.log_ctl[3] == CTL_BB_AUTO && sim.log_val[3] == 1);
    v = vals(0, 12500, 0, 10);
    prop_restore(&v, &cam);                     /* auto 0 : coupe en premier */
    w = sim_vals(&sim);
    CHECK(memes_vals(&w, &v) && sim.nset == 8);
    CHECK(sim.log_ctl[4] == CTL_BB_AUTO && sim.log_val[4] == 0 && sim.log_ctl[5] == CTL_KELVIN);
    CHECK(sim.log_ctl[6] == CTL_LUMINOSITE && sim.log_ctl[7] == CTL_CONTRASTE);
    /* un reglage refuse n'empeche pas les suivants */
    sim.fail_set = 1u << CTL_KELVIN;
    v = vals(1, 3000, 50, 2);
    prop_restore(&v, &cam);
    CHECK(sim.v[CTL_KELVIN] == 12500 && sim.v[CTL_LUMINOSITE] == 50 && sim.v[CTL_CONTRASTE] == 2 && sim.v[CTL_BB_AUTO] == 1);
}

int main(int argc, char **argv)
{
    verbeux = argc > 1 && strcmp(argv[1], "-v") == 0;
    test_stats();
    test_stats_formats();
    test_step();
    test_matrice();
    test_deja_juste();
    test_echecs();
    test_abort();
    test_sans_neutre();
    test_restore();
    FIN("test_propose");
}
