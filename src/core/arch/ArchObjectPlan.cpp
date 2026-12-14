// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35A: plans of walls (core/arch/ArchObjectPlan.h).
#include "core/arch/ArchObjectPlan.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace dn::arch {

namespace {

double cross(const ON_2dVector& a, const ON_2dVector& b) { return a.x * b.y - a.y * b.x; }

double distToSeg(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b, double* tOut = nullptr)
{
    const ON_2dVector d = b - a;
    const double L2 = d * d;
    double t = L2 > 0 ? ((p - a) * d) / L2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    if (tOut) *tOut = t;
    return (a + t * d).DistanceTo(p);
}

// The faces of the plan the polygons' edges make, each as a closed walk with its face on the left.
struct Plan {
    std::vector<ON_2dPoint> v;
    std::vector<std::vector<int>> adj;  // neighbours, sorted counterclockwise by direction
    std::vector<std::vector<int>> faces;
    std::vector<double> areas;
};

Plan buildPlan(const std::vector<Loop>& solids, double tol)
{
    Plan pl;
    struct Seg {
        ON_2dPoint a, b;
    };
    std::vector<Seg> segs;
    for (const Loop& L : solids)
        for (size_t i = 0; i < L.size(); ++i) {
            const ON_2dPoint a = L[i], b = L[(i + 1) % L.size()];
            if (a.DistanceTo(b) > tol) segs.push_back({a, b});
        }
    auto vid = [&](const ON_2dPoint& p) {
        for (size_t i = 0; i < pl.v.size(); ++i)
            if (pl.v[i].DistanceTo(p) <= tol) return int(i);
        pl.v.push_back(p);
        return int(pl.v.size() - 1);
    };
    std::set<std::pair<int, int>> edges;
    for (size_t i = 0; i < segs.size(); ++i) {
        const ON_2dPoint a = segs[i].a, b = segs[i].b;
        const ON_2dVector d = b - a;
        const double len = d.Length();
        std::vector<double> ts{0, 1};
        for (size_t j = 0; j < segs.size(); ++j) {
            if (j == i) continue;
            const ON_2dPoint c = segs[j].a, e = segs[j].b;
            // Ends of the other segment lying on this one.
            for (const ON_2dPoint& q : {c, e}) {
                double t = 0;
                if (distToSeg(q, a, b, &t) <= tol) ts.push_back(t);
            }
            // A crossing.
            const ON_2dVector f = e - c;
            const double den = cross(d, f);
            if (std::abs(den) <= 1e-12 * len * f.Length()) continue;
            const double t = cross(c - a, f) / den, u = cross(c - a, d) / den;
            const double et = tol / len, eu = tol / std::max(f.Length(), 1e-300);
            if (t >= -et && t <= 1 + et && u >= -eu && u <= 1 + eu) ts.push_back(std::clamp(t, 0.0, 1.0));
        }
        std::sort(ts.begin(), ts.end());
        int prev = -1;
        for (double t : ts) {
            const int id = vid(a + t * d);
            if (prev >= 0 && id != prev) edges.insert({std::min(prev, id), std::max(prev, id)});
            prev = id;
        }
    }
    pl.adj.assign(pl.v.size(), {});
    for (const auto& [p, q] : edges) {
        pl.adj[size_t(p)].push_back(q);
        pl.adj[size_t(q)].push_back(p);
    }
    for (size_t i = 0; i < pl.adj.size(); ++i) {
        auto ang = [&](int j) { return std::atan2(pl.v[size_t(j)].y - pl.v[i].y, pl.v[size_t(j)].x - pl.v[i].x); };
        std::sort(pl.adj[i].begin(), pl.adj[i].end(), [&](int x, int y) { return ang(x) < ang(y); });
    }
    // Walk every directed edge once: at each point turn to the neighbour just clockwise of where it came from.
    std::set<std::pair<int, int>> used;
    for (size_t s = 0; s < pl.adj.size(); ++s)
        for (int t0 : pl.adj[s]) {
            if (used.count({int(s), t0})) continue;
            std::vector<int> face;
            int u = int(s), w = t0;
            for (int guard = 0; guard < 100000; ++guard) {
                if (!used.insert({u, w}).second) break;
                face.push_back(u);
                const auto& nb = pl.adj[size_t(w)];
                const auto it = std::find(nb.begin(), nb.end(), u);
                const size_t k = size_t(it - nb.begin());
                const int next = nb[(k + nb.size() - 1) % nb.size()];
                u = w;
                w = next;
            }
            if (face.size() < 3) continue;
            Loop L;
            for (int i : face) L.push_back(pl.v[size_t(i)]);
            pl.areas.push_back(signedArea(L));
            pl.faces.push_back(std::move(face));
        }
    return pl;
}

Loop loopOf(const Plan& pl, const std::vector<int>& face)
{
    Loop L;
    for (int i : face) L.push_back(pl.v[size_t(i)]);
    return L;
}

}  // namespace

