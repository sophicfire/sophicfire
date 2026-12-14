// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49B: the solid kit of the style components (StyleKit.h).
#include "core/arch/StyleKit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace dn::arch::kit {

namespace {

ON_3dVector unit(ON_3dVector v)
{
    const double l = v.Length();
    return l > 0 ? v / l : v;
}

template <class A>
void roomFor(A& a, int more)
{
    const int want = a.Count() + more;
    if (a.Capacity() < want) a.Reserve(size_t(std::max(want, a.Capacity() * 2)));
}

// Newell's normal of a loop (not unit: its length is twice the loop's area).
ON_3dVector newell(const std::vector<ON_3dPoint>& p, const std::vector<int>& loop)
{
    ON_3dVector n(0, 0, 0);
    const size_t k = loop.size();
    for (size_t i = 0; i < k; ++i) {
        const ON_3dPoint& a = p[size_t(loop[i])];
        const ON_3dPoint& b = p[size_t(loop[(i + 1) % k])];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

// A loop without repeated neighbours (an index twice in a row, or the same place twice).
std::vector<int> tidyLoop(const std::vector<ON_3dPoint>& p, const std::vector<int>& loop, double eps)
{
    std::vector<int> out;
    for (int i : loop)
        if (out.empty() || (i != out.back() && p[size_t(i)].DistanceTo(p[size_t(out.back())]) > eps)) out.push_back(i);
    while (out.size() > 1 && (out.front() == out.back() || p[size_t(out.front())].DistanceTo(p[size_t(out.back())]) <= eps)) out.pop_back();
    return out;
}

}  // namespace

Place Place::inside(const ON_3dPoint& lo, const ON_3dVector& lx, const ON_3dVector& ly, const ON_3dVector& lz) const
{
    Place q;
    q.o = at(lo);
    q.x = dir(lx), q.y = dir(ly), q.z = dir(lz);
    return q;
}

Ring2 circle(double r, int n, double a0)
{
    Ring2 out;
    for (int i = 0; i < n; ++i) {
        const double t = a0 + 2 * ON_PI * i / n;
        out.push_back({r * std::cos(t), r * std::sin(t)});
    }
    return out;
}

Ring2 rect(double x0, double y0, double x1, double y1) { return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}; }

double area(const Ring2& r)
{
    double a = 0;
    for (size_t i = 0; i < r.size(); ++i) {
        const V2& p = r[i];
        const V2& q = r[(i + 1) % r.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return a / 2;
}

std::vector<V2> arcPoints(V2 c, double r, double a0, double sweep, int n)
{
    std::vector<V2> out;
    n = std::max(1, n);
    for (int i = 0; i <= n; ++i) {
        const double t = a0 + sweep * i / n;
        out.push_back({c.x + r * std::cos(t), c.y + r * std::sin(t)});
    }
    return out;
}

// ---------------------------------------------------------------- shapes

void Kit::poly(Poly p)
{
    if (p.p.empty() || p.f.empty()) return;
    for (ON_3dPoint& q : p.p) q = place.at(q);
    orient(p);
    solids_[group].push_back(std::move(p));
}

void Kit::brep(std::unique_ptr<ON_Brep> b)
{
    if (b) breps_[group].push_back(std::move(b));
}

void Kit::box(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    box(lo, ON_3dVector(hi.x - lo.x, 0, 0), ON_3dVector(0, hi.y - lo.y, 0), ON_3dVector(0, 0, hi.z - lo.z));
}

void Kit::box(const ON_3dPoint& o, const ON_3dVector& u, const ON_3dVector& v, const ON_3dVector& w)
{
    if (!(u.Length() > 0) || !(v.Length() > 0) || !(w.Length() > 0)) return;
    Poly p;
    p.p = {o, o + u, o + u + v, o + v, o + w, o + u + w, o + u + v + w, o + v + w};
    p.f = {{{0, 3, 2, 1}, {}}, {{4, 5, 6, 7}, {}}, {{0, 1, 5, 4}, {}}, {{1, 2, 6, 5}, {}}, {{2, 3, 7, 6}, {}}, {{3, 0, 4, 7}, {}}};
    poly(std::move(p));
}

void Kit::extrude(const ON_3dPoint& o, const ON_3dVector& u, const ON_3dVector& v, const Ring2& outer0, const std::vector<Ring2>& holes0,
                  const ON_3dVector& dir)
{
    if (outer0.size() < 3 || !(dir.Length() > 0) || std::abs(area(outer0)) <= 0) return;
    std::vector<Ring2> loops{outer0};
    if (area(loops[0]) < 0) std::reverse(loops[0].begin(), loops[0].end());
    for (Ring2 h : holes0) {
        if (h.size() < 3) continue;
        if (area(h) > 0) std::reverse(h.begin(), h.end());
        loops.push_back(h);
    }
    Poly p;
    std::vector<std::vector<int>> lo(loops.size()), hi(loops.size());
    for (size_t L = 0; L < loops.size(); ++L)
        for (const V2& q : loops[L]) {
            const ON_3dPoint a = o + u * q.x + v * q.y;
            lo[L].push_back(p.add(a));
            hi[L].push_back(p.add(a + dir));
        }
    Face bottom, top;
    for (size_t L = 0; L < loops.size(); ++L) {
        std::vector<int> b = lo[L];
        std::reverse(b.begin(), b.end());
        if (L == 0) bottom.outer = b, top.outer = hi[L];
        else bottom.holes.push_back(b), top.holes.push_back(hi[L]);
        const size_t k = lo[L].size();
        for (size_t i = 0; i < k; ++i) {
            const size_t j = (i + 1) % k;
            p.f.push_back({{lo[L][i], lo[L][j], hi[L][j], hi[L][i]}, {}});
        }
    }
    p.f.push_back(bottom), p.f.push_back(top);
    poly(std::move(p));
}

void Kit::stack(const ON_3dPoint& c, const ON_3dVector& axis, const ON_3dVector& xdir, const std::vector<double>& z, const std::vector<Ring2>& rings0)
{
    const ON_3dVector w = unit(axis);
    ON_3dVector u = xdir - w * (xdir * w);
    if (!(u.Length() > 1e-12)) u = std::abs(w.z) < 0.9 ? ON_CrossProduct(ON_3dVector(0, 0, 1), w) : ON_CrossProduct(ON_3dVector(1, 0, 0), w);
    u = unit(u);
    const ON_3dVector v = ON_CrossProduct(w, u);
    // Levels that repeat the one before (same height and ring) are dropped.
    std::vector<double> zs;
    std::vector<Ring2> rings;
    for (size_t k = 0; k < z.size() && k < rings0.size(); ++k) {
        if (rings0[k].empty()) continue;
        if (!rings.empty() && std::abs(z[k] - zs.back()) < 1e-12 && rings0[k].size() == rings.back().size()) {
            bool same = true;
            for (size_t i = 0; i < rings0[k].size() && same; ++i)
                same = std::abs(rings0[k][i].x - rings.back()[i].x) < 1e-12 && std::abs(rings0[k][i].y - rings.back()[i].y) < 1e-12;
            if (same) continue;
        }
        zs.push_back(z[k]), rings.push_back(rings0[k]);
    }
    if (rings.size() < 2) return;
    size_t n = 0;
    for (const Ring2& r : rings) n = std::max(n, r.size());
    if (n < 3) return;
    Poly p;
    std::vector<std::vector<int>> idx;
    for (size_t k = 0; k < rings.size(); ++k) {
        std::vector<int> ix;
        if (rings[k].size() == 1) {
            ix.push_back(p.add(c + w * zs[k] + u * rings[k][0].x + v * rings[k][0].y));
        } else {
            if (rings[k].size() != n) return;
            for (const V2& q : rings[k]) ix.push_back(p.add(c + w * zs[k] + u * q.x + v * q.y));
        }
        idx.push_back(ix);
    }
    for (size_t k = 0; k + 1 < idx.size(); ++k) {
        const auto& a = idx[k];
        const auto& b = idx[k + 1];
        if (a.size() == 1 && b.size() == 1) return;
        for (size_t i = 0; i < n; ++i) {
            const size_t j = (i + 1) % n;
            if (a.size() == 1) p.f.push_back({{a[0], b[j], b[i]}, {}});
            else if (b.size() == 1) p.f.push_back({{a[i], a[j], b[0]}, {}});
            else p.f.push_back({{a[i], a[j], b[j], b[i]}, {}});
        }
    }
    if (idx.front().size() == n) {
        std::vector<int> cap = idx.front();
        std::reverse(cap.begin(), cap.end());
        p.f.push_back({cap, {}});
    }
    if (idx.back().size() == n) p.f.push_back({idx.back(), {}});
    poly(std::move(p));
}

void Kit::lathe(const ON_3dPoint& c, const std::vector<V2>& profile, int n, double phase)
{
    latheAxis(c, ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0), profile, n, phase);
}

void Kit::latheAxis(const ON_3dPoint& c, const ON_3dVector& axis, const ON_3dVector& xdir, const std::vector<V2>& profile, int n, double phase)
{
    if (n <= 0) n = sides;
    n = std::max(3, n);
    std::vector<double> z;
    std::vector<Ring2> rings;
    for (const V2& q : profile) {
        z.push_back(q.y);
        rings.push_back(q.x <= 1e-12 ? Ring2{{0, 0}} : circle(q.x, n, phase));
    }
    stack(c, axis, xdir, z, rings);
}

void Kit::tube(const ON_3dPoint& a, const ON_3dPoint& b, double r, int n)
{
    const ON_3dVector d = b - a;
    const double l = d.Length();
    if (!(l > 0) || !(r > 0)) return;
    const ON_3dVector w = d / l;
    const ON_3dVector x = std::abs(w.z) < 0.9 ? ON_CrossProduct(ON_3dVector(0, 0, 1), w) : ON_CrossProduct(ON_3dVector(1, 0, 0), w);
    latheAxis(a, w, x, {{r, 0}, {r, l}}, n <= 0 ? std::max(4, sides / 2) : n, ON_PI / std::max(4, n <= 0 ? sides / 2 : n));
}

void Kit::sweep(const std::vector<ON_3dPoint>& path0, bool closed, const Ring2& section, const ON_3dVector& K0, bool right)
{
    const ON_3dVector K = unit(K0);
    // Corners that repeat a point are dropped; a closed path does not repeat its first point at the end.
    std::vector<ON_3dPoint> path;
    for (const ON_3dPoint& q : path0)
        if (path.empty() || q.DistanceTo(path.back()) > 1e-9) path.push_back(q);
    if (closed && path.size() > 2 && path.front().DistanceTo(path.back()) <= 1e-9) path.pop_back();
    const size_t n = path.size(), m = section.size();
    if (n < 2 || m < 3 || (closed && n < 3)) return;
    auto flat = [&](ON_3dVector d) { return unit(d - K * (d * K)); };
    auto side = [&](const ON_3dVector& d) { return right ? ON_CrossProduct(d, K) : ON_CrossProduct(K, d); };
    std::vector<ON_3dVector> mit(n);
    for (size_t i = 0; i < n; ++i) {
        const bool first = i == 0 && !closed, last = i + 1 == n && !closed;
        const ON_3dVector dIn = first ? flat(path[1] - path[0]) : flat(path[i] - path[(i + n - 1) % n]);
        const ON_3dVector dOut = last ? flat(path[i] - path[i - 1]) : flat(path[(i + 1) % n] - path[i]);
        const ON_3dVector n1 = side(dIn), n2 = side(dOut);
        const double c = 1 + n1 * n2;
        mit[i] = c > 0.05 ? (n1 + n2) / c : n2;
    }
    Poly p;
    std::vector<std::vector<int>> idx(n);
    for (size_t i = 0; i < n; ++i)
        for (const V2& s : section) idx[i].push_back(p.add(path[i] + mit[i] * s.x + K * s.y));
    const size_t segs = closed ? n : n - 1;
    for (size_t i = 0; i < segs; ++i) {
        const auto& a = idx[i];
        const auto& b = idx[(i + 1) % n];
        for (size_t s = 0; s < m; ++s) {
            const size_t t = (s + 1) % m;
            p.f.push_back({{a[s], a[t], b[t], b[s]}, {}});
        }
    }
    if (!closed) {
        std::vector<int> cap = idx.front();
        std::reverse(cap.begin(), cap.end());
        p.f.push_back({cap, {}});
        p.f.push_back({idx.back(), {}});
    }
    Poly q;
    q.p = p.p;  // the path is already local: poly() places it
    q.f = p.f;
    poly(std::move(q));
}

int Kit::solidCount() const
{
    int n = 0;
    for (const auto& [g, v] : solids_) n += int(v.size());
    for (const auto& [g, v] : breps_) n += int(v.size());
    return n;
}

int Kit::faceCount() const
{
    int n = 0;
    for (const auto& [g, v] : solids_)
        for (const Poly& p : v) n += int(p.f.size());
    for (const auto& [g, v] : breps_)
        for (const auto& b : v) n += b ? b->m_F.Count() : 0;
    return n;
}

void Kit::clear()
{
    solids_.clear();
    breps_.clear();
}

// ---------------------------------------------------------------- out

double signedVolume(const Poly& P)
{
    double v = 0;
    for (const Face& f : P.f) {
        if (f.outer.size() < 3) continue;
        const ON_3dVector nn = newell(P.p, f.outer);
        const double l = nn.Length();
        if (!(l > 0)) continue;
        double a = l / 2;
        for (const auto& h : f.holes)
            if (h.size() >= 3) a -= newell(P.p, h).Length() / 2;
        const ON_3dVector un = nn / l;
        v += (ON_3dVector(P.p[size_t(f.outer[0])]) * un) * a / 3;
    }
    return v;
}

void orient(Poly& p)
{
    if (signedVolume(p) >= 0) return;
    for (Face& f : p.f) {
        std::reverse(f.outer.begin(), f.outer.end());
        for (auto& h : f.holes) std::reverse(h.begin(), h.end());
    }
}

int appendPoly(ON_Brep& B, const Poly& P0)
{
    if (P0.p.empty()) return 0;
    ON_BoundingBox bb;
    for (const ON_3dPoint& q : P0.p) bb.Set(q, true);
    const double size = std::max(bb.Diagonal().Length(), 1e-9);
    const double eps = 1e-9 * size, flatTol = 1e-6 * size;
    // Points in the same place are one point (a section or an outline that repeats a point, a loft whose sections meet):
    // the faces round them then share their edges.
    Poly P;
    std::vector<int> remap(P0.p.size());
    {
        const double q = 1e-7 * size;
        std::map<std::array<long long, 3>, int> seen;
        for (size_t i = 0; i < P0.p.size(); ++i) {
            const ON_3dPoint& p = P0.p[i];
            const std::array<long long, 3> key = {std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q)};
            auto it = seen.find(key);
            if (it == seen.end()) it = seen.emplace(key, P.add(p)).first;
            remap[i] = it->second;
        }
        for (const Face& f : P0.f) {
            Face g;
            for (int i : f.outer) g.outer.push_back(remap[size_t(i)]);
            for (const auto& h : f.holes) {
                std::vector<int> hh;
                for (int i : h) hh.push_back(remap[size_t(i)]);
                g.holes.push_back(hh);
            }
            P.f.push_back(std::move(g));
        }
    }
    // The faces to make: flat ones as they are, others in triangles.
    std::vector<Face> faces;
    faces.reserve(P.f.size());
    for (const Face& f0 : P.f) {
        Face f;
        f.outer = tidyLoop(P.p, f0.outer, eps);
        if (f.outer.size() < 3) continue;
        for (const auto& h : f0.holes) {
            auto t = tidyLoop(P.p, h, eps);
            if (t.size() >= 3) f.holes.push_back(t);
        }
        const ON_3dVector nn = newell(P.p, f.outer);
        if (!(nn.Length() > eps * eps)) continue;
        const ON_3dVector un = unit(nn);
        bool flat = true;
        const ON_3dPoint& o = P.p[size_t(f.outer[0])];
        for (int i : f.outer) flat = flat && std::abs((P.p[size_t(i)] - o) * un) <= flatTol;
        for (const auto& h : f.holes)
            for (int i : h) flat = flat && std::abs((P.p[size_t(i)] - o) * un) <= flatTol;
        if (flat || !f.holes.empty()) {
            faces.push_back(std::move(f));
        } else {
            for (size_t i = 1; i + 1 < f.outer.size(); ++i) faces.push_back({{f.outer[0], f.outer[i], f.outer[i + 1]}, {}});
        }
    }
    int trims = 0;
    for (const Face& f : faces) {
        trims += int(f.outer.size());
        for (const auto& h : f.holes) trims += int(h.size());
    }
    roomFor(B.m_F, int(faces.size())), roomFor(B.m_S, int(faces.size())), roomFor(B.m_L, int(faces.size()) + 4);
    roomFor(B.m_E, trims), roomFor(B.m_C3, trims), roomFor(B.m_V, int(P.p.size()));
    roomFor(B.m_T, trims), roomFor(B.m_C2, trims);
    const int v0 = B.m_V.Count();
    for (const ON_3dPoint& q : P.p) B.NewVertex(q, 0.0);
    std::map<std::pair<int, int>, int> edgeOf;
    const int t0 = B.m_T.Count();
    for (const Face& f : faces) {
        const ON_3dVector un = unit(newell(P.p, f.outer));
        const ON_3dPoint o = P.p[size_t(f.outer[0])];
        ON_3dVector x;
        for (size_t i = 1; i < f.outer.size(); ++i) {
            x = P.p[size_t(f.outer[i])] - o;
            x = x - un * (x * un);
            if (x.Length() > eps) break;
        }
        x = unit(x);
        const ON_3dVector y = ON_CrossProduct(un, x);
        ON_Plane pl(o, x, y);
        auto uv = [&](int i) {
            const ON_3dVector d = P.p[size_t(i)] - o;
            return ON_2dPoint(d * x, d * y);
        };
        ON_BoundingBox pb;
        for (int i : f.outer) {
            const ON_2dPoint q = uv(i);
            pb.Set(ON_3dPoint(q.x, q.y, 0), true);
        }
        auto* ps = new ON_PlaneSurface(pl);
        ps->SetExtents(0, ON_Interval(pb.m_min.x, std::max(pb.m_max.x, pb.m_min.x + eps)), true);
        ps->SetExtents(1, ON_Interval(pb.m_min.y, std::max(pb.m_max.y, pb.m_min.y + eps)), true);
        const int si = B.AddSurface(ps);
        ON_BrepFace& face = B.NewFace(si);
        std::vector<std::vector<int>> loops{f.outer};
        for (auto h : f.holes) {
            double a = 0;
            for (size_t i = 0; i < h.size(); ++i) {
                const ON_2dPoint p0 = uv(h[i]), p1 = uv(h[(i + 1) % h.size()]);
                a += p0.x * p1.y - p1.x * p0.y;
            }
            if (a > 0) std::reverse(h.begin(), h.end());
            loops.push_back(h);
        }
        for (size_t L = 0; L < loops.size(); ++L) {
            ON_BrepLoop& loop = B.NewLoop(L == 0 ? ON_BrepLoop::outer : ON_BrepLoop::inner, face);
            ON_BoundingBox lb;
            const auto& lp = loops[L];
            for (size_t i = 0; i < lp.size(); ++i) {
                const int a = v0 + lp[i], b = v0 + lp[(i + 1) % lp.size()];
                const auto key = std::make_pair(std::min(a, b), std::max(a, b));
                auto it = edgeOf.find(key);
                if (it == edgeOf.end()) {
                    const int c3 = B.AddEdgeCurve(new ON_LineCurve(B.m_V[key.first].point, B.m_V[key.second].point));
                    it = edgeOf.emplace(key, B.NewEdge(B.m_V[key.first], B.m_V[key.second], c3, nullptr, 0.0).m_edge_index).first;
                }
                const int ei = it->second;
                const bool rev = B.m_E[ei].m_vi[0] != a;
                const ON_2dPoint pa = uv(lp[i]), pbb = uv(lp[(i + 1) % lp.size()]);
                const int c2 = B.AddTrimCurve(new ON_LineCurve(pa, pbb));
                ON_BrepTrim& tr = B.NewTrim(B.m_E[ei], rev, loop, c2);
                tr.m_tolerance[0] = tr.m_tolerance[1] = 0.0;
                tr.m_iso = ON_Surface::not_iso;
                tr.m_type = ON_BrepTrim::mated;
                lb.Set(ON_3dPoint(pa.x, pa.y, 0), true);
            }
            loop.m_pbox = lb;
        }
        B.SetTrimIsoFlags(face);
    }
    for (int ti = t0; ti < B.m_T.Count(); ++ti) {
        ON_BrepTrim& tr = B.m_T[ti];
        if (B.m_E[tr.m_ei].m_ti.Count() != 2) tr.m_type = ON_BrepTrim::boundary;
    }
    return int(faces.size());
}

void markFacets(ON_Brep& b)
{
    b.SetUserString(L"DNURBS.Facets", L"1");
    // The arrays grew by doubling while the faces went in: give the room back (a street of buildings keeps many of these).
    b.m_V.Shrink(), b.m_E.Shrink(), b.m_F.Shrink(), b.m_L.Shrink(), b.m_T.Shrink(), b.m_S.Shrink(), b.m_C2.Shrink(), b.m_C3.Shrink();
}

std::unique_ptr<ON_Brep> groupBrep(const Kit& k, const std::string& group)
{
    auto it = k.solids().find(group);
    if (it == k.solids().end() || it->second.empty()) return nullptr;
    auto b = std::make_unique<ON_Brep>();
    for (const Poly& p : it->second) appendPoly(*b, p);
    if (b->m_F.Count() == 0) return nullptr;
    markFacets(*b);
    return b;
}

}  // namespace dn::arch::kit
