// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card I (docs/commands/curve_nodes.md): curve primitives. Arcs (plane and angles, three points, start-end-
// direction, a changed arc, two tangent arcs), circles (three points, centre-normal-radius, fitted, tangent to two or
// three curves, in a triangle), ellipses, lines (fitted, between two planes, on another line), polygons, rectangles,
// and lines and arcs tangent to circles. Arcs through points use ArcMath (the Arc command's own), biarcs CurveExtras
// (BlendCrv's arc blend), rounded corners CurveCorners (FilletCorners), fitted lines ThroughPoints (LineThroughPt).
#include <algorithm>
#include <cmath>

#include "core/ArcMath.h"
#include "core/CurveCorners.h"
#include "core/CurveExtras.h"
#include "core/CurveMath.h"
#include "core/ThroughPoints.h"
#include "core/Tr.h"
#include "core/nodes/KindsCurveMore.h"

namespace dn::nodes::kindlib::crv {

namespace {

Value arcValue(const ON_Arc& a) { return geometry(new ON_ArcCurve(a)); }

bool positive(double v, std::string& error, const char* what)
{
    if (v > 0 && std::isfinite(v)) return true;
    error = tr("%1 must be more than zero.", tr(what));
    return false;
}

// Rounds a closed polyline's corners (radius 0: as it is).
bool rounded(std::unique_ptr<ON_Curve>& c, double r, double tol, RunArgs& a, std::string& error)
{
    if (r <= 0) return true;
    CornersResult res = filletCorners(*c, r, tol, rad(1));
    if (!res.curve) {
        error = res.why.empty() ? tr("The corners cannot be rounded with this radius.") : res.why;
        return false;
    }
    if (res.skipped && a.item == 0) a.warnings.push_back(tr("Some corners were too small for the radius and stay sharp."));
    c = std::move(res.curve);
    return true;
}

Value polygonOut(std::unique_ptr<ON_Curve> c, RunArgs& a, int lengthOut)
{
    if (lengthOut >= 0) a.out[size_t(lengthOut)].push_back(Value::number(lengthOf(*c)));
    return geometry(std::move(c));
}

// The circle a curve is (an arc counts as its whole circle), else an error.
bool circleOf(RunArgs& a, size_t i, const char* port, ON_Circle& out, std::string& error)
{
    const ON_Curve* c = needCurve(a, i, error, port);
    if (!c) return false;
    ON_Arc arc;
    if (!c->IsArc(nullptr, &arc, tolerance(a.ctx))) {
        error = tr("%1 takes a circle or an arc.", tr(port));
        return false;
    }
    out = ON_Circle(arc.plane, arc.Radius());
    return true;
}

// The plane two circles share (the first one's, its origin moved); an error when they do not lie in it.
bool sharedPlane(const ON_Circle& a, const ON_Circle& b, double tol, ON_Plane& pl, std::string& error)
{
    pl = a.plane;
    if (std::abs(pl.DistanceTo(b.Center())) > tol || ON_CrossProduct(pl.zaxis, b.plane.zaxis).Length() > 1e-6) {
        error = tr("The two circles must lie in one plane.");
        return false;
    }
    return true;
}

// The point of a curve nearest c, and the unit direction from it to c (a distance field's gradient).
double distanceTo(const ON_Curve& k, const ON_3dPoint& c, ON_3dVector& grad)
{
    const ON_3dPoint q = k.PointAt(closestParameter(k, c));
    grad = c - q;
    const double d = grad.Length();
    if (!grad.Unitize()) grad = ON_3dVector::ZeroVector;
    return d;
}

// A circle tangent to two (three) curves, its centre found by Newton steps in the plane from the guide point.
bool tangentCircle(const std::vector<const ON_Curve*>& cs, const ON_Plane& pl, const ON_3dPoint& guide, ON_Circle& out)
{
    ON_3dPoint c = pl.ClosestPointTo(guide);
    double r = 0;
    for (int it = 0; it < 200; ++it) {
        std::vector<double> d(cs.size());
        std::vector<ON_3dVector> g(cs.size());
        for (size_t i = 0; i < cs.size(); ++i) {
            d[i] = distanceTo(*cs[i], c, g[i]);
            g[i] = g[i] - (g[i] * pl.zaxis) * pl.zaxis;  // within the plane
        }
        ON_3dVector step;
        if (cs.size() == 2) {
            // Onto the line where both distances agree, then along it towards the guide.
            const ON_3dVector grad = g[0] - g[1];
            const double gg = grad * grad;
            if (gg < 1e-20) return false;
            step = -(d[0] - d[1]) / gg * grad;
            ON_3dVector along = ON_CrossProduct(pl.zaxis, grad);
            along.Unitize();
            step += 0.5 * ((guide - (c + step)) * along) * along;
        } else {
            // Two equations in two unknowns (x, y in the plane): d0 - d1 = 0, d0 - d2 = 0.
            const ON_3dVector r1 = g[0] - g[1], r2 = g[0] - g[2];
            const double a11 = r1 * pl.xaxis, a12 = r1 * pl.yaxis, a21 = r2 * pl.xaxis, a22 = r2 * pl.yaxis;
            const double det = a11 * a22 - a12 * a21;
            if (std::abs(det) < 1e-20) return false;
            const double f1 = d[0] - d[1], f2 = d[0] - d[2];
            const double dx = (a22 * f1 - a12 * f2) / det, dy = (-a21 * f1 + a11 * f2) / det;
            step = -(dx * pl.xaxis + dy * pl.yaxis);
        }
        // Never jump further than the circle is big (the distance fields bend).
        const double cap = std::max(1e-9, 0.5 * d[0]);
        if (step.Length() > cap) step = step * (cap / step.Length());
        c += step;
        r = d[0];
        if (step.Length() < 1e-12 * std::max(1.0, r)) break;
    }
    std::vector<ON_3dVector> g(cs.size());
    std::vector<double> d(cs.size());
    for (size_t i = 0; i < cs.size(); ++i) d[i] = distanceTo(*cs[i], c, g[i]);
    r = d[0];
    for (double x : d)
        if (std::abs(x - r) > 1e-6 * std::max(1.0, r)) return false;
    if (!(r > 0)) return false;
    ON_Plane cp = pl;
    cp.SetOrigin(c);
    out = ON_Circle(cp, r);
    return true;
}

ON_Plane planeOfCurves(const std::vector<const ON_Curve*>& cs, double tol)
{
    for (const ON_Curve* c : cs) {
        ON_Plane p;
        if (c->IsPlanar(&p, tol) && !c->IsLinear(tol)) return p;
    }
    return ON_Plane::World_xy;
}

// The rectangle with corners at (x0, y0) and (x1, y1) in the plane's coordinates.
std::unique_ptr<ON_Curve> rectIn(const ON_Plane& pl, double x0, double y0, double x1, double y1)
{
    std::vector<ON_3dPoint> v = {pl.PointAt(x0, y0), pl.PointAt(x1, y0), pl.PointAt(x1, y1), pl.PointAt(x0, y1)};
    return polylineOf(v, true);
}

// Card 58F: a rectangle with its corners rounded by r, made at once (lines and quarter arcs, from the middle of the first
// side's straight part round as rectIn runs); nothing when r does not leave every side a straight part (the general
// corner rounding then says what fits). Rounding each rectangle's corners the general way took 2-3 ms a rectangle.
std::unique_ptr<ON_Curve> roundedRectIn(const ON_Plane& pl, double x0, double y0, double x1, double y1, double r, double tol)
{
    if (!(r > 0) || 2 * r >= std::min(x1 - x0, y1 - y0) - tol) return nullptr;
    auto poly = std::make_unique<ON_PolyCurve>();
    const double xs[4] = {x1, x1, x0, x0}, ys[4] = {y0, y1, y1, y0};  // the corners, anticlockwise from (x1, y0)
    const double dx[4] = {-1, -1, 1, 1}, dy[4] = {1, -1, -1, 1};       // towards each corner's arc centre
    ON_3dPoint from = pl.PointAt(x0 + r, y0);
    for (int k = 0; k < 4; ++k) {
        const ON_3dPoint centre = pl.PointAt(xs[k] + dx[k] * r, ys[k] + dy[k] * r);
        const double start = -0.5 * ON_PI + 0.5 * ON_PI * k;  // each arc a quarter turn on from the last
        ON_Arc arc(ON_Plane(centre, pl.xaxis, pl.yaxis), r, 0.5 * ON_PI);
        arc.SetAngleIntervalRadians(ON_Interval(start, start + 0.5 * ON_PI));
        poly->Append(new ON_LineCurve(from, arc.StartPoint()));
        poly->Append(new ON_ArcCurve(arc));
        from = arc.EndPoint();
    }
    return poly;
}

}  // namespace

std::vector<NodeKind> primitiveKinds()
{
    std::vector<NodeKind> ks;
    // ---- arcs
    {
        NodeKind k = ck("curve.arc", "Arc", "Primitives", QT_TRANSLATE_NOOP("DNURBS", "An arc on a plane round its origin, from a start to an end angle (radians, from the plane's X axis)"));
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Radius", Type::Number, num(1)), in("Start Angle", Type::Number, num(0)),
                    in("End Angle", Type::Number, num(ON_PI))};
        k.outputs = {out("Arc", Type::Geometry), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const double r = number(a.in[1]), s = number(a.in[2]), e = number(a.in[3]);
            if (!positive(r, error, "Radius")) return false;
            if (!(e > s) || e - s > 2 * ON_PI + 1e-12) {
                error = tr("End Angle must be past Start Angle, by at most a whole turn (2 pi).");
                return false;
            }
            const ON_Arc arc(ON_Circle(planeOf(a.in[0]), r), ON_Interval(s, std::min(e, s + 2 * ON_PI)));
            a.out[0].push_back(arcValue(arc));
            a.out[1].push_back(Value::number(arc.Length()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.arc.3pt", "Arc 3 Points", "Primitives", QT_TRANSLATE_NOOP("DNURBS", "An arc from A through B to C"));
        k.inputs = {in("A", Type::Point, point(0, 0, 0)), in("B", Type::Point, point(1, 1, 0)), in("C", Type::Point, point(2, 0, 0))};
        k.outputs = {out("Arc", Type::Geometry), out("Plane", Type::Plane), out("Radius", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto arc = arcStartPointEnd(pointOf(a.in[0]), pointOf(a.in[1]), pointOf(a.in[2]), tolerance(a.ctx));
            if (!arc) {
                error = tr("No arc goes through these points (they lie in a line, or two are at the same place).");
                return false;
            }
            a.out[0].push_back(arcValue(*arc));
            a.out[1].push_back(Value::plane(arc->plane));
            a.out[2].push_back(Value::number(arc->Radius()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.arc.sed", "Arc Start End Direction", "Primitives", QT_TRANSLATE_NOOP("DNURBS", "An arc from Start, leaving along Direction, to End"));
        k.inputs = {in("Start", Type::Point, point(0, 0, 0)), in("End", Type::Point, point(2, 0, 0)), in("Direction", Type::Vector, vector(0, 1, 0))};
        k.outputs = {out("Arc", Type::Geometry), out("Plane", Type::Plane), out("Radius", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto arc = arcStartDirEnd(pointOf(a.in[0]), vectorOf(a.in[2]), pointOf(a.in[1]), tolerance(a.ctx));
            if (!arc) {
                error = tr("No arc fits: Direction points straight at End, or the points are at the same place.");
                return false;
            }
            a.out[0].push_back(arcValue(*arc));
            a.out[1].push_back(Value::plane(arc->plane));
            a.out[2].push_back(Value::number(arc->Radius()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.arc.modify", "Modified Arc", "Primitives",
                        QT_TRANSLATE_NOOP("DNURBS", "An arc changed: another radius, start or end angle (radians); empty inputs keep the arc's own"));
        k.inputs = {in("Arc", Type::Geometry), maybe(in("Radius", Type::Number)), maybe(in("Start Angle", Type::Number)), maybe(in("End Angle", Type::Number))};
        k.outputs = {out("Arc", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error, "Arc");
            if (!c) return false;
            ON_Arc arc;
            if (!c->IsArc(nullptr, &arc, tolerance(a.ctx))) {
                error = tr("The curve is not an arc or a circle.");
                return false;
            }
            const double r = a.in[1].empty() ? arc.Radius() : number(a.in[1]);
            const double s = a.in[2].empty() ? arc.Domain()[0] : number(a.in[2]);
            const double e = a.in[3].empty() ? arc.Domain()[1] : number(a.in[3]);
            if (!positive(r, error, "Radius")) return false;
            if (!(e > s) || e - s > 2 * ON_PI + 1e-12) {
                error = tr("End Angle must be past Start Angle, by at most a whole turn (2 pi).");
                return false;
            }
            a.out[0].push_back(arcValue(ON_Arc(ON_Circle(arc.plane, r), ON_Interval(s, e))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.biarc", "Biarc", "Primitives",
                        QT_TRANSLATE_NOOP("DNURBS", "Two arcs meeting smoothly, from a start point and tangent to an end point and tangent"));
        k.inputs = {in("Start", Type::Point, point(0, 0, 0)), in("Start Tangent", Type::Vector, vector(1, 0, 0)), in("End", Type::Point, point(4, 2, 0)),
                    in("End Tangent", Type::Vector, vector(1, 0, 0)), in("Ratio", Type::Number, num(1))};
        k.outputs = {out("First Arc", Type::Geometry), out("Second Arc", Type::Geometry), out("Biarc", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_3dVector ts = vectorOf(a.in[1]), te = vectorOf(a.in[3]);
            const double ratio = number(a.in[4]);
            if (!ts.Unitize() || !te.Unitize() || !(ratio > 0)) {
                error = tr("The tangents must not be zero, and Ratio must be more than zero.");
                return false;
            }
            CurveEnd s{pointOf(a.in[0]), ts, true}, e{pointOf(a.in[2]), -te, true};
            ArcBlendResult r = arcBlend(s, e, ratio);
            if (!r.curve || r.curve->Count() < 1) {
                error = tr("The start and end are at the same place.");
                return false;
            }
            for (int i = 0; i < std::min(2, r.curve->Count()); ++i) a.out[size_t(i)].push_back(geometry(r.curve->SegmentCurve(i)->DuplicateCurve()));
            a.out[2].push_back(geometry(std::unique_ptr<ON_Curve>(r.curve.release())));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.arcs.tangent", "Tangent Arcs", "Primitives",
                        QT_TRANSLATE_NOOP("DNURBS", "Arcs of a radius touching two circles from outside, one on each side of the line between their centres"));
        k.inputs = {in("Circle A", Type::Geometry), in("Circle B", Type::Geometry), in("Radius", Type::Number, num(1))};
        k.outputs = {out("Arc A", Type::Geometry), out("Arc B", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Circle ca, cb;
            if (!circleOf(a, 0, "Circle A", ca, error) || !circleOf(a, 1, "Circle B", cb, error)) return false;
            ON_Plane pl;
            if (!sharedPlane(ca, cb, tolerance(a.ctx), pl, error)) return false;
            const double R = number(a.in[2]);
            if (!positive(R, error, "Radius")) return false;
            // The centres X with |X - A| = R + rA and |X - B| = R + rB: two circles meeting.
            const ON_3dPoint o1 = ca.Center(), o2 = cb.Center();
            const double d1 = R + ca.Radius(), d2 = R + cb.Radius(), d = o1.DistanceTo(o2);
            if (!(d > 1e-12) || d > d1 + d2 || d < std::abs(d1 - d2)) {
                error = tr("No arc of this radius touches both circles: make Radius larger.");
                return false;
            }
            ON_3dVector u = o2 - o1;
            u.Unitize();
            const ON_3dVector w = ON_CrossProduct(pl.zaxis, u);
            const double x = (d1 * d1 - d2 * d2 + d * d) / (2 * d), h = std::sqrt(std::max(0.0, d1 * d1 - x * x));
            for (int side = 0; side < 2; ++side) {
                const ON_3dPoint X = o1 + x * u + (side ? -h : h) * w;
                ON_3dVector m1 = o1 - X, m2 = o2 - X;
                m1.Unitize(), m2.Unitize();
                ON_3dVector mid = m1 + m2;
                if (!mid.Unitize()) mid = ON_CrossProduct(pl.zaxis, m1);
                ON_Arc arc;
                if (!arc.Create(X + R * m1, X + R * mid, X + R * m2)) {
                    error = tr("The arc could not be made.");
                    return false;
                }
                a.out[size_t(side)].push_back(arcValue(arc));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    // ---- circles
    {
        NodeKind k = ck("curve.circle.3pt", "Circle 3 Points", "Primitives", QT_TRANSLATE_NOOP("DNURBS", "The circle through three points"));
        k.inputs = {in("A", Type::Point, point(0, 0, 0)), in("B", Type::Point, point(1, 1, 0)), in("C", Type::Point, point(2, 0, 0))};
        k.outputs = {out("Circle", Type::Geometry), out("Plane", Type::Plane), out("Radius", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Circle c;
            if (!c.Create(pointOf(a.in[0]), pointOf(a.in[1]), pointOf(a.in[2])) || !c.IsValid()) {
                error = tr("No circle goes through these points (they lie in a line, or two are at the same place).");
                return false;
            }
            a.out[0].push_back(geometry(new ON_ArcCurve(c)));
            a.out[1].push_back(Value::plane(c.plane));
            a.out[2].push_back(Value::number(c.Radius()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.circle.cnr", "Circle Center Normal", "Primitives", QT_TRANSLATE_NOOP("DNURBS", "A circle round a centre, square to a normal, of a radius"));
        k.inputs = {in("Center", Type::Point, point(0, 0, 0)), in("Normal", Type::Vector, vector(0, 0, 1)), in("Radius", Type::Number, num(1))};
        k.outputs = {out("Circle", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_3dVector n = vectorOf(a.in[1]);
            const double r = number(a.in[2]);
            if (!n.Unitize()) {
                error = tr("Normal must not be zero.");
                return false;
            }
            if (!positive(r, error, "Radius")) return false;
            a.out[0].push_back(geometry(new ON_ArcCurve(ON_Circle(ON_Plane(pointOf(a.in[0]), n), r))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.circle.fit", "Fit Circle", "Primitives", QT_TRANSLATE_NOOP("DNURBS", "The circle nearest a set of points (least squares), and how far the farthest point is from it"));
        k.inputs = {whole("Points", Type::Point)};
        k.outputs = {out("Circle", Type::Geometry), out("Radius", Type::Number), out("Deviation", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<ON_3dPoint> pts = points(a.in[0]);
            ON_Plane pl;
            if (pts.size() < 3 || !fitPlane(pts, pl)) {
                error = tr("Fitting a circle needs three points or more, not all in a line.");
                return false;
            }
            // In the plane's coordinates: x^2 + y^2 + D x + E y + F = 0, least squares (a 3x3 system).
            double m[3][4] = {};
            std::vector<std::pair<double, double>> xy;
            for (const auto& p : pts) {
                double x, y;
                pl.ClosestPointTo(p, &x, &y);
                xy.push_back({x, y});
                const double row[4] = {x, y, 1, -(x * x + y * y)};
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 4; ++j) m[i][j] += row[i] * row[j];
            }
            for (int i = 0; i < 3; ++i) {  // Gauss-Jordan with pivoting
                int p = i;
                for (int r = i + 1; r < 3; ++r)
                    if (std::abs(m[r][i]) > std::abs(m[p][i])) p = r;
                std::swap(m[i], m[p]);
                if (std::abs(m[i][i]) < 1e-300) {
                    error = tr("Fitting a circle needs three points or more, not all in a line.");
                    return false;
                }
                for (int r = 0; r < 3; ++r)
                    if (r != i) {
                        const double f = m[r][i] / m[i][i];
                        for (int j = i; j < 4; ++j) m[r][j] -= f * m[i][j];
                    }
            }
            double cx = -0.5 * m[0][3] / m[0][0], cy = -0.5 * m[1][3] / m[1][1];
            const double F = m[2][3] / m[2][2];
            double r = std::sqrt(std::max(0.0, cx * cx + cy * cy - F));
            // A few geometric (Gauss-Newton) steps from there: the sum of squared distances to the circle.
            for (int it = 0; it < 20; ++it) {
                double JtJ[3][3] = {}, Jtr[3] = {};
                for (auto [x, y] : xy) {
                    const double dx = x - cx, dy = y - cy, rho = std::hypot(dx, dy);
                    if (rho < 1e-300) continue;
                    const double J[3] = {-dx / rho, -dy / rho, -1}, res = rho - r;
                    for (int i = 0; i < 3; ++i) {
                        Jtr[i] += J[i] * res;
                        for (int j = 0; j < 3; ++j) JtJ[i][j] += J[i] * J[j];
                    }
                }
                ON_Matrix M(3, 3);
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j) M[i][j] = JtJ[i][j];
                if (!M.Invert(1e-14)) break;
                double step[3];
                for (int i = 0; i < 3; ++i) step[i] = -(M[i][0] * Jtr[0] + M[i][1] * Jtr[1] + M[i][2] * Jtr[2]);
                cx += step[0], cy += step[1], r += step[2];
                if (std::abs(step[0]) + std::abs(step[1]) + std::abs(step[2]) < 1e-14 * std::max(1.0, r)) break;
            }
            if (!(r > 0)) {
                error = tr("No circle fits these points.");
                return false;
            }
            ON_Plane cp = pl;
            cp.SetOrigin(pl.PointAt(cx, cy));
            const ON_Circle circle(cp, r);
            double dev = 0;
            for (const auto& p : pts) dev = std::max(dev, p.DistanceTo(circle.ClosestPointTo(p)));
            a.out[0].push_back(geometry(new ON_ArcCurve(circle)));
            a.out[1].push_back(Value::number(r));
            a.out[2].push_back(Value::number(dev));
            return true;
        };
        ks.push_back(std::move(k));
    }
    for (int three = 0; three < 2; ++three) {
        NodeKind k = three ? ck("curve.circle.ttt", "Circle Tangent to 3", "Primitives",
                                QT_TRANSLATE_NOOP("DNURBS", "A circle touching three curves, the one whose centre is found from the guide point"))
                           : ck("curve.circle.tt", "Circle Tangent to 2", "Primitives",
                                QT_TRANSLATE_NOOP("DNURBS", "A circle touching two curves, its centre as near the guide point as it can be"));
        k.inputs = {in("Curve A", Type::Geometry), in("Curve B", Type::Geometry)};
        if (three) k.inputs.push_back(in("Curve C", Type::Geometry));
        k.inputs.push_back(in("Point", Type::Point, point(0, 0, 0)));
        k.outputs = {out("Circle", Type::Geometry)};
        k.run = [three](RunArgs& a, std::string& error) {
            std::vector<const ON_Curve*> cs;
            const char* names[] = {"Curve A", "Curve B", "Curve C"};
            for (int i = 0; i < 2 + three; ++i) {
                const ON_Curve* c = needCurve(a, size_t(i), error, names[i]);
                if (!c) return false;
                cs.push_back(c);
            }
            const ON_Plane pl = planeOfCurves(cs, tolerance(a.ctx));
            ON_Circle circle;
            if (!tangentCircle(cs, pl, pointOf(a.in[size_t(2 + three)]), circle)) {
                error = tr("No touching circle was found from this guide point: move Point.");
                return false;
            }
            a.out[0].push_back(geometry(new ON_ArcCurve(circle)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.incircle", "In Circle", "Primitives", QT_TRANSLATE_NOOP("DNURBS", "The largest circle inside a triangle (touching its three sides)"));
        k.inputs = {in("A", Type::Point, point(0, 0, 0)), in("B", Type::Point, point(4, 0, 0)), in("C", Type::Point, point(0, 3, 0))};
        k.outputs = {out("Circle", Type::Geometry), out("Plane", Type::Plane), out("Radius", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_3dPoint A = pointOf(a.in[0]), B = pointOf(a.in[1]), C = pointOf(a.in[2]);
            const double la = B.DistanceTo(C), lb = C.DistanceTo(A), lc = A.DistanceTo(B), s = la + lb + lc;
            const double area = 0.5 * ON_CrossProduct(B - A, C - A).Length();
            if (!(area > 1e-14 * s * s)) {
                error = tr("The three corners lie in a line.");
                return false;
            }
            const ON_3dPoint o = (la * A + lb * B + lc * C) / s;
            const ON_Plane pl(o, B - A, C - A);
            const double r = 2 * area / s;
            a.out[0].push_back(geometry(new ON_ArcCurve(ON_Circle(pl, r))));
            a.out[1].push_back(Value::plane(pl));
            a.out[2].push_back(Value::number(r));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.inellipse", "In Ellipse", "Primitives",
                        QT_TRANSLATE_NOOP("DNURBS", "The ellipse inside a triangle touching each side at its middle (Steiner's inellipse)"));
        k.inputs = {in("A", Type::Point, point(0, 0, 0)), in("B", Type::Point, point(4, 0, 0)), in("C", Type::Point, point(0, 3, 0))};
        k.outputs = {out("Ellipse", Type::Geometry), out("Plane", Type::Plane)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_3dPoint A = pointOf(a.in[0]), B = pointOf(a.in[1]), C = pointOf(a.in[2]);
            ON_3dVector n = ON_CrossProduct(B - A, C - A);
            if (!n.Unitize()) {
                error = tr("The three corners lie in a line.");
                return false;
            }
            // Centre the centroid S; conjugate half diameters (C - S) / 2 and (A - B) / (2 sqrt 3).
            const ON_3dPoint S = (A + B + C) / 3.0;
            const ON_3dVector u = 0.5 * (C - S), v = (A - B) / (2 * std::sqrt(3.0));
            std::unique_ptr<ON_NurbsCurve> e(ON_ArcCurve(ON_Circle(ON_Plane::World_xy, 1)).NurbsCurve());
            ON_Xform x(ON_Xform::IdentityTransformation);
            for (int r = 0; r < 3; ++r) x[r][0] = u[r], x[r][1] = v[r], x[r][2] = n[r], x[r][3] = S[r];
            if (!e || !e->Transform(x)) {
                error = tr("The ellipse could not be made.");
                return false;
            }
            a.out[0].push_back(geometry(std::move(e)));
            a.out[1].push_back(Value::plane(ON_Plane(S, u, v)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.ellipse", "Ellipse", "Primitives", QT_TRANSLATE_NOOP("DNURBS", "An ellipse on a plane round its origin, Radius 1 along X and Radius 2 along Y, and its foci"));
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Radius 1", Type::Number, num(2)), in("Radius 2", Type::Number, num(1))};
        k.outputs = {out("Ellipse", Type::Geometry), out("Focus 1", Type::Point), out("Focus 2", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeOf(a.in[0]);
            const double r1 = number(a.in[1]), r2 = number(a.in[2]);
            if (!positive(r1, error, "Radius 1") || !positive(r2, error, "Radius 2")) return false;
            const ON_Ellipse e(pl, r1, r2);
            auto n = std::make_unique<ON_NurbsCurve>();
            if (!e.GetNurbForm(*n)) {
                error = tr("The ellipse could not be made.");
                return false;
            }
            const double f = std::sqrt(std::abs(r1 * r1 - r2 * r2));
            const ON_3dVector ax = r1 >= r2 ? pl.xaxis : pl.yaxis;
            a.out[0].push_back(geometry(std::move(n)));
            a.out[1].push_back(Value::point(pl.origin + f * ax));
            a.out[2].push_back(Value::point(pl.origin - f * ax));
            return true;
        };
        ks.push_back(std::move(k));
    }
    // ---- lines
    {
        NodeKind k = ck("curve.line.fit", "Fit Line", "Primitives", QT_TRANSLATE_NOOP("DNURBS", "The line nearest a set of points (least squares), as long as they reach along it"));
        k.inputs = {whole("Points", Type::Point)};
        k.outputs = {out("Line", Type::Geometry), out("Deviation", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Line line;
            double off = 0;
            if (!fitLine(points(a.in[0]), line, off) || line.Length() <= ON_ZERO_TOLERANCE) {
                error = tr("Fitting a line needs two different points or more.");
                return false;
            }
            a.out[0].push_back(geometry(new ON_LineCurve(line)));
            a.out[1].push_back(Value::number(off));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.line.2plane", "Line between Planes", "Primitives", QT_TRANSLATE_NOOP("DNURBS", "A line carried on (or cut back) to run from one plane to another"));
        k.inputs = {in("Line", Type::Geometry), in("Plane A", Type::Plane, plane(ON_Plane::World_yz)), in("Plane B", Type::Plane, plane(ON_Plane(ON_3dPoint(10, 0, 0), ON_3dVector::XAxis)))};
        k.outputs = {out("Line", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error, "Line");
            if (!c) return false;
            const ON_Line l(c->PointAtStart(), c->PointAtEnd());
            double ta = 0, tb = 0;
            if (l.Length() <= ON_ZERO_TOLERANCE || !ON_Intersect(l, planeOf(a.in[1]), &ta) || !ON_Intersect(l, planeOf(a.in[2]), &tb)) {
                error = tr("The line runs along one of the planes (or has no length).");
                return false;
            }
            const ON_3dPoint p = l.PointAt(ta), q = l.PointAt(tb);
            if (p.DistanceTo(q) <= ON_ZERO_TOLERANCE) {
                error = tr("The line meets both planes at the same place.");
                return false;
            }
            a.out[0].push_back(geometry(new ON_LineCurve(p, q)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.line.4pt", "Line on Line", "Primitives", QT_TRANSLATE_NOOP("DNURBS", "A line along another, from where point A falls on it to where point B falls"));
        k.inputs = {in("Line", Type::Geometry), in("A", Type::Point, point(0, 0, 0)), in("B", Type::Point, point(10, 0, 0))};
        k.outputs = {out("Line", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error, "Line");
            if (!c) return false;
            const ON_Line l(c->PointAtStart(), c->PointAtEnd());
            const ON_3dPoint p = l.ClosestPointTo(pointOf(a.in[1])), q = l.ClosestPointTo(pointOf(a.in[2]));
            if (l.Length() <= ON_ZERO_TOLERANCE || p.DistanceTo(q) <= ON_ZERO_TOLERANCE) {
                error = tr("A and B fall at the same place on the line.");
                return false;
            }
            a.out[0].push_back(geometry(new ON_LineCurve(p, q)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    // ---- polygons and rectangles
    {
        NodeKind k = ck("curve.polygon", "Polygon", "Primitives",
                        QT_TRANSLATE_NOOP("DNURBS", "A regular polygon on a plane: corners at Radius from its origin, the first on the X axis; corners rounded by Fillet Radius"));
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Radius", Type::Number, num(1)), in("Segments", Type::Integer, integer(6)),
                    in("Fillet Radius", Type::Number, num(0))};
        k.outputs = {out("Polygon", Type::Geometry), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeOf(a.in[0]);
            const double r = number(a.in[1]);
            const long long n = integerOf(a.in[2]);
            if (!positive(r, error, "Radius")) return false;
            if (n < 3 || n > 100000) {
                error = tr("Segments must be between 3 and 100000.");
                return false;
            }
            std::vector<ON_3dPoint> v;
            for (long long i = 0; i < n; ++i) {
                const double t = 2 * ON_PI * double(i) / double(n);
                v.push_back(pl.PointAt(r * std::cos(t), r * std::sin(t)));
            }
            std::unique_ptr<ON_Curve> c = polylineOf(v, true);
            if (!rounded(c, number(a.in[3]), tolerance(a.ctx), a, error)) return false;
            a.out[0].push_back(polygonOut(std::move(c), a, 1));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.polygon.edge", "Polygon from Edge", "Primitives",
                        QT_TRANSLATE_NOOP("DNURBS", "A regular polygon with one edge from Start to End, lying towards Side"));
        k.inputs = {in("Start", Type::Point, point(0, 0, 0)), in("End", Type::Point, point(1, 0, 0)), in("Side", Type::Point, point(0, 1, 0)),
                    in("Segments", Type::Integer, integer(6))};
        k.outputs = {out("Polygon", Type::Geometry), out("Center", Type::Point), out("Corner Radius", Type::Number), out("Edge Radius", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_3dPoint s = pointOf(a.in[0]), e = pointOf(a.in[1]), side = pointOf(a.in[2]);
            const long long n = integerOf(a.in[3]);
            if (n < 3 || n > 100000) {
                error = tr("Segments must be between 3 and 100000.");
                return false;
            }
            ON_3dVector x = e - s, nrm = ON_CrossProduct(e - s, side - s);
            const double len = x.Length();
            if (!x.Unitize() || !nrm.Unitize()) {
                error = tr("Start, End and Side must not lie in a line.");
                return false;
            }
            const ON_3dVector inward = ON_CrossProduct(nrm, x);  // towards Side
            const double R = len / (2 * std::sin(ON_PI / double(n))), rho = len / (2 * std::tan(ON_PI / double(n)));
            const ON_3dPoint centre = s + 0.5 * len * x + rho * inward;
            std::vector<ON_3dPoint> v{s};
            ON_3dVector arm = s - centre;
            for (long long i = 1; i < n; ++i) {
                arm.Rotate(2 * ON_PI / double(n), nrm);
                v.push_back(centre + arm);
            }
            a.out[0].push_back(geometry(polylineOf(v, true).release()));
            a.out[1].push_back(Value::point(centre));
            a.out[2].push_back(Value::number(R));
            a.out[3].push_back(Value::number(rho));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.rect", "Rectangle", "Primitives",
                        QT_TRANSLATE_NOOP("DNURBS", "A rectangle on a plane, centred on its origin, its corners rounded by Radius"));
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("X Size", Type::Number, num(2)), in("Y Size", Type::Number, num(1)),
                    in("Radius", Type::Number, num(0))};
        k.outputs = {out("Rectangle", Type::Geometry), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const double x = number(a.in[1]), y = number(a.in[2]);
            // Card NODEGAP2 (1-10, 1-11): a size of exactly 0 (an attractor right on a grid point, its distance 0) gives no
            // rectangle, quietly: an empty item keeps the list in step, as a field of shapes expects.
            if (x == 0 || y == 0) {
                a.out[0].push_back(Value());
                a.out[1].push_back(Value::number(0));
                return true;
            }
            if (!positive(x, error, "X Size") || !positive(y, error, "Y Size")) return false;
            std::unique_ptr<ON_Curve> c = roundedRectIn(planeOf(a.in[0]), -x / 2, -y / 2, x / 2, y / 2, number(a.in[3]), tolerance(a.ctx));
            if (!c) {
                c = rectIn(planeOf(a.in[0]), -x / 2, -y / 2, x / 2, y / 2);
                if (!rounded(c, number(a.in[3]), tolerance(a.ctx), a, error)) return false;
            }
            a.out[0].push_back(polygonOut(std::move(c), a, 1));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.rect.2pt", "Rectangle 2 Points", "Primitives",
                        QT_TRANSLATE_NOOP("DNURBS", "A rectangle lying in Plane, its opposite corners where A and B (points in the world) fall on the plane straight down its normal. The plane sets where it lies and which way it turns; A and B set its corners"));
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("A", Type::Point, point(0, 0, 0)), in("B", Type::Point, point(2, 1, 0)),
                    in("Radius", Type::Number, num(0))};
        k.outputs = {out("Rectangle", Type::Geometry), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pl = planeOf(a.in[0]);
            double x0, y0, x1, y1;
            pl.ClosestPointTo(pointOf(a.in[1]), &x0, &y0);
            pl.ClosestPointTo(pointOf(a.in[2]), &x1, &y1);
            if (std::abs(x1 - x0) <= ON_ZERO_TOLERANCE || std::abs(y1 - y0) <= ON_ZERO_TOLERANCE) {
                error = tr("A and B must differ along both of the plane's axes.");
                return false;
            }
            std::unique_ptr<ON_Curve> c =
                roundedRectIn(pl, std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1), number(a.in[3]), tolerance(a.ctx));
            if (!c) {
                c = rectIn(pl, std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1));
                if (!rounded(c, number(a.in[3]), tolerance(a.ctx), a, error)) return false;
            }
            a.out[0].push_back(polygonOut(std::move(c), a, 1));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.rect.3pt", "Rectangle 3 Points", "Primitives",
                        QT_TRANSLATE_NOOP("DNURBS", "A rectangle with one side from A to B, as wide as C is from that side"));
        k.inputs = {in("A", Type::Point, point(0, 0, 0)), in("B", Type::Point, point(2, 0, 0)), in("C", Type::Point, point(2, 1, 0))};
        k.outputs = {out("Rectangle", Type::Geometry), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_3dPoint A = pointOf(a.in[0]), B = pointOf(a.in[1]), C = pointOf(a.in[2]);
            const ON_Line side(A, B);
            const ON_3dVector up = C - side.ClosestPointTo(C);
            if (side.Length() <= ON_ZERO_TOLERANCE || up.Length() <= ON_ZERO_TOLERANCE) {
                error = tr("A, B and C must not lie in a line.");
                return false;
            }
            std::unique_ptr<ON_Curve> c = polylineOf({A, B, B + up, A + up}, true);
            a.out[0].push_back(polygonOut(std::move(c), a, 1));
            return true;
        };
        ks.push_back(std::move(k));
    }
    // ---- tangents to circles
    {
        NodeKind k = ck("curve.tangent.point", "Tangent Lines from Point", "Primitives", QT_TRANSLATE_NOOP("DNURBS", "The two lines from a point that touch a circle"));
        k.inputs = {in("Point", Type::Point, point(3, 0, 0)), in("Circle", Type::Geometry)};
        k.outputs = {out("Tangent 1", Type::Geometry), out("Tangent 2", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Circle c;
            if (!circleOf(a, 1, "Circle", c, error)) return false;
            const ON_3dPoint p = c.plane.ClosestPointTo(pointOf(a.in[0])), o = c.Center();
            const double d = p.DistanceTo(o), r = c.Radius();
            if (!(d > r)) {
                error = tr("The point lies inside the circle: no line from it touches the circle.");
                return false;
            }
            ON_3dVector u = p - o;
            u.Unitize();
            const ON_3dVector w = ON_CrossProduct(c.plane.zaxis, u);
            const double al = std::acos(r / d);
            for (int s = 0; s < 2; ++s) {
                const ON_3dPoint t = o + r * (std::cos(al) * u + (s ? -1 : 1) * std::sin(al) * w);
                a.out[size_t(s)].push_back(geometry(new ON_LineCurve(p, t)));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    for (int inner = 0; inner < 2; ++inner) {
        NodeKind k = inner ? ck("curve.tangent.in", "Tangent Lines Inner", "Primitives",
                                QT_TRANSLATE_NOOP("DNURBS", "The two lines touching two circles that cross between them"))
                           : ck("curve.tangent.ex", "Tangent Lines Outer", "Primitives",
                                QT_TRANSLATE_NOOP("DNURBS", "The two lines touching two circles on the same side (like a belt)"));
        k.inputs = {in("Circle A", Type::Geometry), in("Circle B", Type::Geometry)};
        k.outputs = {out("Tangent 1", Type::Geometry), out("Tangent 2", Type::Geometry)};
        k.run = [inner](RunArgs& a, std::string& error) {
            ON_Circle ca, cb;
            if (!circleOf(a, 0, "Circle A", ca, error) || !circleOf(a, 1, "Circle B", cb, error)) return false;
            ON_Plane pl;
            if (!sharedPlane(ca, cb, tolerance(a.ctx), pl, error)) return false;
            const ON_3dPoint o1 = ca.Center(), o2 = cb.Center();
            const double r1 = ca.Radius(), r2 = cb.Radius(), d = o1.DistanceTo(o2);
            const double cosf = inner ? (r1 + r2) / d : (r1 - r2) / d;
            if (!(d > 0) || std::abs(cosf) >= 1) {
                error = inner ? tr("The circles overlap: there are no inner tangent lines.") : tr("One circle lies inside the other: there are no outer tangent lines.");
                return false;
            }
            ON_3dVector u = o2 - o1;
            u.Unitize();
            const ON_3dVector w = ON_CrossProduct(pl.zaxis, u);
            const double sinf = std::sqrt(1 - cosf * cosf);
            for (int s = 0; s < 2; ++s) {
                const ON_3dVector m = cosf * u + (s ? -sinf : sinf) * w;
                const ON_3dPoint t1 = o1 + r1 * m, t2 = inner ? o2 - r2 * m : o2 + r2 * m;
                a.out[size_t(s)].push_back(geometry(new ON_LineCurve(t1, t2)));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

}  // namespace dn::nodes::kindlib::crv
