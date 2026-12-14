// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveTools.h"

#include "core/CurveMath.h"
#include "core/Intersect.h"

#include <algorithm>
#include <cmath>
#include <deque>

namespace dn {

std::vector<std::unique_ptr<ON_Curve>> explodeCurve(const ON_Curve& c, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (const auto* pc = ON_PolyCurve::Cast(&c)) {
        for (int i = 0; i < pc->Count(); ++i)
            if (const ON_Curve* s = pc->SegmentCurve(i))
                for (auto& piece : explodeCurve(*s, tol)) out.push_back(std::move(piece));
        return out;
    }
    if (const auto* pl = ON_PolylineCurve::Cast(&c)) {
        for (int i = 1; i < pl->m_pline.Count(); ++i)
            if (pl->m_pline[i - 1].DistanceTo(pl->m_pline[i]) > tol)
                out.push_back(std::make_unique<ON_LineCurve>(pl->m_pline[i - 1], pl->m_pline[i]));
        return out;
    }
    out.push_back(std::unique_ptr<ON_Curve>(c.DuplicateCurve()));
    return out;
}

std::unique_ptr<ON_Curve> curveFromSegments(std::vector<std::unique_ptr<ON_Curve>> segs, bool closed)
{
    if (segs.empty()) return nullptr;
    if (segs.size() == 1 && !closed) return std::move(segs[0]);  // one line or arc is just that curve
    // Close the gaps: each line starts where the previous segment ends, and ends where the next starts.
    const size_t n = segs.size();
    for (size_t i = 0; i < n; ++i) {
        auto* l = ON_LineCurve::Cast(segs[i].get());
        if (!l) continue;
        if (i > 0 || closed) l->SetStartPoint(segs[(i + n - 1) % n]->PointAtEnd());
        if (i + 1 < n || closed) {
            const ON_Curve* next = segs[(i + 1) % n].get();
            if (!ON_LineCurve::Cast(next) || (i + 1 == n)) l->SetEndPoint(next->PointAtStart());
        }
    }
    // Free-form segments too: where one ends a hair away from where the next starts (curves traced
    // numerically, say), move the next one's start onto it (or, for an arc, which cannot move one end,
    // the previous one's end), so the joined curve is valid and a loop really closes.
    auto meet = [](ON_Curve& a, ON_Curve& b) {
        const ON_3dPoint p = a.PointAtEnd(), q = b.PointAtStart();
        if (p == q) return;
        if (!ON_LineCurve::Cast(&b) && !ON_ArcCurve::Cast(&b) && b.SetStartPoint(p)) return;
        if (!ON_ArcCurve::Cast(&a) && a.SetEndPoint(q)) return;
        b.SetStartPoint(p);
    };
    for (size_t i = 1; i < n; ++i) meet(*segs[i - 1], *segs[i]);
    if (closed && n > 1) meet(*segs[n - 1], *segs[0]);
    bool allLines = true;
    for (const auto& s : segs) allLines = allLines && ON_LineCurve::Cast(s.get());
    if (allLines) {
        ON_Polyline pl;
        pl.Append(segs[0]->PointAtStart());
        for (const auto& s : segs) pl.Append(s->PointAtEnd());
        if (closed) pl[pl.Count() - 1] = pl[0];
        return std::make_unique<ON_PolylineCurve>(pl);
    }
    auto pc = std::make_unique<ON_PolyCurve>();
    for (auto& s : segs) pc->Append(s.release());  // the polycurve owns its segments
    return pc;
}

// ---- free-form curves

std::unique_ptr<ON_NurbsCurve> curveFromControlPoints(const std::vector<ON_3dPoint>& points, int degree, bool closed)
{
    const int n = int(points.size());
    auto c = std::make_unique<ON_NurbsCurve>();
    if (closed) {
        if (n < 3) return nullptr;
        const int order = std::min(degree + 1, n + 1);  // periodic needs at least order - 1 points
        if (!c->CreatePeriodicUniformNurbs(3, order, n, points.data())) return nullptr;
    } else {
        if (n < 2) return nullptr;
        const int order = std::min(degree + 1, n);
        if (!c->CreateClampedUniformNurbs(3, order, n, points.data())) return nullptr;
    }
    return c->IsValid() ? std::move(c) : nullptr;
}

namespace {

// Solves A x = b (A n x n, rows of b are 3D) by Gaussian elimination with partial pivoting.
bool solve(std::vector<std::vector<double>> A, std::vector<ON_3dPoint>& b)
{
    const size_t n = A.size();
    for (size_t c = 0; c < n; ++c) {
        size_t piv = c;
        for (size_t r = c + 1; r < n; ++r)
            if (std::abs(A[r][c]) > std::abs(A[piv][c])) piv = r;
        if (std::abs(A[piv][c]) < 1e-14) return false;
        std::swap(A[c], A[piv]);
        std::swap(b[c], b[piv]);
        for (size_t r = c + 1; r < n; ++r) {
            const double f = A[r][c] / A[c][c];
            if (f == 0) continue;
            for (size_t k = c; k < n; ++k) A[r][k] -= f * A[c][k];
            b[r] = b[r] - f * b[c];
        }
    }
    for (size_t c = n; c-- > 0;) {
        ON_3dPoint s = b[c];
        for (size_t k = c + 1; k < n; ++k) s = s - A[c][k] * b[k];
        b[c] = s / A[c][c];
    }
    return true;
}

// The values (and second derivatives) of all of a curve's basis functions at t: the curve with the same
// knots in as many dimensions as it has control points, each control point a unit vector.
void basisAt(const ON_NurbsCurve& shape, double t, std::vector<double>& value, std::vector<double>& second)
{
    const int m = shape.CVCount();
    ON_NurbsCurve unit(m, false, shape.Order(), m);
    for (int k = 0; k < shape.KnotCount(); ++k) unit.SetKnot(k, shape.Knot(k));
    std::vector<double> cv(size_t(m), 0.0);
    for (int j = 0; j < m; ++j) {
        cv[size_t(j)] = 1;
        unit.SetCV(j, ON::intrinsic_point_style, cv.data());
        cv[size_t(j)] = 0;
    }
    std::vector<double> v(size_t(3 * m));
    unit.Evaluate(t, 2, m, v.data());
    value.assign(v.begin(), v.begin() + m);
    second.assign(v.begin() + 2 * m, v.end());
}

}  // namespace

std::unique_ptr<ON_NurbsCurve> curveThroughPoints(const std::vector<ON_3dPoint>& points, int degree, bool closed)
{
    const int n = int(points.size());
    if (n < (closed ? 3 : 2)) return nullptr;
    // Parameters: the running distance along the points (and back to the first when closed).
    std::vector<double> t{0};
    for (int i = 1; i <= n - (closed ? 0 : 1); ++i) {
        const double d = points[size_t(i % n)].DistanceTo(points[size_t(i - 1)]);
        if (d <= 0) return nullptr;
        t.push_back(t.back() + d);
    }
    auto c = std::make_unique<ON_NurbsCurve>();
    if (degree <= 1) {
        // Straight between the points.
        const int m = closed ? n + 1 : n;
        c->Create(3, false, 2, m);
        for (int i = 0; i < m; ++i) {
            c->SetCV(i, points[size_t(i % n)]);
            c->SetKnot(i, t[size_t(i)]);
        }
        return c->IsValid() ? std::move(c) : nullptr;
    }
    if (!closed) {
        // Clamped cubic: knots at the parameters; the points and no bending at the ends.
        const int m = n + 2;
        c->Create(3, false, 4, m);
        int k = 0;
        for (int r = 0; r < 3; ++r) c->SetKnot(k++, t.front());
        for (int i = 1; i + 1 < n; ++i) c->SetKnot(k++, t[size_t(i)]);
        for (int r = 0; r < 3; ++r) c->SetKnot(k++, t.back());
        std::vector<std::vector<double>> A;
        std::vector<ON_3dPoint> b;
        std::vector<double> val, sec;
        for (int i = 0; i < n; ++i) {
            basisAt(*c, t[size_t(i)], val, sec);
            A.push_back(val);
            b.push_back(points[size_t(i)]);
        }
        for (double e : {t.front(), t.back()}) {
            basisAt(*c, e, val, sec);
            A.push_back(sec);
            b.push_back(ON_3dPoint::Origin);
        }
        if (!solve(A, b)) return nullptr;
        for (int j = 0; j < m; ++j) c->SetCV(j, b[size_t(j)]);
        c->SetCV(0, points.front());
        c->SetCV(m - 1, points.back());
        return c->IsValid() ? std::move(c) : nullptr;
    }
    // Closed: a periodic cubic with a span between each pair of neighbouring points; its control points
    // wrap round (the last three repeat the first three).
    const int m = n + 3;
    c->Create(3, false, 4, m);
    std::vector<double> d;  // span lengths
    for (int i = 0; i < n; ++i) d.push_back(t[size_t(i + 1)] - t[size_t(i)]);
    c->SetKnot(0, t[0] - d[size_t(n - 1)] - d[size_t(n - 2)]);
    c->SetKnot(1, t[0] - d[size_t(n - 1)]);
    for (int i = 0; i <= n; ++i) c->SetKnot(2 + i, t[size_t(i)]);
    c->SetKnot(n + 3, t[size_t(n)] + d[0]);
    c->SetKnot(n + 4, t[size_t(n)] + d[0] + d[1]);
    std::vector<std::vector<double>> A;
    std::vector<ON_3dPoint> b;
    std::vector<double> val, sec;
    for (int i = 0; i < n; ++i) {
        basisAt(*c, t[size_t(i)], val, sec);
        std::vector<double> row(size_t(n), 0.0);
        for (int j = 0; j < m; ++j) row[size_t(j % n)] += val[size_t(j)];
        A.push_back(row);
        b.push_back(points[size_t(i)]);
    }
    if (!solve(A, b)) return nullptr;
    for (int j = 0; j < m; ++j) c->SetCV(j, b[size_t(j % n)]);
    return c->IsValid() ? std::move(c) : nullptr;
}

bool isFreeform(const ON_Curve& c, double tol)
{
    for (const auto& s : explodeCurve(c, tol))
        if (!ON_LineCurve::Cast(s.get()) && !ON_ArcCurve::Cast(s.get())) return true;
    return false;
}

// ---- cutting

namespace {

// Local parameter (0..1) of a point on an atomic segment (line or arc), and the point there.
double localParameter(const ON_Curve& seg, const ON_3dPoint& p)
{
    if (const auto* l = ON_LineCurve::Cast(&seg)) {
        double t = 0;
        l->m_line.ClosestPointTo(p, &t);
        return std::clamp(t, 0.0, 1.0);
    }
    if (const auto* a = ON_ArcCurve::Cast(&seg)) {
        double t = 0;
        a->m_arc.ClosestPointTo(p, &t);
        const ON_Interval d = a->m_arc.Domain();
        return std::clamp((t - d.Min()) / d.Length(), 0.0, 1.0);
    }
    // Free-form curves: the exact closest point.
    const ON_Interval d = seg.Domain();
    return std::clamp(d.NormalizedParameterAt(closestParameter(seg, p)), 0.0, 1.0);
}

ON_3dPoint pointAt(const ON_Curve& seg, double local) { return seg.PointAt(seg.Domain().ParameterAt(local)); }

// The atomic segment between local parameters a < b.
std::unique_ptr<ON_Curve> segmentPart(const ON_Curve& seg, double a, double b)
{
    if (const auto* l = ON_LineCurve::Cast(&seg))
        return std::make_unique<ON_LineCurve>(l->m_line.PointAt(a), l->m_line.PointAt(b));
    if (const auto* arc = ON_ArcCurve::Cast(&seg)) {
        ON_Arc part = arc->m_arc;
        const ON_Interval d = arc->m_arc.Domain();
        if (!part.SetAngleIntervalRadians(ON_Interval(d.ParameterAt(a), d.ParameterAt(b)))) return nullptr;
        return std::make_unique<ON_ArcCurve>(part);
    }
    std::unique_ptr<ON_Curve> c(seg.DuplicateCurve());
    const ON_Interval d = seg.Domain();
    if (!c->Trim(ON_Interval(d.ParameterAt(a), d.ParameterAt(b)))) return nullptr;
    return c;
}

// Exact intersection points of two atomic segments.
std::vector<ON_3dPoint> meet(const ON_Curve& a, const ON_Curve& b, double tol)
{
    const auto* la = ON_LineCurve::Cast(&a);
    const auto* lb = ON_LineCurve::Cast(&b);
    const auto* aa = ON_ArcCurve::Cast(&a);
    const auto* ab = ON_ArcCurve::Cast(&b);
    std::vector<ON_3dPoint> out;
    if (la && lb) {
        if (auto p = segmentIntersection(la->m_line, lb->m_line)) out.push_back(*p);
    } else if ((la && ab) || (aa && lb)) {
        const ON_Line& l = la ? la->m_line : lb->m_line;
        const ON_Arc& arc = aa ? aa->m_arc : ab->m_arc;
        for (const auto& [t, p] : lineCircle(l, arc))
            if (t >= -1e-12 && t <= 1 + 1e-12 && onArc(arc, p)) out.push_back(p);
    } else if (aa && ab) {
        for (const ON_3dPoint& p : circleCircle(aa->m_arc, ab->m_arc))
            if (onArc(aa->m_arc, p) && onArc(ab->m_arc, p)) out.push_back(p);
    } else {  // a free-form curve is involved: numerical intersection
        for (const CurveHit& h : intersectCurves(a, b, tol)) out.push_back(h.point);
    }
    return out;
}

}  // namespace

int segmentCount(const ON_Curve& c, double tol) { return int(explodeCurve(c, tol).size()); }

std::vector<double> cutPositions(const ON_Curve& c, const std::vector<const ON_Curve*>& cutters, double tol)
{
    const auto segs = explodeCurve(c, tol);
    std::vector<std::pair<double, ON_3dPoint>> hits;
    for (const ON_Curve* cutter : cutters) {
        if (!cutter) continue;
        const auto others = explodeCurve(*cutter, tol);
        for (size_t i = 0; i < segs.size(); ++i)
            for (const auto& o : others)
                for (const ON_3dPoint& p : meet(*segs[i], *o, tol)) hits.push_back({double(i) + localParameter(*segs[i], p), p});
    }
    std::sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<double> out;
    std::vector<ON_3dPoint> pts;
    for (const auto& [pos, p] : hits) {
        // The same point twice (a joint of the cutter, or a segment end of c): keep one.
        if (std::any_of(pts.begin(), pts.end(), [&](const ON_3dPoint& q) { return q.DistanceTo(p) <= tol; })) continue;
        pts.push_back(p);
        out.push_back(pos);
    }
    return out;
}

std::optional<ON_Ellipse> exactEllipse(const ON_Curve& c, double tol)
{
    const auto* nc = ON_NurbsCurve::Cast(&c);
    if (!nc || !nc->IsRational() || nc->Degree() != 2 || nc->CVCount() != 9 || !nc->IsClosed()) return std::nullopt;
    // The axis ends are the 1st, 3rd and 5th control points; the centre lies halfway along the first axis.
    ON_3dPoint p0, p2, p4;
    nc->GetCV(0, p0);
    nc->GetCV(2, p2);
    nc->GetCV(4, p4);
    const ON_3dPoint centre = 0.5 * (p0 + p4);
    ON_3dVector x = p0 - centre, y = p2 - centre;
    const double a = x.Length(), b = y.Length();
    if (!(a > tol) || !(b > tol) || !x.Unitize() || !y.Unitize() || std::abs(x * y) > 1e-9) return std::nullopt;
    ON_Ellipse e(ON_Plane(centre, x, y), a, b);
    // Every point of the curve on the ellipse: (u/a)^2 + (v/b)^2 = 1, as a distance.
    const ON_Interval d = nc->Domain();
    for (int i = 0; i < 32; ++i) {
        const ON_3dVector v = nc->PointAt(d.ParameterAt((i + 0.5) / 32)) - centre;
        const double u = v * x, w = v * y, off = v * e.plane.zaxis;
        const double k = std::sqrt((u / a) * (u / a) + (w / b) * (w / b));
        if (std::abs(off) > tol || !(k > 0) || std::hypot(u, w) * std::abs(1 - 1 / k) > tol) return std::nullopt;
    }
    return e;
}

double positionNear(const ON_Curve& c, const ON_3dPoint& p, double tol)
{
    const auto segs = explodeCurve(c, tol);
    double best = 0, bestD = ON_DBL_MAX;
    for (size_t i = 0; i < segs.size(); ++i) {
        const double t = localParameter(*segs[i], p);
        const double d = pointAt(*segs[i], t).DistanceTo(p);
        if (d < bestD) {
            bestD = d;
            best = double(i) + t;
        }
    }
    return best;
}

std::unique_ptr<ON_Curve> curvePiece(const ON_Curve& c, double from, double to, double tol)
{
    // A circle's seam lies inside its only segment: a piece across it is still one arc.
    const bool loop = c.IsClosed() && std::abs(from - to) <= 1e-12;  // the whole curve, starting at `from`
    if (const auto* circle = ON_ArcCurve::Cast(&c); circle && circle->IsCircle() && (from > to || loop)) {
        if (loop) {
            ON_Circle moved = circle->m_arc;  // the same circle with its start turned to `from`
            moved.Rotate(circle->m_arc.Domain().ParameterAt(from), moved.Normal(), moved.Center());
            return std::make_unique<ON_ArcCurve>(moved);
        }
        ON_Arc part = circle->m_arc;
        const ON_Interval d = circle->m_arc.Domain();
        if (!part.SetAngleIntervalRadians(ON_Interval(d.ParameterAt(from), d.ParameterAt(to) + 2 * ON_PI)))
            return nullptr;
        return std::make_unique<ON_ArcCurve>(part);
    }
    // A closed free-form curve in one piece: move its seam to `from`, then cut there.
    if (c.IsClosed() && (from > to || loop) && !ON_ArcCurve::Cast(&c) && !ON_PolylineCurve::Cast(&c) &&
        !ON_PolyCurve::Cast(&c)) {
        std::unique_ptr<ON_Curve> moved(c.DuplicateCurve());
        const ON_Interval d = c.Domain();
        const double tFrom = d.ParameterAt(from), tTo = d.ParameterAt(to);
        if (!moved || !moved->ChangeClosedCurveSeam(tFrom)) return nullptr;
        if (loop) return moved;
        const ON_Interval md = moved->Domain();
        // The same point `to` on the moved curve: past its new start by the same amount, wrapped.
        double t = md.Min() + std::fmod(tTo - tFrom + d.Length(), d.Length());
        if (!moved->Trim(ON_Interval(md.Min(), t))) return nullptr;
        return moved;
    }
    const auto segs = explodeCurve(c, tol);
    const double n = double(segs.size());
    std::vector<std::pair<double, double>> ranges;  // in positions, each within [0, n]
    if (loop) ranges = {{from, n}, {0, from}};
    else if (from <= to) ranges.push_back({from, to});
    else ranges = {{from, n}, {0, to}};  // past the seam of a closed curve
    std::vector<std::unique_ptr<ON_Curve>> parts;
    for (const auto& [a, b] : ranges) {
        for (size_t i = 0; i < segs.size(); ++i) {
            const double lo = std::max(a, double(i)), hi = std::min(b, double(i) + 1);
            if (hi - lo <= 1e-12) continue;
            auto part = segmentPart(*segs[i], lo - double(i), hi - double(i));
            if (part && part->PointAtStart().DistanceTo(part->PointAtEnd()) > tol) parts.push_back(std::move(part));
        }
    }
    return curveFromSegments(std::move(parts), loop);
}

std::vector<std::unique_ptr<ON_Curve>> splitCurve(const ON_Curve& c, std::vector<double> cuts, double tol)
{
    const double n = double(segmentCount(c, tol));
    const bool closed = c.IsClosed();
    std::sort(cuts.begin(), cuts.end());
    if (!closed)
        cuts.erase(std::remove_if(cuts.begin(), cuts.end(), [&](double t) { return t <= 1e-9 || t >= n - 1e-9; }),
                   cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double a, double b) { return std::abs(a - b) <= 1e-9; }),
               cuts.end());
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (cuts.empty()) return out;
    if (closed) {
        if (cuts.size() == 1) {
            out.push_back(curvePiece(c, cuts[0], cuts[0], tol));
        } else {
            for (size_t i = 0; i + 1 < cuts.size(); ++i) out.push_back(curvePiece(c, cuts[i], cuts[i + 1], tol));
            out.push_back(curvePiece(c, cuts.back(), cuts.front(), tol));  // across the seam
        }
    } else {
        double from = 0;
        for (double t : cuts) {
            out.push_back(curvePiece(c, from, t, tol));
            from = t;
        }
        out.push_back(curvePiece(c, from, n, tol));
    }
    out.erase(std::remove(out.begin(), out.end(), nullptr), out.end());
    return out;
}

