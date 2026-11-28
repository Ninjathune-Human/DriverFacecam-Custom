/* install.c - installation, desinstallation, reactivation et relance de DriverFacecam (Windows). Port en C des
   fonctions eprouvees de l'essai (essai/src/setup.cpp) : CreateVcam/Install, StopService, PrepareDataDir,
   RelaunchElevated, InstanceId et RunPnputil.
   Securite : aucun processus eleve ou SYSTEM n'ecrit dans un dossier modifiable par les utilisateurs. L'installeur
   et le desinstalleur ecrivent dans le dossier du module (lecture seule pour les utilisateurs) ; dans le dossier
   des reglages (modifiable par les utilisateurs) ils ne font que poser les droits a la creation et supprimer, par
   des poignees verifiees, les fichiers a la desinstallation. La relance (SYSTEM) ne touche a aucun des deux et note
   ses etapes au journal Application. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4201 4214)   /* en-tetes du SDK : struct ou union anonymes, champs de bits */
#endif
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <knownfolders.h>
#include <oleauto.h>
#include <taskschd.h>
#include <sddl.h>
#include <aclapi.h>
#include <psapi.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "donnees.h"
#include "facecam.h"
#include "install.h"
#include "instpur.h"
#include "journal.h"
#include "vcamreg.h"
#include "version.h"

#define ORIGINE "appli"
#define TEXTE_MAX 1024
#define ID_MAX 512
#define CHEMIN_MAX (MAX_PATH + 64)

#define ESSAI_CLE_CLSID L"SOFTWARE\\Classes\\CLSID\\" VC_ESSAI_CLSID
#define CLE_CLSID L"SOFTWARE\\Classes\\CLSID\\" VC_CLSID
#define CLE_JOURNAL L"SYSTEM\\CurrentControlSet\\Services\\EventLog\\Application\\"
#define CLE_SOURCE CLE_JOURNAL L"DriverFacecam"
#define CLE_SOURCE_ESSAI CLE_JOURNAL L"FacecamVCam-essai"
#define CLE_DESINSTALLATION L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\DriverFacecam"
#define MESSAGES_EVENEMENTS L"%SystemRoot%\\Microsoft.NET\\Framework64\\v4.0.30319\\EventLogMessages.dll"
/* Droits poses a la creation (rien n'est herite de ProgramData), proprietaire Administrateurs :
   - dossier du module : SYSTEM et administrateurs tout, Service local (le module) modifier, utilisateurs lire ;
   - dossier des reglages : SYSTEM et administrateurs tout, utilisateurs (la fenetre) modifier, Service local lire. */
#define SDDL_MODULE L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;LS)(A;OICI;0x1200a9;;;BU)"
#define SDDL_REGLAGES L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;BU)(A;OICI;0x1200a9;;;LS)"
/* Cle de la relance : heure du dernier redemarrage, ecrite par SYSTEM ; personne d'autre ne peut l'ecrire. Sans
   heritage (pas de sous-cle) : SetSecurityInfo n'a rien a propager. */
#define CLE_DRIVER L"SOFTWARE\\DriverFacecam"
#define VALEUR_RELANCE L"DerniereRelance"
#define SDDL_CLE_DRIVER L"O:BAD:P(A;;KA;;;SY)(A;;KA;;;BA)"
#define JOURNAL_TEXTE L"C:\\ProgramData\\DriverFacecam\\journal.log"
#define REFUS_DOSSIER ERROR_BAD_PATHNAME  /* garder_dossier : jonction ou fichier a la place du dossier */

#define RES_DLL 102
#define RES_PIXELS 103

/* FileDispositionInfoEx (Windows 10 1607) et ses drapeaux, declares ici : un seul chemin pour MinGW et MSVC */
#define INFO_DISPOSITION_EX ((FILE_INFO_BY_HANDLE_CLASS)21)
#define DISPO_SUPPRIMER 0x1
#define DISPO_POSIX 0x2                 /* le nom disparait aussitot, meme si le fichier reste ouvert ailleurs */
#define DISPO_SANS_LECTURE_SEULE 0x10
typedef struct {
    DWORD drapeaux;
} dispo_ex;
typedef struct {
    BOOLEAN supprimer;
} dispo;

typedef void (*fn_generique)(void);

static const char version_app[] = APP_VERSION;
static int journal_ok = 0;              /* installation : journal.log utilisable, cite dans les messages d'erreur */

/* --- Outils ------------------------------------------------------------------------------------------- */

/* w en UTF-8 dans buf (vide si impossible), pour le journal. */
static const char *u8(const wchar_t *w, char *buf, int cap)
{
    if (!w || WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, cap, NULL, NULL) <= 0) buf[0] = 0;
    return buf;
}

/* Copie bornee ; 0, ou -1 (dst vide) si src ne tient pas. */
static int copie(wchar_t *dst, size_t cap, const wchar_t *src)
{
    const size_t n = wcslen(src);
    if (n + 1 > cap) {
        if (cap) dst[0] = 0;
        return -1;
    }
    memcpy(dst, src, (n + 1) * sizeof(wchar_t));
    return 0;
}

/* Texte d'un code d'erreur Windows ou d'un HRESULT, suivi du code. */
static void texte_erreur(DWORD code, wchar_t *buf, size_t cap)
{
    wchar_t m[512];
    size_t n;
    DWORD k = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, m, 512, NULL);
    if (k == 0) m[0] = 0;
    n = wcslen(m);
    while (n > 0 && (m[n - 1] == L'\r' || m[n - 1] == L'\n' || m[n - 1] == L' ' || m[n - 1] == L'.')) m[--n] = 0;
    if (code < 0x10000) swprintf(buf, cap, m[0] ? L"%ls (erreur %lu)" : L"%lserreur %lu", m, (unsigned long)code);
    else swprintf(buf, cap, m[0] ? L"%ls (0x%08lx)" : L"%ls0x%08lx", m, (unsigned long)code);
}

void inst_message(UINT icone, const wchar_t *texte)
{
    MessageBoxW(NULL, texte, L"DriverFacecam", icone | MB_OK | MB_SETFOREGROUND);
}

/* Echec d'une etape essentielle : journal et message (qui cite journal.log seulement s'il est utilisable). Rend 1. */
static int echec(const wchar_t *etape, DWORD code)
{
    wchar_t t[TEXTE_MAX], m[TEXTE_MAX + 256];
    char a[256], b[TEXTE_MAX];
    texte_erreur(code, t, TEXTE_MAX);
    jr_ecrire(ORIGINE, "installation : échec, %s : %s", u8(etape, a, sizeof a), u8(t, b, sizeof b));
    if (journal_ok)
        swprintf(m, TEXTE_MAX + 256, L"L'installation a \u00e9chou\u00e9 : %ls.\n\n%ls\n\nJournal : %ls", etape, t,
                 JOURNAL_TEXTE);
    else swprintf(m, TEXTE_MAX + 256, L"L'installation a \u00e9chou\u00e9 : %ls.\n\n%ls", etape, t);
    inst_message(MB_ICONERROR, m);
    return 1;
}

/* Ajoute une etape en echec a la liste des avertissements (separees par une virgule). */
static void avertir(wchar_t *liste, size_t cap, const wchar_t *etape, DWORD code)
{
    wchar_t t[TEXTE_MAX];
    char a[256], b[TEXTE_MAX];
    const size_t n = wcslen(liste);
    texte_erreur(code, t, TEXTE_MAX);
    jr_ecrire(ORIGINE, "installation : %s impossible : %s", u8(etape, a, sizeof a), u8(t, b, sizeof b));
    if (n + wcslen(etape) + 3 < cap) swprintf(liste + n, cap - n, n ? L", %ls" : L"%ls", etape);
}

/* Evenement du journal Application, source « DriverFacecam » (relance, processus SYSTEM). Jamais l'evenement 1,
   qui redeclencherait la tache de relance. */
static void evenement(WORD type, DWORD id, const wchar_t *fmt, ...)
{
    wchar_t texte[8192];
    const wchar_t *chaines[1];
    va_list ap;
    HANDLE h;
    if (!ip_evenement_permis(id)) return;
    va_start(ap, fmt);
    if (vswprintf(texte, 8192, fmt, ap) < 0) texte[8191] = 0;
    va_end(ap);
    h = RegisterEventSourceW(NULL, L"DriverFacecam");
    if (!h) return;
    chaines[0] = texte;
    ReportEventW(h, type, 0, id, NULL, 1, 0, chaines, NULL);
    DeregisterEventSource(h);
}

static int en_usage(DWORD e)
{
    return e == ERROR_SHARING_VIOLATION || e == ERROR_ACCESS_DENIED || e == ERROR_LOCK_VIOLATION
        || e == ERROR_USER_MAPPED_FILE;
}

static int chemin_exe(wchar_t *p, size_t cap)
{
    wchar_t longue[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, p, (DWORD)cap);
    if (n == 0 || n >= cap) return -1;
    n = GetLongPathNameW(p, longue, MAX_PATH);
    if (n > 0 && n < MAX_PATH) copie(p, cap, longue);
    return 0;
}

int inst_est_installe(void)
{
    wchar_t p[MAX_PATH];
    return chemin_exe(p, MAX_PATH) == 0 && ip_meme_chemin(p, INST_EXE);
}

static int version_windows(unsigned long *majeur, unsigned long *build)
{
    typedef LONG (WINAPI *fn_version)(OSVERSIONINFOW *v);
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    const fn_version f = nt ? (fn_version)(fn_generique)GetProcAddress(nt, "RtlGetVersion") : NULL;
    OSVERSIONINFOW v;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    if (!f || f(&v) != 0) return -1;
    *majeur = v.dwMajorVersion;
    *build = v.dwBuildNumber;
    return 0;
}

