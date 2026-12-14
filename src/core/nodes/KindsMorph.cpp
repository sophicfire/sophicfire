// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Morph nodes (docs/commands/vector_transform_nodes.md; batch 24 card K): twisted boxes (from corners, on a surface,
// between two surfaces) and morphing into them, onto a surface's UVW space and onto mesh faces; bending, twisting,
// tapering, stretching, flowing along curves and surfaces, whirling (Maelstrom), dropping onto a surface (Splop),
// mapping curves between surfaces, mirroring in curves and surfaces, moving control points, spatial deformation and
// the point mirror (camera obscura). The deforming itself is core/Deform.h's (as the Bend, Twist, Flow ... commands
// do): curves and surfaces get points where they need them. Registered with addKindSource, so no shared file lists them.
#include <algorithm>
#include <cmath>

#include "core/Conform.h"  // card BASE-A
#include "core/PolyMesh.h"
#include "core/CurveMath.h"
#include "core/SurfaceTools.h"
#include "core/Tr.h"
#include "core/TransformMore.h"
#include "core/nodes/KindsVT.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

[[maybe_unused]] const char* const kMorphWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Morph"), QT_TRANSLATE_NOOP("DNURBS", "Twisted Box"), QT_TRANSLATE_NOOP("DNURBS", "Box Morph"),
    QT_TRANSLATE_NOOP("DNURBS", "Surface Box"), QT_TRANSLATE_NOOP("DNURBS", "Blend Box"), QT_TRANSLATE_NOOP("DNURBS", "Surface Morph"),
    QT_TRANSLATE_NOOP("DNURBS", "Morph to Mesh"), QT_TRANSLATE_NOOP("DNURBS", "Bend Deform"), QT_TRANSLATE_NOOP("DNURBS", "Twist"),
    QT_TRANSLATE_NOOP("DNURBS", "Taper"), QT_TRANSLATE_NOOP("DNURBS", "Stretch"), QT_TRANSLATE_NOOP("DNURBS", "Flow"),
    QT_TRANSLATE_NOOP("DNURBS", "Maelstrom"), QT_TRANSLATE_NOOP("DNURBS", "Splop"), QT_TRANSLATE_NOOP("DNURBS", "Surface Flow"),
    QT_TRANSLATE_NOOP("DNURBS", "Map to Surface"), QT_TRANSLATE_NOOP("DNURBS", "Mirror in Curve"), QT_TRANSLATE_NOOP("DNURBS", "Mirror in Surface"),
    QT_TRANSLATE_NOOP("DNURBS", "Point Deform"), QT_TRANSLATE_NOOP("DNURBS", "Spatial Deform"), QT_TRANSLATE_NOOP("DNURBS", "Camera Obscura"),
    // ports
    QT_TRANSLATE_NOOP("DNURBS", "Corner A"), QT_TRANSLATE_NOOP("DNURBS", "Corner B"), QT_TRANSLATE_NOOP("DNURBS", "Corner C"),
    QT_TRANSLATE_NOOP("DNURBS", "Corner D"), QT_TRANSLATE_NOOP("DNURBS", "Corner E"), QT_TRANSLATE_NOOP("DNURBS", "Corner F"),
    QT_TRANSLATE_NOOP("DNURBS", "Corner G"), QT_TRANSLATE_NOOP("DNURBS", "Corner H"), QT_TRANSLATE_NOOP("DNURBS", "Box"),
    QT_TRANSLATE_NOOP("DNURBS", "Reference"), QT_TRANSLATE_NOOP("DNURBS", "Surface"), QT_TRANSLATE_NOOP("DNURBS", "Surface A"),
    QT_TRANSLATE_NOOP("DNURBS", "Surface B"), QT_TRANSLATE_NOOP("DNURBS", "U Start"), QT_TRANSLATE_NOOP("DNURBS", "U End"),
    QT_TRANSLATE_NOOP("DNURBS", "V Start"), QT_TRANSLATE_NOOP("DNURBS", "V End"), QT_TRANSLATE_NOOP("DNURBS", "Height"),
    QT_TRANSLATE_NOOP("DNURBS", "Mesh"), QT_TRANSLATE_NOOP("DNURBS", "Arc"), QT_TRANSLATE_NOOP("DNURBS", "Straight"),
    QT_TRANSLATE_NOOP("DNURBS", "Symmetric"), QT_TRANSLATE_NOOP("DNURBS", "Infinite"), QT_TRANSLATE_NOOP("DNURBS", "Rigid"),
    QT_TRANSLATE_NOOP("DNURBS", "Start Radius"), QT_TRANSLATE_NOOP("DNURBS", "End Radius"), QT_TRANSLATE_NOOP("DNURBS", "Flat"),
    QT_TRANSLATE_NOOP("DNURBS", "Length"), QT_TRANSLATE_NOOP("DNURBS", "Reverse Base"), QT_TRANSLATE_NOOP("DNURBS", "Reverse Target"),
    QT_TRANSLATE_NOOP("DNURBS", "Constrain"), QT_TRANSLATE_NOOP("DNURBS", "Motion"), QT_TRANSLATE_NOOP("DNURBS", "Forces"),
    QT_TRANSLATE_NOOP("DNURBS", "Tangent"), QT_TRANSLATE_NOOP("DNURBS", "Factor"),
};

