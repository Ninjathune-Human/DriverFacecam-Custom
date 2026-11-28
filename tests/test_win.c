/* test_win.c - tests des modules Windows : donnees (dossier du module et dossier des reglages), journal, commandes
   UVC (lances en CI sur windows-latest). */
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
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "check.h"
#include "donnees.h"
#include "journal.h"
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
    test_etat();
    test_journal();
    test_journal_cibles();
    test_uvc();
    supprime_dossier();
    df_dossier(NULL);
    FIN("test_win");
}
