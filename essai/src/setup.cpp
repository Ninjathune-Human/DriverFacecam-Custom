// FacecamVCamSetup.exe : declare ou retire la camera virtuelle « Facecam corrigee »,
// et outils de test.
//   FacecamVCamSetup list
//   FacecamVCamSetup install | remove
//   FacecamVCamSetup snap2                     2 images (avec / sans masquage) en une seule session
//   FacecamVCamSetup cycles <facecam|virtuelle> <n>   n demarrages/arrets pour detecter les gels
//   FacecamVCamSetup verif                     verifications guidees (administrateur, journal verif.log)
//   FacecamVCamSetup verif3                    rebranchement, luminosite en flux, reproduction du gel (administrateur)
//   FacecamVCamSetup relance                   gel provoque puis redemarrage logiciel (administrateur)
// Si plus aucune image n'arrive pendant 6 s, l'outil s'arrete avec le code 3 (camera gelee),
// sauf en modes relance et verif : le gel est note et le test continue (verif : redemarrage logiciel
// de la Facecam, puis une reprise de l'etape).
#include <initguid.h>
#include <windows.h>
#include <shellapi.h>
#include <aclapi.h>
#include <sddl.h>
#include <winevt.h>
#include <cfgmgr32.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <string>
#include <vector>
#include <cwctype>
#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include "vcam_decls.h"
#include <ksmedia.h>
#include "log.h"

static const wchar_t* g_logName = L"setup";     // « verif » pour les modes verif et relance

// Execution surveillee (RunWatched) : chaque fil recoit un jeton unique, jamais nul et jamais reutilise,
// range dans sa memoire locale de fil. Le fil principal et la garde ont le jeton 0. Seul le fil dont le
// jeton est g_runToken (0 : le fil principal) pilote la garde ; un fil abandonne apres un gel garde un
// jeton perime pour toujours : il ne pilote plus la garde, ne parle plus, et s'arrete des qu'il le peut.
static DWORD g_tls = TLS_OUT_OF_INDEXES;
static volatile LONG g_runToken = 0;
static volatile LONG g_lastToken = 0;
static LONG MyToken() {
    if (g_tls == TLS_OUT_OF_INDEXES) return 0;
    DWORD e = GetLastError();                       // TlsGetValue remet le code d'erreur a zero
    LONG t = (LONG)(LONG_PTR)TlsGetValue(g_tls);
    SetLastError(e);
    return t;
}
static bool Mine() { return MyToken() == g_runToken; }
static bool Stale() { LONG t = MyToken(); return t != 0 && t != g_runToken; }

static void Out(const wchar_t* fmt, ...) {
    if (Stale()) return;                            // fil abandonne : rien a la console ni au journal
    va_list ap; va_start(ap, fmt);
    wchar_t buf[1024]; _vsnwprintf(buf, 1023, fmt, ap); buf[1023] = 0;
    va_end(ap);
    va_start(ap, fmt); LogTo(g_logName, fmt, ap); va_end(ap);
    DWORD w; HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    std::wstring s = std::wstring(buf) + L"\r\n";
    if (!WriteConsoleW(h, s.c_str(), (DWORD)s.size(), &w, nullptr)) {
        char u[2048]; int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, u, sizeof u, nullptr, nullptr);
        if (n > 1) WriteFile(h, u, (DWORD)(n - 1), &w, nullptr);
    }
}

// Journal seul, sans la console (details trop longs pour l'utilisateur).
static void LogOnly(const wchar_t* fmt, ...) {
    if (Stale()) return;
    va_list ap; va_start(ap, fmt); LogTo(g_logName, fmt, ap); va_end(ap);
}

static const wchar_t* kName = L"Facecam corrig\u00e9e";

