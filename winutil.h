/* winutil.h - conversions UTF-8 / UTF-16 et lecture / ecriture de fichiers entiers (copie de DriverSD-Neo). */
#ifndef DFC_WINUTIL_H
#define DFC_WINUTIL_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdlib.h>

/* Chaine allouee, NULL si s vaut NULL. */
static inline wchar_t *u8_to_w(const char *s)
{
    int n;
    wchar_t *w;
    if (!s) return NULL;
    n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    w = (wchar_t *)malloc((size_t)n * sizeof *w);
    if (w) MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

static inline char *w_to_u8(const wchar_t *w)
{
    int n;
    char *s;
    if (!w) return NULL;
    n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return NULL;
    s = (char *)malloc((size_t)n);
    if (s) WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}

/* Contenu alloue et termine par NUL, ou NULL. */
static inline char *file_read(const wchar_t *path, size_t *len)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER size;
    char *buf = NULL;
    DWORD got = 0;
    if (h == INVALID_HANDLE_VALUE) return NULL;
    if (GetFileSizeEx(h, &size) && size.QuadPart < 64 * 1024 * 1024) {
        buf = (char *)malloc((size_t)size.QuadPart + 1);
        if (buf && ReadFile(h, buf, (DWORD)size.QuadPart, &got, NULL) && got == (DWORD)size.QuadPart) {
            buf[got] = 0;
            if (len) *len = got;
        } else {
            free(buf);
            buf = NULL;
        }
    }
    CloseHandle(h);
    return buf;
}

static inline int file_write(const wchar_t *path, const void *data, size_t len)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD done = 0;
    BOOL ok;
    if (h == INVALID_HANDLE_VALUE) return -1;
    ok = WriteFile(h, data, (DWORD)len, &done, NULL) && done == (DWORD)len && FlushFileBuffers(h);
    CloseHandle(h);
    return ok ? 0 : -1;
}

#endif
