/* DriverFacecam.c - point d'entree de DriverFacecam.exe : installeur, desinstalleur, reactivation, relance et
   fenetre de reglage, selon la ligne de commande.
     sans argument, hors de Program Files : installation (relance elevee avec /installer <SID>), puis
       /reactiver et la fenetre par l'exe installe ;
     sans argument, depuis Program Files : la fenetre (tache 11 ; d'ici la, fin immediate) ;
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
#include <wchar.h>
#include "install.h"
#include "instpur.h"
#include "journal.h"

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

/* Fenetre de reglage : tache 11. */
static int fenetre(void)
{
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
    (void)instance;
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
    case IP_AUCUN: rc = inst_est_installe() ? fenetre() : installer_depuis_telechargement(); break;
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
