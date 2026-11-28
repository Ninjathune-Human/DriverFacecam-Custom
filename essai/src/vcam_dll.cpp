// FacecamVCam.dll : source media chargee par le service camera de Windows (Frame Server).
// Elle enveloppe la vraie Facecam (fournie par Windows) et masque les pixels chauds
// dans chaque image avant de la transmettre a l'application (Teams, OBS, Camera...).
// Adaptation en C++ simple de l'exemple Microsoft « HWMediaSource » (Windows-Camera).
#include <initguid.h>
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <ks.h>
#include <ksmedia.h>
#include <vector>
#include <string>
#include "vcam_decls.h"
#include "ksalt.h"
#include "mask.h"
#include "denoise.h"
#include "log.h"

static void Log(const wchar_t* fmt, ...) { va_list ap; va_start(ap, fmt); LogTo(L"vcam", fmt, ap); va_end(ap); }

static HMODULE g_module = nullptr;
static volatile LONG g_objects = 0, g_locks = 0;

template <class T> static void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

struct Lock {
    CRITICAL_SECTION& cs;
    explicit Lock(CRITICAL_SECTION& c) : cs(c) { EnterCriticalSection(&cs); }
    ~Lock() { LeaveCriticalSection(&cs); }
};

// ---------------------------------------------------------------------------
// Configuration : C:\ProgramData\FacecamVCam\pixels.txt (lignes « x y r »),
// et fichier « masquage-off » pour comparer sans masquage.
static std::vector<Defect> LoadDefects(bool* enabled) {
    *enabled = GetFileAttributesW(L"C:\\ProgramData\\FacecamVCam\\masquage-off") == INVALID_FILE_ATTRIBUTES;
    std::vector<Defect> d;
    FILE* f = _wfopen(L"C:\\ProgramData\\FacecamVCam\\pixels.txt", L"r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            Defect x{};
            if (line[0] != '#' && sscanf(line, "%d %d %d", &x.x, &x.y, &x.r) == 3) d.push_back(x);
        }
        fclose(f);
    }
    if (d.empty()) d = DefaultDefects();
    return d;
}

// Force du lissage temporel : C:\ProgramData\FacecamVCam\lissage.txt (0 a 100, 60 par defaut).
static int LoadSmoothing() {
    int f = 60;
    FILE* fp = _wfopen(L"C:\\ProgramData\\FacecamVCam\\lissage.txt", L"r");
    if (fp) { int v; if (fscanf(fp, "%d", &v) == 1) f = v < 0 ? 0 : v > 100 ? 100 : v; fclose(fp); }
    return f;
}

// Commande d'essai : C:\ProgramData\FacecamVCam\commande.txt (« luminosite N »), premiere ligne.
// Elle est appliquee quand son contenu change pendant un flux.
static std::wstring LoadCommand() {
    std::wstring s;
    FILE* fp = _wfopen(L"C:\\ProgramData\\FacecamVCam\\commande.txt", L"r");
    if (fp) {
        char line[128] = {};
        if (fgets(line, sizeof line, fp))
            for (const char* c = line; *c && *c != '\r' && *c != '\n'; ++c) if (*c >= 32 && *c < 127) s += (wchar_t)*c;
        fclose(fp);
    }
    while (!s.empty() && s.back() == L' ') s.pop_back();
    return s;
}

static const GUID kProcAmpSet = {0xC6E13360, 0x30AC, 0x11D0, {0xA1, 0x8C, 0x00, 0xA0, 0xC9, 0x11, 0x89, 0x56}};

// Evenement « FacecamVCam-essai » 1 dans le journal Application : le service camera
// (Service local) peut-il y ecrire ?
static void ReportStartEvent() {
    HANDLE h = RegisterEventSourceW(nullptr, L"FacecamVCam-essai");
    if (!h) { Log(L"Evenement FacecamVCam-essai : RegisterEventSourceW impossible (erreur %lu)", GetLastError()); return; }
    const wchar_t* msg = L"Facecam corrig\u00e9e : d\u00e9marrage du flux (essai)";
    BOOL ok = ReportEventW(h, EVENTLOG_INFORMATION_TYPE, 0, 1, nullptr, 1, 0, &msg, nullptr);
    DWORD e = ok ? 0 : GetLastError();
    DeregisterEventSource(h);
    if (ok) Log(L"Evenement FacecamVCam-essai 1 ecrit dans le journal Application");
    else Log(L"Evenement FacecamVCam-essai : ReportEventW impossible (erreur %lu)", e);
}

static PixFmt ToPixFmt(const GUID& g) {
    if (g == MFVideoFormat_NV12) return PixFmt::NV12;
    if (g == MFVideoFormat_YUY2) return PixFmt::YUY2;
    if (g == MFVideoFormat_UYVY) return PixFmt::UYVY;
    if (g == MFVideoFormat_RGB32) return PixFmt::RGB32;
    return PixFmt::Unknown;
}

static std::wstring FourCC(const GUID& g) {
    wchar_t s[8] = {};
    for (int i = 0; i < 4; ++i) { char c = (char)((g.Data1 >> (8 * i)) & 0xFF); s[i] = (c >= 32 && c < 127) ? c : L'?'; }
    return s;
}

// ---------------------------------------------------------------------------
// Rappel asynchrone qui garde une reference forte sur son proprietaire.
// Le proprietaire libere le rappel a l'arret, ce qui casse le cycle.
template <class T>
class AsyncCallback : public IMFAsyncCallback {
public:
    typedef void (T::*Fn)(IMFAsyncResult*);
    AsyncCallback(T* owner, Fn fn, DWORD queue) : m_owner(owner), m_fn(fn), m_queue(queue) { m_owner->AddRef(); }
    ~AsyncCallback() { m_owner->Release(); }
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IMFAsyncCallback) { *ppv = static_cast<IMFAsyncCallback*>(this); AddRef(); return S_OK; }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&m_ref); if (!r) delete this; return r; }
    STDMETHODIMP GetParameters(DWORD* flags, DWORD* queue) override { *flags = 0; *queue = m_queue; return S_OK; }
    STDMETHODIMP Invoke(IMFAsyncResult* r) override { (m_owner->*m_fn)(r); return S_OK; }
private:
    LONG m_ref = 1; T* m_owner; Fn m_fn; DWORD m_queue;
};

