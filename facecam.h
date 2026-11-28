/* facecam.h - la vraie Facecam (USB VID 0FD9, PID 0078 ; 0077 en USB 2) : presence, identifiant d'instance
   (SetupAPI) et lien symbolique Media Foundation (Windows). */
#ifndef DFC_FACECAM_H
#define DFC_FACECAM_H

#include <stddef.h>
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 1 si un peripherique de la Facecam est branche (SetupAPI, peripheriques presents), 0 sinon. */
int fc_presente(void);

/* Identifiant d'instance de la fonction camera de la Facecam (USB\VID_0FD9&PID_0078&MI_00\...), celui que
   « pnputil /restart-device » redemarre. Cherche par SetupAPI (PID 0078 puis 0077), sinon tire du lien
   symbolique comme l'essai. 0 si trouve, -1 sinon (id vide). */
int fc_instance(wchar_t *id, size_t cap);

/* Lien symbolique Media Foundation de la Facecam (MFEnumDeviceSources, lien contenant vid_0fd9&pid_0078),
   comme FindLink de l'essai. COM doit etre initialise par l'appelant. 0 si trouve, -1 sinon (lien vide). */
int fc_lien(wchar_t *lien, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
