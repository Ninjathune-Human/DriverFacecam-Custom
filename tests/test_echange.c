/* test_echange.c - formats d'echange : etat, commandes, statut de la camera. */
#include <stdlib.h>
#include <string.h>
#include "check.h"
#include "echange.h"

static image_vals vals(int a, int k, int l, int c)
{
    image_vals v;
    v.auto_bb = a; v.kelvin = k; v.luminosite = l; v.contraste = c; v.teinte = 0;
    return v;
}

static int memes(const image_vals *a, const image_vals *b) { return memcmp(a, b, sizeof *a) == 0; }

static etat exemple(void)
{
    etat e;
    memset(&e, 0, sizeof e);
    e.maj = 1764331200123LL; e.flux = 1; e.images = 14255;
    strcpy(e.format, "NV12 1920x1080");
    e.ms_image = 2.4; e.zoom = 1; e.gel = 0; e.camera_ok = 1;
    e.camera = vals(1, 5000, 128, 5);
    e.op.id = 12; e.op.type = CMD_PROPOSER; e.op.etat = OP_FINI;
    strcpy(e.op.message, "Proposition : 5000 K \xc3\xa9 \"x\"\n");
    e.op.a_avant = 1; e.op.avant = vals(1, 3200, 128, 3);
    e.op.a_prop = 1; e.op.proposition = vals(0, 5100, 120, 4);
    e.op.pixels = 54;
    return e;
}

static int memes_etats(const etat *a, const etat *b)
{
    return a->maj == b->maj && a->flux == b->flux && a->images == b->images
        && strcmp(a->format, b->format) == 0 && a->ms_image == b->ms_image && a->zoom == b->zoom
        && a->gel == b->gel && a->camera_ok == b->camera_ok
        && (!a->camera_ok || memes(&a->camera, &b->camera))
        && a->op.id == b->op.id && a->op.type == b->op.type
        && (a->op.type == CMD_AUCUNE || (a->op.etat == b->op.etat && strcmp(a->op.message, b->op.message) == 0
            && a->op.a_avant == b->op.a_avant && (!a->op.a_avant || memes(&a->op.avant, &b->op.avant))
            && a->op.a_prop == b->op.a_prop && (!a->op.a_prop || memes(&a->op.proposition, &b->op.proposition))
            && a->op.pixels == b->op.pixels));
}

static int aller_retour_etat(void)
{
    etat e = exemple(), r;
    char *j = etat_format(&e);
    int ok = j && etat_parse(j, strlen(j), &r) == 0 && memes_etats(&e, &r);
    free(j);
    /* variantes : echec, ni camera ni operation, gel */
    e.op.etat = OP_ECHEC; e.op.a_prop = 0; e.gel = 1; e.flux = 0;
    j = etat_format(&e);
    ok = ok && j && etat_parse(j, strlen(j), &r) == 0 && memes_etats(&e, &r);
    free(j);
    e.op.etat = OP_EN_COURS; e.op.type = CMD_ETALONNER; e.op.a_avant = 0;
    j = etat_format(&e);
    ok = ok && j && etat_parse(j, strlen(j), &r) == 0 && memes_etats(&e, &r);
    free(j);
    memset(&e, 0, sizeof e);
    j = etat_format(&e);
    ok = ok && j && !strstr(j, "\"op\"") && !strstr(j, "\"camera\"")
        && etat_parse(j, strlen(j), &r) == 0 && r.op.type == CMD_AUCUNE && !r.camera_ok && memes_etats(&e, &r);
    free(j);
    return ok;
}

static int aller_retour_commande(void)
{
    static const cmd_type t[3] = { CMD_PROPOSER, CMD_ANNULER, CMD_ETALONNER };
    int i, ok = 1;
    for (i = 0; i < 3; i++) {
        commande c, r;
        char *j;
        c.id = 1700000000000LL + i; c.type = t[i];
        j = cmd_format(&c);
        ok = ok && j && cmd_parse(j, strlen(j), &r) == 0 && r.id == c.id && r.type == c.type;
        free(j);
    }
    return ok;
}

static void test_formats(void)
{
    etat e = exemple();
    commande c;
    char *j;
    const char *attendu_cmd = "{\"id\":12,\"op\":\"proposer\"}";

    CHECK(aller_retour_etat() && aller_retour_commande());

    c.id = 12; c.type = CMD_PROPOSER;
    j = cmd_format(&c);
    CHECK_STR(j, attendu_cmd);
    free(j);
    c.type = CMD_AUCUNE;
    CHECK(cmd_format(&c) == NULL);

    CHECK(cmd_parse("{\"id\":3,\"op\":\"annuler\"}", 23, &c) == 0 && c.id == 3 && c.type == CMD_ANNULER);
    CHECK(cmd_parse("{\"id\":3,\"op\":\"danser\"}", 23, &c) == -1);
    CHECK(cmd_parse("{\"id\":3}", 8, &c) == -1);
    CHECK(cmd_parse("{\"op\":\"proposer\"}", 17, &c) == -1);
    CHECK(cmd_parse("{\"id\":3,\"op\":\"prop", 18, &c) == -1);
    CHECK(cmd_parse("[]", 2, &c) == -1);
    CHECK(cmd_parse(NULL, 0, &c) == -1);

    /* forme exacte du brief */
    j = etat_format(&e);
    CHECK(j && strstr(j, "{\"version\":1,\"maj\":1764331200123,\"flux\":true,\"images\":14255,\"format\":\"NV12 1920x1080\","
                         "\"ms_image\":2.4,\"zoom\":1,\"gel\":false,\"camera\":{\"auto\":true,\"kelvin\":5000,"
                         "\"luminosite\":128,\"contraste\":5},\"op\":{\"id\":12,\"type\":\"proposer\",\"etat\":\"fini\"") == j);
    free(j);

    /* illisible */
    CHECK(etat_parse("{\"version\":1,\"maj\":", 18, &e) == -1);
    CHECK(etat_parse("", 0, &e) == -1);
    CHECK(etat_parse("[1]", 3, &e) == -1);
    CHECK(etat_parse(NULL, 0, &e) == -1);
    CHECK(etat_parse("{\"version\":1}", 13, &e) == 0 && e.op.type == CMD_AUCUNE && e.images == 0);
}

