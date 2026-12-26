// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/MaterialPatterns.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>

#include "opennurbs.h"
#include "opennurbs_zlib.h"  // the zlib opennurbs carries (z_ prefixed)

namespace dn::matlib {

namespace {

constexpr double kPi = 3.14159265358979323846;

// materials.js seeded(): the same numbers.
struct Rand {
    std::uint64_t s;
    explicit Rand(std::uint64_t seed) : s(seed % 2147483647ull ? seed % 2147483647ull : 1) {}
    double operator()()
    {
        s = (s * 16807ull) % 2147483647ull;
        return double(s) / 2147483647.0;
    }
};
// Smooth value noise in [0, 1], tileable over `cells`.
struct Noise {
    int cells;
    std::vector<double> g;
    Noise(Rand rand, int c) : cells(c), g(size_t(c) * size_t(c))
    {
        for (double& v : g) v = rand();
    }
    double at(long long i, long long j) const
    {
        const long long c = cells;
        return g[size_t(((j % c + c) % c) * c + ((i % c + c) % c))];
    }
    double operator()(double x, double y) const
    {
        const double fi = std::floor(x), fj = std::floor(y), fx = x - fi, fy = y - fj;
        const long long i = (long long)fi, j = (long long)fj;
        const double sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
        const double a = at(i, j) + (at(i + 1, j) - at(i, j)) * sx;
        const double b = at(i, j + 1) + (at(i + 1, j + 1) - at(i, j + 1)) * sx;
        return a + (b - a) * sy;
    }
};
double fbm(const Noise& n, double u, double v, std::initializer_list<double> scales)
{
    double s = 0, w = 0, a = 1;
    for (double k : scales) s += a * n(u * k, v * k), w += a, a *= 0.5;
    return s / w;
}
double clamp01(double v) { return std::min(1.0, std::max(0.0, v)); }
std::uint8_t byteOf(double v) { return std::uint8_t(std::lround(clamp01(v) * 255)); }

// greyCanvas(): a grey picture from f(u, v) in [0, 1], lo..hi the darkest and lightest.
PatternImage grey(int size, const std::function<double(double, double)>& f, double lo, double hi)
{
    PatternImage im;
    im.width = im.height = size, im.channels = 1;
    im.data.resize(size_t(size) * size_t(size));
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) im.data[size_t(y) * size_t(size) + size_t(x)] = byteOf(lo + (hi - lo) * clamp01(f(double(x) / size, double(y) / size)));
    return im;
}

// What the drawings use of a canvas: filled rectangles and shapes, edges softened by how much of a pixel is covered.
struct Canvas {
    int W, H;
    std::vector<float> px;  // RGB, 0..255
    Canvas(int w, int h, double r, double g, double b) : W(w), H(h), px(size_t(w) * size_t(h) * 3)
    {
        for (size_t k = 0; k < px.size(); k += 3) px[k] = float(r), px[k + 1] = float(g), px[k + 2] = float(b);
    }
    void blend(int x, int y, double cover, const std::array<double, 3>& c)
    {
        if (x < 0 || y < 0 || x >= W || y >= H || cover <= 0) return;
        float* p = &px[(size_t(y) * size_t(W) + size_t(x)) * 3];
        for (int k = 0; k < 3; ++k) p[k] = float(p[k] + (c[size_t(k)] - p[k]) * std::min(1.0, cover));
    }
    void rect(double x, double y, double w, double h, const std::array<double, 3>& c)
    {
        if (w <= 0 || h <= 0) return;
        const int x0 = std::max(0, int(std::floor(x))), x1 = std::min(W - 1, int(std::ceil(x + w)) - 1);
        const int y0 = std::max(0, int(std::floor(y))), y1 = std::min(H - 1, int(std::ceil(y + h)) - 1);
        for (int j = y0; j <= y1; ++j) {
            const double cy = std::min(double(j + 1), y + h) - std::max(double(j), y);
            for (int i = x0; i <= x1; ++i) blend(i, j, cy * (std::min(double(i + 1), x + w) - std::max(double(i), x)), c);
        }
    }
    // A shape by "is this point inside", within a box: 4 x 4 points a pixel.
    void shape(double bx0, double by0, double bx1, double by1, const std::function<bool(double, double)>& inside, const std::array<double, 3>& c)
    {
        const int x0 = std::max(0, int(std::floor(bx0))), x1 = std::min(W - 1, int(std::ceil(bx1)));
        const int y0 = std::max(0, int(std::floor(by0))), y1 = std::min(H - 1, int(std::ceil(by1)));
        for (int j = y0; j <= y1; ++j)
            for (int i = x0; i <= x1; ++i) {
                int hit = 0;
                for (int sy = 0; sy < 4; ++sy)
                    for (int sx = 0; sx < 4; ++sx) hit += inside(i + (sx + 0.5) / 4, j + (sy + 0.5) / 4) ? 1 : 0;
                if (hit) blend(i, j, hit / 16.0, c);
            }
    }
    void polygon(const std::vector<std::array<double, 2>>& p, const std::array<double, 3>& c)
    {
        if (p.size() < 3) return;
        double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
        for (const auto& q : p) x0 = std::min(x0, q[0]), x1 = std::max(x1, q[0]), y0 = std::min(y0, q[1]), y1 = std::max(y1, q[1]);
        shape(x0, y0, x1, y1, [&](double x, double y) {
            bool in = false;
            for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
                if ((p[i][1] > y) != (p[j][1] > y) && x < (p[j][0] - p[i][0]) * (y - p[i][1]) / (p[j][1] - p[i][1]) + p[i][0]) in = !in;
            return in;
        }, c);
    }
    void ellipse(double cx, double cy, double rx, double ry, double turn, const std::array<double, 3>& c)
    {
        const double r = std::max(rx, ry), cs = std::cos(turn), sn = std::sin(turn);
        shape(cx - r, cy - r, cx + r, cy + r, [&](double x, double y) {
            const double dx = x - cx, dy = y - cy, a = (dx * cs + dy * sn) / rx, b = (-dx * sn + dy * cs) / ry;
            return a * a + b * b <= 1;
        }, c);
    }
    PatternImage image(bool asGrey) const
    {
        PatternImage im;
        im.width = W, im.height = H, im.channels = asGrey ? 1 : 3;
        im.data.resize(size_t(W) * size_t(H) * size_t(im.channels));
        for (size_t k = 0, n = size_t(W) * size_t(H); k < n; ++k) {
            if (asGrey) im.data[k] = std::uint8_t(std::lround(std::clamp(px[k * 3], 0.f, 255.f)));
            else
                for (int ch = 0; ch < 3; ++ch) im.data[k * 3 + size_t(ch)] = std::uint8_t(std::lround(std::clamp(px[k * 3 + size_t(ch)], 0.f, 255.f)));
        }
        return im;
    }
};
std::array<double, 3> greyOf(double v)
{
    const double g = std::round(clamp01(v) * 255);
    return {g, g, g};
}
std::array<double, 3> hexRgb(const char* hex)
{
    const unsigned long v = std::strtoul(hex[0] == '#' ? hex + 1 : hex, nullptr, 16);
    return {double((v >> 16) & 255), double((v >> 8) & 255), double(v & 255)};
}

// ---- the drawings (materials.js `textures`)
Pattern concrete()
{
    const Noise n(Rand(11), 64);
    Pattern p;
    p.key = "concrete";
    p.map = grey(512, [&](double u, double v) { return 0.55 * fbm(n, u, v, {4, 8, 16, 32, 64}) + 0.45 * n(std::fmod(u * 64 * 7.3, 64.0), std::fmod(v * 64 * 7.3, 64.0)); }, 0.78, 1.0);
    p.roughness = p.map;
    p.w = p.h = 2;
    return p;
}
Pattern stone()
{
    const Noise n(Rand(23), 64);
    Rand r(5);
    std::vector<float> speck(512 * 512);
    for (float& s : speck) s = r() < 0.04 ? float(r()) : 0.f;
    Pattern p;
    p.key = "stone";
    p.map = grey(512, [&](double u, double v) {
        const double vein = std::abs(std::sin((u + 0.35 * fbm(n, u, v, {4, 8, 16})) * kPi * 6));
        return 0.88 - 0.12 * std::pow(1 - vein, 8) - 0.4 * speck[size_t(std::floor(v * 512)) * 512 + size_t(std::floor(u * 512))] + 0.08 * fbm(n, u, v, {16, 32});
    }, 0.7, 1.0);
    p.w = p.h = 1.5;
    return p;
}
Pattern wood()
{
    const Noise n(Rand(37), 64);
    Pattern p;
    p.key = "wood";
    p.map = grey(512, [&](double u, double v) {
        const double w = v * 18 + 2.5 * fbm(n, u * 0.25, v, {4, 8});
        const double ring = 0.5 + 0.5 * std::sin(w * kPi * 2);
        return 0.55 + 0.3 * std::pow(ring, 3) + 0.15 * n(u * 64, v * 4);
    }, 0.55, 1.0);
    p.w = p.h = 1;
    return p;
}
Pattern brick()
{
    const int size = 512;
    Canvas c(size, size, 0xc9, 0xc3, 0xb8);
    Rand rand(53);
    const double px = size / 0.9, bw = 0.225 * px, bh = 0.075 * px, joint = 0.01 * px;
    for (int row = 0; row * bh < size; ++row)
        for (int col = -1; col * bw < size + bw; ++col) {
            const double x = col * bw + (row % 2 ? bw / 2 : 0), y = row * bh;
            const double k = 0.75 + 0.25 * rand();
            c.rect(x + joint / 2, y + joint / 2, bw - joint, bh - joint, {std::round(255 * k), std::round(255 * k * 0.97), std::round(255 * k * 0.95)});
        }
    Pattern p;
    p.key = "brick";
    p.map = c.image(false);
    p.w = p.h = 0.9;
    return p;
}
Pattern brushed()
{
    Rand r(71);
    std::vector<double> rows(512);
    for (double& v : rows) v = r();
    Pattern p;
    p.key = "brushed";
    p.roughness = grey(512, [&](double, double v) { return rows[size_t(std::floor(v * 512))]; }, 0.25, 0.55);
    p.w = p.h = 0.5;
    return p;
}

// ---- the drawings (materials.js `T`)
struct GridSpec {
    double w, h, joint, offset, vary, jointShade;
    int cols = 0, rows = 0;
    bool grain = false;
};
Pattern grid(const std::string& key, const GridSpec& o)
{
    const int cols = o.cols ? o.cols : std::max(1, int(std::lround(1.2 / o.w))), rows = o.rows ? o.rows : std::max(2, 2 * int(std::lround(0.6 / o.h)));
    const double ax = cols * o.w, ay = rows * o.h;
    const int W = 512, H = std::max(16, std::min(1024, int(std::lround(W * ay / ax))));
    const auto ground = greyOf(std::min(1.0, o.jointShade * 0.8));
    Canvas c(W, H, ground[0], ground[1], ground[2]);
    Rand rand(std::uint64_t(key.size()) * 977 + 13);
    const double px = W / ax, py = H / ay;
    const Noise n(Rand(41), 64);
    for (int r = 0; r < rows; ++r)
        for (int k = -1; k <= cols; ++k) {
            const double x = (k + (r % 2 ? o.offset : 0)) * o.w * px, y = r * o.h * py, j = o.joint / 2;
            const double v = 1 - o.vary * rand();
            const double x0 = x + j * px, y0 = y + j * py, w = o.w * px - 2 * j * px, h = o.h * py - 2 * j * py;
            if (!o.grain) {
                c.rect(x0, y0, w, h, greyOf(v));
                continue;
            }
            for (int yy = int(std::floor(y0)); yy < y0 + h; ++yy) {
                const double g = 0.82 + 0.18 * n((double(yy) / H) * 64 * 3 + r * 7.1, k * 3.3);
                c.rect(x0, yy, w, 1, greyOf(v * g));
            }
        }
    Pattern p;
    p.key = "grid:" + key;
    p.map = c.image(true);
    p.w = ax, p.h = ay;
    return p;
}
Pattern boards(const std::string& key, double width, double length, double gap, double jointShade, bool grain)
{
    GridSpec o{length, width, gap, 0.37, 0.18, jointShade, 1, std::max(2, 2 * int(std::lround(0.6 / width))), grain};
    return grid(key, o);
}
Pattern stripes(const std::string& key, double period, double line, char dir, double lo, double hi, bool asRoughness, bool smooth)
{
    const int count = std::max(1, int(std::lround(0.5 / period)));
    const double across = count * period;
    PatternImage im = grey(256, [&](double u, double v) {
        const double t = std::fmod((dir == 'h' ? v : u) * count, 1.0);
        if (smooth) return 0.5 + 0.5 * std::cos(t * 2 * kPi);
        return t * period < line ? 0.0 : 1.0;
    }, lo, hi);
    Pattern p;
    p.key = "stripes:" + key;
    (asRoughness ? p.roughness : p.map) = std::move(im);
    p.w = p.h = across;
    return p;
}
Pattern speckle(const std::string& key, double density, double lo, double hi, double size)
{
    const double across = std::min(1.0, std::max(0.12, size * 60));
    const int W = 512;
    const double px = W / across;
    const auto ground = greyOf(hi);
    Canvas c(W, W, ground[0], ground[1], ground[2]);
    Rand rand(std::uint64_t(key.size()) * 131 + 7);
    const double r = std::max(0.8, size * px * 0.5);
    const long count = std::lround(density * W * W / (kPi * r * r));
    for (long i = 0; i < count; ++i) {
        const double x = rand() * W, y = rand() * W, rr = r * (0.5 + rand());
        const auto col = greyOf(lo + (hi - lo) * rand());
        for (int dx : {0, -W, W})
            for (int dy : {0, -W, W}) {  // across the edges: it tiles
                if (x + dx < -rr || x + dx > W + rr || y + dy < -rr || y + dy > W + rr) continue;
                const double ry = rr * (0.6 + 0.4 * rand()), turn = rand() * kPi;
                c.ellipse(x + dx, y + dy, rr, ry, turn, col);
            }
    }
    Pattern p;
    p.key = "speckle:" + key;
    p.map = c.image(true);
    p.w = p.h = across;
    return p;
}
Pattern noise(const std::string& key, double across, double lo, double hi, bool asMap)
{
    const Noise n(Rand(std::uint64_t(key.size()) * 53 + 3), 64);
    PatternImage im = grey(512, [&](double u, double v) { return fbm(n, u, v, {4, 8, 16, 32, 64}); }, lo, hi);
    Pattern p;
    p.key = "noise:" + key;
    (asMap ? p.map : p.roughness) = std::move(im);
    p.w = p.h = across;
    return p;
}
Pattern paint(const std::string& key, std::initializer_list<const char*> palette, double across)
{
    const Noise n(Rand(std::uint64_t(key.size()) * 71 + 5), 64), m(Rand(std::uint64_t(key.size()) * 19 + 2), 64);
    std::vector<std::array<double, 3>> cols;
    for (const char* h : palette) cols.push_back(hexRgb(h));
    Pattern p;
    p.key = "paint:" + key;
    p.map.width = p.map.height = 512, p.map.channels = 3;
    p.map.data.resize(512 * 512 * 3);
    for (int y = 0; y < 512; ++y)
        for (int x = 0; x < 512; ++x) {
            const double u = x / 512.0, v = y / 512.0;
            const double t = clamp01(fbm(n, u, v, {4, 8, 16, 32}) * 1.4 - 0.2) * double(cols.size() - 1);
            const size_t i = std::min(cols.size() - 2, size_t(std::floor(t)));
            const double f = t - double(i), grain = 0.85 + 0.3 * m(std::fmod(u * 64 * 5.7, 64.0), std::fmod(v * 64 * 5.7, 64.0));
            p.ownColours = true;
            for (size_t ch = 0; ch < 3; ++ch)
                p.map.data[(size_t(y) * 512 + size_t(x)) * 3 + ch] =
                    std::uint8_t(std::nearbyint(std::min(255.0, (cols[i][ch] + (cols[i + 1][ch] - cols[i][ch]) * f) * grain)));  // as a canvas's bytes round
        }
    p.w = p.h = across;
    return p;
}
Pattern dots(const std::string& key, double pitch, double r, bool asRoughness)
{
    const int count = std::max(2, 2 * int(std::lround(0.1 / pitch)));
    const double across = count * pitch;
    const int W = 512;
    const double px = W / across;
    const auto ground = asRoughness ? greyOf(0.03) : std::array<double, 3>{255, 255, 255};
    const std::array<double, 3> ink = asRoughness ? std::array<double, 3>{255, 255, 255} : std::array<double, 3>{0, 0, 0};
    Canvas c(W, W, ground[0], ground[1], ground[2]);
    for (int j = 0; j <= count; ++j)
        for (int i = -1; i <= count; ++i) c.ellipse((i + (j % 2 ? 0.5 : 0) + 0.5) * pitch * px, (j + 0.5) * pitch * px, r * px, r * px, 0, ink);
    Pattern p;
    p.key = "dots:" + key;
    (asRoughness ? p.roughness : p.alpha) = c.image(true);
    p.w = p.h = across;
    return p;
}
Pattern diamond(const std::string& key, double pitch, double h)
{
    const int cols = std::max(2, int(std::lround(0.3 / pitch))), rows = 2 * std::max(1, int(std::lround(0.15 / h)));
    const double ax = cols * pitch, ay = rows * h;
    const int W = 512, H = int(std::lround(W * ay / ax));
    Canvas c(W, H, 255, 255, 255);
    const double sx = W / ax, sy = H / ay;
    for (int j = 0; j <= rows; ++j)
        for (int i = -1; i <= cols; ++i) {
            const double cx = (i + (j % 2 ? 0.5 : 0)) * pitch * sx, cy = j * h * sy, hw = pitch * sx * 0.36, hh = h * sy * 0.36;
            c.polygon({{cx - hw, cy}, {cx, cy - hh}, {cx + hw, cy}, {cx, cy + hh}}, {0, 0, 0});
        }
    Pattern p;
    p.key = "diamond:" + key;
    p.alpha = c.image(true);
    p.w = ax, p.h = ay;
    return p;
}
Pattern veins(const std::string& key, double across, double strength)
{
    const Noise n(Rand(29), 64);
    Pattern p;
    p.key = "veins:" + key;
    p.map = grey(512, [&](double u, double v) {
        const double vein = std::abs(std::sin((u * 1.5 + v * 0.6 + 0.6 * fbm(n, u, v, {2, 4, 8, 16})) * kPi * 4));
        return 1 - strength * std::pow(1 - vein, 14) - 0.05 * fbm(n, u, v, {16, 32});
    }, 0.4, 1.0);
    p.w = p.h = across;
    return p;
}
Pattern travertine(const std::string& key, double across)
{
    const Noise n(Rand(61), 64), q(Rand(62), 64);
    Pattern p;
    p.key = "travertine:" + key;
    p.map = grey(512, [&](double u, double v) {
        const double band = 0.9 + 0.08 * std::sin((v * 22 + 1.5 * fbm(n, u, v, {2, 4})) * kPi);
        const double pore = q(std::fmod(u * 64 * 2, 64.0), std::fmod(v * 64 * 9, 64.0)) > 0.8 ? 0.55 : 1;
        return band * pore;
    }, 0.55, 1.0);
    p.w = p.h = across;
    return p;
}
Pattern slate(const std::string& key, double across)
{
    const Noise n(Rand(67), 64);
    Pattern p;
    p.key = "slate:" + key;
    p.map = grey(512, [&](double u, double v) { return 0.75 + 0.25 * n(u * 3 * 4, std::fmod(v * 64 * 0.9, 64.0)) * fbm(n, u, v, {4, 8}); }, 0.6, 1.0);
    p.w = p.h = across;
    return p;
}
Pattern terrazzo(const std::string& key, double across)
{
    Canvas c(512, 512, 0xe7, 0xe3, 0xdb);
    Rand rand(83);
    const char* chips[] = {"#9a958d", "#5d5a56", "#c9b79a", "#f4f2ee", "#b08f78", "#7b8a8c"};
    for (int i = 0; i < 1400; ++i) {
        const double x = rand() * 512, y = rand() * 512, r = 1.5 + rand() * rand() * 9;
        const auto col = hexRgb(chips[size_t(std::floor(rand() * 6))]);
        const int k = 5 + int(std::floor(rand() * 3));
        std::vector<std::array<double, 2>> pts;
        for (int j = 0; j < k; ++j) {
            const double a = (double(j) / k) * 2 * kPi, rr = r * (0.6 + 0.5 * rand());
            pts.push_back({x + std::cos(a) * rr, y + std::sin(a) * rr});
        }
        c.polygon(pts, col);
    }
    Pattern p;
    p.key = "terrazzo:" + key;
    p.ownColours = true;
    p.map = c.image(false);
    p.w = p.h = across;
    return p;
}

// ---- which material draws what (materials.js `presets`)
using Recipe = std::function<Pattern()>;
const std::map<std::string, Recipe>& recipes()
{
    static const std::map<std::string, Recipe> r = [] {
        std::map<std::string, Recipe> m;
        auto G = [](double w, double h, double joint, double offset, double vary, double jointShade, int cols = 0, int rows = 0) {
            return GridSpec{w, h, joint, offset, vary, jointShade, cols, rows, false};
        };
        // Glass
        m["fritted glass"] = [] { return dots("frit", 0.006, 0.0022, true); };
        m["channel glass"] = [] { return stripes("channel", 0.262, 0.03, 'v', 0.25, 0.55, true, false); };
        m["glass block"] = [G] { return grid("glassblock", G(0.19, 0.19, 0.01, 0, 0.05, 0.55)); };
        // Metal
        m["brushed steel"] = m["brushed stainless steel"] = brushed;
        m["corten steel"] = [] { return paint("corten", {"#5e2c17", "#8a4a2b", "#a65e33", "#6f3a22"}, 1.2); };
        m["zinc"] = [] { return noise("zinc", 1.5, 0.85, 1, false); };
        m["copper patina"] = [] { return paint("patina", {"#4f8f78", "#7cb39b", "#93c2ad", "#5d7b5c"}, 1.5); };
        m["galvanised steel"] = [] { return speckle("spangle", 0.4, 0.82, 1, 0.02); };
        m["perforated metal"] = [] { return dots("perforated", 0.02, 0.0065, false); };
        m["expanded metal mesh"] = [] { return diamond("expanded", 0.06, 0.03); };
        m["corrugated metal"] = [] { return stripes("corrugated", 0.076, 0.038, 'v', 0.62, 0.82, false, true); };
        // Concrete
        m["concrete"] = concrete;
        m["smooth concrete"] = [] { return noise("smoothconcrete", 2.4, 0.88, 1, true); };
        m["board-formed concrete"] = [] { return boards("boardformed", 0.15, 2.4, 0.004, 0.86, true); };
        m["polished concrete"] = [] { return speckle("polishedconcrete", 0.12, 0.78, 1, 0.003); };
        m["precast concrete"] = [] { return noise("precast", 3, 0.92, 1, true); };
        m["exposed aggregate concrete"] = [] { return speckle("aggregate", 0.6, 0.55, 1, 0.006); };
        m["grc"] = [] { return noise("grc", 1.2, 0.92, 1, true); };
        // Stone
        m["stone"] = m["marble"] = stone;
        m["veined white marble"] = [] { return veins("veined", 1.2, 0.55); };
        m["travertine"] = [] { return travertine("travertine", 0.8); };
        m["limestone"] = [] { return noise("limestone", 1.2, 0.86, 1, true); };
        m["light granite"] = [] { return speckle("granitelight", 0.5, 0.45, 1, 0.004); };
        m["dark granite"] = [] { return speckle("granitedark", 0.45, 0.45, 1, 0.004); };
        m["slate"] = [] { return slate("slate", 1); };
        m["terrazzo"] = [] { return terrazzo("terrazzo", 0.6); };
        m["basalt"] = [] { return speckle("basalt", 0.25, 0.7, 1, 0.002); };
        // Wood
        m["wood"] = m["oak"] = m["walnut"] = m["larch"] = m["cedar"] = m["plywood"] = wood;
        m["charred timber"] = [G] { return grid("charred", G(0.05, 0.022, 0.004, 0.37, 0.45, 0.25, 24, 48)); };
        m["bamboo"] = [] { return boards("bamboo", 0.02, 0.5, 0.0015, 0.8, true); };
        m["clt"] = [] { return boards("clt", 0.16, 3, 0.0015, 0.9, true); };
        m["teak decking"] = [] { return boards("teak", 0.145, 1.8, 0.008, 0.25, true); };
        // Masonry and tile
        m["brick"] = m["red brick"] = m["white brick"] = m["grey brick"] = m["dark brick"] = brick;
        m["clay tile"] = [G] { return grid("claytile", G(0.3, 0.3, 0.006, 0, 0.2, 0.9)); };
        m["ceramic tile"] = [G] { return grid("ceramictile", G(0.3, 0.3, 0.003, 0, 0.03, 0.75)); };
        m["glazed tile"] = [G] { return grid("glazedtile", G(0.1, 0.1, 0.003, 0, 0.15, 1.6)); };
        // Plaster
        m["lime plaster"] = [] { return noise("lime", 1.6, 0.88, 1, true); };
        m["stucco"] = [] { return speckle("stucco", 0.7, 0.8, 1, 0.002); };
        m["microcement"] = [] { return noise("microcement", 2, 0.82, 1, true); };
        // Roof
        m["clay roof tile"] = [G] { return grid("rooftile", G(0.2, 0.32, 0.012, 0.5, 0.3, 0.45)); };
        m["standing seam metal"] = [] { return stripes("standingseam", 0.5, 0.012, 'v', 0.5, 0.54, false, false); };
        m["green roof"] = [] { return paint("greenroof", {"#3e5a26", "#5b7a3a", "#7b9046", "#8c7c4a"}, 0.8); };
        m["gravel roof"] = [] { return speckle("gravelroof", 0.9, 0.5, 1, 0.008); };
        m["slate roof"] = [G] { return grid("slateroof", G(0.3, 0.2, 0.008, 0.5, 0.25, 0.5)); };
        // Ground
        m["asphalt"] = [] { return speckle("asphalt", 0.5, 0.6, 1, 0.003); };
        m["concrete pavers"] = [G] { return grid("pavers", G(0.6, 0.3, 0.006, 0.5, 0.12, 0.6)); };
        m["granite setts"] = [G] { return grid("setts", G(0.1, 0.1, 0.012, 0.5, 0.35, 0.45)); };
        m["grass"] = [] { return paint("grass", {"#3f6b25", "#5e8a3a", "#6f9a42", "#4c7a2e"}, 0.6); };
        m["gravel"] = [] { return speckle("gravel", 0.95, 0.45, 1, 0.01); };
        m["sand"] = [] { return noise("sand", 2, 0.85, 1, true); };
        m["soil"] = [] { return noise("soil", 1, 0.7, 1, true); };
        m["snow"] = [] { return noise("snow", 3, 0.92, 1, true); };
        // Plastic and membranes
        m["twin-wall polycarbonate"] = [] { return stripes("twinwall", 0.011, 0.0012, 'v', 0.2, 0.45, true, false); };
        m["epdm"] = [] { return noise("epdm", 2, 0.9, 1, false); };
        return m;
    }();
    return r;
}
std::string lowerTrim(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    s = s.substr(a);
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

void be32(std::string& out, std::uint32_t v)
{
    for (int k = 3; k >= 0; --k) out += char((v >> (8 * k)) & 0xff);
}
void chunk(std::string& out, const char* type, const std::string& data)
{
    be32(out, std::uint32_t(data.size()));
    const std::string body = std::string(type, 4) + data;
    out += body;
    be32(out, std::uint32_t(::crc32(0L, reinterpret_cast<const Bytef*>(body.data()), uInt(body.size()))));
}

}  // namespace

Pattern drawPattern(const std::string& presetId)
{
    const auto& r = recipes();
    const auto it = r.find(lowerTrim(presetId));
    return it == r.end() ? Pattern{} : it->second();
}

std::vector<std::string> patternPresets()
{
    std::vector<std::string> names;
    for (const auto& [k, v] : recipes()) names.push_back(k);
    return names;
}

std::string patternPng(const PatternImage& im)
{
    if (im.empty() || (im.channels != 1 && im.channels != 3 && im.channels != 4)) return {};
    const size_t row = size_t(im.width) * size_t(im.channels);
    std::string raw;
    raw.reserve(size_t(im.height) * (row + 1));
    for (int y = 0; y < im.height; ++y) {
        raw += char(0);
        raw.append(reinterpret_cast<const char*>(im.data.data()) + size_t(y) * row, row);
    }
    uLongf len = compressBound(uLong(raw.size()));
    std::string z(len, '\0');
    if (compress2(reinterpret_cast<Bytef*>(z.data()), &len, reinterpret_cast<const Bytef*>(raw.data()), uLong(raw.size()), 6) != Z_OK) return {};
    z.resize(len);
    std::string out("\x89PNG\r\n\x1a\n", 8);
    std::string ihdr;
    be32(ihdr, std::uint32_t(im.width));
    be32(ihdr, std::uint32_t(im.height));
    ihdr += char(8), ihdr += char(im.channels == 1 ? 0 : im.channels == 3 ? 2 : 6), ihdr += char(0), ihdr += char(0), ihdr += char(0);
    chunk(out, "IHDR", ihdr);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", "");
    return out;
}

namespace {
std::filesystem::path patternFolder()
{
    std::error_code ec;
    const auto folder = std::filesystem::temp_directory_path(ec) / "sophicfire_patterns_1";
    std::filesystem::create_directories(folder, ec);
    return folder;
}
std::string stemOf(const std::string& key)
{
    std::string stem = key;
    for (char& c : stem)
        if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
    return stem;
}
std::mutex& filesMutex()
{
    static std::mutex m;
    return m;
}
// Writes the image once a run (called under filesMutex): a file this run wrote (another material of the same drawing) is
// kept; one left by an earlier run is written anew, so a drawing changed in a later version never shows its old picture.
std::string writeOnce(const std::filesystem::path& path, const PatternImage& im)
{
    static std::atomic<unsigned> counter{0};
    static std::set<std::string> written;
    std::error_code ec;
    if (written.count(path.string()) && std::filesystem::exists(path, ec) && std::filesystem::file_size(path, ec) > 0) return path.string();
    const std::string bytes = patternPng(im);
    if (bytes.empty()) return {};
    auto part = path;
    part += ".part" + std::to_string(counter++);
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), std::streamsize(bytes.size()));
        if (!out) return {};
    }
    std::filesystem::rename(part, path, ec);
    if (ec) return {};
    written.insert(path.string());
    return path.string();
}
}  // namespace

