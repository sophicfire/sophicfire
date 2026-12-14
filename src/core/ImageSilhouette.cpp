// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39G1 (docs/commands/batch39_plan.md): the object's silhouette on a reference image, and a model's against it
// (see ImageSilhouette.h).
#include "core/ImageSilhouette.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace dn {

namespace {

double rgbDistance(std::uint32_t a, std::uint32_t b)
{
    const double dr = double((a >> 16) & 0xff) - double((b >> 16) & 0xff);
    const double dg = double((a >> 8) & 0xff) - double((b >> 8) & 0xff);
    const double db = double(a & 0xff) - double(b & 0xff);
    return std::sqrt(dr * dr + dg * dg + db * db);
}

std::uint32_t binOf(std::uint32_t c) { return ((c >> 20) & 0xf) << 8 | ((c >> 12) & 0xf) << 4 | ((c >> 4) & 0xf); }

// A binary image of w x h, rows from the top.
using Bits = std::vector<unsigned char>;

// Erosion (all of the (2r+1)^2 square set; outside counts as unset) or dilation (any set), separably.
Bits squareFilter(const Bits& in, int w, int h, int r, bool erode)
{
    if (r <= 0) return in;
    Bits tmp(in.size()), out(in.size());
    for (int y = 0; y < h; ++y) {
        // Runs along the row: a sliding count of set pixels in the window.
        int count = 0;
        const size_t row = size_t(y) * size_t(w);
        for (int x = -r; x < w; ++x) {
            const int add = x + r, drop = x - r - 1;
            if (add < w && in[row + size_t(add)]) ++count;
            if (drop >= 0 && in[row + size_t(drop)]) --count;
            if (x < 0) continue;
            const int lo = std::max(0, x - r), hi = std::min(w - 1, x + r), full = 2 * r + 1;
            const bool inside = hi - lo + 1 == full;
            tmp[row + size_t(x)] = erode ? (inside && count == full) : count > 0;
        }
    }
    for (int x = 0; x < w; ++x) {
        int count = 0;
        for (int y = -r; y < h; ++y) {
            const int add = y + r, drop = y - r - 1;
            if (add < h && tmp[size_t(add) * size_t(w) + size_t(x)]) ++count;
            if (drop >= 0 && tmp[size_t(drop) * size_t(w) + size_t(x)]) --count;
            if (y < 0) continue;
            const int lo = std::max(0, y - r), hi = std::min(h - 1, y + r), full = 2 * r + 1;
            const bool inside = hi - lo + 1 == full;
            out[size_t(y) * size_t(w) + size_t(x)] = erode ? (inside && count == full) : count > 0;
        }
    }
    return out;
}

// Connected pieces (8 neighbours) of `in`: a label each (-1 unset), and their sizes.
std::vector<int> pieces(const Bits& in, int w, int h, std::vector<int>& sizes, bool eight = true)
{
    std::vector<int> label(in.size(), -1);
    sizes.clear();
    std::vector<int> stack;
    for (size_t s = 0; s < in.size(); ++s) {
        if (!in[s] || label[s] >= 0) continue;
        const int id = int(sizes.size());
        int n = 0;
        stack.assign(1, int(s));
        label[s] = id;
        while (!stack.empty()) {
            const int i = stack.back();
            stack.pop_back();
            ++n;
            const int x = i % w, y = i / w;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!eight && dx && dy) continue;
                    const int X = x + dx, Y = y + dy;
                    if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                    const size_t j = size_t(Y) * size_t(w) + size_t(X);
                    if (in[j] && label[j] < 0) label[j] = id, stack.push_back(int(j));
                }
        }
        sizes.push_back(n);
    }
    return label;
}

int largestOf(const std::vector<int>& sizes)
{
    int best = -1;
    for (size_t i = 0; i < sizes.size(); ++i)
        if (best < 0 || sizes[i] > sizes[size_t(best)]) best = int(i);
    return best;
}

