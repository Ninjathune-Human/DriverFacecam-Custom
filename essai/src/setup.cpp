// FacecamVCamSetup.exe : declare ou retire la camera virtuelle « Facecam corrigee »,
// et outils de test.
//   FacecamVCamSetup list
//   FacecamVCamSetup install | remove
//   FacecamVCamSetup snap2                     2 images (avec / sans masquage) en une seule session
//   FacecamVCamSetup cycles <facecam|virtuelle> <n>   n demarrages/arrets pour detecter les gels
// Si plus aucune image n'arrive pendant 6 s, l'outil s'arrete avec le code 3 (camera gelee).
#include <initguid.h>
#include <windows.h>
#include <shellapi.h>
#include <aclapi.h>
#include <sddl.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <string>
#include <vector>
#include <cwctype>
#include <cstdint>
#include <algorithm>
#include <cmath>
#include "vcam_decls.h"
#include "log.h"

static void Out(const wchar_t* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    wchar_t buf[1024]; _vsnwprintf(buf, 1023, fmt, ap); buf[1023] = 0;
    va_end(ap);
    va_start(ap, fmt); LogTo(L"setup", fmt, ap); va_end(ap);
    DWORD w; HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    std::wstring s = std::wstring(buf) + L"\r\n";
    if (!WriteConsoleW(h, s.c_str(), (DWORD)s.size(), &w, nullptr)) {
        char u[2048]; int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, u, sizeof u, nullptr, nullptr);
        if (n > 1) WriteFile(h, u, (DWORD)(n - 1), &w, nullptr);
    }
}

static const wchar_t* kName = L"Facecam corrig\u00e9e";

// --- Garde : arrete le programme si la camera ne livre plus d'images -------------
static volatile ULONGLONG g_tick = 0;
static volatile LONG g_watch = 0;
static std::wstring g_phase;
static void Alive() { g_tick = GetTickCount64(); }
static void Watch(bool on, const std::wstring& phase = L"") { g_phase = phase; Alive(); g_watch = on ? 1 : 0; }
static bool g_interactive = false;
static void WaitEnter(const wchar_t* msg) {
    if (!g_interactive) return;
    Out(L"%ls", msg);
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    FlushConsoleInputBuffer(in);
    wchar_t b[16]; DWORD n; ReadConsoleW(in, b, 15, &n, nullptr);
}
static DWORD WINAPI Watchdog(LPVOID) {
    for (;;) {
        Sleep(250);
        if (g_watch && GetTickCount64() - g_tick > 6000) {
            Out(L"GEL : aucune image depuis 6 s (%ls). La Facecam ne repond plus.", g_phase.c_str());
            Out(L"Debranche la Facecam, attends 5 secondes et rebranche-la.");
            WaitEnter(L"Appuie sur Entree pour fermer.");
            ExitProcess(3);
        }
    }
}

// --- Outils systeme ----------------------------------------------------------------
static std::wstring ErrText(DWORD e) {
    wchar_t* m = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, e, 0, (LPWSTR)&m, 0, nullptr);
    std::wstring s = m ? m : L"?";
    if (m) LocalFree(m);
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r' || s.back() == L' ')) s.pop_back();
    return s + L" [" + std::to_wstring(e) + L"]";
}

static bool IsElevated() {
    HANDLE t = nullptr; TOKEN_ELEVATION e{}; DWORD n = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return false;
    GetTokenInformation(t, TokenElevation, &e, sizeof e, &n);
    CloseHandle(t);
    return e.TokenIsElevated != 0;
}

static std::wstring SelfPath() { wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH); return p; }
static std::wstring SelfDir() { std::wstring p = SelfPath(); return p.substr(0, p.find_last_of(L'\\') + 1); }

// Relance ce programme en administrateur (fenetre Windows « Oui / Non »).
static int RelaunchElevated(const wchar_t* args) {
    std::wstring self = SelfPath();
    SHELLEXECUTEINFOW sei{}; sei.cbSize = sizeof sei;
    sei.lpVerb = L"runas"; sei.lpFile = self.c_str(); sei.lpParameters = args; sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) { Out(L"ECHEC : droits administrateur refuses (%ls).", ErrText(GetLastError()).c_str()); return 1; }
    return 0;
}

