// vcam.cpp - FacecamVCam.dll : source media « Facecam corrigee », chargee par le service camera de Windows
// (Frame Server, Service local). Elle enveloppe la vraie Facecam fournie par Windows et corrige chaque image par
// la chaine d'images (pipeline.h) avant de la transmettre a l'application (Teams, OBS, Camera...).
// Portage de essai/src/vcam_dll.cpp (adaptation en C++ simple de l'exemple Microsoft « HWMediaSource ») :
// aucune bibliotheque standard C++, aucune exception (/EHs-c- /GR-), allocations par new (std::nothrow).
//
// Tout echec (memoire, verrouillage du tampon, format, commande de la camera, fichier) laisse passer l'image
// telle quelle : le service camera ne doit jamais planter ni se bloquer a cause du module.
//
// Verrous, toujours pris dans cet ordre :  Source::m_cs -> Stream::m_cs  et  Source::m_cs -> g_io -> Correcteur::m_pl.
// - Correcteur::m_pl entoure chaque appel pl_* (le pipeline n'est pas thread-safe) et les champs du Correcteur.
//   Il n'est jamais tenu pendant un Start, Stop ou Shutdown de la source interne, un Sleep, l'attente du
//   minuteur de gel ou un acces fichier. Les commandes de la camera (IKsControl de la source interne) passent
//   par cam_ops a l'interieur des appels pl_*.
// - g_io (processus) serialise les ecritures de etat.json et pixels.txt : l'etat photographie le dernier est
//   ecrit le dernier.
// - Stream::m_cs n'est pas tenu pendant le traitement d'une image.
// Les evenements des flux et de la source sont servis par une seule file serie (m_wq) : les images sont
// traitees une a une.
#include <initguid.h>
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <new>
#include "vcam_decls.h"
#include "demarrage.h"
#include "donnees.h"
#include "journal.h"
#include "pipeline.h"
#include "uvc.h"

#define DELAI_GEL_MS 4000               // sans image apres le demarrage : gel
#define MENAGE_MS 100ULL                // relecture des fichiers et des commandes
#define ETAT_MS 500ULL                  // ecriture de etat.json pendant un flux
#define ECHECS_AVANT_AUTRE 3            // verrouillages rates de suite avant de traiter l'image comme PF_AUTRE

static HMODULE g_module = nullptr;
static volatile LONG g_objects = 0, g_locks = 0;
// GetTickCount64 du dernier Start et du dernier Stop (ou Shutdown) de la source interne (0 : aucun)
static volatile LONG64 g_dernier_start = 0, g_dernier_arret = 0;
// id de la derniere commande executee, pour tout le processus : commande.json n'est jamais modifie par le module,
// une commande n'est executee qu'une fois (cmd_a_executer)
static volatile LONG64 g_derniere_cmd = 0;
static SRWLOCK g_io = SRWLOCK_INIT;

template <class T> static void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

struct Lock {
    CRITICAL_SECTION& cs;
    explicit Lock(CRITICAL_SECTION& c) : cs(c) { EnterCriticalSection(&cs); }
    ~Lock() { LeaveCriticalSection(&cs); }
};

struct VerrouSrw {
    SRWLOCK& l;
    explicit VerrouSrw(SRWLOCK& x) : l(x) { AcquireSRWLockExclusive(&l); }
    ~VerrouSrw() { ReleaseSRWLockExclusive(&l); }
};

// ---------------------------------------------------------------------------
// Formats

// Formats que le module sait corriger : les seuls annonces aux applications.
static bool Uncompressed(const GUID& g) {
    return g == MFVideoFormat_NV12 || g == MFVideoFormat_YUY2 || g == MFVideoFormat_UYVY || g == MFVideoFormat_RGB32;
}

static pixfmt VersPixfmt(const GUID& g) {
    if (g == MFVideoFormat_NV12) return PF_NV12;
    if (g == MFVideoFormat_YUY2) return PF_YUY2;
    if (g == MFVideoFormat_UYVY) return PF_UYVY;
    if (g == MFVideoFormat_RGB32) return PF_RGB32;
    return PF_AUTRE;
}

// Nom court du format : celui du module pour les quatre formats corriges, sinon le FourCC.
static void NomFormat(const GUID& g, char out[8]) {
    static const char* const noms[] = { "NV12", "YUY2", "UYVY", "RGB32" };
    const pixfmt f = VersPixfmt(g);
    if (f != PF_AUTRE) { memcpy(out, noms[f], strlen(noms[f]) + 1); return; }
    for (int i = 0; i < 4; ++i) {
        const char c = (char)((g.Data1 >> (8 * i)) & 0xFF);
        out[i] = (c >= 32 && c < 127) ? c : '?';
    }
    out[4] = 0;
}

// Format d'un flux, tel que choisi par l'application.
struct FormatFlux {
    pixfmt fmt = PF_AUTRE;
    int w = 0, h = 0;
    LONG pas = 0;                       // pas par defaut (MF_MT_DEFAULT_STRIDE), pour un tampon a une dimension
};

static void LitFormat(IMFMediaType* mt, FormatFlux* ff, char* texte, size_t cap) {
    GUID sub = GUID_NULL;
    UINT32 w = 0, h = 0, fn = 0, fd = 0, st = 0, plage = 0;
    char nom[8];
    mt->GetGUID(MF_MT_SUBTYPE, &sub);
    MFGetAttributeSize(mt, MF_MT_FRAME_SIZE, &w, &h);
    MFGetAttributeRatio(mt, MF_MT_FRAME_RATE, &fn, &fd);
    ff->fmt = VersPixfmt(sub);
    ff->w = (int)w;
    ff->h = (int)h;
    LONG pas = 0;
    if (SUCCEEDED(mt->GetUINT32(MF_MT_DEFAULT_STRIDE, &st))) pas = (LONG)st;
    else if (FAILED(MFGetStrideForBitmapInfoHeader(sub.Data1, w, &pas))) pas = 0;
    ff->pas = pas;
    if (w == 0 || h == 0 || w > 16384 || h > 16384) ff->fmt = PF_AUTRE;     // taille absurde : rien n'est touche
    // plage nominale : a verifier sur le PC (la proposition suppose Y sur 0..255)
    const char* p = "inconnue";
    if (SUCCEEDED(mt->GetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, &plage)))
        p = plage == (UINT32)MFNominalRange_0_255 ? "0-255" : plage == (UINT32)MFNominalRange_16_235 ? "16-235" : "autre";
    NomFormat(sub, nom);
    snprintf(texte, cap, "%s %ux%u %.2f i/s, plage %s%s", nom, w, h, fd ? (double)fn / fd : 0.0, p,
             ff->fmt == PF_AUTRE ? ", non corrige" : "");
}

// Octets lus ou ecrits par ligne, et lignes a partir de scan0 (NV12 : plan Y puis plan UV), par la chaine.
static long long OctetsParLigne(pixfmt f, int w) {
    return f == PF_NV12 ? (long long)w : f == PF_RGB32 ? 4LL * w : 2LL * w;
}
static long long Lignes(pixfmt f, int h, int luma) {
    return f == PF_NV12 ? (long long)luma + (h + 1) / 2 : (long long)h;
}

// Les lignes touchees tiennent dans le tampon [debut, debut + len).
static bool DansTampon(const BYTE* debut, DWORD len, const BYTE* scan0, LONG pitch, long long octets, long long lignes) {
    if (!debut || !scan0 || !pitch || octets <= 0 || lignes <= 0) return false;
    const long long ap = pitch < 0 ? -(long long)pitch : (long long)pitch;
    if (ap < octets) return false;
    const long long o0 = (long long)((INT_PTR)scan0 - (INT_PTR)debut);
    const long long o1 = o0 + (lignes - 1) * (long long)pitch;
    const long long bas = o0 < o1 ? o0 : o1, haut = (o0 > o1 ? o0 : o1) + octets;
    return bas >= 0 && haut <= (long long)len;
}

// Tampon d'une image verrouille comme dans l'essai : IMF2DBuffer2::Lock2DSize, puis IMF2DBuffer::Lock2D, puis
// IMFMediaBuffer::Lock. Le plan Y d'un NV12 peut avoir plus de lignes que l'image (alignement) : lu dans le tampon.
class Tampon {
public:
    Tampon() {}
    ~Tampon() { Deverrouille(); SafeRelease(m_b2); SafeRelease(m_b1); SafeRelease(m_buf); }
    Tampon(const Tampon&) = delete;
    Tampon& operator=(const Tampon&) = delete;

