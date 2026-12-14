// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExtendSrf (docs/commands/extend_srf.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/ExtendSrf.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
const double kPi = 3.14159265358979323846;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
    // The edge whose two ends are nearest these.
    int edgeAt(dn::ObjectId id, const ON_3dPoint& a, const ON_3dPoint& b) const
    {
        const ON_Brep& br = *brep(id);
        for (int i = 0; i < br.m_E.Count(); ++i) {
            const ON_3dPoint s = br.m_E[i].PointAtStart(), e = br.m_E[i].PointAtEnd();
            if ((s.DistanceTo(a) < 1e-6 && e.DistanceTo(b) < 1e-6) || (s.DistanceTo(b) < 1e-6 && e.DistanceTo(a) < 1e-6)) return i;
        }
        return -1;
    }
    void extend(dn::ObjectId id, int edge, const char* distance)
    {
        type({"ExtendSrf"});
        run.input(dn::Input::pickedEdge(id, edge, ON_3dPoint::UnsetPoint));
        type({distance});
    }
};

std::unique_ptr<ON_Brep> gridSurface(int nu, int nv)
{
    auto* s = new ON_NurbsSurface(3, false, 4, 4, nu, nv);
    s->MakeClampedUniformKnotVector(0, 1.0);
    s->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) s->SetCV(i, j, P(i, j, 0.6 * std::sin(1.3 * i + 0.7 * j)));
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* made = s;
    b->Create(made);
    return b;
}
}  // namespace

TEST(extsrf_1_plane)
{
    Session s;
    s.type({"Plane", "0,0", "10,10"});
    const auto id = s.last();
    const int e = s.edgeAt(id, P(10, 0), P(10, 10));
    CHECK(e >= 0);
    s.extend(id, e, "5");
    const ON_Brep* b = s.brep(id);
    CHECK(!s.run.active() && b->IsValid() && b->IsSurface() && b->m_E.Count() == 4);
    CHECK(near(dn::brepArea(*b).value, 150) && b->m_F[0].IsPlanar(nullptr, 1e-9));
    CHECK(near(b->BoundingBox().m_max.x, 15));
    CHECK(s.doc.objects().size() == 1);
    s.type({"Undo"});
    CHECK(near(s.brep(id)->BoundingBox().m_max.x, 10));
    // The other end, too.
    const int w = s.edgeAt(id, P(0, 0), P(0, 10));
    s.extend(id, w, "2");
    CHECK(near(s.brep(id)->BoundingBox().m_min.x, -2));
}

TEST(extsrf_2_distance_by_point)
{
    Session s;
    s.type({"Plane", "0,0", "10,10"});
    const auto id = s.last();
    s.type({"ExtendSrf"});
    CHECK(s.run.prompt().pickEdges);
    s.run.input(dn::Input::pickedEdge(id, s.edgeAt(id, P(10, 0), P(10, 10)), ON_3dPoint::UnsetPoint));
    const dn::Preview pv = s.run.preview(P(13, 5));
    CHECK(pv.readout.find("3.00") != std::string::npos && pv.shapes.size() >= 4);
    s.run.input(dn::Input::picked(P(14, 5)));
    CHECK(near(s.brep(id)->BoundingBox().m_max.x, 14));
}

TEST(extsrf_3_free_form_keeps_its_shape)
{
    Session s;
    const auto id = s.doc.add(*gridSurface(8, 6));
    const ON_Brep before(*s.brep(id));
    const ON_3dPoint a = before.m_V[0].point;
    (void)a;
    const auto* old = ON_NurbsSurface::Cast(before.m_F[0].SurfaceOf());
    const int e = s.edgeAt(id, old->PointAt(old->Domain(0).Max(), old->Domain(1).Min()), old->PointAt(old->Domain(0).Max(), old->Domain(1).Max()));
    CHECK(e >= 0);
    const ON_3dPoint mid = dn::extendEdgeMiddle(before, e);
    s.extend(id, e, "3");
    const ON_Brep* b = s.brep(id);
    CHECK(b->IsValid() && b->IsSurface());
    const ON_BrepFace& f = b->m_F[0];
    bool same = true;
    for (double u = 0; u <= 1.0001; u += 0.125)
        for (double v = 0; v <= 1.0001; v += 0.125) {
            const double uu = old->Domain(0).ParameterAt(u), vv = old->Domain(1).ParameterAt(v);
            same = same && f.PointAt(uu, vv).DistanceTo(old->PointAt(uu, vv)) < 1e-9;
        }
    CHECK(same);
    // 3 along the surface from the edge's middle.
    const double c = old->Domain(1).Mid(), u0 = old->Domain(0).Max(), u1 = f.Domain(0).Max();
    double len = 0;
    ON_3dPoint last = mid;
    for (int i = 1; i <= 4000; ++i) {
        const ON_3dPoint q = f.PointAt(u0 + (u1 - u0) * i / 4000.0, c);
        len += last.DistanceTo(q);
        last = q;
    }
    CHECK(near(len, 3, 1e-4));
    const auto* n = ON_NurbsSurface::Cast(f.SurfaceOf());
    CHECK(n && n->CVCount(0) == 8 && n->CVCount(1) == 6);
}

