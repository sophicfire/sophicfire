// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// AddGuide, RemoveGuide, CreateUVCrv, ApplyCrv, ApplyMesh, ApplyMeshUVN, MoveExtractedIsocurve, HandleCurve,
// PtOffSelected, ExtractLineTypeSegments (docs/commands/curve_guides_uv.md, section 5).
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveGuidesUV.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Snap.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    template <class T> std::vector<const T*> made() const
    {
        std::vector<const T*> out;
        for (dn::ObjectId id : doc.selected())
            if (const auto* d = T::Cast(doc.find(id)->geometry.get())) out.push_back(d);
        return out;
    }
};

// A flat rectangle whose (u, v) are its x and y.
std::unique_ptr<ON_Brep> flatSurface(double w, double h)
{
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(0, w), true);
    ps->SetExtents(1, ON_Interval(0, h), true);
    ON_Surface* s = ps;
    auto b = std::make_unique<ON_Brep>();
    b->Create(s);
    return b;
}

// Top view, 10 pixels a unit.
dn::Projector top() { return [](const ON_3dPoint& p) { return ON_2dPoint(10 * p.x, -10 * p.y); }; }
ON_2dPoint at(double x, double y) { return ON_2dPoint(10 * x, -10 * y); }

double distanceToEdges(const ON_Brep& b, const ON_3dPoint& p)
{
    double best = ON_DBL_MAX;
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const double t = dn::closestParameter(b.m_E[i], p);
        best = std::min(best, b.m_E[i].PointAt(t).DistanceTo(p));
    }
    return best;
}
}  // namespace

// Row 1: a guide from (0,0) towards (1,1) and a line x = 10: Int at (10,10); Near on the guide; no End or Mid on it.
TEST(curve_guides_snaps)
{
    Session s;
    s.run.typed("AddGuide");
    s.run.input(dn::Input::picked(P(0, 0)));
    s.run.input(dn::Input::picked(P(1, 1)));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(s.doc.guides().size() == 1);
    s.doc.add(ON_LineCurve(P(10, -5), P(10, 50)));
    dn::SnapSettings set;
    set.on = {dn::SnapKind::End, dn::SnapKind::Mid, dn::SnapKind::Int, dn::SnapKind::Near, dn::SnapKind::Perp};
    auto r = dn::findSnap(s.doc, top(), at(10.2, 10.1), set);
    CHECK(r.kind == dn::SnapKind::Int);
    CHECK(r.point.DistanceTo(P(10, 10)) < 1e-6);
    r = dn::findSnap(s.doc, top(), at(30.1, 29.9), set);
    CHECK(r.kind == dn::SnapKind::Near);
    CHECK(std::abs(r.point.x - r.point.y) < 1e-6);
    // At the guide's own start point: a Near, not an End.
    r = dn::findSnap(s.doc, top(), at(0, 0), set);
    CHECK(r.kind == dn::SnapKind::Near);
    // Perp from a point onto the guide.
    r = dn::findSnap(s.doc, top(), at(20, 20), set, P(40, 0));
    CHECK(r.kind == dn::SnapKind::Perp);
    CHECK(r.point.DistanceTo(P(20, 20)) < 1e-6);
}

// Row 2: guides are kept in the file.
TEST(curve_guides_file)
{
    dn::Document doc;
    doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    doc.setGuides({ON_Line(P(1, 2, 3), P(2, 2, 3)), ON_Line(P(0, 0), P(0, 0, 5))});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_guides.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    std::filesystem::remove(path);
    CHECK(back.guides().size() == 2);
    if (back.guides().size() == 2) {
        CHECK(back.guides()[0].from.DistanceTo(P(1, 2, 3)) < 1e-12);
        ON_3dVector d = back.guides()[1].to - back.guides()[1].from;
        CHECK(d.Unitize() && std::abs(d.z - 1) < 1e-12);
    }
    CHECK(dn::readGuides("1,2;x").empty());
}