    bool Verrouille(IMFSample* s, const FormatFlux& ff, frame* f) {
        DWORD n = 0;
        if (FAILED(s->GetBufferCount(&n)) || n == 0) return false;
        HRESULT hr = n == 1 ? s->GetBufferByIndex(0, &m_buf) : s->ConvertToContiguousBuffer(&m_buf);
        if (FAILED(hr) || !m_buf) return false;
        const long long octets = OctetsParLigne(ff.fmt, ff.w);
        BYTE* scan0 = nullptr;
        LONG pitch = 0;
        int luma = ff.h;
        if (SUCCEEDED(m_buf->QueryInterface(IID_IMF2DBuffer2, (void**)&m_b2))) {
            BYTE* debut = nullptr;
            DWORD len = 0;
            if (SUCCEEDED(m_b2->Lock2DSize(MF2DBuffer_LockFlags_ReadWrite, &scan0, &pitch, &debut, &len))) {
                m_mode = M2D2;
                m_genre = "2D2";
                if (ff.fmt == PF_NV12 && pitch) {
                    const DWORD ap = (DWORD)(pitch < 0 ? -pitch : pitch);
                    const DWORD lignes = len / ap;
                    luma = lignes > 0x3FFFFFFFUL ? ff.h : (int)(lignes * 2 / 3);
                    if (luma < ff.h) luma = ff.h;
                }
                if (!DansTampon(debut, len, scan0, pitch, octets, Lignes(ff.fmt, ff.h, luma))) return Echec();
            }
        }
        if (m_mode == AUCUN && SUCCEEDED(m_buf->QueryInterface(IID_IMF2DBuffer, (void**)&m_b1))) {
            if (SUCCEEDED(m_b1->Lock2D(&scan0, &pitch))) {
                m_mode = M2D;
                m_genre = "2D";
                const long long ap = pitch < 0 ? -(long long)pitch : (long long)pitch;
                if (ap < octets) return Echec();
            }
        }
        if (m_mode == AUCUN) {
            BYTE* base = nullptr;
            DWORD capacite = 0, cur = 0;
            if (SUCCEEDED(m_buf->Lock(&base, &capacite, &cur))) {
                m_mode = M1D;
                m_genre = "1D";
                pitch = ff.pas;
                scan0 = base;
                // de bas en haut (pas negatif) : la premiere ligne est a la fin du tampon
                if (pitch < 0 && base) scan0 = base + (size_t)(ff.h - 1) * (size_t)(-(long long)pitch);
                if (!DansTampon(base, cur, scan0, pitch, octets, Lignes(ff.fmt, ff.h, ff.h))) return Echec();
            }
        }
        if (m_mode == AUCUN || !scan0 || !pitch) return Echec();
        IMFDXGIBuffer* dx = nullptr;
        m_gpu = SUCCEEDED(m_buf->QueryInterface(IID_IMFDXGIBuffer, (void**)&dx));
        SafeRelease(dx);
        f->fmt = ff.fmt;
        f->scan0 = scan0;
        f->pitch = pitch;
        f->w = ff.w;
        f->h = ff.h;
        f->luma_rows = luma;
        return true;
    }

    void Deverrouille() {
        if (m_mode == M2D2) m_b2->Unlock2D();
        else if (m_mode == M2D) m_b1->Unlock2D();
        else if (m_mode == M1D) m_buf->Unlock();
        m_mode = AUCUN;
    }

    const char* Genre() const { return m_genre; }
    bool Gpu() const { return m_gpu; }

private:
    bool Echec() { Deverrouille(); return false; }

    enum Mode { AUCUN, M2D2, M2D, M1D };
    IMFMediaBuffer* m_buf = nullptr;
    IMF2DBuffer2* m_b2 = nullptr;
    IMF2DBuffer* m_b1 = nullptr;
    Mode m_mode = AUCUN;
    const char* m_genre = "aucun";
    bool m_gpu = false;
};

// ---------------------------------------------------------------------------
// Start et Stop de la source interne : au moins DM_ECART_MS entre deux Start, ou un Stop et le Start suivant,
// y compris un Start de la source deja demarree (changement de format) : la Facecam gele quand on la redemarre vite.

static void NoteStart() { InterlockedExchange64(&g_dernier_start, (LONG64)GetTickCount64()); }
static void NoteArret() { InterlockedExchange64(&g_dernier_arret, (LONG64)GetTickCount64()); }

// Sleep du reste de l'ecart, hors de tout verrou. deja : la source interne est deja demarree.
static void AttendEcart(bool deja) {
    const ULONGLONG ds = (ULONGLONG)InterlockedCompareExchange64(&g_dernier_start, 0, 0);
    const ULONGLONG da = (ULONGLONG)InterlockedCompareExchange64(&g_dernier_arret, 0, 0);
    const ULONGLONG dernier = ds > da ? ds : da;
    const ULONGLONG maintenant = GetTickCount64();
    const unsigned long reste = dm_attente(maintenant, dernier);
    if (!reste) return;
    jr_ecrire("module", "démarrage retardé de %lu ms (%s précédent il y a %llu ms%s)", reste,
              ds > da ? "démarrage" : "arrêt", (unsigned long long)(maintenant >= dernier ? maintenant - dernier : 0),
              deja ? ", source déjà démarrée" : "");
    Sleep(reste);
}

// Meme objet COM (comparaison des IUnknown).
static bool MemeObjet(IUnknown* a, IUnknown* b) {
    if (!a || !b) return false;
    if (a == b) return true;
    IUnknown* ua = nullptr; IUnknown* ub = nullptr;
    bool meme = false;
    if (SUCCEEDED(a->QueryInterface(IID_IUnknown, (void**)&ua)) && SUCCEEDED(b->QueryInterface(IID_IUnknown, (void**)&ub)))
        meme = ua == ub;
    SafeRelease(ua); SafeRelease(ub);
    return meme;
}

static const char* NomEvenementFlux(MediaEventType met) {
    return met == MENewStream ? "MENewStream" : met == MEUpdatedStream ? "MEUpdatedStream" : "autre";
}

static void SignaleGel() {
    HANDLE h = RegisterEventSourceW(nullptr, L"DriverFacecam");
    if (!h) {
        jr_ecrire("module", "événement de gel : source « DriverFacecam » inaccessible (erreur %lu)", GetLastError());
        return;
    }
    const wchar_t* msg = L"Facecam gel\u00e9e : aucune image 4 s apr\u00e8s le d\u00e9marrage";
    const BOOL ok = ReportEventW(h, EVENTLOG_ERROR_TYPE, 0, 1, nullptr, 1, 0, &msg, nullptr);
    const DWORD e = ok ? 0 : GetLastError();
    DeregisterEventSource(h);
    if (!ok) jr_ecrire("module", "événement de gel : ReportEventW impossible (erreur %lu)", e);
}

static const char* NomCommande(cmd_type t) {
    return t == CMD_PROPOSER ? "proposer" : t == CMD_ANNULER ? "annuler" : t == CMD_ETALONNER ? "étalonner" : "aucune";
}
static const char* NomEtatOp(op_etat e) {
    return e == OP_EN_COURS ? "en cours" : e == OP_FINI ? "fini" : "échec";
}

static bool MemesReglages(const reglages& a, const reglages& b) {
    return a.image_gardee == b.image_gardee && a.lissage == b.lissage && a.masquage == b.masquage && a.ips == b.ips
        && (!a.image_gardee || (a.image.auto_bb == b.image.auto_bb && a.image.kelvin == b.image.kelvin
                                && a.image.luminosite == b.image.luminosite && a.image.contraste == b.image.contraste
                                && a.image.teinte == b.image.teinte));
}

// ---------------------------------------------------------------------------
// Correcteur : chaine d'images d'une source, partagee par la source et ses flux (compte de references).
// Seul le premier flux choisi au demarrage est corrige.

// Ce qu'un passage d'image transmet de Avant (avant l'envoi a l'application) a Apres (apres l'envoi).
struct Passage {
    bool valide = false;                // le flux etait actif
    bool image = false;                 // pl_image a ete appele
    bool change = false;                // pl_image a signale un changement d'operation
    bool degel = false;                 // premiere image apres un gel declare
    LONG gen = 0;
    ULONGLONG t = 0;
    double ms = 0;
    const char* genre = "";
    bool gpu = false;
    long pas = 0;
    int luma = 0;
    bool verrouille = false;
};

// Notes du journal preparees sous le verrou du pipeline, ecrites apres.
struct Notes {
    char op[320] = "";
    char zoom[96] = "";
};

class Correcteur final {
public:
    static Correcteur* Cree() {
        Correcteur* c = new (std::nothrow) Correcteur();
        if (!c) {
            jr_ecrire("module", "mémoire insuffisante : images transmises sans correction");
            return nullptr;
        }
        c->m_p = pl_new();
        if (!c->m_p) jr_ecrire("module", "mémoire insuffisante pour la chaîne d'images : images transmises sans correction");
        return c;
    }
    Correcteur(const Correcteur&) = delete;
    Correcteur& operator=(const Correcteur&) = delete;

    void AddRef() { InterlockedIncrement(&m_ref); }
    void Release() { if (InterlockedDecrement(&m_ref) == 0) delete this; }

