/* test_pipeline.c - chaine d'images : premiere image, image gardee, masquage et zoom, lissage, operations. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "check.h"
#include "pipeline.h"
#include "zoom.h"
#include "fakecam.h"
#include "simcam.h"

/* ---------- camera factice avec compteurs ---------- */

typedef struct {
    fakecam fk;
    int gets, sets, zoom_gets;
    unsigned fail_once;             /* bit c : le prochain get de c echoue une fois */
} cc;

static int cc_get(void *ctx, cam_ctl c, int *v)
{
    cc *x = (cc *)ctx;
    x->gets++;
    if (c == CTL_ZOOM) x->zoom_gets++;
    if ((int)c >= 0 && c < CTL_NB && (x->fail_once >> c) & 1u) { x->fail_once &= ~(1u << c); return -1; }
    return fake_get(&x->fk, c, v);
}

static int cc_set(void *ctx, cam_ctl c, int v)
{
    cc *x = (cc *)ctx;
    x->sets++;
    return fake_set(&x->fk, c, v);
}

/* Camera du PC : auto, 3200 K, 128, 3, zoom 2 par defaut apres rebranchement. */
static void cc_init(cc *x, cam_ops *ops)
{
    memset(x, 0, sizeof *x);
    fake_init(&x->fk, ops);
    ops->ctx = x; ops->get = cc_get; ops->set = cc_set;
    x->fk.v[CTL_BB_AUTO] = 1; x->fk.v[CTL_KELVIN] = 3200; x->fk.v[CTL_LUMINOSITE] = 128;
    x->fk.v[CTL_CONTRASTE] = 3; x->fk.v[CTL_ZOOM] = 2; x->fk.v[CTL_EXPO_AUTO] = 0;
}

static image_vals vals(int a, int k, int l, int c)
{
    image_vals v;
    v.auto_bb = a; v.kelvin = k; v.luminosite = l; v.contraste = c; v.teinte = 0;
    return v;
}

static int memes(const image_vals *a, const image_vals *b) { return memcmp(a, b, sizeof *a) == 0; }

static pipeline *nouveau(void)
{
    reglages r;
    pipeline *p = pl_new();
    rg_defauts(&r);
    if (p) pl_reglages(p, &r, NULL);
    return p;
}

static frame frame_nv12(uint8_t *buf, int w, int h)
{
    frame f;
    f.fmt = PF_NV12; f.scan0 = buf; f.pitch = w; f.w = w; f.h = h; f.luma_rows = h;
    return f;
}

#define PW 64
#define PH 36
static uint8_t petit[PW * PH * 3 / 2];

static frame petite(uint8_t y)
{
    memset(petit, y, PW * PH);
    memset(petit + PW * PH, 128, PW * PH / 2);
    return frame_nv12(petit, PW, PH);
}

/* ---------- image gardee et premiere image ---------- */

static void test_image_gardee(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); reglages r; frame f; etat e;
    int i;
    cc_init(&c, &cam);
    c.fk.v[CTL_ZOOM] = 11;
    rg_defauts(&r);
    r.image_gardee = 1; r.image = vals(0, 5600, 90, 5);
    pl_reglages(p, &r, NULL);
    pl_debut(p, &cam, 0);
    CHECK(c.sets == 0 && c.gets == 0);                      /* debut ne touche pas la camera */
    f = petite(100);
    pl_image(p, &f, &cam, 33);
    CHECK(c.fk.v[CTL_KELVIN] == 5600 && c.fk.v[CTL_BB_AUTO] == 0 && c.fk.nset == 4);
    CHECK(c.fk.v[CTL_LUMINOSITE] == 90 && c.fk.v[CTL_CONTRASTE] == 5);
    CHECK(c.fk.log_ctl[0] == CTL_BB_AUTO && c.fk.log_val[0] == 0);          /* auto coupe en premier */
    CHECK(pl_zoom_lu(p) == 1);
    pl_etat(p, &e);
    CHECK(e.camera_ok && memes(&e.camera, &r.image) && e.zoom == 11 && e.images == 1 && e.flux == 1);
    for (i = 0; i < 5; i++) pl_image(p, &f, &cam, 66 + 33 * i);
    CHECK(c.fk.nset == 4);                                   /* une seule fois */
    pl_free(p);

    /* auto a 1 : remis en dernier */
    cc_init(&c, &cam); c.fk.v[CTL_BB_AUTO] = 0; c.fk.v[CTL_KELVIN] = 4000;
    p = nouveau();
    r.image = vals(1, 5000, 128, 3);
    pl_reglages(p, &r, NULL);
    pl_debut(p, &cam, 0);
    f = petite(100);
    pl_image(p, &f, &cam, 33);
    CHECK(c.fk.nset == 2 && c.fk.log_ctl[0] == CTL_KELVIN && c.fk.log_ctl[1] == CTL_BB_AUTO);
    CHECK(c.fk.v[CTL_BB_AUTO] == 1 && c.fk.v[CTL_KELVIN] == 5000);
    pl_free(p);

    /* valeurs deja identiques : rien n'est regle */
    cc_init(&c, &cam);
    p = nouveau();
    r.image = vals(1, 3200, 128, 3);
    pl_reglages(p, &r, NULL);
    pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 33);
    CHECK(c.fk.nset == 0);
    pl_etat(p, &e);
    CHECK(e.camera_ok && memes(&e.camera, &r.image));
    pl_free(p);
}

static int debut_sans_image_gardee_ne_regle_rien(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); frame f = petite(100); etat e;
    int ok;
    cc_init(&c, &cam);
    pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 33);
    pl_image(p, &f, &cam, 66);
    pl_etat(p, &e);
    ok = c.fk.nset == 0 && e.camera_ok && memes(&e.camera, &(image_vals){ 1, 3200, 128, 3, 0 });
    pl_free(p);
    return ok;
}