// Distance (pixels) from each pixel to the nearest set one (two-pass chamfer, 1 and sqrt 2).
std::vector<float> chamfer(const Bits& m, int w, int h)
{
    const float big = 1e9f, d1 = 1.0f, d2 = 1.41421356f;
    std::vector<float> d(m.size(), big);
    for (size_t i = 0; i < m.size(); ++i)
        if (m[i]) d[i] = 0;
    auto at = [&](int y, int x) -> float& { return d[size_t(y) * size_t(w) + size_t(x)]; };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float& v = at(y, x);
            if (x > 0) v = std::min(v, at(y, x - 1) + d1);
            if (y > 0) {
                v = std::min(v, at(y - 1, x) + d1);
                if (x > 0) v = std::min(v, at(y - 1, x - 1) + d2);
                if (x + 1 < w) v = std::min(v, at(y - 1, x + 1) + d2);
            }
        }
    for (int y = h - 1; y >= 0; --y)
        for (int x = w - 1; x >= 0; --x) {
            float& v = at(y, x);
            if (x + 1 < w) v = std::min(v, at(y, x + 1) + d1);
            if (y + 1 < h) {
                v = std::min(v, at(y + 1, x) + d1);
                if (x + 1 < w) v = std::min(v, at(y + 1, x + 1) + d2);
                if (x > 0) v = std::min(v, at(y + 1, x - 1) + d2);
            }
        }
    return d;
}

Bits boundaryOf(const Bits& m, int w, int h)
{
    Bits b(m.size(), 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t(y) * size_t(w) + size_t(x);
            if (!m[i]) continue;
            b[i] = x == 0 || y == 0 || x == w - 1 || y == h - 1 || !m[i - 1] || !m[i + 1] || !m[i - size_t(w)] || !m[i + size_t(w)];
        }
    return b;
}

}  // namespace

std::vector<BackdropColour> backdropColours(const RgbImage& img)
{
    std::vector<BackdropColour> out;
    if (img.empty()) return out;
    // The border as one loop of pixels; only runs of 6 or more of one colour step count (a grid line or an axis
    // crossing the border is not the backdrop).
    std::vector<std::uint32_t> loop;
    const int W = img.width, H = img.height;
    for (int x = 0; x < W; ++x) loop.push_back(img.at(x, 0));
    for (int y = 1; y < H; ++y) loop.push_back(img.at(W - 1, y));
    for (int x = W - 2; x >= 0 && H > 1; --x) loop.push_back(img.at(x, H - 1));
    for (int y = H - 2; y >= 1 && W > 1; --y) loop.push_back(img.at(0, y));
    struct Acc {
        int n = 0;
        double s[3] = {0, 0, 0};
    };
    std::map<std::uint32_t, Acc> bins;
    std::vector<char> counted(loop.size(), 0);
    int total = 0;
    for (size_t i = 0; i < loop.size();) {
        size_t j = i;
        const std::uint32_t k = binOf(loop[i]);
        while (j < loop.size() && binOf(loop[j]) == k) ++j;
        if (j - i >= 6 || j - i == loop.size()) {
            for (size_t q = i; q < j; ++q) {
                Acc& a = bins[k];
                ++a.n;
                a.s[0] += (loop[q] >> 16) & 0xff, a.s[1] += (loop[q] >> 8) & 0xff, a.s[2] += loop[q] & 0xff;
                counted[q] = 1;
                ++total;
            }
        }
        i = j;
    }
    if (!total) {  // all short runs (noise): every bin
        for (std::uint32_t c : loop) {
            Acc& a = bins[binOf(c)];
            ++a.n;
            a.s[0] += (c >> 16) & 0xff, a.s[1] += (c >> 8) & 0xff, a.s[2] += c & 0xff;
            ++total;
        }
        std::fill(counted.begin(), counted.end(), 1);
    }
    std::map<std::uint32_t, size_t> index;
    for (const auto& [k, a] : bins) {
        if (a.n < 0.02 * total) continue;
        BackdropColour c;
        c.colour = std::uint32_t(std::lround(a.s[0] / a.n)) << 16 | std::uint32_t(std::lround(a.s[1] / a.n)) << 8 | std::uint32_t(std::lround(a.s[2] / a.n));
        c.share = double(a.n) / total;
        index[k] = out.size();
        out.push_back(c);
    }
    for (size_t q = 0; q < loop.size(); ++q) {
        if (!counted[q]) continue;
        const auto it = index.find(binOf(loop[q]));
        if (it == index.end()) continue;
        BackdropColour& c = out[it->second];
        c.spread = std::min(24.0, std::max(c.spread, rgbDistance(loop[q], c.colour)));
    }
    std::sort(out.begin(), out.end(), [](const BackdropColour& a, const BackdropColour& b) { return a.share > b.share; });
    return out;
}