class Source;

// ---------------------------------------------------------------------------
class Stream : public IMFMediaStream2 {
public:
    Stream() { InitializeCriticalSection(&m_cs); InterlockedIncrement(&g_objects); }
    ~Stream() { DeleteCriticalSection(&m_cs); InterlockedDecrement(&g_objects); }

    HRESULT Initialize(IMFMediaSource* parent, IMFStreamDescriptor* sd, DWORD queue) {
        m_parent = parent; m_parent->AddRef();
        m_sd = sd; m_sd->AddRef();
        HRESULT hr = MFCreateEventQueue(&m_queue);
        if (FAILED(hr)) return hr;
        m_sd->GetStreamIdentifier(&m_id);
        m_cb = new AsyncCallback<Stream>(this, &Stream::OnEvent, queue);
        return S_OK;
    }
    DWORD Id() const { return m_id; }

    void SetFormat(const GUID& subtype, UINT32 w, UINT32 h, const std::vector<Defect>& d, bool on) {
        Lock l(m_cs);
        m_fmt = ToPixFmt(subtype); m_w = (int)w; m_h = (int)h; m_defects = d; m_on = on;
        m_loggedFrame = false;
        m_frames = 0; m_startTick = m_cfgTick = GetTickCount64(); m_lastFrameTick = 0; m_active = true;
        m_dn.Reset(); m_force = LoadSmoothing();
        m_cmd = LoadCommand(); m_cmdPending = false;      // une commande deja presente n'est pas rejouee
        Log(L"[flux %lu] lissage temporel : force %d", m_id, m_force);
        Log(L"[flux %lu] format %ls %ux%u, masquage %ls (%zu pixels)", m_id, FourCC(subtype).c_str(), w, h,
            !on ? L"desactive" : m_fmt == PixFmt::Unknown ? L"impossible pour ce format" : L"actif", d.size());
    }

    // Bilan de la session de flux : nombre d'images recues (0 = camera gelee).
    void Report(const wchar_t* why) {
        Lock l(m_cs);
        if (!m_active) return;
        m_active = false;
        ULONGLONG now = GetTickCount64();
        if (m_frames == 0)
            Log(L"[flux %lu] %ls : GEL, aucune image recue en %.1f s", m_id, why, (now - m_startTick) / 1000.0);
        else
            Log(L"[flux %lu] %ls : %lu images en %.1f s (derniere il y a %.1f s)", m_id, why, m_frames,
                (now - m_startTick) / 1000.0, (now - m_lastFrameTick) / 1000.0);
    }

    HRESULT SetMediaStream(IMFMediaStream* dev) {
        Lock l(m_cs);
        if (m_shutdown) return MF_E_SHUTDOWN;
        SafeRelease(m_dev);
        m_dev = dev; m_dev->AddRef();
        return m_dev->BeginGetEvent(m_cb, m_dev);
    }

    HRESULT Shutdown() {
        Lock l(m_cs);
        m_shutdown = true;
        if (m_queue) { m_queue->Shutdown(); SafeRelease(m_queue); }
        SafeRelease(m_dev); SafeRelease(m_sd); SafeRelease(m_parent);
        SafeRelease(m_cb);
        return S_OK;
    }

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IMFMediaEventGenerator || riid == IID_IMFMediaStream ||
            riid == __uuidof(IMFMediaStream2)) {
            *ppv = static_cast<IMFMediaStream2*>(this); AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&m_ref); if (!r) delete this; return r; }

    // IMFMediaEventGenerator
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* cb, IUnknown* st) override {
        Lock l(m_cs); if (!m_queue) return MF_E_SHUTDOWN; return m_queue->BeginGetEvent(cb, st);
    }
    STDMETHODIMP EndGetEvent(IMFAsyncResult* r, IMFMediaEvent** e) override {
        Lock l(m_cs); if (!m_queue) return MF_E_SHUTDOWN; return m_queue->EndGetEvent(r, e);
    }
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** e) override {
        IMFMediaEventQueue* q;
        { Lock l(m_cs); if (!m_queue) return MF_E_SHUTDOWN; q = m_queue; q->AddRef(); }
        HRESULT hr = q->GetEvent(flags, e); q->Release(); return hr;
    }
    STDMETHODIMP QueueEvent(MediaEventType met, REFGUID ext, HRESULT st, const PROPVARIANT* v) override {
        Lock l(m_cs); if (!m_queue) return MF_E_SHUTDOWN; return m_queue->QueueEventParamVar(met, ext, st, v);
    }
    // IMFMediaStream
    STDMETHODIMP GetMediaSource(IMFMediaSource** ps) override {
        Lock l(m_cs); if (!ps) return E_POINTER; if (!m_parent) return MF_E_SHUTDOWN;
        *ps = m_parent; m_parent->AddRef(); return S_OK;
    }
    STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** psd) override {
        Lock l(m_cs); if (!psd) return E_POINTER; if (!m_sd) return MF_E_SHUTDOWN;
        *psd = m_sd; m_sd->AddRef(); return S_OK;
    }
    STDMETHODIMP RequestSample(IUnknown* token) override {
        Lock l(m_cs); if (!m_dev) return MF_E_SHUTDOWN; return m_dev->RequestSample(token);
    }
    // IMFMediaStream2
    STDMETHODIMP SetStreamState(MF_STREAM_STATE s) override {
        Lock l(m_cs); if (!m_dev) return MF_E_SHUTDOWN;
        IMFMediaStream2* s2 = nullptr;
        HRESULT hr = m_dev->QueryInterface(__uuidof(IMFMediaStream2), (void**)&s2);
        if (SUCCEEDED(hr)) { hr = s2->SetStreamState(s); s2->Release(); }
        return hr;
    }
    STDMETHODIMP GetStreamState(MF_STREAM_STATE* s) override {
        Lock l(m_cs); if (!m_dev) return MF_E_SHUTDOWN;
        IMFMediaStream2* s2 = nullptr;
        HRESULT hr = m_dev->QueryInterface(__uuidof(IMFMediaStream2), (void**)&s2);
        if (SUCCEEDED(hr)) { hr = s2->GetStreamState(s); s2->Release(); }
        return hr;
    }

