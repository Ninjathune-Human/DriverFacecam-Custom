#include "denoise.h"
#include <algorithm>
#include <cstdlib>

// Boucle sans branche, vectorisable. Deux versions : AVX2 si le processeur l'a, SSE2 sinon.
#define DENOISE_BODY                                                         \
    for (int i = 0; i < n; ++i) {                                            \
        int cur = p[i] << 4;                                                 \
        int d = cur - s[i];                                                  \
        int a = d < 0 ? -d : d;                                              \
        int ex = std::min(std::max(a - t, 0), t);                            \
        int wq = k + ((ex * c) >> 16);                                       \
        int v = s[i] + ((d * wq) >> 8);                                      \
        s[i] = (uint16_t)v;                                                  \
        p[i] = (uint8_t)((v + 8) >> 4);                                      \
    }
__attribute__((target("avx2")))
static void KernelAvx2(uint8_t* __restrict p, uint16_t* __restrict s, int n, int t, int k, int c) { DENOISE_BODY }
static void KernelBase(uint8_t* __restrict p, uint16_t* __restrict s, int n, int t, int k, int c) { DENOISE_BODY }
static void Kernel(uint8_t* p, uint16_t* s, int n, int t, int k, int c) {
    static const bool avx2 = (__builtin_cpu_init(), __builtin_cpu_supports("avx2") != 0);
    if (avx2) KernelAvx2(p, s, n, t, k, c); else KernelBase(p, s, n, t, k, c);
}

void TemporalDenoiser::Rows(PixFmt fmt, uint8_t* scan0, long pitch, int w, int h, int lumaRows,
                            std::vector<uint8_t*>& rows, int& rowBytes, int& uvRows) const {
    rows.clear(); uvRows = 0;
    switch (fmt) {
    case PixFmt::NV12:
        rowBytes = w;
        for (int y = 0; y < h; ++y) rows.push_back(scan0 + (long)y * pitch);
        for (int y = 0; y < h / 2; ++y) rows.push_back(scan0 + pitch * (long)lumaRows + (long)y * pitch);
        uvRows = h / 2;
        break;
    case PixFmt::YUY2:
    case PixFmt::UYVY:
        rowBytes = 2 * w;
        for (int y = 0; y < h; ++y) rows.push_back(scan0 + (long)y * pitch);
        break;
    case PixFmt::RGB32:
        rowBytes = 4 * w;
        for (int y = 0; y < h; ++y) rows.push_back(scan0 + (long)y * pitch);
        break;
    default:
        rowBytes = 0;
    }
}

// Pour chaque echantillon :
//   d = valeur courante - valeur lissee
//   |d| <= seuil       : on n'avance que d'une fraction k (lissage)
//   |d| >= 2 x seuil   : on prend la valeur courante (mouvement, pas de trainee)
//   entre les deux     : transition progressive
void TemporalDenoiser::Apply(PixFmt fmt, uint8_t* scan0, long pitch, int w, int h, int lumaRows, int force) {
    if (force <= 0 || fmt == PixFmt::Unknown || !scan0 || w <= 0 || h <= 0) { m_state.clear(); return; }
    force = std::min(force, 100);
    std::vector<uint8_t*> rows; int rowBytes = 0, uvRows = 0;
    Rows(fmt, scan0, pitch, w, h, lumaRows, rows, rowBytes, uvRows);
    if (rowBytes <= 0 || rows.empty()) return;
    size_t total = rows.size() * (size_t)rowBytes;
    bool fresh = m_state.size() != total || fmt != m_fmt || w != m_w || h != m_h;
    if (fresh) {
        m_state.resize(total); m_fmt = fmt; m_w = w; m_h = h;
        for (size_t r = 0; r < rows.size(); ++r)
            for (int i = 0; i < rowBytes; ++i) m_state[r * rowBytes + i] = (uint16_t)(rows[r][i] << 4);
        return;
    }
    // Parametres (en 1/16 de niveau) : force 50 -> seuil 6 niveaux, image courante comptee a 62 %
    const int t = (2 * 16) + force * 16 * 8 / 100;                  // seuil : 2 a 10 niveaux
    const int k = 256 - force * 192 / 100;                          // part de l'image courante : 1 a 0,25 (sur 256)
    const int c = (256 - k) * (65536 / t);                          // pente de la transition
    for (size_t r = 0; r < rows.size(); ++r)
        Kernel(rows[r], &m_state[r * rowBytes], rowBytes, t, k, c);
}
