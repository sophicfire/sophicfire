// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// More transform nodes (docs/commands/vector_transform_nodes.md; batch 24 card K): mapping between boxes, rectangles and
// triangles, orienting by directions, projecting, shearing; rectangular, box and curve arrays and a kaleidoscope; moving
// away from a point and onto a plane, turning about a line and from one direction to another; transformations as
// values (compound, inverse, apply, split) and groups. Angles are degrees, as for Rotate. Registered with addKindSource.
#include <algorithm>
#include <cmath>

#include "core/CurveMath.h"
#include "core/Tr.h"
#include "core/nodes/KindsVT.h"
#include "core/nodes/Limits.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

[[maybe_unused]] const char* const kXformWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Box Mapping"), QT_TRANSLATE_NOOP("DNURBS", "Rectangle Mapping"), QT_TRANSLATE_NOOP("DNURBS", "Triangle Mapping"),
    QT_TRANSLATE_NOOP("DNURBS", "Orient Direction"), QT_TRANSLATE_NOOP("DNURBS", "Project to Plane"), QT_TRANSLATE_NOOP("DNURBS", "Project Along"),
    QT_TRANSLATE_NOOP("DNURBS", "Shear"), QT_TRANSLATE_NOOP("DNURBS", "Shear Angle"), QT_TRANSLATE_NOOP("DNURBS", "Rectangular Array"),
    QT_TRANSLATE_NOOP("DNURBS", "Box Array"), QT_TRANSLATE_NOOP("DNURBS", "Curve Array"), QT_TRANSLATE_NOOP("DNURBS", "Kaleidoscope"),
    QT_TRANSLATE_NOOP("DNURBS", "Move Away From"), QT_TRANSLATE_NOOP("DNURBS", "Move to Plane"), QT_TRANSLATE_NOOP("DNURBS", "Rotate about Line"),
    QT_TRANSLATE_NOOP("DNURBS", "Rotate Direction"), QT_TRANSLATE_NOOP("DNURBS", "Compound"), QT_TRANSLATE_NOOP("DNURBS", "Inverse Transform"),
    QT_TRANSLATE_NOOP("DNURBS", "Transform"), QT_TRANSLATE_NOOP("DNURBS", "Split Transform"), QT_TRANSLATE_NOOP("DNURBS", "Group"),
    QT_TRANSLATE_NOOP("DNURBS", "Ungroup"), QT_TRANSLATE_NOOP("DNURBS", "Merge Group"), QT_TRANSLATE_NOOP("DNURBS", "Split Group"),
    QT_TRANSLATE_NOOP("DNURBS", "Named Group"),
    // ports
    QT_TRANSLATE_NOOP("DNURBS", "Source"), QT_TRANSLATE_NOOP("DNURBS", "Target"), QT_TRANSLATE_NOOP("DNURBS", "Point A"),
    QT_TRANSLATE_NOOP("DNURBS", "Point B"), QT_TRANSLATE_NOOP("DNURBS", "Direction A"), QT_TRANSLATE_NOOP("DNURBS", "Direction B"),
    QT_TRANSLATE_NOOP("DNURBS", "Grip"), QT_TRANSLATE_NOOP("DNURBS", "Angle X"), QT_TRANSLATE_NOOP("DNURBS", "Angle Y"),
    QT_TRANSLATE_NOOP("DNURBS", "X Spacing"), QT_TRANSLATE_NOOP("DNURBS", "Y Spacing"), QT_TRANSLATE_NOOP("DNURBS", "Z Spacing"),
    QT_TRANSLATE_NOOP("DNURBS", "X Count"), QT_TRANSLATE_NOOP("DNURBS", "Y Count"), QT_TRANSLATE_NOOP("DNURBS", "Z Count"),
    QT_TRANSLATE_NOOP("DNURBS", "Emitter"), QT_TRANSLATE_NOOP("DNURBS", "Above"), QT_TRANSLATE_NOOP("DNURBS", "Below"),
    QT_TRANSLATE_NOOP("DNURBS", "Axis"), QT_TRANSLATE_NOOP("DNURBS", "From"), QT_TRANSLATE_NOOP("DNURBS", "To"),
    QT_TRANSLATE_NOOP("DNURBS", "Transforms"), QT_TRANSLATE_NOOP("DNURBS", "Fragments"), QT_TRANSLATE_NOOP("DNURBS", "Group A"),
    QT_TRANSLATE_NOOP("DNURBS", "Group B"), QT_TRANSLATE_NOOP("DNURBS", "Wrap"), QT_TRANSLATE_NOOP("DNURBS", "Name"),
    QT_TRANSLATE_NOOP("DNURBS", "Base"),
};

