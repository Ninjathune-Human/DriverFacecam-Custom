/* DriverFacecam.c - point d'entree de DriverFacecam.exe : installeur, desinstalleur, reactivation, relance et
   appli residente, selon la ligne de commande.
     sans argument ou --maj, hors de Program Files : installation (relance elevee avec /installer <SID>), puis
       /reactiver et l'appli par l'exe installe (avec sa fenetre ; sans elle, --fond --maj, apres une mise a jour) ;
     sans argument, --fond ou --maj, depuis Program Files : l'appli residente (non elevee) : icone dans la zone de
       notification, fenetre de reglage, qui echange avec le module par les fichiers de donnees.h, et mises a jour
       (le nouvel exe, lance depuis %TEMP% avec --maj, suit le parcours d'installation ci-dessus) ;
     /installer [SID] : installation (processus eleve) ;
     /desinstaller : desinstallation (relance elevee au besoin) ;
     /reactiver, /relancer : la fonction, puis fin. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4201 4214)
#endif
#include <shellapi.h>
#include <objbase.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "donnees.h"
#include "facecam.h"
#include "install.h"
#include "instpur.h"
#include "journal.h"
#include "lecteur.h"
#include "ui.h"
#include "uimsg.h"
#include "updater.h"
#include "version.h"
#include "winutil.h"

#define ORIGINE "appli"

/* Rend le code de sortie d'une relance elevee ; les refus sont affiches (texte : ce qui est annule). */
static int eleve(const wchar_t *args, const wchar_t *annule)
{
    const int rc = inst_lancer_eleve(args);
    if (rc == INST_ANNULE) {
        inst_message(MB_ICONINFORMATION, annule);
        return 1;
    }
    if (rc == INST_ECHEC) {
        inst_message(MB_ICONERROR, L"Les droits d'administrateur n'ont pas pu \u00eatre demand\u00e9s.");
        return 1;
    }
    return rc;
}

/* Double-clic sur l'exe telecharge (ou mise a jour, maj a 1) : installation elevee, puis, avec les droits de
   l'utilisateur, declaration de la camera par l'exe installe, puis l'appli (sans fenetre apres une mise a jour). */
static int installer_depuis_telechargement(int maj)
{
    wchar_t sid[200], args[256];
    DWORD code = STILL_ACTIVE;
    int rc;
    if (!inst_windows_ok()) {                       /* avant la demande des droits ; l'installeur le reverifie */
        inst_message(MB_ICONERROR, L"DriverFacecam demande Windows 11 2022 ou plus r\u00e9cent");
        return 1;
    }
    if (inst_sid_courant(sid, 200) == 0) swprintf(args, 256, L"/installer %ls", sid);
    else swprintf(args, 256, L"/installer");
    rc = eleve(args, L"Installation annul\u00e9e");
    if (rc != 0) {
        /* 1 : l'installeur eleve a deja affiche l'erreur ; autre code : il s'est arrete en route */
        if (rc != 1) {
            wchar_t m[256];
            swprintf(m, 256, L"L'installation s'est arr\u00eat\u00e9e (code 0x%08lx).", (unsigned long)rc);
            inst_message(MB_ICONERROR, m);
        }
        /* mise a jour : l'appli a pu etre fermee avant l'echec ; l'exe installe la relance, sans fenetre ni
           annonce (si elle tourne encore, cette copie s'arrete) */
        if (maj && GetFileAttributesW(INST_EXE) != INVALID_FILE_ATTRIBUTES
            && inst_lancer(INST_EXE, L"--fond", 0, NULL) != 0)
            jr_ecrire(ORIGINE, "installation : appli impossible à relancer (erreur %lu)", (unsigned long)GetLastError());
        return rc;
    }
    if (inst_lancer(INST_EXE, L"/reactiver", 60000, &code) != 0)
        jr_ecrire(ORIGINE, "installation : réactivation impossible à lancer (erreur %lu)", (unsigned long)GetLastError());
    else jr_ecrire(ORIGINE, "installation : réactivation terminée (code %lu)", (unsigned long)code);
    if (inst_lancer(INST_EXE, maj ? L"--fond --maj" : NULL, 0, NULL) != 0)       /* l'appli, par l'exe installe */
        jr_ecrire(ORIGINE, "installation : appli impossible à lancer (erreur %lu)", (unsigned long)GetLastError());
    return 0;
}