double backdropDistance(const std::vector<BackdropColour>& backdrop, std::uint32_t pixel)
{
    double best = 1e9;
    const double pr = double((pixel >> 16) & 0xff), pg = double((pixel >> 8) & 0xff), pb = double(pixel & 0xff);
    for (const BackdropColour& c : backdrop) {
        // A tinted backdrop (green and blue apart from red): its own shades (its grid's floor and lines, a shadow on
        // it) have the same tint a little lighter or darker; a pixel of another tint (a neutral grey surface lit to
        // nearly the backdrop's brightness) is not it however close. A neutral backdrop has no tint to tell by.
        const double cr = double((c.colour >> 16) & 0xff), cg = double((c.colour >> 8) & 0xff), cb = double(c.colour & 0xff);
        const double tg = cg - cr, tb = cb - cr;
        if (std::hypot(tg, tb) >= 8) {
            const double dt = std::hypot((pg - pr) - tg, (pb - pr) - tb), dl = std::fabs((pr + pg + pb) - (cr + cg + cb)) / 3;
            if (dt <= 3 && dl <= 40) {
                best = std::min(best, 0.0);
                continue;
            }
            if (dt > 5) continue;  // another tint: not this colour
        }
        best = std::min(best, rgbDistance(pixel, c.colour) - c.spread);
    }
    return best;
}

