// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66S-2: Relief, Lattice and TextOn (the tools that work over a surface's sheet). See ScaleDecor.h.
#include <algorithm>
#include "SameRandom.h"
#include <cctype>
#include <cmath>
#include <map>
#include <random>

#include "core/CountLimit.h"
#include "core/Deform.h"
#include "core/Offset.h"
#include "core/PointPatterns.h"
#include "core/ScaleDecor.h"
#include "core/SurfaceTools.h"
#include "core/ThroughPoints.h"

namespace dn::scaletools {

namespace {

std::string lowerText(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

// A result with its reason, moved out (results hold unique pointers).
template <class R>
R fail(R& r, std::string why)
{
    r.why = std::move(why);
    return std::move(r);
}

double frac(double x) { return x - std::floor(x); }
double smooth01(double x)
{
    x = std::clamp(x, 0.0, 1.0);
    return x * x * (3 - 2 * x);
}
// The distance across a repeating unit square (wrapping round).
double wrapDist(double x, double y, double cx, double cy)
{
    double dx = x - cx, dy = y - cy;
    dx -= std::round(dx), dy -= std::round(dy);
    return std::sqrt(dx * dx + dy * dy);
}

// Bilinear, wrapping round at the edges (u, v in any range; v up).
double wrapSample(const GrayImage& img, double u, double v)
{
    if (img.width <= 0 || img.height <= 0) return 0;
    const double x = frac(u) * img.width - 0.5, y = (1 - frac(v)) * img.height - 0.5;
    const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
    const double fx = x - x0, fy = y - y0;
    auto at = [&](int i, int j) {
        i = ((i % img.width) + img.width) % img.width, j = ((j % img.height) + img.height) % img.height;
        return double(img.at(i, j));
    };
    const double top = at(x0, y0) * (1 - fx) + at(x0 + 1, y0) * fx, bottom = at(x0, y0 + 1) * (1 - fx) + at(x0 + 1, y0 + 1) * fx;
    return top * (1 - fy) + bottom * fy;
}

double area2(const std::vector<ON_2dPoint>& p)
{
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const ON_2dPoint& q = p[i];
        const ON_2dPoint& r = p[(i + 1) % p.size()];
        a += q.x * r.y - r.x * q.y;
    }
    return 0.5 * a;
}

// Sutherland-Hodgman: `subject` (any simple polygon) clipped by the convex `clip` (counterclockwise).
std::vector<ON_2dPoint> clipByConvex(std::vector<ON_2dPoint> subject, const std::vector<ON_2dPoint>& clip)
{
    for (size_t e = 0; e < clip.size() && !subject.empty(); ++e) {
        const ON_2dPoint a = clip[e], b = clip[(e + 1) % clip.size()];
        auto inside = [&](const ON_2dPoint& p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x) >= 0; };
        auto cross = [&](const ON_2dPoint& p, const ON_2dPoint& q) {
            const double d1 = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
            const double d2 = (b.x - a.x) * (q.y - a.y) - (b.y - a.y) * (q.x - a.x);
            const double t = d1 / (d1 - d2);
            return ON_2dPoint(p.x + t * (q.x - p.x), p.y + t * (q.y - p.y));
        };
        std::vector<ON_2dPoint> out;
        for (size_t i = 0; i < subject.size(); ++i) {
            const ON_2dPoint& p = subject[i];
            const ON_2dPoint& q = subject[(i + 1) % subject.size()];
            const bool pi = inside(p), qi = inside(q);
            if (pi) out.push_back(p);
            if (pi != qi) out.push_back(cross(p, q));
        }
        subject = std::move(out);
    }
    return subject;
}

// A convex polygon (counterclockwise) with every edge moved in by `d`.
std::vector<ON_2dPoint> insetConvex(const std::vector<ON_2dPoint>& poly, double d)
{
    std::vector<ON_2dPoint> out = poly;
    for (size_t i = 0; i < poly.size() && out.size() >= 3; ++i) {
        const ON_2dPoint a = poly[i], b = poly[(i + 1) % poly.size()];
        ON_2dVector e = b - a;
        const double len = e.Length();
        if (len < 1e-15) continue;
        const ON_2dVector n(e.y / len, -e.x / len);  // outward for counterclockwise
        out = clipConvex(out, a - d * n, n);
    }
    return out;
}

// Points removed where they lie (nearly) on the line between their neighbours, and doubles.
std::vector<ON_2dPoint> tidy(const std::vector<ON_2dPoint>& p, double tol)
{
    std::vector<ON_2dPoint> out;
    for (const auto& q : p)
        if (out.empty() || out.back().DistanceTo(q) > tol) out.push_back(q);
    while (out.size() > 1 && out.front().DistanceTo(out.back()) <= tol) out.pop_back();
    return out;
}

bool insidePolygon(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const ON_2dPoint &a = poly[i], &b = poly[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

std::vector<ON_2dPoint> samplePolygon(const ON_Curve& c, const ON_Plane& pl, int n)
{
    std::vector<ON_2dPoint> out;
    // Polylines by their corners (exact), anything else by points along it.
    ON_SimpleArray<ON_3dPoint> pts;
    ON_Polyline poly;
    if (c.IsPolyline(&pts) >= 4) {
        for (int i = 0; i + 1 < pts.Count(); ++i) {
            double s = 0, t = 0;
            pl.ClosestPointTo(pts[i], &s, &t);
            out.emplace_back(s, t);
        }
    } else {
        for (int i = 0; i < n; ++i) {
            double s = 0, t = 0;
            pl.ClosestPointTo(c.PointAt(c.Domain().ParameterAt(double(i) / n)), &s, &t);
            out.emplace_back(s, t);
        }
    }
    if (area2(out) < 0) std::reverse(out.begin(), out.end());
    return out;
}

std::unique_ptr<ON_Brep> asBrep(std::unique_ptr<ON_Geometry> g)
{
    if (auto* b = ON_Brep::Cast(g.get())) {
        g.release();
        return std::unique_ptr<ON_Brep>(b);
    }
    return nullptr;
}

}  // namespace

// ================================================================ the sheet's side

bool sheetFlipped(const ON_Brep& b, int face)
{
    if (face < 0 || face >= b.m_F.Count()) return false;
    const ON_BrepFace& f = b.m_F[face];
    if (b.IsSolid()) return f.m_bRev;
    const ON_Surface* s = f.SurfaceOf();
    if (!s || !(s->IsClosed(0) || s->IsClosed(1))) return f.m_bRev;
    const double u = s->Domain(0).Mid(), v = s->Domain(1).Mid();
    ON_3dPoint p;
    ON_3dVector n;
    if (!s->EvNormal(u, v, p, n)) return f.m_bRev;
    const ON_3dPoint c = f.BoundingBox().Center();
    return (p - c) * n < 0;
}

// ================================================================ Relief

const char* seamlessName(Seamless s) { return s == Seamless::None ? "None" : s == Seamless::Blend ? "Blend" : "Mirror"; }
std::optional<Seamless> seamlessNamed(const std::string& text)
{
    const std::string t = lowerText(text);
    if (t == "none" || t == "no") return Seamless::None;
    if (t == "blend" || t == "yes") return Seamless::Blend;
    if (t == "mirror") return Seamless::Mirror;
    return std::nullopt;
}

const std::vector<std::string>& builtinPictures()
{
    static const std::vector<std::string> n{"Hammered", "Waves", "Weave", "Scales", "Dots"};
    return n;
}

std::optional<GrayImage> builtinPicture(const std::string& name, int size)
{
    std::string which;
    for (const auto& n : builtinPictures())
        if (lowerText(n) == lowerText(name)) which = n;
    if (which.empty()) return std::nullopt;
    GrayImage img;
    img.width = img.height = std::max(16, size);
    img.values.resize(size_t(img.width) * size_t(img.height));
    // Hammered: dents at jittered points (seeded), each a shallow bowl.
    std::vector<std::pair<ON_2dPoint, double>> dents;
    if (which == "Hammered") {
        std::mt19937 rng(7);
        dn::UniformReal u(0, 1);
        const int g = 6;
        for (int i = 0; i < g; ++i)
            for (int j = 0; j < g; ++j) dents.push_back({ON_2dPoint{(i + 0.2 + 0.6 * u(rng)) / g, (j + 0.2 + 0.6 * u(rng)) / g}, (0.55 + 0.3 * u(rng)) / g});
    }
    for (int py = 0; py < img.height; ++py)
        for (int px = 0; px < img.width; ++px) {
            const double x = (px + 0.5) / img.width, y = 1 - (py + 0.5) / img.height;
            double v = 0;
            if (which == "Hammered") {
                v = 1;
                for (const auto& [c, r] : dents) {
                    const double d = wrapDist(x, y, c.x, c.y) / r;
                    if (d < 1) v = std::min(v, 1 - 0.8 * (1 - d * d));
                }
            } else if (which == "Waves") {
                v = 0.5 + 0.5 * std::sin(2 * ON_PI * (2 * x + 0.25 * std::sin(2 * ON_PI * y)));
            } else if (which == "Weave") {
                const int n = 4;
                const double u = x * n, w = y * n;
                const int iu = int(std::floor(u)), iw = int(std::floor(w));
                const double ph = std::sin(ON_PI * frac(w)), pv = std::sin(ON_PI * frac(u));
                const bool over = ((iu + iw) % 2) == 0;
                v = over ? std::max(ph, 0.55 * pv) : std::max(0.55 * ph, pv);
            } else if (which == "Scales") {
                // Rows of round scales, each row half a scale over, the upper row over the lower.
                const int n = 6;
                v = 0;
                for (int j = 0; j < n; ++j)
                    for (int i = 0; i < n; ++i) {
                        const double cx = (i + 0.5 * (j % 2)) / n, cy = double(j) / n;
                        const double d = wrapDist(x, y, cx, cy) * n / 0.62;
                        if (d < 1) v = std::max(v, std::sqrt(1 - d * d) * (0.75 + 0.25 * smooth01((y - cy + 1) * n - std::floor((y - cy + 1) * n))));
                    }
            } else if (which == "Dots") {
                const int n = 5;
                double best = 1e9;
                for (int j = 0; j < n; ++j)
                    for (int i = 0; i < n; ++i) best = std::min(best, wrapDist(x, y, (i + 0.5) / n, (j + 0.5) / n) * n);
                v = 1 - smooth01((best - 0.28) / 0.08);
            }
            img.values[size_t(py) * size_t(img.width) + size_t(px)] = float(std::clamp(v, 0.0, 1.0));
        }
    return img;
}

double tiledValue(const GrayImage& img, double X, double Y, double tile, Seamless seam)
{
    if (!(tile > 0)) return 0;
    double u = X / tile, v = Y / tile;
    if (seam == Seamless::Mirror) {
        const long iu = long(std::floor(u)), iv = long(std::floor(v));
        u = frac(u), v = frac(v);
        if (iu % 2) u = 1 - u;
        if (iv % 2) v = 1 - v;
        return wrapSample(img, u, v);
    }
    u = frac(u), v = frac(v);
    if (seam == Seamless::None) return img.sample(u, v);
    // Blend: towards the edges the picture fades into itself moved half a tile, which is the same on both sides.
    const double band = 0.18;
    const double w = smooth01(std::min({u, 1 - u, v, 1 - v}) / band);
    return w * img.sample(u, v) + (1 - w) * img.sample(frac(u + 0.5), frac(v + 0.5));
}

namespace {
struct ReliefGrid {
    int nx = 0, ny = 0;
    double tx = 1, ty = 1;  // the tiles, fitted to a whole number round closed directions
};
ReliefGrid reliefGrid(const SheetMap& map, const ReliefSettings& s, int most)
{
    ReliefGrid g;
    const double tile = std::max(s.tile, 1e-9);
    g.tx = map.closedX ? map.lengthX / std::max(1.0, std::round(map.lengthX / tile)) : tile;
    g.ty = map.closedY ? map.lengthY / std::max(1.0, std::round(map.lengthY / tile)) : tile;
    const double tilesX = map.lengthX / g.tx, tilesY = map.lengthY / g.ty;
    double per = std::max(4, s.samples);
    const double want = (tilesX * per + 1) * (tilesY * per + 1);
    if (want > most) per = std::max(4.0, std::floor(std::sqrt(most / std::max(1e-9, tilesX * tilesY))));
    g.nx = std::max(2, int(std::ceil(tilesX * per)));
    g.ny = std::max(2, int(std::ceil(tilesY * per)));
    return g;
}
}  // namespace

std::string reliefTooMany(const SheetMap& map, const ReliefSettings& s)
{
    if (!map.ok()) return {};
    const double tile = std::max(s.tile, 1e-9);
    return tooMany(std::max(1.0, map.lengthX / tile) * std::max(1.0, map.lengthY / tile), "tiles of the picture");
}

std::unique_ptr<ON_Mesh> reliefMesh(const SheetMap& map, const GrayImage& img, const ReliefSettings& s, int* perTile)
{
    if (!map.ok() || img.width <= 0 || !reliefTooMany(map, s).empty()) return nullptr;
    const ReliefGrid g = reliefGrid(map, s, s.most);
    if (perTile) *perTile = int(std::round(g.nx / std::max(1e-9, map.lengthX / g.tx)));
    auto m = std::make_unique<ON_Mesh>(g.nx * g.ny, (g.nx + 1) * (g.ny + 1), false, false);
    for (int j = 0; j <= g.ny; ++j)
        for (int i = 0; i <= g.nx; ++i) {
            const double X = map.startX + map.lengthX * i / g.nx, Y = map.startY + map.lengthY * j / g.ny;
            double v = tiledValue(img, (X - map.startX) / g.tx, (Y - map.startY) / g.ty, 1, s.seam);
            if (s.invert) v = 1 - v;
            m->SetVertex(m->VertexCount(), map.point(X, Y, s.depth * v));
        }
    for (int j = 0; j < g.ny; ++j)
        for (int i = 0; i < g.nx; ++i) {
            const int a = j * (g.nx + 1) + i;
            // At a pole (a sphere's) two corners are one point: a triangle there, nothing where it is a line.
            int q[4] = {a, a + 1, a + g.nx + 2, a + g.nx + 1}, k[4], n = 0;
            for (int c = 0; c < 4; ++c) {
                const ON_3dPoint p(m->m_V[q[c]]);
                bool same = false;
                for (int e = 0; e < n; ++e) same = same || p.DistanceTo(ON_3dPoint(m->m_V[k[e]])) < 1e-9 * (1 + std::abs(p.x) + std::abs(p.y) + std::abs(p.z));
                if (!same) k[n++] = q[c];
            }
            if (n == 4) m->SetQuad(m->FaceCount(), k[0], k[1], k[2], k[3]);
            else if (n == 3) m->SetTriangle(m->FaceCount(), k[0], k[1], k[2]);
        }
    // Faces turned to the sheet's front (its normal side).
    if (m->FaceCount() > 0) {
        m->ComputeFaceNormals();
        const ON_3dVector n0 = map.normal(map.startX + map.lengthX / 2, map.startY + map.lengthY / 2);
        const int mid = std::min(m->FaceCount() - 1, (g.ny / 2) * g.nx + g.nx / 2);
        if (ON_3dVector(m->m_FN[mid]) * n0 < 0) m->Flip();
    }
    m->ComputeVertexNormals();
    return m;
}

std::unique_ptr<ON_NurbsSurface> reliefSurface(const SheetMap& map, const GrayImage& img, const ReliefSettings& s)
{
    if (!map.ok() || img.width <= 0 || !reliefTooMany(map, s).empty()) return nullptr;
    const ReliefGrid g = reliefGrid(map, s, std::min(s.most, 160 * 160));
    std::vector<std::vector<ON_3dPoint>> grid(size_t(g.nx + 1));
    for (int i = 0; i <= g.nx; ++i)
        for (int j = 0; j <= g.ny; ++j) {
            const double X = map.startX + map.lengthX * i / g.nx, Y = map.startY + map.lengthY * j / g.ny;
            double v = tiledValue(img, (X - map.startX) / g.tx, (Y - map.startY) / g.ty, 1, s.seam);
            if (s.invert) v = 1 - v;
            grid[size_t(i)].push_back(map.point(X, Y, s.depth * v));
        }
    return surfaceFromGrid(grid, false, 3);
}

std::vector<std::unique_ptr<ON_Curve>> traceOutlines(const GrayImage& img, double threshold, double width,
                                                     const std::function<ON_3dPoint(double, double)>& place, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (img.width <= 1 || img.height <= 1 || !(width > 0)) return out;
    // A grid of at most 256 across, with a black border so every outline closes.
    const int W = std::min(256, img.width), H = std::max(2, int(std::lround(double(W) * img.height / img.width)));
    const int GW = W + 2, GH = H + 2;
    std::vector<double> g(size_t(GW) * size_t(GH), 0.0);
    auto val = [&](int i, int j) { return g[size_t(j) * size_t(GW) + size_t(i)]; };
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) g[size_t(j + 1) * size_t(GW) + size_t(i + 1)] = img.sample((i + 0.5) / W, (j + 0.5) / H);
    // Marching squares: segments between points on cell edges, each edge point keyed so loops can be chained.
    auto key = [&](int i, int j, int dir) { return (long long)(j * GW + i) * 2 + dir; };  // dir 0: edge to the right, 1: up
    std::map<long long, ON_2dPoint> where;
    std::map<long long, std::vector<long long>> link;
    auto edgePoint = [&](int i, int j, int dir) {
        const long long k = key(i, j, dir);
        if (!where.count(k)) {
            const double a = val(i, j), b = dir == 0 ? val(i + 1, j) : val(i, j + 1);
            const double t = std::abs(b - a) > 1e-12 ? std::clamp((threshold - a) / (b - a), 0.0, 1.0) : 0.5;
            where[k] = dir == 0 ? ON_2dPoint(i + t, j) : ON_2dPoint(i, j + t);
        }
        return k;
    };
    for (int j = 0; j + 1 < GH; ++j)
        for (int i = 0; i + 1 < GW; ++i) {
            const bool c0 = val(i, j) >= threshold, c1 = val(i + 1, j) >= threshold, c2 = val(i + 1, j + 1) >= threshold, c3 = val(i, j + 1) >= threshold;
            const int cs = (c0 ? 1 : 0) | (c1 ? 2 : 0) | (c2 ? 4 : 0) | (c3 ? 8 : 0);
            if (cs == 0 || cs == 15) continue;
            const long long bottom = edgePoint(i, j, 0), right = edgePoint(i + 1, j, 1), top = edgePoint(i, j + 1, 0), left = edgePoint(i, j, 1);
            auto seg = [&](long long a, long long b) { link[a].push_back(b), link[b].push_back(a); };
            switch (cs) {
            case 1: case 14: seg(left, bottom); break;
            case 2: case 13: seg(bottom, right); break;
            case 3: case 12: seg(left, right); break;
            case 4: case 11: seg(right, top); break;
            case 6: case 9: seg(bottom, top); break;
            case 7: case 8: seg(left, top); break;
            case 5: seg(left, top), seg(bottom, right); break;
            case 10: seg(left, bottom), seg(right, top); break;
            }
        }
    const double height = width * H / W;
    std::map<long long, bool> used;
    for (auto& [start, nb] : link) {
        if (used[start]) continue;
        std::vector<ON_2dPoint> loop;
        long long prev = -1, cur = start;
        while (!used[cur]) {
            used[cur] = true;
            loop.push_back(where[cur]);
            long long next = -1;
            for (long long n : link[cur])
                if (n != prev && !used[n]) {
                    next = n;
                    break;
                }
            if (next < 0) break;
            prev = cur, cur = next;
        }
        if (loop.size() < 6 || std::abs(area2(loop)) < 4) continue;
        // Fewer points (every other one past a few), then a smooth closed curve with them as control points.
        std::vector<ON_3dPoint> pts;
        const size_t step = loop.size() > 400 ? 3 : loop.size() > 60 ? 2 : 1;
        for (size_t i = 0; i < loop.size(); i += step) {
            const double x = (loop[i].x - 1 + 0.5) / W * width, y = (loop[i].y - 1 + 0.5) / H * height;
            pts.push_back(place ? place(x, y) : ON_3dPoint(x, y, 0));
        }
        if (pts.size() < 4) continue;
        if (auto c = curveFromPoints(pts, 3, false, true)) {
            (void)tol;
            out.push_back(std::move(c));
        }
    }
    return out;
}

// ================================================================ Lattice

const char* latticeKindName(LatticeKind k) { return k == LatticeKind::Hex ? "Hex" : "Voronoi"; }
std::optional<LatticeKind> latticeKindNamed(const std::string& text)
{
    const std::string t = lowerText(text);
    if (t == "hex" || t == "honeycomb" || t == "h") return LatticeKind::Hex;
    if (t == "voronoi" || t == "v" || t == "cells") return LatticeKind::Voronoi;
    return std::nullopt;
}

// The Voronoi cells of the first `count` points (of `pts`) inside the convex `box`, each cut only by the points within
// `reach` of it (a lattice's seeds are spread at most about a cell apart, so the far ones cannot touch its cell): linear
// in the number of points, where cutting by every other point is quadratic.
static std::vector<std::vector<ON_2dPoint>> nearCells(const std::vector<ON_2dPoint>& pts, size_t count, const std::vector<ON_2dPoint>& box, double reach)
{
    std::map<std::pair<long, long>, std::vector<size_t>> grid;
    auto key = [&](const ON_2dPoint& p) { return std::make_pair(long(std::floor(p.x / reach)), long(std::floor(p.y / reach))); };
    for (size_t i = 0; i < pts.size(); ++i) grid[key(pts[i])].push_back(i);
    std::vector<std::vector<ON_2dPoint>> out(count);
    for (size_t i = 0; i < count && i < pts.size(); ++i) {
        std::vector<ON_2dPoint> cell = box;
        const auto k = key(pts[i]);
        for (long dx = -1; dx <= 1; ++dx)
            for (long dy = -1; dy <= 1; ++dy) {
                auto it = grid.find({k.first + dx, k.second + dy});
                if (it == grid.end()) continue;
                for (size_t j : it->second) {
                    if (j == i) continue;
                    const ON_2dVector d = pts[j] - pts[i];
                    if (d.Length() < 1e-12) continue;
                    cell = clipConvex(cell, ON_2dPoint(0.5 * (pts[i].x + pts[j].x), 0.5 * (pts[i].y + pts[j].y)), d);
                    if (cell.size() < 3) break;
                }
            }
        out[i] = std::move(cell);
    }
    return out;
}

std::vector<std::vector<ON_2dPoint>> latticeCells(const std::vector<ON_2dPoint>& region, const LatticeSettings& s, bool periodicX, double lengthX)
{
    std::vector<std::vector<ON_2dPoint>> out;
    if (region.size() < 3 || !(s.cell > 0)) return out;
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const auto& p : region) x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y);
    const double a = s.cell;
    if ((x1 - x0) * (y1 - y0) / (a * a) > 6000) return out;  // too many: refused by the caller's check
    std::vector<ON_2dPoint> seeds;
    // The seeds: a hexagonal lattice, or points spread at random (no two nearer than most of a cell), then evened.
    double ax = a;
    if (periodicX && lengthX > 0) ax = lengthX / std::max(1.0, std::round(lengthX / a));
    const double X0 = x0 - 2 * a, X1 = x1 + 2 * a, Y0 = y0 - 2 * a, Y1 = y1 + 2 * a;
    if (s.kind == LatticeKind::Hex) {
        const double dy = ax * std::sqrt(3.0) / 2;
        int row = 0;
        for (double y = Y0; y <= Y1; y += dy, ++row)
            for (double x = (periodicX ? x0 : X0) + (row % 2 ? ax / 2 : 0); x <= X1; x += ax) {
                if (periodicX && x >= x0 + lengthX - 1e-9) break;
                seeds.emplace_back(x, y);
            }
    } else {
        std::mt19937 rng(unsigned(std::max(1, s.seed)));
        dn::UniformReal ux(periodicX ? x0 : X0, periodicX ? x0 + lengthX : X1), uy(Y0, Y1);
        const double areaAll = (periodicX ? lengthX : X1 - X0) * (Y1 - Y0);
        const int tries = int(areaAll / (a * a) * 40) + 50;
        auto spacing = [&](const ON_2dPoint& p) {
            const double f = s.field ? std::clamp(s.field(p.x, p.y), 0.0, 1.0) : 0;
            return 0.8 * a * (1 - 0.5 * f);
        };
        auto dist = [&](const ON_2dPoint& p, const ON_2dPoint& q) {
            double dx = p.x - q.x;
            if (periodicX && lengthX > 0) dx -= lengthX * std::round(dx / lengthX);
            return std::hypot(dx, p.y - q.y);
        };
        // A grid of buckets a cell wide, so each try looks only near itself.
        const double b = 0.4 * a;
        std::map<std::pair<long, long>, std::vector<size_t>> bucket;
        auto cellOf = [&](const ON_2dPoint& p) { return std::make_pair(long(std::floor(p.x / b)), long(std::floor(p.y / b))); };
        for (int t = 0; t < tries; ++t) {
            const ON_2dPoint p{ux(rng), uy(rng)};
            const double r = spacing(p);
            const auto c = cellOf(p);
            const long reach = long(std::ceil(r / b)) + 1;
            bool ok = true;
            for (long i = -reach; i <= reach && ok; ++i)
                for (long j = -reach; j <= reach && ok; ++j) {
                    auto it = bucket.find({c.first + i, c.second + j});
                    if (it == bucket.end()) continue;
                    for (size_t k : it->second)
                        if (dist(p, seeds[k]) < std::min(r, spacing(seeds[k]))) {
                            ok = false;
                            break;
                        }
                }
            // Across the seam: the far side too.
            if (ok && periodicX && (p.x - x0 < a * 1.5 || x0 + lengthX - p.x < a * 1.5))
                for (size_t k = 0; k < seeds.size() && ok; ++k)
                    if (dist(p, seeds[k]) < std::min(r, spacing(seeds[k]))) ok = false;
            if (!ok) continue;
            bucket[c].push_back(seeds.size());
            seeds.push_back(p);
        }
    }
    if (seeds.size() < 2) return out;
    // Periodic: copies a period either side, so the cells by the seam are whole.
    std::vector<ON_2dPoint> all = seeds;
    if (periodicX)
        for (const auto& p : seeds) all.emplace_back(p.x - lengthX, p.y), all.emplace_back(p.x + lengthX, p.y);
    const std::vector<ON_2dPoint> boxPoly{ON_2dPoint(X0 - lengthX, Y0), ON_2dPoint(X1 + lengthX, Y0), ON_2dPoint(X1 + lengthX, Y1), ON_2dPoint(X0 - lengthX, Y1)};
    auto cells = nearCells(all, seeds.size(), boxPoly, 3 * a);
    // Voronoi: evened twice (each seed moved to its cell's middle).
    if (s.kind == LatticeKind::Voronoi)
        for (int it = 0; it < 2; ++it) {
            for (size_t i = 0; i < seeds.size() && i < cells.size(); ++i) {
                const auto& c = cells[i];
                if (c.size() < 3) continue;
                double A = 0, cx = 0, cy = 0;
                for (size_t k = 0; k < c.size(); ++k) {
                    const auto& p = c[k];
                    const auto& q = c[(k + 1) % c.size()];
                    const double w = p.x * q.y - q.x * p.y;
                    A += w, cx += (p.x + q.x) * w, cy += (p.y + q.y) * w;
                }
                if (std::abs(A) < 1e-300) continue;
                ON_2dPoint m(cx / (3 * A), cy / (3 * A));
                if (periodicX) m.x = x0 + std::fmod(std::fmod(m.x - x0, lengthX) + lengthX, lengthX);
                else m.x = std::clamp(m.x, X0, X1);
                m.y = std::clamp(m.y, Y0, Y1);
                seeds[i] = m;
            }
            all = seeds;
            if (periodicX)
                for (const auto& p : seeds) all.emplace_back(p.x - lengthX, p.y), all.emplace_back(p.x + lengthX, p.y);
            cells = nearCells(all, seeds.size(), boxPoly, 3 * a);
        }
    // Each cell shrunk by half a bar and cut to the region (periodic: to the stretch between the seam's half bars).
    std::vector<ON_2dPoint> clipRegion = region;
    const double minArea = std::max(4 * s.frame * s.frame, 0.04 * a * a);
    for (size_t i = 0; i < seeds.size() && i < cells.size(); ++i) {
        auto c = cells[i];
        if (c.size() < 3) continue;
        if (area2(c) < 0) std::reverse(c.begin(), c.end());
        c = insetConvex(c, s.frame / 2);
        if (c.size() < 3) continue;
        // Periodic: a cell over the seam is moved across whole first (its larger part inside).
        if (periodicX) {
            double cx = 0;
            for (const auto& p : c) cx += p.x;
            cx /= double(c.size());
            const double shift = cx < x0 ? lengthX : cx > x0 + lengthX ? -lengthX : 0;
            for (auto& p : c) p.x += shift;
        }
        auto piece = tidy(clipByConvex(clipRegion, c), s.frame * 1e-3);
        if (piece.size() < 3 || std::abs(area2(piece)) < minArea) continue;
        if (area2(piece) < 0) std::reverse(piece.begin(), piece.end());
        out.push_back(std::move(piece));
    }
    return out;
}

