/* ui.h - fenetre de reglage : fenetre Win32 qui heberge WebView2 et la page ui/index.html (copie de DriverSD-Neo).
   Fermer la fenetre termine la boucle de messages (WM_QUIT). */
#ifndef DFC_UI_H
#define DFC_UI_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#define UI_HTML_RESOURCE 101

/* json : message de la page (UTF-8) ; files : chemins des fichiers joints (glisser-deposer). */
typedef void (*ui_msg_fn)(const char *json, wchar_t **files, int nfiles);

int ui_open(HINSTANCE inst, ui_msg_fn on_msg);
void ui_close(void);
int ui_is_open(void);
void ui_post(const char *json);
HWND ui_window(void);

#endif
