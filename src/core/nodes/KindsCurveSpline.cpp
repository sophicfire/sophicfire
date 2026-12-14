// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card I (docs/commands/curve_nodes.md): spline and utility curve nodes. NURBS curves from control points,
// weights and knots; interpolation with end tangents, with a tangent at each point, with kinks; Bezier spans, blends,
// matches, tweens, catenaries, curves on surfaces and shortest paths; then the utilities: extend, fillet, fit,
// rebuild, simplify, loose and on-surface offsets, project and pull, seams, explode, and polyline clean-ups. Where a
// command does the same job its core is used (BlendCrv, MatchCrv, Rebuild, FitCrv, Simplify, Convert, ExtendCrv,
// FilletCorners, Fillet, OffsetCrvOnSrf, Project, Pull, InterpCrvOnSrf, ShortPath, Catenary, Seam).
#include <algorithm>
#include <cmath>

#include "core/ArcMath.h"
#include "core/Blend.h"
#include "core/CrvOnSrf.h"
#include "core/CurveConvert.h"
#include "core/CurveCorners.h"
#include "core/CurveFit.h"
#include "core/CurveMath.h"
#include "core/CurvePointMore.h"
#include "core/CurveSeam.h"
#include "core/CurveTools.h"
#include "core/Fillet.h"
#include "core/MatchCrv.h"
#include "core/Offset.h"
#include "core/PathsOnSurfaces.h"
#include "core/Project.h"
#include "core/Rebuild.h"
#include "core/SurfaceTools.h"
#include "core/Tr.h"
#include "core/Tween.h"
#include "core/nodes/KindsCurveMore.h"

