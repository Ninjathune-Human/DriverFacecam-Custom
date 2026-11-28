/* json.c - lecteur (descente recursive) et ecrivain JSON minimal. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "json.h"

#define JSON_MAX_DEPTH 64

struct jval {
    jtype t;
    int b;
    double num;
    char *str;
    size_t n, cap;
    jval **items;
    char **keys;
};

typedef struct {
    const char *p, *end;
    int depth;
} jparser;

static void ws(jparser *ps)
{
    while (ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r'))
        ps->p++;
}

static jval *jnew(jtype t)
{
    jval *v = (jval *)calloc(1, sizeof *v);
    if (v) v->t = t;
    return v;
}

static int jpush(jval *c, jval *item, char *key)
{
    if (c->n == c->cap) {
        size_t nc = c->cap ? c->cap * 2 : 4;
        jval **ni = (jval **)realloc(c->items, nc * sizeof *ni);
        if (!ni) return -1;
        c->items = ni;
        if (c->t == J_OBJ) {
            char **nk = (char **)realloc(c->keys, nc * sizeof *nk);
            if (!nk) return -1;
            c->keys = nk;
        }
        c->cap = nc;
    }
    c->items[c->n] = item;
    if (c->t == J_OBJ) c->keys[c->n] = key;
    c->n++;
    return 0;
}

static int hex4(const char *p, unsigned *out)
{
    unsigned v = 0;
    int i;
    for (i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return -1;
    }
    *out = v;
    return 0;
}

static size_t utf8_put(char *o, unsigned cp)
{
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) {
        o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        o[2] = (char)(0x80 | (cp & 0x3F)); return 3;
    }
    o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    o[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* Lit une chaine ; ps->p pointe sur le guillemet ouvrant. */
static char *parse_string(jparser *ps)
{
    const char *s = ps->p + 1;
    size_t cap = 16, n = 0;
    char *o = (char *)malloc(cap);
    if (!o) return NULL;
    while (s < ps->end && *s != '"') {
        unsigned char c = (unsigned char)*s;
        if (n + 8 > cap) {
            char *no = (char *)realloc(o, cap *= 2);
            if (!no) goto fail;
            o = no;
        }
        if (c < 0x20) goto fail;
        if (c != '\\') { o[n++] = (char)c; s++; continue; }
        if (++s >= ps->end) goto fail;
        switch (*s) {
        case '"': o[n++] = '"'; break;
        case '\\': o[n++] = '\\'; break;
        case '/': o[n++] = '/'; break;
        case 'b': o[n++] = '\b'; break;
        case 'f': o[n++] = '\f'; break;
        case 'n': o[n++] = '\n'; break;
        case 'r': o[n++] = '\r'; break;
        case 't': o[n++] = '\t'; break;
        case 'u': {
            unsigned cp, lo;
            if (ps->end - s < 5 || hex4(s + 1, &cp)) goto fail;
            s += 4;
            if (cp >= 0xDC00 && cp <= 0xDFFF) goto fail;
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                if (ps->end - s < 7 || s[1] != '\\' || s[2] != 'u' || hex4(s + 3, &lo)) goto fail;
                if (lo < 0xDC00 || lo > 0xDFFF) goto fail;
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                s += 6;
            }
            n += utf8_put(o + n, cp);
            break;
        }
        default: goto fail;
        }
        s++;
    }
    if (s >= ps->end) goto fail;
    o[n] = 0;
    ps->p = s + 1;
    return o;
fail:
    free(o);
    return NULL;
}

static int parse_number(jparser *ps, double *out)
{
    const char *s = ps->p, *start = s;
    char tmp[64];
    size_t n;
    if (s < ps->end && *s == '-') s++;
    if (s >= ps->end) return -1;
    if (*s == '0') s++;
    else if (*s >= '1' && *s <= '9') { while (s < ps->end && *s >= '0' && *s <= '9') s++; }
    else return -1;
    if (s < ps->end && *s == '.') {
        s++;
        if (s >= ps->end || *s < '0' || *s > '9') return -1;
        while (s < ps->end && *s >= '0' && *s <= '9') s++;
    }
    if (s < ps->end && (*s == 'e' || *s == 'E')) {
        s++;
        if (s < ps->end && (*s == '+' || *s == '-')) s++;
        if (s >= ps->end || *s < '0' || *s > '9') return -1;
        while (s < ps->end && *s >= '0' && *s <= '9') s++;
    }
    n = (size_t)(s - start);
    if (n >= sizeof tmp) return -1;
    memcpy(tmp, start, n);
    tmp[n] = 0;
    *out = strtod(tmp, NULL);
    ps->p = s;
    return 0;
}