/* ---------- appli residente : icone, fenetre de reglage, mises a jour ---------- */

#define APPLI_MUTEX L"Local\\DriverFacecam-appli"
#define WM_TRAY (WM_APP + 1)                /* rappel de l'icone ; WM_APP + 9 a + 11 : updater.h */
#define WM_APP_OUVRIR (WM_APP + 2)          /* une deuxieme copie demande la fenetre */
#define TRAY_UID 1
#define TIMER_TICK 1                        /* 500 ms, seulement pendant que la fenetre est ouverte */
#define TIMER_MAJ 2                         /* recherche d'une mise a jour : 60 s apres le demarrage, puis chaque jour */
#define TICK_MS 500
#define VALEUR_PREMIER L"PremierLancement"
#define CLE_THEME L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"

enum { IDM_MAJ = 100, IDM_DEMARRAGE, IDM_QUITTER };

static HINSTANCE g_inst;
static HWND g_appli;                        /* fenetre cachee : icone, minuteurs, reponses des fils de updater.h */
static UINT g_msg_taskbar;
static um_modele g_m;
static defect g_px[PX_MAX];
static upd_info g_nouvelle;                 /* version annoncee (g_m.maj.version non vide) */
static int g_recherche;                     /* recherche en cours : un fil a la fois */

static const char *nom_commande(cmd_type t)
{
    return t == CMD_PROPOSER ? "proposer" : t == CMD_ANNULER ? "annuler" : t == CMD_ETALONNER ? "étalonner" : "?";
}

static void large(const char *s, wchar_t *w, int cap)
{
    if (MultiByteToWideChar(CP_UTF8, 0, s, -1, w, cap) <= 0) w[0] = 0;
}

static void poster_etat(void)
{
    char *j = um_etat_json(&g_m, df_unix_ms());
    if (j) {
        ui_post(j);
        free(j);
    }
}

static void lire_pixels(void)
{
    const int n = df_lire_pixels(g_px, PX_MAX);
    g_m.pixels = n < 0 ? 0 : n;
}

/* --- icone --- */

static void tray_remplir(NOTIFYICONDATAW *nid)
{
    DWORD claire = 0, n = sizeof claire;
    wchar_t v[32];
    if (RegGetValueW(HKEY_CURRENT_USER, CLE_THEME, L"SystemUsesLightTheme", RRF_RT_REG_DWORD, NULL, &claire, &n)
        != ERROR_SUCCESS)
        claire = 0;
    memset(nid, 0, sizeof *nid);
    nid->cbSize = sizeof *nid;
    nid->hWnd = g_appli;
    nid->uID = TRAY_UID;
    nid->uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;     /* SHOWTIP : info-bulle en version 4 */
    nid->uCallbackMessage = WM_TRAY;
    nid->hIcon = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(um_icone(claire != 0, g_m.maj.version[0] != 0)),
                                   IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                   LR_DEFAULTCOLOR);
    large(g_m.maj.version, v, 32);
    if (v[0]) swprintf(nid->szTip, ARRAYSIZE(nid->szTip), L"DriverFacecam, mise \u00e0 jour v%ls disponible", v);
    else swprintf(nid->szTip, ARRAYSIZE(nid->szTip), L"DriverFacecam");
}

static void tray(DWORD operation)
{
    NOTIFYICONDATAW nid;
    tray_remplir(&nid);
    Shell_NotifyIconW(operation, &nid);
    if (operation == NIM_ADD) {             /* NIN_SELECT, NIN_KEYSELECT, WM_CONTEXTMENU : souris et clavier */
        nid.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid);
    }
    if (nid.hIcon) DestroyIcon(nid.hIcon);
}

