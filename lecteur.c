/* lecteur.c - lecture de « Facecam corrigee » par la fenetre, images jetees (Windows). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4201 4214)   /* en-tetes du SDK : struct ou union anonymes, champs de bits */
#endif
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include <string.h>
#include <wchar.h>
#include "journal.h"
#include "lecteur.h"
#include "mfsys.h"
#include "vcamreg.h"

#define ORIGINE "appli"
#define LARGEUR 1920
#define HAUTEUR 1080
#define FLUX ((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM)

typedef HRESULT (WINAPI *fn_lecteur)(IMFMediaSource *src, IMFAttributes *a, IMFSourceReader **r);
typedef void (*fn_generique)(void);

static HANDLE g_fil;
static volatile LONG g_stop;
static SRWLOCK g_verrou = SRWLOCK_INIT;     /* protege g_src entre le fil et lec_fermer */
static IMFMediaSource *g_src;

/* Source de la camera virtuelle (nom VC_NOM), activee. */
static HRESULT source_virtuelle(IMFMediaSource **src)
{
    IMFAttributes *a = NULL;
    IMFActivate **devs = NULL;
    UINT32 n = 0, i;
    HRESULT hr;
    *src = NULL;
    hr = mfs_attributs(&a, 1);
    if (SUCCEEDED(hr))
        hr = a->lpVtbl->SetGUID(a, &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    if (SUCCEEDED(hr)) hr = mfs_sources(a, &devs, &n);
    if (a) a->lpVtbl->Release(a);
    if (FAILED(hr)) return hr;
    hr = MF_E_NOT_FOUND;
    for (i = 0; i < n; i++) {
        wchar_t *nom = NULL;
        UINT32 c = 0;
        if (!*src && SUCCEEDED(devs[i]->lpVtbl->GetAllocatedString(devs[i], &MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME,
                                                                   &nom, &c))
            && nom && wcscmp(nom, VC_NOM) == 0)
            hr = devs[i]->lpVtbl->ActivateObject(devs[i], &IID_IMFMediaSource, (void **)src);
        CoTaskMemFree(nom);
        devs[i]->lpVtbl->Release(devs[i]);
    }
    CoTaskMemFree(devs);
    if (FAILED(hr) && *src) {
        (*src)->lpVtbl->Release(*src);
        *src = NULL;
    }
    return hr;
}

/* Premier type natif 1920 x 1080 non compresse ; le type par defaut s'il n'y en a pas. 1 si choisi. */
static int choisir_type(IMFSourceReader *r)
{
    DWORD i;
    for (i = 0;; i++) {
        IMFMediaType *t = NULL;
        GUID sub;
        UINT64 taille = 0;
        int pris = 0;
        if (FAILED(r->lpVtbl->GetNativeMediaType(r, FLUX, i, &t))) return 0;
        if (SUCCEEDED(t->lpVtbl->GetGUID(t, &MF_MT_SUBTYPE, &sub))
            && SUCCEEDED(t->lpVtbl->GetUINT64(t, &MF_MT_FRAME_SIZE, &taille))
            && (UINT32)(taille >> 32) == LARGEUR && (UINT32)taille == HAUTEUR
            && (IsEqualGUID(&sub, &MFVideoFormat_NV12) || IsEqualGUID(&sub, &MFVideoFormat_YUY2)
                || IsEqualGUID(&sub, &MFVideoFormat_UYVY) || IsEqualGUID(&sub, &MFVideoFormat_RGB32)))
            pris = SUCCEEDED(r->lpVtbl->SetCurrentMediaType(r, FLUX, NULL, t));
        t->lpVtbl->Release(t);
        if (pris) return 1;
    }
}

static DWORD WINAPI lire(LPVOID arg)
{
    const HRESULT hc = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    const HRESULT hm = mfs_demarrer();
    const fn_lecteur creer = (fn_lecteur)(fn_generique)mfs_fonction(L"mfreadwrite.dll",
                                                                    "MFCreateSourceReaderFromMediaSource");
    IMFMediaSource *src = NULL;
    IMFSourceReader *r = NULL;
    long long images = 0;
    HRESULT hr = FAILED(hm) ? hm : creer ? S_OK : E_NOTIMPL;
    (void)arg;
    if (SUCCEEDED(hr)) hr = source_virtuelle(&src);
    if (SUCCEEDED(hr)) {
        AcquireSRWLockExclusive(&g_verrou);
        g_src = src;
        ReleaseSRWLockExclusive(&g_verrou);
        hr = creer(src, NULL, &r);
    }
    if (SUCCEEDED(hr)) {
        if (!choisir_type(r)) jr_ecrire(ORIGINE, "lecteur : pas de type 1920 x 1080, type par défaut");
        jr_ecrire(ORIGINE, "lecteur : Facecam corrigée ouverte");
        while (!g_stop) {
            DWORD idx = 0, flags = 0;
            LONGLONG ts = 0;
            IMFSample *s = NULL;
            hr = r->lpVtbl->ReadSample(r, FLUX, 0, &idx, &flags, &ts, &s);
            if (s) {
                images++;
                s->lpVtbl->Release(s);
            }
            if (FAILED(hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))) break;
        }
        jr_ecrire(ORIGINE, "lecteur : fermé après %lld images (0x%08lx)", images, (unsigned long)hr);
    } else jr_ecrire(ORIGINE, "lecteur : Facecam corrigée impossible à ouvrir (0x%08lx)", (unsigned long)hr);
    if (r) r->lpVtbl->Release(r);
    AcquireSRWLockExclusive(&g_verrou);
    g_src = NULL;
    ReleaseSRWLockExclusive(&g_verrou);
    if (src) {
        src->lpVtbl->Shutdown(src);
        src->lpVtbl->Release(src);
    }
    if (SUCCEEDED(hm)) mfs_arreter();
    if (SUCCEEDED(hc)) CoUninitialize();
    return 0;
}

