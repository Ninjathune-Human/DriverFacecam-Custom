/* test_zoom.c - echelle et deplacement des pixels chauds avec le zoom. */
#include <math.h>
#include <stdlib.h>
#include "check.h"
#include "zoom.h"

static int arrondi(double v) { return v < 0 ? -(int)floor(-v + 0.5) : (int)floor(v + 0.5); }

int main(void)
{
    CHECK(zoom_scale(1) == 1.0 && fabs(zoom_scale(2) - 1.1) < 1e-9 && fabs(zoom_scale(31) - 4.0) < 1e-9
          && zoom_scale(0) == 1.0);
    CHECK(zoom_scale(-5) == 1.0 && fabs(zoom_scale(99) - 4.0) < 1e-9);
    CHECK(fabs(zoom_scale(4) - 1.3) < 1e-9);

    defect d[4] = { {675, 218, 3}, {1552, 341, 3}, {1006, 1047, 2}, {697, 244, 3} };
    defect out[4];
    CHECK(zoom_apply(d, 4, 1.0, out) == 4 && memcmp(d, out, sizeof d) == 0);
    CHECK(zoom_apply(d, 0, 2.0, out) == 0);

    /* le centre du zoom ne bouge pas */
    defect c[2] = { {959, 539, 2}, {960, 540, 2} };
    CHECK(zoom_apply(c, 2, 1.5, out) == 2 && out[0].x == 959 && out[0].y == 539 && out[1].x == 960 && out[1].y == 540);

    /* zoom brut 2 : (697,244) va en (cx + (697 - cx) * 1.1, cy + (244 - cy) * 1.1) arrondi, rayon 3 -> 3 */
    defect p = { 697, 244, 3 };
    CHECK(zoom_apply(&p, 1, zoom_scale(2), out) == 1);
    CHECK(out[0].x == arrondi(ZOOM_CX + (697 - ZOOM_CX) * 1.1));
    CHECK(out[0].y == arrondi(ZOOM_CY + (244 - ZOOM_CY) * 1.1));
    CHECK(out[0].x == 671 && out[0].y == 214 && out[0].r == 3);

    /* zoom brut 31 : rayon 2 -> 8 */
    defect q = { 960, 540, 2 };
    CHECK(zoom_apply(&q, 1, zoom_scale(31), out) == 1 && out[0].r == 8);

    /* un point sorti de l'image est retire, les autres restent dans l'ordre */
    defect m[3] = { {1900, 1000, 2}, {960, 540, 2}, {5, 5, 2} };
    CHECK(zoom_apply(m, 3, 2.0, out) == 1);
    CHECK(out[0].x == 961 && out[0].y == 541);  /* 960,5 -> 961 : demi loin de zero */
    defect b[2] = { {0, 0, 2}, {1919, 1079, 2} };
    CHECK(zoom_apply(b, 2, 1.0, out) == 2);
    CHECK(zoom_apply(b, 2, 1.1, out) == 0);

    FIN("test_zoom");
}