// ---- extending

std::unique_ptr<ON_Curve> extendCurve(const ON_Curve& c, bool atEnd, const std::vector<const ON_Curve*>& boundaries,
                                      double tol, std::string& why, bool straight)
{
    if (c.IsClosed()) {
        why = "A closed curve has no end to extend.";
        return nullptr;
    }
    auto segs = explodeCurve(c, tol);
    if (segs.empty()) return nullptr;
    std::vector<std::unique_ptr<ON_Curve>> bsegs;  // the boundaries' segments
    for (const ON_Curve* b : boundaries)
        if (b)
            for (auto& s : explodeCurve(*b, tol)) bsegs.push_back(std::move(s));
    std::unique_ptr<ON_Curve>& end = atEnd ? segs.back() : segs.front();

    // Distance along a ray from `e` in unit direction `u` to the first boundary, or -1.
    auto rayHit = [&](const ON_3dPoint& e, const ON_3dVector& u) {
        const ON_Line ray(e, e + u);  // parameter = distance from e
        double best = ON_DBL_MAX;
        for (const auto& b : bsegs) {
            if (const auto* bl = ON_LineCurve::Cast(b.get())) {
                double s = 0, t = 0;
                if (!ON_Intersect(ray, bl->m_line, &s, &t)) continue;
                if (t < -1e-12 || t > 1 + 1e-12) continue;
                if (ray.PointAt(s).DistanceTo(bl->m_line.PointAt(t)) > tol) continue;  // skew lines
                if (s > tol) best = std::min(best, s);
            } else if (const auto* ba = ON_ArcCurve::Cast(b.get())) {
                for (const auto& [s, p] : lineCircle(ray, ba->m_arc))
                    if (s > tol && onArc(ba->m_arc, p)) best = std::min(best, s);
            } else {
                // A free-form boundary: intersect a segment long enough to reach past it.
                const ON_BoundingBox bb = b->BoundingBox();
                double reach = 1;
                for (int k = 0; k < 8; ++k) reach = std::max(reach, e.DistanceTo(bb.Corner(k & 1, (k >> 1) & 1, (k >> 2) & 1)));
                const ON_LineCurve probe(e, e + 2 * reach * u);
                for (const CurveHit& h : intersectCurves(probe, *b, tol)) {
                    const double s = probe.Domain().NormalizedParameterAt(h.ta) * 2 * reach;
                    if (s > tol) best = std::min(best, s);
                }
            }
        }
        return best == ON_DBL_MAX ? -1.0 : best;
    };

    if (const auto* l = ON_LineCurve::Cast(end.get())) {
        // A ray from the end, straight on.
        const ON_3dPoint e = atEnd ? l->m_line.to : l->m_line.from;
        ON_3dVector u = atEnd ? l->m_line.Direction() : -l->m_line.Direction();
        if (!u.Unitize()) return nullptr;
        const double d = rayHit(e, u);
        if (d < 0) {
            why = "No boundary lies ahead of that end.";
            return nullptr;
        }
        const ON_3dPoint p = e + d * u;
        end = std::make_unique<ON_LineCurve>(atEnd ? ON_Line(l->m_line.from, p) : ON_Line(p, l->m_line.to));
    } else if (const ON_Curve* a = end.get(); straight) {
        // A straight line on from an arc's or a free-form curve's end, along its tangent there.
        const ON_Interval dom = a->Domain();
        const ON_3dPoint e = atEnd ? a->PointAtEnd() : a->PointAtStart();
        ON_3dVector u = atEnd ? a->TangentAt(dom.Max()) : -a->TangentAt(dom.Min());
        if (!u.Unitize()) return nullptr;
        const double d = rayHit(e, u);
        if (d < 0) {
            why = "No boundary lies ahead along the tangent at that end.";
            return nullptr;
        }
        auto piece = std::make_unique<ON_LineCurve>(atEnd ? ON_Line(e, e + d * u) : ON_Line(e + d * u, e));
        if (atEnd) segs.push_back(std::move(piece));
        else segs.insert(segs.begin(), std::move(piece));
    } else if (const auto* a = ON_ArcCurve::Cast(end.get())) {
        // Round the arc's circle, beyond its end, up to (not over) a full turn.
        const ON_Arc& arc = a->m_arc;
        const ON_Interval d = arc.Domain();
        const ON_Arc circle(static_cast<const ON_Circle&>(arc), 2 * ON_PI);
        std::vector<ON_3dPoint> hits;
        for (const auto& b : bsegs) {
            if (const auto* bl = ON_LineCurve::Cast(b.get())) {
                for (const auto& [t, p] : lineCircle(bl->m_line, circle))
                    if (t >= -1e-12 && t <= 1 + 1e-12) hits.push_back(p);
            } else if (const auto* ba = ON_ArcCurve::Cast(b.get())) {
                for (const ON_3dPoint& p : circleCircle(circle, ba->m_arc))
                    if (onArc(ba->m_arc, p)) hits.push_back(p);
            } else {
                const ON_ArcCurve full(circle);
                for (const CurveHit& h : intersectCurves(full, *b, tol)) hits.push_back(h.point);
            }
        }
        const double room = 2 * ON_PI - d.Length();  // how far it can grow before closing
        const double angTol = tol / arc.Radius();
        double best = ON_DBL_MAX;
        for (const ON_3dPoint& p : hits) {
            double theta = 0;
            if (!static_cast<const ON_Circle&>(arc).ClosestPointTo(p, &theta)) continue;
            double delta = atEnd ? theta - d.Max() : d.Min() - theta;
            delta = std::fmod(delta, 2 * ON_PI);
            if (delta < 0) delta += 2 * ON_PI;
            if (delta > angTol && delta < room - angTol) best = std::min(best, delta);
        }
        if (best == ON_DBL_MAX) {
            why = "No boundary lies ahead of that end of the arc.";
            return nullptr;
        }
        ON_Arc longer = arc;
        const ON_Interval nd = atEnd ? ON_Interval(d.Min(), d.Max() + best) : ON_Interval(d.Min() - best, d.Max());
        if (!longer.SetAngleIntervalRadians(nd)) return nullptr;
        end = std::make_unique<ON_ArcCurve>(longer);
    } else {
        why = "A free-form curve extends along its tangent: set Type=Line.";
        return nullptr;
    }
    return curveFromSegments(std::move(segs), false);
}

