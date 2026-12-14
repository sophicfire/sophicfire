// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Align and Distribute (docs/commands/align.md).
#include <filesystem>

#include "core/Align.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    std::vector<dn::ObjectId> r;  // rectangles
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId rect(double x0, double y0, double w, double h, double z = 0)
    {
        ON_Polyline pl;
        for (const auto& p : {P(x0, y0, z), P(x0 + w, y0, z), P(x0 + w, y0 + h, z), P(x0, y0 + h, z), P(x0, y0, z)}) pl.Append(p);
        r.push_back(doc.add(ON_PolylineCurve(pl)));
        return r.back();
    }
    ON_BoundingBox box(dn::ObjectId id) const
    {
        ON_BoundingBox b;
        doc.find(id)->geometry->GetTightBoundingBox(b);
        return b;
    }
    void three()
    {
        rect(0, 0, 2, 2);
        rect(5, 3, 4, 1);
        rect(12, -2, 1, 6);
    }
};
bool near(double a, double b) { return std::abs(a - b) < 1e-9; }
}  // namespace

TEST(align_1_left)
{
    Session s;
    s.three();
    s.doc.setSelection(s.r);
    s.type({"Align", "Left", ""});
    CHECK(!s.run.active());
    for (auto id : s.r) CHECK(near(s.box(id).m_min.x, 0));
    CHECK(near(s.box(s.r[1]).m_min.y, 3) && near(s.box(s.r[2]).m_min.y, -2));  // only x moved
}

TEST(align_2_top)
{
    Session s;
    s.three();
    s.doc.setSelection(s.r);
    s.type({"Align", "Top", ""});
    for (auto id : s.r) CHECK(near(s.box(id).m_max.y, 4));
}

TEST(align_3_centers)
{
    Session s;
    s.three();
    s.doc.setSelection(s.r);
    s.type({"Align", "Centers", ""});
    for (auto id : s.r) CHECK(s.box(id).Center().DistanceTo(P(6.5, 1)) < 1e-9);
}

TEST(align_4_to_a_point)
{
    Session s;
    s.three();
    s.doc.setSelection(s.r);
    s.run.start("Align", "Left");  // the flyout button: no question about the mode
    s.type({"-10,7"});
    for (auto id : s.r) CHECK(near(s.box(id).m_min.x, -10));
}

TEST(align_5_front_view_bottom)
{
    Session s;
    s.rect(0, 0, 2, 2, 5);
    s.rect(4, 0, 2, 2, -3);
    s.doc.setSelection(s.r);
    s.run.setCPlane(ON_Plane(P(0, 0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1)));  // Front: up is z
    s.type({"Align", "Bottom", ""});
    CHECK(near(s.box(s.r[0]).m_min.z, -3) && near(s.box(s.r[1]).m_min.z, -3));
}

TEST(align_6_groups_move_whole)
{
    Session s;
    s.three();
    s.doc.setSelection({s.r[1], s.r[2]});
    s.type({"Group", ""});
    s.doc.setSelection(s.r);
    s.type({"Align", "Left", ""});
    CHECK(near(s.box(s.r[0]).m_min.x, 0) && near(s.box(s.r[1]).m_min.x, 0) && near(s.box(s.r[2]).m_min.x, 7));
    CHECK(dn::alignUnits(s.doc, s.r).size() == 2);
}

TEST(align_7_distribute_centers)
{
    Session s;
    s.rect(0, 0, 2, 2);
    s.rect(3, 0, 2, 2);
    s.rect(4, 0, 2, 2);
    s.rect(20, 0, 2, 2);
    s.doc.setSelection(s.r);
    s.type({"Distribute", "X"});
    CHECK(near(s.box(s.r[0]).Center().x, 1) && near(s.box(s.r[3]).Center().x, 21));
    CHECK(near(s.box(s.r[1]).Center().x, 1 + 20.0 / 3) && near(s.box(s.r[2]).Center().x, 1 + 40.0 / 3));  // centres 20/3 apart
}

TEST(align_8_distribute_gaps)
{
    Session s;
    s.rect(0, 0, 2, 2);
    s.rect(3, 0, 6, 2);
    s.rect(4, 0, 1, 2);
    s.rect(20, 0, 3, 2);
    s.doc.setSelection(s.r);
    s.type({"Distribute", "Mode", "X"});
    // Span 0..23, sizes 2+6+1+3 = 12, three gaps of 11/3. Order by centre: r0, r2 (4.5), r1 (6), r3.
    const double g = 11.0 / 3;
    CHECK(near(s.box(s.r[2]).m_min.x, 2 + g) && near(s.box(s.r[1]).m_min.x, 2 + g + 1 + g));
    CHECK(near(s.box(s.r[3]).m_min.x, 20));
}

TEST(align_9_undo)
{
    Session s;
    s.three();
    s.doc.setSelection(s.r);
    s.type({"Align", "Right", "", "Undo"});
    CHECK(near(s.box(s.r[0]).m_min.x, 0) && near(s.box(s.r[1]).m_min.x, 5) && near(s.box(s.r[2]).m_min.x, 12));
}

TEST(align_10_file)
{
    Session s;
    s.three();
    s.doc.setSelection(s.r);
    s.type({"Align", "Bottom", ""});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_align.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    bool ok = back.objects().size() == 3;
    for (const auto& o : back.objects()) {
        ON_BoundingBox b;
        o.geometry->GetTightBoundingBox(b);
        ok = ok && near(b.m_min.y, -2);
    }
    CHECK(ok);
    std::filesystem::remove(path);
}
