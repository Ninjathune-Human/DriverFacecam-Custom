/* pipeline.c - chaine d'images : etalonnage, masquage, lissage, proposition (sans Windows). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pipeline.h"
#include "calib.h"
#include "denoise.h"
#include "mask.h"
#include "propose.h"
#include "teinte.h"
#include "zoom.h"

#define ESSAIS_ZOOM 3
#define NB_CTL_IMAGE 4          /* auto, kelvin, luminosite, contraste */

struct pipeline {
    reglages rg;
    defect defs[PX_MAX];        /* liste au zoom 100 % */
    int ndefs;
    defect zl[PX_MAX];          /* liste transformee par le zoom, recalculee seulement si besoin */
    int nzl, zl_ok, zl_zoom, nb_calculs;
    denoiser *dn;

    int flux;
    int premiere;               /* la premiere image du flux n'est pas encore arrivee */
    long long images;
    char format[32];
    int zoom, zoom_lu, zoom_essais;     /* zoom : dernier zoom connu (1 au depart) */
    image_vals camera;
    int connu[NB_CTL_IMAGE];    /* valeur de camera connue (lue ou reglee) */

    calib_op cal;
    int cal_actif;
    prop_op prop;
    int prop_actif;
    int avant_ok;               /* prop.avant a ete lu dans la camera */
    int rg_apres_prop;          /* l'image gardee a change pendant la proposition : a appliquer a sa fin */
    int attente;                /* commande recue avant la premiere image, executee juste apres */
    commande cmd_attente;
    struct { long long id; cmd_type type; op_etat etat; char message[160]; int a_avant, a_prop, pixels; } op;
    image_vals op_avant, op_prop;

    defect px[PX_MAX];          /* liste etalonnee a rendre une fois */
    int npx, px_pret;
};

/* Camera inerte : aucun acces, pour abandonner une operation sans toucher la camera. */
static int inerte_get(void *ctx, cam_ctl c, int *v) { (void)ctx; (void)c; (void)v; return -1; }
static int inerte_set(void *ctx, cam_ctl c, int v) { (void)ctx; (void)c; (void)v; return -1; }
static const cam_ops INERTE = { NULL, inerte_get, inerte_set };

pipeline *pl_new(void)
{
    pipeline *p = (pipeline *)calloc(1, sizeof *p);
    if (!p) return NULL;
    p->dn = dn_new();
    if (!p->dn) { free(p); return NULL; }
    rg_defauts(&p->rg);
    p->zoom = 1;
    p->premiere = 1;
    return p;
}

static void texte(char *dst, size_t cap, const char *src)
{
    snprintf(dst, cap, "%s", src);
}

static int cmd_en_cours(const pipeline *p) { return p->cal_actif || p->prop_actif; }

/* Abandonne l'operation en cours sans toucher la camera. */
static void abandonne(pipeline *p)
{
    if (p->cal_actif) {
        calib_abort(&p->cal, &INERTE);
        p->cal_actif = 0;
        p->op.etat = OP_ECHEC;
        texte(p->op.message, sizeof p->op.message, p->cal.message);
    }
    if (p->prop_actif) {
        prop_abort(&p->prop);
        p->prop_actif = 0;
        p->op.etat = OP_ECHEC;
        texte(p->op.message, sizeof p->op.message, p->prop.message);
    }
}

void pl_free(pipeline *p)
{
    if (!p) return;
    if (p->cal_actif) calib_abort(&p->cal, &INERTE);        /* libere la copie de A */
    dn_free(p->dn);
    free(p);
}

/* ---------- reglages de la camera ---------- */

static int *champ(image_vals *v, int i)
{
    return i == 0 ? &v->auto_bb : i == 1 ? &v->kelvin : i == 2 ? &v->luminosite : &v->contraste;
}

static const cam_ctl CTL_DE[NB_CTL_IMAGE] = { CTL_BB_AUTO, CTL_KELVIN, CTL_LUMINOSITE, CTL_CONTRASTE };

static int lit(const cam_ops *cam, cam_ctl c, int *v)
{
    int i;
    if (!cam || !cam->get) return -1;
    for (i = 0; i < 2; i++)                 /* la premiere lecture apres l'ouverture peut echouer une fois */
        if (cam->get(cam->ctx, c, v) == 0) return 0;
    return -1;
}