double rad(double d) { return d * ON_PI / 180.0; }

// A Geometry input, more inputs, and the deformed Geometry out. `make` gives the morph and may choose Rigid's move.
using MorphMaker = bool (*)(RunArgs&, Morph&, std::string&);
NodeKind morphKind(const char* key, const char* name, std::vector<Port> more, MorphMaker make, int rigidPort = -1)
{
    NodeKind k = kind(key, name, "Morph");
    k.inputs = {in("Geometry", Type::Any)};
    for (Port& p : more) k.inputs.push_back(std::move(p));
    k.outputs = {out("Geometry", Type::Any)};
    k.run = [make, rigidPort](RunArgs& a, std::string& error) {
        Morph m;
        if (!make(a, m, error)) return false;
        Value r;
        if (!morphValue(a.in[0][0], m, tolerance(a.ctx), rigidPort >= 0 && yes(a.in[size_t(rigidPort)]), r, error)) return false;
        a.out[0].push_back(r);
        return true;
    };
    return k;
}

bool axisOf(const Data& d, ON_Line& l, std::string& error)
{
    const ON_Curve* c = curveOf(d);
    if (!c) return error = tr("Axis takes a line."), false;
    l = ON_Line(c->PointAtStart(), c->PointAtEnd());
    if (l.Length() < 1e-12) return error = tr("Axis has no length."), false;
    return true;
}

bool surfaceIn(const Data& d, const ON_Surface*& s, const char* port, std::string& error)
{
    std::shared_ptr<const ON_Geometry> keep;
    s = surfaceOf(d, keep);
    if (!s) return error = tr("%1 takes a surface (or a polysurface of one face).", port), false;
    return true;
}

// The domain inputs at `first` (U Start, U End, V Start, V End: shares 0..1 of the surface's parameters).
void domainOf(const RunArgs& a, size_t first, double& u0, double& u1, double& v0, double& v1)
{
    u0 = number(a.in[first]), u1 = number(a.in[first + 1]), v0 = number(a.in[first + 2]), v1 = number(a.in[first + 3]);
}
std::vector<Port> domainPorts()
{
    std::vector<Port> ports = {in("U Start", Type::Number, num(0)), in("U End", Type::Number, num(1)), in("V Start", Type::Number, num(0)),
                               in("V End", Type::Number, num(1))};
    return ports;
}

bool frameAt(const ON_Surface& s, double u, double v, ON_3dPoint& p, ON_3dVector& n, std::string& error)
{
    if (!surfaceFrame(s, u, v, p, n)) return error = tr("The surface has no normal there."), false;
    return true;
}

// The box morph: (u, v, w) in the reference, to the same place in the target.
Morph boxMorph(const Corners& from, const Corners& to)
{
    return [from, to](const ON_3dPoint& p) {
        const ON_3dPoint t = boxParameters(from, p);
        return trilinear(to, t.x, t.y, t.z);
    };
}

// A curve's NURBS form with each control point sent through `f`.
std::unique_ptr<ON_NurbsCurve> movedPoints(const ON_Curve& c, const std::function<ON_3dPoint(int, const ON_3dPoint&)>& f)
{
    auto n = std::make_unique<ON_NurbsCurve>();
    if (!c.GetNurbForm(*n)) return nullptr;
    for (int i = 0; i < n->CVCount(); ++i) {
        ON_3dPoint p;
        n->GetCV(i, p);
        n->SetCV(i, f(i, p));
    }
    return n;
}

}  // namespace