std::unique_ptr<ON_NurbsCurve> roundedLoop(const std::vector<ON_2dPoint>& poly, double smooth, double z)
{
    const size_t n = poly.size();
    if (n < 3) return nullptr;
    std::vector<ON_3dPoint> cv;
    if (smooth <= 1e-6) {
        for (const auto& p : poly) cv.emplace_back(p.x, p.y, z);
        cv.push_back(cv.front());
        auto c = std::make_unique<ON_NurbsCurve>(3, false, 2, int(cv.size()));
        for (size_t i = 0; i < cv.size(); ++i) c->SetCV(int(i), cv[i]);
        c->MakeClampedUniformKnotVector();
        return c;
    }
    // Quadratic, closed: a point each side of every corner (r along its edges) and the corner itself; the curve runs
    // straight between them and turns round the corner starting r/2 before it.
    for (size_t i = 0; i < n; ++i) {
        const ON_2dPoint prev = poly[(i + n - 1) % n], p = poly[i], next = poly[(i + 1) % n];
        const double ein = p.DistanceTo(prev), eout = p.DistanceTo(next);
        const double r = std::min({std::clamp(smooth, 0.0, 1.0) * std::min(ein, eout), 0.49 * ein, 0.49 * eout});
        const ON_2dPoint a = p + (prev - p) * (r / std::max(ein, 1e-300)), b = p + (next - p) * (r / std::max(eout, 1e-300));
        cv.emplace_back(a.x, a.y, z);
        cv.emplace_back(p.x, p.y, z);
        cv.emplace_back(b.x, b.y, z);
    }
    auto c = std::make_unique<ON_NurbsCurve>();
    if (!c->CreatePeriodicUniformNurbs(3, 3, int(cv.size()), cv.data())) return nullptr;
    return c;
}