    // Nouveau flux, appele par Source::Start avant le Start interne (aucune image ne peut arriver avant).
    // ks : IKsControl de la source interne (reference cedee au correcteur), NULL accepte.
    void Debut(IKsControl* ks) {
        Desarme();
        IKsControl* ancien = nullptr;
        {
            VerrouSrw v(m_pl);
            ancien = m_ks;
            m_ks = ks;
            uvc_cam_ops(m_ks, &m_cam);
            const ULONGLONG t = GetTickCount64();
            pl_debut(m_p, &m_cam, t);
            m_actif = true;
            m_gen++;
            m_t_debut = t;
            m_menage_fait = false;
            m_t_menage = m_t_etat = 0;
            m_etat_ecrit = false;
            m_gel = 0;
            m_images = 0;
            m_ms_total = 0;
            m_ms_n = 0;
            m_echecs_suite = 0;
            m_zoom_note = false;
            m_cmd_recue = false;
            InterlockedExchange(&m_recues, 0);
            InterlockedExchange(&m_arme, 0);
        }
        if (ancien) ancien->Release();
    }

    // Premiere demande d'image du flux corrige (Stream::RequestSample, hors verrou du flux) : arme le
    // minuteur de gel. Avant cette demande, une source demarree n'est pas gelee. Un Fin concurrent laisse au
    // pire un minuteur dont VerifieGel trouve le flux inactif.
    void Demande() {
        if (InterlockedCompareExchange(&m_arme, 1, 0) != 0) return;
        {
            VerrouSrw v(m_pl);
            if (!m_actif) return;
        }
        ArmeGel();
    }

    // Minuteur unique de 4 s apres la premiere demande d'image du flux (jamais sous g_io ni m_pl).
    void ArmeGel() {
        HANDLE h = nullptr;
        if (!CreateTimerQueueTimer(&h, nullptr, SurGel, this, DELAI_GEL_MS, 0, WT_EXECUTEONLYONCE)) {
            jr_ecrire("module", "minuteur de gel impossible (erreur %lu)", GetLastError());
            return;
        }
        HANDLE ancien = (HANDLE)InterlockedExchangePointer(&m_minuteur, h);
        if (ancien) DeleteTimerQueueTimer(nullptr, ancien, INVALID_HANDLE_VALUE);
    }

    // Fin du flux (Stop, Shutdown, arret de la camera, Start interne en echec). Sans effet hors flux.
    void Fin(const char* pourquoi) {
        Desarme();
        etat e;
        Notes n;
        bool fini = false;
        long long images = 0;
        double ms = 0, duree = 0;
        {
            VerrouSrw io(g_io);
            {
                VerrouSrw v(m_pl);
                if (m_actif) {
                    fini = true;
                    m_actif = false;
                    pl_fin(m_p);
                    Photo(&e, &n);
                    e.flux = 0;
                    images = m_images;
                    ms = m_ms_n ? m_ms_total / (double)m_ms_n : 0.0;
                    duree = (double)(GetTickCount64() - m_t_debut) / 1000.0;
                }
            }
            if (fini) df_ecrire_etat(&e);
        }
        if (!fini) return;
        if (n.op[0]) jr_ecrire("module", "%s", n.op);
        if (images == 0) jr_ecrire("module", "arrêt (%s) : aucune image reçue en %.1f s", pourquoi, duree);
        else jr_ecrire("module", "arrêt (%s) : %lld images en %.1f s, %.2f ms par image en moyenne", pourquoi, images,
                       duree, ms);
    }

    // Avant l'envoi de l'image a l'application : relecture des fichiers, commande, correction de l'image.
    void Avant(IMFSample* s, const FormatFlux& ff, Passage* ps) {
        const ULONGLONG t = GetTickCount64();
        bool menage = false;
        unsigned long long mt_r = 0, mt_p = 0, mt_c = 0;
        {
            VerrouSrw v(m_pl);
            if (!m_actif) return;
            InterlockedIncrement(&m_recues);    // seulement les images du flux en cours
            ps->valide = true;
            ps->gen = m_gen;
            ps->t = t;
            menage = !m_menage_fait || t - m_t_menage >= MENAGE_MS;
            if (menage) {
                m_menage_fait = true;
                m_t_menage = t;
            }
            mt_r = m_mt_reglages;
            mt_p = m_mt_pixels;
            mt_c = m_mt_commande;
            if (m_gel) {
                m_gel = 0;
                ps->degel = true;
            }
        }
        if (menage) Menage(ps->gen, t, mt_r, mt_p, mt_c);
        Traite(s, ff, ps);
    }

    // Apres l'envoi : etat.json (toutes les 500 ms et des qu'une operation change), pixels etalonnes, journal.
    void Apres(const Passage& ps) {
        if (!ps.valide) return;
        etat e;
        Notes n;
        defect px[PX_MAX];
        int npx = -1;
        bool ecrire = false, premiere = false, degel = false;
        double depuis = 0;
        {
            VerrouSrw io(g_io);
            {
                VerrouSrw v(m_pl);
                if (!m_actif || m_gen != ps.gen) return;
                if (ps.image) {
                    m_ms_total += ps.ms;
                    m_ms_n++;
                    m_images++;
                    premiere = m_images == 1;
                    depuis = (double)(ps.t - m_t_debut) / 1000.0;
                    NoteZoom(&n);
                }
                degel = ps.degel;
                ecrire = ps.change || m_cmd_recue || degel || !m_etat_ecrit || ps.t - m_t_etat >= ETAT_MS;
                m_cmd_recue = false;
                if (ecrire) {
                    m_t_etat = ps.t;
                    m_etat_ecrit = true;
                    Photo(&e, &n);
                }
                npx = pl_prendre_pixels(m_p, px, PX_MAX);
            }
            if (ecrire) df_ecrire_etat(&e);
            if (npx >= 0) {
                const int rc = df_ecrire_pixels(px, npx);
                const unsigned long long mt = df_mtime(L"pixels.txt");
                if (rc == 0) {
                    VerrouSrw v(m_pl);
                    if (m_gen == ps.gen) m_mt_pixels = mt;      // pas de relecture de notre propre ecriture
                }
                if (rc != 0) jr_ecrire("module", "étalonnage : écriture de pixels.txt impossible (%d points)", npx);
                else jr_ecrire("module", "étalonnage : %d points enregistrés dans pixels.txt", npx);
            }
        }
        if (premiere && ps.verrouille)
            jr_ecrire("module", "première image après %.2f s : tampon %s%s, pas %ld, lignes Y %d", depuis, ps.genre,
                      ps.gpu ? " (GPU)" : "", ps.pas, ps.luma);
        else if (premiere)
            jr_ecrire("module", "première image après %.2f s : %s, image transmise sans correction", depuis, ps.genre);
        if (degel) jr_ecrire("module", "images reçues après le gel");
        if (n.zoom[0]) jr_ecrire("module", "%s", n.zoom);
        if (n.op[0]) jr_ecrire("module", "%s", n.op);
    }

private:
    Correcteur() {
        InitializeSRWLock(&m_pl);
        LARGE_INTEGER q;
        m_freq = QueryPerformanceFrequency(&q) && q.QuadPart > 0 ? (double)q.QuadPart : 1e7;
        uvc_cam_ops(nullptr, &m_cam);
        rg_defauts(&m_rg);
        InterlockedIncrement(&g_objects);
    }
    ~Correcteur() {
        Desarme();
        pl_free(m_p);
        SafeRelease(m_ks);
        InterlockedDecrement(&g_objects);
    }

    // Supprime le minuteur de gel, en attendant la fin de son rappel s'il est en cours (le rappel ne prend que
    // g_io et m_pl : ne jamais appeler Desarme en tenant l'un d'eux).
    void Desarme() {
        HANDLE h = (HANDLE)InterlockedExchangePointer(&m_minuteur, nullptr);
        if (h) DeleteTimerQueueTimer(nullptr, h, INVALID_HANDLE_VALUE);
    }

    static void CALLBACK SurGel(PVOID ctx, BOOLEAN) { static_cast<Correcteur*>(ctx)->VerifieGel(); }

    void VerifieGel() {
        if (InterlockedCompareExchange(&m_recues, 0, 0) != 0) return;
        etat e;
        Notes n;
        bool gel = false;
        {
            VerrouSrw io(g_io);
            {
                VerrouSrw v(m_pl);
                if (m_actif && InterlockedCompareExchange(&m_recues, 0, 0) == 0) {
                    gel = true;
                    m_gel = 1;
                    Photo(&e, &n);
                    m_t_etat = GetTickCount64();
                    m_etat_ecrit = true;
                }
            }
            if (gel) df_ecrire_etat(&e);
        }
        if (!gel) return;
        SignaleGel();
        jr_ecrire("module", "Facecam gelée : aucune image 4 s après le démarrage");
        if (n.op[0]) jr_ecrire("module", "%s", n.op);
    }

    // Etat courant (sous m_pl) ; note au journal tout changement d'operation.
    void Photo(etat* e, Notes* n) {
        pl_etat(m_p, e);
        if (!m_p) {                     // sans chaine d'images : etat minimal
            e->flux = m_actif ? 1 : 0;
            e->images = m_images;
        }
        e->maj = df_unix_ms();
        e->ms_image = m_ms_n ? m_ms_total / (double)m_ms_n : 0.0;
        e->gel = m_gel;
        if (e->op.type != CMD_AUCUNE
            && (e->op.id != m_op_id || e->op.type != m_op_type || e->op.etat != m_op_etat)) {
            m_op_id = e->op.id;
            m_op_type = e->op.type;
            m_op_etat = e->op.etat;
            snprintf(n->op, sizeof n->op, "opération %s (id %lld) : %s, %s", NomCommande(e->op.type), e->op.id,
                     NomEtatOp(e->op.etat), e->op.message);
        }
    }

