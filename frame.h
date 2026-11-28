/* frame.h - description d'une image en memoire pour le masquage (sans Windows). */
#ifndef DFC_FRAME_H
#define DFC_FRAME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { PF_NV12, PF_YUY2, PF_UYVY, PF_RGB32, PF_AUTRE } pixfmt;

/* scan0 : premiere ligne logique ; pitch : octets par ligne (peut etre negatif, RGB32 de bas en haut) ;
   luma_rows : lignes du plan Y alloue (NV12 seulement, >= h). */
typedef struct {
    pixfmt fmt;
    uint8_t *scan0;
    long pitch;
    int w, h, luma_rows;
} frame;

#ifdef __cplusplus
}
#endif

#endif