static void tray_retirer(void)
{
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof nid);
    nid.cbSize = sizeof nid;
    nid.hWnd = g_appli;
    nid.uID = TRAY_UID;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

static void notifier(const wchar_t *texte)
{
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof nid);
    nid.cbSize = sizeof nid;
    nid.hWnd = g_appli;
    nid.uID = TRAY_UID;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    swprintf(nid.szInfoTitle, ARRAYSIZE(nid.szInfoTitle), L"DriverFacecam");
    swprintf(nid.szInfo, ARRAYSIZE(nid.szInfo), L"%ls", texte);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

/* --- lancement au demarrage de Windows (valeur Run de l'utilisateur) --- */

static int demarrage_actif(void)
{
    return RegGetValueW(HKEY_CURRENT_USER, INST_CLE_RUN, INST_VALEUR_RUN, RRF_RT_REG_SZ, NULL, NULL, NULL)
        == ERROR_SUCCESS;
}

static void demarrage_regler(int actif)
{
    HKEY k = NULL;
    LSTATUS s;
    if (actif) {
        wchar_t *v = ip_ligne_exe(INST_EXE, L"--fond");
        s = v ? RegCreateKeyExW(HKEY_CURRENT_USER, INST_CLE_RUN, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL)
              : ERROR_NOT_ENOUGH_MEMORY;
        if (s == ERROR_SUCCESS) {
            s = RegSetValueExW(k, INST_VALEUR_RUN, 0, REG_SZ, (const BYTE *)v, (DWORD)((wcslen(v) + 1) * sizeof *v));
            RegCloseKey(k);
        }
        free(v);
    } else {
        s = RegOpenKeyExW(HKEY_CURRENT_USER, INST_CLE_RUN, 0, KEY_SET_VALUE, &k);
        if (s == ERROR_SUCCESS) {
            s = RegDeleteValueW(k, INST_VALEUR_RUN);
            RegCloseKey(k);
        }
    }
    jr_ecrire(ORIGINE, "appli : lancement au démarrage de Windows %s (%ld)", actif ? "activé" : "désactivé", (long)s);
}

/* Premier lancement (valeur PremierLancement absente) : lancement au demarrage active. */
static void premier_lancement(void)
{
    HKEY k;
    DWORD un = 1;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, INST_CLE_APPLI, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &k,
                        NULL) != ERROR_SUCCESS)
        return;
    if (RegQueryValueExW(k, VALEUR_PREMIER, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) {
        demarrage_regler(1);
        RegSetValueExW(k, VALEUR_PREMIER, 0, REG_DWORD, (const BYTE *)&un, sizeof un);
    }
    RegCloseKey(k);
}

/* --- mises a jour --- */

static void rechercher(void)
{
    if (g_recherche) return;                /* sa reponse sert aussi a la recherche demandee par la page */
    if (upd_check_async(g_appli, APP_VERSION) == 0) {
        g_recherche = 1;
        return;
    }
    jr_ecrire(ORIGINE, "appli : recherche de mise à jour non lancée");
    um_recherche_finie(&g_m.maj, 0, NULL);
    poster_etat();
}

static void lancer_maj(void)
{
    if (!g_m.maj.version[0] || g_m.maj.phase != UM_MAJ_PRETE) return;      /* une seule a la fois */
    jr_ecrire(ORIGINE, "appli : mise à jour %s demandée", g_nouvelle.version);
    if (upd_install_async(g_appli, &g_nouvelle) != 0) {
        inst_message(MB_ICONWARNING, L"La mise \u00e0 jour n'a pas pu d\u00e9marrer. R\u00e9essaie.");
        return;
    }
    g_m.maj.phase = UM_MAJ_TELECHARGEMENT;
    g_m.maj.pourcent = 0;
    poster_etat();
}

/* --- fenetre de reglage --- */

