// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 54A: the exact-preserving engine. See SdfExact.h.
#include "core/SdfExact.h"

#include <algorithm>
#include <limits>
#include <array>
#include <atomic>
#include <chrono>
#include <unordered_set>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <numeric>
#include <set>
#include <thread>
#include <unordered_map>

#include "core/Boolean.h"
#include "core/FlatMeshRefine.h"
#include "core/Meshing.h"
#include "core/QuadRemesh.h"
#include "core/SolidKernel.h"
#include "core/SubD.h"
#include "core/SurfaceTools.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

using Clock = std::chrono::steady_clock;
double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

void parallel(size_t count, int threads, const std::function<void(size_t, size_t)>& work)
{
    int n = threads > 0 ? threads : int(std::max(1u, std::thread::hardware_concurrency()));
    n = int(std::min<size_t>(size_t(n), std::max<size_t>(1, count / 16)));
    if (n <= 1) {
        work(0, count);
        return;
    }
    std::vector<std::thread> pool;
    const size_t chunk = (count + size_t(n) - 1) / size_t(n);
    for (int t = 0; t < n; ++t) {
        const size_t a = size_t(t) * chunk, b = std::min(count, a + chunk);
        if (a < b) pool.emplace_back(work, a, b);
    }
    for (auto& th : pool) th.join();
}

double det3(const ON_Xform& x)
{
    return x.m_xform[0][0] * (x.m_xform[1][1] * x.m_xform[2][2] - x.m_xform[1][2] * x.m_xform[2][1]) -
           x.m_xform[0][1] * (x.m_xform[1][0] * x.m_xform[2][2] - x.m_xform[1][2] * x.m_xform[2][0]) +
           x.m_xform[0][2] * (x.m_xform[1][0] * x.m_xform[2][1] - x.m_xform[1][1] * x.m_xform[2][0]);
}

// ---------------------------------------------------------------- a part's own solid

double roundOf(const SdfNode& n)
{
    double r = 0;
    for (const SdfModifier& m : n.mods)
        if (m.kind == SdfModKind::Round) r += m.a;
    return r;
}

std::unique_ptr<ON_Brep> revolveProfile(std::vector<ON_3dPoint> pts, bool closed)
{
    if (pts.size() < 2) return nullptr;
    if (closed) pts.push_back(pts.front());
    ON_3dPointArray a;
    for (const ON_3dPoint& p : pts) a.Append(p);
    ON_PolylineCurve curve(a);
    std::string why;
    RevolveOptions opt;
    return revolveCurve(curve, ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1)), 2 * ON_PI, 1e-6, why, &opt);
}

// A loop in (r, z) as a profile to turn round the z axis: open from the axis to the axis where it touches the axis
// (its edges on the axis dropped), else closed.
std::unique_ptr<ON_Brep> revolveLoop(const std::vector<ON_2dPoint>& loop)
{
    const size_t n = loop.size();
    if (n < 3) return nullptr;
    auto onAxis = [&](size_t i) { return std::abs(loop[i % n].x) < 1e-12; };
    size_t start = n;
    for (size_t i = 0; i < n; ++i)
        if (onAxis(i) && onAxis(i + 1)) start = i + 1;  // an edge along the axis: the profile starts after it
    std::vector<ON_3dPoint> pts;
    if (start == n) {
        for (const ON_2dPoint& p : loop) pts.emplace_back(std::max(p.x, 0.0), 0, p.y);
        return revolveProfile(pts, true);
    }
    for (size_t i = 0; i < n; ++i) {
        const size_t a = (start + i) % n;
        pts.emplace_back(std::max(loop[a].x, 0.0), 0, loop[a].y);
        if (i > 0 && onAxis(a)) break;  // reached the axis again
    }
    return revolveProfile(pts, false);
}

bool loopInside(const std::vector<ON_2dPoint>& loop, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
        const ON_2dPoint& a = loop[j];
        const ON_2dPoint& b = loop[i];
        if ((a.y > p.y) != (b.y > p.y) && p.x < a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y)) in = !in;
    }
    return in;
}

ON_PolylineCurve* profileCurve(const std::vector<ON_2dPoint>& loop)
{
    ON_3dPointArray a;
    for (const ON_2dPoint& p : loop) a.Append(ON_3dPoint(p.x, p.y, 0));
    a.Append(a[0]);
    return new ON_PolylineCurve(a);
}

// The breps of an extrusion's loops (even-odd: each outline at an even depth with the ones directly inside it as holes).
std::vector<std::unique_ptr<ON_Brep>> extrusionBreps(const SdfNode& n)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    const auto& loops = n.loops;
    std::vector<int> depth(loops.size(), 0);
    for (size_t i = 0; i < loops.size(); ++i) {
        if (loops[i].size() < 3) return {};
        for (size_t j = 0; j < loops.size(); ++j)
            if (i != j && loops[j].size() >= 3 && loopInside(loops[j], loops[i][0])) ++depth[i];
    }
    const double height = std::abs(n.size.z);
    for (size_t i = 0; i < loops.size(); ++i) {
        if (depth[i] % 2) continue;
        ON_Extrusion e;
        if (!e.SetPathAndUp(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, height), ON_3dVector::YAxis)) return {};
        ON_PolylineCurve* outer = profileCurve(loops[i]);
        if (outer->IsClosed() && ON_ClosedCurveOrientation(*outer, nullptr) < 0) outer->Reverse();
        if (!e.SetOuterProfile(outer, true)) {
            delete outer;
            return {};
        }
        for (size_t j = 0; j < loops.size(); ++j) {
            if (depth[j] != depth[i] + 1 || !loopInside(loops[i], loops[j][0])) continue;
            ON_PolylineCurve* inner = profileCurve(loops[j]);
            if (ON_ClosedCurveOrientation(*inner, nullptr) > 0) inner->Reverse();
            if (!e.AddInnerProfile(inner)) delete inner;
        }
        ON_Brep* b = e.BrepForm();
        if (!b) return {};
        out.emplace_back(b);
    }
    return out;
}

// A primitive part's surface as NURBS solids in its own space (empty: it cannot be made). `ownBox`: the tree's box in
// the part's own space (a plane is made as a square over it).
std::vector<std::unique_ptr<ON_Brep>> primitiveBreps(const SdfNode& n, const ON_BoundingBox& ownBox)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    const ON_3dVector& s = n.size;
    const double grow = roundOf(n);
    switch (n.shape) {
    case SdfShape::Sphere: {
        const double r = std::abs(s.x) + grow;
        if (r > 0) out.emplace_back(ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, r)));
        break;
    }
    case SdfShape::Box: {
        const double hx = std::abs(s.x) / 2, hy = std::abs(s.y) / 2, hz = std::abs(s.z) / 2;
        if (hx <= 0 || hy <= 0 || hz <= 0) break;
        const ON_3dPoint c[8] = {ON_3dPoint(-hx, -hy, -hz), ON_3dPoint(hx, -hy, -hz), ON_3dPoint(hx, hy, -hz), ON_3dPoint(-hx, hy, -hz),
                                 ON_3dPoint(-hx, -hy, hz),  ON_3dPoint(hx, -hy, hz),  ON_3dPoint(hx, hy, hz),  ON_3dPoint(-hx, hy, hz)};
        out.emplace_back(ON_BrepBox(c));
        break;
    }
    case SdfShape::Cylinder: {
        const double r = std::abs(s.x), h = std::abs(s.z) / 2;
        if (r <= 0 || h <= 0) break;
        ON_Circle circle(ON_Plane(ON_3dPoint(0, 0, -h), ON_3dVector::ZAxis), r);
        out.emplace_back(ON_BrepCylinder(ON_Cylinder(circle, 2 * h), true, true));
        break;
    }
    case SdfShape::Cone: {
        const double h = std::abs(s.z) / 2;
        std::vector<ON_2dPoint> loop{ON_2dPoint(0, -h), ON_2dPoint(std::abs(s.x), -h), ON_2dPoint(std::abs(s.y), h), ON_2dPoint(0, h)};
        if (auto b = revolveLoop(loop)) out.push_back(std::move(b));
        break;
    }
    case SdfShape::Capsule: {
        const double r = std::abs(s.x) + grow, half = std::max(std::abs(s.z) / 2 - std::abs(s.x), 0.0);
        if (r <= 0) break;
        ON_PolyCurve pc;
        ON_Arc bottom(ON_Circle(ON_Plane(ON_3dPoint(0, 0, -half), ON_3dVector::XAxis, ON_3dVector::ZAxis), r),
                      ON_Interval(-ON_PI / 2, 0));
        ON_Arc top(ON_Circle(ON_Plane(ON_3dPoint(0, 0, half), ON_3dVector::XAxis, ON_3dVector::ZAxis), r),
                   ON_Interval(0, ON_PI / 2));
        pc.Append(new ON_ArcCurve(bottom));
        if (half > 0) pc.Append(new ON_LineCurve(ON_3dPoint(r, 0, -half), ON_3dPoint(r, 0, half)));
        pc.Append(new ON_ArcCurve(top));
        std::string why;
        RevolveOptions opt;
        if (auto b = revolveCurve(pc, ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1)), 2 * ON_PI, 1e-6, why, &opt)) out.push_back(std::move(b));
        break;
    }
    case SdfShape::Torus: {
        const double R = std::abs(s.x), r = std::abs(s.y);
        if (r > 0 && R > r) out.emplace_back(ON_BrepTorus(ON_Torus(ON_Plane::World_xy, R, r)));
        break;
    }
    case SdfShape::Plane: {
        if (!ownBox.IsValid()) break;
        const double pad = 0.1 * ownBox.Diagonal().Length() + 1;
        ON_3dPoint a(ownBox.m_min.x - pad, ownBox.m_min.y - pad, 0), b(ownBox.m_max.x + pad, ownBox.m_max.y + pad, 0);
        ON_PlaneSurface ps(ON_Plane::World_xy);
        ps.SetExtents(0, ON_Interval(a.x, b.x), true);
        ps.SetExtents(1, ON_Interval(a.y, b.y), true);
        auto br = std::make_unique<ON_Brep>();
        ON_PlaneSurface* surf = new ON_PlaneSurface(ps);
        if (br->Create(surf)) out.push_back(std::move(br));
        else delete surf;
        break;
    }
    case SdfShape::Extrude:
        out = extrusionBreps(n);
        break;
    case SdfShape::Revolve:
        for (const auto& l : n.loops) {
            auto b = revolveLoop(l);
            if (!b) return {};
            out.push_back(std::move(b));
        }
        break;
    default:
        break;
    }
    for (auto& b : out)
        if (!b || !b->IsValid()) return {};
    return out;
}

// ---------------------------------------------------------------- pieces

std::vector<int> placeIds(const std::vector<ON_3dPoint>& P, double q);

struct Piece {
    int leaf = -1;
    int copy = 0;
    ON_Xform X = ON_Xform::IdentityTransformation;  // own space -> the tree's
    bool reverse = false;                           // triangles turned over (taken away, or a mirror copy)
    std::shared_ptr<const ON_Brep> brep;            // exact points through its faces (null: points on the triangles)
    std::vector<ON_3dPoint> P;
    std::vector<ON_3dVector> N;
    std::vector<int> F;         // face of brep (-1: none)
    std::vector<ON_2dPoint> UV;
    std::vector<std::array<int, 3>> T;

    int add(const ON_3dPoint& p, const ON_3dVector& n, int f, const ON_2dPoint& uv)
    {
        P.push_back(p), N.push_back(n), F.push_back(f), UV.push_back(uv);
        return int(P.size()) - 1;
    }
    // The point a share t of the way from vertex a to b, on the surface (through the face's parameters), and its normal.
    void between(int a, int b, double t, ON_3dPoint& p, ON_3dVector& n, int& f, ON_2dPoint& uv) const
    {
        if (brep && F[size_t(a)] >= 0 && F[size_t(a)] == F[size_t(b)]) {
            f = F[size_t(a)];
            const ON_2dPoint ua = UV[size_t(a)], ub = near(ua, UV[size_t(b)], f);
            uv = ON_2dPoint((1 - t) * ua.x + t * ub.x, (1 - t) * ua.y + t * ub.y);
            surfaceAt(f, uv, p, n);
            return;
        }
        f = -1;
        uv = ON_2dPoint((1 - t) * UV[size_t(a)].x + t * UV[size_t(b)].x, (1 - t) * UV[size_t(a)].y + t * UV[size_t(b)].y);  // card 54C
        p = (1 - t) * P[size_t(a)] + t * P[size_t(b)];
        n = (1 - t) * N[size_t(a)] + t * N[size_t(b)];
        n.Unitize();
    }
    // A point inside triangle (a, b, c) at barycentric (wa, wb, wc).
    void inside(int a, int b, int c, double wa, double wb, double wc, ON_3dPoint& p, ON_3dVector& n, int& f, ON_2dPoint& uv) const
    {
        if (brep && F[size_t(a)] >= 0 && F[size_t(a)] == F[size_t(b)] && F[size_t(a)] == F[size_t(c)]) {
            f = F[size_t(a)];
            const ON_2dPoint ua = UV[size_t(a)], ub = near(ua, UV[size_t(b)], f), uc = near(ua, UV[size_t(c)], f);
            uv = ON_2dPoint(wa * ua.x + wb * ub.x + wc * uc.x, wa * ua.y + wb * ub.y + wc * uc.y);
            surfaceAt(f, uv, p, n);
            return;
        }
        f = -1;
        uv = ON_2dPoint(wa * UV[size_t(a)].x + wb * UV[size_t(b)].x + wc * UV[size_t(c)].x,
                        wa * UV[size_t(a)].y + wb * UV[size_t(b)].y + wc * UV[size_t(c)].y);  // card 54C
        p = wa * P[size_t(a)] + wb * P[size_t(b)] + wc * P[size_t(c)];
        n = wa * N[size_t(a)] + wb * N[size_t(b)] + wc * N[size_t(c)];
        n.Unitize();
    }
    // On a surface closed round (a cylinder's or sphere's seam) a point's parameters taken on the side nearest `ref`.
    ON_2dPoint near(const ON_2dPoint& ref, ON_2dPoint uv, int f) const
    {
        const ON_BrepFace& face = brep->m_F[f];
        for (int dir = 0; dir < 2; ++dir) {
            if (!face.IsClosed(dir)) continue;
            const double period = face.Domain(dir).Length();
            if (!(period > 0)) continue;
            while (uv[dir] - ref[dir] > period / 2) uv[dir] -= period;
            while (uv[dir] - ref[dir] < -period / 2) uv[dir] += period;
        }
        return uv;
    }
    void surfaceAt(int f, ON_2dPoint uv, ON_3dPoint& p, ON_3dVector& n) const
    {
        const ON_BrepFace& face = brep->m_F[f];
        for (int dir = 0; dir < 2; ++dir) {
            if (!face.IsClosed(dir)) continue;
            const ON_Interval d = face.Domain(dir);
            const double period = d.Length();
            if (!(period > 0)) continue;
            while (uv[dir] > d.Max()) uv[dir] -= period;
            while (uv[dir] < d.Min()) uv[dir] += period;
        }
        ON_3dPoint q;
        ON_3dVector du, dv, nn;
        face.EvNormal(uv.x, uv.y, q, du, dv, nn);
        p = X * q;
        if (face.m_bRev) nn = -nn;
        ON_3dVector w = X * (q + nn) - p;
        if (!w.Unitize()) w = nn;
        n = w;
    }
};

struct Owner {
    const SdfField* f = nullptr;
    std::vector<char> hasPiece;  // per leaf
    double epsOn = 1e-9;
    // Kept by leaf L: owned by L there, outside every band, and on the surface.
    bool keeps(int leaf, const ON_3dPoint& p) const
    {
        const SdfTag t = f->tagged(p);
        return t.leaf == leaf && !t.band && std::abs(t.d) <= epsOn;
    }
    // Not owned by any exact piece (the patches' part).
    bool patch(const ON_3dPoint& p) const
    {
        const SdfTag t = f->tagged(p);
        return t.band || t.leaf < 0 || !hasPiece[size_t(t.leaf)];
    }
};

// Triangles of a piece clipped to what its part keeps: points kept or not, triangles where it changes refined (new
// points on the surface), cut points on the border found by bisection along the surface.
struct BorderPoint {
    ON_3dPoint p;
    bool band = false;  // the other side is a band (else a sharp seam or nothing)
};

