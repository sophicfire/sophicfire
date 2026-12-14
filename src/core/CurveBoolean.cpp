// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveBoolean.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "core/CurveMath.h"

namespace dn {

namespace {

double signedArea(const std::vector<ON_2dPoint>& p)
{
    double a = 0;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) a += p[j].x * p[i].y - p[i].x * p[j].y;
    return a / 2;
}

bool insidePoly(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& q)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
        if ((poly[i].y > q.y) != (poly[j].y > q.y) &&
            q.x < (poly[j].x - poly[i].x) * (q.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
            in = !in;
    return in;
}

// A plane all the curves lie in, from their points.
bool commonPlane(const std::vector<const ON_Curve*>& curves, double tol, ON_Plane& plane)
{
    ON_3dPointArray pts;
    for (const ON_Curve* c : curves) {
        const ON_Interval d = c->Domain();
        for (int i = 0; i <= 32; ++i) pts.Append(c->PointAt(d.ParameterAt(i / 32.0)));
    }
    for (const ON_Curve* c : curves) {
        ON_Plane p;
        if (c->IsPlanar(&p, tol) && !c->IsLinear(tol)) {
            plane = p;
            break;
        }
        plane = ON_Plane::UnsetPlane;
    }
    if (!plane.IsValid()) {  // lines only: from three points not in a line
        if (pts.Count() < 3) return false;
        bool found = false;
        for (int i = 1; i < pts.Count() && !found; ++i)
            for (int j = i + 1; j < pts.Count() && !found; ++j) {
                const ON_3dVector n = ON_CrossProduct(pts[i] - pts[0], pts[j] - pts[0]);
                if (n.Length() > 1e-6 * (pts[i] - pts[0]).Length() * (pts[j] - pts[0]).Length() && n.Length() > tol * tol) {
                    plane = ON_Plane(pts[0], n);
                    found = true;
                }
            }
        if (!found) return false;
    }
    for (int i = 0; i < pts.Count(); ++i)
        if (std::abs(plane.DistanceTo(pts[i])) > 10 * tol) return false;
    return true;
}

}  // namespace

CurveRegions::CurveRegions(const std::vector<const ON_Curve*>& curves, double tol) : m_tol(tol)
{
    if (curves.empty()) {
        m_error = "No curves.";
        return;
    }
    if (!commonPlane(curves, tol, m_plane)) {
        m_error = "The curves are not in one plane.";
        return;
    }
    auto uv = [&](const ON_3dPoint& p) {
        double u = 0, v = 0;
        m_plane.ClosestPointTo(p, &u, &v);
        return ON_2dPoint(u, v);
    };
    // Where each curve is cut: at its crossings with the others (and, for a closed curve, nowhere else).
    std::vector<std::vector<double>> cuts(curves.size());
    for (size_t i = 0; i < curves.size(); ++i)
        for (size_t j = i + 1; j < curves.size(); ++j)
            for (const CurveHit& h : intersectCurves(*curves[i], *curves[j], tol)) {
                cuts[i].push_back(h.ta);
                cuts[j].push_back(h.tb);
            }
    auto vertexAt = [&](const ON_3dPoint& p) {
        for (size_t k = 0; k < m_vertices.size(); ++k)
            if (m_vertices[k].DistanceTo(p) <= 10 * tol) return int(k);
        m_vertices.push_back(p);
        return int(m_vertices.size() - 1);
    };
    for (size_t i = 0; i < curves.size(); ++i) {
        const ON_Curve& c = *curves[i];
        const ON_Interval d = c.Domain();
        std::vector<double>& t = cuts[i];
        std::sort(t.begin(), t.end());
        // Parameters too close (same point) or at the ends of an open curve add nothing.
        std::vector<double> ts;
        for (double x : t) {
            if (!c.IsClosed() && (c.PointAt(x).DistanceTo(c.PointAtStart()) <= 10 * tol || c.PointAt(x).DistanceTo(c.PointAtEnd()) <= 10 * tol))
                continue;
            if (!ts.empty() && c.PointAt(x).DistanceTo(c.PointAt(ts.back())) <= 10 * tol) continue;
            ts.push_back(x);
        }
        std::vector<std::unique_ptr<ON_Curve>> pieces;
        if (c.IsClosed()) {
            std::unique_ptr<ON_Curve> whole(c.DuplicateCurve());
            if (!ts.empty()) {
                whole->ChangeClosedCurveSeam(ts.front());
                const ON_Interval wd = whole->Domain();
                std::vector<double> inner;
                for (double x : ts) {
                    double s = x;
                    if (s < wd.Min()) s += d.Length();  // after the seam moved, later parameters run on past it
                    if (s > wd.Min() + 1e-12 && s < wd.Max() - 1e-12) inner.push_back(s);
                }
                std::sort(inner.begin(), inner.end());
                double a = wd.Min();
                for (double s : inner) {
                    std::unique_ptr<ON_Curve> p(whole->DuplicateCurve());
                    if (p->Trim(ON_Interval(a, s))) pieces.push_back(std::move(p));
                    a = s;
                }
                std::unique_ptr<ON_Curve> p(whole->DuplicateCurve());
                if (p->Trim(ON_Interval(a, wd.Max()))) pieces.push_back(std::move(p));
            } else {
                pieces.push_back(std::move(whole));
            }
        } else {
            double a = d.Min();
            for (double s : ts) {
                std::unique_ptr<ON_Curve> p(c.DuplicateCurve());
                if (p->Trim(ON_Interval(a, s))) pieces.push_back(std::move(p));
                a = s;
            }
            std::unique_ptr<ON_Curve> p(c.DuplicateCurve());
            if (p->Trim(ON_Interval(a, d.Max()))) pieces.push_back(std::move(p));
        }
        for (auto& p : pieces) {
            Edge e;
            e.a = vertexAt(p->PointAtStart());
            e.b = vertexAt(p->PointAtEnd());
            e.from = int(i);
            const ON_Interval pd = p->Domain();
            const int n = 48;
            for (int k = 0; k <= n; ++k) e.poly.push_back(uv(p->PointAt(pd.ParameterAt(double(k) / n))));
            // The same piece twice (overlapping curves): keep one.
            bool again = false;
            for (const Edge& o : m_edges) {
                const bool same = (o.a == e.a && o.b == e.b) || (o.a == e.b && o.b == e.a);
                if (same && o.poly[o.poly.size() / 2].DistanceTo(e.poly[e.poly.size() / 2]) <= 10 * tol) again = true;
            }
            if (again) continue;
            e.curve = std::move(p);
            m_edges.push_back(std::move(e));
        }
    }
    // Pieces hanging free (an end touching nothing) bound no region: take them away, again until none is left.
    for (bool changed = true; changed;) {
        changed = false;
        std::vector<int> degree(m_vertices.size(), 0);
        for (const Edge& e : m_edges) ++degree[size_t(e.a)], ++degree[size_t(e.b)];
        for (size_t k = m_edges.size(); k-- > 0;)
            if (degree[size_t(m_edges[k].a)] == 1 || degree[size_t(m_edges[k].b)] == 1) {
                m_edges.erase(m_edges.begin() + std::ptrdiff_t(k));
                changed = true;
                break;
            }
    }
    // Round each vertex, the half-edges leaving it by the direction they leave in (a little way along, so curves
    // leaving tangent apart still sort right).
    const int H = int(m_edges.size()) * 2;
    std::vector<std::vector<std::pair<double, int>>> around(m_vertices.size());
    for (int h = 0; h < H; ++h) {
        const std::vector<ON_2dPoint> p = polyOf(h);
        const ON_2dPoint o = p.front(), q = p[2];
        around[size_t(tail(h))].push_back({std::atan2(q.y - o.y, q.x - o.x), h});
    }
    for (auto& a : around) std::sort(a.begin(), a.end());
    // The next half-edge round a face: at the head, the one just clockwise of the way back.
    m_next.assign(size_t(H), -1);
    for (int h = 0; h < H; ++h) {
        const int back = h ^ 1;
        const auto& a = around[size_t(head(h))];
        for (size_t k = 0; k < a.size(); ++k)
            if (a[k].second == back) {
                m_next[size_t(h)] = a[(k + a.size() - 1) % a.size()].second;
                break;
            }
    }
    // Faces: counterclockwise cycles are regions; clockwise ones are the outsides of connected groups of curves,
    // which are holes of the region round them (if any).
    std::vector<std::vector<int>> ccw, cw;
    std::vector<bool> seen(size_t(H), false);
    for (int h = 0; h < H; ++h) {
        if (seen[size_t(h)]) continue;
        std::vector<int> cyc;
        for (int g = h; g >= 0 && !seen[size_t(g)]; g = m_next[size_t(g)]) {
            seen[size_t(g)] = true;
            cyc.push_back(g);
        }
        (signedArea(cyclePoly(cyc)) > 0 ? ccw : cw).push_back(cyc);
    }
    m_face.assign(size_t(H), -1);
    for (auto& c : ccw) {
        const int r = int(m_cycles.size());
        for (int h : c) m_face[size_t(h)] = r;
        m_area.push_back(signedArea(cyclePoly(c)));
        m_cycles.push_back({c});
    }
    for (auto& c : cw) {
        // The smallest region whose outline holds this group (by a point of it), other than its own regions.
        const ON_2dPoint q = cyclePoly(c).front();
        int best = -1;
        for (int r = 0; r < count(); ++r) {
            bool own = false;
            for (int h : m_cycles[size_t(r)][0]) own = own || head(h) == head(c.front()) || tail(h) == tail(c.front());
            if (own) continue;
            if (!insidePoly(cyclePoly(m_cycles[size_t(r)][0]), q)) continue;
            if (best < 0 || m_area[size_t(r)] < m_area[size_t(best)]) best = r;
        }
        if (best < 0) continue;
        for (int h : c) m_face[size_t(h)] = best;
        m_cycles[size_t(best)].push_back(c);
    }
    for (int r = 0; r < count(); ++r)
        for (size_t k = 1; k < m_cycles[size_t(r)].size(); ++k) m_area[size_t(r)] += signedArea(cyclePoly(m_cycles[size_t(r)][k]));
    if (m_cycles.empty()) m_error = "The curves enclose no region.";
}

std::vector<ON_2dPoint> CurveRegions::polyOf(int h) const
{
    std::vector<ON_2dPoint> p = m_edges[size_t(h / 2)].poly;
    if (h % 2) std::reverse(p.begin(), p.end());
    return p;
}

std::vector<ON_2dPoint> CurveRegions::cyclePoly(const std::vector<int>& cycle) const
{
    std::vector<ON_2dPoint> out;
    for (int h : cycle) {
        const auto p = polyOf(h);
        out.insert(out.end(), p.begin(), p.end() - 1);
    }
    return out;
}

int CurveRegions::regionAt(const ON_3dPoint& p) const
{
    double u = 0, v = 0;
    m_plane.ClosestPointTo(p, &u, &v);
    const ON_2dPoint q(u, v);
    int best = -1;
    for (int r = 0; r < count(); ++r) {
        const auto& cyc = m_cycles[size_t(r)];
        if (!insidePoly(cyclePoly(cyc[0]), q)) continue;
        bool inHole = false;
        for (size_t k = 1; k < cyc.size() && !inHole; ++k) inHole = insidePoly(cyclePoly(cyc[k]), q);
        if (inHole) continue;
        if (best < 0 || m_area[size_t(r)] < m_area[size_t(best)]) best = r;
    }
    return best;
}

std::vector<std::vector<ON_3dPoint>> CurveRegions::loops(int region) const
{
    std::vector<std::vector<ON_3dPoint>> out;
    if (region < 0 || region >= count()) return out;
    for (const auto& cyc : m_cycles[size_t(region)]) {
        std::vector<ON_3dPoint> pts;
        for (const ON_2dPoint& q : cyclePoly(cyc)) pts.push_back(m_plane.PointAt(q.x, q.y));
        if (!pts.empty()) pts.push_back(pts.front());
        out.push_back(std::move(pts));
    }
    return out;
}

std::unique_ptr<ON_Curve> CurveRegions::curveOf(const std::vector<int>& cycle) const
{
    auto pc = std::make_unique<ON_PolyCurve>();
    std::vector<std::unique_ptr<ON_Curve>> parts;
    for (int h : cycle) {
        std::unique_ptr<ON_Curve> c(m_edges[size_t(h / 2)].curve->DuplicateCurve());
        if (h % 2) c->Reverse();
        parts.push_back(std::move(c));
    }
    // Ends meet exactly: each piece starts where the one before ends (vertices were matched within the tolerance).
    for (size_t k = 0; k < parts.size(); ++k) {
        const ON_3dPoint at = m_vertices[size_t(tail(cycle[k]))];
        if (!parts[k]->SetStartPoint(at)) {
            std::unique_ptr<ON_Curve> n(parts[k]->NurbsCurve());
            if (n && n->SetStartPoint(at)) parts[k] = std::move(n);
        }
        const ON_3dPoint to = m_vertices[size_t(head(cycle[k]))];
        if (!parts[k]->SetEndPoint(to)) {
            std::unique_ptr<ON_Curve> n(parts[k]->NurbsCurve());
            if (n && n->SetEndPoint(to)) parts[k] = std::move(n);
        }
    }
    for (auto& p : parts) pc->AppendAndMatch(p.release());
    if (pc->Count() == 1) {  // one piece: itself
        std::unique_ptr<ON_Curve> single(pc->SegmentCurve(0)->DuplicateCurve());
        return single;
    }
    return pc;
}

std::vector<std::unique_ptr<ON_Curve>> CurveRegions::outlines(const std::vector<int>& picked, bool combine) const
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (!combine) {
        for (int r : picked)
            if (r >= 0 && r < count())
                for (const auto& cyc : m_cycles[size_t(r)]) out.push_back(curveOf(cyc));
        return out;
    }
    auto in = [&](int face) { return face >= 0 && std::find(picked.begin(), picked.end(), face) != picked.end(); };
    const int H = int(m_edges.size()) * 2;
    auto boundary = [&](int h) { return in(m_face[size_t(h)]) && !in(m_face[size_t(h ^ 1)]); };
    std::vector<bool> used(size_t(H), false);
    for (int h = 0; h < H; ++h) {
        if (used[size_t(h)] || !boundary(h)) continue;
        std::vector<int> cyc;
        for (int g = h; !used[size_t(g)];) {
            used[size_t(g)] = true;
            cyc.push_back(g);
            // The next boundary half-edge round the picked area: on round the face, crossing into the neighbouring
            // picked region wherever the half-edge reached is inside.
            int n = m_next[size_t(g)];
            for (int guard = 0; !boundary(n) && guard < H; ++guard) n = m_next[size_t(n ^ 1)];
            if (!boundary(n)) break;
            g = n;
        }
        out.push_back(curveOf(cyc));
    }
    return out;
}

std::vector<int> CurveRegions::curvesUsed(const std::vector<int>& picked) const
{
    std::vector<int> out;
    for (int r : picked)
        if (r >= 0 && r < count())
            for (const auto& cyc : m_cycles[size_t(r)])
                for (int h : cyc)
                    if (std::find(out.begin(), out.end(), m_edges[size_t(h / 2)].from) == out.end()) out.push_back(m_edges[size_t(h / 2)].from);
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace dn
