/* facecam.c - la vraie Facecam : presence, identifiant d'instance, lien symbolique (Windows). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4201 4214)   /* en-tetes du SDK : struct ou union anonymes, champs de bits */
#endif
#include <setupapi.h>
#include <mfidl.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include <string.h>
#include "facecam.h"
#include "instpur.h"
#include "mfsys.h"

#define ID_MAX 512

typedef int (*filtre)(const wchar_t *id, int arg);

static int filtre_facecam(const wchar_t *id, int arg)
{
    (void)arg;
    return ip_id_facecam(id);
}

static int filtre_camera(const wchar_t *id, int usb2)
{
    return ip_id_camera(id, usb2);
}

/* Premier peripherique present enumere par USB dont l'identifiant passe le filtre, copie dans id (si id).
   0 si trouve, -1 sinon. */
static int cherche(filtre f, int arg, wchar_t *id, size_t cap)
{
    HDEVINFO h = SetupDiGetClassDevsW(NULL, L"USB", NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    SP_DEVINFO_DATA d;
    wchar_t buf[ID_MAX];
    DWORD i;
    int rc = -1;
    if (h == INVALID_HANDLE_VALUE) return -1;
    for (i = 0; rc != 0; i++) {
        memset(&d, 0, sizeof d);
        d.cbSize = sizeof d;
        if (!SetupDiEnumDeviceInfo(h, i, &d)) break;
        if (!SetupDiGetDeviceInstanceIdW(h, &d, buf, ID_MAX, NULL)) continue;
        if (!f(buf, arg)) continue;
        if (id) {
            const size_t n = wcslen(buf);
            if (n + 1 > cap) continue;
            memcpy(id, buf, (n + 1) * sizeof(wchar_t));
        }
        rc = 0;
    }
    SetupDiDestroyDeviceInfoList(h);
    return rc;
}

int fc_presente(void)
{
    return cherche(filtre_facecam, 0, NULL, 0) == 0;
}

int fc_instance(wchar_t *id, size_t cap)
{
    wchar_t lien[ID_MAX];
    if (!id || cap == 0) return -1;
    id[0] = 0;
    if (cherche(filtre_camera, 0, id, cap) == 0 || cherche(filtre_camera, 1, id, cap) == 0) return 0;
    /* secours : l'identifiant tire du lien symbolique, comme l'essai (verifie sur le PC) */
    if (fc_lien(lien, ID_MAX) == 0 && ip_instance_depuis_lien(lien, id, cap) == 0) return 0;
    id[0] = 0;
    return -1;
}

int fc_lien(wchar_t *lien, size_t cap)
{
    IMFAttributes *a = NULL;
    IMFActivate **devs = NULL;
    UINT32 n = 0, i;
    int rc = -1;
    if (!lien || cap == 0) return -1;
    lien[0] = 0;
    if (FAILED(mfs_demarrer())) return -1;
    if (SUCCEEDED(mfs_attributs(&a, 1))) {
        if (SUCCEEDED(a->lpVtbl->SetGUID(a, &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                                         &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID))
            && SUCCEEDED(mfs_sources(a, &devs, &n))) {
            for (i = 0; i < n; i++) {
                wchar_t *lk = NULL;
                UINT32 c = 0;
                if (rc != 0
                    && SUCCEEDED(devs[i]->lpVtbl->GetAllocatedString(
                           devs[i], &MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &lk, &c))
                    && lk && ip_lien_facecam(lk) && (size_t)c + 1 <= cap) {
                    memcpy(lien, lk, ((size_t)c + 1) * sizeof(wchar_t));
                    rc = 0;
                }
                CoTaskMemFree(lk);
                devs[i]->lpVtbl->Release(devs[i]);
            }
            CoTaskMemFree(devs);
        }
        a->lpVtbl->Release(a);
    }
    mfs_arreter();
    return rc;
}