static void test_lectures_camera(void)
{
    cc c; cam_ops cam; pipeline *p; reglages r; frame f = petite(100); etat e;

    /* premiere lecture du kelvin en echec une fois : reessayee, rien a regler */
    cc_init(&c, &cam); c.fail_once = 1u << CTL_KELVIN;
    rg_defauts(&r); r.image_gardee = 1; r.image = vals(1, 3200, 128, 3);
    p = nouveau(); pl_reglages(p, &r, NULL); pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 33);
    pl_etat(p, &e);
    CHECK(c.fk.nset == 0 && e.camera_ok);
    pl_free(p);

    /* kelvin illisible : seul le kelvin est inconnu, mais l'auto est reaffirme en dernier (auto 1) */
    cc_init(&c, &cam); c.fk.fail_get = 1u << CTL_KELVIN;
    r.image = vals(1, 3200, 128, 3);
    p = nouveau(); pl_reglages(p, &r, NULL); pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 33);
    pl_etat(p, &e);
    CHECK(c.fk.nset == 2 && c.fk.log_ctl[0] == CTL_KELVIN && c.fk.log_ctl[1] == CTL_BB_AUTO && e.camera_ok);
    pl_free(p);

    /* tout illisible : les quatre reglees */
    cc_init(&c, &cam); c.fk.fail_get = (1u << CTL_BB_AUTO) | (1u << CTL_KELVIN) | (1u << CTL_LUMINOSITE) | (1u << CTL_CONTRASTE);
    p = nouveau(); pl_reglages(p, &r, NULL); pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 33);
    pl_etat(p, &e);
    CHECK(c.fk.nset == 4 && e.camera_ok);
    pl_free(p);

    /* illisible et reglage refuse : camera inconnue */
    cc_init(&c, &cam); c.fk.fail_get = 1u << CTL_KELVIN; c.fk.fail_set = 1u << CTL_KELVIN;
    p = nouveau(); pl_reglages(p, &r, NULL); pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 33);
    pl_etat(p, &e);
    CHECK(!e.camera_ok);
    pl_free(p);

    /* sans image gardee et lecture en echec : camera_ok = 0, rien n'est regle */
    cc_init(&c, &cam); c.fk.fail_get = 1u << CTL_CONTRASTE;
    p = nouveau(); pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 33);
    pl_etat(p, &e);
    CHECK(!e.camera_ok && c.fk.nset == 0);
    pl_free(p);

    CHECK(debut_sans_image_gardee_ne_regle_rien());

    /* auto 1 -> 1 avec un kelvin different : kelvin puis auto reaffirme en dernier */
    cc_init(&c, &cam);
    r.image = vals(1, 5600, 128, 3);
    p = nouveau(); pl_reglages(p, &r, NULL); pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 33);
    CHECK(c.fk.nset == 2 && c.fk.log_ctl[0] == CTL_KELVIN && c.fk.log_val[0] == 5600);
    CHECK(c.fk.log_ctl[1] == CTL_BB_AUTO && c.fk.log_val[1] == 1);
    pl_etat(p, &e);
    CHECK(e.camera_ok && e.camera.auto_bb == 1 && e.camera.kelvin == 5600);
    pl_free(p);
}

static void test_reglages_en_flux(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); reglages r; frame f = petite(100); etat e;
    cc_init(&c, &cam);
    rg_defauts(&r);
    pl_debut(p, &cam, 0);
    /* avant la premiere image : rien */
    r.image_gardee = 1; r.image = vals(0, 4500, 128, 3);
    pl_reglages(p, &r, &cam);
    CHECK(c.fk.nset == 0);
    pl_image(p, &f, &cam, 33);                              /* la premiere image applique */
    CHECK(c.fk.nset == 2 && c.fk.v[CTL_KELVIN] == 4500 && c.fk.v[CTL_BB_AUTO] == 0);
    /* change pendant le flux */
    r.image = vals(0, 6000, 128, 4);
    pl_reglages(p, &r, &cam);
    CHECK(c.fk.nset == 4 && c.fk.v[CTL_KELVIN] == 6000 && c.fk.v[CTL_CONTRASTE] == 4);
    pl_etat(p, &e);
    CHECK(memes(&e.camera, &r.image));
    /* identique : rien */
    pl_reglages(p, &r, &cam);
    CHECK(c.fk.nset == 4);
    /* lissage ou masquage seuls : rien */
    r.lissage = 10; r.masquage = 0;
    pl_reglages(p, &r, &cam);
    CHECK(c.fk.nset == 4);
    /* hors flux (cam NULL) : seulement memorise */
    r.image = vals(1, 6000, 128, 4);
    pl_reglages(p, &r, NULL);
    CHECK(c.fk.nset == 4);
    /* passage a l'auto : remis en dernier */
    r.image = vals(1, 6500, 128, 4);
    pl_reglages(p, &r, &cam);
    CHECK(c.fk.nset == 6 && c.fk.log_ctl[4] == CTL_KELVIN && c.fk.log_ctl[5] == CTL_BB_AUTO);
    /* image non gardee : ne regle rien */
    r.image_gardee = 0; r.image = vals(0, 3000, 1, 1);
    pl_reglages(p, &r, &cam);
    CHECK(c.fk.nset == 6);
    pl_free(p);
}

/* ---------- zoom ---------- */

