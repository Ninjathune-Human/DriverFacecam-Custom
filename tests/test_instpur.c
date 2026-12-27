/* test_instpur.c - fonctions pures de l'installeur : ligne de commande, chemins, identifiants de la Facecam,
   XML des taches planifiees, fichiers de l'essai. */
#include <stdlib.h>
#include <wchar.h>
#include "check.h"
#include "instpur.h"

#define EXE L"C:\\Program Files\\DriverFacecam\\DriverFacecam.exe"

/* 1 si les chaines larges sont egales (affiche les deux sinon). */
static int egal(const wchar_t *a, const wchar_t *b)
{
    if (a && b && wcscmp(a, b) == 0) return 1;
    printf("  obtenu : %ls\n  attendu : %ls\n", a ? a : L"(null)", b ? b : L"(null)");
    return 0;
}

static int contient(const wchar_t *s, const wchar_t *motif)
{
    return s && wcsstr(s, motif) != NULL;
}

static int nombre(const wchar_t *s, const wchar_t *motif)
{
    int n = 0;
    const size_t m = wcslen(motif);
    while (s && (s = wcsstr(s, motif)) != NULL) {
        n++;
        s += m;
    }
    return n;
}

static ip_mode mode(int argc, const wchar_t *a1, const wchar_t *a2, const wchar_t **sid)
{
    wchar_t *argv[4];
    ip_commande c;
    argv[0] = (wchar_t *)L"DriverFacecam.exe";
    argv[1] = (wchar_t *)a1;
    argv[2] = (wchar_t *)a2;
    argv[3] = NULL;
    ip_analyser(argc, argv, &c);
    if (sid) *sid = c.sid;
    return c.mode;
}

/* Options de l'appli (--fond, --maj) : mode et drapeaux. */
static ip_mode appli(int argc, const wchar_t *a1, const wchar_t *a2, int *fond, int *maj)
{
    wchar_t *argv[4];
    ip_commande c;
    argv[0] = (wchar_t *)L"DriverFacecam.exe";
    argv[1] = (wchar_t *)a1;
    argv[2] = (wchar_t *)a2;
    argv[3] = NULL;
    c.fond = c.maj = 7;
    ip_analyser(argc, argv, &c);
    *fond = c.fond;
    *maj = c.maj;
    return c.mode;
}

static void options_appli(void)
{
    int fond, maj;
    CHECK(appli(1, NULL, NULL, &fond, &maj) == IP_AUCUN && fond == 0 && maj == 0);
    CHECK(appli(2, L"--fond", NULL, &fond, &maj) == IP_AUCUN && fond == 1 && maj == 0);
    CHECK(appli(2, L"--MAJ", NULL, &fond, &maj) == IP_AUCUN && fond == 0 && maj == 1);
    CHECK(appli(3, L"--fond", L"--maj", &fond, &maj) == IP_AUCUN && fond == 1 && maj == 1);
    CHECK(appli(3, L"--maj", L"--fond", &fond, &maj) == IP_AUCUN && fond == 1 && maj == 1);
    CHECK(appli(3, L"--fond", L"--fond", &fond, &maj) == IP_INCONNU && fond == 0 && maj == 0);
    CHECK(appli(3, L"--fond", L"/installer", &fond, &maj) == IP_INCONNU);
    CHECK(appli(3, L"/installer", L"--fond", &fond, &maj) == IP_INCONNU && fond == 0);
    CHECK(appli(2, L"--fon", NULL, &fond, &maj) == IP_INCONNU && fond == 0);
    CHECK(appli(2, L"-fond", NULL, &fond, &maj) == IP_INCONNU);
    CHECK(appli(2, L"/desinstaller", NULL, &fond, &maj) == IP_DESINSTALLER && fond == 0 && maj == 0);
}

