// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Paraboloid, PlanarBoolean, SrfSeam, SplitRefitSurface, SetSurfaceTangent and UnrollSrfUV
// (docs/commands/surface_solid_more.md, section 5).
#include <algorithm>
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/SurfaceSolidMore.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {

struct SSession {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    SSession()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
};

bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }

// A flat square region from (x, y) of side `size` at height z.
std::unique_ptr<ON_Brep> square(double x, double y, double size, double z = 0)
{
    ON_Polyline pl;
    pl.Append(ON_3dPoint(x, y, z));
    pl.Append(ON_3dPoint(x + size, y, z));
    pl.Append(ON_3dPoint(x + size, y + size, z));
    pl.Append(ON_3dPoint(x, y + size, z));
    pl.Append(ON_3dPoint(x, y, z));
    const ON_PolylineCurve c(pl);
    auto ps = dn::planarSurfaces({&c}, ON_3dVector::ZAxis, 0.001);
    return ps.breps.empty() ? nullptr : std::move(ps.breps[0]);
}

double area(const ON_Brep& b) { return dn::brepAreaProperties(b).size; }

std::unique_ptr<ON_Brep> cylinderSurface(double r, double h)
{
    const ON_Cylinder cyl(ON_Circle(ON_Plane::World_xy, r), h);
    return std::unique_ptr<ON_Brep>(ON_BrepCylinder(cyl, false, false));
}

// A wavy degree-3 surface, 9 x 5 control points over [0, 16] x [0, 8].
std::unique_ptr<ON_Brep> wavy()
{
    ON_NurbsSurface n(3, false, 4, 4, 9, 5);
    n.MakeClampedUniformKnotVector(0, 1.0);
    n.MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 9; ++i)
        for (int j = 0; j < 5; ++j) n.SetCV(i, j, ON_3dPoint(2.0 * i, 2.0 * j, std::sin(i * 1.3) * 1.5 + 0.3 * j));
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* copy = n.Duplicate();
    b->Create(copy);
    return b;
}

std::unique_ptr<ON_Brep> flatPlane(double size)
{
    ON_PlaneSurface ps(ON_Plane::World_xy);
    ps.SetExtents(0, ON_Interval(0, size), true);
    ps.SetExtents(1, ON_Interval(0, size), true);
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* copy = ps.Duplicate();
    b->Create(copy);
    return b;
}

}  // namespace

// 1. Focus (0,0,1), opening along Z, the rim on the plane 4 above the vertex: z = r² / 4, capped, a closed solid.
TEST(paraboloid_focus_direction_rim)
{
    SSession s;
    s.type({"Paraboloid", "0,0,1", "0,0,2", "4,0,4"});
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(s.last());
    CHECK(b && b->IsValid() && b->IsSolid());
    if (!b) return;
    CHECK(b->m_F.Count() == 2);
    const ON_BoundingBox box = b->BoundingBox();
    CHECK(near(box.m_min.z, 0, 1e-9) && near(box.m_max.z, 4, 1e-9));
    CHECK(near(box.m_max.x, 4, 1e-6));
    // Every point of the curved face on the parabola z = r² / 4.
    double worst = 0;
    for (int f = 0; f < b->m_F.Count(); ++f) {
        const ON_Surface* srf = b->m_F[f].SurfaceOf();
        ON_Plane pl;
        if (srf->IsPlanar(&pl, 1e-6)) {
            CHECK(near(pl.origin.z, 4, 1e-6));  // the cap on the end plane
            continue;
        }
        for (int i = 0; i <= 10; ++i)
            for (int j = 0; j <= 10; ++j) {
                const ON_3dPoint p = srf->PointAt(srf->Domain(0).ParameterAt(i / 10.0), srf->Domain(1).ParameterAt(j / 10.0));
                worst = std::max(worst, std::abs(p.z - (p.x * p.x + p.y * p.y) / 4));
            }
    }
    CHECK(worst < 1e-9);
    // Volume of a paraboloid: half its cylinder, π r² h / 2 = π 16 · 4 / 2.
    CHECK(near(dn::meshVolume(*b), ON_PI * 32, 0.5));
    // Light: the turned surface has 9 x 3 control points.
    ON_NurbsSurface n;
    for (int f = 0; f < b->m_F.Count(); ++f)
        if (!b->m_F[f].SurfaceOf()->IsPlanar(nullptr, 1e-6)) {
            b->m_F[f].SurfaceOf()->GetNurbForm(n);
            CHECK(n.CVCount(0) * n.CVCount(1) <= 27);
        }
    CHECK(s.doc.undo());
    CHECK(s.doc.objects().empty());
}