double signedArea(const Loop& L)
{
    double a = 0;
    for (size_t i = 0; i < L.size(); ++i) {
        const ON_2dPoint &p = L[i], &q = L[(i + 1) % L.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return a / 2;
}

bool insideLoop(const Loop& L, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = L.size() - 1; i < L.size(); j = i++) {
        const ON_2dPoint &a = L[i], &b = L[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

Loop simplified(const Loop& in, double tol)
{
    Loop L;
    for (const auto& p : in)
        if (L.empty() || L.back().DistanceTo(p) > tol) L.push_back(p);
    while (L.size() > 1 && L.front().DistanceTo(L.back()) <= tol) L.pop_back();
    for (bool again = true; again && L.size() >= 3;) {
        again = false;
        for (size_t i = 0; i < L.size() && L.size() >= 3; ++i) {
            const ON_2dPoint &a = L[(i + L.size() - 1) % L.size()], &b = L[i], &c = L[(i + 1) % L.size()];
            const bool spike = a.DistanceTo(c) <= tol;
            const ON_2dVector u = b - a, w = c - b;
            const bool straight = std::abs(cross(u, w)) <= tol * std::max(u.Length() + w.Length(), 1e-300) && u * w > 0;
            if (spike || straight) {
                L.erase(L.begin() + long(i));
                if (spike && !L.empty()) L.erase(L.begin() + long(i % L.size()));
                again = true;
                break;
            }
        }
    }
    return L;
}

Region regionAt(const std::vector<Loop>& solids, const ON_2dPoint& p, double tol)
{
    Region r;
    for (const Loop& s : solids)
        if (s.size() >= 3 && insideLoop(s, p)) {
            r.inSolid = true;
            return r;
        }
    const Plan pl = buildPlan(solids, tol);
    int best = -1;
    for (size_t i = 0; i < pl.faces.size(); ++i) {
        if (pl.areas[i] <= tol * tol) continue;
        if (!insideLoop(loopOf(pl, pl.faces[i]), p)) continue;
        if (best < 0 || pl.areas[i] < pl.areas[size_t(best)]) best = int(i);
    }
    if (best < 0) return r;
    r.bounded = true;
    r.outline = simplified(loopOf(pl, pl.faces[size_t(best)]), tol);
    r.area = signedArea(r.outline);
    return r;
}

std::vector<Loop> outerOutlines(const std::vector<Loop>& solids, double tol)
{
    const Plan pl = buildPlan(solids, tol);
    std::vector<Loop> out;
    for (size_t i = 0; i < pl.faces.size(); ++i) {
        if (pl.areas[i] >= -tol * tol) continue;
        Loop L = loopOf(pl, pl.faces[i]);
        std::reverse(L.begin(), L.end());
        L = simplified(L, tol);
        if (L.size() >= 3) out.push_back(std::move(L));
    }
    std::sort(out.begin(), out.end(), [](const Loop& a, const Loop& b) { return signedArea(a) > signedArea(b); });
    return out;
}

ON_2dPoint pointInside(const Loop& L)
{
    if (L.empty()) return ON_2dPoint::Origin;
    // The area centre.
    double a = 0, cx = 0, cy = 0;
    for (size_t i = 0; i < L.size(); ++i) {
        const ON_2dPoint &p = L[i], &q = L[(i + 1) % L.size()];
        const double c = p.x * q.y - q.x * p.y;
        a += c;
        cx += (p.x + q.x) * c;
        cy += (p.y + q.y) * c;
    }
    ON_2dPoint c = std::abs(a) > 1e-300 ? ON_2dPoint(cx / (3 * a), cy / (3 * a)) : L[0];
    if (insideLoop(L, c)) return c;
    // Else the middle of the widest stretch inside along a level line through the centre.
    std::vector<double> xs;
    for (size_t i = 0, j = L.size() - 1; i < L.size(); j = i++) {
        const ON_2dPoint &p = L[i], &q = L[j];
        if ((p.y > c.y) != (q.y > c.y)) xs.push_back(p.x + (c.y - p.y) * (q.x - p.x) / (q.y - p.y));
    }
    std::sort(xs.begin(), xs.end());
    double bestW = -1;
    ON_2dPoint best = c;
    for (size_t i = 0; i + 1 < xs.size(); i += 2)
        if (xs[i + 1] - xs[i] > bestW) {
            bestW = xs[i + 1] - xs[i];
            best = ON_2dPoint((xs[i] + xs[i + 1]) / 2, c.y);
        }
    return best;
}

}  // namespace dn::arch