// Whether the owner changes inside triangle (a, b, c): points across it about h apart (at least 15; card 54B: a big
// flat triangle with a small band inside it, away from its corners, is found too).
bool mixedTri(const Piece& pc, const Owner& own, int a, int b, int c, double h)
{
    int keep = -1;
    const double longest = std::max({pc.P[size_t(a)].DistanceTo(pc.P[size_t(b)]), pc.P[size_t(b)].DistanceTo(pc.P[size_t(c)]),
                                     pc.P[size_t(c)].DistanceTo(pc.P[size_t(a)])});
    const int n = std::clamp(int(std::ceil(longest / std::max(h, 1e-300))), 4, 96);
    for (int i = 0; i <= n; ++i)
        for (int j = 0; j <= n - i; ++j) {
            ON_3dPoint p;
            ON_3dVector nn;
            int f;
            ON_2dPoint uv;
            pc.inside(a, b, c, double(i) / n, double(j) / n, 1 - double(i + j) / n, p, nn, f, uv);
            const int k = own.keeps(pc.leaf, p) ? 1 : 0;
            if (keep < 0) keep = k;
            else if (k != keep) return true;
        }
    return false;
}

// Triangles where the owner changes split in four (new points on the surface, shared along edges) until their sides
// are under h. Neighbours left whole meet them with points on their sides (stitch puts those in).
void refineMixed(Piece& pc, const Owner& own, double h, double q, int threads)
{
    std::vector<std::array<int, 3>> todo = std::move(pc.T), done;
    // Places: the copies of a point at a crease (each face its own) or on a seam's two sides share one. A side split
    // by one face is split at the same place by the other: the midpoint is worked out once per pair of places (on a
    // curved face where there is one: its edge is the true boundary, a flat face's chord is not), and each side gets
    // its own point there (its own face's parameters, found by projection).
    std::map<std::array<long long, 3>, int> placeByKey;
    std::vector<int> place;
    std::vector<std::vector<int>> atPlace;
    auto keyOf = [&](const ON_3dPoint& p) {
        return std::array<long long, 3>{std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q)};
    };
    auto note = [&](int v) {
        const auto k = keyOf(pc.P[size_t(v)]);
        auto [it, fresh] = placeByKey.emplace(k, int(atPlace.size()));
        if (fresh) atPlace.emplace_back();
        place.push_back(it->second);
        atPlace[size_t(it->second)].push_back(v);
    };
    for (size_t v = 0; v < pc.P.size(); ++v) note(int(v));
    std::map<int, bool> planar;
    auto isPlanar = [&](int f) {
        if (f < 0 || !pc.brep) return true;
        auto it = planar.find(f);
        if (it != planar.end()) return it->second;
        const bool flat = pc.brep->m_F[f].IsPlanar(nullptr, 1e-9);
        planar.emplace(f, flat);
        return flat;
    };
    struct Mid {
        ON_3dPoint P;
        std::map<std::pair<int, int>, int> sides;
    };
    std::map<std::pair<int, int>, Mid> mids;
    const ON_Xform toOwn = pc.X.Inverse();
    auto midpoint = [&](int a, int b) {
        const int pa = place[size_t(a)], pb = place[size_t(b)];
        const auto key = std::make_pair(std::min(pa, pb), std::max(pa, pb));
        auto found = mids.find(key);
        if (found == mids.end()) {
            Mid m;
            ON_3dPoint p;
            ON_3dVector n;
            int f;
            ON_2dPoint uv;
            pc.between(a, b, 0.5, p, n, f, uv);
            m.P = p;
            if (isPlanar(pc.F[size_t(a)]) || pc.F[size_t(a)] != pc.F[size_t(b)]) {
                bool done = false;
                for (int x : atPlace[size_t(pa)]) {
                    for (int y : atPlace[size_t(pb)])
                        if (pc.F[size_t(x)] >= 0 && pc.F[size_t(x)] == pc.F[size_t(y)] && !isPlanar(pc.F[size_t(x)])) {
                            pc.between(x, y, 0.5, p, n, f, uv);
                            m.P = p;
                            done = true;
                            break;
                        }
                    if (done) break;
                }
            }
            found = mids.emplace(key, std::move(m)).first;
        }
        Mid& m = found->second;
        const auto side = std::make_pair(std::min(a, b), std::max(a, b));
        if (auto it = m.sides.find(side); it != m.sides.end()) return it->second;
        ON_3dPoint p;
        ON_3dVector n;
        int f;
        ON_2dPoint uv;
        pc.between(a, b, 0.5, p, n, f, uv);
        if (f >= 0 && p.DistanceTo(m.P) > 1e-12 * (1 + std::abs(m.P.x) + std::abs(m.P.y) + std::abs(m.P.z))) {
            // This face's own parameters for the shared point: Newton steps from the midpoint's.
            const ON_BrepFace& face = pc.brep->m_F[f];
            const ON_3dPoint target = toOwn * m.P;
            for (int it = 0; it < 20; ++it) {
                ON_3dPoint s;
                ON_3dVector su, sv;
                if (!face.Ev1Der(uv.x, uv.y, s, su, sv)) break;
                const ON_3dVector r = target - s;
                const double a11 = su * su, a12 = su * sv, a22 = sv * sv, b1 = su * r, b2 = sv * r;
                const double det = a11 * a22 - a12 * a12;
                if (std::abs(det) < 1e-300) break;
                const double du = (b1 * a22 - b2 * a12) / det, dv = (a11 * b2 - a12 * b1) / det;
                uv.x += du, uv.y += dv;
                if (std::abs(du) + std::abs(dv) < 1e-15) break;
            }
            ON_3dPoint ignored;
            pc.surfaceAt(f, uv, ignored, n);
        }
        const int id = pc.add(m.P, n, f, uv);
        note(id);
        m.sides.emplace(side, id);
        return id;
    };
    for (int level = 0; level < 40 && !todo.empty(); ++level) {
        std::vector<char> split(todo.size(), 0);
        parallel(todo.size(), threads, [&](size_t from, size_t to) {
            for (size_t t = from; t < to; ++t) {
                const auto& tr = todo[t];
                double longest = 0;
                for (int e = 0; e < 3; ++e) longest = std::max(longest, pc.P[size_t(tr[size_t(e)])].DistanceTo(pc.P[size_t(tr[size_t((e + 1) % 3)])]));
                split[t] = longest > h && mixedTri(pc, own, tr[0], tr[1], tr[2], h);
            }
        });
        std::vector<std::array<int, 3>> next;
        for (size_t t = 0; t < todo.size(); ++t) {
            const auto tr = todo[t];
            if (!split[t]) {
                done.push_back(tr);
                continue;
            }
            // Halved across its longest side (long thin triangles, as on a cylinder, need no splitting along their
            // short sides).
            int e = 0;
            double best = -1;
            for (int k = 0; k < 3; ++k) {
                const double l = pc.P[size_t(tr[size_t(k)])].DistanceTo(pc.P[size_t(tr[size_t((k + 1) % 3)])]);
                if (l > best) best = l, e = k;
            }
            const int a = tr[size_t(e)], b = tr[size_t((e + 1) % 3)], c = tr[size_t((e + 2) % 3)];
            const int m = midpoint(a, b);
            next.push_back({a, m, c});
            next.push_back({m, b, c});
        }
        todo = std::move(next);
    }
    done.insert(done.end(), todo.begin(), todo.end());
    if (mids.empty()) {
        pc.T = std::move(done);
        return;
    }
    // A neighbour split further leaves points on a triangle's sides: they are put in (the triangle fanned), so the
    // piece stays one closed net.
    std::function<void(int, int, std::vector<int>&)> along = [&](int a, int b, std::vector<int>& out) {
        const int pa = place[size_t(a)], pb = place[size_t(b)];
        if (pa == pb || !mids.count(std::make_pair(std::min(pa, pb), std::max(pa, pb)))) return;
        const int m = midpoint(a, b);
        if (place[size_t(m)] == pa || place[size_t(m)] == pb) return;
        along(a, m, out);
        out.push_back(m);
        along(m, b, out);
    };
    std::vector<std::array<int, 3>> out;
    out.reserve(done.size() * 2);
    for (const auto& tr : done) {
        std::vector<int> side[3];
        int sides = 0;
        for (int e = 0; e < 3; ++e) {
            along(tr[size_t(e)], tr[size_t((e + 1) % 3)], side[e]);
            sides += !side[e].empty();
        }
        if (sides == 0) {
            out.push_back(tr);
            continue;
        }
        std::vector<int> loop;
        for (int e = 0; e < 3; ++e) {
            loop.push_back(tr[size_t(e)]);
            loop.insert(loop.end(), side[e].begin(), side[e].end());
        }
        if (sides == 1) {
            int e = 0;
            while (side[e].empty()) ++e;
            const int opposite = tr[size_t((e + 2) % 3)];
            std::vector<int> run{tr[size_t(e)]};
            run.insert(run.end(), side[e].begin(), side[e].end());
            run.push_back(tr[size_t((e + 1) % 3)]);
            for (size_t i = 0; i + 1 < run.size(); ++i) out.push_back({run[i], run[i + 1], opposite});
            continue;
        }
        ON_3dPoint p;
        ON_3dVector n;
        int f;
        ON_2dPoint uv;
        pc.inside(tr[0], tr[1], tr[2], 1.0 / 3, 1.0 / 3, 1.0 / 3, p, n, f, uv);
        const int c = pc.add(p, n, f, uv);
        note(c);
        for (size_t i = 0; i < loop.size(); ++i) out.push_back({loop[i], loop[(i + 1) % loop.size()], c});
    }
    pc.T = std::move(out);
}

void clipPiece(Piece& pc, const Owner& own, std::vector<BorderPoint>& border, std::vector<ON_3dPoint>& bandPoints, int threads)
{
    const size_t nv = pc.P.size();
    std::vector<char> keep(nv, 0), band(nv, 0);
    parallel(nv, threads, [&](size_t a, size_t b) {
        for (size_t i = a; i < b; ++i) {
            const SdfTag t = own.f->tagged(pc.P[i]);
            keep[i] = t.leaf == pc.leaf && !t.band && std::abs(t.d) <= own.epsOn;
            band[i] = t.band;
        }
    });
    for (size_t i = 0; i < nv; ++i)
        if (band[i]) bandPoints.push_back(pc.P[i]);
    std::map<std::pair<int, int>, int> cut;
    auto cutPoint = [&](int a, int b) {  // a kept, b not
        const auto key = std::make_pair(std::min(a, b), std::max(a, b));
        if (auto it = cut.find(key); it != cut.end()) return it->second;
        double lo = 0, hi = 1;
        ON_3dPoint p, best = pc.P[size_t(a)];
        ON_3dVector n, bestN = pc.N[size_t(a)];
        int f = -1, bestF = pc.F[size_t(a)];
        ON_2dPoint uv, bestUv = pc.UV[size_t(a)];
        for (int it = 0; it < 52; ++it) {
            const double m = 0.5 * (lo + hi);
            pc.between(a, b, m, p, n, f, uv);
            if (own.keeps(pc.leaf, p)) lo = m, best = p, bestN = n, bestF = f, bestUv = uv;
            else hi = m;
        }
        ON_3dPoint q;
        pc.between(a, b, hi, q, n, f, uv);
        const SdfTag t = own.f->tagged(q);
        border.push_back({best, t.band});
        const int id = pc.add(best, bestN, bestF, bestUv);
        cut.emplace(key, id);
        return id;
    };
    std::vector<std::array<int, 3>> out;
    out.reserve(pc.T.size());
    for (const auto& tri : pc.T) {
        const int k = keep[size_t(tri[0])] + keep[size_t(tri[1])] + keep[size_t(tri[2])];
        if (k == 3) {
            out.push_back(tri);
            continue;
        }
        if (k == 0) continue;
        // Turn it so that the odd one out comes first.
        std::array<int, 3> t = tri;
        const bool lone = k == 1;  // the odd one is kept
        for (int r = 0; r < 3; ++r) {
            if (bool(keep[size_t(t[0])]) == lone) break;
            std::rotate(t.begin(), t.begin() + 1, t.end());
        }
        if (lone) {
            const int ab = cutPoint(t[0], t[1]), ac = cutPoint(t[0], t[2]);
            out.push_back({t[0], ab, ac});
        } else {
            const int ba = cutPoint(t[1], t[0]), ca = cutPoint(t[2], t[0]);
            out.push_back({ba, t[1], t[2]});
            out.push_back({ba, t[2], ca});
        }
    }
    pc.T = std::move(out);
}

// ---------------------------------------------------------------- patches

ON_3dPoint ontoField(const SdfField& f, ON_3dPoint p, double e, double most, double tiny)
{
    const ON_3dPoint start = p;
    for (int i = 0; i < 8; ++i) {
        const double d = f.distance(p);
        if (std::abs(d) < tiny) break;
        const ON_3dVector g = f.gradient(p, e);
        const double gg = g * g;
        if (gg < 1e-12) break;
        ON_3dVector step = (-d / gg) * g;
        if (step.Length() > most) step *= most / step.Length();
        p += step;
    }
    return p.DistanceTo(start) > 3 * most ? start : p;
}

// Where patches are made: blocks of side `r` round the seed points (and every block a box in `extra` touches), the blocks
// next to those too; blocks that touch are one region. Each region is meshed on its own grid over its box and keeps
// only the triangles whose middle lies in its own blocks, so regions never make the same patch twice.
using BlockKey = std::array<long long, 3>;
struct Region {
    ON_BoundingBox box;
    std::shared_ptr<std::set<BlockKey>> blocks;
    std::shared_ptr<std::unordered_set<long long>> fast;  // the blocks hashed (exact keys packed in 21 bits each)
    static long long pack(const BlockKey& k)
    {
        constexpr long long half = 1LL << 20;
        for (long long c : k)
            if (c < -half || c >= half) return -1;
        return ((k[0] + half) << 42) | ((k[1] + half) << 21) | (k[2] + half);
    }
    double r = 1;
    bool owns(const ON_3dPoint& p) const
    {
        const BlockKey k{(long long)std::floor(p.x / r), (long long)std::floor(p.y / r), (long long)std::floor(p.z / r)};
        if (fast) {
            const long long packed = pack(k);
            return packed >= 0 && fast->count(packed) > 0;
        }
        return blocks->count(k) > 0;
    }
};

std::vector<Region> patchRegions(const std::vector<ON_3dPoint>& seeds, double r, const std::vector<ON_BoundingBox>& extra)
{
    std::set<BlockKey> active;
    auto blockOf = [&](const ON_3dPoint& p) { return BlockKey{(long long)std::floor(p.x / r), (long long)std::floor(p.y / r), (long long)std::floor(p.z / r)}; };
    std::set<BlockKey> seedBlocks;
    for (const ON_3dPoint& p : seeds) seedBlocks.insert(blockOf(p));
    for (const ON_BoundingBox& b : extra) {
        const BlockKey lo = blockOf(b.m_min), hi = blockOf(b.m_max);
        if (double(hi[0] - lo[0] + 1) * double(hi[1] - lo[1] + 1) * double(hi[2] - lo[2] + 1) > 2e6) continue;
        for (long long x = lo[0]; x <= hi[0]; ++x)
            for (long long y = lo[1]; y <= hi[1]; ++y)
                for (long long z = lo[2]; z <= hi[2]; ++z) seedBlocks.insert({x, y, z});
    }
    for (const BlockKey& k : seedBlocks)
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) active.insert({k[0] + dx, k[1] + dy, k[2] + dz});
    std::vector<Region> out;
    std::set<BlockKey> seen;
    for (const BlockKey& start : active) {
        if (seen.count(start)) continue;
        auto mine = std::make_shared<std::set<BlockKey>>();
        std::vector<BlockKey> stack{start};
        seen.insert(start);
        while (!stack.empty()) {
            const BlockKey k = stack.back();
            stack.pop_back();
            mine->insert(k);
            for (long long dx = -1; dx <= 1; ++dx)
                for (long long dy = -1; dy <= 1; ++dy)
                    for (long long dz = -1; dz <= 1; ++dz) {
                        const BlockKey n{k[0] + dx, k[1] + dy, k[2] + dz};
                        if (active.count(n) && !seen.count(n)) seen.insert(n), stack.push_back(n);
                    }
        }
        Region g;
        g.r = r;
        for (const BlockKey& k : *mine) {
            g.box.Set(ON_3dPoint(k[0] * r, k[1] * r, k[2] * r), true);
            g.box.Set(ON_3dPoint((k[0] + 1) * r, (k[1] + 1) * r, (k[2] + 1) * r), true);
        }
        auto fast = std::make_shared<std::unordered_set<long long>>();
        for (const BlockKey& k : *mine) {
            const long long packed = Region::pack(k);
            if (packed < 0) {
                fast.reset();
                break;
            }
            fast->insert(packed);
        }
        g.fast = std::move(fast);
        g.blocks = std::move(mine);
        out.push_back(std::move(g));
    }
    return out;
}

