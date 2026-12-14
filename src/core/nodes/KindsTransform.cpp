// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Transform nodes (docs/commands/nodes.md, 节点 › 变换): moving, rotating, scaling, mirroring and orienting points,
// vectors, planes and geometry directly (no command run), and linear and polar arrays. Angles here are degrees, as
// typed for Rotate on the command line.
#include <cmath>

#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/KindsVT.h"  // batch 24 card K: the Transform output

namespace dn::nodes::kindlib {

namespace {

double radians(double deg) { return deg * ON_PI / 180.0; }

// A node that transforms Geometry by a transformation made from its other inputs.
NodeKind transformer(const char* key, const char* name, std::vector<Port> more, bool (*make)(RunArgs&, ON_Xform&, std::string&))
{
    NodeKind k = kind(key, name, "Transform");
    k.inputs = {in("Geometry", Type::Any)};
    for (Port& p : more) k.inputs.push_back(std::move(p));
    k.outputs = {out("Geometry", Type::Any), out("Transform", Type::Geometry)};  // batch 24 card K: Transform
    k.run = [make](RunArgs& a, std::string& error) {
        ON_Xform x;
        return make(a, x, error) && transformInto(a, a.in[0][0], x, error);
    };
    return k;
}

// Rotation about an axis through `center`.
ON_Xform rotation(double deg, const ON_3dVector& axis, const ON_3dPoint& center)
{
    ON_Xform x;
    x.Rotation(radians(deg), axis, center);
    return x;
}

}  // namespace

std::vector<NodeKind> transformKinds()
{
    std::vector<NodeKind> ks;
    ks.push_back(transformer("xf.move", "Move", {in("Motion", Type::Vector, vector(0, 0, 10))}, [](RunArgs& a, ON_Xform& x, std::string&) {
        x = ON_Xform::TranslationTransformation(vectorOf(a.in[1]));
        return true;
    }));
    ks.push_back(transformer("xf.rotate", "Rotate", {in("Angle", Type::Number, num(90)), in("Plane", Type::Plane, plane(ON_Plane::World_xy))},
                             [](RunArgs& a, ON_Xform& x, std::string&) {
                                 const ON_Plane p = planeOf(a.in[2]);
                                 x = rotation(number(a.in[1]), p.zaxis, p.origin);
                                 return true;
                             }));
    ks.push_back(transformer("xf.rotate.axis", "Rotate about Axis",
                             {in("Angle", Type::Number, num(90)), in("Center", Type::Point, point(0, 0, 0)), in("Axis", Type::Vector, vector(0, 0, 1))},
                             [](RunArgs& a, ON_Xform& x, std::string& error) {
                                 const ON_3dVector ax = vectorOf(a.in[3]);
                                 if (ax.IsZero()) {
                                     error = tr("A zero vector has no direction.");
                                     return false;
                                 }
                                 x = rotation(number(a.in[1]), ax, pointOf(a.in[2]));
                                 return true;
                             }));
    ks.push_back(transformer("xf.scale", "Scale", {in("Center", Type::Point, point(0, 0, 0)), in("Factor", Type::Number, num(2))},
                             [](RunArgs& a, ON_Xform& x, std::string& error) {
                                 const double f = number(a.in[2]);
                                 if (std::abs(f) <= ON_ZERO_TOLERANCE) {
                                     error = tr("A factor of zero would flatten everything to a point.");
                                     return false;
                                 }
                                 x = ON_Xform::ScaleTransformation(pointOf(a.in[1]), f);
                                 return true;
                             }));
    ks.push_back(transformer("xf.scale.nu", "Scale Non-Uniform",
                             {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("X", Type::Number, num(1)), in("Y", Type::Number, num(1)),
                              in("Z", Type::Number, num(1))},
                             [](RunArgs& a, ON_Xform& x, std::string& error) {
                                 const double fx = number(a.in[2]), fy = number(a.in[3]), fz = number(a.in[4]);
                                 if (std::abs(fx * fy * fz) <= ON_ZERO_TOLERANCE) {
                                     error = tr("A factor of zero would flatten everything.");
                                     return false;
                                 }
                                 // Into the plane's own axes, scale there, and back.
                                 const ON_Plane p = planeOf(a.in[1]);
                                 ON_Xform to, back;
                                 to.ChangeBasis(ON_Plane::World_xy, p);
                                 back.ChangeBasis(p, ON_Plane::World_xy);
                                 x = back * ON_Xform::DiagonalTransformation(fx, fy, fz) * to;
                                 return true;
                             }));
    ks.push_back(transformer("xf.mirror", "Mirror", {in("Plane", Type::Plane, plane(ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis)))},
                             [](RunArgs& a, ON_Xform& x, std::string&) {
                                 const ON_Plane p = planeOf(a.in[1]);
                                 x.Mirror(p.origin, p.zaxis);
                                 return true;
                             }));
    ks.push_back(transformer("xf.orient", "Orient", {in("From", Type::Plane, plane(ON_Plane::World_xy)), in("To", Type::Plane, plane(ON_Plane::World_xy))},
                             [](RunArgs& a, ON_Xform& x, std::string&) {
                                 x.Rotation(planeOf(a.in[1]), planeOf(a.in[2]));
                                 return true;
                             }));
    {
        NodeKind k = kind("xf.array.linear", "Linear Array", "Transform");
        k.inputs = {in("Geometry", Type::Any), in("Direction", Type::Vector, vector(10, 0, 0)), in("Count", Type::Integer, integer(5))};
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = integerOf(a.in[2]);
            if (n < 1 || n > 10000) {
                error = tr("Count must be between 1 and 10000.");
                return false;
            }
            // Count copies, the first where the geometry is, each the next one Direction further.
            for (long long i = 0; i < n; ++i) {
                Value r;
                if (!transformValue(a.in[0][0], ON_Xform::TranslationTransformation(vectorOf(a.in[1]) * double(i)), r, error)) return false;
                a.out[0].push_back(r);
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("xf.array.polar", "Polar Array", "Transform");
        k.inputs = {in("Geometry", Type::Any), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Count", Type::Integer, integer(6)),
                    in("Angle", Type::Number, num(360))};
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = integerOf(a.in[2]);
            if (n < 1 || n > 10000) {
                error = tr("Count must be between 1 and 10000.");
                return false;
            }
            const ON_Plane p = planeOf(a.in[1]);
            const double total = number(a.in[3]);
            // A full turn shares it out (no copy on top of the first); a part turn puts the last copy at its end.
            const bool full = std::abs(std::abs(total) - 360) < 1e-9;
            const double step = n == 1 ? 0 : total / double(full ? n : n - 1);
            for (long long i = 0; i < n; ++i) {
                Value r;
                if (!transformValue(a.in[0][0], rotation(step * double(i), p.zaxis, p.origin), r, error)) return false;
                a.out[0].push_back(r);
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

}  // namespace dn::nodes::kindlib