static void test_zoom_lecture(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); frame f = petite(100); etat e;
    int i;
    cc_init(&c, &cam);
    c.fk.fail_get = 1u << CTL_ZOOM;
    pl_debut(p, &cam, 0);
    CHECK(!pl_zoom_lu(p));
    for (i = 0; i < 6; i++) pl_image(p, &f, &cam, 33 * (uint64_t)(i + 1));
    CHECK(c.zoom_gets == 3);                                /* trois essais au plus */
    CHECK(!pl_zoom_lu(p));
    pl_etat(p, &e);
    CHECK(e.zoom == 1);                                     /* dernier zoom connu : 1 au depart */

    /* succes au 3e essai */
    cc_init(&c, &cam); c.fk.fail_get = 1u << CTL_ZOOM; c.fk.v[CTL_ZOOM] = 7;
    pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 33);
    pl_image(p, &f, &cam, 66);
    CHECK(!pl_zoom_lu(p) && c.zoom_gets == 2);
    c.fk.fail_get = 0;
    pl_image(p, &f, &cam, 99);
    CHECK(pl_zoom_lu(p) && c.zoom_gets == 3);
    pl_image(p, &f, &cam, 132);
    CHECK(c.zoom_gets == 3);                                /* plus de lecture ensuite */
    pl_etat(p, &e);
    CHECK(e.zoom == 7);

    /* nouveau flux : zoom illisible, on garde le dernier connu */
    c.fk.fail_get = 1u << CTL_ZOOM;
    pl_debut(p, &cam, 0);
    CHECK(!pl_zoom_lu(p));
    for (i = 0; i < 4; i++) pl_image(p, &f, &cam, 33 * (uint64_t)(i + 1));
    CHECK(!pl_zoom_lu(p));
    pl_etat(p, &e);
    CHECK(e.zoom == 7);
    pl_free(p);
}

static int zoom_illisible_garde_le_dernier(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); frame f = petite(100); etat e;
    int ok;
    cc_init(&c, &cam); c.fk.fail_get = 1u << CTL_ZOOM;
    pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 33);
    pl_etat(p, &e);
    ok = !pl_zoom_lu(p) && e.zoom == 1;
    pl_free(p);
    return ok;
}

/* ---------- masquage ---------- */

static uint8_t grand[1920 * 1080 * 3 / 2];

static frame grande(uint8_t y)
{
    memset(grand, y, 1920 * 1080);
    memset(grand + 1920 * 1080, 128, 1920 * 1080 / 2);
    return frame_nv12(grand, 1920, 1080);
}

static int defaut_masque_apres_zoom(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); reglages r; frame f;
    defect d = { 1000, 600, 2 }, t[PX_MAX];
    int n, ok = 1, nc;
    cc_init(&c, &cam); c.fk.v[CTL_ZOOM] = 11;               /* echelle 2,0 */
    rg_defauts(&r); r.lissage = 0;
    pl_reglages(p, &r, NULL);
    pl_defauts(p, &d, 1);
    pl_debut(p, &cam, 0);
    n = zoom_apply(&d, 1, zoom_scale(11), t);
    ok = ok && n == 1 && (t[0].x != d.x || t[0].y != d.y);
    f = grande(100);
    grand[(size_t)t[0].y * 1920 + t[0].x] = 255;            /* pixel chaud au zoom en vigueur */
    grand[(size_t)d.y * 1920 + d.x] = 255;                  /* a la position sans zoom : pas un defaut */
    pl_image(p, &f, &cam, 33);
    ok = ok && grand[(size_t)t[0].y * 1920 + t[0].x] == 100;
    ok = ok && grand[(size_t)d.y * 1920 + d.x] == 255;
    /* la liste transformee n'est recalculee qu'au changement de zoom ou de liste */
    nc = pl_nb_zoom_calculs(p);
    pl_image(p, &f, &cam, 66);
    pl_image(p, &f, &cam, 99);
    ok = ok && pl_nb_zoom_calculs(p) == nc && nc == 1;
    pl_defauts(p, &d, 1);
    pl_image(p, &f, &cam, 132);
    ok = ok && pl_nb_zoom_calculs(p) == 2;
    pl_image(p, &f, &cam, 165);
    ok = ok && pl_nb_zoom_calculs(p) == 2;
    /* nouveau flux, meme zoom : pas de recalcul ; zoom different : recalcul */
    pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 33);
    ok = ok && pl_nb_zoom_calculs(p) == 2;
    c.fk.v[CTL_ZOOM] = 5;
    pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 33);
    ok = ok && pl_nb_zoom_calculs(p) == 3;
    /* masquage coupe : image intacte */
    r.masquage = 0;
    pl_reglages(p, &r, NULL);
    c.fk.v[CTL_ZOOM] = 11;
    pl_debut(p, &cam, 0);
    f = grande(100);
    grand[(size_t)t[0].y * 1920 + t[0].x] = 255;
    pl_image(p, &f, &cam, 33);
    ok = ok && grand[(size_t)t[0].y * 1920 + t[0].x] == 255;
    pl_free(p);
    return ok;
}

static int image_autre_intacte(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); reglages r; frame f;
    static uint8_t buf[5000], ref[5000];
    defect d[3] = { { 10, 10, 3 }, { 1000, 500, 3 }, { 1900, 1070, 3 } };
    size_t i;
    int k, ok = 1;
    for (i = 0; i < sizeof buf; i++) buf[i] = (uint8_t)(i * 7u + 3u);
    memcpy(ref, buf, sizeof buf);
    cc_init(&c, &cam);
    rg_defauts(&r); r.lissage = 100; r.masquage = 1;
    pl_reglages(p, &r, NULL);
    pl_defauts(p, d, 3);
    pl_debut(p, &cam, 0);
    f.fmt = PF_AUTRE; f.scan0 = buf; f.pitch = 0; f.w = 1920; f.h = 1080; f.luma_rows = 1080;
    for (k = 0; k < 4; k++) {
        pl_image(p, &f, &cam, 33 * (uint64_t)(k + 1));
        ok = ok && memcmp(buf, ref, sizeof buf) == 0;
    }
    { etat e; pl_etat(p, &e); ok = ok && strcmp(e.format, "AUTRE 1920x1080") == 0 && e.images == 4; }
    pl_free(p);
    return ok;
}