struct Patch {
    std::vector<ON_3dPoint> P;
    std::vector<ON_3dVector> N;
    std::vector<std::array<int, 3>> T;
};

Patch patchIn(const SdfField& f, const Owner& own, const Region& region, double h, int threads, double size)
{
    Patch out;
    ON_BoundingBox box = region.box;
    box.m_min -= ON_3dVector(h, h, h);
    box.m_max += ON_3dVector(h, h, h);
    const auto tA = std::chrono::steady_clock::now();
    ON_Mesh m = sdfMeshInBox(f, box, h, threads, [&region](const ON_3dPoint& p) { return region.owns(p); });
    if (std::getenv("DN_SDFEXACT_DEBUG"))
        std::fprintf(stderr, "patch region: %zu blocks, box %.1f x %.1f x %.1f, grid %.0f nodes, %d faces, %.2f s\n", region.blocks->size(),
                     box.Diagonal().x, box.Diagonal().y, box.Diagonal().z,
                     (box.Diagonal().x / h + 1) * (box.Diagonal().y / h + 1) * (box.Diagonal().z / h + 1), m.FaceCount(),
                     std::chrono::duration<double>(std::chrono::steady_clock::now() - tA).count());
    if (m.FaceCount() == 0) return out;
    const double e = h * 0.05, tiny = 1e-12 * size;
    const int nv = m.VertexCount();
    out.P.resize(size_t(nv));
    out.N.resize(size_t(nv));
    std::vector<char> keep(size_t(nv), 0);
    // Only the grid's triangles at or next to the patch part are worth projecting: the rest lie on exact pieces.
    std::vector<char> rawPatch(size_t(nv), 0), want(size_t(nv), 0);
    parallel(size_t(nv), threads, [&](size_t a, size_t b) {
        for (size_t i = a; i < b; ++i) rawPatch[i] = own.patch(m.Vertex(int(i)));
    });
    std::vector<char> nearFace(size_t(m.FaceCount()), 0);
    for (int fi = 0; fi < m.FaceCount(); ++fi) {
        const int* vi = m.m_F[fi].vi;
        if (rawPatch[size_t(vi[0])] || rawPatch[size_t(vi[1])] || rawPatch[size_t(vi[2])])
            for (int c = 0; c < 3; ++c) want[size_t(vi[c])] = 1;
    }
    for (int ring = 0; ring < 2; ++ring) {
        std::vector<char> grow = want;
        for (int fi = 0; fi < m.FaceCount(); ++fi) {
            const int* vi = m.m_F[fi].vi;
            if (want[size_t(vi[0])] || want[size_t(vi[1])] || want[size_t(vi[2])])
                for (int c = 0; c < 3; ++c) grow[size_t(vi[c])] = 1;
        }
        want.swap(grow);
    }
    for (int fi = 0; fi < m.FaceCount(); ++fi) {
        const int* vi = m.m_F[fi].vi;
        nearFace[size_t(fi)] = want[size_t(vi[0])] && want[size_t(vi[1])] && want[size_t(vi[2])];
    }
    parallel(size_t(nv), threads, [&](size_t a, size_t b) {
        for (size_t i = a; i < b; ++i) {
            if (!want[i]) continue;
            ON_3dPoint p = m.Vertex(int(i));
            const ON_3dPoint start = p;
            p = ontoField(f, p, e, h, tiny);
            // Near a sharp edge the point may jump to the other face: keep the grid's point there.
            ON_3dVector g0 = f.gradient(start, e), g1 = f.gradient(p, e);
            if (g0.Unitize() && g1.Unitize() && g0 * g1 < 0.9) p = start;
            out.P[i] = p;
            ON_3dVector n = f.gradient(p, e);
            if (!n.Unitize()) n = ON_3dVector::ZAxis;
            out.N[i] = n;
            keep[i] = own.patch(p);
        }
    });
    const auto tB = std::chrono::steady_clock::now();
    // The cut points on the triangles' sides where the patch part ends, found by bisection along the surface (in
    // parallel: each side once).
    std::map<std::pair<int, int>, int> cut;  // (patch end, other end) -> new point
    std::vector<std::pair<int, int>> sides;
    for (int fi = 0; fi < m.FaceCount(); ++fi) {
        if (!nearFace[size_t(fi)]) continue;
        const int* vi = m.m_F[fi].vi;
        if (!region.owns((m.Vertex(vi[0]) + m.Vertex(vi[1]) + m.Vertex(vi[2])) / 3)) continue;
        for (int c = 0; c < 3; ++c) {
            const int u = vi[c], v = vi[(c + 1) % 3];
            if (keep[size_t(u)] == keep[size_t(v)]) continue;
            const auto side = keep[size_t(u)] ? std::make_pair(u, v) : std::make_pair(v, u);
            if (cut.emplace(side, int(nv) + int(sides.size())).second) sides.push_back(side);
        }
    }
    out.P.resize(size_t(nv) + sides.size());
    out.N.resize(size_t(nv) + sides.size());
    parallel(sides.size(), threads, [&](size_t s0, size_t s1) {
        for (size_t i = s0; i < s1; ++i) {
            const int a = sides[i].first, b = sides[i].second;
            double lo = 0, hi = 1;
            ON_3dPoint best = out.P[size_t(a)];
            const double span = out.P[size_t(a)].DistanceTo(out.P[size_t(b)]);
            for (int it = 0; it < 52 && (hi - lo) * span > 1e-15 * size; ++it) {
                const double t = 0.5 * (lo + hi);
                const ON_3dPoint p = ontoField(f, (1 - t) * out.P[size_t(a)] + t * out.P[size_t(b)], e, h, tiny);
                if (own.patch(p)) lo = t, best = p;
                else hi = t;
            }
            ON_3dVector n = f.gradient(best, e);
            if (!n.Unitize()) n = out.N[size_t(a)];
            out.P[size_t(nv) + i] = best;
            out.N[size_t(nv) + i] = n;
        }
    });
    auto cutPoint = [&](int a, int b) { return cut.at({a, b}); };  // a kept (patch), b not
    if (std::getenv("DN_SDFEXACT_DEBUG"))
        std::fprintf(stderr, "patch: projected and cut %zu sides in %.2f s\n", sides.size(),
                     std::chrono::duration<double>(std::chrono::steady_clock::now() - tB).count());
    for (int fi = 0; fi < m.FaceCount(); ++fi) {
        const ON_MeshFace& mf = m.m_F[fi];
        std::array<int, 3> t{mf.vi[0], mf.vi[1], mf.vi[2]};
        if (!nearFace[size_t(fi)]) continue;
        if (!region.owns((m.Vertex(t[0]) + m.Vertex(t[1]) + m.Vertex(t[2])) / 3)) continue;
        const int k = keep[size_t(t[0])] + keep[size_t(t[1])] + keep[size_t(t[2])];
        if (k == 3) {
            out.T.push_back(t);
            continue;
        }
        if (k == 0) continue;
        const bool lone = k == 1;
        for (int r = 0; r < 3; ++r) {
            if (bool(keep[size_t(t[0])]) == lone) break;
            std::rotate(t.begin(), t.begin() + 1, t.end());
        }
        if (lone) {
            const int ab = cutPoint(t[0], t[1]), ac = cutPoint(t[0], t[2]);
            out.T.push_back({t[0], ab, ac});
        } else {
            const int ba = cutPoint(t[1], t[0]), ca = cutPoint(t[2], t[0]);
            out.T.push_back({ba, t[1], t[2]});
            out.T.push_back({ba, t[2], ca});
        }
    }
    // Only the points the triangles use.
    std::vector<int> to(out.P.size(), -1);
    Patch used;
    for (auto& tr : out.T)
        for (int& v : tr) {
            if (to[size_t(v)] < 0) {
                to[size_t(v)] = int(used.P.size());
                used.P.push_back(out.P[size_t(v)]);
                used.N.push_back(out.N[size_t(v)]);
            }
            v = to[size_t(v)];
        }
    used.T = std::move(out.T);
    return used;
}

// ---------------------------------------------------------------- stitching

struct Soup {
    std::vector<ON_3dPoint> P;
    std::vector<ON_3dVector> N;
    std::vector<int> comp;     // per vertex: its piece (0..) or patch
    std::vector<std::array<int, 3>> T;
    std::vector<int> source;   // per triangle: the part (index into parts) or -1
    std::vector<ON_2dPoint> UV;  // card 54C: per vertex, a sampled part's texture coordinates (0,0 elsewhere)
    std::vector<char> flat;      // card 54-FIX: per vertex, on a flat face of its part (a plane of a NURBS part, any mesh part)
    char triFlat(const std::array<int, 3>& t) const
    {
        return !flat.empty() && flat[size_t(t[0])] && flat[size_t(t[1])] && flat[size_t(t[2])] ? 1 : 0;
    }
};

// Vertices at one place (within q) numbered alike.
std::vector<int> placeIds(const std::vector<ON_3dPoint>& P, double q)
{
    std::vector<int> id(P.size());
    std::unordered_map<long long, std::vector<int>> grid;
    auto key = [&](long long x, long long y, long long z) { return (x * 73856093LL) ^ (y * 19349663LL) ^ (z * 83492791LL); };
    int next = 0;
    std::vector<int> rep;
    for (size_t i = 0; i < P.size(); ++i) {
        const long long x = std::llround(P[i].x / q), y = std::llround(P[i].y / q), z = std::llround(P[i].z / q);
        int found = -1;
        for (long long dx = -1; dx <= 1 && found < 0; ++dx)
            for (long long dy = -1; dy <= 1 && found < 0; ++dy)
                for (long long dz = -1; dz <= 1 && found < 0; ++dz) {
                    auto it = grid.find(key(x + dx, y + dy, z + dz));
                    if (it == grid.end()) continue;
                    for (int j : it->second)
                        if (P[size_t(rep[size_t(j)])].DistanceTo(P[i]) <= q) {
                            found = j;
                            break;
                        }
                }
        if (found < 0) {
            found = next++;
            rep.push_back(int(i));
            grid[key(x, y, z)].push_back(found);
        }
        id[i] = found;
    }
    return id;
}

// Open edges' ends closer than `weld` made one point (every copy at their place moved), and the triangles that leaves
// with no area taken out. Where a band only touches a part (a ball exactly a blend away, a band's border touching an
// edge), the parts are clipped round a spot far smaller than the grid: this closes it.
void weldOpenEnds(Soup& s, double q, double weld)
{
    std::vector<int> id = placeIds(s.P, q);
    std::map<std::pair<int, int>, int> count;
    for (const auto& tr : s.T)
        for (int e = 0; e < 3; ++e) {
            const int a = id[size_t(tr[size_t(e)])], b = id[size_t(tr[size_t((e + 1) % 3)])];
            ++count[{std::min(a, b), std::max(a, b)}];
        }
    std::vector<int> ends;
    std::set<int> seen;
    for (const auto& tr : s.T)
        for (int e = 0; e < 3; ++e) {
            const int va = tr[size_t(e)], vb = tr[size_t((e + 1) % 3)];
            const int a = id[size_t(va)], b = id[size_t(vb)];
            if (count[{std::min(a, b), std::max(a, b)}] != 1) continue;
            if (seen.insert(a).second) ends.push_back(va);
            if (seen.insert(b).second) ends.push_back(vb);
        }
    if (ends.empty()) return;
    std::vector<ON_3dPoint> at;
    for (int v : ends) at.push_back(s.P[size_t(v)]);
    const std::vector<int> group = placeIds(at, weld);
    std::map<int, ON_3dPoint> first;
    for (size_t i = 0; i < ends.size(); ++i) first.emplace(group[i], at[i]);
    std::map<int, ON_3dPoint> moveTo;  // place -> new position
    for (size_t i = 0; i < ends.size(); ++i)
        if (first[group[i]] != at[i]) moveTo[id[size_t(ends[i])]] = first[group[i]];
    if (moveTo.empty()) return;
    for (size_t v = 0; v < s.P.size(); ++v)  // every copy at those places
        if (auto it = moveTo.find(id[v]); it != moveTo.end()) s.P[v] = it->second;
    id = placeIds(s.P, q);
    std::vector<std::array<int, 3>> T;
    std::vector<int> src;
    for (size_t t = 0; t < s.T.size(); ++t) {
        const auto& tr = s.T[t];
        if (id[size_t(tr[0])] == id[size_t(tr[1])] || id[size_t(tr[1])] == id[size_t(tr[2])] || id[size_t(tr[0])] == id[size_t(tr[2])]) continue;
        T.push_back(tr), src.push_back(s.source[t]);
    }
    s.T = std::move(T);
    s.source = std::move(src);
}

