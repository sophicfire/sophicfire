// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Point and Points (docs/commands/point.md).
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Framing.h"
#include "core/Picking.h"
#include "core/Snap.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
// Top view at 10 px per unit, origin at (100,100), screen y pointing down.
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    std::vector<ON_3dPoint> points() const
    {
        std::vector<ON_3dPoint> v;
        for (const auto& o : doc.objects())
            if (const auto* p = ON_Point::Cast(o.geometry.get())) v.push_back(p->point);
        return v;
    }
    bool hasPoint(const ON_3dPoint& q) const
    {
        for (const auto& p : points())
            if (p.DistanceTo(q) < 1e-9) return true;
        return false;
    }
};
}  // namespace

TEST(point_1_single)
{
    Session s;
    s.type({"Point", "1,2,3"});
    CHECK(!s.run.active() && s.points().size() == 1 && s.hasPoint(P(1, 2, 3)));
    s.type({"Undo"});
    CHECK(s.points().empty());
}

TEST(point_2_multiple_one_undo_step)
{
    Session s;
    s.type({"Points", "0,0", "1,0", "2,0", ""});
    CHECK(!s.run.active() && s.points().size() == 3);
    s.type({"Undo"});
    CHECK(s.points().empty());
    s.type({"Redo"});
    CHECK(s.points().size() == 3);
}

TEST(point_3_undo_option)
{
    Session s;
    s.type({"Points", "0,0", "1,0", "Undo"});
    CHECK(s.run.active() && s.points().size() == 1 && s.hasPoint(P(0, 0)));
    s.type({"5,5"});
    s.run.input(dn::Input::escape());  // Esc ends and keeps the points
    CHECK(!s.run.active() && s.points().size() == 2 && s.hasPoint(P(5, 5)));
    // Nothing placed: Enter cancels, nothing changes.
    s.type({"Points", ""});
    CHECK(!s.run.active() && s.points().size() == 2);
}

TEST(point_4_pick_wins_over_curve)
{
    dn::Document doc;
    const auto line = doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto pt = doc.add(ON_Point(P(5, 0.3)));  // 3 px above the line on screen
    CHECK(dn::pickNearest(doc, top, ON_2dPoint(150, 99), 6) == pt);     // nearer the line, but the point wins
    CHECK(dn::pickNearest(doc, top, ON_2dPoint(180, 101), 6) == line);  // away from the point
    CHECK(dn::pickNearest(doc, top, ON_2dPoint(150, 80), 6) == 0);
    const auto in = dn::pickInRect(doc, top, ON_2dPoint(140, 90), ON_2dPoint(160, 110), false);
    CHECK(in.size() == 1 && in[0] == pt);  // window: only the point lies fully inside
    const auto cross = dn::pickInRect(doc, top, ON_2dPoint(140, 90), ON_2dPoint(160, 110), true);
    CHECK(cross.size() == 2);
}

TEST(point_5_snap)
{
    dn::Document doc;
    doc.add(ON_Point(P(3, 4)));
    dn::SnapSettings set;
    set.on.insert(dn::SnapKind::Point);
    auto r = dn::findSnap(doc, top, top(P(3, 4)) + ON_2dVector(3, -2), set);
    CHECK(r.kind == dn::SnapKind::Point && r.point == P(3, 4));
    set.on.erase(dn::SnapKind::Point);
    r = dn::findSnap(doc, top, top(P(3, 4)) + ON_2dVector(3, -2), set);
    CHECK(r.kind != dn::SnapKind::Point);
}

TEST(point_6_transforms)
{
    Session s;
    const auto id = s.doc.add(ON_Point(P(1, 0)));
    s.doc.setSelection({id});
    s.type({"Move", "0,0", "1,1"});
    CHECK(s.points().size() == 1 && s.hasPoint(P(2, 1)));
    s.type({"Rotate", "0,0", "90"});
    CHECK(s.hasPoint(P(-1, 2)));
    s.type({"Scale", "0,0", "2"});
    CHECK(s.hasPoint(P(-2, 4)));
    s.type({"Mirror", "Copy", "0,0", "0,10"});  // Copy=No: move the point itself
    CHECK(s.points().size() == 1 && s.hasPoint(P(2, 4)));
    s.type({"Copy", "0,0", "10,0", ""});
    CHECK(s.points().size() == 2 && s.hasPoint(P(12, 4)));
    s.type({"SelNone"});
    s.doc.setSelection({id});
    s.type({"ArrayLinear", "3", "0,0", "0,5"});
    CHECK(s.points().size() == 4 && s.hasPoint(P(2, 9)) && s.hasPoint(P(2, 14)));
}

TEST(point_7_hide_lock_delete)
{
    Session s;
    const auto id = s.doc.add(ON_Point(P(0, 0)));
    s.doc.setSelection({id});
    s.type({"Hide"});
    CHECK(dn::pickNearest(s.doc, top, top(P(0, 0)), 6) == 0);
    s.type({"Show"});
    s.doc.setSelection({id});
    s.type({"Lock"});
    CHECK(dn::pickNearest(s.doc, top, top(P(0, 0)), 6) == 0);
    s.type({"Unlock", "SelAll", "Delete"});
    CHECK(s.points().empty());
}

TEST(point_8_zoom_extents)
{
    dn::Document doc;
    doc.add(ON_Point(P(0, 0)));
    doc.add(ON_Point(P(40, 30, 5)));
    const ON_BoundingBox b = dn::zoomBox(doc, false);
    CHECK(b.IsValid() && b.m_min == P(0, 0) && b.m_max == P(40, 30, 5));
}

TEST(point_9_join_skips_points)
{
    Session s;
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    const auto b = s.doc.add(ON_LineCurve(P(1, 0), P(2, 1)));
    const auto p = s.doc.add(ON_Point(P(5, 5)));
    s.doc.setSelection({a, b, p});
    s.type({"Join"});
    int curves = 0;
    for (const auto& o : s.doc.objects()) curves += ON_Curve::Cast(o.geometry.get()) != nullptr;
    CHECK(curves == 1 && s.points().size() == 1 && s.doc.find(p));
}

TEST(point_10_file)
{
    Session s;
    s.type({"Points", "1,2,3", "-4,5,0", ""});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_point.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int n = 0;
    for (const auto& o : back.objects())
        if (const auto* p = ON_Point::Cast(o.geometry.get())) n += p->point == P(1, 2, 3) || p->point == P(-4, 5, 0);
    CHECK(n == 2);
    std::filesystem::remove(path);
}
