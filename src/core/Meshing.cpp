// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include <atomic>
#include <thread>
#include "Meshing.h"
#include "core/Interrupt.h"
#include "core/FlatMeshRefine.h"  // card NPICK-2
#include "core/SubD.h"
#include "core/SubDView.h"
#include "core/Terrain.h"  // batch 15, terrain card
#include "core/CacheRegistry.h"  // card MEM1
#include "core/Interrupt.h"

#include <functional>
#include <set>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <chrono>
#include <cstdio>
#include <cstdlib>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <map>
#include <mutex>
#include <unordered_map>

namespace dn {

int DisplayMesh::quadCount() const
{
    return int(std::count_if(faces.begin(), faces.end(), [](const auto& f) { return f[2] != f[3]; }));
}

int DisplayMesh::triangleCount() const { return int(faces.size()) - quadCount(); }

double DisplayMesh::area() const
{
    double a = 0;
    for (const auto& f : faces) {
        const ON_3dPoint &p = vertices[f[0]], &q = vertices[f[1]], &r = vertices[f[2]], &t = vertices[f[3]];
        a += 0.5 * ON_CrossProduct(q - p, r - p).Length();
        if (f[2] != f[3]) a += 0.5 * ON_CrossProduct(r - p, t - p).Length();
    }
    return a;
}

namespace {

ON_3dVector frontNormal(const ON_Surface& s, double u, double v, bool rev)
{
    // On a side that collapses to a point (a cone's tip) the surface gives no reliable normal, sometimes the
    // opposite of the true one: take it from just inside, at the same place round the point.
    const ON_Interval domU = s.Domain(0), domV = s.Domain(1);
    const double fu = domU.NormalizedParameterAt(u), fv = domV.NormalizedParameterAt(v);
    const double edge = 1e-9, inside = 1e-6;
    if (fv <= edge && s.IsSingular(0)) v = domV.ParameterAt(inside);
    else if (fv >= 1 - edge && s.IsSingular(2)) v = domV.ParameterAt(1 - inside);
    if (fu <= edge && s.IsSingular(3)) u = domU.ParameterAt(inside);
    else if (fu >= 1 - edge && s.IsSingular(1)) u = domU.ParameterAt(1 - inside);
    ON_3dVector n = s.NormalAt(u, v);
    if (!n.IsValid() || n.Length() < 1e-12) {
        // At a pole the normal is not defined: take it from just inside the domain.
        const ON_Interval du = s.Domain(0), dv = s.Domain(1);
        n = s.NormalAt(du.ParameterAt(std::clamp(du.NormalizedParameterAt(u), 1e-6, 1 - 1e-6)),
                       dv.ParameterAt(std::clamp(dv.NormalizedParameterAt(v), 1e-6, 1 - 1e-6)));
    }
    n.Unitize();
    return rev ? -n : n;
}

// Parameters along one direction of a surface: per span at least `start` pieces, then split where
// a piece's middle is too far from its chord or the normal turns too much, checked along several
// lines across the other direction.
std::vector<double> gridParameters(const ON_Surface& s, int dir, const MeshSettings& set)
{
    const int spans = s.SpanCount(dir);
    std::vector<double> knots(size_t(std::max(spans, 0) + 1));
    if (spans < 1 || !s.GetSpanVector(dir, knots.data())) knots = {s.Domain(dir).Min(), s.Domain(dir).Max()};
    const int degree = s.Degree(dir);
    // Cells to start with in each span: a few spans of a curved surface start finer; a surface of many
    // small spans (e.g. a fitted one, 60 x 60 spans) starts at one per span and is refined below only
    // where it bends, so it does not get thousands of needless cells.
    const int start = degree <= 1 ? 1 : spans >= 16 ? 1 : spans >= 4 ? 2 : 4;
    std::vector<double> t;
    for (size_t k = 0; k + 1 < knots.size(); ++k)
        for (int i = 0; i < start; ++i) t.push_back(knots[k] + (knots[k + 1] - knots[k]) * i / start);
    t.push_back(knots.back());
    // Lines across the other direction to test on: its knots plus a few in between.
    const int other = 1 - dir;
    const int ospans = s.SpanCount(other);
    std::vector<double> oknots(size_t(std::max(ospans, 0) + 1));
    if (ospans < 1 || !s.GetSpanVector(other, oknots.data())) oknots = {s.Domain(other).Min(), s.Domain(other).Max()};
    std::vector<double> across;
    for (size_t k = 0; k + 1 < oknots.size(); ++k)
        for (int i = 0; i < 3; ++i) across.push_back(oknots[k] + (oknots[k + 1] - oknots[k]) * i / 3.0);
    across.push_back(oknots.back());
    // A line on a side that has shrunk to a point (a pole, a cone's tip): its points coincide, and
    // its normals may differ all round however fine the cells (a tip), so it is not tested for turning.
    const int lowSide = other == 0 ? 3 : 0, highSide = other == 0 ? 1 : 2;
    const bool lowPoint = s.IsSingular(lowSide), highPoint = s.IsSingular(highSide);
    auto onPoint = [&](double c) {
        return (lowPoint && c <= oknots.front()) || (highPoint && c >= oknots.back());
    };
    auto at =[&](double a, double c) { return dir == 0 ? s.PointAt(a, c) : s.PointAt(c, a); };
    // Next to a side of this direction that has shrunk to a point the normal is only rounding noise
    // (the surface hardly moves across): read it a fixed small way off, not ever closer as cells shrink.
    const ON_Interval dom = s.Domain(dir);
    const double off = 1e-4 * dom.Length();
    const bool lowTip = s.IsSingular(dir == 0 ? 3 : 0), highTip = s.IsSingular(dir == 0 ? 1 : 2);
    auto nrm = [&](double a, double c) {
        if (lowTip) a = std::max(a, dom.Min() + off);
        if (highTip) a = std::min(a, dom.Max() - off);
        ON_3dVector n = dir == 0 ? s.NormalAt(a, c) : s.NormalAt(c, a);
        n.Unitize();
        return n;
    };
    const double cosMax = std::cos(set.maxAngle * ON_PI / 180.0);
    const int cap = std::max(1, spans) * set.maxPerSpan;
    bool changed = true;
    while (changed && int(t.size()) < cap) {
        changed = false;
        std::vector<double> next = {t[0]};
        for (size_t i = 1; i < t.size(); ++i) {
            const double a = t[i - 1], b = t[i], m = 0.5 * (a + b);
            bool split = false;
            for (double c : across) {
                const ON_3dPoint pa = at(a, c), pb = at(b, c), pm = at(m, c);
                // Card document_settings: cell side limits (a short side is not split further; a long one is split).
                if (set.minEdge > 0 && pa.DistanceTo(pb) < set.minEdge) continue;
                if (set.maxEdge > 0 && pa.DistanceTo(pb) > set.maxEdge) split = true;
                if (pm.DistanceTo(0.5 * (pa + pb)) > set.maxDeviation) split = true;
                // Normals from just inside the cell: exactly on a crease (a knot where the surface bends)
                // the normal may come from the neighbouring span and look like a sharp turn forever.
                if (onPoint(c)) continue;
                // A cell already smaller than the deviation allowed is not split for turning: where a surface folds
                // over itself (pulled sideways by SoftEditSrf) the normal turns right round however small the cells,
                // and splitting on would go on to the cap along every line (minutes).
                if (pa.DistanceTo(pb) < set.maxDeviation) continue;
                const double in = 1e-7 * (b - a);
                const ON_3dVector na = nrm(a + in, c), nb = nrm(b - in, c);
                if (na.Length() > 0.5 && nb.Length() > 0.5 && na * nb < cosMax) split = true;
                if (split) break;
            }
            if (split && int(t.size() + next.size()) < cap) {
                next.push_back(m);
                changed = true;
            }
            next.push_back(b);
        }
        t = std::move(next);
    }
    return t;
}

// The knots of a direction where the surface bends sharply somewhere along them (the two sides have different normals).
std::vector<double> creaseKnots(const ON_Surface& s, int dir)
{
    std::vector<double> out;
    const int spans = s.SpanCount(dir);
    if (spans < 2) return out;
    std::vector<double> knots(static_cast<size_t>(spans + 1));
    if (!s.GetSpanVector(dir, knots.data())) return out;
    const ON_Interval d = s.Domain(dir), o = s.Domain(1 - dir);
    const double e = 1e-7 * d.Length();
    for (int k = 1; k < spans; ++k) {
        const double t = knots[size_t(k)];
        for (int i = 0; i <= 32; ++i) {
            const double c = o.ParameterAt((i + 0.5) / 33.0);
            ON_3dVector a = dir == 0 ? s.NormalAt(t - e, c) : s.NormalAt(c, t - e);
            ON_3dVector b = dir == 0 ? s.NormalAt(t + e, c) : s.NormalAt(c, t + e);
            if (a.Unitize() && b.Unitize() && a * b < std::cos(ON_PI / 180)) {
                out.push_back(t);
                break;
            }
        }
    }
    return out;
}

void meshUntrimmed(const ON_BrepFace& f, const MeshSettings& set, DisplayMesh& out)
{
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return;
    const std::vector<double> us = gridParameters(*s, 0, set), vs = gridParameters(*s, 1, set);
    const int nu = int(us.size()), nv = int(vs.size());
    const ON_Interval du = s->Domain(0), dv = s->Domain(1);
    const double eu = 1e-7 * du.Length(), ev = 1e-7 * dv.Length();
    // Grid lines on a crease (where the surface bends sharply, e.g. a lofted rectangle's corners) get
    // separate points for each side, each with its own side's normal, so the shading stays sharp.
    auto creaseAt = [&](int dir, double t) {
        const ON_Interval d = dir == 0 ? du : dv;
        const double e = dir == 0 ? eu : ev;
        if (t <= d.Min() + e || t >= d.Max() - e) return false;
        const ON_Interval o = dir == 0 ? dv : du;
        for (double f2 : {0.25, 0.5, 0.75}) {
            const double c = o.ParameterAt(f2);
            ON_3dVector a = dir == 0 ? s->NormalAt(t - e, c) : s->NormalAt(c, t - e);
            ON_3dVector b = dir == 0 ? s->NormalAt(t + e, c) : s->NormalAt(c, t + e);
            if (a.Unitize() && b.Unitize() && a * b < std::cos(ON_PI / 180)) return true;
        }
        return false;
    };
    std::vector<bool> cu(static_cast<size_t>(nu)), cv(static_cast<size_t>(nv));
    for (int i = 0; i < nu; ++i) cu[size_t(i)] = creaseAt(0, us[size_t(i)]);
    for (int j = 0; j < nv; ++j) cv[size_t(j)] = creaseAt(1, vs[size_t(j)]);
    // A point of the grid as seen from one side (-1 / +1) in each direction (0: not on a crease).
    std::map<std::tuple<int, int, int, int>, int> made;
    auto id = [&](int i, int j, int su, int sv) {
        if (!cu[size_t(i)]) su = 0;
        if (!cv[size_t(j)]) sv = 0;
        const auto key = std::make_tuple(i, j, su, sv);
        auto it = made.find(key);
        if (it != made.end()) return it->second;
        const double u = us[size_t(i)], v = vs[size_t(j)];
        const int n = int(out.vertices.size());
        out.vertices.push_back(s->PointAt(u, v));
        out.normals.push_back(frontNormal(*s, std::clamp(u + su * eu, du.Min(), du.Max()),
                                          std::clamp(v + sv * ev, dv.Min(), dv.Max()), f.m_bRev));
        made[key] = n;
        return n;
    };
    const double tiny = 1e-12;
    for (int j = 0; j + 1 < nv; ++j)
        for (int i = 0; i + 1 < nu; ++i) {
            // Counterclockwise in (u, v): the surface's own normal side. Each corner seen from inside the cell.
            int q[4] = {id(i, j, 1, 1), id(i + 1, j, -1, 1), id(i + 1, j + 1, -1, -1), id(i, j + 1, 1, -1)};
            if (f.m_bRev) std::swap(q[1], q[3]);
            // A corner shared with its neighbour (a pole): drop it, leaving a triangle.
            std::vector<int> c;
            for (int k = 0; k < 4; ++k)
                if (c.empty() || out.vertices[c.back()].DistanceTo(out.vertices[q[k]]) > tiny) c.push_back(q[k]);
            if (c.size() > 1 && out.vertices[c.front()].DistanceTo(out.vertices[c.back()]) <= tiny) c.pop_back();
            if (c.size() == 4) out.faces.push_back({c[0], c[1], c[2], c[3]});
            else if (c.size() == 3) out.faces.push_back({c[0], c[1], c[2], c[2]});
        }
}

double cross2(const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

bool inTriangle(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c)
{
    const double d1 = cross2(a, b, p), d2 = cross2(b, c, p), d3 = cross2(c, a, p);
    const bool neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0;
    return !(neg && pos);
}

// Ear clipping of a simple polygon (counterclockwise); returns index triples into `poly`.
std::vector<std::array<int, 3>> earClip(const std::vector<ON_2dPoint>& poly)
{
    std::vector<int> idx(poly.size());
    for (size_t i = 0; i < poly.size(); ++i) idx[i] = int(i);
    std::vector<std::array<int, 3>> tris;
    // Card 77L (the same mass in metres meshed open, in millimetres closed): the area left, so an ear is not taken when it
    // leaves only points in a line (a straight side's own points, which no ear covers: the mesh was open there).
    double total = 0;
    for (size_t i = 0; i < poly.size(); ++i) total += cross2(poly[0], poly[i], poly[(i + 1) % poly.size()]);
    double left = total;
    int guard = 0;
    struct Blocked {
        int a = -1, c = -1, by = -1;
    };
    std::vector<Blocked> blocked(poly.size());
    std::vector<char> gone(poly.size(), 0);
    while (idx.size() > 3 && guard++ < 100000) {
        bool clipped = false;
        const size_t n = idx.size();
        // Card NPICK-2: first only ears that are not flat relative to their sides (points evenly along a straight side
        // are in line up to rounding, and clipping them gave triangles of no area); if none, any ear as before.
        for (int pass = 0; pass < 2 && !clipped; ++pass)
            for (size_t k = 0; k < n; ++k) {
                const int a = idx[(k + n - 1) % n], b = idx[k], c = idx[(k + 1) % n];
                const double flat = pass ? 1e-18 : std::max(1e-18, 1e-6 * poly[a].DistanceTo(poly[b]) * poly[b].DistanceTo(poly[c]));
                if (cross2(poly[a], poly[b], poly[c]) <= flat) continue;  // reflex or flat: not an ear
                if (!pass && left - cross2(poly[a], poly[b], poly[c]) <= 1e-9 * total) continue;  // the rest would be flat
                // Still blocked by the point that blocked this same corner before, as long as that one is left.
                const Blocked& was = blocked[size_t(b)];
                if (was.by >= 0 && was.a == a && was.c == c && !gone[size_t(was.by)]) continue;
                bool empty = true;
                const double x0 = std::min({poly[a].x, poly[b].x, poly[c].x}), x1 = std::max({poly[a].x, poly[b].x, poly[c].x});
                const double y0 = std::min({poly[a].y, poly[b].y, poly[c].y}), y1 = std::max({poly[a].y, poly[b].y, poly[c].y});
                const double room = 1e-9 * (x1 - x0 + y1 - y0);
                for (int o : idx)
                    if (poly[o].x >= x0 - room && poly[o].x <= x1 + room && poly[o].y >= y0 - room && poly[o].y <= y1 + room && o != a && o != b && o != c && poly[o] != poly[a] && poly[o] != poly[b] && poly[o] != poly[c] &&
                        inTriangle(poly[o], poly[a], poly[b], poly[c])) {
                        empty = false;
                        blocked[size_t(b)] = {a, c, o};
                        break;
                    }
                if (!empty) continue;
                tris.push_back({a, b, c});
                gone[size_t(b)] = 1;
                left -= cross2(poly[a], poly[b], poly[c]);
                idx.erase(idx.begin() + long(k));
                clipped = true;
                break;
            }
        if (!clipped) break;  // degenerate polygon: stop rather than loop
    }
    // What is left all in a line (several points, no area): faces without area, so every side still has its face.
    if (idx.size() == 3 || (idx.size() > 3 && std::abs(left) <= 1e-9 * total))
        for (size_t k = 1; k + 1 < idx.size(); ++k) tris.push_back({idx[0], idx[k], idx[k + 1]});
    return tris;
}

// The loop's boundary in the face's (u, v), sampled along each trim finely enough in 3D.
std::vector<ON_2dPoint> sampleLoop(const ON_Surface& s, const ON_BrepLoop& loop, const MeshSettings& set)
{
    std::vector<ON_2dPoint> poly;
    for (int ti = 0; ti < loop.TrimCount(); ++ti) {
        const ON_BrepTrim* t = loop.Trim(ti);
        if (!t) continue;
        const ON_Interval d = t->Domain();
        // Pieces so the boundary stays within the deviation of the true edge: double until every
        // piece's middle is close enough to its chord (straight edges stay one piece).
        auto on = [&](double tp) { return s.PointAt(t->PointAt(tp).x, t->PointAt(tp).y); };
        int n = 1;
        for (bool ok = false; !ok && n < 8192;) {
            ok = true;
            for (int i = 0; i < n && ok; ++i) {
                const double a = d.ParameterAt(double(i) / n), c = d.ParameterAt(double(i + 1) / n);
                if (on(0.5 * (a + c)).DistanceTo(0.5 * (on(a) + on(c))) > set.maxDeviation) ok = false;
            }
            if (!ok) n *= 2;
        }
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint p = t->PointAt(d.ParameterAt(double(i) / n));
            poly.push_back(ON_2dPoint(p.x, p.y));
        }
    }
    return poly;
}

double signedArea2(const std::vector<ON_2dPoint>& poly)
{
    double a = 0;
    for (size_t i = 0; i < poly.size(); ++i) a += cross2(ON_2dPoint(0, 0), poly[i], poly[(i + 1) % poly.size()]);
    return a;
}

bool properCross(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d)
{
    const double d1 = cross2(c, d, a), d2 = cross2(c, d, b), d3 = cross2(a, b, c), d4 = cross2(a, b, d);
    return ((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0));
}

// Joins the holes (clockwise) into the outer polygon (counterclockwise) by a two-way cut from each
// hole to a vertex it can see, giving one polygon that ear clipping can handle. Holes are taken
// right to left so earlier cuts never block later ones.
std::vector<ON_2dPoint> bridgeHoles(std::vector<ON_2dPoint> outer, std::vector<std::vector<ON_2dPoint>> holes)
{
    auto rightmost = [](const std::vector<ON_2dPoint>& h) {
        size_t m = 0;
        for (size_t i = 1; i < h.size(); ++i)
            if (h[i].x > h[m].x) m = i;
        return m;
    };
    std::sort(holes.begin(), holes.end(), [&](const auto& a, const auto& b) { return a[rightmost(a)].x > b[rightmost(b)].x; });
    for (size_t hi = 0; hi < holes.size(); ++hi) {
        const auto& h = holes[hi];
        const size_t m = rightmost(h);
        const ON_2dPoint M = h[m];
        auto blocked = [&](const ON_2dPoint& P) {
            auto hits = [&](const std::vector<ON_2dPoint>& poly) {
                for (size_t i = 0; i < poly.size(); ++i)
                    if (properCross(M, P, poly[i], poly[(i + 1) % poly.size()])) return true;
                return false;
            };
            if (hits(outer)) return true;
            for (size_t k = hi; k < holes.size(); ++k)
                if (hits(holes[k])) return true;
            // Running exactly through a corner of a hole (squares in line, MeshPolyline) is not a clear cut either.
            const ON_2dVector d = P - M;
            const double len2 = d * d;
            for (size_t k = hi; k < holes.size(); ++k)
                for (const ON_2dPoint& q : holes[k]) {
                    if (q == M || q == P || !(len2 > 0)) continue;
                    const double t = ((q - M) * d) / len2;
                    if (t > 0 && t < 1 && q.DistanceTo(M + t * d) <= 1e-9 * std::sqrt(len2)) return true;
                }
            return false;
        };
        // The nearest outer vertex that M can see (and that is not reached through the hole itself).
        // Nearest first, stopping at the first in sight: a field of tracery has hundreds of holes and thousands of corners.
        size_t best = outer.size();
        std::vector<std::pair<double, size_t>> near(outer.size());
        for (size_t i = 0; i < outer.size(); ++i) near[i] = {M.DistanceTo(outer[i]), i};
        std::make_heap(near.begin(), near.end(), std::greater<>());
        for (auto end = near.end(); end != near.begin() && best == outer.size(); --end) {
            std::pop_heap(near.begin(), end, std::greater<>());
            const size_t i = (end - 1)->second;
            if (!blocked(outer[i])) best = i;
        }
        if (best == outer.size()) continue;  // no clear cut (should not happen): the hole is dropped
        std::vector<ON_2dPoint> merged(outer.begin(), outer.begin() + long(best) + 1);
        for (size_t k = 0; k <= h.size(); ++k) merged.push_back(h[(m + k) % h.size()]);
        merged.push_back(outer[best]);
        merged.insert(merged.end(), outer.begin() + long(best) + 1, outer.end());
        outer = std::move(merged);
    }
    return outer;
}

// Card NPICK-2: the lattice of N-G2 (refineFlat) is now refineEven (FlatMeshRefine.h), which also evens the triangles.

std::vector<std::array<int, 3>> constrainedPlanar(const std::vector<std::vector<ON_2dPoint>>& loops, std::vector<ON_2dPoint>& pts, bool split = true);

// Card 47E: whether ear clipping covered the face: the triangles all turn the right way, and their area is the outer
// loop's less the holes'. A face whose holes bridge badly (a bridge reaching a duplicated corner through the wrong
// side, or running along another bridge: many holes in a symmetric pattern) or whose clipping stops early (cusps where
// two boundary arcs touch) fails this and is triangulated again without bridges.
bool clipCovers(const std::vector<ON_2dPoint>& work, const std::vector<std::array<int, 3>>& tris, double expectedArea2)
{
    if (!(expectedArea2 > 0)) return true;
    double sum = 0;
    for (const auto& t : tris) {
        const double a = cross2(work[size_t(t[0])], work[size_t(t[1])], work[size_t(t[2])]);
        if (a < -1e-12 * expectedArea2) return false;
        sum += a;
    }
    return std::fabs(sum - expectedArea2) <= 1e-6 * expectedArea2;
}

void meshPlanarTrimmed(const ON_BrepFace& f, const MeshSettings& set, DisplayMesh& out)
{
    const ON_Surface* s = f.SurfaceOf();
    const ON_BrepLoop* outerLoop = f.OuterLoop();
    if (!s || !outerLoop) return;
    ON_Plane plane;
    if (!s->IsPlanar(&plane, 1e-9)) return;
    std::vector<ON_2dPoint> outer = sampleLoop(*s, *outerLoop, set);
    if (outer.size() < 3) return;
    const bool ccw = signedArea2(outer) > 0;
    // Work in a frame where the outer loop runs counterclockwise (flip v if it does not).
    auto flip = [&](std::vector<ON_2dPoint>& poly) {
        if (!ccw)
            for (auto& p : poly) p.y = -p.y;
    };
    flip(outer);
    std::vector<std::vector<ON_2dPoint>> holes;
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* l = f.Loop(li);
        if (!l || l == outerLoop) continue;
        auto h = sampleLoop(*s, *l, set);
        if (h.size() < 3) continue;
        flip(h);
        if (signedArea2(h) > 0) std::reverse(h.begin(), h.end());
        holes.push_back(std::move(h));
    }
    std::vector<ON_2dPoint> work = holes.empty() ? outer : bridgeHoles(outer, holes);
    auto tris = earClip(work);
    double expected = signedArea2(outer);
    for (const auto& h : holes) expected += signedArea2(h);  // holes run clockwise
    if (!clipCovers(work, tris, expected)) {
        std::vector<std::vector<ON_2dPoint>> loops{outer};
        loops.insert(loops.end(), holes.begin(), holes.end());
        std::vector<ON_2dPoint> pts;
        auto again = constrainedPlanar(loops, pts);
        double got = 0;
        for (const auto& t : again) got += cross2(pts[size_t(t[0])], pts[size_t(t[1])], pts[size_t(t[2])]);
        double had = 0;
        for (const auto& t : tris) had += cross2(work[size_t(t[0])], work[size_t(t[1])], work[size_t(t[2])]);
        if (!again.empty() && std::fabs(got - expected) < std::fabs(had - expected)) {
            work = std::move(pts);
            tris = std::move(again);
        }
    }
    if (!ccw)
        for (auto& p : work) p.y = -p.y;
    const int base = int(out.vertices.size());
    for (const ON_2dPoint& uv : work) {
        out.vertices.push_back(s->PointAt(uv.x, uv.y));
        out.normals.push_back(frontNormal(*s, uv.x, uv.y, f.m_bRev));
    }
    // Counterclockwise in (u, v) faces the surface normal; the flipped frame turns triangles round.
    for (const auto& t : tris) {
        int a = base + t[0], c1 = base + t[1], c2 = base + t[2];
        if (f.m_bRev != !ccw) std::swap(c1, c2);
        out.faces.push_back({a, c1, c2, c2});
    }
}

// ---- trimmed curved faces: a Delaunay triangulation in (u, v), stretched to the surface's own scale,
// of boundary points and grid points inside, with the boundary's segments recovered as edges.

struct Delaunay {
    struct Tri {
        int v[3];
        double cx, cy, r2;
        bool alive;
    };
    std::vector<ON_2dPoint> pts;
    std::vector<Tri> tris;