ObjectMask objectMask(const RgbImage& img, const std::optional<PixelBox>& clip, const ObjectMaskOptions& o)
{
    ObjectMask out;
    if (img.empty()) return out;
    out.width = img.width, out.height = img.height;
    out.mask.assign(img.pixels.size(), 0);
    int x0 = 0, y0 = 0, x1 = img.width - 1, y1 = img.height - 1;
    if (clip) {
        x0 = std::clamp(int(std::floor(clip->left)), 0, img.width - 1), x1 = std::clamp(int(std::ceil(clip->right)), 0, img.width - 1);
        y0 = std::clamp(int(std::floor(clip->top)), 0, img.height - 1), y1 = std::clamp(int(std::ceil(clip->bottom)), 0, img.height - 1);
    }
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    if (w <= 0 || h <= 0) return out;
    const std::vector<BackdropColour> backdrop = backdropColours(img);
    Bits soft(size_t(w) * size_t(h), 0), flat(soft.size(), 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double d = backdropDistance(backdrop, img.at(x0 + x, y0 + y));
            soft[size_t(y) * size_t(w) + size_t(x)] = d > o.tight;
            flat[size_t(y) * size_t(w) + size_t(x)] = d <= 2;  // the backdrop's own colour
        }
    // Card CAGE5: a cast shadow is the backdrop's: neutral, darker than the nearest backdrop colour by at most 60, and
    // smooth (no step over 4 levels 2 px away in any direction: no line, no edge in it).
    auto lum = [&](int x, int y) {
        const std::uint32_t c = img.at(x0 + x, y0 + y);
        return (double((c >> 16) & 0xff) + double((c >> 8) & 0xff) + double(c & 0xff)) / 3;
    };
    Bits shade(soft.size(), 0);
    if (o.shadows && !backdrop.empty())
        for (int y = 2; y + 2 < h; ++y)
            for (int x = 2; x + 2 < w; ++x) {
                const size_t i = size_t(y) * size_t(w) + size_t(x);
                if (!soft[i]) continue;
                const std::uint32_t c = img.at(x0 + x, y0 + y);
                const int r = int((c >> 16) & 0xff), g = int((c >> 8) & 0xff), b = int(c & 0xff);
                if (std::max({r, g, b}) - std::min({r, g, b}) > 10) continue;
                double bl = 1e9, best = 1e9;
                for (const BackdropColour& k : backdrop) {
                    const double d = rgbDistance(c, k.colour);
                    if (d < best) best = d, bl = (double((k.colour >> 16) & 0xff) + double((k.colour >> 8) & 0xff) + double(k.colour & 0xff)) / 3;
                }
                const double l = lum(x, y), dark = bl - l;
                if (dark <= 0 || dark > 60) continue;
                if (std::fabs(lum(x - 2, y) - l) > 4 || std::fabs(lum(x + 2, y) - l) > 4 || std::fabs(lum(x, y - 2) - l) > 4 || std::fabs(lum(x, y + 2) - l) > 4)
                    continue;
                soft[i] = 0, shade[i] = 1;
            }
    // the shadow's rim (where it steps or fades to the backdrop): neutral pixels next to it, no darker than the shadow
    // beside them and lighter than the backdrop's darkest colour by no more than 60
    double backLum = 0;
    for (const BackdropColour& k : backdrop)
        backLum = std::max(backLum, (double((k.colour >> 16) & 0xff) + double((k.colour >> 8) & 0xff) + double(k.colour & 0xff)) / 3);
    if (o.shadows)
        for (int pass = 0; pass < 3; ++pass) {
            Bits grow = shade;
            for (int y = 1; y + 1 < h; ++y)
                for (int x = 1; x + 1 < w; ++x) {
                    const size_t i = size_t(y) * size_t(w) + size_t(x);
                    if (!soft[i]) continue;
                    const std::uint32_t c = img.at(x0 + x, y0 + y);
                    const int r = int((c >> 16) & 0xff), g = int((c >> 8) & 0xff), b = int(c & 0xff);
                    if (std::max({r, g, b}) - std::min({r, g, b}) > 10) continue;
                    double nearShade = 1e9;
                    const int nx[4] = {x - 1, x + 1, x, x}, ny[4] = {y, y, y - 1, y + 1};
                    for (int q = 0; q < 4; ++q)
                        if (shade[size_t(ny[q]) * size_t(w) + size_t(nx[q])]) nearShade = std::min(nearShade, lum(nx[q], ny[q]));
                    if (nearShade > 1e8 || lum(x, y) < nearShade - 4 || lum(x, y) >= backLum) continue;
                    soft[i] = 0, grow[i] = 1;
                }
            shade.swap(grow);
        }
    // the wireframe's lines: the object's pixels far darker than the backdrop (more than 60 levels), when the object
    // is mostly light (a shaded wireframe, not a dark object, whose own surface would read as lines)
    Bits thinLine;
    if (o.wireCells) {
        thinLine.assign(soft.size(), 0);
        long objectN = 0, darkN = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = size_t(y) * size_t(w) + size_t(x);
                if (!soft[i]) continue;
                ++objectN;
                if (lum(x, y) < backLum - 60) thinLine[i] = 1, ++darkN;
            }
        if (objectN == 0 || darkN > 0.5 * objectN) std::fill(thinLine.begin(), thinLine.end(), 0);
        // and the thin ones (what an opening by o.thin takes away), however light their antialiasing makes them
        if (o.thin > 0) {
            const Bits opened = squareFilter(squareFilter(soft, w, h, o.thin, true), w, h, o.thin, false);
            for (size_t i = 0; i < soft.size(); ++i) thinLine[i] = thinLine[i] || (soft[i] && !opened[i]);
        }
    }

    // Holes: what the clip's border cannot reach without crossing what differs. A hole showing the backdrop itself
    // (most of it in a backdrop colour exactly: a ring's hole, a grid's cell) stays open; one that only comes near
    // it (shading passing through the backdrop's colour, a seam's gap) is the object's. `all`: every hole filled.
    auto fillHoles = [&](Bits& m, bool all) {
        Bits outside(m.size(), 0);
        std::vector<int> stack;
        auto seed = [&](int x, int y) {
            const size_t i = size_t(y) * size_t(w) + size_t(x);
            if (!m[i] && !outside[i]) outside[i] = 1, stack.push_back(int(i));
        };
        for (int x = 0; x < w; ++x) seed(x, 0), seed(x, h - 1);
        for (int y = 0; y < h; ++y) seed(0, y), seed(w - 1, y);
        while (!stack.empty()) {
            const int i = stack.back();
            stack.pop_back();
            const int x = i % w, y = i / w;
            if (x > 0) seed(x - 1, y);
            if (x + 1 < w) seed(x + 1, y);
            if (y > 0) seed(x, y - 1);
            if (y + 1 < h) seed(x, y + 1);
        }
        Bits holes(m.size(), 0);
        for (size_t i = 0; i < m.size(); ++i) holes[i] = !m[i] && !outside[i];
        std::vector<int> sizes;
        const std::vector<int> label = pieces(holes, w, h, sizes, false);
        std::vector<int> flatCount(sizes.size(), 0);
        for (size_t i = 0; i < m.size(); ++i)
            if (label[i] >= 0 && flat[i]) ++flatCount[size_t(label[i])];
        // Card CAGE5: a hole walled in mostly by thin lines is a wireframe's cell (the object's), however near the
        // backdrop's colour its shading is
        std::vector<int> wallN(sizes.size(), 0), wallThin(sizes.size(), 0);
        if (!thinLine.empty())
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const size_t i = size_t(y) * size_t(w) + size_t(x);
                    if (label[i] < 0) continue;
                    const size_t k = size_t(label[i]);
                    const int nx[4] = {x - 1, x + 1, x, x}, ny[4] = {y, y, y - 1, y + 1};
                    for (int q = 0; q < 4; ++q) {
                        if (nx[q] < 0 || ny[q] < 0 || nx[q] >= w || ny[q] >= h) continue;
                        const size_t j = size_t(ny[q]) * size_t(w) + size_t(nx[q]);
                        if (!m[j]) continue;
                        ++wallN[k];
                        wallThin[k] += thinLine[j];
                    }
                }
        int filled = 0;
        for (size_t i = 0; i < m.size(); ++i) {
            if (label[i] < 0) continue;
            const size_t k = size_t(label[i]);
            const bool cell = wallN[k] > 0 && wallThin[k] > 0.6 * wallN[k];
            if (all || sizes[k] <= 4 || flatCount[k] < o.holeShare * sizes[k] || cell) m[i] = 1, ++filled;
        }
        return filled;
    };
    Bits filled = soft;
    out.holesFilled = fillHoles(filled, false);

    // The largest piece, and the largest left once thin lines are opened away.
    std::vector<int> fillSizes;
    const std::vector<int> fillLabel = pieces(filled, w, h, fillSizes);
    const int fillBest = largestOf(fillSizes);
    if (fillBest < 0) return out;
    Bits keep(soft.size(), 0);
    int kept = 0;
    if (o.thin > 0) {
        const Bits opened = squareFilter(squareFilter(filled, w, h, o.thin, true), w, h, o.thin, false);
        std::vector<int> sizes;
        const std::vector<int> label = pieces(opened, w, h, sizes);
        const int best = largestOf(sizes);
        if (best >= 0 && sizes[size_t(best)] >= 0.25 * fillSizes[size_t(fillBest)]) {
            for (size_t i = 0; i < keep.size(); ++i)
                if (label[i] == best) keep[i] = 1, ++kept;
            // The thin lines touching it: the rest of the piece it was opened out of.
            int from = -1;
            for (size_t i = 0; i < keep.size() && from < 0; ++i)
                if (keep[i]) from = fillLabel[i];
            if (from >= 0) out.thinDropped = std::max(0, fillSizes[size_t(from)] - kept);
        }
    }
    if (!kept) {  // nothing thick (a line drawing, or thin=0): the largest piece as it is, all inside it filled
        out.lineDrawing = o.thin > 0;
        for (size_t i = 0; i < keep.size(); ++i)
            if (fillLabel[i] == fillBest) keep[i] = 1, ++kept;
        if (out.lineDrawing) out.holesFilled += fillHoles(keep, true);
    }

    const ImageBackground one = imageBackground(img);
    int l = w, r = -1, t = h, b = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            if (!keep[size_t(y) * size_t(w) + size_t(x)]) continue;
            out.mask[size_t(y0 + y) * size_t(img.width) + size_t(x0 + x)] = 1;
            ++out.pixels;
            if (!isForeground(img, one, x0 + x, y0 + y)) ++out.nearBackdrop;
            l = std::min(l, x), r = std::max(r, x), t = std::min(t, y), b = std::max(b, y);
        }
    if (out.pixels) out.box = PixelBox{double(x0 + l), double(y0 + t), double(x0 + r + 1), double(y0 + b + 1)};
    return out;
}

