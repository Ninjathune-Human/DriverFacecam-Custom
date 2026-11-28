/* echange.c - formats d'echange : etat et commandes en JSON (sans Windows). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "echange.h"
#include "json.h"

#define GEL_MS 60000LL
#define FRAIS_MS 1500LL

static const char *const NOMS_CMD[] = { NULL, "proposer", "annuler", "etalonner" };
static const char *const NOMS_ETAT[] = { "en_cours", "fini", "echec" };

/* Conversion bornee : NaN -> 0, hors limites -> extremes (jamais de comportement indefini). */
static long long en_ll(double d)
{
    if (d != d) return 0;
    if (d >= 9.2e18) return 9223372036854775807LL;
    if (d <= -9.2e18) return -9223372036854775807LL - 1;
    return (long long)d;
}

static cmd_type cmd_de_nom(const char *s)
{
    int i;
    if (!s) return CMD_AUCUNE;
    for (i = 1; i <= 3; i++)
        if (strcmp(s, NOMS_CMD[i]) == 0) return (cmd_type)i;
    return CMD_AUCUNE;
}

int cmd_parse(const char *json, size_t len, commande *c)
{
    jval *v;
    const jval *id, *op;
    cmd_type t;
    if (!c) return -1;
    c->id = 0; c->type = CMD_AUCUNE;
    if (!json) return -1;
    v = json_parse(json, len);
    if (!v) return -1;
    id = json_get(v, "id");
    op = json_get(v, "op");
    t = (op && json_type(op) == J_STR) ? cmd_de_nom(json_str(op, NULL)) : CMD_AUCUNE;
    if (json_type(v) != J_OBJ || !id || json_type(id) != J_NUM || t == CMD_AUCUNE) {
        json_free(v);
        return -1;
    }
    c->id = en_ll(json_num(id, 0));
    c->type = t;
    json_free(v);
    return 0;
}

char *cmd_format(const commande *c)
{
    jbuf b;
    if (!c || (int)c->type < 1 || (int)c->type > 3) return NULL;
    jb_init(&b);
    jb_obj_begin(&b);
    jb_key(&b, "id"); jb_int(&b, c->id);
    jb_key(&b, "op"); jb_str(&b, NOMS_CMD[c->type]);
    jb_obj_end(&b);
    return jb_take(&b);
}

int cmd_a_executer(const commande *c, long long derniere_id, long long now_ms)
{
    /* id et now_ms positifs : leurs differences ne debordent pas */
    if (!c || c->type == CMD_AUCUNE || c->id <= 0 || now_ms <= 0 || c->id <= derniere_id) return 0;
    return c->id >= now_ms ? c->id - now_ms <= CMD_VALIDITE_MS : now_ms - c->id <= CMD_VALIDITE_MS;
}

static void vals_format(jbuf *b, const char *cle, const image_vals *v)
{
    jb_key(b, cle);
    jb_obj_begin(b);
    jb_key(b, "auto"); jb_bool(b, v->auto_bb != 0);
    jb_key(b, "kelvin"); jb_int(b, v->kelvin);
    jb_key(b, "luminosite"); jb_int(b, v->luminosite);
    jb_key(b, "contraste"); jb_int(b, v->contraste);
    jb_obj_end(b);
}

char *etat_format(const etat *e)
{
    jbuf b;
    if (!e) return NULL;
    jb_init(&b);
    jb_obj_begin(&b);
    jb_key(&b, "version"); jb_int(&b, 1);
    jb_key(&b, "maj"); jb_int(&b, e->maj);
    jb_key(&b, "flux"); jb_bool(&b, e->flux != 0);
    jb_key(&b, "images"); jb_int(&b, e->images);
    jb_key(&b, "format"); jb_str(&b, e->format);
    jb_key(&b, "ms_image");
    {
        char t[32];
        double m = e->ms_image;
        if (!(m >= 0 && m < 1e9)) m = 0;     /* NaN, negatif ou enorme : 0 */
        snprintf(t, sizeof t, "%.6g", m);
        jb_raw(&b, t);
    }
    jb_key(&b, "zoom"); jb_int(&b, e->zoom);
    jb_key(&b, "gel"); jb_bool(&b, e->gel != 0);
    if (e->camera_ok) vals_format(&b, "camera", &e->camera);
    if ((int)e->op.type >= 1 && (int)e->op.type <= 3) {
        int et = (int)e->op.etat;
        jb_key(&b, "op");
        jb_obj_begin(&b);
        jb_key(&b, "id"); jb_int(&b, e->op.id);
        jb_key(&b, "type"); jb_str(&b, NOMS_CMD[e->op.type]);
        jb_key(&b, "etat"); jb_str(&b, NOMS_ETAT[et >= 0 && et <= 2 ? et : 2]);
        jb_key(&b, "message"); jb_str(&b, e->op.message);
        if (e->op.a_avant) vals_format(&b, "avant", &e->op.avant);
        if (e->op.a_prop) vals_format(&b, "proposition", &e->op.proposition);
        jb_key(&b, "pixels"); jb_int(&b, e->op.pixels);
        jb_obj_end(&b);
    }
    jb_obj_end(&b);
    return jb_take(&b);
}

