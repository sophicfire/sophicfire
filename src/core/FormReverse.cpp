// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61D: a form language read back from a picture (FormReverse.h). Our own measures on the silhouette; no image
// recognition beyond telling the object from a plain background.
#include "core/FormReverse.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <set>

namespace dn::form::reverse {

namespace {

namespace st = dn::style;

std::string num(double v, int digits = 3)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.*g", digits, std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}

struct Mask {
    int w = 0, h = 0;
    std::vector<unsigned char> m;
    bool at(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h && m[size_t(y) * size_t(w) + size_t(x)]; }
};

int lum(const Raster& r, int x, int y)
{
    const unsigned char* p = &r.rgb[(size_t(y) * size_t(r.w) + size_t(x)) * 3];
    return (p[0] * 30 + p[1] * 59 + p[2] * 11) / 100;
}

// The background: a sheet, a rendering's gradient or a photo's fall-off. Each row's colour at its left and right ends
// (the median of a thin strip), the background at a pixel between them; how far a pixel must differ to be the object
// from how far the picture's own border strays from that model.
struct Background {
    int w = 0;
    std::vector<std::array<int, 3>> left, right;
    int threshold = 22;
    int at(int x, int y, int k) const
    {
        const double f = w > 1 ? double(x) / (w - 1) : 0;
        return int(std::lround(left[size_t(y)][size_t(k)] * (1 - f) + right[size_t(y)][size_t(k)] * f));
    }
};

Background background(const Raster& r)
{
    Background b;
    b.w = r.w;
    const int strip = std::max(2, std::min(6, r.w / 40));
    auto medianOf = [&](int y, int x0, int x1, int k) {
        std::vector<int> v;
        for (int x = x0; x < x1; ++x) v.push_back(r.rgb[(size_t(y) * size_t(r.w) + size_t(x)) * 3 + size_t(k)]);
        std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
        return v[v.size() / 2];
    };
    b.left.resize(size_t(r.h)), b.right.resize(size_t(r.h));
    for (int y = 0; y < r.h; ++y)
        for (int k = 0; k < 3; ++k) b.left[size_t(y)][size_t(k)] = medianOf(y, 0, strip, k), b.right[size_t(y)][size_t(k)] = medianOf(y, r.w - strip, r.w, k);
    // A row's ends disagreeing with the rows round them (a label, the object itself touching the edge) take their
    // neighbours' median instead, over a window of rows.
    const int win = std::max(3, r.h / 50);
    auto smooth = [&](std::vector<std::array<int, 3>>& side) {
        std::vector<std::array<int, 3>> out = side;
        for (int y = 0; y < r.h; ++y)
            for (int k = 0; k < 3; ++k) {
                std::vector<int> v;
                for (int j = std::max(0, y - win); j <= std::min(r.h - 1, y + win); ++j) v.push_back(side[size_t(j)][size_t(k)]);
                std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
                out[size_t(y)][size_t(k)] = v[v.size() / 2];
            }
        side = out;
    };
    smooth(b.left), smooth(b.right);
    // How far the border strays from the model: the top and bottom rows and the end strips.
    std::vector<int> dev;
    auto take = [&](int x, int y) {
        int d = 0;
        for (int k = 0; k < 3; ++k) d = std::max(d, std::abs(int(r.rgb[(size_t(y) * size_t(r.w) + size_t(x)) * 3 + size_t(k)]) - b.at(x, y, k)));
        dev.push_back(d);
    };
    for (int x = 0; x < r.w; x += 2) take(x, 0), take(x, r.h - 1);
    for (int y = 0; y < r.h; y += 2) take(0, y), take(r.w - 1, y);
    std::nth_element(dev.begin(), dev.begin() + long(dev.size() * 3 / 4), dev.end());
    b.threshold = std::max(22, 4 * dev[dev.size() * 3 / 4] + 10);
    return b;
}

bool differs(const Raster& r, int x, int y, const Background& bg)
{
    const unsigned char* p = &r.rgb[(size_t(y) * size_t(r.w) + size_t(x)) * 3];
    int d = 0;
    for (int k = 0; k < 3; ++k) d = std::max(d, std::abs(int(p[k]) - bg.at(x, y, k)));
    return d > bg.threshold;
}

// Components of `m`'s set (value 1) pixels, 4-connected; their pixel lists.
std::vector<std::vector<int>> components(const Mask& m, bool value)
{
    std::vector<int> seen(m.m.size(), 0);
    std::vector<std::vector<int>> out;
    for (int i = 0; i < int(m.m.size()); ++i) {
        if (seen[size_t(i)] || bool(m.m[size_t(i)]) != value) continue;
        std::vector<int> comp;
        std::deque<int> q{i};
        seen[size_t(i)] = 1;
        while (!q.empty()) {
            const int c = q.front();
            q.pop_front();
            comp.push_back(c);
            const int x = c % m.w, y = c / m.w;
            const int nb[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
            for (const auto& n : nb) {
                if (n[0] < 0 || n[1] < 0 || n[0] >= m.w || n[1] >= m.h) continue;
                const int j = n[1] * m.w + n[0];
                if (seen[size_t(j)] || bool(m.m[size_t(j)]) != value) continue;
                seen[size_t(j)] = 1;
                q.push_back(j);
            }
        }
        out.push_back(std::move(comp));
    }
    return out;
}

double cross(const std::pair<double, double>& o, const std::pair<double, double>& a, const std::pair<double, double>& b)
{
    return (a.first - o.first) * (b.second - o.second) - (a.second - o.second) * (b.first - o.first);
}

double hullArea(std::vector<std::pair<double, double>> pts)
{
    if (pts.size() < 3) return 0;
    std::sort(pts.begin(), pts.end());
    std::vector<std::pair<double, double>> h(2 * pts.size());
    size_t k = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    for (size_t i = pts.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross(h[k - 2], h[k - 1], pts[i - 1]) <= 0) --k;
        h[k++] = pts[i - 1];
    }
    h.resize(k - 1);
    double a = 0;
    for (size_t i = 0; i < h.size(); ++i) {
        const auto& p = h[i];
        const auto& q = h[(i + 1) % h.size()];
        a += p.first * q.second - q.first * p.second;
    }
    return std::abs(a) / 2;
}

const Json* readOf(const Options& o, const char* key) { return o.read.isObject() ? o.read.get(key) : nullptr; }

}  // namespace

Read readImage(const Raster& img, const Options& o)
{
    Read r;
    if (img.w < 16 || img.h < 16 || img.rgb.size() < size_t(img.w) * size_t(img.h) * 3) return r.why = "the picture is too small or not read", r;
    const Background bg = background(img);

    Mask m{img.w, img.h, std::vector<unsigned char>(size_t(img.w) * size_t(img.h), 0)};
    const bool boxGiven = o.box[0] >= 0 && o.box[2] > o.box[0] && o.box[3] > o.box[1];
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            if (boxGiven && (x < o.box[0] || x > o.box[2] || y < o.box[1] || y > o.box[3])) continue;
            m.m[size_t(y) * size_t(img.w) + size_t(x)] = differs(img, x, y, bg) ? 1 : 0;
        }
    // The object: the biggest piece that differs.
    auto comps = components(m, true);
    if (comps.empty()) return r.why = "nothing in the picture differs from its background (a plain background is needed: a photo on a sheet, a rendering on white)", r;
    size_t best = 0;
    for (size_t i = 1; i < comps.size(); ++i)
        if (comps[i].size() > comps[best].size()) best = i;
    Mask obj{img.w, img.h, std::vector<unsigned char>(m.m.size(), 0)};
    int x0 = img.w, y0 = img.h, x1 = -1, y1 = -1;
    for (int c : comps[best]) {
        obj.m[size_t(c)] = 1;
        const int x = c % img.w, y = c / img.w;
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    }
    const double area = double(comps[best].size());
    if (area < 200) return r.why = "the object is too small in the picture (" + std::to_string(int(area)) + " pixels)", r;
    if (x0 <= 0 || y0 <= 0 || x1 >= img.w - 1 || y1 >= img.h - 1) r.couldNot.push_back("the object touches the picture's edge: its outline there is cut off");
    r.box[0] = x0, r.box[1] = y0, r.box[2] = x1, r.box[3] = y1;
    const int W = x1 - x0 + 1, H = y1 - y0 + 1;
    r.width = W, r.height = H;
    const double small = std::min(W, H);
    r.fill = area / (double(W) * double(H));
    // Rows' and columns' extents (left, right, top, bottom).
    std::vector<int> L(size_t(H), -1), R(size_t(H), -1), T(size_t(W), -1), B(size_t(W), -1);
    std::vector<std::pair<double, double>> outline;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            if (obj.at(x, y)) {
                const size_t ry = size_t(y - y0), cx = size_t(x - x0);
                if (L[ry] < 0) L[ry] = x;
                R[ry] = x;
                if (T[cx] < 0) T[cx] = y;
                B[cx] = y;
            }
    for (int y = 0; y < H; ++y)
        if (L[size_t(y)] >= 0) outline.push_back({double(L[size_t(y)]), double(y0 + y)}), outline.push_back({double(R[size_t(y)]) + 1, double(y0 + y)});
    r.convexFill = area / std::max(1.0, hullArea(outline));
    r.could.push_back("outline: " + std::to_string(W) + " x " + std::to_string(H) + " pixels, fills " + num(100 * r.fill, 3) + "% of its box, " +
                      num(100 * r.convexFill, 3) + "% of its convex hull");