std::vector<NodeKind> morphKinds()
{
    std::vector<NodeKind> ks;
    const char* M = "Morph";
    {
        NodeKind k = kind("morph.twistedbox", "Twisted Box", M);
        k.inputs = {in("Corner A", Type::Point, point(0, 0, 0)), in("Corner B", Type::Point, point(1, 0, 0)), in("Corner C", Type::Point, point(1, 1, 0)),
                    in("Corner D", Type::Point, point(0, 1, 0)), in("Corner E", Type::Point, point(0, 0, 1)), in("Corner F", Type::Point, point(1, 0, 1)),
                    in("Corner G", Type::Point, point(1, 1, 1)), in("Corner H", Type::Point, point(0, 1, 1))};
        k.outputs = {out("Box", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            Corners c;
            for (size_t i = 0; i < 8; ++i) c[i] = pointOf(a.in[i]);
            Value b = twistedBox(c);
            if (!geometryOf(b)) return error = tr("These corners make no box."), false;
            a.out[0].push_back(b);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("morph.box", "Box Morph", M);
        k.inputs = {in("Geometry", Type::Any), in("Reference", Type::Any), in("Target", Type::Any)};
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            Corners from, to;
            if (a.in[1].empty() || !boxCorners(a.in[1][0], from)) return error = tr("Reference takes a box (or any geometry: its bounding box)."), false;
            if (a.in[2].empty() || !boxCorners(a.in[2][0], to)) return error = tr("Target takes a twisted box."), false;
            Value r;
            if (!morphValue(a.in[0][0], boxMorph(from, to), tolerance(a.ctx), false, r, error)) return false;
            a.out[0].push_back(r);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("morph.surfacebox", "Surface Box", M);
        k.inputs = {in("Surface", Type::Geometry)};
        for (Port& p : domainPorts()) k.inputs.push_back(std::move(p));
        k.inputs.push_back(in("Height", Type::Number, num(1)));
        k.outputs = {out("Box", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Surface* s;
            if (!surfaceIn(a.in[0], s, "Surface", error)) return false;
            double u0, u1, v0, v1;
            domainOf(a, 1, u0, u1, v0, v1);
            const double h = number(a.in[5]);
            const double uv[4][2] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
            Corners c;
            for (size_t i = 0; i < 4; ++i) {
                ON_3dPoint p;
                ON_3dVector n;
                if (!frameAt(*s, uv[i][0], uv[i][1], p, n, error)) return false;
                c[i] = p, c[i + 4] = p + n * h;
            }
            a.out[0].push_back(twistedBox(c));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("morph.blendbox", "Blend Box", M);
        k.inputs = {in("Surface A", Type::Geometry), in("Surface B", Type::Geometry)};
        for (Port& p : domainPorts()) k.inputs.push_back(std::move(p));
        k.outputs = {out("Box", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Surface *sa, *sb;
            if (!surfaceIn(a.in[0], sa, "Surface A", error) || !surfaceIn(a.in[1], sb, "Surface B", error)) return false;
            double u0, u1, v0, v1;
            domainOf(a, 2, u0, u1, v0, v1);
            const double uv[4][2] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
            Corners c;
            for (size_t i = 0; i < 4; ++i) {
                double su, sv;
                surfaceAt(*sa, uv[i][0], uv[i][1], su, sv);
                c[i] = sa->PointAt(su, sv);
                surfaceAt(*sb, uv[i][0], uv[i][1], su, sv);
                c[i + 4] = sb->PointAt(su, sv);
            }
            a.out[0].push_back(twistedBox(c));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("morph.surface", "Surface Morph", M);
        k.inputs = {in("Geometry", Type::Any), in("Reference", Type::Any), in("Surface", Type::Geometry)};
        for (Port& p : domainPorts()) k.inputs.push_back(std::move(p));
        k.inputs.push_back(in("Height", Type::Number, num(1)));
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            Corners ref;
            if (a.in[1].empty() || !boxCorners(a.in[1][0], ref)) return error = tr("Reference takes a box (or any geometry: its bounding box)."), false;
            const ON_Surface* s;
            if (!surfaceIn(a.in[2], s, "Surface", error)) return false;
            double u0, u1, v0, v1;
            domainOf(a, 3, u0, u1, v0, v1);
            const double h = number(a.in[7]);
            // The reference box's x, y, z become the surface's u, v and the height along its normal.
            const Morph m = [ref, s, u0, u1, v0, v1, h](const ON_3dPoint& p) {
                const ON_3dPoint t = boxParameters(ref, p);
                ON_3dPoint q;
                ON_3dVector n;
                if (!surfaceFrame(*s, u0 + (u1 - u0) * t.x, v0 + (v1 - v0) * t.y, q, n)) return p;
                return q + n * (h * t.z);
            };
            Value r;
            if (!morphValue(a.in[0][0], m, tolerance(a.ctx), false, r, error)) return false;
            a.out[0].push_back(r);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("morph.tomesh", "Morph to Mesh", M);
        k.inputs = {in("Geometry", Type::Any), in("Mesh", Type::Geometry), in("Height", Type::Number, num(1))};
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto* mesh = ON_Mesh::Cast(geometryOf(a.in[1]));
            if (!mesh || mesh->FaceCount() == 0) return error = tr("Mesh takes a mesh."), false;
            Corners ref;
            if (!boxCorners(a.in[0][0], ref)) return error = tr("There is no geometry to transform."), false;
            ON_Mesh m = *mesh;
            setAngleWeightedNormals(m);  // card 39S
            const double h = number(a.in[2]);
            // One copy per face: the geometry's box onto the face (a triangle as a quad with two corners together),
            // its top raised along the vertex normals.
            for (int f = 0; f < m.FaceCount(); ++f) {
                if (a.ctx.progress && f % 64 == 0 && !a.ctx.progress(std::string(), double(f) / m.FaceCount())) return error = tr("Stopped."), false;
                const ON_MeshFace& face = m.m_F[f];
                Corners to;
                for (size_t i = 0; i < 4; ++i) {
                    const int vi = face.vi[i];
                    to[i] = m.Vertex(vi);
                    to[i + 4] = to[i] + ON_3dVector(m.m_N[vi]) * h;
                }
                Value r;
                if (!morphValue(a.in[0][0], boxMorph(ref, to), tolerance(a.ctx), false, r, error)) return false;
                a.out[0].push_back(r);
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(morphKind("morph.bend", "Bend Deform", {in("Arc", Type::Geometry), in("Straight", Type::Boolean, boolean(false)), in("Symmetric", Type::Boolean, boolean(false))},
                           [](RunArgs& a, Morph& m, std::string& error) {
                               const ON_Curve* c = curveOf(a.in[1]);
                               const double len = c ? arcLength(*c, c->Domain().Min(), c->Domain().Max()) : 0;
                               if (!c || len <= 0) return error = tr("Arc takes an arc (or a curve: from its start to its end)."), false;
                               // The straight spine leaves the arc's start along its tangent, as long as the arc; it bends onto the arc.
                               const ON_3dPoint s = c->PointAtStart();
                               ON_3dVector t = c->TangentAt(c->Domain().Min());
                               m = bendMorph(s, s + t * len, c->PointAtEnd(), yes(a.in[2]), yes(a.in[3]));
                               return true;
                           }));
    ks.push_back(morphKind("morph.twist", "Twist",
                           {in("Axis", Type::Geometry), in("Angle", Type::Number, num(90)), in("Infinite", Type::Boolean, boolean(false)), in("Rigid", Type::Boolean, boolean(false))},
                           [](RunArgs& a, Morph& m, std::string& error) {
                               ON_Line l;
                               if (!axisOf(a.in[1], l, error)) return false;
                               m = twistMorph(l.from, l.to, rad(number(a.in[2])), yes(a.in[3]));
                               return true;
                           }, 4));
    ks.push_back(morphKind("morph.taper", "Taper",
                           {in("Axis", Type::Geometry), in("Start Radius", Type::Number, num(1)), in("End Radius", Type::Number, num(0.5)),
                            in("Flat", Type::Boolean, boolean(false)), in("Infinite", Type::Boolean, boolean(false)), in("Rigid", Type::Boolean, boolean(false))},
                           [](RunArgs& a, Morph& m, std::string& error) {
                               ON_Line l;
                               if (!axisOf(a.in[1], l, error)) return false;
                               const double r0 = number(a.in[2]), r1 = number(a.in[3]);
                               if (r0 <= 0 || r1 < 0) return error = tr("The start radius must be more than 0 and the end radius 0 or more."), false;
                               ON_3dVector flat;
                               flat.PerpendicularTo(l.Direction());
                               flat.Unitize();
                               m = taperMorph(l.from, l.to, r0, r1, yes(a.in[4]), flat, yes(a.in[5]));
                               return true;
                           }, 6));
    ks.push_back(morphKind("morph.stretch", "Stretch", {in("Axis", Type::Geometry), in("Length", Type::Number, num(2)), in("Rigid", Type::Boolean, boolean(false))},
                           [](RunArgs& a, Morph& m, std::string& error) {
                               ON_Line l;
                               if (!axisOf(a.in[1], l, error)) return false;
                               if (number(a.in[2]) <= 0) return error = tr("Length must be more than 0."), false;
                               m = stretchMorph(l.from, l.to, number(a.in[2]));
                               return true;
                           }, 3));
    {
        NodeKind k = kind("morph.flow", "Flow", M);
        k.inputs = {in("Geometry", Type::Any), in("Base", Type::Geometry), in("Target", Type::Geometry), in("Reverse Base", Type::Boolean, boolean(false)),
                    in("Reverse Target", Type::Boolean, boolean(false)), in("Stretch", Type::Boolean, boolean(false)), in("Rigid", Type::Boolean, boolean(false))};
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve *b = curveOf(a.in[1]), *t = curveOf(a.in[2]);
            if (!b || !t) return error = tr("Base and Target take curves."), false;
            CurveFlow flow(*b, yes(a.in[3]), *t, yes(a.in[4]), yes(a.in[5]), ON_Plane::World_xy);
            if (!flow.ok()) return error = tr("A curve has no length."), false;
            Value r;
            if (yes(a.in[6])) {
                ON_3dPoint c;
                const ON_Geometry* g = geometryOf(a.in[0]);
                ON_BoundingBox box;
                if (const ON_3dPoint* p = a.in[0][0].asPoint()) c = *p;
                else if (g && g->GetBoundingBox(box, false)) c = box.Center();
                else return error = tr("There is no geometry to transform."), false;
                if (!transformValue(a.in[0][0], flow.rigid(c), r, error)) return false;
            } else if (!morphValue(a.in[0][0], flow.morph(), tolerance(a.ctx), false, r, error)) return false;
            a.out[0].push_back(r);
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(morphKind("morph.maelstrom", "Maelstrom",
                           {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Radius", Type::Number, num(5)), in("Angle", Type::Number, num(90)),
                            in("Rigid", Type::Boolean, boolean(false))},
                           [](RunArgs& a, Morph& m, std::string& error) {
                               if (number(a.in[2]) <= 0) return error = tr("Radius must be more than 0."), false;
                               m = maelstromMorph(planeOf(a.in[1]), number(a.in[2]), rad(number(a.in[3])));
                               return true;
                           }, 4));
    {
        NodeKind k = kind("morph.splop", "Splop", M);
        k.inputs = {in("Geometry", Type::Any), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Surface", Type::Geometry),
                    in("U", Type::Number, num(0.5)), in("V", Type::Number, num(0.5)), in("Factor", Type::Number, num(1)), in("Angle", Type::Number, num(0)),
                    in("Rigid", Type::Boolean, boolean(false))};
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[2]);
            std::unique_ptr<ON_Brep> owned;
            const ON_Brep* b = ON_Brep::Cast(g);
            if (!b)
                if (const auto* s = ON_Surface::Cast(g)) owned.reset(s->BrepForm()), b = owned.get();
            if (!b || b->m_F.Count() == 0) return error = tr("Surface takes a surface (or a polysurface: its first face)."), false;
            const ON_BrepFace& face = b->m_F[0];
            double su, sv;
            surfaceAt(face, number(a.in[3]), number(a.in[4]), su, sv);
            const ON_3dPoint p = face.PointAt(su, sv);
            const ON_Plane from = planeOf(a.in[1]);
            const double scale = number(a.in[5]), degrees = number(a.in[6]);
            if (scale <= 0) return error = tr("Factor must be more than 0."), false;
            Value r;
            if (yes(a.in[7])) {
                if (!transformValue(a.in[0][0], splopXform(from, face, p, scale, degrees), r, error)) return false;
            } else if (!morphValue(a.in[0][0], splopMorph(from, face, p, scale, degrees), tolerance(a.ctx), false, r, error)) return false;
            a.out[0].push_back(r);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("morph.sporph", "Surface Flow", M);
        k.inputs = {in("Geometry", Type::Any), in("Base", Type::Geometry), in("Target", Type::Geometry), in("Constrain", Type::Boolean, boolean(false)),
                    in("Rigid", Type::Boolean, boolean(false))};
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Surface *b, *t;
            if (!surfaceIn(a.in[1], b, "Base", error) || !surfaceIn(a.in[2], t, "Target", error)) return false;
            SurfaceFlow flow(*b, 0, *t, 0, yes(a.in[3]));
            Value r;
            if (yes(a.in[4])) {
                ON_3dPoint c;
                ON_BoundingBox box;
                const ON_Geometry* g = geometryOf(a.in[0]);
                if (const ON_3dPoint* p = a.in[0][0].asPoint()) c = *p;
                else if (g && g->GetBoundingBox(box, false)) c = box.Center();
                else return error = tr("There is no geometry to transform."), false;
                if (!transformValue(a.in[0][0], flow.rigid(c), r, error)) return false;
            } else if (!morphValue(a.in[0][0], flow.morph(), tolerance(a.ctx), false, r, error)) return false;
            a.out[0].push_back(r);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("morph.maptosrf", "Map to Surface", M);
        k.inputs = {in("Curve", Type::Geometry), in("Source", Type::Geometry), in("Target", Type::Geometry)};
        k.outputs = {out("Curve", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            if (!c) return error = tr("Curve takes a curve."), false;
            const ON_Surface *s, *t;
            if (!surfaceIn(a.in[1], s, "Source", error) || !surfaceIn(a.in[2], t, "Target", error)) return false;
            // Each control point keeps its share of the source's parameters, on the target.
            auto made = movedPoints(*c, [&](int, const ON_3dPoint& p) {
                double u, v;
                nearestOnSurface(*s, p, u, v);
                const double nu = s->Domain(0).NormalizedParameterAt(u), nv = s->Domain(1).NormalizedParameterAt(v);
                double tu, tv;
                surfaceAt(*t, nu, nv, tu, tv);
                return t->PointAt(tu, tv);
            });
            if (!made) return error = tr("This curve cannot be mapped."), false;
            a.out[0].push_back(geometry(std::move(made)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("morph.mirror.curve", "Mirror in Curve", M);
        k.inputs = {in("Point", Type::Point, point(0, 1, 0)), in("Curve", Type::Geometry), in("Tangent", Type::Boolean, boolean(true))};
        k.outputs = {out("Point", Type::Point), out("Distance", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[1]);
            if (!c) return error = tr("Curve takes a curve."), false;
            const ON_3dPoint p = pointOf(a.in[0]);
            const double t = closestParameter(*c, p);
            const ON_3dPoint q = c->PointAt(t);
            ON_3dPoint r = ON_3dPoint(2 * ON_3dVector(q) - ON_3dVector(p));  // through the nearest point
            if (yes(a.in[2])) {
                // In the tangent line there: only the part across the line turns round.
                const ON_3dVector d = c->TangentAt(t), off = p - q;
                r = q + d * (off * d) * 2 - off;
            }
            a.out[0].push_back(Value::point(r));
            a.out[1].push_back(Value::number(p.DistanceTo(q)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(morphKind("morph.mirror.surface", "Mirror in Surface", {in("Surface", Type::Geometry)}, [](RunArgs& a, Morph& m, std::string& error) {
        const ON_Surface* s;
        if (!surfaceIn(a.in[1], s, "Surface", error)) return false;
        // Each point to the other side of its nearest place on the surface.
        m = [s](const ON_3dPoint& p) {
            double u, v;
            nearestOnSurface(*s, p, u, v);
            return ON_3dPoint(2 * ON_3dVector(s->PointAt(u, v)) - ON_3dVector(p));
        };
        return true;
    }));
    {
        NodeKind k = kind("morph.pointdeform", "Point Deform", M);
        k.inputs = {in("Geometry", Type::Geometry), whole("Points", Type::Point), whole("Motion", Type::Vector)};
        k.outputs = {out("Geometry", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[0]);
            const Data pts = withoutEmpty(a, 1, "Points"), mv = withoutEmpty(a, 2, "Motion");
            if (mv.empty()) return error = tr("Motion is empty: nothing to move."), false;
            // The control point (or mesh vertex) nearest each point moves by its motion (the last motion repeats).
            auto moveNearest = [&](std::vector<ON_3dPoint>& cv) {
                for (size_t i = 0; i < pts.size(); ++i) {
                    const ON_3dPoint p = *pts[i].asPoint();
                    size_t best = 0;
                    for (size_t j = 1; j < cv.size(); ++j)
                        if (p.DistanceTo(cv[j]) < p.DistanceTo(cv[best])) best = j;
                    if (!cv.empty()) cv[best] += *mv[std::min(i, mv.size() - 1)].asVector();
                }
            };
            std::vector<ON_3dPoint> cv;
            if (const auto* c = ON_Curve::Cast(g)) {
                auto n = std::make_unique<ON_NurbsCurve>();
                if (!c->GetNurbForm(*n)) return error = tr("This curve cannot be deformed."), false;
                for (int i = 0; i < n->CVCount(); ++i) n->GetCV(i, cv.emplace_back());
                moveNearest(cv);
                for (int i = 0; i < n->CVCount(); ++i) n->SetCV(i, cv[size_t(i)]);
                a.out[0].push_back(geometry(std::move(n)));
                return true;
            }
            if (const auto* m = ON_Mesh::Cast(g)) {
                auto made = std::make_unique<ON_Mesh>(*m);
                for (int i = 0; i < made->VertexCount(); ++i) cv.push_back(made->Vertex(i));
                moveNearest(cv);
                for (int i = 0; i < made->VertexCount(); ++i) made->SetVertex(i, cv[size_t(i)]);
                made->m_FN.Destroy(), made->m_N.Destroy();
                made->ComputeFaceNormals(), setAngleWeightedNormals(*made);  // card 39S
                a.out[0].push_back(geometry(std::move(made)));
                return true;
            }
            std::shared_ptr<const ON_Geometry> keep;
            const ON_Surface* s = surfaceOf(a.in[0], keep);
            if (!s) return error = tr("Point Deform takes a curve, a surface or a mesh."), false;
            auto n = std::make_unique<ON_NurbsSurface>();
            if (!s->GetNurbForm(*n)) return error = tr("This geometry cannot be deformed."), false;
            for (int i = 0; i < n->CVCount(0); ++i)
                for (int j = 0; j < n->CVCount(1); ++j) n->GetCV(i, j, cv.emplace_back());
            moveNearest(cv);
            for (int i = 0; i < n->CVCount(0); ++i)
                for (int j = 0; j < n->CVCount(1); ++j) n->SetCV(i, j, cv[size_t(i * n->CVCount(1) + j)]);
            a.out[0].push_back(geometry(std::move(n)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("morph.spatial", "Spatial Deform", M);
        k.inputs = {in("Geometry", Type::Any), whole("Points", Type::Point), whole("Forces", Type::Vector), in("Radius", Type::Number, num(5))};
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> at;
            std::vector<ON_3dVector> f;
            for (const Value& v : withoutEmpty(a, 1, "Points")) at.push_back(*v.asPoint());
            const Data forces = withoutEmpty(a, 2, "Forces");
            if (at.empty() || forces.empty()) return error = tr("Points and Forces are needed."), false;
            for (size_t i = 0; i < at.size(); ++i) f.push_back(*forces[std::min(i, forces.size() - 1)].asVector());
            const double r = number(a.in[3]);
            if (r <= 0) return error = tr("Radius must be more than 0."), false;
            // Each force moves space round its point, fully there and smoothly less out to the radius.
            const Morph m = [at, f, r](const ON_3dPoint& p) {
                ON_3dVector d = ON_3dVector::ZeroVector;
                for (size_t i = 0; i < at.size(); ++i) {
                    const double t = p.DistanceTo(at[i]) / r;
                    if (t < 1) d += f[i] * ((1 - t * t) * (1 - t * t));
                }
                return p + d;
            };
            Value out;
            if (!morphValue(a.in[0][0], m, tolerance(a.ctx), false, out, error)) return false;
            a.out[0].push_back(out);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("morph.camera", "Camera Obscura", M);
        k.inputs = {in("Geometry", Type::Any), in("Point", Type::Point, point(0, 0, 0)), in("Factor", Type::Number, num(1))};
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const double f = number(a.in[2]);
            if (std::abs(f) < 1e-12) return error = tr("A factor of zero would flatten everything to a point."), false;
            // Through the point and out the other side, upside down, scaled by Factor.
            Value r;
            if (!transformValue(a.in[0][0], ON_Xform::ScaleTransformation(pointOf(a.in[1]), -f), r, error)) return false;
            a.out[0].push_back(r);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        // Card BASE-A (docs/commands/base_surface.md): a detail put onto a guide (a base surface), as the Conform modifier.
        NodeKind k = kind("morph.conform", QT_TRANSLATE_NOOP("DNURBS", "Conform"), M);
        k.inputs = {in("Geometry", Type::Any), in(QT_TRANSLATE_NOOP("DNURBS", "Guide"), Type::Geometry), in(QT_TRANSLATE_NOOP("DNURBS", "Offset"), Type::Number, num(0)),
                    in("Direction", Type::Vector, vector(0, 0, 0)), in(QT_TRANSLATE_NOOP("DNURBS", "Keep Height"), Type::Boolean, boolean(false))};
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const Value::Geometry* gp = a.in[1].empty() ? nullptr : a.in[1][0].asGeometry();
            const auto guide = gp ? conformGuideOf(*gp) : nullptr;
            if (!guide) return error = tr("Guide takes a SubD, mesh, surface or polysurface."), false;
            const ON_Geometry* g = geometryOf(a.in[0]);
            if (!g) return error = tr("Geometry takes a curve, surface, polysurface, mesh or SubD."), false;
            ConformSettings cs;
            cs.offset = number(a.in[2]);
            const ON_3dVector d = vectorOf(a.in[3]);
            cs.alongDirection = d.Length() > 1e-12;
            if (cs.alongDirection) cs.direction = d;
            cs.keepHeight = yes(a.in[4]);
            std::string why;
            auto r = conformGeometry(*g, *guide, *guide, cs, tolerance(a.ctx), why);
            if (!r) return error = why, false;
            a.out[0].push_back(geometry(std::move(r)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

namespace {
[[maybe_unused]] const bool kMorphsAdded = addKindSource([] {
    addKindDescription("morph.twistedbox", QT_TRANSLATE_NOOP("DNURBS", "A box from eight corners, bottom four then top four; its sides may twist"));
    addKindDescription("morph.box", QT_TRANSLATE_NOOP("DNURBS", "Geometry moved from a reference box into a twisted box, bending with it"));
    addKindDescription("morph.surfacebox", QT_TRANSLATE_NOOP("DNURBS", "A twisted box standing on part of a surface, a height along its normal"));
    addKindDescription("morph.blendbox", QT_TRANSLATE_NOOP("DNURBS", "A twisted box between the same part of two surfaces"));
    addKindDescription("morph.surface", QT_TRANSLATE_NOOP("DNURBS", "Geometry in a reference box laid onto part of a surface, its height along the normal"));
    addKindDescription("morph.tomesh", QT_TRANSLATE_NOOP("DNURBS", "A copy of geometry morphed onto every face of a mesh, raised along its normals"));
    addKindDescription("morph.bend", QT_TRANSLATE_NOOP("DNURBS", "Geometry along the arc's start direction bent round onto the arc"));
    addKindDescription("morph.twist", QT_TRANSLATE_NOOP("DNURBS", "Geometry twisted about an axis by an angle (degrees) along its length"));
    addKindDescription("morph.taper", QT_TRANSLATE_NOOP("DNURBS", "Geometry made narrower or wider along an axis"));
    addKindDescription("morph.stretch", QT_TRANSLATE_NOOP("DNURBS", "Geometry stretched along an axis to a new length"));
    addKindDescription("morph.flow", QT_TRANSLATE_NOOP("DNURBS", "Geometry taken from along a base curve to along a target curve"));
    addKindDescription("morph.maelstrom", QT_TRANSLATE_NOOP("DNURBS", "Geometry whirled about a plane's normal, most at the middle, none past the radius"));
    addKindDescription("morph.splop", QT_TRANSLATE_NOOP("DNURBS", "Geometry from a plane laid onto a surface at U, V, bending with it"));
    addKindDescription("morph.sporph", QT_TRANSLATE_NOOP("DNURBS", "Geometry taken from on a base surface to the same place on a target surface"));
    addKindDescription("morph.maptosrf", QT_TRANSLATE_NOOP("DNURBS", "A curve on one surface redrawn at the same place on another"));
    addKindDescription("morph.mirror.curve", QT_TRANSLATE_NOOP("DNURBS", "A point mirrored in a curve (in its tangent line, or through its nearest point)"));
    addKindDescription("morph.mirror.surface", QT_TRANSLATE_NOOP("DNURBS", "Geometry mirrored in a freeform surface"));
    addKindDescription("morph.pointdeform", QT_TRANSLATE_NOOP("DNURBS", "The control points nearest some points moved by their motions"));
    addKindDescription("morph.spatial", QT_TRANSLATE_NOOP("DNURBS", "Geometry pushed by forces at points, fading out to the radius"));
    addKindDescription("morph.conform", QT_TRANSLATE_NOOP("DNURBS", "Geometry put onto a guide surface (nearest point, or along Direction), Offset along its normal"));
    addKindDescription("morph.camera", QT_TRANSLATE_NOOP("DNURBS", "Geometry sent through a point to the other side, upside down"));
    return morphKinds();
});
}  // namespace

}  // namespace dn::nodes::kindlib