    // Finding things near a point quickly: a grid over the box being meshed. Each cell lists the
    // triangles whose circumcircle's box covers it (triangles with very large circles are on `big`,
    // checked for every point) and the points in it. Each point lists its triangles.
    ON_2dPoint g0;
    double cell = 1;
    int nx = 1, ny = 1;
    std::vector<std::vector<int>> cellTris, cellPts;
    std::vector<int> big;
    std::vector<std::vector<int>> pointTris;
    std::vector<int> seen;  // per triangle: the insertion that last looked at it
    int stamp = 0;
    // Card N-G1 (docs/commands/node_editor_gh.md): a face whose loop doubles back on itself with points on top of each
    // other (a zero-area sliver a Surface Split once made) gives triangles of no area whose circles hold everything; each
    // new point then took in and remade all of them, and 94 points made 4 million triangles (DNURBS past 2 GB in the
    // preview, on the window's thread). A triangulation makes about 8 triangles a point (dead ones included); past
    // 100,000 + 200 a point it gives up (`overflow`): no more points go in, and the face is left out.
    bool overflow = false;
    // Coarser grids for the triangles too large for the cells above.
    struct Coarse {
        int shift = 3, ny = 1;  // 8, 64 and 512 cells together
        std::vector<std::vector<int>> tris;
    };
    static constexpr int kLevels = 3;
    std::array<Coarse, kLevels> coarse;
    std::vector<int> larger;  // insert's own
    void makeCoarse()
    {
        for (int l = 0; l < kLevels; ++l) {
            Coarse& L = coarse[size_t(l)];
            L.shift = 3 * (l + 1), L.ny = ((ny - 1) >> L.shift) + 1;
            L.tris.assign(size_t((((nx - 1) >> L.shift) + 1) * L.ny), {});
        }
    }

    int cx(double x) const { return int(std::clamp(std::floor((x - g0.x) / cell), 0.0, double(nx - 1))); }
    int cy(double y) const { return int(std::clamp(std::floor((y - g0.y) / cell), 0.0, double(ny - 1))); }

    void circum(Tri& t) const
    {
        const ON_2dPoint &a = pts[size_t(t.v[0])], &b = pts[size_t(t.v[1])], &c = pts[size_t(t.v[2])];
        const double d = 2 * (a.x * (b.y - c.y) + b.x * (c.y - a.y) + c.x * (a.y - b.y));
        if (std::abs(d) < 1e-300) {
            t.cx = t.cy = 0;
            t.r2 = 1e300;
            return;
        }
        const double a2 = a.x * a.x + a.y * a.y, b2 = b.x * b.x + b.y * b.y, c2 = c.x * c.x + c.y * c.y;
        t.cx = (a2 * (b.y - c.y) + b2 * (c.y - a.y) + c2 * (a.y - b.y)) / d;
        t.cy = (a2 * (c.x - b.x) + b2 * (a.x - c.x) + c2 * (b.x - a.x)) / d;
        t.r2 = (a.x - t.cx) * (a.x - t.cx) + (a.y - t.cy) * (a.y - t.cy);
    }
    void add(int a, int b, int c)
    {
        // Counterclockwise.
        const ON_2dPoint &pa = pts[size_t(a)], &pb = pts[size_t(b)], &pc = pts[size_t(c)];
        if ((pb.x - pa.x) * (pc.y - pa.y) - (pb.y - pa.y) * (pc.x - pa.x) < 0) std::swap(b, c);
        Tri t{{a, b, c}, 0, 0, 0, true};
        circum(t);
        const int id = int(tris.size());
        tris.push_back(t);
        seen.push_back(0);
        for (int v : t.v) pointTris[size_t(v)].push_back(id);
        const double r = std::sqrt(t.r2);
        const double x0 = t.cx - r, x1 = t.cx + r, y0 = t.cy - r, y1 = t.cy + r;
        const bool outside = !(r < 1e290) || x0 < g0.x || y0 < g0.y || x1 > g0.x + nx * cell || y1 > g0.y + ny * cell;
        const int i0 = cx(x0), i1 = cx(x1), j0 = cy(y0), j1 = cy(y1);
        if (outside || (i1 - i0 + 1) * (j1 - j0 + 1) > 64) {
            // Too large for the grid: in the first coarser one it takes few cells of (a circle past the box is clamped to
            // it, as the points are), else looked at for every point. One list of all of them made a face of 300,000 points
            // take minutes: 30,000 looked at for each point.
            for (int l = 0; l < kLevels && r < 1e290; ++l) {
                Coarse& L = coarse[size_t(l)];
                const int a0 = i0 >> L.shift, a1 = i1 >> L.shift, b0 = j0 >> L.shift, b1 = j1 >> L.shift;
                if ((a1 - a0 + 1) * (b1 - b0 + 1) > 16) continue;
                for (int i = a0; i <= a1; ++i)
                    for (int j = b0; j <= b1; ++j) L.tris[size_t(i * L.ny + j)].push_back(id);
                return;
            }
            big.push_back(id);
            return;
        }
        for (int i = i0; i <= i1; ++i)
            for (int j = j0; j <= j1; ++j) cellTris[size_t(i * ny + j)].push_back(id);
    }
    // Starts with a triangle holding everything in the box; `spacing` is about how far apart the
    // points will be.
    void begin(const ON_2dPoint& lo, const ON_2dPoint& hi, double spacing = 1)
    {
        g0 = lo;
        const double wx = std::max(hi.x - lo.x, 1e-9), wy = std::max(hi.y - lo.y, 1e-9);
        cell = std::max({2 * spacing, wx / 512, wy / 512});
        nx = int(std::ceil(wx / cell)) + 1;
        ny = int(std::ceil(wy / cell)) + 1;
        cellTris.assign(size_t(nx * ny), {});
        cellPts.assign(size_t(nx * ny), {});
        makeCoarse();
        const double w = std::max(hi.x - lo.x, hi.y - lo.y) + 1;
        const double mx = 0.5 * (lo.x + hi.x), my = 0.5 * (lo.y + hi.y);
        pts = {ON_2dPoint(mx - 20 * w, my - 10 * w), ON_2dPoint(mx + 20 * w, my - 10 * w), ON_2dPoint(mx, my + 20 * w)};
        pointTris.assign(3, {});
        add(0, 1, 2);
        overflow = false;
    }
    int insert(const ON_2dPoint& p)
    {
        if (overflow) return 0;
        if (tris.size() > 100000 + 200 * pts.size()) {
            overflow = true;
            return 0;
        }
        const int pi = cx(p.x), pj = cy(p.y);
        for (int i = std::max(0, pi - 1); i <= std::min(nx - 1, pi + 1); ++i)
            for (int j = std::max(0, pj - 1); j <= std::min(ny - 1, pj + 1); ++j)
                for (int k : cellPts[size_t(i * ny + j)])
                    if (std::abs(pts[size_t(k)].x - p.x) + std::abs(pts[size_t(k)].y - p.y) < 1e-12) return k;
        pts.push_back(p);
        pointTris.push_back({});
        const int id = int(pts.size()) - 1;
        cellPts[size_t(pi * ny + pj)].push_back(id);
        ++stamp;
        std::vector<std::pair<int, int>> edges;
        auto test = [&](int ti) {
            if (seen[size_t(ti)] == stamp) return;
            seen[size_t(ti)] = stamp;
            Tri& t = tris[size_t(ti)];
            if (!t.alive) return;
            const double dx = p.x - t.cx, dy = p.y - t.cy;
            if (dx * dx + dy * dy >= t.r2) return;
            t.alive = false;
            for (int k = 0; k < 3; ++k) edges.push_back({t.v[k], t.v[(k + 1) % 3]});
        };
        auto& here = cellTris[size_t(pi * ny + pj)];
        for (size_t k = 0; k < here.size(); ++k) test(here[k]);
        // The larger ones in the order they were made, whatever list they are in: the triangles come out in the same order.
        auto forgetDead = [&](std::vector<int>& list) {
            list.erase(std::remove_if(list.begin(), list.end(), [&](int t) { return !tris[size_t(t)].alive; }), list.end());
        };
        larger.clear();
        for (Coarse& L : coarse) {
            auto& list = L.tris[size_t((pi >> L.shift) * L.ny + (pj >> L.shift))];
            forgetDead(list);
            larger.insert(larger.end(), list.begin(), list.end());
        }
        larger.insert(larger.end(), big.begin(), big.end());
        std::sort(larger.begin(), larger.end());
        for (int t : larger) test(t);
        // Forget dead triangles in the lists just walked.
        here.erase(std::remove_if(here.begin(), here.end(), [&](int t) { return !tris[size_t(t)].alive; }), here.end());
        big.erase(std::remove_if(big.begin(), big.end(), [&](int t) { return !tris[size_t(t)].alive; }), big.end());
        // The cavity's outline: edges seen once (an edge between two removed triangles is seen both
        // ways). By hash: a cavity can be large (points in a row along a straight boundary).
        if (edges.size() <= 24) {
            for (size_t i = 0; i < edges.size(); ++i) {
                bool twice = false;
                for (size_t j = 0; j < edges.size(); ++j)
                    if (i != j && edges[i].first == edges[j].second && edges[i].second == edges[j].first) {
                        twice = true;
                        break;
                    }
                if (!twice) add(edges[i].first, edges[i].second, id);
            }
        } else {
            std::unordered_set<uint64_t> seenEdge;
            auto key = [](int a, int b) { return (uint64_t(uint32_t(a)) << 32) | uint32_t(b); };
            for (const auto& e : edges) seenEdge.insert(key(e.first, e.second));
            for (const auto& e : edges)
                if (!seenEdge.count(key(e.second, e.first))) add(e.first, e.second, id);
        }
        return id;
    }
    // Makes a-b an edge by flipping the edges crossing it (no point added); false if it cannot.
    bool recoverByFlips(int a, int b)
    {
        auto orient = [&](int p, int q, int r) {
            const ON_2dPoint &P = pts[size_t(p)], &Q = pts[size_t(q)], &R = pts[size_t(r)];
            return (Q.x - P.x) * (R.y - P.y) - (Q.y - P.y) * (R.x - P.x);
        };
        auto crosses = [&](int p, int q, int r, int s) {  // segments p-q and r-s cross properly
            const double d1 = orient(p, q, r), d2 = orient(p, q, s), d3 = orient(r, s, p), d4 = orient(r, s, q);
            return ((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0));
        };
        // Card FORMFIX: a pair of points flipped away again and again is a cycle (near-collinear points on a long thin
        // trimmed face of a merged surface: 20000 rounds an edge, each looking at every triangle near it, and the style
        // measure after ross-lovegrove on the vessel ran past 10 minutes): given up, as when no flip helps.
        std::map<std::pair<int, int>, int> flippedAway;
        for (int iter = 0; iter < 20000; ++iter) {
            if (hasEdge(a, b)) return true;
            bool flipped = false;
            const ON_2dPoint &A = pts[size_t(a)], &B = pts[size_t(b)];
            const double x0 = std::min(A.x, B.x), x1 = std::max(A.x, B.x), y0 = std::min(A.y, B.y), y1 = std::max(A.y, B.y);
            // Triangles near the segment: those listed in the cells its box covers, and the big ones.
            std::vector<int> near;
            for (int i = cx(x0); i <= cx(x1); ++i)
                for (int j = cy(y0); j <= cy(y1); ++j)
                    for (int t : cellTris[size_t(i * ny + j)]) near.push_back(t);
            for (const Coarse& L : coarse)
                for (int i = cx(x0) >> L.shift; i <= cx(x1) >> L.shift; ++i)
                    for (int j = cy(y0) >> L.shift; j <= cy(y1) >> L.shift; ++j)
                        for (int t : L.tris[size_t(i * L.ny + j)]) near.push_back(t);
            near.insert(near.end(), big.begin(), big.end());
            for (int t : pointTris[size_t(a)]) near.push_back(t);
            std::sort(near.begin(), near.end());
            near.erase(std::unique(near.begin(), near.end()), near.end());
            for (size_t ni = 0; ni < near.size() && !flipped; ++ni) {
                const size_t ti = size_t(near[ni]);
                const Tri& t = tris[ti];
                if (!t.alive) continue;
                for (int k = 0; k < 3 && !flipped; ++k) {
                    const int c = t.v[k], d = t.v[(k + 1) % 3], x = t.v[(k + 2) % 3];
                    if (c == a || c == b || d == a || d == b) continue;
                    const ON_2dPoint &C2 = pts[size_t(c)], &D = pts[size_t(d)];
                    if (std::max(C2.x, D.x) < x0 || std::min(C2.x, D.x) > x1 || std::max(C2.y, D.y) < y0 || std::min(C2.y, D.y) > y1) continue;
                    if (!crosses(a, b, c, d)) continue;
                    // The triangle on the other side of c-d, and its corner y.
                    int other = -1, y = -1;
                    for (int tj : pointTris[size_t(c)]) {
                        if (tj == int(ti) || !tris[size_t(tj)].alive) continue;
                        const Tri& u = tris[size_t(tj)];
                        int hasD = -1;
                        for (int m = 0; m < 3; ++m)
                            if (u.v[m] == d) hasD = m;
                        if (hasD < 0) continue;
                        for (int m = 0; m < 3; ++m)
                            if (u.v[m] != c && u.v[m] != d) y = u.v[m];
                        other = tj;
                        break;
                    }
                    if (other < 0 || !crosses(x, y, c, d)) continue;  // not convex: try another edge
                    if (++flippedAway[{std::min(c, d), std::max(c, d)}] > 3) return false;
                    tris[ti].alive = false;
                    tris[size_t(other)].alive = false;
                    add(x, y, c);
                    add(y, x, d);
                    flipped = true;
                }
            }
            if (!flipped) return false;
        }
        return hasEdge(a, b);
    }
    bool hasEdge(int a, int b) const
    {
        for (int ti : pointTris[size_t(a)]) {
            const Tri& t = tris[size_t(ti)];
            if (!t.alive) continue;
            for (int k = 0; k < 3; ++k)
                if ((t.v[k] == a && t.v[(k + 1) % 3] == b) || (t.v[k] == b && t.v[(k + 1) % 3] == a)) return true;
        }
        return false;
    }
};

double toSegment(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const ON_2dVector d = b - a;
    const double l2 = d * d;
    const double t = l2 > 0 ? std::clamp(((p - a) * d) / l2, 0.0, 1.0) : 0.0;
    return p.DistanceTo(a + t * d);
}

// The trim loops' segments, found quickly by position: by row for "is this point inside" (a ray to
// the right crosses only segments spanning its row) and by cell for "is a segment this near".
struct LoopIndex {
    std::vector<std::pair<ON_2dPoint, ON_2dPoint>> segs;
    ON_2dPoint g0;
    double cs = 1;
    int nx = 1, ny = 1;
    std::vector<std::vector<int>> rows, cells;