// Row 3: RemoveGuide takes the one clicked on; All takes them all.
TEST(curve_guides_remove)
{
    Session s;
    s.doc.setGuides({ON_Line(P(0, 0), P(1, 0)), ON_Line(P(0, 5), P(1, 5)), ON_Line(P(0, 9), P(0, 10))});
    s.run.typed("RemoveGuide");
    s.run.input(dn::Input::picked(P(30, 5.2)));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(s.doc.guides().size() == 2);
    CHECK(std::abs(s.doc.guides()[0].from.y) < 1e-12 && std::abs(s.doc.guides()[1].from.x) < 1e-12);
    s.run.typed("RemoveGuide");
    s.run.input(dn::Input::typed("All"));
    CHECK(!s.run.active());
    CHECK(s.doc.guides().empty());
}

// Rows 4 and 5: a planar surface with a hole: CreateUVCrv gives the outline and the loops, closed, at z = 0; applied
// back with ApplyCrv they lie on the surface's edges.
TEST(curve_create_uv_and_apply_back)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    ON_Polyline outer;
    for (const ON_3dPoint& p : {P(0, 0), P(30, 0), P(30, 20), P(0, 20), P(0, 0)}) outer.Append(p);
    ON_PolylineCurve oc(outer);
    ON_ArcCurve hole(ON_Circle(P(15, 10), 4));
    auto ps = dn::planarSurfaces({&oc, &hole}, ON_3dVector::ZAxis, tol);
    CHECK(ps.breps.size() == 1);
    if (ps.breps.size() != 1) return;
    const ON_Brep brep = *ps.breps[0];
    const auto id = s.doc.add(brep);
    s.doc.select(id);
    s.run.typed("CreateUVCrv");
    CHECK(!s.run.active());
    auto uv = s.made<ON_Curve>();
    CHECK(uv.size() == 2);  // the outline and the hole (the outer loop runs round the rectangle itself: left out)
    for (const auto* c : uv) {
        CHECK(c->IsClosed());
        CHECK(std::abs(c->PointAtStart().z) < 1e-12 && std::abs(c->PointAt(c->Domain().Mid()).z) < 1e-12);
    }
    // Round trip: every loop but the outline back onto the surface lies on its edges.
    const std::vector<dn::ObjectId> all = s.doc.selected();
    std::vector<dn::ObjectId> loops(all.begin() + 1, all.end());
    s.doc.setSelection(loops);
    s.run.typed("ApplyCrv");
    s.run.input(dn::Input::pickedFace(id, 0, P(1, 1)));
    CHECK(!s.run.active());
    auto back = s.made<ON_Curve>();
    CHECK(back.size() == loops.size());
    for (const auto* c : back)
        for (int i = 0; i <= 40; ++i) CHECK(distanceToEdges(brep, c->PointAt(c->Domain().ParameterAt(i / 40.0))) < 10 * tol);
}

// Row 6: a line reaching outside the parameters: only its inside, ending on the rectangle's sides.
TEST(curve_apply_crv_clipped)
{
    Session s;
    auto b = flatSurface(20, 10);
    const auto srf = s.doc.add(*b);
    const auto line = s.doc.add(ON_LineCurve(P(-50, 5), P(50, 5)));
    s.doc.select(line);
    s.run.typed("ApplyCrv");
    s.run.input(dn::Input::pickedFace(srf, 0, P(3, 3)));
    CHECK(!s.run.active());
    auto out = s.made<ON_Curve>();
    CHECK(out.size() == 1);
    if (out.size() == 1) {
        const ON_3dPoint a = out[0]->PointAtStart(), e = out[0]->PointAtEnd();
        CHECK(std::abs(std::min(a.x, e.x)) < 1e-6 && std::abs(std::max(a.x, e.x) - 20) < 1e-6);
        CHECK(std::abs(a.y - 5) < 1e-6);
    }
    CHECK(s.said.find("inside") != std::string::npos);

    // Entirely outside: nothing, and why.
    const auto far = s.doc.add(ON_LineCurve(P(100, 100), P(200, 100)));
    s.doc.setSelection({far});
    const size_t before = s.doc.objects().size();
    s.run.typed("ApplyCrv");
    s.run.input(dn::Input::pickedFace(srf, 0, P(3, 3)));
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == before);
    CHECK(s.said.find("outside the surface's parameters") != std::string::npos);
}

