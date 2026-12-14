// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExtractPt, CrvStart, CrvEnd, ClosestPt (docs/commands/points_from_objects.md, section 5).
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/PointsFromObjects.h"
#include "core/commands/PointsFromObjectsCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_NurbsCurve sixPoints()
{
    const std::vector<ON_3dPoint> pts = {P(0, 0), P(5, 4), P(10, 2), P(15, 7), P(20, 3), P(25, 6)};
    ON_NurbsCurve n(3, false, 4, 6);
    ON_MakeClampedUniformKnotVector(4, 6, n.m_knot, 1.0);
    for (int i = 0; i < 6; ++i) n.SetCV(i, pts[size_t(i)]);
    return n;
}

std::vector<ON_3dPoint> pointObjects(const dn::Document& doc)
{
    std::vector<ON_3dPoint> out;
    for (const auto& o : doc.objects())
        if (const auto* p = ON_Point::Cast(o.geometry.get())) out.push_back(p->point);
    return out;
}

int countOf(const dn::Document& doc, bool lines)
{
    int n = 0;
    for (const auto& o : doc.objects())
        if (lines ? ON_LineCurve::Cast(o.geometry.get()) != nullptr : ON_Point::Cast(o.geometry.get()) != nullptr) ++n;
    return n;
}

void resetOptions()
{
    dn::ClosestPtCommand::rememberedCreatePoint() = true;
    dn::ClosestPtCommand::rememberedCreateLine() = false;
}

}  // namespace

TEST(points_from_objects_1_extract_all_control_points)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const ON_NurbsCurve c = sixPoints();
    const auto id = doc.add(c);
    doc.setSelection({id});
    run.typed("ExtractPt");
    const auto pts = pointObjects(doc);
    CHECK(pts.size() == 6);
    for (int i = 0; i < 6 && i < int(pts.size()); ++i) {
        ON_3dPoint cv;
        c.GetCV(i, cv);
        CHECK(pts[size_t(i)].DistanceTo(cv) < 1e-12);
    }
    // The new points are on the current layer and only they are selected.
    CHECK(doc.selected().size() == 6 && !doc.isSelected(id));
    for (const auto& o : doc.objects())
        if (ON_Point::Cast(o.geometry.get())) CHECK(o.layer == doc.currentLayer());
}

TEST(points_from_objects_2_only_selected_control_points)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const ON_NurbsCurve c = sixPoints();
    const auto id = doc.add(c);
    doc.setPointsOn(id, true);
    doc.selectPoint(id, 1);
    doc.selectPoint(id, 4);
    run.typed("ExtractPt");
    const auto pts = pointObjects(doc);
    CHECK(pts.size() == 2);
    ON_3dPoint a, b;
    c.GetCV(1, a);
    c.GetCV(4, b);
    CHECK(pts.size() == 2 && pts[0].DistanceTo(a) < 1e-12 && pts[1].DistanceTo(b) < 1e-12);
}

TEST(points_from_objects_1b_mesh_and_cloud)
{
    // A mesh gives each vertex place once; a point cloud its points.
    ON_Mesh m(2, 4, false, false);
    m.SetVertex(0, P(0, 0));
    m.SetVertex(1, P(1, 0));
    m.SetVertex(2, P(1, 1));
    m.SetVertex(3, P(1, 0));  // the same place as vertex 1 (split)
    m.SetTriangle(0, 0, 1, 2);
    m.SetTriangle(1, 0, 3, 2);
    CHECK(dn::extractablePoints(m).size() == 3);
    ON_PointCloud pc;
    pc.AppendPoint(P(1, 2, 3));
    pc.AppendPoint(P(4, 5, 6));
    CHECK(dn::extractablePoints(pc).size() == 2);
}

TEST(points_from_objects_3_curve_start_end)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const ON_NurbsCurve a = sixPoints();
    const ON_LineCurve b(P(0, 10), P(10, 20));
    ON_NurbsCurve circle;
    ON_Circle(ON_Plane(P(50, 0), ON_3dVector::ZAxis), 5).GetNurbForm(circle);
    const auto ia = doc.add(a), ib = doc.add(b), ic = doc.add(circle);
    for (bool end : {false, true}) {
        doc.setSelection({ia, ib, ic});
        const auto before = pointObjects(doc).size();
        run.typed(end ? "CrvEnd" : "CrvStart");
        const auto pts = pointObjects(doc);
        CHECK(pts.size() == before + 3);
        if (pts.size() != before + 3) continue;
        CHECK(pts[before].DistanceTo(end ? a.PointAtEnd() : a.PointAtStart()) < 1e-12);
        CHECK(pts[before + 1].DistanceTo(end ? P(10, 20) : P(0, 10)) < 1e-12);
        // The closed curve: one point, where it starts and ends.
        CHECK(pts[before + 2].DistanceTo(circle.PointAtStart()) < 1e-9);
        CHECK(doc.selected().size() == 3);
    }
}

