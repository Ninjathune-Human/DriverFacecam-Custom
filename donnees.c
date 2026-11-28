/* donnees.c - fichiers du dossier de donnees (Windows). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "donnees.h"

#define LECTURE_MAX (4L * 1024 * 1024)      /* au-dela, seul le debut est lu (10 000 lignes de pixels : 150 Ko) */
#define TICKS_PAR_MS 10000ULL               /* FILETIME : 100 ns */
#define EPOQUE_UNIX 116444736000000000ULL   /* 1er janvier 1970 en FILETIME */

static wchar_t dossier[MAX_PATH] = DF_DIR;

void df_dossier(const wchar_t *dir)
{
    size_t n;
    if (!dir || !dir[0]) dir = DF_DIR;
    n = wcslen(dir);
    if (n >= MAX_PATH) return;
    memcpy(dossier, dir, (n + 1) * sizeof(wchar_t));
}

int df_chemin(const wchar_t *nom, wchar_t *out, size_t cap)
{
    size_t a, b;
    if (!out || cap == 0) return -1;
    out[0] = 0;
    if (!nom) return -1;
    a = wcslen(dossier);
    b = wcslen(nom);
    if (a + 1 + b + 1 > cap) return -1;
    memcpy(out, dossier, a * sizeof(wchar_t));
    out[a] = L'\\';
    memcpy(out + a + 1, nom, (b + 1) * sizeof(wchar_t));
    return 0;
}

static unsigned long long ft64(const FILETIME *f)
{
    return ((unsigned long long)f->dwHighDateTime << 32) | f->dwLowDateTime;
}

unsigned long long df_mtime(const wchar_t *nom)
{
    wchar_t p[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (df_chemin(nom, p, MAX_PATH) != 0) return 0;
    if (!GetFileAttributesExW(p, GetFileExInfoStandard, &a)) return 0;
    return ft64(&a.ftLastWriteTime);
}

long long df_unix_ms(void)
{
    FILETIME ft;
    unsigned long long t;
    GetSystemTimeAsFileTime(&ft);
    t = ft64(&ft);
    return t > EPOQUE_UNIX ? (long long)((t - EPOQUE_UNIX) / TICKS_PAR_MS) : 0;
}

/* Contenu du fichier, termine par un 0 (a liberer avec free), sans BOM UTF-8 ; NULL s'il est absent (*absent
   vaut alors 1) ou impossible a lire (partage refuse, erreur de lecture, memoire). Ouvert avec tous les
   partages : un ecrivain peut remplacer le fichier pendant la lecture. */
static char *lire(const wchar_t *nom, size_t *len, int *absent)
{
    wchar_t p[MAX_PATH];
    HANDLE h;
    LARGE_INTEGER t;
    size_t n, total = 0;
    char *buf;
    *len = 0;
    *absent = 0;
    if (df_chemin(nom, p, MAX_PATH) != 0) return NULL;
    h = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        *absent = e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
        return NULL;
    }
    if (!GetFileSizeEx(h, &t) || t.QuadPart < 0) {
        CloseHandle(h);
        return NULL;
    }
    n = t.QuadPart > LECTURE_MAX ? (size_t)LECTURE_MAX : (size_t)t.QuadPart;
    buf = (char *)malloc(n + 1);
    if (!buf) {
        CloseHandle(h);
        return NULL;
    }
    while (total < n) {
        DWORD lu = 0;
        if (!ReadFile(h, buf + total, (DWORD)(n - total), &lu, NULL)) {
            CloseHandle(h);
            free(buf);
            return NULL;
        }
        if (lu == 0) break;             /* fichier raccourci pendant la lecture */
        total += lu;
    }
    CloseHandle(h);
    buf[total] = 0;
    /* BOM UTF-8 : fichier retouche a la main dans le Bloc-notes */
    if (total >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF) {
        memmove(buf, buf + 3, total - 2);
        total -= 3;
    }
    *len = total;
    return buf;
}

/* Ecrit nom.tmp puis le met a la place de nom. La date du fichier est au moins celle de l'ancien plus un
   tick : un lecteur qui compare les dates voit chaque ecriture, meme deux dans le meme tick d'horloge. */
static int ecrire(const wchar_t *nom, const char *data, size_t len)
{
    wchar_t p[MAX_PATH], tmp[MAX_PATH];
    size_t a, total = 0;
    HANDLE h;
    int ok = 1;
    unsigned long long avant, t;
    FILETIME ft;
    if (!data || df_chemin(nom, p, MAX_PATH) != 0) return -1;
    a = wcslen(p);
    if (a + 5 > MAX_PATH) return -1;
    memcpy(tmp, p, a * sizeof(wchar_t));
    memcpy(tmp + a, L".tmp", 5 * sizeof(wchar_t));
    h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    while (ok && total < len) {
        DWORD w = 0;
        DWORD morceau = len - total > 0x40000000 ? 0x40000000 : (DWORD)(len - total);
        if (!WriteFile(h, data + total, morceau, &w, NULL) || w == 0) ok = 0;
        total += w;
    }
    avant = df_mtime(nom);
    GetSystemTimeAsFileTime(&ft);
    t = ft64(&ft);
    if (t <= avant) t = avant + 1;
    ft.dwLowDateTime = (DWORD)(t & 0xFFFFFFFFULL);
    ft.dwHighDateTime = (DWORD)(t >> 32);
    if (ok && !SetFileTime(h, NULL, NULL, &ft)) ok = 0;
    if (!CloseHandle(h)) ok = 0;
    if (ok && MoveFileExW(tmp, p, MOVEFILE_REPLACE_EXISTING)) return 0;
    DeleteFileW(tmp);
    return -1;
}