/* Message de la page : reglages.json ou commande.json (lecteur ouvert d'abord si aucun flux n'est frais), mise a
   jour, recherche, puis l'etat. */
static void sur_message(const char *json, wchar_t **fichiers, int nfichiers)
{
    um_action a;
    (void)fichiers;
    (void)nfichiers;
    if (!json || um_appliquer(&g_m, json, strlen(json), df_unix_ms(), &a) != 0) return;
    switch (a.type) {
    case UA_REGLAGES:
        if (df_ecrire_reglages(&g_m.reg) != 0)
            jr_ecrire(ORIGINE, "fenêtre : reglages.json impossible à écrire (erreur %lu)", (unsigned long)GetLastError());
        break;
    case UA_COMMANDE:
        if (a.lecteur && lec_ouvrir() != 0) {
            um_echec(&g_m, df_unix_ms(), "Facecam corrig\xc3\xa9" "e impossible \xc3\xa0 ouvrir");
            break;
        }
        if (df_ecrire_commande(&a.cmd) != 0) {
            jr_ecrire(ORIGINE, "fenêtre : commande %s impossible à écrire (erreur %lu)", nom_commande(a.cmd.type),
                      (unsigned long)GetLastError());
            um_echec(&g_m, df_unix_ms(), "Commande impossible \xc3\xa0 transmettre");
        } else
            jr_ecrire(ORIGINE, "fenêtre : commande %s (id %lld)%s", nom_commande(a.cmd.type), a.cmd.id,
                      a.lecteur ? ", Facecam corrigée ouverte par la fenêtre" : "");
        break;
    case UA_MAJ:
        lancer_maj();
        break;
    case UA_RECHERCHER:
        rechercher();
        break;
    case UA_HAUTEUR:
        ui_hauteur(a.hauteur, a.vue);
        return;                             /* l'etat n'a pas change */
    default:
        break;
    }
    poster_etat();
}

/* Toutes les 500 ms, fenetre ouverte : etat.json, presence de la Facecam, fin des operations, lecteur. */
static void tick(void)
{
    const long long now = df_unix_ms();
    int change;
    g_m.etat_ok = df_lire_etat(&g_m.etat) == 0;
    g_m.facecam = fc_presente();
    change = um_tick(&g_m, now);
    if (g_m.relire_pixels) {
        g_m.relire_pixels = 0;
        lire_pixels();
        change = 1;
    }
    if (change) poster_etat();
    if (um_lecteur_a_fermer(&g_m, now)) {
        lec_fermer();
        um_lecteur_ferme(&g_m, df_unix_ms());     /* son flux parait encore frais 1,5 s dans etat.json */
    }
}

/* Fenetre fermee : minuteur et lecteur arretes, WebView2 deja libere ; l'appli continue. */
static void fenetre_fermee(void)
{
    KillTimer(g_appli, TIMER_TICK);
    lec_fermer();
    jr_ecrire(ORIGINE, "fenêtre fermée");
}

/* Ouvre la fenetre (ou la ramene devant) : modele neuf, sauf la mise a jour. */
static void ouvrir_fenetre(void)
{
    const um_maj garde = g_m.maj;
    int i;
    if (ui_window()) {
        ui_open(g_inst, sur_message, fenetre_fermee);
        return;
    }
    um_init(&g_m, APP_VERSION);
    g_m.maj = garde;
    if (g_m.maj.recherche != UM_RECH_EN_COURS) g_m.maj.recherche = UM_RECH_AUCUNE;
    /* reglages.json present mais illisible (ecriture en cours) : quelques essais, pour ne jamais ecrire les
       valeurs par defaut a la place des reglages gardes */
    for (i = 0; i < 10 && df_lire_reglages(&g_m.reg) != 0; i++) Sleep(100);
    if (i == 10) jr_ecrire(ORIGINE, "fenêtre : reglages.json illisible, valeurs par défaut");
    lire_pixels();
    g_m.relance = inst_relance_presente();
    g_m.etat_ok = df_lire_etat(&g_m.etat) == 0;
    g_m.facecam = fc_presente();
    um_tick(&g_m, df_unix_ms());
    jr_ecrire(ORIGINE, "fenêtre ouverte (version %s, Facecam %s)", APP_VERSION, g_m.facecam ? "branchée" : "absente");
    if (ui_open(g_inst, sur_message, fenetre_fermee) != 0) {
        jr_ecrire(ORIGINE, "fenêtre impossible à ouvrir");
        return;
    }
    SetTimer(g_appli, TIMER_TICK, TICK_MS, NULL);
}

