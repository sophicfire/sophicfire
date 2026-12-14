// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Hatch.h"
#include "core/CacheRegistry.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

namespace dn {

const std::vector<ON_HatchPattern>& standardHatchPatterns()
{
    static const std::vector<ON_HatchPattern> list = [] {
        std::vector<ON_HatchPattern> v;
        int i = 0;
        for (const ON_HatchPattern* p : {&ON_HatchPattern::Solid, &ON_HatchPattern::Hatch1, &ON_HatchPattern::Hatch2,
                                         &ON_HatchPattern::Hatch3, &ON_HatchPattern::HatchDash, &ON_HatchPattern::Grid,
                                         &ON_HatchPattern::Grid60, &ON_HatchPattern::Plus, &ON_HatchPattern::Squares}) {
            ON_HatchPattern c(*p);
            c.SetIndex(i++);
            v.push_back(c);
        }
        return v;
    }();
    return list;
}

bool fillsSolid(const ON_HatchPattern& p) { return p.FillType() != ON_HatchPattern::HatchFillType::Lines || p.HatchLineCount() == 0; }

namespace {

// A curve as points, its corners kept: straight spans by their ends, curved ones finely.
std::vector<ON_3dPoint> samples(const ON_Curve& c)
{
    std::vector<ON_3dPoint> out;
    ON_Polyline pl;
    if (c.IsPolyline(&pl) >= 2) {
        for (int i = 0; i < pl.Count(); ++i) out.push_back(pl[i]);
        return out;
    }
    ON_NurbsCurve n;
    if (!c.GetNurbForm(n)) {
        const ON_Interval d = c.Domain();
        for (int i = 0; i <= 128; ++i) out.push_back(c.PointAt(d.ParameterAt(i / 128.0)));
        return out;
    }
    const int spans = n.SpanCount();
    std::vector<double> knots(size_t(spans + 1));
    n.GetSpanVector(knots.data());
    out.push_back(n.PointAtStart());
    for (int s = 0; s < spans; ++s) {
        const int steps = n.Degree() == 1 ? 1 : 24;
        for (int k = 1; k <= steps; ++k) out.push_back(n.PointAt(knots[size_t(s)] + (knots[size_t(s + 1)] - knots[size_t(s)]) * k / steps));
    }
    return out;
}

using Poly = std::vector<ON_2dPoint>;

double signedArea(const Poly& p)
{
    double a = 0;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) a += p[j].x * p[i].y - p[i].x * p[j].y;
    return a / 2;
}

bool inside(const Poly& p, const ON_2dPoint& q)
{
    bool in = false;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
        if ((p[i].y > q.y) != (p[j].y > q.y) && q.x < (p[j].x - p[i].x) * (q.y - p[i].y) / (p[j].y - p[i].y) + p[i].x) in = !in;
    return in;
}

Poly polyIn(const ON_Plane& pl, const ON_Curve& c)
{
    Poly out;
    for (const ON_3dPoint& p : samples(c)) {
        double x = 0, y = 0;
        pl.ClosestPointTo(p, &x, &y);
        out.push_back(ON_2dPoint(x, y));
    }
    if (out.size() > 1 && out.front().DistanceTo(out.back()) < 1e-12) out.pop_back();
    return out;
}

// The plane a hatch lies in: the construction plane's directions where the curves are parallel to it, otherwise the
// curve's own plane; through the curve.
ON_Plane hatchPlane(const ON_Plane& curvePlane, const ON_Plane& cplane)
{
    if (std::abs(curvePlane.zaxis * cplane.zaxis) < 1 - 1e-9) return curvePlane;
    // Keep the construction plane's axes; just move it onto the curves' plane.
    ON_Plane pl = cplane;
    pl.SetOrigin(cplane.origin + cplane.zaxis * ((curvePlane.origin - cplane.origin) * cplane.zaxis));
    return pl;
}

}  // namespace

