/* test_teinte.c - teinte vert / magenta sur NV12, YUY2, UYVY et RGB32 (teinte.h). */
#include <stdlib.h>
#include "check.h"
#include "teinte.h"

#define W 16
#define H 8
#define PITCH 72            /* plus large que la ligne utile : le bourrage ne doit pas bouger */

static uint8_t buf[PITCH * (H + 4 + H / 2) + 64];
static uint8_t copie[sizeof buf];

/* Image grise (y, chroma 128 ; RGB32 : g partout), bourrage a 0x5A. neg : RGB32 de bas en haut. */
static frame gris(pixfmt fmt, uint8_t y, int neg)
{
    frame f;
    int lr = H + 4;                                     /* NV12 : plan Y plus haut que l'image */
    memset(buf, 0x5A, sizeof buf);
    f.fmt = fmt; f.w = W; f.h = H; f.luma_rows = fmt == PF_NV12 ? lr : H;
    f.pitch = PITCH; f.scan0 = buf;
    for (int r = 0; r < H; r++) {
        uint8_t *l = buf + r * PITCH;
        for (int x = 0; x < W; x++) {
            switch (fmt) {
            case PF_NV12: l[x] = y; break;
            case PF_YUY2: l[2 * x] = y; l[2 * x + 1] = 128; break;
            case PF_UYVY: l[2 * x + 1] = y; l[2 * x] = 128; break;
            default: l[4 * x] = l[4 * x + 1] = l[4 * x + 2] = y; l[4 * x + 3] = 255; break;
            }
        }
    }
    if (fmt == PF_NV12)
        for (int r = 0; r < H / 2; r++) memset(buf + (lr + r) * PITCH, 128, W);
    if (fmt == PF_RGB32 && neg) { f.scan0 = buf + (H - 1) * PITCH; f.pitch = -PITCH; }
    return f;
}

/* Remplit l'image utile de valeurs variees (bourrage intact). */
static void varie(const frame *f)
{
    long a = f->pitch < 0 ? -f->pitch : f->pitch;
    int octets = f->fmt == PF_NV12 ? W : f->fmt == PF_RGB32 ? 4 * W : 2 * W;
    int lignes = f->fmt == PF_NV12 ? f->luma_rows + H / 2 : H;
    for (int r = 0; r < lignes; r++)
        for (int x = 0; x < octets; x++) buf[r * a + x] = (uint8_t)(r * 37 + x * 11 + 3);
}

static int zero_intact(pixfmt fmt, int neg)
{
    frame f = gris(fmt, 100, neg);
    varie(&f);
    memcpy(copie, buf, sizeof buf);
    te_appliquer(&f, 0);
    return memcmp(copie, buf, sizeof buf) == 0;
}

static void test_zero(void)
{
    CHECK(zero_intact(PF_NV12, 0));
    CHECK(zero_intact(PF_YUY2, 0));
    CHECK(zero_intact(PF_UYVY, 0));
    CHECK(zero_intact(PF_RGB32, 0));
    CHECK(zero_intact(PF_RGB32, 1));
}