/* --- menu de l'icone --- */

static const wchar_t *statut_camera(void)
{
    etat e;
    const int ok = df_lire_etat(&e) == 0;
    switch (etat_statut(ok ? &e : NULL, fc_presente(), df_unix_ms())) {
    case ST_ACTIVE: return L"Facecam corrig\u00e9e active";
    case ST_GELEE: return L"Facecam gel\u00e9e";
    default: return L"Facecam absente";
    }
}

/* Mise a jour depuis le menu : confirmation si une application utilise la camera, comme dans la page. */
static void maj_depuis_menu(void)
{
    etat e;
    wchar_t v[32], m[192];
    if (df_lire_etat(&e) == 0 && etat_frais(&e, df_unix_ms())) {
        large(g_m.maj.version, v, 32);
        swprintf(m, 192, L"L'image de Facecam corrig\u00e9e sera coup\u00e9e quelques secondes.\n\n"
                         L"Mettre \u00e0 jour vers v%ls ?", v);
        if (MessageBoxW(NULL, m, L"DriverFacecam", MB_YESNO | MB_ICONINFORMATION | MB_SETFOREGROUND) != IDYES) return;
    }
    lancer_maj();
}

/* pt : ancre donnee par l'icone (souris ou clavier). */
static void menu(POINT pt)
{
    HMENU m = CreatePopupMenu();
    char u[96];
    wchar_t t[96];
    UINT cmd;
    if (!m) return;
    if (g_m.maj.version[0]) {
        um_maj_libelle(&g_m.maj, u, sizeof u);
        large(u, t, 96);
        AppendMenuW(m, MF_STRING | (g_m.maj.phase != UM_MAJ_PRETE ? MF_GRAYED : 0), IDM_MAJ, t);
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, statut_camera());
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (demarrage_actif() ? MF_CHECKED : MF_UNCHECKED), IDM_DEMARRAGE,
                L"Lancer au d\u00e9marrage de Windows");
    AppendMenuW(m, MF_STRING, IDM_QUITTER, L"Quitter");
    SetForegroundWindow(g_appli);
    cmd = (UINT)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_appli, NULL);
    PostMessageW(g_appli, WM_NULL, 0, 0);
    DestroyMenu(m);
    if (cmd == IDM_MAJ) maj_depuis_menu();
    else if (cmd == IDM_DEMARRAGE) demarrage_regler(!demarrage_actif());
    else if (cmd == IDM_QUITTER) DestroyWindow(g_appli);
}

/* --- fenetre cachee --- */