static void ligne_de_commande(void)
{
    const wchar_t *sid = L"x";
    CHECK(mode(1, NULL, NULL, &sid) == IP_AUCUN && sid == NULL);
    CHECK(mode(0, NULL, NULL, NULL) == IP_AUCUN);
    CHECK(mode(2, L"/installer", NULL, &sid) == IP_INSTALLER && sid == NULL);
    CHECK(mode(3, L"/installer", L"S-1-5-21-1004336348-1177238915-682003330-1001", &sid) == IP_INSTALLER);
    CHECK(egal(sid, L"S-1-5-21-1004336348-1177238915-682003330-1001"));
    CHECK(mode(3, L"/installer", L"pas un sid", NULL) == IP_INCONNU);
    CHECK(mode(3, L"/installer", L"S-1-5-21-1&calc", NULL) == IP_INCONNU);
    CHECK(mode(2, L"/INSTALLER", NULL, NULL) == IP_INSTALLER);
    CHECK(mode(2, L"/desinstaller", NULL, NULL) == IP_DESINSTALLER);
    CHECK(mode(2, L"/reactiver", NULL, NULL) == IP_REACTIVER);
    CHECK(mode(2, L"/Relancer", NULL, NULL) == IP_RELANCER);
    CHECK(mode(3, L"/reactiver", L"S-1-5-18", NULL) == IP_INCONNU);
    CHECK(mode(2, L"installer", NULL, NULL) == IP_INCONNU);
    CHECK(mode(2, L"/installe", NULL, NULL) == IP_INCONNU);
    CHECK(mode(2, L"", NULL, NULL) == IP_INCONNU);
    CHECK(mode(2, NULL, NULL, NULL) == IP_INCONNU);
}

static void sid_et_chemins(void)
{
    CHECK(ip_sid_valide(L"S-1-5-18"));
    CHECK(ip_sid_valide(L"S-1-5-21-1004336348-1177238915-682003330-1001"));
    CHECK(!ip_sid_valide(L"S-1-"));
    CHECK(!ip_sid_valide(L"S-1-5-"));
    CHECK(!ip_sid_valide(L"S-1-5--18"));
    CHECK(!ip_sid_valide(L"S-2-5-18"));
    CHECK(!ip_sid_valide(L"s-1-5-18 /desinstaller"));
    CHECK(!ip_sid_valide(L""));
    CHECK(!ip_sid_valide(NULL));

    CHECK(ip_meme_chemin(L"c:\\program files\\driverfacecam\\DRIVERFACECAM.EXE", EXE));
    CHECK(!ip_meme_chemin(L"C:\\Users\\x\\Downloads\\DriverFacecam.exe", EXE));
    CHECK(!ip_meme_chemin(L"C:\\Program Files\\DriverFacecam\\DriverFacecam.ex", EXE));
    CHECK(!ip_meme_chemin(L"C:\\Program Files\\DriverFac\u00e9cam\\DriverFacecam.exe", EXE));
    CHECK(!ip_meme_chemin(NULL, EXE));

    CHECK(ip_windows_ok(10, 22621));
    CHECK(ip_windows_ok(10, 26100));
    CHECK(!ip_windows_ok(10, 22000));
    CHECK(!ip_windows_ok(10, 19045));
    CHECK(!ip_windows_ok(6, 30000));
    CHECK(ip_windows_ok(11, 0));
}

