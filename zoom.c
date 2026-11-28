/* zoom.c - effet du zoom de la Facecam sur les pixels chauds. */
#include <math.h>
#include "zoom.h"

double zoom_scale(int raw)
{
    if (raw < 1) raw = 1;
    if (raw > 31) raw = 31;
    return (9.0 + raw) / 10.0;
}

/* arrondi au plus proche, les demis s'eloignant de zero */
static double arrondi(double v) { return v < 0 ? -floor(-v + 0.5) : floor(v + 0.5); }

int zoom_apply(const defect *in, int n, double s, defect *out)
{
    int k = 0;
    if (!in || !out) return 0;
    for (int i = 0; i < n; ++i) {
        double x = arrondi(ZOOM_CX + (in[i].x - ZOOM_CX) * s);
        double y = arrondi(ZOOM_CY + (in[i].y - ZOOM_CY) * s);
        if (x < 0 || x > PX_REF_W - 1 || y < 0 || y > PX_REF_H - 1) continue;
        double r = arrondi(in[i].r * s);
        out[k].x = (int)x;
        out[k].y = (int)y;
        out[k].r = in[i].r > r ? in[i].r : (int)r;
        ++k;
    }
    return k;
}
