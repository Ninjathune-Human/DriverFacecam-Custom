/* ui.c - hote WebView2 en C (COBJMACROS, gestionnaires COM ecrits a la main). Copie de DriverSD-Neo : titre,
   taille, dossier de donnees de WebView2 et rappel a la fermeture. */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4201 4214 4115)
#endif
#include "WebView2.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include "journal.h"
#include "ui.h"
#include "winutil.h"

/* IID locaux (WebView2.h ne fournit que des declarations en C). SDK 1.0.3650.58. */
static const IID IID_File = { 0xf2c19559, 0x6bc1, 0x4583, { 0xa7, 0x57, 0x90, 0x02, 0x1b, 0xe9, 0xaf, 0xec } };
static const IID IID_MsgArgs2 = { 0x06fc7ab7, 0xc90c, 0x4297, { 0x93, 0x89, 0x33, 0xca, 0x01, 0xcf, 0x6d, 0x5e } };
static const IID IID_Controller2 = { 0xc979903e, 0xd4ca, 0x4228, { 0x92, 0xeb, 0x47, 0xee, 0x3f, 0xa9, 0x6e, 0xab } };
static const IID IID_EnvDone = { 0x4e8a3389, 0xc9d8, 0x4bd2, { 0xb6, 0xb5, 0x12, 0x4f, 0xee, 0x6c, 0xc1, 0x4d } };
static const IID IID_CtlDone = { 0x6c4819f3, 0xc9b7, 0x4260, { 0x81, 0x27, 0xc9, 0xf5, 0xbd, 0xe7, 0xf6, 0x8c } };
static const IID IID_MsgHandler = { 0x57213f19, 0x00e6, 0x49fa, { 0x8e, 0x07, 0x89, 0x8e, 0xa0, 0x1e, 0xcb, 0xd2 } };

static HWND g_hwnd;
static HINSTANCE g_inst;
static ui_msg_fn g_on_msg;
static void (*g_on_close)(void);
static ICoreWebView2Environment *g_env;
static ICoreWebView2Controller *g_ctl;
static ICoreWebView2 *g_wv;
static EventRegistrationToken g_tok;

/* Barre de titre sombre (DwmSetWindowAttribute). dwmapi.dll n'est pas une KnownDLL : chargee depuis System32,
   jamais importee (l'installeur tourne depuis le dossier de telechargement). */
typedef HRESULT (WINAPI *fn_dwm_attribut)(HWND h, DWORD attr, LPCVOID val, DWORD n);
typedef void (*fn_generique)(void);

static void titre_sombre(HWND h, BOOL sombre)
{
    HMODULE m = LoadLibraryExW(L"dwmapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    fn_dwm_attribut f = m ? (fn_dwm_attribut)(fn_generique)GetProcAddress(m, "DwmSetWindowAttribute") : NULL;
    if (f) f(h, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &sombre, sizeof sombre);
}

static int dark_mode(void)
{
    DWORD v = 1, n = sizeof v;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &v, &n);
    return v == 0;
}

/* ---------- echecs ---------- */

#define MSG_RUNTIME L"La fen\x00EAtre de r\x00E9glage a besoin du runtime Microsoft Edge WebView2, " \
                    L"absent de ce PC.\n\nT\x00E9l\x00E9" L"charge-le ici :\n" \
                    L"https://developer.microsoft.com/microsoft-edge/webview2/"

/* Creation asynchrone de WebView2 ratee : journal, message, puis fermeture de la fenetre. */
static void echec_webview(const char *etape, HRESULT hr)
{
    wchar_t m[256];
    jr_ecrire("appli", "fenêtre : WebView2, %s impossible (0x%08lx)", etape, (unsigned long)hr);
    swprintf(m, 256, L"La page de r\x00E9glage n'a pas pu s'afficher (WebView2, code 0x%08lx).\n\n"
                     L"D\x00E9tails dans C:\\ProgramData\\DriverFacecam\\reglages\\journal-fenetre.log.",
             (unsigned long)hr);
    MessageBoxW(g_hwnd, m, L"DriverFacecam", MB_OK | MB_ICONERROR);
    if (g_hwnd) DestroyWindow(g_hwnd);
}

/* ---------- page ---------- */