TEST(paraboloid_vertex_first_open)
{
    SSession s;
    s.type({"Paraboloid", "Vertex", "Solid", "0,0,0", "0,0,1", "4"});
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(s.last());
    CHECK(b && b->IsValid() && !b->IsSolid() && b->m_F.Count() == 1);
    if (b) CHECK(near(b->BoundingBox().m_max.x, 4, 1e-6));
    // Options remembered for next time; back to the defaults.
    s.type({"Paraboloid"});
    CHECK(s.run.prompt().text.find("Vertex") != std::string::npos);
    s.type({"Vertex", "Solid", "0,0,1", "0,0,2", "4,0,4"});  // back to the defaults, which are remembered again
    CHECK(!s.run.active());
    CHECK(s.brep(s.last()) && s.brep(s.last())->IsSolid());
}

// 2. Two overlapping squares, Union: one face whose area is both less the overlap.
TEST(planar_boolean_union)
{
    SSession s;
    const dn::ObjectId a = s.doc.add(*square(0, 0, 10));
    const dn::ObjectId b = s.doc.add(*square(5, 5, 10));
    s.doc.setSelection({a, b});
    s.type({"PlanarBoolean", "Union"});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 1);
    const ON_Brep* r = s.brep(s.last());
    CHECK(r && r->IsValid() && r->m_F.Count() == 1);
    if (r) CHECK(near(area(*r), 175, 1e-6));
    // One undo step brings both squares back.
    CHECK(s.doc.undo());
    CHECK(s.doc.objects().size() == 2);
}

// 3. Difference (the first less the second) and Intersection, also from closed curves.
TEST(planar_boolean_difference_intersection)
{
    for (int op = 0; op < 2; ++op) {
        SSession s;
        const dn::ObjectId a = s.doc.add(*square(0, 0, 10));
        const dn::ObjectId b = s.doc.add(*square(5, 5, 10));
        s.doc.setSelection({a});
        s.doc.select(b);
        s.type({"PlanarBoolean", op == 0 ? "Difference" : "Intersection"});
        s.run.input(dn::Input::enter());
        CHECK(!s.run.active());
        const ON_Brep* r = s.brep(s.last());
        CHECK(r && r->IsValid());
        if (r) CHECK(near(area(*r), op == 0 ? 75 : 25, 1e-6));
    }
    // Closed curves: a square with a round hole cut out of it.
    SSession s;
    ON_Polyline pl;
    for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0), ON_3dPoint(0, 0, 0)})
        pl.Append(p);
    const dn::ObjectId sq = s.doc.add(ON_PolylineCurve(pl));
    const dn::ObjectId ci = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(ON_3dPoint(5, 5, 0), ON_3dVector::ZAxis), 2)));
    s.doc.setSelection({sq});
    s.doc.select(ci);
    s.type({"PlanarBoolean", "DeleteInput", "Difference"});
    s.run.input(dn::Input::enter());
    const ON_Brep* r = s.brep(s.last());
    CHECK(r && r->IsValid() && r->m_F.Count() == 1 && r->m_L.Count() == 2);
    if (r) CHECK(near(area(*r), 100 - ON_PI * 4, 1e-3));
    CHECK(s.doc.objects().size() == 3);  // DeleteInput=No kept the curves
    // DeleteInput back to Yes (remembered once the command runs).
    const dn::ObjectId a = s.doc.add(*square(20, 0, 10));
    const dn::ObjectId b = s.doc.add(*square(25, 5, 10));
    s.doc.setSelection({a, b});
    s.type({"PlanarBoolean", "DeleteInput", "Union"});
    s.run.input(dn::Input::enter());
    CHECK(s.doc.find(a) == nullptr && s.doc.find(b) == nullptr);
}

