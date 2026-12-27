/* uimsg.c - modele de la fenetre de reglage (sans Windows). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "json.h"
#include "uimsg.h"

#define MSG_DELAI "La cam\xc3\xa9ra ne r\xc3\xa9pond pas"

#define UM_LECTEUR_FRAIS_MS 1500     /* comme etat_frais */

static const char *const NOMS_ETAT[] = { "en_cours", "fini", "echec" };

static void copie(char *dst, size_t cap, const char *src)
{
    size_t n = src ? strlen(src) : 0;
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;   /* pas au milieu d'un caractere */
    }
    if (n) memcpy(dst, src, n);
    dst[n] = 0;
}

void um_init(um_modele *m, const char *version)
{
    if (!m) return;
    memset(m, 0, sizeof *m);
    rg_defauts(&m->reg);
    m->relance = 1;
    copie(m->version, sizeof m->version, version);
}

/* ---------- operation suivie ---------- */

/* Le module a pris op_id (etat.json le decrit). */
static int repondue(const um_modele *m)
{
    return m->op_id != 0 && m->etat_ok && m->etat.op.id == m->op_id && m->etat.op.type == m->op_type;
}

static int finie_module(const um_modele *m)
{
    return repondue(m) && m->etat.op.etat != OP_EN_COURS;
}

/* Operation de cette fenetre encore en cours : ni finie par le module, ni en delai depasse, ni close. */
static int en_attente(const um_modele *m)
{
    return m->op_id != 0 && !m->op_close && !finie_module(m) && !m->op_delai;
}

/* Proposition de cette fenetre finie avec succes, en attente de Garder ou Annuler. */
static int proposition_finie(const um_modele *m)
{
    return m->op_type == CMD_PROPOSER && !m->op_close && repondue(m) && m->etat.op.etat == OP_FINI
        && m->etat.op.a_prop;
}

/* Proposition affichee (en cours ou finie) : Annuler la defait, un reglage d'image la remplace. */
static int proposition_active(const um_modele *m)
{
    return m->op_type == CMD_PROPOSER && m->op_id != 0 && !m->op_close && (en_attente(m) || proposition_finie(m));
}

static void clore(um_modele *m, long long now_ms)
{
    m->op_close = 1;
    if (!m->op_fin) m->op_fin = now_ms;
}

static void nouvelle_commande(um_modele *m, cmd_type t, long long now_ms, um_action *out)
{
    const long long id = now_ms > m->derniere_id ? now_ms : m->derniere_id + 1;
    m->derniere_id = id;
    m->op_id = id;
    m->op_type = t;
    m->op_depuis = now_ms;
    m->op_delai = 0;
    m->op_close = 0;
    m->op_terminee = 0;
    m->op_fin = 0;
    out->type = UA_COMMANDE;
    out->cmd.id = id;
    out->cmd.type = t;
    /* flux frais, et pas celui du lecteur qui vient d'etre ferme */
    out->lecteur = !(m->etat_ok && etat_frais(&m->etat, now_ms))
        || (m->lecteur_ferme && now_ms - m->lecteur_ferme < UM_LECTEUR_FRAIS_MS);
    if (out->lecteur) m->op_lecteur = 1;
}

/* ---------- messages de la page ---------- */

static int borne(double v, int lo, int hi)
{
    if (v != v) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return (int)v;
}

/* 1 si o[cle] est un nombre (*v). */
static int nombre(const jval *o, const char *cle, double *v)
{
    const jval *x = json_get(o, cle);
    if (!x || json_type(x) != J_NUM) return 0;
    *v = json_num(x, 0);
    return 1;
}

/* Message « image » : les quatre commandes de la camera (et la teinte si presente). 0, ou -1 si incomplet. */
static int lire_image(const jval *v, image_vals *im)
{
    const jval *a = json_get(v, "auto");
    double k, l, c, t;
    if (!a || json_type(a) != J_BOOL || !nombre(v, "kelvin", &k) || !nombre(v, "luminosite", &l)
        || !nombre(v, "contraste", &c))
        return -1;
    /* pas de 100, arrondi au plus proche */
    k = (double)borne(k, RG_KELVIN_MIN, RG_KELVIN_MAX) / RG_KELVIN_PAS + 0.5;
    im->auto_bb = json_bool(a, 0) ? 1 : 0;
    im->kelvin = borne((double)(long long)k * RG_KELVIN_PAS, RG_KELVIN_MIN, RG_KELVIN_MAX);
    im->luminosite = borne(l, 0, RG_LUM_MAX);
    im->contraste = borne(c, 0, RG_CON_MAX);
    if (nombre(v, "teinte", &t)) im->teinte = borne(t, -RG_TEINTE_MAX, RG_TEINTE_MAX);
    return 0;
}

