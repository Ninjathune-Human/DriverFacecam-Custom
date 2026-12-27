/* updater.c - voir updater.h. */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include "updater.h"
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "install.h"
#include "winutil.h"

#define API_MAX (2u * 1024 * 1024)

/* winhttp.dll n'est pas une KnownDLL : chargee depuis System32, jamais importee (l'installeur tourne depuis le
   dossier de telechargement ou le dossier temporaire). */
typedef BOOL (WINAPI *fn_crack)(LPCWSTR url, DWORD n, DWORD flags, LPURL_COMPONENTS uc);
typedef HINTERNET (WINAPI *fn_open)(LPCWSTR agent, DWORD acces, LPCWSTR proxy, LPCWSTR bypass, DWORD flags);
typedef BOOL (WINAPI *fn_timeouts)(HINTERNET h, int resolution, int connexion, int envoi, int reception);
typedef HINTERNET (WINAPI *fn_connect)(HINTERNET ses, LPCWSTR hote, INTERNET_PORT port, DWORD reserve);
typedef HINTERNET (WINAPI *fn_request)(HINTERNET con, LPCWSTR verbe, LPCWSTR objet, LPCWSTR version, LPCWSTR referent,
                                       LPCWSTR *types, DWORD flags);
typedef BOOL (WINAPI *fn_send)(HINTERNET req, LPCWSTR entetes, DWORD n, LPVOID corps, DWORD ncorps, DWORD total,
                               DWORD_PTR contexte);
typedef BOOL (WINAPI *fn_receive)(HINTERNET req, LPVOID reserve);
typedef BOOL (WINAPI *fn_query)(HINTERNET req, DWORD info, LPCWSTR nom, LPVOID tampon, LPDWORD n, LPDWORD index);
typedef BOOL (WINAPI *fn_read)(HINTERNET req, LPVOID tampon, DWORD n, LPDWORD lu);
typedef BOOL (WINAPI *fn_close)(HINTERNET h);
typedef void (*fn_generique)(void);

typedef struct {
    fn_crack crack;
    fn_open open;
    fn_timeouts timeouts;
    fn_connect connect;
    fn_request request;
    fn_send send;
    fn_receive receive;
    fn_query query;
    fn_read read;
    fn_close close;
} winhttp;

