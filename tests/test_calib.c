/* test_calib.c - etalonnage des pixels chauds : extraction de luminance, detection, deroulement. */
#include <stdio.h>
#include <stdlib.h>
#include "check.h"
#include "calib.h"
#include "fakecam.h"

#define W 1920
#define H 1080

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

/* fond noir 16 +/- 3 (deterministe) */
static uint8_t *fond(unsigned graine)
{
    uint8_t *p = (uint8_t *)malloc((size_t)W * H);
    size_t i;
    unsigned s = graine;
    for (i = 0; i < (size_t)W * H; i++) { s = s * 1664525u + 1013904223u; p[i] = (uint8_t)(13 + ((s >> 24) % 7)); }
    return p;
}

/* tache : carree (2r'+1) de 150, centre a 220 ; r = 3 -> 5x5, r = 2 -> 3x3 */
static void tache(uint8_t *p, int cx, int cy, int r)
{
    int d = r == 3 ? 2 : 1, x, y;
    for (y = cy - d; y <= cy + d; y++)
        for (x = cx - d; x <= cx + d; x++)
            if (x >= 0 && y >= 0 && x < W && y < H) p[(size_t)y * W + x] = 150;
    p[(size_t)cy * W + cx] = 220;
}

static int memes_points(const defect *a, const defect *b, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        int k, trouve = 0;
        for (k = 0; k < n; k++) if (a[i].x == b[k].x && a[i].y == b[k].y && a[i].r == b[k].r) trouve = 1;
        if (!trouve) return 0;
    }
    return 1;
}

static int trie(const defect *d, int n)
{
    int i;
    for (i = 1; i < n; i++) if (d[i].y < d[i - 1].y || (d[i].y == d[i - 1].y && d[i].x < d[i - 1].x)) return 0;
    return 1;
}

/* image NV12 de luminance uniforme v (plan Y seul necessaire) */
static frame frame_nv12(uint8_t *plan, int w, int h)
{
    frame f;
    f.fmt = PF_NV12; f.scan0 = plan; f.pitch = w; f.w = w; f.h = h; f.luma_rows = h;
    return f;
}

static void test_luma(void)
{
    uint8_t y2[8] = { 10, 100, 20, 200, 30, 110, 40, 210 }, out[4];
    uint8_t rgb[8] = { 0, 0, 0, 255, 255, 255, 255, 255 }, o2[2];
    uint8_t nv[4] = { 1, 2, 3, 4 }, o3[4];
    frame f;
    f.fmt = PF_YUY2; f.scan0 = y2; f.pitch = 8; f.w = 4; f.h = 1; f.luma_rows = 1;
    CHECK(luma_extract(&f, out) == 0 && out[0] == 10 && out[1] == 20 && out[2] == 30 && out[3] == 40);
    f.fmt = PF_UYVY;
    CHECK(luma_extract(&f, out) == 0 && out[0] == 100 && out[1] == 200 && out[2] == 110 && out[3] == 210);
    f.fmt = PF_RGB32; f.scan0 = rgb; f.pitch = 8; f.w = 2; f.h = 1;
    CHECK(luma_extract(&f, o2) == 0 && o2[0] == 16 && o2[1] == 235);
    /* RGB32 de bas en haut : pitch negatif, scan0 sur la derniere ligne de memoire */
    { uint8_t im[8] = { 255, 255, 255, 255, 0, 0, 0, 255 }; /* ligne memoire 0 = blanc, 1 = noir */
      f.scan0 = im + 4; f.pitch = -4; f.w = 1; f.h = 2;
      CHECK(luma_extract(&f, o2) == 0 && o2[0] == 16 && o2[1] == 235); }
    f.fmt = PF_NV12; f.scan0 = nv; f.pitch = 2; f.w = 2; f.h = 2; f.luma_rows = 2;
    CHECK(luma_extract(&f, o3) == 0 && o3[0] == 1 && o3[3] == 4);
    f.fmt = PF_AUTRE;
    CHECK(luma_extract(&f, o3) == -1);
}

static void test_detect(void)
{
    uint8_t *a = fond(1), *b = fond(2);
    defect out[PX_MAX];
    int i, n;
    for (i = 0; i < nessai; i++) { tache(a, essai[i].x, essai[i].y, essai[i].r); tache(b, essai[i].x, essai[i].y, essai[i].r); }
    /* 5 taches dans A seulement, loin des autres */
    for (i = 0; i < 5; i++) tache(a, 50 + 300 * i, 1070, 2);
    n = calib_detect(a, b, W, H, out, PX_MAX);
    CHECK(nessai == 54);
    CHECK(n == 54 && memes_points(out, essai, 54) && trie(out, n));
    CHECK(calib_detect(a, b, W, H, out, 10) == 10);
    free(a); free(b);
}