static void StopService(const wchar_t* name) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) { Out(L"  service %ls : gestionnaire inaccessible (%ls)", name, ErrText(GetLastError()).c_str()); return; }
    SC_HANDLE s = OpenServiceW(scm, name, SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!s) { Out(L"  service %ls : %ls", name, ErrText(GetLastError()).c_str()); CloseServiceHandle(scm); return; }
    SERVICE_STATUS st{};
    if (ControlService(s, SERVICE_CONTROL_STOP, &st)) {
        for (int i = 0; i < 40 && QueryServiceStatus(s, &st) && st.dwCurrentState != SERVICE_STOPPED; ++i) Sleep(250);
        Out(L"  service %ls arrete", name);
    } else {
        DWORD e = GetLastError();
        Out(L"  service %ls : %ls", name, e == ERROR_SERVICE_NOT_ACTIVE ? L"deja arrete" : ErrText(e).c_str());
    }
    CloseServiceHandle(s); CloseServiceHandle(scm);
}

// Dossier du journal, accessible en ecriture au service camera (Service local) et aux utilisateurs.
static bool PrepareDataDir() {
    if (!CreateDirectoryW(kDataDir, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        Out(L"  ECHEC creation %ls : %ls", kDataDir, ErrText(GetLastError()).c_str()); return false;
    }
    PSECURITY_DESCRIPTOR sd = nullptr; PACL dacl = nullptr; BOOL present = FALSE, def = FALSE;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;LS)(A;OICI;0x1301bf;;;BU)", SDDL_REVISION_1, &sd, nullptr)) {
        Out(L"  ECHEC droits du journal : %ls", ErrText(GetLastError()).c_str()); return false;
    }
    GetSecurityDescriptorDacl(sd, &present, &dacl, &def);
    DWORD e = SetNamedSecurityInfoW((LPWSTR)kDataDir, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | UNPROTECTED_DACL_SECURITY_INFORMATION,
                                    nullptr, nullptr, dacl, nullptr);
    LocalFree(sd);
    if (e != ERROR_SUCCESS) { Out(L"  ECHEC droits du journal : %ls", ErrText(e).c_str()); return false; }
    return true;
}

// Les messages « chemin introuvable » des scripts .cmd viennent souvent d'une commande AutoRun cassee.
static void LogCmdAutoRun() {
    HKEY roots[] = {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE};
    const wchar_t* names[] = {L"HKCU", L"HKLM"};
    for (int i = 0; i < 2; ++i) {
        wchar_t v[1024]; DWORD cb = sizeof v;
        if (RegGetValueW(roots[i], L"Software\\Microsoft\\Command Processor", L"AutoRun", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
                         nullptr, v, &cb) == ERROR_SUCCESS)
            Out(L"  info : AutoRun de l'invite de commandes (%ls) = %ls", names[i], v);
    }
}

// --- Cameras ---------------------------------------------------------------------
struct Cam { std::wstring name, link; };
static std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }

static std::vector<Cam> ListCameras() {
    std::vector<Cam> out;
    IMFAttributes* a = nullptr; IMFActivate** devs = nullptr; UINT32 n = 0;
    if (FAILED(MFCreateAttributes(&a, 1))) return out;
    a->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    if (SUCCEEDED(MFEnumDeviceSources(a, &devs, &n))) {
        for (UINT32 i = 0; i < n; ++i) {
            wchar_t* nm = nullptr; wchar_t* lk = nullptr; UINT32 c;
            devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &nm, &c);
            devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &lk, &c);
            out.push_back({nm ? nm : L"?", lk ? lk : L"?"});
            CoTaskMemFree(nm); CoTaskMemFree(lk); devs[i]->Release();
        }
        CoTaskMemFree(devs);
    }
    a->Release();
    return out;
}

// "facecam" : la vraie camera (USB) ; "virtuelle" : Facecam corrigee
static std::wstring FindLink(const std::wstring& kind) {
    for (const Cam& c : ListCameras()) {
        std::wstring l = Lower(c.link);
        if (kind == L"virtuelle" && c.name.find(L"Facecam corrig") == 0) return c.link;
        if (kind == L"facecam" && l.find(L"vid_0fd9&pid_0078") != std::wstring::npos) return c.link;
    }
    return L"";
}

static HRESULT CreateVcam(IMFVirtualCamera** vc) {
    HMODULE m = LoadLibraryW(L"mfsensorgroup.dll");
    auto fn = m ? (PFN_MFCreateVirtualCamera)(void*)GetProcAddress(m, "MFCreateVirtualCamera") : nullptr;
    if (!fn) { Out(L"MFCreateVirtualCamera introuvable (Windows 11 requis)."); return E_NOTIMPL; }
    return fn(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_System,
              MFVirtualCameraAccess_CurrentUser, kName, kClsidStr, nullptr, 0, vc);
}