int inst_windows_ok(void)
{
    unsigned long majeur = 0, build = 0;
    return version_windows(&majeur, &build) == 0 && ip_windows_ok(majeur, build);
}

int inst_eleve(void)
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

int inst_sid_courant(wchar_t *sid, size_t cap)
{
    union {
        TOKEN_USER u;
        BYTE b[256];
    } tok;
    HANDLE t = NULL;
    DWORD n = 0;
    LPWSTR s = NULL;
    int rc = -1;
    if (!sid || cap == 0) return -1;
    sid[0] = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return -1;
    if (GetTokenInformation(t, TokenUser, &tok, sizeof tok, &n) && ConvertSidToStringSidW(tok.u.User.Sid, &s)) {
        rc = copie(sid, cap, s);
        LocalFree(s);
    }
    CloseHandle(t);
    return rc;
}

int inst_lancer_eleve(const wchar_t *args)
{
    wchar_t self[MAX_PATH];
    SHELLEXECUTEINFOW sei;
    DWORD code = 1;
    if (chemin_exe(self, MAX_PATH) != 0) return INST_ECHEC;
    memset(&sei, 0, sizeof sei);
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.lpVerb = L"runas";
    sei.lpFile = self;
    sei.lpParameters = args;
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) return GetLastError() == ERROR_CANCELLED ? INST_ANNULE : INST_ECHEC;
    if (!sei.hProcess) return INST_ECHEC;
    WaitForSingleObject(sei.hProcess, INFINITE);
    if (!GetExitCodeProcess(sei.hProcess, &code)) code = 1;
    CloseHandle(sei.hProcess);
    return (int)code;
}

