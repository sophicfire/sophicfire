// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Plane nodes (docs/commands/vector_transform_nodes.md; batch 24 card K): planes through three points or from lines,
// adjusting, aligning, flipping, turning, offsetting and moving planes, fitting a plane to points, and a point's place
// in a plane. Registered with addKindSource, so no shared file lists them.
#include <cmath>

#include "core/PlaneTools.h"
#include "core/Tr.h"
#include "core/nodes/KindsVT.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

[[maybe_unused]] const char* const kPlaneWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Plane 3Pt"), QT_TRANSLATE_NOOP("DNURBS", "Plane from Line and Point"), QT_TRANSLATE_NOOP("DNURBS", "Plane from Two Lines"),
    QT_TRANSLATE_NOOP("DNURBS", "Adjust Plane"), QT_TRANSLATE_NOOP("DNURBS", "Align Plane"), QT_TRANSLATE_NOOP("DNURBS", "Align Planes"),
    QT_TRANSLATE_NOOP("DNURBS", "Flip Plane"), QT_TRANSLATE_NOOP("DNURBS", "Rotate Plane"), QT_TRANSLATE_NOOP("DNURBS", "Offset Plane"),
    QT_TRANSLATE_NOOP("DNURBS", "Plane Origin"), QT_TRANSLATE_NOOP("DNURBS", "Plane Fit"), QT_TRANSLATE_NOOP("DNURBS", "Plane Closest Point"),
    QT_TRANSLATE_NOOP("DNURBS", "Plane Coordinates"),
    // ports
    QT_TRANSLATE_NOOP("DNURBS", "Line"), QT_TRANSLATE_NOOP("DNURBS", "Line A"), QT_TRANSLATE_NOOP("DNURBS", "Line B"),
    QT_TRANSLATE_NOOP("DNURBS", "Normal"), QT_TRANSLATE_NOOP("DNURBS", "Planes"), QT_TRANSLATE_NOOP("DNURBS", "Master"),
    QT_TRANSLATE_NOOP("DNURBS", "Reverse X"), QT_TRANSLATE_NOOP("DNURBS", "Reverse Y"), QT_TRANSLATE_NOOP("DNURBS", "Swap Axes"),
    QT_TRANSLATE_NOOP("DNURBS", "Offset"), QT_TRANSLATE_NOOP("DNURBS", "Deviation"), QT_TRANSLATE_NOOP("DNURBS", "UV"),
    QT_TRANSLATE_NOOP("DNURBS", "Plane"), QT_TRANSLATE_NOOP("DNURBS", "Angle"), QT_TRANSLATE_NOOP("DNURBS", "Origin"),
};

bool lineOf(const Data& d, ON_Line& l, std::string& error, const char* port)
{
    const ON_Curve* c = curveOf(d);
    if (!c) return error = tr("%1 takes a line or curve.", port), false;
    l = ON_Line(c->PointAtStart(), c->PointAtEnd());
    if (l.Length() < 1e-12) return error = tr("%1 has no length.", port), false;
    return true;
}

// The plane turned about its own z so its x points as near `dir` as it can; the angle turned (radians).
ON_Plane alignedTo(const ON_Plane& p, const ON_3dVector& dir, double& angle)
{
    const double x = dir * p.xaxis, y = dir * p.yaxis;
    angle = (std::abs(x) < 1e-14 && std::abs(y) < 1e-14) ? 0 : std::atan2(y, x);
    ON_Plane r = p;
    r.Rotate(angle, p.zaxis);
    return r;
}

}  // namespace