// Border points put into the other side's border edges, until no naked edge is left (or nothing more can be done).
// Returns the naked edges left; `gap` gets the largest distance of a point from the edge it went into.
__attribute__((noinline)) int stitch(Soup& s, double q, double tolAbs, double h, double weldFirst, double& gap)
{
    gap = 0;
    int naked = 0;
    weldOpenEnds(s, q, weldFirst);
    for (int round = 0; round < 4; ++round) {
        // Remove triangles made degenerate.
        std::vector<int> id = placeIds(s.P, q);
        {
            std::vector<std::array<int, 3>> T;
            std::vector<int> src;
            for (size_t t = 0; t < s.T.size(); ++t) {
                const auto& tr = s.T[t];
                if (id[size_t(tr[0])] == id[size_t(tr[1])] || id[size_t(tr[1])] == id[size_t(tr[2])] || id[size_t(tr[0])] == id[size_t(tr[2])])
                    continue;
                T.push_back(tr);
                src.push_back(s.source[t]);
            }
            s.T = std::move(T);
            s.source = std::move(src);
        }
        // Edges by place ids.
        std::map<std::pair<int, int>, std::vector<std::pair<int, int>>> edges;  // -> (triangle, edge index)
        for (size_t t = 0; t < s.T.size(); ++t)
            for (int e = 0; e < 3; ++e) {
                const int a = id[size_t(s.T[t][size_t(e)])], b = id[size_t(s.T[t][size_t((e + 1) % 3)])];
                edges[{std::min(a, b), std::max(a, b)}].push_back({int(t), e});
            }
        std::vector<std::pair<int, int>> open;  // (triangle, edge)
        for (auto& [k, v] : edges)
            if (v.size() == 1) open.push_back(v[0]);
        naked = int(open.size());
        if (open.empty()) break;
        // The open edges' end points (one vertex per place).
        std::map<int, int> endVertex;  // place id -> a vertex there
        std::map<int, std::vector<ON_3dVector>> dirs;  // place id -> its open edges' directions
        double meanLen = 0, maxLen = 0;
        for (auto [t, e] : open) {
            const int a = s.T[size_t(t)][size_t(e)], b = s.T[size_t(t)][size_t((e + 1) % 3)];
            endVertex.emplace(id[size_t(a)], a);
            endVertex.emplace(id[size_t(b)], b);
            ON_3dVector d = s.P[size_t(b)] - s.P[size_t(a)];
            if (d.Unitize()) dirs[id[size_t(a)]].push_back(d), dirs[id[size_t(b)]].push_back(d);
            meanLen += s.P[size_t(a)].DistanceTo(s.P[size_t(b)]), maxLen = std::max(maxLen, s.P[size_t(a)].DistanceTo(s.P[size_t(b)]));
        }
        meanLen /= double(open.size());
        const double cell = std::max({meanLen, maxLen / 4, 2 * tolAbs, q * 10});  // a long edge looks in a few cells only
        std::unordered_map<long long, std::vector<int>> grid;  // place ids by cell
        auto key = [&](long long x, long long y, long long z) { return (x * 73856093LL) ^ (y * 19349663LL) ^ (z * 83492791LL); };
        for (auto& [pid, v] : endVertex) {
            const ON_3dPoint& p = s.P[size_t(v)];
            grid[key(std::llround(std::floor(p.x / cell)), std::llround(std::floor(p.y / cell)), std::llround(std::floor(p.z / cell)))].push_back(pid);
        }
        // Per open edge: the points to put into it, by their place along it.
        std::map<int, std::vector<std::pair<double, int>>> inserts;  // triangle*3 + edge -> (t, vertex)
        int added = 0;
        for (auto [t, e] : open) {
            const int a = s.T[size_t(t)][size_t(e)], b = s.T[size_t(t)][size_t((e + 1) % 3)];
            const ON_3dPoint A = s.P[size_t(a)], B = s.P[size_t(b)];
            const ON_3dVector ab = B - A;
            const double len2 = ab * ab, len = std::sqrt(len2);
            if (len2 <= 0) continue;
            const double tol = tolAbs + 0.05 * std::min(len, 4 * h);
            const ON_3dVector dir = ab / len;
            ON_BoundingBox bb(A, A);
            bb.Set(B, true);
            const long long x0 = std::llround(std::floor((bb.m_min.x - tol) / cell)), x1 = std::llround(std::floor((bb.m_max.x + tol) / cell));
            const long long y0 = std::llround(std::floor((bb.m_min.y - tol) / cell)), y1 = std::llround(std::floor((bb.m_max.y + tol) / cell));
            const long long z0 = std::llround(std::floor((bb.m_min.z - tol) / cell)), z1 = std::llround(std::floor((bb.m_max.z + tol) / cell));
            if (!A.IsValid() || !B.IsValid() || double(x1 - x0 + 1) * double(y1 - y0 + 1) * double(z1 - z0 + 1) > 1e5) {
                if (std::getenv("DN_SDFEXACT_DEBUG"))
                    std::fprintf(stderr, "stitch: skipped edge %.6g,%.6g,%.6g - %.6g,%.6g,%.6g\n", A.x, A.y, A.z, B.x, B.y, B.z);
                continue;
            }
            std::vector<std::pair<double, int>> mine;
            for (long long x = x0; x <= x1; ++x)
                for (long long y = y0; y <= y1; ++y)
                    for (long long z = z0; z <= z1; ++z) {
                        auto it = grid.find(key(x, y, z));
                        if (it == grid.end()) continue;
                        for (int pid : it->second) {
                            if (pid == id[size_t(a)] || pid == id[size_t(b)]) continue;
                            const int v = endVertex[pid];
                            const ON_3dPoint& P = s.P[size_t(v)];
                            const double u = ((P - A) * ab) / len2;
                            if (u <= 1e-9 || u >= 1 - 1e-9) continue;
                            const double d = P.DistanceTo(A + u * ab);
                            if (d > tol) continue;
                            bool along = false;
                            for (const ON_3dVector& w : dirs[pid]) along = along || std::abs(w * dir) > 0.6;
                            if (!along) continue;
                            // Only points that lie along this edge's own border: a point whose own open edges run
                            // across this one is another border passing close by.
                            mine.push_back({u, v});
                            gap = std::max(gap, d);
                        }
                    }
            if (mine.empty()) continue;
            std::sort(mine.begin(), mine.end());
            mine.erase(std::unique(mine.begin(), mine.end(), [&](const auto& x, const auto& y) { return id[size_t(x.second)] == id[size_t(y.second)]; }),
                       mine.end());
            inserts[t * 3 + e] = std::move(mine);
            added += int(inserts[t * 3 + e].size());
        }
        if (std::getenv("DN_SDFEXACT_DEBUG")) std::fprintf(stderr, "stitch round %d: open %zu, put in %d\n", round, open.size(), added);
        if (added == 0) break;
        // Split the triangles: the points along edge e (from T[e] to T[e+1]) fanned from the opposite corner. A triangle
        // with points on several edges is fanned from its middle.
        std::map<int, std::vector<int>> byTri;  // triangle -> its edges with points
        for (auto& [k, v] : inserts) byTri[k / 3].push_back(k % 3);
        std::vector<std::array<int, 3>> T;
        std::vector<int> src;
        std::vector<char> done(s.T.size(), 0);
        for (auto& [t, es] : byTri) {
            done[size_t(t)] = 1;
            const auto tri = s.T[size_t(t)];
            const char tf = s.triFlat(tri);
            // The loop round the triangle with every inserted point, each a copy of that point (its own normal).
            std::vector<int> loop;
            for (int e = 0; e < 3; ++e) {
                loop.push_back(tri[size_t(e)]);
                auto it = inserts.find(t * 3 + e);
                if (it == inserts.end()) continue;
                for (auto [u, v] : it->second) {
                    const int a = tri[size_t(e)], b = tri[size_t((e + 1) % 3)];
                    ON_3dVector n = (1 - u) * s.N[size_t(a)] + u * s.N[size_t(b)];
                    if (!n.Unitize()) n = s.N[size_t(a)];
                    s.P.push_back(s.P[size_t(v)]);
                    s.N.push_back(n);
                    if (!s.UV.empty())
                        s.UV.push_back(ON_2dPoint((1 - u) * s.UV[size_t(a)].x + u * s.UV[size_t(b)].x, (1 - u) * s.UV[size_t(a)].y + u * s.UV[size_t(b)].y));
                    s.comp.push_back(s.comp[size_t(a)]);
                    if (!s.flat.empty()) s.flat.push_back(tf);
                    loop.push_back(int(s.P.size()) - 1);
                }
            }
            if (es.size() == 1) {
                // Fan from the corner opposite the split edge.
                const int e = es[0];
                const int opposite = tri[size_t((e + 2) % 3)];
                // The run from tri[e] to tri[e+1] in `loop`.
                size_t from = 0;
                while (loop[from] != tri[size_t(e)]) ++from;
                for (size_t k = 0; k < loop.size() && loop[(from + k) % loop.size()] != tri[size_t((e + 1) % 3)]; ++k) {
                    T.push_back({loop[(from + k) % loop.size()], loop[(from + k + 1) % loop.size()], opposite});
                    src.push_back(s.source[size_t(t)]);
                }
            } else {
                ON_3dPoint c = (s.P[size_t(tri[0])] + s.P[size_t(tri[1])] + s.P[size_t(tri[2])]) / 3;
                ON_3dVector n = s.N[size_t(tri[0])] + s.N[size_t(tri[1])] + s.N[size_t(tri[2])];
                n.Unitize();
                s.P.push_back(c);
                s.N.push_back(n);
                if (!s.UV.empty())
                    s.UV.push_back(ON_2dPoint((s.UV[size_t(tri[0])].x + s.UV[size_t(tri[1])].x + s.UV[size_t(tri[2])].x) / 3,
                                              (s.UV[size_t(tri[0])].y + s.UV[size_t(tri[1])].y + s.UV[size_t(tri[2])].y) / 3));
                s.comp.push_back(s.comp[size_t(tri[0])]);
                if (!s.flat.empty()) s.flat.push_back(tf);
                const int mid = int(s.P.size()) - 1;
                for (size_t i = 0; i < loop.size(); ++i) {
                    T.push_back({loop[i], loop[(i + 1) % loop.size()], mid});
                    src.push_back(s.source[size_t(t)]);
                }
            }
        }
        for (size_t t = 0; t < s.T.size(); ++t)
            if (!done[t]) T.push_back(s.T[t]), src.push_back(s.source[t]);
        s.T = std::move(T);
        s.source = std::move(src);
    }
    // Open edges' ends lying a hair apart (where a band's border only touches an edge or a seam) made one point.
    if (naked > 0) weldOpenEnds(s, q, 0.25 * tolAbs);
    // Tiny holes left where a band's border only touches an edge or a seam (a few open edges round a spot much smaller
    // than the grid step): filled with a fan.
    if (naked > 0) {
        std::vector<int> id = placeIds(s.P, q);
        std::map<std::pair<int, int>, int> count;
        for (const auto& tr : s.T)
            for (int e = 0; e < 3; ++e) {
                const int a = id[size_t(tr[size_t(e)])], b = id[size_t(tr[size_t((e + 1) % 3)])];
                ++count[{std::min(a, b), std::max(a, b)}];
            }
        std::map<int, std::vector<int>> next;  // place -> the places its open edges go to (reversed: the hole's way round)
        std::map<int, int> vertexAt;
        for (size_t t = 0; t < s.T.size(); ++t)
            for (int e = 0; e < 3; ++e) {
                const int va = s.T[t][size_t(e)], vb = s.T[t][size_t((e + 1) % 3)];
                const int a = id[size_t(va)], b = id[size_t(vb)];
                if (count[{std::min(a, b), std::max(a, b)}] != 1) continue;
                next[b].push_back(a);
                vertexAt.emplace(a, va), vertexAt.emplace(b, vb);
            }
        std::set<int> used;
        for (auto& [start, outs] : next) {
            if (used.count(start) || outs.size() != 1) continue;
            std::vector<int> loop{start};
            double perimeter = 0;
            bool closed = false;
            for (int cur = start; loop.size() <= 16;) {
                auto it = next.find(cur);
                if (it == next.end() || it->second.size() != 1) break;
                const int nx = it->second[0];
                perimeter += s.P[size_t(vertexAt[cur])].DistanceTo(s.P[size_t(vertexAt[nx])]);
                if (nx == start) {
                    closed = true;
                    break;
                }
                loop.push_back(nx);
                cur = nx;
            }
            if (!closed || loop.size() < 3 || perimeter > std::max(20 * tolAbs, 0.5 * h)) continue;
            for (int p : loop) used.insert(p);
            for (size_t i = 1; i + 1 < loop.size(); ++i) {
                s.T.push_back({vertexAt[loop[0]], vertexAt[loop[i]], vertexAt[loop[i + 1]]});
                s.source.push_back(-1);
            }
        }
    }
    // Count what is left; every point at one place given exactly the same position (a seam's two sides).
    std::vector<int> id = placeIds(s.P, q);
    {
        std::vector<int> rep(s.P.size(), -1);
        std::vector<int> first(s.P.size(), -1);
        for (size_t i = 0; i < s.P.size(); ++i) {
            if (first[size_t(id[i])] < 0) first[size_t(id[i])] = int(i);
            s.P[i] = s.P[size_t(first[size_t(id[i])])];
        }
    }
    std::map<std::pair<int, int>, int> count;
    for (const auto& tr : s.T)
        for (int e = 0; e < 3; ++e) {
            const int a = id[size_t(tr[size_t(e)])], b = id[size_t(tr[size_t((e + 1) % 3)])];
            ++count[{std::min(a, b), std::max(a, b)}];
        }
    naked = 0;
    for (auto& [k, c] : count) naked += c == 1;
    return naked;
}

double triArea(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) { return 0.5 * ON_CrossProduct(b - a, c - a).Length(); }

// ---------------------------------------------------------------- card 54-FIX: even triangles on the kept flat faces
//
// Clipping and stitching leave a kept flat face (a box's top round a blended ball) as long fans: the face's few big
// triangles split from their corners to every point put into their sides. Each such face is meshed again on the same
// outline (every point of its border kept, so it still meets its neighbours point for point and the mesh stays closed):
// refineGraded (core/FlatMeshRefine.h) with a size that is the outline's own spacing next to it (the band's edge length
// along the seam) and grows away from it. The new points lie on the face's plane: the surface is exactly what it was.

struct FlatRegion {
    std::vector<int> tris;  // soup triangles
    ON_3dPoint origin;
    ON_3dVector normal, u, v;
};

struct FlatRedo {
    bool done = false;
    std::vector<ON_3dPoint> newP;       // points added (on the plane)
    std::vector<std::array<int, 3>> T;  // soup vertex ids for old points, -1 - k for newP[k]
    int before = 0;
    const char* skip = "";  // why it was left as it is
    double seconds = 0;
};

// A size field over a region in its plane: the outline's spacing seeded along its sides, growing by `grow` per unit of
// distance (two chamfer sweeps over a grid of at most about 256 cells a side).
struct SizeGrid {
    ON_2dPoint lo;
    double cell = 1;
    int nx = 1, ny = 1;
    std::vector<double> v;
    double at(const ON_2dPoint& p) const
    {
        const int i = std::clamp(int((p.x - lo.x) / cell), 0, nx - 1), j = std::clamp(int((p.y - lo.y) / cell), 0, ny - 1);
        return v[size_t(j) * size_t(nx) + size_t(i)];
    }
};

SizeGrid sizeGrid(const std::vector<ON_2dPoint>& P, const std::set<std::pair<int, int>>& fixed, double floor, double grow)
{
    SizeGrid g;
    ON_2dPoint hi(-1e300, -1e300);
    g.lo = ON_2dPoint(1e300, 1e300);
    for (const auto& p : P) g.lo.x = std::min(g.lo.x, p.x), g.lo.y = std::min(g.lo.y, p.y), hi.x = std::max(hi.x, p.x), hi.y = std::max(hi.y, p.y);
    const double w = std::max(hi.x - g.lo.x, hi.y - g.lo.y);
    g.cell = std::max({floor, w / 256, 1e-12});
    g.nx = std::max(1, int(std::ceil((hi.x - g.lo.x) / g.cell)) + 1);
    g.ny = std::max(1, int(std::ceil((hi.y - g.lo.y) / g.cell)) + 1);
    g.v.assign(size_t(g.nx) * size_t(g.ny), 1e300);
    auto V = [&](int i, int j) -> double& { return g.v[size_t(j) * size_t(g.nx) + size_t(i)]; };
    for (const auto& [a, b] : fixed) {
        const ON_2dPoint A = P[size_t(a)], B = P[size_t(b)];
        const double len = A.DistanceTo(B), sz = std::max(len, floor);
        const int n = std::min(100000, int(std::ceil(2 * len / g.cell)) + 1);
        for (int k = 0; k <= n; ++k) {
            const ON_2dPoint p = A + (double(k) / n) * (B - A);
            double& x = V(std::clamp(int((p.x - g.lo.x) / g.cell), 0, g.nx - 1), std::clamp(int((p.y - g.lo.y) / g.cell), 0, g.ny - 1));
            x = std::min(x, sz);
        }
    }
    const double d1 = grow * g.cell, d2 = d1 * std::sqrt(2.0);
    for (int pass = 0; pass < 2; ++pass) {
        for (int j = 0; j < g.ny; ++j)
            for (int i = 0; i < g.nx; ++i) {
                double& x = V(i, j);
                if (i > 0) x = std::min(x, V(i - 1, j) + d1);
                if (j > 0) {
                    x = std::min(x, V(i, j - 1) + d1);
                    if (i > 0) x = std::min(x, V(i - 1, j - 1) + d2);
                    if (i + 1 < g.nx) x = std::min(x, V(i + 1, j - 1) + d2);
                }
            }
        for (int j = g.ny - 1; j >= 0; --j)
            for (int i = g.nx - 1; i >= 0; --i) {
                double& x = V(i, j);
                if (i + 1 < g.nx) x = std::min(x, V(i + 1, j) + d1);
                if (j + 1 < g.ny) {
                    x = std::min(x, V(i, j + 1) + d1);
                    if (i + 1 < g.nx) x = std::min(x, V(i + 1, j + 1) + d2);
                    if (i > 0) x = std::min(x, V(i - 1, j + 1) + d2);
                }
            }
    }
    return g;
}

// The smallest angle (degrees) of a 2D triangle.
double minAngle2(const ON_2dPoint& A, const ON_2dPoint& B, const ON_2dPoint& C)
{
    const double a = B.DistanceTo(C), b = C.DistanceTo(A), c = A.DistanceTo(B);
    if (!(a > 0 && b > 0 && c > 0)) return 0;
    const double angA = std::acos(std::clamp((b * b + c * c - a * a) / (2 * b * c), -1.0, 1.0));
    const double angB = std::acos(std::clamp((a * a + c * c - b * b) / (2 * a * c), -1.0, 1.0));
    return std::min({angA, angB, ON_PI - angA - angB}) * 180 / ON_PI;
}

