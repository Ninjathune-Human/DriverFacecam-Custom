/* journal.h - journal texte (Windows) : journal.log du dossier du module (module et processus eleves), ou
   journal-fenetre.log du dossier des reglages (fenetre et processus non eleves), selon la cible du processus. */
#ifndef DFC_JOURNAL_H
#define DFC_JOURNAL_H

#ifdef __cplusplus
extern "C" {
#endif

#define JR_MAX_OCTETS 1048576L          /* journal.log reste sous 1 Mo ; au-dela il devient journal.log.old */

#if defined(__GNUC__)
#define JR_FORMAT __attribute__((format(gnu_printf, 2, 3)))
#else
#define JR_FORMAT
#endif

typedef enum {
    JR_MODULE,      /* journal.log du dossier du module, qu'un utilisateur ne peut pas modifier (par defaut) */
    JR_FENETRE,     /* journal-fenetre.log du dossier des reglages : processus non eleve */
    JR_AUCUN        /* rien n'est ecrit (relance SYSTEM : journal Application) */
} jr_cible;

/* Cible du journal pour tout le processus. Un processus privilegie n'ecrit jamais dans le dossier des reglages,
   modifiable par les utilisateurs. */
void jr_choisir(jr_cible cible);

/* Ajoute une ligne horodatee « 2026-11-28 14:03:12.345 module [1234] texte » (UTF-8) a journal.log : ouverture
   en ajout, partage lecture et ecriture, fermeture. Si la ligne ferait depasser 1 Mo, le journal devient
   d'abord journal.log.old (ou journal-fenetre.log.old), remplace, dans le meme dossier. origine : "module" ou "appli". Echec silencieux, GetLastError conserve. */
void jr_ecrire(const char *origine, const char *fmt, ...) JR_FORMAT;

#ifdef __cplusplus
}
#endif

#endif
