#pragma once
#include <windows.h>
#include <cstdarg>
#include <cstdio>

// Journal texte dans C:\ProgramData\FacecamVCam\<nom>.log (+ OutputDebugString).
inline void LogTo(const wchar_t* file, const wchar_t* fmt, va_list ap) {
    wchar_t msg[1024];
    _vsnwprintf(msg, 1023, fmt, ap);
    msg[1023] = 0;
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t line[1200];
    _snwprintf(line, 1199, L"%02d:%02d:%02d.%03d [%lu] %ls\r\n", st.wHour, st.wMinute, st.wSecond,
               st.wMilliseconds, GetCurrentProcessId(), msg);
    line[1199] = 0;
    OutputDebugStringW(line);
    char utf8[2400];
    int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, sizeof utf8, nullptr, nullptr);
    if (n <= 1) return;
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH - 1, L"C:\\ProgramData\\FacecamVCam\\%ls.log", file);
    path[MAX_PATH - 1] = 0;
    HANDLE h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w; WriteFile(h, utf8, (DWORD)(n - 1), &w, nullptr);
    CloseHandle(h);
}
