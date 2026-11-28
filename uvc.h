/* uvc.h - reglages de la Facecam par IKsControl : commandes UVC standard (Windows).
   PROPSETID_VIDCAP_VIDEOPROCAMP : luminosite, contraste, balance des blancs (valeur en kelvin, drapeau auto ou
   manuel) ; PROPSETID_VIDCAP_CAMERACONTROL : zoom, exposition (drapeau auto seulement). Propriete et tampon de
   la taille de KSPROPERTY_VIDEOPROCAMP_S (40 octets, valide sur le PC a la tache 1). Une requete en echec est
   refaite une fois : la premiere apres l'ouverture echoue parfois en 0x80070018. */
#ifndef DFC_UVC_H
#define DFC_UVC_H

#include "camops.h"

#ifdef __cplusplus
extern "C" {
#endif

struct IKsControl;

/* cam_ops sur ks, qui doit rester valide tant que out sert (aucune reference prise). ks NULL : toute requete
   echoue. CTL_BB_AUTO et CTL_EXPO_AUTO valent 1 (auto) ou 0 (manuel) ; leur reglage relit la valeur en
   vigueur et la renvoie avec le nouveau drapeau. Les autres reglages passent en manuel. */
void uvc_cam_ops(struct IKsControl *ks, cam_ops *out);

#ifdef __cplusplus
}
#endif

#endif