    // Zoom lu (ou dernier zoom connu) au journal, une fois par flux (sous m_pl).
    void NoteZoom(Notes* n) {
        if (m_zoom_note || !m_p) return;
        etat e;
        if (pl_zoom_lu(m_p)) {
            pl_etat(m_p, &e);
            snprintf(n->zoom, sizeof n->zoom, "zoom lu : %d", e.zoom);
            m_zoom_note = true;
        } else if (m_images >= 3) {
            pl_etat(m_p, &e);
            snprintf(n->zoom, sizeof n->zoom, "zoom illisible : dernier zoom connu %d", e.zoom);
            m_zoom_note = true;
        }
    }

    // Relecture de reglages.json, pixels.txt et commande.json si leur date a change (fichiers hors verrou). La
    // commande n'est executee que si elle est nouvelle et recente (cmd_a_executer) ; le fichier n'est pas modifie.
    void Menage(LONG gen, ULONGLONG t, unsigned long long mt_r0, unsigned long long mt_p0, unsigned long long mt_c0) {
        const unsigned long long mt_r = df_mtime(L"reglages.json"), mt_p = df_mtime(L"pixels.txt");
        const unsigned long long mt_c = df_mtime(L"commande.json");
        const bool lire_r = mt_r != mt_r0, lire_p = mt_p != mt_p0, lire_c = mt_c != 0 && mt_c != mt_c0;
        reglages r;
        rg_defauts(&r);
        defect d[PX_MAX];
        int n = 0;
        commande c;
        c.id = 0;
        c.type = CMD_AUCUNE;
        // lecture impossible d'un fichier present (partage refuse...) : date non retenue, nouvel essai 100 ms
        // plus tard ; un fichier absent ou un JSON invalide donne les valeurs par defaut
        const bool echec_r = lire_r && df_lire_reglages(&r) != 0;
        if (lire_p) n = df_lire_pixels(d, PX_MAX);
        const bool echec_p = lire_p && n < 0 && mt_p != 0;
        const long long derniere = (long long)InterlockedCompareExchange64(&g_derniere_cmd, 0, 0);
        const int a_cmd = lire_c ? df_prendre_commande(&c, derniere) : 0;    // -1 : illisible, relu 100 ms plus tard
        bool note_r = false, perdue = false, executee = false, note_echec_r = false, note_echec_p = false;
        {
            VerrouSrw v(m_pl);
            if (!m_actif || m_gen != gen) {
                perdue = a_cmd == 1;            // date non retenue : le flux suivant la relira, si elle est recente
            } else {
                if (echec_r) {
                    note_echec_r = !m_echec_r;
                    m_echec_r = true;
                } else if (lire_r) {
                    m_echec_r = false;
                    m_mt_reglages = mt_r;
                    note_r = !m_rg_lus || !MemesReglages(m_rg, r);
                    m_rg = r;
                    m_rg_lus = true;
                    pl_reglages(m_p, &r, &m_cam);
                }
                if (echec_p) {
                    note_echec_p = !m_echec_p;
                    m_echec_p = true;
                } else if (lire_p) {
                    m_echec_p = false;
                    m_mt_pixels = mt_p;
                    pl_defauts(m_p, d, n < 0 ? 0 : n);
                }
                if (lire_c && a_cmd >= 0) m_mt_commande = mt_c;
                if (a_cmd == 1 && InterlockedCompareExchange64(&g_derniere_cmd, (LONG64)c.id, (LONG64)derniere)
                                      == (LONG64)derniere) {
                    pl_commande(m_p, &c, &m_cam, t);
                    m_cmd_recue = true;
                    executee = true;
                }
            }
        }
        if (note_r) {
            if (r.image_gardee)
                jr_ecrire("module", "réglages rechargés : lissage %d, masquage %s, %d i/s, image gardée (balance %s, "
                          "%d K, teinte %d, luminosité %d, contraste %d)", r.lissage, r.masquage ? "actif" : "coupé",
                          r.ips, r.image.auto_bb ? "auto" : "manuelle", r.image.kelvin, r.image.teinte,
                          r.image.luminosite, r.image.contraste);
            else
                jr_ecrire("module", "réglages rechargés : lissage %d, masquage %s, %d i/s, image non gardée", r.lissage,
                          r.masquage ? "actif" : "coupé", r.ips);
        }
        if (note_echec_r) jr_ecrire("module", "reglages.json présent mais illisible : nouvel essai toutes les 100 ms");
        if (note_echec_p) jr_ecrire("module", "pixels.txt présent mais illisible : nouvel essai toutes les 100 ms");
        if (lire_p && !echec_p) {
            if (n < 0) jr_ecrire("module", "pixels.txt absent : aucun pixel chaud masqué");
            else jr_ecrire("module", "pixels chauds rechargés : %d points", n);
        }
        if (executee) jr_ecrire("module", "commande reçue : %s (id %lld)", NomCommande(c.type), c.id);
        else if (perdue) jr_ecrire("module", "commande %s (id %lld) non exécutée : flux arrêté", NomCommande(c.type), c.id);
    }

    // Verrouille le tampon, appelle pl_image, deverrouille. Un format inconnu passe en PF_AUTRE (aucun pixel
    // touche, mais la camera est lue et reglee) ; un verrouillage rate laisse l'image telle quelle, et apres
    // ECHECS_AVANT_AUTRE echecs de suite l'image est traitee comme PF_AUTRE (operations closes, pas de blocage).
    void Traite(IMFSample* s, const FormatFlux& ff, Passage* ps) {
        LARGE_INTEGER q0, q1;
        QueryPerformanceCounter(&q0);
        frame f;
        memset(&f, 0, sizeof f);
        f.fmt = PF_AUTRE;
        f.w = ff.w;
        f.h = ff.h;
        f.luma_rows = ff.h;
        bool echec = false;
        {
            Tampon tb;
            ps->genre = ff.fmt == PF_AUTRE ? "format non corrigé" : "sans chaîne d'images";
            if (ff.fmt != PF_AUTRE && m_p) {
                ps->verrouille = tb.Verrouille(s, ff, &f);
                echec = !ps->verrouille;
                ps->genre = ps->verrouille ? tb.Genre() : "tampon non verrouillé";
                ps->gpu = tb.Gpu();
            }
            ps->pas = (long)f.pitch;
            ps->luma = f.luma_rows;
            VerrouSrw v(m_pl);
            if (m_actif && m_gen == ps->gen) {
                if (echec && ++m_echecs_suite < ECHECS_AVANT_AUTRE) {
                    // image transmise telle quelle
                } else {
                    if (!echec) m_echecs_suite = 0;
                    ps->change = pl_image(m_p, &f, &m_cam, ps->t) != 0;
                    ps->image = true;
                }
            }
        }   // tampon deverrouille ici, verrou du pipeline rendu avant
        QueryPerformanceCounter(&q1);
        ps->ms = (double)(q1.QuadPart - q0.QuadPart) * 1000.0 / m_freq;
    }

    LONG m_ref = 1;
    SRWLOCK m_pl;                       // verrou du pipeline et des champs suivants
    pipeline* m_p = nullptr;            // NULL (memoire insuffisante) : images transmises sans correction
    IKsControl* m_ks = nullptr;         // IKsControl de la source interne
    cam_ops m_cam;
    bool m_actif = false;               // entre Debut et Fin
    LONG m_gen = 0;                     // numero du flux
    ULONGLONG m_t_debut = 0, m_t_menage = 0, m_t_etat = 0;
    bool m_menage_fait = false, m_etat_ecrit = false;
    unsigned long long m_mt_reglages = ~0ULL, m_mt_pixels = ~0ULL;     // ~0 : jamais lus
    unsigned long long m_mt_commande = 0;   // date de commande.json deja lue (0 : aucune)
    reglages m_rg;
    bool m_rg_lus = false;
    int m_gel = 0;
    long long m_images = 0;
    double m_ms_total = 0, m_freq = 1e7;
    long long m_ms_n = 0;
    int m_echecs_suite = 0;
    bool m_zoom_note = false, m_cmd_recue = false;
    bool m_echec_r = false, m_echec_p = false;  // lecture en echec deja notee au journal
    long long m_op_id = 0;              // derniere operation notee au journal
    cmd_type m_op_type = CMD_AUCUNE;
    op_etat m_op_etat = OP_EN_COURS;
    volatile LONG m_recues = 0;         // images arrivees depuis Debut (lu par le minuteur sans verrou)
    volatile LONG m_arme = 0;           // minuteur de gel arme dans ce flux (premiere demande d'image)
    PVOID volatile m_minuteur = nullptr;
};