static int lit(jparser *ps, const char *word)
{
    size_t n = strlen(word);
    if ((size_t)(ps->end - ps->p) < n || memcmp(ps->p, word, n) != 0) return -1;
    ps->p += n;
    return 0;
}

static jval *parse_value(jparser *ps)
{
    jval *v = NULL;
    ws(ps);
    if (ps->p >= ps->end) return NULL;
    switch (*ps->p) {
    case '{':
    case '[': {
        char close = *ps->p == '{' ? '}' : ']';
        if (++ps->depth > JSON_MAX_DEPTH) return NULL;
        v = jnew(close == '}' ? J_OBJ : J_ARR);
        if (!v) return NULL;
        ps->p++;
        ws(ps);
        if (ps->p < ps->end && *ps->p == close) { ps->p++; ps->depth--; return v; }
        for (;;) {
            char *key = NULL;
            jval *item;
            ws(ps);
            if (v->t == J_OBJ) {
                if (ps->p >= ps->end || *ps->p != '"' || !(key = parse_string(ps))) goto fail;
                ws(ps);
                if (ps->p >= ps->end || *ps->p != ':') { free(key); goto fail; }
                ps->p++;
            }
            item = parse_value(ps);
            if (!item || jpush(v, item, key)) { free(key); json_free(item); goto fail; }
            ws(ps);
            if (ps->p < ps->end && *ps->p == ',') { ps->p++; continue; }
            if (ps->p < ps->end && *ps->p == close) { ps->p++; break; }
            goto fail;
        }
        ps->depth--;
        return v;
    }
    case '"':
        v = jnew(J_STR);
        if (!v || !(v->str = parse_string(ps))) goto fail;
        return v;
    case 't':
        if (lit(ps, "true")) return NULL;
        v = jnew(J_BOOL);
        if (v) v->b = 1;
        return v;
    case 'f':
        if (lit(ps, "false")) return NULL;
        return jnew(J_BOOL);
    case 'n':
        if (lit(ps, "null")) return NULL;
        return jnew(J_NULL);
    default:
        v = jnew(J_NUM);
        if (!v || parse_number(ps, &v->num)) goto fail;
        return v;
    }
fail:
    json_free(v);
    return NULL;
}

jval *json_parse(const char *text, size_t len)
{
    jparser ps;
    jval *v;
    if (!text) return NULL;
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB
        && (unsigned char)text[2] == 0xBF) { text += 3; len -= 3; }
    ps.p = text;
    ps.end = text + len;
    ps.depth = 0;
    v = parse_value(&ps);
    if (!v) return NULL;
    ws(&ps);
    if (ps.p != ps.end) { json_free(v); return NULL; }
    return v;
}

void json_free(jval *v)
{
    size_t i;
    if (!v) return;
    for (i = 0; i < v->n; i++) {
        json_free(v->items[i]);
        if (v->keys) free(v->keys[i]);
    }
    free(v->items);
    free(v->keys);
    free(v->str);
    free(v);
}

jtype json_type(const jval *v) { return v ? v->t : J_NULL; }

const jval *json_get(const jval *obj, const char *key)
{
    size_t i;
    if (!obj || obj->t != J_OBJ || !key) return NULL;
    for (i = 0; i < obj->n; i++)
        if (strcmp(obj->keys[i], key) == 0) return obj->items[i];
    return NULL;
}

size_t json_len(const jval *v) { return v && (v->t == J_ARR || v->t == J_OBJ) ? v->n : 0; }

const jval *json_at(const jval *v, size_t i)
{
    return v && (v->t == J_ARR || v->t == J_OBJ) && i < v->n ? v->items[i] : NULL;
}