static int lissage_change_prend_effet_a_l_image_suivante(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); reglages r; frame f;
    int ok = 1;
    cc_init(&c, &cam);
    rg_defauts(&r); r.lissage = 0;
    pl_reglages(p, &r, NULL);
    pl_debut(p, &cam, 0);
    f = petite(100); pl_image(p, &f, &cam, 33);
    f = petite(110); pl_image(p, &f, &cam, 66);
    ok = ok && petit[0] == 110 && petit[PW * PH - 1] == 110;      /* lissage 0 : intact */
    r.lissage = 100;
    pl_reglages(p, &r, NULL);
    f = petite(110); pl_image(p, &f, &cam, 99);                    /* initialise l'historique */
    ok = ok && petit[0] == 110;
    f = petite(114); pl_image(p, &f, &cam, 132);
    ok = ok && petit[0] != 114 && petit[0] >= 110;                 /* lisse vers l'historique */
    r.lissage = 0;
    pl_reglages(p, &r, NULL);
    f = petite(114); pl_image(p, &f, &cam, 165);
    ok = ok && petit[0] == 114;
    pl_free(p);
    return ok;
}

/* Teinte : appliquee apres le lissage, a l'image suivante, sans jamais regler la camera. */
static int teinte_prend_effet_sans_toucher_la_camera(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); reglages r; frame f; etat e;
    int ok = 1, nset;
    cc_init(&c, &cam);
    rg_defauts(&r); r.lissage = 0;
    r.image_gardee = 1; r.image = vals(0, 4500, 128, 3);
    pl_reglages(p, &r, NULL);
    pl_debut(p, &cam, 0);
    f = petite(100); pl_image(p, &f, &cam, 33);
    ok = ok && petit[0] == 100 && petit[PW * PH] == 128 && petit[PW * PH + 1] == 128;    /* teinte 0 : intact */
    nset = c.fk.nset;
    r.image.teinte = 100;
    pl_reglages(p, &r, &cam);
    ok = ok && c.fk.nset == nset;                                   /* pas une commande de la camera */
    f = petite(100); pl_image(p, &f, &cam, 66);
    ok = ok && petit[0] == 100 && petit[PW * PH] > 128 && petit[PW * PH + 1] > 128;
    ok = ok && petit[PW * PH * 3 / 2 - 1] > 128;
    pl_etat(p, &e);
    ok = ok && e.camera.teinte == 0 && e.camera.kelvin == 4500;
    r.image.teinte = -100;
    pl_reglages(p, &r, &cam);
    f = petite(100); pl_image(p, &f, &cam, 99);
    ok = ok && petit[PW * PH] < 128 && petit[PW * PH + 1] < 128;
    /* apres le lissage : l'historique du lissage ne recoit pas la teinte */
    r.lissage = 100; r.image.teinte = 100;
    pl_reglages(p, &r, &cam);
    f = petite(100); pl_image(p, &f, &cam, 132);
    f = petite(100); pl_image(p, &f, &cam, 165);
    {
        uint8_t u = petit[PW * PH];
        f = petite(100); pl_image(p, &f, &cam, 198);
        ok = ok && u > 128 && petit[PW * PH] == u;                 /* stable : pas d'accumulation */
    }
    r.image.teinte = 0; r.lissage = 0;
    pl_reglages(p, &r, &cam);
    f = petite(100); pl_image(p, &f, &cam, 231);
    ok = ok && petit[PW * PH] == 128;
    ok = ok && c.fk.nset == nset;
    pl_free(p);
    return ok;
}

/* ---------- operations ---------- */
/* tache : carre de 150 (3 x 3 si r = 2, 5 x 5 si r = 3), centre a 220 */

#define W 1920
#define H 1080

static uint8_t *fond(unsigned graine)
{
    uint8_t *q = (uint8_t *)malloc((size_t)W * H * 3 / 2);
    size_t i;
    unsigned s = graine;
    for (i = 0; i < (size_t)W * H; i++) { s = s * 1664525u + 1013904223u; q[i] = (uint8_t)(13 + ((s >> 24) % 7)); }
    memset(q + (size_t)W * H, 128, (size_t)W * H / 2);
    return q;
}

static void tache(uint8_t *q, int cx, int cy, int r)
{
    int d = r == 3 ? 2 : 1, x, y;
    for (y = cy - d; y <= cy + d; y++)
        for (x = cx - d; x <= cx + d; x++)
            if (x >= 0 && y >= 0 && x < W && y < H) q[(size_t)y * W + x] = 150;
    q[(size_t)cy * W + cx] = 220;       /* centre plus chaud : c'est lui que la detection repere */
}

static defect essai[PX_MAX];
static int nessai;

static void charge_essai(void)
{
    FILE *fp = fopen("essai/pixels-zoom100.txt", "rb");
    static char buf[16384];
    size_t n = 0;
    if (fp) { n = fread(buf, 1, sizeof buf - 1, fp); fclose(fp); }
    buf[n] = 0;
    nessai = px_parse(buf, n, essai, PX_MAX);
}

