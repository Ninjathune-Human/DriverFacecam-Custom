/* vcamreg.c - declaration et retrait de « Facecam corrigee » (Windows 11). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4201 4214)   /* en-tetes du SDK : struct ou union anonymes, champs de bits */
#endif
#include <mfobjects.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include "facecam.h"
#include "journal.h"
#include "mfsys.h"
#include "vcamreg.h"

/* IMFVirtualCamera (mfvirtualcamera.h du SDK, absent des en-tetes C de MinGW), declaree ici sous d'autres noms :
   un seul chemin de code pour MinGW et MSVC, sans conflit avec le SDK. Elle derive d'IMFAttributes : sa table
   commence par celle d'IMFAttributes (IUnknown compris), dans le meme ordre. Seules les methodes jusqu'a Remove
   sont appelees, la table s'arrete donc la (GetMediaSource, SendCameraProperty... suivent dans le SDK). */
typedef struct vc_camera vc_camera;
typedef struct {
    IMFAttributesVtbl attributs;
    HRESULT (STDMETHODCALLTYPE *AddDeviceSourceInfo)(vc_camera *This, LPCWSTR info);
    HRESULT (STDMETHODCALLTYPE *AddProperty)(vc_camera *This, const void *cle, ULONG type, const BYTE *donnees,
                                             ULONG taille);
    HRESULT (STDMETHODCALLTYPE *AddRegistryEntry)(vc_camera *This, LPCWSTR nom, LPCWSTR sous_cle, DWORD type,
                                                  const BYTE *donnees, ULONG taille);
    HRESULT (STDMETHODCALLTYPE *Start)(vc_camera *This, IMFAsyncCallback *rappel);
    HRESULT (STDMETHODCALLTYPE *Stop)(vc_camera *This);
    HRESULT (STDMETHODCALLTYPE *Remove)(vc_camera *This);
} vc_camera_vtbl;
struct vc_camera {
    const vc_camera_vtbl *lpVtbl;
};

/* Enumerations du SDK (MFVirtualCameraType, MFVirtualCameraLifetime, MFVirtualCameraAccess), passees en int */
#define VC_TYPE_LOGICIEL 0          /* MFVirtualCameraType_SoftwareCameraSource */
#define VC_DUREE_SYSTEME 1          /* MFVirtualCameraLifetime_System */
#define VC_ACCES_UTILISATEUR 0      /* MFVirtualCameraAccess_CurrentUser */

typedef HRESULT (STDAPICALLTYPE *fn_creer)(int type, int duree, int acces, LPCWSTR nom, LPCWSTR source,
                                           const GUID *categories, ULONG n, vc_camera **cam);
typedef void (*fn_generique)(void);

/* Attribut maison : lien symbolique de la Facecam, lu par le module (meme valeur que vcam_decls.h) */
static const GUID VC_FACECAM_SYMLINK = {0x8b1e4d72, 0x3c6a, 0x4f19, {0xa8, 0x2d, 0x5e, 0x97, 0x10, 0xc4, 0x6b, 0x3e}};

#define LIEN_MAX 512

static void release(vc_camera *c)
{
    c->lpVtbl->attributs.Release((IMFAttributes *)c);
}

static HRESULT creer(const wchar_t *clsid, vc_camera **cam)
{
    const fn_creer f = (fn_creer)(fn_generique)mfs_fonction(L"mfsensorgroup.dll", "MFCreateVirtualCamera");
    *cam = NULL;
    if (!f) {
        jr_ecrire("appli", "caméra virtuelle : MFCreateVirtualCamera introuvable (Windows 11 requis)");
        return E_NOTIMPL;
    }
    return f(VC_TYPE_LOGICIEL, VC_DUREE_SYSTEME, VC_ACCES_UTILISATEUR, VC_NOM, clsid, NULL, 0, cam);
}

HRESULT vc_declarer(void)
{
    wchar_t lien[LIEN_MAX];
    char u8[LIEN_MAX * 3];
    vc_camera *c = NULL;
    HRESULT hr;
    if (fc_lien(lien, LIEN_MAX) != 0) {
        jr_ecrire("appli", "caméra virtuelle : Facecam (VID 0FD9, PID 0078) introuvable, pas de déclaration");
        return S_FALSE;
    }
    if (WideCharToMultiByte(CP_UTF8, 0, lien, -1, u8, (int)sizeof u8, NULL, NULL) <= 0) u8[0] = 0;
    hr = mfs_demarrer();
    if (FAILED(hr)) {
        jr_ecrire("appli", "caméra virtuelle : Media Foundation indisponible (0x%08lx)", (unsigned long)hr);
        return hr;
    }
    hr = creer(VC_CLSID, &c);
    if (SUCCEEDED(hr)) {
        hr = c->lpVtbl->attributs.SetString((IMFAttributes *)c, &VC_FACECAM_SYMLINK, lien);
        if (SUCCEEDED(hr)) hr = c->lpVtbl->AddDeviceSourceInfo(c, lien);
        if (SUCCEEDED(hr)) hr = c->lpVtbl->Start(c, NULL);
        release(c);
    }
    mfs_arreter();
    if (FAILED(hr)) jr_ecrire("appli", "caméra virtuelle : échec de la déclaration (0x%08lx)", (unsigned long)hr);
    else jr_ecrire("appli", "caméra virtuelle : « Facecam corrigée » déclarée sur %s", u8);
    return FAILED(hr) ? hr : S_OK;
}

HRESULT vc_retirer(const wchar_t *clsid)
{
    vc_camera *c = NULL;
    HRESULT hr;
    char u8[64];
    if (!clsid) return E_INVALIDARG;
    if (WideCharToMultiByte(CP_UTF8, 0, clsid, -1, u8, (int)sizeof u8, NULL, NULL) <= 0) u8[0] = 0;
    hr = mfs_demarrer();
    if (FAILED(hr)) return hr;
    hr = creer(clsid, &c);
    if (SUCCEEDED(hr)) {
        hr = c->lpVtbl->Remove(c);
        release(c);
    }
    mfs_arreter();
    jr_ecrire("appli", "caméra virtuelle %s : retrait 0x%08lx", u8, (unsigned long)hr);
    return hr;
}