static void test_nv12(void)
{
    frame f = gris(PF_NV12, 120, 0);
    uint8_t *uv = buf + f.luma_rows * PITCH;
    te_appliquer(&f, 100);
    CHECK(buf[0] == 120 && buf[(H - 1) * PITCH + W - 1] == 120);          /* Y inchange */
    CHECK(uv[0] > 128 && uv[1] > 128 && uv[W - 2] > 128 && uv[W - 1] > 128);
    CHECK(uv[(H / 2 - 1) * PITCH + W - 1] > 128);
    CHECK(uv[0] <= 160 && uv[1] <= 160);                                    /* ecart modere */
    CHECK(buf[W] == 0x5A && uv[W] == 0x5A && buf[H * PITCH] == 0x5A);      /* bourrage et lignes en trop */

    f = gris(PF_NV12, 120, 0);
    te_appliquer(&f, -100);
    CHECK(buf[0] == 120);
    CHECK(uv[0] < 128 && uv[1] < 128 && uv[0] >= 96);
    CHECK(uv[(H / 2 - 1) * PITCH + W - 1] < 128);

    /* teinte plus faible : decalage plus faible, meme sens */
    f = gris(PF_NV12, 120, 0);
    te_appliquer(&f, 30);
    {
        uint8_t u30 = uv[0];
        f = gris(PF_NV12, 120, 0);
        te_appliquer(&f, 100);
        CHECK(u30 > 128 && u30 < uv[0]);
    }

    /* bornes 16..240 */
    f = gris(PF_NV12, 120, 0);
    for (int x = 0; x < W; x++) uv[x] = (uint8_t)(x & 1 ? 239 : 250);
    te_appliquer(&f, 100);
    for (int x = 0; x < W; x++) CHECK(uv[x] >= 16 && uv[x] <= 240);
    f = gris(PF_NV12, 120, 0);
    for (int x = 0; x < W; x++) uv[x] = (uint8_t)(x & 1 ? 17 : 3);
    te_appliquer(&f, -100);
    for (int x = 0; x < W; x++) CHECK(uv[x] >= 16 && uv[x] <= 240);

    /* hors bornes : la teinte est bornee a -100..100 */
    f = gris(PF_NV12, 120, 0);
    te_appliquer(&f, 100);
    {
        uint8_t u100 = uv[0];
        f = gris(PF_NV12, 120, 0);
        te_appliquer(&f, 1000);
        CHECK(uv[0] == u100);
    }
}

static void test_yuy2_uyvy(void)
{
    frame f = gris(PF_YUY2, 90, 0);
    te_appliquer(&f, 100);
    CHECK(buf[0] == 90 && buf[2] == 90 && buf[2 * W - 2] == 90);           /* Y */
    CHECK(buf[1] > 128 && buf[3] > 128 && buf[(H - 1) * PITCH + 2 * W - 1] > 128);
    CHECK(buf[2 * W] == 0x5A);

    f = gris(PF_YUY2, 90, 0);
    te_appliquer(&f, -100);
    CHECK(buf[0] == 90 && buf[1] < 128 && buf[3] < 128);

    f = gris(PF_UYVY, 90, 0);
    te_appliquer(&f, 100);
    CHECK(buf[1] == 90 && buf[3] == 90);
    CHECK(buf[0] > 128 && buf[2] > 128 && buf[(H - 1) * PITCH + 2 * W - 2] > 128);
    CHECK(buf[2 * W] == 0x5A);

    f = gris(PF_UYVY, 90, 0);
    te_appliquer(&f, -100);
    CHECK(buf[1] == 90 && buf[0] < 128 && buf[2] < 128);
}

static void test_rgb32(void)
{
    for (int neg = 0; neg < 2; neg++) {
        frame f = gris(PF_RGB32, 200, neg);
        te_appliquer(&f, 100);
        /* octets B, G, R, A */
        CHECK(buf[1] < buf[2] && buf[0] == buf[2] && buf[2] == 200);
        CHECK(buf[1] >= 120 && buf[1] <= 140);                              /* environ 65 % */
        CHECK(buf[3] == 255);
        CHECK(buf[(H - 1) * PITCH + 4 * W - 3] < 200);
        CHECK(buf[4 * W] == 0x5A);

        f = gris(PF_RGB32, 200, neg);
        te_appliquer(&f, -100);
        CHECK(buf[1] == 200 && buf[0] < 200 && buf[2] < 200 && buf[0] == buf[2]);
        CHECK(buf[(H - 1) * PITCH + 4 * W - 2] < 200);
    }
}

static void test_robuste(void)
{
    frame f = gris(PF_AUTRE, 100, 0);
    memcpy(copie, buf, sizeof buf);
    te_appliquer(&f, 100);
    CHECK(memcmp(copie, buf, sizeof buf) == 0);
    te_appliquer(NULL, 100);
    f = gris(PF_NV12, 100, 0);
    f.luma_rows = H - 1;                    /* plan UV dans le plan Y : rien */
    memcpy(copie, buf, sizeof buf);
    te_appliquer(&f, 100);
    CHECK(memcmp(copie, buf, sizeof buf) == 0);
    f.scan0 = NULL;
    te_appliquer(&f, 100);
}

int main(void)
{
    test_zero();
    test_nv12();
    test_yuy2_uyvy();
    test_rgb32();
    test_robuste();
    FIN("test_teinte");
}