static LRESULT CALLBACK appli_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == g_msg_taskbar && g_msg_taskbar != 0) {
        tray(NIM_ADD);                      /* l'Explorateur a redemarre : l'icone revient */
        return 0;
    }
    switch (msg) {
    case WM_TRAY:
        /* NOTIFYICON_VERSION_4 : clic ou Entree/Espace, clic droit ou touche Menu ; wParam : ancre a l'ecran */
        if (LOWORD(lp) == NIN_SELECT || LOWORD(lp) == NIN_KEYSELECT) ouvrir_fenetre();
        else if (LOWORD(lp) == WM_CONTEXTMENU) {
            POINT pt;
            pt.x = (short)LOWORD(wp);
            pt.y = (short)HIWORD(wp);
            menu(pt);
        }
        return 0;
    case WM_APP_OUVRIR:
        ouvrir_fenetre();
        return 0;
    case WM_SETTINGCHANGE:
        if (lp && lstrcmpW((LPCWSTR)lp, L"ImmersiveColorSet") == 0) tray(NIM_MODIFY);
        return 0;
    case WM_TIMER:
        if (wp == TIMER_TICK) tick();
        else if (wp == TIMER_MAJ) {
            rechercher();
            SetTimer(h, TIMER_MAJ, UM_RECHERCHE_JOUR_MS, NULL);
        }
        return 0;
    case WM_APP_UPDATE: {
        upd_info *i = (upd_info *)lp;
        g_recherche = 0;
        if (wp == UPD_CHECK_FAILED) jr_ecrire(ORIGINE, "appli : recherche de mise à jour impossible");
        if (i && g_m.maj.phase == UM_MAJ_PRETE) {
            g_nouvelle = *i;
            jr_ecrire(ORIGINE, "appli : version %s disponible", i->version);
        }
        um_recherche_finie(&g_m.maj, wp != UPD_CHECK_FAILED, i ? i->version : NULL);
        free(i);
        tray(NIM_MODIFY);
        poster_etat();
        return 0;
    }
    case WM_APP_UPDATE_PROGRESS:
        if (g_m.maj.phase == UM_MAJ_PRETE) return 0;
        if (wp == UPD_INSTALLATION) g_m.maj.phase = UM_MAJ_INSTALLATION;
        else g_m.maj.pourcent = (int)wp;
        poster_etat();
        return 0;
    case WM_APP_UPDATE_DONE:
        g_m.maj.phase = UM_MAJ_PRETE;
        if (wp == 0) {                      /* reussie, l'installeur aurait ferme l'appli : annulee ou en echec */
            jr_ecrire(ORIGINE, "appli : installation de la version %s finie (code %lu)", g_nouvelle.version,
                      (unsigned long)lp);
        } else {
            char *texte = (char *)lp;
            wchar_t *w = u8_to_w(texte);
            jr_ecrire(ORIGINE, "appli : %s", texte);
            if (w && ui_window()) inst_message(MB_ICONWARNING, w);
            else if (w) notifier(w);
            free(w);
            free(texte);
        }
        poster_etat();
        return 0;
    case WM_DESTROY:
        ui_close();
        KillTimer(h, TIMER_MAJ);
        tray_retirer();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* Appli residente, avec les droits de l'utilisateur. Un processus eleve n'ecrit jamais dans le dossier des
   reglages, modifiable par les utilisateurs : il refuse de demarrer. Une seule copie par session : une deuxieme
   demande la fenetre a la premiere (sauf --fond) puis s'arrete. */
static int appli(HINSTANCE instance, const ip_commande *c)
{
    HANDLE verrou;
    HRESULT hc;
    WNDCLASSEXW wc;
    MSG msg;
    int i, deja;
    if (inst_eleve()) {
        jr_ecrire(ORIGINE, "appli refusée : processus administrateur");
        if (c->fond) return 1;              /* lancement automatique : sans message */
        inst_message(MB_ICONWARNING, L"La fen\u00eatre de r\u00e9glage ne s'ouvre pas en administrateur. "
                                     L"Ouvre DriverFacecam depuis le menu D\u00e9marrer.");
        return 1;
    }
    /* apres une mise a jour, l'ancienne copie peut mettre quelques secondes a se fermer */
    for (i = 0;; i++) {
        verrou = CreateMutexW(NULL, FALSE, APPLI_MUTEX);
        deja = verrou && GetLastError() == ERROR_ALREADY_EXISTS;
        if (!deja || !c->maj || i == 40) break;
        CloseHandle(verrou);
        Sleep(250);
    }
    if (deja) {
        HWND w = NULL;
        for (i = 0; !c->fond && i < 20 && (w = FindWindowW(INST_CLASSE_APPLI, NULL)) == NULL; i++)
            Sleep(100);                     /* l'autre copie demarre : sa fenetre cachee arrive */
        if (w && !c->fond) {
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            AllowSetForegroundWindow(pid);
            PostMessageW(w, WM_APP_OUVRIR, 0, 0);
        }
        CloseHandle(verrou);
        return 0;
    }
    g_inst = instance;
    hc = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);     /* WebView2 : STA */
    um_init(&g_m, APP_VERSION);
    premier_lancement();
    g_msg_taskbar = RegisterWindowMessageW(L"TaskbarCreated");
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = appli_proc;
    wc.hInstance = instance;
    wc.lpszClassName = INST_CLASSE_APPLI;
    RegisterClassExW(&wc);
    /* fenetre ordinaire, jamais affichee : HWND_MESSAGE ne recoit pas TaskbarCreated */
    g_appli = CreateWindowExW(0, INST_CLASSE_APPLI, L"DriverFacecam", WS_OVERLAPPED, 0, 0, 0, 0, NULL, NULL,
                              instance, NULL);
    if (!g_appli) {
        jr_ecrire(ORIGINE, "appli : fenêtre cachée impossible à créer (erreur %lu)", (unsigned long)GetLastError());
        if (SUCCEEDED(hc)) CoUninitialize();
        if (verrou) CloseHandle(verrou);
        return 1;
    }
    tray(NIM_ADD);
    SetTimer(g_appli, TIMER_MAJ, UM_RECHERCHE_PREMIERE_MS, NULL);
    jr_ecrire(ORIGINE, "appli démarrée (version %s%s)", APP_VERSION, c->fond ? ", sans fenêtre" : "");
    if (c->maj) {
        wchar_t v[32], t[64];
        large(APP_VERSION, v, 32);
        swprintf(t, 64, L"Mise \u00e0 jour vers v%ls faite.", v);
        notifier(t);
    }
    if (!c->fond) ouvrir_fenetre();
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    jr_ecrire(ORIGINE, "appli fermée");
    if (SUCCEEDED(hc)) CoUninitialize();
    if (verrou) CloseHandle(verrou);
    return 0;
}

