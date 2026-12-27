/* DriverFacecam.c - point d'entree de DriverFacecam.exe : installeur, desinstalleur, reactivation, relance et
   fenetre de reglage, selon la ligne de commande.
     sans argument, hors de Program Files : installation (relance elevee avec /installer <SID>), puis
       /reactiver et la fenetre par l'exe installe ;
     sans argument, depuis Program Files : la fenetre de reglage (non elevee), qui echange avec le module par
       les fichiers de donnees.h, et propose les mises a jour (le nouvel exe, lance depuis %TEMP%, suit le
       parcours d'installation ci-dessus) ;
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

/* Double-clic sur l'exe telecharge : installation elevee, puis, avec les droits de l'utilisateur, declaration de
   la camera par l'exe installe, puis sa fenetre. */
static int installer_depuis_telechargement(void)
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
        return rc;
    }
    if (inst_lancer(INST_EXE, L"/reactiver", 60000, &code) != 0)
        jr_ecrire(ORIGINE, "installation : réactivation impossible à lancer (erreur %lu)", (unsigned long)GetLastError());
    else jr_ecrire(ORIGINE, "installation : réactivation terminée (code %lu)", (unsigned long)code);
    if (inst_lancer(INST_EXE, NULL, 0, NULL) != 0)                 /* la fenetre, par l'exe installe */
        jr_ecrire(ORIGINE, "installation : fenêtre impossible à ouvrir (erreur %lu)", (unsigned long)GetLastError());
    return 0;
}

/* ---------- fenetre de reglage ---------- */

#define FENETRE_MUTEX L"Local\\DriverFacecam-fenetre"
#define FENETRE_CLASSE L"DriverFacecamUI"           /* classe de ui.c */
#define TICK_MS 500

static um_modele g_m;
static defect g_px[PX_MAX];
static upd_info g_nouvelle;                 /* version annoncee (g_m.maj non vide) */
static int g_maj_en_cours;                  /* telechargement lance : un seul a la fois */

static const char *nom_commande(cmd_type t)
{
    return t == CMD_PROPOSER ? "proposer" : t == CMD_ANNULER ? "annuler" : t == CMD_ETALONNER ? "étalonner" : "?";
}

static void poster_etat(void)
{
    char *j = um_etat_json(&g_m, df_unix_ms());
    if (j) {
        ui_post(j);
        free(j);
    }
}

static HWND g_recepteur;

static void lire_pixels(void)
{
    const int n = df_lire_pixels(g_px, PX_MAX);
    g_m.pixels = n < 0 ? 0 : n;
}

/* Fenetre invisible qui recoit les reponses des fils de updater.h : un message de fenetre arrive aussi pendant
   une boite de dialogue, contrairement a un message de fil. */
static LRESULT CALLBACK recepteur(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_APP_UPDATE) {
        upd_info *i = (upd_info *)lp;
        if (wp == UPD_CHECK_FAILED) jr_ecrire(ORIGINE, "fenêtre : recherche de mise à jour impossible");
        else if (i) {
            g_nouvelle = *i;
            memcpy(g_m.maj.version, i->version, sizeof g_m.maj.version);
            jr_ecrire(ORIGINE, "fenêtre : version %s disponible", i->version);
            poster_etat();
        }
        free(i);
        return 0;
    }
    if (msg == WM_APP_UPDATE_DONE) {
        g_maj_en_cours = 0;
        if (wp == 0) {                      /* le nouvel exe attend que celui-ci soit libre : fermeture */
            jr_ecrire(ORIGINE, "fenêtre : installation de la version %s lancée", g_nouvelle.version);
            ui_close();
        } else {
            char *texte = (char *)lp;
            wchar_t *w = u8_to_w(texte);
            jr_ecrire(ORIGINE, "fenêtre : %s", texte);
            if (w) inst_message(MB_ICONWARNING, w);
            free(w);
            free(texte);
        }
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static HWND creer_recepteur(HINSTANCE instance)
{
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = recepteur;
    wc.hInstance = instance;
    wc.lpszClassName = L"DriverFacecamMaj";
    RegisterClassExW(&wc);
    return CreateWindowExW(0, wc.lpszClassName, NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, instance, NULL);
}

/* Message de la page : reglages.json ou commande.json (lecteur ouvert d'abord si aucun flux n'est frais), puis
   l'etat. */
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
        if (g_maj_en_cours) break;
        jr_ecrire(ORIGINE, "fenêtre : mise à jour %s demandée", g_nouvelle.version);
        if (upd_install_async(g_recepteur, &g_nouvelle) == 0) g_maj_en_cours = 1;
        else inst_message(MB_ICONWARNING, L"La mise \u00e0 jour n'a pas pu d\u00e9marrer. R\u00e9essaie.");
        break;
    default:
        break;
    }
    poster_etat();
}

/* Toutes les 500 ms : etat.json, presence de la Facecam, fin des operations, lecteur. */
static void CALLBACK minuteur(HWND h, UINT msg, UINT_PTR id, DWORD t)
{
    const long long now = df_unix_ms();
    int change;
    (void)h;
    (void)msg;
    (void)id;
    (void)t;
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

/* Fenetre de reglage, avec les droits de l'utilisateur. Un processus eleve n'ecrit jamais dans le dossier des
   reglages, modifiable par les utilisateurs : il refuse d'ouvrir la fenetre. Une seule fenetre a la fois. */
static int fenetre(HINSTANCE instance)
{
    HANDLE verrou;
    HRESULT hc;
    MSG msg;
    UINT_PTR tick;
    int i;
    if (inst_eleve()) {
        jr_ecrire(ORIGINE, "fenêtre refusée : processus administrateur");
        inst_message(MB_ICONWARNING, L"La fen\u00eatre de r\u00e9glage ne s'ouvre pas en administrateur. "
                                     L"Ouvre DriverFacecam depuis le menu D\u00e9marrer.");
        return 1;
    }
    verrou = CreateMutexW(NULL, FALSE, FENETRE_MUTEX);
    if (verrou && GetLastError() == ERROR_ALREADY_EXISTS) {
        const HWND w = FindWindowW(FENETRE_CLASSE, NULL);
        if (w) {
            if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
            SetForegroundWindow(w);
        }
        CloseHandle(verrou);
        return 0;
    }
    hc = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);     /* WebView2 : STA */
    um_init(&g_m, APP_VERSION);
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
    if (ui_open(instance, sur_message) != 0) {
        jr_ecrire(ORIGINE, "fenêtre impossible à ouvrir");
        if (SUCCEEDED(hc)) CoUninitialize();
        if (verrou) CloseHandle(verrou);
        return 1;
    }
    tick = SetTimer(NULL, 0, TICK_MS, minuteur);
    g_recepteur = creer_recepteur(instance);
    if (!g_recepteur || upd_check_async(g_recepteur, APP_VERSION) != 0)
        jr_ecrire(ORIGINE, "fenêtre : recherche de mise à jour non lancée");
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (tick) KillTimer(NULL, tick);
    if (g_recepteur) DestroyWindow(g_recepteur);
    lec_fermer();
    jr_ecrire(ORIGINE, "fenêtre fermée");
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
    case IP_AUCUN: rc = inst_est_installe() ? fenetre(instance) : installer_depuis_telechargement(); break;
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
