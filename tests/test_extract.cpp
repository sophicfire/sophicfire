// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExtractIsocurve, ExtractWireframe (docs/commands/extract_isocurve_wireframe.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/Picking.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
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
    const ON_Curve* curve(dn::ObjectId id) const { return ON_Curve::Cast(doc.find(id)->geometry.get()); }
    void click(dn::ObjectId id, int face, const ON_3dPoint& p) { run.input(dn::Input::pickedFace(id, face, p)); }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
    std::vector<const ON_Curve*> made() const
    {
        std::vector<const ON_Curve*> out;
        for (dn::ObjectId id : doc.selected()) out.push_back(curve(id));
        return out;
    }
};
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }
dn::ObjectId plane(Session& s, double w = 10, double h = 10)
{
    ON_PlaneSurface ps(ON_xy_plane);
    ps.SetExtents(0, ON_Interval(0, w), true);
    ps.SetExtents(1, ON_Interval(0, h), true);
    ON_Brep b;
    ON_Surface* srf = ps.DuplicateSurface();
    b.Create(srf);
    return s.doc.add(b);
}
double length(const ON_Curve& c)
{
    return dn::arcLength(c, c.Domain().Min(), c.Domain().Max());
}
// The face of a brep a point lies on.
int faceAt(const ON_Brep& b, const ON_3dPoint& p)
{
    for (int f = 0; f < b.m_F.Count(); ++f) {
        double u = 0, v = 0;
        if (dn::nearestOnSurface(*b.m_F[f].SurfaceOf(), p, u, v) < 1e-6) return f;
    }
    return -1;
}
}  // namespace

TEST(extractiso_1_2_plane_u_v_both)
{
    Session s;
    const auto id = plane(s);
    s.type({"ExtractIsocurve"});
    s.click(id, 0, P(3, 5));
    s.type({""});
    auto c = s.made();
    CHECK(c.size() == 1 && c[0]->PointAtStart().DistanceTo(P(0, 5)) + c[0]->PointAtEnd().DistanceTo(P(10, 5)) < 1e-6);
    s.type({"ExtractIsocurve", "V"});
    s.click(id, 0, P(3, 5));
    s.type({""});
    c = s.made();
    CHECK(c.size() == 1 && near(c[0]->PointAtStart().x, 3) && near(c[0]->PointAtEnd().x, 3) && near(length(*c[0]), 10));
    s.type({"ExtractIsocurve", "Both"});
    s.click(id, 0, P(3, 5));
    s.type({""});
    CHECK(s.made().size() == 2);
}

TEST(extractiso_3_cylinder)
{
    Session s;
    s.type({"Cylinder", "0,0,0", "5", "10"});
    const auto id = s.last();
    const int side = faceAt(*s.brep(id), P(5, 0, 4));
    CHECK(side >= 0);
    s.type({"ExtractIsocurve", "Both"});
    s.click(id, side, P(5, 0, 4));
    s.type({""});
    const auto c = s.made();
    CHECK(c.size() == 2);
    // One goes round (length 2 pi 5) at height 4, the other straight up (length 10) at x = 5.
    const ON_Curve* round = near(length(*c[0]), 10, 1e-6) ? c[1] : c[0];
    const ON_Curve* up = round == c[0] ? c[1] : c[0];
    CHECK(near(length(*round), 2 * ON_PI * 5, 1e-4) && near(length(*up), 10, 1e-6));
    bool onSurface = true;
    for (int i = 0; i <= 20; ++i) {
        const ON_3dPoint p = round->PointAt(round->Domain().ParameterAt(i / 20.0));
        onSurface = onSurface && near(std::hypot(p.x, p.y), 5, 1e-6) && near(p.z, 4, 1e-6);
    }
    CHECK(onSurface && near(up->PointAtStart().x, 5, 1e-6) && near(up->PointAtStart().y, 0, 1e-6));
}

TEST(extractiso_4_hole_gives_two_pieces)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,10", "Circle", "5,5", "2"});
    s.type({"SelAll", "PlanarSrf"});
    dn::ObjectId srf = 0;
    for (const auto& o : s.doc.objects())
        if (ON_Brep::Cast(o.geometry.get())) srf = o.id;
    CHECK(srf != 0);
    s.type({"ExtractIsocurve"});
    s.click(srf, 0, P(1, 5));
    s.type({""});
    const auto c = s.made();
    CHECK(c.size() == 2);
    double total = 0;
    bool outsideHole = true;
    for (const ON_Curve* k : c) {
        total += length(*k);
        for (int i = 0; i <= 10; ++i) outsideHole = outsideHole && k->PointAt(k->Domain().ParameterAt(i / 10.0)).DistanceTo(P(5, 5)) >= 2 - 1e-6;
    }
    CHECK(near(total, 6, 1e-4) && outsideHole);
}