namespace {
// The sheet with its openings: the outline and the openings in the xy plane, made a flat face and grown by `t` along z.
std::unique_ptr<ON_Brep> sheetSolid(const ON_Curve& outline, const std::vector<std::unique_ptr<ON_NurbsCurve>>& holes, double t, double tol,
                                    std::string& why)
{
    std::vector<const ON_Curve*> loops{&outline};
    for (const auto& h : holes) loops.push_back(h.get());
    PlanarSurfaces face = planarSurfaces(loops, ON_3dVector::ZAxis, tol);
    if (face.breps.empty()) return why = "The flat sheet could not be made.", nullptr;
    // The largest face (the outline's), with every opening.
    size_t best = 0;
    for (size_t i = 0; i < face.breps.size(); ++i)
        if (face.outer[i] == 0) best = i;
    auto solid = extrudeBrep(*face.breps[best], ON_3dVector(0, 0, t), tol);
    if (!solid) why = "The sheet could not be thickened.";
    return solid;
}
}  // namespace

LatticeResult latticeFlat(const ON_Curve& outline, const ON_Plane& plane, const LatticeSettings& s)
{
    LatticeResult out;
    const double tol = std::max(s.tol, 1e-9);
    // In the plane's own coordinates.
    ON_Xform toPlane, fromPlane;
    toPlane.ChangeBasis(ON_xy_plane, plane);
    fromPlane.Rotation(ON_xy_plane, plane);
    std::unique_ptr<ON_Curve> flat(outline.DuplicateCurve());
    flat->Transform(toPlane);
    // The region the openings may take: the outline moved in by the rim.
    const auto outer = samplePolygon(*flat, ON_xy_plane, 256);
    ON_2dPoint c(0, 0);
    for (const auto& p : outer) c += p;
    c /= double(outer.size());
    const OffsetSide side = offsetSideOf(*flat, ON_xy_plane, ON_3dPoint(c.x, c.y, 0));
    OffsetResult in = offsetCurve(*flat, ON_xy_plane, side.side * s.frame, OffsetCorner::Round, tol);
    std::vector<ON_2dPoint> region;
    double best = 0;
    for (const auto& oc : in.curves)
        if (oc && oc->IsClosed()) {
            auto poly = samplePolygon(*oc, ON_xy_plane, 256);
            if (std::abs(area2(poly)) > best) best = std::abs(area2(poly)), region = poly;
        }
    if (region.size() < 3) return fail(out, "The shape is too small for its rim.");
    double ex = 0, ey = 0;
    {
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (const auto& p : region) x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y);
        ex = x1 - x0, ey = y1 - y0;
    }
    if (ex * ey / (s.cell * s.cell) > 6000) return fail(out, "That would be over 6000 openings: make the cell larger.");
    const auto cells = latticeCells(region, s, false, 0);
    std::vector<std::unique_ptr<ON_NurbsCurve>> holes;
    for (const auto& p : cells)
        if (auto h = roundedLoop(p, s.smooth)) holes.push_back(std::move(h));
    out.openings = int(holes.size());
    std::string why;
    auto solid = sheetSolid(*flat, holes, s.flip ? -s.thickness : s.thickness, tol, why);
    if (!solid) return fail(out, why);
    solid->Transform(fromPlane);
    out.brep = std::move(solid);
    return out;
}