// --- Garde : arrete le programme si la camera ne livre plus d'images -------------
static volatile ULONGLONG g_tick = 0;
static volatile LONG g_watch = 0;
static std::wstring g_phase;
static void Alive() { if (Mine()) g_tick = GetTickCount64(); }
static void Watch(bool on, const std::wstring& phase = L"") {
    if (!Mine()) return;
    g_phase = phase; Alive(); g_watch = on ? 1 : 0;
}
// Mode relance : le gel est attendu ; la garde le signale par g_freezeEvt au lieu d'arreter le programme.
static bool g_continueOnFreeze = false;
static HANDLE g_freezeEvt = nullptr;
static bool g_abandoned = false;                 // un fil reste bloque sur la camera gelee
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
            if (g_continueOnFreeze) {
                g_runToken = 0;                         // le fil gele est abandonne des maintenant
                g_watch = 0;
                Out(L"GEL : aucune image depuis 6 s (%ls). Gel atteint : le test continue.", g_phase.c_str());
                SetEvent(g_freezeEvt);
                continue;
            }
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
        if (!Mine()) return 3;                          // fil abandonne apres un gel : il s'arrete
        wchar_t ph[64]; _snwprintf(ph, 63, L"%ls, demarrage %d/%d", kind.c_str(), i, n); ph[63] = 0;
        Watch(true, ph);
        ULONGLONG t0 = GetTickCount64();
        {
            Reader r;
            HRESULT hr = r.Open(link, false);
            if (SUCCEEDED(hr)) hr = r.Read(30, nullptr);
            if (FAILED(hr)) {
                Watch(false);
                Out(L"ECHEC au demarrage %d : 0x%08lx", i, (unsigned long)hr);
                return 3;
            }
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
    Out(L"Installation de Facecam corrig\u00e9e (essai v5 : masquage + lissage + verifications)");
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

// ===================================================================================
// Verifications sur le PC (FacecamVCam-Verif, FacecamVCam-Relance), journal verif.log
// ===================================================================================

// Question oui / non : rend la premiere lettre tapee, en minuscule.
static wchar_t Ask(const wchar_t* msg) {
    Out(L"%ls", msg);
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    FlushConsoleInputBuffer(in);
    wchar_t b[16] = {}; DWORD n = 0;
    ReadConsoleW(in, b, 15, &n, nullptr);
    return n ? (wchar_t)towlower(b[0]) : 0;
}

// --- Commandes de la camera (IKsControl) ---------------------------------------------
static const GUID kProcAmp = {0xC6E13360, 0x30AC, 0x11D0, {0xA1, 0x8C, 0x00, 0xA0, 0xC9, 0x11, 0x89, 0x56}};
static const GUID kCamCtrl = {0xC6E13370, 0x30AC, 0x11D0, {0xA1, 0x8C, 0x00, 0xA0, 0xC9, 0x11, 0x89, 0x56}};
// Les deux jeux de proprietes ont la meme disposition (KSPROPERTY, valeur, drapeaux, capacites).
typedef KSPROPERTY_VIDEOPROCAMP_S CtlProp;
static_assert(sizeof(KSPROPERTY_VIDEOPROCAMP_S) == sizeof(KSPROPERTY_CAMERACONTROL_S), "dispositions differentes");

struct Ctl { const wchar_t* name; const GUID* set; ULONG id; };
static const Ctl kCtls[] = {
    {L"Luminosite", &kProcAmp, KSPROPERTY_VIDEOPROCAMP_BRIGHTNESS},
    {L"Contraste", &kProcAmp, KSPROPERTY_VIDEOPROCAMP_CONTRAST},
    {L"Balance des blancs", &kProcAmp, KSPROPERTY_VIDEOPROCAMP_WHITEBALANCE},
    {L"Zoom", &kCamCtrl, KSPROPERTY_CAMERACONTROL_ZOOM},
    {L"Exposition", &kCamCtrl, KSPROPERTY_CAMERACONTROL_EXPOSURE},
};
enum { kBright = 0, kZoom = 3, kNumCtls = 5 };

struct CtlInfo {
    bool rangeOk = false, defOk = false, curOk = false;
    bool rangeUnsure = false, defUnsure = false;        // reponse lue mais disposition non reconnue
    LONG mn = 0, mx = 0, step = 0, def = 0, cur = 0;
    ULONG flags = 0;
    int reads = 0;
};

static const wchar_t* Mode(ULONG flags) { return (flags & KSPROPERTY_CAMERACONTROL_FLAGS_AUTO) ? L"auto" : L"manuel"; }

static HRESULT GetCtl(IKsControl* ks, const Ctl& c, CtlProp& p, ULONG& ret) {
    p = CtlProp{};
    p.Property.Set = *c.set; p.Property.Id = c.id; p.Property.Flags = KSPROPERTY_TYPE_GET;
    ret = 0;
    return ks->KsProperty(&p.Property, sizeof p, &p, sizeof p, &ret);
}

static HRESULT SetCtl(IKsControl* ks, const Ctl& c, LONG v, ULONG& ret) {
    CtlProp p{};
    p.Property.Set = *c.set; p.Property.Id = c.id; p.Property.Flags = KSPROPERTY_TYPE_SET;
    p.Value = v; p.Flags = KSPROPERTY_CAMERACONTROL_FLAGS_MANUAL;
    ret = 0;
    return ks->KsProperty(&p.Property, sizeof p, &p, sizeof p, &ret);
}

static void LogHex(const BYTE* b, ULONG n) {
    for (ULONG a = 0; a < n && a < 256; a += 32) {
        wchar_t line[128] = {}; int k = 0;
        for (ULONG i = a; i < n && i < a + 32; ++i) k += _snwprintf(line + k, 127 - k, L"%02x ", b[i]);
        LogOnly(L"      octets %3lu : %ls", (unsigned long)a, line);
    }
}

// Disposition d'une reponse BASICSUPPORT ou DEFAULTVALUES : description puis en-tete(s) de membres
// (habituel), en-tete(s) de membres seul(s), ou non reconnue (incoherente ou ambigue).
enum class Layout { Description, Bare, Unknown };
static const wchar_t* LayoutName(Layout l) {
    return l == Layout::Description ? L"description + en-tete(s) de membres"
         : l == Layout::Bare ? L"en-tete(s) de membres seul(s), sans description" : L"non reconnue";
}

// En-tete de membres plausible, membres compris, contenu dans len octets.
static bool ValidHeader(const BYTE* b, ULONG len) {
    if (len < sizeof(KSPROPERTY_MEMBERSHEADER)) return false;
    const KSPROPERTY_MEMBERSHEADER* h = (const KSPROPERTY_MEMBERSHEADER*)b;
    return h->MembersFlags >= KSPROPERTY_MEMBER_RANGES && h->MembersFlags <= KSPROPERTY_MEMBER_VALUES &&
           h->MembersSize >= sizeof(LONG) && h->MembersSize <= 64 && h->MembersCount >= 1 && h->MembersCount <= 8 &&
           sizeof *h + (ULONGLONG)h->MembersSize * h->MembersCount <= len;
}

static Layout DetectLayout(const BYTE* b, ULONG len) {
    bool desc = false;
    if (len >= sizeof(KSPROPERTY_DESCRIPTION)) {
        const KSPROPERTY_DESCRIPTION* d = (const KSPROPERTY_DESCRIPTION*)b;
        if (d->MembersListCount == 0) desc = d->DescriptionSize == len;          // description sans membres
        else desc = d->MembersListCount <= 8 && ValidHeader(b + sizeof *d, len - (ULONG)sizeof *d);
    }
    bool bare = ValidHeader(b, len);
    if (desc && bare) return Layout::Unknown;               // deux lectures possibles : aucune n'est retenue
    return desc ? Layout::Description : bare ? Layout::Bare : Layout::Unknown;
}

// Membres d'une reponse BASICSUPPORT ou DEFAULTVALUES : plages, pas, valeur par defaut.
// Disposition non reconnue : rien n'est retenu, seuls les octets sont au journal.
static void ParseMembers(const BYTE* b, ULONG len, bool defaults, CtlInfo& o) {
    Layout lay = DetectLayout(b, len);
    ULONG off = 0, lists = 8;
    if (lay == Layout::Description) {
        const KSPROPERTY_DESCRIPTION* d = (const KSPROPERTY_DESCRIPTION*)b;
        LogOnly(L"      disposition : %ls ; acces 0x%lx, description %lu o, %lu liste(s) de membres", LayoutName(lay),
                (unsigned long)d->AccessFlags, (unsigned long)d->DescriptionSize, (unsigned long)d->MembersListCount);
        off = sizeof *d; lists = d->MembersListCount;
    } else {
        LogOnly(L"      disposition : %ls", LayoutName(lay));
    }
    if (lay == Layout::Unknown) {
        (defaults ? o.defUnsure : o.rangeUnsure) = true;
        LogOnly(L"      reponse non interpretee : %ls incertain(e), rien n'est retenu", defaults ? L"defaut" : L"plage");
        return;
    }
    for (ULONG i = 0; i < lists && ValidHeader(b + off, len - off); ++i) {
        const KSPROPERTY_MEMBERSHEADER* h = (const KSPROPERTY_MEMBERSHEADER*)(b + off);
        off += sizeof *h;
        LogOnly(L"      membres : type %lu, taille %lu, nombre %lu, drapeaux 0x%lx", (unsigned long)h->MembersFlags,
                (unsigned long)h->MembersSize, (unsigned long)h->MembersCount, (unsigned long)h->Flags);
        for (ULONG k = 0; k < h->MembersCount; ++k, off += h->MembersSize) {
            const BYTE* m = b + off;
            bool ranges = h->MembersFlags == KSPROPERTY_MEMBER_RANGES || h->MembersFlags == KSPROPERTY_MEMBER_STEPPEDRANGES;
            // Membre de 16 o ou plus : KSPROPERTY_STEPPING_LONG (pas, reserve, min, max), meme si le pilote annonce
            // RANGES (cas de la Facecam). Membre de 8 o : bornes seules.
            if (ranges && h->MembersSize >= sizeof(KSPROPERTY_STEPPING_LONG)) {
                const KSPROPERTY_STEPPING_LONG* s = (const KSPROPERTY_STEPPING_LONG*)m;
                o.rangeOk = true; o.mn = s->Bounds.SignedMinimum; o.mx = s->Bounds.SignedMaximum; o.step = (LONG)s->SteppingDelta;
                LogOnly(L"        KSPROPERTY_STEPPING_LONG : plage %ld a %ld, pas %lu", (long)o.mn, (long)o.mx, (unsigned long)s->SteppingDelta);
            } else if (ranges && h->MembersSize >= sizeof(KSPROPERTY_BOUNDS_LONG)) {
                const KSPROPERTY_BOUNDS_LONG* r = (const KSPROPERTY_BOUNDS_LONG*)m;
                o.rangeOk = true; o.mn = r->SignedMinimum; o.mx = r->SignedMaximum; o.step = 0;
                LogOnly(L"        plage %ld a %ld (pas non precise)", (long)o.mn, (long)o.mx);
            } else if (h->MembersFlags == KSPROPERTY_MEMBER_VALUES && h->MembersSize >= sizeof(LONG)) {
                LONG v = *(const LONG*)m;
                bool isDef = defaults || (h->Flags & KSPROPERTY_MEMBER_FLAG_DEFAULT);
                LogOnly(L"        valeur %ld%ls", (long)v, isDef ? L" (defaut)" : L"");
                if (isDef) { o.defOk = true; o.def = v; }
            }
        }
    }
}

// BASICSUPPORT (plage, pas) ou DEFAULTVALUES (defaut) : tampon de la taille habituelle
// (description + en-tete + membre), agrandi si le pilote annonce une description plus longue.
static HRESULT Support(IKsControl* ks, const Ctl& c, ULONG type, CtlInfo& o) {
    const bool defaults = type == KSPROPERTY_TYPE_DEFAULTVALUES;
    const wchar_t* what = defaults ? L"DEFAULTVALUES" : L"BASICSUPPORT";
    ULONG size = (ULONG)(sizeof(KSPROPERTY_DESCRIPTION) + sizeof(KSPROPERTY_MEMBERSHEADER) +
                         (defaults ? sizeof(LONG) : sizeof(KSPROPERTY_STEPPING_LONG)));
    HRESULT hr = E_FAIL;
    for (int pass = 0; pass < 2; ++pass) {
        CtlProp p{};
        p.Property.Set = *c.set; p.Property.Id = c.id; p.Property.Flags = type;
        std::vector<BYTE> buf(size, 0);
        ULONG ret = 0;
        hr = ks->KsProperty(&p.Property, sizeof p, buf.data(), size, &ret);
        Alive();                                            // la camera a repondu
        LogOnly(L"    %ls : hr=0x%08lx, propriete %u o, tampon %lu o, rendus %lu o", what, (unsigned long)hr,
                (unsigned)sizeof p, (unsigned long)size, (unsigned long)ret);
        if (FAILED(hr)) return hr;
        if (ret > size) ret = size;
        LogHex(buf.data(), ret);
        const KSPROPERTY_DESCRIPTION* d = ret >= sizeof(KSPROPERTY_DESCRIPTION) ? (const KSPROPERTY_DESCRIPTION*)buf.data() : nullptr;
        if (pass == 0 && d && d->MembersListCount >= 1 && d->MembersListCount <= 8 && d->DescriptionSize > size &&
            d->DescriptionSize <= 4096) { size = d->DescriptionSize; continue; }
        ParseMembers(buf.data(), ret, defaults, o);
        break;
    }
    return hr;
}

static void LogGet(const wchar_t* what, HRESULT hr, const CtlProp& p, ULONG ret) {
    LogOnly(L"    %ls : hr=0x%08lx, propriete %u o, tampon %u o, rendus %lu o, valeur %ld, drapeaux 0x%lx (%ls), capacites 0x%lx",
            what, (unsigned long)hr, (unsigned)sizeof p, (unsigned)sizeof p, (unsigned long)ret, (long)p.Value,
            (unsigned long)p.Flags, Mode(p.Flags), (unsigned long)p.Capabilities);
}

// Plage, pas, defaut, puis 10 lectures GET (HRESULT et tailles au journal). Une lecture en erreur
// est refaite une fois, a l'identique, 100 ms plus tard.
static void ProbeCtl(IKsControl* ks, const Ctl& c, CtlInfo& o) {
    LogOnly(L"  --- %ls ---", c.name);
    HRESULT hb = Support(ks, c, KSPROPERTY_TYPE_BASICSUPPORT, o);
    HRESULT hd = Support(ks, c, KSPROPERTY_TYPE_DEFAULTVALUES, o);
    HRESULT last = S_OK; int retried = 0, retryOk = 0;
    for (int i = 1; i <= 10; ++i) {
        if (!Mine()) return;                                // fil abandonne apres un gel : il s'arrete
        CtlProp p; ULONG ret = 0;
        HRESULT hr = GetCtl(ks, c, p, ret);
        Alive();
        wchar_t what[32]; _snwprintf(what, 31, L"GET %d/10", i); what[31] = 0;
        LogGet(what, hr, p, ret);
        if (FAILED(hr)) {
            ++retried;
            Sleep(100);
            hr = GetCtl(ks, c, p, ret);
            Alive();
            _snwprintf(what, 31, L"GET %d/10 refait", i); what[31] = 0;
            LogGet(what, hr, p, ret);
            if (SUCCEEDED(hr)) ++retryOk;
        }
        if (SUCCEEDED(hr)) {
            ++o.reads;
            if (!o.curOk) { o.curOk = true; o.cur = p.Value; o.flags = p.Flags; }
        } else last = hr;
        Sleep(100);
    }
    wchar_t rng[96], def[96], cur[96], rep[64] = {};
    if (o.rangeOk) _snwprintf(rng, 95, L"plage %ld a %ld, pas %ld", (long)o.mn, (long)o.mx, (long)o.step);
    else if (FAILED(hb)) _snwprintf(rng, 95, L"plage illisible (0x%08lx)", (unsigned long)hb);
    else if (o.rangeUnsure) _snwprintf(rng, 95, L"plage incertaine (disposition non reconnue, voir verif.log)");
    else _snwprintf(rng, 95, L"plage non fournie");
    if (o.defOk) _snwprintf(def, 95, L"defaut %ld", (long)o.def);
    else if (FAILED(hd)) _snwprintf(def, 95, L"defaut illisible (0x%08lx)", (unsigned long)hd);
    else if (o.defUnsure) _snwprintf(def, 95, L"defaut incertain (disposition non reconnue, voir verif.log)");
    else _snwprintf(def, 95, L"defaut non fourni");
    if (o.curOk) _snwprintf(cur, 95, L"valeur %ld (%ls)", (long)o.cur, Mode(o.flags));
    else _snwprintf(cur, 95, L"lecture impossible (0x%08lx)", (unsigned long)last);
    if (retried) _snwprintf(rep, 63, L", dont %d refaite(s) avec succes sur %d", retryOk, retried);
    rng[95] = 0; def[95] = 0; cur[95] = 0; rep[63] = 0;
    Out(L"  %ls : %ls, %ls ; lectures %d/10 OK%ls, %ls", c.name, rng, def, o.reads, rep, cur);
}

// Lit des images pendant ms millisecondes ; garde la derniere.
static HRESULT ReadFor(Reader& r, DWORD ms, IMFSample** last) {
    ULONGLONG t0 = GetTickCount64();
    HRESULT hr = S_OK; IMFSample* keep = nullptr;
    while (SUCCEEDED(hr) && (GetTickCount64() - t0 < ms || !keep)) {
        IMFSample* s = nullptr;
        hr = r.Read(1, &s);
        if (SUCCEEDED(hr)) { if (keep) keep->Release(); keep = s; }
    }
    if (SUCCEEDED(hr)) *last = keep; else if (keep) keep->Release();
    return hr;
}

// Carte du zoom : une image par zoom brut, objectif couvert, pour recaler les pixels chauds.
static void ZoomMap(Reader& r, IKsControl* ks, const CtlInfo& z) {
    const Ctl& c = kCtls[kZoom];
    Out(L"  images %ux%u%ls", r.w, r.h, (r.w == 1920 && r.h == 1080) ? L"" : L" (1920x1080 attendu)");
    std::vector<LONG> zs = {1, 2, 3, 4, 6, 8, 12, 16, 24};
    if (z.rangeOk && std::find(zs.begin(), zs.end(), z.mx) == zs.end()) zs.push_back(z.mx);
    std::sort(zs.begin(), zs.end());
    if (!z.rangeOk) Out(L"  plage du zoom inconnue : toutes les valeurs sont essayees");
    Watch(true, L"demarrage du flux (carte du zoom)");
    HRESULT hr = r.Read(30, nullptr);
    for (LONG v : zs) {
        if (FAILED(hr) || !Mine()) break;                  // fil abandonne apres un gel : il s'arrete
        if (z.rangeOk && (v < z.mn || v > z.mx)) {
            Out(L"  zoom %ld : hors plage (%ld a %ld), ignore", (long)v, (long)z.mn, (long)z.mx);
            continue;
        }
        ULONG ret = 0;
        HRESULT hs = SetCtl(ks, c, v, ret);
        LogOnly(L"    zoom %ld : SET hr=0x%08lx, propriete et tampon %u o, rendus %lu o", (long)v, (unsigned long)hs,
                (unsigned)sizeof(CtlProp), (unsigned long)ret);
        wchar_t ph[64]; _snwprintf(ph, 63, L"carte du zoom, zoom %ld", (long)v); ph[63] = 0;
        Watch(true, ph);
        IMFSample* s = nullptr;
        hr = ReadFor(r, 1500, &s);                          // attente de 1,5 s en lisant le flux
        if (FAILED(hr)) break;
        if (!Mine()) { s->Release(); break; }
        CtlProp p; HRESULT hg = GetCtl(ks, c, p, ret);
        LogOnly(L"    zoom %ld : GET hr=0x%08lx, propriete et tampon %u o, rendus %lu o, valeur %ld", (long)v, (unsigned long)hg,
                (unsigned)sizeof p, (unsigned long)ret, (long)p.Value);
        wchar_t back[48];
        if (SUCCEEDED(hg)) _snwprintf(back, 47, L"relu %ld", (long)p.Value);
        else _snwprintf(back, 47, L"relecture 0x%08lx", (unsigned long)hg);
        back[47] = 0;
        Out(L"  zoom %ld : reglage 0x%08lx, %ls", (long)v, (unsigned long)hs, back);
        wchar_t name[32]; _snwprintf(name, 31, L"zoom-%ld.bmp", (long)v); name[31] = 0;
        SaveBmp(s, r.w, r.h, name);
        s->Release();
    }
    Watch(false);
    if (!Mine()) return;                                    // fil abandonne : pas de retour au zoom 1
    if (FAILED(hr)) Out(L"  ECHEC lecture d'images : 0x%08lx", (unsigned long)hr);
    ULONG ret = 0;
    HRESULT h1 = SetCtl(ks, c, 1, ret);
    Out(L"  retour au zoom 1 : 0x%08lx", (unsigned long)h1);
}

// --- Journal d'evenements Windows -------------------------------------------------------
static const wchar_t* kPnpChannel = L"Microsoft-Windows-Kernel-PnP/Configuration";

// Contenu de l'element <tag ...>...</tag> d'un XML d'evenement (vide si absent).
static std::wstring XmlText(const std::wstring& x, const std::wstring& tag) {
    size_t a = x.find(L"<" + tag);
    if (a == std::wstring::npos || (a = x.find(L'>', a)) == std::wstring::npos) return L"";
    size_t b = x.find(L"</" + tag + L">", a);
    return b == std::wstring::npos ? L"" : x.substr(a + 1, b - a - 1);
}
// Valeur de l'attribut name='...' (vide si absent).
static std::wstring XmlAttr(const std::wstring& x, const std::wstring& name) {
    size_t a = x.find(name + L"=");
    if (a == std::wstring::npos || a + name.size() + 1 >= x.size()) return L"";
    a += name.size() + 1;
    size_t b = x.find(x[a], a + 1);
    return b == std::wstring::npos ? L"" : x.substr(a + 1, b - a - 1);
}
// Champ <Data Name='name'>...</Data> (vide si absent).
static std::wstring XmlData(const std::wstring& x, const wchar_t* name) {
    std::wstring k = std::wstring(L"Name='") + name + L"'>";
    size_t a = x.find(k);
    if (a == std::wstring::npos) return L"";
    a += k.size();
    size_t b = x.find(L"</Data>", a);
    return b == std::wstring::npos ? L"" : x.substr(a, b - a);
}

// XML au journal, un element par ligne.
static void LogXml(const std::wstring& x) {
    size_t a = 0;
    while (a < x.size()) {
        size_t b = x.find(L"><", a);
        size_t e = b == std::wstring::npos ? x.size() : b + 1;
        if (e - a > 900) e = a + 900;
        LogOnly(L"      %ls", x.substr(a, e - a).c_str());
        a = e;
    }
}

// Copie au journal les evenements Kernel-PnP des windowMs dernieres millisecondes qui citent VID_0FD9.
static void CopyPnpEvents(ULONGLONG windowMs = 180000) {
    wchar_t xpath[96];
    _snwprintf(xpath, 95, L"*[System[TimeCreated[timediff(@SystemTime) <= %lu]]]", (unsigned long)windowMs); xpath[95] = 0;
    LogOnly(L"  journal %ls, requete %ls", kPnpChannel, xpath);
    EVT_HANDLE q = EvtQuery(nullptr, kPnpChannel, xpath, EvtQueryChannelPath | EvtQueryForwardDirection);
    if (!q) { Out(L"  ECHEC lecture du journal %ls : %ls", kPnpChannel, ErrText(GetLastError()).c_str()); return; }
    int total = 0, kept = 0;
    EVT_HANDLE ev[16]; DWORD got = 0;
    while (EvtNext(q, 16, ev, 2000, 0, &got)) {
        for (DWORD i = 0; i < got; ++i) {
            ++total;
            DWORD used = 0, props = 0, err = 0;
            std::vector<wchar_t> buf;
            if (!EvtRender(nullptr, ev[i], EvtRenderEventXml, 0, nullptr, &used, &props) &&
                (err = GetLastError()) == ERROR_INSUFFICIENT_BUFFER) {
                buf.assign(used / sizeof(wchar_t) + 1, 0);
                err = EvtRender(nullptr, ev[i], EvtRenderEventXml, (DWORD)(buf.size() * sizeof(wchar_t)), buf.data(), &used, &props)
                          ? 0 : GetLastError();
            }
            EvtClose(ev[i]);
            if (err) { Out(L"  evenement illisible : %ls", ErrText(err).c_str()); continue; }
            std::wstring xml(buf.data());
            if (Lower(xml).find(L"vid_0fd9") == std::wstring::npos) continue;
            ++kept;
            Out(L"  evenement %ls, %ls (UTC), %ls", XmlText(xml, L"EventID").c_str(), XmlAttr(xml, L"SystemTime").c_str(),
                XmlData(xml, L"DeviceInstanceId").c_str());
            LogXml(xml);
        }
    }
    DWORD e = GetLastError();
    if (e != ERROR_NO_MORE_ITEMS) Out(L"  lecture du journal interrompue : %ls", ErrText(e).c_str());
    EvtClose(q);
    Out(L"  %d evenement(s) en %lu s dans le journal Kernel-PnP, dont %d citant VID_0FD9", total, (unsigned long)(windowMs / 1000), kept);
}

// Heure UTC en unites de 100 ns (FILETIME).
static ULONGLONG NowUtc() {
    FILETIME ft; GetSystemTimeAsFileTime(&ft);
    return ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}
static const ULONGLONG k10s = 10ULL * 10000000ULL;

// XML d'un evenement (vide si illisible, *err = code d'erreur).
static std::wstring RenderXml(EVT_HANDLE ev, DWORD* err) {
    DWORD used = 0, props = 0;
    *err = 0;
    if (EvtRender(nullptr, ev, EvtRenderEventXml, 0, nullptr, &used, &props)) return L"";
    if ((*err = GetLastError()) != ERROR_INSUFFICIENT_BUFFER) return L"";
    std::vector<wchar_t> buf(used / sizeof(wchar_t) + 1, 0);
    if (!EvtRender(nullptr, ev, EvtRenderEventXml, (DWORD)(buf.size() * sizeof(wchar_t)), buf.data(), &used, &props)) {
        *err = GetLastError(); return L"";
    }
    *err = 0;
    return buf.data();
}

// Evenements de tous les journaux Windows depuis fromUtc (FILETIME) qui citent VID_0FD9, sans tenir
// compte de la casse : canal, fournisseur, identifiant, heure, et XML au journal. Les canaux
// impossibles a ouvrir ou a lire sont seulement comptes.
static void ScanAllEvents(ULONGLONG fromUtc) {
    FILETIME ft; ft.dwLowDateTime = (DWORD)fromUtc; ft.dwHighDateTime = (DWORD)(fromUtc >> 32);
    SYSTEMTIME st{}; FileTimeToSystemTime(&ft, &st);
    wchar_t xpath[128];
    _snwprintf(xpath, 127, L"*[System[TimeCreated[@SystemTime>='%04u-%02u-%02uT%02u:%02u:%02u.%03uZ']]]", st.wYear, st.wMonth,
               st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    xpath[127] = 0;
    Out(L"  journaux Windows (tous les canaux) depuis %02u:%02u:%02u UTC...", st.wHour, st.wMinute, st.wSecond);
    LogOnly(L"  requete %ls", xpath);
    ULONGLONG t0 = GetTickCount64();
    EVT_HANDLE en = EvtOpenChannelEnum(nullptr, 0);
    if (!en) { Out(L"  ECHEC liste des journaux : %ls", ErrText(GetLastError()).c_str()); return; }
    int channels = 0, failed = 0, events = 0, kept = 0;
    std::vector<wchar_t> name(512, 0);
    for (;;) {
        DWORD used = 0;
        if (!EvtNextChannelPath(en, (DWORD)name.size(), name.data(), &used)) {
            DWORD e = GetLastError();
            if (e == ERROR_INSUFFICIENT_BUFFER && used > name.size()) { name.assign(used, 0); continue; }
            if (e != ERROR_NO_MORE_ITEMS) Out(L"  liste des journaux interrompue : %ls", ErrText(e).c_str());
            break;
        }
        ++channels;
        EVT_HANDLE q = EvtQuery(nullptr, name.data(), xpath, EvtQueryChannelPath | EvtQueryForwardDirection);
        if (!q) { ++failed; continue; }
        EVT_HANDLE ev[16]; DWORD got = 0;
        while (EvtNext(q, 16, ev, 30000, 0, &got)) {         // 30 s au plus par lot : un canal bloque est compte en echec
            for (DWORD i = 0; i < got; ++i) {
                ++events;
                DWORD err = 0;
                std::wstring xml = RenderXml(ev[i], &err);
                EvtClose(ev[i]);
                if (xml.empty() || Lower(xml).find(L"vid_0fd9") == std::wstring::npos) continue;
                ++kept;
                size_t pv = xml.find(L"<Provider");
                std::wstring provider = pv == std::wstring::npos ? L"" : XmlAttr(xml.substr(pv), L"Name");
                Out(L"  %ls | %ls | evenement %ls | %ls UTC", name.data(), provider.c_str(), XmlText(xml, L"EventID").c_str(),
                    XmlAttr(xml, L"SystemTime").c_str());
                LogXml(xml);
            }
        }
        DWORD e = GetLastError();
        if (e != ERROR_NO_MORE_ITEMS) ++failed;            // canal illisible (analytique, debogage...)
        EvtClose(q);
    }
    EvtClose(en);
    Out(L"  %d canaux, dont %d impossibles a ouvrir ou a lire ; %d evenement(s) dans la fenetre, dont %d citant VID_0FD9 (%.1f s)",
        channels, failed, events, kept, (GetTickCount64() - t0) / 1000.0);
}

// --- Reglage pendant un flux --------------------------------------------------------------
static const wchar_t* kCmdFile = L"C:\\ProgramData\\FacecamVCam\\commande.txt";

static bool WriteCommand(LONG v, const wchar_t* note) {
    char b[64];
    int n = snprintf(b, sizeof b, "luminosite %ld\r\n", (long)v);
    HANDLE f = CreateFileW(kCmdFile, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { Out(L"  ECHEC ecriture de %ls : %ls", kCmdFile, ErrText(GetLastError()).c_str()); return false; }
    DWORD w = 0;
    BOOL ok = WriteFile(f, b, (DWORD)n, &w, nullptr);
    DWORD e = ok ? 0 : GetLastError();
    CloseHandle(f);
    if (!ok) { Out(L"  ECHEC ecriture de %ls : %ls", kCmdFile, ErrText(e).c_str()); return false; }
    Out(L"  commande.txt = luminosite %ld%ls", (long)v, note);
    return true;
}

// Le module (dans le service camera) applique-t-il « luminosite N » pendant un flux ?
static void StreamCommand(const CtlInfo& b) {
    bool known = b.curOk || b.defOk;
    LONG orig = b.curOk ? b.cur : b.def;
    LONG v = 220;
    if (b.rangeOk && v > b.mx) {
        Out(L"  220 depasse le maximum de la luminosite (%ld) : %ld est utilise", (long)b.mx, (long)b.mx);
        v = b.mx;
    }
    WaitEnter(L"Decouvre l'objectif, ouvre l'application Camera de Windows sur Facecam corrigee, puis appuie sur Entree.");
    if (!WriteCommand(v, L"")) return;
    Sleep(3000);
    if (known) { WriteCommand(orig, L" (valeur d'origine)"); Sleep(1500); }
    else Out(L"  valeur d'origine inconnue : la luminosite n'est pas remise (a remettre dans le logiciel Elgato)");
    wchar_t a = Ask(L"L'image est-elle devenue plus claire, puis revenue ? (o/n)");
    Out(L"  reponse : %ls", a == L'o' ? L"oui" : a == L'n' ? L"non" : L"ni o ni n");
}

// --- Relance logicielle (FacecamVCam-Relance) ---------------------------------------------
static const wchar_t* kEvtSource = L"FacecamVCam-essai";

// Source d'evenements du journal Application (textes des messages : ceux d'EventCreate.exe).
static void RegisterEvtSource() {
    std::wstring key = std::wstring(L"SYSTEM\\CurrentControlSet\\Services\\EventLog\\Application\\") + kEvtSource;
    HKEY k = nullptr;
    LSTATUS s = RegCreateKeyExW(HKEY_LOCAL_MACHINE, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr);
    if (s == ERROR_SUCCESS) {
        const wchar_t* msg = L"%SystemRoot%\\System32\\EventCreate.exe";
        DWORD types = EVENTLOG_ERROR_TYPE | EVENTLOG_WARNING_TYPE | EVENTLOG_INFORMATION_TYPE;
        s = RegSetValueExW(k, L"EventMessageFile", 0, REG_EXPAND_SZ, (const BYTE*)msg, (DWORD)((wcslen(msg) + 1) * sizeof(wchar_t)));
        if (s == ERROR_SUCCESS) s = RegSetValueExW(k, L"TypesSupported", 0, REG_DWORD, (const BYTE*)&types, sizeof types);
        RegCloseKey(k);
    }
    if (s == ERROR_SUCCESS) Out(L"  source d'evenements \"%ls\" enregistree (journal Application)", kEvtSource);
    else Out(L"  ECHEC enregistrement de la source d'evenements \"%ls\" : %ls", kEvtSource, ErrText((DWORD)s).c_str());
}

// Identifiant d'instance a partir du lien symbolique de la camera :
// \\?\usb#vid_0fd9&pid_0078&mi_00#7&xxx&0&0000#{guid}\global -> USB\VID_0FD9&PID_0078&MI_00\7&XXX&0&0000
static std::wstring InstanceId(const std::wstring& link) {
    std::wstring s = link;
    if (s.compare(0, 4, L"\\\\?\\") == 0) s = s.substr(4);
    size_t g = s.rfind(L"#{");
    if (g != std::wstring::npos) s = s.substr(0, g);
    for (auto& c : s) c = c == L'#' ? L'\\' : (wchar_t)towupper(c);
    return s;
}

// Verifie l'identifiant aupres du gestionnaire de peripheriques ; rend l'identifiant du parent (vide si illisible).
static std::wstring ParentId(const std::wstring& inst) {
    DEVINST dn = 0, parent = 0;
    CONFIGRET cr = CM_Locate_DevNodeW(&dn, (DEVINSTID_W)inst.c_str(), CM_LOCATE_DEVNODE_NORMAL);
    if (cr != CR_SUCCESS) { Out(L"  identifiant inconnu du gestionnaire de peripheriques (CR %lu)", (unsigned long)cr); return L""; }
    wchar_t id[MAX_DEVICE_ID_LEN + 1] = {};
    cr = CM_Get_Parent(&parent, dn, 0);
    if (cr == CR_SUCCESS) cr = CM_Get_Device_IDW(parent, id, MAX_DEVICE_ID_LEN, 0);
    if (cr != CR_SUCCESS) { Out(L"  peripherique parent illisible (CR %lu)", (unsigned long)cr); return L""; }
    Out(L"  peripherique parent : %ls", id);
    return id;
}

// Lance pnputil /restart-device et recopie sa sortie et son code de retour au journal.
// Rend false si pnputil n'a pas pu etre lance ; *code = code de retour (STILL_ACTIVE apres 60 s).
static bool RunPnputil(const std::wstring& inst, DWORD* code) {
    *code = STILL_ACTIVE;
    wchar_t sys[MAX_PATH] = {};
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(sys) + L"\\pnputil.exe\" /restart-device \"" + inst + L"\"";
    Out(L"  commande : %ls", cmd.c_str());
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) { Out(L"  ECHEC creation du tuyau : %ls", ErrText(GetLastError()).c_str()); return false; }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{}; si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = wr; si.hStdError = wr;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> line(cmd.begin(), cmd.end()); line.push_back(0);
    ULONGLONG t0 = GetTickCount64();
    BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi);
    DWORD ce = ok ? 0 : GetLastError();
    CloseHandle(wr);
    if (!ok) { Out(L"  ECHEC lancement de pnputil : %ls", ErrText(ce).c_str()); CloseHandle(rd); return false; }
    std::string out; bool done = false;
    for (;;) {
        DWORD avail = 0;
        while (PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) && avail) {
            char b[4096]; DWORD n = 0;
            if (!ReadFile(rd, b, avail < sizeof b ? avail : (DWORD)sizeof b, &n, nullptr) || !n) break;
            out.append(b, n);
        }
        if (done) break;
        if (WaitForSingleObject(pi.hProcess, 200) == WAIT_OBJECT_0) done = true;    // derniere lecture du tuyau
        else if (GetTickCount64() - t0 > 60000) { Out(L"  pnputil ne s'est pas termine en 60 s"); break; }
    }
    GetExitCodeProcess(pi.hProcess, code);
    double secs = (GetTickCount64() - t0) / 1000.0;
    std::wstring w;                                         // sortie en UTF-16, sinon dans la page de code de la console
    if (out.size() >= 2 && out[1] == 0) w.assign((const wchar_t*)out.data(), out.size() / 2);
    else if (!out.empty()) {
        UINT cp = GetConsoleOutputCP();
        if (!cp) cp = CP_OEMCP;
        int n = MultiByteToWideChar(cp, 0, out.data(), (int)out.size(), nullptr, 0);
        if (n > 0) { w.resize(n); MultiByteToWideChar(cp, 0, out.data(), (int)out.size(), &w[0], n); }
    }
    for (size_t a = 0; a < w.size();) {
        size_t b = w.find(L'\n', a);
        if (b == std::wstring::npos) b = w.size();
        std::wstring l = w.substr(a, b - a);
        while (!l.empty() && (l.back() == L'\r' || l.back() == L' ' || l.back() == 0)) l.pop_back();
        if (!l.empty()) Out(L"  pnputil > %ls", l.c_str());
        a = b + 1;
    }
    Out(L"  pnputil : code de retour %lu (%ls), en %.1f s", (unsigned long)*code,
        *code == STILL_ACTIVE ? L"toujours en cours" : ErrText(*code).c_str(), secs);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess); CloseHandle(rd);
    return true;
}