int um_appliquer(um_modele *m, const char *json, size_t len, long long now_ms, um_action *out)
{
    jval *v;
    const char *t;
    double d;
    if (!m || !out) return -1;
    memset(out, 0, sizeof *out);
    out->type = UA_RIEN;
    if (!json) return 0;
    v = json_parse(json, len);
    if (!v) return 0;
    t = json_type(v) == J_OBJ ? json_str(json_get(v, "t"), "") : "";
    if (strcmp(t, "image") == 0) {
        image_vals im = m->reg.image;
        if (lire_image(v, &im) == 0) {
            if (proposition_active(m)) clore(m, now_ms);       /* le reglage remplace la proposition */
            m->reg.image = im;
            m->reg.image_gardee = 1;
            out->type = UA_REGLAGES;
        }
    } else if (strcmp(t, "ips") == 0) {
        if (nombre(v, "valeur", &d) && (d == 30.0 || d == 60.0)) {
            m->reg.ips = (int)d;
            out->type = UA_REGLAGES;
        }
    } else if (strcmp(t, "reinitialiser") == 0) {
        if (proposition_active(m)) clore(m, now_ms);
        m->reg.image.auto_bb = RG_DEF_AUTO;
        m->reg.image.kelvin = RG_DEF_KELVIN;
        m->reg.image.luminosite = RG_DEF_LUM;
        m->reg.image.contraste = RG_DEF_CON;
        m->reg.image.teinte = RG_DEF_TEINTE;
        m->reg.image_gardee = 1;
        out->type = UA_REGLAGES;
    } else if (strcmp(t, "garder") == 0) {
        if (proposition_finie(m)) {
            const int teinte = m->reg.image.teinte;            /* etat.json ne porte pas la teinte */
            m->reg.image = m->etat.op.proposition;
            m->reg.image.teinte = teinte;
            m->reg.image_gardee = 1;
            clore(m, now_ms);
            out->type = UA_REGLAGES;
        }
    } else if (strcmp(t, "masquage") == 0) {
        const jval *a = json_get(v, "actif");
        if (a && json_type(a) == J_BOOL) {
            m->reg.masquage = json_bool(a, 1) ? 1 : 0;
            out->type = UA_REGLAGES;
        }
    } else if (strcmp(t, "lissage") == 0) {
        if (nombre(v, "force", &d)) {
            m->reg.lissage = borne(d, 0, 100);
            out->type = UA_REGLAGES;
        }
    } else if (strcmp(t, "proposer") == 0 || strcmp(t, "etalonner") == 0) {
        if (!en_attente(m)) nouvelle_commande(m, t[0] == 'p' ? CMD_PROPOSER : CMD_ETALONNER, now_ms, out);
    } else if (strcmp(t, "annuler") == 0) {
        if (proposition_active(m)) nouvelle_commande(m, CMD_ANNULER, now_ms, out);
    } else if (strcmp(t, "maj") == 0) {
        if (m->maj.version[0] && m->maj.phase == UM_MAJ_PRETE) out->type = UA_MAJ;
    } else if (strcmp(t, "hauteur") == 0) {
        double vue = 0;
        if (nombre(v, "px", &d) && (!json_get(v, "vue") || (nombre(v, "vue", &vue) && vue > 0))) {
            out->hauteur = borne(d, 200, 4000);
            out->vue = vue > 0 ? borne(vue, 1, 8000) : 0;
            out->type = UA_HAUTEUR;
        }
    } else if (strcmp(t, "rechercher") == 0) {
        if (m->maj.recherche != UM_RECH_EN_COURS) {
            m->maj.recherche = UM_RECH_EN_COURS;
            out->type = UA_RECHERCHER;
        }
    }
    json_free(v);
    return 0;
}

/* ---------- etat affiche ---------- */

static void valeurs(jbuf *b, const image_vals *v, int teinte)
{
    jb_key(b, "image");
    jb_obj_begin(b);
    jb_key(b, "auto"); jb_bool(b, v->auto_bb != 0);
    jb_key(b, "kelvin"); jb_int(b, v->kelvin);
    jb_key(b, "teinte"); jb_int(b, teinte);
    jb_key(b, "luminosite"); jb_int(b, v->luminosite);
    jb_key(b, "contraste"); jb_int(b, v->contraste);
    jb_obj_end(b);
}