LatticeResult latticeFromCells(const ON_Curve& outline, const std::vector<const ON_Curve*>& cells, const ON_Plane& plane, const LatticeSettings& s)
{
    LatticeResult out;
    const double tol = std::max(s.tol, 1e-9);
    ON_Xform toPlane, fromPlane;
    toPlane.ChangeBasis(ON_xy_plane, plane);
    fromPlane.Rotation(ON_xy_plane, plane);
    std::unique_ptr<ON_Curve> flat(outline.DuplicateCurve());
    flat->Transform(toPlane);
    const auto outer = samplePolygon(*flat, ON_xy_plane, 256);
    ON_2dPoint oc(0, 0);
    for (const auto& p : outer) oc += p;
    oc /= double(outer.size());
    OffsetResult rim = offsetCurve(*flat, ON_xy_plane, offsetSideOf(*flat, ON_xy_plane, ON_3dPoint(oc.x, oc.y, 0)).side * s.frame, OffsetCorner::Round, tol);
    std::vector<ON_2dPoint> region;
    for (const auto& r : rim.curves)
        if (r && r->IsClosed()) region = samplePolygon(*r, ON_xy_plane, 256);
    std::vector<std::unique_ptr<ON_NurbsCurve>> holes;
    for (const ON_Curve* c : cells) {
        if (!c || !c->IsClosed()) continue;
        std::unique_ptr<ON_Curve> f(c->DuplicateCurve());
        f->Transform(toPlane);
        f->ChangeDimension(3);
        // In by half a bar (the cell's own middle tells which side is in).
        const auto poly = samplePolygon(*f, ON_xy_plane, 128);
        ON_2dPoint m(0, 0);
        for (const auto& p : poly) m += p;
        m /= double(poly.size());
        OffsetResult in = offsetCurve(*f, ON_xy_plane, offsetSideOf(*f, ON_xy_plane, ON_3dPoint(m.x, m.y, 0)).side * s.frame / 2, OffsetCorner::Round, tol);
        for (auto& h : in.curves) {
            if (!h || !h->IsClosed()) continue;
            const auto hp = samplePolygon(*h, ON_xy_plane, 64);
            bool inside = !region.empty();
            for (const auto& p : hp) inside = inside && insidePolygon(region, p);
            if (!inside) continue;
            ON_NurbsCurve nc;
            if (h->GetNurbForm(nc)) holes.push_back(std::make_unique<ON_NurbsCurve>(nc));
        }
    }
    out.openings = int(holes.size());
    std::string why;
    auto solid = sheetSolid(*flat, holes, s.flip ? -s.thickness : s.thickness, tol, why);
    if (!solid) return fail(out, why);
    solid->Transform(fromPlane);
    out.brep = std::move(solid);
    return out;
}