std::vector<std::unique_ptr<ON_Hatch>> makeHatches(const std::vector<const ON_Curve*>& curves, const ON_Plane& cplane,
                                                   int patternIndex, double rotation, double scale, double tol, int* skipped)
{
    std::vector<std::unique_ptr<ON_Hatch>> out;
    int skip = 0;
    // Closed planar curves, gathered by plane.
    struct Group {
        ON_Plane plane;
        std::vector<const ON_Curve*> curves;
    };
    std::vector<Group> groups;
    for (const ON_Curve* c : curves) {
        ON_Plane pl;
        if (!c || !c->IsClosed() || !c->IsPlanar(&pl, tol)) {
            ++skip;
            continue;
        }
        bool placed = false;
        for (Group& g : groups)
            if (std::abs(g.plane.zaxis * pl.zaxis) > 1 - 1e-6 && std::abs((pl.origin - g.plane.origin) * g.plane.zaxis) <= tol) {
                g.curves.push_back(c);
                placed = true;
                break;
            }
        if (!placed) groups.push_back({hatchPlane(pl, cplane), {c}});
    }
    for (const Group& g : groups) {
        const size_t n = g.curves.size();
        std::vector<Poly> polys(n);
        for (size_t i = 0; i < n; ++i) polys[i] = polyIn(g.plane, *g.curves[i]);
        // How deep each loop lies: the loops it is inside. Its parent: the smallest of them.
        std::vector<int> depth(n, 0), parent(n, -1);
        std::vector<double> area(n);
        for (size_t i = 0; i < n; ++i) area[i] = std::abs(signedArea(polys[i]));
        for (size_t i = 0; i < n; ++i) {
            if (polys[i].size() < 3) continue;
            for (size_t j = 0; j < n; ++j) {
                if (i == j || polys[j].size() < 3 || area[j] <= area[i]) continue;
                if (inside(polys[j], polys[i][0])) {
                    ++depth[i];
                    if (parent[i] < 0 || area[j] < area[size_t(parent[i])]) parent[i] = int(j);
                }
            }
        }
        for (size_t i = 0; i < n; ++i) {
            if (depth[i] % 2 || polys[i].size() < 3 || area[i] <= tol * tol) continue;
            // An outline (counter-clockwise in the plane) and its holes (clockwise), as 2d curves in the plane.
            std::vector<std::unique_ptr<ON_Curve>> loops;
            auto add = [&](size_t k, bool outer) {
                std::unique_ptr<ON_Curve> c(g.curves[k]->DuplicateCurve());
                ON_Xform to;
                to.Rotation(g.plane, ON_xy_plane);  // world to the plane's own coordinates
                c->Transform(to);
                c->ChangeDimension(2);
                if ((signedArea(polys[k]) > 0) != outer) c->Reverse();
                loops.push_back(std::move(c));
            };
            add(i, true);
            for (size_t k = 0; k < n; ++k)
                if (parent[k] == int(i) && depth[k] == depth[i] + 1) add(k, false);
            ON_SimpleArray<const ON_Curve*> list;
            for (const auto& c : loops) list.Append(c.get());
            auto h = std::make_unique<ON_Hatch>();
            if (!h->Create(g.plane, list, patternIndex, rotation, scale)) continue;
            h->SetBasePoint(ON_2dPoint(0, 0));
            if (h->IsValid()) out.push_back(std::move(h));
        }
    }
    if (skipped) *skipped = skip;
    return out;
}

std::vector<std::vector<ON_3dPoint>> hatchLoops(const ON_Hatch& h)
{
    std::vector<std::vector<ON_3dPoint>> out;
    for (int i = 0; i < h.LoopCount(); ++i) {
        std::unique_ptr<ON_Curve> c(h.LoopCurve3d(i));
        if (!c) continue;
        auto pts = samples(*c);
        if (pts.size() > 1 && pts.front().DistanceTo(pts.back()) > 1e-12) pts.push_back(pts.front());
        out.push_back(std::move(pts));
    }
    return out;
}

double hatchArea(const ON_Hatch& h)
{
    double a = 0;
    for (int i = 0; i < h.LoopCount(); ++i) {
        const ON_HatchLoop* l = h.Loop(i);
        if (!l || !l->Curve()) continue;
        Poly p;
        for (const ON_3dPoint& q : samples(*l->Curve())) p.push_back(ON_2dPoint(q.x, q.y));
        if (p.size() > 1 && p.front().DistanceTo(p.back()) < 1e-12) p.pop_back();
        a += (l->Type() == ON_HatchLoop::ltOuter ? 1 : -1) * std::abs(signedArea(p));
    }
    return a;
}