static int memes_points(const defect *a, const defect *b, int n)
{
    int i, k;
    for (i = 0; i < n; i++) {
        int trouve = 0;
        for (k = 0; k < n; k++) if (a[i].x == b[k].x && a[i].y == b[k].y && a[i].r == b[k].r) trouve = 1;
        if (!trouve) return 0;
    }
    return 1;
}

static commande cmd(long long id, cmd_type t) { commande c; c.id = id; c.type = t; return c; }

/* Prepare un flux avec une premiere image deja traitee. */
static void flux_pret(pipeline *p, const cam_ops *cam)
{
    frame f = petite(100);
    pl_debut(p, cam, 0);
    pl_image(p, &f, cam, 1);
}

static int etalonner_sur_images_noires(void)
{
    uint8_t *a = fond(1), *b = fond(2);
    cc c; cam_ops cam; pipeline *p = nouveau(); frame fa, fb, f; reglages r;
    defect out[PX_MAX], tr[PX_MAX], dd = { 0, 0, 1 };
    commande k = cmd(21, CMD_ETALONNER);
    etat e;
    int i, ok = 1, n, ch = 0, nt;
    cc_init(&c, &cam); c.fk.v[CTL_ZOOM] = 8;
    rg_defauts(&r); r.lissage = 0;                          /* les memes tampons servent plusieurs fois */
    pl_reglages(p, &r, NULL);
    for (i = 0; i < nessai; i++) { tache(a, essai[i].x, essai[i].y, essai[i].r); tache(b, essai[i].x, essai[i].y, essai[i].r); }
    pl_defauts(p, &dd, 1);
    flux_pret(p, &cam);
    pl_commande(p, &k, &cam, 0);
    pl_etat(p, &e);
    ok = ok && e.op.id == 21 && e.op.type == CMD_ETALONNER && e.op.etat == OP_EN_COURS;
    ok = ok && c.fk.v[CTL_ZOOM] == 1 && pl_prendre_pixels(p, out, PX_MAX) == -1;
    fa = frame_nv12(a, W, H); fb = frame_nv12(b, W, H);
    ch += pl_image(p, &fa, &cam, 500);
    ch += pl_image(p, &fa, &cam, 1000);
    ch += pl_image(p, &fb, &cam, 2000);
    ok = ok && ch == 0;
    ok = ok && pl_image(p, &fb, &cam, 2600) == 1;
    pl_etat(p, &e);
    ok = ok && e.op.etat == OP_FINI && e.op.pixels == 54 && strcmp(e.op.message, "54 pixels chauds trouv\xc3\xa9s") == 0;
    ok = ok && c.fk.v[CTL_ZOOM] == 8;
    n = pl_prendre_pixels(p, out, PX_MAX);
    ok = ok && n == 54 && memes_points(out, essai, 54);
    ok = ok && pl_prendre_pixels(p, out, PX_MAX) == -1;
    /* la nouvelle liste sert a masquer, au zoom en vigueur (8) */
    nt = zoom_apply(essai, nessai, zoom_scale(8), tr);
    ok = ok && nt > 0;
    f = grande(100);
    grand[(size_t)tr[0].y * 1920 + tr[0].x] = 255;
    ok = ok && pl_image(p, &f, &cam, 3000) == 0;
    ok = ok && grand[(size_t)tr[0].y * 1920 + tr[0].x] == 100;
    pl_free(p);
    free(a); free(b);
    return ok;
}

static int etalonnage_en_echec_ne_change_pas_la_liste(void)
{
    uint8_t *noire = (uint8_t *)malloc((size_t)W * H * 3 / 2);
    cc c; cam_ops cam; pipeline *p = nouveau(); frame f; defect out[PX_MAX], dd = { 500, 500, 1 };
    commande k = cmd(5, CMD_ETALONNER);
    etat e;
    int ok = 1;
    memset(noire, 120, (size_t)W * H); memset(noire + (size_t)W * H, 128, (size_t)W * H / 2);
    cc_init(&c, &cam);
    pl_defauts(p, &dd, 1);
    flux_pret(p, &cam);
    pl_commande(p, &k, &cam, 0);
    f = frame_nv12(noire, W, H);
    ok = ok && pl_image(p, &f, &cam, 1000) == 1;
    pl_etat(p, &e);
    ok = ok && e.op.etat == OP_ECHEC && strcmp(e.op.message, "Objectif non couvert") == 0;
    ok = ok && pl_prendre_pixels(p, out, PX_MAX) == -1;
    pl_free(p);
    free(noire);
    return ok;
}

static void rend_simcam(simcam *s, uint64_t t, frame *f)
{
    s->t = t;
    sim_render(s, PF_NV12, 0, f);
}

/* Fait tourner les images toutes les 33 ms jusqu'au changement d'etat de l'operation. */
static uint64_t jusqu_au_changement(pipeline *p, simcam *s, const cam_ops *cam, uint64_t t)
{
    frame f;
    int i;
    for (i = 0; i < 400; i++) {
        t += 33;
        rend_simcam(s, t, &f);
        if (pl_image(p, &f, cam, t)) break;
    }
    return t;
}