// Not in one plane: refused, saying how far off.
TEST(planar_boolean_not_coplanar)
{
    SSession s;
    const dn::ObjectId a = s.doc.add(*square(0, 0, 10));
    const dn::ObjectId b = s.doc.add(*square(5, 5, 10, 0.5));
    s.doc.setSelection({a, b});
    s.type({"PlanarBoolean"});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 2);
    CHECK(s.said.find("not in one plane") != std::string::npos);
    CHECK(s.said.find("0.5") != std::string::npos);
}

// 4. A cylinder's seam turned 90°: the same shape, the seam at the new place.
TEST(srf_seam_cylinder_quarter_turn)
{
    SSession s;
    const dn::ObjectId id = s.doc.add(*cylinderSurface(5, 10));
    const int dir = dn::closedDirection(*s.brep(id));
    CHECK(dir == 0 || dir == 1);
    s.doc.setSelection({id});
    s.type({"SrfSeam"});
    CHECK(s.run.active());
    s.run.input(dn::Input::picked(ON_3dPoint(0, 5, 5)));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsValid() && b->m_F.Count() == 1);
    if (!b) return;
    const ON_Surface* srf = b->m_F[0].SurfaceOf();
    const int d = dn::closedDirection(*b);
    CHECK(d == dir);
    // The seam: the isocurve at the start of the closed direction runs up at (0, 5).
    for (int k = 0; k <= 4; ++k) {
        double uv[2];
        uv[d] = srf->Domain(d).Min();
        uv[1 - d] = srf->Domain(1 - d).ParameterAt(k / 4.0);
        const ON_3dPoint p = srf->PointAt(uv[0], uv[1]);
        CHECK(near(p.x, 0, 1e-6) && near(p.y, 5, 1e-6));
    }
    // The shape: every point 5 from the axis, heights 0 to 10.
    double worst = 0;
    for (int i = 0; i <= 12; ++i)
        for (int j = 0; j <= 4; ++j) {
            const ON_3dPoint p = srf->PointAt(srf->Domain(0).ParameterAt(i / 12.0), srf->Domain(1).ParameterAt(j / 4.0));
            worst = std::max(worst, std::abs(std::hypot(p.x, p.y) - 5));
        }
    CHECK(worst < 1e-9);
    CHECK(near(b->BoundingBox().m_max.z, 10, 1e-9));
    CHECK(near(area(*b), 2 * ON_PI * 5 * 10, 1e-4));
    // One undo step.
    CHECK(s.doc.undo());
    CHECK(s.brep(id)->m_F[0].SurfaceOf()->PointAt(s.brep(id)->m_F[0].SurfaceOf()->Domain(0).Min(),
                                                   s.brep(id)->m_F[0].SurfaceOf()->Domain(1).Min()).x > 4);
}

TEST(srf_seam_refuses_open)
{
    SSession s;
    const dn::ObjectId id = s.doc.add(*flatPlane(10));
    s.doc.setSelection({id});
    s.type({"SrfSeam"});
    CHECK(s.said.find("not closed") != std::string::npos);
    s.run.input(dn::Input::escape());
}