// Lance fn dans un fil et attend sa fin, ou un gel signale par la garde : le fil bloque
// est alors abandonne (il ne pilote plus la garde) et le programme continue.
struct RunStart { LPTHREAD_START_ROUTINE fn; LPVOID arg; LONG token; };

// Debut d'un fil surveille : son jeton dans sa memoire locale de fil, puis la fonction demandee.
static DWORD WINAPI WatchedThread(LPVOID p) {
    RunStart rs = *(RunStart*)p;
    delete (RunStart*)p;
    if (g_tls != TLS_OUT_OF_INDEXES) TlsSetValue(g_tls, (LPVOID)(LONG_PTR)rs.token);
    return rs.fn(rs.arg);
}

static int RunWatched(LPTHREAD_START_ROUTINE fn, bool* frozen, LPVOID arg = nullptr) {
    *frozen = false;
    ResetEvent(g_freezeEvt);
    RunStart* rs = new RunStart{fn, arg, InterlockedIncrement(&g_lastToken)};
    LONG token = rs->token;
    HANDLE t = CreateThread(nullptr, 0, WatchedThread, rs, CREATE_SUSPENDED, nullptr);
    if (!t) { delete rs; Out(L"ECHEC creation d'un fil : %ls", ErrText(GetLastError()).c_str()); return 1; }
    g_runToken = token;
    ResumeThread(t);
    HANDLE hs[2] = {t, g_freezeEvt};
    DWORD w = WaitForMultipleObjects(2, hs, FALSE, INFINITE);
    DWORD rc = 3;
    if (w == WAIT_OBJECT_0) GetExitCodeThread(t, &rc);
    else { *frozen = true; g_abandoned = true; }
    g_runToken = 0; g_watch = 0;                            // ce jeton ne pilotera plus jamais la garde
    CloseHandle(t);
    return (int)rc;
}

