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
        CHECK_STR(s, "{\"version\":1,\"ips\":60,\"lissage\":30,\"masquage\":false,\"image\":{\"auto\":false,\"kelvin\":5600,\"teinte\":0,\"luminosite\":128,\"contraste\":5}}");
        CHECK(rg_parse(s, strlen(s), &r2) == 0 && memcmp(&r, &r2, sizeof r) == 0);
        free(s);
    }
    /* format du brief */
    rg_defauts(&r);
    s = rg_format(&r);
    CHECK(s != NULL);
    if (s) {
        CHECK_STR(s, "{\"version\":1,\"ips\":60,\"lissage\":60,\"masquage\":true}");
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

/* Images/s et teinte (ajouts du 27/12). */
static void test_ips_teinte(void)
{
    reglages r, r2;
    rg_defauts(&r);
    CHECK(r.ips == RG_IPS_DEFAUT && RG_IPS_DEFAUT == 60 && r.image.teinte == RG_DEF_TEINTE && RG_DEF_TEINTE == 0);

    /* ancien reglages.json, sans ips ni teinte */
    CHECK(rg_parse(J("{\"version\":1,\"lissage\":30,\"masquage\":true,\"image\":{\"auto\":false,\"kelvin\":5600,\"luminosite\":128,\"contraste\":5}}"), &r) == 0);
    CHECK(r.ips == 60 && r.image_gardee && r.image.teinte == 0 && r.image.kelvin == 5600 && r.lissage == 30);

    CHECK(rg_parse(J("{\"ips\":30}"), &r) == 0 && r.ips == 30);
    CHECK(rg_parse(J("{\"ips\":60}"), &r) == 0 && r.ips == 60);
    CHECK(rg_parse(J("{\"ips\":45}"), &r) == 0 && r.ips == 60);
    CHECK(rg_parse(J("{\"ips\":0}"), &r) == 0 && r.ips == 60);
    CHECK(rg_parse(J("{\"ips\":\"30\"}"), &r) == 0 && r.ips == 60);
    CHECK(rg_parse(J("{\"ips\":30.4}"), &r) == 0 && r.ips == 60);
    CHECK(rg_parse(J("{\"ips\":"), &r) == -1 && r.ips == 60);

    CHECK(rg_parse(J("{\"image\":{\"auto\":true,\"kelvin\":3200,\"teinte\":150,\"luminosite\":128,\"contraste\":3}}"), &r) == 0
          && r.image_gardee && r.image.teinte == 100);
    CHECK(rg_parse(J("{\"image\":{\"auto\":true,\"kelvin\":3200,\"teinte\":-150,\"luminosite\":128,\"contraste\":3}}"), &r) == 0
          && r.image.teinte == -100);
    CHECK(rg_parse(J("{\"image\":{\"auto\":true,\"kelvin\":3200,\"teinte\":-42,\"luminosite\":128,\"contraste\":3}}"), &r) == 0
          && r.image.teinte == -42);
    CHECK(rg_parse(J("{\"image\":{\"auto\":true,\"kelvin\":3200,\"teinte\":\"x\",\"luminosite\":128,\"contraste\":3}}"), &r) == 0
          && r.image_gardee && r.image.teinte == 0);

    /* aller-retour */
    CHECK(rg_parse(J("{\"ips\":30,\"lissage\":20,\"masquage\":false,\"image\":{\"auto\":false,\"kelvin\":4500,\"teinte\":-35,\"luminosite\":140,\"contraste\":4}}"), &r) == 0);
    {
        char *s = rg_format(&r);
        CHECK(s != NULL);
        if (s) {
            CHECK_STR(s, "{\"version\":1,\"ips\":30,\"lissage\":20,\"masquage\":false,\"image\":{\"auto\":false,\"kelvin\":4500,\"teinte\":-35,\"luminosite\":140,\"contraste\":4}}");
            CHECK(rg_parse(s, strlen(s), &r2) == 0 && memcmp(&r, &r2, sizeof r) == 0);
            free(s);
        }
    }
}

static type_cadence tc(int nc, unsigned num, unsigned den)
{
    type_cadence t;
    t.non_compresse = nc; t.num = num; t.den = den;
    return t;
}

/* Choix des types annonces selon la cadence. */
static void test_cadence(void)
{
    int g[8], repli = -1, n;
    type_cadence t[8];
    t[0] = tc(1, 60, 1);
    t[1] = tc(1, 30, 1);
    t[2] = tc(0, 60, 1);                    /* MJPG */
    t[3] = tc(1, 30000, 1001);              /* 29,97 */
    t[4] = tc(1, 60000, 1001);              /* 59,94 */
    t[5] = tc(1, 24, 1);
    t[6] = tc(1, 60, 0);                    /* cadence inconnue */
    t[7] = tc(1, 121, 2);                   /* 60,5 : a 0,5 pres */

    n = rg_types_cadence(t, 8, 60, g, &repli);
    CHECK(n == 3 && g[0] == 0 && g[1] == 4 && g[2] == 7 && repli == 0);
    n = rg_types_cadence(t, 8, 30, g, &repli);
    CHECK(n == 2 && g[0] == 1 && g[1] == 3 && repli == 0);
    n = rg_types_cadence(t, 8, 45, g, &repli);               /* autre valeur : 60 */
    CHECK(n == 3 && g[0] == 0 && repli == 0);

    /* aucun type a cette cadence : tous les non compresses, repli signale */
    t[0] = tc(1, 24, 1); t[1] = tc(0, 30, 1); t[2] = tc(1, 15, 1);
    n = rg_types_cadence(t, 3, 30, g, &repli);
    CHECK(n == 2 && g[0] == 0 && g[1] == 2 && repli == 1);

    /* aucun non compresse : rien */
    t[0] = tc(0, 30, 1);
    n = rg_types_cadence(t, 1, 30, g, &repli);
    CHECK(n == 0);
    CHECK(rg_types_cadence(t, 0, 30, g, &repli) == 0);
    CHECK(rg_types_cadence(NULL, 3, 30, g, &repli) == 0);

    /* cadences extremes sans debordement */
    t[0] = tc(1, 4294967295u, 1); t[1] = tc(1, 4294967295u, 4294967295u); t[2] = tc(1, 1, 4294967295u);
    n = rg_types_cadence(t, 3, 60, g, &repli);
    CHECK(n == 3 && repli == 1);
}

int main(void)
{
    test_reglages();
    test_pixels();
    test_ips_teinte();
    test_cadence();
    FIN("test_reglages");
}