private:
    void OnEvent(IMFAsyncResult* result) {
        IUnknown* st = nullptr; IMFMediaStream* ms = nullptr; IMFMediaEvent* ev = nullptr;
        MediaEventType met = MEUnknown; HRESULT hr = result->GetState(&st);
        if (SUCCEEDED(hr)) hr = st->QueryInterface(IID_IMFMediaStream, (void**)&ms);
        if (SUCCEEDED(hr)) hr = ms->EndGetEvent(result, &ev);
        if (SUCCEEDED(hr)) hr = ev->GetType(&met);
        bool forward = true;
        if (SUCCEEDED(hr) && met == MEMediaSample) {
            PROPVARIANT v; PropVariantInit(&v);
            if (SUCCEEDED(ev->GetValue(&v)) && v.vt == VT_UNKNOWN && v.punkVal) {
                IMFSample* s = nullptr;
                if (SUCCEEDED(v.punkVal->QueryInterface(IID_IMFSample, (void**)&s))) {
                    Process(s);
                    Lock l(m_cs);
                    if (m_queue) hr = m_queue->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, s);
                    s->Release();
                    forward = false;
                }
            }
            PropVariantClear(&v);
            ApplyCommand();                                 // hors du verrou du flux
        }
        IMFMediaSource* parent = nullptr;
        {
            Lock l(m_cs);
            if (!m_shutdown && m_queue) {
                if (FAILED(hr) || met == MEError) {
                    parent = m_parent; if (parent) parent->AddRef();
                    Log(L"[flux %lu] erreur evenement met=%d hr=0x%08lx", m_id, (int)met, (unsigned long)hr);
                    if (met == MEError && ev) m_queue->QueueEvent(ev);
                } else {
                    if (forward && ev) m_queue->QueueEvent(ev);
                    if (ms) ms->BeginGetEvent(m_cb, m_dev);
                }
            }
        }
        if (parent) { if (FAILED(hr)) parent->QueueEvent(MEError, GUID_NULL, hr, nullptr); parent->Release(); }
        SafeRelease(ev); SafeRelease(ms); SafeRelease(st);
    }

    void Process(IMFSample* s) {
        Lock l(m_cs);
        ULONGLONG now = GetTickCount64();
        if (m_frames == 0)
            Log(L"[flux %lu] premiere image apres %.2f s", m_id, (now - m_startTick) / 1000.0);
        ++m_frames; m_lastFrameTick = now;
        if (now - m_cfgTick >= 500) {          // relit la configuration deux fois par seconde
            m_cfgTick = now;
            bool on = true;
            std::vector<Defect> d = LoadDefects(&on);
            if (on != m_on) Log(L"[flux %lu] masquage %ls (image %lu)", m_id, on ? L"active" : L"desactive", m_frames);
            m_on = on; m_defects = d;
            int f = LoadSmoothing();
            if (f != m_force) Log(L"[flux %lu] lissage : force %d (image %lu)", m_id, f, m_frames);
            m_force = f;
            std::wstring c = LoadCommand();
            if (c != m_cmd) {
                m_cmd = c;
                long v = 0;
                if (swscanf(c.c_str(), L"luminosite %ld", &v) == 1) {
                    m_cmdValue = v; m_cmdPending = true;
                    Log(L"[flux %lu] commande lue : luminosite %ld (image %lu)", m_id, v, m_frames);
                } else if (!c.empty()) Log(L"[flux %lu] commande inconnue : %ls", m_id, c.c_str());
            }
        }
        if ((!m_on && m_force <= 0) || m_fmt == PixFmt::Unknown || m_w <= 0) { m_dn.Reset(); return; }
        IMFMediaBuffer* buf = nullptr;
        DWORD count = 0; s->GetBufferCount(&count);
        HRESULT hr = count == 1 ? s->GetBufferByIndex(0, &buf) : s->ConvertToContiguousBuffer(&buf);
        if (FAILED(hr)) return;
        BYTE* scan0 = nullptr; LONG pitch = 0; int lumaRows = m_h; const wchar_t* kind = L"";
        IMF2DBuffer2* b2 = nullptr; IMF2DBuffer* b1 = nullptr;
        enum { None, Locked2D2, Locked2D, Locked1D } mode = None;
        if (SUCCEEDED(buf->QueryInterface(IID_IMF2DBuffer2, (void**)&b2))) {
            BYTE* start = nullptr; DWORD len = 0;
            if (SUCCEEDED(b2->Lock2DSize(MF2DBuffer_LockFlags_ReadWrite, &scan0, &pitch, &start, &len))) {
                mode = Locked2D2; kind = L"2D2";
                if (m_fmt == PixFmt::NV12 && pitch) lumaRows = (int)((len / (DWORD)abs(pitch)) * 2 / 3);
                if (lumaRows < m_h) lumaRows = m_h;
            }
        }
        if (mode == None && SUCCEEDED(buf->QueryInterface(IID_IMF2DBuffer, (void**)&b1))) {
            if (SUCCEEDED(b1->Lock2D(&scan0, &pitch))) { mode = Locked2D; kind = L"2D"; }
        }
        if (mode == None) {
            DWORD max = 0, cur = 0;
            if (SUCCEEDED(buf->Lock(&scan0, &max, &cur))) {
                mode = Locked1D; kind = L"1D";
                LONG stride = 0;
                GUID sub = m_fmt == PixFmt::NV12 ? MFVideoFormat_NV12 : m_fmt == PixFmt::YUY2 ? MFVideoFormat_YUY2
                         : m_fmt == PixFmt::UYVY ? MFVideoFormat_UYVY : MFVideoFormat_RGB32;
                pitch = SUCCEEDED(MFGetStrideForBitmapInfoHeader(sub.Data1, m_w, &stride)) ? stride : 0;
            }
        }
        if (!m_loggedFrame) {
            IMFDXGIBuffer* dx = nullptr;
            bool gpu = SUCCEEDED(buf->QueryInterface(IID_IMFDXGIBuffer, (void**)&dx));
            SafeRelease(dx);
            Log(L"[flux %lu] premiere image masquee : tampon %ls%ls, pas %ld, lignes Y %d", m_id, kind, gpu ? L" (GPU)" : L"",
                (long)pitch, lumaRows);
            m_loggedFrame = true;
        }
        if (mode != None && scan0 && pitch) {
            if (m_on) MaskFrame(m_fmt, scan0, pitch, m_w, m_h, lumaRows, m_defects);
            m_dn.Apply(m_fmt, scan0, pitch, m_w, m_h, lumaRows, m_force);   // apres le masquage
        }
        if (mode == Locked2D2) b2->Unlock2D();
        else if (mode == Locked2D) b1->Unlock2D();
        else if (mode == Locked1D) buf->Unlock();
        SafeRelease(b2); SafeRelease(b1); SafeRelease(buf);
    }

    // Applique la commande en attente par IKsControl sur la source interne, via la source
    // parente qui relaie vers la vraie camera. Hors du verrou du flux : la source prend le sien.
    void ApplyCommand() {
        IMFMediaSource* parent = nullptr; LONG v = 0;
        {
            Lock l(m_cs);
            if (!m_cmdPending || !m_parent) return;
            m_cmdPending = false; v = m_cmdValue;
            parent = m_parent; parent->AddRef();
        }
        IKsControl* ks = nullptr;
        HRESULT hr = parent->QueryInterface(IID_IKsControl_, (void**)&ks);
        if (SUCCEEDED(hr)) {
            KSPROPERTY_VIDEOPROCAMP_S p{}; ULONG ret = 0;
            p.Property.Set = kProcAmpSet; p.Property.Id = KSPROPERTY_VIDEOPROCAMP_BRIGHTNESS; p.Property.Flags = KSPROPERTY_TYPE_SET;
            p.Value = v; p.Flags = KSPROPERTY_VIDEOPROCAMP_FLAGS_MANUAL;
            hr = ks->KsProperty(&p.Property, sizeof p, &p, sizeof p, &ret);
            Log(L"[flux %lu] luminosite %ld : SET hr=0x%08lx (propriete et tampon %u o, rendus %lu o)", m_id, (long)v,
                (unsigned long)hr, (unsigned)sizeof p, (unsigned long)ret);
            KSPROPERTY_VIDEOPROCAMP_S g{}; ret = 0;
            g.Property.Set = kProcAmpSet; g.Property.Id = KSPROPERTY_VIDEOPROCAMP_BRIGHTNESS; g.Property.Flags = KSPROPERTY_TYPE_GET;
            hr = ks->KsProperty(&g.Property, sizeof g, &g, sizeof g, &ret);
            Log(L"[flux %lu] luminosite relue : %ld (GET hr=0x%08lx, rendus %lu o)", m_id, (long)g.Value, (unsigned long)hr,
                (unsigned long)ret);
            ks->Release();
        } else {
            Log(L"[flux %lu] luminosite %ld : IKsControl indisponible (0x%08lx)", m_id, (long)v, (unsigned long)hr);
        }
        parent->Release();
    }

    LONG m_ref = 1;
    CRITICAL_SECTION m_cs;
    IMFMediaSource* m_parent = nullptr;
    IMFMediaStream* m_dev = nullptr;
    IMFStreamDescriptor* m_sd = nullptr;
    IMFMediaEventQueue* m_queue = nullptr;
    AsyncCallback<Stream>* m_cb = nullptr;
    DWORD m_id = 0;
    bool m_shutdown = false;
    PixFmt m_fmt = PixFmt::Unknown; int m_w = 0, m_h = 0; bool m_on = true, m_loggedFrame = false;
    std::vector<Defect> m_defects;
    DWORD m_frames = 0; ULONGLONG m_startTick = 0, m_lastFrameTick = 0, m_cfgTick = 0; bool m_active = false;
    TemporalDenoiser m_dn; int m_force = 60;
    std::wstring m_cmd; bool m_cmdPending = false; LONG m_cmdValue = 0;
};

