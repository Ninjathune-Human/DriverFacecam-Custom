/* instpur.c - fonctions pures de l'installeur (sans Windows). */
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "instpur.h"

#define BUILD_MIN 22621UL       /* Windows 11 2022 : API des cameras associees */
#define NOM_DLL L"FacecamVCam.dll"

static wchar_t minuscule(wchar_t c)
{
    return (c >= L'A' && c <= L'Z') ? (wchar_t)(c - L'A' + L'a') : c;
}

static wchar_t majuscule(wchar_t c)
{
    return (c >= L'a' && c <= L'z') ? (wchar_t)(c - L'a' + L'A') : c;
}

static int vide(const wchar_t *s)
{
    return !s || !s[0];
}

/* 1 si s commence par debut, sans tenir compte de la casse (ASCII). */
static int commence(const wchar_t *s, const wchar_t *debut)
{
    for (; *debut; s++, debut++)
        if (minuscule(*s) != minuscule(*debut)) return 0;
    return 1;
}

/* 1 si s finit par fin, sans tenir compte de la casse (ASCII). */
static int finit(const wchar_t *s, const wchar_t *fin)
{
    const size_t a = wcslen(s), b = wcslen(fin);
    return a >= b && ip_meme_chemin(s + a - b, fin);
}

/* 1 si motif apparait dans s, sans tenir compte de la casse (ASCII). */
static int contient(const wchar_t *s, const wchar_t *motif)
{
    for (; *s; s++)
        if (commence(s, motif)) return 1;
    return 0;
}

int ip_meme_chemin(const wchar_t *a, const wchar_t *b)
{
    if (!a || !b) return 0;
    for (; *a && *b; a++, b++)
        if (minuscule(*a) != minuscule(*b)) return 0;
    return *a == *b;
}

int ip_sid_valide(const wchar_t *s)
{
    int chiffres = 0;
    size_t n = 0;
    if (!s || !commence(s, L"S-1-")) return 0;
    for (s += 4; *s; s++) {
        if (++n > 180) return 0;
        if (*s >= L'0' && *s <= L'9') chiffres++;
        else if (*s == L'-' && chiffres > 0) chiffres = 0;
        else return 0;
    }
    return chiffres > 0;
}

void ip_analyser(int argc, wchar_t *const *argv, ip_commande *out)
{
    const wchar_t *opt;
    int i;
    if (!out) return;
    out->mode = IP_INCONNU;
    out->sid = NULL;
    out->fond = out->maj = 0;
    if (argc <= 1 || !argv) { out->mode = IP_AUCUN; return; }
    opt = argv[1];
    if (!opt || argc > 3) return;
    if (opt[0] == L'-' && opt[1] == L'-') {
        for (i = 1; i < argc; i++) {
            if (argv[i] && ip_meme_chemin(argv[i], L"--fond") && !out->fond) out->fond = 1;
            else if (argv[i] && ip_meme_chemin(argv[i], L"--maj") && !out->maj) out->maj = 1;
            else {
                out->fond = out->maj = 0;
                return;
            }
        }
        out->mode = IP_AUCUN;
        return;
    }
    if (ip_meme_chemin(opt, L"/installer")) {
        if (argc == 3) {
            if (!ip_sid_valide(argv[2])) return;
            out->sid = argv[2];
        }
        out->mode = IP_INSTALLER;
        return;
    }
    if (argc != 2) return;
    if (ip_meme_chemin(opt, L"/desinstaller")) out->mode = IP_DESINSTALLER;
    else if (ip_meme_chemin(opt, L"/reactiver")) out->mode = IP_REACTIVER;
    else if (ip_meme_chemin(opt, L"/relancer")) out->mode = IP_RELANCER;
}

int ip_windows_ok(unsigned long majeur, unsigned long build)
{
    return majeur > 10 || (majeur == 10 && build >= BUILD_MIN);
}

int ip_instance_depuis_lien(const wchar_t *lien, wchar_t *id, size_t cap)
{
    const wchar_t *debut, *fin, *p;
    size_t n, i;
    if (!id || cap == 0) return -1;
    id[0] = 0;
    if (!lien) return -1;
    debut = commence(lien, L"\\\\?\\") ? lien + 4 : lien;
    fin = debut + wcslen(debut);
    for (p = fin; p > debut; p--)                  /* dernier « #{ » : le GUID de la classe d'interface */
        if (p[-1] == L'#' && p[0] == L'{') { fin = p - 1; break; }
    n = (size_t)(fin - debut);
    if (n == 0 || n + 1 > cap) return -1;
    for (i = 0; i < n; i++) id[i] = debut[i] == L'#' ? L'\\' : majuscule(debut[i]);
    id[n] = 0;
    return 0;
}

int ip_lien_facecam(const wchar_t *lien)
{
    return lien && contient(lien, L"vid_0fd9&pid_0078");
}

/* 1 si id commence par debut suivi de « & » ou « \ » (fonction ou numero de serie). */
static int id_de(const wchar_t *id, const wchar_t *debut)
{
    const size_t n = wcslen(debut);
    return id && commence(id, debut) && (id[n] == L'&' || id[n] == L'\\');
}