static int Install() {
    std::wstring link = FindLink(L"facecam");
    if (link.empty()) { Out(L"ECHEC : Facecam (VID 0FD9, PID 0078) introuvable. Est-elle branchee ?"); return 1; }
    Out(L"Facecam trouvee : %ls", link.c_str());
    IMFVirtualCamera* vc = nullptr;
    HRESULT hr = CreateVcam(&vc);
    if (FAILED(hr)) { Out(L"ECHEC creation camera virtuelle : 0x%08lx", (unsigned long)hr); return 1; }
    hr = vc->SetString(VCAM_FACECAM_SYMLINK, link.c_str());
    if (SUCCEEDED(hr)) hr = vc->AddDeviceSourceInfo(link.c_str());
    if (SUCCEEDED(hr)) hr = vc->Start(nullptr);
    if (FAILED(hr)) { Out(L"ECHEC demarrage camera virtuelle : 0x%08lx", (unsigned long)hr); vc->Release(); return 1; }
    vc->Release();
    Out(L"OK : \"%ls\" est declaree.", kName);
    return 0;
}

static int Remove() {
    IMFVirtualCamera* vc = nullptr;
    HRESULT hr = CreateVcam(&vc);
    if (SUCCEEDED(hr)) { hr = vc->Remove(); vc->Release(); }
    Out(FAILED(hr) ? L"ECHEC retrait : 0x%08lx" : L"OK : camera virtuelle retiree (0x%08lx).", (unsigned long)hr);
    return FAILED(hr) ? 1 : 0;
}

static int List() {
    for (const Cam& c : ListCameras()) Out(L"- %ls\r\n    %ls", c.name.c_str(), c.link.c_str());
    return 0;
}

// --- Lecture d'images -------------------------------------------------------------
struct Reader {
    IMFMediaSource* src = nullptr;
    IMFSourceReader* rd = nullptr;
    UINT32 w = 0, h = 0;
    ~Reader() { if (rd) rd->Release(); if (src) { src->Shutdown(); src->Release(); } }

    HRESULT Open(const std::wstring& link, bool rgb) {
        IMFAttributes* a = nullptr;
        HRESULT hr = MFCreateAttributes(&a, 2);
        if (SUCCEEDED(hr)) hr = a->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
        if (SUCCEEDED(hr)) hr = a->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, link.c_str());
        if (SUCCEEDED(hr)) hr = MFCreateDeviceSource(a, &src);
        if (a) { a->Release(); a = nullptr; }
        if (SUCCEEDED(hr)) hr = MFCreateAttributes(&a, 1);
        if (SUCCEEDED(hr) && rgb) hr = a->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        if (SUCCEEDED(hr)) hr = MFCreateSourceReaderFromMediaSource(src, a, &rd);
        if (a) a->Release();
        for (DWORD i = 0; SUCCEEDED(hr); ++i) {            // 1920x1080 non compresse
            IMFMediaType* t = nullptr;
            if (FAILED(rd->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, &t))) break;
            GUID sub; UINT32 tw = 0, th = 0; t->GetGUID(MF_MT_SUBTYPE, &sub); MFGetAttributeSize(t, MF_MT_FRAME_SIZE, &tw, &th);
            bool pick = tw == 1920 && th == 1080 && (sub == MFVideoFormat_NV12 || sub == MFVideoFormat_YUY2 || sub == MFVideoFormat_UYVY);
            if (pick) hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, t);
            t->Release();
            if (pick) break;
        }
        if (SUCCEEDED(hr) && rgb) {
            IMFMediaType* out = nullptr;
            hr = MFCreateMediaType(&out);
            if (SUCCEEDED(hr)) hr = out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            if (SUCCEEDED(hr)) hr = out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            if (SUCCEEDED(hr)) hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, out);
            if (out) out->Release();
        }
        IMFMediaType* cur = nullptr;
        if (SUCCEEDED(hr) && SUCCEEDED(rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur))) {
            MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &w, &h); cur->Release();
        }
        return hr;
    }

    // Lit n images ; garde la derniere dans *last (si demande).
    HRESULT Read(int n, IMFSample** last) {
        HRESULT hr = S_OK; IMFSample* s = nullptr;
        for (int got = 0; SUCCEEDED(hr) && got < n;) {
            DWORD idx, flags; LONGLONG ts;
            if (s) { s->Release(); s = nullptr; }
            hr = rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &idx, &flags, &ts, &s);
            if (SUCCEEDED(hr) && s) { ++got; Alive(); }
            if (SUCCEEDED(hr) && (flags & MF_SOURCE_READERF_ERROR)) hr = E_FAIL;
        }
        if (last && SUCCEEDED(hr)) *last = s; else if (s) s->Release();
        return hr;
    }
};

