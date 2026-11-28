/* test_demarrage.c - decisions des demarrages de la source : ecart minimal entre deux Start ou un Stop et le
   Start suivant de la vraie Facecam, evenement de flux annonce a l'application, abonnement au flux interne. */
#include "check.h"
#include "demarrage.h"

static void ecart(void)
{
    const unsigned long long t = 5000000ULL;     /* GetTickCount64 quelconque */
    CHECK(DM_ECART_MS == 2000ULL);
    CHECK(dm_attente(t, 0) == 0);                /* aucun Start ni Stop interne avant */
    CHECK(dm_attente(t, t) == 2000);             /* a l'instant : l'ecart entier */
    CHECK(dm_attente(t + 1, t) == 1999);
    CHECK(dm_attente(t + 1135, t) == 865);       /* PC : 1080p30 puis 1080p60 1,1 s plus tard, sans Stop */
    CHECK(dm_attente(t + 1999, t) == 1);
    CHECK(dm_attente(t + 2000, t) == 0);
    CHECK(dm_attente(t + 600000, t) == 0);
    CHECK(dm_attente(t, t + 5) == 2000);         /* date dans le futur : l'ecart entier, jamais plus */
    CHECK(dm_attente(1, 0xFFFFFFFFFFFFFFFFULL) == 2000);
}

static void annonce(void)
{
    dm_flux f = DM_FLUX_INIT;

    /* premier Start : MENewStream, puis MEUpdatedStream a chaque Start suivant (redemarrage pendant le flux,
       ou Start apres un Stop), quel que soit l'evenement de la source interne */
    dm_choix(&f, 1);
    CHECK(dm_mise_a_jour(&f) == 0);
    dm_choix(&f, 1);
    CHECK(dm_mise_a_jour(&f) == 1);              /* redemarrage pendant le flux (30 puis 60 i/s) */
    dm_choix(&f, 1);
    CHECK(dm_mise_a_jour(&f) == 1);              /* Start apres un Stop : le flux reste choisi */

    /* deselectionne : de nouveau MENewStream quand il est choisi */
    dm_choix(&f, 0);
    dm_choix(&f, 1);
    CHECK(dm_mise_a_jour(&f) == 0);
    CHECK(dm_mise_a_jour(&f) == 1);

    /* Start sans evenement de flux (echec) : le flux n'a jamais ete annonce, le suivant est MENewStream */
    dm_flux g = DM_FLUX_INIT;
    dm_choix(&g, 1);
    dm_choix(&g, 1);
    CHECK(dm_mise_a_jour(&g) == 0);

    /* NULL accepte */
    dm_choix(NULL, 1);
    CHECK(dm_mise_a_jour(NULL) == 0);
}

static void abonnement(void)
{
    /* meme flux interne, demande d'evenement en attente : pas de second BeginGetEvent (MF_E_MULTIPLE_SUBSCRIBERS) */
    CHECK(dm_abonner(1, 1) == 0);
    CHECK(dm_abonner(1, 0) == 1);                /* boucle d'evenements arretee (erreur) : abonnement repris */
    CHECK(dm_abonner(0, 1) == 1);                /* nouveau flux interne : abonnement */
    CHECK(dm_abonner(0, 0) == 1);
}

int main(void)
{
    ecart();
    annonce();
    abonnement();
    FIN("test_demarrage");
}