// Row 7: a flat mesh applied to a cylinder: every vertex on it.
TEST(mesh_apply_mesh_cylinder)
{
    Session s;
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 5), 10);
    auto* ns = new ON_NurbsSurface;
    CHECK(cyl.GetNurbForm(*ns));
    ON_Surface* surface = ns;
    ON_Brep b;
    b.Create(surface);
    const auto srf = s.doc.add(b);
    const ON_Interval U = ns->Domain(0), V = ns->Domain(1);
    ON_Mesh grid;
    const int n = 6;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) grid.SetVertex(j * (n + 1) + i, P(U.ParameterAt(0.8 * i / n), V.ParameterAt(double(j) / n), 3));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i;
            grid.SetQuad(j * n + i, a, a + 1, a + n + 2, a + n + 1);
        }
    // One face reaching outside the parameters: left out.
    const int extra = grid.VertexCount();
    grid.SetVertex(extra, P(U.Max() + 5, V.Min()));
    grid.SetTriangle(grid.FaceCount(), 0, 1, extra);
    CHECK(grid.IsValid());
    const auto mesh = s.doc.add(grid);
    s.doc.select(mesh);
    s.run.typed("ApplyMesh");
    s.run.input(dn::Input::pickedFace(srf, 0, P(5, 0, 1)));
    CHECK(!s.run.active());
    auto out = s.made<ON_Mesh>();
    CHECK(out.size() == 1);
    if (out.size() == 1) {
        CHECK(out[0]->FaceCount() == n * n);
        for (int i = 0; i < out[0]->VertexCount(); ++i) {
            const ON_3dPoint p = out[0]->Vertex(i);
            CHECK(std::abs(std::hypot(p.x, p.y) - 5) < 1e-5);
        }
    }
    CHECK(s.said.find("left out") != std::string::npos);
}

// Row 8: ApplyMeshUVN: the mesh's box over the whole surface, z along the normal; Height=No: on the surface.
TEST(mesh_apply_mesh_uvn_height)
{
    Session s;
    auto b = flatSurface(40, 20);
    const auto srf = s.doc.add(*b);
    ON_Mesh m;
    m.SetVertex(0, P(100, 100, 2));
    m.SetVertex(1, P(104, 100, 2));
    m.SetVertex(2, P(104, 102, 2));
    m.SetVertex(3, P(100, 102, 2));
    m.SetQuad(0, 0, 1, 2, 3);
    const auto mesh = s.doc.add(m);
    s.doc.select(mesh);
    s.run.typed("ApplyMeshUVN");
    s.run.input(dn::Input::pickedFace(srf, 0, P(1, 1)));
    CHECK(!s.run.active());
    auto out = s.made<ON_Mesh>();
    CHECK(out.size() == 1);
    if (out.size() == 1) {
        ON_BoundingBox box = out[0]->BoundingBox();
        CHECK(box.m_min.DistanceTo(P(0, 0, 2)) < 1e-5 && box.m_max.DistanceTo(P(40, 20, 2)) < 1e-5);
    }
    s.doc.setSelection({mesh});
    s.run.typed("ApplyMeshUVN");
    s.run.input(dn::Input::typed("Height=No"));
    s.run.input(dn::Input::pickedFace(srf, 0, P(1, 1)));
    CHECK(!s.run.active());
    out = s.made<ON_Mesh>();
    CHECK(out.size() == 1);
    if (out.size() == 1) CHECK(std::abs(out[0]->BoundingBox().m_max.z) < 1e-9);
}