FlatRedo redoFlat(const Soup& s, const FlatRegion& R, const std::vector<int>& id, const std::vector<int>& placeUse, const std::vector<char>& touchesPatch,
                  double floor)
{
    FlatRedo out;
    // The region's points by place, in the plane's frame.
    std::unordered_map<int, int> local;  // place id -> local index
    std::vector<int> rep;                // local index -> a soup vertex there
    std::vector<ON_2dPoint> P;
    std::vector<std::array<int, 3>> T;
    for (int t : R.tris) {
        std::array<int, 3> tr;
        for (int k = 0; k < 3; ++k) {
            const int v = s.T[size_t(t)][size_t(k)];
            auto [it, fresh] = local.emplace(id[size_t(v)], int(rep.size()));
            if (fresh) {
                rep.push_back(v);
                const ON_3dVector d = s.P[size_t(v)] - R.origin;
                P.push_back(ON_2dPoint(d * R.u, d * R.v));
                if (!s.UV.empty() && (s.UV[size_t(v)].x != 0 || s.UV[size_t(v)].y != 0)) return out;  // textured: left as it is
            }
            tr[size_t(k)] = it->second;
        }
        if (tr[0] == tr[1] || tr[1] == tr[2] || tr[0] == tr[2]) return out.skip = "degenerate", out;
        T.push_back(tr);
    }
    // Its outline: sides used once; a side used twice must be used both ways, never more (else left as it is).
    std::map<std::pair<int, int>, int> dir;
    for (const auto& tr : T)
        for (int k = 0; k < 3; ++k) ++dir[{tr[size_t(k)], tr[size_t((k + 1) % 3)]}];
    std::set<std::pair<int, int>> fixed;
    for (const auto& [e, n] : dir) {
        if (n > 1) return out.skip = "edge used twice one way", out;
        if (!dir.count({e.second, e.first})) fixed.insert({std::min(e.first, e.second), std::max(e.first, e.second)});
    }
    // Turned-over triangles (more than rounding): left as it is.
    ON_2dPoint lo(1e300, 1e300), hi(-1e300, -1e300);
    for (const auto& p : P) lo.x = std::min(lo.x, p.x), lo.y = std::min(lo.y, p.y), hi.x = std::max(hi.x, p.x), hi.y = std::max(hi.y, p.y);
    const double w = std::max(hi.x - lo.x, hi.y - lo.y);
    double worst = 180;
    for (const auto& tr : T) {
        const ON_2dPoint &A = P[size_t(tr[0])], &B = P[size_t(tr[1])], &C = P[size_t(tr[2])];
        const double cr = (B.x - A.x) * (C.y - A.y) - (B.y - A.y) * (C.x - A.x);
        const double l = std::max({A.DistanceTo(B), B.DistanceTo(C), C.DistanceTo(A)});
        if (cr < -std::max(1e-12 * w * w, 1e-6 * l * l)) return out.skip = "turned over", out;
        worst = std::min(worst, minAngle2(A, B, C));
    }
    // Only faces that meet a band, or whose triangles are poor.
    bool touches = false;
    for (int t : R.tris) touches = touches || touchesPatch[size_t(t)];
    if (!touches && worst >= 20) return out.skip = "fine", out;
    out.before = int(T.size());
    const size_t nOld = P.size();
    // The outline's points stay; the inner ones are smoothed (moved in the plane), so they are given as new points. An
    // inner point some triangle outside the region also uses (touching it only there) would have to stay: left as it is.
    std::vector<char> onOutline(nOld, 0);
    for (const auto& [a, b] : fixed) onOutline[size_t(a)] = onOutline[size_t(b)] = 1;
    {
        std::vector<int> uses(nOld, 0);
        for (const auto& tr : T)
            for (int v : tr) ++uses[size_t(v)];
        for (size_t k = 0; k < nOld; ++k)
            if (!onOutline[k] && uses[k] != placeUse[size_t(id[size_t(rep[k])])]) return out.skip = "touched at a point", out;
    }
    const SizeGrid g = sizeGrid(P, fixed, floor, 0.3);
    refineGraded(P, T, fixed, [&g](const ON_2dPoint& p) { return g.at(p); }, floor, 100000, 28);
    std::vector<int> to(P.size(), 0);  // local -> soup vertex (>= 0) or -1 - newP index
    for (size_t k = 0; k < P.size(); ++k) {
        if (k < nOld && onOutline[k]) {
            to[k] = rep[k];
            continue;
        }
        to[k] = -1 - int(out.newP.size());
        out.newP.push_back(R.origin + P[k].x * R.u + P[k].y * R.v);
    }
    for (const auto& tr : T) out.T.push_back({to[size_t(tr[0])], to[size_t(tr[1])], to[size_t(tr[2])]});
    out.done = true;
    return out;
}

// The kept flat faces that meet a band (or are poor) meshed again; returns how many. `before` / `after`: their triangles.
int evenFlatFaces(Soup& s, int pieceComps, double q, double planeTol, double floor, int threads, int& before, int& after)
{
    before = after = 0;
    if (s.flat.size() != s.P.size() || s.T.empty()) return 0;
    const std::vector<int> id = placeIds(s.P, q);
    auto ekey = [](int a, int b) { return (std::uint64_t(std::uint32_t(std::min(a, b))) << 32) | std::uint32_t(std::max(a, b)); };
    std::unordered_map<std::uint64_t, std::vector<int>> edgeTris;
    for (size_t t = 0; t < s.T.size(); ++t)
        for (int k = 0; k < 3; ++k) edgeTris[ekey(id[size_t(s.T[t][size_t(k)])], id[size_t(s.T[t][size_t((k + 1) % 3)])])].push_back(int(t));
    const size_t nT = s.T.size();
    std::vector<char> ok(nT, 0), tiny(nT, 0), touchesPatch(nT, 0);
    std::vector<int> placeUse(s.P.size(), 0);  // triangles at each place
    for (const auto& tr : s.T)
        for (int v : tr) ++placeUse[size_t(id[size_t(v)])];
    std::vector<ON_3dVector> nrm(nT, ON_3dVector::ZeroVector);
    for (size_t t = 0; t < nT; ++t) {
        const auto& tr = s.T[t];
        const int c = s.comp[size_t(tr[0])];
        ok[t] = s.source[t] >= 0 && c < pieceComps && s.comp[size_t(tr[1])] == c && s.comp[size_t(tr[2])] == c && s.triFlat(tr);
        const ON_3dPoint &A = s.P[size_t(tr[0])], &B = s.P[size_t(tr[1])], &C = s.P[size_t(tr[2])];
        const ON_3dVector cr = ON_CrossProduct(B - A, C - A);
        const double l = std::max({A.DistanceTo(B), B.DistanceTo(C), C.DistanceTo(A)});
        tiny[t] = !(cr.Length() > 1e-6 * l * l);
        if (!tiny[t]) nrm[t] = cr / cr.Length();
        for (int k = 0; k < 3 && ok[t]; ++k)
            for (int o : edgeTris[ekey(id[size_t(tr[size_t(k)])], id[size_t(tr[size_t((k + 1) % 3)])])])
                if (s.source[size_t(o)] < 0) touchesPatch[t] = 1;
    }
    std::vector<int> region(nT, -1);
    std::vector<FlatRegion> regions;
    for (size_t seed = 0; seed < nT; ++seed) {
        if (!ok[seed] || tiny[seed] || region[seed] >= 0) continue;
        FlatRegion R;
        R.origin = s.P[size_t(s.T[seed][0])];
        R.normal = nrm[seed];
        const int c = s.comp[size_t(s.T[seed][0])];
        const int rid = int(regions.size());
        region[seed] = rid;
        R.tris.push_back(int(seed));
        for (size_t qi = 0; qi < R.tris.size(); ++qi) {
            const auto tr = s.T[size_t(R.tris[qi])];
            for (int k = 0; k < 3; ++k) {
                const auto& near = edgeTris[ekey(id[size_t(tr[size_t(k)])], id[size_t(tr[size_t((k + 1) % 3)])])];
                if (near.size() != 2) continue;
                for (int w : near) {
                    if (region[size_t(w)] >= 0 || !ok[size_t(w)] || s.comp[size_t(s.T[size_t(w)][0])] != c) continue;
                    if (!tiny[size_t(w)] && nrm[size_t(w)] * R.normal < 1 - 1e-9) continue;
                    bool on = true;
                    for (int v : s.T[size_t(w)]) on = on && std::abs((s.P[size_t(v)] - R.origin) * R.normal) <= planeTol;
                    if (!on) continue;
                    region[size_t(w)] = rid;
                    R.tris.push_back(w);
                }
            }
        }
        // The plane taken from the region's largest triangle (its corners the part's own points; a seam's points can sit
        // a hair off): the new points are put on it.
        double best = -1;
        for (int t : R.tris) {
            const auto& tr = s.T[size_t(t)];
            const ON_3dVector cr = ON_CrossProduct(s.P[size_t(tr[1])] - s.P[size_t(tr[0])], s.P[size_t(tr[2])] - s.P[size_t(tr[0])]);
            if (cr.Length() > best && cr * R.normal > 0) best = cr.Length(), R.origin = s.P[size_t(tr[0])], R.normal = cr / cr.Length();
        }
        R.u.PerpendicularTo(R.normal);
        R.u.Unitize();
        R.v = ON_CrossProduct(R.normal, R.u);
        regions.push_back(std::move(R));
    }
    std::vector<FlatRedo> redo(regions.size());
    std::atomic<size_t> next{0};
    const int n = std::max(1, std::min<int>(threads > 0 ? threads : int(std::max(1u, std::thread::hardware_concurrency())), int(regions.size())));
    std::vector<std::thread> pool;
    for (int k = 0; k < n; ++k)
        pool.emplace_back([&] {
            for (size_t i; (i = next++) < regions.size();) {
                const auto t0 = Clock::now();
                redo[i] = redoFlat(s, regions[i], id, placeUse, touchesPatch, floor);
                redo[i].seconds = since(t0);
            }
        });
    for (auto& th : pool) th.join();
    if (std::getenv("DN_SDFEXACT_DEBUG"))
        for (size_t i = 0; i < regions.size(); ++i)
            std::fprintf(stderr, "flat region %zu: %zu tris, %s, %zu -> %zu, %.3f s\n", i, regions[i].tris.size(), redo[i].done ? "redone" : redo[i].skip,
                         size_t(redo[i].before), redo[i].T.size(), redo[i].seconds);
    int count = 0;
    std::vector<char> drop(nT, 0);
    for (size_t i = 0; i < regions.size(); ++i) {
        if (!redo[i].done) continue;
        ++count;
        before += redo[i].before;
        after += int(redo[i].T.size());
        for (int t : regions[i].tris) drop[size_t(t)] = 1;
        const int base = int(s.P.size());
        const int src = s.source[size_t(regions[i].tris[0])];
        const int comp = s.comp[size_t(s.T[size_t(regions[i].tris[0])][0])];
        for (const ON_3dPoint& p : redo[i].newP) {
            s.P.push_back(p);
            s.N.push_back(regions[i].normal);
            if (!s.UV.empty()) s.UV.push_back(ON_2dPoint::Origin);
            s.comp.push_back(comp);
            s.flat.push_back(1);
        }
        for (const auto& tr : redo[i].T) {
            std::array<int, 3> o;
            for (int k = 0; k < 3; ++k) o[size_t(k)] = tr[size_t(k)] >= 0 ? tr[size_t(k)] : base + (-1 - tr[size_t(k)]);
            s.T.push_back(o);
            s.source.push_back(src);
        }
    }
    if (count) {
        std::vector<std::array<int, 3>> T;
        std::vector<int> src;
        for (size_t t = 0; t < s.T.size(); ++t)
            if (t >= nT || !drop[t]) T.push_back(s.T[t]), src.push_back(s.source[t]);
        s.T = std::move(T);
        s.source = std::move(src);
    }
    return count;
}

// The source object's mesh (a sampled part), in its own space.
ON_Mesh sourceMesh(const ON_Geometry& g, double tol)
{
    if (const auto* m = ON_Mesh::Cast(&g)) {
        ON_Mesh c(*m);
        c.ConvertQuadsToTriangles();
        return c;
    }
    if (const auto* b = ON_Brep::Cast(&g)) {
        MeshSettings ms;
        ms.maxDeviation = tol;
        ms.maxAngle = 8;
        ON_Mesh c = closedMesh(*b, ms);
        c.ConvertQuadsToTriangles();
        return c;
    }
    ON_Mesh c = meshForRemesh(g);
    c.ConvertQuadsToTriangles();
    return c;
}