std::vector<Span> maskSpans(const ObjectMask& m, const ON_2dPoint& a, const ON_2dPoint& b, double minRun)
{
    std::vector<Span> runs;
    const double len = a.DistanceTo(b);
    if (m.empty() || !(len > 0)) return runs;
    const double step = 0.5;
    const int n = int(std::ceil(len / step));
    bool in = false;
    double start = 0;
    for (int i = 0; i <= n + 1; ++i) {
        const double t = std::min(len, i * step);
        const double x = a.x + (b.x - a.x) * t / len, y = a.y + (b.y - a.y) * t / len;
        const bool on = i <= n && m.at(int(std::floor(x)), int(std::floor(y)));
        if (on && !in) in = true, start = t;
        if (!on && in) {
            in = false;
            if (t - start >= minRun) runs.push_back({start, t});
        }
    }
    return runs;
}

void fillMaskTriangle(std::vector<unsigned char>& m, int w, int h, const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c)
{
    auto put = [&](double x, double y) {
        const int X = int(std::floor(x)), Y = int(std::floor(y));
        if (X >= 0 && Y >= 0 && X < w && Y < h) m[size_t(Y) * size_t(w) + size_t(X)] = 1;
    };
    put(a.x, a.y), put(b.x, b.y), put(c.x, c.y);
    const double area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (std::fabs(area) < 1e-12) return;
    const int c0 = std::max(0, int(std::floor(std::min({a.x, b.x, c.x})))), c1 = std::min(w - 1, int(std::ceil(std::max({a.x, b.x, c.x}))));
    const int r0 = std::max(0, int(std::floor(std::min({a.y, b.y, c.y})))), r1 = std::min(h - 1, int(std::ceil(std::max({a.y, b.y, c.y}))));
    auto edge = [](const ON_2dPoint& p, const ON_2dPoint& q, double x, double y) { return (q.x - p.x) * (y - p.y) - (q.y - p.y) * (x - p.x); };
    for (int y = r0; y <= r1; ++y) {
        const double cy = y + 0.5;
        for (int x = c0; x <= c1; ++x) {
            const double cx = x + 0.5;
            const double e0 = edge(a, b, cx, cy), e1 = edge(b, c, cx, cy), e2 = edge(c, a, cx, cy);
            const bool in = area > 0 ? (e0 >= 0 && e1 >= 0 && e2 >= 0) : (e0 <= 0 && e1 <= 0 && e2 <= 0);
            if (in) m[size_t(y) * size_t(w) + size_t(x)] = 1;
        }
    }
}