double rad(double d) { return d * ON_PI / 180.0; }

// A Geometry input, more inputs, and Geometry and Transform out.
NodeKind xformKind(const char* key, const char* name, std::vector<Port> more, bool (*make)(RunArgs&, ON_Xform&, std::string&))
{
    NodeKind k = kind(key, name, "Transform");
    k.inputs = {in("Geometry", Type::Any)};
    for (Port& p : more) k.inputs.push_back(std::move(p));
    k.outputs = {out("Geometry", Type::Any), out("Transform", Type::Geometry)};
    k.run = [make](RunArgs& a, std::string& error) {
        ON_Xform x;
        return make(a, x, error) && transformInto(a, a.in[0][0], x, error);
    };
    return k;
}

bool cornersOf(const Data& d, size_t need, std::vector<ON_3dPoint>& c, const char* port, std::string& error)
{
    const ON_Curve* cv = curveOf(d);
    if (cv) c = polylineCorners(*cv);
    if (c.size() < need) return error = tr("%1 takes a closed polyline with %2 corners.", port, int(need)), false;
    return true;
}

// The frame of three corners: origin a, axes to b and c, and a unit normal.
void cornerFrame(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, ON_3dVector& x, ON_3dVector& y, ON_3dVector& z)
{
    x = b - a, y = c - a, z = ON_CrossProduct(x, y);
    z.Unitize();
}

// The middle of a value (a point, or a geometry's box).
bool middleOf(const Value& v, ON_3dPoint& c)
{
    if (const ON_3dPoint* p = v.asPoint()) return c = *p, true;
    if (const ON_Plane* p = v.asPlane()) return c = p->origin, true;
    const ON_Geometry* g = geometryOf(v);
    ON_BoundingBox b;
    if (!g || !g->GetBoundingBox(b, false)) return false;
    c = b.Center();
    return true;
}

ON_Xform rotationTo(const ON_3dVector& from, const ON_3dVector& to, const ON_3dPoint& at)
{
    ON_3dVector f = from, t = to;
    f.Unitize(), t.Unitize();
    ON_Xform x;
    if (ON_CrossProduct(f, t).Length() < 1e-12 && f * t < 0) {
        ON_3dVector side;
        side.PerpendicularTo(f);
        x.Rotation(ON_PI, side, at);
    } else x.Rotation(f, t, at);
    return x;
}

// Copies of Geometry, one per transformation, in branches given by `path`.
bool copies(RunArgs& a, std::vector<Tree>& sub, const std::vector<std::pair<Path, ON_Xform>>& xs, std::string& error)
{
    for (const auto& [p, x] : xs) {
        Value r;
        if (!transformValue(a.in[0][0], x, r, error)) return false;
        sub[0].at(p).push_back(r);
        sub[1].at(p).push_back(xformValue(x));
    }
    return true;
}

}  // namespace