// Card 58H (batch58_scores item 26): triangles of no area taken out, the mesh kept closed. A needle (two corners within
// `snap` of each other) has its short side's points put on one place (every point at that place moved alike, so the
// faces round it still meet) and drops out; a cap (its corners in a line) is dropped and its long side's neighbour split
// at its middle corner. Returns the triangles taken out.
// Card 77L (an SDF box, ball, blend and twist came out with sides of four faces): only where the mesh stays a closed
// manifold: a side is closed up only when its ends share just the corners opposite it (the link condition), and a side is
// turned only to one that is not there yet. What cannot go stays.
int dropZeroAreaTriangles(Soup& s, double areaTol, double snap)
{
    int dropped = 0;
    using Key = std::array<double, 3>;
    auto key = [&](int v) { return Key{s.P[size_t(v)].x, s.P[size_t(v)].y, s.P[size_t(v)].z}; };
    auto cross = [&](const std::array<int, 3>& t) {
        return ON_CrossProduct(s.P[size_t(t[1])] - s.P[size_t(t[0])], s.P[size_t(t[2])] - s.P[size_t(t[0])]).Length();
    };
    for (int pass = 0; pass < 40; ++pass) {
        // Nothing of no area (the usual case): no maps built, no time spent (a big SDF has 200 000 triangles).
        bool any = false;
        for (size_t t = 0; t < s.T.size() && !any; ++t) any = cross(s.T[t]) <= areaTol;
        if (!any) break;
        // Places: points at exactly the same spot share one (sorted, not a map: fast on 100 000 points).
        std::vector<int> order(s.P.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
        std::sort(order.begin(), order.end(), [&](int a, int b) { return key(a) < key(b); });
        std::vector<int> pid(s.P.size());
        int places = 0;
        for (size_t i = 0; i < order.size(); ++i) {
            if (i > 0 && key(order[i]) != key(order[i - 1])) ++places;
            pid[size_t(order[i])] = places;
        }
        ++places;
        // (from, to) places -> triangle, sorted, made when a cap first needs it.
        std::vector<std::pair<std::uint64_t, int>> byEdge;
        auto edgeKey = [](int a, int b) { return (std::uint64_t(std::uint32_t(a)) << 32) | std::uint32_t(b); };
        auto trianglesOn = [&](int a, int b) {
            if (byEdge.empty()) {
                byEdge.reserve(3 * s.T.size());
                for (size_t t = 0; t < s.T.size(); ++t)
                    for (int k = 0; k < 3; ++k) byEdge.push_back({edgeKey(pid[size_t(s.T[t][k])], pid[size_t(s.T[t][(k + 1) % 3])]), int(t)});
                std::sort(byEdge.begin(), byEdge.end());
            }
            const std::uint64_t want = edgeKey(a, b);
            auto lo = std::lower_bound(byEdge.begin(), byEdge.end(), std::make_pair(want, std::numeric_limits<int>::min()));
            std::vector<int> out;
            for (; lo != byEdge.end() && lo->first == want; ++lo) out.push_back(lo->second);
            return out;
        };
        std::vector<char> gone(s.T.size(), 0), touched(s.T.size(), 0), moved(size_t(places), 0);
        auto stale = [&](const std::array<int, 3>& T) {
            return moved[size_t(pid[size_t(T[0])])] || moved[size_t(pid[size_t(T[1])])] || moved[size_t(pid[size_t(T[2])])];
        };
        // The triangles at each place (as the pass begins; whatever changes marks its places moved, and those wait).
        std::vector<int> firstAt(size_t(places) + 1, 0), at(3 * s.T.size());
        for (const auto& T : s.T)
            for (int v : T) ++firstAt[size_t(pid[size_t(v)]) + 1];
        for (int i = 0; i < places; ++i) firstAt[size_t(i) + 1] += firstAt[size_t(i)];
        {
            std::vector<int> fill(firstAt.begin(), firstAt.end() - 1);
            for (size_t t = 0; t < s.T.size(); ++t)
                for (int v : s.T[t]) at[size_t(fill[size_t(pid[size_t(v)])]++)] = int(t);
        }
        std::vector<int> firstPoint(size_t(places) + 1, 0);  // into `order`
        for (int v : pid) ++firstPoint[size_t(v) + 1];
        for (int i = 0; i < places; ++i) firstPoint[size_t(i) + 1] += firstPoint[size_t(i)];
        auto round = [&](int p) {
            std::vector<int> r;
            for (int i = firstAt[size_t(p)]; i < firstAt[size_t(p) + 1]; ++i)
                for (int v : s.T[size_t(at[size_t(i)])])
                    if (const int q = pid[size_t(v)]; q != p) r.push_back(q);
            std::sort(r.begin(), r.end());
            r.erase(std::unique(r.begin(), r.end()), r.end());
            return r;
        };
        auto mayClose = [&](int p, int q) {
            const std::vector<int> a = round(p), b = round(q);
            for (const auto* r : {&a, &b})
                for (int x : *r)
                    if (moved[size_t(x)]) return false;
            std::vector<int> both, opposite;
            std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(both));
            for (int i = firstAt[size_t(p)]; i < firstAt[size_t(p) + 1]; ++i) {
                const auto& T = s.T[size_t(at[size_t(i)])];
                const int x[3] = {pid[size_t(T[0])], pid[size_t(T[1])], pid[size_t(T[2])]};
                for (int k = 0; k < 3; ++k)
                    if ((x[k] == p && x[(k + 1) % 3] == q) || (x[k] == q && x[(k + 1) % 3] == p)) opposite.push_back(x[(k + 2) % 3]);
            }
            std::sort(opposite.begin(), opposite.end());
            opposite.erase(std::unique(opposite.begin(), opposite.end()), opposite.end());
            return both == opposite && a.size() + b.size() > both.size() + 4;  // not the last few faces of a tiny piece
        };
        std::vector<std::array<int, 3>> added;
        std::vector<int> addedSource;
        int changed = 0;
        for (size_t t = 0; t < s.T.size(); ++t) {
            if (touched[t] || stale(s.T[t]) || cross(s.T[t]) > areaTol) continue;
            const auto& T = s.T[t];
            // Its shortest side.
            int k = 0;
            double shortest = ON_DBL_MAX, longest = 0;
            int kl = 0;
            for (int j = 0; j < 3; ++j) {
                const double l = s.P[size_t(T[j])].DistanceTo(s.P[size_t(T[(j + 1) % 3])]);
                if (l < shortest) shortest = l, k = j;
                if (l > longest) longest = l, kl = j;
            }
            if (shortest <= snap) {
                // Every point at the place of one end moved onto the other (onto a part's flat face rather than off it).
                int keepV = T[k], moveV = T[(k + 1) % 3];
                if (!s.flat.empty() && s.flat[size_t(moveV)] && !s.flat[size_t(keepV)]) std::swap(keepV, moveV);
                const ON_3dPoint to = s.P[size_t(keepV)];
                const int from = pid[size_t(moveV)];
                if (from == pid[size_t(keepV)]) {
                    gone[t] = touched[t] = 1, ++changed;
                    continue;
                }
                if (!mayClose(from, pid[size_t(keepV)])) continue;
                for (int i = firstPoint[size_t(from)]; i < firstPoint[size_t(from) + 1]; ++i) s.P[size_t(order[size_t(i)])] = to;
                moved[size_t(from)] = moved[size_t(pid[size_t(keepV)])] = 1;  // their triangles wait for the next pass
                touched[t] = 1;
                ++changed;
                continue;
            }
            // A cap: the neighbour across its long side split at the middle corner.
            const int a = T[kl], b = T[(kl + 1) % 3], c = T[(kl + 2) % 3];
            const std::vector<int> across = trianglesOn(pid[size_t(b)], pid[size_t(a)]);
            int n = -1;
            for (int cand : across)
                if (size_t(cand) != t && !touched[size_t(cand)] && !gone[size_t(cand)] && !stale(s.T[size_t(cand)])) n = cand;
            if (n < 0) continue;
            const auto& N = s.T[size_t(n)];
            int j = 0;
            while (j < 3 && !(pid[size_t(N[j])] == pid[size_t(b)] && pid[size_t(N[(j + 1) % 3])] == pid[size_t(a)])) ++j;
            if (j == 3) continue;
            const int nb = N[j], na = N[(j + 1) % 3], d = N[(j + 2) % 3];
            if (pid[size_t(c)] == pid[size_t(d)]) continue;
            const std::vector<int> byC = round(pid[size_t(c)]);
            if (std::binary_search(byC.begin(), byC.end(), pid[size_t(d)])) continue;
            // Not when a face as flat comes of it (it would only be turned back next time).
            if (std::min(cross({nb, c, d}), cross({c, na, d})) <= areaTol) continue;
            added.push_back({nb, c, d});
            added.push_back({c, na, d});
            addedSource.push_back(s.source[size_t(n)]);
            addedSource.push_back(s.source[size_t(n)]);
            gone[t] = gone[size_t(n)] = 1;
            touched[t] = touched[size_t(n)] = 1;
            for (int v : {a, b, c, d}) moved[size_t(pid[size_t(v)])] = 1;
            ++changed;
        }
        // Triangles with two corners at one place are gone too.
        for (size_t t = 0; t < s.T.size(); ++t) {
            const auto& T = s.T[t];
            if (s.P[size_t(T[0])] == s.P[size_t(T[1])] || s.P[size_t(T[1])] == s.P[size_t(T[2])] || s.P[size_t(T[2])] == s.P[size_t(T[0])])
                gone[t] = 1;
        }
        std::vector<std::array<int, 3>> T2;
        std::vector<int> S2;
        for (size_t t = 0; t < s.T.size(); ++t)
            if (!gone[t]) T2.push_back(s.T[t]), S2.push_back(s.source[t]);
            else ++dropped;
        dropped -= int(added.size()) / 2;  // a cap and its neighbour out, two in: one fewer
        for (size_t i = 0; i < added.size(); ++i) T2.push_back(added[i]), S2.push_back(addedSource[i]);
        s.T = std::move(T2);
        s.source = std::move(S2);
        if (!changed) break;
    }
    return dropped;
}

}  // namespace

std::vector<SdfExactPart> sdfExactParts(const SdfTree& t)
{
    SdfField f(t);
    std::vector<SdfExactPart> out;
    for (const SdfLeaf& l : f.leaves()) {
        SdfExactPart p;
        p.name = l.node->name;
        p.path = sdfPathText(l.path);
        p.shape = sdfShapeName(l.node->shape);
        p.exact = l.exact;
        p.why = l.why;
        p.copies = int(l.copies.size());
        out.push_back(std::move(p));
    }
    return out;
}

SdfExactResult sdfExactMesh(const SdfTree& tree, const SdfExactSettings& s)
{
    const auto t0 = Clock::now();
    SdfExactResult r;
    const ON_BoundingBox box = sdfBounds(tree);
    if (!box.IsValid() || sdfPartCount(tree) == 0) {
        r.why = "The SDF has no surface.";
        return r;
    }
    const double longest = std::max({box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y, box.m_max.z - box.m_min.z, 1e-6});
    const double size = box.Diagonal().Length();
    SdfField f(tree);
    if (s.region) f.setRegion(s.region);  // card 54B
    const auto& leaves = f.leaves();
    // The patches' grid: the object's resolution, and at least three cells across the narrowest blend.
    double kmin = 1e300, kmax = 0;
    for (const auto& [path, depth] : sdfPaths(tree)) {
        (void)depth;
        const SdfNode* n = sdfAt(tree, path);
        if (!n || n->hidden) continue;
        if (n->blend > 0) kmin = std::min(kmin, n->blend), kmax = std::max(kmax, n->blend);
        if (n->op == SdfOp::Push || n->op == SdfOp::Emboss || n->op == SdfOp::Deboss) kmax = std::max(kmax, n->blend + std::abs(n->depth));
    }
    double h = longest / std::clamp(s.resolution > 0 ? s.resolution : tree.resolution, 8, 1024);
    if (kmin < 1e300) h = std::min(h, kmin / 3);
    h = std::max(h, longest / 1024);
    r.h = h;
    const double tol = std::max(s.tolerance, 2e-4 * size);

    // 1. Exact pieces.
    Owner own;
    own.f = &f;
    own.epsOn = 1e-7 * size + 1e-12;
    own.hasPiece.assign(leaves.size(), 0);
    r.parts.resize(leaves.size());
    std::vector<Piece> pieces;
    std::vector<std::shared_ptr<TriangleTree>> trees(leaves.size());
    std::vector<ON_BoundingBox> inexactBoxes;
    for (size_t li = 0; li < leaves.size(); ++li) {
        const SdfLeaf& l = leaves[li];
        SdfExactPart& part = r.parts[li];
        part.name = l.node->name;
        part.path = sdfPathText(l.path);
        part.shape = sdfShapeName(l.node->shape);
        part.copies = int(l.copies.size());
        part.exact = l.exact;
        part.why = l.why;
        std::vector<std::shared_ptr<const ON_Brep>> breps;
        ON_Mesh own_mesh;
        if (l.exact) {
            if (l.node->shape == SdfShape::Field) {
                own_mesh = sourceMesh(*l.node->source, tol);
                if (own_mesh.FaceCount() == 0) part.exact = false, part.why = "its original object has no mesh";
            } else {
                // The tree's box in the part's own space (for a plane), through its first copy.
                ON_BoundingBox ownBox;
                const ON_Xform inv = l.copies.empty() ? ON_Xform::IdentityTransformation : l.copies[0].Inverse();
                for (int c = 0; c < 8; ++c) ownBox.Set(inv * box.Corner(c & 1, (c >> 1) & 1, (c >> 2) & 1), true);
                for (auto& b : primitiveBreps(*l.node, ownBox)) breps.push_back(std::shared_ptr<const ON_Brep>(std::move(b)));
                if (breps.empty()) part.exact = false, part.why = "its shape could not be built exactly";
            }
        }
        if (!part.exact) {
            // Its whole box is a patch.
            SdfTree one;
            SdfNode n = *l.node;
            n.xform = ON_Xform::IdentityTransformation;
            n.op = SdfOp::Union;
            one.root.children.push_back(n);
            ON_BoundingBox ob = sdfBounds(one);
            if (ob.IsValid())
                for (const ON_Xform& x : l.copies) {
                    ON_BoundingBox wb;
                    for (int c = 0; c < 8; ++c) wb.Set(x * ob.Corner(c & 1, (c >> 1) & 1, (c >> 2) & 1), true);
                    wb.m_min -= ON_3dVector(1, 1, 1) * (kmax + 3 * h);
                    wb.m_max += ON_3dVector(1, 1, 1) * (kmax + 3 * h);
                    inexactBoxes.push_back(wb);
                }
            continue;
        }
        own.hasPiece[li] = 1;
        if (l.node->shape == SdfShape::Field) {
            // The exact distance to the source (in the part's own space), sign by winding number.
            auto tt = std::make_shared<TriangleTree>(trianglesOfMeshes({&own_mesh}));
            trees[li] = tt;
            f.setLeafDistance(int(li), [tt](const ON_3dPoint& q) {
                const auto nr = tt->nearest(q);
                return tt->winding(q) > 0.5 ? -nr.distance : nr.distance;
            });
        }
        for (size_t c = 0; c < l.copies.size(); ++c) {
            const ON_Xform& X = l.copies[c];
            const bool rev = l.negated != (det3(X) < 0);
            auto addMesh = [&](const ON_Mesh& m, const std::vector<MeshSource>* src, std::shared_ptr<const ON_Brep> brep) {
                Piece pc;
                pc.leaf = int(li);
                pc.copy = int(c);
                pc.X = X;
                pc.reverse = rev;
                pc.brep = std::move(brep);
                const bool hasN = m.HasVertexNormals();
                for (int v = 0; v < m.VertexCount(); ++v) {
                    const ON_3dPoint p = m.Vertex(v);
                    ON_3dVector n = hasN ? ON_3dVector(m.m_N[v]) : ON_3dVector::ZAxis;
                    ON_3dVector w = X * (p + n) - X * p;
                    if (!w.Unitize()) w = n;
                    const int fi = src && size_t(v) < src->size() ? (*src)[size_t(v)].face : -1;
                    const ON_2dPoint uv = src && size_t(v) < src->size() ? (*src)[size_t(v)].uv
                                          : m.HasTextureCoordinates()   ? ON_2dPoint(m.m_T[v])  // card 54C
                                                                        : ON_2dPoint::Origin;
                    pc.add(X * p, w, pc.brep ? fi : -1, uv);
                }
                for (int fi = 0; fi < m.FaceCount(); ++fi) {
                    const ON_MeshFace& mf = m.m_F[fi];
                    pc.T.push_back({mf.vi[0], mf.vi[1], mf.vi[2]});
                    if (mf.IsQuad()) pc.T.push_back({mf.vi[0], mf.vi[2], mf.vi[3]});
                }
                pieces.push_back(std::move(pc));
            };
            if (!breps.empty()) {
                for (const auto& b : breps) {
                    MeshSettings ms;
                    ms.maxDeviation = tol;
                    ms.maxAngle = 8;
                    std::vector<MeshSource> src;
                    ON_Mesh m = closedMesh(*b, ms, nullptr, &src);
                    if (m.FaceCount() == 0) continue;
                    if (!m.HasVertexNormals()) m.ComputeVertexNormals();
                    addMesh(m, &src, b);
                }
            } else {
                if (!own_mesh.HasVertexNormals()) own_mesh.ComputeVertexNormals();
                addMesh(own_mesh, nullptr, nullptr);
            }
        }
    }
    // Make each exact solid face outwards: a closed piece whose volume comes out negative is turned over.
    for (Piece& pc : pieces) {
        double vol = 0;
        for (const auto& tr : pc.T)
            vol += ON_DotProduct(ON_3dVector(pc.P[size_t(tr[0])]), ON_CrossProduct(ON_3dVector(pc.P[size_t(tr[1])]), ON_3dVector(pc.P[size_t(tr[2])])));
        const SdfShape shape = leaves[size_t(pc.leaf)].node->shape;
        if (shape != SdfShape::Plane && vol < 0) {
            for (auto& tr : pc.T) std::swap(tr[1], tr[2]);
            for (auto& n : pc.N) n = -n;
        }
        if (pc.reverse) {
            for (auto& tr : pc.T) std::swap(tr[1], tr[2]);
            for (auto& n : pc.N) n = -n;
        }
    }
    std::vector<BorderPoint> border;
    std::vector<ON_3dPoint> bandPoints;
    const bool debug = std::getenv("DN_SDFEXACT_DEBUG") != nullptr;
    auto openOf = [&](const Piece& pc) {
        const std::vector<int> id = placeIds(pc.P, 1e-9 * size + 1e-12);
        std::map<std::pair<int, int>, int> c;
        for (const auto& tr : pc.T)
            for (int e = 0; e < 3; ++e) {
                const int a = id[size_t(tr[size_t(e)])], b = id[size_t(tr[size_t((e + 1) % 3)])];
                ++c[{std::min(a, b), std::max(a, b)}];
            }
        int n = 0, many = 0;
        for (auto& [k, v] : c) n += v == 1, many += v > 2;
        if (many) std::fprintf(stderr, " [nonmanifold %d]", many);
        return n;
    };
    for (Piece& pc : pieces) {
        if (debug) std::fprintf(stderr, "piece leaf %d: %zu tris, open %d", pc.leaf, pc.T.size(), openOf(pc));
        refineMixed(pc, own, h, 1e-9 * size + 1e-12, s.threads);
        if (debug) std::fprintf(stderr, "; refined %zu tris, open %d", pc.T.size(), openOf(pc));
        clipPiece(pc, own, border, bandPoints, s.threads);
        if (debug) std::fprintf(stderr, "; clipped %zu tris, open %d\n", pc.T.size(), openOf(pc));
    }
    r.piecesSeconds = since(t0);

    // 2. Patches round the bands.
    const auto t1 = Clock::now();
    std::vector<ON_3dPoint> seeds;
    for (const BorderPoint& b : border)
        if (b.band) seeds.push_back(b.p);
    seeds.insert(seeds.end(), bandPoints.begin(), bandPoints.end());
    const double reach = 0.75 * kmax + 2 * h;  // blocks this big round each seed, and the blocks next to them
    std::vector<Patch> patches;
    for (const Region& g : patchRegions(seeds, reach, inexactBoxes)) {
        Patch p = patchIn(f, own, g, h, s.threads, size);
        if (!p.T.empty()) patches.push_back(std::move(p));
    }
    r.patchSeconds = since(t1);

    // 3. Stitch.
    const auto t2 = Clock::now();
    Soup soup;
    int comp = 0;
    bool textured = false;  // card 54C: a sampled part's source mesh has texture coordinates
    for (const Piece& pc : pieces)
        if (!pc.brep && leaves[size_t(pc.leaf)].node->source && ON_Mesh::Cast(leaves[size_t(pc.leaf)].node->source.get()) &&
            ON_Mesh::Cast(leaves[size_t(pc.leaf)].node->source.get())->HasTextureCoordinates())
            textured = true;
    for (const Piece& pc : pieces) {
        const int base = int(soup.P.size());
        soup.P.insert(soup.P.end(), pc.P.begin(), pc.P.end());
        soup.N.insert(soup.N.end(), pc.N.begin(), pc.N.end());
        // Card 54-FIX: which points lie on a flat face (a NURBS part's planes; a mesh part's faces are checked later).
        std::vector<char> planar(pc.brep ? size_t(pc.brep->m_F.Count()) : 0, 0);
        for (size_t fi = 0; fi < planar.size(); ++fi) planar[fi] = pc.brep->m_F[int(fi)].IsPlanar(nullptr, 1e-9 * size + 1e-12) ? 1 : 0;
        for (size_t i = 0; i < pc.P.size(); ++i)
            soup.flat.push_back(!pc.brep ? 1 : pc.F[i] >= 0 && size_t(pc.F[i]) < planar.size() ? planar[size_t(pc.F[i])] : 0);
        if (textured) {
            const bool own = !pc.brep && leaves[size_t(pc.leaf)].node->source;
            for (size_t i = 0; i < pc.P.size(); ++i) soup.UV.push_back(own ? pc.UV[i] : ON_2dPoint::Origin);
        }
        soup.comp.insert(soup.comp.end(), pc.P.size(), comp);
        for (const auto& tr : pc.T) {
            soup.T.push_back({tr[0] + base, tr[1] + base, tr[2] + base});
            soup.source.push_back(pc.leaf);
        }
        ++comp;
    }
    for (const Patch& p : patches) {
        const int base = int(soup.P.size());
        soup.P.insert(soup.P.end(), p.P.begin(), p.P.end());
        soup.N.insert(soup.N.end(), p.N.begin(), p.N.end());
        if (textured) soup.UV.insert(soup.UV.end(), p.P.size(), ON_2dPoint::Origin);
        soup.comp.insert(soup.comp.end(), p.P.size(), comp);
        soup.flat.insert(soup.flat.end(), p.P.size(), 0);
        for (const auto& tr : p.T) {
            soup.T.push_back({tr[0] + base, tr[1] + base, tr[2] + base});
            soup.source.push_back(-1);
        }
        ++comp;
    }
    if (soup.T.empty()) {
        r.why = "No surface came out.";
        return r;
    }
    const double q = 1e-9 * size + 1e-12;
    if (const char* dump = std::getenv("DN_SDFEXACT_DUMP")) {
        if (FILE* fo = std::fopen(dump, "w")) {
            for (const ON_3dPoint& p : soup.P) std::fprintf(fo, "v %.9g %.9g %.9g\n", p.x, p.y, p.z);
            int last = -2;
            for (size_t t = 0; t < soup.T.size(); ++t) {
                const int c = soup.comp[size_t(soup.T[t][0])];
                if (c != last) std::fprintf(fo, "g c%d_src%d\n", c, soup.source[t]), last = c;
                std::fprintf(fo, "f %d %d %d\n", soup.T[t][0] + 1, soup.T[t][1] + 1, soup.T[t][2] + 1);
            }
            std::fclose(fo);
        }
    }
    r.nakedEdges = stitch(soup, q, 3 * tol + q, h, 1e-5 * size + 1e-4 * h, r.seamGap);
    r.stitchSeconds = since(t2);
    // Card 54-FIX: the kept flat faces next to the bands meshed evenly (same outline, sizes from the band's out).
    if (s.evenFlat && !std::getenv("DN_SDFEXACT_NO_EVEN")) {  // the variable: for before / after pictures
        const auto t3 = Clock::now();
        r.evenFaces = evenFlatFaces(soup, int(pieces.size()), q, 3 * tol + q, 0.25 * h, s.threads, r.evenBefore, r.evenAfter);
        r.evenSeconds = since(t3);
    }

    r.zeroAreaDropped = dropZeroAreaTriangles(soup, s.tolerance * s.tolerance, 0.5 * s.tolerance);  // card 58H
    // What is left (a flat triangle beside another) goes by closing up a longer side, still well within the mesh's own
    // tolerance. Which of them came up hung on the last digit of the points. (1.5: a mesh's points are also kept in single
    // precision, which takes one just over the limit to just under it.)
    for (double reach : {1.0, 2.0})
        r.zeroAreaDropped += dropZeroAreaTriangles(soup, 1.5 * s.tolerance * s.tolerance, std::min(reach * s.tolerance, 0.5 * tol));
    // The mesh: points by place made one where the normals agree (creases keep their own points).
    ON_Mesh m(int(soup.T.size()), int(soup.P.size()), true, false);
    for (size_t i = 0; i < soup.P.size(); ++i) {
        m.SetVertex(int(i), soup.P[i]);
        m.SetVertexNormal(int(i), soup.N[i]);
    }
    for (size_t t = 0; t < soup.T.size(); ++t) m.SetTriangle(int(t), soup.T[t][0], soup.T[t][1], soup.T[t][2]);
    if (soup.UV.size() == soup.P.size() && !soup.UV.empty()) {  // card 54C: a sampled part's texture coordinates kept
        m.m_T.SetCount(0);
        m.m_T.Reserve(int(soup.UV.size()));
        for (const ON_2dPoint& uv : soup.UV) m.m_T.Append(ON_2fPoint(uv));
        r.textured = true;
    }
    if (std::getenv("DN_SDFEXACT_COLOUR")) {  // for pictures of the result: exact pieces grey, patches orange
        m.m_C.SetCount(0);
        m.m_C.Reserve(int(soup.P.size()));
        for (size_t i = 0; i < soup.P.size(); ++i)
            m.m_C.Append(soup.comp[i] < int(pieces.size()) ? ON_Color(205, 208, 214) : ON_Color(240, 140, 40));
    }
    m.CullUnusedVertices();
    m.ComputeFaceNormals();
    r.faceSource = soup.source;
    for (size_t t = 0; t < soup.T.size(); ++t) {
        const double a = triArea(soup.P[size_t(soup.T[t][0])], soup.P[size_t(soup.T[t][1])], soup.P[size_t(soup.T[t][2])]);
        r.area += a;
        if (soup.source[t] < 0) r.patchArea += a;
        else r.parts[size_t(soup.source[t])].triangles += 1, r.parts[size_t(soup.source[t])].area += a;
    }
    r.patches = int(patches.size());
    // The patches' deviation from the field, and the borders' error.
    for (const Patch& p : patches)
        for (const ON_3dPoint& x : p.P) {
            const ON_3dVector g = f.gradient(x, h * 0.05);
            const double gl = g.Length();
            r.patchDeviation = std::max(r.patchDeviation, std::abs(f.distance(x)) / (gl > 0.2 ? gl : 1.0));
        }
    r.mesh = std::move(m);
    r.seconds = since(t0);
    return r;
}

