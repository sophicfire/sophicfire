// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card I (docs/commands/curve_nodes.md): curve analysis and division nodes. Measuring, testing and frames
// along a curve; dividing it by count, distance, deviation, planes and dash patterns. The geometry is the core's own
// where it has it (CurveMath, Divide, ClosestBetween, CurveOffsetKnots, CurveTools); the rest is short and here.
#include <algorithm>
#include <cmath>

#include "core/ClosestBetween.h"
#include "core/CurveMath.h"
#include "core/CurveOffsetKnots.h"
#include "core/CurveTools.h"
#include "core/Divide.h"
#include "core/Measure.h"
#include "core/Tr.h"
#include "core/nodes/KindsCurveMore.h"

namespace dn::nodes::kindlib::crv {

namespace {

Port C() { return in("Curve", Type::Geometry); }
Port T(double t = 0) { return in("Parameter", Type::Number, num(t)); }

// Where p lies against the closed planar curve c, seen in `pl`: 0 outside, 1 inside, 2 on it (within tol).
int containment(const ON_Curve& c, const ON_Plane& pl, const ON_3dPoint& p, double tol)
{
    const ON_3dPoint q = pl.ClosestPointTo(p);
    // On the curve: its flattened copy passes within tol of q.
    std::unique_ptr<ON_Curve> flat(c.DuplicateCurve());
    ON_Xform proj;
    proj.PlanarProjection(pl);
    if (!flat->Transform(proj)) {
        flat.reset(c.NurbsCurve());
        if (flat) flat->Transform(proj);
    }
    const ON_Curve& f = flat ? *flat : c;
    if (f.PointAt(closestParameter(f, q)).DistanceTo(q) <= tol) return 2;
    // Winding number of the flattened curve round q.
    const auto pts = samples(f, 64);
    double x0, y0, wind = 0;
    pl.ClosestPointTo(q, &x0, &y0);
    double px = 0, py = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        double x, y;
        pl.ClosestPointTo(pts[i], &x, &y);
        x -= x0, y -= y0;
        if (i) wind += std::atan2(px * y - py * x, px * x + py * y);
        px = x, py = y;
    }
    return std::abs(wind) > ON_PI ? 1 : 0;
}

bool closedPlanar(const ON_Curve& c, const Data& planeIn, double tol, ON_Plane& pl, std::string& error)
{
    if (!c.IsClosed()) {
        error = tr("The curve must be closed.");
        return false;
    }
    if (!planeIn.empty()) {
        pl = planeOf(planeIn);
        return true;
    }
    if (!curvePlane(c, tol, pl)) {
        error = tr("The curve must lie in a plane (or give a Plane).");
        return false;
    }
    return true;
}

// The highest point along `up` near the sample i (refined by golden-section search over the neighbouring samples).
double refineAlong(const ON_Curve& c, const std::vector<double>& ts, size_t i, const ON_3dVector& up, bool highest)
{
    double a = ts[i ? i - 1 : 0], b = ts[std::min(i + 1, ts.size() - 1)];
    auto f = [&](double t) { const double h = ON_3dVector(c.PointAt(t)) * up; return highest ? -h : h; };
    const double g = 0.5 * (std::sqrt(5.0) - 1);
    double x1 = b - g * (b - a), x2 = a + g * (b - a);
    for (int k = 0; k < 60; ++k) {
        if (f(x1) < f(x2)) b = x2;
        else a = x1;
        x1 = b - g * (b - a), x2 = a + g * (b - a);
    }
    return 0.5 * (a + b);
}

// Frame kinds share their ports.
NodeKind frameAt(const char* key, const char* name, const char* text, ON_Plane (*make)(const ON_Curve&, double))
{
    NodeKind k = ck(key, name, "Analysis", text);
    k.inputs = {C(), T()};
    k.outputs = {out("Frame", Type::Plane)};
    k.run = [make](RunArgs& a, std::string& error) {
        const ON_Curve* c = needCurve(a, 0, error);
        if (!c) return false;
        a.out[0].push_back(Value::plane(make(*c, number(a.in[1]))));
        return true;
    };
    return k;
}

ON_Plane perpAt(const ON_Curve& c, double t) { return perpFrames(c, {t}, false).front(); }

NodeKind framesAlong(const char* key, const char* name, const char* text, int which)
{
    NodeKind k = ck(key, name, "Divide", text);
    k.inputs = {C(), in("Count", Type::Integer, integer(10))};
    if (which == 2) k.inputs.push_back(in("Align", Type::Boolean, boolean(false)));
    k.outputs = {out("Frames", Type::Plane), out("Parameters", Type::Number)};
    k.run = [which](RunArgs& a, std::string& error) {
        const ON_Curve* c = needCurve(a, 0, error);
        if (!c) return false;
        const long long n = integerOf(a.in[1]);
        if (n < 1 || n > 100000) {
            error = tr("Count must be between 1 and 100000.");
            return false;
        }
        const std::vector<double> ts = equalLengths(*c, int(n));
        std::vector<ON_Plane> fs;
        if (which == 2) fs = perpFrames(*c, ts, yes(a.in[2]));
        else
            for (double t : ts) fs.push_back(which == 0 ? curvatureFrame(*c, t) : horizontalFrame(*c, t));
        for (size_t i = 0; i < ts.size(); ++i) {
            a.out[0].push_back(Value::plane(fs[i]));
            a.out[1].push_back(Value::number(ts[i]));
        }
        return true;
    };
    return k;
}

// The parameters where the planes cut the curve, plane by plane.
void contourHits(RunArgs& a, const ON_Curve& c, const std::vector<ON_Plane>& planes)
{
    const double tol = tolerance(a.ctx);
    for (const ON_Plane& pl : planes)
        for (double t : curvePlaneHits(c, pl, tol)) {
            a.out[0].push_back(Value::point(c.PointAt(t)));
            a.out[1].push_back(Value::number(t));
        }
}

}  // namespace