static void identifiants(void)
{
    wchar_t id[128];
    const wchar_t *lien = L"\\\\?\\usb#vid_0fd9&pid_0078&mi_00#7&2f1a7b3c&0&0000#"
                          L"{e5323777-f976-4f5b-9b55-b94699c46e44}\\global";
    CHECK(ip_instance_depuis_lien(lien, id, 128) == 0);
    CHECK(egal(id, L"USB\\VID_0FD9&PID_0078&MI_00\\7&2F1A7B3C&0&0000"));
    CHECK(ip_instance_depuis_lien(L"usb#vid_0fd9&pid_0078&mi_00#7&1&0&0000", id, 128) == 0);
    CHECK(egal(id, L"USB\\VID_0FD9&PID_0078&MI_00\\7&1&0&0000"));
    CHECK(ip_instance_depuis_lien(lien, id, 20) == -1 && id[0] == 0);
    CHECK(ip_instance_depuis_lien(L"", id, 128) == -1);
    CHECK(ip_instance_depuis_lien(L"\\\\?\\#{e5323777}", id, 128) == -1);
    CHECK(ip_instance_depuis_lien(NULL, id, 128) == -1);

    CHECK(ip_lien_facecam(lien));
    CHECK(ip_lien_facecam(L"\\\\?\\USB#VID_0FD9&PID_0078&MI_00#7&1&0&0000#{guid}\\global"));
    CHECK(!ip_lien_facecam(L"\\\\?\\usb#vid_046d&pid_085b&mi_00#7&1&0&0000#{guid}\\global"));
    CHECK(!ip_lien_facecam(L"\\\\?\\swd#vcamdevapi#{guid}"));
    CHECK(!ip_lien_facecam(NULL));

    CHECK(ip_id_facecam(L"USB\\VID_0FD9&PID_0078\\FW1234"));
    CHECK(ip_id_facecam(L"usb\\vid_0fd9&pid_0078&mi_00\\7&1&0&0000"));
    CHECK(ip_id_facecam(L"USB\\VID_0FD9&PID_0077&MI_02\\7&1&0&0002"));
    CHECK(!ip_id_facecam(L"USB\\VID_0FD9&PID_00780\\X"));
    CHECK(!ip_id_facecam(L"USB\\VID_0FD9&PID_0080\\X"));
    CHECK(!ip_id_facecam(L"HID\\VID_0FD9&PID_0078\\X"));
    CHECK(!ip_id_facecam(NULL));

    CHECK(ip_id_camera(L"USB\\VID_0FD9&PID_0078&MI_00\\7&2F1A7B3C&0&0000", 0));
    CHECK(ip_id_camera(L"usb\\vid_0fd9&pid_0078&mi_00\\7&2f1a7b3c&0&0000", 0));
    CHECK(!ip_id_camera(L"USB\\VID_0FD9&PID_0078&MI_00\\7&2F1A7B3C&0&0000", 1));
    CHECK(ip_id_camera(L"USB\\VID_0FD9&PID_0077&MI_00\\7&1&0&0000", 1));
    CHECK(!ip_id_camera(L"USB\\VID_0FD9&PID_0078&MI_02\\7&1&0&0002", 0));
    CHECK(!ip_id_camera(L"USB\\VID_0FD9&PID_0078\\FW1234", 0));
    CHECK(!ip_id_camera(L"USB\\VID_0FD9&PID_0078&MI_00\\", 0));
}

static void fichiers_essai(void)
{
    CHECK(ip_fichier_essai(L"FacecamVCam.dll"));
    CHECK(ip_fichier_essai(L"FacecamVCamSetup.exe"));
    CHECK(ip_fichier_essai(L"facecamvcam.dll.ancienne"));
    CHECK(ip_fichier_essai(L"pixels.txt"));
    CHECK(ip_fichier_essai(L"lissage.txt"));
    CHECK(ip_fichier_essai(L"masquage-off"));
    CHECK(ip_fichier_essai(L"commande.txt"));
    CHECK(ip_fichier_essai(L"verif.log"));
    CHECK(ip_fichier_essai(L"VCAM.LOG"));
    CHECK(ip_fichier_essai(L"zoom-12.bmp"));
    CHECK(ip_fichier_essai(L"avec-masquage.bmp"));
    CHECK(!ip_fichier_essai(L"reglages.json"));
    CHECK(!ip_fichier_essai(L"pixels.txt.bak"));
    CHECK(!ip_fichier_essai(L"notes.docx"));
    CHECK(!ip_fichier_essai(L"log"));
    CHECK(!ip_fichier_essai(L".bmpx"));
    CHECK(!ip_fichier_essai(L""));
    CHECK(!ip_fichier_essai(NULL));

    CHECK(ip_fichier_produit(L"DriverFacecam.exe"));
    CHECK(ip_fichier_produit(L"FacecamVCam.dll"));
    CHECK(ip_fichier_produit(L"facecamvcam.dll"));
    CHECK(ip_fichier_produit(L"DriverFacecam.exe.ancien"));
    CHECK(!ip_fichier_produit(L"DriverFacecam.exe.1234-1.supprime"));
    CHECK(!ip_fichier_produit(L"FacecamVCam.dll.1234-2.SUPPRIME"));
    CHECK(!ip_fichier_produit(L"notes.txt"));
    CHECK(!ip_fichier_produit(L""));
    CHECK(!ip_fichier_produit(NULL));
    CHECK(!ip_fichier_essai(L"FacecamVCam.dll.1234-3.supprime"));
    CHECK(ip_deja_supprime(L"x.1-1.supprime") && !ip_deja_supprime(L"pixels.txt") && !ip_deja_supprime(NULL));
}

