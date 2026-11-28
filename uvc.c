/* uvc.c - reglages de la Facecam par IKsControl (Windows). */
#include <windows.h>
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4201 4214)   /* en-tetes du SDK : struct ou union anonymes, champs de bits */
#endif
#include <ks.h>
#include <ksmedia.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include <string.h>
#include "uvc.h"

/* Les en-tetes C ne declarent IKsControl que sous certaines conditions (et pas tous de la meme facon) :
   table de l'interface recopiee ici, dans l'ordre COM (IUnknown, puis KsProperty, KsMethod, KsEvent). */
typedef struct uvc_ks uvc_ks;
typedef struct {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(uvc_ks *self, REFIID riid, void **ppv);
    ULONG (STDMETHODCALLTYPE *AddRef)(uvc_ks *self);
    ULONG (STDMETHODCALLTYPE *Release)(uvc_ks *self);
    HRESULT (STDMETHODCALLTYPE *KsProperty)(uvc_ks *self, PKSPROPERTY p, ULONG pl, void *d, ULONG dl, ULONG *ret);
    HRESULT (STDMETHODCALLTYPE *KsMethod)(uvc_ks *self, void *m, ULONG ml, void *d, ULONG dl, ULONG *ret);
    HRESULT (STDMETHODCALLTYPE *KsEvent)(uvc_ks *self, void *e, ULONG el, void *d, ULONG dl, ULONG *ret);
} uvc_ks_vtbl;
struct uvc_ks { const uvc_ks_vtbl *lpVtbl; };

/* Taille validee sur le PC (tache 1) pour la lecture comme pour le reglage. */
_Static_assert(sizeof(KSPROPERTY_VIDEOPROCAMP_S) == 40, "KSPROPERTY_VIDEOPROCAMP_S : 40 octets");
_Static_assert(sizeof(KSPROPERTY_CAMERACONTROL_S) == sizeof(KSPROPERTY_VIDEOPROCAMP_S), "meme disposition");

/* GUID recopies (PROPSETID_VIDCAP_VIDEOPROCAMP et PROPSETID_VIDCAP_CAMERACONTROL) : aucune bibliotheque de GUID
   a lier. */
static const GUID PROCAMP = { 0xC6E13360, 0x30AC, 0x11D0, { 0xA1, 0x8C, 0x00, 0xA0, 0xC9, 0x11, 0x89, 0x56 } };
static const GUID CAMCTRL = { 0xC6E13370, 0x30AC, 0x11D0, { 0xA1, 0x8C, 0x00, 0xA0, 0xC9, 0x11, 0x89, 0x56 } };

#define DRAPEAU_AUTO 0x1UL      /* KSPROPERTY_VIDEOPROCAMP_FLAGS_AUTO = KSPROPERTY_CAMERACONTROL_FLAGS_AUTO */
#define DRAPEAU_MANUEL 0x2UL    /* ..._FLAGS_MANUAL, absolu */

typedef struct {
    const GUID *set;
    ULONG id;
    int drapeau;                /* 1 : la commande est le drapeau auto de la propriete, pas sa valeur */
} ctl_desc;

static const ctl_desc *decrit(cam_ctl c)
{
    static const ctl_desc t[CTL_NB] = {
        { &PROCAMP, KSPROPERTY_VIDEOPROCAMP_WHITEBALANCE, 1 },      /* CTL_BB_AUTO */
        { &PROCAMP, KSPROPERTY_VIDEOPROCAMP_WHITEBALANCE, 0 },      /* CTL_KELVIN */
        { &PROCAMP, KSPROPERTY_VIDEOPROCAMP_BRIGHTNESS, 0 },        /* CTL_LUMINOSITE */
        { &PROCAMP, KSPROPERTY_VIDEOPROCAMP_CONTRAST, 0 },          /* CTL_CONTRASTE */
        { &CAMCTRL, KSPROPERTY_CAMERACONTROL_ZOOM, 0 },             /* CTL_ZOOM */
        { &CAMCTRL, KSPROPERTY_CAMERACONTROL_EXPOSURE, 1 },         /* CTL_EXPO_AUTO */
    };
    if ((int)c < 0 || c >= CTL_NB) return NULL;
    return &t[c];
}

/* Une requete GET ou SET (valeur et drapeaux), refaite une fois si elle echoue. 0 si reussie. */
static int requete(void *ctx, const ctl_desc *d, ULONG type, LONG *valeur, ULONG *drapeaux)
{
    uvc_ks *k = (uvc_ks *)ctx;
    int essai;
    if (!k || !k->lpVtbl || !k->lpVtbl->KsProperty) return -1;
    for (essai = 0; essai < 2; essai++) {
        KSPROPERTY_VIDEOPROCAMP_S p;
        ULONG rendus = 0;
        HRESULT hr;
        memset(&p, 0, sizeof p);
        p.Property.Set = *d->set;
        p.Property.Id = d->id;
        p.Property.Flags = type;
        if (type == KSPROPERTY_TYPE_SET) {
            p.Value = *valeur;
            p.Flags = *drapeaux;
        }
        hr = k->lpVtbl->KsProperty(k, &p.Property, (ULONG)sizeof p, &p, (ULONG)sizeof p, &rendus);
        if (SUCCEEDED(hr)) {
            if (type == KSPROPERTY_TYPE_GET) {
                *valeur = p.Value;
                *drapeaux = p.Flags;
            }
            return 0;
        }
    }
    return -1;
}

static int uvc_get(void *ctx, cam_ctl c, int *v)
{
    const ctl_desc *d = decrit(c);
    LONG valeur = 0;
    ULONG drapeaux = 0;
    if (!d || !v) return -1;
    if (requete(ctx, d, KSPROPERTY_TYPE_GET, &valeur, &drapeaux) != 0) return -1;
    *v = d->drapeau ? ((drapeaux & DRAPEAU_AUTO) ? 1 : 0) : (int)valeur;
    return 0;
}

static int uvc_set(void *ctx, cam_ctl c, int v)
{
    const ctl_desc *d = decrit(c);
    LONG valeur = v;
    ULONG drapeaux = DRAPEAU_MANUEL;
    if (!d) return -1;
    if (d->drapeau) {
        /* le drapeau voyage avec une valeur : celle en vigueur, relue */
        if (requete(ctx, d, KSPROPERTY_TYPE_GET, &valeur, &drapeaux) != 0) return -1;
        drapeaux = v ? DRAPEAU_AUTO : DRAPEAU_MANUEL;
    }
    return requete(ctx, d, KSPROPERTY_TYPE_SET, &valeur, &drapeaux);
}

void uvc_cam_ops(struct IKsControl *ks, cam_ops *out)
{
    if (!out) return;
    out->ctx = ks;
    out->get = uvc_get;
    out->set = uvc_set;
}