int lec_ouvert(void)
{
    return g_fil && WaitForSingleObject(g_fil, 0) == WAIT_TIMEOUT;
}

int lec_ouvrir(void)
{
    if (lec_ouvert()) {
        /* fil laisse en route par lec_fermer (lecture bloquee) : pas de nouveau lecteur tant qu'il n'a pas fini */
        if (g_stop) {
            jr_ecrire(ORIGINE, "lecteur : l'ancien fil ne s'est pas arrêté, ouverture impossible");
            return -1;
        }
        return 0;
    }
    if (g_fil) {
        CloseHandle(g_fil);
        g_fil = NULL;
    }
    InterlockedExchange(&g_stop, 0);
    g_fil = CreateThread(NULL, 0, lire, NULL, 0, NULL);
    if (!g_fil) {
        jr_ecrire(ORIGINE, "lecteur : fil impossible à créer (erreur %lu)", (unsigned long)GetLastError());
        return -1;
    }
    return 0;
}

void lec_fermer(void)
{
    if (!g_fil) return;
    InterlockedExchange(&g_stop, 1);
    /* ReadSample rend une image toutes les 16 a 33 ms ; si la camera ne donne plus rien, l'arret de la source
       debloque la lecture */
    if (WaitForSingleObject(g_fil, 2000) == WAIT_TIMEOUT) {
        AcquireSRWLockExclusive(&g_verrou);
        if (g_src) g_src->lpVtbl->Shutdown(g_src);
        ReleaseSRWLockExclusive(&g_verrou);
        if (WaitForSingleObject(g_fil, 3000) == WAIT_TIMEOUT) {
            jr_ecrire(ORIGINE, "lecteur : le fil ne s'arrête pas, laissé en route");
            return;
        }
    }
    CloseHandle(g_fil);
    g_fil = NULL;
}