static bool SaveBmp(IMFSample* s, UINT32 w, UINT32 h, const wchar_t* file) {
    IMFMediaBuffer* b = nullptr; BYTE* p = nullptr; DWORD len = 0;
    if (FAILED(s->ConvertToContiguousBuffer(&b)) || FAILED(b->Lock(&p, nullptr, &len))) { if (b) b->Release(); return false; }
    BITMAPFILEHEADER fh{}; BITMAPINFOHEADER ih{};
    ih.biSize = sizeof ih; ih.biWidth = (LONG)w; ih.biHeight = -(LONG)h; ih.biPlanes = 1; ih.biBitCount = 32;
    ih.biSizeImage = w * h * 4;
    fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + ih.biSizeImage;
    std::wstring path = std::wstring(kDataDir) + L"\\" + file;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD wr; WriteFile(f, &fh, sizeof fh, &wr, nullptr); WriteFile(f, &ih, sizeof ih, &wr, nullptr);
    WriteFile(f, p, len < ih.biSizeImage ? len : ih.biSizeImage, &wr, nullptr); CloseHandle(f);
    b->Unlock(); b->Release();
    Out(L"  image %ux%u enregistree : %ls", w, h, path.c_str());
    return true;
}

static const wchar_t* kOffFlag = L"C:\\ProgramData\\FacecamVCam\\masquage-off";

