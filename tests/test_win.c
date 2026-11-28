/* test_win.c - tests des modules Windows : donnees (dossier du module et dossier des reglages), journal, commandes
   UVC, fichiers par poignee (lances en CI sur windows-latest). */
#include <windows.h>
#include <winioctl.h>
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4201 4214)   /* en-tetes du SDK : struct ou union anonymes, champs de bits */
#endif
#include <ks.h>
#include <ksmedia.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include <stdarg.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "check.h"
#include "donnees.h"
#include "instpur.h"
#include "journal.h"
#include "poignee.h"
#include "uvc.h"

static wchar_t dir[MAX_PATH];

/* reglages.json, commande.json et journal-fenetre.log (et leurs .tmp, .old) : dossier des reglages ; le reste :
   dossier du module. */
static void chemin(const wchar_t *nom, wchar_t *out)
{
    out[0] = 0;
    if (wcsncmp(nom, L"reglages.json", 13) == 0 || wcsncmp(nom, L"commande.json", 13) == 0
        || wcsncmp(nom, L"journal-fenetre.log", 19) == 0)
        df_chemin_reglages(nom, out, MAX_PATH);
    else df_chemin(nom, out, MAX_PATH);
}

static int existe(const wchar_t *nom)
{
    wchar_t p[MAX_PATH];
    chemin(nom, p);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

static void efface(const wchar_t *nom)
{
    wchar_t p[MAX_PATH];
    chemin(nom, p);
    DeleteFileW(p);
}

static long long taille(const wchar_t *nom)
{
    wchar_t p[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA a;
    chemin(nom, p);
    if (!GetFileAttributesExW(p, GetFileExInfoStandard, &a)) return -1;
    return ((long long)a.nFileSizeHigh << 32) | a.nFileSizeLow;
}

/* Ecrit le texte tel quel (sans passer par donnees.c). 1 si reussi. */
static int ecrire_brut(const wchar_t *nom, const char *texte)
{
    wchar_t p[MAX_PATH];
    HANDLE h;
    DWORD n = 0;
    BOOL ok;
    chemin(nom, p);
    h = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    ok = WriteFile(h, texte, (DWORD)strlen(texte), &n, NULL);
    CloseHandle(h);
    return ok && n == strlen(texte);
}

/* Contenu du fichier (termine par 0, a liberer), NULL si absent. */
static char *lire_brut(const wchar_t *nom)
{
    wchar_t p[MAX_PATH];
    HANDLE h;
    LARGE_INTEGER t;
    DWORD n = 0;
    char *s;
    chemin(nom, p);
    h = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    if (!GetFileSizeEx(h, &t) || t.QuadPart > 16 * 1024 * 1024) { CloseHandle(h); return NULL; }
    s = (char *)malloc((size_t)t.QuadPart + 1);
    if (s && !ReadFile(h, s, (DWORD)t.QuadPart, &n, NULL)) n = 0;
    CloseHandle(h);
    if (s) s[n] = 0;
    return s;
}

/* Ouvre le fichier sans aucun partage : toute autre ouverture echoue (partage refuse). */
static HANDLE verrouille(const wchar_t *nom)
{
    wchar_t p[MAX_PATH];
    chemin(nom, p);
    return CreateFileW(p, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
}

static void cree_dossier(void)
{
    wchar_t tmp[MAX_PATH], sous[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    /* nom avec un accent : le chemin passe partout en UTF-16 */
    swprintf(dir, MAX_PATH, L"%lsdfc-test-%lu-\x00E9", tmp, (unsigned long)GetCurrentProcessId());
    CreateDirectoryW(dir, NULL);
    swprintf(sous, MAX_PATH, L"%ls\\reglages", dir);
    CreateDirectoryW(sous, NULL);
    df_dossier(dir);
}

static void supprime_dossier(void)
{
    static const wchar_t *const noms[] = {
        L"reglages.json", L"pixels.txt", L"commande.json", L"etat.json", L"journal.log", L"journal.log.old",
        L"journal-fenetre.log", L"journal-fenetre.log.old", L"reglages.json.tmp", L"pixels.txt.tmp",
        L"commande.json.tmp", L"etat.json.tmp"
    };
    wchar_t sous[MAX_PATH];
    size_t i;
    for (i = 0; i < sizeof noms / sizeof noms[0]; i++) efface(noms[i]);
    swprintf(sous, MAX_PATH, L"%ls\\reglages", dir);
    RemoveDirectoryW(sous);
    RemoveDirectoryW(dir);
}

static int memes_reglages(const reglages *a, const reglages *b)
{
    return a->image_gardee == b->image_gardee && a->lissage == b->lissage && a->masquage == b->masquage
        && (!a->image_gardee || memcmp(&a->image, &b->image, sizeof a->image) == 0);
}

static void test_reglages(void)
{
    reglages r, r1, r2;
    memset(&r, 0x55, sizeof r);
    efface(L"reglages.json");
    CHECK(df_lire_reglages(&r) == 0 && r.lissage == 60);                     /* fichier absent */
    CHECK(r.masquage == 1 && r.image_gardee == 0);
    memset(&r, 0x55, sizeof r);
    CHECK(ecrire_brut(L"reglages.json", "{\"lis") && df_lire_reglages(&r) == 0 && r.lissage == 60);
    memset(&r, 0x55, sizeof r);
    CHECK(ecrire_brut(L"reglages.json", "\xEF\xBB\xBF{\"lissage\":20}") && df_lire_reglages(&r) == 0
          && r.lissage == 20);                                                 /* BOM UTF-8 accepte */
    memset(&r, 0x55, sizeof r);
    CHECK(ecrire_brut(L"reglages.json", "[1,2]") && df_lire_reglages(&r) == 0 && r.lissage == 60);
    CHECK(df_lire_reglages(NULL) == -1);

    rg_defauts(&r1);
    r1.image_gardee = 1;
    r1.image.auto_bb = 0; r1.image.kelvin = 5600; r1.image.luminosite = 140; r1.image.contraste = 4;
    r1.lissage = 35;
    r1.masquage = 0;
    memset(&r2, 0x55, sizeof r2);
    CHECK(df_ecrire_reglages(&r1) == 0 && df_lire_reglages(&r2) == 0 && memes_reglages(&r1, &r2));
    CHECK(!existe(L"reglages.json.tmp"));

    /* present mais impossible a lire (partage refuse) : -1 et valeurs par defaut, a reessayer */
    {
        HANDLE h = verrouille(L"reglages.json");
        CHECK(h != INVALID_HANDLE_VALUE);
        memset(&r2, 0x55, sizeof r2);
        CHECK(df_lire_reglages(&r2) == -1 && r2.lissage == 60 && r2.image_gardee == 0 && r2.masquage == 1);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        memset(&r2, 0x55, sizeof r2);
        CHECK(df_lire_reglages(&r2) == 0 && memes_reglages(&r1, &r2));
    }
}

static void test_mtime(void)
{
    reglages r;
    unsigned long long a, b, c;
    efface(L"reglages.json");
    CHECK(df_mtime(L"reglages.json") == 0);
    rg_defauts(&r);
    /* deux ecritures coup sur coup : la date augmente quand meme (detection d'un changement par la date) */
    CHECK(df_ecrire_reglages(&r) == 0);
    a = df_mtime(L"reglages.json");
    CHECK(df_ecrire_reglages(&r) == 0);
    b = df_mtime(L"reglages.json");
    CHECK(df_ecrire_reglages(&r) == 0);
    c = df_mtime(L"reglages.json");
    CHECK(a != 0 && b > a && c > b);
}

static void test_pixels(void)
{
    defect d[3] = { { 10, 20, 2 }, { 1919, 1079, 3 }, { 0, 0, 1 } }, e[8];
    efface(L"pixels.txt");
    CHECK(df_lire_pixels(e, 8) == -1);                                       /* absent */
    CHECK(df_ecrire_pixels(d, 3) == 0 && df_lire_pixels(e, 8) == 3 && memcmp(d, e, sizeof d) == 0);
    CHECK(df_lire_pixels(e, 2) == 2);
    CHECK(ecrire_brut(L"pixels.txt", "") && df_lire_pixels(e, 8) == 0);     /* vide */
    CHECK(ecrire_brut(L"pixels.txt", "# x y r\r\n5 6 2\r\nnimporte\r\n") && df_lire_pixels(e, 8) == 1
          && e[0].x == 5 && e[0].y == 6 && e[0].r == 2);
    CHECK(df_ecrire_pixels(d, 0) == 0 && df_lire_pixels(e, 8) == 0);
    CHECK(!existe(L"pixels.txt.tmp"));

    /* present mais impossible a lire : -1 avec une date non nulle (le module reessaie), puis lu */
    {
        HANDLE h;
        CHECK(df_ecrire_pixels(d, 3) == 0);
        h = verrouille(L"pixels.txt");
        CHECK(h != INVALID_HANDLE_VALUE);
        CHECK(df_lire_pixels(e, 8) == -1 && df_mtime(L"pixels.txt") != 0);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        CHECK(df_lire_pixels(e, 8) == 3);
    }
}

/* commande ecrite avec id = heure Unix en ms, il y a decalage_ms */
static int ecrire_cmd(cmd_type t, long long decalage_ms, commande *c)
{
    c->id = df_unix_ms() - decalage_ms;
    c->type = t;
    return df_ecrire_commande(c) == 0;
}

static void test_commande(void)
{
    commande c, c2;
    unsigned long long mt;
    efface(L"commande.json");
    CHECK(df_prendre_commande(&c2, 0) == 0 && c2.type == CMD_AUCUNE);       /* aucune */
    CHECK(ecrire_cmd(CMD_PROPOSER, 0, &c) && existe(L"commande.json"));
    mt = df_mtime(L"commande.json");
    CHECK(df_prendre_commande(&c2, 0) == 1 && c2.id == c.id && c2.type == CMD_PROPOSER);
    /* le fichier n'est jamais modifie par la lecture */
    CHECK(existe(L"commande.json") && df_mtime(L"commande.json") == mt && !existe(L"commande.json.tmp"));
    CHECK(df_prendre_commande(&c2, 0) == 1 && c2.id == c.id);
    /* deja executee : jamais rejouee */
    CHECK(df_prendre_commande(&c2, c.id) == 0 && c2.type == CMD_AUCUNE);
    /* commande suivante (id plus recent) */
    c2.id = c.id;
    c.id += 5;
    c.type = CMD_ETALONNER;
    CHECK(df_ecrire_commande(&c) == 0 && df_prendre_commande(&c2, c.id - 5) == 1 && c2.id == c.id
          && c2.type == CMD_ETALONNER);
    CHECK(df_prendre_commande(&c2, c.id) == 0);
    c.type = CMD_AUCUNE;
    CHECK(df_ecrire_commande(&c) == -1 && existe(L"commande.json"));
    CHECK(df_prendre_commande(NULL, 0) == 0);
}

/* vigilance 2 : une commande restee d'une ancienne session n'est jamais rejouee, et le fichier reste intact */
static int commande_datee_de_20s_jamais_executee(void)
{
    commande c, c2;
    if (!ecrire_cmd(CMD_ETALONNER, 20000, &c)) return 0;
    return df_prendre_commande(&c2, 0) == 0 && c2.type == CMD_AUCUNE && existe(L"commande.json")
        && df_prendre_commande(&c2, 0) == 0;
}

static void test_commande_abimee(void)
{
    commande c, c2;
    CHECK(commande_datee_de_20s_jamais_executee());
    CHECK(ecrire_brut(L"commande.json", "{\"id\":") && df_prendre_commande(&c2, 0) == 0 && existe(L"commande.json"));
    CHECK(ecrire_brut(L"commande.json", "{\"id\":5,\"op\":\"danser\"}") && df_prendre_commande(&c2, 0) == 0);
    /* 10 s : encore valable ; datee d'une minute dans le futur : refusee */
    CHECK(ecrire_cmd(CMD_ANNULER, 10000, &c) && df_prendre_commande(&c2, 0) == 1 && c2.id == c.id
          && c2.type == CMD_ANNULER);
    CHECK(ecrire_cmd(CMD_ANNULER, -60000, &c) && df_prendre_commande(&c2, 0) == 0);
    /* presente mais impossible a lire (partage refuse) : -1, a relire */
    {
        HANDLE h;
        CHECK(ecrire_cmd(CMD_PROPOSER, 0, &c));
        h = verrouille(L"commande.json");
        CHECK(h != INVALID_HANDLE_VALUE && df_prendre_commande(&c2, 0) == -1);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        CHECK(df_prendre_commande(&c2, 0) == 1 && c2.id == c.id);
    }
}

/* Fait du dossier vide dossier une jonction vers cible (FSCTL_SET_REPARSE_POINT, comme un utilisateur pourrait le
   faire sur le dossier des reglages). 1 si reussi. */
typedef struct {
    DWORD ReparseTag;
    WORD ReparseDataLength;
    WORD Reserved;
    WORD SubstituteNameOffset;
    WORD SubstituteNameLength;
    WORD PrintNameOffset;
    WORD PrintNameLength;
    WCHAR PathBuffer[1];
} tampon_jonction;

static int jonction(const wchar_t *dossier, const wchar_t *cible)
{
    wchar_t nt[MAX_PATH + 8];
    size_t n, octets, taille;
    tampon_jonction *b;
    HANDLE h;
    DWORD ret = 0;
    BOOL ok;
    if (swprintf(nt, MAX_PATH + 8, L"\\??\\%ls", cible) < 0) return 0;
    n = wcslen(nt);
    octets = n * sizeof(wchar_t);
    taille = offsetof(tampon_jonction, PathBuffer) + octets + 2 * sizeof(wchar_t);
    b = (tampon_jonction *)calloc(1, taille);
    if (!b) return 0;
    b->ReparseTag = IO_REPARSE_TAG_MOUNT_POINT;
    b->ReparseDataLength = (WORD)(taille - offsetof(tampon_jonction, SubstituteNameOffset));
    b->SubstituteNameOffset = 0;
    b->SubstituteNameLength = (WORD)octets;
    b->PrintNameOffset = (WORD)(octets + sizeof(wchar_t));
    b->PrintNameLength = 0;
    memcpy(b->PathBuffer, nt, octets);
    h = CreateFileW(dossier, GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    ok = h != INVALID_HANDLE_VALUE
      && DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, b, (DWORD)taille, NULL, 0, &ret, NULL);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    free(b);
    return ok != 0;
}

/* Le dossier des reglages remplace par une jonction vers un dossier qui contient reglages.json et commande.json :
   rien n'y est lu (valeurs par defaut, aucune commande). */
static void test_jonction(void)
{
    wchar_t racine[MAX_PATH], sous[MAX_PATH], cible[MAX_PATH], longue[MAX_PATH], f[MAX_PATH];
    reglages r;
    commande c, c2;
    swprintf(racine, MAX_PATH, L"%ls\\jonction", dir);
    swprintf(sous, MAX_PATH, L"%ls\\reglages", racine);
    swprintf(cible, MAX_PATH, L"%ls\\cible", racine);
    CreateDirectoryW(racine, NULL);
    CreateDirectoryW(cible, NULL);
    CreateDirectoryW(sous, NULL);
    df_dossier(racine);
    /* reglages et commande valables, ecrits dans la cible avant la jonction */
    rg_defauts(&r);
    r.lissage = 20;
    CHECK(df_ecrire_reglages(&r) == 0 && ecrire_cmd(CMD_PROPOSER, 0, &c));
    CHECK(df_lire_reglages(&r) == 0 && r.lissage == 20 && df_prendre_commande(&c2, 0) == 1);
    {
        static const wchar_t *const noms[] = {L"reglages.json", L"commande.json"};
        size_t i;
        for (i = 0; i < 2; i++) {
            wchar_t de[MAX_PATH], vers[MAX_PATH];
            swprintf(de, MAX_PATH, L"%ls\\%ls", sous, noms[i]);
            swprintf(vers, MAX_PATH, L"%ls\\%ls", cible, noms[i]);
            CHECK(MoveFileExW(de, vers, MOVEFILE_REPLACE_EXISTING));
        }
    }
    if (GetLongPathNameW(cible, longue, MAX_PATH) == 0) wcscpy(longue, cible);
    CHECK(jonction(sous, longue));
    /* les fichiers sont visibles a travers la jonction, mais refuses */
    swprintf(f, MAX_PATH, L"%ls\\reglages.json", sous);
    CHECK(GetFileAttributesW(f) != INVALID_FILE_ATTRIBUTES);
    memset(&r, 0x55, sizeof r);
    CHECK(df_lire_reglages(&r) == 0 && r.lissage == 60);
    CHECK(df_prendre_commande(&c2, 0) == 0);
    RemoveDirectoryW(sous);                             /* la jonction seulement */
    swprintf(f, MAX_PATH, L"%ls\\reglages.json", cible);
    DeleteFileW(f);
    swprintf(f, MAX_PATH, L"%ls\\commande.json", cible);
    DeleteFileW(f);
    RemoveDirectoryW(cible);
    RemoveDirectoryW(racine);
    df_dossier(dir);
}

/* --- Renommage par poignee (poignee.c) : reste dans le dossier de l'objet, quel que soit le dossier courant ---- */

/* Annotation de la CI (GitHub Actions, lue dans les annotations du run) : ::error:: compte un echec, ::notice::
   note ce que le test observe. Texte en UTF-8. */
static void annoter(int erreur, const char *fmt, ...)
{
    char m[3072];
    va_list a;
    va_start(a, fmt);
    vsnprintf(m, sizeof m, fmt, a);
    va_end(a);
    printf("::%s::%s\n", erreur ? "error" : "notice", m);
    if (erreur) echecs++;
}

static const char *u8(const wchar_t *w, char *buf, int cap)
{
    if (!w || WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, cap, NULL, NULL) <= 0) buf[0] = 0;
    return buf;
}

/* racine\A : dossier des objets renommes ; racine\B : dossier courant du processus pendant ces tests. */
static wchar_t ren_racine[MAX_PATH], ren_a[MAX_PATH], ren_b[MAX_PATH];

/* Entrees du dossier (hors . et ..) que filtre accepte (NULL : toutes), la premiere copiee dans premier. */
static int compter(const wchar_t *dossier, int (*filtre)(const wchar_t *nom), wchar_t *premier, size_t cap)
{
    WIN32_FIND_DATAW d;
    wchar_t motif[MAX_PATH];
    HANDLE f;
    int n = 0;
    if (premier) premier[0] = 0;
    swprintf(motif, MAX_PATH, L"%ls\\*", dossier);
    f = FindFirstFileW(motif, &d);
    if (f == INVALID_HANDLE_VALUE) return 0;
    do {
        if (wcscmp(d.cFileName, L".") == 0 || wcscmp(d.cFileName, L"..") == 0) continue;
        if (filtre && !filtre(d.cFileName)) continue;
        if (n == 0 && premier && wcslen(d.cFileName) < cap) wcscpy(premier, d.cFileName);
        n++;
    } while (FindNextFileW(f, &d));
    FindClose(f);
    return n;
}

static int present(const wchar_t *dossier, const wchar_t *nom)
{
    wchar_t p[MAX_PATH];
    swprintf(p, MAX_PATH, L"%ls\\%ls", dossier, nom);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

/* Ou se trouve nom : A, B ou nulle part. */
static const char *lieu(const wchar_t *nom)
{
    const int a = nom[0] && present(ren_a, nom), b = nom[0] && present(ren_b, nom);
    return a && b ? "A et B" : a ? "A (dossier de l'objet)" : b ? "B (dossier courant)" : "ni A ni B";
}

/* Retire nom de A et de B (fichier, dossier vide ou jonction : le lien seulement). */
static void retirer(const wchar_t *nom)
{
    const wchar_t *const dossiers[2] = {ren_a, ren_b};
    int i;
    for (i = 0; i < 2 && nom[0]; i++) {
        wchar_t p[MAX_PATH];
        swprintf(p, MAX_PATH, L"%ls\\%ls", dossiers[i], nom);
        if (!DeleteFileW(p)) RemoveDirectoryW(p);
    }
}

static int eleve(void)
{
    HANDLE t = NULL;
    TOKEN_ELEVATION e;
    DWORD n = 0;
    BOOL ok;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return 0;
    e.TokenIsElevated = 0;
    ok = GetTokenInformation(t, TokenElevation, &e, sizeof e, &n);
    CloseHandle(t);
    return ok && e.TokenIsElevated != 0;
}

/* 1 si PendingFileRenameOperations inscrit la suppression au redemarrage de nt (\??\...). Les entrees qui
   contiennent motif sont copiees dans vues (UTF-8). */
static int suppression_inscrite(const wchar_t *nt, const wchar_t *motif, char *vues, size_t cap)
{
    const wchar_t *const cle = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager";
    DWORD taille = 0;
    wchar_t *buf, *p, *fin;
    int trouve = 0;
    vues[0] = 0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, cle, L"PendingFileRenameOperations", RRF_RT_REG_MULTI_SZ, NULL, NULL,
                     &taille) != ERROR_SUCCESS)
        return 0;
    buf = (wchar_t *)calloc(1, taille + 2 * sizeof(wchar_t));
    if (!buf) return 0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, cle, L"PendingFileRenameOperations", RRF_RT_REG_MULTI_SZ, NULL, buf,
                     &taille) != ERROR_SUCCESS) {
        free(buf);
        return 0;
    }
    fin = buf + taille / sizeof(wchar_t);
    for (p = buf; p < fin && *p;) {
        const wchar_t *source = p, *dest;
        p += wcslen(p) + 1;
        dest = p < fin ? p : L"";
        if (p < fin) p += wcslen(p) + 1;
        if (_wcsicmp(source, nt) == 0 && dest[0] == 0) trouve = 1;
        if (wcsstr(source, motif) && strlen(vues) + 4 < cap) {
            char a[1024];
            if (vues[0]) strcat(vues, " | ");
            strncat(vues, u8(source, a, sizeof a), cap - strlen(vues) - 1);
        }
    }
    free(buf);
    return trouve;
}

