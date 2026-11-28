#include "mask.h"
#include <algorithm>

std::vector<Defect> DefaultDefects() {
    return {
        {675, 218, 3}, {1552, 341, 3},                       // forts
        {1006, 1047, 2}, {377, 952, 2}, {1096, 449, 2},      // nets
        {1355, 776, 2}, {727, 906, 2}, {651, 381, 2},        // faibles
        {250, 651, 2}, {316, 624, 2}, {1780, 895, 2},
    };
}

namespace {

struct Plane {
    uint8_t* base; long pitch; int step; int w; int h;
    uint8_t& at(int x, int y) const { return base[y * pitch + (long)x * step]; }
};

// Remplit le carre [cx-r, cx+r] x [cy-r, cy+r] par la moyenne d'une
// interpolation horizontale et d'une interpolation verticale entre les
// pixels situes juste a l'exterieur du carre.
void FillBox(const Plane& p, int cx, int cy, int rx, int ry) {
    int x0 = cx - rx, x1 = cx + rx, y0 = cy - ry, y1 = cy + ry;
    if (x1 < 0 || y1 < 0 || x0 >= p.w || y0 >= p.h) return;
    x0 = std::max(x0, 0); y0 = std::max(y0, 0);
    x1 = std::min(x1, p.w - 1); y1 = std::min(y1, p.h - 1);
    const int L = x0 - 1, R = x1 + 1, T = y0 - 1, B = y1 + 1;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            double sum = 0; int n = 0;
            bool hl = L >= 0, hr = R < p.w;
            if (hl && hr) {
                double t = double(x - L) / (R - L);
                sum += p.at(L, y) * (1 - t) + p.at(R, y) * t; ++n;
            } else if (hl) { sum += p.at(L, y); ++n; }
            else if (hr) { sum += p.at(R, y); ++n; }
            bool vt = T >= 0, vb = B < p.h;
            if (vt && vb) {
                double t = double(y - T) / (B - T);
                sum += p.at(x, T) * (1 - t) + p.at(x, B) * t; ++n;
            } else if (vt) { sum += p.at(x, T); ++n; }
            else if (vb) { sum += p.at(x, B); ++n; }
            if (n) p.at(x, y) = (uint8_t)std::clamp((int)(sum / n + 0.5), 0, 255);
        }
    }
}

} // namespace

void MaskFrame(PixFmt fmt, uint8_t* scan0, long pitch, int w, int h, int lumaRows,
               const std::vector<Defect>& defects) {
    if (!scan0 || w <= 0 || h <= 0) return;
    for (const Defect& d : defects) {
        // Mise a l'echelle depuis l'image de reference (le zoom reste celui de la mesure).
        int cx = (int)((long long)d.x * w / kRefW);
        int cy = (int)((long long)d.y * h / kRefH);
        int r = std::max(1, (d.r * w + kRefW - 1) / kRefW);
        int rc = r / 2 + 1;                                  // rayon sur les plans chroma
        switch (fmt) {
        case PixFmt::NV12: {
            Plane y{scan0, pitch, 1, w, h};
            uint8_t* uv = scan0 + pitch * (long)lumaRows;
            Plane u{uv, pitch, 2, w / 2, h / 2}, v{uv + 1, pitch, 2, w / 2, h / 2};
            FillBox(y, cx, cy, r, r); FillBox(u, cx / 2, cy / 2, rc, rc); FillBox(v, cx / 2, cy / 2, rc, rc);
            break;
        }
        case PixFmt::YUY2:
        case PixFmt::UYVY: {
            int oy = fmt == PixFmt::YUY2 ? 0 : 1, ou = fmt == PixFmt::YUY2 ? 1 : 0;
            Plane y{scan0 + oy, pitch, 2, w, h};
            Plane u{scan0 + ou, pitch, 4, w / 2, h}, v{scan0 + ou + 2, pitch, 4, w / 2, h};
            // 4:2:2 : chroma a demi-resolution horizontale seulement, donc meme hauteur que la luma
            FillBox(y, cx, cy, r, r); FillBox(u, cx / 2, cy, rc, r); FillBox(v, cx / 2, cy, rc, r);
            break;
        }
        case PixFmt::RGB32:
            for (int c = 0; c < 3; ++c) FillBox(Plane{scan0 + c, pitch, 4, w, h}, cx, cy, r, r);
            break;
        default: break;
        }
    }
}