static DWORD WINAPI CyclesFacecam(LPVOID) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    int rc = Cycles(L"facecam", 10);
    CoUninitialize();
    return (DWORD)rc;
}

// Resultat de la derniere lecture apres redemarrage (ecrit seulement par le fil qui pilote la garde).
static HRESULT g_readHr = S_OK;
static double g_readSecs = 0;

// Lecture d'images sur la vraie Facecam apres son redemarrage logiciel.
static DWORD WINAPI ReadAfterRestart(LPVOID) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::wstring link;
    for (int i = 0; i < 10 && (link = FindLink(L"facecam")).empty(); ++i) Sleep(1000);
    DWORD rc = 0;
    if (link.empty()) { Out(L"  ECHEC : Facecam introuvable apres le redemarrage."); rc = 1; }
    else {
        Watch(true, L"lecture apres le redemarrage logiciel");
        ULONGLONG t0 = GetTickCount64();
        {
            Reader r;
            HRESULT hr = r.Open(link, false);
            if (SUCCEEDED(hr)) hr = r.Read(60, nullptr);
            double secs = (GetTickCount64() - t0) / 1000.0;
            if (SUCCEEDED(hr)) Out(L"  60 images lues en %.1f s", secs);
            else { Out(L"  ECHEC lecture apres le redemarrage : 0x%08lx", (unsigned long)hr); rc = 3; }
            if (Mine()) { g_readHr = hr; g_readSecs = secs; }
        }
        Watch(false);
    }
    CoUninitialize();
    return rc;
}