/* Fichier utilise dans A (copie d'une DLL systeme chargee par LoadLibrary, comme FacecamVCam.dll chargee par Frame
   Server), garde de A tenue comme dans vider_dossier, dossier courant B : pg_supprimer_dans avec report le renomme
   dans A et jamais ailleurs, son nom est libre aussitot, et la suppression au redemarrage est inscrite pour le
   chemin reel du fichier renomme. */
static void test_renommer_dll(const wchar_t *motif)
{
    wchar_t sys[MAX_PATH], dll[MAX_PATH], final_a[MAX_PATH + 64], nom[MAX_PATH], dans_b[MAX_PATH], p[MAX_PATH];
    wchar_t nt[2 * MAX_PATH];
    char a[1024], b[1024], vues[2048];
    BY_HANDLE_FILE_INFORMATION avant, apres;
    HMODULE m;
    HANDLE garde, h;
    DWORD e;
    int r, n_a, n_b, inscrite = 0;
    if (!eleve()) {
        if (getenv("CI"))
            annoter(1, "test_renommer_dll : processus non élevé en CI (suppression au redémarrage impossible)");
        else printf("test_renommer_dll : processus non élevé, sauté (la suppression au redémarrage demande les "
                    "droits d'administrateur)\n");
        return;
    }
    GetSystemDirectoryW(sys, MAX_PATH);
    wcscat(sys, L"\\version.dll");
    swprintf(dll, MAX_PATH, L"%ls\\FacecamVCam.dll", ren_a);
    CHECK(CopyFileW(sys, dll, TRUE));
    m = LoadLibraryW(dll);
    CHECK(m != NULL);
    memset(&avant, 0, sizeof avant);
    h = CreateFileW(dll, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                    OPEN_EXISTING, 0, NULL);
    CHECK(h != INVALID_HANDLE_VALUE && GetFileInformationByHandle(h, &avant));
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);

    garde = pg_garder_dossier(ren_a, 0);
    CHECK(garde != INVALID_HANDLE_VALUE && pg_chemin_final(garde, final_a, MAX_PATH + 64) == 0);
    r = pg_supprimer_dans(ren_a, final_a, L"FacecamVCam.dll", 1);
    e = GetLastError();
    pg_lacher_dossier(garde);

    n_a = compter(ren_a, ip_dll_mise_de_cote, nom, MAX_PATH);
    n_b = compter(ren_b, ip_dll_mise_de_cote, dans_b, MAX_PATH);
    if (n_a == 1) {
        const wchar_t *sans = wcsncmp(final_a, L"\\\\?\\", 4) == 0 ? final_a + 4 : final_a;
        swprintf(nt, 2 * MAX_PATH, L"\\??\\%ls\\%ls", sans, nom);
        inscrite = suppression_inscrite(nt, motif, vues, sizeof vues);
    } else suppression_inscrite(L"", motif, vues, sizeof vues);
    annoter(0, "pg_supprimer_dans(FacecamVCam.dll chargée, garde de A tenue, report) = %d : mise de côté dans A "
               "%d (%s), dans B, dossier courant, %d (%s) ; suppression au redémarrage inscrite : %s",
            r, n_a, u8(nom, a, sizeof a), n_b, u8(dans_b, b, sizeof b), vues[0] ? vues : "aucune");
    if (r != 1) annoter(1, "pg_supprimer_dans rend %d (attendu 1 : renommé, supprimé au redémarrage), erreur %lu", r,
                        (unsigned long)e);
    if (n_a != 1 || n_b != 0)
        annoter(1, "FacecamVCam.dll renommée hors de son dossier : %d dans A, %d dans B (dossier courant)", n_a, n_b);
    if (present(ren_a, L"FacecamVCam.dll")) annoter(1, "l'ancien nom FacecamVCam.dll est encore pris dans A");
    else {
        h = CreateFileW(dll, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE)
            annoter(1, "nouveau FacecamVCam.dll impossible à créer dans A (erreur %lu)",
                    (unsigned long)GetLastError());
        else {
            CloseHandle(h);
            DeleteFileW(dll);
        }
    }
    if (n_a == 1) {
        swprintf(p, MAX_PATH, L"%ls\\%ls", ren_a, nom);
        memset(&apres, 0, sizeof apres);
        h = CreateFileW(p, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                        OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(h, &apres)
            || apres.dwVolumeSerialNumber != avant.dwVolumeSerialNumber || apres.nFileIndexHigh != avant.nFileIndexHigh
            || apres.nFileIndexLow != avant.nFileIndexLow)
            annoter(1, "%s n'est pas la DLL chargée renommée", u8(nom, a, sizeof a));
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        if (!inscrite) annoter(1, "suppression au redémarrage non inscrite pour %s", u8(nt, a, sizeof a));
    }
    if (m) FreeLibrary(m);
    retirer(nom);
    retirer(dans_b);
}