    // Through holes: background seen inside the object (not reached from the picture's edge).
    {
        Mask inside{img.w, img.h, std::vector<unsigned char>(m.m.size(), 0)};
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) inside.m[size_t(y) * size_t(img.w) + size_t(x)] = obj.at(x, y) ? 0 : 1;
        for (const auto& c : components(inside, true)) {
            int hx0 = img.w, hy0 = img.h, hx1 = -1, hy1 = -1;
            bool edge = false;
            for (int p : c) {
                const int x = p % img.w, y = p / img.w;
                if (x <= x0 || x >= x1 || y <= y0 || y >= y1) edge = true;
                hx0 = std::min(hx0, x), hx1 = std::max(hx1, x), hy0 = std::min(hy0, y), hy1 = std::max(hy1, y);
            }
            if (edge || double(c.size()) < 0.004 * area) continue;
            r.holeBoxes.push_back({hx0, hy0, hx1, hy1});
            r.holeShare = std::max(r.holeShare, std::max(hx1 - hx0 + 1, hy1 - hy0 + 1) / small);
        }
        r.holes = int(r.holeBoxes.size());
        r.could.push_back(std::to_string(r.holes) + " through hole(s) (the background seen through the object)");
    }
    // Upright, mirror symmetry.
    r.upright = H > 1.15 * W;
    {
        int same = 0, any = 0;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const int xm = x1 - (x - x0);
                const bool a = obj.at(x, y), b = obj.at(xm, y);
                if (a || b) ++any, same += a && b;
            }
        r.mirror = any > 0 && double(same) / any > 0.9;
        r.could.push_back(std::string("outline ") + (r.mirror ? "mirror-symmetric left to right" : "not mirror-symmetric") + "; " +
                          (r.upright ? "upright (taller than wide)" : "lying (wider than tall)"));
    }
    // Corners: how far the outline stays off each corner of its box, along the sides and along the diagonal.
    {
        const int cornerXY[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
        const int dx[4] = {1, -1, -1, 1}, dy[4] = {1, 1, -1, -1};
        for (int k = 0; k < 4; ++k) {
            const int cx = cornerXY[k][0], cy = cornerXY[k][1];
            // Along the horizontal side: from the corner inward, the first column whose top (or bottom) reaches the side.
            int ex = 0;
            for (; ex < W / 2; ++ex) {
                const int x = cx + dx[k] * ex;
                const int edgeY = dy[k] > 0 ? T[size_t(x - x0)] : B[size_t(x - x0)];
                if (edgeY >= 0 && std::abs(edgeY - cy) <= 1) break;
            }
            int ey = 0;
            for (; ey < H / 2; ++ey) {
                const int y = cy + dy[k] * ey;
                const int edgeX = dx[k] > 0 ? L[size_t(y - y0)] : R[size_t(y - y0)];
                if (edgeX >= 0 && std::abs(edgeX - cx) <= 1) break;
            }
            int diag = 0;
            for (; diag < int(small / 2); ++diag)
                if (obj.at(cx + dx[k] * diag, cy + dy[k] * diag)) break;
            Read::Corner& c = r.corners[size_t(k)];
            const double extent = 0.5 * (ex + ey);
            // The gap along the diagonal tells the size: a quarter circle of radius R leaves 0.293 R, a chamfer of leg L
            // leaves L / 2. Which one it is: the outline's offset from the side halfway along each would-be corner
            // (a circle's 0.134 R, a chamfer's L / 2), the nearer one wins.
            const double d = std::max(0.5, diag - 0.5);  // the first pixel inside is half a pixel past the outline on average
            auto offsetAt = [&](int along) {
                const int x = std::clamp(cx + dx[k] * along, x0, x1);
                const int edgeY = dy[k] > 0 ? T[size_t(x - x0)] : B[size_t(x - x0)];
                return edgeY < 0 ? small : double(std::abs(edgeY - cy));
            };
            if (ex >= W / 2 - 1 || ey >= H / 2 - 1 || extent > 0.45 * small) {
                c.kind = "soft";
                c.size = extent / small;
            } else if (diag <= 1 || extent < 0.015 * small) {
                c.kind = "sharp";
            } else {
                // The whole profile along the side against each: a quarter circle R - sqrt(R^2 - (R - x)^2), a chamfer L - x.
                const double R = d / (1 - std::sqrt(0.5)), L = 2 * d;
                double errR = 0, errL = 0;
                for (int x = 0; x <= int(std::ceil(std::max(R, L))) + 1; ++x) {
                    const double a = offsetAt(x);
                    const double pr = x < R ? R - std::sqrt(std::max(0.0, R * R - (R - x) * (R - x))) : 0, pl = x < L ? L - x : 0;
                    errR += std::abs(a - pr), errL += std::abs(a - pl);
                }
                c.kind = errR <= errL ? "round" : "chamfer";
                c.size = (c.kind == "round" ? R : L) / small;
            }
        }
        std::vector<double> sizes;
        int soft = 0;
        for (const auto& c : r.corners) {
            if (c.kind == "round") sizes.push_back(c.size);
            if (c.kind == "chamfer") ++r.chamfers;
            if (c.kind == "soft") ++soft;
        }
        std::sort(sizes.rbegin(), sizes.rend());
        for (double s : sizes)
            if (r.tierSizes.empty() || s < 0.8 * r.tierSizes.back()) r.tierSizes.push_back(s);
        r.filletTiers = int(r.tierSizes.size());
        static const char* names[4] = {"top-left", "top-right", "bottom-right", "bottom-left"};
        std::string cs;
        for (int k = 0; k < 4; ++k)
            cs += std::string(k ? ", " : "") + names[k] + " " + r.corners[size_t(k)].kind +
                  (r.corners[size_t(k)].size > 0 && r.corners[size_t(k)].kind != "soft" ? " " + num(r.corners[size_t(k)].size, 2) : "");
        r.could.push_back("outline corners (sizes as shares of the smaller side): " + cs);
        if (soft >= 3) r.couldNot.push_back("the outline is curved all round (no corners): fillet tiers cannot be read from it");
        r.couldNot.push_back("edges facing the camera (inside the outline) are not read: the fillet tiers are the outline's only");
        r.base = soft >= 3 && r.convexFill > 0.93 ? "blob" : r.fill > 0.86 ? "box" : "any";
        if (r.base == "box") r.couldNot.push_back("a cylinder seen from the side looks like a box: say base in read= when it is round");
    }
    // Split lines: long thin dark lines across the object, away from its outline and its holes.
    {
        const int margin = std::max(3, int(0.06 * small));
        auto nearHole = [&](int x, int y) {
            for (const auto& hb : r.holeBoxes)
                if (x >= hb[0] - margin && x <= hb[2] + margin && y >= hb[1] - margin && y <= hb[3] + margin) return true;
            return false;
        };
        auto scanLines = [&](bool horizontal) {
            const int n = horizontal ? H : W;
            std::vector<double> dark(size_t(n), 0);
            for (int i = margin; i < n - margin; ++i) {
                std::vector<int> ls;
                std::vector<std::pair<int, int>> pts;
                const int along = horizontal ? W : H;
                for (int j = 0; j < along; ++j) {
                    const int x = horizontal ? x0 + j : x0 + i, y = horizontal ? y0 + i : y0 + j;
                    if (!obj.at(x, y) || nearHole(x, y)) continue;
                    // inside by the margin both ways across
                    bool deep = true;
                    for (int d = 1; d <= margin && deep; ++d)
                        deep = horizontal ? obj.at(x - d, y) && obj.at(x + d, y) : obj.at(x, y - d) && obj.at(x, y + d);
                    if (!deep) continue;
                    pts.push_back({x, y});
                }
                if (int(pts.size()) < along / 3) continue;
                // darker than both neighbours a few pixels across the line
                const int off = std::max(2, int(0.025 * small));
                int count = 0;
                for (const auto& [x, y] : pts) {
                    const int a = lum(img, x, y);
                    const int xa = horizontal ? x : x - off, ya = horizontal ? y - off : y, xb = horizontal ? x : x + off, yb = horizontal ? y + off : y;
                    if (!obj.at(xa, ya) || !obj.at(xb, yb)) continue;
                    const int na = lum(img, xa, ya), nb = lum(img, xb, yb);
                    if (a + 18 < na && a + 18 < nb) ++count;
                }
                dark[size_t(i)] = double(count) / double(pts.size());
            }
            // Runs of rows (columns) most of whose span is a dark line: one line each.
            for (int i = 0; i < n;) {
                if (dark[size_t(i)] < 0.6) {
                    ++i;
                    continue;
                }
                int j = i;
                while (j < n && dark[size_t(j)] >= 0.6) ++j;
                if (j - i <= std::max(4, int(0.06 * small))) {
                    Read::Seam s;
                    s.horizontal = horizontal;
                    s.pixel = (horizontal ? y0 : x0) + (i + j) / 2;
                    s.at = ((i + j) / 2.0) / double(n);
                    r.seams.push_back(s);
                }
                i = j;
            }
        };
        scanLines(true);
        scanLines(false);
        const size_t n = r.seams.size();
        r.seamDensity = n == 0 ? "none" : n <= 2 ? "sparse" : n <= 5 ? "medium" : "dense";
        r.could.push_back(std::to_string(n) + " split line(s) across the object (long thin dark lines): " + r.seamDensity);
        r.couldNot.push_back("split lines are read as dark lines in a plain light: a line drawing's every edge, or strong reflections, read as lines too");
    }
    // A taper toward one end: the object's thickness across its long direction, at its two ends.
    {
        const bool alongX = W >= H;
        const int n = alongX ? W : H;
        auto thickness = [&](int i) {
            if (alongX) return T[size_t(i)] >= 0 ? B[size_t(i)] - T[size_t(i)] + 1 : 0;
            return L[size_t(i)] >= 0 ? R[size_t(i)] - L[size_t(i)] + 1 : 0;
        };
        double a = 0, b = 0;
        const int band = std::max(1, n / 7);
        for (int i = band / 2; i < band + band / 2; ++i) a += thickness(i), b += thickness(n - 1 - i);
        if (a > 0 && b > 0) {
            r.endTaper = std::min(a, b) / std::max(a, b);
            r.taperAtStart = a < b;
        }
        if (r.endTaper < 0.75)
            r.could.push_back("tapers toward the " + std::string(alongX ? (r.taperAtStart ? "left" : "right") : (r.taperAtStart ? "top" : "bottom")) + " end (" +
                              num(r.endTaper, 2) + " of the other end's thickness)");
    }
    // Proportions: the picture's two sides, the third from a second view, depth=, the AI's reading, or a guess.
    double third = 0;
    if (o.side.w > 16 && o.side.h > 16) {
        const Read sr = [&] {
            Read q;
            const Background sbg = background(o.side);

            Mask sm{o.side.w, o.side.h, std::vector<unsigned char>(size_t(o.side.w) * size_t(o.side.h), 0)};
            for (int y = 0; y < o.side.h; ++y)
                for (int x = 0; x < o.side.w; ++x) sm.m[size_t(y) * size_t(o.side.w) + size_t(x)] = differs(o.side, x, y, sbg) ? 1 : 0;
            auto cs = components(sm, true);
            if (cs.empty()) return q;
            size_t bi = 0;
            for (size_t i = 1; i < cs.size(); ++i)
                if (cs[i].size() > cs[bi].size()) bi = i;
            int a0 = o.side.w, b0 = o.side.h, a1 = -1, b1 = -1;
            for (int c : cs[bi]) a0 = std::min(a0, c % o.side.w), a1 = std::max(a1, c % o.side.w), b0 = std::min(b0, c / o.side.w), b1 = std::max(b1, c / o.side.w);
            q.width = a1 - a0 + 1, q.height = b1 - b0 + 1, q.ok = q.width > 0;
            return q;
        }();
        if (sr.ok && sr.height > 0) {
            third = double(sr.width) * double(H) / double(sr.height);  // at the front view's scale (heights matched)
            r.depthFrom = "second view";
        }
    }
    if (third <= 0 && o.depth > 0) third = o.depth * small, r.depthFrom = "depth=";
    std::vector<double> sides = {double(W), double(H)};
    if (third > 0) sides.push_back(third);
    else {
        third = (r.base == "blob" ? 0.8 : 0.6) * small;
        sides.push_back(third);
        r.depthFrom = "GUESS";
        r.couldNot.push_back("the third side (depth) cannot be read from one view: guessed " + num(third / small, 2) +
                             " of the smaller side; give side= (a second view), depth= or read={\"proportion\": [...]}");
    }
    std::sort(sides.rbegin(), sides.rend());
    for (int k = 0; k < 3; ++k) r.proportion[k] = sides[size_t(k)] / std::max(1e-9, sides[2]);
    if (r.depthFrom != "GUESS") r.could.push_back("the third side from the " + r.depthFrom);

    // The AI's readings win (said so).
    if (const Json* p = readOf(o, "proportion"); p && p->isArray() && p->items.size() == 3) {
        std::vector<double> v;
        for (const Json& x : p->items) v.push_back(std::max(1e-6, x.n));
        std::sort(v.rbegin(), v.rend());
        for (int k = 0; k < 3; ++k) r.proportion[k] = v[size_t(k)] / v[2];
        r.depthFrom = "your reading";
        r.given.push_back("proportion");
    }
    if (const Json* v = readOf(o, "base"); v && v->isString()) r.base = v->s, r.given.push_back("base");
    if (const Json* v = readOf(o, "upright"); v && v->isBool()) r.upright = v->b, r.given.push_back("upright");
    if (const Json* v = readOf(o, "symmetry"); v && v->isString()) r.mirror = v->s == "mirror", r.given.push_back("symmetry");
    if (const Json* v = readOf(o, "holes"); v && v->isNumber()) {
        r.holes = int(v->n);
        if (r.holes > 0 && r.holeShare <= 0) r.holeShare = 0.35;
        r.given.push_back("holes");
    }
    if (const Json* v = readOf(o, "fillet_tiers"); v && v->isNumber()) {
        r.filletTiers = int(v->n);
        while (int(r.tierSizes.size()) < r.filletTiers) r.tierSizes.push_back(r.tierSizes.empty() ? 0.25 : r.tierSizes.back() * 0.45);
        r.tierSizes.resize(size_t(std::max(0, r.filletTiers)));
        r.given.push_back("fillet_tiers");
    }
    if (const Json* v = readOf(o, "radii"); v && v->isArray() && !v->items.empty()) {
        r.tierSizes.clear();
        for (const Json& x : v->items) r.tierSizes.push_back(x.n);
        std::sort(r.tierSizes.rbegin(), r.tierSizes.rend());
        r.filletTiers = int(r.tierSizes.size());
        r.given.push_back("radii");
    }
    if (const Json* v = readOf(o, "seams"); v && v->isNumber()) {
        const int n = int(v->n);
        const bool horiz = !r.upright;
        r.seams.clear();
        for (int i = 0; i < n; ++i) r.seams.push_back({horiz, (i + 1.0) / (n + 1.0), 0});
        r.seamDensity = n == 0 ? "none" : n <= 2 ? "sparse" : n <= 5 ? "medium" : "dense";
        r.given.push_back("seams");
    }
    if (const Json* v = readOf(o, "taper"); v && v->isNumber()) r.endTaper = v->n, r.given.push_back("taper");

    // The rough order, by level.
    r.order.push_back("relations: proportion " + num(r.proportion[0], 3) + " : " + num(r.proportion[1], 3) + " : 1 (" + (r.upright ? "upright" : "lying") +
                      (r.mirror ? ", mirror-symmetric" : "") + "; depth from " + r.depthFrom + ")");
    std::string masses = "masses: the body from a " + (r.base == "any" ? std::string("shape of its own") : r.base);
    if (r.endTaper < 0.75) masses += ", drawn toward one end (" + num(r.endTaper, 2) + ")";
    if (r.holes) masses += ", " + std::to_string(r.holes) + " hole(s) right through (the biggest " + num(r.holeShare, 2) + " of the smaller side)";
    r.order.push_back(masses);
    std::string details = "details: ";
    if (r.filletTiers) {
        details += std::to_string(r.filletTiers) + " fillet size(s), the biggest first (";
        for (size_t i = 0; i < r.tierSizes.size(); ++i) details += (i ? ", " : "") + num(r.tierSizes[i], 2);
        details += ")";
    } else if (r.chamfers) {
        details += "chamfered corners";
    } else {
        details += "no corner rounding read";
    }
    if (!r.seams.empty()) details += ", then " + std::to_string(r.seams.size()) + " split line(s) (" + r.seamDensity + ")";
    r.order.push_back(details);
    if (const Json* v = readOf(o, "order"); v && v->isArray() && !v->items.empty()) {
        r.order.clear();
        for (const Json& x : v->items) r.order.push_back(x.s);
        r.given.push_back("order");
    }
    r.ok = true;
    return r;
}