// ---------------------------------------------------------------------------
// Rappel asynchrone qui garde une reference forte sur son proprietaire.
// Le proprietaire libere le rappel a l'arret, ce qui casse le cycle.
template <class T>
class AsyncCallback final : public IMFAsyncCallback {
public:
    typedef void (T::*Fn)(IMFAsyncResult*);
    AsyncCallback(T* owner, Fn fn, DWORD queue) : m_owner(owner), m_fn(fn), m_queue(queue) { m_owner->AddRef(); }
    ~AsyncCallback() { m_owner->Release(); }
    AsyncCallback(const AsyncCallback&) = delete;
    AsyncCallback& operator=(const AsyncCallback&) = delete;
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

// ---------------------------------------------------------------------------
class Stream final : public IMFMediaStream2 {
public:
    explicit Stream(Correcteur* c) : m_corr(c) {
        if (m_corr) m_corr->AddRef();
        InitializeCriticalSection(&m_cs);
        InterlockedIncrement(&g_objects);
    }
    ~Stream() {
        if (m_corr) m_corr->Release();
        DeleteCriticalSection(&m_cs);
        InterlockedDecrement(&g_objects);
    }
    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;

    HRESULT Initialize(IMFMediaSource* parent, IMFStreamDescriptor* sd, DWORD queue) {
        m_parent = parent; m_parent->AddRef();
        m_sd = sd; m_sd->AddRef();
        HRESULT hr = MFCreateEventQueue(&m_queue);
        if (FAILED(hr)) return hr;
        m_sd->GetStreamIdentifier(&m_id);
        m_cb = new (std::nothrow) AsyncCallback<Stream>(this, &Stream::OnEvent, queue);
        return m_cb ? S_OK : E_OUTOFMEMORY;
    }
    DWORD Id() const { return m_id; }

    // Format choisi au demarrage ; ff NULL : flux transmis sans correction.
    void Configure(const FormatFlux* ff) {
        Lock l(m_cs);
        m_corrige = ff != nullptr;
        if (ff) m_ff = *ff;
    }

    // Flux interne annonce par la source interne a un demarrage (MENewStream ou MEUpdatedStream). Deja suivi,
    // avec une demande d'evenement en attente (Start de la source deja demarree) : rien a faire, la demande en
    // cours continue de servir ; un second BeginGetEvent echoue (MF_E_MULTIPLE_SUBSCRIBERS, journal du PC).
    // Sinon le flux interne est suivi (premier demarrage, flux interne neuf, ou boucle arretee par une erreur).
    // Si BeginGetEvent repond qu'une demande est deja en attente, ou echoue, le flux interne deja suivi est garde :
    // la boucle en cours n'est jamais cassee. suivi : ce qui a ete fait, pour le journal.
    HRESULT SetMediaStream(IMFMediaStream* dev, const char** suivi) {
        Lock l(m_cs);
        if (m_shutdown) return MF_E_SHUTDOWN;
        const bool meme = MemeObjet(dev, m_dev);
        if (!dm_abonner(meme, m_abonne)) { *suivi = "flux interne déjà suivi"; return S_OK; }
        IMFMediaStream* cible = meme ? m_dev : dev;
        const HRESULT hr = cible->BeginGetEvent(m_cb, cible);
        if (m_dev && (hr == MF_E_MULTIPLE_SUBSCRIBERS || hr == MF_E_MULTIPLE_BEGIN)) {
            m_abonne = true;                // notre demande, toujours en attente
            *suivi = "demande d'événement déjà en attente, flux interne suivi gardé";
            return S_OK;
        }
        if (FAILED(hr) && m_dev) {
            if (meme) m_abonne = false;
            *suivi = "suivi impossible";
            return hr;
        }
        *suivi = !m_dev ? "flux interne suivi" : meme ? "flux interne suivi de nouveau" : "flux interne remplacé";
        if (!meme) { SafeRelease(m_dev); m_dev = dev; m_dev->AddRef(); }
        m_abonne = SUCCEEDED(hr);
        return hr;
    }

    // Start reussi : flux choisi ou non (MENewStream ou MEUpdatedStream a la prochaine annonce).
    void Choix(bool choisi) { Lock l(m_cs); dm_choix(&m_annonce, choisi ? 1 : 0); }
    // Evenement a annoncer a l'application pour ce demarrage du flux.
    MediaEventType Annonce() { Lock l(m_cs); return dm_mise_a_jour(&m_annonce) ? MEUpdatedStream : MENewStream; }

    HRESULT Shutdown() {
        Correcteur* c = nullptr;
        {
            Lock l(m_cs);
            m_shutdown = true;
            if (m_queue) { m_queue->Shutdown(); SafeRelease(m_queue); }
            SafeRelease(m_dev); SafeRelease(m_sd); SafeRelease(m_parent);
            SafeRelease(m_cb);
            c = m_corr;
            m_corr = nullptr;
        }
        if (c) c->Release();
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
        Correcteur* c = nullptr;
        HRESULT hr;
        {
            Lock l(m_cs); if (!m_dev) return MF_E_SHUTDOWN;
            if (m_corrige && m_corr && !m_shutdown) { c = m_corr; c->AddRef(); }
            hr = m_dev->RequestSample(token);
        }
        // premiere demande du flux corrige : minuteur de gel arme, hors du verrou du flux
        if (c) { if (SUCCEEDED(hr)) c->Demande(); c->Release(); }
        return hr;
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
                    // correction hors du verrou du flux, puis envoi a l'application, puis ecritures
                    Correcteur* c = nullptr;
                    FormatFlux ff;
                    {
                        Lock l(m_cs);
                        if (m_corrige && m_corr && !m_shutdown) { c = m_corr; c->AddRef(); ff = m_ff; }
                    }
                    Passage ps;
                    if (c) c->Avant(s, ff, &ps);
                    {
                        Lock l(m_cs);
                        if (m_queue) hr = m_queue->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, s);
                    }
                    if (c) { c->Apres(ps); c->Release(); }
                    s->Release();
                    forward = false;
                }
            }
            PropVariantClear(&v);
        }
        IMFMediaSource* parent = nullptr;
        bool perime = false;
        {
            Lock l(m_cs);
            // Demande terminee sur un flux interne remplace depuis (etat passe a BeginGetEvent : le flux interne) :
            // sa boucle s'arrete et ses evenements (hors images, deja transmises) ne concernent plus le flux en cours.
            perime = st && m_dev && st != static_cast<IUnknown*>(m_dev);
            if (!perime) m_abonne = false;
            if (!m_shutdown && m_queue) {
                if (perime) {
                    // rien : journal ci-dessous
                } else if (FAILED(hr) || met == MEError) {
                    parent = m_parent; if (parent) parent->AddRef();
                    if (met == MEError && ev) m_queue->QueueEvent(ev);
                } else {
                    if (forward && ev) m_queue->QueueEvent(ev);
                    if (ms) m_abonne = SUCCEEDED(ms->BeginGetEvent(m_cb, m_dev));
                }
            }
        }
        if (perime && forward)
            jr_ecrire("module", "[flux %lu] flux interne remplacé : événement met=%d hr=0x%08lx ignoré", (unsigned long)m_id,
                      (int)met, (unsigned long)hr);
        if (parent) {
            jr_ecrire("module", "[flux %lu] erreur événement met=%d hr=0x%08lx", (unsigned long)m_id, (int)met,
                      (unsigned long)hr);
            if (FAILED(hr)) parent->QueueEvent(MEError, GUID_NULL, hr, nullptr);
            parent->Release();
        }
        SafeRelease(ev); SafeRelease(ms); SafeRelease(st);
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
    Correcteur* m_corr = nullptr;
    bool m_corrige = false;
    FormatFlux m_ff;
    bool m_abonne = false;              // demande d'evenement en attente sur m_dev
    dm_flux m_annonce = DM_FLUX_INIT;   // annonce a l'application (MENewStream, puis MEUpdatedStream)
};

// ---------------------------------------------------------------------------
class Source final : public IMFMediaSourceEx, public IMFGetService, public IKsControl, public IMFSampleAllocatorControl {
    enum class State { Invalid, Stopped, Started, Shutdown };
public:
    Source() { InitializeCriticalSection(&m_cs); InterlockedIncrement(&g_objects); }
    ~Source() {
        if (m_wq) MFUnlockWorkQueue(m_wq);
        SafeRelease(m_pd);
        SafeRelease(m_dev);
        if (m_corr) m_corr->Release();
        free(m_streams);
        DeleteCriticalSection(&m_cs); InterlockedDecrement(&g_objects);
    }
    Source(const Source&) = delete;
    Source& operator=(const Source&) = delete;

