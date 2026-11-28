/* mfsys.h - les quelques fonctions Media Foundation de l'exe, chargees depuis System32 (LoadLibraryExW).
   L'installeur tourne en administrateur depuis le dossier de telechargement : mfplat.dll et mf.dll ne sont pas
   des KnownDLLs, une DLL de ce nom deposee a cote de l'exe serait chargee a leur place par un import direct. */
#ifndef DFC_MFSYS_H
#define DFC_MFSYS_H

#include <windows.h>
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4201 4214)   /* en-tetes du SDK : struct ou union anonymes, champs de bits */
#endif
#include <mfobjects.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* MFStartup(MF_VERSION, MFSTARTUP_FULL) ; a equilibrer par mfs_arreter si S_OK. */
HRESULT mfs_demarrer(void);
void mfs_arreter(void);
/* MFCreateAttributes et MFEnumDeviceSources (E_NOTIMPL si Media Foundation est absent). */
HRESULT mfs_attributs(IMFAttributes **a, UINT32 n);
HRESULT mfs_sources(IMFAttributes *a, IMFActivate ***devs, UINT32 *n);
/* Fonction d'une DLL de System32 (la DLL reste chargee), NULL si absente. */
FARPROC mfs_fonction(const wchar_t *dll, const char *nom);

#ifdef __cplusplus
}
#endif

#endif
