// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Point clouds (docs/commands/point_cloud.md, section 5).
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Picking.h"
#include "core/PointCloudTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> lines)
    {
        for (const char* l : lines) run.typed(l);
    }
    size_t count(bool clouds)
    {
        size_t n = 0;
        for (const auto& o : doc.objects()) n += clouds ? ON_PointCloud::Cast(o.geometry.get()) != nullptr : ON_Point::Cast(o.geometry.get()) != nullptr;
        return n;
    }
};
// A cloud on a grid of nx x ny points one apart in z = 0 (coloured when asked).
ON_PointCloud grid(int nx, int ny, bool colours = false)
{
    ON_PointCloud c;
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j) {
            c.m_P.Append(P(i, j));
            if (colours) c.m_C.Append(ON_Color(i % 256, j % 256, 100));
        }
    return c;
}
// Top view, 10 pixels a unit, y up.
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(10 * p.x, -10 * p.y); };
}  // namespace

TEST(point_cloud_1_4_show_pick_move)
{
    Session s;
    const auto c = s.doc.add(grid(10, 5));
    // 1: shown and selectable now.
    s.doc.setSelection({c});
    CHECK(s.doc.selected().size() == 1);
    s.doc.clearSelection();
    // 2: a click on any one of its points picks the whole cloud.
    CHECK(dn::pickNearest(s.doc, top, ON_2dPoint(70.5, -30.5), 6) == c);
    CHECK(dn::pickNearest(s.doc, top, ON_2dPoint(300, -300), 6) == 0);
    // 3: a window round half of it does not take it; a crossing box does.
    CHECK(dn::pickInRect(s.doc, top, ON_2dPoint(-5, 5), ON_2dPoint(45, -45), false).empty());
    CHECK(dn::pickInRect(s.doc, top, ON_2dPoint(-5, 5), ON_2dPoint(45, -45), true) == std::vector<dn::ObjectId>{c});
    CHECK(dn::pickInRect(s.doc, top, ON_2dPoint(-5, 5), ON_2dPoint(95, -45), false) == std::vector<dn::ObjectId>{c});
    // 4: moved, and back with Undo.
    s.doc.setSelection({c});
    s.type({"Move", "0,0,0", "100,0,0"});
    const auto* moved = ON_PointCloud::Cast(s.doc.find(c)->geometry.get());
    CHECK(moved && moved->m_P[0].DistanceTo(P(100, 0)) < 1e-12 && moved->m_P.Count() == 50);
    s.doc.undo();
    CHECK(ON_PointCloud::Cast(s.doc.find(c)->geometry.get())->m_P[0].DistanceTo(P(0, 0)) < 1e-12);
}

TEST(point_cloud_6_8_commands)
{
    Session s;
    std::vector<dn::ObjectId> pts;
    for (int i = 0; i < 240; ++i) pts.push_back(s.doc.add(ON_Point(P(i % 20, i / 20, 0))));
    const auto line = s.doc.add(ON_LineCurve(P(0, 0), P(1, 1)));
    // 6: 240 points into one cloud of 240; the points gone; back with Undo.
    s.doc.setSelection(pts);
    s.run.typed("PointCloud");
    CHECK(has(s.said, "Point cloud of 240 points made from 240 objects.") && s.count(true) == 1 && s.count(false) == 0);
    dn::ObjectId cloud = s.doc.selected().front();
    CHECK(ON_PointCloud::Cast(s.doc.find(cloud)->geometry.get())->m_P.Count() == 240);
    s.doc.undo();
    CHECK(s.count(true) == 0 && s.count(false) == 240);
    s.doc.redo();
    CHECK(s.count(true) == 1);
    // 7: Explode=Yes: back into 240 points.
    s.said.clear();
    s.doc.clearSelection();
    s.run.typed("PointCloud");
    s.run.typed("Explode");
    s.doc.setSelection({cloud});
    s.run.input(dn::Input::enter());
    CHECK(has(s.said, "1 point cloud broken into 240 points.") && s.count(true) == 0 && s.count(false) == 240);
    // Explode is remembered: set it back.
    s.doc.clearSelection();
    s.run.typed("PointCloud");
    s.run.typed("Explode");
    s.run.input(dn::Input::escape());
    // 8: SelPtCloud takes only the clouds.
    const auto c1 = s.doc.add(grid(3, 3)), c2 = s.doc.add(grid(2, 2));
    s.doc.clearSelection();
    s.run.typed("SelPtCloud");
    CHECK(s.doc.selected().size() == 2 && s.doc.isSelected(c1) && s.doc.isSelected(c2) && !s.doc.isSelected(line));
}