    LoopIndex(const std::vector<std::vector<ON_2dPoint>>& loops, const ON_2dPoint& lo, const ON_2dPoint& hi, double margin)
    {
        g0 = lo - ON_2dVector(margin, margin);
        const double wx = hi.x - lo.x + 2 * margin, wy = hi.y - lo.y + 2 * margin;
        cs = std::max({2.0, wx / 256, wy / 256});
        nx = int(std::ceil(wx / cs)) + 1;
        ny = int(std::ceil(wy / cs)) + 1;
        rows.assign(size_t(ny), {});
        cells.assign(size_t(nx * ny), {});
        for (const auto& poly : loops)
            for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
                const int id = int(segs.size());
                segs.push_back({poly[j], poly[i]});
                const double y0 = std::min(poly[i].y, poly[j].y), y1 = std::max(poly[i].y, poly[j].y);
                for (int r = cy(y0); r <= cy(y1); ++r) rows[size_t(r)].push_back(id);
                const double x0 = std::min(poly[i].x, poly[j].x) - margin, x1 = std::max(poly[i].x, poly[j].x) + margin;
                for (int a = cx(x0); a <= cx(x1); ++a)
                    for (int b = cy(y0 - margin); b <= cy(y1 + margin); ++b) cells[size_t(a * ny + b)].push_back(id);
            }
    }
    int cx(double x) const { return std::clamp(int(std::floor((x - g0.x) / cs)), 0, nx - 1); }
    int cy(double y) const { return std::clamp(int(std::floor((y - g0.y) / cs)), 0, ny - 1); }
    bool inside(const ON_2dPoint& q) const
    {
        bool in = false;
        for (int id : rows[size_t(cy(q.y))]) {
            const ON_2dPoint &a = segs[size_t(id)].second, &b = segs[size_t(id)].first;  // the two ends, in the order the plain test used
            if ((a.y > q.y) != (b.y > q.y) && q.x < (b.x - a.x) * (q.y - a.y) / (b.y - a.y) + a.x) in = !in;
        }
        return in;
    }
    // Whether a segment lies closer than d (at most the margin given when built).
    bool near(const ON_2dPoint& q, double d) const
    {
        for (int id : cells[size_t(cx(q.x) * ny + cy(q.y))])
            if (toSegment(q, segs[size_t(id)].first, segs[size_t(id)].second) < d) return true;
        return false;
    }
};

// The order the points of a trimmed face go into the triangulation: a fixed scramble (rows of points in line would make
// many thin triangles on the way, which are slow to search), then, card 39C1 (39C item 5), in rounds of doubling size
// each sorted along a Z-order curve. Scrambled alone, a long thin band (a 300 mm slab's edge, 80 m round a tower:
// 1000 cells by 1) put its first points far apart along both sides, every one tearing up hundreds of long thin
// triangles, and the triangulation gave up (the face was left out of the mesh: a hole in the display, and volumes from
// the mesh wrong). In rounds each new point lands near earlier ones: small cavities, the same triangulation.
std::vector<int> insertionOrder(const std::vector<ON_2dPoint>& pts)
{
    std::vector<int> order(pts.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
    uint64_t seed = 0x9E3779B97F4A7C15ull;
    for (size_t i = order.size(); i > 1; --i) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        std::swap(order[i - 1], order[size_t((seed >> 33) % i)]);
    }
    if (pts.size() < 64) return order;
    ON_2dPoint lo(1e300, 1e300), hi(-1e300, -1e300);
    for (const auto& p : pts) lo.x = std::min(lo.x, p.x), lo.y = std::min(lo.y, p.y), hi.x = std::max(hi.x, p.x), hi.y = std::max(hi.y, p.y);
    // Z-order in square cells (the longer side's 65536th), so a long band runs along its length.
    const double side = std::max({hi.x - lo.x, hi.y - lo.y, 1e-300}) / 65535;
    auto spread = [](uint64_t v) {
        v &= 0xFFFF;
        v = (v | (v << 8)) & 0x00FF00FF;
        v = (v | (v << 4)) & 0x0F0F0F0F;
        v = (v | (v << 2)) & 0x33333333;
        v = (v | (v << 1)) & 0x55555555;
        return v;
    };
    std::vector<uint64_t> key(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) {
        const auto x = uint64_t(std::clamp((pts[i].x - lo.x) / side, 0.0, 65535.0));
        const auto y = uint64_t(std::clamp((pts[i].y - lo.y) / side, 0.0, 65535.0));
        key[i] = spread(x) | (spread(y) << 1);
    }
    for (size_t start = 0, size = 32; start < order.size(); start += size, size *= 2) {
        const size_t end = std::min(order.size(), start + size);
        std::sort(order.begin() + long(start), order.begin() + long(end), [&](int a, int b) { return key[size_t(a)] < key[size_t(b)]; });
    }
    return order;
}

void meshTrimmed(const ON_BrepFace& f, const MeshSettings& set, DisplayMesh& out)
{
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return;
    std::vector<std::vector<ON_2dPoint>> loops;
    ON_2dPoint lo(1e300, 1e300), hi(-1e300, -1e300);
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* l = f.Loop(li);
        if (!l) continue;
        auto poly = sampleLoop(*s, *l, set);
        if (poly.size() < 3) continue;
        for (const auto& p : poly) {
            lo.x = std::min(lo.x, p.x), lo.y = std::min(lo.y, p.y);
            hi.x = std::max(hi.x, p.x), hi.y = std::max(hi.y, p.y);
        }
        loops.push_back(std::move(poly));
    }
    if (loops.empty()) return;
    // Grid lines the untrimmed mesh would use, within the trimmed part.
    std::vector<double> us, vs;
    for (double u : gridParameters(*s, 0, set))
        if (u > lo.x && u < hi.x) us.push_back(u);
    for (double v : gridParameters(*s, 1, set))
        if (v > lo.y && v < hi.y) vs.push_back(v);
    // No more than set.maxGridPoints of them on one trimmed face: a small letter wrapped round a ring, its surface of
    // 166 x 148 spans, was given 9 million for a Boolean's fine mesh (minutes, gigabytes). Every second line left out
    // until they are fewer, the direction with more of them first.
    while (us.size() * vs.size() > set.maxGridPoints) {
        std::vector<double>& most = us.size() > vs.size() ? us : vs;
        size_t k = 0;
        for (size_t i = 0; i < most.size(); i += 2) most[k++] = most[i];
        most.resize(k);
    }
    // Stretch (u, v) so a typical grid cell is a unit square: the triangles then follow the cells, short
    // where the surface bends and long where it runs straight, like the untrimmed faces' quads.
    std::vector<double> ue{lo.x}, ve{lo.y};
    ue.insert(ue.end(), us.begin(), us.end());
    ue.push_back(hi.x);
    ve.insert(ve.end(), vs.begin(), vs.end());
    ve.push_back(hi.y);
    auto medianStep = [](const std::vector<double>& t) {
        std::vector<double> d;
        for (size_t i = 1; i < t.size(); ++i) d.push_back(t[i] - t[i - 1]);
        std::sort(d.begin(), d.end());
        return d.empty() ? 1.0 : d[d.size() / 2];
    };
    double su = 1 / medianStep(ue), sv = 1 / medianStep(ve);
    if (!std::isfinite(su) || su <= 0) su = 1;
    if (!std::isfinite(sv) || sv <= 0) sv = 1;
    auto X = [&](const ON_2dPoint& q) { return ON_2dPoint(q.x * su, q.y * sv); };
    auto U = [&](const ON_2dPoint& x) { return ON_2dPoint(x.x / su, x.y / sv); };
    const double h = 1.0;
    // The loops in the stretched (u, v), indexed; the margin covers the widest "clear of the boundary" asked.
    std::vector<std::vector<ON_2dPoint>> xloops;
    for (const auto& poly : loops) {
        xloops.emplace_back();
        for (const auto& q : poly) xloops.back().push_back(X(q));
    }
    double widest = 0;
    for (size_t i = 1; i < ue.size(); ++i) widest = std::max(widest, (ue[i] - ue[i - 1]) * su);
    for (size_t j = 1; j < ve.size(); ++j) widest = std::max(widest, (ve[j] - ve[j - 1]) * sv);
    const LoopIndex index(xloops, X(lo), X(hi), 0.5 * widest + 1e-9);
    Delaunay dt;
    dt.begin(X(lo), X(hi), h);
    // Boundary points, no farther apart than a cell; each loop's segments to be kept as edges (as
    // indices into `all` until inserted).
    std::vector<ON_2dPoint> all;
    std::vector<std::pair<int, int>> segs;
    for (const auto& poly : loops) {
        std::vector<int> ids;
        for (size_t i = 0; i < poly.size(); ++i) {
            const ON_2dPoint a = X(poly[i]), b = X(poly[(i + 1) % poly.size()]);
            const int n = std::max(1, int(std::ceil(a.DistanceTo(b) / h)));
            for (int k = 0; k < n; ++k) {
                ids.push_back(int(all.size()));
                all.push_back(a + (double(k) / n) * (b - a));
            }
        }
        for (size_t i = 0; i < ids.size(); ++i) segs.push_back({ids[i], ids[(i + 1) % ids.size()]});
    }
    // Grid points well inside (nudged a little so no four points lie exactly on one circle).
    for (size_t i = 0; i < us.size(); ++i)
        for (size_t j = 0; j < vs.size(); ++j) {
            // Clear of the boundary by half the cells around this point.
            const double cell = std::min({(ue[i + 1] - ue[i]) * su, (ue[i + 2] - ue[i + 1]) * su, (ve[j + 1] - ve[j]) * sv,
                                          (ve[j + 2] - ve[j + 1]) * sv});
            const ON_2dPoint q(us[i] + 1e-7 * (hi.x - lo.x) * std::sin(double(7 * i + 3 * j)),
                               vs[j] + 1e-7 * (hi.y - lo.y) * std::cos(double(5 * i + 11 * j)));
            const ON_2dPoint x = X(q);
            if (!index.inside(x)) continue;
            if (!index.near(x, 0.5 * cell)) all.push_back(x);
        }
    // Inserted in insertionOrder's order: the triangulation is the same in any order, but some orders make many long
    // thin triangles on the way, which are slow to search (or too many: the face is then left out).
    std::vector<int> order = insertionOrder(all);
    std::vector<int> id(all.size(), -1);
    for (size_t n = 0; n < order.size(); ++n) {
        if ((n & 1023) == 0 && interrupted()) return;  // card N-G1: a node's limits hold in here too
        id[size_t(order[n])] = dt.insert(all[size_t(order[n])]);
    }
    if (dt.overflow) return;  // card N-G1: this face could not be triangulated
    for (auto& [a, b] : segs) a = id[size_t(a)], b = id[size_t(b)];
    segs.erase(std::remove_if(segs.begin(), segs.end(), [](const std::pair<int, int>& e) { return e.first == e.second; }), segs.end());
    // Recover boundary segments missing from the triangulation by adding their midpoints.
    for (int pass = 0; pass < 10; ++pass) {
        std::vector<std::pair<int, int>> next;
        bool missing = false;
        for (const auto& [a, b] : segs) {
            if (dt.hasEdge(a, b)) {
                next.push_back({a, b});
                continue;
            }
            missing = true;
            const int m = dt.insert(0.5 * (dt.pts[size_t(a)] + dt.pts[size_t(b)]));
            if (dt.overflow) return;
            next.push_back({a, m});
            next.push_back({m, b});
        }
        segs = std::move(next);
        if (!missing) break;
    }
    // Keep the triangles inside the trims.
    std::vector<int> made(dt.pts.size(), -1);
    auto vertex = [&](int i) {
        if (made[size_t(i)] >= 0) return made[size_t(i)];
        const ON_2dPoint q = U(dt.pts[size_t(i)]);
        made[size_t(i)] = int(out.vertices.size());
        out.vertices.push_back(s->PointAt(q.x, q.y));
        out.normals.push_back(frontNormal(*s, q.x, q.y, f.m_bRev));
        return made[size_t(i)];
    };
    for (const auto& t : dt.tris) {
        if (!t.alive || t.v[0] < 3 || t.v[1] < 3 || t.v[2] < 3) continue;
        if (!index.inside((1.0 / 3) * (dt.pts[size_t(t.v[0])] + dt.pts[size_t(t.v[1])] + dt.pts[size_t(t.v[2])]))) continue;
        int a = vertex(t.v[0]), b = vertex(t.v[1]), c2 = vertex(t.v[2]);
        if (f.m_bRev) std::swap(b, c2);
        out.faces.push_back({a, b, c2, c2});
    }
}

