/* ui.h - fenetre de reglage : fenetre Win32 qui heberge WebView2 et la page ui/index.html (copie de DriverSD-Neo).
   Fermer la fenetre libere WebView2 et appelle on_close ; l'appli residente continue. */
#ifndef DFC_UI_H
#define DFC_UI_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#define UI_HTML_RESOURCE 101

/* json : message de la page (UTF-8) ; files : chemins des fichiers joints (glisser-deposer). */
typedef void (*ui_msg_fn)(const char *json, wchar_t **files, int nfiles);

/* Ouvre la fenetre, ou la ramene devant si elle est deja ouverte (0). on_close (peut etre NULL) : appele a sa
   destruction, y compris quand WebView2 n'a pas pu s'afficher. */
int ui_open(HINSTANCE inst, ui_msg_fn on_msg, void (*on_close)(void));
void ui_close(void);
/* Ajuste la hauteur de la fenetre au contenu de la page : zone client actuelle x px / vue (px CSS de la page ; sans
   vue, px a l'echelle de l'ecran), coin haut gauche garde,
   largeur inchangee, bornee a la zone de travail de l'ecran (la page defile seulement alors). Rien si agrandie. */
void ui_hauteur(int px, int vue);
int ui_is_open(void);
void ui_post(const char *json);
HWND ui_window(void);

#endif