/* pg_mettre_de_cote, dossier courant B : un sous-dossier, une jonction (le lien, jamais sa cible) et un fichier de
   A sont renommes dans A ; rien n'arrive dans B. */
static void test_mettre_de_cote(void)
{
    static const wchar_t *const bases[3] = {L"sous", L"jonction", L"fichier"};
    wchar_t occupant[MAX_PATH], cible[MAX_PATH], longue[MAX_PATH], temoin[MAX_PATH], noms[3][64];
    char lieux[1024], a[256], b[256];
    int i;
    lieux[0] = 0;
    swprintf(cible, MAX_PATH, L"%ls\\cible", ren_a);
    swprintf(temoin, MAX_PATH, L"%ls\\temoin.txt", cible);
    CHECK(CreateDirectoryW(cible, NULL));
    {
        HANDLE h = CreateFileW(temoin, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        CHECK(h != INVALID_HANDLE_VALUE);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    if (GetLongPathNameW(cible, longue, MAX_PATH) == 0) wcscpy(longue, cible);
    for (i = 0; i < 3; i++) {
        DWORD e, attr;
        swprintf(occupant, MAX_PATH, L"%ls\\%ls", ren_a, bases[i]);
        if (i < 2) CHECK(CreateDirectoryW(occupant, NULL));
        if (i == 1) CHECK(jonction(occupant, longue));
        if (i == 2) {
            HANDLE h = CreateFileW(occupant, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
            CHECK(h != INVALID_HANDLE_VALUE);
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        }
        e = pg_mettre_de_cote(occupant, bases[i], noms[i], 64);
        if (e) noms[i][0] = 0;
        swprintf(occupant, MAX_PATH, L"%ls\\%ls", ren_a, noms[i]);
        attr = noms[i][0] ? GetFileAttributesW(occupant) : INVALID_FILE_ATTRIBUTES;
        snprintf(lieux + strlen(lieux), sizeof lieux - strlen(lieux), "%s%s -> %s : %s", i ? " ; " : "",
                 u8(bases[i], a, sizeof a), u8(noms[i], b, sizeof b), e ? "erreur" : lieu(noms[i]));
        if (e || !present(ren_a, noms[i]) || present(ren_b, noms[i]) || present(ren_a, bases[i]))
            annoter(1, "pg_mettre_de_cote(%s) : erreur %lu, renommé dans A %d, dans B %d, ancien nom encore pris %d",
                    u8(bases[i], a, sizeof a), (unsigned long)e, noms[i][0] && present(ren_a, noms[i]),
                    noms[i][0] && present(ren_b, noms[i]), present(ren_a, bases[i]));
        else if (i == 1 && !(attr & FILE_ATTRIBUTE_REPARSE_POINT))
            annoter(1, "pg_mettre_de_cote(jonction) : %s n'est plus une jonction", u8(noms[i], a, sizeof a));
    }
    if (GetFileAttributesW(temoin) == INVALID_FILE_ATTRIBUTES)
        annoter(1, "pg_mettre_de_cote(jonction) : la cible a bougé (temoin.txt absent)");
    annoter(0, "pg_mettre_de_cote, dossier courant B : %s", lieux);
    for (i = 0; i < 3; i++) retirer(noms[i]);
    for (i = 0; i < 3; i++) retirer(bases[i]);
    DeleteFileW(temoin);
    RemoveDirectoryW(cible);
}

/* OBSERVATION (run rouge seulement) : quatre facons de renommer une DLL chargee de A, garde de A tenue, dossier
   courant B ; puis les facons 2 et 3 sans garde. */
typedef void (*fn_generique)(void);
typedef LONG (NTAPI *fn_nt_set)(HANDLE h, void *io, void *info, ULONG n, int classe);

static DWORD essai_renommage(int facon, HANDLE h, HANDLE racine, const wchar_t *final_a, const wchar_t *nom)
{
    wchar_t plein[2 * MAX_PATH];
    const wchar_t *texte = nom;
    size_t n, taille;
    FILE_RENAME_INFO *r;
    DWORD e = 0;
    if (facon == 3) {
        swprintf(plein, 2 * MAX_PATH, L"%ls\\%ls", final_a, nom);
        texte = plein;
    }
    n = wcslen(texte);
    taille = sizeof(FILE_RENAME_INFO) + n * sizeof(wchar_t);
    r = (FILE_RENAME_INFO *)calloc(1, taille);
    if (!r) return ERROR_NOT_ENOUGH_MEMORY;
    r->FileNameLength = (DWORD)(n * sizeof(wchar_t));
    memcpy(r->FileName, texte, n * sizeof(wchar_t));
    if (facon == 2) r->RootDirectory = racine;
    if (facon == 4) {
        ULONG_PTR io[2] = {0, 0};
        HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        const fn_nt_set f = nt ? (fn_nt_set)(fn_generique)GetProcAddress(nt, "NtSetInformationFile") : NULL;
        const LONG st = f ? f(h, io, r, (ULONG)taille, 10) : -1;
        e = st < 0 ? (DWORD)st : 0;
    } else if (!SetFileInformationByHandle(h, FileRenameInfo, r, (DWORD)taille)) e = GetLastError();
    free(r);
    return e;
}

static void observer_facons(void)
{
    static const char *const textes[7] = {"", "SetFileInformationByHandle nom nu", "SetFileInformationByHandle "
        "RootDirectory=garde nom nu", "SetFileInformationByHandle chemin final complet", "NtSetInformationFile nom nu",
        "sans garde : RootDirectory=poignée de A nom nu", "sans garde : chemin final complet"};
    wchar_t sys[MAX_PATH], final_a[MAX_PATH + 64], src[MAX_PATH], nom[64];
    char vu[2048], a[64];
    HMODULE m[7] = {0};
    HANDLE garde, racine;
    int k;
    vu[0] = 0;
    GetSystemDirectoryW(sys, MAX_PATH);
    wcscat(sys, L"\\version.dll");
    garde = pg_garder_dossier(ren_a, 0);
    CHECK(garde != INVALID_HANDLE_VALUE && pg_chemin_final(garde, final_a, MAX_PATH + 64) == 0);
    for (k = 1; k <= 6; k++) {
        HANDLE h;
        DWORD e = ERROR_INVALID_HANDLE;
        swprintf(src, MAX_PATH, L"%ls\\e%d.dll", ren_a, k);
        swprintf(nom, 64, L"e%d.dll.renomme", k);
        CopyFileW(sys, src, TRUE);
        m[k] = LoadLibraryW(src);
        if (k == 5) {
            pg_lacher_dossier(garde);
            garde = INVALID_HANDLE_VALUE;
        }
        racine = k == 5 ? CreateFileW(ren_a, FILE_LIST_DIRECTORY | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE
                                      | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL)
                        : garde;
        h = CreateFileW(src, DELETE | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                        FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            e = essai_renommage(k == 5 ? 2 : k == 6 ? 3 : k, h, racine, final_a, nom);
            CloseHandle(h);
        }
        if (k == 5 && racine != INVALID_HANDLE_VALUE) CloseHandle(racine);
        if (e) snprintf(a, sizeof a, "erreur %lu (0x%08lx)", (unsigned long)e, (unsigned long)e);
        snprintf(vu + strlen(vu), sizeof vu - strlen(vu), "%s%d %s : %s", k > 1 ? " ; " : "", k, textes[k],
                 e ? a : lieu(nom));
    }
    pg_lacher_dossier(garde);
    annoter(0, "façons de renommer une DLL chargée de A, dossier courant B (1 à 4 garde de A tenue) : %s", vu);
    for (k = 1; k <= 6; k++) {
        if (m[k]) FreeLibrary(m[k]);
        swprintf(src, MAX_PATH, L"e%d.dll", k);
        retirer(src);
        swprintf(nom, 64, L"e%d.dll.renomme", k);
        retirer(nom);
    }
}

static void test_renommer(void)
{
    wchar_t tmp[MAX_PATH], courant[MAX_PATH], reste[MAX_PATH], motif[64];
    char a[512];
    GetTempPathW(MAX_PATH, tmp);
    swprintf(motif, 64, L"dfc-renommer-%lu-", (unsigned long)GetCurrentProcessId());
    swprintf(ren_racine, MAX_PATH, L"%ls%ls\x00E9", tmp, motif);
    swprintf(ren_a, MAX_PATH, L"%ls\\A", ren_racine);
    swprintf(ren_b, MAX_PATH, L"%ls\\B", ren_racine);
    CHECK(CreateDirectoryW(ren_racine, NULL) && CreateDirectoryW(ren_a, NULL) && CreateDirectoryW(ren_b, NULL));
    if (GetCurrentDirectoryW(MAX_PATH, courant) == 0) courant[0] = 0;
    CHECK(SetCurrentDirectoryW(ren_b));
    test_renommer_dll(motif);
    test_mettre_de_cote();
    observer_facons();
    if (compter(ren_b, NULL, reste, MAX_PATH) != 0)
        annoter(1, "le dossier courant B n'est pas resté vide (%s)", u8(reste, a, sizeof a));
    if (courant[0]) SetCurrentDirectoryW(courant);
    RemoveDirectoryW(ren_b);
    RemoveDirectoryW(ren_a);
    RemoveDirectoryW(ren_racine);
}

static void test_etat(void)
{
    etat e, e2;
    efface(L"etat.json");
    memset(&e2, 0x55, sizeof e2);
    CHECK(df_lire_etat(&e2) == -1 && e2.flux == 0 && e2.images == 0);       /* absent */
    memset(&e, 0, sizeof e);
    e.maj = df_unix_ms();
    e.flux = 1;
    e.images = 14255;
    strcpy(e.format, "NV12 1920x1080");
    e.ms_image = 2.5;
    e.zoom = 2;
    e.gel = 1;
    e.op.id = 12;
    e.op.type = CMD_ETALONNER;
    e.op.etat = OP_FINI;
    strcpy(e.op.message, "54 pixels chauds trouv\xc3\xa9s");
    e.op.pixels = 54;
    CHECK(df_ecrire_etat(&e) == 0 && df_lire_etat(&e2) == 0);
    CHECK(e2.maj == e.maj && e2.flux == 1 && e2.images == 14255 && strcmp(e2.format, e.format) == 0
          && e2.zoom == 2 && e2.gel == 1 && e2.op.id == 12 && e2.op.type == CMD_ETALONNER
          && e2.op.etat == OP_FINI && strcmp(e2.op.message, e.op.message) == 0 && e2.op.pixels == 54);
    CHECK(!existe(L"etat.json.tmp"));
    CHECK(ecrire_brut(L"etat.json", "{\"version\":1,\"maj\":") && df_lire_etat(&e2) == -1);
    /* entre 2020 et 2100 */
    CHECK(df_unix_ms() > 1577836800000LL && df_unix_ms() < 4102444800000LL);
}

static int journal_au_dela_de_1Mo_devient_old(void)
{
    static char ligne[1001];
    int i;
    char *s;
    int accent;
    efface(L"journal.log");
    efface(L"journal.log.old");
    memset(ligne, 'x', 1000);
    ligne[1000] = 0;
    jr_ecrire("module", "premi\xc3\xa8re ligne");
    if (!existe(L"journal.log") || existe(L"journal.log.old")) return 0;
    for (i = 0; i < 1100; i++) jr_ecrire("appli", "%d %s", i, ligne);       /* environ 1,1 Mo */
    jr_ecrire("module", "Facecam gel\xc3\xa9" "e : derni\xc3\xa8re ligne");
    s = lire_brut(L"journal.log");
    accent = s && strstr(s, "module [") && strstr(s, "Facecam gel\xc3\xa9" "e : derni\xc3\xa8re ligne\r\n") != NULL;
    free(s);
    return accent && existe(L"journal.log.old") && taille(L"journal.log.old") < JR_MAX_OCTETS
        && taille(L"journal.log.old") > JR_MAX_OCTETS / 2;
}

/* journal du module (journal.log, dossier du module), de la fenetre (journal-fenetre.log, dossier des reglages),
   ou aucun */
static void test_journal_cibles(void)
{
    char *s;
    efface(L"journal.log");
    efface(L"journal-fenetre.log");
    jr_choisir(JR_FENETRE);
    jr_ecrire("appli", "ligne de la fen\xc3\xaatre");
    jr_choisir(JR_AUCUN);
    jr_ecrire("appli", "ligne perdue");
    jr_choisir(JR_MODULE);
    CHECK(!existe(L"journal.log"));
    s = lire_brut(L"journal-fenetre.log");
    CHECK(s && strstr(s, " appli [") && strstr(s, "ligne de la fen\xc3\xaatre\r\n") && !strstr(s, "perdue"));
    free(s);
    jr_ecrire("module", "ligne du module");
    s = lire_brut(L"journal.log");
    CHECK(s && strstr(s, "ligne du module\r\n"));
    free(s);
}

static void test_journal(void)
{
    char *s;
    DWORD e;
    CHECK(journal_au_dela_de_1Mo_devient_old() && taille(L"journal.log") < 1048576);
    efface(L"journal.log");
    SetLastError(1234);
    jr_ecrire("module", "zoom lu : %d, %.1f ms par image, %lld images, %s", 2, 2.24, 14255LL, "NV12");
    e = GetLastError();
    CHECK(e == 1234);
    s = lire_brut(L"journal.log");
    CHECK(s && strstr(s, " module [") && strstr(s, "] zoom lu : 2, 2.2 ms par image, 14255 images, NV12\r\n"));
    CHECK(s && s[4] == '-' && s[7] == '-' && s[10] == ' ' && s[13] == ':' && s[19] == '.');
    free(s);
}

/* ---------- commandes UVC sur un IKsControl factice ---------- */

typedef struct fake_ks fake_ks;
typedef struct {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(fake_ks *self, REFIID riid, void **ppv);
    ULONG (STDMETHODCALLTYPE *AddRef)(fake_ks *self);
    ULONG (STDMETHODCALLTYPE *Release)(fake_ks *self);
    HRESULT (STDMETHODCALLTYPE *KsProperty)(fake_ks *self, PKSPROPERTY p, ULONG pl, void *d, ULONG dl, ULONG *ret);
    HRESULT (STDMETHODCALLTYPE *KsMethod)(fake_ks *self, void *m, ULONG ml, void *d, ULONG dl, ULONG *ret);
    HRESULT (STDMETHODCALLTYPE *KsEvent)(fake_ks *self, void *e, ULONG el, void *d, ULONG dl, ULONG *ret);
} fake_vtbl;

typedef struct { GUID set; ULONG id; LONG value; ULONG flags; } fake_prop;

struct fake_ks {
    const fake_vtbl *lpVtbl;
    fake_prop props[6];
    int nprops;
    int echecs;                 /* nombre de requetes a faire echouer (0x80070018) avant de repondre */
    int appels, tailles_ok;
    ULONG dernier_type, dernier_id, dernier_flags;
    LONG derniere_valeur;
};

static HRESULT STDMETHODCALLTYPE fk_qi(fake_ks *self, REFIID riid, void **ppv)
{
    (void)self; (void)riid;
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE fk_addref(fake_ks *self) { (void)self; return 1; }
static ULONG STDMETHODCALLTYPE fk_release(fake_ks *self) { (void)self; return 1; }
static HRESULT STDMETHODCALLTYPE fk_autre(fake_ks *self, void *m, ULONG ml, void *d, ULONG dl, ULONG *ret)
{
    (void)self; (void)m; (void)ml; (void)d; (void)dl; (void)ret;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE fk_prop(fake_ks *self, PKSPROPERTY p, ULONG pl, void *d, ULONG dl, ULONG *ret)
{
    KSPROPERTY_VIDEOPROCAMP_S *s = (KSPROPERTY_VIDEOPROCAMP_S *)d;
    int i;
    self->appels++;
    if (pl == 40 && dl == 40 && (void *)p == d) self->tailles_ok++;
    self->dernier_type = p->Flags;
    self->dernier_id = p->Id;
    if (self->echecs > 0) { self->echecs--; return (HRESULT)0x80070018L; }
    for (i = 0; i < self->nprops; i++) {
        fake_prop *f = &self->props[i];
        if (!IsEqualGUID(&f->set, &p->Set) || f->id != p->Id) continue;
        if (p->Flags == KSPROPERTY_TYPE_GET) {
            s->Value = f->value;
            s->Flags = f->flags;
            s->Capabilities = KSPROPERTY_VIDEOPROCAMP_FLAGS_AUTO | KSPROPERTY_VIDEOPROCAMP_FLAGS_MANUAL;
        } else if (p->Flags == KSPROPERTY_TYPE_SET) {
            f->value = s->Value;
            f->flags = s->Flags;
            self->derniere_valeur = s->Value;
            self->dernier_flags = s->Flags;
        } else {
            return E_INVALIDARG;
        }
        if (ret) *ret = sizeof *s;
        return S_OK;
    }
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

static const fake_vtbl FAKE_VTBL = { fk_qi, fk_addref, fk_release, fk_prop, fk_autre, fk_autre };

static const GUID PROCAMP = { 0xC6E13360, 0x30AC, 0x11D0, { 0xA1, 0x8C, 0x00, 0xA0, 0xC9, 0x11, 0x89, 0x56 } };
static const GUID CAMCTRL = { 0xC6E13370, 0x30AC, 0x11D0, { 0xA1, 0x8C, 0x00, 0xA0, 0xC9, 0x11, 0x89, 0x56 } };

static void fake_init(fake_ks *k)
{
    memset(k, 0, sizeof *k);
    k->lpVtbl = &FAKE_VTBL;
    k->props[0].set = PROCAMP; k->props[0].id = KSPROPERTY_VIDEOPROCAMP_BRIGHTNESS;
    k->props[0].value = 128; k->props[0].flags = KSPROPERTY_VIDEOPROCAMP_FLAGS_MANUAL;
    k->props[1].set = PROCAMP; k->props[1].id = KSPROPERTY_VIDEOPROCAMP_CONTRAST;
    k->props[1].value = 3; k->props[1].flags = KSPROPERTY_VIDEOPROCAMP_FLAGS_MANUAL;
    k->props[2].set = PROCAMP; k->props[2].id = KSPROPERTY_VIDEOPROCAMP_WHITEBALANCE;
    k->props[2].value = 3200; k->props[2].flags = KSPROPERTY_VIDEOPROCAMP_FLAGS_AUTO;
    k->props[3].set = CAMCTRL; k->props[3].id = KSPROPERTY_CAMERACONTROL_ZOOM;
    k->props[3].value = 2; k->props[3].flags = KSPROPERTY_CAMERACONTROL_FLAGS_MANUAL;
    k->props[4].set = CAMCTRL; k->props[4].id = KSPROPERTY_CAMERACONTROL_EXPOSURE;
    k->props[4].value = -6; k->props[4].flags = KSPROPERTY_CAMERACONTROL_FLAGS_AUTO;
    k->nprops = 5;
}

static void test_uvc(void)
{
    fake_ks k;
    cam_ops ops;
    int v = 0;

    fake_init(&k);
    uvc_cam_ops((struct IKsControl *)(void *)&k, &ops);
    CHECK(ops.get && ops.set);

    /* lecture : propriete et tampon de 40 octets, meme structure */
    CHECK(ops.get(ops.ctx, CTL_LUMINOSITE, &v) == 0 && v == 128 && k.appels == 1 && k.tailles_ok == 1);
    CHECK(k.dernier_type == KSPROPERTY_TYPE_GET && k.dernier_id == KSPROPERTY_VIDEOPROCAMP_BRIGHTNESS);
    CHECK(ops.get(ops.ctx, CTL_CONTRASTE, &v) == 0 && v == 3);
    CHECK(ops.get(ops.ctx, CTL_KELVIN, &v) == 0 && v == 3200);
    CHECK(ops.get(ops.ctx, CTL_BB_AUTO, &v) == 0 && v == 1);
    CHECK(ops.get(ops.ctx, CTL_ZOOM, &v) == 0 && v == 2);
    CHECK(ops.get(ops.ctx, CTL_EXPO_AUTO, &v) == 0 && v == 1);

    /* premiere requete en echec (0x80070018) : refaite une fois */
    k.appels = 0;
    k.echecs = 1;
    CHECK(ops.get(ops.ctx, CTL_ZOOM, &v) == 0 && v == 2 && k.appels == 2);
    k.appels = 0;
    k.echecs = 2;
    v = 99;
    CHECK(ops.get(ops.ctx, CTL_ZOOM, &v) != 0 && v == 99 && k.appels == 2);
    k.appels = 0;
    k.echecs = 1;
    CHECK(ops.set(ops.ctx, CTL_LUMINOSITE, 200) == 0 && k.props[0].value == 200 && k.appels == 2);

    /* reglages : manuel, valeur donnee */
    CHECK(ops.set(ops.ctx, CTL_CONTRASTE, 5) == 0 && k.props[1].value == 5
          && k.props[1].flags == KSPROPERTY_VIDEOPROCAMP_FLAGS_MANUAL);
    CHECK(k.dernier_type == KSPROPERTY_TYPE_SET);
    CHECK(ops.set(ops.ctx, CTL_KELVIN, 5600) == 0 && k.props[2].value == 5600
          && k.props[2].flags == KSPROPERTY_VIDEOPROCAMP_FLAGS_MANUAL);
    CHECK(ops.get(ops.ctx, CTL_BB_AUTO, &v) == 0 && v == 0);
    /* auto : la valeur en vigueur est relue et renvoyee avec le drapeau */
    k.appels = 0;
    CHECK(ops.set(ops.ctx, CTL_BB_AUTO, 1) == 0 && k.props[2].flags == KSPROPERTY_VIDEOPROCAMP_FLAGS_AUTO
          && k.props[2].value == 5600 && k.appels == 2 && k.tailles_ok > 0);
    CHECK(ops.set(ops.ctx, CTL_BB_AUTO, 0) == 0 && k.props[2].flags == KSPROPERTY_VIDEOPROCAMP_FLAGS_MANUAL
          && k.props[2].value == 5600);
    CHECK(ops.set(ops.ctx, CTL_ZOOM, 1) == 0 && k.props[3].value == 1
          && k.props[3].flags == KSPROPERTY_CAMERACONTROL_FLAGS_MANUAL);
    CHECK(ops.set(ops.ctx, CTL_EXPO_AUTO, 0) == 0 && k.props[4].flags == KSPROPERTY_CAMERACONTROL_FLAGS_MANUAL
          && k.props[4].value == -6);
    CHECK(ops.get(ops.ctx, CTL_EXPO_AUTO, &v) == 0 && v == 0);
    CHECK(ops.set(ops.ctx, CTL_EXPO_AUTO, 1) == 0 && k.props[4].flags == KSPROPERTY_CAMERACONTROL_FLAGS_AUTO);
    /* reglage d'un drapeau dont la lecture echoue deux fois : rien n'est envoye */
    k.appels = 0;
    k.echecs = 2;
    CHECK(ops.set(ops.ctx, CTL_BB_AUTO, 1) != 0 && k.appels == 2);
    CHECK(ops.get(ops.ctx, CTL_NB, &v) != 0 && ops.set(ops.ctx, CTL_NB, 0) != 0);
    CHECK(ops.get(ops.ctx, CTL_LUMINOSITE, NULL) != 0);

    /* sans IKsControl : tout echoue, sans planter */
    uvc_cam_ops(NULL, &ops);
    CHECK(ops.get(ops.ctx, CTL_ZOOM, &v) != 0 && ops.set(ops.ctx, CTL_ZOOM, 1) != 0);
}

int main(void)
{
    cree_dossier();
    test_reglages();
    test_mtime();
    test_pixels();
    test_commande();
    test_commande_abimee();
    test_jonction();
    test_renommer();
    test_etat();
    test_journal();
    test_journal_cibles();
    test_uvc();
    supprime_dossier();
    df_dossier(NULL);
    FIN("test_win");
}