/* Mode qui utilise COM (multithread, comme l'essai), initialise ici. */
static int avec_com(const ip_commande *c)
{
    int rc;
    const HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    switch (c->mode) {
    case IP_INSTALLER: rc = inst_installer(c->sid); break;
    case IP_DESINSTALLER: rc = inst_desinstaller(); break;
    case IP_REACTIVER: rc = inst_reactiver(); break;
    case IP_RELANCER: rc = inst_relancer(); break;
    default: rc = 2; break;
    }
    if (SUCCEEDED(hr)) CoUninitialize();
    return rc;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE precedente, PWSTR ligne, int affichage)
{
    ip_commande c;
    wchar_t **argv;
    int argc = 0, rc;
    (void)precedente;
    (void)ligne;
    (void)affichage;
    /* DLL chargees par nom : System32 seulement, jamais le dossier de telechargement de l'exe */
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 2;
    ip_analyser(argc, argv, &c);
    /* journal : rien pour la relance (SYSTEM, journal Application), dossier du module pour un processus eleve,
       journal-fenetre.log du dossier des reglages sinon (un processus non eleve ne peut pas ecrire dans le premier) */
    if (c.mode == IP_RELANCER) jr_choisir(JR_AUCUN);
    else jr_choisir(inst_eleve() ? JR_MODULE : JR_FENETRE);
    switch (c.mode) {
    case IP_AUCUN: rc = inst_est_installe() ? appli(instance, &c) : installer_depuis_telechargement(c.maj); break;
    case IP_DESINSTALLER:
        rc = inst_eleve() ? avec_com(&c) : eleve(L"/desinstaller", L"D\u00e9sinstallation annul\u00e9e");
        break;
    case IP_INSTALLER:
    case IP_REACTIVER:
    case IP_RELANCER: rc = avec_com(&c); break;
    default: rc = 2; break;                     /* argument inconnu : rien n'est fait */
    }
    LocalFree(argv);
    return rc;
}
