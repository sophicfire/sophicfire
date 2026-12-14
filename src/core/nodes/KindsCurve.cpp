// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Curve nodes (docs/commands/nodes.md, 节点 › 曲线): making lines, polylines, circles and curves through points;
// dividing, evaluating, measuring, offsetting and joining curves. The geometry is the core's own (Divide, CurveMath,
// CurveTools, Offset, Measure), the same as the commands use.
#include <cmath>
#include <map>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Divide.h"
#include "core/Measure.h"
#include "core/Offset.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

namespace dn::nodes::kindlib {

namespace {

bool needCurve(const ON_Curve* c, std::string& error)
{
    if (c) return true;
    error = tr("Curve takes a curve.");
    return false;
}

ON_3dVector unitTangent(const ON_Curve& c, double t)
{
    ON_3dVector d = c.TangentAt(t);
    d.Unitize();
    return d;
}

// Divide by count or by length: the points, their tangents and parameters.
NodeKind divide(const char* key, const char* name, bool byLength)
{
    NodeKind k = kind(key, name, "Curve");
    k.inputs = {in("Curve", Type::Geometry), byLength ? in("Length", Type::Number, num(1)) : in("Count", Type::Integer, integer(10))};
    k.outputs = {out("Points", Type::Point), out("Tangents", Type::Vector), out("Parameters", Type::Number)};
    for (Port& p : k.outputs) p.list = true;  // N-B: each curve's points in a branch of their own
    k.run = [byLength](RunArgs& a, std::string& error) {
        const ON_Curve* c = curveOf(a.in[0]);
        if (!needCurve(c, error)) return false;
        DivideSpec spec;
        spec.byLength = byLength;
        if (byLength) {
            spec.length = number(a.in[1]);
            // Card 40G: a line 1e300 long divided every 1 asked for 1e300 points before anything said no.
            const double len = arcLength(*c, c->Domain().Min(), c->Domain().Max());
            if (spec.length > 0 && (farOut(len) || len / spec.length > 100000)) {
                error = tr("Length divides this curve into more than 100000 parts (or the curve is too long to measure).");
                return false;
            }
        } else {
            const long long n = integerOf(a.in[1]);
            if (n < 1 || n > 100000) {
                error = tr("Count must be between 1 and 100000.");
                return false;
            }
            spec.count = int(n);
        }
        std::string why;
        const std::vector<double> ts = divideCurve(*c, spec, tolerance(a.ctx), why);
        if (ts.empty()) {
            error = why.empty() ? tr("The curve cannot be divided this way.") : why;
            return false;
        }
        for (double t : ts) {
            a.out[0].push_back(Value::point(c->PointAt(t)));
            a.out[1].push_back(Value::vector(unitTangent(*c, t)));
            a.out[2].push_back(Value::number(t));
        }
        return true;
    };
    return k;
}

}  // namespace

std::vector<NodeKind> curveKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("crv.line", "Line", "Curve");
        k.inputs = {in("Start", Type::Point, point(0, 0, 0)), in("End", Type::Point, point(10, 0, 0))};
        k.outputs = {out("Line", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_3dPoint p = pointOf(a.in[0]), q = pointOf(a.in[1]);
            if (p.DistanceTo(q) <= ON_ZERO_TOLERANCE) {
                error = tr("The two points are at the same place.");
                return false;
            }
            a.out[0].push_back(geometry(new ON_LineCurve(p, q)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.line.dir", "Line from Direction", "Curve");
        k.inputs = {in("Start", Type::Point, point(0, 0, 0)), in("Direction", Type::Vector, vector(1, 0, 0)), in("Length", Type::Number, num(10))};
        k.outputs = {out("Line", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_3dVector d = vectorOf(a.in[1]);
            const double len = number(a.in[2]);
            if (!d.Unitize() || std::abs(len) <= ON_ZERO_TOLERANCE) {
                error = tr("The direction must not be zero, nor the length.");
                return false;
            }
            const ON_3dPoint p = pointOf(a.in[0]);
            a.out[0].push_back(geometry(new ON_LineCurve(p, p + d * len)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.polyline", "Polyline", "Curve");
        k.inputs = {whole("Points", Type::Point), in("Closed", Type::Boolean, boolean(false))};
        k.outputs = {out("Polyline", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Polyline pl;
            for (const Value& v : withoutEmpty(a, 0, "Points")) {
                const ON_3dPoint p = *v.asPoint();
                if (pl.Count() && pl[pl.Count() - 1].DistanceTo(p) <= ON_ZERO_TOLERANCE) continue;  // a point twice
                pl.Append(p);
            }
            if (yes(a.in[1]) && pl.Count() > 2 && pl[0].DistanceTo(pl[pl.Count() - 1]) > ON_ZERO_TOLERANCE) pl.Append(pl[0]);
            if (pl.Count() < 2) {
                error = tr("A polyline needs two different points or more.");
                return false;
            }
            a.out[0].push_back(geometry(new ON_PolylineCurve(pl)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.interp", "Curve through Points", "Curve");
        k.inputs = {whole("Points", Type::Point), in("Degree", Type::Integer, integer(3)), in("Closed", Type::Boolean, boolean(false))};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            for (const Value& v : withoutEmpty(a, 0, "Points")) pts.push_back(*v.asPoint());
            const long long deg = integerOf(a.in[1]);
            if (deg != 1 && deg != 3) {
                error = tr("Degree is 1 or 3.");
                return false;
            }
            auto c = curveThroughPoints(pts, int(deg), yes(a.in[2]));
            if (!c) {
                error = tr("No curve goes through these points (at least 2, 3 when closed, none twice in a row).");
                return false;
            }
            a.out[0].push_back(geometry(std::move(c)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.circle", "Circle on Plane", "Curve");
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Radius", Type::Number, num(1))};
        k.outputs = {out("Circle", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const double r = number(a.in[1]);
            if (r <= ON_ZERO_TOLERANCE) {
                error = tr("Radius must be more than zero.");
                return false;
            }
            a.out[0].push_back(geometry(new ON_ArcCurve(ON_Circle(planeOf(a.in[0]), r))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(divide("crv.divide", "Divide Curve", false));
    ks.push_back(divide("crv.divide.length", "Divide by Length", true));
    {
        NodeKind k = kind("crv.eval", "Evaluate Curve", "Curve");
        k.inputs = {in("Curve", Type::Geometry), in("Parameter", Type::Number, num(0))};
        k.outputs = {out("Point", Type::Point), out("Tangent", Type::Vector)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!needCurve(c, error)) return false;
            const double t = number(a.in[1]);
            a.out[0].push_back(Value::point(c->PointAt(t)));
            a.out[1].push_back(Value::vector(unitTangent(*c, t)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.eval.length", "Point along Curve", "Curve");
        k.inputs = {in("Curve", Type::Geometry), in("Length", Type::Number, num(0.5)), in("Normalized", Type::Boolean, boolean(true))};
        k.outputs = {out("Point", Type::Point), out("Tangent", Type::Vector), out("Parameter", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!needCurve(c, error)) return false;
            const ON_Interval d = c->Domain();
            // Card 38B: a node given one curve and many lengths (1,145 bricks along a course) measures the curve once:
            // its length table kept for as long as this curve is the one asked about (on this thread).
            struct Measured {
                std::weak_ptr<const ON_Geometry> curve;
                double total = 0;
                ArcLengthTable table;
            };
            thread_local Measured kept;
            const Value::Geometry* held = a.in[0][0].asGeometry();
            const bool same = held && *held && !kept.curve.expired() && !kept.curve.owner_before(*held) && !held->owner_before(kept.curve);
            if (!same) {
                kept.curve = held ? std::weak_ptr<const ON_Geometry>(*held) : std::weak_ptr<const ON_Geometry>();
                kept.total = arcLength(*c, d[0], d[1]);
                kept.table = arcLengthTable(*c);
            }
            double len = number(a.in[1]);
            // Normalized: 0 at the start, 1 at the end; else a length along the curve.
            if (yes(a.in[2])) len *= kept.total;
            const double t = parametersAtLengths(*c, kept.table, {len}).front();
            a.out[0].push_back(Value::point(c->PointAt(t)));
            a.out[1].push_back(Value::vector(unitTangent(*c, t)));
            a.out[2].push_back(Value::number(t));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.length", "Curve Length", "Curve");
        k.inputs = {in("Curve", Type::Geometry)};
        k.outputs = {out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!needCurve(c, error)) return false;
            a.out[0].push_back(Value::number(arcLength(*c, c->Domain()[0], c->Domain()[1])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.ends", "End Points", "Curve");
        k.inputs = {in("Curve", Type::Geometry)};
        k.outputs = {out("Start", Type::Point), out("End", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!needCurve(c, error)) return false;
            a.out[0].push_back(Value::point(c->PointAtStart()));
            a.out[1].push_back(Value::point(c->PointAtEnd()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.closest", "Closest Point on Curve", "Curve");
        k.inputs = {in("Point", Type::Point, point(0, 0, 0)), in("Curve", Type::Geometry)};
        k.outputs = {out("Point", Type::Point), out("Parameter", Type::Number), out("Distance", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[1]);
            if (!needCurve(c, error)) return false;
            const ON_3dPoint p = pointOf(a.in[0]);
            const double t = closestParameter(*c, p);
            const ON_3dPoint q = c->PointAt(t);
            a.out[0].push_back(Value::point(q));
            a.out[1].push_back(Value::number(t));
            a.out[2].push_back(Value::number(p.DistanceTo(q)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.domain", "Curve Domain", "Curve");
        k.inputs = {in("Curve", Type::Geometry)};
        k.outputs = {out("Start", Type::Number), out("End", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!needCurve(c, error)) return false;
            a.out[0].push_back(Value::number(c->Domain()[0]));
            a.out[1].push_back(Value::number(c->Domain()[1]));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.reparam", "Reparameterize", "Curve");
        k.inputs = {in("Curve", Type::Geometry), in("Start", Type::Number, num(0)), in("End", Type::Number, num(1))};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!needCurve(c, error)) return false;
            const double s = number(a.in[1]), e = number(a.in[2]);
            std::unique_ptr<ON_Curve> d(c->DuplicateCurve());
            if (!(s < e) || !d->SetDomain(s, e)) {
                error = tr("End must be past Start.");
                return false;
            }
            a.out[0].push_back(geometry(std::move(d)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.flip", "Flip Curve", "Curve");
        // Batch 24 card I: an optional Guide (flip only when the curve runs against it) and whether it flipped.
        k.inputs = {in("Curve", Type::Geometry), maybe(in("Guide", Type::Geometry))};
        k.outputs = {out("Curve", Type::Geometry), out("Flipped", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!needCurve(c, error)) return false;
            bool flip = true;
            if (const ON_Curve* g = a.in.size() > 1 ? curveOf(a.in[1]) : nullptr) {
                // Against the guide: its tangents at the points nearest the curve's mostly point the other way.
                double along = 0;
                for (int i = 0; i <= 8; ++i) {
                    const double t = c->Domain().ParameterAt(i / 8.0);
                    along += unitTangent(*c, t) * unitTangent(*g, closestParameter(*g, c->PointAt(t)));
                }
                flip = along < 0;
            }
            std::unique_ptr<ON_Curve> d(c->DuplicateCurve());
            if (flip) d->Reverse();
            a.out[0].push_back(geometry(std::move(d)));
            if (a.out.size() > 1) a.out[1].push_back(Value::boolean(flip));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.offset", "Offset Curve", "Curve");
        k.inputs = {in("Curve", Type::Geometry), in("Distance", Type::Number, num(1)), in("Plane", Type::Plane, plane(ON_Plane::World_xy)),
                    in("Round Corners", Type::Boolean, boolean(false))};
        k.outputs = {out("Curves", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!needCurve(c, error)) return false;
            const double tol = tolerance(a.ctx);
            ON_Plane pl;
            if (!offsetPlane(*c, planeOf(a.in[2]), tol, pl)) {
                error = tr("The curve does not lie in a plane.");
                return false;
            }
            // Positive distances go to the left of the curve's direction, seen from the plane's normal.
            OffsetResult r = offsetCurve(*c, pl, number(a.in[1]), yes(a.in[3]) ? OffsetCorner::Round : OffsetCorner::Sharp, tol);
            if (r.curves.empty()) {
                error = r.why.empty() ? tr("Nothing is left of the offset.") : r.why;
                return false;
            }
            for (auto& o : r.curves) a.out[0].push_back(geometry(std::move(o)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.join", "Join Curves", "Curve");
        k.inputs = {whole("Curves", Type::Geometry)};
        k.outputs = {out("Curves", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::unique_ptr<ON_Curve>> cs;
            for (const Value& v : a.in[0])
                if (const auto* c = ON_Curve::Cast(geometryOf(v))) cs.emplace_back(c->DuplicateCurve());
            if (cs.size() != a.in[0].size()) a.warnings.push_back(tr("Items that are not curves were skipped."));
            if (cs.empty()) {
                error = tr("There are no curves to join.");
                return false;
            }
            for (auto& c : joinAll(std::move(cs), tolerance(a.ctx))) a.out[0].push_back(geometry(std::move(c)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("crv.area", "Curve Area", "Curve");
        k.inputs = {in("Curve", Type::Geometry)};
        k.outputs = {out("Area", Type::Number), out("Centroid", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!needCurve(c, error)) return false;
            MassProperties m;
            if (!curveAreaProperties(*c, tolerance(a.ctx), m)) {
                error = tr("The curve must be closed and planar.");
                return false;
            }
            a.out[0].push_back(Value::number(m.size));
            a.out[1].push_back(Value::point(m.centroid()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    // Batch 24 card I: the node library shows the curve nodes in sub-groups (NodeKind::group), as the new ones are.
    static const std::map<std::string, const char*> groups = {
        {"crv.line", "Primitives"}, {"crv.line.dir", "Primitives"}, {"crv.circle", "Primitives"}, {"crv.polyline", "Splines"},
        {"crv.interp", "Splines"},   {"crv.divide", "Divide"},       {"crv.divide.length", "Divide"}, {"crv.eval", "Analysis"},
        {"crv.eval.length", "Analysis"}, {"crv.length", "Analysis"}, {"crv.ends", "Analysis"}, {"crv.closest", "Analysis"},
        {"crv.domain", "Analysis"}, {"crv.area", "Analysis"},       {"crv.reparam", "Utilities"}, {"crv.flip", "Utilities"},
        {"crv.offset", "Utilities"}, {"crv.join", "Utilities"}};
    for (NodeKind& k : ks)
        if (const auto it = groups.find(k.key); it != groups.end()) k.group = it->second;
    return ks;
}

}  // namespace dn::nodes::kindlib