namespace {

struct Signature {
    double elong = 0;  // 0: unknown
    int holes = 0, tiers = 0, seams = 0;
    bool taper = false, upright = false, chamfer = false;
    std::string base, family;
};

Signature signatureOf(const Json& s)
{
    Signature g;
    g.family = st::text(s, "about", "family");
    g.base = st::text(s, "massing", "base");
    if (const Json* m = st::layerOf(s, "massing"))
        if (const Json* p = m->get("proportion"); p && p->isArray() && p->items.size() == 3 && p->items[2].n > 0) g.elong = p->items[0].n / p->items[2].n;
    g.tiers = int(st::number(s, "edges", "tiers", 0));
    g.chamfer = st::text(s, "edges", "kind") == "chamfer";
    g.upright = st::text(s, "massing", "direction") == "vertical";
    if (const Json* q = st::layerOf(s, "sequence"))
        if (const Json* ops = q->get("ops"); ops && ops->isArray())
            for (const Json& o : ops->items) {
                const std::string op = o.str("op");
                if (op == "hole") g.holes += std::max(1, int(o.num("count", 1)));
                if (op == "groove") g.seams += std::max(1, int(o.num("count", 1)));
                if (op == "taper") g.taper = true;
                if (op == "stand") g.upright = true;
                if (op == "chamfer" || op == "bevel_cut") g.chamfer = true;
            }
    return g;
}

}  // namespace