OutlineMatch compareOutlines(const std::vector<unsigned char>& model, const std::vector<unsigned char>& image, int w, int h)
{
    OutlineMatch r;
    const size_t n = size_t(std::max(0, w)) * size_t(std::max(0, h));
    if (!n || model.size() != n || image.size() != n) return r;
    size_t inter = 0, uni = 0, onlyI = 0, onlyM = 0;
    for (size_t i = 0; i < n; ++i) {
        const bool a = model[i] != 0, b = image[i] != 0;
        r.modelPixels += a, r.imagePixels += b;
        inter += a && b, uni += a || b, onlyI += b && !a, onlyM += a && !b;
    }
    if (!r.modelPixels || !r.imagePixels) return r;
    r.ok = true;
    r.iou = double(inter) / double(uni);
    r.onlyImage = double(onlyI) / double(uni), r.onlyModel = double(onlyM) / double(uni);
    const Bits M(model.begin(), model.end()), I(image.begin(), image.end());
    const std::vector<float> toModel = chamfer(M, w, h), toImage = chamfer(I, w, h);
    for (size_t i = 0; i < n; ++i) {
        const bool a = M[i] != 0, b = I[i] != 0;
        if (a == b) continue;
        const double d = b ? toModel[i] : toImage[i];
        if (d > r.worst) {
            r.worst = d;
            r.worstAt = ON_2dPoint(double(i % size_t(w)) + 0.5, double(i / size_t(w)) + 0.5);
            r.worstImageBeyond = b;
        }
    }
    // The outlines' mean distance apart, each outline's pixels to the other outline, both ways.
    const Bits bm = boundaryOf(M, w, h), bi = boundaryOf(I, w, h);
    const std::vector<float> toBm = chamfer(bm, w, h), toBi = chamfer(bi, w, h);
    double sum = 0;
    size_t count = 0;
    for (size_t i = 0; i < n; ++i) {
        if (bm[i]) sum += toBi[i], ++count;
        if (bi[i]) sum += toBm[i], ++count;
    }
    r.meanOff = count ? sum / double(count) : 0;
    return r;
}