int inst_lancer(const wchar_t *exe, const wchar_t *args, DWORD attente_ms, DWORD *code)
{
    wchar_t *ligne = ip_ligne_exe(exe, args);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    BOOL ok;
    DWORD e;
    if (code) *code = STILL_ACTIVE;
    if (!ligne) return -1;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    memset(&pi, 0, sizeof pi);
    ok = CreateProcessW(exe, ligne, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    e = ok ? 0 : GetLastError();
    free(ligne);
    if (!ok) {
        SetLastError(e);
        return -1;
    }
    if (attente_ms && WaitForSingleObject(pi.hProcess, attente_ms) == WAIT_OBJECT_0 && code)
        GetExitCodeProcess(pi.hProcess, code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}

/* --- Fichiers par poignee ----------------------------------------------------------------------------- */

/* Garde d'un dossier pendant une operation precise (droits, suppressions) : poignee qui liste le dossier (acces de
   lecture, donc soumis au partage), partagee en lecture seulement, sans suivre de point de reanalyse : tant qu'elle
   reste ouverte, personne ne peut renommer ni supprimer le dossier. Elle n'empeche pas d'en faire une jonction
   s'il est vide (FSCTL_SET_REPARSE_POINT avec le seul droit d'ecrire ses attributs) : aucune ecriture n'est donc
   faite par chemin dans un dossier modifiable par les utilisateurs, chaque fichier y est ouvert sans suivre de lien
   et son chemin final verifie. Une jonction ou un fichier a la place du dossier est refuse (REFUS_DOSSIER).
   plus : droits en plus (securite du dossier). A lacher avant toute attente ou boite de message. */
static HANDLE garder_dossier(const wchar_t *dossier, DWORD plus)
{
    BY_HANDLE_FILE_INFORMATION i;
    HANDLE h = CreateFileW(dossier, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | SYNCHRONIZE | plus, FILE_SHARE_READ,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return h;
    if (!GetFileInformationByHandle(h, &i) || (i.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
        || !(i.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        CloseHandle(h);
        SetLastError(REFUS_DOSSIER);
        return INVALID_HANDLE_VALUE;
    }
    return h;
}

static void lacher_dossier(HANDLE h)
{
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}

/* Chemin final (\\?\C:\...) de la poignee. 0, ou -1. */
static int chemin_final(HANDLE h, wchar_t *out, DWORD cap)
{
    const DWORD n = GetFinalPathNameByHandleW(h, out, cap, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    return n > 0 && n < cap ? 0 : -1;
}

static void liberer_noms(wchar_t **noms, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) free(noms[i]);
    free(noms);
}

/* Noms des fichiers (pas des sous-dossiers) du dossier garde, lus par sa poignee. Tableau alloue de *n noms
   (liberer_noms), NULL si le dossier est vide ou illisible. */
static wchar_t **lister(HANDLE garde, size_t *n)
{
    const DWORD taille = 64 * 1024;
    BYTE *buf = (BYTE *)malloc(taille);
    wchar_t **noms = NULL;
    size_t cap = 0;
    FILE_INFO_BY_HANDLE_CLASS classe = FileIdBothDirectoryRestartInfo;
    *n = 0;
    if (!buf) return NULL;
    while (GetFileInformationByHandleEx(garde, classe, buf, taille)) {      /* ERROR_NO_MORE_FILES : fin */
        const BYTE *p = buf;
        classe = FileIdBothDirectoryInfo;
        for (;;) {
            const FILE_ID_BOTH_DIR_INFO *e = (const FILE_ID_BOTH_DIR_INFO *)p;
            const size_t k = e->FileNameLength / sizeof(wchar_t);
            if (!(e->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) && k > 0) {
                wchar_t *nom = (wchar_t *)malloc((k + 1) * sizeof(wchar_t));
                if (nom && *n == cap) {
                    wchar_t **nv = (wchar_t **)realloc(noms, (cap ? cap * 2 : 32) * sizeof(wchar_t *));
                    if (nv) {
                        noms = nv;
                        cap = cap ? cap * 2 : 32;
                    }
                }
                if (nom && *n < cap) {
                    memcpy(nom, e->FileName, k * sizeof(wchar_t));
                    nom[k] = 0;
                    noms[(*n)++] = nom;
                } else free(nom);
            }
            if (!e->NextEntryOffset) break;
            p += e->NextEntryOffset;
        }
    }
    free(buf);
    return noms;
}

/* Supprime le fichier de la poignee (ouverte avec DELETE) : suppression POSIX, lecture seule ignoree ; a defaut
   (systeme de fichiers sans FileDispositionInfoEx), suppression classique. */
static BOOL disposer(HANDLE h)
{
    dispo_ex x;
    dispo d;
    DWORD e;
    x.drapeaux = DISPO_SUPPRIMER | DISPO_POSIX | DISPO_SANS_LECTURE_SEULE;
    if (SetFileInformationByHandle(h, INFO_DISPOSITION_EX, &x, sizeof x)) return TRUE;
    e = GetLastError();
    if (e != ERROR_INVALID_PARAMETER && e != ERROR_NOT_SUPPORTED && e != ERROR_INVALID_FUNCTION) return FALSE;
    d.supprimer = TRUE;
    return SetFileInformationByHandle(h, FileDispositionInfo, &d, sizeof d);
}

/* Renomme le fichier ou le dossier de la poignee (ouverte avec DELETE) dans son propre dossier : nom simple. */
static BOOL renommer(HANDLE h, const wchar_t *nom)
{
    const size_t n = wcslen(nom);
    const size_t taille = sizeof(FILE_RENAME_INFO) + n * sizeof(wchar_t);
    FILE_RENAME_INFO *r = (FILE_RENAME_INFO *)calloc(1, taille);
    BOOL ok;
    if (!r) return FALSE;
    r->FileNameLength = (DWORD)(n * sizeof(wchar_t));
    memcpy(r->FileName, nom, n * sizeof(wchar_t));
    ok = SetFileInformationByHandle(h, FileRenameInfo, r, (DWORD)taille);
    free(r);
    return ok;
}

/* Supprime nom, fichier du dossier garde dont le chemin final est final_dossier : ouvert sans suivre de lien,
   verifie directement dans ce dossier, supprime par sa poignee. report (Program Files seulement) : un fichier
   utilise (exe en cours, DLL chargee) est renomme a cote en « .supprime » puis supprime au prochain redemarrage ;
   son nom est libre aussitot, une reinstallation avant le redemarrage n'est pas effacee. 0 supprime ou absent,
   1 au redemarrage, 2 laisse (utilise), -1 refuse ou echec. */
static int supprimer_dans(const wchar_t *dossier, const wchar_t *final_dossier, const wchar_t *nom, int report)
{
    static unsigned compteur = 0;
    wchar_t chemin[CHEMIN_MAX], final[CHEMIN_MAX], autre[CHEMIN_MAX];
    BY_HANDLE_FILE_INFORMATION i;
    HANDLE h;
    DWORD e;
    int rc;
    if (swprintf(chemin, CHEMIN_MAX, L"%ls\\%ls", dossier, nom) < 0) return -1;
    h = CreateFileW(chemin, DELETE | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                    FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND) return 0;
        return en_usage(e) ? 2 : -1;
    }
    if (chemin_final(h, final, CHEMIN_MAX) != 0 || !GetFileInformationByHandle(h, &i)
        || (i.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !ip_directement_sous(final_dossier, final)) {
        CloseHandle(h);
        return -1;
    }
    if (disposer(h)) rc = 0;
    else if (!report) rc = 2;
    else if (swprintf(autre, CHEMIN_MAX, L"%ls.%lu-%u.supprime", nom, (unsigned long)GetCurrentProcessId(),
                      ++compteur) > 0
             && renommer(h, autre) && swprintf(chemin, CHEMIN_MAX, L"%ls\\%ls", dossier, autre) > 0
             && MoveFileExW(chemin, NULL, MOVEFILE_DELAY_UNTIL_REBOOT))
        rc = 1;
    else rc = -1;
    CloseHandle(h);
    return rc;
}

/* Supprime le dossier s'il est vide, par une poignee qui ne suit pas de lien : une jonction a sa place est
   supprimee elle-meme (le lien, jamais sa cible). 0, ou -1. */
static int supprimer_dossier_vide(const wchar_t *dossier)
{
    BY_HANDLE_FILE_INFORMATION i;
    dispo d;
    int rc = -1;
    HANDLE h = CreateFileW(dossier, DELETE | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    d.supprimer = TRUE;
    if (GetFileInformationByHandle(h, &i) && (i.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        && SetFileInformationByHandle(h, FileDispositionInfo, &d, sizeof d))   /* refuse si le dossier n'est pas vide */
        rc = 0;
    CloseHandle(h);
    return rc;
}

/* Ligne du journal d'un fichier traite par vider_dossier (r : code de supprimer_dans). */
static void noter_suppression(const wchar_t *dossier, const wchar_t *nom, int r)
{
    char a[CHEMIN_MAX * 3], b[CHEMIN_MAX * 3];
    jr_ecrire(ORIGINE, "  %s\\%s : %s", u8(dossier, a, sizeof a), u8(nom, b, sizeof b),
              r == 0 ? "supprimé" : r == 1 ? "utilisé, supprimé au redémarrage"
              : r == 2 ? "utilisé, laissé" : "refusé ou impossible à supprimer");
}

/* Un essai de supprimer_dans, le dossier garde le temps de cet essai seulement. */
static int supprimer_seul(const wchar_t *dossier, const wchar_t *nom, int report)
{
    wchar_t final[CHEMIN_MAX];
    int r = -1;
    HANDLE garde = garder_dossier(dossier, 0);
    if (garde == INVALID_HANDLE_VALUE) return -1;
    if (chemin_final(garde, final, CHEMIN_MAX) == 0) r = supprimer_dans(dossier, final, nom, report);
    lacher_dossier(garde);
    return r;
}

static void arreter_camera(void);

/* Desinstallation, FacecamVCam.dll chargee par le service camera (garde du dossier lachee) : arret de
   FrameServerMonitor puis FrameServer, comme a l'installation, puis suppression normale retentee 5 s au plus ;
   la mise de cote jusqu'au redemarrage (report) reste le dernier recours. Rend le code de supprimer_dans. */
static int supprimer_dll_chargee(const wchar_t *dossier, const wchar_t *nom, int report)
{
    int r = 2, i;
    jr_ecrire(ORIGINE, "  FacecamVCam.dll utilisée : arrêt du service caméra");
    arreter_camera();
    for (i = 0; i < 20 && r == 2; i++) {
        if (i > 0) Sleep(250);
        r = supprimer_seul(dossier, nom, 0);
    }
    if (r == 2 && report) {
        jr_ecrire(ORIGINE, "  FacecamVCam.dll toujours utilisée : mise de côté jusqu'au redémarrage");
        r = supprimer_seul(dossier, nom, report);
    }
    return r;
}

/* Options de vider_dossier. */
#define VD_REPORT 1     /* Program Files seulement : fichier utilise supprime au redemarrage, dossier aussi */
#define VD_CAMERA 2     /* desinstallation : FacecamVCam.dll utilisee, arret du service camera avant tout report */

/* Supprime les fichiers du dossier (sans ses sous-dossiers) que filtre accepte (NULL : tous), le dossier etant
   garde pendant la liste et les suppressions, puis le dossier s'il est vide. Sans VD_REPORT un fichier utilise est
   laisse. Avec VD_CAMERA, FacecamVCam.dll utilisee est reprise apres la garde (supprimer_dll_chargee). Les fichiers
   deja mis de cote (« .supprime ») sont laisses : ils partent au redemarrage. Rend le nombre de fichiers traites,
   -1 si le dossier est absent ou refuse. */
static int vider_dossier(const wchar_t *dossier, int (*filtre)(const wchar_t *nom), int options)
{
    wchar_t final[CHEMIN_MAX], dll[32];
    char a[CHEMIN_MAX * 3];
    wchar_t **noms;
    size_t n = 0, i;
    const int report = options & VD_REPORT;
    int traites = 0, reportes = 0;
    HANDLE garde = garder_dossier(dossier, 0);
    dll[0] = 0;
    if (garde == INVALID_HANDLE_VALUE) {
        if (GetLastError() == REFUS_DOSSIER)                   /* jonction : le lien est supprime, pas sa cible */
            jr_ecrire(ORIGINE, "  %s : jonction ou fichier, %s", u8(dossier, a, sizeof a),
                      supprimer_dossier_vide(dossier) == 0 ? "lien supprimé" : "laissé tel quel");
        return -1;
    }
    if (chemin_final(garde, final, CHEMIN_MAX) != 0) {
        lacher_dossier(garde);
        return -1;
    }
    noms = lister(garde, &n);
    for (i = 0; i < n; i++) {
        int r;
        if (ip_deja_supprime(noms[i])) {
            reportes++;
            continue;
        }
        if (filtre && !filtre(noms[i])) continue;
        traites++;
        if ((options & VD_CAMERA) && ip_dll_module(noms[i])) {
            r = supprimer_dans(dossier, final, noms[i], 0);
            if (r == 2 && copie(dll, 32, noms[i]) == 0) continue;     /* utilisee : reprise apres la garde */
        } else r = supprimer_dans(dossier, final, noms[i], report);
        if (r == 1) reportes++;
        noter_suppression(dossier, noms[i], r);
    }
    liberer_noms(noms, n);
    lacher_dossier(garde);
    if (dll[0]) {
        const int r = supprimer_dll_chargee(dossier, dll, report);
        if (r == 1) reportes++;
        noter_suppression(dossier, dll, r);
    }
    if (supprimer_dossier_vide(dossier) != 0 && report && reportes > 0)
        MoveFileExW(dossier, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);           /* Program Files : vide au redemarrage */
    return traites;
}

/* Supprime un fichier de Program Files ou du menu Demarrer commun (dossiers des seuls administrateurs) par son
   chemin ; s'il est utilise, il est renomme en « .supprime » puis supprime au redemarrage. 0 supprime ou absent,
   1 au redemarrage, -1 echec (GetLastError). */
static int supprimer_fichier(const wchar_t *chemin)
{
    static unsigned compteur = 0;
    wchar_t autre[MAX_PATH + 32];
    DWORD e;
    SetFileAttributesW(chemin, FILE_ATTRIBUTE_NORMAL);
    if (DeleteFileW(chemin)) return 0;
    e = GetLastError();
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return 0;
    swprintf(autre, MAX_PATH + 32, L"%ls.%lu-%u.supprime", chemin, (unsigned long)GetCurrentProcessId(), ++compteur);
    if (wcslen(autre) < MAX_PATH && MoveFileExW(chemin, autre, 0)) {
        if (MoveFileExW(autre, NULL, MOVEFILE_DELAY_UNTIL_REBOOT)) return 1;
        return -1;
    }
    if (MoveFileExW(chemin, NULL, MOVEFILE_DELAY_UNTIL_REBOOT)) return 1;
    SetLastError(e);
    return -1;
}

/* Ecrit n octets dans chemin (creation : CREATE_ALWAYS ou CREATE_NEW). 0, ou le code d'erreur. Un fichier ouvert
   puis mal ecrit est supprime par sa poignee. */
static DWORD ecrire_fichier(const wchar_t *chemin, const void *data, DWORD n, DWORD creation)
{
    HANDLE h = CreateFileW(chemin, GENERIC_WRITE | DELETE, 0, NULL, creation, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD w = 0, e = 0;
    if (h == INVALID_HANDLE_VALUE) return GetLastError();
    if (!WriteFile(h, data, n, &w, NULL)) e = GetLastError();
    else if (w != n) e = ERROR_WRITE_FAULT;
    if (e) disposer(h);
    if (!CloseHandle(h) && !e) e = GetLastError();
    return e;
}

/* Ressource RCDATA de l'exe. 0, ou -1. */
static int ressource(int id, const void **data, DWORD *n)
{
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(id), RT_RCDATA);
    HGLOBAL g = r ? LoadResource(NULL, r) : NULL;
    *data = g ? LockResource(g) : NULL;
    *n = r ? SizeofResource(NULL, r) : 0;
    return *data && *n ? 0 : -1;
}

static unsigned long long taille_fichier(const wchar_t *chemin)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(chemin, GetFileExInfoStandard, &a)) return 0;
    return ((unsigned long long)a.nFileSizeHigh << 32) | a.nFileSizeLow;
}

/* --- Services, droits, registre ----------------------------------------------------------------------- */

static void arreter_service(const wchar_t *nom)
{
    char a[64];
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    SC_HANDLE s;
    SERVICE_STATUS st;
    int i;
    u8(nom, a, sizeof a);
    if (!scm) {
        jr_ecrire(ORIGINE, "  service %s : gestionnaire inaccessible (erreur %lu)", a, (unsigned long)GetLastError());
        return;
    }
    s = OpenServiceW(scm, nom, SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!s) {
        jr_ecrire(ORIGINE, "  service %s : erreur %lu", a, (unsigned long)GetLastError());
        CloseServiceHandle(scm);
        return;
    }
    memset(&st, 0, sizeof st);
    if (ControlService(s, SERVICE_CONTROL_STOP, &st)) {
        for (i = 0; i < 40 && QueryServiceStatus(s, &st) && st.dwCurrentState != SERVICE_STOPPED; i++) Sleep(250);
        jr_ecrire(ORIGINE, "  service %s arrêté", a);
    } else {
        const DWORD e = GetLastError();
        if (e == ERROR_SERVICE_NOT_ACTIVE) jr_ecrire(ORIGINE, "  service %s : déjà arrêté", a);
        else jr_ecrire(ORIGINE, "  service %s : erreur %lu", a, (unsigned long)e);
    }
    CloseServiceHandle(s);
    CloseServiceHandle(scm);
}

/* Service camera : FrameServerMonitor puis FrameServer, pour que Frame Server lache FacecamVCam.dll ; il repart a
   la demande de la prochaine application et charge alors la DLL en place. */
static void arreter_camera(void)
{
    arreter_service(L"FrameServerMonitor");
    arreter_service(L"FrameServer");
}

/* 1 si le proprietaire de l'objet de la poignee (ouverte avec READ_CONTROL) est Administrateurs ou SYSTEM. */
static int proprietaire_sur(HANDLE h)
{
    PSID proprietaire = NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    int ok;
    if (GetSecurityInfo(h, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &proprietaire, NULL, NULL, NULL, &sd)
        != ERROR_SUCCESS)
        return 0;
    ok = proprietaire && (IsWellKnownSid(proprietaire, WinBuiltinAdministratorsSid)
                          || IsWellKnownSid(proprietaire, WinLocalSystemSid));
    LocalFree(sd);
    return ok;
}

/* 1 si le dossier de la poignee (ouverte avec READ_CONTROL) a deja exactement ce proprietaire et cette DACL
   protegee : rien a reposer (SetSecurityInfo propagerait les ACE heritables aux fichiers et sous-dossiers deja
   la). */
static int droits_identiques(HANDLE h, PSID proprietaire, const ACL *dacl)
{
    PSID p = NULL;
    PACL d = NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    SECURITY_DESCRIPTOR_CONTROL c = 0;
    DWORD rev = 0;
    int ok;
    if (GetSecurityInfo(h, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &p, NULL, &d, NULL,
                        &sd) != ERROR_SUCCESS)
        return 0;
    ok = p && d && EqualSid(p, proprietaire) && GetSecurityDescriptorControl(sd, &c, &rev)
      && (c & SE_DACL_PROTECTED) && d->AclSize == dacl->AclSize && memcmp(d, dacl, dacl->AclSize) == 0;
    LocalFree(sd);
    return ok;
}

/* Renomme a cote, par une poignee qui ne suit pas de lien, ce qui occupe la place de dossier (dossier d'un autre
   proprietaire, jonction ou fichier) : <base>.ancien-<horodatage>, nom rendu dans nom. 0, ou le code. */
static DWORD mettre_de_cote(const wchar_t *dossier, const wchar_t *base, wchar_t *nom, size_t cap)
{
    SYSTEMTIME t;
    HANDLE h;
    DWORD e = 0;
    GetLocalTime(&t);
    if (ip_nom_ancien(nom, cap, base, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond) != 0)
        return ERROR_BUFFER_OVERFLOW;
    h = CreateFileW(dossier, DELETE | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) e = GetLastError();
    else {
        if (!renommer(h, nom)) e = GetLastError();
        CloseHandle(h);
    }
    if (e) nom[0] = 0;
    return e;
}

/* Prepare dossier avec les droits sddl (proprietaire Administrateurs, DACL protegee) :
   - absent : cree avec ces droits (CreateDirectoryW et son descripteur : rien n'est herite de ProgramData) ;
   - present, a Administrateurs ou a SYSTEM : droits et proprietaire reposes par la poignee de garde
     (SetSecurityInfo), lachee aussitot, seulement s'ils different (dossier d'une version anterieure) ;
   - present a un autre proprietaire, ou jonction ou fichier a sa place, ou droits qui refusent les administrateurs :
     l'occupant est mis de cote (<base>.ancien-<horodatage>, nom rendu dans ancien) et un dossier neuf est cree.
   0, ou le code. */
static DWORD preparer_dossier(const wchar_t *dossier, const wchar_t *sddl, const wchar_t *base, wchar_t *ancien,
                              size_t cap)
{
    const DWORD droits = READ_CONTROL | WRITE_DAC | WRITE_OWNER;
    SECURITY_ATTRIBUTES sa;
    PSECURITY_DESCRIPTOR sd = NULL;
    PACL dacl = NULL;
    PSID proprietaire = NULL;
    BOOL present = FALSE, defaut = FALSE;
    DWORD e = 0;
    int essai;
    ancien[0] = 0;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, NULL)) return GetLastError();
    if (!GetSecurityDescriptorDacl(sd, &present, &dacl, &defaut)
        || !GetSecurityDescriptorOwner(sd, &proprietaire, &defaut)) {
        e = GetLastError();
        LocalFree(sd);
        return e;
    }
    sa.nLength = sizeof sa;
    sa.lpSecurityDescriptor = sd;
    sa.bInheritHandle = FALSE;
    for (essai = 0;; essai++) {
        HANDLE garde;
        if (CreateDirectoryW(dossier, &sa)) {                      /* neuf, avec ses droits */
            e = 0;
            break;
        }
        e = GetLastError();
        if (e != ERROR_ALREADY_EXISTS) break;
        garde = garder_dossier(dossier, droits);
        if (garde == INVALID_HANDLE_VALUE) {
            /* jonction ou fichier, ou dossier dont les droits refusent les administrateurs : mis de cote (le
               renommage passe par le droit de suppression des administrateurs sur le dossier parent) */
            e = GetLastError();
            if (e != REFUS_DOSSIER && e != ERROR_ACCESS_DENIED) break;
        } else if (proprietaire_sur(garde)) {
            e = droits_identiques(garde, proprietaire, dacl)
                    ? 0
                    : SetSecurityInfo(garde, SE_FILE_OBJECT,
                                      OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION
                                          | PROTECTED_DACL_SECURITY_INFORMATION,
                                      proprietaire, NULL, dacl, NULL);
            lacher_dossier(garde);
            break;
        } else lacher_dossier(garde);
        if (essai > 0) {                                           /* recree aussitot par quelqu'un d'autre */
            e = ERROR_ACCESS_DENIED;
            break;
        }
        e = mettre_de_cote(dossier, base, ancien, cap);
        if (e) break;
    }
    LocalFree(sd);
    return e;
}

static LSTATUS ecrire_texte(HKEY k, const wchar_t *nom, DWORD type, const wchar_t *v)
{
    return RegSetValueExW(k, nom, 0, type, (const BYTE *)v, (DWORD)((wcslen(v) + 1) * sizeof(wchar_t)));
}

static LSTATUS ecrire_nombre(HKEY k, const wchar_t *nom, DWORD v)
{
    return RegSetValueExW(k, nom, 0, REG_DWORD, (const BYTE *)&v, sizeof v);
}

/* Supprime une cle de HKLM et note au journal ce qui a ete fait. */
static void supprimer_cle(const wchar_t *cle)
{
    char a[512];
    const LSTATUS s = RegDeleteTreeW(HKEY_LOCAL_MACHINE, cle);
    if (s == ERROR_SUCCESS) jr_ecrire(ORIGINE, "  clé HKLM\\%s supprimée", u8(cle, a, sizeof a));
    else if (s != ERROR_FILE_NOT_FOUND)
        jr_ecrire(ORIGINE, "  clé HKLM\\%s : erreur %ld", u8(cle, a, sizeof a), (long)s);
}

/* Cle HKLM\SOFTWARE\DriverFacecam (heure de la derniere relance), creee au besoin avec ses droits (SYSTEM et
   Administrateurs seulement, sans heritage). reposer (installeur) : droits reposes sur une cle deja la, et leur
   echec rendu ; sinon (relance) la cle sert telle quelle. */
static LSTATUS ouvrir_cle_driver(HKEY *k, int reposer)
{
    SECURITY_ATTRIBUTES sa;
    PSECURITY_DESCRIPTOR sd = NULL;
    PACL dacl = NULL;
    BOOL present = FALSE, defaut = FALSE;
    DWORD creation = 0;
    LSTATUS s;
    *k = NULL;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(SDDL_CLE_DRIVER, SDDL_REVISION_1, &sd, NULL))
        return (LSTATUS)GetLastError();
    sa.nLength = sizeof sa;
    sa.lpSecurityDescriptor = sd;
    sa.bInheritHandle = FALSE;
    s = RegCreateKeyExW(HKEY_LOCAL_MACHINE, CLE_DRIVER, 0, NULL, 0,
                        KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_ENUMERATE_SUB_KEYS | READ_CONTROL
                            | (reposer ? WRITE_DAC : 0),
                        &sa, k, &creation);
    if (s == ERROR_SUCCESS && reposer && creation == REG_OPENED_EXISTING_KEY) {
        if (!GetSecurityDescriptorDacl(sd, &present, &dacl, &defaut)) s = (LSTATUS)GetLastError();
        else s = (LSTATUS)SetSecurityInfo(*k, SE_REGISTRY_KEY,
                                          DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, NULL, NULL,
                                          dacl, NULL);
        if (s != ERROR_SUCCESS) {
            RegCloseKey(*k);
            *k = NULL;
        }
    }
    LocalFree(sd);
    return s;
}

/* Source « DriverFacecam » du journal Application : le module y signale les gels (evenement 1), la relance y
   note ce qu'elle fait (evenements 2 et suivants). */
static LSTATUS enregistrer_source(void)
{
    HKEY k = NULL;
    LSTATUS s = RegCreateKeyExW(HKEY_LOCAL_MACHINE, CLE_SOURCE, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL);
    if (s != ERROR_SUCCESS) return s;
    s = ecrire_texte(k, L"EventMessageFile", REG_EXPAND_SZ, MESSAGES_EVENEMENTS);
    if (s == ERROR_SUCCESS) s = ecrire_nombre(k, L"TypesSupported", 7);
    RegCloseKey(k);
    return s;
}

/* Entree « DriverFacecam Custom » des applications installees. */
static LSTATUS enregistrer_desinstallation(void)
{
    wchar_t version[32];
    wchar_t *desinstaller = ip_desinstallation(INST_EXE);
    const unsigned long long octets = taille_fichier(INST_EXE) + taille_fichier(INST_DLL);
    HKEY k = NULL;
    LSTATUS s;
    if (!desinstaller) return ERROR_NOT_ENOUGH_MEMORY;
    if (MultiByteToWideChar(CP_UTF8, 0, version_app, -1, version, 32) <= 0) copie(version, 32, L"0.0.0");
    s = RegCreateKeyExW(HKEY_LOCAL_MACHINE, CLE_DESINSTALLATION, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL);
    if (s == ERROR_SUCCESS) {
        s = ecrire_texte(k, L"DisplayName", REG_SZ, L"DriverFacecam Custom");
        if (s == ERROR_SUCCESS) s = ecrire_texte(k, L"DisplayVersion", REG_SZ, version);
        if (s == ERROR_SUCCESS) s = ecrire_texte(k, L"Publisher", REG_SZ, L"Ninjathune");
        if (s == ERROR_SUCCESS) s = ecrire_texte(k, L"DisplayIcon", REG_SZ, INST_EXE);
        if (s == ERROR_SUCCESS) s = ecrire_texte(k, L"UninstallString", REG_SZ, desinstaller);
        if (s == ERROR_SUCCESS) s = ecrire_nombre(k, L"NoModify", 1);
        if (s == ERROR_SUCCESS) s = ecrire_nombre(k, L"NoRepair", 1);
        if (s == ERROR_SUCCESS) s = ecrire_nombre(k, L"EstimatedSize", (DWORD)((octets + 1023) / 1024));
        RegCloseKey(k);
    }
    free(desinstaller);
    return s;
}

/* DllRegisterServer ou DllUnregisterServer de la DLL installee (ses dependances : son dossier et System32). */
static HRESULT appeler_dll(const char *fonction)
{
    typedef HRESULT (STDAPICALLTYPE *fn_reg)(void);
    HMODULE m = LoadLibraryExW(INST_DLL, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    fn_reg f;
    HRESULT hr;
    if (!m) return HRESULT_FROM_WIN32(GetLastError());
    f = (fn_reg)(fn_generique)GetProcAddress(m, fonction);
    hr = f ? f() : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    FreeLibrary(m);
    return hr;
}

/* --- Raccourci ---------------------------------------------------------------------------------------- */

/* <menu Demarrer commun>\DriverFacecam.lnk. 0, ou -1. */
static int chemin_raccourci(wchar_t *out, size_t cap)
{
    PWSTR p = NULL;
    int rc;
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_CommonPrograms, 0, NULL, &p))) return -1;
    rc = swprintf(out, cap, L"%ls\\DriverFacecam.lnk", p) < 0 ? -1 : 0;
    CoTaskMemFree(p);
    return rc;
}