TEST(extractiso_5_6_box_faces_several_clicks_undo)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.last();
    const int top = faceAt(*s.brep(box), P(5, 5, 10)), front = faceAt(*s.brep(box), P(5, 0, 5));
    const size_t before = s.doc.objects().size();
    s.type({"ExtractIsocurve", "Both"});
    s.click(box, top, P(2, 3, 10));
    s.click(box, front, P(4, 0, 6));
    s.click(box, top, P(7, 7, 10));
    s.type({""});
    const auto c = s.made();
    CHECK(c.size() == 6);
    int onTop = 0, onFront = 0;
    for (const ON_Curve* k : c) {
        const ON_3dPoint a = k->PointAtStart(), b = k->PointAtEnd();
        onTop += near(a.z, 10) && near(b.z, 10);
        onFront += near(a.y, 0) && near(b.y, 0);
    }
    CHECK(onTop == 4 && onFront == 2);
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == before);
}

TEST(extractiso_7_preview_and_toggle)
{
    Session s;
    const auto id = plane(s);
    s.type({"ExtractIsocurve"});
    CHECK(s.run.prompt().faceUnderCursor);
    s.run.setFaceUnderCursor(std::make_pair(std::uint64_t(id), 0));
    auto pv = s.run.preview(P(3, 5));
    CHECK(pv.curves.size() == 1 && near(pv.curves[0]->PointAtStart().y, 5) && near(pv.curves[0]->PointAtEnd().y, 5));
    s.type({"Toggle"});
    pv = s.run.preview(P(3, 5));
    CHECK(pv.curves.size() == 1 && near(pv.curves[0]->PointAtStart().x, 3) && near(pv.curves[0]->PointAtEnd().x, 3));
    s.run.setFaceUnderCursor(std::nullopt);
    CHECK(s.run.preview(P(3, 5)).curves.empty());
}

TEST(extractwire_8_9_10_box_sphere_curve_mesh)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    s.type({"SelAll", "ExtractWireframe"});
    CHECK(s.made().size() == 12);
    s.doc.clearSelection();
    s.type({"Sphere", "30,0,0", "5"});
    const auto ball = s.last();
    const size_t drawn = dn::wireCurves(*s.doc.find(ball)->geometry).size();
    s.doc.setSelection({ball});
    s.type({"ExtractWireframe"});
    CHECK(s.made().size() == drawn && drawn > 2);
    s.type({"Line", "0,20,0", "10,20,0"});
    const auto line = s.last();
    ON_Mesh mesh(1, 4, false, false);
    mesh.SetVertex(0, P(0, 30)), mesh.SetVertex(1, P(1, 30)), mesh.SetVertex(2, P(1, 31)), mesh.SetVertex(3, P(0, 31));
    mesh.SetQuad(0, 0, 1, 2, 3);
    const auto m = s.doc.add(mesh);
    s.doc.setSelection({line, m});
    s.said.clear();
    s.type({"ExtractWireframe"});
    const auto c = s.made();
    CHECK(c.size() == 1 && c[0]->PointAtStart().DistanceTo(P(0, 20)) < 1e-9 && s.saidText("Meshes are not taken"));
}

TEST(extract_11_escape_keeps_and_layer)
{
    Session s;
    const auto id = plane(s);
    dn::Layer layer;
    layer.name = "Lines";
    s.doc.addLayer(layer);
    s.doc.setCurrentLayer(int(s.doc.layers().size()) - 1);
    s.type({"ExtractIsocurve"});
    s.run.input(dn::Input::escape());  // nothing made: just ends
    CHECK(!s.run.active() && s.doc.objects().size() == 1);
    s.type({"ExtractIsocurve"});
    s.click(id, 0, P(3, 5));
    s.run.input(dn::Input::escape());  // keeps what was made
    CHECK(!s.run.active() && s.doc.objects().size() == 2 && s.doc.objects().back().layer == s.doc.currentLayer());
    s.doc.clearSelection();  // (what ExtractIsocurve made is selected: ExtractWireframe would take it at once)
    s.type({"ExtractWireframe"});
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().size() == 2);
}