static void operation(jbuf *b, const char *type, op_etat e, const char *message)
{
    const int i = (int)e >= 0 && (int)e <= 2 ? (int)e : 2;
    jb_obj_begin(b);
    jb_key(b, "type"); jb_str(b, type);
    jb_key(b, "etat"); jb_str(b, NOMS_ETAT[i]);
    jb_key(b, "message"); jb_str(b, message);
    jb_obj_end(b);
}

/* Operation de la page : proposer ou etalonner. Annuler n'a pas d'affichage propre (la proposition disparait),
   sauf son delai depasse, montre comme un echec de la section Image. */
static void op_json(jbuf *b, const um_modele *m)
{
    jb_key(b, "op");
    if (!m->op_id || m->op_close) { jb_null(b); return; }
    if (m->op_type == CMD_ANNULER) {
        if (m->op_delai && !finie_module(m)) operation(b, "proposer", OP_ECHEC, m->op_message);
        else jb_null(b);
        return;
    }
    {
        const char *type = m->op_type == CMD_ETALONNER ? "etalonner" : "proposer";
        if (finie_module(m)) operation(b, type, m->etat.op.etat, m->etat.op.message);
        else if (m->op_delai) operation(b, type, OP_ECHEC, m->op_message);
        else operation(b, type, OP_EN_COURS, repondue(m) ? m->etat.op.message : "");
    }
}

char *um_etat_json(const um_modele *m, long long now_ms)
{
    static const char *const STATUTS[] = { "active", "absente", "gelee" };
    jbuf b;
    const image_vals *im;
    cam_statut st;
    char texte[128];
    if (!m) return NULL;
    /* valeurs gardees ; sinon celles de la camera ; la proposition finie tant qu'elle attend Garder */
    if (proposition_finie(m)) im = &m->etat.op.proposition;
    else if (m->reg.image_gardee) im = &m->reg.image;
    else if (m->etat_ok && m->etat.camera_ok) im = &m->etat.camera;
    else im = &m->reg.image;
    st = etat_statut(m->etat_ok ? &m->etat : NULL, m->facecam, now_ms);
    jb_init(&b);
    jb_obj_begin(&b);
    jb_key(&b, "t"); jb_str(&b, "etat");
    jb_key(&b, "statut"); jb_str(&b, STATUTS[(int)st >= 0 && (int)st <= 2 ? (int)st : 1]);
    jb_key(&b, "flux"); jb_bool(&b, m->etat_ok && etat_frais(&m->etat, now_ms));
    jb_key(&b, "version"); jb_str(&b, m->version);
    valeurs(&b, im, m->reg.image.teinte);
    jb_key(&b, "ips"); jb_int(&b, m->reg.ips == 30 ? 30 : 60);
    jb_key(&b, "lissage"); jb_int(&b, m->reg.lissage);
    jb_key(&b, "masquage"); jb_bool(&b, m->reg.masquage != 0);
    jb_key(&b, "pixels"); jb_int(&b, m->pixels);
    jb_key(&b, "relance"); jb_bool(&b, m->relance != 0);
    op_json(&b, m);
    jb_key(&b, "maj");
    if (m->maj.version[0]) {
        um_maj_libelle(&m->maj, texte, sizeof texte);
        jb_obj_begin(&b);
        jb_key(&b, "version"); jb_str(&b, m->maj.version);
        jb_key(&b, "libelle"); jb_str(&b, texte);
        jb_key(&b, "actif"); jb_bool(&b, m->maj.phase == UM_MAJ_PRETE);
        jb_obj_end(&b);
    } else jb_null(&b);
    um_recherche_texte(&m->maj, texte, sizeof texte);
    jb_key(&b, "recherche");
    jb_obj_begin(&b);
    jb_key(&b, "en_cours"); jb_bool(&b, m->maj.recherche == UM_RECH_EN_COURS);
    jb_key(&b, "texte"); jb_str(&b, texte);
    jb_obj_end(&b);
    jb_obj_end(&b);
    return jb_take(&b);
}

/* ---------- minuteur ---------- */