// ---------------------------------------------------------------------------
class Source : public IMFMediaSourceEx, public IMFGetService, public IKsControl, public IMFSampleAllocatorControl {
    enum class State { Invalid, Stopped, Started, Shutdown };
public:
    Source() { InitializeCriticalSection(&m_cs); InterlockedIncrement(&g_objects); }
    ~Source() {
        if (m_wq) MFUnlockWorkQueue(m_wq);
        SafeRelease(m_dev);
        DeleteCriticalSection(&m_cs); InterlockedDecrement(&g_objects);
    }

    HRESULT Initialize(IMFAttributes* activateAttrs, IMFMediaSource* dev) {
        Lock l(m_cs);
        m_dev = dev; m_dev->AddRef();
        HRESULT hr = MFCreateAttributes(&m_attrs, 4);
        IMFMediaSourceEx* ex = nullptr;
        if (SUCCEEDED(hr) && SUCCEEDED(m_dev->QueryInterface(IID_IMFMediaSourceEx, (void**)&ex))) {
            IMFAttributes* sa = nullptr;
            if (SUCCEEDED(ex->GetSourceAttributes(&sa))) { sa->CopyAllItems(m_attrs); sa->Release(); }
            ex->Release();
        }
        if (SUCCEEDED(hr) && activateAttrs) {
            UINT32 n = 0; activateAttrs->GetCount(&n);
            for (UINT32 i = 0; i < n; ++i) {
                GUID k; PROPVARIANT v; PropVariantInit(&v);
                if (SUCCEEDED(activateAttrs->GetItemByIndex(i, &k, &v))) m_attrs->SetItem(k, v);
                PropVariantClear(&v);
            }
        }
        if (SUCCEEDED(hr)) hr = MFAllocateSerialWorkQueue(MFASYNC_CALLBACK_QUEUE_MULTITHREADED, &m_wq);
        IMFPresentationDescriptor* pd = nullptr;
        if (SUCCEEDED(hr)) hr = m_dev->CreatePresentationDescriptor(&pd);
        DWORD count = 0;
        if (SUCCEEDED(hr)) hr = pd->GetStreamDescriptorCount(&count);
        for (DWORD i = 0; SUCCEEDED(hr) && i < count; ++i) {
            BOOL sel; IMFStreamDescriptor* sd = nullptr;
            hr = pd->GetStreamDescriptorByIndex(i, &sel, &sd);
            if (SUCCEEDED(hr)) {
                Stream* s = new Stream();
                hr = s->Initialize(static_cast<IMFMediaSourceEx*>(this), sd, m_wq);
                m_streams.push_back(s);
                sd->Release();
            }
        }
        SafeRelease(pd);
        if (SUCCEEDED(hr)) hr = MFCreateEventQueue(&m_queue);
        if (SUCCEEDED(hr)) {
            m_cb = new AsyncCallback<Source>(this, &Source::OnEvent, m_wq);
            hr = m_dev->BeginGetEvent(m_cb, m_dev);
        }
        if (SUCCEEDED(hr)) m_state = State::Stopped;
        Log(L"Source initialisee : %lu flux, hr=0x%08lx", count, (unsigned long)hr);
        return hr;
    }

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IMFMediaEventGenerator || riid == IID_IMFMediaSource ||
            riid == IID_IMFMediaSourceEx) *ppv = static_cast<IMFMediaSourceEx*>(this);
        else if (riid == IID_IMFGetService) *ppv = static_cast<IMFGetService*>(this);
        else if (riid == IID_IKsControl_) *ppv = static_cast<IKsControl*>(this);
        else if (riid == __uuidof(IMFSampleAllocatorControl)) *ppv = static_cast<IMFSampleAllocatorControl*>(this);
        else { *ppv = nullptr; return E_NOINTERFACE; }
        AddRef(); return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&m_ref); if (!r) delete this; return r; }

    // IMFMediaEventGenerator
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* cb, IUnknown* st) override {
        Lock l(m_cs); HRESULT hr = Check(); return FAILED(hr) ? hr : m_queue->BeginGetEvent(cb, st);
    }
    STDMETHODIMP EndGetEvent(IMFAsyncResult* r, IMFMediaEvent** e) override {
        Lock l(m_cs); HRESULT hr = Check(); return FAILED(hr) ? hr : m_queue->EndGetEvent(r, e);
    }
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** e) override {
        IMFMediaEventQueue* q;
        { Lock l(m_cs); HRESULT hr = Check(); if (FAILED(hr)) return hr; q = m_queue; q->AddRef(); }
        HRESULT hr = q->GetEvent(flags, e); q->Release(); return hr;
    }
    STDMETHODIMP QueueEvent(MediaEventType met, REFGUID ext, HRESULT st, const PROPVARIANT* v) override {
        Lock l(m_cs); HRESULT hr = Check(); return FAILED(hr) ? hr : m_queue->QueueEventParamVar(met, ext, st, v);
    }
    // IMFMediaSource
    STDMETHODIMP GetCharacteristics(DWORD* c) override {
        Lock l(m_cs); HRESULT hr = Check(); return FAILED(hr) ? hr : m_dev->GetCharacteristics(c);
    }
    STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** ppd) override {
        Lock l(m_cs); if (!ppd) return E_POINTER; *ppd = nullptr;
        HRESULT hr = Check(); return FAILED(hr) ? hr : m_dev->CreatePresentationDescriptor(ppd);
    }
    STDMETHODIMP Start(IMFPresentationDescriptor* pd, const GUID* tf, const PROPVARIANT* pos) override {
        Lock l(m_cs);
        if (!pd || !pos) return E_INVALIDARG;
        if (tf && *tf != GUID_NULL) return MF_E_UNSUPPORTED_TIME_FORMAT;
        HRESULT hr = Check(); if (FAILED(hr)) return hr;
        if (m_state == State::Invalid) return MF_E_INVALID_STATE_TRANSITION;
        bool on = true;
        std::vector<Defect> defects = LoadDefects(&on);
        DWORD n = 0; pd->GetStreamDescriptorCount(&n);
        for (DWORD i = 0; i < n; ++i) {
            BOOL sel = FALSE; IMFStreamDescriptor* sd = nullptr;
            if (FAILED(pd->GetStreamDescriptorByIndex(i, &sel, &sd))) continue;
            DWORD id = 0; sd->GetStreamIdentifier(&id);
            if (sel) {
                IMFMediaTypeHandler* th = nullptr; IMFMediaType* mt = nullptr;
                if (SUCCEEDED(sd->GetMediaTypeHandler(&th)) && SUCCEEDED(th->GetCurrentMediaType(&mt))) {
                    GUID sub = GUID_NULL; UINT32 w = 0, h = 0;
                    mt->GetGUID(MF_MT_SUBTYPE, &sub);
                    MFGetAttributeSize(mt, MF_MT_FRAME_SIZE, &w, &h);
                    for (Stream* s : m_streams) if (s->Id() == id) s->SetFormat(sub, w, h, defects, on);
                }
                SafeRelease(mt); SafeRelease(th);
            }
            sd->Release();
        }
        LogZoom();
        ULONGLONG t0 = GetTickCount64();
        hr = m_dev->Start(pd, tf, pos);
        Log(L"Start : hr=0x%08lx en %.2f s", (unsigned long)hr, (GetTickCount64() - t0) / 1000.0);
        ReportStartEvent();
        return hr;
    }
    STDMETHODIMP Stop() override {
        Lock l(m_cs);
        Log(L"Stop demande (etat %d)", (int)m_state);
        for (Stream* s : m_streams) s->Report(L"Stop");
        if (m_state != State::Started) return MF_E_INVALID_STATE_TRANSITION;
        m_state = State::Stopped;
        HRESULT hr = Check(); return FAILED(hr) ? hr : m_dev->Stop();
    }
    STDMETHODIMP Pause() override { return MF_E_INVALID_STATE_TRANSITION; }
    STDMETHODIMP Shutdown() override {
        Lock l(m_cs);
        if (m_state == State::Shutdown) return S_OK;
        for (Stream* s : m_streams) s->Report(L"Shutdown");
        m_state = State::Shutdown;
        Log(L"Shutdown");
        SafeRelease(m_attrs);
        if (m_queue) { m_queue->Shutdown(); SafeRelease(m_queue); }
        for (Stream* s : m_streams) { s->Shutdown(); s->Release(); }
        m_streams.clear();
        if (m_dev) m_dev->Shutdown();
        SafeRelease(m_cb);
        return S_OK;
    }
    // IMFMediaSourceEx
    STDMETHODIMP GetSourceAttributes(IMFAttributes** a) override {
        Lock l(m_cs); if (!a) return E_POINTER; *a = nullptr;
        HRESULT hr = Check(); if (FAILED(hr)) return hr;
        *a = m_attrs; m_attrs->AddRef(); return S_OK;
    }
    STDMETHODIMP GetStreamAttributes(DWORD id, IMFAttributes** a) override {
        Lock l(m_cs); if (!a) return E_POINTER; *a = nullptr;
        HRESULT hr = Check(); if (FAILED(hr)) return hr;
        IMFMediaSourceEx* ex = nullptr;
        hr = m_dev->QueryInterface(IID_IMFMediaSourceEx, (void**)&ex);
        if (SUCCEEDED(hr)) { hr = ex->GetStreamAttributes(id, a); ex->Release(); }
        return hr;
    }
    STDMETHODIMP SetD3DManager(IUnknown* mgr) override {
        Lock l(m_cs); HRESULT hr = Check(); if (FAILED(hr)) return hr;
        IMFMediaSourceEx* ex = nullptr;
        hr = m_dev->QueryInterface(IID_IMFMediaSourceEx, (void**)&ex);
        if (SUCCEEDED(hr)) { hr = ex->SetD3DManager(mgr); ex->Release(); }
        return hr;
    }
    // IMFGetService
    STDMETHODIMP GetService(REFGUID svc, REFIID riid, LPVOID* ppv) override {
        Lock l(m_cs); HRESULT hr = Check(); if (FAILED(hr)) return hr;
        IMFGetService* gs = nullptr;
        if (FAILED(m_dev->QueryInterface(IID_IMFGetService, (void**)&gs))) return MF_E_UNSUPPORTED_SERVICE;
        hr = gs->GetService(svc, riid, ppv); gs->Release(); return hr;
    }
    // IKsControl : relaye les reglages (zoom, exposition...) vers la vraie camera
    STDMETHODIMP KsProperty(PKSPROPERTY p, ULONG pl, LPVOID d, ULONG dl, ULONG* ret) override {
        Lock l(m_cs); HRESULT hr = Check(); if (FAILED(hr)) return hr;
        IKsControl* ks = nullptr;
        if (FAILED(m_dev->QueryInterface(IID_IKsControl_, (void**)&ks))) return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
        hr = ks->KsProperty(p, pl, d, dl, ret); ks->Release(); return hr;
    }
    STDMETHODIMP KsMethod(PKSMETHOD m, ULONG ml, LPVOID d, ULONG dl, ULONG* ret) override {
        Lock l(m_cs); HRESULT hr = Check(); if (FAILED(hr)) return hr;
        IKsControl* ks = nullptr;
        if (FAILED(m_dev->QueryInterface(IID_IKsControl_, (void**)&ks))) return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
        hr = ks->KsMethod(m, ml, d, dl, ret); ks->Release(); return hr;
    }
    STDMETHODIMP KsEvent(PKSEVENT e, ULONG el, LPVOID d, ULONG dl, ULONG* ret) override {
        Lock l(m_cs); HRESULT hr = Check(); if (FAILED(hr)) return hr;
        IKsControl* ks = nullptr;
        if (FAILED(m_dev->QueryInterface(IID_IKsControl_, (void**)&ks))) return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
        hr = ks->KsEvent(e, el, d, dl, ret); ks->Release(); return hr;
    }
    // IMFSampleAllocatorControl
    STDMETHODIMP SetDefaultAllocator(DWORD id, IUnknown* alloc) override {
        Lock l(m_cs); HRESULT hr = Check(); if (FAILED(hr)) return hr;
        IMFSampleAllocatorControl* c = nullptr;
        hr = m_dev->QueryInterface(__uuidof(IMFSampleAllocatorControl), (void**)&c);
        if (SUCCEEDED(hr)) { hr = c->SetDefaultAllocator(id, alloc); c->Release(); }
        return hr;
    }
    STDMETHODIMP GetAllocatorUsage(DWORD id, DWORD* in, MFSampleAllocatorUsage* use) override {
        Lock l(m_cs); HRESULT hr = Check(); if (FAILED(hr)) return hr;
        if (!in || !use) return E_POINTER;
        IMFSampleAllocatorControl* c = nullptr;
        if (SUCCEEDED(m_dev->QueryInterface(__uuidof(IMFSampleAllocatorControl), (void**)&c))) {
            hr = c->GetAllocatorUsage(id, in, use); c->Release(); return hr;
        }
        *in = id; *use = MFSampleAllocatorUsage_UsesCustomAllocator; return S_OK;
    }

