/* version.h - numero de version de DriverFacecam, partage par le C et les ressources (.rc).
   La compilation le fixe par APP_VERSION ("1.0.N" en CI) et APP_VERSION_NUM (1,0,N,0) ; 0.0.0 en local. */
#ifndef DFC_VERSION_H
#define DFC_VERSION_H

#ifdef __cplusplus
extern "C" {
#endif

#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif
#ifndef APP_VERSION_NUM
#define APP_VERSION_NUM 0,0,0,0
#endif

#ifdef __cplusplus
}
#endif

#endif