TEST(point_cloud_9_10_reduce)
{
    // 9: half of a 100 x 100 grid, kept evenly: about 5000, and each 10 x 10 block keeps about half of its 100.
    const ON_PointCloud g = grid(100, 100, true);
    const ON_PointCloud half = dn::reduceToFraction(g, 0.5);
    CHECK(std::abs(half.m_P.Count() - 5000) <= 500);
    CHECK(half.HasPointColors() && half.m_C.Count() == half.m_P.Count());
    int fewest = 1000, most = 0;
    for (int bx = 0; bx < 10; ++bx)
        for (int by = 0; by < 10; ++by) {
            int n = 0;
            for (int i = 0; i < half.m_P.Count(); ++i)
                if (int(half.m_P[i].x) / 10 == bx && int(half.m_P[i].y) / 10 == by) ++n;
            fewest = std::min(fewest, n), most = std::max(most, n);
        }
    CHECK(fewest >= 25 && most <= 75);
    // 10: spacing 1.5: no two kept nearer than that (checked on all pairs of a 30 x 30 grid).
    const ON_PointCloud sp = dn::reduceToSpacing(grid(30, 30), 1.5);
    double nearest = 1e300;
    for (int i = 0; i < sp.m_P.Count(); ++i)
        for (int j = i + 1; j < sp.m_P.Count(); ++j) nearest = std::min(nearest, sp.m_P[i].DistanceTo(sp.m_P[j]));
    CHECK(nearest >= 1.5 - 1e-12 && sp.m_P.Count() < 900 && sp.m_P.Count() > 100);
    // The command: one undo step.
    Session s;
    const auto c = s.doc.add(grid(100, 100));
    s.doc.setSelection({c});
    s.run.typed("ReducePointCloud");
    CHECK(has(s.said, "10000 points reduced to "));
    CHECK(ON_PointCloud::Cast(s.doc.find(c)->geometry.get())->m_P.Count() < 6000);
    s.doc.undo();
    CHECK(ON_PointCloud::Cast(s.doc.find(c)->geometry.get())->m_P.Count() == 10000);
}

TEST(point_cloud_11_12_deviation_and_file)
{
    // 11: PointDeviation takes a cloud: each of its points measured.
    Session s;
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(-1, 101), true);
    ps->SetExtents(1, ON_Interval(-1, 101), true);
    std::unique_ptr<ON_Brep> pb(ON_Brep::New());
    ON_Surface* sp = ps;
    pb->Create(sp);
    const auto plane = s.doc.add(*pb);
    ON_PointCloud lifted = grid(10, 10);
    for (int i = 0; i < lifted.m_P.Count(); ++i) lifted.m_P[i].z = i < 50 ? 0.001 : 0.5;
    const auto c = s.doc.add(lifted);
    s.doc.setSelection({plane});
    s.run.typed("PointDeviation");
    s.doc.setSelection({c});
    s.run.input(dn::Input::enter());
    CHECK(has(s.said, "100 points: 50 good, 0 within 0.1, 50 bad."));
    s.run.input(dn::Input::enter());
    // 12: saved and read back: the points and their colours.
    const std::string path = std::string(DNURBS_SOURCE_DIR) + "/build/test_point_cloud.3dm";
    dn::Document out;
    out.add(grid(4, 3, true));
    CHECK(dn::write3dm(out, path));
    dn::Document in;
    CHECK(dn::read3dm(in, path));
    const ON_PointCloud* back = nullptr;
    for (const auto& o : in.objects())
        if (const auto* pc = ON_PointCloud::Cast(o.geometry.get())) back = pc;
    CHECK(back && back->m_P.Count() == 12 && back->HasPointColors() && back->m_C[5] == ON_Color(1, 2, 100));
    CHECK(dn::notShownSummary(in).empty());
    std::remove(path.c_str());
}
