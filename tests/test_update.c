/* Tests du module de mise a jour (update.h) : versions, reponse GitHub, empreinte. */
#include <stdio.h>
#include <stdlib.h>
#include "check.h"
#include "update.h"
#include "sha256.h"

#define URL "https://github.com/Ninjathune-Human/DriverFacecam-Custom/releases/download/v1.0.23/"
#define HEX "f64e647a662209b1d1c7071f3a10b7776897f4ce78d803a1fc5bef4a92a31af9"

static int parse(const char *s, upd_info *i) { return upd_parse_release(s, strlen(s), i); }

static void test_versions(void)
{
    int v[3];
    CHECK(ver_parse("v1.0.22", v) == 0 && v[0] == 1 && v[1] == 0 && v[2] == 22);
    CHECK(ver_parse("1.0.22", v) == 0 && v[2] == 22);
    CHECK(ver_parse("1.0", v) == -1 && ver_parse("1.0.x", v) == -1 && ver_parse("", v) == -1 && ver_parse(NULL, v) == -1);
    CHECK(ver_parse("1.0.22.4", v) == -1 && ver_parse("-1.0.2", v) == -1);
    CHECK(ver_cmp("v1.0.22", "1.0.23") == -1);
    CHECK(ver_cmp("1.0.10", "1.0.9") == 1);
    CHECK(ver_cmp("1.0.22", "v1.0.22") == 0);
    CHECK(ver_cmp("abc", "0.0.1") == -1);
    CHECK(ver_cmp("0.0.0", "1.0.1") == -1 && ver_cmp("2.0.0", "1.9.99") == 1);
}

static void test_release(void)
{
    upd_info i;
    char buf[4096];
    const char *zip = "{\"name\":\"Dictee-Claude.zip\",\"size\":8456,\"digest\":\"sha256:" HEX "\","
                      "\"browser_download_url\":\"" URL "Dictee-Claude.zip\"}";
    snprintf(buf, sizeof buf, "{\"tag_name\":\"v1.0.23\",\"assets\":[%s,{\"name\":\"DriverFacecam.exe\","
             "\"size\":427520,\"digest\":\"sha256:" HEX "\",\"browser_download_url\":\"" URL "DriverFacecam.exe\"}]}", zip);
    CHECK(parse(buf, &i) == 0);
    CHECK_STR(i.version, "1.0.23");
    CHECK_STR(i.url, URL "DriverFacecam.exe");
    CHECK(i.size == 427520 && i.sha[0] == 0xf6 && i.sha[1] == 0x4e && i.sha[31] == 0xf9);
    /* refus */
    snprintf(buf, sizeof buf, "{\"tag_name\":\"v1.0.23\",\"assets\":[%s]}", zip);
    CHECK(parse(buf, &i) == -1);
    CHECK(parse("{\"tag_name\":\"v1.0.23\",\"assets\":[{\"name\":\"DriverFacecam.exe\",\"size\":10,"
                "\"browser_download_url\":\"" URL "DriverFacecam.exe\"}]}", &i) == -1);
    CHECK(parse("{\"tag_name\":\"v1.0.23\",\"assets\":[{\"name\":\"DriverFacecam.exe\",\"size\":10,\"digest\":\"sha512:" HEX "\","
                "\"browser_download_url\":\"" URL "DriverFacecam.exe\"}]}", &i) == -1);
    CHECK(parse("{\"tag_name\":\"v1.0.23\",\"assets\":[{\"name\":\"DriverFacecam.exe\",\"size\":10,"
                "\"digest\":\"sha256:f64e647a662209b1d1c7071f3a10b7776897f4ce78d803a1fc5bef4a92a31af\","
                "\"browser_download_url\":\"" URL "DriverFacecam.exe\"}]}", &i) == -1);
    CHECK(parse("{\"tag_name\":\"v1.0.23\",\"assets\":[{\"name\":\"DriverFacecam.exe\",\"size\":10,"
                "\"digest\":\"sha256:" HEX "\",\"browser_download_url\":\"https://evil.example/DriverFacecam.exe\"}]}", &i) == -1);
    CHECK(parse("{\"tag_name\":\"pas-une-version\",\"assets\":[{\"name\":\"DriverFacecam.exe\",\"size\":10,"
                "\"digest\":\"sha256:" HEX "\",\"browser_download_url\":\"" URL "DriverFacecam.exe\"}]}", &i) == -1);
    CHECK(parse("{\"tag_name\":\"v1.0.23\",\"assets\":[{\"name\":\"DriverFacecam.exe\",\"size\":0,"
                "\"digest\":\"sha256:" HEX "\",\"browser_download_url\":\"" URL "DriverFacecam.exe\"}]}", &i) == -1);
    /* actif d'un autre depot du meme compte : refuse */
    CHECK(parse("{\"tag_name\":\"v1.0.23\",\"assets\":[{\"name\":\"DriverFacecam.exe\",\"size\":10,"
                "\"digest\":\"sha256:" HEX "\",\"browser_download_url\":\"https://github.com/Ninjathune-Human/"
                "DriverSD-Neo-Custom/releases/download/v1.0.23/DriverFacecam.exe\"}]}", &i) == -1);
    CHECK(i.url[0] == 0 && i.size == 0);
    CHECK(parse("{pas du json", &i) == -1);
    CHECK(parse("{\"message\":\"API rate limit exceeded\"}", &i) == -1);
}

static void test_verify(void)
{
    upd_info i;
    unsigned char d[3] = { 'a', 'b', 'c' };
    memset(&i, 0, sizeof i);
    sha256(d, 3, i.sha);
    i.size = 3;
    CHECK(upd_verify(d, 3, &i) == 0);
    d[1] = 'x';
    CHECK(upd_verify(d, 3, &i) == -1);
    d[1] = 'b';
    CHECK(upd_verify(d, 2, &i) == -1);
    CHECK(upd_verify(NULL, 0, &i) == -1);
    i.sha[31] ^= 1;                                   /* empreinte fausse : refusee */
    CHECK(upd_verify(d, 3, &i) == -1);
}

int main(void)
{
    test_versions();
    test_release();
    test_verify();
    FIN("test_update");
}
