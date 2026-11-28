// Banc d'essai : applique le lissage temporel a une suite d'images UYVY 1920x1080
// usage : test_denoise <force> <n> <in.raw> <out.raw>
#include "../src/denoise.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 5) return 2;
    int force = std::atoi(argv[1]), n = std::atoi(argv[2]);
    const int w = 1920, h = 1080; const long pitch = 2L * w; const size_t sz = (size_t)pitch * h;
    std::vector<uint8_t> buf(sz);
    FILE* in = std::fopen(argv[3], "rb"); FILE* out = std::fopen(argv[4], "wb");
    TemporalDenoiser dn; double total = 0;
    for (int i = 0; i < n; ++i) {
        if (std::fread(buf.data(), 1, sz, in) != sz) return 1;
        auto t0 = std::chrono::steady_clock::now();
        dn.Apply(PixFmt::UYVY, buf.data(), pitch, w, h, h, force);
        total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::fwrite(buf.data(), 1, sz, out);
    }
    std::fclose(in); std::fclose(out);
    std::printf("%.2f ms par image\n", total / n);
    return 0;
}
