// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Vector and point nodes (docs/commands/nodes.md, 节点 › 向量): taking points and vectors apart, vector arithmetic,
// distances, the closest point of a list, unit vectors and planes.
#include <cmath>
#include <functional>

#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

namespace dn::nodes::kindlib {

namespace {

NodeKind vectors2(const char* key, const char* name, const char* output, Type outType,
                  std::function<bool(const ON_3dVector&, const ON_3dVector&, Value&, std::string&)> f, Data a0 = vector(0, 0, 0),
                  Data b0 = vector(0, 0, 0), Type inType = Type::Vector)
{
    NodeKind k = kind(key, name, "Vector");
    k.inputs = {in("A", inType, std::move(a0)), in("B", inType, std::move(b0))};
    k.outputs = {out(output, outType)};
    k.run = [f](RunArgs& a, std::string& error) {
        Value r;
        if (!f(vectorOf(a.in[0]), vectorOf(a.in[1]), r, error)) return false;
        a.out[0].push_back(r);
        return true;
    };
    return k;
}

NodeKind unitAxis(const char* key, const char* name, const ON_3dVector& axis)
{
    NodeKind k = kind(key, name, "Vector");
    k.inputs = {in("Factor", Type::Number, num(1))};
    k.outputs = {out("Vector", Type::Vector)};
    k.run = [axis](RunArgs& a, std::string&) {
        a.out[0].push_back(Value::vector(axis * number(a.in[0])));
        return true;
    };
    return k;
}

NodeKind worldPlane(const char* key, const char* name, const ON_Plane& base)
{
    NodeKind k = kind(key, name, "Vector");
    k.inputs = {in("Origin", Type::Point, point(0, 0, 0))};
    k.outputs = {out("Plane", Type::Plane)};
    k.run = [base](RunArgs& a, std::string&) {
        ON_Plane p = base;
        p.origin = pointOf(a.in[0]);
        p.UpdateEquation();
        a.out[0].push_back(Value::plane(p));
        return true;
    };
    return k;
}

}  // namespace

std::vector<NodeKind> vectorKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("vec.deconstruct", "Deconstruct Point", "Vector");
        k.inputs = {in("Point", Type::Point, point(0, 0, 0))};
        k.outputs = {out("X", Type::Number), out("Y", Type::Number), out("Z", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const ON_3dPoint p = pointOf(a.in[0]);
            a.out[0].push_back(Value::number(p.x));
            a.out[1].push_back(Value::number(p.y));
            a.out[2].push_back(Value::number(p.z));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("vec.2pt", "Vector from Points", "Vector");
        k.inputs = {in("Start", Type::Point, point(0, 0, 0)), in("End", Type::Point, point(1, 0, 0))};
        k.outputs = {out("Vector", Type::Vector), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const ON_3dVector v = pointOf(a.in[1]) - pointOf(a.in[0]);
            a.out[0].push_back(Value::vector(v));
            a.out[1].push_back(Value::number(v.Length()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(vectors2("vec.add", "Vector Sum", "Vector", Type::Vector, [](const ON_3dVector& x, const ON_3dVector& y, Value& r, std::string&) {
        r = Value::vector(x + y);
        return true;
    }));
    ks.push_back(vectors2("vec.subtract", "Vector Difference", "Vector", Type::Vector,
                          [](const ON_3dVector& x, const ON_3dVector& y, Value& r, std::string&) {
                              r = Value::vector(x - y);
                              return true;
                          }));
    {
        NodeKind k = kind("vec.scale", "Scale Vector", "Vector");
        k.inputs = {in("Vector", Type::Vector, vector(1, 0, 0)), in("Factor", Type::Number, num(1))};
        k.outputs = {out("Vector", Type::Vector)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::vector(vectorOf(a.in[0]) * number(a.in[1])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("vec.length", "Vector Length", "Vector");
        k.inputs = {in("Vector", Type::Vector, vector(1, 0, 0))};
        k.outputs = {out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::number(vectorOf(a.in[0]).Length()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("vec.amplitude", "Set Length", "Vector");
        k.inputs = {in("Vector", Type::Vector, vector(1, 0, 0)), in("Length", Type::Number, num(1))};
        k.outputs = {out("Vector", Type::Vector)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_3dVector v = vectorOf(a.in[0]);
            if (!v.Unitize()) {
                error = tr("A zero vector has no direction.");
                return false;
            }
            a.out[0].push_back(Value::vector(v * number(a.in[1])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("vec.unit", "Unit Vector", "Vector");
        k.inputs = {in("Vector", Type::Vector, vector(1, 0, 0))};
        k.outputs = {out("Vector", Type::Vector)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_3dVector v = vectorOf(a.in[0]);
            if (!v.Unitize()) {
                error = tr("A zero vector has no direction.");
                return false;
            }
            a.out[0].push_back(Value::vector(v));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("vec.reverse", "Reverse Vector", "Vector");
        k.inputs = {in("Vector", Type::Vector, vector(1, 0, 0))};
        k.outputs = {out("Vector", Type::Vector)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::vector(-vectorOf(a.in[0])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(vectors2("vec.dot", "Dot Product", "Dot", Type::Number, [](const ON_3dVector& x, const ON_3dVector& y, Value& r, std::string&) {
        r = Value::number(ON_DotProduct(x, y));
        return true;
    }, vector(1, 0, 0), vector(1, 0, 0)));
    ks.push_back(vectors2("vec.cross", "Cross Product", "Cross", Type::Vector, [](const ON_3dVector& x, const ON_3dVector& y, Value& r, std::string&) {
        r = Value::vector(ON_CrossProduct(x, y));
        return true;
    }, vector(1, 0, 0), vector(0, 1, 0)));
    {
        NodeKind k = kind("vec.angle", "Angle Between", "Vector");
        k.inputs = {in("A", Type::Vector, vector(1, 0, 0)), in("B", Type::Vector, vector(0, 1, 0))};
        k.outputs = {out("Angle", Type::Number), out("Degrees", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_3dVector x = vectorOf(a.in[0]), y = vectorOf(a.in[1]);
            if (x.IsZero() || y.IsZero()) {
                error = tr("A zero vector has no direction.");
                return false;
            }
            // atan2 of the cross and dot products: exact near 0 and 180 degrees, where acos is not.
            const double ang = std::atan2(ON_CrossProduct(x, y).Length(), ON_DotProduct(x, y));
            a.out[0].push_back(Value::number(ang));
            a.out[1].push_back(Value::number(ang * 180.0 / ON_PI));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(vectors2("vec.distance", "Distance", "Distance", Type::Number,
                          [](const ON_3dVector& x, const ON_3dVector& y, Value& r, std::string&) {
                              r = Value::number((x - y).Length());
                              return true;
                          }, point(0, 0, 0), point(1, 0, 0), Type::Point));
    ks.push_back(vectors2("vec.mid", "Mid Point", "Point", Type::Point, [](const ON_3dVector& x, const ON_3dVector& y, Value& r, std::string&) {
        r = Value::point(ON_3dPoint((x + y) * 0.5));
        return true;
    }, point(0, 0, 0), point(1, 0, 0), Type::Point));
    {
        NodeKind k = kind("vec.average", "Average Point", "Vector");
        k.inputs = {whole("Points", Type::Point)};
        k.outputs = {out("Point", Type::Point)};
        k.run = [](RunArgs& a, std::string&) {
            if (a.in[0].empty()) {
                a.warnings.push_back(tr("The list is empty: nothing to do."));
                return true;
            }
            const Data pts = withoutEmpty(a, 0, "Points");
            if (pts.empty()) return true;
            ON_3dVector s = ON_3dVector::ZeroVector;
            for (const Value& v : pts) s += ON_3dVector(*v.asPoint());
            a.out[0].push_back(Value::point(ON_3dPoint(s / double(pts.size()))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("vec.closest", "Closest Point", "Vector");
        k.inputs = {in("Point", Type::Point, point(0, 0, 0)), whole("Points", Type::Point)};
        k.outputs = {out("Point", Type::Point), out("Index", Type::Integer), out("Distance", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const Data& list = a.in[1];
            if (list.empty()) {
                a.warnings.push_back(tr("The list is empty: nothing to do."));
                return true;
            }
            const ON_3dPoint p = pointOf(a.in[0]);
            size_t best = 0;
            double bd = ON_DBL_MAX;
            for (size_t i = 0; i < list.size(); ++i) {
                if (!list[i].asPoint()) continue;  // card 40G: an empty item
                const double d = p.DistanceTo(*list[i].asPoint());
                if (d < bd) bd = d, best = i;
            }
            a.out[0].push_back(list[best]);
            a.out[1].push_back(Value::integer((long long)best));
            a.out[2].push_back(Value::number(bd));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(unitAxis("vec.x", "Unit X", ON_3dVector::XAxis));
    ks.push_back(unitAxis("vec.y", "Unit Y", ON_3dVector::YAxis));
    ks.push_back(unitAxis("vec.z", "Unit Z", ON_3dVector::ZAxis));
    ks.push_back(worldPlane("vec.plane.xy", "XY Plane", ON_Plane::World_xy));
    ks.push_back(worldPlane("vec.plane.xz", "XZ Plane", ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis)));
    ks.push_back(worldPlane("vec.plane.yz", "YZ Plane", ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis)));
    {
        NodeKind k = kind("vec.plane.normal", "Plane from Normal", "Vector");
        k.inputs = {in("Origin", Type::Point, point(0, 0, 0)), in("Normal", Type::Vector, vector(0, 0, 1))};
        k.outputs = {out("Plane", Type::Plane)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_3dVector n = vectorOf(a.in[1]);
            if (n.IsZero()) {
                error = tr("A zero vector has no direction.");
                return false;
            }
            a.out[0].push_back(Value::plane(ON_Plane(pointOf(a.in[0]), n)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("vec.plane.deconstruct", "Deconstruct Plane", "Vector");
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("Origin", Type::Point), out("X Axis", Type::Vector), out("Y Axis", Type::Vector), out("Z Axis", Type::Vector)};
        k.run = [](RunArgs& a, std::string&) {
            const ON_Plane p = planeOf(a.in[0]);
            a.out[0].push_back(Value::point(p.origin));
            a.out[1].push_back(Value::vector(p.xaxis));
            a.out[2].push_back(Value::vector(p.yaxis));
            a.out[3].push_back(Value::vector(p.zaxis));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

}  // namespace dn::nodes::kindlib