static void test_deroulement(void)
{
    uint8_t *a = fond(1), *b = fond(2), *noire;
    fakecam fk; cam_ops cam; calib_op op; frame fr;
    int i;
    for (i = 0; i < nessai; i++) { tache(a, essai[i].x, essai[i].y, essai[i].r); tache(b, essai[i].x, essai[i].y, essai[i].r); }
    fake_init(&fk, &cam);
    fk.v[CTL_ZOOM] = 8; fk.v[CTL_EXPO_AUTO] = 0;
    calib_begin(&op, &cam, 0);
    CHECK(fk.v[CTL_ZOOM] == 1 && fk.v[CTL_EXPO_AUTO] == 1);
    fr = frame_nv12(a, W, H);
    CHECK(calib_frame(&op, &fr, 500, &cam) == OP_EN_COURS);
    CHECK(calib_frame(&op, &fr, 1000, &cam) == OP_EN_COURS);        /* A */
    fr = frame_nv12(b, W, H);
    CHECK(calib_frame(&op, &fr, 2000, &cam) == OP_EN_COURS);
    CHECK(calib_frame(&op, &fr, 2600, &cam) == OP_FINI && op.n == 54);
    CHECK(memes_points(op.defauts, essai, 54) && trie(op.defauts, 54));
    CHECK_STR(op.message, "54 pixels chauds trouvés");
    CHECK(fk.v[CTL_ZOOM] == 8 && fk.v[CTL_EXPO_AUTO] == 0);         /* restaure */
    CHECK(calib_frame(&op, &fr, 3000, &cam) == OP_FINI);
    CHECK(fk.nset == 4);                                            /* pas de double restauration */

    /* objectif non couvert : mediane 120 */
    noire = (uint8_t *)malloc((size_t)W * H);
    memset(noire, 120, (size_t)W * H);
    fake_init(&fk, &cam); fk.v[CTL_ZOOM] = 8; fk.v[CTL_EXPO_AUTO] = 0;
    calib_begin(&op, &cam, 0);
    fr = frame_nv12(noire, W, H);
    CHECK(calib_frame(&op, &fr, 1000, &cam) == OP_ECHEC);
    CHECK_STR(op.message, "Objectif non couvert");
    CHECK(fk.v[CTL_ZOOM] == 8 && fk.v[CTL_EXPO_AUTO] == 0);

    /* mauvaise taille */
    { uint8_t *p = (uint8_t *)calloc((size_t)1280 * 720, 1);
      fake_init(&fk, &cam); fk.v[CTL_ZOOM] = 5;
      calib_begin(&op, &cam, 0);
      fr = frame_nv12(p, 1280, 720);
      CHECK(calib_frame(&op, &fr, 1000, &cam) == OP_ECHEC);
      CHECK_STR(op.message, "L'étalonnage demande une image 1920 × 1080");
      CHECK(fk.v[CTL_ZOOM] == 5);
      free(p); }

    /* format inconnu */
    fake_init(&fk, &cam); fk.v[CTL_ZOOM] = 5;
    calib_begin(&op, &cam, 0);
    fr = frame_nv12(a, W, H); fr.fmt = PF_AUTRE;
    CHECK(calib_frame(&op, &fr, 1000, &cam) == OP_ECHEC);
    CHECK(op.message[0] != 0 && fk.v[CTL_ZOOM] == 5);

    /* premiere image apres 10 s */
    fake_init(&fk, &cam); fk.v[CTL_ZOOM] = 5; fk.v[CTL_EXPO_AUTO] = 0;
    calib_begin(&op, &cam, 100);
    fr = frame_nv12(a, W, H);
    CHECK(calib_frame(&op, &fr, 10101, &cam) == OP_ECHEC);
    CHECK_STR(op.message, "La caméra ne répond pas");
    CHECK(fk.v[CTL_ZOOM] == 5 && fk.v[CTL_EXPO_AUTO] == 0);

    /* abandon */
    fake_init(&fk, &cam); fk.v[CTL_ZOOM] = 7; fk.v[CTL_EXPO_AUTO] = 0;
    calib_begin(&op, &cam, 0);
    CHECK(fk.v[CTL_ZOOM] == 1);
    fr = frame_nv12(a, W, H);
    CHECK(calib_frame(&op, &fr, 1000, &cam) == OP_EN_COURS);       /* A copie en memoire */
    calib_abort(&op, &cam);
    CHECK(op.etat == OP_ECHEC && fk.v[CTL_ZOOM] == 7 && fk.v[CTL_EXPO_AUTO] == 0);
    CHECK_STR(op.message, "Interrompu");
    CHECK(calib_frame(&op, &fr, 3000, &cam) == OP_ECHEC);

    /* lecture du zoom impossible au debut : le zoom n'est pas restaure, l'exposition l'est */
    fake_init(&fk, &cam); fk.v[CTL_ZOOM] = 7; fk.v[CTL_EXPO_AUTO] = 0;
    fk.fail_get = 1u << CTL_ZOOM;
    calib_begin(&op, &cam, 0);
    calib_abort(&op, &cam);
    CHECK(fk.v[CTL_ZOOM] == 1 && fk.v[CTL_EXPO_AUTO] == 0);

    /* un seul pixel, aucun pixel */
    { uint8_t *c = fond(3), *d = fond(4);
      tache(c, 500, 500, 2); tache(d, 500, 500, 2);
      fake_init(&fk, &cam);
      calib_begin(&op, &cam, 0);
      fr = frame_nv12(c, W, H);
      calib_frame(&op, &fr, 1000, &cam);
      fr = frame_nv12(d, W, H);
      CHECK(calib_frame(&op, &fr, 2500, &cam) == OP_FINI && op.n == 1);
      CHECK_STR(op.message, "1 pixel chaud trouvé");
      free(c); free(d); }
    { uint8_t *c = fond(5), *d = fond(6);
      fake_init(&fk, &cam);
      calib_begin(&op, &cam, 0);
      fr = frame_nv12(c, W, H);
      calib_frame(&op, &fr, 1000, &cam);
      fr = frame_nv12(d, W, H);
      CHECK(calib_frame(&op, &fr, 2500, &cam) == OP_FINI && op.n == 0);
      CHECK_STR(op.message, "Aucun pixel chaud trouvé");
      free(c); free(d); }
    free(a); free(b); free(noire);
}

int main(void)
{
    charge_essai();
    test_luma();
    test_detect();
    test_deroulement();
    FIN("test_calib");
}