    HRESULT Initialize(IMFAttributes* activateAttrs, IMFMediaSource* dev) {
        Lock l(m_cs);
        m_dev = dev; m_dev->AddRef();
        m_corr = Correcteur::Cree();                        // NULL : images transmises sans correction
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
        if (SUCCEEDED(hr)) {
            // images/s lues a la creation de la source : le changement vaut a la prochaine ouverture de la camera.
            // reglages.json absent, illisible ou invalide : 60 (valeur par defaut).
            reglages r;
            rg_defauts(&r);
            if (df_lire_reglages(&r) != 0) rg_defauts(&r);
            BuildFilteredPD(pd, r.ips);                     // m_pd, ou rien : descripteur interne comme avant
        }
        IMFPresentationDescriptor* adv = m_pd ? m_pd : pd;  // descripteur annonce aux applications
        DWORD count = 0;
        if (SUCCEEDED(hr)) hr = adv->GetStreamDescriptorCount(&count);
        if (SUCCEEDED(hr) && count) {
            m_streams = static_cast<Stream**>(calloc(count, sizeof(Stream*)));
            if (!m_streams) hr = E_OUTOFMEMORY;
        }
        for (DWORD i = 0; SUCCEEDED(hr) && i < count; ++i) {
            BOOL sel; IMFStreamDescriptor* sd = nullptr;
            hr = adv->GetStreamDescriptorByIndex(i, &sel, &sd);
            if (SUCCEEDED(hr)) {
                Stream* s = new (std::nothrow) Stream(m_corr);
                if (!s) hr = E_OUTOFMEMORY;
                else {
                    m_streams[m_nstreams++] = s;
                    hr = s->Initialize(static_cast<IMFMediaSourceEx*>(this), sd, m_wq);
                }
                sd->Release();
            }
        }
        SafeRelease(pd);
        if (SUCCEEDED(hr)) hr = MFCreateEventQueue(&m_queue);
        if (SUCCEEDED(hr)) {
            m_cb = new (std::nothrow) AsyncCallback<Source>(this, &Source::OnEvent, m_wq);
            hr = m_cb ? m_dev->BeginGetEvent(m_cb, m_dev) : E_OUTOFMEMORY;
        }
        if (SUCCEEDED(hr)) m_state = State::Stopped;
        jr_ecrire("module", "source initialisée : %lu flux, hr=0x%08lx", (unsigned long)count, (unsigned long)hr);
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
        { Lock l(m_cs); HRESULT hc = Check(); if (FAILED(hc)) return hc; q = m_queue; q->AddRef(); }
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
        HRESULT hr = Check(); if (FAILED(hr)) return hr;
        return m_pd ? m_pd->Clone(ppd) : m_dev->CreatePresentationDescriptor(ppd);
    }
    STDMETHODIMP Start(IMFPresentationDescriptor* pd, const GUID* tf, const PROPVARIANT* pos) override {
        if (!pd || !pos) return E_INVALIDARG;
        if (tf && *tf != GUID_NULL) return MF_E_UNSUPPORTED_TIME_FORMAT;
        bool deja = false;                                  // Start de la source deja demarree (changement de format)
        { Lock l(m_cs); deja = m_interne_demarre; }
        AttendEcart(deja);                                  // hors de tout verrou
        Lock l(m_cs);
        HRESULT hr = Check(); if (FAILED(hr)) return hr;
        if (m_state == State::Invalid) return MF_E_INVALID_STATE_TRANSITION;
        // Formats choisis : seul le premier flux choisi est corrige.
        char texte[160] = "aucun flux choisi";
        bool premier = true;
        for (DWORD k = 0; k < m_nstreams; ++k) m_streams[k]->Configure(nullptr);
        DWORD n = 0; pd->GetStreamDescriptorCount(&n);
        for (DWORD i = 0; i < n; ++i) {
            BOOL sel = FALSE; IMFStreamDescriptor* sd = nullptr;
            if (FAILED(pd->GetStreamDescriptorByIndex(i, &sel, &sd))) continue;
            DWORD id = 0; sd->GetStreamIdentifier(&id);
            if (sel && premier) {
                IMFMediaTypeHandler* th = nullptr; IMFMediaType* mt = nullptr;
                if (SUCCEEDED(sd->GetMediaTypeHandler(&th)) && SUCCEEDED(th->GetCurrentMediaType(&mt))) {
                    FormatFlux ff;
                    char f[120];
                    LitFormat(mt, &ff, f, sizeof f);
                    snprintf(texte, sizeof texte, "flux %lu, %s", (unsigned long)id, f);
                    for (DWORD k = 0; k < m_nstreams; ++k) if (m_streams[k]->Id() == id) m_streams[k]->Configure(&ff);
                    premier = false;
                }
                SafeRelease(mt); SafeRelease(th);
            }
            sd->Release();
        }
        // Debut du flux dans la chaine d'images avant le Start interne : aucune image ne peut la devancer.
        // Aucun flux a corriger (format illisible) : pas de chaine d'images, ni de detection de gel.
        const bool corrige = m_corr && !premier;
        if (corrige) {
            IKsControl* ks = nullptr;
            if (FAILED(m_dev->QueryInterface(IID_IKsControl_, (void**)&ks))) ks = nullptr;
            m_corr->Debut(ks);
        } else if (m_corr) {
            m_corr->Fin("aucun flux corrigé");
        }
        // Descripteur filtre : les formats choisis sur le notre sont recopies sur un descripteur interne.
        IMFPresentationDescriptor* inner = nullptr;
        if (m_pd) {
            HRESULT hm = InnerPdFor(pd, &inner);
            if (FAILED(hm)) jr_ecrire("module", "Start : descripteur interne impossible (hr=0x%08lx)", (unsigned long)hm);
        }
        const ULONGLONG t0 = GetTickCount64();
        const bool appel = !m_pd || inner;                  // Start interne appele (ecart compte depuis sa fin)
        hr = m_pd ? (inner ? m_dev->Start(inner, tf, pos) : MF_E_INVALIDREQUEST) : m_dev->Start(pd, tf, pos);
        if (appel) NoteStart();
        SafeRelease(inner);
        if (SUCCEEDED(hr)) {
            m_interne_demarre = true;                       // minuteur de gel : a la premiere demande d'image
            // flux choisis : MENewStream ou MEUpdatedStream a l'annonce (evenements traites apres ce verrou)
            for (DWORD k = 0; k < m_nstreams; ++k) m_streams[k]->Choix(Choisi(pd, m_streams[k]->Id()));
        } else if (corrige) {
            m_corr->Fin("démarrage impossible");
        }
        jr_ecrire("module", "démarrage%s : %s, hr=0x%08lx en %.2f s", deja ? " (source déjà démarrée)" : "", texte,
                  (unsigned long)hr, (double)(GetTickCount64() - t0) / 1000.0);
        return hr;
    }
    STDMETHODIMP Stop() override {
        Lock l(m_cs);
        if (m_state != State::Started) {
            jr_ecrire("module", "Stop refusé (état %d)", (int)m_state);
            return MF_E_INVALID_STATE_TRANSITION;
        }
        HRESULT hr = Check(); if (FAILED(hr)) return hr;
        if (m_corr) m_corr->Fin("Stop");
        m_state = State::Stopped;
        hr = m_dev->Stop();
        NoteArret();
        m_interne_demarre = false;
        return hr;
    }
    STDMETHODIMP Pause() override { return MF_E_INVALID_STATE_TRANSITION; }
    STDMETHODIMP Shutdown() override {
        Lock l(m_cs);
        if (m_state == State::Shutdown) return S_OK;
        if (m_corr) m_corr->Fin("Shutdown");
        m_state = State::Shutdown;
        jr_ecrire("module", "source arrêtée (Shutdown)");
        SafeRelease(m_attrs);
        SafeRelease(m_pd);
        if (m_queue) { m_queue->Shutdown(); SafeRelease(m_queue); }
        for (DWORD k = 0; k < m_nstreams; ++k) { m_streams[k]->Shutdown(); m_streams[k]->Release(); m_streams[k] = nullptr; }
        m_nstreams = 0;
        if (m_dev) m_dev->Shutdown();
        if (m_interne_demarre) { NoteArret(); m_interne_demarre = false; }
        SafeRelease(m_cb);
        if (m_corr) { m_corr->Release(); m_corr = nullptr; }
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
    // Descripteur neuf pour un flux interne : meme identifiant, memes attributs, formats non compresses a la
    // cadence ips seulement (ordre et attributs des types gardes, choix par rg_types_cadence). Aucun a cette
    // cadence : tous les non compresses, au journal. Aucun format non compresse : tous, au journal.
    static HRESULT FilterStream(IMFStreamDescriptor* isd, IMFStreamDescriptor** out, int ips) {
        DWORD id = 0, total = 0, nall = 0, nkeep = 0;
        int repli = 0;
        IMFMediaTypeHandler* ih = nullptr;
        IMFMediaType** all = nullptr;
        IMFMediaType** keep = nullptr;
        type_cadence* tc = nullptr;
        int* garde = nullptr;
        HRESULT hr = isd->GetStreamIdentifier(&id);
        if (SUCCEEDED(hr)) hr = isd->GetMediaTypeHandler(&ih);
        if (SUCCEEDED(hr)) hr = ih->GetMediaTypeCount(&total);
        if (SUCCEEDED(hr) && total > 0x10000) hr = E_UNEXPECTED;          // garde-fou : indices en int
        if (SUCCEEDED(hr) && total) {
            all = static_cast<IMFMediaType**>(calloc(total, sizeof(IMFMediaType*)));
            keep = static_cast<IMFMediaType**>(calloc(total, sizeof(IMFMediaType*)));
            tc = static_cast<type_cadence*>(calloc(total, sizeof(type_cadence)));
            garde = static_cast<int*>(calloc(total, sizeof(int)));
            if (!all || !keep || !tc || !garde) hr = E_OUTOFMEMORY;
        }
        for (DWORD k = 0; SUCCEEDED(hr) && k < total; ++k) {
            IMFMediaType* t = nullptr; IMFMediaType* c = nullptr;
            hr = ih->GetMediaTypeByIndex(k, &t);
            if (SUCCEEDED(hr)) hr = MFCreateMediaType(&c);
            if (SUCCEEDED(hr)) hr = t->CopyAllItems(c);
            if (SUCCEEDED(hr)) { all[nall++] = c; c = nullptr; }
            SafeRelease(c); SafeRelease(t);
        }
        for (DWORD k = 0; SUCCEEDED(hr) && k < nall; ++k) {
            GUID sub = GUID_NULL; UINT32 fn = 0, fd = 0;
            all[k]->GetGUID(MF_MT_SUBTYPE, &sub);
            if (FAILED(MFGetAttributeRatio(all[k], MF_MT_FRAME_RATE, &fn, &fd))) { fn = 0; fd = 0; }
            tc[k].non_compresse = Uncompressed(sub) ? 1 : 0;
            tc[k].num = fn;
            tc[k].den = fd;
        }
        if (SUCCEEDED(hr) && nall) {
            const int ng = rg_types_cadence(tc, (int)nall, ips, garde, &repli);
            for (int k = 0; k < ng; ++k)
                if (garde[k] >= 0 && (DWORD)garde[k] < nall) keep[nkeep++] = all[garde[k]];
        }
        const bool unfiltered = nkeep == 0;
        IMFMediaType** use = unfiltered ? all : keep;
        const DWORD nuse = unfiltered ? nall : nkeep;
        if (SUCCEEDED(hr) && nuse == 0) hr = MF_E_INVALIDMEDIATYPE;
        IMFStreamDescriptor* osd = nullptr; IMFMediaTypeHandler* oh = nullptr;
        if (SUCCEEDED(hr)) hr = MFCreateStreamDescriptor(id, nuse, use, &osd);
        if (SUCCEEDED(hr)) hr = isd->CopyAllItems(osd);
        if (SUCCEEDED(hr)) hr = osd->GetMediaTypeHandler(&oh);
        if (SUCCEEDED(hr)) {                                // type courant : celui du flux interne s'il reste, sinon le premier
            IMFMediaType* cur = nullptr; IMFMediaType* pick = use[0];
            if (SUCCEEDED(ih->GetCurrentMediaType(&cur))) {
                for (DWORD k = 0; k < nuse; ++k) { DWORD f = 0; if (cur->IsEqual(use[k], &f) == S_OK) { pick = use[k]; break; } }
                SafeRelease(cur);
            }
            hr = oh->SetCurrentMediaType(pick);
        }
        jr_ecrire("module", "[flux %lu] formats : %lu avant filtrage, %lu après, %d i/s%s (hr=0x%08lx)", (unsigned long)id,
                  (unsigned long)total, (unsigned long)nuse, ips,
                  unfiltered ? ", aucun format non compressé : flux laissé sans filtre"
                  : repli ? ", aucun format à cette cadence : tous les formats non compressés gardés" : "",
                  (unsigned long)hr);
        for (DWORD k = 0; k < nall; ++k) all[k]->Release();
        free(all); free(keep); free(tc); free(garde);
        SafeRelease(oh); SafeRelease(ih);
        if (SUCCEEDED(hr)) *out = osd; else SafeRelease(osd);
        return hr;
    }

    // Descripteur annonce aux applications : un descripteur filtre par flux interne, meme selection, formats a
    // la cadence ips. Erreur : m_pd reste vide et le descripteur interne est annonce comme avant.
    void BuildFilteredPD(IMFPresentationDescriptor* inner, int ips) {
        DWORD n = 0, nsd = 0;
        HRESULT hr = inner->GetStreamDescriptorCount(&n);
        IMFStreamDescriptor** sds = nullptr;
        BOOL* sel = nullptr;
        if (SUCCEEDED(hr) && n) {
            sds = static_cast<IMFStreamDescriptor**>(calloc(n, sizeof(IMFStreamDescriptor*)));
            sel = static_cast<BOOL*>(calloc(n, sizeof(BOOL)));
            if (!sds || !sel) hr = E_OUTOFMEMORY;
        }
        for (DWORD i = 0; SUCCEEDED(hr) && i < n; ++i) {
            BOOL s = FALSE; IMFStreamDescriptor* isd = nullptr; IMFStreamDescriptor* osd = nullptr;
            hr = inner->GetStreamDescriptorByIndex(i, &s, &isd);
            if (SUCCEEDED(hr)) hr = FilterStream(isd, &osd, ips);
            if (SUCCEEDED(hr)) { sds[nsd] = osd; sel[nsd] = s; ++nsd; }
            SafeRelease(isd);
        }
        IMFPresentationDescriptor* pd = nullptr;
        if (SUCCEEDED(hr) && nsd == 0) hr = E_UNEXPECTED;
        if (SUCCEEDED(hr)) hr = MFCreatePresentationDescriptor(nsd, sds, &pd);
        if (SUCCEEDED(hr)) hr = inner->CopyAllItems(pd);
        for (DWORD i = 0; SUCCEEDED(hr) && i < nsd; ++i) hr = sel[i] ? pd->SelectStream(i) : pd->DeselectStream(i);
        for (DWORD i = 0; i < nsd; ++i) sds[i]->Release();
        free(sds); free(sel);
        if (SUCCEEDED(hr)) {
            m_pd = pd;
            jr_ecrire("module", "descripteur filtré : %lu flux, formats non compressés seulement, %d i/s demandées",
                      (unsigned long)n, ips);
        } else {
            SafeRelease(pd);
            jr_ecrire("module", "descripteur filtré impossible (hr=0x%08lx) : descripteur interne annoncé", (unsigned long)hr);
        }
    }

    // Recopie le format choisi par l'application sur le type interne correspondant.
    static void SetInnerType(IMFStreamDescriptor* isd, IMFMediaType* cur, DWORD id) {
        IMFMediaTypeHandler* ih = nullptr; DWORD n = 0;
        HRESULT hr = isd->GetMediaTypeHandler(&ih);
        if (SUCCEEDED(hr)) hr = ih->GetMediaTypeCount(&n);
        IMFMediaType* match = nullptr; DWORD at = 0;
        const DWORD need = MF_MEDIATYPE_EQUAL_MAJOR_TYPES | MF_MEDIATYPE_EQUAL_FORMAT_TYPES | MF_MEDIATYPE_EQUAL_FORMAT_DATA;
        for (int pass = 0; SUCCEEDED(hr) && cur && !match && pass < 2; ++pass)     // identique, puis memes donnees de format
            for (DWORD k = 0; k < n && !match; ++k) {
                IMFMediaType* t = nullptr; DWORD f = 0;
                if (FAILED(ih->GetMediaTypeByIndex(k, &t))) continue;
                HRESULT he = t->IsEqual(cur, &f);
                if (he == S_OK || (pass == 1 && (f & need) == need)) { match = t; at = k; } else t->Release();
            }
        GUID sub = GUID_NULL; UINT32 w = 0, h = 0, fn = 0, fd = 0;
        if (cur) { cur->GetGUID(MF_MT_SUBTYPE, &sub); MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &w, &h); MFGetAttributeRatio(cur, MF_MT_FRAME_RATE, &fn, &fd); }
        char nom[8];
        NomFormat(sub, nom);
        if (match) hr = ih->SetCurrentMediaType(match);
        if (match)
            jr_ecrire("module", "[flux %lu] format choisi : %s %ux%u %.2f i/s (type interne %lu), hr=0x%08lx",
                      (unsigned long)id, nom, w, h, fd ? (double)fn / fd : 0.0, (unsigned long)at, (unsigned long)hr);
        else
            jr_ecrire("module", "[flux %lu] format choisi %s %ux%u introuvable parmi les types internes (hr=0x%08lx) : "
                      "type interne par défaut", (unsigned long)id, nom, w, h, (unsigned long)hr);
        SafeRelease(match); SafeRelease(ih);
    }