// Card 47E: a flat face's loops (the outer counterclockwise, holes clockwise, in a frame where lengths are true)
// triangulated without bridging the holes: a Delaunay triangulation of the loops' points, each loop side recovered as
// an edge (by flips, else by adding its midpoint, which lies on the side), and the triangles inside the loops kept (an
// odd number of loops round their middle). Points added are appended to `pts` (the loops' points first, in order).
std::vector<std::array<int, 3>> constrainedPlanar(const std::vector<std::vector<ON_2dPoint>>& loops, std::vector<ON_2dPoint>& pts, bool split)
{
    pts.clear();
    ON_2dPoint lo(1e300, 1e300), hi(-1e300, -1e300);
    size_t count = 0;
    for (const auto& l : loops)
        for (const auto& p : l) {
            lo.x = std::min(lo.x, p.x), lo.y = std::min(lo.y, p.y), hi.x = std::max(hi.x, p.x), hi.y = std::max(hi.y, p.y);
            ++count;
        }
    if (count < 3 || !(hi.x > lo.x) || !(hi.y > lo.y)) return {};
    // to a frame about 1000 across (the indexes' cells assume units of that order)
    const double k = 1000 / std::max(hi.x - lo.x, hi.y - lo.y);
    auto X = [&](const ON_2dPoint& p) { return ON_2dPoint((p.x - lo.x) * k, (p.y - lo.y) * k); };
    std::vector<std::vector<ON_2dPoint>> xl;
    double perimeter = 0;
    for (const auto& l : loops) {
        xl.emplace_back();
        for (const auto& p : l) xl.back().push_back(X(p));
        for (size_t i = 0; i < l.size(); ++i) perimeter += xl.back()[i].DistanceTo(xl.back()[(i + 1) % l.size()]);
    }
    const ON_2dPoint xlo = X(lo), xhi = X(hi);
    Delaunay dt;
    dt.begin(xlo, xhi, std::max(1e-3, perimeter / double(count)));
    // every point first, in insertionOrder's order (points along a loop in a row make long thin triangles on the way)
    std::vector<ON_2dPoint> all, orig;
    std::vector<std::pair<int, int>> segs;
    for (size_t li = 0; li < xl.size(); ++li) {
        const auto& l = xl[li];
        const int first = int(all.size());
        for (const auto& p : l) all.push_back(p);
        for (const auto& p : loops[li]) orig.push_back(p);
        for (int i = 0; i < int(l.size()); ++i) segs.push_back({first + i, first + (i + 1) % int(l.size())});
    }
    // points closer than a hundred-thousandth of the frame are one (two boundary arcs touching at a cusp, a loop's end on
    // its start): nearly coincident points make triangles of no area whose circles hold everything
    std::vector<ON_2dPoint> uniq, uniqOrig;
    std::vector<int> uid(all.size(), -1);
    {
        std::map<std::pair<long long, long long>, int> at;
        for (size_t i = 0; i < all.size(); ++i) {
            const auto key = std::make_pair(std::llround(all[i].x * 1e5), std::llround(all[i].y * 1e5));
            auto it = at.find(key);
            if (it == at.end()) {
                it = at.emplace(key, int(uniq.size())).first;
                uniq.push_back(all[i]);
                uniqOrig.push_back(orig[i]);
            }
            uid[i] = it->second;
        }
    }
    // Inserted nudged a little (an arc's points all lie on one circle: four on a circle leave the triangulation undecided
    // and its cavities torn); the triangles are made with the points where they are.
    std::vector<int> id(uniq.size(), -1);
    std::map<int, ON_2dPoint> exact;
    for (int i : insertionOrder(uniq)) {
        const ON_2dPoint q = uniq[size_t(i)];
        const ON_2dPoint nudged(q.x + 1e-6 * std::sin(12.9898 * i + 0.5), q.y + 1e-6 * std::cos(78.233 * i + 0.25));
        id[size_t(i)] = dt.insert(nudged);
        exact[id[size_t(i)]] = uniqOrig[size_t(i)];  // the very point given (a closed mesh finds its shared points by it)
        if (dt.overflow) return {};
    }
    for (auto& [a, b] : segs) a = id[size_t(uid[size_t(a)])], b = id[size_t(uid[size_t(b)])];
    segs.erase(std::remove_if(segs.begin(), segs.end(), [](const std::pair<int, int>& e) { return e.first == e.second; }), segs.end());
    for (int pass = 0; pass < 16; ++pass) {
        std::vector<std::pair<int, int>> next;
        bool missing = false;
        for (const auto& [a, b] : segs) {
            if (dt.hasEdge(a, b) || dt.recoverByFlips(a, b)) {
                next.push_back({a, b});
                continue;
            }
            if (!split) {  // a closed mesh keeps the boundary points its neighbours share: none added
                next.push_back({a, b});
                continue;
            }
            missing = true;
            const int m = dt.insert(0.5 * (dt.pts[size_t(a)] + dt.pts[size_t(b)]));
            if (dt.overflow) return {};
            next.push_back({a, m});
            next.push_back({m, b});
        }
        segs = std::move(next);
        if (!missing) break;
    }
    const LoopIndex index(xl, xlo, xhi, 1.0);
    std::vector<int> made(dt.pts.size(), -1);
    std::vector<std::array<int, 3>> tris;
    auto vertex = [&](int i) {
        if (made[size_t(i)] >= 0) return made[size_t(i)];
        made[size_t(i)] = int(pts.size());
        auto e = exact.find(i);
        const ON_2dPoint& q = dt.pts[size_t(i)];
        pts.push_back(e != exact.end() ? e->second : ON_2dPoint(q.x / k + lo.x, q.y / k + lo.y));
        return made[size_t(i)];
    };
    for (const auto& t : dt.tris) {
        if (!t.alive || t.v[0] < 3 || t.v[1] < 3 || t.v[2] < 3) continue;
        const ON_2dPoint &a = dt.pts[size_t(t.v[0])], &b = dt.pts[size_t(t.v[1])], &c = dt.pts[size_t(t.v[2])];
        if (!(cross2(a, b, c) > 0)) continue;
        if (!index.inside((1.0 / 3) * (a + b + c))) continue;
        tris.push_back({vertex(t.v[0]), vertex(t.v[1]), vertex(t.v[2])});
    }
    return tris;
}

// ---- closed meshes for Mesh and Export (docs/commands/mesh_and_export.md): every edge sampled once and
// those very points used by both faces, so a closed polysurface gives a closed mesh.

// Edge parameters: halved until each piece's middle is within the deviation of its chord and the
// curve turns no more than the angle across it.
std::vector<double> edgeSamples(const ON_Curve& c, const MeshSettings& set)
{
    const double cosMax = std::cos(set.maxAngle * ON_PI / 180);
    std::vector<double> out{c.Domain().Min()};
    std::function<void(double, double, int)> split = [&](double a, double b, int depth) {
        const double m = 0.5 * (a + b);
        const ON_3dPoint pa = c.PointAt(a), pb = c.PointAt(b), pm = c.PointAt(m);
        // Three places along the piece, tangents at the ends and between them: an S-shaped piece has its
        // middle on the chord and the same direction at both ends.
        // Directions from inside the piece: on a kink (a span's end) the curve's direction is the next span's, and the
        // piece would seem to turn however small it got.
        bool turns = false, off = false;
        const double in = 1e-9 * (b - a);
        ON_3dVector last = c.TangentAt(a + in);
        for (double f : {0.25, 0.5, 0.75, 1.0}) {
            const double t = a + f * (b - a);
            ON_3dVector now = c.TangentAt(f < 1 ? t : b - in);
            turns = turns || (last.Unitize() && now.Unitize() && last * now < cosMax);
            last = now;
            if (f < 1 && c.PointAt(t).DistanceTo(pa + f * (pb - pa)) > set.maxDeviation) off = true;
        }
        // (A closed piece, its ends at one point, always splits once.) At most a few thousand samples an edge: an edge
        // that folds back on itself turns everywhere and split 24 deep everywhere, millions of points, which hung
        // DNURBS while drawing it (the user, 2026-11-16).
        // Card document_settings: a piece longer than the longest edge allowed splits; one shorter than the shortest does
        // not split for anything else.
        const double len = pa.DistanceTo(pm) + pm.DistanceTo(pb);
        if (set.maxEdge > 0 && len > set.maxEdge) off = true;
        if (set.minEdge > 0 && len < set.minEdge && depth > 0) turns = off = false;
        if (depth < 24 && out.size() < 4000 && (turns || off || (!(set.minEdge > 0 && len < set.minEdge && depth > 0) && pm.DistanceTo(0.5 * (pa + pb)) > set.maxDeviation) || (depth < 1 && pa.DistanceTo(pb) < 1e-9 * (1 + pa.DistanceTo(pm))))) {
            split(a, m, depth + 1);
            split(m, b, depth + 1);
            return;
        }
        out.push_back(b);
    };
    const int spans = std::max(1, c.SpanCount());
    std::vector<double> knots(size_t(spans + 1));
    if (!c.GetSpanVector(knots.data())) knots = {c.Domain().Min(), c.Domain().Max()};
    for (size_t i = 0; i + 1 < knots.size(); ++i) split(knots[i], knots[i + 1], 0);
    return out;
}

// The trim parameter whose surface point is nearest `p` (dense samples of the trim, then golden section).
double trimParamFor(const ON_Surface& s, const ON_Curve& trim, const ON_3dPoint& p, double hint, double window)
{
    const ON_Interval d = trim.Domain();
    auto at = [&](double t) {
        const ON_3dPoint q = trim.PointAt(t);
        return s.PointAt(q.x, q.y).DistanceTo(p);
    };
    // Batch 18 (docs/commands/differential_growth.md): the hint (the edge's own fraction along the trim) is right for most
    // trims (an iso edge, a trim as long as its edge); when it puts the point on the surface already, it is the answer.
    // Otherwise the search starts from it: 64 samples over a long trim that winds (a growth ribbon's edge, thousands of
    // spans) may land nearest a point on another fold, and the search would settle there, far along the trim.
    const double atHint = at(std::clamp(hint, d.Min(), d.Max()));
    if (atHint <= 1e-9 * (1 + ON_3dVector(p).Length())) return std::clamp(hint, d.Min(), d.Max());
    double lo = std::max(d.Min(), hint - window), hi = std::min(d.Max(), hint + window);
    const int n = 64;
    double best = std::clamp(hint, lo, hi), bd = at(best);
    for (int i = 0; i <= n; ++i) {
        const double t = lo + (hi - lo) * i / n;
        if (const double dd = at(t); dd < bd) bd = dd, best = t;
    }
    double a = std::max(lo, best - (hi - lo) / n), b = std::min(hi, best + (hi - lo) / n);
    for (int it = 0; it < 80; ++it) {
        const double m1 = a + 0.382 * (b - a), m2 = b - 0.382 * (b - a);
        if (at(m1) < at(m2)) b = m2;
        else a = m1;
    }
    return 0.5 * (a + b);
}

// Flat, and flat in its parameters too: a triangle cut in (u, v) is then the same triangle on the face. A flat face
// whose parameters bend (a box side after Bend: a rectangle in (u, v), a curved band in space) takes the grid like
// a curved one, or straight triangles would cut across the bend.
bool linearParameters(const ON_Surface& srf)
{
    if (ON_PlaneSurface::Cast(&srf)) return true;
    // Otherwise: the surface goes between its corners as a bilinear patch does (a plane of any kind of NURBS).
    const ON_Interval du = srf.Domain(0), dv = srf.Domain(1);
    const ON_3dPoint p00 = srf.PointAt(du.Min(), dv.Min()), p10 = srf.PointAt(du.Max(), dv.Min()),
                     p01 = srf.PointAt(du.Min(), dv.Max()), p11 = srf.PointAt(du.Max(), dv.Max());
    const double size = 1e-9 * (1 + p00.DistanceTo(p11) + p10.DistanceTo(p01));
    for (double a : {0.25, 0.5, 0.75})
        for (double b : {0.25, 0.5, 0.75}) {
            const ON_3dPoint want = (1 - a) * (1 - b) * p00 + a * (1 - b) * p10 + (1 - a) * b * p01 + a * b * p11;
            if (srf.PointAt(du.ParameterAt(a), dv.ParameterAt(b)).DistanceTo(want) > size) return false;
        }
    return true;
}

}  // namespace

// Card NPICK-2: ear clipping for FlatMeshRefine (outlineDelaunayMinAngle).
std::vector<std::array<int, 3>> earClipPolygon(const std::vector<ON_2dPoint>& poly) { return earClip(poly); }

std::vector<std::array<int, 3>> triangulatePolygon(std::vector<ON_2dPoint> outer, std::vector<std::vector<ON_2dPoint>> holes,
                                                   std::vector<ON_2dPoint>& points)
{
    points.clear();
    if (outer.size() < 3) return {};
    if (signedArea2(outer) < 0) std::reverse(outer.begin(), outer.end());
    for (auto& h : holes)
        if (signedArea2(h) > 0) std::reverse(h.begin(), h.end());
    holes.erase(std::remove_if(holes.begin(), holes.end(), [](const auto& h) { return h.size() < 3; }), holes.end());
    points = holes.empty() ? outer : bridgeHoles(outer, holes);
    return earClip(points);
}

std::vector<std::array<int, 3>> delaunayTriangles(const std::vector<ON_2dPoint>& pts, std::vector<int>* used)
{
    std::vector<std::array<int, 3>> out;
    if (used) used->assign(pts.size(), -1);
    if (pts.size() < 3) return out;
    ON_2dPoint lo = pts[0], hi = pts[0];
    for (const ON_2dPoint& p : pts) lo.x = std::min(lo.x, p.x), lo.y = std::min(lo.y, p.y), hi.x = std::max(hi.x, p.x), hi.y = std::max(hi.y, p.y);
    const double spacing = std::max(hi.x - lo.x, hi.y - lo.y) / std::max(1.0, std::sqrt(double(pts.size())));
    Delaunay dt;
    dt.begin(lo, hi, std::max(spacing, 1e-9));
    // A fixed scrambled order, as for trimmed faces: rows of points in line stay quick.
    std::vector<int> order(pts.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
    uint64_t seed = 0x9E3779B97F4A7C15ull;
    for (size_t i = order.size(); i > 1; --i) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        std::swap(order[i - 1], order[size_t((seed >> 33) % i)]);
    }
    // Card 75B (L79): a perfectly regular lattice (Cloth's and Inflate's, a grid of points) has many points on one circle,
    // and whether each lies inside a triangle's circle then turns on rounding: the cavities came out ragged, triangles
    // overlapped and the count ran away (nothing given). Each point goes in moved by a fixed, tiny, scrambled amount (a
    // billionth of the points' extent: far above the rounding, far below anything meshed), which settles every such tie
    // one way; the triangles are given on the points as they are, and those of no area there (three points in a line
    // along the outline, split by the moving) are left out.
    const double size = std::max(hi.x - lo.x, hi.y - lo.y);
    const double jiggle = 1e-9 * std::max(size, 1e-300);
    auto moved = [&](size_t k) {
        uint64_t h = (uint64_t(k) + 1) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 31, h *= 0xBF58476D1CE4E5B9ull, h ^= h >> 27;
        const double a = double(h >> 40) / double(1ull << 24) - 0.5, b = double((h >> 16) & 0xFFFFFF) / double(1ull << 24) - 0.5;
        return ON_2dPoint(pts[k].x + 2 * a * jiggle, pts[k].y + 2 * b * jiggle);
    };
    std::vector<int> id(pts.size(), -1), back;
    // Points at one place stay one point (the moved copies of two equal points differ).
    std::map<std::pair<double, double>, int> same;
    for (int k : order) {
        const auto key = std::make_pair(pts[size_t(k)].x, pts[size_t(k)].y);
        if (const auto it = same.find(key); it != same.end()) {
            id[size_t(k)] = id[size_t(it->second)];
            continue;
        }
        same[key] = k;
        id[size_t(k)] = dt.insert(moved(size_t(k)));
    }
    if (dt.overflow) return out;  // card N-G1
    back.assign(dt.pts.size(), -1);
    for (size_t k = 0; k < pts.size(); ++k)
        if (back[size_t(id[k])] < 0) back[size_t(id[k])] = int(k);
    if (used)
        for (size_t k = 0; k < pts.size(); ++k) (*used)[k] = back[size_t(id[k])];
    for (const auto& t : dt.tris) {
        if (!t.alive || t.v[0] < 3 || t.v[1] < 3 || t.v[2] < 3) continue;
        const std::array<int, 3> tri{back[size_t(t.v[0])], back[size_t(t.v[1])], back[size_t(t.v[2])]};
        const ON_2dPoint &a = pts[size_t(tri[0])], &b = pts[size_t(tri[1])], &c = pts[size_t(tri[2])];
        // Card 75B: no area on the points as they are (moved apart only by the jiggle): left out.
        const double cr = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        const double scale = std::max({a.DistanceTo(b), b.DistanceTo(c), c.DistanceTo(a)});
        if (!(std::fabs(cr) > 1e-6 * jiggle * scale)) continue;
        out.push_back(tri);
    }
    // Leaving out the triangles at the starting triangle's corners can leave notches in the outline: filled, so the
    // triangles cover the points' convex hull.
    std::map<int, int> next;  // the outline, counterclockwise: edges no other triangle has the other way
    {
        std::set<std::pair<int, int>> edges;
        for (const auto& t : out)
            for (int k = 0; k < 3; ++k) edges.insert({t[size_t(k)], t[size_t((k + 1) % 3)]});
        for (const auto& [a, b] : edges)
            if (!edges.count({b, a})) {
                if (next.count(a)) return out;  // the outline touches itself: left as it is
                next[a] = b;
            }
    }
    if (next.size() < 3) return out;
    std::vector<int> loop{next.begin()->first};
    while (loop.size() <= next.size()) {
        const auto it = next.find(loop.back());
        if (it == next.end()) return out;
        if (it->second == loop.front()) break;
        loop.push_back(it->second);
    }
    if (loop.size() != next.size()) return out;
    auto turn = [&](int a, int b, int c) {
        const ON_2dPoint &A = pts[size_t(a)], &B = pts[size_t(b)], &C = pts[size_t(c)];
        return (B.x - A.x) * (C.y - A.y) - (B.y - A.y) * (C.x - A.x);
    };
    for (bool changed = true; changed && loop.size() > 3;) {
        changed = false;
        for (size_t k = 0; k < loop.size() && loop.size() > 3; ++k) {
            const size_t n = loop.size();
            const int a = loop[(k + n - 1) % n], b = loop[k], c = loop[(k + 1) % n];
            const ON_2dPoint &A = pts[size_t(a)], &C = pts[size_t(c)];
            const double scale = std::max(A.DistanceTo(pts[size_t(b)]), pts[size_t(b)].DistanceTo(C));
            if (turn(a, b, c) >= -1e-12 * scale * scale) continue;  // convex or straight there
            bool holds = false;  // a point inside the notch (not on the outline): left alone
            for (size_t q = 0; q < pts.size() && !holds; ++q) {
                const int i = back[size_t(id[q])];
                if (i == a || i == b || i == c) continue;
                holds = turn(a, c, i) > 0 && turn(c, b, i) > 0 && turn(b, a, i) > 0;
            }
            if (holds) continue;
            out.push_back({a, c, b});
            loop.erase(loop.begin() + long(k));
            changed = true;
        }
    }
    return out;
}

