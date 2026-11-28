/* demarrage.c - decisions pures des demarrages de la source (voir demarrage.h). */
#include "demarrage.h"

unsigned long dm_attente(unsigned long long maintenant_ms, unsigned long long dernier_ms)
{
    unsigned long long ecart;
    if (dernier_ms == 0) return 0;
    if (maintenant_ms < dernier_ms) return (unsigned long)DM_ECART_MS;
    ecart = maintenant_ms - dernier_ms;
    return ecart >= DM_ECART_MS ? 0 : (unsigned long)(DM_ECART_MS - ecart);
}

void dm_choix(dm_flux *f, int choisi)
{
    if (f && !choisi) f->annonce = 0;
}

int dm_mise_a_jour(dm_flux *f)
{
    int maj;
    if (!f) return 0;
    maj = f->annonce != 0;
    f->annonce = 1;
    return maj;
}

int dm_abonner(int meme_flux, int abonne)
{
    return !(meme_flux && abonne);
}