static HRESULT creer_raccourci(void)
{
    wchar_t lnk[MAX_PATH];
    IShellLinkW *l = NULL;
    IPersistFile *f = NULL;
    HRESULT hr;
    if (chemin_raccourci(lnk, MAX_PATH) != 0) return E_FAIL;
    hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&l);
    if (FAILED(hr)) return hr;
    hr = l->lpVtbl->SetPath(l, INST_EXE);
    if (SUCCEEDED(hr)) hr = l->lpVtbl->SetWorkingDirectory(l, INST_DIR);
    if (SUCCEEDED(hr)) hr = l->lpVtbl->SetDescription(l, L"R\u00e9glages de \u00ab Facecam corrig\u00e9e \u00bb");
    if (SUCCEEDED(hr)) hr = l->lpVtbl->SetIconLocation(l, INST_EXE, 0);
    if (SUCCEEDED(hr)) hr = l->lpVtbl->QueryInterface(l, &IID_IPersistFile, (void **)&f);
    if (SUCCEEDED(hr)) {
        hr = f->lpVtbl->Save(f, lnk, TRUE);
        f->lpVtbl->Release(f);
    }
    l->lpVtbl->Release(l);
    return hr;
}

static void supprimer_raccourci(void)
{
    wchar_t lnk[MAX_PATH];
    if (chemin_raccourci(lnk, MAX_PATH) == 0 && supprimer_fichier(lnk) == 0)
        jr_ecrire(ORIGINE, "  raccourci du menu Démarrer supprimé");
}