static int proposer_puis_annuler_revient_a_avant(void)
{
    static simcam s;
    cam_ops cam; pipeline *p = nouveau(); frame f;
    commande k1 = cmd(30, CMD_PROPOSER), k2 = cmd(31, CMD_ANNULER), k3 = cmd(32, CMD_PROPOSER), k4 = cmd(33, CMD_ANNULER);
    image_vals avant = vals(1, 3200, 128, 3), v;
    etat e;
    uint64_t t = 0;
    int ok = 1, nset;
    sim_init(&s, &cam, 5600, 100, 1);
    pl_debut(p, &cam, 0);
    rend_simcam(&s, 0, &f);
    pl_image(p, &f, &cam, 0);
    pl_commande(p, &k1, &cam, 0);
    pl_etat(p, &e);
    ok = ok && e.op.type == CMD_PROPOSER && e.op.id == 30 && e.op.etat == OP_EN_COURS && e.op.a_avant && memes(&e.op.avant, &avant);
    nset = s.nset;
    pl_commande(p, &k3, &cam, 1);                           /* ignoree : une operation est en cours */
    pl_etat(p, &e);
    ok = ok && e.op.id == 30 && s.nset == nset;
    t = jusqu_au_changement(p, &s, &cam, t);
    pl_etat(p, &e);
    v = sim_vals(&s);
    ok = ok && e.op.etat == OP_FINI && e.op.a_prop && memes(&e.op.proposition, &v) && e.op.proposition.auto_bb == 0;
    ok = ok && memes(&e.camera, &v) && e.camera_ok && !memes(&v, &avant);
    pl_commande(p, &k2, &cam, t);                           /* annuler : retour a avant, auto compris */
    v = sim_vals(&s);
    ok = ok && memes(&v, &avant);
    pl_etat(p, &e);
    ok = ok && e.op.type == CMD_ANNULER && e.op.id == 31 && e.op.etat == OP_FINI && strcmp(e.op.message, "R\xc3\xa9glages r\xc3\xa9tablis") == 0;
    ok = ok && memes(&e.camera, &avant);
    nset = s.nset;
    pl_commande(p, &k4, &cam, t);                           /* rien a annuler */
    pl_etat(p, &e);
    ok = ok && e.op.id == 31 && s.nset == nset;

    /* annuler pendant la proposition */
    pl_commande(p, &k1, &cam, t);
    ok = ok && sim_vals(&s).auto_bb == 0;
    pl_commande(p, &k4, &cam, t + 10);
    v = sim_vals(&s);
    ok = ok && memes(&v, &avant);
    pl_etat(p, &e);
    ok = ok && e.op.id == 33 && e.op.etat == OP_ECHEC && strcmp(e.op.message, "Interrompu") == 0;
    nset = s.nset;
    rend_simcam(&s, t + 5000, &f);
    ok = ok && pl_image(p, &f, &cam, t + 5000) == 0 && s.nset == nset;
    pl_free(p);
    return ok;
}

static int commande_ignoree_pendant_etalonnage(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau();
    commande k = cmd(1, CMD_ETALONNER), k2 = cmd(2, CMD_PROPOSER), k3 = cmd(3, CMD_ANNULER), k4 = cmd(4, CMD_ETALONNER);
    etat e;
    int ok = 1, nset;
    cc_init(&c, &cam);
    flux_pret(p, &cam);
    pl_commande(p, &k, &cam, 0);
    nset = c.fk.nset;
    pl_commande(p, &k2, &cam, 1);
    pl_commande(p, &k3, &cam, 2);
    pl_commande(p, &k4, &cam, 3);
    pl_etat(p, &e);
    ok = ok && e.op.id == 1 && e.op.type == CMD_ETALONNER && e.op.etat == OP_EN_COURS && c.fk.nset == nset;
    pl_free(p);                                             /* libere la copie de calibration (sanitizer) */
    return ok;
}

static int liberation_pendant_etalonnage(void)
{
    uint8_t *a = fond(1);
    cc c; cam_ops cam; pipeline *p = nouveau(); frame f = frame_nv12(a, W, H);
    commande k = cmd(1, CMD_ETALONNER);
    cc_init(&c, &cam);
    flux_pret(p, &cam);
    pl_commande(p, &k, &cam, 0);
    pl_image(p, &f, &cam, 1000);                            /* A memorisee */
    pl_free(p);                                             /* le sanitizer verifie l'absence de fuite */
    free(a);
    return 1;
}

static int debut_pendant_operation_donne_interrompu(void)
{
    static simcam s;
    cc c; cam_ops cam; pipeline *p = nouveau(); frame f;
    commande k = cmd(40, CMD_ETALONNER), k2 = cmd(41, CMD_PROPOSER);
    etat e;
    int ok = 1;
    uint8_t *a = fond(1);
    cc_init(&c, &cam); c.fk.v[CTL_ZOOM] = 9;
    flux_pret(p, &cam);
    pl_commande(p, &k, &cam, 0);
    f = frame_nv12(a, W, H);
    pl_image(p, &f, &cam, 1000);                            /* A memorisee : une copie est a liberer */
    c.gets = c.sets = 0;
    pl_debut(p, &cam, 5000);
    ok = ok && c.gets == 0 && c.sets == 0 && c.fk.v[CTL_ZOOM] == 1;    /* la camera n'est pas touchee */
    pl_etat(p, &e);
    ok = ok && e.op.id == 40 && e.op.etat == OP_ECHEC && strcmp(e.op.message, "Interrompu") == 0 && e.flux == 1;
    ok = ok && e.images == 0 && pl_prendre_pixels(p, (defect[1]){ { 0, 0, 0 } }, 1) == -1;
    free(a);

    /* proposition interrompue : la camera reste telle quelle (auto coupe) */
    sim_init(&s, &cam, 5600, 100, 1);
    pl_debut(p, &cam, 0);
    rend_simcam(&s, 0, &f);
    pl_image(p, &f, &cam, 0);
    pl_commande(p, &k2, &cam, 0);
    pl_etat(p, &e);
    ok = ok && e.op.etat == OP_EN_COURS;
    s.nset = 0;
    pl_debut(p, &cam, 100);
    pl_etat(p, &e);
    ok = ok && e.op.id == 41 && e.op.etat == OP_ECHEC && strcmp(e.op.message, "Interrompu") == 0 && s.nset == 0;
    pl_free(p);
    return ok;
}

