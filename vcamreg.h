/* vcamreg.h - declaration et retrait de la camera virtuelle « Facecam corrigee » (MFCreateVirtualCamera,
   Windows 11), meme appel que CreateVcam et Install de l'essai. COM doit etre initialise par l'appelant. */
#ifndef DFC_VCAMREG_H
#define DFC_VCAMREG_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VC_NOM L"Facecam corrig\u00e9e"
#define VC_CLSID L"{CCCBEE15-27EA-4B2E-AA27-F50B106C08FA}"            /* meme valeur que vcam_decls.h */
#define VC_ESSAI_CLSID L"{5F3A9C21-7D4E-4B8A-9E61-2C8F0B47D395}"      /* camera de l'essai du 28/11, a retirer */

/* Declare « Facecam corrigee » (logicielle, duree systeme, utilisateur courant) associee a la Facecam, et la
   demarre. S_OK, S_FALSE si la Facecam est absente (rien n'est fait), ou l'erreur. */
HRESULT vc_declarer(void);

/* Retire la camera virtuelle de ce CLSID (VC_CLSID ou VC_ESSAI_CLSID) pour l'utilisateur courant. */
HRESULT vc_retirer(const wchar_t *clsid);

#ifdef __cplusplus
}
#endif

#endif