TEST(points_from_objects_4_closest_on_sphere_and_line)
{
    resetOptions();
    dn::Document doc;
    dn::CommandRunner run(doc);
    const ON_Sphere sphere(P(0, 0, 0), 5);
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(sphere));
    CHECK(ball != nullptr);
    const auto is = doc.add(*ball);
    const auto il = doc.add(ON_LineCurve(P(-20, 30), P(20, 30)));
    doc.setSelection({is, il});
    run.typed("ClosestPt");
    CHECK(run.promptLine().find("CreatePoint=Yes") != std::string::npos);
    CHECK(run.promptLine().find("CreateLine=No") != std::string::npos);
    const ON_3dPoint base(12, 9, 4);
    run.input(dn::Input::picked(base));
    const auto pts = pointObjects(doc);
    CHECK(pts.size() == 2 && countOf(doc, true) == 1);  // only the original line
    if (pts.size() == 2) {
        // On the sphere: a radius from its centre, toward the base point.
        CHECK(std::fabs(pts[0].DistanceTo(sphere.Center()) - 5) < 1e-6);
        ON_3dVector dir = base - sphere.Center();
        dir.Unitize();
        CHECK(pts[0].DistanceTo(sphere.Center() + 5 * dir) < 1e-6);
        // On the line: the foot of the perpendicular.
        CHECK(pts[1].DistanceTo(P(12, 30)) < 1e-9);
    }
}

TEST(points_from_objects_4b_closest_on_mesh_cloud_point)
{
    ON_Mesh m(1, 4, false, false);
    m.SetVertex(0, P(0, 0));
    m.SetVertex(1, P(10, 0));
    m.SetVertex(2, P(10, 10));
    m.SetVertex(3, P(0, 10));
    m.SetQuad(0, 0, 1, 2, 3);
    ON_3dPoint q;
    CHECK(dn::closestPointOn(m, P(3, 4, 7), q) && q.DistanceTo(P(3, 4)) < 1e-12);
    CHECK(dn::closestPointOn(m, P(15, 4, 2), q) && q.DistanceTo(P(10, 4)) < 1e-12);
    ON_PointCloud pc;
    pc.AppendPoint(P(1, 1, 1));
    pc.AppendPoint(P(9, 9, 9));
    CHECK(dn::closestPointOn(pc, P(8, 8, 8), q) && q.DistanceTo(P(9, 9, 9)) < 1e-12);
    CHECK(dn::closestPointOn(ON_Point(P(2, 3, 4)), P(0, 0, 0), q) && q.DistanceTo(P(2, 3, 4)) < 1e-12);
}

TEST(points_from_objects_5_create_line_remembered)
{
    resetOptions();
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 5)));
    const auto is = doc.add(*ball);
    const auto il = doc.add(ON_LineCurve(P(-20, 30), P(20, 30)));
    doc.setSelection({is, il});
    run.typed("ClosestPt");
    run.typed("CreateLine");
    CHECK(run.promptLine().find("CreateLine=Yes") != std::string::npos);
    run.input(dn::Input::picked(P(12, 9, 4)));
    CHECK(countOf(doc, false) == 2);
    CHECK(countOf(doc, true) == 3);  // the original line and two more
    CHECK(doc.selected().size() == 4);
    // Remembered for the next run.
    doc.setSelection({is});
    run.typed("ClosestPt");
    CHECK(run.promptLine().find("CreateLine=Yes") != std::string::npos);
    run.input(dn::Input::escape());
    resetOptions();
}

TEST(points_from_objects_6_undo_and_escape)
{
    resetOptions();
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(sixPoints());
    const std::size_t start = doc.objects().size();
    doc.setSelection({id});
    run.typed("ExtractPt");
    CHECK(doc.objects().size() == start + 6);
    run.typed("Undo");
    CHECK(doc.objects().size() == start);

    // ClosestPt with lines: one undo takes points and lines away.
    doc.setSelection({id});
    run.typed("ClosestPt");
    run.typed("CreateLine");
    run.input(dn::Input::picked(P(10, -10)));
    CHECK(doc.objects().size() == start + 2);
    run.typed("Undo");
    CHECK(doc.objects().size() == start);
    resetOptions();

    // Escape: nothing made, the option change not kept.
    doc.setSelection({id});
    run.typed("ClosestPt");
    run.typed("CreateLine");
    run.input(dn::Input::escape());
    CHECK(doc.objects().size() == start);
    CHECK(!dn::ClosestPtCommand::rememberedCreateLine());

    // Nothing selected: the commands ask, and Esc leaves the document alone.
    doc.clearSelection();
    for (const char* cmd : {"ExtractPt", "CrvStart", "CrvEnd", "ClosestPt"}) {
        run.typed(cmd);
        CHECK(run.active());
        run.input(dn::Input::escape());
        CHECK(doc.objects().size() == start);
    }
}