TEST(extsrf_4_cylinder_along_its_axis)
{
    Session s;
    std::string why;
    auto side = dn::revolveCurve(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)), ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * kPi, 0.001, why);
    const auto id = s.doc.add(*side);
    int top = -1;
    const ON_Brep* b = s.brep(id);
    for (int i = 0; i < b->m_E.Count(); ++i)
        if (b->m_E[i].IsClosed() && near(b->m_E[i].PointAtStart().z, 10)) top = i;
    CHECK(top >= 0);
    s.extend(id, top, "4");
    b = s.brep(id);
    CHECK(b->IsValid() && b->IsSurface() && near(b->BoundingBox().m_max.z, 14, 1e-6));
    CHECK(near(dn::brepArea(*b).value, 2 * kPi * 5 * 14, 1e-4));
}

TEST(extsrf_5_partial_revolve_turns_further)
{
    Session s;
    std::string why;
    auto part = dn::revolveCurve(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)), ON_Line(P(0, 0, 0), P(0, 0, 1)), kPi / 2, 0.001, why);
    const auto id = s.doc.add(*part);
    const int e = s.edgeAt(id, P(0, 5, 0), P(0, 5, 10));
    CHECK(e >= 0);
    s.extend(id, e, "2");  // 2 along the arc
    const ON_Brep* b = s.brep(id);
    CHECK(b->IsValid() && near(dn::brepArea(*b).value, (2 * kPi * 5 / 4 + 2) * 10, 1e-4));
    // All the way round is refused and leaves it as it is.
    const double area = dn::brepArea(*b).value;
    const int e2 = [&] {
        for (int i = 0; i < b->m_E.Count(); ++i)
            if (!near(b->m_E[i].PointAtStart().z, b->m_E[i].PointAtEnd().z) && b->m_E[i].PointAtStart().x > 4.9) continue;
            else if (!near(b->m_E[i].PointAtStart().z, b->m_E[i].PointAtEnd().z)) return i;
        return -1;
    }();
    CHECK(e2 >= 0);
    s.said.clear();
    s.extend(id, e2, "100");
    CHECK(s.saidText("full circle") && near(dn::brepArea(*s.brep(id)).value, area, 1e-9));
}

TEST(extsrf_6_bad_distances)
{
    Session s;
    s.type({"Plane", "0,0", "10,10"});
    const auto id = s.last();
    s.type({"ExtendSrf"});
    s.run.input(dn::Input::pickedEdge(id, 0, ON_3dPoint::UnsetPoint));
    s.type({"0"});
    CHECK(s.run.active() && s.saidText("greater than zero"));
    s.said.clear();
    s.type({"-3"});
    CHECK(s.run.active() && s.saidText("greater than zero"));
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && near(s.brep(id)->BoundingBox().m_max.x, 10));
}

TEST(extsrf_7_8_refused_edges)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.last();
    s.type({"ExtendSrf"});
    s.run.input(dn::Input::pickedEdge(box, 0, ON_3dPoint::UnsetPoint));
    CHECK(s.run.active() && s.run.prompt().pickEdges && s.saidText("Explode"));
    s.run.input(dn::Input::escape());

    Session t;
    t.type({"Plane", "0,0", "20,20"});
    const auto plane = t.last();
    const auto circle = t.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(10, 10), ON_3dVector::ZAxis), 4)));
    t.doc.setSelection({plane});
    t.type({"Split"});
    t.doc.setSelection({circle});
    t.type({""});
    dn::ObjectId trimmed = 0;
    for (const auto& o : t.doc.objects())
        if (const auto* b = ON_Brep::Cast(o.geometry.get()); b && !b->IsSurface()) trimmed = o.id;
    CHECK(trimmed != 0);
    t.type({"ExtendSrf"});
    t.run.input(dn::Input::pickedEdge(trimmed, 0, ON_3dPoint::UnsetPoint));
    CHECK(t.saidText("Trimmed"));
    t.run.input(dn::Input::escape());

    // A seam, and nothing changes.
    Session u;
    std::string why;
    auto side = dn::revolveCurve(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)), ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * kPi, 0.001, why);
    const auto id = u.doc.add(*side);
    const ON_Brep* b = u.brep(id);
    int seam = -1;
    for (int i = 0; i < b->m_E.Count(); ++i)
        if (!b->m_E[i].IsClosed()) seam = i;
    CHECK(seam >= 0);
    u.type({"ExtendSrf"});
    u.run.input(dn::Input::pickedEdge(id, seam, ON_3dPoint::UnsetPoint));
    CHECK(u.saidText("seam") && u.run.active());
    u.run.input(dn::Input::escape());
}

TEST(extsrf_10_used_afterwards)
{
    Session s;
    s.type({"Plane", "0,0", "10,10"});
    const auto id = s.last();
    s.extend(id, s.edgeAt(id, P(10, 0), P(10, 10)), "5");
    s.extend(id, s.edgeAt(id, P(0, 10), P(15, 10)), "3");
    CHECK(near(dn::brepArea(*s.brep(id)).value, 15 * 13));
    const ON_Mesh m = dn::closedMesh(*s.brep(id), dn::meshQuality(*s.brep(id), 1));
    CHECK(m.FaceCount() == 2);
    CHECK(dn::controlPoints(*s.brep(id)).size() == 4);
}