static int entier(const jval *o, const char *cle)
{
    double d = json_num(json_get(o, cle), 0);
    if (d != d) return 0;
    if (d > 2147483647.0) return 2147483647;
    if (d < -2147483648.0) return (int)-2147483647 - 1;
    return (int)d;
}

/* 1 si l'objet o[cle] existe (objet), et remplit v. */
static int vals_parse(const jval *o, const char *cle, image_vals *v)
{
    const jval *s = json_get(o, cle);
    if (!s || json_type(s) != J_OBJ) return 0;
    v->auto_bb = json_bool(json_get(s, "auto"), 0);
    v->kelvin = entier(s, "kelvin");
    v->luminosite = entier(s, "luminosite");
    v->contraste = entier(s, "contraste");
    return 1;
}

static void copie_texte(char *dst, size_t cap, const char *src)
{
    size_t n = src ? strlen(src) : 0;
    if (n >= cap) {
        n = cap - 1;
        /* ne coupe pas au milieu d'un caractere UTF-8 */
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
    }
    if (n) memcpy(dst, src, n);
    dst[n] = 0;
}

int etat_parse(const char *json, size_t len, etat *e)
{
    jval *v;
    const jval *op;
    if (!e) return -1;
    memset(e, 0, sizeof *e);
    if (!json) return -1;
    v = json_parse(json, len);
    if (!v) return -1;
    if (json_type(v) != J_OBJ) { json_free(v); return -1; }
    e->maj = en_ll(json_num(json_get(v, "maj"), 0));
    e->flux = json_bool(json_get(v, "flux"), 0);
    e->images = en_ll(json_num(json_get(v, "images"), 0));
    copie_texte(e->format, sizeof e->format, json_str(json_get(v, "format"), ""));
    e->ms_image = json_num(json_get(v, "ms_image"), 0);
    e->zoom = entier(v, "zoom");
    e->gel = json_bool(json_get(v, "gel"), 0);
    e->camera_ok = vals_parse(v, "camera", &e->camera);
    op = json_get(v, "op");
    if (op && json_type(op) == J_OBJ) {
        const char *et = json_str(json_get(op, "etat"), "");
        int i;
        e->op.type = cmd_de_nom(json_str(json_get(op, "type"), NULL));
        e->op.id = en_ll(json_num(json_get(op, "id"), 0));
        e->op.etat = OP_ECHEC;
        for (i = 0; i < 3; i++)
            if (strcmp(et, NOMS_ETAT[i]) == 0) e->op.etat = (op_etat)i;
        copie_texte(e->op.message, sizeof e->op.message, json_str(json_get(op, "message"), ""));
        e->op.a_avant = vals_parse(op, "avant", &e->op.avant);
        e->op.a_prop = vals_parse(op, "proposition", &e->op.proposition);
        e->op.pixels = entier(op, "pixels");
        if (e->op.type == CMD_AUCUNE) memset(&e->op, 0, sizeof e->op);
    }
    json_free(v);
    return 0;
}

cam_statut etat_statut(const etat *e, int facecam_presente, long long now_ms)
{
    if (!facecam_presente) return ST_ABSENTE;
    if (e && e->gel && now_ms - e->maj < GEL_MS) return ST_GELEE;
    return ST_ACTIVE;
}

int etat_frais(const etat *e, long long now_ms)
{
    return e && e->flux && now_ms - e->maj < FRAIS_MS;
}