std::string SdfExactResult::text() const
{
    std::string pieces;
    int exact = 0, converted = 0;
    for (const SdfExactPart& p : parts) {
        if (p.exact && p.triangles > 0) {
            ++exact;
            if (exact <= 8) pieces += (pieces.empty() ? "" : ", ") + p.name + ": " + p.shape;
        } else if (!p.exact) {
            ++converted;
        }
    }
    if (exact > 8) pieces += ", ...";
    char buf[512];
    std::snprintf(buf, sizeof buf, "%d exact piece(s)%s%s%s, %d patch(es) (%.1f %% of the area), naked edges %d, seam gap %.3g, patch deviation %.3g, %.2f s",
                  exact, pieces.empty() ? "" : " (", pieces.c_str(), pieces.empty() ? "" : ")", patches,
                  area > 0 ? 100.0 * patchArea / area : 0.0, nakedEdges, seamGap, patchDeviation, seconds);
    std::string out = buf;
    if (textured) out += patches > 0 ? "; texture coordinates kept from the sampled parts (the patches have none: 0,0)" : "; texture coordinates kept";
    if (converted > 0) {
        out += "; converted:";
        int n = 0;
        for (const SdfExactPart& p : parts)
            if (!p.exact && n++ < 6) out += " " + p.name + " (" + p.why + ")";
    }
    return out;
}

// ---------------------------------------------------------------- NURBS where every seam is sharp