// Deux images depuis « Facecam corrigee » dans la meme session : avec puis sans masquage.
static int Snap2() {
    std::wstring link = FindLink(L"virtuelle");
    if (link.empty()) { Out(L"ECHEC : camera virtuelle introuvable."); return 1; }
    DeleteFileW(kOffFlag);
    Watch(true, L"ouverture de Facecam corrigee");
    Reader r;
    HRESULT hr = r.Open(link, true);
    if (FAILED(hr)) { Watch(false); Out(L"ECHEC ouverture : 0x%08lx", (unsigned long)hr); return 1; }
    IMFSample* s = nullptr;
    Watch(true, L"capture avec masquage");
    hr = r.Read(60, &s);
    if (SUCCEEDED(hr)) { SaveBmp(s, r.w, r.h, L"avec-masquage.bmp"); s->Release(); s = nullptr; }
    if (SUCCEEDED(hr)) {
        HANDLE f = CreateFileW(kOffFlag, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        Watch(true, L"capture sans masquage");
        hr = r.Read(90, &s);                                  // ~1,5 s : la DLL relit la config toutes les 0,5 s
        if (SUCCEEDED(hr)) { SaveBmp(s, r.w, r.h, L"sans-masquage.bmp"); s->Release(); }
    }
    DeleteFileW(kOffFlag);
    Watch(false);
    if (FAILED(hr)) { Out(L"ECHEC lecture : 0x%08lx", (unsigned long)hr); return 1; }
    Out(L"OK : captures avec et sans masquage enregistrees.");
    return 0;
}

// --- Mesure du lissage sur la vraie image -------------------------------------------
static const wchar_t* kSmoothFile = L"C:\\ProgramData\\FacecamVCam\\lissage.txt";
static int ReadSmoothing() {
    int f = 60; FILE* fp = _wfopen(kSmoothFile, L"r");
    if (fp) { int v; if (fscanf(fp, "%d", &v) == 1) f = v; fclose(fp); }
    return f < 0 ? 0 : f > 100 ? 100 : f;
}
static void WriteSmoothing(int f) {
    FILE* fp = _wfopen(kSmoothFile, L"w"); if (fp) { fprintf(fp, "%d\n", f); fclose(fp); }
}

struct Series { double flicker = 0; std::vector<float> mean; };

// Lit n images RGB32 : fourmillement = mediane de l'ecart moyen d'une image a la suivante
// (la mediane ignore les zones en mouvement), et image moyenne pour juger les details.
static HRESULT Measure(Reader& r, int n, Series& out, const wchar_t* bmp) {
    const size_t px = (size_t)r.w * r.h;
    std::vector<uint8_t> prev(px), cur(px);
    std::vector<uint16_t> acc(px, 0);
    out.mean.assign(px, 0.f);
    IMFSample* last = nullptr; HRESULT hr = S_OK;
    for (int i = 0; i < n && SUCCEEDED(hr); ++i) {
        IMFSample* s = nullptr;
        hr = r.Read(1, &s);
        if (FAILED(hr)) break;
        IMFMediaBuffer* b = nullptr; BYTE* p = nullptr; DWORD len = 0;
        if (SUCCEEDED(s->ConvertToContiguousBuffer(&b)) && SUCCEEDED(b->Lock(&p, nullptr, &len)) && len >= px * 4) {
            for (size_t k = 0; k < px; ++k) {
                uint8_t y = (uint8_t)((p[4*k] + 2 * p[4*k+1] + p[4*k+2]) >> 2);    // luminance approchee (BGRA)
                cur[k] = y; out.mean[k] += y;
                if (i) acc[k] += (uint16_t)abs((int)y - prev[k]);
            }
            b->Unlock();
        }
        if (b) b->Release();
        std::swap(prev, cur);
        if (last) last->Release();
        last = s;
    }
    if (SUCCEEDED(hr)) {
        std::vector<uint16_t> sub;
        for (size_t k = 0; k < px; k += 7) sub.push_back(acc[k]);
        std::nth_element(sub.begin(), sub.begin() + sub.size() / 2, sub.end());
        out.flicker = sub[sub.size() / 2] / double(n - 1);
        for (float& m : out.mean) m /= n;
        if (last) SaveBmp(last, r.w, r.h, bmp);
    }
    if (last) last->Release();
    return hr;
}

// Energie des details fins de l'image moyenne (le bruit s'y moyenne, les details restent).
static double DetailEnergy(const std::vector<float>& m, UINT32 w, UINT32 h) {
    double e = 0; size_t n = 0;
    for (UINT32 y = 1; y + 1 < h; y += 2)
        for (UINT32 x = 1; x + 1 < w; x += 2) {
            size_t k = (size_t)y * w + x;
            e += fabs(4 * m[k] - m[k - 1] - m[k + 1] - m[k - w] - m[k + w]); ++n;
        }
    return n ? e / n : 0;
}

static int MesureLissage() {
    std::wstring link = FindLink(L"virtuelle");
    if (link.empty()) { Out(L"ECHEC : camera virtuelle introuvable."); return 1; }
    int force = ReadSmoothing();
    if (force == 0) force = 60;
    Watch(true, L"ouverture de Facecam corrigee");
    Reader r;
    HRESULT hr = r.Open(link, true);
    if (FAILED(hr)) { Watch(false); Out(L"ECHEC ouverture : 0x%08lx", (unsigned long)hr); return 1; }
    Series off, on;
    WriteSmoothing(0);
    Watch(true, L"mesure sans lissage");
    hr = r.Read(45, nullptr);                               // laisse l'exposition et la config se stabiliser
    if (SUCCEEDED(hr)) hr = Measure(r, 40, off, L"lissage-off.bmp");
    WriteSmoothing(force);
    Watch(true, L"mesure avec lissage");
    if (SUCCEEDED(hr)) hr = r.Read(60, nullptr);            // relecture de la config + convergence du filtre
    if (SUCCEEDED(hr)) hr = Measure(r, 40, on, L"lissage-on.bmp");
    Watch(false);
    WriteSmoothing(force);
    if (FAILED(hr)) { Out(L"ECHEC lecture : 0x%08lx", (unsigned long)hr); return 1; }
    double dOff = DetailEnergy(off.mean, r.w, r.h), dOn = DetailEnergy(on.mean, r.w, r.h);
    Out(L"Fourmillement (ecart moyen d'une image a la suivante) : %.2f sans lissage, %.2f avec (force %d), soit %+.0f %%",
        off.flicker, on.flicker, force, off.flicker > 0 ? (on.flicker / off.flicker - 1) * 100 : 0.0);
    Out(L"Details fins de l'image moyenne : %.2f sans, %.2f avec (%.0f %% conserves)", dOff, dOn, dOff > 0 ? dOn / dOff * 100 : 0.0);
    return 0;
}

// n demarrages/arrets successifs (30 images chacun, 0,2 s de pause) pour reproduire les gels.
static int Cycles(const std::wstring& kind, int n) {
    std::wstring link = FindLink(kind);
    if (link.empty()) { Out(L"ECHEC : camera \"%ls\" introuvable.", kind.c_str()); return 1; }
    Out(L"Test de %d demarrages sur %ls", n, kind == L"virtuelle" ? kName : L"la vraie Facecam");
    for (int i = 1; i <= n; ++i) {
        wchar_t ph[64]; _snwprintf(ph, 63, L"%ls, demarrage %d/%d", kind.c_str(), i, n); ph[63] = 0;
        Watch(true, ph);
        ULONGLONG t0 = GetTickCount64();
        {
            Reader r;
            HRESULT hr = r.Open(link, false);
            if (SUCCEEDED(hr)) hr = r.Read(30, nullptr);
            if (FAILED(hr)) { Watch(false); Out(L"ECHEC au demarrage %d : 0x%08lx", i, (unsigned long)hr); return 3; }
        }
        Watch(false);
        Out(L"  demarrage %d/%d : OK en %.1f s", i, n, (GetTickCount64() - t0) / 1000.0);
        Sleep(200);
    }
    Out(L"OK : %d demarrages sans gel sur %ls.", n, kind.c_str());
    return 0;
}

static const wchar_t* kDestDir = L"C:\\Program Files\\FacecamVCam";

// Installation complete, sans script : copie, enregistrement, declaration de la camera.
static int FullInstall() {
    Out(L"Installation de Facecam corrig\u00e9e (essai v4 : masquage + lissage)");
    std::wstring src = SelfDir();
    Out(L"  dossier source : %ls", src.c_str());
    LogCmdAutoRun();
    if (!PrepareDataDir()) return 1;
    Out(L"  journal : %ls", kDataDir);
    StopService(L"FrameServerMonitor");
    StopService(L"FrameServer");
    if (!CreateDirectoryW(kDestDir, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        Out(L"ECHEC creation de %ls : %ls", kDestDir, ErrText(GetLastError()).c_str()); return 1;
    }
    std::wstring dll = std::wstring(kDestDir) + L"\\FacecamVCam.dll";
    std::wstring exe = std::wstring(kDestDir) + L"\\FacecamVCamSetup.exe";
    if (Lower(src) != Lower(std::wstring(kDestDir) + L"\\")) {
        if (!CopyFileW((src + L"FacecamVCam.dll").c_str(), dll.c_str(), FALSE)) {
            DWORD e = GetLastError();
            // DLL encore chargee : on la renomme, Windows la liberera plus tard.
            std::wstring old = dll + L".ancienne";
            DeleteFileW(old.c_str());
            if (!(MoveFileExW(dll.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING) &&
                  CopyFileW((src + L"FacecamVCam.dll").c_str(), dll.c_str(), FALSE))) {
                Out(L"ECHEC copie de la DLL : %ls", ErrText(e).c_str()); return 1;
            }
        }
        if (!CopyFileW(SelfPath().c_str(), exe.c_str(), FALSE))
            Out(L"  (copie du programme : %ls)", ErrText(GetLastError()).c_str());
    }
    Out(L"  fichiers copies dans %ls", kDestDir);
    HMODULE m = LoadLibraryW(dll.c_str());
    if (!m) { Out(L"ECHEC chargement de la DLL : %ls", ErrText(GetLastError()).c_str()); return 1; }
    typedef HRESULT (STDAPICALLTYPE* RegFn)();
    RegFn reg = (RegFn)(void*)GetProcAddress(m, "DllRegisterServer");
    HRESULT hr = reg ? reg() : E_NOINTERFACE;
    FreeLibrary(m);
    if (FAILED(hr)) { Out(L"ECHEC enregistrement de la DLL : 0x%08lx", (unsigned long)hr); return 1; }
    Out(L"  DLL enregistree");
    return Install();
}

static int FullUninstall() {
    Out(L"Desinstallation de Facecam corrig\u00e9e");
    Remove();
    std::wstring dll = std::wstring(kDestDir) + L"\\FacecamVCam.dll";
    HMODULE m = LoadLibraryW(dll.c_str());
    if (m) {
        typedef HRESULT (STDAPICALLTYPE* RegFn)();
        RegFn unreg = (RegFn)(void*)GetProcAddress(m, "DllUnregisterServer");
        if (unreg) Out(L"  DLL desenregistree (0x%08lx)", (unsigned long)unreg());
        FreeLibrary(m);
    }
    StopService(L"FrameServerMonitor");
    StopService(L"FrameServer");
    if (!DeleteFileW(dll.c_str())) MoveFileExW(dll.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    Out(L"OK : desinstalle. La vraie Facecam est de nouveau utilisable directement.");
    return 0;
}

static int Diagnostic() {
    Out(L"");
    Out(L"Diagnostic (objectif COUVERT) :");
    Out(L"1/3 Captures avec et sans masquage...");
    int rc = Snap2();
    if (rc == 0) { Out(L"2/3 Demarrages repetes sur la vraie Facecam..."); rc = Cycles(L"facecam", 10); }
    if (rc == 0) { Out(L"3/3 Demarrages repetes sur Facecam corrig\u00e9e..."); rc = Cycles(L"virtuelle", 10); }
    Out(rc == 0 ? L"Diagnostic termine sans gel." : L"Diagnostic interrompu (voir ci-dessus).");
    return rc;
}

int wmain(int argc, wchar_t** argv) {
    std::wstring cmd = argc > 1 ? Lower(argv[1]) : L"";
    // Le meme programme sert aux deux : son nom de fichier choisit l'action au double-clic.
    if (cmd.empty() && Lower(SelfPath()).find(L"desinstall") != std::wstring::npos) cmd = L"desinstaller";
    if (cmd.empty() && Lower(SelfPath()).find(L"-activer") != std::wstring::npos) cmd = L"install";
    if (cmd.empty() && Lower(SelfPath()).find(L"-mesure") != std::wstring::npos) cmd = L"mesure";
    bool testMode = cmd.empty() && Lower(SelfPath()).find(L"-test") != std::wstring::npos;
    if (testMode) cmd = L"test";
    g_interactive = cmd.empty() || cmd == L"installer" || cmd == L"desinstaller" || cmd == L"test" || cmd == L"mesure";
    // Double-clic : installation complete en administrateur, puis diagnostic.
    if ((cmd.empty() || cmd == L"desinstaller") && !IsElevated())
        return RelaunchElevated(cmd.empty() ? L"installer" : L"desinstaller");
    CreateDirectoryW(kDataDir, nullptr);
    CreateThread(nullptr, 0, Watchdog, nullptr, 0, nullptr);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_FULL);
    int rc = 2;
    if (cmd == L"installer") {
        rc = FullInstall();
        if (rc == 0) {
            WaitEnter(L"\r\nObjectif DECOUVERT, camera tournee vers une scene immobile, puis appuie sur Entree pour mesurer le lissage.");
            Sleep(1500);
            rc = MesureLissage();
        }
        WaitEnter(L"\r\nAppuie sur Entree pour fermer.");
    }
    else if (cmd == L"desinstaller") { rc = FullUninstall(); WaitEnter(L"Appuie sur Entree pour fermer."); }
    else if (cmd == L"list") rc = List();
    else if (cmd == L"install") rc = Install();
    else if (cmd == L"remove") rc = Remove();
    else if (cmd == L"snap2") rc = Snap2();
    else if (cmd == L"test") {
        // Une seule ouverture de la camera : captures avec et sans masquage, rien d'autre.
        WaitEnter(L"Couvre l'objectif de la Facecam, puis appuie sur Entree.");
        rc = Install();                       // redeclare la camera virtuelle (necessaire apres un debranchement)
        if (rc == 0) { Sleep(1500); rc = Snap2(); }
        WaitEnter(L"\r\nAppuie sur Entree pour fermer.");
    }
    else if (cmd == L"diagnostic") rc = Diagnostic();
    else if (cmd == L"mesure") {
        WaitEnter(L"Objectif DECOUVERT, camera tournee vers une scene immobile, puis appuie sur Entree.");
        rc = Install();
        if (rc == 0) { Sleep(1500); rc = MesureLissage(); }
        WaitEnter(L"\r\nAppuie sur Entree pour fermer.");
    }
    else if (cmd == L"cycles" && argc > 3) rc = Cycles(Lower(argv[2]), _wtoi(argv[3]));
    else Out(L"usage : FacecamVCamSetup [installer | desinstaller | diagnostic | list | snap2 | cycles <facecam|virtuelle> <n>]");
    MFShutdown();
    CoUninitialize();
    return rc;
}
