/* json.h - lecteur et ecrivain JSON minimal, sans dependance. Chaines en UTF-8. */
#ifndef DFC_JSON_H
#define DFC_JSON_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } jtype;
typedef struct jval jval;

/* Analyse un texte JSON complet. NULL en cas d'erreur. Profondeur max 64. */
jval *json_parse(const char *text, size_t len);
void json_free(jval *v);

jtype json_type(const jval *v);
const jval *json_get(const jval *obj, const char *key);
size_t json_len(const jval *v);
const jval *json_at(const jval *v, size_t i);
const char *json_key_at(const jval *obj, size_t i);
const char *json_str(const jval *v, const char *def);
double json_num(const jval *v, double def);
int json_bool(const jval *v, int def);

/* Ecriture : virgules gerees automatiquement. */
typedef struct {
    char *buf;
    size_t len, cap;
    int err;
    int depth;
    unsigned char first[64];
} jbuf;

void jb_init(jbuf *b);
void jb_free(jbuf *b);
char *jb_take(jbuf *b);
void jb_obj_begin(jbuf *b);
void jb_obj_end(jbuf *b);
void jb_arr_begin(jbuf *b);
void jb_arr_end(jbuf *b);
void jb_key(jbuf *b, const char *k);
void jb_str(jbuf *b, const char *utf8);
void jb_int(jbuf *b, long long v);
void jb_num(jbuf *b, double v);
void jb_bool(jbuf *b, int v);
void jb_null(jbuf *b);
void jb_raw(jbuf *b, const char *json);

#ifdef __cplusplus
}
#endif

#endif