std::vector<std::vector<ON_3dPoint>> hatchLines(const ON_Hatch& h, const ON_HatchPattern& pattern, int maxLines)
{
    std::vector<std::vector<ON_3dPoint>> out;
    if (fillsSolid(pattern)) return out;
    const ON_Plane& pl = h.Plane();
    // The loops in the hatch's plane (its loop curves are 2d already), as edges.
    std::vector<std::pair<ON_2dPoint, ON_2dPoint>> edges;
    ON_BoundingBox box;
    for (int i = 0; i < h.LoopCount(); ++i) {
        const ON_HatchLoop* l = h.Loop(i);
        if (!l || !l->Curve()) continue;
        Poly p;
        for (const ON_3dPoint& q : samples(*l->Curve())) p.push_back(ON_2dPoint(q.x, q.y));
        for (size_t k = 0; k + 1 < p.size(); ++k) {
            edges.push_back({p[k], p[k + 1]});
            box.Set(ON_3dPoint(p[k].x, p[k].y, 0), true);
        }
        if (!p.empty()) edges.push_back({p.back(), p.front()});
    }
    if (edges.empty() || !box.IsValid()) return out;
    const double scale = h.PatternScale() > 0 ? h.PatternScale() : 1;
    const double turn = h.PatternRotation();
    const ON_2dPoint base0 = h.BasePoint2d();
    const ON_2dPoint corners[4] = {ON_2dPoint(box.m_min.x, box.m_min.y), ON_2dPoint(box.m_max.x, box.m_min.y), ON_2dPoint(box.m_max.x, box.m_max.y),
                                   ON_2dPoint(box.m_min.x, box.m_max.y)};
    // How many lines each family needs, all together: thinned out evenly when too many.
    struct Family {
        ON_2dVector d, nrm;
        ON_2dPoint base;
        ON_2dVector off;  // the step from one line to the next
        double lo = 0, hi = 0;
        std::vector<double> dashes;
    };
    std::vector<Family> fams;
    double total = 0;
    for (int f = 0; f < pattern.HatchLineCount(); ++f) {
        const ON_HatchLine* hl = pattern.HatchLine(f);
        if (!hl) continue;
        const double a = hl->AngleRadians() + turn;
        Family fam;
        fam.d = ON_2dVector(std::cos(a), std::sin(a));
        fam.nrm = ON_2dVector(-std::sin(a), std::cos(a));
        // The pattern's base and step, turned with the line (the pattern turned by the hatch's rotation) and scaled.
        const ON_2dPoint b = hl->Base();
        const double ct = std::cos(turn), st = std::sin(turn);
        fam.base = base0 + ON_2dVector((b.x * ct - b.y * st) * scale, (b.x * st + b.y * ct) * scale);
        const ON_2dVector o = hl->Offset();
        fam.off = (o.x * fam.d + o.y * fam.nrm) * scale;
        const double step = fam.off * fam.nrm;
        if (std::abs(step) < 1e-12) continue;
        double mn = ON_DBL_MAX, mx = -ON_DBL_MAX;
        for (const auto& c : corners) {
            const double v = (c - fam.base) * fam.nrm / step;
            mn = std::min(mn, v), mx = std::max(mx, v);
        }
        fam.lo = std::floor(mn), fam.hi = std::ceil(mx);
        for (int k = 0; k < hl->DashCount(); ++k) fam.dashes.push_back(hl->Dash(k) * scale);
        total += fam.hi - fam.lo + 1;
        fams.push_back(fam);
    }
    const int every = total > maxLines ? int(std::ceil(total / maxLines)) : 1;
    for (const Family& fam : fams) {
        double period = 0;
        for (double d : fam.dashes) period += std::abs(d);
        for (double k = fam.lo; k <= fam.hi; k += every) {
            const ON_2dPoint o = fam.base + k * fam.off;  // this line's origin
            // Where it crosses the loops, along it: inside between pairs.
            std::vector<double> ts;
            for (const auto& [p, q] : edges) {
                const double sp = (p - o) * fam.nrm, sq = (q - o) * fam.nrm;
                if ((sp > 0) == (sq > 0)) continue;
                const double u = sp / (sp - sq);
                const ON_2dPoint x = p + u * (q - p);
                ts.push_back((x - o) * fam.d);
            }
            std::sort(ts.begin(), ts.end());
            for (size_t i = 0; i + 1 < ts.size(); i += 2) {
                const double t0 = ts[i], t1 = ts[i + 1];
                auto emit = [&](double a, double b) {
                    if (b - a <= 1e-12 && !(b == a)) return;
                    const ON_2dPoint p = o + a * fam.d, q = o + b * fam.d;
                    out.push_back({pl.PointAt(p.x, p.y), pl.PointAt(q.x, q.y)});
                };
                if (fam.dashes.empty() || period <= 1e-12) {
                    emit(t0, t1);
                    continue;
                }
                // Dashes (positive), gaps (negative) and dots (zero), repeating from the line's origin.
                double t = std::floor(t0 / period) * period;
                const double dot = std::max(period * 0.02, 1e-6);
                while (t < t1) {
                    for (double d : fam.dashes) {
                        const double len = std::abs(d);
                        if (d >= 0) {
                            const double a = std::max(t, t0), b = std::min(t + (d == 0 ? dot : len), t1);
                            if (b > a) emit(a, b);
                        }
                        t += len;
                        if (t >= t1) break;
                    }
                }
            }
        }
    }
    return out;
}