namespace dn::nodes::kindlib::crv {

namespace {

Port C() { return in("Curve", Type::Geometry); }

void curveOut(RunArgs& a, std::unique_ptr<ON_Curve> c, int lengthOut = -1)
{
    if (lengthOut >= 0) a.out[size_t(lengthOut)].push_back(Value::number(lengthOf(*c)));
    a.out[0].push_back(geometry(std::move(c)));
}

Continuity continuityOf(long long i) { return i <= 0 ? Continuity::Position : i == 1 ? Continuity::Tangency : Continuity::Curvature; }

bool continuityIn(const Data& d, Continuity& c, std::string& error)
{
    const long long i = integerOf(d);
    if (i < 0 || i > 2) {
        error = tr("Continuity is 0 (position), 1 (tangency) or 2 (curvature).");
        return false;
    }
    c = continuityOf(i);
    return true;
}

// A banded square matrix: row r keeps columns r - band ... r + band.
struct Band {
    int n = 0, band = 0;
    std::vector<double> v;
    Band(int n_, int band_) : n(n_), band(band_), v(size_t(n_) * size_t(2 * band_ + 1), 0.0) {}
    double& at(int r, int c) { return v[size_t(r) * size_t(2 * band + 1) + size_t(c - r + band)]; }
};

// Solves A x = b (no pivoting: the collocation matrices of B-splines need none). Three right-hand sides at once.
bool solveBanded(Band& A, std::vector<ON_3dVector>& b)
{
    const int n = A.n, w = A.band;
    for (int i = 0; i < n; ++i) {
        const double p = A.at(i, i);
        if (std::abs(p) < 1e-300) return false;
        for (int r = i + 1; r < std::min(n, i + w + 1); ++r) {
            const double f = A.at(r, i) / p;
            if (f == 0) continue;
            for (int c = i; c < std::min(n, i + w + 1); ++c) A.at(r, c) -= f * A.at(i, c);
            b[size_t(r)] -= f * b[size_t(i)];
        }
    }
    for (int i = n - 1; i >= 0; --i) {
        ON_3dVector s = b[size_t(i)];
        for (int c = i + 1; c < std::min(n, i + w + 1); ++c) s -= A.at(i, c) * b[size_t(c)];
        b[size_t(i)] = s / A.at(i, i);
    }
    return true;
}

// A cubic through the points (chord-length parameters) with given derivatives at both ends (the usual end-derivative
// interpolation: n + 3 control points for n + 1 points). The tangents are scaled by the points' chord length.
std::unique_ptr<ON_NurbsCurve> interpWithEnds(const std::vector<ON_3dPoint>& q, ON_3dVector d0, ON_3dVector dn)
{
    const int n = int(q.size()) - 1;
    if (n < 1) return nullptr;
    std::vector<double> u(size_t(n) + 1, 0.0);
    double total = 0;
    for (int k = 1; k <= n; ++k) {
        const double l = q[size_t(k)].DistanceTo(q[size_t(k - 1)]);
        if (l <= ON_ZERO_TOLERANCE) return nullptr;
        total += l;
        u[size_t(k)] = total;
    }
    for (double& x : u) x /= total;
    d0 = d0 * total, dn = dn * total;
    const int cvs = n + 3;
    auto c = std::make_unique<ON_NurbsCurve>(3, false, 4, cvs);
    // openNURBS knots: 0 0 0, u1 ... u(n-1), 1 1 1.
    for (int i = 0; i < 3; ++i) c->m_knot[i] = 0, c->m_knot[cvs - 1 + i] = 1;
    for (int k = 1; k < n; ++k) c->m_knot[2 + k] = u[size_t(k)];
    std::vector<ON_3dPoint> P(static_cast<size_t>(cvs));
    P[0] = q[0], P[1] = q[0] + (u[1] / 3.0) * d0;
    P[size_t(n + 1)] = q[size_t(n)] - ((1 - u[size_t(n - 1)]) / 3.0) * dn, P[size_t(n + 2)] = q[size_t(n)];
    // Unknowns P2 ... Pn (n - 1 of them): C(u_k) = q_k for k = 1 ... n - 1.
    const int m = n - 1;
    if (m > 0) {
        Band A(m, 4);
        std::vector<ON_3dVector> b(static_cast<size_t>(m));
        for (int k = 1; k < n; ++k) {
            const int span = ON_NurbsSpanIndex(4, cvs, c->m_knot, u[size_t(k)], 0, 0);
            double N[16];
            ON_EvaluateNurbsBasis(4, c->m_knot + span, u[size_t(k)], N);
            ON_3dVector rhs = ON_3dVector(q[size_t(k)]);
            for (int j = 0; j < 4; ++j) {
                const int col = span + j;
                if (col < 2 || col > n) rhs -= N[j] * ON_3dVector(P[size_t(col)]);
                else A.at(k - 1, col - 2) += N[j];
            }
            b[size_t(k - 1)] = rhs;
        }
        if (!solveBanded(A, b)) return nullptr;
        for (int i = 0; i < m; ++i) P[size_t(i + 2)] = ON_3dPoint(b[size_t(i)]);
    }
    for (int i = 0; i < cvs; ++i) c->SetCV(i, P[size_t(i)]);
    return c->IsValid() ? std::move(c) : nullptr;
}

// Cubic pieces from point to point, each leaving and arriving along the given tangents (handles `blend` x 2/3 of the
// chord long), joined into one curve.
std::unique_ptr<ON_NurbsCurve> hermite(const std::vector<ON_3dPoint>& p, const std::vector<ON_3dVector>& t, double blend)
{
    const int segs = int(p.size()) - 1;
    if (segs < 1) return nullptr;
    const int cvs = 3 * segs + 1;
    auto c = std::make_unique<ON_NurbsCurve>(3, false, 4, cvs);
    double at = 0;
    for (int i = 0; i < 3; ++i) c->m_knot[i] = 0;
    for (int s = 0; s < segs; ++s) {
        const ON_3dPoint a = p[size_t(s)], b = p[size_t(s + 1)];
        const double chord = a.DistanceTo(b);
        if (chord <= ON_ZERO_TOLERANCE) return nullptr;
        ON_3dVector ta = t[size_t(s)], tb = t[size_t(s + 1)];
        ta.Unitize(), tb.Unitize();
        const double h = blend * chord * 2.0 / 3.0;
        c->SetCV(3 * s, a);
        c->SetCV(3 * s + 1, a + h * ta);
        c->SetCV(3 * s + 2, b - h * tb);
        at += chord;
        for (int i = 0; i < 3; ++i) c->m_knot[3 + 3 * s + i] = at;
    }
    c->SetCV(cvs - 1, p.back());
    return c->IsValid() ? std::move(c) : nullptr;
}

// Douglas-Peucker: which vertices to keep so no left-out one lies farther than tol from the kept polyline.
void keepFar(const std::vector<ON_3dPoint>& v, size_t i0, size_t i1, double tol, std::vector<bool>& keep)
{
    if (i1 <= i0 + 1) return;
    const ON_Line l(v[i0], v[i1]);
    double far = -1;
    size_t at = i0;
    for (size_t i = i0 + 1; i < i1; ++i) {
        const double d = l.Length() > 0 ? l.MinimumDistanceTo(v[i]) : v[i].DistanceTo(v[i0]);
        if (d > far) far = d, at = i;
    }
    if (far > tol) {
        keep[at] = true;
        keepFar(v, i0, at, tol, keep);
        keepFar(v, at, i1, tol, keep);
    }
}

bool needPolyline(RunArgs& a, std::vector<ON_3dPoint>& v, bool& closed, std::string& error)
{
    const ON_Curve* c = needCurve(a, 0, error, "Polyline");
    if (!c) return false;
    if (!polyVertices(*c, v, closed)) {
        error = tr("The curve is not a polyline.");
        return false;
    }
    return true;
}

// The curve's NURBS form with each control point moved by `move(i, point at its Greville place)`.
std::unique_ptr<ON_NurbsCurve> movedControlPoints(const ON_Curve& c, const std::function<ON_3dVector(double t)>& move)
{
    auto n = std::make_unique<ON_NurbsCurve>();
    if (!c.GetNurbForm(*n)) return nullptr;
    n->ClampEnd(2);
    for (int i = 0; i < n->CVCount(); ++i) {
        ON_4dPoint h;
        n->GetCV(i, h);
        const double w = h.w != 0 ? h.w : 1;
        ON_3dPoint p(h.x / w, h.y / w, h.z / w);
        p += move(n->GrevilleAbcissa(i));
        n->SetCV(i, ON_4dPoint(p.x * w, p.y * w, p.z * w, w));
    }
    return n;
}

// The surface of the first face of input i (its own surface, untrimmed), else an error.
const ON_Surface* needSurface(RunArgs& a, size_t i, std::shared_ptr<const ON_Brep>& keep, std::string& error)
{
    const ON_BrepFace* f = needFace(a, i, keep, error);
    return f ? f->SurfaceOf() : nullptr;
}

}  // namespace

std::vector<NodeKind> splineKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = ck("curve.nurbs", "NURBS Curve", "Splines", QT_TRANSLATE_NOOP("DNURBS", "A NURBS curve with the points as its control points (closed: periodic)"));
        k.inputs = {whole("Points", Type::Point), in("Degree", Type::Integer, integer(3)), in("Periodic", Type::Boolean, boolean(false))};
        k.outputs = {out("Curve", Type::Geometry), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long d = integerOf(a.in[1]);
            if (d < 1 || d > 11) {
                error = tr("Degree must be between 1 and 11.");
                return false;
            }
            auto c = curveFromControlPoints(points(a.in[0]), int(d), yes(a.in[2]));
            if (!c) {
                error = tr("Too few points for this degree (or two in a row at the same place).");
                return false;
            }
            curveOut(a, std::move(c), 1);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.nurbs.pwk", "NURBS from Points Weights Knots", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "A NURBS curve from control points, their weights and its knots (the degree follows from how many knots)"));
        k.inputs = {whole("Points", Type::Point), maybe(whole("Weights", Type::Number)), whole("Knots", Type::Number)};
        k.outputs = {out("Curve", Type::Geometry), out("Length", Type::Number), out("Degree", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<ON_3dPoint> p = points(a.in[0]);
            std::vector<double> w = numbers(a.in[1]);
            const std::vector<double> kn = numbers(a.in[2]);
            const int order = int(kn.size()) - int(p.size()) + 2;
            if (p.size() < 2 || order < 2 || order > int(p.size())) {
                error = tr("Knots must be (points + degree - 1) numbers: the count gives the degree.");
                return false;
            }
            const bool rational = !w.empty();
            auto c = std::make_unique<ON_NurbsCurve>(3, rational, order, int(p.size()));
            for (size_t i = 0; i < kn.size(); ++i) c->m_knot[i] = kn[i];
            for (size_t i = 0; i < p.size(); ++i) {
                const double wi = rational ? w[std::min(i, w.size() - 1)] : 1;
                if (!(wi > 0)) {
                    error = tr("Weights must be more than zero.");
                    return false;
                }
                if (rational) c->SetCV(int(i), ON_4dPoint(p[i].x * wi, p[i].y * wi, p[i].z * wi, wi));
                else c->SetCV(int(i), p[i]);
            }
            if (!c->IsValid()) {
                error = tr("Not a valid curve: the knots must not go down, and none may repeat more than the degree.");
                return false;
            }
            a.out[2].push_back(Value::integer(order - 1));
            curveOut(a, std::move(c), 1);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.knots", "Knot Vector", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "Evenly spaced knots for Count control points of a degree: clamped at the ends, or periodic"));
        k.inputs = {in("Count", Type::Integer, integer(6)), in("Degree", Type::Integer, integer(3)), in("Periodic", Type::Boolean, boolean(false))};
        k.outputs = {out("Knots", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = integerOf(a.in[0]), d = integerOf(a.in[1]);
            if (d < 1 || d > 11 || n < d + 1 || n > 100000) {
                error = tr("Count must be more than Degree (1 to 11).");
                return false;
            }
            const int order = int(d) + 1;
            std::vector<double> kn(size_t(order + n - 2));
            const bool ok = yes(a.in[2]) ? ON_MakePeriodicUniformKnotVector(order, int(n), kn.data(), 1.0)
                                         : ON_MakeClampedUniformKnotVector(order, int(n), kn.data(), 1.0);
            if (!ok) {
                error = tr("No knot vector fits these numbers.");
                return false;
            }
            for (double x : kn) a.out[0].push_back(Value::number(x));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.interp.ends", "Interpolate with Tangents", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "A cubic through the points that starts and ends along the given tangents"));
        k.inputs = {whole("Points", Type::Point), in("Start Tangent", Type::Vector, vector(1, 0, 0)), in("End Tangent", Type::Vector, vector(1, 0, 0))};
        k.outputs = {out("Curve", Type::Geometry), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_3dVector t0 = vectorOf(a.in[1]), t1 = vectorOf(a.in[2]);
            if (!t0.Unitize() || !t1.Unitize()) {
                error = tr("The tangents must not be zero.");
                return false;
            }
            auto c = interpWithEnds(points(a.in[0]), t0, t1);
            if (!c) {
                error = tr("Needs two points or more, none twice in a row.");
                return false;
            }
            curveOut(a, std::move(c), 1);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.tangent.curve", "Curve through Tangents", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "A curve through the points leaving each along its own tangent; Blend sets how far the tangents pull"));
        k.inputs = {whole("Points", Type::Point), whole("Tangents", Type::Vector), in("Blend", Type::Number, num(0.5))};
        k.outputs = {out("Curve", Type::Geometry), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<ON_3dPoint> p = points(a.in[0]);
            std::vector<ON_3dVector> t;
            for (const Value& v : a.in[1])
                if (const auto c = convert(v, Type::Vector); c && c->asVector()) t.push_back(*c->asVector());
            if (t.size() != p.size()) {
                error = tr("Give one tangent for each point.");
                return false;
            }
            auto c = hermite(p, t, number(a.in[2]));
            if (!c) {
                error = tr("Needs two points or more, none twice in a row.");
                return false;
            }
            curveOut(a, std::move(c), 1);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.interp.kinky", "Interpolate with Kinks", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "A curve through the points with a kink wherever they turn more than Angle (degrees)"));
        k.inputs = {whole("Points", Type::Point), in("Degree", Type::Integer, integer(3)), in("Angle", Type::Number, num(45))};
        k.outputs = {out("Curve", Type::Geometry), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<ON_3dPoint> p = points(a.in[0]);
            const long long deg = integerOf(a.in[1]);
            if (deg != 1 && deg != 3) {
                error = tr("Degree is 1 or 3.");
                return false;
            }
            const double limit = rad(number(a.in[2]));
            std::vector<std::unique_ptr<ON_Curve>> parts;
            std::vector<ON_3dPoint> run;
            for (size_t i = 0; i < p.size(); ++i) {
                run.push_back(p[i]);
                bool kink = false;
                if (i > 0 && i + 1 < p.size()) kink = std::acos(std::clamp((p[i] - p[i - 1]).UnitVector() * (p[i + 1] - p[i]).UnitVector(), -1.0, 1.0)) > limit;
                if (kink || i + 1 == p.size()) {
                    if (run.size() >= 2) {
                        auto c = curveThroughPoints(run, run.size() > 2 ? int(deg) : 1, false);
                        if (!c) {
                            error = tr("No curve goes through these points (none may be twice in a row).");
                            return false;
                        }
                        parts.push_back(std::move(c));
                    }
                    run = {p[i]};
                }
            }
            if (parts.empty()) {
                error = tr("Needs two points or more.");
                return false;
            }
            auto joined = joinAll(std::move(parts), tolerance(a.ctx));
            curveOut(a, std::move(joined.front()), 1);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.bezier", "Bezier Span", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "A cubic from Start to End whose derivatives there are the two tangents"));
        k.inputs = {in("Start", Type::Point, point(0, 0, 0)), in("Start Tangent", Type::Vector, vector(3, 3, 0)), in("End", Type::Point, point(4, 0, 0)),
                    in("End Tangent", Type::Vector, vector(3, -3, 0))};
        k.outputs = {out("Curve", Type::Geometry), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_3dPoint s = pointOf(a.in[0]), e = pointOf(a.in[2]);
            if (s.DistanceTo(e) <= ON_ZERO_TOLERANCE) {
                error = tr("The start and end are at the same place.");
                return false;
            }
            auto c = std::make_unique<ON_NurbsCurve>(3, false, 4, 4);
            for (int i = 0; i < 3; ++i) c->m_knot[i] = 0, c->m_knot[3 + i] = 1;
            c->SetCV(0, s);
            c->SetCV(1, s + vectorOf(a.in[1]) / 3.0);
            c->SetCV(2, e - vectorOf(a.in[3]) / 3.0);
            c->SetCV(3, e);
            curveOut(a, std::move(c), 1);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.polyarc", "Poly Arc", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "Arcs from point to point, each going on smoothly from the last (a line where it runs straight)"));
        k.inputs = {whole("Points", Type::Point), maybe(in("Tangent", Type::Vector)), in("Closed", Type::Boolean, boolean(false))};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> p = points(a.in[0]);
            if (p.size() < 2) {
                error = tr("Needs two points or more.");
                return false;
            }
            if (yes(a.in[2]) && p.front().DistanceTo(p.back()) > ON_ZERO_TOLERANCE) p.push_back(p.front());
            ON_3dVector dir = a.in[1].empty() ? ON_3dVector(p[1] - p[0]) : vectorOf(a.in[1]);
            auto poly = std::make_unique<ON_PolyCurve>();
            const double tol = tolerance(a.ctx);
            for (size_t i = 0; i + 1 < p.size(); ++i) {
                if (p[i].DistanceTo(p[i + 1]) <= ON_ZERO_TOLERANCE) continue;
                std::unique_ptr<ON_Curve> seg;
                if (const auto arc = arcStartDirEnd(p[i], dir, p[i + 1], tol)) seg = std::make_unique<ON_ArcCurve>(*arc);
                else seg = std::make_unique<ON_LineCurve>(p[i], p[i + 1]);
                dir = seg->TangentAt(seg->Domain()[1]);
                poly->AppendAndMatch(seg.release());
            }
            if (poly->Count() == 0) {
                error = tr("Needs two different points or more.");
                return false;
            }
            curveOut(a, std::move(poly));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.swing", "Swing Arcs", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "Circles round the centres, and the two curves that wrap them on either side (arcs joined by tangent lines)"));
        k.inputs = {whole("Centers", Type::Point), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Radius", Type::Number, num(1))};
        k.outputs = {out("Curve A", Type::Geometry), out("Curve B", Type::Geometry), out("Circles", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<ON_3dPoint> c = points(a.in[0]);
            const ON_Plane pl = planeOf(a.in[1]);
            const double r = number(a.in[2]);
            if (c.size() < 2 || !(r > 0)) {
                error = tr("Needs two centres or more and a Radius more than zero.");
                return false;
            }
            std::vector<ON_3dPoint> flat;
            for (const auto& p : c) {
                flat.push_back(pl.ClosestPointTo(p));
                ON_Plane cp = pl;
                cp.SetOrigin(flat.back());
                a.out[2].push_back(geometry(new ON_ArcCurve(ON_Circle(cp, r))));
            }
            auto path = polylineOf(flat, false);
            const double tol = tolerance(a.ctx);
            for (int side = 0; side < 2; ++side) {
                OffsetResult o = offsetCurve(*path, pl, side ? -r : r, OffsetCorner::Round, tol);
                if (o.curves.empty()) {
                    error = o.why.empty() ? tr("The centres are too close for this radius.") : o.why;
                    return false;
                }
                for (auto& x : o.curves) a.out[size_t(side)].push_back(geometry(std::move(x)));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.sub", "Sub Curve", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "The part of a curve between two parameters (a closed curve wraps past its seam when Start is past End)"));
        k.inputs = {C(), in("Start", Type::Number, num(0)), in("End", Type::Number, num(0.5))};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const double s = number(a.in[1]), e = number(a.in[2]);
            std::unique_ptr<ON_Curve> p;
            if (s < e) p = piece(*c, s, e);
            else if (c->IsClosed() && s > e) {
                std::vector<std::unique_ptr<ON_Curve>> two;
                if (auto x = piece(*c, s, c->Domain()[1])) two.push_back(std::move(x));
                if (auto x = piece(*c, c->Domain()[0], e)) two.push_back(std::move(x));
                auto j = two.empty() ? decltype(two){} : joinAll(std::move(two), tolerance(a.ctx));
                if (j.size() == 1) p = std::move(j.front());
            }
            if (!p) {
                error = tr("Nothing lies between Start and End.");
                return false;
            }
            curveOut(a, std::move(p));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.blend", "Blend Curves", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "A curve from the end of A to the start of B, as smooth as Continuity asks (0, 1, 2), bulging by the two factors"));
        k.inputs = {in("Curve A", Type::Geometry), in("Curve B", Type::Geometry), in("Bulge A", Type::Number, num(1)), in("Bulge B", Type::Number, num(1)),
                    in("Continuity", Type::Integer, integer(1))};
        k.outputs = {out("Blend", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* ca = needCurve(a, 0, error, "Curve A");
            const ON_Curve* cb = ca ? needCurve(a, 1, error, "Curve B") : nullptr;
            Continuity cont;
            if (!cb || !continuityIn(a.in[4], cont, error)) return false;
            auto c = blendCurves({ca, true, cont, number(a.in[2])}, {cb, false, cont, number(a.in[3])}, error);
            if (!c) return false;
            curveOut(a, std::move(c));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.blend.pt", "Blend Curves through Point", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "A cubic from the end of A to the start of B, tangent to both, that passes through a point"));
        k.inputs = {in("Curve A", Type::Geometry), in("Curve B", Type::Geometry), in("Point", Type::Point, point(0, 0, 0))};
        k.outputs = {out("Blend", Type::Geometry), out("Deviation", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* ca = needCurve(a, 0, error, "Curve A");
            const ON_Curve* cb = ca ? needCurve(a, 1, error, "Curve B") : nullptr;
            if (!cb) return false;
            const ON_3dPoint p0 = ca->PointAtEnd(), p3 = cb->PointAtStart(), x = pointOf(a.in[2]);
            const ON_3dVector t0 = unitTangent(*ca, ca->Domain()[1]), t1 = unitTangent(*cb, cb->Domain()[0]);
            // Handles p0 + s t0 and p3 - r t1: at each u the point is linear in (s, r); least squares, best u.
            double best = ON_DBL_MAX, bs = 0, br = 0;
            for (int i = 1; i < 400; ++i) {
                const double u = i / 400.0, b0 = (1 - u) * (1 - u) * (1 - u), b1 = 3 * u * (1 - u) * (1 - u), b2 = 3 * u * u * (1 - u), b3 = u * u * u;
                const ON_3dVector rhs = x - (b0 + b1) * ON_3dVector(p0) - (b2 + b3) * ON_3dVector(p3);
                const ON_3dVector cs = b1 * t0, cr = -b2 * t1;
                // A faint pull towards handles a third of the chord long settles the cases where the point alone
                // does not fix both (a symmetric S fits any equal pair).
                const double lam = 1e-6 * (cs * cs + cr * cr + 1e-30), h = p0.DistanceTo(p3) / 3;
                const double a11 = cs * cs + lam, a12 = cs * cr, a22 = cr * cr + lam, det = a11 * a22 - a12 * a12;
                const double r1 = cs * rhs + lam * h, r2 = cr * rhs + lam * h;
                if (std::abs(det) < 1e-30) continue;
                const double s = (a22 * r1 - a12 * r2) / det, r = (a11 * r2 - a12 * r1) / det;
                if (s <= 0 || r <= 0) continue;  // handles pointing backwards would loop
                const double res = (s * cs + r * cr - rhs).Length();
                if (res < best) best = res, bs = s, br = r;
            }
            if (best == ON_DBL_MAX) {
                error = tr("No smooth blend passes through this point.");
                return false;
            }
            auto c = std::make_unique<ON_NurbsCurve>(3, false, 4, 4);
            for (int i = 0; i < 3; ++i) c->m_knot[i] = 0, c->m_knot[3 + i] = 1;
            c->SetCV(0, p0), c->SetCV(1, p0 + bs * t0), c->SetCV(2, p3 - br * t1), c->SetCV(3, p3);
            a.out[1].push_back(Value::number(best));
            curveOut(a, std::move(c));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.connect", "Connect Curves", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "Curves in order joined into one by blends from each end to the next start (Close: back to the first)"));
        k.inputs = {whole("Curves", Type::Geometry), in("Continuity", Type::Integer, integer(1)), in("Close", Type::Boolean, boolean(false)),
                    in("Bulge", Type::Number, num(1))};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<const ON_Curve*> cs;
            for (const Value& v : a.in[0])
                if (const auto* c = ON_Curve::Cast(geometryOf(v))) cs.push_back(c);
            Continuity cont;
            if (!continuityIn(a.in[1], cont, error)) return false;
            if (cs.empty()) {
                error = tr("There are no curves to connect.");
                return false;
            }
            const double bulge = number(a.in[3]), tol = tolerance(a.ctx);
            std::vector<std::unique_ptr<ON_Curve>> parts;
            const size_t links = yes(a.in[2]) ? cs.size() : cs.size() - 1;
            for (size_t i = 0; i < cs.size(); ++i) {
                parts.emplace_back(cs[i]->DuplicateCurve());
                if (i >= links) continue;
                const ON_Curve* next = cs[(i + 1) % cs.size()];
                if (cs[i]->PointAtEnd().DistanceTo(next->PointAtStart()) <= tol) continue;
                std::string why;
                auto b = blendCurves({cs[i], true, cont, bulge}, {next, false, cont, bulge}, why);
                if (b) parts.push_back(std::move(b));
            }
            auto joined = joinAll(std::move(parts), tol);
            if (joined.size() > 1 && a.item == 0) a.warnings.push_back(tr("Not everything joined into one curve."));
            for (auto& j : joined) a.out[0].push_back(geometry(std::move(j)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.match", "Match Curve", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "Curve A's end changed to meet the start of B, as smooth as Continuity asks (0, 1, 2)"));
        k.inputs = {in("Curve A", Type::Geometry), in("Curve B", Type::Geometry), in("Continuity", Type::Integer, integer(1))};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* ca = needCurve(a, 0, error, "Curve A");
            const ON_Curve* cb = ca ? needCurve(a, 1, error, "Curve B") : nullptr;
            Continuity cont;
            if (!cb || !continuityIn(a.in[2], cont, error)) return false;
            MatchResult r = matchCurveEnd(*ca, true, endFrame(*cb, false), cont, Preserve::Position, tolerance(a.ctx));
            if (!r.curve) {
                error = r.why.empty() ? tr("The curves could not be matched.") : r.why;
                return false;
            }
            curveOut(a, std::move(r.curve));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.tween", "Tween Curve", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "A curve part way from A (Factor 0) to B (Factor 1)"));
        k.inputs = {in("Curve A", Type::Geometry), in("Curve B", Type::Geometry), in("Factor", Type::Number, num(0.5))};
        k.outputs = {out("Tween", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* ca = needCurve(a, 0, error, "Curve A");
            const ON_Curve* cb = ca ? needCurve(a, 1, error, "Curve B") : nullptr;
            if (!cb) return false;
            const double f = number(a.in[2]);
            std::unique_ptr<ON_NurbsCurve> na(ca->NurbsCurve()), nb(cb->NurbsCurve());
            if (!na || !nb) {
                error = tr("The curves have no NURBS form.");
                return false;
            }
            if (!sameStructure(*na, *nb)) {
                // Built differently: both rebuilt alike (as many points as the richer one, at least 12).
                const int pts = std::max({12, na->CVCount(), nb->CVCount()});
                double dev = 0;
                std::string why;
                na = rebuildCurve(*ca, pts, 3, false, dev, why);
                nb = na ? rebuildCurve(*cb, pts, 3, false, dev, why) : nullptr;
                if (!na || !nb) {
                    error = why.empty() ? tr("The curves could not be matched up.") : why;
                    return false;
                }
                if (a.item == 0) a.warnings.push_back(tr("The curves are built differently: both were rebuilt with %1 points first.", pts));
            }
            auto t = std::make_unique<ON_NurbsCurve>(*na);
            for (int i = 0; i < t->CVCount(); ++i) {
                ON_4dPoint p, q;
                na->GetCV(i, p), nb->GetCV(i, q);
                t->SetCV(i, ON_4dPoint(p.x + f * (q.x - p.x), p.y + f * (q.y - p.y), p.z + f * (q.z - p.z), p.w + f * (q.w - p.w)));
            }
            curveOut(a, std::move(t));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.catenary", "Catenary", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "The curve a chain of a length hangs in between two points under gravity"));
        k.inputs = {in("Point A", Type::Point, point(0, 0, 0)), in("Point B", Type::Point, point(10, 0, 0)), in("Length", Type::Number, num(12)),
                    in("Gravity", Type::Vector, vector(0, 0, -1))};
        k.outputs = {out("Catenary", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_3dVector down = vectorOf(a.in[3]);
            if (!down.Unitize()) {
                error = tr("Gravity must not be zero.");
                return false;
            }
            auto c = catenary(pointOf(a.in[0]), pointOf(a.in[1]), down, number(a.in[2]), tolerance(a.ctx), error);
            if (!c) return false;
            curveOut(a, std::move(c));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.on.surface", "Curve on Surface", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "A smooth curve on a surface through places given as (u, v) from 0 to 1 (a point's X and Y)"));
        k.inputs = {in("Surface", Type::Geometry), whole("UV", Type::Point), in("Closed", Type::Boolean, boolean(false))};
        k.outputs = {out("Curve", Type::Geometry), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Surface* s = needSurface(a, 0, keep, error);
            if (!s) return false;
            std::vector<ON_2dPoint> uv;
            for (const ON_3dPoint& p : points(a.in[1])) uv.emplace_back(s->Domain(0).ParameterAt(p.x), s->Domain(1).ParameterAt(p.y));
            auto c = interpCurveOnSurface(*s, uv, yes(a.in[2]), tolerance(a.ctx));
            if (!c) {
                error = tr("Needs two places or more (three when closed), none twice in a row.");
                return false;
            }
            curveOut(a, std::move(c), 1);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.geodesic", "Geodesic", "Splines",
                        QT_TRANSLATE_NOOP("DNURBS", "The shortest curve on a surface between the places nearest two points"));
        k.inputs = {in("Surface", Type::Geometry), in("Start", Type::Point, point(0, 0, 0)), in("End", Type::Point, point(1, 1, 0))};
        k.outputs = {out("Geodesic", Type::Geometry), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = needFace(a, 0, keep, error);
            if (!f) return false;
            ShortPathFinder finder(*f);
            double u0 = 0, v0 = 0, u1 = 0, v1 = 0;
            nearestOnSurface(*f, pointOf(a.in[1]), u0, v0);
            nearestOnSurface(*f, pointOf(a.in[2]), u1, v1);
            auto c = finder.solve(ON_2dPoint(u0, v0), ON_2dPoint(u1, v1), tolerance(a.ctx), error);
            if (!c) return false;
            curveOut(a, std::move(c), 1);
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

std::vector<NodeKind> utilityKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = ck("curve.extend", "Extend Curve", "Utilities",
                        QT_TRANSLATE_NOOP("DNURBS", "A curve made longer at its start and end; Type 0 straight, 1 an arc, 2 carrying its own shape on"));
        k.inputs = {C(), in("Type", Type::Integer, integer(0)), in("Start", Type::Number, num(1)), in("End", Type::Number, num(1))};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const long long ty = integerOf(a.in[1]);
            if (ty < 0 || ty > 2) {
                error = tr("Type is 0 (line), 1 (arc) or 2 (smooth).");
                return false;
            }
            const ExtendKind kind = ty == 0 ? ExtendKind::Line : ty == 1 ? ExtendKind::Arc : ExtendKind::Smooth;
            std::unique_ptr<ON_Curve> r(c->DuplicateCurve());
            const double tol = tolerance(a.ctx);
            for (int end = 0; end < 2; ++end) {
                const double len = number(a.in[size_t(2 + end)]);
                if (len <= 0) continue;
                auto e = extendByLength(*r, end == 1, len, kind, tol, error);
                if (!e) return false;
                r = std::move(e);
            }
            curveOut(a, std::move(r));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.fillet", "Fillet at Parameter", "Utilities", QT_TRANSLATE_NOOP("DNURBS", "The corner of a curve at a parameter rounded with an arc of a radius"));
        k.inputs = {C(), in("Parameter", Type::Number, num(0.5)), in("Radius", Type::Number, num(1))};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const double t = number(a.in[1]), r = number(a.in[2]), tol = tolerance(a.ctx);
            auto pa = piece(*c, c->Domain()[0], t), pb = piece(*c, t, c->Domain()[1]);
            if (!pa || !pb) {
                error = tr("Parameter must lie inside the curve, at a corner.");
                return false;
            }
            CurveCorner cc = filletCurves(*pa, pa->PointAtStart(), *pb, pb->PointAtEnd(), c->PointAt(t), r, tol);
            if (!cc.ok()) {
                error = cc.error;
                return false;
            }
            std::vector<std::unique_ptr<ON_Curve>> parts;
            parts.push_back(std::move(cc.a));
            if (cc.link) parts.push_back(std::move(cc.link));
            parts.push_back(std::move(cc.b));
            auto j = joinAll(std::move(parts), tol);
            curveOut(a, std::move(j.front()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.fillet.all", "Fillet Corners", "Utilities", QT_TRANSLATE_NOOP("DNURBS", "Every sharp corner of a curve rounded with an arc of a radius"));
        k.inputs = {C(), in("Radius", Type::Number, num(1))};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            CornersResult r = filletCorners(*c, number(a.in[1]), tolerance(a.ctx), rad(1));
            if (!r.curve) {
                if (r.corners == 0) {  // nothing to round: the curve as it is
                    curveOut(a, std::unique_ptr<ON_Curve>(c->DuplicateCurve()));
                    return true;
                }
                error = r.why.empty() ? tr("The corners cannot be rounded with this radius.") : r.why;
                return false;
            }
            if (r.skipped && a.item == 0) a.warnings.push_back(tr("Some corners were too small for the radius and stay sharp."));
            curveOut(a, std::move(r.curve));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.fillet.distance", "Fillet by Distance", "Utilities",
                        QT_TRANSLATE_NOOP("DNURBS", "Each corner of a polyline rounded, the arc starting Distance back from the corner along both sides"));
        k.inputs = {in("Polyline", Type::Geometry), in("Distance", Type::Number, num(0.5))};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> v;
            bool closed = false;
            if (!needPolyline(a, v, closed, error)) return false;
            const double d = number(a.in[1]), tol = tolerance(a.ctx);
            if (!(d > 0) || v.size() < 3) {
                curveOut(a, std::unique_ptr<ON_Curve>(polylineOf(v, closed).release()));
                return true;
            }
            const size_t n = v.size();
            // At each corner the setback: Distance, but at most half of either side.
            struct Corner { ON_3dPoint a, b; bool round = false; };
            std::vector<Corner> cs(n);
            for (size_t i = 0; i < n; ++i) {
                if (!closed && (i == 0 || i + 1 == n)) continue;
                const ON_3dPoint& p = v[(i + n - 1) % n];
                const ON_3dPoint& q = v[i];
                const ON_3dPoint& r = v[(i + 1) % n];
                ON_3dVector u = p - q, w = r - q;
                const double s = std::min({d, 0.5 * u.Length(), 0.5 * w.Length()});
                if (!u.Unitize() || !w.Unitize() || u.IsParallelTo(w, 1e-6) != 0 || s <= tol) continue;
                cs[i] = {q + s * u, q + s * w, true};
            }
            auto poly = std::make_unique<ON_PolyCurve>();
            ON_3dPoint at = closed ? (cs[0].round ? cs[0].b : v[0]) : v[0];
            const size_t last = closed ? n : n - 1;
            for (size_t k2 = 1; k2 <= last; ++k2) {
                const size_t i = k2 % n;
                const ON_3dPoint into = cs[i].round ? cs[i].a : v[i];
                if (at.DistanceTo(into) > ON_ZERO_TOLERANCE) poly->AppendAndMatch(new ON_LineCurve(at, into));
                at = into;
                if (cs[i].round) {
                    if (const auto arc = arcStartDirEnd(cs[i].a, v[i] - cs[i].a, cs[i].b, tol)) poly->AppendAndMatch(new ON_ArcCurve(*arc));
                    else poly->AppendAndMatch(new ON_LineCurve(cs[i].a, cs[i].b));
                    at = cs[i].b;
                }
            }
            curveOut(a, std::move(poly));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.fit", "Fit Curve", "Utilities", QT_TRANSLATE_NOOP("DNURBS", "A curve refitted with as few control points as keep it within Tolerance, of a degree"));
        k.inputs = {C(), in("Degree", Type::Integer, integer(3)), in("Tolerance", Type::Number, num(0.01))};
        k.outputs = {out("Curve", Type::Geometry), out("Deviation", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const long long d = integerOf(a.in[1]);
            if (d < 1 || d > 11) {
                error = tr("Degree must be between 1 and 11.");
                return false;
            }
            FitResult r = refitToTolerance(*c, number(a.in[2]), int(d), tolerance(a.ctx));
            if (!r.curve) {
                error = r.why.empty() ? tr("The curve could not be refitted.") : r.why;
                return false;
            }
            a.out[1].push_back(Value::number(r.deviation));
            curveOut(a, std::move(r.curve));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.rebuild", "Rebuild Curve", "Utilities", QT_TRANSLATE_NOOP("DNURBS", "A curve rebuilt with Count control points of a degree (Tangents: keep the end directions)"));
        k.inputs = {C(), in("Degree", Type::Integer, integer(3)), in("Count", Type::Integer, integer(10)), in("Tangents", Type::Boolean, boolean(false))};
        k.outputs = {out("Curve", Type::Geometry), out("Deviation", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const long long d = integerOf(a.in[1]), n = integerOf(a.in[2]);
            if (d < 1 || d > 11 || n < d + 1 || n > 10000) {
                error = tr("Count must be more than Degree (1 to 11), and at most 10000.");
                return false;
            }
            double dev = 0;
            auto r = rebuildCurve(*c, int(n), int(d), yes(a.in[3]), dev, error);
            if (!r) return false;
            a.out[1].push_back(Value::number(dev));
            curveOut(a, std::move(r));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.simplify", "Simplify Curve", "Utilities",
                        QT_TRANSLATE_NOOP("DNURBS", "Pieces of a curve that are lines or arcs within Tolerance made true lines and arcs"));
        k.inputs = {C(), in("Tolerance", Type::Number, num(0.01))};
        k.outputs = {out("Curve", Type::Geometry), out("Simplified", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            SimplifyResult r = simplifyCurve(*c, std::max(number(a.in[1]), 1e-9));
            a.out[1].push_back(Value::boolean(bool(r.curve)));
            curveOut(a, r.curve ? std::move(r.curve) : std::unique_ptr<ON_Curve>(c->DuplicateCurve()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.to.polyline", "Curve to Polyline", "Utilities",
                        QT_TRANSLATE_NOOP("DNURBS", "A polyline within Tolerance of a curve; segments turn at most Angle (degrees, 0: any) and stay between Min and Max Edge"));
        k.inputs = {C(), in("Tolerance", Type::Number, num(0.01)), in("Angle", Type::Number, num(0)), in("Min Edge", Type::Number, num(0)),
                    in("Max Edge", Type::Number, num(0))};
        k.outputs = {out("Polyline", Type::Geometry), out("Segments", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            ConvertOptions o;
            o.tolerance = std::max(number(a.in[1]), 1e-9);
            o.angle = rad(std::max(0.0, number(a.in[2])));
            o.minLength = std::max(0.0, number(a.in[3]));
            o.maxLength = std::max(0.0, number(a.in[4]));
            o.simplifyInput = false;
            ConvertResult r = convertCurve(*c, o, tolerance(a.ctx));
            if (!r.curve) {
                error = r.why.empty() ? tr("The curve could not be turned into a polyline.") : r.why;
                return false;
            }
            a.out[1].push_back(Value::integer(segmentCount(*r.curve, tolerance(a.ctx))));
            curveOut(a, std::move(r.curve));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.explode", "Explode Curve", "Utilities",
                        QT_TRANSLATE_NOOP("DNURBS", "A curve's segments as separate curves, and the points where they meet (Recursive: polylines inside it too)"));
        k.inputs = {C(), in("Recursive", Type::Boolean, boolean(true))};
        k.outputs = {out("Segments", Type::Geometry), out("Vertices", Type::Point)};
        for (Port& p : k.outputs) p.list = true;  // N-B: one branch per curve
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            std::vector<std::unique_ptr<ON_Curve>> segs;
            const auto* poly = ON_PolyCurve::Cast(c);
            if (poly && !yes(a.in[1]))
                for (int i = 0; i < poly->Count(); ++i) segs.emplace_back(poly->SegmentCurve(i)->DuplicateCurve());
            else segs = explodeCurve(*c, tolerance(a.ctx));
            for (const auto& s : segs) a.out[1].push_back(Value::point(s->PointAtStart()));
            if (!segs.empty() && !c->IsClosed()) a.out[1].push_back(Value::point(segs.back()->PointAtEnd()));
            for (auto& s : segs) a.out[0].push_back(geometry(std::move(s)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.seam", "Seam", "Utilities", QT_TRANSLATE_NOOP("DNURBS", "A closed curve that starts (and ends) at another parameter; the shape stays the same"));
        k.inputs = {C(), in("Parameter", Type::Number, num(0))};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            auto r = withSeamAt(*c, c->PointAt(number(a.in[1])), tolerance(a.ctx), error);
            if (!r) return false;
            curveOut(a, std::move(r));
            return true;
        };
        ks.push_back(std::move(k));
    }
    for (int three = 0; three < 2; ++three) {
        NodeKind k = three ? ck("curve.offset.loose3d", "Offset Loose 3D", "Utilities",
                                QT_TRANSLATE_NOOP("DNURBS", "Each control point moved Distance away from the curve's centre of curvature (in space; quick, not exact)"))
                           : ck("curve.offset.loose", "Offset Loose", "Utilities",
                                QT_TRANSLATE_NOOP("DNURBS", "Each control point moved Distance sideways in a plane (to the left; quick, not exact)"));
        k.inputs = {C(), in("Distance", Type::Number, num(1))};
        if (!three) k.inputs.push_back(in("Plane", Type::Plane, plane(ON_Plane::World_xy)));
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [three](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const double d = number(a.in[1]);
            const ON_3dVector z = three ? ON_3dVector::ZAxis : planeOf(a.in[2]).zaxis;
            ON_3dVector lastN = anyPerpendicular(unitTangent(*c, c->Domain()[0]));
            auto r = movedControlPoints(*c, [&](double t) {
                ON_3dVector n;
                if (three) {
                    n = -curvatureAt(*c, t);  // away from the centre
                    if (!n.Unitize()) n = lastN;
                    lastN = n;
                } else {
                    n = ON_CrossProduct(z, unitTangent(*c, t));
                    if (!n.Unitize()) n = ON_3dVector::ZeroVector;
                }
                return d * n;
            });
            if (!r) {
                error = tr("The curve has no NURBS form.");
                return false;
            }
            curveOut(a, std::move(r));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.offset.srf", "Offset on Surface", "Utilities",
                        QT_TRANSLATE_NOOP("DNURBS", "A curve lying on a surface moved across it by Distance, measured along the surface"));
        k.inputs = {C(), in("Distance", Type::Number, num(1)), in("Surface", Type::Geometry)};
        k.outputs = {out("Curves", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            std::shared_ptr<const ON_Brep> keep;
            const ON_Surface* s = c ? needSurface(a, 2, keep, error) : nullptr;
            if (!s) return false;
            OffsetOnSurface r = offsetCurveOnSurface(*c, *s, number(a.in[1]), tolerance(a.ctx));
            if (r.curves.empty()) {
                error = r.why.empty() ? tr("Nothing is left of the offset.") : r.why;
                return false;
            }
            if (r.clipped && a.item == 0) a.warnings.push_back(tr("Parts that ran off the surface were left out."));
            for (auto& x : r.curves) a.out[0].push_back(geometry(std::move(x)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.project", "Project Curve", "Utilities", QT_TRANSLATE_NOOP("DNURBS", "A curve projected along a direction onto a surface or polysurface"));
        k.inputs = {C(), in("Brep", Type::Geometry), in("Direction", Type::Vector, vector(0, 0, -1))};
        k.outputs = {out("Curves", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepOf(a.in[1], keep);
            ON_3dVector dir = vectorOf(a.in[2]);
            if (!b || !dir.Unitize()) {
                error = tr("Brep takes a surface or polysurface, and Direction must not be zero.");
                return false;
            }
            auto r = projectCurve(*c, *b, dir, tolerance(a.ctx));
            if (r.empty()) {
                error = tr("The curve does not land on the surface along this direction.");
                return false;
            }
            for (auto& x : r) a.out[0].push_back(geometry(std::move(x)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.pull", "Pull Curve", "Utilities", QT_TRANSLATE_NOOP("DNURBS", "A curve pulled onto a surface, polysurface or mesh (each point to its nearest place)"));
        k.inputs = {C(), in("Surface", Type::Geometry)};
        k.outputs = {out("Curves", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const double tol = tolerance(a.ctx);
            if (const auto* m = ON_Mesh::Cast(geometryOf(a.in[1]))) {
                auto r = pullCurveToMesh(*c, *m, tol);
                if (!r) {
                    error = tr("The curve could not be pulled onto the mesh.");
                    return false;
                }
                a.out[0].push_back(geometry(std::move(r)));
                return true;
            }
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepOf(a.in[1], keep);
            if (!b) {
                error = tr("Surface takes a surface, polysurface or mesh.");
                return false;
            }
            auto r = pullCurve(*c, *b, tol);
            if (r.empty()) {
                error = tr("The curve could not be pulled onto the surface.");
                return false;
            }
            for (auto& x : r) a.out[0].push_back(geometry(std::move(x)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.polyline.collapse", "Collapse Polyline", "Utilities",
                        QT_TRANSLATE_NOOP("DNURBS", "Polyline segments shorter than Tolerance shrunk to a point (their middle)"));
        k.inputs = {in("Polyline", Type::Geometry), in("Tolerance", Type::Number, num(0.1))};
        k.outputs = {out("Polyline", Type::Geometry), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> v;
            bool closed = false;
            if (!needPolyline(a, v, closed, error)) return false;
            const double tol = number(a.in[1]);
            int collapsed = 0;
            for (bool again = true; again && v.size() > 2;) {
                again = false;
                const size_t edges = closed ? v.size() : v.size() - 1;
                for (size_t i = 0; i < edges && v.size() > 2; ++i) {
                    const size_t j = (i + 1) % v.size();
                    if (v[i].DistanceTo(v[j]) >= tol) continue;
                    // Open ends stay where they are; elsewhere both points become their middle.
                    const ON_3dPoint m = !closed && i == 0 ? v[i] : !closed && j + 1 == v.size() ? v[j] : 0.5 * (v[i] + v[j]);
                    v[i] = m;
                    v.erase(v.begin() + long(j));
                    ++collapsed, again = true;
                    break;
                }
            }
            a.out[1].push_back(Value::integer(collapsed));
            curveOut(a, std::unique_ptr<ON_Curve>(polylineOf(v, closed).release()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.polyline.reduce", "Reduce Polyline", "Utilities",
                        QT_TRANSLATE_NOOP("DNURBS", "Polyline vertices left out while the result stays within Tolerance of every one"));
        k.inputs = {in("Polyline", Type::Geometry), in("Tolerance", Type::Number, num(0.1))};
        k.outputs = {out("Polyline", Type::Geometry), out("Removed", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> v;
            bool closed = false;
            if (!needPolyline(a, v, closed, error)) return false;
            std::vector<ON_3dPoint> w = v;
            if (closed) w.push_back(v.front());
            std::vector<bool> keep(w.size(), false);
            keep.front() = keep.back() = true;
            if (closed && w.size() > 3) {
                // A closed one: split at the vertex farthest from the first so each half has two fixed ends.
                size_t far = 0;
                for (size_t i = 0; i < w.size(); ++i)
                    if (w[i].DistanceTo(w[0]) > w[far].DistanceTo(w[0])) far = i;
                keep[far] = true;
                keepFar(w, 0, far, number(a.in[1]), keep);
                keepFar(w, far, w.size() - 1, number(a.in[1]), keep);
            } else keepFar(w, 0, w.size() - 1, number(a.in[1]), keep);
            std::vector<ON_3dPoint> r;
            for (size_t i = 0; i < w.size(); ++i)
                if (keep[i] && !(closed && i + 1 == w.size())) r.push_back(w[i]);
            a.out[1].push_back(Value::integer((long long)(v.size() - r.size())));
            curveOut(a, std::unique_ptr<ON_Curve>(polylineOf(r, closed).release()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.polyline.smooth", "Smooth Polyline", "Utilities",
                        QT_TRANSLATE_NOOP("DNURBS", "Each vertex moved towards the middle of its neighbours by Strength (0 to 1), Times over; open ends stay"));
        k.inputs = {in("Polyline", Type::Geometry), in("Strength", Type::Number, num(0.5)), in("Times", Type::Integer, integer(1))};
        k.outputs = {out("Polyline", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> v;
            bool closed = false;
            if (!needPolyline(a, v, closed, error)) return false;
            const double s = std::clamp(number(a.in[1]), 0.0, 1.0);
            const long long times = std::clamp<long long>(integerOf(a.in[2]), 0, 10000);
            const size_t n = v.size();
            for (long long it = 0; it < times && n > 2; ++it) {
                std::vector<ON_3dPoint> w = v;
                for (size_t i = 0; i < n; ++i) {
                    if (!closed && (i == 0 || i + 1 == n)) continue;
                    const ON_3dPoint m = 0.5 * (v[(i + n - 1) % n] + v[(i + 1) % n]);
                    w[i] = v[i] + s * (m - v[i]);
                }
                v = std::move(w);
            }
            curveOut(a, std::unique_ptr<ON_Curve>(polylineOf(v, closed).release()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

}  // namespace dn::nodes::kindlib::crv