static void test_valeurs_extremes(void)
{
    etat e;
    commande c;
    const char *j1 = "{\"maj\":1e19,\"images\":-1e19,\"zoom\":1e30,\"op\":{\"id\":1e999,\"type\":\"proposer\","
                     "\"pixels\":-1e30,\"avant\":{\"kelvin\":1e300}}}";
    const char *j2 = "{\"id\":1e19,\"op\":\"annuler\"}";
    CHECK(etat_parse(j1, strlen(j1), &e) == 0);
    CHECK(e.maj == 9223372036854775807LL && e.images == (-9223372036854775807LL - 1));
    CHECK(e.zoom == 2147483647 && e.op.pixels == (-2147483647 - 1) && e.op.a_avant && e.op.avant.kelvin == 2147483647);
    CHECK(e.op.id == 9223372036854775807LL);
    CHECK(cmd_parse(j2, strlen(j2), &c) == 0 && c.id == 9223372036854775807LL && c.type == CMD_ANNULER);
    CHECK(cmd_parse("{\"id\":-1e999,\"op\":\"annuler\"}", 28, &c) == 0 && c.id == (-9223372036854775807LL - 1));
}

static void test_statut(void)
{
    const long long now = 1764331200000LL;
    etat gel_recent, gel_ancien, maj_1s, maj_2s, flux_false, sans_gel;
    memset(&sans_gel, 0, sizeof sans_gel);
    sans_gel.maj = now - 1000;
    gel_recent = sans_gel; gel_recent.gel = 1; gel_recent.maj = now - 59000;
    gel_ancien = gel_recent; gel_ancien.maj = now - 60000;
    maj_1s = sans_gel; maj_1s.flux = 1; maj_1s.maj = now - 1000;
    maj_2s = maj_1s; maj_2s.maj = now - 2000;
    flux_false = maj_1s; flux_false.flux = 0;

    CHECK(etat_statut(NULL, 0, now) == ST_ABSENTE && etat_statut(NULL, 1, now) == ST_ACTIVE);
    CHECK(etat_statut(&gel_recent, 1, now) == ST_GELEE && etat_statut(&gel_ancien, 1, now) == ST_ACTIVE);
    CHECK(etat_statut(&gel_recent, 0, now) == ST_ABSENTE);
    CHECK(etat_statut(&sans_gel, 1, now) == ST_ACTIVE);
    CHECK(etat_frais(&maj_1s, now) && !etat_frais(&maj_2s, now) && !etat_frais(&flux_false, now));
    maj_1s.maj = now - 1499; CHECK(etat_frais(&maj_1s, now));
    maj_1s.maj = now - 1500; CHECK(!etat_frais(&maj_1s, now));
    CHECK(!etat_frais(NULL, now));
}

/* commande executee une fois : id (heure Unix en ms posee par la fenetre) plus recent que la derniere executee,
   et date de 15 s au plus ; le fichier n'est jamais modifie par le module */
static void test_cmd_a_executer(void)
{
    const long long t = 1764360000000LL;           /* 28/11/2025 */
    commande c;
    c.id = t;
    c.type = CMD_PROPOSER;
    CHECK(CMD_VALIDITE_MS == 15000);
    CHECK(cmd_a_executer(&c, 0, t));
    CHECK(cmd_a_executer(&c, t - 1, t + 15000));                             /* 15 s : encore valable */
    CHECK(!cmd_a_executer(&c, 0, t + 15001));                                /* vieille commande : ignoree */
    CHECK(!cmd_a_executer(&c, t, t));                                        /* deja executee : pas rejouee */
    CHECK(!cmd_a_executer(&c, t + 3, t + 10));                               /* plus ancienne que la derniere */
    CHECK(cmd_a_executer(&c, 0, t - 15000));                                 /* horloge un peu en arriere */
    CHECK(!cmd_a_executer(&c, 0, t - 15001));                                /* datee de plus de 15 s dans le futur */
    c.type = CMD_AUCUNE;
    CHECK(!cmd_a_executer(&c, 0, t));
    c.type = CMD_ANNULER;
    c.id = 0;
    CHECK(!cmd_a_executer(&c, -5, 0));
    c.id = -9223372036854775807LL - 1;                                       /* extremes : sans debordement */
    CHECK(!cmd_a_executer(&c, -9223372036854775807LL - 1, t));
    c.id = 9223372036854775807LL;
    CHECK(!cmd_a_executer(&c, 0, t));
    CHECK(!cmd_a_executer(&c, 0, -9223372036854775807LL - 1));
    CHECK(!cmd_a_executer(NULL, 0, t));
}

int main(void)
{
    test_formats();
    test_valeurs_extremes();
    test_statut();
    test_cmd_a_executer();
    FIN("test_echange");
}
