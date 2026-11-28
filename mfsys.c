/* mfsys.c - fonctions Media Foundation chargees depuis System32 (Windows). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4201 4214)
#endif
#include <mfapi.h>
#include <mfidl.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include "mfsys.h"

typedef HRESULT (WINAPI *fn_startup)(ULONG version, DWORD flags);
typedef HRESULT (WINAPI *fn_shutdown)(void);
typedef HRESULT (WINAPI *fn_attributs)(IMFAttributes **a, UINT32 n);
typedef HRESULT (WINAPI *fn_sources)(IMFAttributes *a, IMFActivate ***devs, UINT32 *n);
typedef void (*fn_generique)(void);

FARPROC mfs_fonction(const wchar_t *dll, const char *nom)
{
    HMODULE m = LoadLibraryExW(dll, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return m ? GetProcAddress(m, nom) : NULL;
}

HRESULT mfs_demarrer(void)
{
    const fn_startup f = (fn_startup)(fn_generique)mfs_fonction(L"mfplat.dll", "MFStartup");
    return f ? f(MF_VERSION, MFSTARTUP_FULL) : E_NOTIMPL;
}

void mfs_arreter(void)
{
    const fn_shutdown f = (fn_shutdown)(fn_generique)mfs_fonction(L"mfplat.dll", "MFShutdown");
    if (f) f();
}

HRESULT mfs_attributs(IMFAttributes **a, UINT32 n)
{
    const fn_attributs f = (fn_attributs)(fn_generique)mfs_fonction(L"mfplat.dll", "MFCreateAttributes");
    if (a) *a = NULL;
    return f ? f(a, n) : E_NOTIMPL;
}

HRESULT mfs_sources(IMFAttributes *a, IMFActivate ***devs, UINT32 *n)
{
    const fn_sources f = (fn_sources)(fn_generique)mfs_fonction(L"mf.dll", "MFEnumDeviceSources");
    if (devs) *devs = NULL;
    if (n) *n = 0;
    return f ? f(a, devs, n) : E_NOTIMPL;
}