LatticeResult latticeOn(const SheetMap& map, const LatticeSettings& s)
{
    LatticeResult out;
    const double tol = std::max(s.tol, 1e-9);
    if (!map.ok()) return fail(out, "No surface.");
    // Built in a sheet whose closed direction (if any) runs along x.
    const bool swap = map.closedY && !map.closedX;
    const double LX = swap ? map.lengthY : map.lengthX, LY = swap ? map.lengthX : map.lengthY;
    const double SX = swap ? map.startY : map.startX, SY = swap ? map.startX : map.startY;
    const bool periodic = swap ? map.closedY : map.closedX;
    if (LX * LY / (s.cell * s.cell) > 6000) return fail(out, "That would be over 6000 openings: make the cell larger.");
    const double f = s.frame;
    std::vector<ON_2dPoint> region;
    if (periodic) region = {ON_2dPoint(SX + f / 2, SY + f), ON_2dPoint(SX + LX - f / 2, SY + f), ON_2dPoint(SX + LX - f / 2, SY + LY - f), ON_2dPoint(SX + f / 2, SY + LY - f)};
    else region = {ON_2dPoint(SX + f, SY + f), ON_2dPoint(SX + LX - f, SY + f), ON_2dPoint(SX + LX - f, SY + LY - f), ON_2dPoint(SX + f, SY + LY - f)};
    if (region[1].x <= region[0].x || region[2].y <= region[1].y) return fail(out, "The surface is too small for the frame.");
    LatticeSettings ss = s;
    if (swap && s.field) ss.field = [g = s.field](double x, double y) { return g(y, x); };
    auto cells = latticeCells(region, ss, periodic, LX);
    std::vector<std::unique_ptr<ON_NurbsCurve>> holes;
    for (auto& p : cells) {
        if (swap) {
            for (auto& q : p) std::swap(q.x, q.y);
            std::reverse(p.begin(), p.end());
        }
        if (auto h = roundedLoop(p, s.smooth)) holes.push_back(std::move(h));
    }
    out.openings = int(holes.size());
    // Round a closed surface the sheet's two ends would meet in one place, which no solid can have: a hair's gap is left
    // at the seam (inside the seam's bar).
    const double ex = map.closedX ? std::max(5 * tol, 1e-4 * map.lengthX) : 0, ey = map.closedY ? std::max(5 * tol, 1e-4 * map.lengthY) : 0;
    const double x0 = map.startX + ex, x1 = map.startX + map.lengthX - ex, y0 = map.startY + ey, y1 = map.startY + map.lengthY - ey;
    ON_Polyline rect;
    rect.Append(ON_3dPoint(x0, y0, 0)), rect.Append(ON_3dPoint(x1, y0, 0)), rect.Append(ON_3dPoint(x1, y1, 0)), rect.Append(ON_3dPoint(x0, y1, 0));
    rect.Append(rect[0]);
    ON_PolylineCurve outline(rect);
    std::string why;
    auto flat = sheetSolid(outline, holes, s.flip ? -s.thickness : s.thickness, tol, why);
    if (!flat) return fail(out, why);
    Deformed d = deform(*flat, map.morph(), tol);
    out.brep = asBrep(std::move(d.geometry));
    if (!out.brep) out.why = d.why.empty() ? "The sheet could not be laid on the surface." : d.why;
    return out;
}