int ip_id_facecam(const wchar_t *id)
{
    return id_de(id, L"USB\\VID_0FD9&PID_0078") || id_de(id, L"USB\\VID_0FD9&PID_0077");
}

int ip_id_camera(const wchar_t *id, int usb2)
{
    const wchar_t *debut = usb2 ? L"USB\\VID_0FD9&PID_0077&MI_00\\" : L"USB\\VID_0FD9&PID_0078&MI_00\\";
    return id && commence(id, debut) && id[wcslen(debut)] != 0;
}

int ip_deja_supprime(const wchar_t *nom)
{
    return nom && finit(nom, L".supprime");
}

int ip_dll_module(const wchar_t *nom)
{
    return ip_meme_chemin(nom, NOM_DLL);
}

int ip_dll_mise_de_cote(const wchar_t *nom)
{
    static const wchar_t debut[] = NOM_DLL L".", fin[] = L".supprime";
    const size_t a = sizeof debut / sizeof debut[0] - 1, b = sizeof fin / sizeof fin[0] - 1;
    if (!nom || wcslen(nom) < a + b) return 0;                 /* un point de chaque cote de « * » */
    return commence(nom, debut) && finit(nom, fin);
}

int ip_fichier_produit(const wchar_t *nom)
{
    if (!nom || ip_deja_supprime(nom)) return 0;
    return commence(nom, L"DriverFacecam") || commence(nom, L"FacecamVCam");
}

int ip_fichier_essai(const wchar_t *nom)
{
    static const wchar_t *const noms[] = {L"pixels.txt", L"lissage.txt", L"masquage-off", L"commande.txt"};
    size_t i;
    if (!nom || !nom[0] || ip_deja_supprime(nom)) return 0;
    if (commence(nom, L"FacecamVCam")) return 1;
    for (i = 0; i < sizeof noms / sizeof noms[0]; i++)
        if (ip_meme_chemin(nom, noms[i])) return 1;
    return (finit(nom, L".log") && wcslen(nom) > 4) || (finit(nom, L".bmp") && wcslen(nom) > 4);
}

int ip_relance_permise(unsigned long long maintenant_ms, unsigned long long derniere_ms)
{
    return derniere_ms == 0 || maintenant_ms < derniere_ms || maintenant_ms - derniere_ms >= IP_RELANCE_INTERVALLE_MS;
}

int ip_evenement_permis(unsigned long id)
{
    return id != IP_EV_GEL;
}

int ip_directement_sous(const wchar_t *dossier, const wchar_t *chemin)
{
    size_t n;
    if (!dossier || !chemin || !dossier[0] || !commence(chemin, dossier)) return 0;
    n = wcslen(dossier);
    if (chemin[n] != L'\\' || chemin[n + 1] == 0) return 0;
    return wcschr(chemin + n + 1, L'\\') == NULL;
}

int ip_nom_ancien(wchar_t *out, size_t cap, const wchar_t *base, int an, int mois, int jour, int heure, int minute,
                  int seconde)
{
    int n;
    if (!out || cap == 0) return -1;
    out[0] = 0;
    if (vide(base)) return -1;
    n = swprintf(out, cap, L"%ls.ancien-%04d%02d%02d-%02d%02d%02d", base, an, mois, jour, heure, minute, seconde);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = 0;
        return -1;
    }
    return 0;
}

/* --- Textes construits ----------------------------------------------------------------------------------- */

typedef struct {
    wchar_t *s;
    size_t n, cap;
    int ko;
} texte;

static void ajoute_n(texte *t, const wchar_t *s, size_t n)
{
    if (t->ko) return;
    if (t->n + n + 1 > t->cap) {
        size_t cap = t->cap ? t->cap : 256;
        wchar_t *nv;
        while (t->n + n + 1 > cap) cap *= 2;
        nv = (wchar_t *)realloc(t->s, cap * sizeof(wchar_t));
        if (!nv) { t->ko = 1; return; }
        t->s = nv;
        t->cap = cap;
    }
    memcpy(t->s + t->n, s, n * sizeof(wchar_t));
    t->n += n;
    t->s[t->n] = 0;
}

static void ajoute(texte *t, const wchar_t *s)
{
    ajoute_n(t, s, wcslen(s));
}

/* Texte XML : & < > " ' remplaces par leurs entites. */
static void ajoute_xml(texte *t, const wchar_t *s)
{
    for (; *s; s++) {
        switch (*s) {
        case L'&': ajoute(t, L"&amp;"); break;
        case L'<': ajoute(t, L"&lt;"); break;
        case L'>': ajoute(t, L"&gt;"); break;
        case L'"': ajoute(t, L"&quot;"); break;
        case L'\'': ajoute(t, L"&apos;"); break;
        default: ajoute_n(t, s, 1); break;
        }
    }
}

static wchar_t *fin_texte(texte *t)
{
    if (t->ko) {
        free(t->s);
        return NULL;
    }
    return t->s;
}

static const wchar_t XML_DEBUT[] =
    L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
    L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
    L"  <RegistrationInfo>\r\n"
    L"    <Author>DriverFacecam Custom</Author>\r\n"
    L"    <Description>";