static wchar_t *load_page(void)
{
    HRSRC r = FindResourceW(g_inst, MAKEINTRESOURCEW(UI_HTML_RESOURCE), (LPCWSTR)RT_RCDATA);
    HGLOBAL h = r ? LoadResource(g_inst, r) : NULL;
    const char *data = h ? (const char *)LockResource(h) : NULL;
    DWORD size = r ? SizeofResource(g_inst, r) : 0;
    char *copy;
    wchar_t *w;
    if (!data || !size) return NULL;
    copy = (char *)malloc(size + 1);
    if (!copy) return NULL;
    memcpy(copy, data, size);
    copy[size] = 0;
    w = u8_to_w(copy);
    free(copy);
    return w;
}

/* ---------- gestionnaire : message de la page ---------- */

static HRESULT STDMETHODCALLTYPE msg_qi(ICoreWebView2WebMessageReceivedEventHandler *This, REFIID riid, void **ppv)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_MsgHandler)) { *ppv = This; return S_OK; }
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE msg_addref(ICoreWebView2WebMessageReceivedEventHandler *This) { (void)This; return 1; }
static ULONG STDMETHODCALLTYPE msg_release(ICoreWebView2WebMessageReceivedEventHandler *This) { (void)This; return 1; }

static HRESULT STDMETHODCALLTYPE msg_invoke(ICoreWebView2WebMessageReceivedEventHandler *This, ICoreWebView2 *sender,
                                            ICoreWebView2WebMessageReceivedEventArgs *args)
{
    LPWSTR json = NULL;
    ICoreWebView2WebMessageReceivedEventArgs2 *a2 = NULL;
    wchar_t *files[8];
    int nfiles = 0, i;
    char *u;
    (void)This;
    (void)sender;
    if (FAILED(ICoreWebView2WebMessageReceivedEventArgs_get_WebMessageAsJson(args, &json)) || !json) return S_OK;
    if (SUCCEEDED(ICoreWebView2WebMessageReceivedEventArgs_QueryInterface(args, &IID_MsgArgs2, (void **)&a2))) {
        ICoreWebView2ObjectCollectionView *coll = NULL;
        if (SUCCEEDED(ICoreWebView2WebMessageReceivedEventArgs2_get_AdditionalObjects(a2, &coll)) && coll) {
            UINT32 n = 0, k;
            ICoreWebView2ObjectCollectionView_get_Count(coll, &n);
            for (k = 0; k < n && nfiles < 8; k++) {
                IUnknown *obj = NULL;
                ICoreWebView2File *f = NULL;
                if (FAILED(ICoreWebView2ObjectCollectionView_GetValueAtIndex(coll, k, &obj)) || !obj) continue;
                if (SUCCEEDED(IUnknown_QueryInterface(obj, &IID_File, (void **)&f)) && f) {
                    LPWSTR path = NULL;
                    if (SUCCEEDED(ICoreWebView2File_get_Path(f, &path)) && path) {
                        files[nfiles] = _wcsdup(path);
                        if (files[nfiles]) nfiles++;
                        CoTaskMemFree(path);
                    }
                    ICoreWebView2File_Release(f);
                }
                IUnknown_Release(obj);
            }
            ICoreWebView2ObjectCollectionView_Release(coll);
        }
        ICoreWebView2WebMessageReceivedEventArgs2_Release(a2);
    }
    u = w_to_u8(json);
    CoTaskMemFree(json);
    if (u && g_on_msg) g_on_msg(u, files, nfiles);
    free(u);
    for (i = 0; i < nfiles; i++) free(files[i]);
    return S_OK;
}

static ICoreWebView2WebMessageReceivedEventHandlerVtbl msg_vtbl = { msg_qi, msg_addref, msg_release, msg_invoke };
static ICoreWebView2WebMessageReceivedEventHandler msg_handler = { &msg_vtbl };

/* ---------- gestionnaire : controleur cree ---------- */

static void fit(void)
{
    RECT r;
    if (!g_ctl || !g_hwnd) return;
    GetClientRect(g_hwnd, &r);
    ICoreWebView2Controller_put_Bounds(g_ctl, r);
}

static HRESULT STDMETHODCALLTYPE ctl_qi(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *This, REFIID riid, void **ppv)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_CtlDone)) { *ppv = This; return S_OK; }
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE ctl_addref(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *This) { (void)This; return 1; }
static ULONG STDMETHODCALLTYPE ctl_release(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *This) { (void)This; return 1; }