private:
    // Note le zoom de la camera : la position des pixels chauds en depend.
    void LogZoom() {
        static const GUID kCamCtrl = {0xC6E13370, 0x30AC, 0x11D0, {0xA1, 0x8C, 0x00, 0xA0, 0xC9, 0x11, 0x89, 0x56}};
        IKsControl* ks = nullptr;
        if (FAILED(m_dev->QueryInterface(IID_IKsControl_, (void**)&ks))) { Log(L"Zoom : IKsControl indisponible"); return; }
        KSPROPERTY_CAMERACONTROL_S p{}; ULONG ret = 0;
        p.Property.Set = kCamCtrl; p.Property.Id = KSPROPERTY_CAMERACONTROL_ZOOM; p.Property.Flags = KSPROPERTY_TYPE_GET;
        HRESULT hr = ks->KsProperty(&p.Property, sizeof p, &p, sizeof p, &ret);
        if (SUCCEEDED(hr))
            Log(L"Zoom camera = %ld (GET hr=0x%08lx, propriete et tampon %u o, rendus %lu o)", (long)p.Value,
                (unsigned long)hr, (unsigned)sizeof p, (unsigned long)ret);
        else {
            Log(L"Zoom : lecture impossible 0x%08lx (propriete et tampon %u o, rendus %lu o)", (unsigned long)hr,
                (unsigned)sizeof p, (unsigned long)ret);
            LONG v = 0;                                     // trois autres dispositions au plus, sans attente
            hr = KsGetAlternatives(ks, kCamCtrl, KSPROPERTY_CAMERACONTROL_ZOOM, &v, Log, L"Zoom");
            if (SUCCEEDED(hr)) Log(L"Zoom camera = %ld (disposition de secours)", (long)v);
            else Log(L"Zoom : illisible avec toutes les dispositions (dernier hr=0x%08lx)", (unsigned long)hr);
        }
        ks->Release();
    }

    HRESULT Check() {
        if (m_state == State::Shutdown) return MF_E_SHUTDOWN;
        if (!m_queue || !m_dev) return E_UNEXPECTED;
        return S_OK;
    }

    void OnEvent(IMFAsyncResult* result) {
        IUnknown* st = nullptr; IMFMediaSource* ms = nullptr; IMFMediaEvent* ev = nullptr;
        MediaEventType met = MEUnknown;
        Lock l(m_cs);
        HRESULT hr = result->GetState(&st);
        if (SUCCEEDED(hr)) hr = st->QueryInterface(IID_IMFMediaSource, (void**)&ms);
        if (SUCCEEDED(hr)) hr = ms->EndGetEvent(result, &ev);
        if (SUCCEEDED(hr)) hr = ev->GetType(&met);
        if (SUCCEEDED(hr) && m_queue) {
            switch (met) {
            case MENewStream:
            case MEUpdatedStream: hr = OnNewStream(ev, met); break;
            case MESourceStarted: m_state = State::Started; Log(L"Camera demarree"); hr = m_queue->QueueEvent(ev); break;
            case MESourceStopped:
                m_state = State::Stopped; Log(L"Camera arretee");
                for (Stream* s : m_streams) s->SetStreamState(MF_STREAM_STATE_STOPPED);
                hr = m_queue->QueueEvent(ev); break;
            default: hr = m_queue->QueueEvent(ev); break;
            }
        }
        if (FAILED(hr)) Log(L"Erreur evenement source met=%d hr=0x%08lx", (int)met, (unsigned long)hr);
        if (SUCCEEDED(Check())) m_dev->BeginGetEvent(m_cb, m_dev);
        SafeRelease(ev); SafeRelease(ms); SafeRelease(st);
    }

    HRESULT OnNewStream(IMFMediaEvent* ev, MediaEventType met) {
        PROPVARIANT v; PropVariantInit(&v);
        HRESULT hr = ev->GetValue(&v);
        if (SUCCEEDED(hr) && (v.vt != VT_UNKNOWN || !v.punkVal)) hr = E_INVALIDARG;
        IMFMediaStream* devStream = nullptr; IMFStreamDescriptor* sd = nullptr; DWORD id = 0;
        if (SUCCEEDED(hr)) hr = v.punkVal->QueryInterface(IID_IMFMediaStream, (void**)&devStream);
        if (SUCCEEDED(hr)) hr = devStream->GetStreamDescriptor(&sd);
        if (SUCCEEDED(hr)) hr = sd->GetStreamIdentifier(&id);
        for (Stream* s : m_streams) {
            if (SUCCEEDED(hr) && s->Id() == id) {
                hr = s->SetMediaStream(devStream);
                if (SUCCEEDED(hr)) hr = m_queue->QueueEventParamUnk(met, GUID_NULL, S_OK, static_cast<IMFMediaStream2*>(s));
            }
        }
        SafeRelease(sd); SafeRelease(devStream); PropVariantClear(&v);
        return hr;
    }

    LONG m_ref = 1;
    CRITICAL_SECTION m_cs;
    State m_state = State::Invalid;
    IMFMediaEventQueue* m_queue = nullptr;
    IMFAttributes* m_attrs = nullptr;
    IMFMediaSource* m_dev = nullptr;
    DWORD m_wq = 0;
    AsyncCallback<Source>* m_cb = nullptr;
    std::vector<Stream*> m_streams;
};