/* DLL chargee par Frame Server : decision d'arreter le service camera avant de la supprimer ou de la remplacer */
static void dll_du_module(void)
{
    /* desinstallation : seule la DLL du module justifie l'arret du service quand elle est utilisee */
    CHECK(ip_dll_module(L"FacecamVCam.dll"));
    CHECK(ip_dll_module(L"facecamvcam.DLL"));
    CHECK(!ip_dll_module(L"DriverFacecam.exe"));
    CHECK(!ip_dll_module(L"FacecamVCam.dll.20100-2.supprime"));
    CHECK(!ip_dll_module(L"FacecamVCam.dll.ancienne"));
    CHECK(!ip_dll_module(L"FacecamVCam.dl"));
    CHECK(!ip_dll_module(L"FacecamVCam.pdb"));
    CHECK(!ip_dll_module(L""));
    CHECK(!ip_dll_module(NULL));

    /* installation : DLL mise de cote (« FacecamVCam.dll.*.supprime »), peut-etre encore chargee */
    CHECK(ip_dll_mise_de_cote(L"FacecamVCam.dll.20100-2.supprime"));        /* nom ecrit par la desinstallation */
    CHECK(ip_dll_mise_de_cote(L"facecamvcam.DLL.1234-1.SUPPRIME"));
    CHECK(ip_dll_mise_de_cote(L"FacecamVCam.dll.x.supprime"));
    CHECK(!ip_dll_mise_de_cote(L"FacecamVCam.dll"));
    CHECK(!ip_dll_mise_de_cote(L"DriverFacecam.exe.20100-1.supprime"));     /* l'exe : pas d'arret */
    CHECK(!ip_dll_mise_de_cote(L"FacecamVCamSetup.exe.1-1.supprime"));
    CHECK(!ip_dll_mise_de_cote(L"FacecamVCam.dllx.1-1.supprime"));
    CHECK(!ip_dll_mise_de_cote(L"FacecamVCam.dll.supprime"));               /* « .* » : un point de chaque cote */
    CHECK(!ip_dll_mise_de_cote(L"FacecamVCam.dll.20100-2.supprime.txt"));
    CHECK(!ip_dll_mise_de_cote(L"FacecamVCam.dll.ancienne"));
    CHECK(!ip_dll_mise_de_cote(L"x\\FacecamVCam.dll.1-1.supprime"));
    CHECK(!ip_dll_mise_de_cote(L""));
    CHECK(!ip_dll_mise_de_cote(NULL));
    /* une DLL mise de cote est laissee par vider_dossier (elle part au redemarrage) */
    CHECK(ip_deja_supprime(L"FacecamVCam.dll.20100-2.supprime"));
}

static const wchar_t *XML_REACTIVATION =
    L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
    L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
    L"  <RegistrationInfo>\r\n"
    L"    <Author>DriverFacecam Custom</Author>\r\n"
    L"    <Description>Red\u00e9clare \u00ab Facecam corrig\u00e9e \u00bb \u00e0 l'ouverture de session.</Description>\r\n"
    L"  </RegistrationInfo>\r\n"
    L"  <Triggers>\r\n"
    L"    <LogonTrigger>\r\n"
    L"      <Enabled>true</Enabled>\r\n"
    L"      <UserId>PC-NINJA\\ninja</UserId>\r\n"
    L"    </LogonTrigger>\r\n"
    L"  </Triggers>\r\n"
    L"  <Principals>\r\n"
    L"    <Principal id=\"Author\">\r\n"
    L"      <UserId>PC-NINJA\\ninja</UserId>\r\n"
    L"      <LogonType>InteractiveToken</LogonType>\r\n"
    L"      <RunLevel>LeastPrivilege</RunLevel>\r\n"
    L"    </Principal>\r\n"
    L"  </Principals>\r\n"
    L"  <Settings>\r\n"
    L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
    L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
    L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
    L"    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
    L"    <Enabled>true</Enabled>\r\n"
    L"    <ExecutionTimeLimit>PT1M</ExecutionTimeLimit>\r\n"
    L"  </Settings>\r\n"
    L"  <Actions Context=\"Author\">\r\n"
    L"    <Exec>\r\n"
    L"      <Command>\"C:\\Program Files\\DriverFacecam\\DriverFacecam.exe\"</Command>\r\n"
    L"      <Arguments>/reactiver</Arguments>\r\n"
    L"    </Exec>\r\n"
    L"  </Actions>\r\n"
    L"</Task>\r\n";

