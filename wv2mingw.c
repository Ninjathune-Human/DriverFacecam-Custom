/* wv2mingw.c - CreateCoreWebView2EnvironmentWithOptions pour la construction MinGW seulement (Windows).

   La CI (MSVC, build.cmd) lie WebView2LoaderStatic.lib du SDK WebView2. Cette bibliotheque n'existe pas pour
   MinGW : ce fichier fait ce que fait le chargeur, comme l'implementation integree de webview/webview (licence
   MIT, core/include/webview/detail/platform/windows/webview2/loader.hh) : le runtime WebView2 installe est
   trouve dans la cle EdgeUpdate du canal stable (machine, puis utilisateur), puis EmbeddedBrowserWebView.dll est
   chargee depuis son dossier et CreateWebViewEnvironmentWithOptionsInternal appelee. Aucune DLL n'est cherchee
   a cote de l'exe. Sous MSVC, ce fichier ne contient rien. */
#if defined(__MINGW32__)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <wchar.h>
#include "WebView2.h"

#define CLE_CANAL L"SOFTWARE\\Microsoft\\EdgeUpdate\\ClientState\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}"
#define API_MIN 1150UL          /* version d'API minimale du runtime (3e nombre), comme webview/webview */

typedef HRESULT (STDMETHODCALLTYPE *fn_interne)(BOOL verifier_instance, int type_runtime, PCWSTR donnees,
                                                ICoreWebView2EnvironmentOptions *options,
                                                ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *fini);
typedef void (*fn_generique)(void);

/* Dossier du runtime (valeur EBWebView, « ...\EdgeWebView\Application\143.0.3650.58 »). 0, ou -1. */
static int dossier_runtime(HKEY racine, wchar_t *out, DWORD cap)
{
    DWORD n = cap * (DWORD)sizeof(wchar_t);
    const wchar_t *v;
    unsigned long api = 0;
    if (RegGetValueW(racine, CLE_CANAL, L"EBWebView", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY, NULL, out, &n)
        != ERROR_SUCCESS || !out[0])
        return -1;
    /* version : dernier element du chemin, 3e nombre */
    v = wcsrchr(out, L'\\');
    v = v ? v + 1 : out;
    v = wcschr(v, L'.');
    if (v) v = wcschr(v + 1, L'.');
    if (v) api = wcstoul(v + 1, NULL, 10);
    return api >= API_MIN ? 0 : -1;
}

HRESULT STDMETHODCALLTYPE CreateCoreWebView2EnvironmentWithOptions(
    PCWSTR browserExecutableFolder, PCWSTR userDataFolder, ICoreWebView2EnvironmentOptions *environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *environmentCreatedHandler)
{
    wchar_t dir[MAX_PATH], dll[MAX_PATH + 64];
    HMODULE m;
    fn_interne f;
    size_t n;
    if (browserExecutableFolder || !environmentCreatedHandler) return E_INVALIDARG;     /* runtime installe seulement */
    if (dossier_runtime(HKEY_LOCAL_MACHINE, dir, MAX_PATH) != 0 && dossier_runtime(HKEY_CURRENT_USER, dir, MAX_PATH) != 0)
        return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    n = wcslen(dir);
    if (n && (dir[n - 1] == L'\\' || dir[n - 1] == L'/')) dir[n - 1] = 0;
    if (swprintf(dll, MAX_PATH + 64, L"%ls\\EBWebView\\x64\\EmbeddedBrowserWebView.dll", dir) < 0)
        return E_FAIL;
    m = LoadLibraryExW(dll, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return HRESULT_FROM_WIN32(GetLastError());
    f = (fn_interne)(fn_generique)GetProcAddress(m, "CreateWebViewEnvironmentWithOptionsInternal");
    if (!f) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    return f(TRUE, 0 /* runtime installe */, userDataFolder, environmentOptions, environmentCreatedHandler);
}
#else
typedef int dfc_wv2mingw_vide;      /* unite de compilation non vide (C11) */
#endif