std::vector<NodeKind> planeKinds()
{
    std::vector<NodeKind> ks;
    const char* C = "Plane";
    {
        NodeKind k = kind("pl.3pt", "Plane 3Pt", C);
        k.inputs = {in("A", Type::Point, point(0, 0, 0)), in("B", Type::Point, point(1, 0, 0)), in("C", Type::Point, point(0, 1, 0))};
        k.outputs = {out("Plane", Type::Plane)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Plane p;
            if (!p.CreateFromFrame(pointOf(a.in[0]), pointOf(a.in[1]) - pointOf(a.in[0]), pointOf(a.in[2]) - pointOf(a.in[0])) || !p.IsValid())
                return error = tr("The three points are in a line: no plane."), false;
            a.out[0].push_back(Value::plane(p));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pl.linept", "Plane from Line and Point", C);
        k.inputs = {in("Line", Type::Geometry), in("Point", Type::Point, point(0, 1, 0))};
        k.outputs = {out("Plane", Type::Plane)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Line l;
            if (!lineOf(a.in[0], l, error, "Line")) return false;
            ON_Plane p;
            if (!p.CreateFromFrame(l.from, l.Direction(), pointOf(a.in[1]) - l.from) || !p.IsValid())
                return error = tr("The point is on the line: no plane."), false;
            a.out[0].push_back(Value::plane(p));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pl.2lines", "Plane from Two Lines", C);
        k.inputs = {in("Line A", Type::Geometry), in("Line B", Type::Geometry)};
        k.outputs = {out("Plane", Type::Plane)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Line l1, l2;
            if (!lineOf(a.in[0], l1, error, "Line A") || !lineOf(a.in[1], l2, error, "Line B")) return false;
            ON_Plane p;
            if (!p.CreateFromFrame(l1.from, l1.Direction(), l2.Direction()) || !p.IsValid()) return error = tr("The lines are parallel: no plane."), false;
            a.out[0].push_back(Value::plane(p));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pl.adjust", "Adjust Plane", C);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Normal", Type::Vector, vector(0, 0, 1))};
        k.outputs = {out("Plane", Type::Plane)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_3dVector n = vectorOf(a.in[1]);
            if (!n.Unitize()) return error = tr("A zero vector has no direction."), false;
            ON_Plane p = planeOf(a.in[0]);
            // The smallest turn taking z to the normal (a half turn about x when they are opposite).
            ON_Xform x;
            if (ON_CrossProduct(p.zaxis, n).Length() < 1e-12 && p.zaxis * n < 0) x.Rotation(ON_PI, p.xaxis, p.origin);
            else x.Rotation(p.zaxis, n, p.origin);
            p.Transform(x);
            a.out[0].push_back(Value::plane(p));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pl.align", "Align Plane", C);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Direction", Type::Vector, vector(1, 1, 0))};
        k.outputs = {out("Plane", Type::Plane), out("Angle", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            double ang = 0;
            a.out[0].push_back(Value::plane(alignedTo(planeOf(a.in[0]), vectorOf(a.in[1]), ang)));
            a.out[1].push_back(Value::number(ang * 180 / ON_PI));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pl.align.many", "Align Planes", C);
        k.inputs = {whole("Planes", Type::Plane), maybe(in("Master", Type::Plane))};
        k.outputs = {out("Planes", Type::Plane)};
        k.run = [](RunArgs& a, std::string&) {
            // Each plane turned about its z to follow the one before (the master first, when given) as closely as it can.
            const Data ps = withoutEmpty(a, 0, "Planes");
            ON_3dVector prev = a.in[1].empty() ? ON_3dVector::UnsetVector : planeOf(a.in[1]).xaxis;
            for (const Value& v : ps) {
                ON_Plane p = *v.asPlane();
                if (prev.IsValid()) {
                    double ang;
                    p = alignedTo(p, prev, ang);
                }
                prev = p.xaxis;
                a.out[0].push_back(Value::plane(p));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pl.flip", "Flip Plane", C);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Reverse X", Type::Boolean, boolean(false)),
                    in("Reverse Y", Type::Boolean, boolean(false)), in("Swap Axes", Type::Boolean, boolean(false))};
        k.outputs = {out("Plane", Type::Plane)};
        k.run = [](RunArgs& a, std::string&) {
            const ON_Plane p = planeOf(a.in[0]);
            ON_3dVector x = p.xaxis, y = p.yaxis;
            if (yes(a.in[1])) x = -x;
            if (yes(a.in[2])) y = -y;
            if (yes(a.in[3])) std::swap(x, y);
            a.out[0].push_back(Value::plane(ON_Plane(p.origin, x, y)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pl.rotate", "Rotate Plane", C);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Angle", Type::Number, num(45))};
        k.outputs = {out("Plane", Type::Plane)};
        k.run = [](RunArgs& a, std::string&) {
            ON_Plane p = planeOf(a.in[0]);
            p.Rotate(number(a.in[1]) * ON_PI / 180, p.zaxis);
            a.out[0].push_back(Value::plane(p));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pl.offset", "Offset Plane", C);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Offset", Type::Number, num(1))};
        k.outputs = {out("Plane", Type::Plane)};
        k.run = [](RunArgs& a, std::string&) {
            ON_Plane p = planeOf(a.in[0]);
            p.SetOrigin(p.origin + p.zaxis * number(a.in[1]));
            a.out[0].push_back(Value::plane(p));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pl.origin", "Plane Origin", C);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Origin", Type::Point, point(0, 0, 0))};
        k.outputs = {out("Plane", Type::Plane)};
        k.run = [](RunArgs& a, std::string&) {
            ON_Plane p = planeOf(a.in[0]);
            p.SetOrigin(pointOf(a.in[1]));
            a.out[0].push_back(Value::plane(p));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pl.fit", "Plane Fit", C);
        k.inputs = {whole("Points", Type::Point)};
        k.outputs = {out("Plane", Type::Plane), out("Deviation", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            for (const Value& v : withoutEmpty(a, 0, "Points")) pts.push_back(*v.asPoint());
            if (pts.size() < 3) return error = tr("Plane Fit needs three points or more."), false;
            const PlaneFit fit = planeThroughPoints(pts, ON_3dVector::ZAxis);
            ON_Plane p;
            if (!fit.brep || fit.brep->m_F.Count() == 0 || !fit.brep->m_F[0].IsPlanar(&p)) return error = fit.why.empty() ? tr("No plane fits these points.") : fit.why, false;
            // At the points' middle, square to the fitted normal.
            ON_3dVector s = ON_3dVector::ZeroVector;
            for (const ON_3dPoint& q : pts) s += ON_3dVector(q);
            p.SetOrigin(p.ClosestPointTo(ON_3dPoint(s / double(pts.size()))));
            if (fit.brep->m_F[0].m_bRev) p.Flip();
            a.out[0].push_back(Value::plane(p));
            a.out[1].push_back(Value::number(fit.farthest));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pl.closest", "Plane Closest Point", C);
        k.inputs = {in("Point", Type::Point, point(0, 0, 1)), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("Point", Type::Point), out("UV", Type::Point), out("Distance", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const ON_Plane p = planeOf(a.in[1]);
            const ON_3dPoint q = pointOf(a.in[0]);
            double u, v;
            p.ClosestPointTo(q, &u, &v);
            const ON_3dPoint c = p.PointAt(u, v);
            a.out[0].push_back(Value::point(c));
            a.out[1].push_back(Value::point(ON_3dPoint(u, v, 0)));
            a.out[2].push_back(Value::number(p.DistanceTo(q)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pl.coords", "Plane Coordinates", C);
        k.inputs = {in("Point", Type::Point, point(0, 0, 0)), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("X", Type::Number), out("Y", Type::Number), out("Z", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const ON_Plane p = planeOf(a.in[1]);
            const ON_3dVector d = pointOf(a.in[0]) - p.origin;
            a.out[0].push_back(Value::number(d * p.xaxis));
            a.out[1].push_back(Value::number(d * p.yaxis));
            a.out[2].push_back(Value::number(d * p.zaxis));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

namespace {
[[maybe_unused]] const bool kPlanesAdded = addKindSource([] {
    addKindDescription("pl.3pt", QT_TRANSLATE_NOOP("DNURBS", "A plane at A, its x towards B, through C"));
    addKindDescription("pl.linept", QT_TRANSLATE_NOOP("DNURBS", "A plane along a line, through a point"));
    addKindDescription("pl.2lines", QT_TRANSLATE_NOOP("DNURBS", "A plane at the first line's start, along both lines"));
    addKindDescription("pl.adjust", QT_TRANSLATE_NOOP("DNURBS", "A plane turned as little as it can to face a new normal"));
    addKindDescription("pl.align", QT_TRANSLATE_NOOP("DNURBS", "A plane turned about its normal so its x follows a direction"));
    addKindDescription("pl.align.many", QT_TRANSLATE_NOOP("DNURBS", "Planes turned about their normals so each follows the one before"));
    addKindDescription("pl.flip", QT_TRANSLATE_NOOP("DNURBS", "A plane with its x or y reversed, or the two swapped"));
    addKindDescription("pl.rotate", QT_TRANSLATE_NOOP("DNURBS", "A plane turned about its normal (degrees)"));
    addKindDescription("pl.offset", QT_TRANSLATE_NOOP("DNURBS", "A plane moved along its normal"));
    addKindDescription("pl.origin", QT_TRANSLATE_NOOP("DNURBS", "A plane moved to a new origin, its axes kept"));
    addKindDescription("pl.fit", QT_TRANSLATE_NOOP("DNURBS", "The plane nearest a set of points, and the farthest any is from it"));
    addKindDescription("pl.closest", QT_TRANSLATE_NOOP("DNURBS", "The point of a plane nearest a point, its u, v and the distance"));
    addKindDescription("pl.coords", QT_TRANSLATE_NOOP("DNURBS", "A point's x, y and z in a plane's own axes"));
    return planeKinds();
});
}  // namespace

}  // namespace dn::nodes::kindlib