ON_Mesh closedMesh(const ON_Brep& b, const MeshSettings& set, int* unrecovered, std::vector<MeshSource>* sources)
{
    ON_Mesh mesh;
    int lost = 0;
    // Each edge's points, once: parameters and positions. A point is known by (edge, index); the ends
    // by their brep vertex, so edges meeting at a vertex share it.
    std::vector<std::vector<double>> et(size_t(b.m_E.Count()));
    std::vector<std::vector<ON_3dPoint>> ep(size_t(b.m_E.Count()));
    // Card NPICK-2: the flat faces whose triangles are to be made even (flatEdge set): those whose outline alone gives
    // poor triangles (a star's or a cross's fans, a rounded face's arcs; a face with holes). A box's square faces, already
    // two right triangles, are left as they were.
    std::vector<char> evenFace(size_t(b.m_F.Count()), 0);
    if (set.flatEdge > 0)
        for (int fi = 0; fi < b.m_F.Count(); ++fi) {
            const ON_BrepFace& f = b.m_F[fi];
            ON_Plane pl;
            const ON_Surface* s = f.SurfaceOf();
            const ON_BrepLoop* outer = f.OuterLoop();
            if (!s || !outer || !s->IsPlanar(&pl, 1e-9)) continue;
            if (f.LoopCount() > 1) {
                evenFace[size_t(fi)] = 1;
                continue;
            }
            std::vector<ON_2dPoint> poly;
            for (int ti = 0; ti < outer->TrimCount(); ++ti) {
                const ON_BrepTrim* t = outer->Trim(ti);
                const ON_BrepEdge* e = t ? t->Edge() : nullptr;
                if (!e) continue;
                const int n = e->IsLinear(1e-9) ? 1 : 8;
                const ON_Interval d = e->Domain();
                for (int k = 0; k < n; ++k) {
                    const double x = double(k) / n;
                    const ON_3dVector q = e->PointAt(d.ParameterAt(t->m_bRev3d ? 1 - x : x)) - pl.origin;
                    poly.emplace_back(q * pl.xaxis, q * pl.yaxis);
                }
            }
            double a2 = 0;
            for (size_t k = 0; k < poly.size(); ++k) a2 += poly[k].x * poly[(k + 1) % poly.size()].y - poly[(k + 1) % poly.size()].x * poly[k].y;
            if (a2 < 0) std::reverse(poly.begin(), poly.end());
            // A notch (a star's, a cross's inner corners) also asks for it: such outlines are what the even triangles
            // are used on as structure lines.
            bool notch = false;
            for (size_t k = 0; k < poly.size() && !notch; ++k) {
                const ON_2dPoint &A = poly[(k + poly.size() - 1) % poly.size()], &B = poly[k], &C = poly[(k + 1) % poly.size()];
                notch = (B.x - A.x) * (C.y - B.y) - (B.y - A.y) * (C.x - B.x) < -1e-9 * A.DistanceTo(B) * B.DistanceTo(C);
            }
            evenFace[size_t(fi)] = notch || outlineDelaunayMinAngle(poly) < 28 ? 1 : 0;
        }
    // A flat face next to one of them shares edges that are now divided evenly: it is made even too (or it would be fans
    // from those points), and so on across flat faces.
    for (bool grew = set.flatEdge > 0; grew;) {
        grew = false;
        for (int ei = 0; ei < b.m_E.Count(); ++ei) {
            const ON_BrepEdge& e = b.m_E[ei];
            bool any = false;
            for (int k = 0; k < e.m_ti.Count(); ++k) {
                const ON_BrepFace* f = b.m_T[e.m_ti[k]].Face();
                any = any || (f && f->m_face_index >= 0 && evenFace[size_t(f->m_face_index)]);
            }
            if (!any) continue;
            for (int k = 0; k < e.m_ti.Count(); ++k) {
                const ON_BrepFace* f = b.m_T[e.m_ti[k]].Face();
                if (!f || f->m_face_index < 0 || evenFace[size_t(f->m_face_index)] || !f->SurfaceOf() || !f->SurfaceOf()->IsPlanar(nullptr, 1e-9)) continue;
                evenFace[size_t(f->m_face_index)] = 1;
                grew = true;
            }
        }
    }
    // Whether an edge borders such a face.
    auto flatNext = [&](const ON_BrepEdge& e) {
        for (int k = 0; k < e.m_ti.Count(); ++k) {
            const ON_BrepFace* f = b.m_T[e.m_ti[k]].Face();
            if (f && f->m_face_index >= 0 && evenFace[size_t(f->m_face_index)]) return true;
        }
        return false;
    };
    // Flat faces whose parameters are not (asked once each).
    std::vector<signed char> round(size_t(b.m_F.Count()), -1);
    auto flatRound = [&](int fi) {
        signed char& r = round[size_t(fi)];
        if (r < 0) {
            const ON_Surface* s = b.m_F[fi].SurfaceOf();
            r = s && s->IsPlanar(nullptr, 1e-9) && !linearParameters(*s);
        }
        return r == 1;
    };
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        if (!e.EdgeCurveOf()) continue;
        et[size_t(ei)] = edgeSamples(e, set);
        // The faces on either side may turn along the edge more than the edge itself bends (a twisted face along a
        // gentle edge): more points there, or the triangles from the edge to the inside are long and badly shaded.
        {
            auto& ts = et[size_t(ei)];
            const double cosMax = std::cos(set.maxAngle * ON_PI / 180.0);
            const ON_Interval ed = e.Domain();
            // The faces' normals at t, from just inside the stretch toward `toward` (on a crease the normal from exactly
            // there may be the far side's, and the stretch would be halved toward it forever).
            auto normalsAt = [&](double t0, double toward) {
                // Card 52F: not closer than a millionth of the edge either. Next to a pole the surface's normal comes out
                // turned over (a hemisphere's at 1e-12 of its profile from the top points down): every round halved the
                // stretch at the pole again, and the face's triangles fanned from those crowded seam points folded over.
                const double d = toward - t0;
                const double step = std::min(0.5 * std::fabs(d), std::max(1e-9 * std::fabs(d), 1e-6 * ed.Length()));
                const double t = t0 + (d < 0 ? -step : step);
                std::vector<ON_3dVector> out;
                for (int k = 0; k < e.m_ti.Count(); ++k) {
                    const ON_BrepTrim& tr = b.m_T[e.m_ti[k]];
                    const ON_Surface* srf = tr.Face() ? tr.Face()->SurfaceOf() : nullptr;
                    if (!srf) continue;
                    const double frac = ed.NormalizedParameterAt(t);
                    const ON_3dPoint uv = tr.PointAt(tr.Domain().ParameterAt(tr.m_bRev3d ? 1 - frac : frac));
                    ON_3dVector n = srf->NormalAt(uv.x, uv.y);
                    n.Unitize();
                    out.push_back(n);
                }
                return out;
            };
            for (int round = 0; round < 6 && ts.size() < 512; ++round) {
                std::vector<double> next = {ts.front()};
                bool more = false;
                for (size_t i = 1; i < ts.size(); ++i) {
                    const auto na = normalsAt(ts[i - 1], ts[i]), nb = normalsAt(ts[i], ts[i - 1]);
                    bool turns = false;
                    for (size_t k = 0; k < na.size() && k < nb.size(); ++k)
                        turns = turns || (na[k].Length() > 0.5 && nb[k].Length() > 0.5 && na[k] * nb[k] < cosMax);
                    if (turns) {
                        next.push_back(0.5 * (ts[i - 1] + ts[i]));
                        more = true;
                    }
                    next.push_back(ts[i]);
                }
                ts = std::move(next);
                if (!more) break;
            }
        }
        // A straight edge across a flat face whose parameters go round (a revolved disc cut by a plane) has its two ends
        // only, and the straight line between them in (u, v) is an arc: the face was filled out to its old rim. Points
        // are added until the line in (u, v) lies on the edge.
        for (int k = 0; k < e.m_ti.Count(); ++k) {
            const ON_BrepTrim& tr = b.m_T[e.m_ti[k]];
            const ON_BrepFace* f = tr.Face();
            if (!f || !f->SurfaceOf() || f->m_face_index < 0 || !flatRound(f->m_face_index)) continue;
            const ON_Surface& srf = *f->SurfaceOf();
            const ON_Interval ed = e.Domain(), td = tr.Domain();
            auto uvAt = [&](double t) {
                const double frac = ed.NormalizedParameterAt(t);
                if (frac <= 0 || frac >= 1) return tr.PointAt(td.ParameterAt(tr.m_bRev3d ? 1 - frac : frac));
                return tr.PointAt(trimParamFor(srf, tr, e.PointAt(t), td.ParameterAt(tr.m_bRev3d ? 1 - frac : frac), 0.25 * td.Length()));
            };
            auto& ts = et[size_t(ei)];
            for (int round = 0; round < 10 && ts.size() < 512; ++round) {
                std::vector<double> next = {ts.front()};
                for (size_t i = 1; i < ts.size(); ++i) {
                    const ON_3dPoint middle = 0.5 * (uvAt(ts[i - 1]) + uvAt(ts[i]));
                    const ON_3dPoint chord = 0.5 * (e.PointAt(ts[i - 1]) + e.PointAt(ts[i]));
                    if (srf.PointAt(middle.x, middle.y).DistanceTo(chord) > std::max(set.maxDeviation, 1e-3 * chord.DistanceTo(e.PointAt(ts[i]))))
                        next.push_back(0.5 * (ts[i - 1] + ts[i]));
                    next.push_back(ts[i]);
                }
                const bool more = next.size() > ts.size();
                ts = std::move(next);
                if (!more) break;
            }
        }
        // Card NPICK-2: next to a flat face with even triangles asked for, the edge divided evenly along its length (at
        // least as many pieces as it had, and none much over flatEdge), so the triangles along it are even too.
        if (set.flatEdge > 0 && flatNext(e) && et[size_t(ei)].size() >= 2) {
            // Kinks kept (a polyline edge goes round a whole star): each stretch between them divided on its own, by
            // lengths along it from dense samples, at equal steps of length.
            const ON_Interval dom = e.Domain();
            std::vector<double> cuts{dom.Min()};
            for (double t0 = dom.Min(), t; e.GetNextDiscontinuity(ON::continuity::G1_continuous, t0, dom.Max(), &t) && cuts.size() < 4000; t0 = t) {
                if (!(t > t0)) break;
                cuts.push_back(t);
            }
            if (cuts.back() < dom.Max()) cuts.push_back(dom.Max());
            const int stretches = int(cuts.size()) - 1;
            const int before = int(et[size_t(ei)].size()) - 1;
            std::vector<double> even{dom.Min()};
            bool ok = stretches >= 1;
            for (int sIdx = 0; sIdx < stretches && ok; ++sIdx) {
                const ON_Interval part(cuts[size_t(sIdx)], cuts[size_t(sIdx) + 1]);
                const int dense = 256;
                std::vector<double> at{0.0};
                ON_3dPoint prev = e.PointAt(part.Min());
                for (int k = 1; k <= dense; ++k) {
                    const ON_3dPoint q = e.PointAt(part.ParameterAt(double(k) / dense));
                    at.push_back(at.back() + prev.DistanceTo(q));
                    prev = q;
                }
                const double len = at.back();
                // At least as many pieces as the edge had, shared out by stretch (a stretch with no length: one piece).
                const int pieces = std::max({1, int(std::ceil(len / set.flatEdge - 1e-9)), stretches == 1 ? before : 1});
                if (even.size() + size_t(pieces) > 8000) {
                    ok = false;
                    break;
                }
                size_t j = 1;
                for (int k = 1; k < pieces; ++k) {
                    const double want = len * k / pieces;
                    while (j < at.size() - 1 && at[j] < want) ++j;
                    const double f = at[j] > at[j - 1] ? (want - at[j - 1]) / (at[j] - at[j - 1]) : 0;
                    even.push_back(part.ParameterAt((double(j - 1) + f) / dense));
                }
                even.push_back(part.Max());
            }
            if (ok && even.size() >= 2) et[size_t(ei)] = std::move(even);
        }
        for (double t : et[size_t(ei)]) ep[size_t(ei)].push_back(e.PointAt(t));
        if (e.m_vi[0] >= 0) ep[size_t(ei)].front() = b.m_V[e.m_vi[0]].point;
        if (e.m_vi[1] >= 0) ep[size_t(ei)].back() = b.m_V[e.m_vi[1]].point;
    }
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* s = f.SurfaceOf();
        if (!s) continue;
        // The boundary loops in (u, v), each point with its 3D position (shared ones exactly as the edge has them).
        struct BPoint {
            ON_2dPoint uv;
            ON_3dPoint xyz;
        };
        std::vector<std::vector<BPoint>> loops;
        ON_2dPoint lo(1e300, 1e300), hi(-1e300, -1e300);
        for (int li = 0; li < f.LoopCount(); ++li) {
            const ON_BrepLoop* loop = f.Loop(li);
            if (!loop) continue;
            std::vector<BPoint> poly;
            for (int k = 0; k < loop->TrimCount(); ++k) {
                const ON_BrepTrim* t = loop->Trim(k);
                if (!t) continue;
                const ON_Interval td = t->Domain();
                if (t->m_ei < 0) {
                    // A singular trim (a pole): all at the one 3D point, one (u, v) point per grid line it
                    // crosses. Each has its own normal: at a cone's tip the normal differs all the way round,
                    // and the shading of the whole side next to the tip follows these.
                    const ON_3dPoint pole = t->m_vi[0] >= 0 ? b.m_V[t->m_vi[0]].point : s->PointAt(t->PointAtStart().x, t->PointAtStart().y);
                    const ON_3dPoint from = t->PointAtStart(), to = t->PointAtEnd();
                    const int along = std::abs(to.x - from.x) >= std::abs(to.y - from.y) ? 0 : 1;
                    std::vector<double> at = {0.0};
                    for (double g : gridParameters(*s, along, set)) {
                        const double frac = (g - from[along]) / (to[along] - from[along]);
                        if (frac > 1e-9 && frac < 1 - 1e-9) at.push_back(frac);
                    }
                    std::sort(at.begin(), at.end());
                    for (double frac : at) {
                        const ON_3dPoint q = t->PointAt(td.ParameterAt(frac));
                        poly.push_back({ON_2dPoint(q.x, q.y), pole});
                    }
                    continue;
                }
                const auto& ts = et[size_t(t->m_ei)];
                const auto& ps = ep[size_t(t->m_ei)];
                const int n = int(ps.size());
                // Along the trim's direction, without its last point (the next trim starts there).
                for (int i = 0; i + 1 < n; ++i) {
                    const int j = t->m_bRev3d ? n - 1 - i : i;
                    const ON_3dPoint P = ps[size_t(j)];
                    double tt;
                    if (i == 0) tt = td.Min();
                    else {
                        const ON_Interval ed = b.m_E[t->m_ei].Domain();
                        const double frac = (ts[size_t(j)] - ed.Min()) / ed.Length();
                        const double hint = td.ParameterAt(t->m_bRev3d ? 1 - frac : frac);
                        tt = trimParamFor(*s, *t, P, hint, 0.25 * td.Length());
                    }
                    const ON_3dPoint q = t->PointAt(tt);
                    poly.push_back({ON_2dPoint(q.x, q.y), P});
                }
            }
            if (poly.size() < 3) continue;
            for (const auto& p : poly) {
                lo.x = std::min(lo.x, p.uv.x), lo.y = std::min(lo.y, p.uv.y);
                hi.x = std::max(hi.x, p.uv.x), hi.y = std::max(hi.y, p.uv.y);
            }
            loops.push_back(std::move(poly));
        }
        if (loops.empty()) continue;
        // Vertices of this face: shared boundary points at their positions, inner points on the surface;
        // each with this face's normal (so creases stay sharp; positions alone make the mesh closed).
        // A point on a crease inside the face (a repeated knot where the surface bends) gets one copy for each side, with
        // that side's normal, or the shading smears across the crease. Which side comes from the triangle using it.
        const std::vector<double> creases[2] = {creaseKnots(*s, 0), creaseKnots(*s, 1)};
        const ON_Interval span[2] = {s->Domain(0), s->Domain(1)};
        auto sideOf = [&](int dir, double at, double middle) {
            for (double k : creases[dir])
                if (std::abs(at - k) <= 1e-9 * span[dir].Length()) return middle > k ? 1 : -1;
            return 0;
        };
        std::map<int, ON_2dPoint> uvOf;
        std::map<std::tuple<int, int, int>, int> sidedCopies;
        auto sided = [&](int v, const ON_2dPoint& middle) {
            const ON_2dPoint q = uvOf[v];
            const int su = sideOf(0, q.x, middle.x), sv = sideOf(1, q.y, middle.y);
            if (su == 0 && sv == 0) return v;
            const auto key = std::make_tuple(v, su, sv);
            if (auto it = sidedCopies.find(key); it != sidedCopies.end()) return it->second;
            const ON_3dVector nrm = frontNormal(*s, std::clamp(q.x + su * 1e-7 * span[0].Length(), span[0].Min(), span[0].Max()),
                                                std::clamp(q.y + sv * 1e-7 * span[1].Length(), span[1].Min(), span[1].Max()), f.m_bRev);
            const int copy = mesh.m_dV.Count();
            const ON_3dPoint at = mesh.m_dV[v];
            if (sources)
                sources->push_back({fi, ON_2dPoint(std::clamp(q.x + su * 1e-7 * span[0].Length(), span[0].Min(), span[0].Max()),
                                                   std::clamp(q.y + sv * 1e-7 * span[1].Length(), span[1].Min(), span[1].Max()))});
            mesh.m_dV.Append(at);
            mesh.m_N.Append(ON_3fVector(float(nrm.x), float(nrm.y), float(nrm.z)));
            uvOf[copy] = q;
            return sidedCopies[key] = copy;
        };
        std::map<const BPoint*, int> bmade;
        auto bvert = [&](const BPoint* p) {
            if (auto it = bmade.find(p); it != bmade.end()) return it->second;
            const ON_3dVector nrm = frontNormal(*s, p->uv.x, p->uv.y, f.m_bRev);
            const int v = mesh.m_dV.Count();
            if (sources) sources->push_back({fi, p->uv});
            mesh.m_dV.Append(p->xyz);
            mesh.m_N.Append(ON_3fVector(float(nrm.x), float(nrm.y), float(nrm.z)));
            uvOf[v] = p->uv;
            return bmade[p] = v;
        };
        auto svert = [&](double u, double v) {
            const ON_3dVector nrm = frontNormal(*s, u, v, f.m_bRev);
            const int i = mesh.m_dV.Count();
            if (sources) sources->push_back({fi, ON_2dPoint(u, v)});
            mesh.m_dV.Append(s->PointAt(u, v));
            mesh.m_N.Append(ON_3fVector(float(nrm.x), float(nrm.y), float(nrm.z)));
            uvOf[i] = ON_2dPoint(u, v);
            return i;
        };
        // Counterclockwise in (u, v) faces the surface's normal; a reversed face turns it round. A triangle
        // squeezed to nothing (two corners at one point, at a pole) is dropped. A triangle with corners on both sides of a
        // crease is first cut along it (a face triangulated from its boundary need not have its creases as triangle sides:
        // across one, the shading would smear from one side's normal to the other's). The point where a side is cut is
        // shared with the triangle on its other side.
        std::map<std::tuple<int, int, int>, int> cutAt;
        std::function<void(int, int, int)> emit, tri;
        tri = [&](int a, int c1, int c2) {
            for (int dir = 0; dir < 2; ++dir)
                for (double k : creases[dir]) {
                    const double eps = 1e-9 * span[dir].Length();
                    const int vs[3] = {a, c1, c2};
                    int side[3], neg = 0, pos = 0;
                    for (int i = 0; i < 3; ++i) {
                        const double d = uvOf[vs[i]][dir] - k;
                        side[i] = d < -eps ? -1 : d > eps ? 1 : 0;
                        neg += side[i] < 0, pos += side[i] > 0;
                    }
                    if (!neg || !pos) continue;
                    // The point on side (i, j) where it crosses the crease.
                    auto cut = [&](int i, int j) {
                        const int p = vs[i], q = vs[j];
                        const auto key = std::make_tuple(std::min(p, q), std::max(p, q), dir);
                        if (auto it = cutAt.find(key); it != cutAt.end()) return it->second;
                        const ON_2dPoint up = uvOf[p], uq = uvOf[q];
                        const double t = (k - up[dir]) / (uq[dir] - up[dir]);
                        ON_2dPoint m = up + t * (uq - up);
                        m[dir] = k;
                        return cutAt[key] = svert(m.x, m.y);
                    };
                    for (int i = 0; i < 3; ++i) {
                        const int j = (i + 1) % 3, l = (i + 2) % 3;
                        if (side[i] == 0 && side[j] * side[l] < 0) {  // through a corner on the crease
                            const int m = cut(j, l);
                            tri(vs[i], vs[j], m);
                            tri(vs[i], m, vs[l]);
                            return;
                        }
                        if (side[i] != 0 && side[j] == -side[i] && side[l] == -side[i]) {  // one corner alone on its side
                            const int mij = cut(i, j), mil = cut(i, l);
                            tri(vs[i], mij, mil);
                            tri(mij, vs[j], vs[l]);
                            tri(mij, vs[l], mil);
                            return;
                        }
                        if (side[i] != 0 && ((side[j] == -side[i] && side[l] == 0) || (side[l] == -side[i] && side[j] == 0))) {
                            // One corner on each side and one on the crease: handled from the corner on it (above).
                            continue;
                        }
                    }
                }
            emit(a, c1, c2);
        };
        emit = [&](int a, int c1, int c2) {
            const ON_2dPoint middle((uvOf[a].x + uvOf[c1].x + uvOf[c2].x) / 3, (uvOf[a].y + uvOf[c1].y + uvOf[c2].y) / 3);
            a = sided(a, middle), c1 = sided(c1, middle), c2 = sided(c2, middle);
            if (f.m_bRev) std::swap(c1, c2);
            const ON_3dPoint &A = mesh.m_dV[a], &B = mesh.m_dV[c1], &Cp = mesh.m_dV[c2];
            if (A == B || B == Cp || A == Cp) return;
            ON_MeshFace mf;
            mf.vi[0] = a, mf.vi[1] = c1, mf.vi[2] = mf.vi[3] = c2;
            mesh.m_F.Append(mf);
        };
        const bool planar = s->IsPlanar(nullptr, 1e-9) && linearParameters(*s);
        // Ear clipping of the boundary as it is (flat faces, and faces too small for an inner grid):
        // no point is added, so neighbours match.
        // N-G2: a flat face with Max Edge set gets inner points (refineFlat), worked out in the plane's true lengths. The
        // ear-clipped boundary `work` (points repeated where holes are bridged) and its triangles come in; false: not done.
        auto refineFace = [&](const std::vector<ON_2dPoint>& work, const std::vector<std::array<int, 3>>& tris,
                              const std::map<std::pair<double, double>, const BPoint*>& at) {
            ON_Plane pl;
            if (!s->IsPlanar(&pl, 1e-9) || tris.empty()) return false;
            // One index per distinct (u, v); the sides of each loop are the fixed ones.
            std::map<std::pair<double, double>, int> idOf;
            std::vector<ON_2dPoint> uv;
            auto id = [&](const ON_2dPoint& q) {
                const auto [it, fresh] = idOf.try_emplace({q.x, q.y}, int(uv.size()));
                if (fresh) uv.push_back(q);
                return it->second;
            };
            for (const auto& q : work) id(q);
            std::set<std::pair<int, int>> fixed;
            for (const auto& loop : loops)
                for (size_t k = 0; k < loop.size(); ++k) {
                    const int a = id(loop[k].uv), b = id(loop[(k + 1) % loop.size()].uv);
                    if (a != b) fixed.insert({std::min(a, b), std::max(a, b)});
                }
            // The plane's coordinates; (u, v) -> plane is affine on such a face.
            const ON_2dPoint c = uv.front();
            ON_3dPoint P0;
            ON_3dVector Su, Sv;
            if (!s->Ev1Der(c.x, c.y, P0, Su, Sv)) return false;
            const double a11 = Su * pl.xaxis, a12 = Sv * pl.xaxis, a21 = Su * pl.yaxis, a22 = Sv * pl.yaxis;
            const double det = a11 * a22 - a12 * a21;
            if (std::abs(det) < 1e-300) return false;
            std::vector<ON_2dPoint> xy;
            for (const auto& q : uv) {
                const ON_3dVector d = s->PointAt(q.x, q.y) - P0;
                xy.emplace_back(d * pl.xaxis, d * pl.yaxis);
            }
            std::vector<std::array<int, 3>> t2;
            for (const auto& t : tris) t2.push_back({id(work[size_t(t[0])]), id(work[size_t(t[1])]), id(work[size_t(t[2])])});
            // Counterclockwise in the plane's frame; mirrored if the frame runs the other way.
            double turn = 0;
            for (const auto& t : t2) turn += cross2(xy[size_t(t[0])], xy[size_t(t[1])], xy[size_t(t[2])]);
            const bool mirror = turn < 0;
            if (mirror)
                for (auto& q : xy) q.x = -q.x;
            // (A triangle of no area, three outline points in a line, keeps its turn: its sign is rounding, and turning it
            // would break its sides' pairing with its neighbours'.)
            for (auto& t : t2) {
                const ON_2dPoint &A = xy[size_t(t[0])], &B = xy[size_t(t[1])], &C = xy[size_t(t[2])];
                const double l = std::max({A.DistanceTo(B), B.DistanceTo(C), C.DistanceTo(A)});
                if (cross2(A, B, C) < -1e-6 * l * l) std::swap(t[1], t[2]);
            }
            const size_t before = xy.size();
            // Card NPICK-2: even, well-shaped triangles (refineEven) of the side asked for: Max Edge or flatEdge, the
            // smaller.
            const double flat = evenFace[size_t(fi)] ? set.flatEdge : 0;
            const double h = set.maxEdge > 0 && flat > 0 ? std::min(set.maxEdge, flat) : set.maxEdge > 0 ? set.maxEdge : flat;
            refineEven(xy, t2, fixed, h, 200000);
            // Back to (u, v): inverting the affine map.
            for (size_t k = before; k < xy.size(); ++k) {
                const double x = mirror ? -xy[k].x : xy[k].x, y = xy[k].y;
                const double du = (a22 * x - a12 * y) / det, dv = (-a21 * x + a11 * y) / det;
                uv.emplace_back(c.x + du, c.y + dv);
            }
            std::vector<int> vid;
            for (size_t k = 0; k < uv.size(); ++k) {
                auto it = k < before ? at.find({uv[k].x, uv[k].y}) : at.end();
                vid.push_back(it != at.end() ? bvert(it->second) : svert(uv[k].x, uv[k].y));
            }
            for (const auto& t : t2) {
                // Counterclockwise in (u, v), as tri() takes them.
                const bool ccwUV = cross2(uv[size_t(t[0])], uv[size_t(t[1])], uv[size_t(t[2])]) > 0;
                if (ccwUV) tri(vid[size_t(t[0])], vid[size_t(t[1])], vid[size_t(t[2])]);
                else tri(vid[size_t(t[0])], vid[size_t(t[2])], vid[size_t(t[1])]);
            }
            return true;
        };
        auto clip = [&](bool refine) {
            std::map<std::pair<double, double>, const BPoint*> at;
            std::vector<ON_2dPoint> outer;
            std::vector<std::vector<ON_2dPoint>> holes;
            for (size_t li = 0; li < loops.size(); ++li) {
                std::vector<ON_2dPoint> poly;
                for (const auto& p : loops[li]) {
                    poly.push_back(p.uv);
                    at[{p.uv.x, p.uv.y}] = &p;
                }
                if (li == 0) outer = std::move(poly);
                else holes.push_back(std::move(poly));
            }
            const bool ccw = signedArea2(outer) > 0;
            auto flip = [&](std::vector<ON_2dPoint>& poly) {
                if (!ccw)
                    for (auto& q : poly) q.y = -q.y;
            };
            flip(outer);
            for (auto& h : holes) {
                flip(h);
                if (signedArea2(h) > 0) std::reverse(h.begin(), h.end());
            }
            std::vector<ON_2dPoint> work = holes.empty() ? outer : bridgeHoles(outer, holes);
            auto tris = earClip(work);
            // Card 47E: as the display's flat faces, a face ear clipping does not cover (bridges gone wrong, cusps)
            // triangulated again without bridges, on the same boundary points
            double expected = signedArea2(outer);
            for (const auto& h : holes) expected += signedArea2(h);
            if (!clipCovers(work, tris, expected)) {
                std::vector<std::vector<ON_2dPoint>> all{outer};
                all.insert(all.end(), holes.begin(), holes.end());
                std::vector<ON_2dPoint> pts;
                auto again = constrainedPlanar(all, pts, false);
                double got = 0, had = 0;
                for (const auto& t : again) got += cross2(pts[size_t(t[0])], pts[size_t(t[1])], pts[size_t(t[2])]);
                for (const auto& t : tris) had += cross2(work[size_t(t[0])], work[size_t(t[1])], work[size_t(t[2])]);
                if (!again.empty() && std::fabs(got - expected) < std::fabs(had - expected)) {
                    work = std::move(pts);
                    tris = std::move(again);
                }
            }
            if (!ccw)
                for (auto& q : work) q.y = -q.y;
            if (refine && refineFace(work, tris, at)) return;
            std::vector<int> vid;
            for (const auto& q : work) {
                auto it = at.find({q.x, q.y});
                vid.push_back(it != at.end() ? bvert(it->second) : svert(q.x, q.y));
            }
            for (const auto& t : tris) {
                if (ccw) tri(vid[size_t(t[0])], vid[size_t(t[1])], vid[size_t(t[2])]);
                else tri(vid[size_t(t[0])], vid[size_t(t[2])], vid[size_t(t[1])]);
            }
        };
        if (planar) {
            clip(set.maxEdge > 0 || evenFace[size_t(fi)]);
            continue;
        }
        if (b.FaceIsSurface(fi) && loops.size() == 1) {
            // A whole (untrimmed) curved face: the display's grid of quads inside, and a band zipped
            // between the grid's outer ring and the boundary points.
            std::vector<BPoint>& L = loops[0];

            std::vector<ON_2dPoint> luv;
            for (const auto& p : L) luv.push_back(p.uv);
            if (signedArea2(luv) < 0) std::reverse(L.begin(), L.end());
            std::vector<double> gu = gridParameters(*s, 0, set), gv = gridParameters(*s, 1, set);
            // At least four lines each way (a cylinder's side is straight along its length: two would
            // leave no inner grid), the widest gaps halved.
            for (auto* g : {&gu, &gv})
                while (g->size() < 4 && g->size() >= 2) {
                    size_t w = 0;
                    for (size_t k = 1; k + 1 < g->size(); ++k)
                        if ((*g)[k + 1] - (*g)[k] > (*g)[w + 1] - (*g)[w]) w = k;
                    g->insert(g->begin() + long(w) + 1, 0.5 * ((*g)[w] + (*g)[w + 1]));
                }
            const int nu = int(gu.size()), nv = int(gv.size());
            if (nu < 4 || nv < 4) {
                clip(false);
                continue;
            }
            std::map<std::pair<int, int>, int> gmade;
            auto gvert = [&](int i, int j) {
                if (auto it = gmade.find({i, j}); it != gmade.end()) return it->second;
                return gmade[{i, j}] = svert(gu[size_t(i)], gv[size_t(j)]);
            };
            for (int j = 1; j + 2 < nv; ++j)
                for (int i = 1; i + 2 < nu; ++i) {
                    tri(gvert(i, j), gvert(i + 1, j), gvert(i + 1, j + 1));
                    tri(gvert(i, j), gvert(i + 1, j + 1), gvert(i, j + 1));
                }
            // The inner grid's outer ring, counterclockwise from its lower left corner.
            std::vector<std::pair<int, int>> ring;
            for (int i = 1; i <= nu - 2; ++i) ring.push_back({i, 1});
            for (int j = 2; j <= nv - 2; ++j) ring.push_back({nu - 2, j});
            for (int i = nu - 3; i >= 1; --i) ring.push_back({i, nv - 2});
            for (int j = nv - 3; j >= 2; --j) ring.push_back({1, j});
            const ON_Interval du = s->Domain(0), dv = s->Domain(1);
            auto norm = [&](const ON_2dPoint& q) { return ON_2dPoint(du.NormalizedParameterAt(q.x), dv.NormalizedParameterAt(q.y)); };
            auto ringUV = [&](size_t k) { return ON_2dPoint(gu[size_t(ring[k].first)], gv[size_t(ring[k].second)]); };
            const size_t n = L.size(), m = ring.size();
            // Zipped side by side: the boundary's four corners (nearest the domain's corners, counter-
            // clockwise from the lower left) paired with the ring's, each side by how far along it is.
            const ON_2dPoint corner[4] = {ON_2dPoint(0, 0), ON_2dPoint(1, 0), ON_2dPoint(1, 1), ON_2dPoint(0, 1)};
            size_t ca[4];
            for (int k = 0; k < 4; ++k) {
                double bestD = 1e300;
                for (size_t q = 0; q < n; ++q)
                    if (const double d = norm(L[q].uv).DistanceTo(corner[k]); d < bestD) bestD = d, ca[k] = q;
            }
            const size_t cb[4] = {0, size_t(nu - 3), size_t(nu - 3 + nv - 3), size_t(2 * (nu - 3) + nv - 3)};
            for (int k = 0; k < 4; ++k) {
                // Points of this side, both corners included.
                std::vector<size_t> sa, sb;
                for (size_t q = ca[k];; q = (q + 1) % n) {
                    sa.push_back(q);
                    if (q == ca[(k + 1) % 4]) break;
                }
                for (size_t q = cb[k];; q = (q + 1) % m) {
                    sb.push_back(q);
                    if (q == cb[(k + 1) % 4]) break;
                }
                auto along = [&](const std::vector<size_t>& idx, auto uvAt) {
                    std::vector<double> f(idx.size(), 0.0);
                    for (size_t q = 1; q < idx.size(); ++q) f[q] = f[q - 1] + norm(uvAt(idx[q])).DistanceTo(norm(uvAt(idx[q - 1])));
                    for (double& x : f) x /= std::max(f.back(), 1e-300);
                    return f;
                };
                const auto fa = along(sa, [&](size_t q) { return L[q].uv; });
                const auto fb = along(sb, ringUV);
                size_t i = 0, j = 0;
                while (i + 1 < sa.size() || j + 1 < sb.size()) {
                    bool advanceA = j + 1 >= sb.size() || (i + 1 < sa.size() && fa[i + 1] <= fb[j + 1]);
                    // Card 52F: on a tie (each side's last step comes to its corner together) the shorter diagonal. Taking
                    // the boundary first there made, at a pole, a triangle from the pole to two points of one grid
                    // column: in space a sliver standing on its edge, folded over its neighbour.
                    if (i + 1 < sa.size() && j + 1 < sb.size() && std::fabs(fa[i + 1] - fb[j + 1]) < 1e-12)
                        advanceA = norm(L[sa[i + 1]].uv).DistanceTo(norm(ringUV(sb[j]))) < norm(L[sa[i]].uv).DistanceTo(norm(ringUV(sb[j + 1])));
                    const int gj = gvert(ring[sb[j]].first, ring[sb[j]].second);
                    if (advanceA) {
                        const int from = bvert(&L[sa[i]]), to = bvert(&L[sa[i + 1]]);  // points made in this order on every system
                        tri(from, to, gj);
                        ++i;
                    } else {
                        tri(bvert(&L[sa[i]]), gvert(ring[sb[j + 1]].first, ring[sb[j + 1]].second), gj);
                        ++j;
                    }
                }
            }
            continue;
        }
        // Stretched (u, v) as for trimmed faces: a typical grid cell is a unit square.
        std::vector<double> us, vs;
        for (double u : gridParameters(*s, 0, set))
            if (u > lo.x && u < hi.x) us.push_back(u);
        for (double v : gridParameters(*s, 1, set))
            if (v > lo.y && v < hi.y) vs.push_back(v);
        std::vector<double> ue{lo.x}, ve{lo.y};
        ue.insert(ue.end(), us.begin(), us.end());
        ue.push_back(hi.x);
        ve.insert(ve.end(), vs.begin(), vs.end());
        ve.push_back(hi.y);
        auto medianStep = [](const std::vector<double>& t) {
            std::vector<double> d;
            for (size_t i = 1; i < t.size(); ++i) d.push_back(t[i] - t[i - 1]);
            std::sort(d.begin(), d.end());
            return d.empty() ? 1.0 : d[d.size() / 2];
        };
        double su = 1 / medianStep(ue), sv = 1 / medianStep(ve);
        if (!std::isfinite(su) || su <= 0) su = 1;
        if (!std::isfinite(sv) || sv <= 0) sv = 1;
        auto X = [&](const ON_2dPoint& q) { return ON_2dPoint(q.x * su, q.y * sv); };
        auto U = [&](const ON_2dPoint& x) { return ON_2dPoint(x.x / su, x.y / sv); };
        std::vector<std::vector<ON_2dPoint>> xloops;
        for (const auto& poly : loops) {
            xloops.emplace_back();
            for (const auto& q : poly) xloops.back().push_back(X(q.uv));
        }
        double widest = 0;
        for (size_t i = 1; i < ue.size(); ++i) widest = std::max(widest, (ue[i] - ue[i - 1]) * su);
        for (size_t j = 1; j < ve.size(); ++j) widest = std::max(widest, (ve[j] - ve[j - 1]) * sv);
        const LoopIndex index(xloops, X(lo), X(hi), 0.5 * widest + 1e-9);
        Delaunay dt;
        dt.begin(X(lo) - ON_2dVector(3 + 0.06 * X(hi).DistanceTo(X(lo)), 3 + 0.06 * X(hi).DistanceTo(X(lo))), X(hi) + ON_2dVector(3 + 0.06 * X(hi).DistanceTo(X(lo)), 3 + 0.06 * X(hi).DistanceTo(X(lo))), 1.0);
        // Boundary points as they are (no point added on the boundary), then grid points well inside.
        std::vector<ON_2dPoint> all;
        std::vector<int> boundaryOf;  // for each of `all`: its index in `bpts`, or -1
        std::vector<const BPoint*> bpts;
        std::vector<std::pair<int, int>> segs;
        for (const auto& poly : loops) {
            const int first = int(all.size());
            for (const auto& p : poly) {
                boundaryOf.push_back(int(bpts.size()));
                bpts.push_back(&p);
                // Nudged a hair (for the triangulation only; the 3D point stays exact): points all on one
                // circle (a round cap's edge) would otherwise make the triangulation ambiguous.
                const double k = double(bpts.size());
                all.push_back(X(p.uv) + ON_2dVector(1e-9 * std::sin(12.9898 * k), 1e-9 * std::cos(78.233 * k)) *
                                            std::max(1.0, X(hi).DistanceTo(X(lo))));
            }
            const int n = int(poly.size());
            for (int i = 0; i < n; ++i) segs.push_back({first + i, first + (i + 1) % n});
        }
        for (size_t i = 0; i < us.size(); ++i)
            for (size_t j = 0; j < vs.size(); ++j) {
                const double cell = std::min({(ue[i + 1] - ue[i]) * su, (ue[i + 2] - ue[i + 1]) * su, (ve[j + 1] - ve[j]) * sv,
                                              (ve[j + 2] - ve[j + 1]) * sv});
                const ON_2dPoint q(us[i] + 1e-7 * (hi.x - lo.x) * std::sin(double(7 * i + 3 * j)),
                                   vs[j] + 1e-7 * (hi.y - lo.y) * std::cos(double(5 * i + 11 * j)));
                const ON_2dPoint x = X(q);
                if (!index.inside(x) || index.near(x, 0.5 * cell)) continue;
                boundaryOf.push_back(-1);
                all.push_back(x);
            }
        std::vector<int> order = insertionOrder(all);
        // A frame of points a little outside the face first: points in a row along a straight boundary
        // would otherwise lie on the outside of everything, against the huge starting triangle, and each
        // new one would tear up most of the triangulation. The frame's triangles are dropped below.
        std::set<int> frame;
        {
            const ON_2dPoint a = X(lo), c = X(hi);
            const double m = 2 + 0.05 * std::max(c.x - a.x, c.y - a.y);
            for (int i = 0; i <= 4; ++i)
                for (int j = 0; j <= 4; ++j) {
                    if (i != 0 && i != 4 && j != 0 && j != 4) continue;
                    const double fx = a.x - m + (c.x - a.x + 2 * m) * i / 4, fy = a.y - m + (c.y - a.y + 2 * m) * j / 4;
                    frame.insert(dt.insert(ON_2dPoint(fx + 1e-7 * i, fy + 1.3e-7 * j)));
                }
        }
        std::vector<int> id(all.size(), -1);
        for (int k : order) id[size_t(k)] = dt.insert(all[size_t(k)]);
        if (dt.overflow) {  // card N-G1: this face could not be triangulated; left out (counted as not recovered)
            ++lost;
            continue;
        }
        std::map<int, int> boundaryAt;  // triangulation point -> index in bpts
        for (size_t k = 0; k < all.size(); ++k)
            if (boundaryOf[k] >= 0) boundaryAt[id[k]] = boundaryOf[k];
        for (const auto& [a, c] : segs)
            if (id[size_t(a)] != id[size_t(c)] && !dt.recoverByFlips(id[size_t(a)], id[size_t(c)])) ++lost;
        // This face's vertices: boundary ones at the shared positions, inside ones on the surface; each
        // with this face's normal (so creases stay sharp; the positions alone make the mesh closed).
        // A point within a hair of a crease (the grid's points are nudged a little for the triangulation) counts as on it,
        // and the triangles go through `tri` like the other ways of meshing a face: one across a crease is cut along it, and
        // a corner on a crease takes the normal of the side its triangle is on. Before (the user, 2026-11-18: a D-shank
        // after BooleanDifference with a gem cutter), triangles here crossed the creases with one side's normal at both
        // ends, and the shading showed a saw-tooth along the crease.
        std::map<int, int> made;
        auto vertex = [&](int i) {
            if (auto it = made.find(i); it != made.end()) return it->second;
            ON_2dPoint q = U(dt.pts[size_t(i)]);
            for (int dir = 0; dir < 2; ++dir)
                for (double k : creases[dir])
                    if (std::abs(q[dir] - k) <= 1e-6 * span[dir].Length()) q[dir] = k;
            auto bi = boundaryAt.find(i);
            const ON_3dPoint p = bi != boundaryAt.end() ? bpts[size_t(bi->second)]->xyz : s->PointAt(q.x, q.y);
            const ON_3dVector nrm = frontNormal(*s, q.x, q.y, f.m_bRev);
            const int v = mesh.m_dV.Count();
            if (sources) sources->push_back({fi, q});
            mesh.m_dV.Append(p);
            mesh.m_N.Append(ON_3fVector(float(nrm.x), float(nrm.y), float(nrm.z)));
            uvOf[v] = q;
            return made[i] = v;
        };
        for (const auto& t : dt.tris) {
            if (!t.alive || t.v[0] < 3 || t.v[1] < 3 || t.v[2] < 3) continue;
            if (frame.count(t.v[0]) || frame.count(t.v[1]) || frame.count(t.v[2])) continue;
            if (!index.inside((1.0 / 3) * (dt.pts[size_t(t.v[0])] + dt.pts[size_t(t.v[1])] + dt.pts[size_t(t.v[2])]))) continue;
            // `emit` turns it round for a reversed face and drops one squeezed to nothing (two corners at a pole).
            const int corners[3] = {vertex(t.v[0]), vertex(t.v[1]), vertex(t.v[2])};  // made in this order on every system
            tri(corners[0], corners[1], corners[2]);
        }
    }
    mesh.UpdateSinglePrecisionVertices();
    if (unrecovered) *unrecovered = lost;
    return mesh;
}