// Row 9: an extracted isocurve moved: the same object, now the isocurve at the place clicked.
TEST(curve_move_extracted_isocurve)
{
    Session s;
    auto b = flatSurface(20, 10);
    const auto srf = s.doc.add(*b);
    const ON_Brep* brep = ON_Brep::Cast(s.doc.find(srf)->geometry.get());
    auto iso = dn::isoCurves(brep->m_F[0], dn::IsoLine{0, 4});  // u = 4: along v
    CHECK(iso.size() == 1);
    const auto curve = s.doc.add(*iso[0]);
    const auto src = dn::findIsoSource(s.doc, *iso[0], 0.01);
    CHECK(src && src->object == srf && src->line.dir == 0 && std::abs(src->line.value - 4) < 1e-6);
    s.doc.select(curve);
    s.run.typed("MoveExtractedIsocurve");
    s.run.input(dn::Input::picked(P(13, 7)));
    CHECK(!s.run.active());
    const auto* moved = ON_Curve::Cast(s.doc.find(curve)->geometry.get());
    CHECK(moved != nullptr);
    if (moved) {
        CHECK(std::abs(moved->PointAtStart().x - 13) < 1e-6 && std::abs(moved->PointAtEnd().x - 13) < 1e-6);
        CHECK(std::abs(moved->PointAtStart().y - moved->PointAtEnd().y) > 9.99);
    }
    // A curve that is no isocurve.
    const auto other = s.doc.add(ON_LineCurve(P(1, 1), P(5, 7)));
    s.doc.setSelection({other});
    s.run.typed("MoveExtractedIsocurve");
    CHECK(s.said.find("not an isocurve") != std::string::npos);
    s.run.input(dn::Input::escape());
}

// Row 10: three anchors with handles: a cubic through them, tangent at the middle one.
TEST(curve_handle_curve_draw)
{
    Session s;
    s.run.typed("HandleCurve");
    s.run.input(dn::Input::picked(P(0, 0)));
    s.run.input(dn::Input::enter());  // sharp
    s.run.input(dn::Input::picked(P(10, 5)));
    s.run.input(dn::Input::picked(P(13, 5)));  // handle along +x
    s.run.input(dn::Input::picked(P(20, 0)));
    s.run.input(dn::Input::picked(P(22, -3)));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    auto out = s.made<ON_Curve>();
    CHECK(out.size() == 1);
    if (out.size() != 1) return;
    ON_NurbsCurve nc;
    CHECK(out[0]->GetNurbForm(nc));
    CHECK(nc.Degree() == 3 && dn::isBezierSpans(nc));
    const auto anchors = dn::anchorsOf(nc);
    CHECK(anchors.size() == 3);
    CHECK(nc.PointAtStart().DistanceTo(P(0, 0)) < 1e-9 && nc.PointAtEnd().DistanceTo(P(20, 0)) < 1e-9);
    const double k = nc.Knot(3);
    CHECK(nc.PointAt(k).DistanceTo(P(10, 5)) < 1e-9);
    ON_3dVector before = nc.DerivativeAt(k - 1e-7), after = nc.DerivativeAt(k + 1e-7);
    before.Unitize(), after.Unitize();
    CHECK(before * after > 1 - 1e-6);
    CHECK(std::abs(after.y) < 1e-4);  // along the handle
}

