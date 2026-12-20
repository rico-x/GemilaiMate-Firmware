// Host benchmark of the 480 -> 360 filters in src/display/drivers/common/Scale43.h.
// Speed: median time per full RGB565 frame. Quality: PSNR against a Lanczos-3 downscale in floating point,
// and how many one-pixel lines stay visible. Numbers characterise the host CPU only, not the ESP32-S3.
//
//   g++ -O2 -std=c++17 -I src scripts/bench_scale43.cpp -o /tmp/bench_scale43
//   /tmp/bench_scale43 [screenshot.bmp ...]   # 480x480 16/24/32-bit BMPs, e.g. from scripts/test_display_ui.sh
//   /tmp/bench_scale43 --write DIR shot.bmp   # also writes DIR/<name>-<filter>.bmp at 360x360 for viewing
#include <display/drivers/common/Scale43.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

using gm_scale43::Filter;
constexpr int V = 480, P = 360;

struct Image {
    std::string name;
    std::vector<uint16_t> px; // 480x480 RGB565
};

static uint16_t rgb565(int r, int g, int b) { return static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)); }

static bool readBmp(const char *path, Image &img) {
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(in)), {});
    if (d.size() < 54 || d[0] != 'B' || d[1] != 'M')
        return false;
    auto u32 = [&](size_t o) { return d[o] | d[o + 1] << 8 | d[o + 2] << 16 | uint32_t(d[o + 3]) << 24; };
    const uint32_t off = u32(10), w = u32(18), bpp = d[28] | d[29] << 8;
    int32_t h = static_cast<int32_t>(u32(22));
    const bool bottomUp = h > 0;
    h = std::abs(h);
    if (w != V || h != V || (bpp != 16 && bpp != 24 && bpp != 32))
        return false;
    const size_t stride = (w * bpp / 8 + 3) & ~3u;
    img.px.resize(V * V);
    img.name = path;
    for (int y = 0; y < V; ++y) {
        const uint8_t *row = &d[off + stride * (bottomUp ? V - 1 - y : y)];
        for (int x = 0; x < V; ++x) {
            if (bpp == 16) // SDL writes RGB565 BMPs with bitfields
                img.px[y * V + x] = row[2 * x] | row[2 * x + 1] << 8;
            else
                img.px[y * V + x] = rgb565(row[x * bpp / 8 + 2], row[x * bpp / 8 + 1], row[x * bpp / 8]);
        }
    }
    return true;
}

static void writeBmp(const std::string &path, const std::vector<uint16_t> &px) {
    std::vector<uint8_t> d(54 + P * P * 3);
    auto put32 = [&](size_t o, uint32_t v) {
        for (int i = 0; i < 4; ++i)
            d[o + i] = static_cast<uint8_t>(v >> (8 * i));
    };
    d[0] = 'B', d[1] = 'M';
    put32(2, static_cast<uint32_t>(d.size()));
    put32(10, 54);
    put32(14, 40);
    put32(18, P);
    put32(22, static_cast<uint32_t>(-P));
    d[26] = 1, d[28] = 24;
    for (int i = 0; i < P * P; ++i) {
        const uint16_t c = px[i];
        d[54 + 3 * i + 2] = static_cast<uint8_t>((c >> 11) * 255 / 31);
        d[54 + 3 * i + 1] = static_cast<uint8_t>(((c >> 5) & 63) * 255 / 63);
        d[54 + 3 * i + 0] = static_cast<uint8_t>((c & 31) * 255 / 31);
    }
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<char *>(d.data()), d.size());
}