DisplayMesh meshBrepShrunk(const ON_Brep& b, const MeshSettings& s)
{
    ON_Brep copy(b);
    copy.ShrinkSurfaces();  // false when some face could not be shrunk: the others are
    return meshBrep(copy, s);
}

DisplayMesh meshBrep(const ON_Brep& b, const MeshSettings& s)
{
    DisplayMesh out;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        if (interrupted()) break;  // card N-G1 (no scope open: never)
        if (b.FaceIsSurface(fi)) {
            meshUntrimmed(b.m_F[fi], s, out);
            continue;
        }
        const ON_Surface* srf = b.m_F[fi].SurfaceOf();
        if (srf && srf->IsPlanar(nullptr, 1e-9)) meshPlanarTrimmed(b.m_F[fi], s, out);
        else meshTrimmed(b.m_F[fi], s, out);
    }
    return out;
}

MeshSettings meshQuality(const ON_Geometry& g, int quality)
{
    const ON_BoundingBox bb = g.BoundingBox();
    const double diag = bb.IsValid() ? bb.Diagonal().Length() : 1;
    static const double rel[3] = {5e-3, 1e-3, 2e-4}, ang[3] = {20, 10, 5};
    const int q = std::clamp(quality, 0, 2);
    MeshSettings s;
    s.maxDeviation = std::max(1e-6, rel[q] * diag);
    s.maxAngle = ang[q];
    s.maxPerSpan = 1024;
    return s;
}

