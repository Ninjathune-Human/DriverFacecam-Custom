/* check.h - mini outillage de tests, sans dependance. */
#ifndef DFC_CHECK_H
#define DFC_CHECK_H

#include <stdio.h>
#include <string.h>

static int echecs = 0;

#define CHECK(cond) do { if (!(cond)) { \
    printf("ECHEC %s:%d : %s\n", __FILE__, __LINE__, #cond); echecs++; } } while (0)

#define CHECK_STR(a, b) do { const char *ca_ = (a), *cb_ = (b); \
    if (!ca_ || !cb_ || strcmp(ca_, cb_) != 0) { \
        printf("ECHEC %s:%d : %s == %s (\"%s\" / \"%s\")\n", __FILE__, __LINE__, #a, #b, \
               ca_ ? ca_ : "(null)", cb_ ? cb_ : "(null)"); echecs++; } } while (0)

#define FIN(nom) do { printf("%s : %s\n", nom, echecs ? "ECHEC" : "OK"); \
    return echecs ? 1 : 0; } while (0)

#endif
