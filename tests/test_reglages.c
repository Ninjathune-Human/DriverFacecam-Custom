/* Tests du modele des reglages et de la liste des pixels chauds (reglages.h). */
#include <stdio.h>
#include <stdlib.h>
#include "check.h"
#include "reglages.h"

/* Passe un litteral et sa longueur. */
#define J(s) (s), (sizeof(s) - 1)

/* Lit un fichier (chemin depuis la racine du depot). NULL si absent. */
static char *fichier(const char *chemin, size_t *len)
{
    FILE *f = fopen(chemin, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = malloc((size_t)n + 1);
    if (!t) { fclose(f); return NULL; }
    *len = fread(t, 1, (size_t)n, f);
    t[*len] = 0;
    fclose(f);
    return t;
}

/* 10 000 lignes valides "x y r". */
static char *dix_mille_lignes(void)
{
    char *t = malloc(10000 * 16 + 1);
    size_t n = 0;
    if (!t) return NULL;
    for (int i = 0; i < 10000; i++)
        n += (size_t)sprintf(t + n, "%d %d 3\n", 10 + i % 1900, 10 + i % 1000);
    return t;
}

static void test_reglages(void)
{
    reglages r, r2;
    rg_defauts(&r);
    CHECK(!r.image_gardee && r.lissage == 60 && r.masquage == 1);

    CHECK(rg_parse("{\"lissage\":", 11, &r) == -1 && r.lissage == 60 && !r.image_gardee);
    CHECK(rg_parse(J("{\"lissage\":150}"), &r) == 0 && r.lissage == 100);
    CHECK(rg_parse(J("{\"lissage\":-5}"), &r) == 0 && r.lissage == 0);
    CHECK(rg_parse(J("{\"masquage\":\"oui\"}"), &r) == 0 && r.masquage == 1);
    CHECK(rg_parse(J("{\"masquage\":false}"), &r) == 0 && r.masquage == 0);
    CHECK(rg_parse(J("{}"), &r) == 0 && r.lissage == 60 && r.masquage == 1 && !r.image_gardee);

    CHECK(rg_parse(J("{\"image\":{\"auto\":false,\"kelvin\":2750,\"luminosite\":300,\"contraste\":5}}"), &r) == 0);
    CHECK(r.image_gardee && r.image.kelvin == 2800 && r.image.luminosite == 255 && r.image.contraste == 5
          && r.image.auto_bb == 0);
    CHECK(rg_parse(J("{\"image\":{\"auto\":false,\"kelvin\":99999,\"luminosite\":-3,\"contraste\":50}}"), &r) == 0
          && r.image.kelvin == 12500 && r.image.luminosite == 0 && r.image.contraste == 10);
    CHECK(rg_parse(J("{\"image\":{\"auto\":false,\"kelvin\":5649,\"luminosite\":128,\"contraste\":5}}"), &r) == 0
          && r.image.kelvin == 5600);
    CHECK(rg_parse(J("{\"image\":{\"auto\":false,\"kelvin\":5650,\"luminosite\":128,\"contraste\":5}}"), &r) == 0
          && r.image.kelvin == 5700);
    CHECK(rg_parse(J("{\"image\":{\"kelvin\":5600}}"), &r) == 0 && !r.image_gardee);
    CHECK(rg_parse(J("{\"image\":{\"auto\":false,\"kelvin\":\"x\",\"luminosite\":1,\"contraste\":1}}"), &r) == 0
          && !r.image_gardee);

    /* aller-retour avec image */
    CHECK(rg_parse(J("{\"lissage\":30,\"masquage\":false,\"image\":{\"auto\":false,\"kelvin\":5600,\"luminosite\":128,\"contraste\":5}}"), &r) == 0);
    char *s = rg_format(&r);
    CHECK(s != NULL);
    if (s) {
        CHECK_STR(s, "{\"version\":1,\"lissage\":30,\"masquage\":false,\"image\":{\"auto\":false,\"kelvin\":5600,\"luminosite\":128,\"contraste\":5}}");
        CHECK(rg_parse(s, strlen(s), &r2) == 0 && memcmp(&r, &r2, sizeof r) == 0);
        free(s);
    }
    /* format du brief */
    rg_defauts(&r);
    s = rg_format(&r);
    CHECK(s != NULL);
    if (s) {
        CHECK_STR(s, "{\"version\":1,\"lissage\":60,\"masquage\":true}");
        CHECK(rg_parse(s, strlen(s), &r2) == 0 && memcmp(&r, &r2, sizeof r) == 0);
        free(s);
    }
}

static void test_pixels(void)
{
    defect d[PX_MAX], e[PX_MAX];
    size_t len = 0;
    char *t = fichier("essai/pixels-zoom100.txt", &len);
    CHECK(t != NULL);
    if (t) {
        int n = px_parse(t, len, d, PX_MAX);
        CHECK(n == 54 && d[0].x == 697 && d[0].y == 244 && d[0].r == 3);
        char *s = px_format(d, n);
        CHECK(s != NULL);
        if (s) {
            int m = px_parse(s, strlen(s), e, PX_MAX);
            CHECK(m == 54 && memcmp(d, e, sizeof(defect) * 54) == 0);
            CHECK(s[0] == '#');
            free(s);
        }
        free(t);
    }
    CHECK(px_parse("", 0, d, PX_MAX) == 0);
    CHECK(px_parse(J("abc\n10 10 3\n5 5 0\n2000 10 2\n"), d, PX_MAX) == 1);
    CHECK(px_parse(J("# commentaire\n10 10 9\n10 10 8\n1919 1079 1\n1920 1080 1\n"), d, PX_MAX) == 2);
    CHECK(px_parse(J("10 10 3\r\n20 20 2\r\n"), d, PX_MAX) == 2);
    CHECK(px_parse(J("10 10 3\n20 20 2"), d, PX_MAX) == 2);   /* sans fin de ligne */
    char *g = dix_mille_lignes();
    CHECK(g != NULL);
    if (g) {
        CHECK(px_parse(g, strlen(g), d, PX_MAX) == PX_MAX);
        free(g);
    }
}

int main(void)
{
    test_reglages();
    test_pixels();
    FIN("test_reglages");
}
