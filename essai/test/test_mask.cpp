// Banc d'essai natif : applique MaskFrame sur une image brute lue depuis un fichier.
// usage : test_mask <nv12|yuy2|uyvy|rgb32> <w> <h> <in.raw> <out.raw>
#include "../src/mask.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 6) { std::fprintf(stderr, "usage\n"); return 2; }
    PixFmt f = !std::strcmp(argv[1], "nv12") ? PixFmt::NV12 : !std::strcmp(argv[1], "yuy2") ? PixFmt::YUY2
             : !std::strcmp(argv[1], "uyvy") ? PixFmt::UYVY : PixFmt::RGB32;
    int w = std::atoi(argv[2]), h = std::atoi(argv[3]);
    long pitch = f == PixFmt::NV12 ? w : f == PixFmt::RGB32 ? 4L * w : 2L * w;
    size_t size = f == PixFmt::NV12 ? (size_t)w * h * 3 / 2 : (size_t)pitch * h;
    std::vector<uint8_t> buf(size);
    FILE* in = std::fopen(argv[4], "rb");
    if (!in || std::fread(buf.data(), 1, size, in) != size) { std::fprintf(stderr, "read\n"); return 1; }
    std::fclose(in);
    MaskFrame(f, buf.data(), pitch, w, h, h, DefaultDefects());
    FILE* out = std::fopen(argv[5], "wb");
    std::fwrite(buf.data(), 1, size, out);
    std::fclose(out);
    return 0;
}