std::shared_ptr<const std::vector<std::vector<ON_3dPoint>>> cachedHatchLines(const std::shared_ptr<const ON_Geometry>& g,
                                                                               const ON_HatchPattern& pattern)
{
    const auto* h = g ? ON_Hatch::Cast(g.get()) : nullptr;
    if (!h) return nullptr;
    struct Entry {
        std::weak_ptr<const ON_Geometry> g;
        ON_UUID pattern;
        std::shared_ptr<const std::vector<std::vector<ON_3dPoint>>> lines;
    };
    static std::mutex m;
    static std::map<const ON_Geometry*, Entry> cache;
    std::lock_guard<std::mutex> lock(m);
    // Keyed by the pattern's id and lines: a table read from a file keeps its patterns' ids.
    ON_UUID key = pattern.Id();
    key.Data1 ^= ON__UINT32(pattern.HatchLineCount()) * 2654435761u;
    auto it = cache.find(g.get());
    if (it != cache.end() && !it->second.g.expired() && it->second.g.lock() == g && ON_UuidCompare(it->second.pattern, key) == 0) return it->second.lines;
    {
        static size_t sweptAt = 0;  // card PERF-DWG
        sweepGoneAsItGrows(cache, sweptAt, [](const auto& v) { return v.g.expired(); });
    }
    auto lines = std::make_shared<const std::vector<std::vector<ON_3dPoint>>>(hatchLines(*h, pattern));
    cache[g.get()] = {g, key, lines};
    return lines;
}

std::shared_ptr<const DisplayMesh> cachedHatchMesh(const std::shared_ptr<const ON_Geometry>& g)
{
    const auto* h = g ? ON_Hatch::Cast(g.get()) : nullptr;
    if (!h) return nullptr;
    struct Entry {
        std::weak_ptr<const ON_Geometry> g;
        std::shared_ptr<const ON_Geometry> brep;  // kept alive: cachedMesh keys on it
        std::shared_ptr<const DisplayMesh> mesh;
    };
    static std::mutex m;
    static std::map<const ON_Geometry*, Entry> cache;
    std::shared_ptr<const ON_Geometry> brep;
    {
        std::lock_guard<std::mutex> lock(m);
        auto it = cache.find(g.get());
        if (it != cache.end() && !it->second.g.expired() && it->second.g.lock() == g) return it->second.mesh;
        static size_t sweptAt = 0;  // card PERF-DWG
        sweepGoneAsItGrows(cache, sweptAt, [](const auto& v) { return v.g.expired(); });
    }
    brep.reset(h->BrepForm());
    auto mesh = brep ? cachedMesh(brep) : nullptr;
    std::lock_guard<std::mutex> lock(m);
    cache[g.get()] = {g, brep, mesh};
    return mesh;
}

}  // namespace dn