static unsigned long long empreinte(const char *s)
{
    unsigned long long h = 1469598103934665603ULL;      /* FNV-1a 64 bits */
    for (; *s; s++) {
        h ^= (unsigned char)*s;
        h *= 1099511628211ULL;
    }
    return h ? h : 1;
}

int um_tick(um_modele *m, long long now_ms)
{
    char *j;
    unsigned long long h;
    if (!m) return 0;
    if (m->etat_ok && m->etat.op.id > m->derniere_id) m->derniere_id = m->etat.op.id;
    if (m->op_id && !m->op_close) {
        if (finie_module(m)) {
            if (!m->op_terminee) {
                m->op_terminee = 1;
                if (m->op_type == CMD_ETALONNER && m->etat.op.etat == OP_FINI) m->relire_pixels = 1;
            }
            if (!m->op_fin && !proposition_finie(m)) m->op_fin = now_ms;
        } else if (!m->op_delai && now_ms - m->op_depuis > UM_DELAI_MS) {
            m->op_delai = 1;
            copie(m->op_message, sizeof m->op_message, MSG_DELAI);
            if (!m->op_fin) m->op_fin = now_ms;
        }
    }
    j = um_etat_json(m, now_ms);
    if (!j) return 1;
    h = empreinte(j);
    free(j);
    if (h == m->vu) return 0;
    m->vu = h;
    return 1;
}

void um_lecteur_ferme(um_modele *m, long long now_ms)
{
    if (!m) return;
    m->op_lecteur = 0;
    m->lecteur_ferme = now_ms;
}

void um_echec(um_modele *m, long long now_ms, const char *message)
{
    if (!m || !en_attente(m)) return;
    m->op_delai = 1;
    copie(m->op_message, sizeof m->op_message, message);
    if (!m->op_fin) m->op_fin = now_ms;
}

int um_lecteur_a_fermer(const um_modele *m, long long now_ms)
{
    return m && m->op_lecteur && m->op_fin && now_ms - m->op_fin >= UM_LECTEUR_APRES_MS;
}

/* ---------- mise a jour (appli residente) ---------- */

#define ELLIPSE "\xe2\x80\xa6"

void um_maj_libelle(const um_maj *u, char *buf, size_t cap)
{
    char t[96];
    if (!buf || cap == 0) return;
    t[0] = 0;
    if (u && u->version[0]) {
        if (u->phase == UM_MAJ_TELECHARGEMENT && u->pourcent >= 0)
            snprintf(t, sizeof t, "T\xc3\xa9l\xc3\xa9" "chargement" ELLIPSE " %d\xc2\xa0%%", u->pourcent);
        else if (u->phase == UM_MAJ_TELECHARGEMENT) snprintf(t, sizeof t, "T\xc3\xa9l\xc3\xa9" "chargement" ELLIPSE);
        else if (u->phase == UM_MAJ_INSTALLATION) snprintf(t, sizeof t, "Installation" ELLIPSE);
        else snprintf(t, sizeof t, "Mettre \xc3\xa0 jour vers v%s", u->version);
    }
    copie(buf, cap, t);
}

void um_recherche_texte(const um_maj *u, char *buf, size_t cap)
{
    char t[128];
    if (!buf || cap == 0) return;
    t[0] = 0;
    if (u && u->recherche == UM_RECH_A_JOUR) snprintf(t, sizeof t, "DriverFacecam est \xc3\xa0 jour.");
    else if (u && u->recherche == UM_RECH_DISPONIBLE)
        snprintf(t, sizeof t, "Mise \xc3\xa0 jour disponible : v%s.", u->version);
    else if (u && u->recherche == UM_RECH_IMPOSSIBLE)
        snprintf(t, sizeof t, "Recherche impossible : v\xc3\xa9rifie la connexion \xc3\xa0 Internet.");
    copie(buf, cap, t);
}

void um_recherche_finie(um_maj *u, int ok, const char *nouvelle)
{
    if (!u) return;
    if (ok && nouvelle && nouvelle[0] && u->phase == UM_MAJ_PRETE) copie(u->version, sizeof u->version, nouvelle);
    if (u->recherche == UM_RECH_EN_COURS)
        u->recherche = !ok ? UM_RECH_IMPOSSIBLE : nouvelle && nouvelle[0] ? UM_RECH_DISPONIBLE : UM_RECH_A_JOUR;
}

int um_icone(int barre_claire, int point)
{
    return (barre_claire ? 3 : 2) + (point ? 2 : 0);
}