std::vector<NodeKind> transformMoreKinds()
{
    std::vector<NodeKind> ks;
    const char* T = "Transform";
    // ---- affine
    ks.push_back(xformKind("xform.map.box", "Box Mapping", {in("Source", Type::Any), in("Target", Type::Any)}, [](RunArgs& a, ON_Xform& x, std::string& error) {
        Corners s, t;
        if (a.in[1].empty() || a.in[2].empty() || !boxCorners(a.in[1][0], s) || !boxCorners(a.in[2][0], t))
            return error = tr("Source and Target take boxes (or any geometry: its bounding box)."), false;
        if (!frameMap(s[0], s[1] - s[0], s[3] - s[0], s[4] - s[0], t[0], t[1] - t[0], t[3] - t[0], t[4] - t[0], x))
            return error = tr("The source box is flat."), false;
        return true;
    }));
    ks.push_back(xformKind("xform.map.rect", "Rectangle Mapping", {in("Source", Type::Geometry), in("Target", Type::Geometry)},
                           [](RunArgs& a, ON_Xform& x, std::string& error) {
                               std::vector<ON_3dPoint> s, t;
                               if (!cornersOf(a.in[1], 4, s, "Source", error) || !cornersOf(a.in[2], 4, t, "Target", error)) return false;
                               ON_3dVector sx, sy, sz, tx, ty, tz;
                               cornerFrame(s[0], s[1], s[3], sx, sy, sz);
                               cornerFrame(t[0], t[1], t[3], tx, ty, tz);
                               if (!frameMap(s[0], sx, sy, sz, t[0], tx, ty, tz, x)) return error = tr("The source rectangle is flat."), false;
                               return true;
                           }));
    ks.push_back(xformKind("xform.map.tri", "Triangle Mapping", {in("Source", Type::Geometry), in("Target", Type::Geometry)},
                           [](RunArgs& a, ON_Xform& x, std::string& error) {
                               std::vector<ON_3dPoint> s, t;
                               if (!cornersOf(a.in[1], 3, s, "Source", error) || !cornersOf(a.in[2], 3, t, "Target", error)) return false;
                               ON_3dVector sx, sy, sz, tx, ty, tz;
                               cornerFrame(s[0], s[1], s[2], sx, sy, sz);
                               cornerFrame(t[0], t[1], t[2], tx, ty, tz);
                               if (!frameMap(s[0], sx, sy, sz, t[0], tx, ty, tz, x)) return error = tr("The source triangle is flat."), false;
                               return true;
                           }));
    ks.push_back(xformKind("xform.orient.dir", "Orient Direction",
                           {in("Point A", Type::Point, point(0, 0, 0)), in("Direction A", Type::Vector, vector(1, 0, 0)), in("Point B", Type::Point, point(0, 0, 0)),
                            in("Direction B", Type::Vector, vector(0, 1, 0))},
                           [](RunArgs& a, ON_Xform& x, std::string& error) {
                               if (vectorOf(a.in[2]).IsZero() || vectorOf(a.in[4]).IsZero()) return error = tr("A zero vector has no direction."), false;
                               const ON_3dPoint pa = pointOf(a.in[1]), pb = pointOf(a.in[3]);
                               x = ON_Xform::TranslationTransformation(pb - pa) * rotationTo(vectorOf(a.in[2]), vectorOf(a.in[4]), pa);
                               return true;
                           }));
    ks.push_back(xformKind("xform.project", "Project to Plane", {in("Plane", Type::Plane, plane(ON_Plane::World_xy))}, [](RunArgs& a, ON_Xform& x, std::string&) {
        x.PlanarProjection(planeOf(a.in[1]));
        return true;
    }));
    ks.push_back(xformKind("xform.project.along", "Project Along", {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Direction", Type::Vector, vector(0, 0, 1))},
                           [](RunArgs& a, ON_Xform& x, std::string& error) {
                               const ON_Plane p = planeOf(a.in[1]);
                               const ON_3dVector d = vectorOf(a.in[2]);
                               const double dn = d * p.zaxis;
                               if (std::abs(dn) < 1e-12) return error = tr("The direction lies in the plane: nothing reaches it."), false;
                               // p' = p - d ((p - o).n) / (d.n)
                               x = ON_Xform::IdentityTransformation;
                               for (int i = 0; i < 3; ++i) {
                                   for (int j = 0; j < 3; ++j) x.m_xform[i][j] -= d[i] * p.zaxis[j] / dn;
                                   x.m_xform[i][3] += d[i] * (ON_3dVector(p.origin) * p.zaxis) / dn;
                               }
                               return true;
                           }));
    ks.push_back(xformKind("xform.shear", "Shear",
                           {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Grip", Type::Point, point(0, 0, 1)), in("Target", Type::Point, point(1, 0, 1))},
                           [](RunArgs& a, ON_Xform& x, std::string& error) {
                               const ON_Plane p = planeOf(a.in[1]);
                               const ON_3dPoint g = pointOf(a.in[2]);
                               const double h = (g - p.origin) * p.zaxis;
                               if (std::abs(h) < 1e-12) return error = tr("The grip is on the plane: nothing to shear by."), false;
                               // Points on the plane stay; each point moves (Target - Grip) times its height over the grip's.
                               const ON_3dVector v = pointOf(a.in[3]) - g;
                               x = ON_Xform::IdentityTransformation;
                               for (int i = 0; i < 3; ++i) {
                                   for (int j = 0; j < 3; ++j) x.m_xform[i][j] += v[i] * p.zaxis[j] / h;
                                   x.m_xform[i][3] -= v[i] * (ON_3dVector(p.origin) * p.zaxis) / h;
                               }
                               return true;
                           }));
    ks.push_back(xformKind("xform.shear.angle", "Shear Angle",
                           {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Angle X", Type::Number, num(15)), in("Angle Y", Type::Number, num(0))},
                           [](RunArgs& a, ON_Xform& x, std::string& error) {
                               const double ax = number(a.in[2]), ay = number(a.in[3]);
                               if (std::abs(ax) >= 89.9 || std::abs(ay) >= 89.9) return error = tr("Shear angles are between -89.9 and 89.9 degrees."), false;
                               const ON_Plane p = planeOf(a.in[1]);
                               // The plane's z leans over by the angles towards its x and y.
                               const ON_3dVector v = p.xaxis * std::tan(rad(ax)) + p.yaxis * std::tan(rad(ay));
                               x = ON_Xform::IdentityTransformation;
                               for (int i = 0; i < 3; ++i) {
                                   for (int j = 0; j < 3; ++j) x.m_xform[i][j] += v[i] * p.zaxis[j];
                                   x.m_xform[i][3] -= v[i] * (ON_3dVector(p.origin) * p.zaxis);
                               }
                               return true;
                           }));
    // ---- arrays
    {
        NodeKind k = kind("xform.array.rect", "Rectangular Array", T);
        k.inputs = {in("Geometry", Type::Any), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("X Spacing", Type::Number, num(10)),
                    in("Y Spacing", Type::Number, num(10)), in("X Count", Type::Integer, integer(3)), in("Y Count", Type::Integer, integer(3))};
        k.outputs = {out("Geometry", Type::Any), out("Transform", Type::Geometry)};
        ks.push_back(branching(std::move(k), [](RunArgs& a, std::vector<Tree>& sub, std::string& error) {
            const long long nx = integerOf(a.in[4]), ny = integerOf(a.in[5]);
            // Card 40G: an infinite or 2^40 count wrapped nx * ny round and the copies ate all the memory.
            const long long n = countProduct({nx, ny}, 100000);
            if (n < 0) return error = tr("Counts are 1 or more (100000 copies at most)."), false;
            if (!fitsOneRun(2 * n, geometryOf(a.in[0]) ? n : 0, tr("Rectangular Array") + " (" + std::to_string(n) + " copies)", error)) return false;
            const ON_Plane p = planeOf(a.in[1]);
            std::vector<std::pair<Path, ON_Xform>> xs;
            for (long long i = 0; i < nx; ++i)
                for (long long j = 0; j < ny; ++j)
                    xs.push_back({{int(i)}, ON_Xform::TranslationTransformation(p.xaxis * (number(a.in[2]) * double(i)) + p.yaxis * (number(a.in[3]) * double(j)))});
            return copies(a, sub, xs, error);
        }));
    }
    {
        NodeKind k = kind("xform.array.box", "Box Array", T);
        k.inputs = {in("Geometry", Type::Any), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("X Spacing", Type::Number, num(10)),
                    in("Y Spacing", Type::Number, num(10)), in("Z Spacing", Type::Number, num(10)), in("X Count", Type::Integer, integer(3)),
                    in("Y Count", Type::Integer, integer(3)), in("Z Count", Type::Integer, integer(3))};
        k.outputs = {out("Geometry", Type::Any), out("Transform", Type::Geometry)};
        ks.push_back(branching(std::move(k), [](RunArgs& a, std::vector<Tree>& sub, std::string& error) {
            const long long nx = integerOf(a.in[5]), ny = integerOf(a.in[6]), nz = integerOf(a.in[7]);
            const long long n = countProduct({nx, ny, nz}, 100000);
            if (n < 0) return error = tr("Counts are 1 or more (100000 copies at most)."), false;
            if (!fitsOneRun(2 * n, geometryOf(a.in[0]) ? n : 0, tr("Box Array") + " (" + std::to_string(n) + " copies)", error)) return false;
            const ON_Plane p = planeOf(a.in[1]);
            std::vector<std::pair<Path, ON_Xform>> xs;
            for (long long i = 0; i < nx; ++i)
                for (long long j = 0; j < ny; ++j)
                    for (long long l = 0; l < nz; ++l)
                        xs.push_back({{int(i), int(j)},
                                      ON_Xform::TranslationTransformation(p.xaxis * (number(a.in[2]) * double(i)) + p.yaxis * (number(a.in[3]) * double(j)) +
                                                                          p.zaxis * (number(a.in[4]) * double(l)))});
            return copies(a, sub, xs, error);
        }));
    }
    {
        NodeKind k = kind("xform.array.curve", "Curve Array", T);
        k.inputs = {in("Geometry", Type::Any), in("Curve", Type::Geometry), in("Count", Type::Integer, integer(10))};
        k.outputs = {out("Geometry", Type::Any), out("Transform", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[1]);
            if (!c) return error = tr("Curve takes a curve."), false;
            const long long n = integerOf(a.in[2]);
            if (n < 2 || n > 100000) return error = tr("Count is 2 to 100000."), false;
            const double len = arcLength(*c, c->Domain().Min(), c->Domain().Max());
            // As ArrayCrv does: the copies turn with the curve, the first where the geometry is.
            const auto xs = arrayAlongCurve(*c, false, arrayStations(len, c->IsClosed(), int(n), 0), ArrayOrient::Freeform, ON_Plane::World_xy);
            if (xs.empty()) return error = tr("The curve has no length."), false;
            for (const ON_Xform& x : xs)
                if (!transformInto(a, a.in[0][0], x, error)) return false;
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("xform.kaleidoscope", "Kaleidoscope", T);
        k.inputs = {in("Geometry", Type::Any), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Segments", Type::Integer, integer(6))};
        k.outputs = {out("Geometry", Type::Any), out("Transform", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = integerOf(a.in[2]);
            if (n < 1 || n > 1000) return error = tr("Segments are 1 to 1000."), false;
            const ON_Plane p = planeOf(a.in[1]);
            // Each segment holds the geometry, turned, and its mirror image in the plane's x axis, turned.
            ON_Xform mirror;
            mirror.Mirror(p.origin, p.yaxis);
            for (long long i = 0; i < n; ++i) {
                ON_Xform r;
                r.Rotation(2 * ON_PI * double(i) / double(n), p.zaxis, p.origin);
                if (!transformInto(a, a.in[0][0], r, error) || !transformInto(a, a.in[0][0], r * mirror, error)) return false;
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    // ---- euclidean
    {
        NodeKind k = kind("xform.move.away", "Move Away From", T);
        k.inputs = {in("Geometry", Type::Any), in("Emitter", Type::Point, point(0, 0, 0)), in("Distance", Type::Number, num(1))};
        k.outputs = {out("Geometry", Type::Any), out("Transform", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_3dPoint c;
            if (!middleOf(a.in[0][0], c)) return error = tr("There is no geometry to transform."), false;
            ON_3dVector d = c - pointOf(a.in[1]);
            if (!d.Unitize()) return error = tr("The geometry is at the emitter: no way to move away."), false;
            return transformInto(a, a.in[0][0], ON_Xform::TranslationTransformation(d * number(a.in[2])), error);
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("xform.move.plane", "Move to Plane", T);
        k.inputs = {in("Geometry", Type::Any), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Above", Type::Boolean, boolean(true)),
                    in("Below", Type::Boolean, boolean(true))};
        k.outputs = {out("Geometry", Type::Any), out("Transform", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane p = planeOf(a.in[1]);
            double lo = 0, hi = 0;
            const Value& v = a.in[0][0];
            if (const ON_3dPoint* q = v.asPoint()) lo = hi = (*q - p.origin) * p.zaxis;
            else if (const ON_Geometry* g = geometryOf(v)) {
                ON_Xform to;
                to.ChangeBasis(ON_Plane::World_xy, p);
                ON_BoundingBox b;
                if (!g->GetTightBoundingBox(b, false, &to)) return error = tr("There is no geometry to transform."), false;
                lo = b.m_min.z, hi = b.m_max.z;
            } else return error = tr("There is no geometry to transform."), false;
            // Something wholly above comes down onto the plane, something wholly below comes up to it; what crosses stays.
            double by = 0;
            if (lo > 0 && yes(a.in[2])) by = -lo;
            else if (hi < 0 && yes(a.in[3])) by = -hi;
            return transformInto(a, v, ON_Xform::TranslationTransformation(p.zaxis * by), error);
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(xformKind("xform.rotate.line", "Rotate about Line", {in("Angle", Type::Number, num(90)), in("Axis", Type::Geometry)},
                           [](RunArgs& a, ON_Xform& x, std::string& error) {
                               const ON_Curve* c = curveOf(a.in[2]);
                               if (!c) return error = tr("Axis takes a line."), false;
                               const ON_3dVector d = c->PointAtEnd() - c->PointAtStart();
                               if (d.IsTiny()) return error = tr("Axis has no length."), false;
                               x.Rotation(rad(number(a.in[1])), d, c->PointAtStart());
                               return true;
                           }));
    ks.push_back(xformKind("xform.rotate.dir", "Rotate Direction",
                           {in("Center", Type::Point, point(0, 0, 0)), in("From", Type::Vector, vector(1, 0, 0)), in("To", Type::Vector, vector(0, 1, 0))},
                           [](RunArgs& a, ON_Xform& x, std::string& error) {
                               if (vectorOf(a.in[2]).IsZero() || vectorOf(a.in[3]).IsZero()) return error = tr("A zero vector has no direction."), false;
                               x = rotationTo(vectorOf(a.in[2]), vectorOf(a.in[3]), pointOf(a.in[1]));
                               return true;
                           }));
    // ---- transformations as values
    {
        NodeKind k = kind("xform.compound", "Compound", T);
        k.inputs = {whole("Transforms", Type::Geometry)};
        k.outputs = {out("Transform", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_Xform> parts;
            for (const Value& v : a.in[0]) {
                const XformObject* x = xformOf(v);
                if (!x) return error = tr("Transforms takes transformations (the Transform outputs of transform nodes)."), false;
                parts.insert(parts.end(), x->parts.begin(), x->parts.end());
            }
            if (parts.empty()) {
                a.warnings.push_back(tr("The list is empty: nothing to do."));
                return true;
            }
            a.out[0].push_back(xformValue(std::move(parts)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("xform.inverse", "Inverse Transform", T);
        k.inputs = {in("Transform", Type::Geometry)};
        k.outputs = {out("Transform", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const XformObject* x = xformOf(a.in[0]);
            if (!x) return error = tr("Transform takes a transformation."), false;
            ON_Xform t = x->total();
            if (!t.Invert()) return error = tr("This transformation flattens space and cannot be undone."), false;
            a.out[0].push_back(xformValue(t));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("xform.apply", "Transform", T);
        k.inputs = {in("Geometry", Type::Any), in("Transform", Type::Geometry)};
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const XformObject* x = xformOf(a.in[1]);
            if (!x) return error = tr("Transform takes a transformation."), false;
            Value r;
            if (!transformValue(a.in[0][0], x->total(), r, error)) return false;
            a.out[0].push_back(r);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("xform.split", "Split Transform", T);
        k.inputs = {in("Transform", Type::Geometry)};
        k.outputs = {out("Fragments", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const XformObject* x = xformOf(a.in[0]);
            if (!x) return error = tr("Transform takes a transformation."), false;
            for (const ON_Xform& p : x->parts) a.out[0].push_back(xformValue(p));
            return true;
        };
        ks.push_back(std::move(k));
    }
    // ---- groups
    {
        NodeKind k = kind("grp.make", "Group", T);
        k.inputs = {whole("Geometry", Type::Any)};
        k.outputs = {out("Group", Type::Geometry)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(geometry(std::make_unique<GroupObject>(a.in[0], std::string())));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("grp.ungroup", "Ungroup", T);
        k.inputs = {in("Group", Type::Geometry)};
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const GroupObject* g = groupOf(a.in[0]);
            if (!g) return error = tr("Group takes a group."), false;
            a.out[0] = g->items;
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("grp.merge", "Merge Group", T);
        k.inputs = {in("Group A", Type::Geometry), in("Group B", Type::Geometry)};
        k.outputs = {out("Group", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const GroupObject *x = groupOf(a.in[0]), *y = groupOf(a.in[1]);
            if (!x || !y) return error = tr("Group A and Group B take groups."), false;
            Data all = x->items;
            all.insert(all.end(), y->items.begin(), y->items.end());
            a.out[0].push_back(geometry(std::make_unique<GroupObject>(std::move(all), x->name)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("grp.split", "Split Group", T);
        k.inputs = {in("Group", Type::Geometry), whole("Indices", Type::Integer, integer(0)), in("Wrap", Type::Boolean, boolean(false))};
        k.outputs = {out("Group A", Type::Geometry), out("Group B", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const GroupObject* g = groupOf(a.in[0]);
            if (!g) return error = tr("Group takes a group."), false;
            const long long n = (long long)g->items.size();
            std::vector<bool> pick(size_t(n), false);
            for (const Value& v : withoutEmpty(a, 1, "Indices")) {
                long long i = *v.asInteger();
                if (yes(a.in[2]) && n > 0) i = ((i % n) + n) % n;
                if (i >= 0 && i < n) pick[size_t(i)] = true;
            }
            Data x, y;
            for (long long i = 0; i < n; ++i) (pick[size_t(i)] ? x : y).push_back(g->items[size_t(i)]);
            a.out[0].push_back(geometry(std::make_unique<GroupObject>(std::move(x), g->name)));
            a.out[1].push_back(geometry(std::make_unique<GroupObject>(std::move(y), g->name)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("grp.named", "Named Group", T);
        k.inputs = {maybe(in("Group", Type::Geometry)), maybe(whole("Geometry", Type::Any)), maybe(in("Name", Type::Text))};
        k.outputs = {out("Group", Type::Geometry), out("Geometry", Type::Any), out("Name", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            // A name given makes a group of the geometry (or the group's own things) by that name; without one the
            // group's things and name come out.
            const GroupObject* g = a.in[0].empty() ? nullptr : groupOf(a.in[0]);
            if (!a.in[0].empty() && !g) return error = tr("Group takes a group."), false;
            const Data& items = !a.in[1].empty() ? a.in[1] : g ? g->items : a.in[1];
            const std::string name = !a.in[2].empty() ? words(a.in[2]) : g ? g->name : std::string();
            a.out[0].push_back(geometry(std::make_unique<GroupObject>(items, name)));
            a.out[1] = items;
            a.out[2].push_back(Value::text(name));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

namespace {
[[maybe_unused]] const bool kXformAdded = addKindSource([] {
    addKindDescription("xform.map.box", QT_TRANSLATE_NOOP("DNURBS", "Geometry taken from one box to another (stretched to fit)"));
    addKindDescription("xform.map.rect", QT_TRANSLATE_NOOP("DNURBS", "Geometry taken from one rectangle to another (stretched to fit)"));
    addKindDescription("xform.map.tri", QT_TRANSLATE_NOOP("DNURBS", "Geometry taken from one triangle to another (stretched to fit)"));
    addKindDescription("xform.orient.dir", QT_TRANSLATE_NOOP("DNURBS", "Geometry moved from point A to B and turned from direction A to B"));
    addKindDescription("xform.project", QT_TRANSLATE_NOOP("DNURBS", "Geometry flattened straight onto a plane"));
    addKindDescription("xform.project.along", QT_TRANSLATE_NOOP("DNURBS", "Geometry flattened onto a plane along a direction"));
    addKindDescription("xform.shear", QT_TRANSLATE_NOOP("DNURBS", "Geometry sheared so the grip goes to the target; the plane stays"));
    addKindDescription("xform.shear.angle", QT_TRANSLATE_NOOP("DNURBS", "Geometry leaned over by two angles (degrees) above a plane"));
    addKindDescription("xform.array.rect", QT_TRANSLATE_NOOP("DNURBS", "Copies in rows and columns on a plane, a branch per column"));
    addKindDescription("xform.array.box", QT_TRANSLATE_NOOP("DNURBS", "Copies in rows, columns and layers, a branch per row and column"));
    addKindDescription("xform.array.curve", QT_TRANSLATE_NOOP("DNURBS", "Copies along a curve, turning with it"));
    addKindDescription("xform.kaleidoscope", QT_TRANSLATE_NOOP("DNURBS", "Copies and mirror images turned round a plane's normal"));
    addKindDescription("xform.move.away", QT_TRANSLATE_NOOP("DNURBS", "Geometry moved a distance directly away from a point"));
    addKindDescription("xform.move.plane", QT_TRANSLATE_NOOP("DNURBS", "Geometry wholly above or below a plane moved to sit on it"));
    addKindDescription("xform.rotate.line", QT_TRANSLATE_NOOP("DNURBS", "Geometry turned about a line (degrees)"));
    addKindDescription("xform.rotate.dir", QT_TRANSLATE_NOOP("DNURBS", "Geometry turned about a point from one direction to another"));
    addKindDescription("xform.compound", QT_TRANSLATE_NOOP("DNURBS", "Transformations one after another, as one"));
    addKindDescription("xform.inverse", QT_TRANSLATE_NOOP("DNURBS", "The transformation that undoes another"));
    addKindDescription("xform.apply", QT_TRANSLATE_NOOP("DNURBS", "Geometry moved by a transformation from another node"));
    addKindDescription("xform.split", QT_TRANSLATE_NOOP("DNURBS", "The transformations a compound one was made of"));
    addKindDescription("grp.make", QT_TRANSLATE_NOOP("DNURBS", "A list of things kept together as one group"));
    addKindDescription("grp.ungroup", QT_TRANSLATE_NOOP("DNURBS", "The things in a group"));
    addKindDescription("grp.merge", QT_TRANSLATE_NOOP("DNURBS", "Two groups made into one"));
    addKindDescription("grp.split", QT_TRANSLATE_NOOP("DNURBS", "A group split into the things at the indices and the rest"));
    addKindDescription("grp.named", QT_TRANSLATE_NOOP("DNURBS", "A group given a name, or a group's things and name"));
    return transformMoreKinds();
});
}  // namespace

}  // namespace dn::nodes::kindlib