// Row 11: a handle changed on an ordinary curve: both handles in line, the curve still through the anchor.
TEST(curve_handle_curve_edit)
{
    Session s;
    ON_3dPoint pts[] = {P(0, 0), P(5, 8), P(10, -2), P(15, 6), P(20, 0)};
    ON_NurbsCurve c(3, false, 4, 5);
    for (int i = 0; i < 5; ++i) c.SetCV(i, pts[i]);
    c.MakeClampedUniformKnotVector();
    const auto id = s.doc.add(c);
    s.doc.select(id);
    s.run.typed("HandleCurve");
    CHECK(s.run.active());
    const auto* before = ON_Curve::Cast(s.doc.find(id)->geometry.get());
    auto spans = dn::bezierSpans(*before);
    CHECK(spans && dn::anchorsOf(*spans).size() == 3);
    if (!spans) return;
    const ON_3dPoint mid = dn::anchorsOf(*spans)[1];
    s.run.input(dn::Input::picked(mid + ON_3dVector(0.1, 0.1, 0)));  // the middle anchor
    s.run.input(dn::Input::picked(mid + ON_3dVector(0, 4, 0)));      // its handle straight up
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const auto* after = ON_Curve::Cast(s.doc.find(id)->geometry.get());
    ON_NurbsCurve nc;
    CHECK(after->GetNurbForm(nc) && dn::isBezierSpans(nc));
    ON_3dPoint in, a, out;
    nc.GetCV(2, in), nc.GetCV(3, a), nc.GetCV(4, out);
    CHECK(a.DistanceTo(mid) < 1e-9);
    CHECK(out.DistanceTo(mid + ON_3dVector(0, 4, 0)) < 1e-9);
    CHECK(std::abs(in.x - mid.x) < 1e-9 && in.y < mid.y);  // the other handle in line, below
    // A circle (rational) is refused, with the reason.
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(50, 0), 3)));
    s.doc.setSelection({circle});
    s.run.typed("HandleCurve");
    CHECK(s.said.find("Rebuild") != std::string::npos);
    s.run.input(dn::Input::escape());
}

// Row 12: control points of two curves on; PtOffSelected with one selected turns off only that one.
TEST(curve_pt_off_selected)
{
    Session s;
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    const auto b = s.doc.add(ON_LineCurve(P(0, 1), P(1, 1)));
    s.doc.setPointsOn(a, true);
    s.doc.setPointsOn(b, true);
    s.doc.setSelection({a});
    s.run.typed("PtOffSelected");
    CHECK(!s.run.active());
    CHECK(!s.doc.pointsOn(a) && s.doc.pointsOn(b));
    // A selected control point counts for its object.
    s.doc.clearSelection();
    s.doc.selectPoint(b, 0);
    s.run.typed("PtOffSelected");
    CHECK(!s.doc.pointsOn(b));
}

// Row 13: a line drawn Dashed: one curve per dash, each as long as the pattern says, Continuous.
TEST(curve_extract_line_type_segments)
{
    Session s;
    const auto line = s.doc.add(ON_LineCurve(P(0, 0), P(100, 0)));
    const int dashed = s.doc.linetypeIndex(L"Dashed");
    CHECK(dashed >= 0);
    s.doc.setObjectLinetype(line, dashed);
    const ON_Linetype lt = s.doc.linetypes()[size_t(dashed)];
    double dash = 0, period = 0;
    for (int i = 0; i < lt.SegmentCount(); ++i) {
        period += std::abs(lt.Segment(i).m_length);
        if (lt.Segment(i).m_seg_type == ON_LinetypeSegment::eSegType::stLine) dash += std::abs(lt.Segment(i).m_length);
    }
    CHECK(period > 0 && dash > 0);
    s.doc.select(line);
    s.run.typed("ExtractLineTypeSegments");
    CHECK(!s.run.active());
    auto out = s.made<ON_Curve>();
    const size_t expected = size_t(std::ceil(100 / period - 1e-9));  // a last dash cut short still counts
    CHECK(out.size() == expected);
    for (size_t i = 0; i + 1 < out.size(); ++i) {
        const double len = dn::arcLength(*out[i], out[i]->Domain().Min(), out[i]->Domain().Max());
        CHECK(std::abs(len - dash) < 1e-6);
    }
    for (dn::ObjectId id : s.doc.selected()) CHECK(s.doc.find(id)->linetype == s.doc.linetypeIndex(L"Continuous"));
    CHECK(s.doc.find(line) != nullptr);  // kept (DeleteInput=No)

    // A continuous curve: nothing to extract.
    const auto plain = s.doc.add(ON_LineCurve(P(0, 5), P(10, 5)));
    s.doc.setSelection({plain});
    s.run.typed("ExtractLineTypeSegments");
    CHECK(s.said.find("continuous lines") != std::string::npos);
}