static const wchar_t *XML_RELANCE =
    L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
    L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
    L"  <RegistrationInfo>\r\n"
    L"    <Author>DriverFacecam Custom</Author>\r\n"
    L"    <Description>Red\u00e9marre la Facecam quand \u00ab Facecam corrig\u00e9e \u00bb signale un gel.</Description>\r\n"
    L"  </RegistrationInfo>\r\n"
    L"  <Triggers>\r\n"
    L"    <EventTrigger>\r\n"
    L"      <Enabled>true</Enabled>\r\n"
    L"      <Subscription>&lt;QueryList&gt;&lt;Query Id=\"0\" Path=\"Application\"&gt;&lt;Select Path=\"Application\"&gt;"
    L"*[System[Provider[@Name='DriverFacecam'] and EventID=1]]&lt;/Select&gt;&lt;/Query&gt;&lt;/QueryList&gt;</Subscription>\r\n"
    L"    </EventTrigger>\r\n"
    L"  </Triggers>\r\n"
    L"  <Principals>\r\n"
    L"    <Principal id=\"Author\">\r\n"
    L"      <UserId>S-1-5-18</UserId>\r\n"
    L"      <RunLevel>HighestAvailable</RunLevel>\r\n"
    L"    </Principal>\r\n"
    L"  </Principals>\r\n"
    L"  <Settings>\r\n"
    L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
    L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
    L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
    L"    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
    L"    <Enabled>true</Enabled>\r\n"
    L"    <ExecutionTimeLimit>PT2M</ExecutionTimeLimit>\r\n"
    L"  </Settings>\r\n"
    L"  <Actions Context=\"Author\">\r\n"
    L"    <Exec>\r\n"
    L"      <Command>\"C:\\Program Files\\DriverFacecam\\DriverFacecam.exe\"</Command>\r\n"
    L"      <Arguments>/relancer</Arguments>\r\n"
    L"    </Exec>\r\n"
    L"  </Actions>\r\n"
    L"</Task>\r\n";

static void xml_des_taches(void)
{
    wchar_t *x = ip_xml_reactivation(EXE, L"PC-NINJA\\ninja");
    CHECK(egal(x, XML_REACTIVATION));
    free(x);

    /* compte et chemin echappes ; un SID sert tel quel */
    x = ip_xml_reactivation(L"C:\\A&B\\<x>.exe", L"D\u00e9v & \"Co\"\\l'\u00e9l\u00e8ve");
    CHECK(contient(x, L"<Command>\"C:\\A&amp;B\\&lt;x&gt;.exe\"</Command>"));
    CHECK(nombre(x, L"<UserId>D\u00e9v &amp; &quot;Co&quot;\\l&apos;\u00e9l\u00e8ve</UserId>") == 2);
    free(x);
    x = ip_xml_reactivation(EXE, L"S-1-5-21-1-2-3-1001");
    CHECK(nombre(x, L"<UserId>S-1-5-21-1-2-3-1001</UserId>") == 2);
    free(x);
    CHECK(ip_xml_reactivation(EXE, L"") == NULL);
    CHECK(ip_xml_reactivation(NULL, L"S-1-5-18") == NULL);
    CHECK(ip_xml_reactivation(EXE, NULL) == NULL);

    x = ip_xml_relance(EXE);
    CHECK(egal(x, XML_RELANCE));
    free(x);
    CHECK(ip_xml_relance(L"") == NULL);
    CHECK(ip_xml_relance(NULL) == NULL);
}

static void lignes_de_commande(void)
{
    wchar_t *s = ip_commande_pnputil(L"C:\\Windows\\system32", L"USB\\VID_0FD9&PID_0078&MI_00\\7&2F1A7B3C&0&0000");
    CHECK(egal(s, L"\"C:\\Windows\\system32\\pnputil.exe\" /restart-device "
                  L"\"USB\\VID_0FD9&PID_0078&MI_00\\7&2F1A7B3C&0&0000\""));
    free(s);
    CHECK(ip_commande_pnputil(L"C:\\Windows\\system32", L"USB\\X\" /remove-device \"Y") == NULL);
    CHECK(ip_commande_pnputil(L"C:\\Windows\\system32", L"") == NULL);
    CHECK(ip_commande_pnputil(NULL, L"USB\\X") == NULL);

    s = ip_desinstallation(EXE);
    CHECK(egal(s, L"\"C:\\Program Files\\DriverFacecam\\DriverFacecam.exe\" /desinstaller"));
    free(s);
    CHECK(ip_desinstallation(L"") == NULL);

    s = ip_ligne_exe(EXE, L"/reactiver");
    CHECK(egal(s, L"\"C:\\Program Files\\DriverFacecam\\DriverFacecam.exe\" /reactiver"));
    free(s);
    /* valeur Run de l'utilisateur : l'appli au demarrage de Windows, sans fenetre */
    s = ip_ligne_exe(EXE, L"--fond");
    CHECK(egal(s, L"\"C:\\Program Files\\DriverFacecam\\DriverFacecam.exe\" --fond"));
    free(s);
    s = ip_ligne_exe(EXE, NULL);
    CHECK(egal(s, L"\"C:\\Program Files\\DriverFacecam\\DriverFacecam.exe\""));
    free(s);
    s = ip_ligne_exe(EXE, L"");
    CHECK(egal(s, L"\"C:\\Program Files\\DriverFacecam\\DriverFacecam.exe\""));
    free(s);
}

