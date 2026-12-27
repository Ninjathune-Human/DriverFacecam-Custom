/* update.c - voir update.h. */
#include <stdlib.h>
#include <string.h>
#include "update.h"
#include "json.h"
#include "sha256.h"

int ver_parse(const char *s, int v[3])
{
    int i;
    if (!s) return -1;
    if (*s == 'v') s++;
    for (i = 0; i < 3; i++) {
        long n = 0;
        int digits = 0;
        while (*s >= '0' && *s <= '9' && digits < 9) { n = n * 10 + (*s - '0'); s++; digits++; }
        if (!digits) return -1;
        v[i] = (int)n;
        if (i < 2 && *s++ != '.') return -1;
    }
    return *s ? -1 : 0;
}

int ver_cmp(const char *a, const char *b)
{
    int va[3] = { 0, 0, 0 }, vb[3] = { 0, 0, 0 }, i;
    if (ver_parse(a, va) != 0) memset(va, 0, sizeof va);
    if (ver_parse(b, vb) != 0) memset(vb, 0, sizeof vb);
    for (i = 0; i < 3; i++)
        if (va[i] != vb[i]) return va[i] < vb[i] ? -1 : 1;
    return 0;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int upd_parse_release(const char *json, size_t len, upd_info *out)
{
    jval *root = json_parse(json, len);
    const jval *assets = json_get(root, "assets");
    const char *tag = json_str(json_get(root, "tag_name"), "");
    int v[3], rc = -1;
    size_t i;
    memset(out, 0, sizeof *out);
    if (root && ver_parse(tag, v) == 0 && strlen(tag) < sizeof out->version + 1) {
        for (i = 0; i < json_len(assets); i++) {
            const jval *a = json_at(assets, i);
            const char *url = json_str(json_get(a, "browser_download_url"), "");
            const char *dg = json_str(json_get(a, "digest"), "");
            double size = json_num(json_get(a, "size"), 0);
            int k, ok = 1;
            if (strcmp(json_str(json_get(a, "name"), ""), UPD_ASSET) != 0) continue;
            if (strncmp(url, UPD_PREFIX, strlen(UPD_PREFIX)) != 0 || strlen(url) >= sizeof out->url) break;
            if (size < 1 || size > 16.0 * 1024 * 1024 || strncmp(dg, "sha256:", 7) != 0 || strlen(dg) != 7 + 64) break;
            for (k = 0; k < 32 && ok; k++) {
                int hi = hexval(dg[7 + 2 * k]), lo = hexval(dg[8 + 2 * k]);
                if (hi < 0 || lo < 0) ok = 0;
                else out->sha[k] = (unsigned char)(hi * 16 + lo);
            }
            if (!ok) break;
            strcpy(out->version, tag[0] == 'v' ? tag + 1 : tag);
            strcpy(out->url, url);
            out->size = (size_t)size;
            rc = 0;
            break;
        }
    }
    json_free(root);
    if (rc) memset(out, 0, sizeof *out);
    return rc;
}

int upd_verify(const unsigned char *data, size_t len, const upd_info *info)
{
    unsigned char h[32];
    if (!data || len != info->size) return -1;
    sha256(data, len, h);
    return memcmp(h, info->sha, 32) == 0 ? 0 : -1;
}