/* --- Taches planifiees -------------------------------------------------------------------------------- */

static HRESULT planificateur(ITaskService **svc, ITaskFolder **racine)
{
    VARIANT vide;
    BSTR chemin;
    HRESULT hr;
    *svc = NULL;
    *racine = NULL;
    hr = CoCreateInstance(&CLSID_TaskScheduler, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskService, (void **)svc);
    if (FAILED(hr)) return hr;
    VariantInit(&vide);
    hr = (*svc)->lpVtbl->Connect(*svc, vide, vide, vide, vide);
    if (SUCCEEDED(hr)) {
        chemin = SysAllocString(L"\\");
        hr = chemin ? (*svc)->lpVtbl->GetFolder(*svc, chemin, racine) : E_OUTOFMEMORY;
        SysFreeString(chemin);
    }
    if (FAILED(hr)) {
        (*svc)->lpVtbl->Release(*svc);
        *svc = NULL;
        *racine = NULL;
    }
    return hr;
}

static void fermer_planificateur(ITaskService *svc, ITaskFolder *racine)
{
    if (racine) racine->lpVtbl->Release(racine);
    if (svc) svc->lpVtbl->Release(svc);
}

/* Enregistre (cree ou remplace) la tache nom decrite par xml, pour le compte et le type de connexion du XML. Si
   le compte passe en parametre est refuse, nouvel essai avec le principal du XML seul. */
static HRESULT enregistrer_tache(ITaskFolder *racine, const wchar_t *nom, const wchar_t *xml, const wchar_t *compte,
                                 TASK_LOGON_TYPE type)
{
    BSTR b_nom = SysAllocString(nom), b_xml = SysAllocString(xml);
    VARIANT util, vide;
    IRegisteredTask *t = NULL;
    HRESULT hr;
    char a[256];
    VariantInit(&util);
    VariantInit(&vide);
    V_VT(&util) = VT_BSTR;
    V_BSTR(&util) = SysAllocString(compte);
    if (!b_nom || !b_xml || !V_BSTR(&util)) hr = E_OUTOFMEMORY;
    else {
        hr = racine->lpVtbl->RegisterTask(racine, b_nom, b_xml, TASK_CREATE_OR_UPDATE, util, vide, type, vide, &t);
        if (FAILED(hr)) {
            const HRESULT h1 = hr;
            hr = racine->lpVtbl->RegisterTask(racine, b_nom, b_xml, TASK_CREATE_OR_UPDATE, vide, vide, type, vide, &t);
            jr_ecrire(ORIGINE, "  tâche %s : refusée avec le compte (0x%08lx), principal du XML seul : 0x%08lx",
                      u8(nom, a, sizeof a), (unsigned long)h1, (unsigned long)hr);
        }
    }
    if (t) t->lpVtbl->Release(t);
    VariantClear(&util);
    SysFreeString(b_nom);
    SysFreeString(b_xml);
    return hr;
}

static HRESULT supprimer_tache(ITaskFolder *racine, const wchar_t *nom)
{
    BSTR b = SysAllocString(nom);
    HRESULT hr = b ? racine->lpVtbl->DeleteTask(racine, b, 0) : E_OUTOFMEMORY;
    char a[256];
    SysFreeString(b);
    if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) hr = S_FALSE;
    jr_ecrire(ORIGINE, "  tâche %s : %s (0x%08lx)", u8(nom, a, sizeof a),
              hr == S_OK ? "supprimée" : hr == S_FALSE ? "absente" : "suppression impossible", (unsigned long)hr);
    return hr;
}

/* Lance la tache nom (IRegisteredTask::Run). */
static HRESULT lancer_tache(const wchar_t *nom)
{
    ITaskService *svc;
    ITaskFolder *racine;
    IRegisteredTask *t = NULL;
    IRunningTask *r = NULL;
    VARIANT vide;
    BSTR b;
    HRESULT hr = planificateur(&svc, &racine);
    if (FAILED(hr)) return hr;
    VariantInit(&vide);
    b = SysAllocString(nom);
    hr = b ? racine->lpVtbl->GetTask(racine, b, &t) : E_OUTOFMEMORY;
    SysFreeString(b);
    if (SUCCEEDED(hr)) {
        hr = t->lpVtbl->Run(t, vide, &r);
        if (r) r->lpVtbl->Release(r);
        t->lpVtbl->Release(t);
    }
    fermer_planificateur(svc, racine);
    return hr;
}

/* --- Installation ------------------------------------------------------------------------------------- */