#define D L"\\\\?\\C:\\ProgramData\\DriverFacecam"

static void securite(void)
{
    wchar_t nom[64];
    /* au plus un redemarrage de la Facecam par 2 minutes */
    CHECK(IP_RELANCE_INTERVALLE_MS == 120000ULL);
    CHECK(ip_relance_permise(1000000, 0));                         /* jamais relancee */
    CHECK(!ip_relance_permise(1000000, 1000000));
    CHECK(!ip_relance_permise(1000000 + 119999, 1000000));
    CHECK(ip_relance_permise(1000000 + 120000, 1000000));
    CHECK(ip_relance_permise(1000000, 1000000 + 5000));            /* horloge reculee */

    /* fichier directement dans le dossier attendu (chemins finaux de GetFinalPathNameByHandleW) */
    CHECK(ip_directement_sous(D, D L"\\pixels.txt"));
    CHECK(ip_directement_sous(D, L"\\\\?\\c:\\programdata\\driverfacecam\\R\u00e9glages.json"));
    CHECK(!ip_directement_sous(D, L"\\\\?\\C:\\Windows\\System32\\pixels.txt"));
    CHECK(!ip_directement_sous(D, D L"\\x\\pixels.txt"));
    CHECK(!ip_directement_sous(D, L"\\\\?\\C:\\ProgramData\\DriverFacecamX\\pixels.txt"));
    CHECK(!ip_directement_sous(D, D L"\\"));
    CHECK(!ip_directement_sous(D, D));
    CHECK(!ip_directement_sous(L"", L"\\x"));
    CHECK(!ip_directement_sous(NULL, D L"\\a"));

    /* dossier de donnees mis de cote */
    CHECK(ip_nom_ancien(nom, 64, L"DriverFacecam", 2026, 11, 28, 21, 5, 9) == 0);
    CHECK(egal(nom, L"DriverFacecam.ancien-20261128-210509"));
    CHECK(ip_nom_ancien(nom, 64, L"reglages", 2026, 1, 2, 3, 4, 5) == 0);
    CHECK(egal(nom, L"reglages.ancien-20260102-030405"));
    CHECK(ip_nom_ancien(nom, 20, L"DriverFacecam", 2026, 11, 28, 21, 5, 9) == -1 && nom[0] == 0);
    CHECK(ip_nom_ancien(nom, 64, L"", 2026, 11, 28, 21, 5, 9) == -1 && nom[0] == 0);
    CHECK(ip_nom_ancien(nom, 64, NULL, 2026, 11, 28, 21, 5, 9) == -1 && nom[0] == 0);

    /* evenements de la relance : jamais l'identifiant 1, qui declenche la tache de relance */
    CHECK(IP_EV_GEL == 1);
    CHECK(IP_EV_RELANCE != 1 && IP_EV_PNPUTIL != 1 && IP_EV_PNPUTIL_LONG != 1 && IP_EV_IGNOREE != 1
          && IP_EV_INTROUVABLE != 1 && IP_EV_REACTIVATION != 1);
    CHECK(ip_evenement_permis(IP_EV_RELANCE) && ip_evenement_permis(IP_EV_REACTIVATION) && !ip_evenement_permis(1));
}

int main(void)
{
    ligne_de_commande();
    options_appli();
    sid_et_chemins();
    identifiants();
    fichiers_essai();
    dll_du_module();
    xml_des_taches();
    lignes_de_commande();
    securite();
    FIN("test_instpur");
}