/* Regle les controles de v qui different de la camera (ou dont la valeur est inconnue) : auto coupe
   en premier, remis en dernier. */
static void applique(pipeline *p, const cam_ops *cam, const image_vals *v)
{
    int need[NB_CTL_IMAGE], i;
    image_vals voulu = *v;
    if (!cam || !cam->set) return;
    for (i = 0; i < NB_CTL_IMAGE; i++) need[i] = !p->connu[i] || *champ(&p->camera, i) != *champ(&voulu, i);
    /* le kelvin n'est accepte qu'auto coupe : si l'auto change vers 0, on le regle aussi */
    if (!voulu.auto_bb && need[0]) need[1] = 1;
    /* auto 1 : le kelvin se regle auto en vigueur, alors l'auto est reaffirme en dernier */
    if (voulu.auto_bb && need[1]) need[0] = 1;
    {
        static const int ordre_auto0[NB_CTL_IMAGE] = { 0, 1, 2, 3 };
        static const int ordre_auto1[NB_CTL_IMAGE] = { 1, 2, 3, 0 };
        const int *ordre = voulu.auto_bb ? ordre_auto1 : ordre_auto0;
        for (i = 0; i < NB_CTL_IMAGE; i++) {
            int k = ordre[i];
            if (!need[k]) continue;
            if (cam->set(cam->ctx, CTL_DE[k], *champ(&voulu, k)) == 0) {
                *champ(&p->camera, k) = *champ(&voulu, k);
                p->connu[k] = 1;
            }
        }
    }
}

static int camera_ok(const pipeline *p)
{
    int i;
    for (i = 0; i < NB_CTL_IMAGE; i++) if (!p->connu[i]) return 0;
    return 1;
}

static void camera_connue(pipeline *p, const image_vals *v)
{
    int i;
    p->camera = *v;
    p->camera.teinte = 0;                   /* pas une commande de la camera */
    for (i = 0; i < NB_CTL_IMAGE; i++) p->connu[i] = 1;
}

/* 1 si les commandes de la camera different (la teinte n'en est pas une). */
static int camera_differe(const image_vals *a, const image_vals *b)
{
    return a->auto_bb != b->auto_bb || a->kelvin != b->kelvin || a->luminosite != b->luminosite
        || a->contraste != b->contraste;
}

void pl_reglages(pipeline *p, const reglages *r, const cam_ops *cam)
{
    int change;
    if (!p || !r) return;
    change = r->image_gardee && (!p->rg.image_gardee || camera_differe(&p->rg.image, &r->image));
    p->rg = *r;
    if (cam && p->flux && !p->premiere && change) {
        if (p->prop_actif) p->rg_apres_prop = 1;        /* la proposition regle la camera : on attend sa fin */
        else applique(p, cam, &p->rg.image);
    }
}

void pl_defauts(pipeline *p, const defect *d, int n)
{
    if (!p) return;
    if (!d || n < 0) n = 0;
    if (n > PX_MAX) n = PX_MAX;
    if (n) memcpy(p->defs, d, (size_t)n * sizeof *d);
    p->ndefs = n;
    p->zl_ok = 0;
}

/* ---------- flux ---------- */

void pl_debut(pipeline *p, const cam_ops *cam, uint64_t now_ms)
{
    (void)cam; (void)now_ms;                /* la camera n'est pas touchee : le zoom est illisible avant la 1re image */
    if (!p) return;
    abandonne(p);
    dn_reset(p->dn);
    p->flux = 1;
    p->premiere = 1;
    p->images = 0;
    p->format[0] = 0;
    p->zoom_lu = 0;
    p->zoom_essais = 0;
    p->attente = 0;
    p->rg_apres_prop = 0;
    memset(p->connu, 0, sizeof p->connu);   /* la camera est relue a la premiere image */
}

void pl_fin(pipeline *p)
{
    if (!p) return;
    abandonne(p);
    p->attente = 0;
    p->rg_apres_prop = 0;
    p->flux = 0;
}

/* ---------- operations ---------- */

static void debut_op(pipeline *p, const commande *c)
{
    memset(&p->op, 0, sizeof p->op);
    p->op.id = c->id;
    p->op.type = c->type;
    p->op.etat = OP_EN_COURS;
}