// 5. The middle section rebuilt: the sides' control points do not move, the shape outside is the same, and it is
// tangent-continuous (here even C1) where the section meets them.
TEST(split_refit_surface_middle)
{
    SSession s;
    auto orig = wavy();
    const dn::ObjectId id = s.doc.add(*orig);
    s.doc.setSelection({id});
    s.type({"SplitRefitSurface"});
    const ON_Surface* os = orig->m_F[0].SurfaceOf();
    const ON_Interval du = os->Domain(0), dv = os->Domain(1);
    const double ua = du.ParameterAt(0.35), ub = du.ParameterAt(0.65);
    s.run.input(dn::Input::picked(os->PointAt(ua, dv.Mid())));
    // The same isocurve again (as when a snap pulls both clicks to one midpoint): refused, still asking.
    s.run.input(dn::Input::picked(os->PointAt(ua, dv.ParameterAt(0.2))));
    CHECK(s.run.prompt().text.find("section ends") != std::string::npos);
    CHECK(s.said.find("isocurve where the section starts") != std::string::npos);
    s.run.input(dn::Input::picked(os->PointAt(ub, dv.Mid())));
    CHECK(s.run.prompt().text.find("Enter to rebuild") != std::string::npos);
    s.type({"PointCount", "5"});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsValid());
    if (!b) return;
    ON_NurbsSurface before, after;
    os->GetNurbForm(before);
    b->m_F[0].SurfaceOf()->GetNurbForm(after);
    CHECK(after.Domain(0) == before.Domain(0));
    // The first and last two columns of control points stay where they were.
    for (int j = 0; j < 5; ++j)
        for (int i : {0, 1}) {
            ON_3dPoint p0, p1, q0, q1;
            before.GetCV(i, j, p0), after.GetCV(i, j, p1);
            before.GetCV(before.CVCount(0) - 1 - i, j, q0), after.GetCV(after.CVCount(0) - 1 - i, j, q1);
            CHECK(p0.DistanceTo(p1) < 1e-9 && q0.DistanceTo(q1) < 1e-9);
        }
    // Outside the section the surface is unchanged.
    double worst = 0;
    for (double nu : {0.0, 0.1, 0.2, 0.3, 0.34, 0.66, 0.7, 0.8, 0.9, 1.0})
        for (double nv : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            const double u = du.ParameterAt(nu), v = dv.ParameterAt(nv);
            worst = std::max(worst, before.PointAt(u, v).DistanceTo(after.PointAt(u, v)));
        }
    CHECK(worst < 1e-9);
    // Where they meet: the same tangent from both sides.
    for (double t : {ua, ub})
        for (double nv : {0.1, 0.5, 0.9}) {
            const double v = dv.ParameterAt(nv);
            double dl[9], dr[9];  // point, d/du, d/dv
            after.Evaluate(t, v, 1, 3, dl, -1);
            after.Evaluate(t, v, 1, 3, dr, 1);
            const ON_3dVector l(dl[3], dl[4], dl[5]), r(dr[3], dr[4], dr[5]);
            CHECK(l.Length() > 0 && (l - r).Length() < 1e-6 * l.Length());
        }
    CHECK(s.said.find("G1") != std::string::npos);
}

// G0 asks for fewer points; too few points for G2 is refused.
TEST(split_refit_surface_continuity_options)
{
    auto orig = wavy();
    dn::SplitRefitOptions o;
    o.pointCount = 5;
    o.continuity = 2;
    auto r = dn::splitRefitSurface(*orig, 2.0, 4.0, o, 0.001);
    CHECK(!r.brep && r.why.find("at least 6") != std::string::npos);
    o.pointCount = 6;
    r = dn::splitRefitSurface(*orig, 2.0, 4.0, o, 0.001);
    CHECK(r.brep && r.brep->IsValid());
    o.continuity = 0;
    o.pointCount = 2;
    o.degree = 1;  // lower than the surface's: kept at its degree 3, so 4 points at least
    r = dn::splitRefitSurface(*orig, 2.0, 4.0, o, 0.001);
    CHECK(!r.brep);
    o.pointCount = 4;
    r = dn::splitRefitSurface(*orig, 2.0, 4.0, o, 0.001);
    CHECK(r.brep && r.brep->IsValid());
}

// 6. A flat surface's edge lifted 30°: the tangent across that edge is at 30° to the plane, the far edge unmoved.
TEST(set_surface_tangent_thirty_degrees)
{
    SSession s;
    const dn::ObjectId id = s.doc.add(*flatPlane(10));
    const ON_Brep* b0 = s.brep(id);
    int edge = -1;
    for (int i = 0; i < b0->m_E.Count(); ++i) {
        const ON_3dPoint m = b0->m_E[i].PointAt(b0->m_E[i].Domain().Mid());
        if (near(m.x, 10, 1e-9)) edge = i;
    }
    CHECK(edge >= 0);
    s.type({"SetSurfaceTangent"});
    s.run.input(dn::Input::pickedEdge(id, edge, ON_3dPoint(10, 5, 0)));
    s.type({"30"});
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsValid());
    if (!b) return;
    dn::SurfaceSide side;
    CHECK(dn::edgeSide(*b, edge, side));
    const ON_Surface* srf = b->m_F[0].SurfaceOf();
    for (double t : {0.0, 0.3, 0.5, 1.0}) {
        double uv[2];
        uv[side.dir] = side.end ? srf->Domain(side.dir).Max() : srf->Domain(side.dir).Min();
        uv[1 - side.dir] = srf->Domain(1 - side.dir).ParameterAt(t);
        ON_3dPoint p;
        ON_3dVector su, sv;
        srf->Ev1Der(uv[0], uv[1], p, su, sv);
        ON_3dVector d = side.dir == 0 ? su : sv;
        d.Unitize();
        CHECK(near(std::asin(std::abs(d.z)) * 180 / ON_PI, 30, 1e-6));
        CHECK(near(p.x, 10, 1e-9) && near(p.z, 0, 1e-9));  // the edge itself stays
    }
    // The far edge and its tangent stay flat.
    const ON_3dPoint far = srf->PointAt(srf->Domain(0).Min(), srf->Domain(1).Mid());
    CHECK(near(far.z, 0, 1e-12));
    CHECK(s.said.find("raised to 3") != std::string::npos);
    CHECK(s.doc.undo());
    CHECK(near(s.brep(id)->BoundingBox().m_max.z, 0, 1e-12));
}