/* Compte de la tache de reactivation : DOMAINE\nom de l'utilisateur, ou le SID s'il n'a pas de nom lisible. */
static DWORD compte_depuis_sid(const wchar_t *texte, wchar_t *compte, size_t cap)
{
    PSID sid = NULL;
    wchar_t nom[256], dom[256];
    DWORD cn = 256, cd = 256;
    SID_NAME_USE u = SidTypeUnknown;
    BOOL ok;
    if (!ConvertStringSidToSidW(texte, &sid)) return GetLastError();
    ok = LookupAccountSidW(NULL, sid, nom, &cn, dom, &cd, &u) && u == SidTypeUser && nom[0];
    LocalFree(sid);
    if (ok && dom[0]) swprintf(compte, cap, L"%ls\\%ls", dom, nom);
    else if (ok) copie(compte, cap, nom);
    else copie(compte, cap, texte);
    return compte[0] ? 0 : ERROR_INVALID_SID;
}

/* Etape 2 : retrait de l'essai du 28/11 (camera, enregistrement COM, source d'evenements, fichiers connus). */
static void retirer_essai(void)
{
    jr_ecrire(ORIGINE, "installation : retrait de l'essai");
    vc_retirer(VC_ESSAI_CLSID);
    supprimer_cle(ESSAI_CLE_CLSID);
    supprimer_cle(CLE_SOURCE_ESSAI);
    vider_dossier(L"C:\\Program Files\\FacecamVCam", ip_fichier_essai, VD_REPORT);
    vider_dossier(L"C:\\Program Files\\FacecamVCam-essai-v2", ip_fichier_essai, VD_REPORT);
    vider_dossier(L"C:\\ProgramData\\FacecamVCam", ip_fichier_essai, 0);   /* modifiable par les utilisateurs */
}

/* Ouvre l'exe courant en lecture, partage en lecture seulement (plus personne ne peut l'ecrire, le renommer ni
   le remplacer), apres avoir verifie que c'est bien l'image qui tourne : meme fichier (volume et identifiant) que
   celui projete a l'adresse du module (GetMappedFileNameW). L'exe telecharge est dans un dossier de l'utilisateur :
   sans cette verification, un autre fichier mis a sa place serait copie dans Program Files. */