std::vector<std::unique_ptr<ON_Curve>> joinAll(std::vector<std::unique_ptr<ON_Curve>> curves, double tol)
{
    std::vector<const ON_Curve*> parts;
    for (const auto& c : curves) parts.push_back(c.get());
    JoinResult joined = joinCurves(parts, tol);
    std::vector<bool> used(curves.size(), false);
    for (const auto& u : joined.used)
        for (int i : u) used[size_t(i)] = true;
    std::vector<std::unique_ptr<ON_Curve>> out;
    for (auto& c : joined.curves)
        if (c) out.push_back(std::move(c));
    for (size_t i = 0; i < curves.size(); ++i)
        if (!used[i] && curves[i]) out.push_back(std::move(curves[i]));
    return out;
}

JoinResult joinCurves(const std::vector<const ON_Curve*>& curves, double tol)
{
    JoinResult result;
    const int n = int(curves.size());
    std::vector<bool> used(n, false);
    for (int i = 0; i < n; ++i)
        if (!curves[i] || curves[i]->IsClosed()) used[i] = true;  // closed curves are not joined

    for (int first = 0; first < n; ++first) {
        if (used[first]) continue;
        used[first] = true;
        // The chain as pieces with a direction: (input index, reversed).
        std::deque<std::pair<int, bool>> chain = {{first, false}};
        auto startOf = [&](const std::pair<int, bool>& p) {
            return p.second ? curves[p.first]->PointAtEnd() : curves[p.first]->PointAtStart();
        };
        auto endOf = [&](const std::pair<int, bool>& p) {
            return p.second ? curves[p.first]->PointAtStart() : curves[p.first]->PointAtEnd();
        };
        bool grew = true;
        while (grew) {
            grew = false;
            if (startOf(chain.front()).DistanceTo(endOf(chain.back())) <= tol && chain.size() >= 2) break;  // a loop
            for (int j = 0; j < n && !grew; ++j) {
                if (used[j]) continue;
                const ON_3dPoint s = curves[j]->PointAtStart(), e = curves[j]->PointAtEnd();
                const ON_3dPoint tail = endOf(chain.back()), head = startOf(chain.front());
                if (s.DistanceTo(tail) <= tol) chain.push_back({j, false});
                else if (e.DistanceTo(tail) <= tol) chain.push_back({j, true});
                else if (e.DistanceTo(head) <= tol) chain.push_front({j, false});
                else if (s.DistanceTo(head) <= tol) chain.push_front({j, true});
                else continue;
                used[j] = grew = true;
            }
        }
        if (chain.size() < 2) {
            used[first] = false;  // not joined; reported as such by the caller
            continue;
        }
        const bool closed = startOf(chain.front()).DistanceTo(endOf(chain.back())) <= tol;
        std::vector<std::unique_ptr<ON_Curve>> segs;
        std::vector<int> from;
        for (const auto& [idx, rev] : chain) {
            from.push_back(idx);
            auto pieces = explodeCurve(*curves[idx], tol);
            if (rev) {
                std::reverse(pieces.begin(), pieces.end());
                for (auto& p : pieces) p->Reverse();
            }
            for (auto& p : pieces) segs.push_back(std::move(p));
        }
        if (auto c = curveFromSegments(std::move(segs), closed)) {
            result.curves.push_back(std::move(c));
            result.used.push_back(std::move(from));
        }
    }
    return result;
}

}  // namespace dn