/* Reglages communs aux deux taches ; limite : duree maximale d'une execution (PT1M...). */
static void ajoute_reglages(texte *t, const wchar_t *limite)
{
    ajoute(t,
        L"  <Settings>\r\n"
        L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
        L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
        L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
        L"    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
        L"    <Enabled>true</Enabled>\r\n"
        L"    <ExecutionTimeLimit>");
    ajoute(t, limite);
    ajoute(t, L"</ExecutionTimeLimit>\r\n  </Settings>\r\n");
}

static void ajoute_action(texte *t, const wchar_t *exe, const wchar_t *args)
{
    ajoute(t, L"  <Actions Context=\"Author\">\r\n    <Exec>\r\n      <Command>\"");
    ajoute_xml(t, exe);
    ajoute(t, L"\"</Command>\r\n      <Arguments>");
    ajoute(t, args);
    ajoute(t, L"</Arguments>\r\n    </Exec>\r\n  </Actions>\r\n</Task>\r\n");
}

wchar_t *ip_xml_reactivation(const wchar_t *exe, const wchar_t *compte)
{
    texte t = {NULL, 0, 0, 0};
    if (vide(exe) || vide(compte)) return NULL;
    ajoute(&t, XML_DEBUT);
    ajoute(&t, L"Red\u00e9clare \u00ab Facecam corrig\u00e9e \u00bb \u00e0 l'ouverture de session.</Description>\r\n"
               L"  </RegistrationInfo>\r\n"
               L"  <Triggers>\r\n"
               L"    <LogonTrigger>\r\n"
               L"      <Enabled>true</Enabled>\r\n"
               L"      <UserId>");
    ajoute_xml(&t, compte);
    ajoute(&t, L"</UserId>\r\n"
               L"    </LogonTrigger>\r\n"
               L"  </Triggers>\r\n"
               L"  <Principals>\r\n"
               L"    <Principal id=\"Author\">\r\n"
               L"      <UserId>");
    ajoute_xml(&t, compte);
    ajoute(&t, L"</UserId>\r\n"
               L"      <LogonType>InteractiveToken</LogonType>\r\n"
               L"      <RunLevel>LeastPrivilege</RunLevel>\r\n"
               L"    </Principal>\r\n"
               L"  </Principals>\r\n");
    ajoute_reglages(&t, L"PT1M");
    ajoute_action(&t, exe, L"/reactiver");
    return fin_texte(&t);
}

wchar_t *ip_xml_relance(const wchar_t *exe)
{
    texte t = {NULL, 0, 0, 0};
    if (vide(exe)) return NULL;
    ajoute(&t, XML_DEBUT);
    ajoute(&t, L"Red\u00e9marre la Facecam quand \u00ab Facecam corrig\u00e9e \u00bb signale un gel.</Description>\r\n"
               L"  </RegistrationInfo>\r\n"
               L"  <Triggers>\r\n"
               L"    <EventTrigger>\r\n"
               L"      <Enabled>true</Enabled>\r\n"
               /* requete du journal, ecrite comme texte XML (donc echappee) */
               L"      <Subscription>&lt;QueryList&gt;&lt;Query Id=\"0\" Path=\"Application\"&gt;"
               L"&lt;Select Path=\"Application\"&gt;*[System[Provider[@Name='DriverFacecam'] and EventID=1]]"
               L"&lt;/Select&gt;&lt;/Query&gt;&lt;/QueryList&gt;</Subscription>\r\n"
               L"    </EventTrigger>\r\n"
               L"  </Triggers>\r\n"
               L"  <Principals>\r\n"
               L"    <Principal id=\"Author\">\r\n"
               L"      <UserId>S-1-5-18</UserId>\r\n"
               L"      <RunLevel>HighestAvailable</RunLevel>\r\n"
               L"    </Principal>\r\n"
               L"  </Principals>\r\n");
    ajoute_reglages(&t, L"PT2M");
    ajoute_action(&t, exe, L"/relancer");
    return fin_texte(&t);
}

wchar_t *ip_commande_pnputil(const wchar_t *systeme, const wchar_t *id)
{
    texte t = {NULL, 0, 0, 0};
    if (vide(systeme) || vide(id) || wcschr(id, L'"')) return NULL;
    ajoute(&t, L"\"");
    ajoute(&t, systeme);
    ajoute(&t, L"\\pnputil.exe\" /restart-device \"");
    ajoute(&t, id);
    ajoute(&t, L"\"");
    return fin_texte(&t);
}

wchar_t *ip_ligne_exe(const wchar_t *exe, const wchar_t *args)
{
    texte t = {NULL, 0, 0, 0};
    if (vide(exe)) return NULL;
    ajoute(&t, L"\"");
    ajoute(&t, exe);
    ajoute(&t, L"\"");
    if (!vide(args)) {
        ajoute(&t, L" ");
        ajoute(&t, args);
    }
    return fin_texte(&t);
}

wchar_t *ip_desinstallation(const wchar_t *exe)
{
    return ip_ligne_exe(exe, L"/desinstaller");
}