static HRESULT STDMETHODCALLTYPE ctl_invoke(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *This, HRESULT hr,
                                            ICoreWebView2Controller *ctl)
{
    ICoreWebView2Settings *st = NULL;
    ICoreWebView2Controller2 *c2 = NULL;
    wchar_t *page;
    int devtools = GetEnvironmentVariableW(L"DFC_DEVTOOLS", NULL, 0) > 0;
    (void)This;
    if (!g_hwnd) return S_OK;
    if (FAILED(hr) || !ctl) {
        echec_webview("création du contrôleur", FAILED(hr) ? hr : E_POINTER);
        return S_OK;
    }
    g_ctl = ctl;
    ICoreWebView2Controller_AddRef(g_ctl);
    if (SUCCEEDED(ICoreWebView2Controller_QueryInterface(g_ctl, &IID_Controller2, (void **)&c2)) && c2) {
        COREWEBVIEW2_COLOR bg;
        int dark = dark_mode();
        bg.A = 255;
        bg.R = (BYTE)(dark ? 0x1B : 0xF2);
        bg.G = (BYTE)(dark ? 0x1B : 0xF1);
        bg.B = (BYTE)(dark ? 0x1A : 0xEE);
        ICoreWebView2Controller2_put_DefaultBackgroundColor(c2, bg);
        ICoreWebView2Controller2_Release(c2);
    }
    hr = ICoreWebView2Controller_get_CoreWebView2(g_ctl, &g_wv);
    if (!g_wv) {
        echec_webview("accès à la vue", FAILED(hr) ? hr : E_POINTER);
        return S_OK;
    }
    if (SUCCEEDED(ICoreWebView2_get_Settings(g_wv, &st)) && st) {
        ICoreWebView2Settings_put_AreDefaultContextMenusEnabled(st, devtools);
        ICoreWebView2Settings_put_AreDevToolsEnabled(st, devtools);
        ICoreWebView2Settings_put_IsStatusBarEnabled(st, FALSE);
        ICoreWebView2Settings_put_IsZoomControlEnabled(st, FALSE);
        ICoreWebView2Settings_Release(st);
    }
    ICoreWebView2_add_WebMessageReceived(g_wv, &msg_handler, &g_tok);
    fit();
    ICoreWebView2Controller_put_IsVisible(g_ctl, TRUE);
    page = load_page();
    if (page) {
        ICoreWebView2_NavigateToString(g_wv, page);
        free(page);
    }
    return S_OK;
}

static ICoreWebView2CreateCoreWebView2ControllerCompletedHandlerVtbl ctl_vtbl = { ctl_qi, ctl_addref, ctl_release, ctl_invoke };
static ICoreWebView2CreateCoreWebView2ControllerCompletedHandler ctl_handler = { &ctl_vtbl };

/* ---------- gestionnaire : environnement cree ---------- */

static HRESULT STDMETHODCALLTYPE env_qi(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *This, REFIID riid, void **ppv)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_EnvDone)) { *ppv = This; return S_OK; }
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE env_addref(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *This) { (void)This; return 1; }
static ULONG STDMETHODCALLTYPE env_release(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *This) { (void)This; return 1; }

static HRESULT STDMETHODCALLTYPE env_invoke(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *This, HRESULT hr,
                                            ICoreWebView2Environment *env)
{
    (void)This;
    if (!g_hwnd) return S_OK;
    if (FAILED(hr) || !env) {
        echec_webview("création de l'environnement", FAILED(hr) ? hr : E_POINTER);
        return S_OK;
    }
    g_env = env;
    ICoreWebView2Environment_AddRef(g_env);
    hr = ICoreWebView2Environment_CreateCoreWebView2Controller(g_env, g_hwnd, &ctl_handler);
    if (FAILED(hr)) echec_webview("création du contrôleur", hr);
    return S_OK;
}

static ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandlerVtbl env_vtbl = { env_qi, env_addref, env_release, env_invoke };
static ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler env_handler = { &env_vtbl };

/* ---------- fenetre ---------- */

static void release_all(void)
{
    if (g_wv) {
        ICoreWebView2_remove_WebMessageReceived(g_wv, g_tok);
        ICoreWebView2_Release(g_wv);
        g_wv = NULL;
    }
    if (g_ctl) {
        ICoreWebView2Controller_Close(g_ctl);
        ICoreWebView2Controller_Release(g_ctl);
        g_ctl = NULL;
    }
    if (g_env) {
        ICoreWebView2Environment_Release(g_env);
        g_env = NULL;
    }
}

static LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SIZE:
        fit();
        return 0;
    case WM_MOVE:
    case WM_MOVING:                     /* listes deroulantes de la page a la bonne place apres un deplacement */
        if (g_ctl) ICoreWebView2Controller_NotifyParentWindowPositionChanged(g_ctl);
        break;
    case WM_GETMINMAXINFO: {
        UINT dpi = GetDpiForWindow(h);
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = MulDiv(420, (int)dpi, 96);
        mm->ptMinTrackSize.y = MulDiv(560, (int)dpi, 96);
        return 0;
    }
    case WM_DESTROY:
        release_all();
        g_hwnd = NULL;
        if (g_on_close) g_on_close();   /* l'appli residente continue */
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int ui_open(HINSTANCE inst, ui_msg_fn on_msg, void (*on_close)(void))
{
    WNDCLASSEXW wc;
    wchar_t cache[MAX_PATH];
    PWSTR local = NULL;
    UINT dpi = GetDpiForSystem();
    BOOL dark;
    HRESULT hr;
    if (g_hwnd) {
        if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
        SetForegroundWindow(g_hwnd);
        return 0;
    }
    g_inst = inst;
    g_on_msg = on_msg;
    g_on_close = on_close;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"DriverFacecamUI";
    RegisterClassExW(&wc);
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"DriverFacecam", WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(480, (int)dpi, 96), MulDiv(680, (int)dpi, 96),
                             NULL, NULL, inst, NULL);
    if (!g_hwnd) return -1;
    dark = dark_mode();
    titre_sombre(g_hwnd, dark);

    cache[0] = 0;
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &local))) {
        swprintf(cache, MAX_PATH, L"%ls\\DriverFacecam", local);
        CreateDirectoryW(cache, NULL);
        swprintf(cache, MAX_PATH, L"%ls\\DriverFacecam\\WebView2", local);
        CoTaskMemFree(local);
    }
    hr = CreateCoreWebView2EnvironmentWithOptions(NULL, cache[0] ? cache : NULL, NULL, &env_handler);
    if (FAILED(hr)) {
        jr_ecrire("appli", "fenêtre : runtime WebView2 introuvable (0x%08lx)", (unsigned long)hr);
        MessageBoxW(g_hwnd, MSG_RUNTIME, L"DriverFacecam", MB_OK | MB_ICONINFORMATION);
        DestroyWindow(g_hwnd);
        return -1;
    }
    ShowWindow(g_hwnd, SW_SHOWNORMAL);
    UpdateWindow(g_hwnd);
    SetForegroundWindow(g_hwnd);
    return 0;
}

void ui_hauteur(int px, int vue)
{
    RECT w, c;
    MONITORINFO mi;
    int h, haut;
    if (!g_hwnd || IsZoomed(g_hwnd) || IsIconic(g_hwnd) || !GetWindowRect(g_hwnd, &w) || !GetClientRect(g_hwnd, &c))
        return;
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return;
    /* zone client voulue (rapport a la zone visible de la page : independant de l'echelle de WebView2), arrondie au
       pixel superieur, + bord et barre de titre actuels */
    if (vue > 0 && c.bottom > c.top) h = (int)(((long long)(c.bottom - c.top) * px + vue - 1) / vue);
    else h = MulDiv(px, (int)GetDpiForWindow(g_hwnd), 96);
    h += (w.bottom - w.top) - (c.bottom - c.top);
    if (h > mi.rcWork.bottom - mi.rcWork.top) h = mi.rcWork.bottom - mi.rcWork.top;
    haut = w.top + h > mi.rcWork.bottom ? mi.rcWork.bottom - h : w.top;     /* remonte seulement s'il le faut */
    if (h == w.bottom - w.top && haut == w.top) return;
    SetWindowPos(g_hwnd, NULL, w.left, haut, w.right - w.left, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

void ui_close(void)
{
    if (g_hwnd) DestroyWindow(g_hwnd);
}

int ui_is_open(void)
{
    return g_hwnd != NULL && g_wv != NULL;
}

HWND ui_window(void)
{
    return g_hwnd;
}

void ui_post(const char *json)
{
    wchar_t *w;
    if (!g_wv || !json) return;
    w = u8_to_w(json);
    if (w) {
        ICoreWebView2_PostWebMessageAsJson(g_wv, w);
        free(w);
    }
}