// ---- Card 39H1: the pieces where two silhouettes differ.
std::vector<float> distanceToMask(const std::vector<unsigned char>& mask, int w, int h)
{
    if (w <= 0 || h <= 0 || mask.size() != size_t(w) * size_t(h)) return {};
    return chamfer(Bits(mask.begin(), mask.end()), w, h);
}

std::vector<MismatchRegion> mismatchRegions(const std::vector<unsigned char>& model, const std::vector<unsigned char>& image, int w, int h,
                                            int maxCount, double minReach, int minPixels)
{
    std::vector<MismatchRegion> out;
    const size_t n = size_t(std::max(0, w)) * size_t(std::max(0, h));
    if (!n || model.size() != n || image.size() != n) return out;
    const Bits M(model.begin(), model.end()), I(image.begin(), image.end());
    for (int side = 0; side < 2; ++side) {
        const bool imageOnly = side == 0;
        // The pixels right along the other outline (within 1.5 px: the drawn line's own) left out, so that the thin
        // bands along every edge do not join the pieces into one.
        const std::vector<float> toOther = chamfer(imageOnly ? M : I, w, h);
        Bits only(n, 0);
        for (size_t i = 0; i < n; ++i) only[i] = (imageOnly ? (I[i] && !M[i]) : (M[i] && !I[i])) && toOther[i] >= 1.5f;
        std::vector<int> sizes;
        const std::vector<int> label = pieces(only, w, h, sizes);
        std::vector<MismatchRegion> found(sizes.size());
        std::vector<double> sx(sizes.size(), 0), sy(sizes.size(), 0);
        for (auto& r : found) r.imageOnly = imageOnly, r.box = PixelBox{1e300, 1e300, -1e300, -1e300};
        for (size_t i = 0; i < n; ++i) {
            const int k = label[i];
            if (k < 0) continue;
            MismatchRegion& r = found[size_t(k)];
            const double x = double(i % size_t(w)), y = double(i / size_t(w));
            ++r.pixels;
            sx[size_t(k)] += x + 0.5, sy[size_t(k)] += y + 0.5;
            r.box.left = std::min(r.box.left, x), r.box.top = std::min(r.box.top, y);
            r.box.right = std::max(r.box.right, x + 1), r.box.bottom = std::max(r.box.bottom, y + 1);
            if (toOther[i] > r.reach) r.reach = toOther[i], r.reachAt = ON_2dPoint(x + 0.5, y + 0.5);
        }
        for (size_t k = 0; k < found.size(); ++k) {
            MismatchRegion& r = found[k];
            if (r.pixels < minPixels || r.reach < minReach) continue;
            r.centroid = ON_2dPoint(sx[k] / r.pixels, sy[k] / r.pixels);
            out.push_back(r);
        }
    }
    std::sort(out.begin(), out.end(), [](const MismatchRegion& a, const MismatchRegion& b) { return a.pixels > b.pixels; });
    if (maxCount >= 0 && out.size() > size_t(maxCount)) out.resize(size_t(maxCount));
    return out;
}

}  // namespace dn