namespace {

// Card SDF-CONV: a sampled part's original object as one closed NURBS solid in the part's own space (a polysurface, an
// extrusion, a SubD made NURBS); null when it has none or it is a mesh.
std::unique_ptr<ON_Brep> sourceSolid(const SdfNode& n, double tol)
{
    if (n.shape != SdfShape::Field || !n.source) return nullptr;
    std::unique_ptr<ON_Brep> b;
    if (const auto* br = ON_Brep::Cast(n.source.get())) b = std::make_unique<ON_Brep>(*br);
    else if (const auto* ex = ON_Extrusion::Cast(n.source.get())) b.reset(ex->BrepForm());
    else if (const auto* sd = ON_SubD::Cast(n.source.get())) b = subdToBrep(*sd, tol);
    if (!b || !b->IsValid() || !b->IsSolid()) return nullptr;
    return b;
}

// `blends`: card SDF-CONV, round blends (Style=Round) allowed (they are rounded afterwards), and sampled parts whose
// original object is a closed polysurface.
bool sharpOnly(const SdfNode& n, bool first, std::string& why, bool blends = false)
{
    if (n.hidden) return true;
    if (!first) {
        if (n.op != SdfOp::Union && n.op != SdfOp::Subtract && n.op != SdfOp::Intersect)
            return why = "'" + n.name + "' pushes, embosses or debosses", false;
        if (n.blend > 0 && !blends) return why = "'" + n.name + "' blends (Blend " + std::to_string(n.blend) + ")", false;
        if (n.blend > 0 && n.blendStyle != SdfBlendStyle::Round)
            return why = "'" + n.name + "' blends with " + (n.blendStyle == SdfBlendStyle::Chamfer ? "a chamfer" : "stairs"), false;
    }
    for (const SdfModifier& m : n.mods)
        if (m.kind != SdfModKind::Repeat && m.kind != SdfModKind::RadialRepeat && m.kind != SdfModKind::Mirror &&
            !(m.kind == SdfModKind::Round && (n.shape == SdfShape::Sphere || n.shape == SdfShape::Capsule)))
            return why = "'" + n.name + "' has a modifier that changes its shape", false;
    if (n.isGroup()) {
        bool f = true;
        for (const SdfNode& k : n.children) {
            if (k.hidden) continue;
            if (!sharpOnly(k, f, why, blends)) return false;
            f = false;
        }
        return true;
    }
    if (n.shape == SdfShape::Field && blends) {
        if (!n.source) return why = "'" + n.name + "' is only a sampled grid (no original object)", false;
        if (ON_Mesh::Cast(n.source.get())) return why = "'" + n.name + "' was sampled from a mesh", false;
        return true;
    }
    if (n.shape == SdfShape::Field || n.shape == SdfShape::Plane) return why = "'" + n.name + "' is not a closed primitive", false;
    return true;
}

// The node's solids in its parent's space (empty and why set when a step fails).
std::vector<std::unique_ptr<ON_Brep>> solidsOf(const SdfNode& n, double tol, std::string& why, int& count)
{
    std::vector<std::unique_ptr<ON_Brep>> own;
    if (n.isGroup()) {
        bool first = true;
        for (const SdfNode& k : n.children) {
            if (k.hidden) continue;
            auto kb = solidsOf(k, tol, why, count);
            if (!why.empty()) return {};
            const SdfOp op = first ? SdfOp::Union : k.op;
            first = false;
            if (own.empty() && op == SdfOp::Union) {
                for (auto& b : kb) own.push_back(std::move(b));
                continue;
            }
            std::vector<const ON_Brep*> a, b;
            for (auto& x : own) a.push_back(x.get());
            for (auto& x : kb) b.push_back(x.get());
            if (b.empty()) {
                if (op == SdfOp::Intersect) own.clear();
                continue;
            }
            if (a.empty()) continue;  // nothing to take from or meet
            BooleanResult r;
            if (op == SdfOp::Union) {
                a.insert(a.end(), b.begin(), b.end());
                r = booleanSets(a, {}, BooleanOp::Union, tol);
            } else {
                r = booleanSets(a, b, op == SdfOp::Subtract ? BooleanOp::Difference : BooleanOp::Intersection, tol);
            }
            if (!r.error.empty()) return why = "the Boolean at '" + k.name + "' failed: " + r.error, std::vector<std::unique_ptr<ON_Brep>>{};
            own = std::move(r.breps);
        }
    } else if (n.shape == SdfShape::Field) {  // card SDF-CONV: its original object
        auto b = sourceSolid(n, tol);
        if (!b) return why = "'" + n.name + "' has no closed original object", std::vector<std::unique_ptr<ON_Brep>>{};
        own.push_back(std::move(b));
        ++count;
    } else {
        auto made = primitiveBreps(n, ON_BoundingBox());
        if (made.size() != 1 || !made[0] || !made[0]->IsSolid()) return why = "'" + n.name + "' could not be built as one closed solid", std::vector<std::unique_ptr<ON_Brep>>{};
        own.push_back(std::move(made[0]));
        ++count;
    }
    // Its copies, then its transform.
    const std::vector<ON_Xform> copies = sdfFoldCopies(n);
    std::vector<std::unique_ptr<ON_Brep>> out;
    for (const ON_Xform& c : copies) {
        const ON_Xform x = n.xform * c;
        for (const auto& b : own) {
            auto d = std::make_unique<ON_Brep>(*b);
            d->Transform(x);
            if (x.Determinant() < 0) d->Flip();
            out.push_back(std::move(d));
        }
    }
    if (copies.size() > 1 && out.size() > 1) {
        std::vector<const ON_Brep*> all;
        for (auto& x : out) all.push_back(x.get());
        BooleanResult r = booleanSets(all, {}, BooleanOp::Union, tol);
        if (!r.error.empty()) return why = "joining the copies of '" + n.name + "' failed: " + r.error, std::vector<std::unique_ptr<ON_Brep>>{};
        out = std::move(r.breps);
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------- card SDF-CONV: blends rounded on the exact solids

namespace {

// The faces of a brep, meshed, and whose own surface each lies on.
struct BrepFaces {
    ON_Mesh mesh;                       // closedMesh: each face its own points, normals to the face's front
    std::vector<MeshSource> src;
    std::vector<std::vector<int>> pts;  // per face: its mesh points
    std::vector<double> area;           // per face
    std::vector<int> leaf;              // per face: the leaf (index into the field's leaves) it lies on; -1 none (fitted)
    std::vector<double> off;            // per face: that leaf's largest |own distance| over the face's points
};

// The smallest |own distance| of leaf `li` (over its copies) at p.
double leafNear(const SdfField& f, int li, const ON_3dPoint& p)
{
    double d = 1e300;
    const SdfLeaf& l = f.leaves()[size_t(li)];
    for (size_t c = 0; c < l.copies.size(); ++c) d = std::min(d, std::abs(f.leafDistance(li, int(c), p)));
    return d;
}

BrepFaces brepFaces(const ON_Brep& b, const SdfField& f, double meshTol, double near)
{
    BrepFaces o;
    MeshSettings ms;
    ms.maxDeviation = meshTol;
    ms.maxAngle = 8;
    o.mesh = closedMesh(b, ms, nullptr, &o.src);
    if (!o.mesh.HasVertexNormals()) o.mesh.ComputeVertexNormals();
    const int nf = b.m_F.Count();
    o.pts.resize(size_t(nf));
    o.area.assign(size_t(nf), 0);
    o.leaf.assign(size_t(nf), -1);
    o.off.assign(size_t(nf), 0);
    std::vector<std::vector<ON_3dPoint>> mids(static_cast<size_t>(nf));
    for (int v = 0; v < o.mesh.VertexCount() && size_t(v) < o.src.size(); ++v) {
        const int fi = o.src[size_t(v)].face;
        if (fi >= 0 && fi < nf) o.pts[size_t(fi)].push_back(v);
    }
    for (int t = 0; t < o.mesh.FaceCount(); ++t) {
        const ON_MeshFace& mf = o.mesh.m_F[t];
        const int fi = size_t(mf.vi[0]) < o.src.size() ? o.src[size_t(mf.vi[0])].face : -1;
        if (fi < 0 || fi >= nf) continue;
        double a = triArea(o.mesh.Vertex(mf.vi[0]), o.mesh.Vertex(mf.vi[1]), o.mesh.Vertex(mf.vi[2]));
        if (mf.IsQuad()) a += triArea(o.mesh.Vertex(mf.vi[0]), o.mesh.Vertex(mf.vi[2]), o.mesh.Vertex(mf.vi[3]));
        o.area[size_t(fi)] += a;
        // The triangles' middles as well: a face meshed with points only on its border (a cylinder's wall through a
        // slab) touches the other part there everywhere, and would be taken for it.
        ON_3dPoint c = o.mesh.Vertex(mf.vi[0]) + o.mesh.Vertex(mf.vi[1]) + o.mesh.Vertex(mf.vi[2]);
        if (mf.IsQuad()) c = (c + o.mesh.Vertex(mf.vi[3])) / 4;
        else c = c / 3;
        mids[size_t(fi)].push_back(c);
    }
    const int nl = int(f.leaves().size());
    parallel(size_t(nf) * 16, 0, [&](size_t a16, size_t e16) {
        for (size_t fi = (a16 + 15) / 16; fi < (e16 + 15) / 16 && fi < size_t(nf); ++fi) {
            const auto& P = o.pts[fi];
            if (P.empty()) continue;
            const size_t step = std::max<size_t>(1, P.size() / 48);
            int best = -1;
            double bestOff = 1e300;
            for (int li = 0; li < nl; ++li) {
                double worst = 0;
                for (size_t k = 0; k < P.size() && worst < bestOff; k += step) worst = std::max(worst, leafNear(f, li, o.mesh.Vertex(P[k])));
                const auto& M = mids[fi];
                const size_t mstep = std::max<size_t>(1, M.size() / 48);
                for (size_t k = 0; k < M.size() && worst < bestOff; k += mstep) worst = std::max(worst, leafNear(f, li, M[k]));
                if (worst < bestOff) bestOff = worst, best = li;
            }
            o.off[fi] = bestOff;
            o.leaf[fi] = bestOff <= near ? best : -1;
        }
    });
    return o;
}

// The face's normal at its mesh point nearest p.
ON_3dVector nearestNormal(const BrepFaces& F, int face, const ON_3dPoint& p)
{
    int best = -1;
    double bd = 1e300;
    for (int v : F.pts[size_t(face)])
        if (const double d = p.DistanceToSquared(F.mesh.Vertex(v)); d < bd) bd = d, best = v;
    if (best < 0) return ON_3dVector::ZeroVector;
    ON_3dVector n(F.mesh.m_N[best]);
    n.Unitize();
    return n;
}

// The blend of the seam between two leaves: that of the later of the two children of the group where their paths part.
double seamBlend(const SdfTree& t, const SdfPath& a, const SdfPath& b)
{
    size_t c = 0;
    while (c < a.size() && c < b.size() && a[c] == b[c]) ++c;
    if (c >= a.size() || c >= b.size()) return 0;
    SdfPath p(a.begin(), a.begin() + std::ptrdiff_t(c));
    p.push_back(std::max(a[c], b[c]));
    const SdfNode* n = sdfAt(t, p);
    return n && !n->hidden ? n->blend : 0;
}

// The fillet radius that touches the two faces where the blend's band starts. A round blend of radius k leaves each face
// where the other part's distance reaches k: s = k / sin(phi) from the seam, phi the gap's angle (between the faces, on
// the side the ball sits); a ball of radius r touches them r / tan(phi / 2) from it. The same: r = k / (2 cos^2(phi / 2))
// = k / (1 - cos theta), theta the angle between the faces' normals.
double bandRadius(double k, const ON_3dVector& na, const ON_3dVector& nb)
{
    const double c = std::clamp(na * nb, -1.0, 1.0);
    return std::clamp(k / std::max(1 - c, 1e-9), 0.5 * k, 4 * k);
}

}  // namespace

SdfExactBrepResult sdfExactBrep(const SdfTree& t, double tol)
{
    const auto t0 = Clock::now();
    SdfExactBrepResult r;
    if (sdfPartCount(t) == 0) { r.why = "The SDF has no surface."; return r; }
    std::string sharpWhy;
    const bool sharp = sharpOnly(t.root, true, sharpWhy);
    if (!sharp && !sharpOnly(t.root, true, r.why, true)) return r;
    std::string why;
    auto solids = solidsOf(t.root, tol, why, r.solids);
    if (!why.empty()) { r.why = why; return r; }
    if (solids.empty()) { r.why = "nothing is left after the Booleans"; return r; }
    std::unique_ptr<ON_Brep> b;
    if (solids.size() == 1) {
        b = std::move(solids[0]);
    } else {
        // Several solids that do not touch: one polysurface of them all.
        b = std::make_unique<ON_Brep>();
        for (auto& s : solids) b->Append(*s);
    }
    if (sharp) {
        r.brep = std::move(b);
        r.exactFaces = r.brep->m_F.Count();
        r.seconds = since(t0);
        return r;
    }

    // The field, with every sampled part's own distance the exact distance to its original object.
    const ON_BoundingBox box = sdfBounds(t);
    const double size = box.IsValid() ? box.Diagonal().Length() : b->BoundingBox().Diagonal().Length();
    const double meshTol = std::max(tol, 1e-4 * size);
    SdfField f(t);
    const auto& leaves = f.leaves();
    std::vector<ON_Mesh> sourceMeshes(leaves.size());
    for (size_t li = 0; li < leaves.size(); ++li) {
        const SdfNode& n = *leaves[li].node;
        if (n.shape != SdfShape::Field || !n.source) continue;
        auto own = sourceSolid(n, tol);
        if (!own) continue;
        MeshSettings ms;
        ms.maxDeviation = 0.25 * meshTol;
        ms.maxAngle = 4;
        sourceMeshes[li] = closedMesh(*own, ms);
        auto tt = std::make_shared<TriangleTree>(trianglesOfMeshes({&sourceMeshes[li]}));
        f.setLeafDistance(int(li), [tt](const ON_3dPoint& q) {
            const auto nr = tt->nearest(q);
            return tt->winding(q) > 0.5 ? -nr.distance : nr.distance;
        });
    }
    const double near = 3 * meshTol + 1e-6 * size;

    // The seams between parts that blend, each with its radius along it.
    const BrepFaces F = brepFaces(*b, f, meshTol, near);
    std::vector<EdgeShape> shapes;
    std::vector<double> kOf;  // per seam edge: its blend
    std::vector<int> edges;
    std::vector<double> all;
    r.radiusMin = 1e300;
    for (int ei = 0; ei < b->m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b->m_E[ei];
        if (e.m_ti.Count() != 2) continue;
        const int fa = b->m_T[e.m_ti[0]].FaceIndexOf(), fb = b->m_T[e.m_ti[1]].FaceIndexOf();
        if (fa < 0 || fb < 0) continue;
        const int la = F.leaf[size_t(fa)], lb = F.leaf[size_t(fb)];
        if (la < 0 || lb < 0 || la == lb) continue;
        const double k = seamBlend(t, leaves[size_t(la)].path, leaves[size_t(lb)].path);
        if (!(k > 0)) continue;
        EdgeShape es;
        es.edge = ei;
        const ON_Interval dom = e.Domain();
        for (int i = 0; i <= 4; ++i) {
            const ON_3dPoint p = e.PointAt(dom.ParameterAt(i / 4.0));
            const double rr = bandRadius(k, nearestNormal(F, fa, p), nearestNormal(F, fb, p));
            es.radii.push_back({p, rr});
            all.push_back(rr);
            r.radiusMin = std::min(r.radiusMin, rr), r.radiusMax = std::max(r.radiusMax, rr);
        }
        if (std::getenv("DN_SDFCONV_DEBUG")) {
            std::fprintf(stderr, "seam edge %d (faces %d %d, leaves %d %d, k %g):", ei, fa, fb, la, lb, k);
            for (const auto& [p, rr] : es.radii) std::fprintf(stderr, " (%.1f,%.1f,%.1f) r %.2f", p.x, p.y, p.z, rr);
            std::fprintf(stderr, "\n");
        }
        shapes.push_back(std::move(es));
        kOf.push_back(k);
        edges.push_back(ei);
    }
    if (std::getenv("DN_SDFCONV_DEBUG")) {
        std::fprintf(stderr, "sharp union: %d faces, %d edges, %zu leaves\n", b->m_F.Count(), b->m_E.Count(), leaves.size());
        for (size_t fi = 0; fi < F.leaf.size(); ++fi) std::fprintf(stderr, "  face %zu leaf %d off %.3g area %.1f\n", fi, F.leaf[fi], F.off[fi], F.area[fi]);
    }
    if (edges.empty()) {  // the parts that blend do not touch: nothing to round
        r.brep = std::move(b);
        r.exactFaces = r.brep->m_F.Count();
        r.radiusMin = 0;
        r.seconds = since(t0);
        return r;
    }
    std::sort(all.begin(), all.end());
    const double median = all[all.size() / 2];
    std::unique_ptr<ON_Brep> rounded;
    std::string tried;
    auto good = [&](std::unique_ptr<ON_Brep>& x) { return x && x->IsValid() && x->IsSolid(); };
    // OCCT's variable fillet, the radius capped lower each time it fails (where a part meets a face almost tangentially
    // the band is wide and the ball large; capped, the fillet there is narrower than the band, as the deviation says).
    if (occtShapingAvailable() && !std::getenv("DN_SDFCONV_ONE_RADIUS")) {
        for (double cap : {4.0, 2.0, 1.25}) {
            std::vector<EdgeShape> capped = shapes;
            double lo = 1e300, hi = 0;
            for (size_t i = 0; i < capped.size(); ++i)
                for (auto& pr : capped[i].radii) {
                    pr.second = std::min(pr.second, cap * kOf[i]);
                    lo = std::min(lo, pr.second), hi = std::max(hi, pr.second);
                }
            // Unchecked: FilletEdge's check wants nothing outside the object's box, but a blend's fillet may reach past
            // it a little where the seam runs along the box's side. Here: valid, closed, no face lost, and inside the
            // box grown by the largest radius.
            OcctEdgeResult er = occtShapeEdgesUnchecked(*b, capped, false, tol);
            std::string bad = er.brep ? std::string() : er.why.empty() ? std::string("OCCT could not do it") : er.why;
            if (er.brep && !good(er.brep)) bad = "not a closed valid polysurface";
            if (er.brep && bad.empty() && er.brep->m_F.Count() < b->m_F.Count()) bad = "faces were lost";
            if (er.brep && bad.empty()) {
                ON_BoundingBox ob = b->BoundingBox(), got;
                ob.m_min -= ON_3dVector(hi, hi, hi), ob.m_max += ON_3dVector(hi, hi, hi);
                for (int i = 0; i < er.brep->m_E.Count(); ++i) er.brep->m_E[i].GetTightBoundingBox(got, got.IsValid());
                if (!got.IsValid() || !ob.Includes(got)) bad = "the fillets reach far outside the object";
                if (std::getenv("DN_SDFCONV_DEBUG"))
                    std::fprintf(stderr, "cap %g: edges box %.1f %.1f %.1f - %.1f %.1f %.1f, object %.1f %.1f %.1f - %.1f %.1f %.1f\n", cap,
                                 got.m_min.x, got.m_min.y, got.m_min.z, got.m_max.x, got.m_max.y, got.m_max.z, ob.m_min.x, ob.m_min.y,
                                 ob.m_min.z, ob.m_max.x, ob.m_max.y, ob.m_max.z);
            }
            if (bad.empty()) {
                rounded = std::move(er.brep), r.variable = true, r.kernel = "OCCT";
                r.radiusMin = lo, r.radiusMax = hi;
                break;
            }
            char c[48];
            std::snprintf(c, sizeof c, "%g", cap);
            tried += "variable radius up to " + std::string(c) + " x Blend: " + bad + "; ";
        }
    }
    const double kk = *std::max_element(kOf.begin(), kOf.end());
    for (double scale : {1.0, 0.7}) {
        if (rounded) break;
        const double rr = std::min(median, kk) * scale;
        EdgeRoundResult er = roundEdges(*b, edges, rr, false, tol);
        if (good(er.brep)) {
            rounded = std::move(er.brep);
            r.kernel = er.kernel;
            r.radiusMin = r.radiusMax = rr;
        } else {
            char c[48];
            std::snprintf(c, sizeof c, "%.3g", rr);
            tried += "radius " + std::string(c) + ": " + (er.why.empty() ? std::string("not a closed valid solid") : er.why.front()) + "; ";
        }
    }
    if (!rounded) {
        r.why = "the blends could not be rounded on the parts' own solids (" + tried.substr(0, tried.size() > 2 ? tried.size() - 2 : 0) + ")";
        return r;
    }
    r.seams = int(edges.size());

    // What is exact and what is fitted, and how far the fitted faces lie from the SDF.
    const BrepFaces G = brepFaces(*rounded, f, meshTol, near);
    const double e = std::max(1e-5 * size, 1e-9);
    double sum = 0;
    int count = 0;
    for (size_t fi = 0; fi < G.leaf.size(); ++fi) {
        const bool exact = G.leaf[fi] >= 0;
        (exact ? r.exactFaces : r.fittedFaces) += 1;
        (exact ? r.exactArea : r.fittedArea) += G.area[fi];
        const auto& P = G.pts[fi];
        const size_t step = exact ? std::max<size_t>(1, P.size() / 200) : 1;
        for (size_t k = 0; k < P.size(); k += step) {
            const ON_3dPoint p = G.mesh.Vertex(P[k]);
            const double d = f.distance(p);
            const double g = f.gradient(p, e).Length();
            const double dev = std::abs(g > 0.2 ? d / g : d);
            if (exact) {
                r.exactDeviation = std::max(r.exactDeviation, dev);
            } else {
                r.deviation = std::max(r.deviation, dev);
                sum += dev, ++count;
            }
        }
    }
    r.meanDeviation = count ? sum / count : 0;
    r.brep = std::move(rounded);
    r.seconds = since(t0);
    return r;
}

std::string SdfExactBrepResult::text() const
{
    char buf[512];
    if (seams == 0 && fittedFaces == 0) {
        std::snprintf(buf, sizeof buf, "the parts' own NURBS solids (%d) joined by Boolean: every face exact, nothing fitted", solids);
        return buf;
    }
    const double area = exactArea + fittedArea;
    char radius[64];
    if (radiusMax - radiusMin > 1e-6 * std::max(1.0, radiusMax)) std::snprintf(radius, sizeof radius, "%.3g-%.3g", radiusMin, radiusMax);
    else std::snprintf(radius, sizeof radius, "%.3g", radiusMax);
    std::snprintf(buf, sizeof buf,
                  "%d face(s) exact on the parts' own surfaces (%.1f %% of the area), %d fitted in the blend bands (%d seam edge(s) "
                  "rounded, %s radius %s fitted to the blend, tangent to the faces; %s), deviation from the SDF max %.3g, mean %.3g "
                  "(exact faces %.3g); %.2f s",
                  exactFaces, area > 0 ? 100.0 * exactArea / area : 100.0, fittedFaces, seams, variable ? "variable" : "one",
                  radius, kernel.empty() ? "?" : kernel.c_str(), deviation, meanDeviation, exactDeviation, seconds);
    return buf;
}

}  // namespace dn