namespace {
std::mutex& precisionMutex()
{
    static std::mutex m;
    return m;
}
DisplayPrecision& precisionInUse()
{
    static DisplayPrecision p;
    return p;
}
}  // namespace

DisplayPrecision displayPrecision()
{
    std::lock_guard<std::mutex> lock(precisionMutex());
    return precisionInUse();
}

void setDisplayPrecision(const DisplayPrecision& p)
{
    {
        std::lock_guard<std::mutex> lock(precisionMutex());
        if (precisionInUse() == p) return;
        precisionInUse() = p;
    }
    refreshDisplayMeshes();
}

MeshSettings displaySettings(const ON_Geometry& g) { return displaySettings(g, displayPrecision()); }

MeshSettings displaySettings(const ON_Geometry& g, const DisplayPrecision& p)
{
    MeshSettings s;
    const ON_BoundingBox bb = g.BoundingBox();
    if (bb.IsValid()) s.maxDeviation = std::max(0.01, 2e-4 * bb.Diagonal().Length());
    // Card document_settings: the file's display mesh precision (or the object's own, card render_leftovers).
    if (p.style == MeshPrecision::Coarse) {
        s.maxDeviation *= 5;
        s.maxAngle = 25;
    } else if (p.style == MeshPrecision::Custom) {
        if (p.maxAngle > 0) s.maxAngle = std::clamp(p.maxAngle, 0.5, 90.0);
        if (p.maxDeviation > 0) s.maxDeviation = p.maxDeviation;
        s.maxEdge = std::max(0.0, p.maxEdge);
        s.minEdge = std::max(0.0, p.minEdge);
    }
    return s;
}

// A mesh object as it is drawn: its own vertices, faces and (computed if it has none) vertex normals.
DisplayMesh displayOf(const ON_Mesh& m)
{
    DisplayMesh d;
    // Roadmap 15: the mesh is copied only where it has no vertex normals (they are worked out in the copy); it used to
    // be copied whole every time (104 MB at two million faces), only to be read.
    std::unique_ptr<ON_Mesh> withNormals;
    if (!m.HasVertexNormals()) {
        withNormals = std::make_unique<ON_Mesh>(m);
        withNormals->ComputeVertexNormals();
    }
    const ON_Mesh& copy = withNormals ? *withNormals : m;
    const int nv = copy.VertexCount();
    d.vertices.reserve(size_t(nv));
    d.normals.reserve(size_t(nv));
    for (int i = 0; i < nv; ++i) {
        d.vertices.push_back(copy.Vertex(i));
        ON_3dVector n = copy.HasVertexNormals() ? ON_3dVector(copy.m_N[i]) : ON_3dVector::ZAxis;
        n.Unitize();
        d.normals.push_back(n);
    }
    d.faces.reserve(size_t(copy.FaceCount()));
    for (int i = 0; i < copy.FaceCount(); ++i) {
        const ON_MeshFace& f = copy.m_F[i];
        d.faces.push_back({f.vi[0], f.vi[1], f.vi[2], f.vi[3]});
    }
    return d;
}

// A mesh object as it is shaded (2026-11-14, the user: meshes looked muddy after CollapseMeshVertex). Its own vertex
// normals where they suit the face; but where a vertex's normal is more than kCrease from a face's own direction (a
// sharp corner whose normal is the average of faces facing far apart, as a collapsed pole is), that face's corner is
// shaded from the faces at that place within kCrease of it only, so a big triangle is not darkened along its length.
// The mesh itself is not changed.
DisplayMesh displayOfMeshObject(const ON_Mesh& m)
{
    constexpr double kCrease = 40.0 * ON_PI / 180.0;
    DisplayMesh d = displayOf(m);
    const size_t nf = d.faces.size();
    auto cornerCount = [&](size_t f) { return d.faces[f][3] == d.faces[f][2] ? 3 : 4; };
    std::vector<ON_3dVector> fn(nf, ON_3dVector::ZeroVector);
    for (size_t f = 0; f < nf; ++f) {
        const int n = cornerCount(f);
        ON_3dVector a = ON_3dVector::ZeroVector;  // Newell's normal: the polygon's area direction
        for (int k = 0; k < n; ++k) {
            const ON_3dPoint& p = d.vertices[size_t(d.faces[f][size_t(k)])];
            const ON_3dPoint& q = d.vertices[size_t(d.faces[f][size_t((k + 1) % n)])];
            a.x += (p.y - q.y) * (p.z + q.z);
            a.y += (p.z - q.z) * (p.x + q.x);
            a.z += (p.x - q.x) * (p.y + q.y);
        }
        if (a.Unitize()) fn[f] = a;
    }
    // The faces at each place (vertices at the same position count as one place), with each face's angle there.
    std::map<std::array<double, 3>, std::vector<std::pair<size_t, double>>> at;
    auto key = [&](int v) { const ON_3dPoint& p = d.vertices[size_t(v)]; return std::array<double, 3>{p.x, p.y, p.z}; };
    auto cornerAngle = [&](size_t f, int k) {
        const int n = cornerCount(f);
        const ON_3dPoint& p = d.vertices[size_t(d.faces[f][size_t(k)])];
        ON_3dVector u = d.vertices[size_t(d.faces[f][size_t((k + 1) % n)])] - p;
        ON_3dVector w = d.vertices[size_t(d.faces[f][size_t((k + n - 1) % n)])] - p;
        if (!u.Unitize() || !w.Unitize()) return 0.0;
        return std::acos(std::clamp(u * w, -1.0, 1.0));
    };
    const double cosCrease = std::cos(kCrease);
    // Roadmap 15: that table only for the places that need it. It was filled for every corner of every face before
    // anything was known to need it (two million faces: 0.6 s of this function's 0.84 s, on a mesh with no such corner
    // at all: every display of a dense mesh paid it, and so did leaving Sculpt and each Undo of a stroke). First the
    // vertices some face's corner does not suit; then the faces at their places, in the order they always were listed.
    {
        std::vector<char> here(d.vertices.size(), 0);
        bool any = false;
        for (size_t f = 0; f < nf; ++f) {
            if (fn[f].IsZero()) continue;
            for (int k = 0; k < cornerCount(f); ++k) {
                const int v = d.faces[f][size_t(k)];
                if (d.normals[size_t(v)] * fn[f] >= cosCrease) continue;
                if (!here[size_t(v)]) here[size_t(v)] = 1, at.try_emplace(key(v)), any = true;
            }
        }
        if (!any) return d;
        for (size_t v = 0; v < here.size(); ++v)  // the other vertices at those places
            if (!here[v] && at.count(key(int(v)))) here[v] = 1;
        for (size_t f = 0; f < nf; ++f)
            for (int k = 0; k < cornerCount(f); ++k) {
                const int v = d.faces[f][size_t(k)];
                if (here[size_t(v)]) at.find(key(v))->second.push_back({f, cornerAngle(f, k)});
            }
    }
    std::map<std::pair<int, std::array<long long, 3>>, int> made;  // (vertex, rounded normal) -> its copy
    for (size_t f = 0; f < nf; ++f) {
        if (fn[f].IsZero()) continue;
        for (int k = 0; k < cornerCount(f); ++k) {
            const int v = d.faces[f][size_t(k)];
            if (d.normals[size_t(v)] * fn[f] >= cosCrease) continue;  // its own normal suits this face
            ON_3dVector n = ON_3dVector::ZeroVector;
            for (const auto& [g, angle] : at[key(v)])
                if (!fn[g].IsZero() && fn[g] * fn[f] >= cosCrease) n += angle * fn[g];
            if (!n.Unitize()) n = fn[f];
            const std::array<long long, 3> r{std::llround(n.x * 1e6), std::llround(n.y * 1e6), std::llround(n.z * 1e6)};
            auto [it, isNew] = made.try_emplace({v, r}, int(d.vertices.size()));
            if (isNew) {
                d.vertices.push_back(d.vertices[size_t(v)]);
                d.normals.push_back(n);
            }
            d.faces[f][size_t(k)] = it->second;
            if (k == 2 && cornerCount(f) == 3) d.faces[f][3] = it->second;
        }
    }
    if (made.empty()) return d;
    // Vertices no face uses any more (every corner of theirs took a copy) are left out.
    std::vector<int> to(d.vertices.size(), -1);
    DisplayMesh out;
    for (auto& f : d.faces)
        for (int& v : f) {
            if (to[size_t(v)] < 0) {
                to[size_t(v)] = int(out.vertices.size());
                out.vertices.push_back(d.vertices[size_t(v)]);
                out.normals.push_back(d.normals[size_t(v)]);
            }
            v = to[size_t(v)];
        }
    out.faces = std::move(d.faces);
    return out;
}

