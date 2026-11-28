/* Tests du lecteur et de l'ecrivain JSON (json.h). */
#include <stdlib.h>
#include "check.h"
#include "json.h"

static jval *P(const char *s) { return json_parse(s, strlen(s)); }

static void test_parse_values(void)
{
    jval *v = P("{\"a\":[1,-1.5e3,true,null,\"\\u00e9\\n\\\"\"],\"b\":{}}");
    const jval *a;
    CHECK(v != NULL);
    CHECK(json_type(json_get(v, "b")) == J_OBJ);
    a = json_get(v, "a");
    CHECK(json_type(a) == J_ARR && json_len(a) == 5);
    CHECK(json_num(json_at(a, 0), 0) == 1.0);
    CHECK(json_num(json_at(a, 1), 0) == -1500.0);
    CHECK(json_bool(json_at(a, 2), 0) == 1);
    CHECK(json_type(json_at(a, 3)) == J_NULL);
    CHECK_STR(json_str(json_at(a, 4), ""), "\xC3\xA9\n\"");
    CHECK(json_at(a, 5) == NULL);
    CHECK_STR(json_str(json_get(v, "zz"), "def"), "def");
    CHECK(json_num(json_get(v, "b"), 7) == 7);
    CHECK(json_len(v) == 2);
    CHECK_STR(json_key_at(v, 1), "b");
    json_free(v);
}

static void test_parse_unicode(void)
{
    jval *e = P("\"\\ud83c\\udfae\"");
    CHECK_STR(json_str(e, ""), "\xF0\x9F\x8E\xAE");
    json_free(e);
    e = P("\"\xC3\x89lite\"");                       /* UTF-8 brut conserve */
    CHECK_STR(json_str(e, ""), "\xC3\x89lite");
    json_free(e);
    CHECK(P("\"\\ud83c\"") == NULL);                  /* surrogate seule */
    CHECK(P("\"\\u00\"") == NULL);
}

static void test_parse_errors(void)
{
    char deep[200];
    int i;
    CHECK(P("[1,]") == NULL);
    CHECK(P("\"abc") == NULL);
    CHECK(P("{\"a\":1,}") == NULL);
    CHECK(P("{\"a\" 1}") == NULL);
    CHECK(P("[1] x") == NULL);
    CHECK(P("") == NULL);
    CHECK(P("tru") == NULL);
    CHECK(P("\"a\x01\"") == NULL);                   /* caractere de controle brut */
    for (i = 0; i < 65; i++) deep[i] = '[';
    for (i = 0; i < 65; i++) deep[65 + i] = ']';
    deep[130] = 0;
    CHECK(P(deep) == NULL);
    for (i = 0; i < 64; i++) deep[64 + i] = ']';        /* 64 niveaux : accepte */
    deep[128] = 0;
    {
        jval *ok = P(deep);
        CHECK(ok != NULL);
        json_free(ok);
    }
    {
        jval *b = json_parse("\xEF\xBB\xBF{}", 5);
        CHECK(b != NULL && json_type(b) == J_OBJ);
        json_free(b);
    }
    CHECK(json_type(NULL) == J_NULL);
}

static void test_write(void)
{
    jbuf b;
    char *s;
    jb_init(&b);
    jb_obj_begin(&b);
    jb_key(&b, "t"); jb_str(&b, "\xC3\xA9\"\x01");
    jb_key(&b, "n"); jb_arr_begin(&b); jb_int(&b, 1); jb_int(&b, 2); jb_arr_end(&b);
    jb_key(&b, "x"); jb_null(&b);
    jb_key(&b, "y"); jb_bool(&b, 1);
    jb_key(&b, "z"); jb_num(&b, 0.5);
    jb_key(&b, "r"); jb_raw(&b, "{\"k\":[]}");
    jb_key(&b, "s"); jb_str(&b, NULL);
    jb_obj_end(&b);
    s = jb_take(&b);
    CHECK_STR(s, "{\"t\":\"\xC3\xA9\\\"\\u0001\",\"n\":[1,2],\"x\":null,\"y\":true,\"z\":0.5,\"r\":{\"k\":[]},\"s\":null}");
    {
        jval *back = json_parse(s, strlen(s));
        CHECK(back != NULL && json_num(json_get(back, "z"), 0) == 0.5);
        CHECK_STR(json_str(json_get(back, "t"), ""), "\xC3\xA9\"\x01");
        json_free(back);
    }
    free(s);
    jb_free(&b);
}

int main(void)
{
    test_parse_values();
    test_parse_unicode();
    test_parse_errors();
    test_write();
    FIN("test_json");
}