// Un essai de redemarrage : pnputil sur un identifiant, attente de 5 s, lecture d'images.
struct Attempt {
    bool done = false, launched = false, frozen = false, ok = false;
    std::wstring id;
    DWORD code = STILL_ACTIVE;
    int rc = 0;
    HRESULT hr = S_OK;
    double secs = 0;
};

static std::wstring AttemptText(const Attempt& a) {
    wchar_t pn[96], rd[96];
    if (!a.launched) _snwprintf(pn, 95, L"pnputil non lance");
    else if (a.code == STILL_ACTIVE) _snwprintf(pn, 95, L"pnputil sans fin en 60 s");
    else _snwprintf(pn, 95, L"pnputil code %lu", (unsigned long)a.code);
    if (a.frozen) _snwprintf(rd, 95, L"GEL, aucune image en 6 s");
    else if (a.rc == 0) _snwprintf(rd, 95, L"60 images lues en %.1f s", a.secs);
    else if (a.rc == 1) _snwprintf(rd, 95, L"Facecam introuvable");
    else _snwprintf(rd, 95, L"ECHEC lecture 0x%08lx", (unsigned long)a.hr);
    pn[95] = 0; rd[95] = 0;
    return std::wstring(pn) + L", lecture : " + rd;
}

static Attempt TryRestart(const wchar_t* tag, const wchar_t* what, const std::wstring& id) {
    Attempt a; a.done = true; a.id = id;
    Out(L"  Essai %ls : redemarrage %ls %ls", tag, what, id.c_str());
    a.launched = RunPnputil(id, &a.code);
    Out(L"  Essai %ls : attente de 5 s, puis lecture d'images", tag);
    Sleep(5000);
    g_readHr = S_OK; g_readSecs = 0;
    a.rc = RunWatched(ReadAfterRestart, &a.frozen);
    a.hr = g_readHr; a.secs = g_readSecs;
    a.ok = !a.frozen && a.rc == 0;
    Out(L"  Essai %ls (%ls) : %ls", tag, id.c_str(), AttemptText(a).c_str());
    return a;
}