    // Descripteur interne pour Start : meme selection que le notre, formats recopies.
    HRESULT InnerPdFor(IMFPresentationDescriptor* pd, IMFPresentationDescriptor** out) {
        IMFPresentationDescriptor* ipd = nullptr;
        DWORD in = 0, on = 0;
        HRESULT hr = m_dev->CreatePresentationDescriptor(&ipd);
        if (SUCCEEDED(hr)) hr = ipd->GetStreamDescriptorCount(&in);
        if (SUCCEEDED(hr)) hr = pd->GetStreamDescriptorCount(&on);
        for (DWORD j = 0; SUCCEEDED(hr) && j < in; ++j) {
            BOOL isel = FALSE; IMFStreamDescriptor* isd = nullptr; DWORD id = 0;
            if (FAILED(ipd->GetStreamDescriptorByIndex(j, &isel, &isd))) continue;
            isd->GetStreamIdentifier(&id);
            BOOL sel = FALSE; IMFMediaType* cur = nullptr;
            for (DWORD i = 0; i < on; ++i) {
                BOOL s = FALSE; IMFStreamDescriptor* osd = nullptr; DWORD oid = 0;
                if (FAILED(pd->GetStreamDescriptorByIndex(i, &s, &osd))) continue;
                osd->GetStreamIdentifier(&oid);
                if (oid == id && s) {
                    sel = TRUE;
                    IMFMediaTypeHandler* oh = nullptr;
                    if (SUCCEEDED(osd->GetMediaTypeHandler(&oh))) { oh->GetCurrentMediaType(&cur); oh->Release(); }
                }
                osd->Release();
            }
            if (sel) { ipd->SelectStream(j); SetInnerType(isd, cur, id); }
            else ipd->DeselectStream(j);
            SafeRelease(cur); isd->Release();
        }
        if (SUCCEEDED(hr)) *out = ipd; else SafeRelease(ipd);
        return hr;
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
            case MESourceStarted: m_state = State::Started; jr_ecrire("module", "caméra démarrée"); hr = m_queue->QueueEvent(ev); break;
            case MESourceStopped:
                m_state = State::Stopped; jr_ecrire("module", "caméra arrêtée");
                for (DWORD k = 0; k < m_nstreams; ++k) m_streams[k]->SetStreamState(MF_STREAM_STATE_STOPPED);
                hr = m_queue->QueueEvent(ev); break;
            default: hr = m_queue->QueueEvent(ev); break;
            }
        }
        if (FAILED(hr)) jr_ecrire("module", "erreur événement source met=%d hr=0x%08lx", (int)met, (unsigned long)hr);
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
        // L'evenement annonce a l'application suit nos propres flux (dm_mise_a_jour), pas celui de la source
        // interne : celle de Windows envoie MENewStream meme pour un Start de la source deja demarree.
        for (DWORD k = 0; k < m_nstreams; ++k) {
            Stream* s = m_streams[k];
            if (SUCCEEDED(hr) && s->Id() == id) {
                const char* suivi = "";
                const char* annonce = "rien";
                hr = s->SetMediaStream(devStream, &suivi);
                if (SUCCEEDED(hr)) {
                    const MediaEventType a = s->Annonce();
                    annonce = NomEvenementFlux(a);
                    hr = m_queue->QueueEventParamUnk(a, GUID_NULL, S_OK, static_cast<IMFMediaStream2*>(s));
                }
                jr_ecrire("module", "[flux %lu] %s reçu de la caméra (%s) : %s annoncé à l'application, hr=0x%08lx",
                          (unsigned long)id, NomEvenementFlux(met), suivi, annonce, (unsigned long)hr);
            }
        }
        SafeRelease(sd); SafeRelease(devStream); PropVariantClear(&v);
        return hr;
    }

    // Flux d'identifiant id choisi dans le descripteur passe a Start.
    static bool Choisi(IMFPresentationDescriptor* pd, DWORD id) {
        DWORD n = 0;
        if (FAILED(pd->GetStreamDescriptorCount(&n))) return false;
        bool choisi = false;
        for (DWORD i = 0; i < n && !choisi; ++i) {
            BOOL sel = FALSE; IMFStreamDescriptor* sd = nullptr; DWORD sid = 0;
            if (FAILED(pd->GetStreamDescriptorByIndex(i, &sel, &sd))) continue;
            choisi = SUCCEEDED(sd->GetStreamIdentifier(&sid)) && sid == id && sel;
            sd->Release();
        }
        return choisi;
    }

    LONG m_ref = 1;
    CRITICAL_SECTION m_cs;
    State m_state = State::Invalid;
    IMFMediaEventQueue* m_queue = nullptr;
    IMFAttributes* m_attrs = nullptr;
    IMFMediaSource* m_dev = nullptr;
    IMFPresentationDescriptor* m_pd = nullptr;           // descripteur filtre (vide : descripteur interne)
    DWORD m_wq = 0;
    AsyncCallback<Source>* m_cb = nullptr;
    Stream** m_streams = nullptr;
    DWORD m_nstreams = 0;
    Correcteur* m_corr = nullptr;                       // NULL : images transmises sans correction
    bool m_interne_demarre = false;                     // Start interne reussi, pas encore arrete
};

