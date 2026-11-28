/* demarrage.h - decisions pures des demarrages de la source « Facecam corrigee » (sans Windows, testees avec
   gcc) : ecart minimal entre deux demarrages de la vraie Facecam, evenement de flux annonce a l'application,
   abonnement aux evenements d'un flux interne. */
#ifndef DFC_DEMARRAGE_H
#define DFC_DEMARRAGE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Ecart minimal entre deux Start de la source interne, ou entre un Stop et le Start suivant : la Facecam gele
   quand on la redemarre vite (conception, §3 et §5 bis). */
#define DM_ECART_MS 2000ULL

/* Attente en ms avant un Start de la source interne a maintenant_ms, le dernier Start ou Stop interne datant de
   dernier_ms (GetTickCount64 ; 0 : aucun). 0 si l'ecart est deja d'au moins DM_ECART_MS ; une date dans le
   futur donne l'ecart entier (jamais plus). */
unsigned long dm_attente(unsigned long long maintenant_ms, unsigned long long dernier_ms);

/* Annonce d'un flux a l'application (documentation de IMFMediaSource::Start et de MEUpdatedStream, exemple
   SimpleMediaSource de Microsoft) : MENewStream au premier Start ou le flux devient actif, puis MEUpdatedStream
   a chaque Start suivant, tant que le flux n'est pas deselectionne. L'evenement de la source interne n'est pas
   repris : celle de Windows envoie MENewStream meme quand elle est redemarree pendant le flux (journal du PC). */
typedef struct {
    int annonce;            /* flux deja annonce a l'application depuis qu'il est choisi */
} dm_flux;
#define DM_FLUX_INIT { 0 }

/* Start reussi : flux choisi ou non. Un flux non choisi sera de nouveau annonce par MENewStream. */
void dm_choix(dm_flux *f, int choisi);
/* La source interne signale le demarrage du flux : 1 pour MEUpdatedStream, 0 pour MENewStream. Le flux est
   ensuite note annonce. */
int dm_mise_a_jour(dm_flux *f);

/* 1 s'il faut appeler BeginGetEvent sur le flux interne annonce par la source interne. meme_flux : c'est
   l'objet deja suivi ; abonne : une demande d'evenement est en attente sur lui. Un second BeginGetEvent avant
   EndGetEvent echoue (MF_E_MULTIPLE_SUBSCRIBERS) et la demande en attente continue de servir. */
int dm_abonner(int meme_flux, int abonne);

#ifdef __cplusplus
}
#endif

#endif