// FacecamVCam-Relance : un redemarrage logiciel (pnputil) debloque-t-il une Facecam gelee ?
static int Relance() {
    Out(L"=== FacecamVCam-Relance : redemarrage logiciel d'une Facecam gelee ===");
    Out(L"Ce test gele la Facecam expres (demarrages rapides), puis la redemarre par logiciel.");
    WaitEnter(L"Ferme toute application qui utilise la camera (Camera, Teams, OBS...), puis appuie sur Entree.");
    RegisterEvtSource();
    std::wstring link = FindLink(L"facecam");
    if (link.empty()) { Out(L"ECHEC : Facecam (VID 0FD9, PID 0078) introuvable. Est-elle branchee ?"); return 1; }
    ULONGLONG t0 = GetTickCount64();
    std::wstring inst = InstanceId(link);
    Out(L"  Facecam : %ls", link.c_str());
    Out(L"  identifiant d'instance : %ls", inst.c_str());
    std::wstring parent = ParentId(inst);
    // Le parent n'est redemarre que s'il est la Facecam elle-meme (peripherique USB composite),
    // jamais un concentrateur USB qui couperait d'autres peripheriques.
    bool parentIsFacecam = !parent.empty() && Lower(parent) != Lower(inst) && Lower(parent).find(L"vid_0fd9") != std::wstring::npos;
    Out(L"\r\n1/4 Gel provoque par des demarrages repetes de la vraie Facecam");
    bool frozen = false;
    int rc = RunWatched(CyclesFacecam, &frozen);
    if (!frozen && rc == 0) Out(L"  pas de gel en 10 demarrages : le redemarrage logiciel est essaye quand meme");
    else if (!frozen) Out(L"  demarrage en echec (code %d) : traite comme un gel", rc);
    Out(L"\r\n2/4 Essai A : redemarrage logiciel de la camera (identifiant tire du lien symbolique)");
    Attempt a = TryRestart(L"A", L"de la camera", inst);
    Attempt b;
    Out(L"\r\n3/4 Essai B : redemarrage logiciel du peripherique USB parent");
    const wchar_t* whyNoB = nullptr;
    if (a.ok && a.launched && a.code == 0) whyNoB = L"inutile, l'essai A a reussi";
    else if (!parentIsFacecam) whyNoB = parent.empty() ? L"parent illisible" : L"le parent n'est pas la Facecam (concentrateur USB), il n'est pas redemarre";
    if (whyNoB) Out(L"  Essai B non fait : %ls", whyNoB);
    else b = TryRestart(L"B", L"du peripherique USB parent", parent);
    ULONGLONG window = GetTickCount64() - t0 + 60000;           // tout le test, plus une marge d'une minute
    if (window < 180000) window = 180000;
    Out(L"\r\n4/4 Evenements Kernel-PnP depuis le debut du test (%lu s)", (unsigned long)(window / 1000));
    CopyPnpEvents(window);
    Out(L"\r\nBilan :");
    Out(L"  Gel provoque : %ls", frozen ? L"oui" : rc == 0 ? L"non (aucun gel en 10 demarrages)" : L"echec de demarrage");
    Out(L"  Essai A, camera %ls : %ls", a.id.c_str(), AttemptText(a).c_str());
    if (b.done) Out(L"  Essai B, peripherique USB parent %ls : %ls", b.id.c_str(), AttemptText(b).c_str());
    else Out(L"  Essai B, peripherique USB parent : non fait (%ls)", whyNoB);
    bool ok = a.ok || b.ok;
    Out(ok ? L"  RESULTAT : la Facecam livre de nouveau des images apres un redemarrage logiciel (essai %ls)."
           : L"  RESULTAT : la Facecam ne livre pas d'images apres le ou les redemarrages logiciels.", a.ok ? L"A" : L"B");
    if (!ok) Out(L"\r\nDebranche la Facecam, attends 5 secondes et rebranche-la avant de lancer FacecamVCam-Verif.exe.");
    return ok ? 0 : 3;
}

// ===================================================================================
// FacecamVCam-Verif : etapes guidees. Chaque etape qui utilise la Facecam tourne dans un fil
// surveille ; un gel est traite par un redemarrage logiciel puis une reprise de l'etape.
// ===================================================================================

struct VerifJob {
    int (*fn)(VerifJob*) = nullptr;
    CtlInfo info[kNumCtls];
};

static DWORD WINAPI VerifJobThread(LPVOID p) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    VerifJob* j = (VerifJob*)p;
    int rc = j->fn(j);
    CoUninitialize();
    return (DWORD)rc;
}

static std::wstring SubtypeName(const GUID& g) {
    if (g == MFVideoFormat_RGB32) return L"RGB32";
    if (g == MFVideoFormat_ARGB32) return L"ARGB32";
    if (g == MFVideoFormat_RGB24) return L"RGB24";
    wchar_t s[16] = {};
    bool ok = true;
    for (int i = 0; i < 4; ++i) { char c = (char)((g.Data1 >> (8 * i)) & 0xFF); ok = ok && c >= 32 && c < 127; s[i] = (wchar_t)c; }
    if (!ok) _snwprintf(s, 15, L"0x%08lx", (unsigned long)g.Data1);
    return s;
}

// Etape 0 : formats natifs de la vraie Facecam (tous les flux).
static int StepNativeTypes(VerifJob*) {
    std::wstring link = FindLink(L"facecam");
    if (link.empty()) { Out(L"  ECHEC : Facecam (VID 0FD9, PID 0078) introuvable. Est-elle branchee ?"); return 1; }
    Watch(true, L"liste des formats natifs");
    int total = 0; std::wstring per;
    HRESULT hr;
    {
        Reader r;
        hr = r.Open(link, false);
        for (DWORD st = 0; SUCCEEDED(hr) && st < 8 && Mine(); ++st) {          // fil abandonne : arret
            int n = 0; HRESULT h = S_OK;
            for (DWORD i = 0; i < 1000 && Mine(); ++i) {
                IMFMediaType* t = nullptr;
                h = r.rd->GetNativeMediaType(st, i, &t);
                Alive();
                if (FAILED(h)) break;
                GUID major = GUID_NULL, sub = GUID_NULL; UINT32 w = 0, hh = 0, fn = 0, fd = 0;
                t->GetGUID(MF_MT_MAJOR_TYPE, &major); t->GetGUID(MF_MT_SUBTYPE, &sub);
                MFGetAttributeSize(t, MF_MT_FRAME_SIZE, &w, &hh); MFGetAttributeRatio(t, MF_MT_FRAME_RATE, &fn, &fd);
                LogOnly(L"    flux %lu, type %lu : %ls %ux%u %.2f i/s%ls", (unsigned long)st, (unsigned long)i, SubtypeName(sub).c_str(),
                        w, hh, fd ? (double)fn / fd : 0.0, major == MFMediaType_Video ? L"" : L" (pas de la video)");
                t->Release(); ++n;
            }
            if (n == 0 && h == MF_E_INVALIDSTREAMNUMBER) break;
            wchar_t b[48]; _snwprintf(b, 47, L"%lsflux %lu : %d", per.empty() ? L"" : L", ", (unsigned long)st, n); b[47] = 0;
            per += b; total += n;
        }
    }
    Watch(false);
    if (FAILED(hr)) { Out(L"  ECHEC ouverture de la Facecam : 0x%08lx", (unsigned long)hr); return 3; }
    Out(L"  %d format(s) natif(s) (%ls), detail dans verif.log", total, per.c_str());
    return 0;
}

// Etape 1 : commandes de la camera.
static int StepControls(VerifJob* j) {
    std::wstring link = FindLink(L"facecam");
    if (link.empty()) { Out(L"  ECHEC : Facecam (VID 0FD9, PID 0078) introuvable. Est-elle branchee ?"); return 1; }
    Out(L"  Facecam : %ls", link.c_str());
    Watch(true, L"commandes de la camera");
    HRESULT hr;
    {
        Reader r;
        hr = r.Open(link, false);
        IKsControl* ks = nullptr;
        if (SUCCEEDED(hr)) hr = r.src->QueryInterface(IID_IKsControl_, (void**)&ks);
        if (SUCCEEDED(hr)) {
            for (int i = 0; i < kNumCtls && Mine(); ++i) ProbeCtl(ks, kCtls[i], j->info[i]);    // fil abandonne : arret
            ks->Release();
        }
    }
    Watch(false);
    if (FAILED(hr)) { Out(L"  ECHEC ouverture de la Facecam : 0x%08lx", (unsigned long)hr); return 3; }
    return 0;
}

// Etape 2 : carte du zoom (l'objectif est deja couvert).
static int StepZoomMap(VerifJob* j) {
    std::wstring link = FindLink(L"facecam");
    if (link.empty()) { Out(L"  ECHEC : Facecam (VID 0FD9, PID 0078) introuvable. Est-elle branchee ?"); return 1; }
    Watch(true, L"ouverture de la Facecam (carte du zoom)");
    HRESULT hr;
    {
        Reader r;
        hr = r.Open(link, true);
        IKsControl* ks = nullptr;
        if (SUCCEEDED(hr)) hr = r.src->QueryInterface(IID_IKsControl_, (void**)&ks);
        if (SUCCEEDED(hr)) { ZoomMap(r, ks, j->info[kZoom]); ks->Release(); }
    }
    Watch(false);
    if (FAILED(hr)) { Out(L"  ECHEC ouverture de la Facecam : 0x%08lx", (unsigned long)hr); return 3; }
    return 0;
}