// ---------------------------------------------------------------------------
// Objet d'activation : demande a Windows de fournir la vraie camera associee.
class Activate : public IMFActivate {
public:
    Activate() { InterlockedIncrement(&g_objects); }
    ~Activate() { SafeRelease(m_source); SafeRelease(m_a); InterlockedDecrement(&g_objects); }
    HRESULT Initialize() {
        HRESULT hr = MFCreateAttributes(&m_a, 4);
        if (SUCCEEDED(hr)) hr = m_a->SetUINT32(MF_VIRTUALCAMERA_PROVIDE_ASSOCIATED_CAMERA_SOURCES_, 1);
        return hr;
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IMFAttributes || riid == IID_IMFActivate) {
            *ppv = static_cast<IMFActivate*>(this); AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&m_ref); if (!r) delete this; return r; }

    STDMETHODIMP ActivateObject(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        IMFMediaSource* dev = nullptr;
        IMFCollection* coll = nullptr;
        HRESULT hr = m_a->GetUnknown(MF_VIRTUALCAMERA_ASSOCIATED_CAMERA_SOURCES_, IID_IMFCollection, (void**)&coll);
        if (SUCCEEDED(hr)) {
            DWORD n = 0; coll->GetElementCount(&n);
            IUnknown* u = nullptr; IMFActivate* act = nullptr;
            hr = n == 1 ? coll->GetElement(0, &u) : MF_E_UNEXPECTED;
            if (SUCCEEDED(hr)) hr = u->QueryInterface(IID_IMFActivate, (void**)&act);
            if (SUCCEEDED(hr)) hr = act->ActivateObject(IID_IMFMediaSource, (void**)&dev);
            Log(L"Camera fournie par Windows : %lu element(s), hr=0x%08lx", n, (unsigned long)hr);
            SafeRelease(act); SafeRelease(u); SafeRelease(coll);
        } else {
            wchar_t* link = nullptr; UINT32 cch = 0;
            hr = m_a->GetAllocatedString(VCAM_FACECAM_SYMLINK, &link, &cch);
            if (SUCCEEDED(hr)) {
                IMFAttributes* da = nullptr;
                hr = MFCreateAttributes(&da, 2);
                if (SUCCEEDED(hr)) hr = da->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
                if (SUCCEEDED(hr)) hr = da->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, link);
                if (SUCCEEDED(hr)) hr = MFCreateDeviceSource(da, &dev);
                Log(L"Camera ouverte par lien symbolique (secours), hr=0x%08lx", (unsigned long)hr);
                SafeRelease(da); CoTaskMemFree(link);
            } else {
                Log(L"Aucune camera a envelopper (ni fournie par Windows, ni lien symbolique)");
                hr = MF_E_NOT_FOUND;
            }
        }
        if (FAILED(hr)) { SafeRelease(dev); return hr; }
        Source* s = new Source();
        hr = s->Initialize(m_a, dev);
        dev->Release();
        if (SUCCEEDED(hr)) hr = s->QueryInterface(riid, ppv);
        if (SUCCEEDED(hr)) { SafeRelease(m_source); m_source = s; m_source->AddRef(); }
        else s->Shutdown();
        s->Release();
        return hr;
    }
    STDMETHODIMP ShutdownObject() override { return S_OK; }
    STDMETHODIMP DetachObject() override { SafeRelease(m_source); return S_OK; }

    // IMFAttributes : tout est delegue au magasin interne