std::string patternFileTinted(const std::string& presetId, int r, int g, int b)
{
    const std::string id = lowerTrim(presetId);
    if (!recipes().count(id)) return {};
    std::lock_guard<std::mutex> lock(filesMutex());
    char hex[16];
    std::snprintf(hex, sizeof hex, "%02x%02x%02x", std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255));
    static std::map<std::string, std::string> done;  // material and colour -> file
    const std::string doneKey = id + "#" + hex;
    std::error_code ec;
    if (auto it = done.find(doneKey); it != done.end() && std::filesystem::exists(std::filesystem::u8path(it->second), ec)) return it->second;
    const Pattern p = drawPattern(id);
    const PatternImage& src = p.alpha.empty() ? p.map : p.alpha;
    if (src.empty()) return {};
    // image x colour in linear light, back to sRGB
    double lin[256];
    for (int k = 0; k < 256; ++k) lin[k] = k <= 10 ? k / 255.0 / 12.92 : std::pow((k / 255.0 + 0.055) / 1.055, 2.4);
    auto back = [](double v) { return byteOf(v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055); };
    const int tint[3] = {std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255)};
    std::uint8_t table[3][256];
    for (int ch = 0; ch < 3; ++ch)
        for (int k = 0; k < 256; ++k) table[ch][k] = back(lin[k] * lin[tint[ch]]);
    const bool holes = !p.alpha.empty();
    PatternImage out;
    out.width = src.width, out.height = src.height, out.channels = holes ? 4 : 3;
    out.data.resize(size_t(out.width) * size_t(out.height) * size_t(out.channels));
    for (size_t k = 0, n = size_t(out.width) * size_t(out.height); k < n; ++k) {
        std::uint8_t* q = &out.data[k * size_t(out.channels)];
        if (holes) {
            for (int ch = 0; ch < 3; ++ch) q[ch] = table[ch][255];
            q[3] = src.data[k] >= 128 ? 255 : 0;
        } else
            for (int ch = 0; ch < 3; ++ch) q[ch] = table[ch][src.data[k * size_t(src.channels) + size_t(src.channels == 1 ? 0 : ch)]];
    }
    const std::string file = writeOnce(patternFolder() / (stemOf(p.key) + (holes ? "_holes_" : "_") + hex + ".png"), out);
    if (!file.empty()) done[doneKey] = file;
    return file;
}