// Gel reel : redemarrage logiciel de la camera, puis du peripherique USB parent si la Facecam reste
// gelee (seulement s'il est la Facecam), evenements de chaque redemarrage. Rend true si elle livre
// de nouveau des images.
static bool RecoverFreeze() {
    std::wstring link = FindLink(L"facecam");
    if (link.empty()) { Out(L"  Facecam introuvable : pas de redemarrage logiciel"); return false; }
    std::wstring inst = InstanceId(link);
    std::wstring parent = ParentId(inst);
    bool parentIsFacecam = !parent.empty() && Lower(parent) != Lower(inst) && Lower(parent).find(L"vid_0fd9") != std::wstring::npos;
    ULONGLONG from = NowUtc() - k10s;
    Attempt a = TryRestart(L"A", L"de la camera", inst);
    Out(L"  GEL REEL puis redemarrage logiciel : %ls, %ls", a.id.c_str(), AttemptText(a).c_str());
    ScanAllEvents(from);
    if (a.ok) return true;
    if (!parentIsFacecam) {
        Out(L"  pas de redemarrage du parent : %ls", parent.empty() ? L"parent illisible" : L"le parent n'est pas la Facecam (concentrateur USB)");
        return false;
    }
    from = NowUtc() - k10s;
    Attempt b = TryRestart(L"B", L"du peripherique USB parent", parent);
    Out(L"  GEL REEL puis redemarrage logiciel : %ls, %ls", b.id.c_str(), AttemptText(b).c_str());
    ScanAllEvents(from);
    return b.ok;
}

// Execute une etape qui utilise la Facecam dans un fil surveille. Gel : redemarrage logiciel puis une
// seule reprise de l'etape. Facecam toujours gelee (apres les redemarrages ou a la reprise) :
// debranchement demande, puis l'etape suivante. Les resultats d'une execution abandonnee sont ignores.
static void RunCameraStep(const wchar_t* label, int (*fn)(VerifJob*), VerifJob& io) {
    for (int run = 1; run <= 2; ++run) {
        VerifJob* j = new VerifJob(io);
        j->fn = fn;
        bool frozen = false;
        RunWatched(VerifJobThread, &frozen, j);
        if (!frozen) { io = *j; delete j; return; }        // un fil gele garde son VerifJob
        Out(L"  GEL REEL pendant l'etape \"%ls\" (execution %d)", label, run);
        if (run == 2) break;
        if (!RecoverFreeze()) break;
        Out(L"  reprise de l'etape \"%ls\"", label);
    }
    Out(L"  La Facecam reste gelee : l'etape \"%ls\" est abandonnee.", label);
    WaitEnter(L"Debranche la Facecam, attends 5 s, rebranche-la, puis appuie sur Entree.");
    for (int i = 0; i < 10 && FindLink(L"facecam").empty(); ++i) Sleep(1000);
}

static int Verif() {
    Out(L"=== FacecamVCam-Verif : verifications sur le PC ===");
    WaitEnter(L"Ferme toute application qui utilise la camera (Camera, Teams, OBS...), puis appuie sur Entree.");
    VerifJob v;
    Out(L"\r\n0/5 Formats natifs de la Facecam");
    RunCameraStep(L"formats natifs", StepNativeTypes, v);
    Out(L"\r\n1/5 Commandes de la camera (plage, pas, defaut, 10 lectures)");
    RunCameraStep(L"commandes de la camera", StepControls, v);
    Out(L"\r\n2/5 Carte du zoom");
    WaitEnter(L"Couvre l'objectif, puis appuie sur Entree.");
    RunCameraStep(L"carte du zoom", StepZoomMap, v);
    Out(L"\r\n3/5 Branchement");
    ULONGLONG from = NowUtc() - k10s;
    WaitEnter(L"Debranche la Facecam, attends 5 s, rebranche-la, puis appuie sur Entree.");
    Out(L"  lecture des journaux Windows dans 3 s...");
    Sleep(3000);
    ScanAllEvents(from);
    Out(L"\r\n4/5 Reglage pendant un flux");
    for (int i = 0; i < 10 && FindLink(L"facecam").empty(); ++i) Sleep(1000);
    Install();                                              // redeclare la camera virtuelle (necessaire apres un debranchement)
    StreamCommand(v.info[kBright]);
    Out(L"\r\n5/5 Teams");
    WaitEnter(L"Ouvre Teams, Parametres, Appareils, choisis Facecam corrigee et attends que l'apercu s'affiche, puis appuie sur Entree.");
    WaitEnter(L"Ferme Teams, puis appuie sur Entree.");
    Out(L"\r\nVerifications terminees. Resultats dans %ls\\verif.log et zoom-*.bmp.", kDataDir);
    return 0;
}

// ===================================================================================
// FacecamVCam-Verif3 : rebranchement sans redeclaration, luminosite pendant un flux,
// reproduction du gel par les requetes inhabituelles du tour 1. Journal verif.log.
// ===================================================================================

// Requetes de secours du tour 1, reprises telles quelles du commit ab8c5b3 (ksalt.h) pour ce mode seul.
typedef void (*KsLogFn)(const wchar_t* fmt, ...);

// VIDEOPROCAMP et CAMERACONTROL ont la meme disposition : les types CAMERACONTROL servent aux deux.
// Rend S_OK et *value si une des dispositions a reussi, sinon le HRESULT du dernier essai.
static HRESULT KsGetAlternatives(IKsControl* ks, const GUID& set, ULONG id, LONG* value, KsLogFn log, const wchar_t* who) {
    HRESULT hr, last = E_FAIL; bool got = false;
    ULONG ret;
    {   // 1. propriete nue (KSPROPERTY), donnees = structure complete
        KSPROPERTY prop{}; prop.Set = set; prop.Id = id; prop.Flags = KSPROPERTY_TYPE_GET;
        KSPROPERTY_CAMERACONTROL_S data{}; ret = 0;
        hr = ks->KsProperty(&prop, sizeof prop, &data, sizeof data, &ret);
        log(L"%ls : GET secours 1 (propriete nue) : propriete %u o, donnees %u o, hr=0x%08lx, rendus %lu o, valeur %ld", who,
            (unsigned)sizeof prop, (unsigned)sizeof data, (unsigned long)hr, (unsigned long)ret, (long)data.Value);
        if (SUCCEEDED(hr) && !got) { got = true; *value = data.Value; }
        last = hr;
    }
    if (!Mine()) return got ? S_OK : last;              // fil abandonne apres un gel : plus de requete a la camera
    {   // 2. structure complete, donnees = valeur seule (LONG)
        KSPROPERTY_CAMERACONTROL_S prop{}; prop.Property.Set = set; prop.Property.Id = id; prop.Property.Flags = KSPROPERTY_TYPE_GET;
        LONG data = 0; ret = 0;
        hr = ks->KsProperty(&prop.Property, sizeof prop, &data, sizeof data, &ret);
        log(L"%ls : GET secours 2 (valeur seule) : propriete %u o, donnees %u o, hr=0x%08lx, rendus %lu o, valeur %ld", who,
            (unsigned)sizeof prop, (unsigned)sizeof data, (unsigned long)hr, (unsigned long)ret, (long)data);
        if (SUCCEEDED(hr) && !got) { got = true; *value = data; }
        last = hr;
    }
    if (!Mine()) return got ? S_OK : last;              // idem
    {   // 3. noeud 0 (KSP_NODE, KSPROPERTY_TYPE_TOPOLOGY), propriete et donnees = structure complete
        KSPROPERTY_CAMERACONTROL_NODE_S p{};
        p.NodeProperty.Property.Set = set; p.NodeProperty.Property.Id = id;
        p.NodeProperty.Property.Flags = KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_TOPOLOGY; p.NodeProperty.NodeId = 0;
        ret = 0;
        hr = ks->KsProperty(&p.NodeProperty.Property, sizeof p, &p, sizeof p, &ret);
        log(L"%ls : GET secours 3 (noeud 0) : propriete %u o, donnees %u o, hr=0x%08lx, rendus %lu o, valeur %ld", who,
            (unsigned)sizeof p, (unsigned)sizeof p, (unsigned long)hr, (unsigned long)ret, (long)p.Value);
        if (SUCCEEDED(hr) && !got) { got = true; *value = p.Value; }
        last = hr;
    }
    return got ? S_OK : last;
}

static const wchar_t* AnswerText(wchar_t a) { return a == L'o' ? L"oui" : a == L'n' ? L"non" : L"ni o ni n"; }

// Requetes sur les cinq commandes de la vraie Facecam : un GET normal chacune, puis (arg non nul)
// les trois dispositions de secours. La Facecam est liberee a la fin.
static DWORD WINAPI Verif3Requests(LPVOID arg) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool alt = arg != nullptr;
    DWORD rc = 0;
    std::wstring link = FindLink(L"facecam");
    if (link.empty()) { Out(L"  ECHEC : Facecam (VID 0FD9, PID 0078) introuvable."); rc = 1; }
    else {
        Watch(true, alt ? L"requetes inhabituelles" : L"requetes normales");
        {
            Reader r;
            HRESULT hr = r.Open(link, false);
            IKsControl* ks = nullptr;
            if (SUCCEEDED(hr)) hr = r.src->QueryInterface(IID_IKsControl_, (void**)&ks);
            if (FAILED(hr)) { Out(L"  ECHEC ouverture de la Facecam : 0x%08lx", (unsigned long)hr); rc = 3; }
            else {
                for (int i = 0; i < kNumCtls && Mine(); ++i) {
                    const Ctl& c = kCtls[i];
                    CtlProp pr; ULONG ret = 0;
                    HRESULT hg = GetCtl(ks, c, pr, ret);
                    Alive();
                    LogOnly(L"  --- %ls ---", c.name);
                    LogGet(L"GET normal", hg, pr, ret);
                    wchar_t sec[80] = {};
                    if (alt) {
                        LONG v = 0;
                        HRESULT ha = KsGetAlternatives(ks, *c.set, c.id, &v, LogOnly, c.name);
                        Alive();
                        _snwprintf(sec, 79, L" ; dispositions de secours : %ls (0x%08lx)", SUCCEEDED(ha) ? L"au moins une reussie" : L"toutes en echec",
                                   (unsigned long)ha);
                        sec[79] = 0;
                    }
                    Out(L"  %ls : GET normal 0x%08lx%ls", c.name, (unsigned long)hg, sec);
                }
                ks->Release();
            }
        }                                                   // Facecam liberee
        Watch(false);
    }
    CoUninitialize();
    return rc;
}