#define FWD(sig, call) STDMETHODIMP sig override { return m_a->call; }
    FWD(GetItem(REFGUID k, PROPVARIANT* v), GetItem(k, v))
    FWD(GetItemType(REFGUID k, MF_ATTRIBUTE_TYPE* t), GetItemType(k, t))
    FWD(CompareItem(REFGUID k, REFPROPVARIANT v, BOOL* r), CompareItem(k, v, r))
    FWD(Compare(IMFAttributes* t, MF_ATTRIBUTES_MATCH_TYPE m, BOOL* r), Compare(t, m, r))
    FWD(GetUINT32(REFGUID k, UINT32* v), GetUINT32(k, v))
    FWD(GetUINT64(REFGUID k, UINT64* v), GetUINT64(k, v))
    FWD(GetDouble(REFGUID k, double* v), GetDouble(k, v))
    FWD(GetGUID(REFGUID k, GUID* v), GetGUID(k, v))
    FWD(GetStringLength(REFGUID k, UINT32* l), GetStringLength(k, l))
    FWD(GetString(REFGUID k, LPWSTR v, UINT32 c, UINT32* l), GetString(k, v, c, l))
    FWD(GetAllocatedString(REFGUID k, LPWSTR* v, UINT32* l), GetAllocatedString(k, v, l))
    FWD(GetBlobSize(REFGUID k, UINT32* s), GetBlobSize(k, s))
    FWD(GetBlob(REFGUID k, UINT8* b, UINT32 c, UINT32* s), GetBlob(k, b, c, s))
    FWD(GetAllocatedBlob(REFGUID k, UINT8** b, UINT32* s), GetAllocatedBlob(k, b, s))
    FWD(GetUnknown(REFGUID k, REFIID r, LPVOID* p), GetUnknown(k, r, p))
    FWD(SetItem(REFGUID k, REFPROPVARIANT v), SetItem(k, v))
    FWD(DeleteItem(REFGUID k), DeleteItem(k))
    FWD(DeleteAllItems(), DeleteAllItems())
    FWD(SetUINT32(REFGUID k, UINT32 v), SetUINT32(k, v))
    FWD(SetUINT64(REFGUID k, UINT64 v), SetUINT64(k, v))
    FWD(SetDouble(REFGUID k, double v), SetDouble(k, v))
    FWD(SetGUID(REFGUID k, REFGUID v), SetGUID(k, v))
    FWD(SetString(REFGUID k, LPCWSTR v), SetString(k, v))
    FWD(SetBlob(REFGUID k, const UINT8* b, UINT32 s), SetBlob(k, b, s))
    FWD(SetUnknown(REFGUID k, IUnknown* u), SetUnknown(k, u))
    FWD(LockStore(), LockStore())
    FWD(UnlockStore(), UnlockStore())
    FWD(GetCount(UINT32* n), GetCount(n))
    FWD(GetItemByIndex(UINT32 i, GUID* k, PROPVARIANT* v), GetItemByIndex(i, k, v))
    FWD(CopyAllItems(IMFAttributes* d), CopyAllItems(d))