/* Commande recue avant la premiere image : retenue, executee apres la lecture de la camera. */
static void test_commande_avant_premiere_image(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); reglages r; frame f; etat e;
    commande k = cmd(50, CMD_ETALONNER), kp = cmd(51, CMD_PROPOSER);

    /* hors flux : ignoree */
    cc_init(&c, &cam);
    pl_commande(p, &k, &cam, 0);
    pl_etat(p, &e);
    CHECK(e.op.type == CMD_AUCUNE && c.gets == 0 && c.sets == 0);

    /* (a) etalonner, zoom 9 : le zoom lu est celui d'avant l'etalonnage */
    c.fk.v[CTL_ZOOM] = 9;
    pl_debut(p, &cam, 0);
    pl_commande(p, &k, &cam, 0);
    pl_etat(p, &e);
    CHECK(e.op.type == CMD_AUCUNE && c.gets == 0 && c.sets == 0);           /* retenue */
    f = grande(100);
    CHECK(pl_image(p, &f, &cam, 10) == 1);
    pl_etat(p, &e);
    CHECK(pl_zoom_lu(p) && e.zoom == 9);
    CHECK(e.op.id == 50 && e.op.type == CMD_ETALONNER && e.op.etat == OP_EN_COURS && c.fk.v[CTL_ZOOM] == 1);
    CHECK(pl_image(p, &f, &cam, 40) == 0);
    pl_free(p);

    /* (b) proposer avec image gardee auto 1 / 5000 K : avant = image gardee, l'auto reste coupe */
    cc_init(&c, &cam); c.fk.v[CTL_BB_AUTO] = 0; c.fk.v[CTL_KELVIN] = 3200;
    p = nouveau();
    rg_defauts(&r); r.image_gardee = 1; r.image = vals(1, 5000, 128, 3);
    pl_reglages(p, &r, NULL);
    pl_debut(p, &cam, 0);
    pl_commande(p, &kp, &cam, 0);
    CHECK(c.sets == 0);
    f = petite(100);
    CHECK(pl_image(p, &f, &cam, 10) == 1);
    pl_etat(p, &e);
    CHECK(e.op.id == 51 && e.op.etat == OP_EN_COURS && e.op.a_avant && memes(&e.op.avant, &r.image));
    CHECK(c.fk.v[CTL_BB_AUTO] == 0);                        /* pas remis a 1 pendant la proposition */
    pl_free(p);

    /* videe par pl_fin et pl_debut */
    cc_init(&c, &cam);
    p = nouveau();
    pl_debut(p, &cam, 0);
    pl_commande(p, &k, &cam, 0);
    pl_fin(p);
    pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 10);
    pl_etat(p, &e);
    CHECK(e.op.type == CMD_AUCUNE);
    pl_debut(p, &cam, 0);
    pl_commande(p, &k, &cam, 0);
    pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 10);
    pl_etat(p, &e);
    CHECK(e.op.type == CMD_AUCUNE);
    pl_free(p);
}

/* Pendant un etalonnage, le masquage suit le zoom 1 de la camera ; ensuite, le zoom lu. */
static int masquage_pendant_etalonnage(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); reglages r; frame f;
    defect d = { 1000, 600, 2 }, t[PX_MAX];
    commande k = cmd(60, CMD_ETALONNER);
    int ok = 1, n;
    size_t pos_zoom, pos_un = (size_t)d.y * 1920 + d.x;
    cc_init(&c, &cam); c.fk.v[CTL_ZOOM] = 11;
    rg_defauts(&r); r.lissage = 0;
    pl_reglages(p, &r, NULL);
    pl_defauts(p, &d, 1);
    flux_pret(p, &cam);
    n = zoom_apply(&d, 1, zoom_scale(11), t);
    ok = ok && n == 1;
    pos_zoom = (size_t)t[0].y * 1920 + t[0].x;
    pl_commande(p, &k, &cam, 0);
    f = grande(120);
    grand[pos_un] = 255; grand[pos_zoom] = 255;
    pl_image(p, &f, &cam, 100);
    ok = ok && grand[pos_un] == 120 && grand[pos_zoom] == 255;      /* zoom 1 en cours d'etalonnage */
    f = grande(120);                                                /* mediane 120 : echec, zoom restaure */
    grand[pos_un] = 255; grand[pos_zoom] = 255;
    ok = ok && pl_image(p, &f, &cam, 1000) == 1 && c.fk.v[CTL_ZOOM] == 11;
    f = grande(120);
    grand[pos_un] = 255; grand[pos_zoom] = 255;
    pl_image(p, &f, &cam, 1100);
    ok = ok && grand[pos_zoom] == 120 && grand[pos_un] == 255;
    pl_free(p);
    return ok;
}

/* Pas de nouvel essai de lecture du zoom pendant un etalonnage (la camera est a zoom 1). */
static int pas_de_lecture_du_zoom_pendant_etalonnage(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); frame f = grande(100);
    commande k = cmd(61, CMD_ETALONNER);
    int ok = 1;
    cc_init(&c, &cam); c.fk.fail_get = 1u << CTL_ZOOM;
    pl_debut(p, &cam, 0);
    pl_image(p, &f, &cam, 1);
    pl_commande(p, &k, &cam, 2);
    pl_image(p, &f, &cam, 3);
    pl_image(p, &f, &cam, 4);
    ok = ok && c.zoom_gets == 2 && !pl_zoom_lu(p);          /* un essai a la 1re image, un dans calib_begin */
    pl_free(p);
    return ok;
}