/* Termine la proposition : copie son resultat dans l'etat et met a jour les valeurs de camera. */
static void fin_proposition(pipeline *p, const cam_ops *cam)
{
    p->prop_actif = 0;
    p->op.etat = p->prop.etat;
    texte(p->op.message, sizeof p->op.message, p->prop.message);
    p->op.a_avant = p->avant_ok;
    p->op_avant = p->prop.avant;
    p->op.a_prop = p->prop.etat == OP_FINI;
    p->op_prop = p->prop.proposition;
    if (p->prop.etat == OP_FINI) camera_connue(p, &p->prop.proposition);
    else if (p->avant_ok) camera_connue(p, &p->prop.avant);     /* remis par prop_frame */
    if (p->rg_apres_prop) {
        p->rg_apres_prop = 0;
        if (p->rg.image_gardee) applique(p, cam, &p->rg.image);
    }
}

static void execute(pipeline *p, const commande *c, const cam_ops *cam, uint64_t now_ms)
{
    if (!p || !c) return;
    switch (c->type) {
    case CMD_PROPOSER:
        if (cmd_en_cours(p)) return;
        debut_op(p, c);
        prop_begin(&p->prop, cam, now_ms);
        /* l'echec immediat (valeurs illisibles) laisse cur a zero : avant n'a pas ete lu */
        p->avant_ok = !p->prop.termine;      /* termine d'emblee : avant n'a pas pu etre lu */
        p->prop_actif = 1;
        if (p->prop.termine) fin_proposition(p, cam);
        else {
            p->op.a_avant = p->avant_ok;
            p->op_avant = p->prop.avant;
            texte(p->op.message, sizeof p->op.message, "Proposition en cours");
        }
        break;
    case CMD_ETALONNER:
        if (cmd_en_cours(p)) return;
        debut_op(p, c);
        calib_begin(&p->cal, cam, now_ms);
        p->cal_actif = 1;
        texte(p->op.message, sizeof p->op.message, "\xc3\x89talonnage en cours");
        break;
    case CMD_ANNULER:
        if (p->prop_actif) {
            prop_abort(&p->prop);
            if (p->avant_ok) {
                prop_restore(&p->prop.avant, cam);
                camera_connue(p, &p->prop.avant);
            }
            p->prop_actif = 0;
            debut_op(p, c);
            p->op.etat = OP_ECHEC;
            texte(p->op.message, sizeof p->op.message, p->prop.message);
            p->op.a_avant = p->avant_ok;
            p->op_avant = p->prop.avant;
            if (p->rg_apres_prop) {
                p->rg_apres_prop = 0;
                if (p->rg.image_gardee) applique(p, cam, &p->rg.image);
            }
        } else if (!p->cal_actif && p->op.type == CMD_PROPOSER && p->op.etat == OP_FINI && p->op.a_avant) {
            image_vals avant = p->op_avant;
            prop_restore(&avant, cam);
            camera_connue(p, &avant);
            debut_op(p, c);
            p->op.etat = OP_FINI;
            texte(p->op.message, sizeof p->op.message, "R\xc3\xa9glages r\xc3\xa9tablis");
            p->op.a_avant = 1;
            p->op_avant = avant;
        }
        break;
    default:
        break;
    }
}

void pl_commande(pipeline *p, const commande *c, const cam_ops *cam, uint64_t now_ms)
{
    if (!p || !c || !p->flux) return;
    if (p->premiere) {              /* la camera n'a pas ete lue : on attend la premiere image */
        p->cmd_attente = *c;
        p->attente = 1;
        return;
    }
    execute(p, c, cam, now_ms);
}

/* ---------- image ---------- */

static void nomme_format(pipeline *p, const frame *f)
{
    static const char *const noms[] = { "NV12", "YUY2", "UYVY", "RGB32", "AUTRE" };
    int i = (int)f->fmt;
    if (i < 0 || i > 4) i = 4;
    snprintf(p->format, sizeof p->format, "%s %dx%d", noms[i], f->w, f->h);
}

static void essaie_zoom(pipeline *p, const cam_ops *cam)
{
    int v;
    p->zoom_essais++;
    if (cam && cam->get && cam->get(cam->ctx, CTL_ZOOM, &v) == 0) {
        p->zoom = v;
        p->zoom_lu = 1;
    }
}

