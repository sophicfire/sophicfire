// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59B (docs/commands/batch59_curved_architecture.md "59B"): sheets of panels on a form: Crumple (a crumpled skin of
// cold-bent and folded panels) and Planarize (flat panels: planar quads where they can be, folded or triangles where
// not, with the deviation said). See FlowForms.h.
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/FlowForms.h"
#include "core/SurfaceTools.h"
#include "core/nodes/Physics.h"
#include "core/nodes/PhysicsGoals.h"

namespace dn::flow {

const char* panelKindKey(PanelKind k) { return k == PanelKind::Fold ? "fold" : k == PanelKind::Bendable ? "bendable" : "flat"; }
ON_Color panelKindColor(PanelKind k)
{
    // Flat: a pale warm grey; cold-bendable: a soft teal; folded: the diagram grammar's red.
    return k == PanelKind::Fold ? ON_Color(214, 64, 52) : k == PanelKind::Bendable ? ON_Color(92, 170, 168) : ON_Color(222, 218, 210);
}

namespace {

// Even divisions of the domain by arc length along the middle isocurve the other way.
std::vector<double> evenAlong(const ON_Surface& s, int dir, int cells, double* length)
{
    const ON_Interval d = s.Domain(dir), o = s.Domain(1 - dir);
    const int dense = 400;
    std::vector<double> L(static_cast<size_t>(dense + 1), 0);
    ON_3dPoint prev;
    double total = 0;
    // The longest of three isocurves (a dome's middle might pass a pole).
    std::vector<double> best;
    for (double at : {0.5, 0.3, 0.7}) {
        const double w = o.ParameterAt(at);
        std::vector<double> l(static_cast<size_t>(dense + 1), 0);
        for (int i = 0; i <= dense; ++i) {
            const double t = d.ParameterAt(double(i) / dense);
            const ON_3dPoint p = dir == 0 ? s.PointAt(t, w) : s.PointAt(w, t);
            if (i) l[size_t(i)] = l[size_t(i - 1)] + p.DistanceTo(prev);
            prev = p;
        }
        if (l.back() > total) total = l.back(), best = l;
    }
    L = best;
    if (length) *length = total;
    std::vector<double> out;
    for (int k = 0; k <= cells; ++k) {
        const double s0 = total * k / cells;
        size_t i = size_t(std::lower_bound(L.begin(), L.end(), s0) - L.begin());
        i = std::clamp<size_t>(i, 1, size_t(dense));
        const double seg = L[i] - L[i - 1];
        const double f = seg > 0 ? (s0 - L[i - 1]) / seg : 0;
        out.push_back(d.ParameterAt((double(i - 1) + f) / dense));
    }
    out.front() = d.Min(), out.back() = d.Max();
    return out;
}

double surfaceLength(const ON_Surface& s, int dir)
{
    double l = 0;
    evenAlong(s, dir, 1, &l);
    return l;
}

// A small hash noise, smooth (cosine-blended lattice values).
double hash01(int i, int j, int seed)
{
    std::uint32_t h = std::uint32_t(i) * 374761393u + std::uint32_t(j) * 668265263u + std::uint32_t(seed) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return double(h & 0xffffff) / double(0xffffff);
}
double smoothNoise(double x, double y, int seed)
{
    const int i = int(std::floor(x)), j = int(std::floor(y));
    const double fx = x - i, fy = y - j;
    const double sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    const double a = hash01(i, j, seed), b = hash01(i + 1, j, seed), c = hash01(i, j + 1, seed), d = hash01(i + 1, j + 1, seed);
    return 2 * ((a * (1 - sx) + b * sx) * (1 - sy) + (c * (1 - sx) + d * sx) * sy) - 1;
}

ON_3dVector newell(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < p.size(); ++i) {
        const ON_3dPoint& a = p[i];
        const ON_3dPoint& b = p[(i + 1) % p.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    n.Unitize();
    return n;
}
ON_3dPoint middle(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector s(0, 0, 0);
    for (const auto& q : p) s += ON_3dVector(q);
    return ON_3dPoint(s / double(p.size()));
}
// The largest distance of the corners from their best plane (through the middle, Newell's normal).
double warpOf(const std::vector<ON_3dPoint>& p)
{
    const ON_3dVector n = newell(p);
    const ON_3dPoint c = middle(p);
    double w = 0;
    for (const auto& q : p) w = std::max(w, std::fabs((q - c) * n));
    return w;
}

std::vector<ON_3dPoint> distinct(const std::vector<ON_3dPoint>& p, double eps)
{
    std::vector<ON_3dPoint> out;
    for (const auto& q : p)
        if (out.empty() || (out.back().DistanceTo(q) > eps && out.front().DistanceTo(q) > eps)) out.push_back(q);
    return out;
}

std::unique_ptr<ON_Brep> planarPanel(const std::vector<ON_3dPoint>& pIn, double eps)
{
    const std::vector<ON_3dPoint> p = distinct(pIn, eps);
    if (p.size() < 3) return nullptr;
    const ON_3dVector n = newell(p);
    if (!n.IsUnitVector()) return nullptr;
    const ON_3dPoint c = middle(p);
    ON_Plane plane(c, n);
    ON_3dPointArray arr;
    for (const auto& q : p) arr.Append(plane.ClosestPointTo(q));
    arr.Append(arr[0]);
    ON_PolylineCurve curve(arr);
    std::unique_ptr<ON_Brep> b(ON_BrepTrimmedPlane(plane, curve));
    if (b && !b->IsValid()) b.reset();
    return b;
}

std::unique_ptr<ON_Brep> bilinearPanel(const std::vector<ON_3dPoint>& p)
{
    auto* s = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    s->SetKnot(0, 0, 0), s->SetKnot(0, 1, 1), s->SetKnot(1, 0, 0), s->SetKnot(1, 1, 1);
    s->SetCV(0, 0, p[0]), s->SetCV(1, 0, p[1]), s->SetCV(1, 1, p[2]), s->SetCV(0, 1, p[3]);
    auto b = std::make_unique<ON_Brep>();
    if (!b->Create(s)) {
        delete s;
        return nullptr;
    }
    return b->IsValid() ? std::move(b) : nullptr;
}

// Two flat triangles of the quad, folded along the diagonal from corner `d` to corner d + 2, as one brep.
std::unique_ptr<ON_Brep> foldedPanel(const std::vector<ON_3dPoint>& p, int d, double eps, double tol)
{
    const ON_3dPoint a = p[size_t(d)], b = p[size_t((d + 1) % 4)], c = p[size_t((d + 2) % 4)], e = p[size_t((d + 3) % 4)];
    auto t1 = planarPanel({a, b, c}, eps), t2 = planarPanel({a, c, e}, eps);
    if (!t1 || !t2) return t1 ? std::move(t1) : std::move(t2);
    JoinBrepsResult j = joinBreps({t1.get(), t2.get()}, std::max(tol, eps));
    if (j.breps.size() == 1 && j.breps.front()) return std::move(j.breps.front());
    // Not joined: the two kept side by side in one brep.
    t1->Append(*t2);
    return t1;
}

double foldAngle(const std::vector<ON_3dPoint>& p, int d)
{
    const ON_3dPoint a = p[size_t(d)], b = p[size_t((d + 1) % 4)], c = p[size_t((d + 2) % 4)], e = p[size_t((d + 3) % 4)];
    ON_3dVector n1 = ON_CrossProduct(b - a, c - a), n2 = ON_CrossProduct(c - a, e - a);
    if (!n1.Unitize() || !n2.Unitize()) return 0;
    return std::acos(std::clamp(n1 * n2, -1.0, 1.0)) * 180 / ON_PI;
}

std::vector<ON_3dPoint> shrunk(const std::vector<ON_3dPoint>& p, double gap)
{
    if (gap <= 0) return p;
    const ON_3dPoint c = middle(p);
    std::vector<ON_3dPoint> out;
    for (const auto& q : p) {
        const double d = q.DistanceTo(c);
        out.push_back(d > gap ? q + (c - q) * (0.5 * gap * 1.4142 / d) : q);
    }
    return out;
}

struct FaceGrid {
    const ON_Surface* s = nullptr;
    std::vector<double> us, vs;
    int nu = 0, nv = 0;
};
FaceGrid gridOn(const ON_Surface& s, double size)
{
    FaceGrid g;
    g.s = &s;
    const double lu = surfaceLength(s, 0), lv = surfaceLength(s, 1);
    g.nu = std::clamp(int(std::lround(lu / size)), 1, 120);
    g.nv = std::clamp(int(std::lround(lv / size)), 1, 120);
    g.us = evenAlong(s, 0, g.nu, nullptr);
    g.vs = evenAlong(s, 1, g.nv, nullptr);
    return g;
}

}  // namespace

// ------------------------------------------------------------------------------------------------- Crumple
CrumpleResult crumple(const ON_Brep& form, const CrumpleOptions& o, double tol)
{
    CrumpleResult r;
    if (form.m_F.Count() == 0) {
        r.error = "Crumple needs a surface or polysurface.";
        return r;
    }
    const double formSize = form.BoundingBox().Diagonal().Length();
    const double size = o.size > 0 ? o.size : formSize / 12;
    r.size = size;
    const double amount = std::clamp(o.amount, 0.0, 1.0);
    const double gap = o.gap >= 0 ? o.gap : 0.015 * size;
    const double eps = 1e-6 * formSize;
    const double depth = amount * size * 0.8;  // the creases' and billows' height
    // Card 59D: the big folds and billows, in space (so they run on across the faces): a few crease planes, each a
    // sharp ridge or valley with flat slopes either side (tents), slanted `direction` from level; and soft swells.
    const ON_BoundingBox fb = form.BoundingBox();
    struct Plane3 {
        ON_3dPoint p;
        ON_3dVector n;
        double width, height;
    };
    std::vector<Plane3> folds;
    const double fold = std::clamp(o.fold, 0.0, 1.0), billow = std::clamp(o.billow, 0.0, 1.0);
    if (fold > 0) {
        const int count = 2 + int(std::lround(4 * fold));
        const double slant = (90 - std::clamp(o.direction, 0.0, 90.0)) * ON_PI / 180;
        for (int k = 0; k < count; ++k) {
            const double az = hash01(k, 41, o.seed) * 2 * ON_PI;
            const double tilt = slant + (hash01(k, 43, o.seed) - 0.5) * 0.5;
            ON_3dVector n(std::cos(az) * std::cos(tilt), std::sin(az) * std::cos(tilt), std::sin(tilt));
            n.Unitize();
            const ON_3dPoint p(fb.m_min.x + hash01(k, 47, o.seed) * (fb.m_max.x - fb.m_min.x), fb.m_min.y + hash01(k, 53, o.seed) * (fb.m_max.y - fb.m_min.y),
                               fb.m_min.z + hash01(k, 59, o.seed) * (fb.m_max.z - fb.m_min.z));
            folds.push_back({p, n, formSize * (0.07 + 0.08 * hash01(k, 61, o.seed)), (hash01(k, 67, o.seed) < 0.45 ? -1 : 1) * (0.6 + 0.4 * hash01(k, 71, o.seed))});
        }
    }
    auto inSpace = [&](const ON_3dPoint& q) {
        double h = 0;
        for (const Plane3& c : folds) {
            const double d = std::fabs((q - c.p) * c.n) / c.width;
            if (d < 1) h += c.height * (1 - d);
        }
        h *= fold * 0.09 * formSize;
        if (billow > 0) {
            const double L = 0.38 * formSize;
            const double nz = (smoothNoise(q.x / L, q.y / L, o.seed + 101) + smoothNoise(q.y / L + 7.3, q.z / L, o.seed + 103) + smoothNoise(q.z / L + 3.1, q.x / L + 5.7, o.seed + 107)) / 3;
            h += billow * 0.11 * formSize * nz;
        }
        return h;
    };
    long long total = 0;
    for (int f = 0; f < form.m_F.Count(); ++f) {
        const ON_Surface* s = form.m_F[f].SurfaceOf();
        if (!s) continue;
        const FaceGrid g = gridOn(*s, size);
        total += (long long)(g.nu) * g.nv;
    }
    if (total > 6000) {
        r.error = "That makes " + std::to_string(total) + " panels (more than 6000): a larger Size.";
        return r;
    }
    for (int f = 0; f < form.m_F.Count(); ++f) {
        const ON_Surface* s = form.m_F[f].SurfaceOf();
        if (!s) continue;
        const FaceGrid g = gridOn(*s, size);
        const bool flip = form.m_F[f].m_bRev;
        double lu = 0, lv = 0;
        evenAlong(*s, 0, 1, &lu), evenAlong(*s, 1, 1, &lv);
        // A few creases: lines across the face (in its own lengths), each a ridge or a valley of a few panels' width.
        struct Crease {
            double x, y, dx, dy, width, height;
        };
        std::vector<Crease> creases;
        const int count = 3 + int(std::lround(4 * amount));
        for (int k = 0; k < count; ++k) {
            const double a = hash01(k, 11 + f, o.seed) * ON_PI;
            creases.push_back({hash01(k, 3 + f, o.seed) * lu, hash01(k, 7 + f, o.seed) * lv, std::cos(a), std::sin(a),
                               size * (1.2 + 1.6 * hash01(k, 17 + f, o.seed)), (hash01(k, 23 + f, o.seed) < 0.5 ? -1 : 1) * (0.6 + 0.4 * hash01(k, 29 + f, o.seed))});
        }
        auto height = [&](double x, double y) {
            double h = 0.55 * smoothNoise(x / (3.2 * size), y / (3.2 * size), o.seed + f);
            for (const Crease& c : creases) {
                const double d = std::fabs((x - c.x) * c.dy - (y - c.y) * c.dx);
                if (d < c.width) h += 0.45 * c.height * (1 - d / c.width);
            }
            return depth * h;
        };
        std::vector<std::vector<ON_3dPoint>> P(static_cast<size_t>(g.nu + 1), std::vector<ON_3dPoint>(static_cast<size_t>(g.nv + 1)));
        for (int i = 0; i <= g.nu; ++i)
            for (int j = 0; j <= g.nv; ++j) {
                const double u = g.us[size_t(i)], v = g.vs[size_t(j)];
                ON_3dVector n = s->NormalAt(u, v);
                if (flip) n = -n;
                const ON_3dPoint at = s->PointAt(u, v);
                const double h = height(lu * i / g.nu, lv * j / g.nv) + inSpace(at);
                P[size_t(i)][size_t(j)] = at + h * n;
                r.maxOffset = std::max(r.maxOffset, std::fabs(h));
            }
        for (int i = 0; i < g.nu; ++i)
            for (int j = 0; j < g.nv; ++j) {
                std::vector<ON_3dPoint> q = {P[size_t(i)][size_t(j)], P[size_t(i + 1)][size_t(j)], P[size_t(i + 1)][size_t(j + 1)], P[size_t(i)][size_t(j + 1)]};
                if (flip) std::reverse(q.begin(), q.end());
                const double diag = std::max(q[0].DistanceTo(q[2]), q[1].DistanceTo(q[3]));
                if (!(diag > eps)) continue;
                SkinPanel p;
                p.u = i, p.v = j, p.face = f;
                p.warp = warpOf(q) / diag;
                const std::vector<ON_3dPoint> cut = shrunk(q, gap);
                if (p.warp <= 0.001) {
                    p.kind = PanelKind::Flat;
                    p.brep = planarPanel(cut, eps);
                } else if (p.warp <= o.bendLimit) {
                    p.kind = PanelKind::Bendable;
                    p.brep = bilinearPanel(cut);
                } else {
                    p.kind = PanelKind::Fold;
                    // The fold along the diagonal that follows the crumple at the panel's middle (its height there).
                    const ON_3dPoint centre = s->PointAt(0.5 * (g.us[size_t(i)] + g.us[size_t(i + 1)]), 0.5 * (g.vs[size_t(j)] + g.vs[size_t(j + 1)]));
                    const double hc = height(lu * (i + 0.5) / g.nu, lv * (j + 0.5) / g.nv) + inSpace(centre);
                    ON_3dVector n = s->NormalAt(0.5 * (g.us[size_t(i)] + g.us[size_t(i + 1)]), 0.5 * (g.vs[size_t(j)] + g.vs[size_t(j + 1)]));
                    if (flip) n = -n;
                    const ON_3dPoint want = centre + hc * n;
                    const double d0 = (0.5 * (q[0] + q[2])).DistanceTo(want), d1 = (0.5 * (q[1] + q[3])).DistanceTo(want);
                    const int d = d0 <= d1 ? 0 : 1;
                    p.foldDeg = foldAngle(q, d);
                    p.brep = foldedPanel(cut, d, eps, tol);
                }
                if (!p.brep) continue;
                r.maxWarp = std::max(r.maxWarp, p.warp);
                r.maxFold = std::max(r.maxFold, p.foldDeg);
                (p.kind == PanelKind::Fold ? r.fold : p.kind == PanelKind::Bendable ? r.bendable : r.flat)++;
                r.panels.push_back(std::move(p));
            }
    }
    if (r.panels.empty()) r.error = "No panels came out (the form is smaller than one panel?).";
    return r;
}

// ------------------------------------------------------------------------------------------------- Planarize
PlanarizeResult planarize(const ON_Brep& form, const PlanarizeOptions& o, double tol)
{
    PlanarizeResult r;
    if (form.m_F.Count() == 0) {
        r.error = "Planarize needs a surface or polysurface.";
        return r;
    }
    const double formSize = form.BoundingBox().Diagonal().Length();
    const double size = o.size > 0 ? o.size : formSize / 12;
    const double ptol = o.tolerance > 0 ? o.tolerance : 0.001 * size;
    r.size = size, r.tolerance = ptol;
    const double eps = 1e-6 * formSize;
    double devSum = 0;
    int devCount = 0;
    for (int f = 0; f < form.m_F.Count(); ++f) {
        const ON_Surface* s = form.m_F[f].SurfaceOf();
        if (!s) continue;
        const FaceGrid g = gridOn(*s, size);
        if ((long long)(g.nu) * g.nv > 8000) {
            r.error = "That makes more than 8000 panels: a larger Size.";
            return r;
        }
        r.u += g.nu, r.v += g.nv;
        const bool flip = form.m_F[f].m_bRev;
        const int W = g.nv + 1;
        std::vector<ON_3dPoint> P;
        std::vector<double> U, V;
        for (int i = 0; i <= g.nu; ++i)
            for (int j = 0; j <= g.nv; ++j) {
                P.push_back(s->PointAt(g.us[size_t(i)], g.vs[size_t(j)]));
                U.push_back(g.us[size_t(i)]), V.push_back(g.vs[size_t(j)]);
            }
        auto idx = [&](int i, int j) { return size_t(i * W + j); };
        auto quad = [&](int i, int j) { return std::vector<ON_3dPoint>{P[idx(i, j)], P[idx(i + 1, j)], P[idx(i + 1, j + 1)], P[idx(i, j + 1)]}; };
        if (o.mode != PlanarMode::Triangle && o.goals) {
            // Card 72D: the same idea with the shared physics solver: a Co-planar goal per quad, every point held lightly
            // On Surface; run to rest (or the rounds' worth of iterations).
            namespace ph = dn::nodes::physics;
            const std::shared_ptr<const ON_Surface> srf(s, [](const ON_Surface*) {});
            std::vector<ph::GoalPtr> goals;
            for (int i = 0; i < g.nu; ++i)
                for (int j = 0; j < g.nv; ++j) {
                    const std::vector<ON_3dPoint> q = quad(i, j);
                    if (distinct(q, eps).size() == 4) goals.push_back(ph::coplanar(q, 1));
                }
            const size_t first = goals.size();
            for (const ON_3dPoint& p : P) goals.push_back(ph::onSurface(p, srf, 0.25, false));
            ph::Settings st;
            st.tolerance = eps;
            st.threshold = 0.01 * ptol;
            st.momentum = 0.9;
            ph::Solver solver;
            solver.setup(goals, st);
            ph::RunLimit limit;
            limit.steps = 4LL * std::max(o.rounds, 1);
            solver.solve(limit);
            for (size_t k = 0; k < P.size(); ++k) P[k] = solver.positions()[size_t(solver.indices(first + k)[0])];
        } else if (o.mode != PlanarMode::Triangle) {
            // Local-global rounds: every quad's corners projected to its own best plane, each point the mean of its
            // quads' wishes and its place on the surface (held there lightly).
            const double hold = 0.25;
            for (int round = 0; round < o.rounds; ++round) {
                std::vector<ON_3dVector> acc(P.size(), ON_3dVector::ZeroVector);
                std::vector<int> cnt(P.size(), 0);
                double worst = 0;
                for (int i = 0; i < g.nu; ++i)
                    for (int j = 0; j < g.nv; ++j) {
                        const std::vector<ON_3dPoint> q = quad(i, j);
                        const std::vector<ON_3dPoint> dq = distinct(q, eps);
                        if (dq.size() < 4) continue;  // a triangle (at a pole) is flat already
                        const ON_3dVector n = newell(q);
                        const ON_3dPoint c = middle(q);
                        const size_t ids[4] = {idx(i, j), idx(i + 1, j), idx(i + 1, j + 1), idx(i, j + 1)};
                        for (int k = 0; k < 4; ++k) {
                            const double d = (q[size_t(k)] - c) * n;
                            worst = std::max(worst, std::fabs(d));
                            acc[ids[k]] += ON_3dVector(q[size_t(k)] - d * n);
                            ++cnt[ids[k]];
                        }
                    }
                if (worst <= 0.25 * ptol) break;
                for (size_t k = 0; k < P.size(); ++k) {
                    if (!cnt[k]) continue;
                    double u = U[k], v = V[k];
                    nearestOnSurfaceNear(*s, P[k], u, v);
                    U[k] = u, V[k] = v;
                    const ON_3dPoint on = s->PointAt(u, v);
                    P[k] = ON_3dPoint((acc[k] + hold * ON_3dVector(on)) / (double(cnt[k]) + hold));
                }
            }
        }
        for (int i = 0; i < g.nu; ++i)
            for (int j = 0; j < g.nv; ++j) {
                std::vector<ON_3dPoint> q = quad(i, j);
                if (flip) std::reverse(q.begin(), q.end());
                const std::vector<ON_3dPoint> dq = distinct(q, eps);
                if (dq.size() < 3) continue;
                const double warp = dq.size() == 4 ? warpOf(q) : 0;
                SkinPanel p;
                p.u = i, p.v = j, p.face = f;
                p.warp = warp / std::max(eps, std::max(q[0].DistanceTo(q[2]), q[1].DistanceTo(q[3])));
                std::vector<std::vector<ON_3dPoint>> pieces;
                if (dq.size() == 3) {
                    p.kind = PanelKind::Flat;
                    p.corners = 3;
                    p.brep = planarPanel(dq, eps);
                    ++r.triangles;
                    pieces.push_back(dq);
                } else if (o.mode == PlanarMode::Triangle || (o.mode == PlanarMode::Auto && warp > ptol)) {
                    // Two triangles: the diagonal with the smaller fold.
                    const int d = foldAngle(q, 0) <= foldAngle(q, 1) ? 0 : 1;
                    p.foldDeg = foldAngle(q, d);
                    if (o.mode == PlanarMode::Triangle) {
                        p.kind = PanelKind::Flat;
                        p.corners = 3;
                        r.triangles += 2;
                    } else {
                        p.kind = PanelKind::Fold;
                        ++r.folded;
                    }
                    p.brep = foldedPanel(q, d, eps, tol);
                    const ON_3dPoint a = q[size_t(d)], b = q[size_t((d + 1) % 4)], c = q[size_t((d + 2) % 4)], e = q[size_t((d + 3) % 4)];
                    pieces = {{a, b, c}, {a, c, e}};
                } else {
                    p.kind = PanelKind::Flat;
                    r.maxWarpLeft = std::max(r.maxWarpLeft, warp);
                    p.brep = planarPanel(q, eps);
                    ++r.quads;
                    pieces.push_back(q);
                }
                if (!p.brep) continue;
                // The deviation: each piece's middle and edge middles from the surface.
                for (const auto& pc : pieces) {
                    std::vector<ON_3dPoint> probe = {middle(pc)};
                    for (size_t k = 0; k < pc.size(); ++k) probe.push_back(0.5 * (pc[k] + pc[(k + 1) % pc.size()]));
                    for (const ON_3dPoint& x : probe) {
                        double u = 0.5 * (g.us[size_t(i)] + g.us[size_t(i + 1)]), v = 0.5 * (g.vs[size_t(j)] + g.vs[size_t(j + 1)]);
                        const double d = nearestOnSurfaceNear(*s, x, u, v);
                        devSum += d, ++devCount;
                        if (d > r.maxDeviation) r.maxDeviation = d, r.maxAt = x;
                    }
                }
                r.panels.push_back(std::move(p));
            }
    }
    r.meanDeviation = devCount ? devSum / devCount : 0;
    if (r.panels.empty()) r.error = "No panels came out (the surface is smaller than one panel?).";
    return r;
}

}  // namespace dn::flow