const char *json_key_at(const jval *obj, size_t i)
{
    return obj && obj->t == J_OBJ && i < obj->n ? obj->keys[i] : NULL;
}

const char *json_str(const jval *v, const char *def) { return v && v->t == J_STR ? v->str : def; }
double json_num(const jval *v, double def) { return v && v->t == J_NUM ? v->num : def; }
int json_bool(const jval *v, int def) { return v && v->t == J_BOOL ? v->b : def; }

/* ---------- ecriture ---------- */

void jb_init(jbuf *b) { memset(b, 0, sizeof *b); }

void jb_free(jbuf *b)
{
    free(b->buf);
    b->buf = NULL;
    b->len = b->cap = 0;
}

static void put(jbuf *b, const char *s, size_t n)
{
    if (b->err) return;
    if (b->len + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 256;
        char *nb;
        while (b->len + n + 1 > nc) nc *= 2;
        nb = (char *)realloc(b->buf, nc);
        if (!nb) { b->err = 1; return; }
        b->buf = nb;
        b->cap = nc;
    }
    memcpy(b->buf + b->len, s, n);
    b->len += n;
    b->buf[b->len] = 0;
}

static void puts_(jbuf *b, const char *s) { put(b, s, strlen(s)); }

/* first[d] : 1 conteneur vide, 0 deja un element, 2 cle ecrite en attente de valeur. */
static void before_value(jbuf *b)
{
    if (b->depth == 0) return;
    if (b->first[b->depth] == 0) puts_(b, ",");
    b->first[b->depth] = 0;
}

static void open_(jbuf *b, const char *c)
{
    before_value(b);
    puts_(b, c);
    if (b->depth + 1 >= (int)sizeof b->first) { b->err = 1; return; }
    b->first[++b->depth] = 1;
}

static void close_(jbuf *b, const char *c)
{
    puts_(b, c);
    if (b->depth > 0) b->depth--;
}

void jb_obj_begin(jbuf *b) { open_(b, "{"); }
void jb_obj_end(jbuf *b) { close_(b, "}"); }
void jb_arr_begin(jbuf *b) { open_(b, "["); }
void jb_arr_end(jbuf *b) { close_(b, "]"); }

static void raw_string(jbuf *b, const char *s)
{
    char esc[8];
    put(b, "\"", 1);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        switch (c) {
        case '"': puts_(b, "\\\""); break;
        case '\\': puts_(b, "\\\\"); break;
        case '\n': puts_(b, "\\n"); break;
        case '\r': puts_(b, "\\r"); break;
        case '\t': puts_(b, "\\t"); break;
        default:
            if (c < 0x20) {
                snprintf(esc, sizeof esc, "\\u%04x", c);
                puts_(b, esc);
            } else {
                put(b, s, 1);
            }
        }
    }
    put(b, "\"", 1);
}

void jb_key(jbuf *b, const char *k)
{
    if (b->depth > 0 && b->first[b->depth] == 0) puts_(b, ",");
    raw_string(b, k ? k : "");
    puts_(b, ":");
    if (b->depth > 0) b->first[b->depth] = 2;
}

void jb_str(jbuf *b, const char *utf8)
{
    if (!utf8) { jb_null(b); return; }
    before_value(b);
    raw_string(b, utf8);
}

void jb_int(jbuf *b, long long v)
{
    char t[32];
    before_value(b);
    snprintf(t, sizeof t, "%lld", v);
    puts_(b, t);
}

void jb_num(jbuf *b, double v)
{
    char t[40];
    before_value(b);
    snprintf(t, sizeof t, "%.17g", v);
    puts_(b, t);
}

void jb_bool(jbuf *b, int v) { before_value(b); puts_(b, v ? "true" : "false"); }
void jb_null(jbuf *b) { before_value(b); puts_(b, "null"); }
void jb_raw(jbuf *b, const char *json) { before_value(b); puts_(b, json ? json : "null"); }

char *jb_take(jbuf *b)
{
    char *s;
    if (b->err) return NULL;
    if (!b->buf) put(b, "", 0);
    if (b->err) return NULL;
    s = b->buf;
    b->buf = NULL;
    b->len = b->cap = 0;
    return s;
}