PatternFiles patternFiles(const std::string& presetId)
{
    static std::map<std::string, PatternFiles> done;  // by the material's name
    const std::string id = lowerTrim(presetId);
    if (!recipes().count(id)) return {};
    std::lock_guard<std::mutex> lock(filesMutex());
    if (auto it = done.find(id); it != done.end()) {
        std::error_code ec;
        const std::string& one = it->second.map.empty() ? it->second.roughnessMap : it->second.map;
        if (std::filesystem::exists(std::filesystem::u8path(one), ec)) return it->second;
    }
    const Pattern p = drawPattern(id);
    PatternFiles f;
    if (!p.any()) return f;
    const auto folder = patternFolder();
    const std::string stem = stemOf(p.key);
    auto write = [&](const std::string& name, const PatternImage& im) { return writeOnce(folder / name, im); };
    f.w = p.w, f.h = p.h, f.ownColours = p.ownColours;
    if (!p.alpha.empty()) {
        // The holes go in the alpha of a white image (the colour is the object's).
        PatternImage rgba;
        rgba.width = p.alpha.width, rgba.height = p.alpha.height, rgba.channels = 4;
        rgba.data.assign(size_t(rgba.width) * size_t(rgba.height) * 4, 255);
        for (size_t k = 0, n = size_t(rgba.width) * size_t(rgba.height); k < n; ++k) rgba.data[k * 4 + 3] = p.alpha.data[k] >= 128 ? 255 : 0;
        f.map = write(stem + "_holes.png", rgba);
        f.cutout = !f.map.empty();
    } else if (!p.map.empty())
        f.map = write(stem + ".png", p.map);
    if (!p.roughness.empty()) {
        f.roughnessMap = write(stem + (p.map.empty() ? ".png" : "_roughness.png"), p.roughness);
        PatternImage packed;
        packed.width = p.roughness.width, packed.height = p.roughness.height, packed.channels = 3;
        packed.data.resize(size_t(packed.width) * size_t(packed.height) * 3);
        for (size_t k = 0, n = size_t(packed.width) * size_t(packed.height); k < n; ++k)
            packed.data[k * 3] = 255, packed.data[k * 3 + 1] = p.roughness.data[k], packed.data[k * 3 + 2] = 255;
        f.roughnessPacked = write(stem + "_orm.png", packed);
    }
    done[id] = f;
    return f;
}

}  // namespace dn::matlib