bool languageFromRead(const Read& r, const Options& o, Result& out, std::string& why)
{
    if (!r.ok) return why = r.why.empty() ? std::string("nothing read") : r.why, false;
    const st::Library& lib = st::forms();
    // The nearest library languages by what was read.
    const double elong = r.proportion[0];
    std::vector<std::tuple<double, std::string, std::string>> scored;
    for (const std::string& id : lib.libraryIds()) {
        if (id == "neutral") continue;
        Json s;
        std::string w;
        if (!lib.resolve(id, s, w)) continue;
        const Signature g = signatureOf(s);
        double d = 0;
        std::string reason;
        if (g.elong > 0) d += std::abs(std::log(g.elong / std::max(1.0, elong))) * 1.5;
        d += std::min(2, std::abs(g.holes - r.holes)) * 1.2;
        if ((g.holes > 0) == (r.holes > 0) && r.holes > 0) reason += "holes, ";
        d += std::min(3, std::abs(g.tiers - r.filletTiers)) * 0.5;
        if (g.tiers == r.filletTiers && r.filletTiers > 0) reason += std::to_string(r.filletTiers) + " fillet tier(s), ";
        d += std::min(4, std::abs(g.seams - int(r.seams.size()))) * 0.35;
        if (g.seams > 0 && !r.seams.empty()) reason += "split lines, ";
        d += (g.taper != (r.endTaper < 0.75)) * 0.8;
        if (g.taper && r.endTaper < 0.75) reason += "a taper, ";
        d += (g.upright != r.upright) * 0.7;
        d += (g.chamfer != (r.chamfers >= 2)) * 0.6;
        if (!g.base.empty() && g.base != "any" && !r.base.empty() && r.base != "any") d += (g.base != r.base) * 0.6;
        if (reason.size() > 2) reason.resize(reason.size() - 2);
        scored.emplace_back(d, id, reason.empty() ? std::string("proportion") : reason);
    }
    std::sort(scored.begin(), scored.end());
    for (size_t i = 0; i < scored.size() && i < 3; ++i) out.nearest.push_back({std::get<1>(scored[i]), std::get<2>(scored[i])});
    const std::string parent = out.nearest.empty() ? "neutral" : out.nearest.front().first;
    Json ps;
    std::string w;
    lib.resolve(parent, ps, w);

    // The language.
    Json s = Json::object();
    s.set("id", Json::string(o.id.empty() ? "from-image" : o.id));
    s.set("parent", Json::string(parent));
    Json about = Json::object();
    about.set("name", Json::string(o.name.empty() ? "Read from " + (o.file.empty() ? std::string("a picture") : o.file) : o.name));
    about.set("name_zh", Json::string(o.name.empty() ? "看图反推" + (o.file.empty() ? std::string() : "：" + o.file) : o.name));
    about.set("family", Json::string(st::text(ps, "about", "family", "hard-surface")));
    std::string summary = std::string(r.upright ? "Upright" : "Lying") + " " + r.base + " body " + num(r.proportion[0], 2) + ":" + num(r.proportion[1], 2) + ":1";
    if (r.holes) summary += ", " + std::to_string(r.holes) + " hole(s) through";
    if (r.filletTiers) summary += ", " + std::to_string(r.filletTiers) + " fillet tier(s)";
    if (!r.seams.empty()) summary += ", " + std::to_string(r.seams.size()) + " split line(s)";
    about.set("summary", Json::string(summary + " (read from a picture)"));
    Json principles = Json::array();
    for (const std::string& l : r.order) principles.push(Json::string(l));
    about.set("principles", principles);
    about.set("sources", Json::array({Json::string("read from a reference picture: proportions, corners, holes and split lines measured on its outline (the method only)")}));
    // Scoring 61D: the parent's own words (its summary in Chinese, works, keywords, its differences, its period) are not
    // this language's: emptied, so it does not describe the parent's works.
    about.set("summary_zh", Json::string("看图反推：" + summary));
    for (const char* f : {"works", "keywords", "differs_from", "related", "aliases", "references", "features", "features_zh"}) about.set(f, Json::array());
    about.set("period", Json::string("read from a picture"));
    s.set("about", about);
    Json massing = Json::object();
    massing.set("base", Json::string(r.base.empty() ? "any" : r.base));
    massing.set("proportion", Json::array({Json::number(std::round(r.proportion[0] * 100) / 100), Json::number(std::round(r.proportion[1] * 100) / 100), Json::number(1)}));
    massing.set("strength", Json::number(0.85));
    massing.set("direction", Json::string(r.upright ? "vertical" : r.proportion[0] > 1.6 ? "long" : "none"));
    massing.set("symmetry", Json::string(r.mirror ? "mirror" : "none"));
    s.set("massing", massing);
    // Operations in the modeling-logic order: the body (relations), holes and taper (masses), roundings and split lines
    // (details).
    Json ops = Json::array();
    auto op = [&](std::initializer_list<std::pair<const char*, Json>> f) {
        Json o2 = Json::object();
        for (const auto& [k, v] : f) o2.set(k, v);
        ops.push(o2);
    };
    op({{"op", Json::string("proportion")}, {"name", Json::string("body")}, {"note", Json::string("relations: toward the proportion read")}});
    if (r.upright) op({{"op", Json::string("stand")}, {"name", Json::string("upright")}, {"note", Json::string("relations: it stands up")}});
    if (r.endTaper < 0.75)
        op({{"op", Json::string("taper")}, {"name", Json::string("toward one end")}, {"scale", Json::number(std::max(0.1, std::round(r.endTaper * 100) / 100))},
            {"note", Json::string("masses: drawn toward the narrow end seen")}});
    if (r.holes > 0)
        op({{"op", Json::string("hole")}, {"name", Json::string("through")}, {"axis", Json::string("short")}, {"count", Json::number(r.holes)},
            {"size", Json::number(std::clamp(std::round(r.holeShare * 100) / 100, 0.1, 0.8))}, {"note", Json::string("masses: opened right through")}});
    const bool chamfered = r.chamfers >= 2 && r.filletTiers == 0;
    if (chamfered)
        op({{"op", Json::string("chamfer")}, {"name", Json::string("corners")}, {"on", Json::string("all")}, {"size", Json::number(0.12)},
            {"note", Json::string("details: the corners chamfered, as the outline shows")}});
    // Scoring 61D: each size on the edges whose outline corners showed it (the top corners' size on the top rim, the
    // bottom's on the foot), the biggest first; one size all round when every corner showed the same.
    for (int k = 0; k < r.filletTiers && k < 3; ++k) {
        const double sz = k < int(r.tierSizes.size()) ? r.tierSizes[size_t(k)] : 0.1;
        bool top = false, bottom = false;
        for (int c = 0; c < 4; ++c)
            if (r.corners[size_t(c)].kind == "round" && std::abs(r.corners[size_t(c)].size - sz) <= 0.2 * sz) (c < 2 ? top : bottom) = true;
        const char* on = r.filletTiers == 1 || (top && bottom) ? "all" : top ? "top" : bottom ? "bottom" : "remaining";
        op({{"op", Json::string("fillet")}, {"name", Json::string("tier " + std::to_string(k + 1))}, {"on", Json::string(on)},
            {"size", Json::number(std::clamp(std::round(sz * 1000) / 1000, 0.005, 1.0))},
            {"note", Json::string(std::string(k == 0 ? "details: the biggest radius first" : "details: a tier smaller") + " (the " + on + " corners of the outline)")}});
    }
    if (!r.seams.empty()) {
        // Lines across the picture's height cut along its vertical side: that side's axis by the proportion.
        int horiz = 0;
        double at = 1;
        for (const auto& sm : r.seams) horiz += sm.horizontal, at = std::min(at, sm.at);
        const bool h = horiz * 2 >= int(r.seams.size());
        // Scoring 61D: a level line in a front or side view cuts across z (a "short" axis was ambiguous on a body with two
        // equal short sides and gave a vertical slot); an upright line across the picture's width runs along x. "at"
        // counts from the axis's start (the foot for z), the picture's from its top: turned over.
        const bool plan = o.view == "top";
        const char* axis = h ? (plan ? "y" : "z") : "x";
        if (h && !plan) at = 1;
        for (const auto& sm : r.seams)
            if (sm.horizontal == h && h && !plan) at = std::min(at, 1 - sm.at);
        op({{"op", Json::string("groove")}, {"name", Json::string("split lines")}, {"axis", Json::string(axis)}, {"count", Json::number(int(r.seams.size()))},
            {"at", Json::number(std::clamp(std::round(at * 100) / 100, 0.05, 0.95))}, {"width", Json::number(0.03)}, {"depth", Json::number(0.03)},
            {"optional", Json::boolean(true)}, {"note", Json::string("details: the split lines seen, last")}});
    }
    Json seq = Json::object();
    seq.set("ops", ops);
    s.set("sequence", seq);
    Json edges = Json::object();
    edges.set("kind", Json::string(chamfered ? "chamfer" : r.filletTiers ? "fillet" : r.base == "blob" ? "fillet" : "sharp"));
    edges.set("tiers", Json::number(std::min(4, r.filletTiers)));
    if (!r.tierSizes.empty()) {
        edges.set("first", Json::number(std::clamp(std::round(r.tierSizes[0] * 100) / 100, 0.01, 1.0)));
        if (r.tierSizes.size() > 1) edges.set("ratio", Json::number(std::clamp(std::round(r.tierSizes[1] / r.tierSizes[0] * 100) / 100, 0.05, 1.0)));
    }
    s.set("edges", edges);
    Json seams = Json::object();
    seams.set("density", Json::string(r.seamDensity));
    s.set("seams", seams);
    // Recognition: what was read, as checks on the result.
    Json crit = Json::array();
    auto criterion = [&](const char* measure, const char* bound, double v, const std::string& what) {
        Json c = Json::object();
        c.set("measure", Json::string(measure));
        c.set(bound, Json::number(v));
        c.set("what", Json::string(what));
        crit.push(c);
    };
    criterion("elongation", "min", std::max(1.0, std::round(r.proportion[0] * 0.75 * 100) / 100), "about as long as the picture's");
    criterion("elongation", "max", std::round(r.proportion[0] * 1.35 * 100) / 100 + 0.1, "not longer than the picture's");
    if (r.holes) criterion("through_holes", "min", 1, "opened right through, as the picture");
    if (r.filletTiers >= 2) criterion("fillet_tiers", "min", 2, "radii in tiers, as the outline shows");
    else if (r.filletTiers == 1) criterion("fillet_share", "min", 0.05, "rounded corners");
    if (!r.seams.empty()) criterion("seam_lines", "min", 1, "split lines, as the picture");
    if (r.endTaper < 0.75) criterion("end_taper", "max", std::round((r.endTaper + 0.2) * 100) / 100, "narrower at one end");
    Json rec = Json::object();
    rec.set("criteria", crit);
    s.set("recognition", rec);
    s.set("_note", Json::string("Card 61D: read back from a picture (reference_image op=form_style). Read: " + std::to_string(r.could.size()) +
                                " things; not read: " + std::to_string(r.couldNot.size()) + "; given by the AI: " + std::to_string(r.given.size()) + "."));
    out.style = s;
    if (const auto p = lib.validate(s); !p.empty()) return why = "the language read does not check: " + p.front(), false;

    // A storyboard draft (card 39X2): the four levels as frames, the outline, holes and split lines drawn on the picture.
    Json board = Json::object();
    board.set("kind", Json::string("form language from a picture"));
    board.set("symmetry", Json::string(r.mirror ? "mirror left-right" : "none"));
    Json strat = Json::object();
    // Card FORMUSE: the base first (its form, made for likeness), then the language as how it is treated.
    strat.set("approach", Json::string("base surface first (get_guide topic=base_surface: a " + r.base +
                                       " body, or a SectionCage base for a real object, checked for likeness), then form language " + s.str("id") +
                                       " (parent " + parent + ") on it"));
    strat.set("why", Json::string("read from the picture: " + summary));
    strat.set("source", Json::string("ai"));
    board.set("strategy", strat);
    if (!o.file.empty()) board.set("images", Json::array({Json::string(o.file)}));
    Json frames = Json::array();
    auto frame = [&](const std::string& title, const std::string& does, const std::string& method, const std::string& targets) {
        Json f = Json::object();
        f.set("title", Json::string(title));
        f.set("does", Json::string(does));
        f.set("method", Json::string(method));
        f.set("targets", Json::string(targets));
        frames.push(f);
    };
    frame("relations", r.order.size() > 0 ? r.order[0] : "",
          "the base at the proportion: Box / Ellipsoid for a study, a SectionCage base for a real object (stations at the outline's turns, check likeness)", "the whole");
    frame("masses", r.order.size() > 1 ? r.order[1] : "", "taper, hole (Cylinder + BooleanDifference); on a base, its own masses stay", "the body");
    frame("details", r.order.size() > 2 ? r.order[2] : "", "fillet tiers (FilletEdge), split lines (Contour + Groove)", "edges, faces");
    frame("commands", "intent op=form_style id=<the body> style=" + s.str("id") + "; then check style_fit and check likeness against the body",
          "intent op=form_style", "the body");
    board.set("frames", frames);
    Json lines = Json::array();
    auto rect = [&](int f, int a, int b, int c, int d) {
        Json l = Json::object();
        l.set("frame", Json::number(f));
        l.set("closed", Json::boolean(true));
        l.set("curve", Json::boolean(false));
        l.set("points", Json::array({Json::array({Json::number(a), Json::number(b)}), Json::array({Json::number(c), Json::number(b)}),
                                     Json::array({Json::number(c), Json::number(d)}), Json::array({Json::number(a), Json::number(d)})}));
        lines.push(l);
    };
    rect(0, r.box[0], r.box[1], r.box[2], r.box[3]);
    for (const auto& hb : r.holeBoxes) rect(1, hb[0], hb[1], hb[2], hb[3]);
    for (const auto& sm : r.seams) {
        if (sm.pixel <= 0) continue;
        Json l = Json::object();
        l.set("frame", Json::number(2));
        l.set("curve", Json::boolean(false));
        l.set("points", sm.horizontal ? Json::array({Json::array({Json::number(r.box[0]), Json::number(sm.pixel)}), Json::array({Json::number(r.box[2]), Json::number(sm.pixel)})})
                                      : Json::array({Json::array({Json::number(sm.pixel), Json::number(r.box[1])}), Json::array({Json::number(sm.pixel), Json::number(r.box[3])})}));
        lines.push(l);
    }
    board.set("lines", lines);
    out.board = board;

    // The answer.
    std::string t = "Read from the picture" + (o.file.empty() ? std::string() : " (" + o.file + ", seen from the " + o.view + ")") + ":\n";
    for (const auto& c : r.could) t += "- read: " + c + "\n";
    for (const auto& c : r.couldNot) t += "- NOT read: " + c + "\n";
    if (!r.given.empty()) {
        t += "- given by you (read=), over the picture's: ";
        for (size_t i = 0; i < r.given.size(); ++i) t += (i ? ", " : "") + r.given[i];
        t += "\n";
    }
    t += "\nThe rough order of operations (relations -> masses -> details -> commands):\n";
    for (size_t i = 0; i < r.order.size(); ++i) t += std::to_string(i + 1) + ". " + r.order[i] + "\n";
    t += std::to_string(r.order.size() + 1) + ". commands: intent op=form_style id=<the body> style=" + s.str("id") +
         " (the body first: for a real object a base made the base-surface way and checked for likeness; then the language; then check style_fit and "
         "check likeness against the body)\n";
    t += "\nNearest library languages by these numbers:\n";
    for (const auto& [id, why2] : out.nearest) t += "- " + id + " (" + why2 + ")\n";
    out.text = t;
    return true;
}

}  // namespace dn::form::reverse