/* Image gardee modifiee pendant une proposition : appliquee a sa fin (annulation ou fin normale). */
static int reglages_pendant_proposition(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); reglages r; frame f = petite(100); etat e;
    commande kp = cmd(70, CMD_PROPOSER), ka = cmd(71, CMD_ANNULER);
    image_vals voulu = vals(0, 6000, 90, 4), v;
    static simcam s;
    cam_ops cams;
    int ok = 1, nset;
    uint64_t t;

    cc_init(&c, &cam);
    rg_defauts(&r);
    flux_pret(p, &cam);
    pl_commande(p, &kp, &cam, 5);
    nset = c.fk.nset;
    r.image_gardee = 1; r.image = voulu;
    pl_reglages(p, &r, &cam);
    ok = ok && c.fk.nset == nset;                            /* rien pendant la proposition */
    pl_commande(p, &ka, &cam, 6);
    ok = ok && c.fk.v[CTL_KELVIN] == 6000 && c.fk.v[CTL_BB_AUTO] == 0 && c.fk.v[CTL_LUMINOSITE] == 90;
    pl_etat(p, &e);
    ok = ok && e.op.etat == OP_ECHEC && memes(&e.camera, &voulu);
    pl_free(p);

    /* fin normale */
    p = nouveau();
    sim_init(&s, &cams, 5600, 100, 1);
    pl_debut(p, &cams, 0);
    rend_simcam(&s, 0, &f);
    pl_image(p, &f, &cams, 0);
    pl_commande(p, &kp, &cams, 0);
    r.image = vals(0, 4000, 100, 2);
    pl_reglages(p, &r, &cams);
    t = jusqu_au_changement(p, &s, &cams, 0);
    pl_etat(p, &e);
    v = sim_vals(&s);
    ok = ok && e.op.etat == OP_FINI && memes(&v, &r.image) && memes(&e.camera, &r.image);
    (void)t;
    pl_free(p);
    return ok;
}

/* pl_fin pendant une operation : « Interrompu », sans toucher la camera. */
static int fin_pendant_operation(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau();
    commande k = cmd(80, CMD_ETALONNER), k2 = cmd(81, CMD_PROPOSER);
    etat e;
    int ok = 1;
    cc_init(&c, &cam);
    flux_pret(p, &cam);
    pl_commande(p, &k, &cam, 0);
    c.gets = c.sets = 0;
    pl_fin(p);
    pl_etat(p, &e);
    ok = ok && c.gets == 0 && c.sets == 0 && e.flux == 0 && e.op.id == 80 && e.op.etat == OP_ECHEC
        && strcmp(e.op.message, "Interrompu") == 0;
    flux_pret(p, &cam);
    pl_commande(p, &k2, &cam, 0);
    c.gets = c.sets = 0;
    pl_fin(p);
    pl_etat(p, &e);
    ok = ok && c.gets == 0 && c.sets == 0 && e.op.id == 81 && e.op.etat == OP_ECHEC
        && strcmp(e.op.message, "Interrompu") == 0;
    pl_free(p);
    return ok;
}

static void test_etat_flux_format(void)
{
    cc c; cam_ops cam; pipeline *p = nouveau(); etat e;
    static uint8_t buf[16 * 8 * 4];
    frame f;
    cc_init(&c, &cam);
    pl_etat(p, &e);
    CHECK(e.flux == 0 && e.images == 0 && e.maj == 0 && e.op.type == CMD_AUCUNE && !e.camera_ok);
    pl_debut(p, &cam, 0);
    pl_etat(p, &e);
    CHECK(e.flux == 1);
    f = petite(100);
    pl_image(p, &f, &cam, 33);
    pl_etat(p, &e);
    CHECK_STR(e.format, "NV12 64x36");
    f.fmt = PF_YUY2; f.scan0 = buf; f.pitch = 32; f.w = 16; f.h = 8; f.luma_rows = 8;
    pl_image(p, &f, &cam, 66); pl_etat(p, &e); CHECK_STR(e.format, "YUY2 16x8");
    f.fmt = PF_UYVY;
    pl_image(p, &f, &cam, 99); pl_etat(p, &e); CHECK_STR(e.format, "UYVY 16x8");
    f.fmt = PF_RGB32; f.pitch = 64;
    pl_image(p, &f, &cam, 132); pl_etat(p, &e); CHECK_STR(e.format, "RGB32 16x8");
    CHECK(e.images == 4);
    pl_fin(p);
    pl_etat(p, &e);
    CHECK(e.flux == 0);
    pl_free(p);
    pl_free(NULL);
}

int main(void)
{
    charge_essai();
    CHECK(nessai == 54);
    test_image_gardee();
    test_lectures_camera();
    test_reglages_en_flux();
    test_zoom_lecture();
    CHECK(zoom_illisible_garde_le_dernier());
    CHECK(image_autre_intacte());
    CHECK(defaut_masque_apres_zoom());
    CHECK(lissage_change_prend_effet_a_l_image_suivante());
    CHECK(teinte_prend_effet_sans_toucher_la_camera());
    CHECK(proposer_puis_annuler_revient_a_avant());
    CHECK(etalonner_sur_images_noires());
    CHECK(etalonnage_en_echec_ne_change_pas_la_liste());
    CHECK(commande_ignoree_pendant_etalonnage());
    CHECK(liberation_pendant_etalonnage());
    CHECK(debut_pendant_operation_donne_interrompu());
    test_commande_avant_premiere_image();
    CHECK(masquage_pendant_etalonnage());
    CHECK(pas_de_lecture_du_zoom_pendant_etalonnage());
    CHECK(reglages_pendant_proposition());
    CHECK(fin_pendant_operation());
    test_etat_flux_format();
    FIN("test_pipeline");
}
