/* poignee.c - fichiers et dossiers par poignee (voir poignee.h). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "instpur.h"
#include "poignee.h"

#define CHEMIN_MAX (MAX_PATH + 64)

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

int pg_en_usage(DWORD e)
{
    return e == ERROR_SHARING_VIOLATION || e == ERROR_ACCESS_DENIED || e == ERROR_LOCK_VIOLATION
        || e == ERROR_USER_MAPPED_FILE;
}

HANDLE pg_garder_dossier(const wchar_t *dossier, DWORD plus)
{
    BY_HANDLE_FILE_INFORMATION i;
    HANDLE h = CreateFileW(dossier, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | SYNCHRONIZE | plus, FILE_SHARE_READ,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return h;
    if (!GetFileInformationByHandle(h, &i) || (i.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
        || !(i.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        CloseHandle(h);
        SetLastError(PG_REFUS_DOSSIER);
        return INVALID_HANDLE_VALUE;
    }
    return h;
}

void pg_lacher_dossier(HANDLE h)
{
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}

int pg_chemin_final(HANDLE h, wchar_t *out, DWORD cap)
{
    const DWORD n = GetFinalPathNameByHandleW(h, out, cap, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    return n > 0 && n < cap ? 0 : -1;
}

BOOL pg_disposer(HANDLE h)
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

/* Renommage simple du noyau : NtSetInformationFile(FileRenameInformation) avec un nom nu et sans dossier racine
   renomme dans le dossier de l'objet, sans resoudre de chemin ni ouvrir de dossier cible. SetFileInformationByHandle
   ne convient pas (essai CI, run 46201753947) : un nom nu y est resolu dans le dossier courant du processus (le
   fichier quitte son dossier), un dossier racine y est refuse (erreur 87), et un chemin complet fait ouvrir le
   dossier cible en ecriture, ce que la garde refuse (erreur 32). ntdll par GetProcAddress, comme RtlGetVersion. */
#define INFO_RENOMMAGE 10               /* FileRenameInformation */
typedef struct {
    ULONG remplacer;                    /* ReplaceIfExists (BOOLEAN) : 0, un nom pris n'est jamais remplace */
    HANDLE racine;                      /* RootDirectory : NULL, renommage simple */
    ULONG octets;                       /* FileNameLength */
    WCHAR nom[1];
} renommage_nt;
typedef struct {
    union {
        LONG etat;
        void *p;
    } u;
    ULONG_PTR info;
} bloc_es;                              /* IO_STATUS_BLOCK */
typedef void (*fn_generique)(void);
typedef LONG (NTAPI *fn_set_info)(HANDLE h, bloc_es *io, void *info, ULONG n, int classe);
typedef ULONG (NTAPI *fn_dos)(LONG etat);

BOOL pg_renommer(HANDLE h, const wchar_t *nom)
{
    const HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    const fn_set_info f = nt ? (fn_set_info)(fn_generique)GetProcAddress(nt, "NtSetInformationFile") : NULL;
    const fn_dos d = nt ? (fn_dos)(fn_generique)GetProcAddress(nt, "RtlNtStatusToDosError") : NULL;
    const size_t n = wcslen(nom);
    const size_t taille = sizeof(renommage_nt) + n * sizeof(wchar_t);
    renommage_nt *r;
    bloc_es io;
    LONG etat;
    if (!f || !d) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return FALSE;
    }
    if (n == 0 || n > 255 || wcspbrk(nom, L"\\/:")) {      /* nom simple : ni dossier, ni flux */
        SetLastError(ERROR_INVALID_NAME);
        return FALSE;
    }
    r = (renommage_nt *)calloc(1, taille);
    if (!r) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    r->octets = (ULONG)(n * sizeof(wchar_t));
    memcpy(r->nom, nom, n * sizeof(wchar_t));
    memset(&io, 0, sizeof io);
    etat = f(h, &io, r, (ULONG)taille, INFO_RENOMMAGE);
    free(r);
    if (etat < 0) {
        SetLastError(d(etat));
        return FALSE;
    }
    return TRUE;
}

int pg_supprimer_dans(const wchar_t *dossier, const wchar_t *final_dossier, const wchar_t *nom, int report)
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
        return pg_en_usage(e) ? 2 : -1;
    }
    if (pg_chemin_final(h, final, CHEMIN_MAX) != 0 || !GetFileInformationByHandle(h, &i)
        || (i.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !ip_directement_sous(final_dossier, final)) {
        CloseHandle(h);
        return -1;
    }
    /* report : suppression au redemarrage inscrite pour le chemin final du fichier renomme, verifie encore
       directement dans le dossier */
    if (pg_disposer(h)) rc = 0;
    else if (!report) rc = 2;
    else if (swprintf(autre, CHEMIN_MAX, L"%ls.%lu-%u.supprime", nom, (unsigned long)GetCurrentProcessId(),
                      ++compteur) > 0
             && pg_renommer(h, autre) && pg_chemin_final(h, final, CHEMIN_MAX) == 0
             && ip_directement_sous(final_dossier, final) && MoveFileExW(final, NULL, MOVEFILE_DELAY_UNTIL_REBOOT))
        rc = 1;
    else rc = -1;
    CloseHandle(h);
    return rc;
}

DWORD pg_mettre_de_cote(const wchar_t *dossier, const wchar_t *base, wchar_t *nom, size_t cap)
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
        if (!pg_renommer(h, nom)) e = GetLastError();
        CloseHandle(h);
    }
    if (e) nom[0] = 0;
    return e;
}