/* 0 si toutes les fonctions sont trouvees. */
static int charger_winhttp(winhttp *w)
{
    const HMODULE m = LoadLibraryExW(L"winhttp.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return -1;
#define CHARGER(champ, type, nom) w->champ = (type)(fn_generique)GetProcAddress(m, nom)
    CHARGER(crack, fn_crack, "WinHttpCrackUrl");
    CHARGER(open, fn_open, "WinHttpOpen");
    CHARGER(timeouts, fn_timeouts, "WinHttpSetTimeouts");
    CHARGER(connect, fn_connect, "WinHttpConnect");
    CHARGER(request, fn_request, "WinHttpOpenRequest");
    CHARGER(send, fn_send, "WinHttpSendRequest");
    CHARGER(receive, fn_receive, "WinHttpReceiveResponse");
    CHARGER(query, fn_query, "WinHttpQueryHeaders");
    CHARGER(read, fn_read, "WinHttpReadData");
    CHARGER(close, fn_close, "WinHttpCloseHandle");
#undef CHARGER
    return w->crack && w->open && w->timeouts && w->connect && w->request && w->send && w->receive && w->query
           && w->read && w->close ? 0 : -1;
}

/* GET en https. 0 et corps alloue (borne a maxlen) ; -1 reseau ou corps trop long ; -2 statut different de 200.
   notify (peut etre NULL) : avancement en % de maxlen (WM_APP_UPDATE_PROGRESS), a chaque point gagne. */
static int http_get(const char *url8, const wchar_t *headers, size_t maxlen, unsigned char **body, size_t *len,
                    HWND notify)
{
    wchar_t *url = u8_to_w(url8), host[256], path[2048];
    URL_COMPONENTS uc;
    HINTERNET ses = NULL, con = NULL, req = NULL;
    DWORD status = 0, sz = sizeof status;
    unsigned char *buf = NULL;
    size_t n = 0;
    int rc = -1, pourcent = 0;
    winhttp w;
    *body = NULL;
    *len = 0;
    if (charger_winhttp(&w) != 0) {
        free(url);
        return -1;
    }
    memset(&uc, 0, sizeof uc);
    uc.dwStructSize = sizeof uc;
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    if (!url || !w.crack(url, 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) goto out;
    ses = w.open(L"DriverFacecam", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                      WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) goto out;
    w.timeouts(ses, 10000, 10000, 10000, 10000);
    con = w.connect(ses, host, uc.nPort, 0);
    if (con) req = w.request(con, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                      WINHTTP_FLAG_SECURE);
    if (!req || !w.send(req, headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, headers ? (DWORD)-1L : 0,
                                    WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
        || !w.receive(req, NULL))
        goto out;
    if (!w.query(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                             &status, &sz, WINHTTP_NO_HEADER_INDEX) || status != 200) {
        rc = -2;
        goto out;
    }
    buf = (unsigned char *)malloc(maxlen + 1);
    if (!buf) goto out;
    for (;;) {
        DWORD got = 0;
        if (!w.read(req, buf + n, (DWORD)(maxlen + 1 - n), &got)) goto out;
        if (got == 0) break;
        n += got;
        if (n > maxlen) goto out;   /* plus long que prevu : refuse */
        if (notify && (int)(n * 100 / maxlen) != pourcent) {
            pourcent = (int)(n * 100 / maxlen);
            PostMessageW(notify, WM_APP_UPDATE_PROGRESS, (WPARAM)pourcent, 0);
        }
    }
    *body = buf;
    *len = n;
    buf = NULL;
    rc = 0;
out:
    free(buf);
    if (req) w.close(req);
    if (con) w.close(con);
    if (ses) w.close(ses);
    free(url);
    return rc;
}

int upd_fetch_latest(upd_info *out)
{
    unsigned char *body = NULL;
    size_t n = 0;
    int rc = http_get(UPD_API, L"Accept: application/vnd.github+json\r\n", API_MAX, &body, &n, NULL);
    if (rc == 0 && upd_parse_release((const char *)body, n, out) != 0) rc = -3;
    free(body);
    return rc;
}

int upd_download(const upd_info *info, unsigned char **data, size_t *len, HWND notify)
{
    int rc = info->size ? http_get(info->url, NULL, info->size, data, len, notify) : -1;
    if (rc == 0 && upd_verify(*data, *len, info) != 0) {
        free(*data);
        *data = NULL;
        *len = 0;
        rc = -3;
    }
    return rc;
}

int upd_lancer(const unsigned char *data, size_t len, DWORD *code)
{
    wchar_t temp[MAX_PATH + 1], dossier[MAX_PATH + 32], exe[MAX_PATH + 64];
    const DWORD n = GetTempPathW(MAX_PATH + 1, temp);          /* finit par « \ » */
    if (n == 0 || n > MAX_PATH || !data || len == 0) return -1;
    swprintf(dossier, MAX_PATH + 32, L"%lsDriverFacecam-maj", temp);
    if (!CreateDirectoryW(dossier, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return -1;
    swprintf(exe, MAX_PATH + 64, L"%ls\\DriverFacecam.exe", dossier);
    if (file_write(exe, data, len) != 0) return -1;
    return inst_lancer(exe, L"--maj", INFINITE, code);
}

/* ---------- fils ---------- */

typedef struct {
    HWND hwnd;
    char current[32];
    upd_info info;
} job;

static void post_error(HWND h, const char *msg)
{
    char *m = _strdup(msg);
    if (!m || !PostMessageW(h, WM_APP_UPDATE_DONE, 1, (LPARAM)m)) free(m);
}

static DWORD WINAPI check_thread(LPVOID p)
{
    job *j = (job *)p;
    upd_info *i = (upd_info *)malloc(sizeof *i);
    int ok = i && upd_fetch_latest(i) == 0;
    if (ok && ver_cmp(i->version, j->current) > 0) {
        if (!PostMessageW(j->hwnd, WM_APP_UPDATE, UPD_CHECK_DONE, (LPARAM)i)) free(i);
    } else {
        free(i);
        PostMessageW(j->hwnd, WM_APP_UPDATE, ok ? UPD_CHECK_DONE : UPD_CHECK_FAILED, 0);
    }
    free(j);
    return 0;
}

static DWORD WINAPI install_thread(LPVOID p)
{
    job *j = (job *)p;
    unsigned char *data = NULL;
    size_t len = 0;
    DWORD code = 1;
    int rc;
    PostMessageW(j->hwnd, WM_APP_UPDATE_PROGRESS, 0, 0);
    rc = upd_download(&j->info, &data, &len, j->hwnd);
    if (rc == 0) PostMessageW(j->hwnd, WM_APP_UPDATE_PROGRESS, UPD_INSTALLATION, 0);
    if (rc == -3) {
        post_error(j->hwnd, "Mise \xC3\xA0 jour refus\xC3\xA9" "e : le fichier t\xC3\xA9l\xC3\xA9" "charg\xC3\xA9 ne correspond pas \xC3\xA0 celui publi\xC3\xA9.");
    } else if (rc != 0) {
        post_error(j->hwnd, "T\xC3\xA9l\xC3\xA9" "chargement impossible : v\xC3\xA9rifie la connexion, puis r\xC3\xA9" "essaie.");
    } else if (upd_lancer(data, len, &code) != 0) {
        post_error(j->hwnd, "Installation impossible : le nouveau programme n'a pas pu \xC3\xAAtre lanc\xC3\xA9.");
    } else {
        PostMessageW(j->hwnd, WM_APP_UPDATE_DONE, 0, (LPARAM)code);
    }
    free(data);
    free(j);
    return 0;
}

static int start(LPTHREAD_START_ROUTINE fn, HWND notify, const char *current, const upd_info *info)
{
    job *j = (job *)calloc(1, sizeof *j);
    HANDLE t;
    if (!j) return -1;
    j->hwnd = notify;
    if (current) snprintf(j->current, sizeof j->current, "%s", current);
    if (info) j->info = *info;
    t = CreateThread(NULL, 0, fn, j, 0, NULL);
    if (!t) {
        free(j);
        return -1;
    }
    CloseHandle(t);
    return 0;
}

int upd_check_async(HWND notify, const char *current) { return start(check_thread, notify, current, NULL); }
int upd_install_async(HWND notify, const upd_info *info) { return start(install_thread, notify, NULL, info); }