/* Ecrit le texte alloue s (libere ici). */
static int ecrire_texte(const wchar_t *nom, char *s)
{
    int rc;
    if (!s) return -1;
    rc = ecrire(nom, s, strlen(s));
    free(s);
    return rc;
}

int df_lire_reglages(reglages *r)
{
    size_t n;
    char *s;
    int absent;
    if (!r) return -1;
    s = lire(L"reglages.json", &n, &absent);
    if (!s) {
        rg_defauts(r);
        return absent ? 0 : -1;
    }
    rg_parse(s, n, r);              /* illisible : r recoit les valeurs par defaut */
    free(s);
    return 0;
}

int df_ecrire_reglages(const reglages *r)
{
    if (!r) return -1;
    return ecrire_texte(L"reglages.json", rg_format(r));
}

int df_lire_pixels(defect *d, int max)
{
    size_t n;
    char *s;
    int k;
    int absent;
    if (!d || max < 0) return -1;
    s = lire(L"pixels.txt", &n, &absent);
    if (!s) return -1;
    k = px_parse(s, n, d, max);
    free(s);
    return k;
}

static int pixel_valide(const defect *d)
{
    return d->x >= 0 && d->x < PX_REF_W && d->y >= 0 && d->y < PX_REF_H && d->r >= 1 && d->r <= 8;
}

int df_ecrire_pixels(const defect *d, int n)
{
    defect *v;
    int i, k = 0, rc;
    if (n < 0 || (n > 0 && !d)) return -1;
    if (n > PX_MAX) n = PX_MAX;
    /* seuls les points que px_parse relirait sont ecrits (et px_format reste dans sa place prevue) */
    v = (defect *)malloc(sizeof(defect) * (size_t)(n > 0 ? n : 1));
    if (!v) return -1;
    for (i = 0; i < n; i++)
        if (pixel_valide(&d[i])) v[k++] = d[i];
    rc = ecrire_texte(L"pixels.txt", px_format(v, k));
    free(v);
    return rc;
}

int df_ecrire_commande(const commande *c)
{
    if (!c) return -1;
    return ecrire_texte(L"commande.json", cmd_format(c));
}

int df_prendre_commande(commande *c)
{
    wchar_t p[MAX_PATH], pris[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA a;
    unsigned long long maintenant, date;
    FILETIME ft;
    size_t n;
    char *s;
    int ok, absent;
    if (!c) return 0;
    c->id = 0;
    c->type = CMD_AUCUNE;
    if (df_chemin(L"commande.json", p, MAX_PATH) != 0 || df_chemin(L"commande.json.pris", pris, MAX_PATH) != 0)
        return 0;
    if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) return 0;
    /* prise atomique : une commande ecrite juste apres n'est pas effacee sans avoir ete lue */
    if (!MoveFileExW(p, pris, MOVEFILE_REPLACE_EXISTING)) return 0;
    if (!GetFileAttributesExW(pris, GetFileExInfoStandard, &a)) {
        DeleteFileW(pris);
        return 0;
    }
    date = ft64(&a.ftLastWriteTime);
    GetSystemTimeAsFileTime(&ft);
    maintenant = ft64(&ft);
    s = lire(L"commande.json.pris", &n, &absent);
    DeleteFileW(pris);
    if (!s) return 0;
    /* vieille commande (ancienne session) ou date incoherente : supprimee sans etre rendue */
    ok = !(maintenant > date && maintenant - date > DF_COMMANDE_MAX_MS * TICKS_PAR_MS)
      && !(date > maintenant && date - maintenant > DF_COMMANDE_MAX_MS * TICKS_PAR_MS)
      && cmd_parse(s, n, c) == 0;
    free(s);
    if (!ok) {
        c->id = 0;
        c->type = CMD_AUCUNE;
    }
    return ok;
}

int df_lire_etat(etat *e)
{
    size_t n;
    char *s;
    int rc, absent;
    if (!e) return -1;
    s = lire(L"etat.json", &n, &absent);
    if (!s) {
        memset(e, 0, sizeof *e);
        return -1;
    }
    rc = etat_parse(s, n, e);
    free(s);
    return rc == 0 ? 0 : -1;
}

int df_ecrire_etat(const etat *e)
{
    if (!e) return -1;
    return ecrire_texte(L"etat.json", etat_format(e));
}
