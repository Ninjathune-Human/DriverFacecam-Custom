/* journal.c - journal texte du dossier du module ou du dossier des reglages (Windows). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "donnees.h"
#include "journal.h"

#define MSG_MAX 1024
#define LIGNE_MAX (MSG_MAX + 96)

/* Serialise les ecritures du processus (la bascule vers .old n'est faite qu'une fois). Entre le module et
   l'application, l'ouverture en ajout suffit : chaque ligne est ecrite d'un seul WriteFile. */
static SRWLOCK verrou = SRWLOCK_INIT;
static volatile LONG cible = JR_MODULE;

void jr_choisir(jr_cible c)
{
    InterlockedExchange(&cible, (LONG)c);
}

static HANDLE ouvre(const wchar_t *chemin)
{
    return CreateFileW(chemin, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, NULL);
}

void jr_ecrire(const char *origine, const char *fmt, ...)
{
    char msg[MSG_MAX], ligne[LIGNE_MAX];
    wchar_t chemin[MAX_PATH], ancien[MAX_PATH];
    SYSTEMTIME st;
    va_list ap;
    int n, m;
    HANDLE h;
    LARGE_INTEGER t;
    DWORD ecrits = 0;
    const DWORD err = GetLastError();
    const LONG c = InterlockedCompareExchange(&cible, 0, 0);

    if (!fmt || c == JR_AUCUN) return;
    va_start(ap, fmt);
    m = vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (m < 0) snprintf(msg, sizeof msg, "(message illisible)");
    GetLocalTime(&st);
    n = snprintf(ligne, sizeof ligne, "%04u-%02u-%02u %02u:%02u:%02u.%03u %.15s [%lu] ", (unsigned)st.wYear,
                 (unsigned)st.wMonth, (unsigned)st.wDay, (unsigned)st.wHour, (unsigned)st.wMinute,
                 (unsigned)st.wSecond, (unsigned)st.wMilliseconds, origine ? origine : "?",
                 (unsigned long)GetCurrentProcessId());
    if (n < 0 || n >= (int)sizeof ligne - 2) { SetLastError(err); return; }
    m = (int)strlen(msg);
    if (m > (int)sizeof ligne - 3 - n) m = (int)sizeof ligne - 3 - n;
    memcpy(ligne + n, msg, (size_t)m);
    n += m;
    ligne[n++] = '\r';
    ligne[n++] = '\n';

    if (c == JR_FENETRE ? df_chemin_reglages(L"journal-fenetre.log", chemin, MAX_PATH) != 0
                         || df_chemin_reglages(L"journal-fenetre.log.old", ancien, MAX_PATH) != 0
                       : df_chemin(L"journal.log", chemin, MAX_PATH) != 0
                         || df_chemin(L"journal.log.old", ancien, MAX_PATH) != 0) {
        SetLastError(err);
        return;
    }
    AcquireSRWLockExclusive(&verrou);
    h = ouvre(chemin);
    if (h != INVALID_HANDLE_VALUE && GetFileSizeEx(h, &t) && t.QuadPart + n >= JR_MAX_OCTETS) {
        CloseHandle(h);
        MoveFileExW(chemin, ancien, MOVEFILE_REPLACE_EXISTING);
        h = ouvre(chemin);
    }
    if (h != INVALID_HANDLE_VALUE) {
        WriteFile(h, ligne, (DWORD)n, &ecrits, NULL);
        CloseHandle(h);
    }
    ReleaseSRWLockExclusive(&verrou);
    SetLastError(err);
}