// Synthetic UI-like content: fine grid, thin arcs, small text-like strokes, gradients.
static std::vector<Image> syntheticImages() {
    std::vector<Image> out;
    Image grid{"grid-1px", {}};
    grid.px.assign(V * V, 0x0000);
    for (int y = 0; y < V; ++y)
        for (int x = 0; x < V; ++x)
            if (x % 7 == 0 || y % 9 == 0)
                grid.px[y * V + x] = 0xFFFF;
    out.push_back(grid);
    Image arcs{"arcs", {}};
    arcs.px.assign(V * V, rgb565(20, 20, 24));
    for (int y = 0; y < V; ++y)
        for (int x = 0; x < V; ++x) {
            const double r = std::hypot(x - 239.5, y - 239.5);
            if (std::fmod(r, 11.0) < 1.5)
                arcs.px[y * V + x] = rgb565(255, 140, 0);
        }
    out.push_back(arcs);
    Image strokes{"strokes", {}};
    strokes.px.assign(V * V, 0xFFFF);
    std::mt19937 rng(5);
    for (int i = 0; i < 4000; ++i) { // 1-3 px wide short strokes, like small glyphs
        const int x = rng() % (V - 12), y = rng() % (V - 12), len = 3 + rng() % 9, wdt = 1 + rng() % 3;
        const bool horizontal = rng() & 1;
        for (int a = 0; a < len; ++a)
            for (int b = 0; b < wdt; ++b)
                strokes.px[(y + (horizontal ? b : a)) * V + x + (horizontal ? a : b)] = 0x0000;
    }
    out.push_back(strokes);
    Image gradient{"gradient", {}};
    gradient.px.resize(V * V);
    for (int y = 0; y < V; ++y)
        for (int x = 0; x < V; ++x)
            gradient.px[y * V + x] = rgb565(x * 255 / 479, y * 255 / 479, (x + y) * 255 / 958);
    out.push_back(gradient);
    return out;
}

// Reference: separable Lanczos-3 at the same pixel-centre geometry, in linear float per channel.
static void lanczosReference(const std::vector<uint16_t> &src, std::vector<float> &dst /* P*P*3, 0..1 */) {
    auto lanczos = [](double x) {
        if (x == 0)
            return 1.0;
        if (std::fabs(x) >= 3)
            return 0.0;
        const double px = M_PI * x;
        return 3 * std::sin(px) * std::sin(px / 3) / (px * px);
    };
    const double scale = double(V) / P, support = 3 * scale;
    std::vector<std::vector<std::pair<int, double>>> taps(P);
    for (int p = 0; p < P; ++p) {
        const double centre = (p + 0.5) * scale;
        double sum = 0;
        for (int i = int(std::floor(centre - support)); i <= int(std::ceil(centre + support)); ++i) {
            const double w = lanczos((i + 0.5 - centre) / scale);
            if (w != 0) {
                taps[p].push_back({std::clamp(i, 0, V - 1), w});
                sum += w;
            }
        }
        for (auto &t : taps[p])
            t.second /= sum;
    }
    std::vector<float> rows(P * V * 3);
    for (int y = 0; y < V; ++y)
        for (int p = 0; p < P; ++p) {
            double c[3] = {};
            for (auto [i, w] : taps[p]) {
                const uint16_t s = src[y * V + i];
                c[0] += w * (s >> 11) / 31.0;
                c[1] += w * ((s >> 5) & 63) / 63.0;
                c[2] += w * (s & 31) / 31.0;
            }
            for (int k = 0; k < 3; ++k)
                rows[(y * P + p) * 3 + k] = float(c[k]);
        }
    dst.assign(P * P * 3, 0);
    for (int q = 0; q < P; ++q)
        for (int x = 0; x < P; ++x)
            for (int k = 0; k < 3; ++k) {
                double c = 0;
                for (auto [i, w] : taps[q])
                    c += w * rows[(i * P + x) * 3 + k];
                dst[(q * P + x) * 3 + k] = float(std::clamp(c, 0.0, 1.0));
            }
}

static double psnr(const std::vector<uint16_t> &img, const std::vector<float> &ref) {
    double se = 0;
    for (int i = 0; i < P * P; ++i) {
        const uint16_t c = img[i];
        const double v[3] = {(c >> 11) / 31.0, ((c >> 5) & 63) / 63.0, (c & 31) / 31.0};
        for (int k = 0; k < 3; ++k)
            se += (v[k] - ref[i * 3 + k]) * (v[k] - ref[i * 3 + k]);
    }
    const double mse = se / (P * P * 3);
    return mse == 0 ? 99.0 : 10 * std::log10(1 / mse);
}