std::vector<NodeKind> analysisKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = ck("curve.center", "Arc Center", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "The centre and radius of an arc or circle"));
        k.inputs = {in("Arc", Type::Geometry)};
        k.outputs = {out("Center", Type::Point), out("Radius", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error, "Arc");
            ON_Arc arc;
            if (!c) return false;
            if (!c->IsArc(nullptr, &arc, tolerance(a.ctx))) {
                error = tr("The curve is not an arc or a circle.");
                return false;
            }
            a.out[0].push_back(Value::point(arc.Center()));
            a.out[1].push_back(Value::number(arc.Radius()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.closed", "Is Closed", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "Whether a curve is closed, and whether it is periodic (smooth across its seam)"));
        k.inputs = {C()};
        k.outputs = {out("Closed", Type::Boolean), out("Periodic", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            a.out[0].push_back(Value::boolean(c->IsClosed()));
            a.out[1].push_back(Value::boolean(c->IsPeriodic()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.planar", "Is Planar", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "Whether a curve lies in a plane: the plane and how far the curve strays from it"));
        k.inputs = {C()};
        k.outputs = {out("Planar", Type::Boolean), out("Plane", Type::Plane), out("Deviation", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const auto pts = samples(*c, 16);
            ON_Plane pl;
            const bool planar = curvePlane(*c, tolerance(a.ctx), pl);
            if (!planar) {
                // The plane nearest the points: through their centre, square to the direction they spread least.
                ON_3dPoint m(0, 0, 0);
                for (const auto& p : pts) m += p;
                m /= double(pts.size());
                if (!fitPlane(pts, pl)) pl = ON_Plane(m, ON_3dVector::ZAxis);
            }
            double dev = 0;
            for (const auto& p : pts) dev = std::max(dev, std::abs(pl.DistanceTo(p)));
            a.out[0].push_back(Value::boolean(planar));
            a.out[1].push_back(Value::plane(pl));
            a.out[2].push_back(Value::number(dev));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.contains", "Point in Curve", "Analysis",
                        QT_TRANSLATE_NOOP("DNURBS", "Where a point lies against a closed planar curve: 0 outside, 1 inside, 2 on it"));
        k.inputs = {in("Point", Type::Point, point(0, 0, 0)), C(), maybe(in("Plane", Type::Plane))};
        k.outputs = {out("Relationship", Type::Integer), out("Point", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 1, error);
            if (!c) return false;
            ON_Plane pl;
            const double tol = tolerance(a.ctx);
            if (!closedPlanar(*c, a.in[2], tol, pl, error)) return false;
            const ON_3dPoint p = pointOf(a.in[0]);
            a.out[0].push_back(Value::integer(containment(*c, pl, p, tol)));
            a.out[1].push_back(Value::point(pl.ClosestPointTo(p)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.contains.many", "Point in Curves", "Analysis",
                        QT_TRANSLATE_NOOP("DNURBS", "Which of several closed curves holds a point (the first that does; -1 when none)"));
        k.inputs = {in("Point", Type::Point, point(0, 0, 0)), whole("Curves", Type::Geometry), maybe(in("Plane", Type::Plane))};
        k.outputs = {out("Relationship", Type::Integer), out("Index", Type::Integer), out("Point", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const double tol = tolerance(a.ctx);
            const ON_3dPoint p = pointOf(a.in[0]);
            int rel = 0, index = -1;
            ON_3dPoint projected = p;
            for (size_t i = 0; i < a.in[1].size(); ++i) {
                const auto* c = ON_Curve::Cast(geometryOf(a.in[1][i]));
                ON_Plane pl;
                std::string why;
                if (!c || !closedPlanar(*c, a.in[2], tol, pl, why)) continue;
                const int r = containment(*c, pl, p, tol);
                if (r && index < 0) rel = r, index = int(i), projected = pl.ClosestPointTo(p);
            }
            if (a.in[1].empty()) {
                error = tr("There are no curves.");
                return false;
            }
            a.out[0].push_back(Value::integer(rel));
            a.out[1].push_back(Value::integer(index));
            a.out[2].push_back(Value::point(projected));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.cpoints", "Control Points", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "A curve's NURBS control points, their weights and its knots"));
        k.inputs = {C()};
        k.outputs = {out("Points", Type::Point), out("Weights", Type::Number), out("Knots", Type::Number)};
        for (Port& p : k.outputs) p.list = true;  // N-B: one branch per curve
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            ON_NurbsCurve n;
            if (!c->GetNurbForm(n)) {
                error = tr("The curve has no NURBS form.");
                return false;
            }
            for (int i = 0; i < n.CVCount(); ++i) {
                ON_3dPoint p;
                n.GetCV(i, p);
                a.out[0].push_back(Value::point(p));
                a.out[1].push_back(Value::number(n.Weight(i)));
            }
            for (int i = 0; i < n.KnotCount(); ++i) a.out[2].push_back(Value::number(n.Knot(i)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.cpolygon", "Control Polygon", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "The polyline through a curve's control points"));
        k.inputs = {C()};
        k.outputs = {out("Polygon", Type::Geometry), out("Points", Type::Point)};
        k.outputs[1].list = true;  // N-B: one branch per curve
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            ON_NurbsCurve n;
            if (!c->GetNurbForm(n)) {
                error = tr("The curve has no NURBS form.");
                return false;
            }
            std::vector<ON_3dPoint> v;
            for (int i = 0; i < n.CVCount(); ++i) {
                ON_3dPoint p;
                n.GetCV(i, p);
                v.push_back(p);
                a.out[1].push_back(Value::point(p));
            }
            a.out[0].push_back(geometry(polylineOf(v, false).release()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.curvature", "Curvature", "Analysis",
                        QT_TRANSLATE_NOOP("DNURBS", "How sharply a curve bends at a parameter: the curvature vector, its circle and radius"));
        k.inputs = {C(), T()};
        k.outputs = {out("Point", Type::Point), out("Curvature", Type::Vector), out("Circle", Type::Geometry), out("Radius", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const double t = number(a.in[1]);
            const ON_3dPoint p = c->PointAt(t);
            const ON_3dVector kv = curvatureAt(*c, t);
            a.out[0].push_back(Value::point(p));
            a.out[1].push_back(Value::vector(kv));
            const double len = kv.Length();
            if (len > 1e-12) {
                ON_3dVector y = kv;
                y.Unitize();
                const ON_Plane pl(p + kv / (len * len), -y, unitTangent(*c, t));
                a.out[2].push_back(geometry(new ON_ArcCurve(ON_Circle(pl, 1 / len))));
                a.out[3].push_back(Value::number(1 / len));
            } else {
                a.out[3].push_back(Value::number(0));
                if (a.item == 0) a.warnings.push_back(tr("The curve is straight there: no curvature circle (radius 0 means infinite)."));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.curvature.graph", "Curvature Graph", "Analysis",
                        QT_TRANSLATE_NOOP("DNURBS", "Hairs showing the curvature along a curve, and the graph line through their tips"));
        k.inputs = {C(), in("Density", Type::Integer, integer(16)), in("Scale", Type::Number, num(1))};
        k.outputs = {out("Hairs", Type::Geometry), out("Graph", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const long long dens = std::clamp<long long>(integerOf(a.in[1]), 1, 1000);
            const double scale = number(a.in[2]);
            std::vector<double> ts;
            samples(*c, int(dens), &ts);
            std::vector<ON_3dPoint> tips;
            for (double t : ts) {
                const ON_3dPoint p = c->PointAt(t);
                const ON_3dPoint tip = p - curvatureAt(*c, t) * scale;  // drawn away from the centre, like the command
                tips.push_back(tip);
                if (p.DistanceTo(tip) > 1e-12) a.out[0].push_back(geometry(new ON_LineCurve(p, tip)));
            }
            a.out[1].push_back(geometry(polylineOf(tips, false).release()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.torsion", "Torsion", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "How fast a curve twists out of its bending plane at a parameter"));
        k.inputs = {C(), T()};
        k.outputs = {out("Point", Type::Point), out("Torsion", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const double t = number(a.in[1]);
            ON_3dVector v[4];
            if (!c->Evaluate(t, 3, 3, &v[0].x)) {
                error = tr("The curve cannot be evaluated there.");
                return false;
            }
            const ON_3dVector cr = ON_CrossProduct(v[1], v[2]);
            const double d = cr.LengthSquared();
            a.out[0].push_back(Value::point(c->PointAt(t)));
            a.out[1].push_back(Value::number(d > 1e-24 ? (cr * v[3]) / d : 0.0));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.derivatives", "Derivatives", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "The point and the first Count derivatives of a curve at a parameter"));
        k.inputs = {C(), T(), in("Count", Type::Integer, integer(2))};
        k.outputs = {out("Point", Type::Point), out("Derivatives", Type::Vector)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const long long n = integerOf(a.in[2]);
            if (n < 1 || n > 10) {
                error = tr("Count must be between 1 and 10.");
                return false;
            }
            std::vector<ON_3dVector> v(size_t(n) + 1);
            if (!c->Evaluate(number(a.in[1]), int(n), 3, &v[0].x)) {
                error = tr("The curve cannot be evaluated there.");
                return false;
            }
            a.out[0].push_back(Value::point(ON_3dPoint(v[0])));
            for (size_t i = 1; i < v.size(); ++i) a.out[1].push_back(Value::vector(v[i]));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(frameAt("curve.frame", "Curve Frame", QT_TRANSLATE_NOOP("DNURBS", "The curvature frame at a parameter: X along the curve, Y towards the centre of curvature"), &curvatureFrame));
    ks.push_back(frameAt("curve.frame.perp", "Perp Frame", QT_TRANSLATE_NOOP("DNURBS", "A frame square to the curve at a parameter (its normal is the tangent), turning as little as it can from the start"), &perpAt));
    ks.push_back(frameAt("curve.frame.horizontal", "Horizontal Frame", QT_TRANSLATE_NOOP("DNURBS", "A frame at a parameter with X along the curve and Y level"), &horizontalFrame));
    {
        NodeKind k = ck("curve.middle", "Curve Middle", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "The point halfway along a curve's length"));
        k.inputs = {C()};
        k.outputs = {out("Midpoint", Type::Point), out("Parameter", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const double t = middleParameter(*c);
            a.out[0].push_back(Value::point(c->PointAt(t)));
            a.out[1].push_back(Value::number(t));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.length.param", "Length at Parameter", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "The length of a curve before and after a parameter"));
        k.inputs = {C(), T()};
        k.outputs = {out("Before", Type::Number), out("After", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const double l = lengthTo(*c, number(a.in[1])), all = lengthOf(*c);
            a.out[0].push_back(Value::number(l));
            a.out[1].push_back(Value::number(all - l));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.length.domain", "Length of Part", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "The length of a curve between two parameters"));
        k.inputs = {C(), in("Start", Type::Number, num(0)), in("End", Type::Number, num(1))};
        k.outputs = {out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            double s = number(a.in[1]), e = number(a.in[2]);
            const double sign = s <= e ? 1 : -1;
            if (s > e) std::swap(s, e);
            a.out[0].push_back(Value::number(sign * (lengthTo(*c, e) - lengthTo(*c, s))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.segments", "Segment Lengths", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "The shortest and longest segment of a curve, and where each runs"));
        k.inputs = {C()};
        k.outputs = {out("Shortest", Type::Number), out("Shortest Start", Type::Number), out("Shortest End", Type::Number), out("Longest", Type::Number),
                     out("Longest Start", Type::Number), out("Longest End", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            // The segments: the pieces between kinks and joints (a smooth NURBS curve is one segment).
            std::vector<double> cuts{c->Domain()[0]};
            double t = c->Domain()[0];
            while (c->GetNextDiscontinuity(ON::continuity::G1_continuous, t, c->Domain()[1], &t)) cuts.push_back(t);
            if (cuts.back() < c->Domain()[1]) cuts.push_back(c->Domain()[1]);
            double lo = ON_DBL_MAX, hi = -1;
            size_t il = 0, ih = 0;
            for (size_t i = 0; i + 1 < cuts.size(); ++i) {
                const double l = arcLength(*c, cuts[i], cuts[i + 1]);
                if (l < lo) lo = l, il = i;
                if (l > hi) hi = l, ih = i;
            }
            a.out[0].push_back(Value::number(lo));
            a.out[1].push_back(Value::number(cuts[il]));
            a.out[2].push_back(Value::number(cuts[il + 1]));
            a.out[3].push_back(Value::number(hi));
            a.out[4].push_back(Value::number(cuts[ih]));
            a.out[5].push_back(Value::number(cuts[ih + 1]));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.discontinuity", "Discontinuities", "Analysis",
                        QT_TRANSLATE_NOOP("DNURBS", "Where a curve breaks: Level 0 gaps, 1 kinks, 2 jumps in curvature"));
        k.inputs = {C(), in("Level", Type::Integer, integer(1))};
        k.outputs = {out("Points", Type::Point), out("Parameters", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const long long lv = integerOf(a.in[1]);
            const ON::continuity kinds[] = {ON::continuity::C0_locus_continuous, ON::continuity::G1_locus_continuous, ON::continuity::G2_locus_continuous};
            if (lv < 0 || lv > 2) {
                error = tr("Level is 0, 1 or 2.");
                return false;
            }
            double t = c->Domain()[0];
            while (c->GetNextDiscontinuity(kinds[lv], t, c->Domain()[1], &t)) {
                if (t >= c->Domain()[1]) break;
                a.out[0].push_back(Value::point(c->PointAt(t)));
                a.out[1].push_back(Value::number(t));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.extremes", "Extremes", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "The highest and lowest points of a curve along a plane's normal"));
        k.inputs = {C(), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("Highest", Type::Point), out("Lowest", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const ON_3dVector up = planeOf(a.in[1]).zaxis;
            std::vector<double> ts;
            const auto pts = samples(*c, 32, &ts);
            size_t hi = 0, lo = 0;
            for (size_t i = 0; i < pts.size(); ++i) {
                const double h = ON_3dVector(pts[i]) * up;
                if (h > ON_3dVector(pts[hi]) * up) hi = i;
                if (h < ON_3dVector(pts[lo]) * up) lo = i;
            }
            a.out[0].push_back(Value::point(c->PointAt(refineAlong(*c, ts, hi, up, true))));
            a.out[1].push_back(Value::point(c->PointAt(refineAlong(*c, ts, lo, up, false))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.depth", "Curve Depth", "Analysis",
                        QT_TRANSLATE_NOOP("DNURBS", "How far a curve strays from the line between its ends: the nearest and the farthest point"));
        k.inputs = {C()};
        k.outputs = {out("Min Parameter", Type::Number), out("Min Depth", Type::Number), out("Max Parameter", Type::Number), out("Max Depth", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const ON_Line chord(c->PointAtStart(), c->PointAtEnd());
            if (chord.Length() <= ON_ZERO_TOLERANCE) {
                error = tr("The curve's ends are at the same place: there is no line between them.");
                return false;
            }
            std::vector<double> ts;
            const auto pts = samples(*c, 64, &ts);
            size_t lo = 0, hi = 0;
            std::vector<double> d(pts.size());
            for (size_t i = 0; i < pts.size(); ++i) d[i] = chord.DistanceTo(pts[i]);
            // The nearest point inside the curve (its ends lie on the line).
            lo = pts.size() > 2 ? 1 : 0;
            for (size_t i = 1; i + 1 < pts.size(); ++i) {
                if (d[i] < d[lo]) lo = i;
                if (d[i] > d[hi]) hi = i;
            }
            a.out[0].push_back(Value::number(ts[lo]));
            a.out[1].push_back(Value::number(d[lo]));
            a.out[2].push_back(Value::number(ts[hi]));
            a.out[3].push_back(Value::number(d[hi]));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.proximity", "Curve Proximity", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "The closest pair of points between two curves"));
        k.inputs = {in("Curve A", Type::Geometry), in("Curve B", Type::Geometry)};
        k.outputs = {out("Point A", Type::Point), out("Point B", Type::Point), out("Distance", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* ca = needCurve(a, 0, error, "Curve A");
            const ON_Curve* cb = ca ? needCurve(a, 1, error, "Curve B") : nullptr;
            if (!cb) return false;
            ClosestPair p;
            if (!closestBetween(*ca, *cb, tolerance(a.ctx), p)) {
                error = tr("No closest points were found.");
                return false;
            }
            a.out[0].push_back(Value::point(p.a));
            a.out[1].push_back(Value::point(p.b));
            a.out[2].push_back(Value::number(p.distance));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.nearest", "Nearest Object", "Analysis", QT_TRANSLATE_NOOP("DNURBS", "Which of a list of objects comes closest to a curve, and the two closest points"));
        k.inputs = {C(), whole("Geometry", Type::Geometry)};
        k.outputs = {out("Point A", Type::Point), out("Point B", Type::Point), out("Index", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            ClosestPair best;
            int index = -1;
            for (size_t i = 0; i < a.in[1].size(); ++i) {
                const ON_Geometry* g = geometryOf(a.in[1][i]);
                ClosestPair p;
                if (g && closestBetween(*c, *g, tolerance(a.ctx), p) && (index < 0 || p.distance < best.distance)) best = p, index = int(i);
            }
            if (index < 0) {
                error = tr("None of the objects could be measured.");
                return false;
            }
            a.out[0].push_back(Value::point(best.a));
            a.out[1].push_back(Value::point(best.b));
            a.out[2].push_back(Value::integer(index));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.side", "Curve Side", "Analysis",
                        QT_TRANSLATE_NOOP("DNURBS", "Which side of a curve a point lies on, seen from a plane's normal: 1 left, -1 right, 0 on it"));
        k.inputs = {C(), in("Point", Type::Point, point(0, 0, 0)), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("Side", Type::Integer), out("Left", Type::Boolean), out("Right", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const ON_3dPoint p = pointOf(a.in[1]);
            const double t = closestParameter(*c, p);
            const ON_3dPoint q = c->PointAt(t);
            const double s = ON_CrossProduct(unitTangent(*c, t), p - q) * planeOf(a.in[2]).zaxis;
            const int side = q.DistanceTo(p) <= tolerance(a.ctx) ? 0 : (s > 0 ? 1 : -1);
            a.out[0].push_back(Value::integer(side));
            a.out[1].push_back(Value::boolean(side == 1));
            a.out[2].push_back(Value::boolean(side == -1));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.arc.parts", "Deconstruct Arc", "Analysis",
                        QT_TRANSLATE_NOOP("DNURBS", "An arc's plane (at its centre), radius and its start and end angles in radians"));
        k.inputs = {in("Arc", Type::Geometry)};
        k.outputs = {out("Plane", Type::Plane), out("Radius", Type::Number), out("Start Angle", Type::Number), out("End Angle", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error, "Arc");
            if (!c) return false;
            ON_Arc arc;
            if (!c->IsArc(nullptr, &arc, tolerance(a.ctx))) {
                error = tr("The curve is not an arc or a circle.");
                return false;
            }
            a.out[0].push_back(Value::plane(arc.plane));
            a.out[1].push_back(Value::number(arc.Radius()));
            a.out[2].push_back(Value::number(arc.Domain()[0]));
            a.out[3].push_back(Value::number(arc.Domain()[1]));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.rect.parts", "Deconstruct Rectangle", "Analysis",
                        QT_TRANSLATE_NOOP("DNURBS", "A rectangle's plane (at its centre, X along its first side) and its two sizes"));
        k.inputs = {in("Rectangle", Type::Geometry)};
        k.outputs = {out("Plane", Type::Plane), out("X Size", Type::Number), out("Y Size", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error, "Rectangle");
            if (!c) return false;
            std::vector<ON_3dPoint> v;
            bool closed = false;
            const double tol = tolerance(a.ctx);
            if (!polyVertices(*c, v, closed) || !closed || v.size() != 4) {
                error = tr("The curve is not a rectangle (a closed polyline of four sides).");
                return false;
            }
            const ON_3dVector x = v[1] - v[0], y = v[3] - v[0];
            if (std::abs(x * y) > tol * (x.Length() + y.Length()) || v[2].DistanceTo(v[1] + y) > tol) {
                error = tr("The curve is not a rectangle: its corners are not square.");
                return false;
            }
            ON_Plane pl(v[0] + 0.5 * (x + y), x, y);
            a.out[0].push_back(Value::plane(pl));
            a.out[1].push_back(Value::number(x.Length()));
            a.out[2].push_back(Value::number(y.Length()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.polygon.center", "Polygon Center", "Analysis",
                        QT_TRANSLATE_NOOP("DNURBS", "The centre of a polyline: of its vertices, of its edges (by length) and of its area"));
        k.inputs = {in("Polyline", Type::Geometry)};
        k.outputs = {out("Vertices Center", Type::Point), out("Edges Center", Type::Point), out("Area Center", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error, "Polyline");
            if (!c) return false;
            std::vector<ON_3dPoint> v;
            bool closed = false;
            if (!polyVertices(*c, v, closed) || v.empty()) {
                error = tr("The curve is not a polyline.");
                return false;
            }
            ON_3dPoint cv(0, 0, 0), ce(0, 0, 0);
            for (const auto& p : v) cv += p;
            cv /= double(v.size());
            double total = 0;
            const size_t edges = closed ? v.size() : v.size() - 1;
            for (size_t i = 0; i < edges; ++i) {
                const ON_3dPoint& p = v[i];
                const ON_3dPoint& q = v[(i + 1) % v.size()];
                const double l = p.DistanceTo(q);
                ce += l * 0.5 * (p + q);
                total += l;
            }
            a.out[0].push_back(Value::point(cv));
            a.out[1].push_back(Value::point(total > 0 ? ce / total : cv));
            MassProperties m;
            if (closed && curveAreaProperties(*c, tolerance(a.ctx), m)) a.out[2].push_back(Value::point(m.centroid()));
            else if (a.item == 0) {
                // Card NODEGAP: only when Area Center is used (linked on): a polyline mapped onto a curved surface still
                // has its vertex and edge centres.
                bool used = !a.graph;
                if (a.graph)
                    for (const Link& l : a.graph->links()) used = used || (l.from == a.node.id && l.out == "Area Center");
                if (used) a.warnings.push_back(tr("Area Center needs a closed planar polyline."));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

std::vector<NodeKind> divisionKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = ck("curve.divide.distance", "Divide by Distance", "Divide",
                        QT_TRANSLATE_NOOP("DNURBS", "Points along a curve each a straight Distance from the last"));
        k.inputs = {C(), in("Distance", Type::Number, num(1))};
        k.outputs = {out("Points", Type::Point), out("Tangents", Type::Vector), out("Parameters", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const double d = number(a.in[1]);
            const double len = lengthOf(*c);
            if (!(d > 0) || len / d > 100000) {
                error = tr("Distance must be more than zero (and give at most 100000 points).");
                return false;
            }
            const ON_Interval dom = c->Domain();
            // Steps small enough not to jump over a crossing of the sphere round the last point.
            const int steps = std::max(256, int(std::ceil(len / d * 8)) * std::max(1, c->SpanCount()));
            const double h = dom.Length() / std::min(steps, 2000000);
            double t = dom[0];
            ON_3dPoint last = c->PointAt(t);
            auto put = [&](double s) {
                a.out[0].push_back(Value::point(c->PointAt(s)));
                a.out[1].push_back(Value::vector(unitTangent(*c, s)));
                a.out[2].push_back(Value::number(s));
            };
            put(t);
            while (t < dom[1]) {
                double s = t;
                bool found = false;
                while (s < dom[1]) {
                    const double s1 = std::min(dom[1], s + h);
                    if (c->PointAt(s1).DistanceTo(last) >= d) {
                        double lo = s, hi = s1;  // the crossing lies between: halve to it
                        for (int i = 0; i < 60; ++i) {
                            const double m = 0.5 * (lo + hi);
                            (c->PointAt(m).DistanceTo(last) >= d ? hi : lo) = m;
                        }
                        s = hi, found = true;
                        break;
                    }
                    s = s1;
                }
                if (!found) break;
                if (a.ctx.progress && !a.ctx.progress("", (s - dom[0]) / dom.Length())) {
                    error = tr("Stopped.");
                    return false;
                }
                t = s;
                last = c->PointAt(t);
                put(t);
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.divide.deviation", "Divide by Deviation", "Divide",
                        QT_TRANSLATE_NOOP("DNURBS", "Count segments whose chords stray about equally from the curve: more where it bends more"));
        k.inputs = {C(), in("Count", Type::Integer, integer(10))};
        k.outputs = {out("Points", Type::Point), out("Tangents", Type::Vector), out("Parameters", Type::Number), out("Deviation", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const long long n = integerOf(a.in[1]);
            if (n < 1 || n > 100000) {
                error = tr("Count must be between 1 and 100000.");
                return false;
            }
            // A chord's deviation grows with curvature times its length squared, so equal shares of the integral of
            // sqrt(curvature) along the curve give chords that deviate about equally (straight stretches get a share of
            // their length, so they are not left as one huge chord).
            std::vector<double> ts;
            const auto pts = samples(*c, std::max(64, int(n) * 4), &ts);
            std::vector<double> acc(ts.size(), 0.0), seg(ts.size(), 0.0);
            double sumRoot = 0, sumLen = 0;
            for (size_t i = 1; i < ts.size(); ++i) {
                const double l = pts[i].DistanceTo(pts[i - 1]);
                const double k = curvatureAt(*c, 0.5 * (ts[i] + ts[i - 1])).Length();
                seg[i] = std::sqrt(k) * l;
                sumRoot += seg[i], sumLen += l;
            }
            const double eps = sumLen > 0 ? 0.05 * sumRoot / sumLen + 1e-9 / sumLen : 1;
            for (size_t i = 1; i < ts.size(); ++i) acc[i] = acc[i - 1] + seg[i] + eps * pts[i].DistanceTo(pts[i - 1]);
            const bool closed = c->IsClosed();
            std::vector<double> cut;
            const long long m = closed ? n : n + 1;
            for (long long j = 0; j < m; ++j) {
                const double target = acc.back() * double(j) / double(n);
                const size_t i = size_t(std::lower_bound(acc.begin(), acc.end(), target) - acc.begin());
                if (i == 0) cut.push_back(ts[0]);
                else if (i >= ts.size()) cut.push_back(ts.back());
                else {
                    const double f = (target - acc[i - 1]) / std::max(1e-300, acc[i] - acc[i - 1]);
                    cut.push_back(ts[i - 1] + f * (ts[i] - ts[i - 1]));
                }
            }
            for (size_t j = 0; j < cut.size(); ++j) {
                a.out[0].push_back(Value::point(c->PointAt(cut[j])));
                a.out[1].push_back(Value::vector(unitTangent(*c, cut[j])));
                a.out[2].push_back(Value::number(cut[j]));
                // The chord to the next point: how far the curve strays from it.
                const double t1 = j + 1 < cut.size() ? cut[j + 1] : (closed ? c->Domain()[1] : cut[j]);
                if (t1 <= cut[j]) continue;
                const ON_Line chord(c->PointAt(cut[j]), c->PointAt(t1));
                double dev = 0;
                for (int s = 1; s < 16; ++s) dev = std::max(dev, chord.DistanceTo(c->PointAt(cut[j] + (t1 - cut[j]) * s / 16.0)));
                a.out[3].push_back(Value::number(dev));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(framesAlong("curve.frames", "Curve Frames", QT_TRANSLATE_NOOP("DNURBS", "Curvature frames at Count equal lengths along a curve"), 0));
    ks.push_back(framesAlong("curve.frames.horizontal", "Horizontal Frames", QT_TRANSLATE_NOOP("DNURBS", "Level frames at Count equal lengths along a curve"), 1));
    ks.push_back(framesAlong("curve.frames.perp", "Perp Frames",
                             QT_TRANSLATE_NOOP("DNURBS", "Frames square to a curve at Count equal lengths, without twisting (Align spreads a closed curve's left-over twist)"), 2));
    {
        NodeKind k = ck("curve.contour", "Curve Contour", "Divide",
                        QT_TRANSLATE_NOOP("DNURBS", "Where a curve crosses parallel planes every Distance along Direction from Point"));
        k.inputs = {C(), in("Point", Type::Point, point(0, 0, 0)), in("Direction", Type::Vector, vector(0, 0, 1)), in("Distance", Type::Number, num(1))};
        k.outputs = {out("Points", Type::Point), out("Parameters", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            ON_3dVector dir = vectorOf(a.in[2]);
            const double d = number(a.in[3]);
            if (!dir.Unitize() || !(d > 0)) {
                error = tr("Direction must not be zero, and Distance must be more than zero.");
                return false;
            }
            const ON_3dPoint base = pointOf(a.in[1]);
            double lo = ON_DBL_MAX, hi = -ON_DBL_MAX;
            for (const auto& p : samples(*c, 8)) lo = std::min(lo, (p - base) * dir), hi = std::max(hi, (p - base) * dir);
            const long long k0 = (long long)std::ceil(lo / d - 1e-9), k1 = (long long)std::floor(hi / d + 1e-9);
            if (k1 - k0 > 100000) {
                error = tr("Too many planes: make Distance larger.");
                return false;
            }
            std::vector<ON_Plane> planes;
            for (long long k = k0; k <= k1; ++k) planes.emplace_back(base + dir * (double(k) * d), dir);
            contourHits(a, *c, planes);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.contour.ex", "Curve Contour by Offsets", "Divide",
                        QT_TRANSLATE_NOOP("DNURBS", "Where a curve crosses copies of a plane moved along its normal: by Offsets, or by Distances added up"));
        k.inputs = {C(), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), maybe(whole("Offsets", Type::Number)), maybe(whole("Distances", Type::Number))};
        k.outputs = {out("Points", Type::Point), out("Parameters", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const ON_Plane pl = planeOf(a.in[1]);
            std::vector<double> offs = numbers(a.in[2]);
            if (offs.empty()) {
                double at = 0;
                offs.push_back(0);
                for (double d : numbers(a.in[3])) offs.push_back(at += d);
            }
            if (offs.size() > 100000) {
                error = tr("Too many planes.");
                return false;
            }
            std::vector<ON_Plane> planes;
            for (double o : offs) {
                ON_Plane p = pl;
                p.SetOrigin(pl.origin + pl.zaxis * o);
                planes.push_back(p);
            }
            contourHits(a, *c, planes);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.shatter", "Shatter", "Divide", QT_TRANSLATE_NOOP("DNURBS", "A curve cut into pieces at parameters"));
        k.inputs = {C(), whole("Parameters", Type::Number)};
        k.outputs = {out("Segments", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const ON_Interval dom = c->Domain();
            std::vector<double> ts;
            for (double t : numbers(a.in[1]))
                if (t > dom[0] && t < dom[1]) ts.push_back(t);
            std::sort(ts.begin(), ts.end());
            ts.erase(std::unique(ts.begin(), ts.end(), [&](double x, double y) { return y - x <= dom.Length() * 1e-10; }), ts.end());
            std::vector<double> cuts{dom[0]};
            cuts.insert(cuts.end(), ts.begin(), ts.end());
            cuts.push_back(dom[1]);
            std::vector<std::unique_ptr<ON_Curve>> parts;
            for (size_t i = 0; i + 1 < cuts.size(); ++i)
                if (auto p = piece(*c, cuts[i], cuts[i + 1])) parts.push_back(std::move(p));
            // A closed curve cut somewhere: its first and last pieces are one piece across the seam.
            if (c->IsClosed() && !ts.empty() && parts.size() > 1) {
                std::vector<std::unique_ptr<ON_Curve>> two;
                two.push_back(std::move(parts.back()));
                two.push_back(std::move(parts.front()));
                auto joined = joinAll(std::move(two), tolerance(a.ctx));
                parts.erase(parts.begin());
                parts.pop_back();
                if (joined.size() == 1) parts.insert(parts.begin(), std::move(joined.front()));
                else
                    for (auto& j : joined) parts.push_back(std::move(j));
            }
            for (auto& p : parts) a.out[0].push_back(geometry(std::move(p)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = ck("curve.dash", "Dash Pattern", "Divide",
                        QT_TRANSLATE_NOOP("DNURBS", "A curve cut into dashes and gaps by a list of lengths (dash, gap, dash, gap, ...) used over and over"));
        k.inputs = {C(), whole("Pattern", Type::Number, Data{Value::number(1), Value::number(0.5)})};
        k.outputs = {out("Dashes", Type::Geometry), out("Gaps", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a, 0, error);
            if (!c) return false;
            const std::vector<double> pat = numbers(a.in[1]);
            double sum = 0;
            bool bad = pat.empty();
            for (double v : pat) bad = bad || v < 0, sum += v;
            const double len = lengthOf(*c);
            if (bad || !(sum > 0) || len / sum * double(pat.size()) > 100000) {
                error = tr("Pattern needs lengths of zero or more, adding up to more than zero.");
                return false;
            }
            std::vector<double> at{0};
            for (size_t i = 0; at.back() < len; ++i) at.push_back(std::min(len, at.back() + pat[i % pat.size()]));
            const std::vector<double> ts = parametersAtLengths(*c, at);
            for (size_t i = 0; i + 1 < ts.size(); ++i)
                if (auto p = piece(*c, ts[i], ts[i + 1])) a.out[i % 2].push_back(geometry(std::move(p)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

}  // namespace dn::nodes::kindlib::crv