// ---------------------------------------------------------------------------
// Objet d'activation : demande a Windows de fournir la vraie camera associee.
class Activate final : public IMFActivate {
public:
    Activate() { InterlockedIncrement(&g_objects); }
    ~Activate() { SafeRelease(m_source); SafeRelease(m_a); InterlockedDecrement(&g_objects); }
    Activate(const Activate&) = delete;
    Activate& operator=(const Activate&) = delete;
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
        if (!m_a) return E_UNEXPECTED;
        IMFMediaSource* dev = nullptr;
        IMFCollection* coll = nullptr;
        HRESULT hr = m_a->GetUnknown(MF_VIRTUALCAMERA_ASSOCIATED_CAMERA_SOURCES_, IID_IMFCollection, (void**)&coll);
        if (SUCCEEDED(hr)) {
            DWORD n = 0; coll->GetElementCount(&n);
            IUnknown* u = nullptr; IMFActivate* act = nullptr;
            hr = n == 1 ? coll->GetElement(0, &u) : MF_E_UNEXPECTED;
            if (SUCCEEDED(hr)) hr = u->QueryInterface(IID_IMFActivate, (void**)&act);
            if (SUCCEEDED(hr)) hr = act->ActivateObject(IID_IMFMediaSource, (void**)&dev);
            jr_ecrire("module", "caméra fournie par Windows : %lu élément(s), hr=0x%08lx", (unsigned long)n, (unsigned long)hr);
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
                jr_ecrire("module", "caméra ouverte par lien symbolique (secours), hr=0x%08lx", (unsigned long)hr);
                SafeRelease(da); CoTaskMemFree(link);
            } else {
                jr_ecrire("module", "aucune caméra à envelopper (ni fournie par Windows, ni lien symbolique)");
                hr = MF_E_NOT_FOUND;
            }
        }
        if (FAILED(hr)) { SafeRelease(dev); return hr; }
        if (!dev) return E_UNEXPECTED;
        Source* s = new (std::nothrow) Source();
        if (!s) { dev->Release(); return E_OUTOFMEMORY; }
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
#define FWD(sig, call) STDMETHODIMP sig override { return m_a ? m_a->call : E_UNEXPECTED; }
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
class Factory final : public IClassFactory {
public:
    Factory() { InterlockedIncrement(&g_objects); }
    ~Factory() { InterlockedDecrement(&g_objects); }
    Factory(const Factory&) = delete;
    Factory& operator=(const Factory&) = delete;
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
        Activate* a = new (std::nothrow) Activate();
        if (!a) return E_OUTOFMEMORY;
        HRESULT hr = a->Initialize();
        if (SUCCEEDED(hr)) hr = a->QueryInterface(riid, ppv);
        a->Release();
        jr_ecrire("module", "activation demandée, hr=0x%08lx", (unsigned long)hr);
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
    Factory* f = new (std::nothrow) Factory();
    if (!f) return E_OUTOFMEMORY;
    HRESULT hr = f->QueryInterface(riid, ppv);
    f->Release();
    return hr;
}

STDAPI DllCanUnloadNow() { return (g_objects == 0 && g_locks == 0) ? S_OK : S_FALSE; }

#define CLE_CLSID L"SOFTWARE\\Classes\\CLSID\\" VCAM_CLSID_TEXTE
#define CLE_INPROC CLE_CLSID L"\\InprocServer32"

static LSTATUS EcritTexte(const wchar_t* cle, const wchar_t* nom, const wchar_t* valeur) {
    return RegSetKeyValueW(HKEY_LOCAL_MACHINE, cle, nom, REG_SZ, valeur, (DWORD)((wcslen(valeur) + 1) * sizeof(wchar_t)));
}

STDAPI DllRegisterServer() {
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(g_module, path, MAX_PATH);
    if (n == 0) return HRESULT_FROM_WIN32(GetLastError());
    if (n >= MAX_PATH) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    LSTATUS s = EcritTexte(CLE_CLSID, nullptr, L"Facecam corrig\u00e9e");
    if (s == ERROR_SUCCESS) s = EcritTexte(CLE_INPROC, nullptr, path);
    if (s == ERROR_SUCCESS) s = EcritTexte(CLE_INPROC, L"ThreadingModel", L"Both");
    return HRESULT_FROM_WIN32(s);
}

STDAPI DllUnregisterServer() {
    LSTATUS s = RegDeleteTreeW(HKEY_LOCAL_MACHINE, CLE_CLSID);
    return (s == ERROR_SUCCESS || s == ERROR_FILE_NOT_FOUND) ? S_OK : HRESULT_FROM_WIN32(s);
}