// Share of one-pixel horizontal lines (every phase) still reaching half intensity.
static double lineSurvival(Filter f) {
    int kept = 0;
    for (int y = 0; y < V; ++y) {
        std::vector<uint16_t> src(V * 4, 0), dst(P * 3);
        const int base = y & ~3;
        for (int x = 0; x < V; ++x)
            src[(y - base) * V + x] = 0xFFFF;
        gm_scale43::scaleBlocks(f, false, src.data(), V, V, 1, dst.data(), P);
        int brightest = 0;
        for (uint16_t c : dst)
            brightest = std::max(brightest, c >> 11);
        kept += brightest >= 15;
    }
    return 100.0 * kept / V;
}

int main(int argc, char **argv) {
    std::string writeDir;
    std::vector<Image> images = syntheticImages();
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--write") && i + 1 < argc) {
            writeDir = argv[++i];
            continue;
        }
        Image img;
        if (readBmp(argv[i], img))
            images.push_back(img);
        else
            std::fprintf(stderr, "skip %s: not a 480x480 BMP\n", argv[i]);
    }
    const Filter filters[] = {Filter::Nearest, Filter::Bilinear, Filter::Box};
    std::vector<uint16_t> out(P * P);
    std::printf("filter    ns/frame(median of 300, swap=on)  lines kept\n");
    for (Filter f : filters) {
        std::vector<double> times;
        for (int i = 0; i < 300; ++i) {
            const auto t0 = std::chrono::steady_clock::now();
            gm_scale43::scaleBlocks(f, true, images[0].px.data(), V, V, V / 4, out.data(), P);
            times.push_back(std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count());
        }
        std::nth_element(times.begin(), times.begin() + times.size() / 2, times.end());
        std::printf("%-9s %12.0f                          %5.1f%%\n", gm_scale43::filterName(f), times[times.size() / 2],
                    lineSurvival(f));
    }
    { // box kernel orders (same output), as measured on the device in GUITION_DISPLAY_BENCH builds
        using gm_scale43::BoxKernel;
        const auto run = [&](auto fn, const char *name) {
            std::vector<double> t;
            for (int i = 0; i < 300; ++i) {
                const auto t0 = std::chrono::steady_clock::now();
                fn(images[0].px.data(), V, V, V / 4, out.data(), P);
                t.push_back(std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count());
            }
            std::nth_element(t.begin(), t.begin() + t.size() / 2, t.end());
            std::printf("box/%-5s %12.0f\n", name, t[t.size() / 2]);
        };
        run(gm_scale43::scaleBoxWith<BoxKernel::Blocks, true>, "block");
        run(gm_scale43::scaleBoxWith<BoxKernel::Rows, true>, "rows");
        run(gm_scale43::scaleBoxWith<BoxKernel::Cols, true>, "cols");
    }
    std::printf("\nPSNR vs Lanczos-3, dB (higher is closer)\n%-40s", "image");
    for (Filter f : filters)
        std::printf("%10s", gm_scale43::filterName(f));
    std::printf("\n");
    for (const auto &img : images) {
        std::vector<float> ref;
        lanczosReference(img.px, ref);
        std::string name = img.name.substr(img.name.find_last_of('/') + 1);
        std::printf("%-40s", name.c_str());
        for (Filter f : filters) {
            gm_scale43::scaleBlocks(f, false, img.px.data(), V, V, V / 4, out.data(), P);
            std::printf("%10.2f", psnr(out, ref));
            if (!writeDir.empty()) {
                const std::string stem = name.substr(0, name.find_last_of('.'));
                writeBmp(writeDir + "/" + stem + "-" + gm_scale43::filterName(f) + ".bmp", out);
            }
        }
        std::printf("\n");
    }
    return 0;
}