// ================================================================ TextOn

TextOnResult textOn(const std::vector<std::shared_ptr<const ON_Curve>>& loops, const SheetMap& map, const TextOnSettings& s)
{
    TextOnResult out;
    const double tol = std::max(s.tol, 1e-9);
    if (loops.empty()) return fail(out, "No letters.");
    ON_BoundingBox box;
    for (const auto& c : loops)
        if (c) box.Union(c->BoundingBox());
    if (!box.IsValid()) return fail(out, "The letters have no size.");
    out.width = box.m_max.x - box.m_min.x;
    // Centred on the anchor.
    const ON_Xform centre = ON_Xform::TranslationTransformation(-box.Center().x, -box.Center().y, -box.m_min.z);
    std::vector<std::unique_ptr<ON_Curve>> moved;
    std::vector<const ON_Curve*> ptrs;
    for (const auto& c : loops) {
        if (!c) continue;
        std::unique_ptr<ON_Curve> m(c->DuplicateCurve());
        m->Transform(centre);
        ptrs.push_back(m.get());
        moved.push_back(std::move(m));
    }
    PlanarSurfaces faces = planarSurfaces(ptrs, ON_3dVector::ZAxis, tol);
    if (faces.breps.empty()) return fail(out, "The letters' outlines are not closed.");
    // Raised: from a little below the surface up; engraved: from the depth to a little above (a cutter).
    const double z0 = s.engrave ? -s.depth : -0.5 * s.raise, z1 = s.engrave ? 0.5 * s.depth : s.raise;
    for (const auto& f : faces.breps) {
        ON_Brep b(*f);
        b.Translate(ON_3dVector(0, 0, z0));
        auto solid = extrudeBrep(b, ON_3dVector(0, 0, z1 - z0), tol);
        if (!solid) continue;
        if (!map.ok()) {
            out.letters.push_back(std::move(solid));
            continue;
        }
        Deformed d = deform(*solid, map.morph(), tol);
        if (auto lb = asBrep(std::move(d.geometry))) out.letters.push_back(std::move(lb));
        else if (out.why.empty()) out.why = d.why;
    }
    if (out.letters.empty() && out.why.empty()) out.why = "No letter could be made.";
    if (out.letters.empty()) out.why += tooSmallForTolerance(std::max(box.m_max.y - box.m_min.y, out.width), tol, "The letters are");  // card 58G
    return out;
}

}  // namespace dn::scaletools
