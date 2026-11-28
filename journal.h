/* journal.h - journal texte du module et de l'application : journal.log du dossier de donnees (Windows). */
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

/* Ajoute une ligne horodatee « 2026-11-28 14:03:12.345 module [1234] texte » (UTF-8) a journal.log : ouverture
   en ajout, partage lecture et ecriture, fermeture. Si la ligne ferait depasser 1 Mo, journal.log devient
   d'abord journal.log.old (remplace). origine : "module" ou "appli". Echec silencieux, GetLastError conserve. */
void jr_ecrire(const char *origine, const char *fmt, ...) JR_FORMAT;

#ifdef __cplusplus
}
#endif

#endif