#undef FWD

private:
    LONG m_ref = 1;
    IMFAttributes* m_a = nullptr;
    Source* m_source = nullptr;
};

// ---------------------------------------------------------------------------
class Factory : public IClassFactory {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) { *ppv = static_cast<IClassFactory*>(this); AddRef(); return S_OK; }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&m_ref); if (!r) delete this; return r; }
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        Activate* a = new Activate();
        HRESULT hr = a->Initialize();
        if (SUCCEEDED(hr)) hr = a->QueryInterface(riid, ppv);
        a->Release();
        Log(L"Activation demandee, hr=0x%08lx", (unsigned long)hr);
        return hr;
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        if (lock) InterlockedIncrement(&g_locks); else InterlockedDecrement(&g_locks);
        return S_OK;
    }
private:
    LONG m_ref = 1;
};

// ---------------------------------------------------------------------------
extern "C" BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { g_module = h; DisableThreadLibraryCalls(h); }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, LPVOID* ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (clsid != CLSID_FacecamVCam) return CLASS_E_CLASSNOTAVAILABLE;
    Factory* f = new Factory();
    HRESULT hr = f->QueryInterface(riid, ppv);
    f->Release();
    return hr;
}

STDAPI DllCanUnloadNow() { return (g_objects == 0 && g_locks == 0) ? S_OK : S_FALSE; }

static std::wstring ClsidKey() { return std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + kClsidStr; }

STDAPI DllRegisterServer() {
    wchar_t path[MAX_PATH];
    if (!GetModuleFileNameW(g_module, path, MAX_PATH)) return HRESULT_FROM_WIN32(GetLastError());
    std::wstring key = ClsidKey() + L"\\InprocServer32";
    const wchar_t* name = L"Facecam corrig\u00e9e";
    LSTATUS s = RegSetKeyValueW(HKEY_LOCAL_MACHINE, ClsidKey().c_str(), nullptr, REG_SZ, name,
                                (DWORD)((wcslen(name) + 1) * sizeof(wchar_t)));
    if (s == ERROR_SUCCESS)
        s = RegSetKeyValueW(HKEY_LOCAL_MACHINE, key.c_str(), nullptr, REG_SZ, path, (DWORD)((wcslen(path) + 1) * sizeof(wchar_t)));
    const wchar_t* tm = L"Both";
    if (s == ERROR_SUCCESS)
        s = RegSetKeyValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"ThreadingModel", REG_SZ, tm, (DWORD)((wcslen(tm) + 1) * sizeof(wchar_t)));
    return HRESULT_FROM_WIN32(s);
}

STDAPI DllUnregisterServer() {
    LSTATUS s = RegDeleteTreeW(HKEY_LOCAL_MACHINE, ClsidKey().c_str());
    return (s == ERROR_SUCCESS || s == ERROR_FILE_NOT_FOUND) ? S_OK : HRESULT_FROM_WIN32(s);
}