static void premiere_image(pipeline *p, const cam_ops *cam)
{
    int i, v;
    p->premiere = 0;
    essaie_zoom(p, cam);
    for (i = 0; i < NB_CTL_IMAGE; i++)
        if (lit(cam, CTL_DE[i], &v) == 0) { *champ(&p->camera, i) = v; p->connu[i] = 1; }
    if (p->rg.image_gardee) applique(p, cam, &p->rg.image);
}

/* Liste des defauts au zoom en vigueur, recalculee seulement quand le zoom ou la liste change. */
static void calcule_zoom(pipeline *p)
{
    /* pendant un etalonnage la camera est a zoom 1 */
    int z = p->cal_actif ? 1 : p->zoom;
    if (p->zl_ok && p->zl_zoom == z) return;
    p->nzl = zoom_apply(p->defs, p->ndefs, zoom_scale(z), p->zl);
    p->zl_zoom = z;
    p->zl_ok = 1;
    p->nb_calculs++;
}

static void fin_etalonnage(pipeline *p, op_etat e)
{
    p->cal_actif = 0;
    p->op.etat = e;
    texte(p->op.message, sizeof p->op.message, p->cal.message);
    if (e == OP_FINI) {
        int n = p->cal.n;
        if (n < 0) n = 0;
        if (n > PX_MAX) n = PX_MAX;
        if (n) memcpy(p->defs, p->cal.defauts, (size_t)n * sizeof(defect));
        p->ndefs = n;
        p->zl_ok = 0;
        memcpy(p->px, p->defs, (size_t)n * sizeof(defect));
        p->npx = n;
        p->px_pret = 1;
        p->op.pixels = n;
    }
}

int pl_image(pipeline *p, const frame *f, const cam_ops *cam, uint64_t now_ms)
{
    int change = 0;
    if (!p || !f) return 0;
    p->images++;
    nomme_format(p, f);
    if (p->premiere) {
        premiere_image(p, cam);
        if (p->attente) {           /* la commande recue avant la premiere image part maintenant */
            p->attente = 0;
            execute(p, &p->cmd_attente, cam, now_ms);
            change = 1;
        }
    } else if (!p->zoom_lu && p->zoom_essais < ESSAIS_ZOOM && !p->cal_actif) essaie_zoom(p, cam);

    if (p->cal_actif) {
        op_etat e = calib_frame(&p->cal, f, now_ms, cam);
        if (e != OP_EN_COURS) { fin_etalonnage(p, e); change = 1; }
    }
    if (p->rg.masquage && f->fmt != PF_AUTRE) {
        calcule_zoom(p);
        if (p->nzl > 0) mask_frame(f, p->zl, p->nzl);
    }
    dn_apply(p->dn, f, p->rg.lissage);
    if (p->prop_actif) {
        op_etat e = prop_frame(&p->prop, f, now_ms, cam);
        if (e != OP_EN_COURS) { fin_proposition(p, cam); change = 1; }
    }
    {
        /* teinte en dernier : apres le lissage (son historique ne la recoit pas) et apres la mesure de la
           proposition, qui juge les reglages de la camera sur l'image de la camera */
        frame g = *f;
        te_appliquer(&g, p->rg.image.teinte);
    }
    return change;
}

/* ---------- lecture de l'etat ---------- */

void pl_etat(const pipeline *p, etat *out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (!p) return;
    out->flux = p->flux;
    out->images = p->images;
    texte(out->format, sizeof out->format, p->format);
    out->zoom = p->zoom;
    out->camera_ok = camera_ok(p);
    out->camera = p->camera;
    out->op.id = p->op.id;
    out->op.type = p->op.type;
    out->op.etat = p->op.etat;
    texte(out->op.message, sizeof out->op.message, p->op.message);
    out->op.a_avant = p->op.a_avant;
    out->op.avant = p->op_avant;
    out->op.a_prop = p->op.a_prop;
    out->op.proposition = p->op_prop;
    out->op.pixels = p->op.pixels;
}

int pl_zoom_lu(const pipeline *p) { return p ? p->zoom_lu : 0; }

int pl_prendre_pixels(pipeline *p, defect *out, int max)
{
    int n;
    if (!p || !p->px_pret) return -1;
    n = p->npx < max ? p->npx : max;
    if (n < 0) n = 0;
    if (n && out) memcpy(out, p->px, (size_t)n * sizeof(defect));
    p->px_pret = 0;
    return n;
}

int pl_nb_zoom_calculs(const pipeline *p) { return p ? p->nb_calculs : 0; }