// The direction given by two points.
TEST(set_surface_tangent_by_points)
{
    SSession s;
    const dn::ObjectId id = s.doc.add(*flatPlane(10));
    const ON_Brep* b0 = s.brep(id);
    int edge = -1;
    for (int i = 0; i < b0->m_E.Count(); ++i)
        if (near(b0->m_E[i].PointAt(b0->m_E[i].Domain().Mid()).y, 0, 1e-9)) edge = i;
    s.type({"SetSurfaceTangent"});
    s.run.input(dn::Input::pickedEdge(id, edge, ON_3dPoint(5, 0, 0)));
    s.type({"0,0,0", "0,-1,-1"});
    CHECK(!s.run.active());
    dn::SurfaceSide side;
    CHECK(dn::edgeSide(*s.brep(id), edge, side));
    const ON_3dVector t = dn::outwardTangent(*s.brep(id), side);
    CHECK(near(t.y, -std::sqrt(0.5), 1e-9) && near(t.z, -std::sqrt(0.5), 1e-9));
}

// 7. A cylinder unrolled by u and v: a rectangle as long as the circumference and as wide as the height, flat, beside it.
TEST(unroll_srf_uv_cylinder)
{
    SSession s;
    const dn::ObjectId id = s.doc.add(*cylinderSurface(5, 10));
    // A ruling on the cylinder and a dot, carried along.
    const dn::ObjectId line = s.doc.add(ON_LineCurve(ON_3dPoint(5, 0, 0), ON_3dPoint(5, 0, 10)));
    ON_TextDot dot;
    dot.SetPrimaryText(L"A");
    dot.SetCenterPoint(ON_3dPoint(0, 5, 5));
    s.doc.add(dot);
    s.doc.setSelection({id});
    s.type({"UnrollSrfUV"});
    CHECK(s.run.active());
    s.doc.setSelection({line, s.last()});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const ON_Brep* flat = nullptr;
    for (const auto& o : s.doc.objects())
        if (o.id != id)
            if (const auto* b = ON_Brep::Cast(o.geometry.get())) flat = b;
    CHECK(flat && flat->IsValid());
    if (!flat) return;
    const ON_BoundingBox box = flat->BoundingBox();
    double w = box.m_max.x - box.m_min.x, h = box.m_max.y - box.m_min.y;
    if (w < h) std::swap(w, h);
    CHECK(near(w, 2 * ON_PI * 5, 1e-6));
    CHECK(near(h, 10, 1e-6));
    CHECK(near(box.m_min.z, 0, 1e-9) && near(box.m_max.z, 0, 1e-9));
    CHECK(box.m_min.x > 5);  // beside the cylinder
    CHECK(near(area(*flat), 2 * ON_PI * 5 * 10, 1e-3));
    // The ruling became a straight line across the rectangle, the dot a dot on it.
    int lines = 0, dots = 0;
    for (const auto& o : s.doc.objects()) {
        if (o.id == line) continue;
        if (const auto* c = ON_LineCurve::Cast(o.geometry.get())) {
            if (c->PointAtStart().x > 5) {
                ++lines;
                CHECK(near(c->m_line.Length(), 10, 1e-4));
            }
        }
        if (const auto* d = ON_TextDot::Cast(o.geometry.get()))
            if (d->CenterPoint().x > 5) {
                ++dots;
                CHECK(near(d->CenterPoint().z, 0, 1e-9));
            }
    }
    CHECK(lines == 1 && dots == 1);
    CHECK(s.said.find("2 objects carried") != std::string::npos);
}