namespace {
using MeshCache = std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const DisplayMesh>>>;
std::pair<std::mutex, MeshCache>& zebraCache()
{
    static std::pair<std::mutex, MeshCache> c;
    return c;
}
// The display meshes (card undo_edit_more: ClearAllMeshes lets go of them all).
std::pair<std::mutex, MeshCache>& displayCache()
{
    static std::pair<std::mutex, MeshCache> c;
    return c;
}
std::pair<std::mutex, MeshCache>& subdDisplayCache()
{
    static std::pair<std::mutex, MeshCache> c;
    return c;
}
using FaceMeshCache =
    std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const std::vector<DisplayMesh>>>>;
std::pair<std::mutex, FaceMeshCache>& faceMeshCache()
{
    static std::pair<std::mutex, FaceMeshCache> c;
    return c;
}
// Batch 20, render_leftovers card: surfaces at their object's own display mesh precision.
struct OwnMeshEntry {
    std::weak_ptr<const ON_Geometry> geometry;
    DisplayPrecision precision;
    std::shared_ptr<const DisplayMesh> mesh;
};
std::pair<std::mutex, std::unordered_map<const ON_Geometry*, OwnMeshEntry>>& ownMeshCache()
{
    static std::pair<std::mutex, std::unordered_map<const ON_Geometry*, OwnMeshEntry>> c;
    return c;
}

// Card MEM1: each let go as soon as its geometry is (core/CacheRegistry.h), not only when that cache next makes a mesh.
size_t meshBytesOf(const std::shared_ptr<const DisplayMesh>& m) { return m ? meshBytes(*m) : 0; }
const bool kMeshCachesRegistered = [] {
    registerCache([](bool s) { auto& c = displayCache(); return sweepWeakMap("display meshes", c.first, c.second, s, meshBytesOf); });
    registerCache([](bool s) { auto& c = subdDisplayCache(); return sweepWeakMap("SubD display meshes", c.first, c.second, s, meshBytesOf, false); });
    registerCache([](bool s) { auto& c = zebraCache(); return sweepWeakMap("zebra meshes", c.first, c.second, s, meshBytesOf); });
    registerCache([](bool s) {
        auto& c = faceMeshCache();
        return sweepWeakMap("face meshes (picking)", c.first, c.second, s, [](const std::shared_ptr<const std::vector<DisplayMesh>>& v) {
            size_t b = 0;
            if (v)
                for (const DisplayMesh& d : *v) b += meshBytes(d);
            return b;
        });
    });
    registerCache([](bool s) {
        auto& [m, cache] = ownMeshCache();
        CacheUse u;
        u.name = "own-precision meshes";
        std::lock_guard<std::mutex> lock(m);
        for (auto e = cache.begin(); e != cache.end();) {
            const size_t b = meshBytesOf(e->second.mesh);
            const bool gone = e->second.geometry.expired() || (s && sweepDrops(e->second.geometry.lock().get()));
            if (gone) ++u.gone, u.goneBytes += b;
            if (gone && s) {
                e = cache.erase(e);
                continue;
            }
            ++u.entries, u.bytes += b;
            ++e;
        }
        return u;
    });
    return true;
}();
}  // namespace

size_t clearDisplayMeshes(size_t* count)
{
    size_t bytes = 0, n = 0;
    for (auto* c : {&displayCache(), &subdDisplayCache()}) {
        std::lock_guard<std::mutex> lock(c->first);
        for (const auto& [k, v] : c->second)
            if (v.second && !v.first.expired()) bytes += meshBytes(*v.second), ++n;
        c->second.clear();
    }
    {
        auto& [m, cache] = faceMeshCache();
        std::lock_guard<std::mutex> lock(m);
        for (const auto& [k, v] : cache)
            if (v.second && !v.first.expired())
                for (const DisplayMesh& d : *v.second) bytes += meshBytes(d);
        cache.clear();
    }
    {
        auto& [m, cache] = ownMeshCache();
        std::lock_guard<std::mutex> lock(m);
        for (const auto& [k, v] : cache)
            if (v.mesh && !v.geometry.expired()) bytes += meshBytes(*v.mesh), ++n;
        cache.clear();
    }
    bytes += clearZebraMeshes();
    if (count) *count = n;
    return bytes;
}

size_t meshBytes(const DisplayMesh& m)
{
    return m.vertices.size() * sizeof(ON_3dPoint) + m.normals.size() * sizeof(ON_3dVector) + m.faces.size() * sizeof(m.faces[0]);
}

size_t clearZebraMeshes()
{
    auto& [m, cache] = zebraCache();
    std::lock_guard<std::mutex> lock(m);
    size_t bytes = 0;
    for (const auto& [k, v] : cache)
        if (v.second) bytes += meshBytes(*v.second);
    cache.clear();
    return bytes;
}

namespace {
std::atomic<unsigned>& refreshGeneration()
{
    static std::atomic<unsigned> g{0};
    return g;
}
}  // namespace

void refreshDisplayMeshes() { ++refreshGeneration(); }

std::shared_ptr<const DisplayMesh> cachedZebraMesh(const std::shared_ptr<const ON_Geometry>& g)
{
    const auto* b = g ? ON_Brep::Cast(g.get()) : nullptr;
    if (!b) return cachedMesh(g);  // a mesh object is drawn as it is
    auto& [m, cache] = zebraCache();
    std::lock_guard<std::mutex> lock(m);
    static unsigned refreshedAt = 0;  // RefreshShade: all made again
    if (refreshedAt != refreshGeneration()) cache.clear(), refreshedAt = refreshGeneration();
    auto it = cache.find(g.get());
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    {
        static size_t sweptAt = 0;  // card PERF-DWG
        sweepGoneAsItGrows(cache, sweptAt, [](const auto& v) { return v.first.expired(); });
    }
    MeshSettings set = displaySettings(*b);
    set.maxAngle = 5;
    auto mesh = std::make_shared<const DisplayMesh>(displayOf(closedMesh(*b, set)));
    cache[g.get()] = {g, mesh};
    return mesh;
}

// Card 77M: DisplayMesh::poleFlats, for the faces whose surface has a pole: at it the mesh has as many points as
// triangles, one place with the directions round it, and each triangle holds one of them. Two triangles side by side there
// share their other corner only: the flat triangle between them is the two points and that corner.
static DisplayMesh withPoleFlats(DisplayMesh m, const ON_Brep& b)
{
    std::vector<ON_3dPoint> poles;
    for (int i = 0; i < b.m_T.Count(); ++i) {
        const ON_BrepTrim& t = b.m_T[i];
        if (t.m_trim_index >= 0 && t.m_type == ON_BrepTrim::singular && t.Vertex(0)) poles.push_back(t.Vertex(0)->point);
    }
    if (poles.empty()) return m;
    std::sort(poles.begin(), poles.end(), [](const ON_3dPoint& p, const ON_3dPoint& q) { return p.x < q.x; });
    const double near = 1e-9 * std::max(1.0, b.BoundingBox().Diagonal().Length());
    std::vector<int> poleOf(m.vertices.size(), -1);
    for (size_t i = 0; i < m.vertices.size(); ++i) {
        const ON_3dPoint& p = m.vertices[i];
        auto it = std::lower_bound(poles.begin(), poles.end(), p.x - near, [](const ON_3dPoint& q, double x) { return q.x < x; });
        for (; it != poles.end() && it->x <= p.x + near && poleOf[i] < 0; ++it)
            if (it->DistanceTo(p) <= near) poleOf[i] = int(it - poles.begin());
    }
    std::map<std::pair<int, int>, int> seen;  // the pole and the other corner: the pole's point in the first triangle
    for (const auto& f : m.faces) {
        const int n = f[2] == f[3] ? 3 : 4;
        for (int k = 0; k < n; ++k)
            for (const auto& [at, other] : {std::pair(f[size_t(k)], f[size_t((k + 1) % n)]), std::pair(f[size_t((k + 1) % n)], f[size_t(k)])}) {
                if (poleOf[size_t(at)] < 0 || poleOf[size_t(other)] == poleOf[size_t(at)]) continue;
                const auto [it, fresh] = seen.try_emplace({poleOf[size_t(at)], other}, at);
                if (!fresh && it->second != at) m.poleFlats.push_back({it->second, at, other});
            }
    }
    return m;
}

// Card 77M: a brep marked as many planar facets standing for round forms (a style's columns and balusters; Picking.cpp
// isFaceted) draws no seams where they turn by less than 25 degrees, and flat facets have no outline: a column came out
// as its foot's ring alone. Its points' directions shared across those seams, as on a smooth face.
static DisplayMesh withFacetsSmooth(DisplayMesh m, const ON_Brep& b)
{
    ON_wString facets;
    if (!b.GetUserString(L"DNURBS.Facets", facets)) return m;
    const double cell = 1e-6 * std::max(1e-6, b.BoundingBox().Diagonal().Length());
    std::map<std::array<long long, 3>, std::vector<int>> at;
    for (size_t i = 0; i < m.vertices.size(); ++i) {
        const ON_3dPoint& p = m.vertices[i];
        at[{std::llround(p.x / cell), std::llround(p.y / cell), std::llround(p.z / cell)}].push_back(int(i));
    }
    const auto flat = m.normals;
    for (const auto& [place, points] : at) {
        if (points.size() < 2) continue;
        for (int i : points) {
            ON_3dVector sum(0, 0, 0);
            std::vector<ON_3dVector> taken;  // a face's triangles meeting here count once
            for (int j : points) {
                const ON_3dVector n(flat[size_t(j)]);
                if (n * ON_3dVector(flat[size_t(i)]) <= 0.906) continue;
                if (std::any_of(taken.begin(), taken.end(), [&](const ON_3dVector& t) { return t * n > 0.999999; })) continue;
                taken.push_back(n);
                sum += n;
            }
            if (sum.Unitize()) m.normals[size_t(i)] = sum;
        }
    }
    return m;
}

std::shared_ptr<const DisplayMesh> cachedMesh(const std::shared_ptr<const ON_Geometry>& g)
{
    const auto* b = g ? ON_Brep::Cast(g.get()) : nullptr;
    const auto* me = g ? ON_Mesh::Cast(g.get()) : nullptr;
    // A SubD (docs/commands/subd_basics.md): its smooth surface (or flat control net), made once in SubD.cpp.
    if (!b && !me && g && ON_SubD::Cast(g.get())) {
        auto& [sm, sc] = subdDisplayCache();
        static unsigned madeAt = 0;  // the SubD panel's level (docs/commands/subd_panel_display.md)
        std::lock_guard<std::mutex> lock(sm);
        static unsigned refreshedAt = 0;  // RefreshShade
        if (madeAt != subdViewGeneration() || refreshedAt != refreshGeneration()) sc.clear(), madeAt = subdViewGeneration(), refreshedAt = refreshGeneration();
        auto it = sc.find(g.get());
        if (it != sc.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
        for (auto e = sc.begin(); e != sc.end();) e = e->second.first.expired() ? sc.erase(e) : std::next(e);
        const auto sm2 = cachedSubDMesh(g);
        if (!sm2) return nullptr;
        auto mesh = std::make_shared<const DisplayMesh>(displayOf(*sm2));
        sc[g.get()] = {g, mesh};
        return mesh;
    }
    if (!b && !me) return nullptr;
    // Keyed by the geometry; an entry dies with it (weak pointer), so stale entries are swept now and then.
    auto& [m, cache] = displayCache();
    std::lock_guard<std::mutex> lock(m);
    static unsigned refreshedAt = 0;  // RefreshShade: all made again
    if (refreshedAt != refreshGeneration()) cache.clear(), refreshedAt = refreshGeneration();
    auto it = cache.find(g.get());
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    {
        static size_t sweptAt = 0;  // card PERF-DWG
        sweepGoneAsItGrows(cache, sweptAt, [](const auto& v) { return v.first.expired(); });
    }
    // Surfaces and polysurfaces: the closed mesh (faces share their edges' points, so no hairline gaps
    // along the edges), at the display's settings (docs/commands/mesh_and_export.md).
    // ---- batch 15, terrain card (docs/commands/terrain.md): a terrain straight from its grid (sculpting replaces it at
    // every move, and the general mesh path is far too slow for half a million cells).
    if (me && isTerrain(*me)) {
        auto mesh = std::make_shared<const DisplayMesh>(terrainDisplayMesh(*me));
        cache[g.get()] = {g, mesh};
        return mesh;
    }
    auto mesh = std::make_shared<const DisplayMesh>(me ? displayOfMeshObject(*me) : withFacetsSmooth(withPoleFlats(displayOf(closedMesh(*b, displaySettings(*b))), *b), *b));
    cache[g.get()] = {g, mesh};
    return mesh;
}

void prepareDisplayMeshes(const std::vector<std::shared_ptr<const ON_Geometry>>& geometry)
{
    std::vector<std::shared_ptr<const ON_Geometry>> todo;
    {
        auto& [m, cache] = displayCache();
        std::lock_guard<std::mutex> lock(m);
        for (const auto& g : geometry) {
            if (!g || !ON_Brep::Cast(g.get())) continue;
            auto it = cache.find(g.get());
            if (it == cache.end() || it->second.first.lock() != g) todo.push_back(g);
        }
    }
    if (todo.size() < 16) return;  // a few: made when first drawn, as before
    std::vector<std::shared_ptr<const DisplayMesh>> made(todo.size());
    std::atomic<size_t> next{0};
    auto work = [&] {
        for (size_t i; (i = next++) < todo.size();) {
            const ON_Brep& b = *ON_Brep::Cast(todo[i].get());
            made[i] = std::make_shared<const DisplayMesh>(withFacetsSmooth(withPoleFlats(displayOf(closedMesh(b, displaySettings(b))), b), b));
        }
    };
    const unsigned n = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    std::vector<std::thread> threads;
    for (unsigned t = 1; t < n; ++t) threads.emplace_back(work);
    work();
    for (auto& t : threads) t.join();
    auto& [m, cache] = displayCache();
    std::lock_guard<std::mutex> lock(m);
    for (size_t i = 0; i < todo.size(); ++i)
        if (auto it = cache.find(todo[i].get()); it == cache.end() || it->second.first.lock() != todo[i]) cache[todo[i].get()] = {todo[i], made[i]};
}

// ---- batch 20, render_leftovers card (docs/commands/render_leftovers.md): a surface or polysurface object's own display
// mesh precision. Kept apart from the others, keyed by the geometry, made again when the precision asked for changes.
std::shared_ptr<const DisplayMesh> cachedMesh(const std::shared_ptr<const ON_Geometry>& g, const DisplayPrecision* own)
{
    const auto* b = g && own ? ON_Brep::Cast(g.get()) : nullptr;
    if (!b) return cachedMesh(g);  // meshes and SubDs show their own faces
    auto& [m, cache] = ownMeshCache();
    std::lock_guard<std::mutex> lock(m);
    static unsigned refreshedAt = 0;  // RefreshShade, ClearAllMeshes
    if (refreshedAt != refreshGeneration()) cache.clear(), refreshedAt = refreshGeneration();
    auto it = cache.find(g.get());
    if (it != cache.end() && it->second.precision == *own && !it->second.geometry.expired() && it->second.geometry.lock() == g)
        return it->second.mesh;
    for (auto e = cache.begin(); e != cache.end();) e = e->second.geometry.expired() ? cache.erase(e) : std::next(e);
    auto mesh = std::make_shared<const DisplayMesh>(withFacetsSmooth(withPoleFlats(displayOf(closedMesh(*b, displaySettings(*b, *own))), *b), *b));
    cache[g.get()] = {g, *own, mesh};
    return mesh;
}

// ---- batch 18, sculpt card (docs/commands/sculpt.md)
void seedDisplayMesh(const std::shared_ptr<const ON_Geometry>& g, std::shared_ptr<const DisplayMesh> mesh)
{
    if (!g || !mesh) return;
    auto& [m, cache] = ON_SubD::Cast(g.get()) ? subdDisplayCache() : displayCache();
    std::lock_guard<std::mutex> lock(m);
    // The meshes of geometry gone are let go now: a brush puts a new one in at every move.
    for (auto e = cache.begin(); e != cache.end();) e = e->second.first.expired() ? cache.erase(e) : std::next(e);
    cache[g.get()] = {g, std::move(mesh)};
}

void forgetGoneDisplayMeshes()
{
    auto& [m, cache] = displayCache();
    std::lock_guard<std::mutex> lock(m);
    for (auto e = cache.begin(); e != cache.end();) e = e->second.first.expired() ? cache.erase(e) : std::next(e);
}

std::shared_ptr<const std::vector<DisplayMesh>> cachedFaceMeshes(const std::shared_ptr<const ON_Geometry>& g)
{
    const auto* b = g ? ON_Brep::Cast(g.get()) : nullptr;
    if (!b) return nullptr;
    auto& [m, cache] = faceMeshCache();
    std::lock_guard<std::mutex> lock(m);
    auto it = cache.find(g.get());
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    {
        static size_t sweptAt = 0;  // card PERF-DWG
        sweepGoneAsItGrows(cache, sweptAt, [](const auto& v) { return v.first.expired(); });
    }
    auto meshes = std::make_shared<std::vector<DisplayMesh>>();
    const MeshSettings set = displaySettings(*b);
    for (int fi = 0; fi < b->m_F.Count(); ++fi) {
        std::unique_ptr<ON_Brep> one(b->DuplicateFace(fi, false));
        meshes->push_back(one ? meshBrep(*one, set) : DisplayMesh{});
    }
    cache[g.get()] = {g, meshes};
    return meshes;
}

// ---- batch 18, sculpt card (docs/commands/sculpt.md, 修正 2026-11-17)
std::vector<std::uint32_t> displayMeshEdges(const DisplayMesh& m)
{
    // A side shared by two faces is kept from the face where it runs from the lower index up (the other face runs it the
    // other way); a side seen only running down (an open side, or two faces facing opposite ways) is kept as well.
    std::vector<std::uint32_t> lines;
    lines.reserve(m.faces.size() * 4);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> down;
    for (const auto& fc : m.faces) {
        const int n = fc[2] == fc[3] ? 3 : 4;
        for (int k = 0; k < n; ++k) {
            const auto a = std::uint32_t(fc[size_t(k)]), b = std::uint32_t(fc[size_t((k + 1) % n)]);
            if (a == b) continue;
            if (a < b) lines.insert(lines.end(), {a, b});
            else down.push_back({b, a});
        }
    }
    if (!down.empty()) {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> up;
        up.reserve(lines.size() / 2);
        for (size_t k = 0; k + 1 < lines.size(); k += 2) up.push_back({lines[k], lines[k + 1]});
        std::sort(up.begin(), up.end());
        std::sort(down.begin(), down.end());
        down.erase(std::unique(down.begin(), down.end()), down.end());
        for (const auto& e : down)
            if (!std::binary_search(up.begin(), up.end(), e)) lines.insert(lines.end(), {e.first, e.second});
    }
    return lines;
}

}  // namespace dn