// Demarrage d'un flux sur la vraie Facecam, comme l'etape 2 de Verif : 30 images, sans changer le zoom.
static DWORD WINAPI Verif3Stream(LPVOID) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    DWORD rc = 0;
    std::wstring link = FindLink(L"facecam");
    if (link.empty()) { Out(L"  ECHEC : Facecam (VID 0FD9, PID 0078) introuvable."); rc = 1; }
    else {
        Watch(true, L"demarrage du flux (30 images)");
        ULONGLONG t0 = GetTickCount64();
        {
            Reader r;
            HRESULT hr = r.Open(link, true);
            if (SUCCEEDED(hr)) hr = r.Read(30, nullptr);
            if (SUCCEEDED(hr)) Out(L"  30 images lues en %.1f s", (GetTickCount64() - t0) / 1000.0);
            else { Out(L"  ECHEC du flux : 0x%08lx", (unsigned long)hr); rc = 3; }
        }
        Watch(false);
    }
    CoUninitialize();
    return rc;
}

// Execution surveillee d'une phase ; gel : GEL REEL et redemarrage logiciel (RecoverFreeze).
// Rend 0 sans gel, 1 si la Facecam a ete debloquee, 2 si elle reste gelee.
static int Verif3Phase(const wchar_t* label, LPTHREAD_START_ROUTINE fn, LPVOID arg, int* rc) {
    bool frozen = false;
    *rc = RunWatched(fn, &frozen, arg);
    if (!frozen) return 0;
    Out(L"  GEL REEL pendant : %ls", label);
    return RecoverFreeze() ? 1 : 2;
}

// Requetes (inhabituelles ou normales), Facecam liberee, 5 s, puis flux surveille. Rend un resume.
static std::wstring FreezeTrial(bool alt) {
    const wchar_t* kind = alt ? L"requetes inhabituelles" : L"requetes normales";
    Out(L"  %ls : GET normal%ls sur les 5 commandes", kind, alt ? L" puis 3 dispositions de secours" : L" seulement");
    int rc = 0;
    int g = Verif3Phase(kind, Verif3Requests, alt ? (LPVOID)1 : nullptr, &rc);
    std::wstring res;
    if (g != 0) res = L"gel pendant les requetes";
    else {
        Out(L"  Facecam liberee, attente de 5 s, puis flux surveille");
        Sleep(5000);
        g = Verif3Phase(L"demarrage du flux apres les requetes", Verif3Stream, nullptr, &rc);
        if (g != 0) res = L"GEL au demarrage du flux";
        else if (rc == 0) { res = L"pas de gel"; Out(L"  pas de gel apres les %ls", kind); }
        else { res = L"pas de gel, mais flux en echec"; Out(L"  pas de gel apres les %ls, mais le flux a echoue (code %d)", kind, rc); }
    }
    if (g == 1) res += L", Facecam debloquee par redemarrage logiciel";
    if (g == 2) {
        res += L", Facecam toujours gelee apres redemarrage logiciel";
        Out(L"  La Facecam reste gelee.");
        WaitEnter(L"Debranche la Facecam, attends 5 s, rebranche-la, puis appuie sur Entree.");
        for (int i = 0; i < 10 && FindLink(L"facecam").empty(); ++i) Sleep(1000);
    }
    return res;
}

static int Verif3() {
    Out(L"=== FacecamVCam-Verif3 : rebranchement, luminosite pendant un flux, reproduction du gel ===");

    Out(L"\r\n1/3 Rebranchement sans redeclaration");
    WaitEnter(L"Ferme toute application qui utilise la camera, debranche la Facecam, attends 5 s, rebranche-la, puis appuie sur Entree.");
    ULONGLONG t0 = GetTickCount64();
    std::wstring link;
    while ((link = FindLink(L"facecam")).empty() && GetTickCount64() - t0 < 10000) Sleep(500);
    if (link.empty()) Out(L"  Facecam introuvable 10 s apres l'invite");
    else Out(L"  Facecam presente apres %.1f s : %ls", (GetTickCount64() - t0) / 1000.0, link.c_str());
    Out(L"  la camera virtuelle n'est pas redeclaree (Install n'est pas appele)");
    wchar_t a = Ask(L"Ouvre l'application Camera de Windows et choisis Facecam corrigee. Attends 10 s. L'image s'affiche-t-elle ? (o/n)");
    Out(L"  reponse sans redeclaration : %ls", AnswerText(a));
    if (a != L'o') {
        Out(L"  pas d'image sans redeclaration : Facecam corrigee est redeclaree");
        int rc = Install();
        Out(L"  redeclaration : %ls (code %d)", rc == 0 ? L"OK" : L"ECHEC", rc);
        a = Ask(L"Ferme puis rouvre l'application Camera sur Facecam corrigee. L'image s'affiche-t-elle maintenant ? (o/n)");
        Out(L"  reponse apres redeclaration : %ls", AnswerText(a));
    }

    Out(L"\r\n2/3 Luminosite pendant un flux");
    WaitEnter(L"Laisse l'application Camera ouverte sur Facecam corrigee. Quand l'image s'affiche, appuie sur Entree.");
    LogOnly(L"  le module note dans vcam.log la commande lue, le SET de la luminosite et sa relecture");
    if (WriteCommand(220, L"")) {
        Sleep(4000);
        WriteCommand(128, L" (valeur d'origine : defaut mesure au tour 2, la vraie Facecam n'est pas lisible pendant le flux)");
        Sleep(2000);
    }
    a = Ask(L"L'image est-elle devenue nettement plus claire pendant 4 secondes, puis revenue ? (o/n)");
    Out(L"  reponse : %ls", AnswerText(a));

    Out(L"\r\n3/3 Reproduction du gel");
    WaitEnter(L"Ferme l'application Camera, puis appuie sur Entree.");
    Sleep(3000);
    std::wstring withAlt = FreezeTrial(true);
    Out(L"  attente de 3 s avant la comparaison");
    Sleep(3000);
    std::wstring normal = FreezeTrial(false);
    Out(L"\r\nBilan du gel :");
    Out(L"  avec les requetes inhabituelles : %ls", withAlt.c_str());
    Out(L"  avec les requetes normales : %ls", normal.c_str());
    Out(L"\r\nVerifications terminees.");
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    std::wstring cmd = argc > 1 ? Lower(argv[1]) : L"";
    // Le meme programme sert aux deux : son nom de fichier choisit l'action au double-clic.
    if (cmd.empty() && Lower(SelfPath()).find(L"desinstall") != std::wstring::npos) cmd = L"desinstaller";
    if (cmd.empty() && Lower(SelfPath()).find(L"-activer") != std::wstring::npos) cmd = L"install";
    if (cmd.empty() && Lower(SelfPath()).find(L"-mesure") != std::wstring::npos) cmd = L"mesure";
    if (cmd.empty() && Lower(SelfPath()).find(L"-relance") != std::wstring::npos) cmd = L"relance";
    if (cmd.empty() && Lower(SelfPath()).find(L"-verif3") != std::wstring::npos) cmd = L"verif3";   // avant -verif, qu'il contient
    if (cmd.empty() && Lower(SelfPath()).find(L"-verif") != std::wstring::npos) cmd = L"verif";
    bool testMode = cmd.empty() && Lower(SelfPath()).find(L"-test") != std::wstring::npos;
    if (testMode) cmd = L"test";
    g_interactive = cmd.empty() || cmd == L"installer" || cmd == L"desinstaller" || cmd == L"test" || cmd == L"mesure" ||
                    cmd == L"relance" || cmd == L"verif" || cmd == L"verif3";
    if (cmd == L"relance" || cmd == L"verif" || cmd == L"verif3") g_logName = L"verif";
    g_continueOnFreeze = cmd == L"relance" || cmd == L"verif" || cmd == L"verif3";
    // Double-clic, nom sans mode reconnu (FacecamVCam-Installer5.exe...) : installation complete
    // en administrateur, puis diagnostic.
    if ((cmd.empty() || cmd == L"desinstaller") && !IsElevated())
        return RelaunchElevated(cmd.empty() ? L"installer" : L"desinstaller");
    // Relance : source d'evenements dans HKLM et pnputil demandent les droits administrateur.
    // Verif : le journal Kernel-PnP/Configuration peut etre refuse a un simple utilisateur.
    if ((cmd == L"relance" || cmd == L"verif" || cmd == L"verif3") && !IsElevated()) return RelaunchElevated(cmd.c_str());
    CreateDirectoryW(kDataDir, nullptr);
    g_freezeEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_tls = TlsAlloc();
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
    else if (cmd == L"relance") { rc = Relance(); WaitEnter(L"\r\nAppuie sur Entree pour fermer."); }
    else if (cmd == L"verif") { rc = Verif(); WaitEnter(L"\r\nAppuie sur Entree pour fermer."); }
    else if (cmd == L"verif3") { rc = Verif3(); WaitEnter(L"\r\nAppuie sur Entree pour fermer."); }
    else Out(L"usage : FacecamVCamSetup [installer | desinstaller | diagnostic | list | snap2 | cycles <facecam|virtuelle> <n> | verif | verif3 | relance]");
    if (g_abandoned) ExitProcess((UINT)rc);                // un fil reste bloque sur la camera gelee : pas de MFShutdown
    MFShutdown();
    CoUninitialize();
    return rc;
}