static HANDLE ouvrir_image(const wchar_t *self)
{
    wchar_t projete[CHEMIN_MAX], chemin[CHEMIN_MAX + 16];
    BY_HANDLE_FILE_INFORMATION a, b;
    HANDLE h, v = INVALID_HANDLE_VALUE;
    DWORD n;
    BOOL ok;
    h = CreateFileW(self, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return h;
    n = K32GetMappedFileNameW(GetCurrentProcess(), (LPVOID)GetModuleHandleW(NULL), projete, CHEMIN_MAX);
    if (n > 0 && n < CHEMIN_MAX && swprintf(chemin, CHEMIN_MAX + 16, L"\\\\?\\GLOBALROOT%ls", projete) > 0)
        v = CreateFileW(chemin, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                        OPEN_EXISTING, 0, NULL);
    ok = v != INVALID_HANDLE_VALUE && GetFileInformationByHandle(h, &a) && GetFileInformationByHandle(v, &b)
      && a.dwVolumeSerialNumber == b.dwVolumeSerialNumber && a.nFileIndexHigh == b.nFileIndexHigh
      && a.nFileIndexLow == b.nFileIndexLow;
    if (v != INVALID_HANDLE_VALUE) CloseHandle(v);
    if (!ok) {
        CloseHandle(h);
        SetLastError(ERROR_FILE_INVALID);
        return INVALID_HANDLE_VALUE;
    }
    return h;
}

/* Contenu de l'image en cours (ouvrir_image), alloue (free), taille dans *n. 0, ou le code d'erreur. */
static DWORD lire_image(const wchar_t *self, BYTE **data, DWORD *n)
{
    LARGE_INTEGER t;
    DWORD total = 0, e = 0;
    HANDLE h = ouvrir_image(self);
    *data = NULL;
    *n = 0;
    if (h == INVALID_HANDLE_VALUE) return GetLastError();
    if (!GetFileSizeEx(h, &t) || t.QuadPart <= 0 || t.QuadPart > 64LL * 1024 * 1024) e = ERROR_FILE_INVALID;
    else if (!(*data = (BYTE *)malloc((size_t)t.QuadPart))) e = ERROR_NOT_ENOUGH_MEMORY;
    while (!e && total < (DWORD)t.QuadPart) {
        DWORD lu = 0;
        if (!ReadFile(h, *data + total, (DWORD)t.QuadPart - total, &lu, NULL)) e = GetLastError();
        else if (lu == 0) e = ERROR_HANDLE_EOF;
        total += lu;
    }
    CloseHandle(h);
    if (e) {
        free(*data);
        *data = NULL;
        return e;
    }
    *n = total;
    return 0;
}

/* Etape 3, l'exe : l'image en cours (lue par une poignee verifiee) ecrite dans Program Files, apres au plus 10 s
   d'attente si l'ancien tourne encore (mise a jour lancee depuis la fenetre). Au-dela, l'ancien est mis de cote et
   supprime au redemarrage. 0, ou le code. */
static DWORD copier_exe(const wchar_t *source)
{
    BYTE *data;
    DWORD n, e;
    int i;
    if (ip_meme_chemin(source, INST_EXE)) return 0;
    e = lire_image(source, &data, &n);
    if (e) return e;
    for (i = 0; i <= 40; i++) {
        e = ecrire_fichier(INST_EXE, data, n, CREATE_ALWAYS);
        if (!en_usage(e)) break;
        if (i == 0) jr_ecrire(ORIGINE, "  ancien DriverFacecam.exe encore utilisé : attente (10 s au plus)");
        if (i < 40) Sleep(250);
    }
    if (en_usage(e)) {
        jr_ecrire(ORIGINE, "  ancien DriverFacecam.exe toujours utilisé : mis de côté jusqu'au redémarrage");
        e = supprimer_fichier(INST_EXE) >= 0 ? ecrire_fichier(INST_EXE, data, n, CREATE_ALWAYS) : GetLastError();
    }
    free(data);
    /* marque « telecharge d'Internet » : un fichier ecrit ici n'en a pas, retrait par precaution */
    if (!e) DeleteFileW(INST_EXE L":Zone.Identifier");
    return e;
}

/* 1 si le dossier d'installation contient une DLL mise de cote (« FacecamVCam.dll.*.supprime »), dont le nom est
   copie dans nom : reste d'une desinstallation ou d'une mise a jour sans redemarrage, que Frame Server peut encore
   executer (il retrouve le module deja charge par son chemin d'origine). Liste lue par la garde du dossier. */
static int dll_mise_de_cote(wchar_t *nom, size_t cap)
{
    wchar_t **noms;
    size_t n = 0, i;
    int trouve = 0;
    HANDLE garde = garder_dossier(INST_DIR, 0);
    if (garde == INVALID_HANDLE_VALUE) return 0;
    noms = lister(garde, &n);
    lacher_dossier(garde);
    for (i = 0; i < n && !trouve; i++) {
        if (ip_dll_mise_de_cote(noms[i])) {
            trouve = 1;
            copie(nom, cap, noms[i]);
        }
    }
    liberer_noms(noms, n);
    return trouve;
}

/* Etape 3, la DLL : extraite de la ressource 102. Une ancienne DLL mise de cote dans le dossier : arret de
   FrameServerMonitor puis FrameServer avant d'ecrire, pour que Frame Server charge la nouvelle. Si elle est
   chargee par le service camera, arret et nouvel essai ; en dernier recours l'ancienne est mise de cote. */
static DWORD extraire_dll(void)
{
    wchar_t ancienne[CHEMIN_MAX];
    char a[CHEMIN_MAX * 3];
    const void *data;
    DWORD n, e;
    int i;
    if (ressource(RES_DLL, &data, &n) != 0) return ERROR_RESOURCE_DATA_NOT_FOUND;
    if (dll_mise_de_cote(ancienne, CHEMIN_MAX)) {
        jr_ecrire(ORIGINE, "  %s présente (ancienne DLL peut-être encore chargée par Frame Server) : arrêt du service "
                           "caméra avant d'écrire la nouvelle", u8(ancienne, a, sizeof a));
        arreter_camera();
    }
    e = ecrire_fichier(INST_DLL, data, n, CREATE_ALWAYS);
    if (!en_usage(e)) return e;
    jr_ecrire(ORIGINE, "  FacecamVCam.dll utilisée (erreur %lu) : arrêt du service caméra", (unsigned long)e);
    arreter_camera();
    for (i = 0; i < 20; i++) {
        e = ecrire_fichier(INST_DLL, data, n, CREATE_ALWAYS);
        if (!en_usage(e)) return e;
        Sleep(250);
    }
    jr_ecrire(ORIGINE, "  FacecamVCam.dll toujours utilisée : mise de côté jusqu'au redémarrage");
    if (supprimer_fichier(INST_DLL) < 0) return GetLastError();
    return ecrire_fichier(INST_DLL, data, n, CREATE_ALWAYS);
}

/* Etape 5 : pixels.txt initial (liste de l'essai, 54 points au zoom 100 %) s'il n'existe pas, dans le dossier du
   module (que les utilisateurs ne peuvent pas modifier). */
static DWORD pixels_initiaux(void)
{
    wchar_t p[MAX_PATH];
    const void *data;
    DWORD n, e;
    if (df_chemin(L"pixels.txt", p, MAX_PATH) != 0) return ERROR_BUFFER_OVERFLOW;
    if (ressource(RES_PIXELS, &data, &n) != 0) return ERROR_RESOURCE_DATA_NOT_FOUND;
    e = ecrire_fichier(p, data, n, CREATE_NEW);
    if (e == ERROR_FILE_EXISTS) {
        jr_ecrire(ORIGINE, "  pixels.txt existant gardé");
        return 0;
    }
    if (!e) jr_ecrire(ORIGINE, "  pixels.txt initial écrit (liste de l'essai)");
    return e;
}

/* Etape 7 : les deux taches. 0, ou le premier HRESULT en echec (les deux sont tentees). */
static HRESULT creer_taches(const wchar_t *compte)
{
    ITaskService *svc;
    ITaskFolder *racine;
    wchar_t *x1 = ip_xml_reactivation(INST_EXE, compte), *x2 = ip_xml_relance(INST_EXE);
    HRESULT hr = E_OUTOFMEMORY, h1 = E_OUTOFMEMORY, h2 = E_OUTOFMEMORY;
    char a[512];
    if (x1 && x2) {
        hr = planificateur(&svc, &racine);
        if (SUCCEEDED(hr)) {
            h1 = enregistrer_tache(racine, INST_TACHE_REACTIVATION, x1, compte, TASK_LOGON_INTERACTIVE_TOKEN);
            h2 = enregistrer_tache(racine, INST_TACHE_RELANCE, x2, L"S-1-5-18", TASK_LOGON_SERVICE_ACCOUNT);
            fermer_planificateur(svc, racine);
            hr = FAILED(h1) ? h1 : h2;
        } else h1 = h2 = hr;
    }
    jr_ecrire(ORIGINE, "  tâches : réactivation (compte %s) 0x%08lx, relance (SYSTEM) 0x%08lx, résultat 0x%08lx",
              u8(compte, a, sizeof a), (unsigned long)h1, (unsigned long)h2, (unsigned long)hr);
    free(x1);
    free(x2);
    return hr;
}

/* Mise de cote d'un dossier trouve a un autre proprietaire : journal et avertissement (aucune poignee de garde
   n'est ouverte a ce moment). */
static void signaler_ancien(const wchar_t *dossier, const wchar_t *ancien)
{
    wchar_t m[640];
    char a[MAX_PATH * 3], b[256];
    jr_ecrire(ORIGINE, "installation : %s n'appartenait pas aux administrateurs (ou n'était pas un dossier) : mis de "
                       "côté sous %s, dossier neuf créé", u8(dossier, a, sizeof a), u8(ancien, b, sizeof b));
    swprintf(m, 640, L"Le dossier %ls n'appartenait pas aux administrateurs : il a \u00e9t\u00e9 renomm\u00e9 en %ls, "
                     L"et un dossier neuf a \u00e9t\u00e9 cr\u00e9\u00e9.", dossier, ancien);
    inst_message(MB_ICONWARNING, m);
}

/* Etapes 2 a 8. */
static int installer(const wchar_t *sid, unsigned long majeur, unsigned long build)
{
    wchar_t self[MAX_PATH], sid_proc[200], compte[512], erreurs[512], ancien[64], ancien_r[64];
    char a[MAX_PATH * 3], b[512];
    DWORD e;
    HRESULT hr;
    LSTATUS s;
    HKEY k = NULL;
    erreurs[0] = 0;
    if (chemin_exe(self, MAX_PATH) != 0) return echec(L"chemin du programme", GetLastError());
    /* dossiers prepares des le debut (etape 5) : le journal du dossier du module suit toute l'installation */
    e = preparer_dossier(DF_DIR, SDDL_MODULE, L"DriverFacecam", ancien, 64);
    if (e) {
        jr_choisir(JR_AUCUN);
        return echec(L"dossier du module " DF_DIR, e);
    }
    journal_ok = 1;
    jr_ecrire(ORIGINE, "installation de DriverFacecam %s depuis %s (Windows %lu.%lu)", version_app,
              u8(self, a, sizeof a), majeur, build);
    e = preparer_dossier(DF_DIR_REGLAGES, SDDL_REGLAGES, L"reglages", ancien_r, 64);
    if (e) return echec(L"dossier des r\u00e9glages " DF_DIR_REGLAGES, e);
    if (ancien[0]) signaler_ancien(DF_DIR, ancien);
    if (ancien_r[0]) signaler_ancien(DF_DIR_REGLAGES, ancien_r);
    if (!sid) {
        if (inst_sid_courant(sid_proc, 200) != 0) return echec(L"utilisateur courant", GetLastError());
        sid = sid_proc;
    }
    e = compte_depuis_sid(sid, compte, 512);
    if (e) return echec(L"compte de l'utilisateur", e);
    jr_ecrire(ORIGINE, "installation : utilisateur %s (%s)", u8(compte, a, sizeof a), u8(sid, b, sizeof b));

    /* 2. retrait de l'essai */
    retirer_essai();

    /* 3. copie */
    jr_ecrire(ORIGINE, "installation : copie dans %s", u8(INST_DIR, a, sizeof a));
    if (!CreateDirectoryW(INST_DIR, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
        return echec(L"dossier " INST_DIR, GetLastError());
    e = copier_exe(self);
    if (e) return echec(L"copie de DriverFacecam.exe", e);
    e = extraire_dll();
    if (e) return echec(L"copie de FacecamVCam.dll", e);

    /* 4. enregistrement COM */
    hr = appeler_dll("DllRegisterServer");
    jr_ecrire(ORIGINE, "installation : DllRegisterServer 0x%08lx", (unsigned long)hr);
    if (FAILED(hr)) return echec(L"enregistrement de FacecamVCam.dll", (DWORD)hr);

    /* 5. donnees : pixels.txt initial ; reglages.json laisse tel quel */
    e = pixels_initiaux();
    if (e) avertir(erreurs, 512, L"liste initiale des pixels chauds", e);

    /* 6. source d'evenements, et cle de la relance (heure du dernier redemarrage) */
    s = enregistrer_source();
    jr_ecrire(ORIGINE, "installation : source d'événements DriverFacecam (%ld)", (long)s);
    if (s != ERROR_SUCCESS) avertir(erreurs, 512, L"source d'\u00e9v\u00e9nements", (DWORD)s);
    s = ouvrir_cle_driver(&k, 1);
    jr_ecrire(ORIGINE, "installation : clé HKLM\\SOFTWARE\\DriverFacecam (%ld)", (long)s);
    if (s == ERROR_SUCCESS) RegCloseKey(k);
    else avertir(erreurs, 512, L"cl\u00e9 de la relance", (DWORD)s);

    /* 7. taches planifiees */
    hr = creer_taches(compte);
    if (FAILED(hr)) avertir(erreurs, 512, L"t\u00e2ches planifi\u00e9es", (DWORD)hr);

    /* 8. raccourci et entree de desinstallation */
    hr = creer_raccourci();
    jr_ecrire(ORIGINE, "installation : raccourci du menu Démarrer 0x%08lx", (unsigned long)hr);
    if (FAILED(hr)) avertir(erreurs, 512, L"raccourci du menu D\u00e9marrer", (DWORD)hr);
    s = enregistrer_desinstallation();
    jr_ecrire(ORIGINE, "installation : entrée des applications installées (%ld)", (long)s);
    if (s != ERROR_SUCCESS) avertir(erreurs, 512, L"entr\u00e9e des applications install\u00e9es", (DWORD)s);

    if (erreurs[0]) {
        wchar_t m[1024];
        swprintf(m, 1024, L"DriverFacecam est install\u00e9, mais ces \u00e9l\u00e9ments ont \u00e9chou\u00e9 : %ls."
                          L"\n\nJournal : %ls", erreurs, JOURNAL_TEXTE);
        inst_message(MB_ICONWARNING, m);
    }
    jr_ecrire(ORIGINE, "installation terminée%s", erreurs[0] ? " avec des erreurs" : "");
    return 0;
}

int inst_installer(const wchar_t *sid)
{
    unsigned long majeur = 0, build = 0;
    if (!inst_eleve()) {
        inst_message(MB_ICONERROR, L"L'installation demande les droits d'administrateur.");
        return 1;
    }
    /* 1. Windows 11 2022 ou plus recent (verifie aussi avant la demande des droits) */
    if (version_windows(&majeur, &build) != 0 || !ip_windows_ok(majeur, build)) {
        inst_message(MB_ICONERROR, L"DriverFacecam demande Windows 11 2022 ou plus r\u00e9cent");
        return 1;
    }
    return installer(sid, majeur, build);
}

/* --- Desinstallation ---------------------------------------------------------------------------------- */

int inst_desinstaller(void)
{
    ITaskService *svc;
    ITaskFolder *racine;
    HRESULT hr;
    int oui;
    jr_ecrire(ORIGINE, "désinstallation de DriverFacecam %s", version_app);
    vc_retirer(VC_CLSID);
    vc_retirer(VC_ESSAI_CLSID);                        /* l'essai, s'il est encore declare */
    hr = planificateur(&svc, &racine);
    if (SUCCEEDED(hr)) {
        supprimer_tache(racine, INST_TACHE_REACTIVATION);
        supprimer_tache(racine, INST_TACHE_RELANCE);
        fermer_planificateur(svc, racine);
    } else jr_ecrire(ORIGINE, "  planificateur inaccessible (0x%08lx)", (unsigned long)hr);
    supprimer_cle(CLE_SOURCE);
    supprimer_cle(CLE_DRIVER);
    hr = appeler_dll("DllUnregisterServer");
    jr_ecrire(ORIGINE, "  DllUnregisterServer 0x%08lx", (unsigned long)hr);
    if (FAILED(hr)) supprimer_cle(CLE_CLSID);          /* DLL absente ou illisible : la cle est retiree ici */
    supprimer_raccourci();
    supprimer_cle(CLE_DESINSTALLATION);
    vider_dossier(INST_DIR, ip_fichier_produit, VD_REPORT | VD_CAMERA);     /* DLL chargee : service camera arrete */
    oui = MessageBoxW(NULL, L"Supprimer aussi les r\u00e9glages et l'\u00e9talonnage ?", L"DriverFacecam",
                      MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND) == IDYES;
    if (oui) jr_ecrire(ORIGINE, "désinstallation terminée, suppression des réglages et de l'étalonnage");
    else jr_ecrire(ORIGINE, "désinstallation terminée, réglages gardés dans C:\\ProgramData\\DriverFacecam");
    if (oui) {
        jr_choisir(JR_AUCUN);                          /* journal coupe : il recreerait journal.log */
        vider_dossier(DF_DIR_REGLAGES, NULL, 0);       /* fichiers de la fenetre, verifies un par un */
        vider_dossier(DF_DIR, NULL, 0);                /* journal compris ; un fichier utilise reste */
    }
    return 0;
}

/* --- Reactivation et relance -------------------------------------------------------------------------- */

int inst_reactiver(void)
{
    HRESULT hr;
    int i;
    jr_ecrire(ORIGINE, "réactivation");
    for (i = 0; i < 10 && !fc_presente(); i++) Sleep(500);     /* ouverture de session, ou apres une relance */
    hr = vc_declarer();
    if (hr == S_FALSE && fc_presente()) {                      /* branchee, mais pas encore vue par Media Foundation */
        Sleep(2000);
        hr = vc_declarer();
    }
    return FAILED(hr) ? 1 : 0;
}

/* Sortie de pnputil (UTF-16, sinon page de code OEM) en texte large dans out (cap caracteres), lignes vides et
   fins de ligne en trop retirees, tronquee au besoin. */
static void sortie_texte(const char *sortie, size_t n, wchar_t *out, size_t cap)
{
    wchar_t *w;
    size_t i, k = 0, m = 0;
    out[0] = 0;
    if (n == 0 || cap < 2) return;
    w = (wchar_t *)malloc((n + 1) * sizeof(wchar_t));
    if (!w) return;
    if (n >= 2 && sortie[1] == 0) {
        k = n / 2;
        memcpy(w, sortie, k * sizeof(wchar_t));
    } else {
        const int r = MultiByteToWideChar(CP_OEMCP, 0, sortie, (int)n, w, (int)n);
        k = r > 0 ? (size_t)r : 0;
    }
    for (i = 0; i < k && m + 1 < cap; i++) {
        if (w[i] == 0 || w[i] == L'\r') continue;
        if (w[i] == L'\n' && (m == 0 || out[m - 1] == L'\n')) continue;
        out[m++] = w[i];
    }
    while (m > 0 && (out[m - 1] == L'\n' || out[m - 1] == L' ')) m--;
    out[m] = 0;
    free(w);
}

/* pnputil /restart-device sur id, attente de 30 s au plus ; sortie et code de retour au journal Application.
   Toujours en cours apres 30 s : laisse tel quel (un redemarrage interrompu serait pire). 0 si pnputil a repondu 0. */
static int redemarrer_facecam(const wchar_t *id)
{
    wchar_t sys[MAX_PATH], app[MAX_PATH + 16], texte[4000];
    wchar_t *ligne;
    char sortie[16384];
    SECURITY_ATTRIBUTES sa;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HANDLE rd = NULL, wr = NULL;
    size_t n = 0;
    ULONGLONG t0;
    DWORD code = STILL_ACTIVE;
    int fini = 0;
    BOOL ok;
    if (!GetSystemDirectoryW(sys, MAX_PATH)) return -1;
    swprintf(app, MAX_PATH + 16, L"%ls\\pnputil.exe", sys);
    ligne = ip_commande_pnputil(sys, id);
    if (!ligne) return -1;
    sa.nLength = sizeof sa;
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&rd, &wr, &sa, 0)) {
        evenement(EVENTLOG_ERROR_TYPE, IP_EV_PNPUTIL, L"Relance : tuyau impossible pour pnputil (erreur %lu).",
                  (unsigned long)GetLastError());
        free(ligne);
        return -1;
    }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    memset(&pi, 0, sizeof pi);
    t0 = GetTickCount64();
    ok = CreateProcessW(app, ligne, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        evenement(EVENTLOG_ERROR_TYPE, IP_EV_PNPUTIL, L"Relance : pnputil n'a pas pu \u00eatre lanc\u00e9 (erreur %lu).\r\n%ls",
                  (unsigned long)GetLastError(), ligne);
        free(ligne);
        CloseHandle(rd);
        return -1;
    }
    for (;;) {
        DWORD en_attente = 0;
        while (PeekNamedPipe(rd, NULL, 0, NULL, &en_attente, NULL) && en_attente) {
            char tampon[4096];
            DWORD lu = 0;
            if (!ReadFile(rd, tampon, en_attente < sizeof tampon ? en_attente : (DWORD)sizeof tampon, &lu, NULL) || !lu)
                break;
            if (n + lu > sizeof sortie) lu = (DWORD)(sizeof sortie - n);   /* au-dela : lu puis jete */
            memcpy(sortie + n, tampon, lu);
            n += lu;
        }
        if (fini) break;
        if (WaitForSingleObject(pi.hProcess, 200) == WAIT_OBJECT_0) fini = 1;     /* derniere lecture du tuyau */
        else if (GetTickCount64() - t0 > 30000) break;
    }
    GetExitCodeProcess(pi.hProcess, &code);
    sortie_texte(sortie, n, texte, 4000);
    if (code == STILL_ACTIVE)
        evenement(EVENTLOG_WARNING_TYPE, IP_EV_PNPUTIL_LONG,
                  L"Relance : pnputil ne s'est pas termin\u00e9 en 30 s ; il continue sans \u00eatre interrompu.\r\n%ls\r\n%ls",
                  ligne, texte);
    else
        evenement(code == 0 ? EVENTLOG_INFORMATION_TYPE : EVENTLOG_WARNING_TYPE, IP_EV_PNPUTIL,
                  L"Relance : pnputil a r\u00e9pondu %lu en %.1f s.\r\n%ls\r\n%ls", (unsigned long)code,
                  (double)(GetTickCount64() - t0) / 1000.0, ligne, texte);
    free(ligne);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(rd);
    return code == 0 ? 0 : 1;
}

/* Heure du dernier redemarrage (ms depuis 1970, 0 : jamais ou illisible). */
static unsigned long long derniere_relance(void)
{
    HKEY k = NULL;
    unsigned long long v = 0;
    DWORD type = 0, taille = sizeof v;
    if (ouvrir_cle_driver(&k, 0) != ERROR_SUCCESS) return 0;
    if (RegQueryValueExW(k, VALEUR_RELANCE, NULL, &type, (BYTE *)&v, &taille) != ERROR_SUCCESS || type != REG_QWORD
        || taille != sizeof v)
        v = 0;
    RegCloseKey(k);
    return v;
}

static void noter_relance(unsigned long long ms)
{
    HKEY k = NULL;
    if (ouvrir_cle_driver(&k, 0) != ERROR_SUCCESS) return;
    RegSetValueExW(k, VALEUR_RELANCE, 0, REG_QWORD, (const BYTE *)&ms, sizeof ms);
    RegCloseKey(k);
}

int inst_relancer(void)
{
    wchar_t id[ID_MAX];
    unsigned long long maintenant;
    HRESULT hr;
    int rc, i;
    /* SYSTEM, declenchee par un evenement que tout utilisateur peut ecrire : aucun acces aux dossiers, tout est
       note au journal Application */
    jr_choisir(JR_AUCUN);
    maintenant = (unsigned long long)df_unix_ms();
    if (!ip_relance_permise(maintenant, derniere_relance())) {
        evenement(EVENTLOG_WARNING_TYPE, IP_EV_IGNOREE,
                  L"Relance ignor\u00e9e : la Facecam a d\u00e9j\u00e0 \u00e9t\u00e9 red\u00e9marr\u00e9e il y a "
                  L"moins de 2 minutes.");
        return 0;
    }
    if (fc_instance(id, ID_MAX) != 0) {
        evenement(EVENTLOG_ERROR_TYPE, IP_EV_INTROUVABLE, L"Relance : Facecam introuvable, rien \u00e0 red\u00e9marrer.");
        return 1;
    }
    noter_relance(maintenant);
    evenement(EVENTLOG_INFORMATION_TYPE, IP_EV_RELANCE,
              L"Relance : gel signal\u00e9 par \u00ab Facecam corrig\u00e9e \u00bb, red\u00e9marrage de la Facecam %ls.",
              id);
    rc = redemarrer_facecam(id);
    for (i = 0; i < 40 && !fc_presente(); i++) Sleep(250);     /* retour de la Facecam, 10 s au plus */
    hr = lancer_tache(INST_TACHE_REACTIVATION);
    evenement(SUCCEEDED(hr) ? EVENTLOG_INFORMATION_TYPE : EVENTLOG_ERROR_TYPE, IP_EV_REACTIVATION,
              L"Relance : t\u00e2che \u00ab %ls \u00bb lanc\u00e9e (0x%08lx).", INST_TACHE_REACTIVATION,
              (unsigned long)hr);
    return rc == 0 && SUCCEEDED(hr) ? 0 : 1;
}
