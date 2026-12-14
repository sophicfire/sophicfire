// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Move and Copy acceptance tests (docs/commands/move_copy.md, section 8).
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::ObjectId a = 0, b = 0;
    Session()
    {
        a = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(4, 0, 0)));
        b = doc.add(ON_LineCurve(ON_3dPoint(0, 2, 0), ON_3dPoint(4, 2, 0)));
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    ON_Line line(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        const auto* l = o ? ON_LineCurve::Cast(o->geometry.get()) : nullptr;
        return l ? l->m_line : ON_Line(ON_3dPoint::UnsetPoint, ON_3dPoint::UnsetPoint);
    }
};
}  // namespace

TEST(move_1_two_points)
{
    Session s;
    s.doc.select(s.a);
    s.type({"Move", "0,0,0", "10,5,0"});
    CHECK(!s.run.active());
    CHECK(s.line(s.a).from == ON_3dPoint(10, 5, 0) && s.line(s.a).to == ON_3dPoint(14, 5, 0));
    CHECK(s.line(s.b).from == ON_3dPoint(0, 2, 0));  // not selected: not moved
    CHECK(s.doc.objects().size() == 2);
    CHECK(s.doc.isSelected(s.a));  // stays selected
}

TEST(move_2_relative_to_base_point)
{
    Session s;
    s.doc.select(s.a);
    s.type({"Move", "1,1,1", "r0,0,3"});
    CHECK(s.line(s.a).from == ON_3dPoint(0, 0, 3));
}

TEST(move_3_typed_distance_then_direction)
{
    Session s;
    s.doc.select(s.a);
    s.type({"Move", "0,0,0", "7", "0,1,0"});
    CHECK(s.line(s.a).from == ON_3dPoint(0, 7, 0));
}

TEST(move_4_undo_and_redo)
{
    Session s;
    s.doc.select(s.a);
    s.type({"Move", "0,0,0", "10,0,0"});
    CHECK(s.doc.undoName() == "Move");
    s.type({"Undo"});
    CHECK(s.line(s.a).from == ON_3dPoint(0, 0, 0));
    s.type({"Redo"});
    CHECK(s.line(s.a).from == ON_3dPoint(10, 0, 0));
    CHECK(s.doc.objects().size() == 2);
}

TEST(move_5_escape_leaves_objects)
{
    Session s;
    s.doc.select(s.a);
    s.type({"Move", "0,0,0"});
    s.run.input(dn::Input::escape());
    CHECK(s.line(s.a).from == ON_3dPoint(0, 0, 0));
    CHECK(!s.doc.canUndo());
}

TEST(move_6_select_after_starting)
{
    Session s;
    s.type({"Move"});
    CHECK(s.run.prompt().selectObjects);
    s.doc.select(s.a);
    s.doc.select(s.b);
    s.run.input(dn::Input::enter());
    s.type({"0,0,0", "0,0,5"});
    CHECK(s.line(s.a).from.z == 5 && s.line(s.b).from.z == 5);
}

TEST(move_7_copy_repeats)
{
    Session s;
    s.doc.select(s.a);
    s.type({"Copy", "0,0,0", "10,0,0", "20,0,0", ""});
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 4);
    CHECK(s.line(s.a).from == ON_3dPoint(0, 0, 0));  // original stays
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 2);
    if (sel.size() == 2) {
        CHECK(s.line(sel[0]).from == ON_3dPoint(10, 0, 0));
        CHECK(s.line(sel[1]).from == ON_3dPoint(20, 0, 0));
    }
}

TEST(move_7_copy_relative_targets_use_the_original_base)
{
    Session s;
    s.doc.select(s.a);
    s.type({"Copy", "0,0,0", "r10,0", "r20,0", ""});
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 2 && s.line(sel[1]).from == ON_3dPoint(20, 0, 0));
}

TEST(move_8_copy_is_one_undo_step)
{
    Session s;
    s.doc.select(s.a);
    s.type({"Copy", "0,0,0", "10,0,0", "20,0,0", "", "Undo"});
    CHECK(s.doc.objects().size() == 2);
}

TEST(move_9_copy_in_place)
{
    Session s;
    s.doc.select(s.b);
    s.run.start("Copy", "InPlace");
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 3);
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 1 && sel[0] != s.b);
    CHECK(sel.size() == 1 && s.line(sel[0]).from == s.line(s.b).from);
}

TEST(move_10_vertical)
{
    Session s;
    s.doc.select(s.a);
    s.type({"Move", "Vertical", "2,2,0", "5"});
    CHECK(!s.run.active());
    CHECK(s.line(s.a).from == ON_3dPoint(0, 0, 5));
}

TEST(move_11_saved_and_reopened)
{
    Session s;
    s.doc.select(s.a);
    s.type({"Move", "0,0,0", "1.5,-2.25,3"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_move.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    bool found = false;
    for (const auto& o : back.objects())
        if (const auto* l = ON_LineCurve::Cast(o.geometry.get()))
            found |= l->m_line.from == ON_3dPoint(1.5, -2.25, 3) && l->m_line.to == ON_3dPoint(5.5, -2.25, 3);
    CHECK(found);
    std::filesystem::remove(path);
}

TEST(move_preview_follows_the_cursor)
{
    Session s;
    s.doc.select(s.a);
    s.type({"Move", "0,0,0"});
    const auto pv = s.run.preview(ON_3dPoint(1, 1, 0));
    CHECK(pv.shapes.size() == 1 && pv.guides.size() == 1);  // the moved object and the move vector
    CHECK(!pv.shapes.empty() && pv.shapes[0].front() == ON_3dPoint(1, 1, 0) && pv.shapes[0].back() == ON_3dPoint(5, 1, 0));
    CHECK(pv.markers.size() == 1 && pv.markers[0] == ON_3dPoint(0, 0, 0));
    CHECK(pv.readout == "1.41 mm");
}

TEST(move_toolbar_vertical)
{
    // The Transform tab's "Move vertical" button starts Move with Vertical on (docs/commands/move_copy.md).
    Session s;
    s.doc.setSelection({s.a});
    s.run.start("Move", "Vertical");
    s.type({"2,2,0", "5"});
    CHECK(!s.run.active() && s.line(s.a).from.DistanceTo(ON_3dPoint(0, 0, 5)) < 1e-9 && s.line(s.a).to.DistanceTo(ON_3dPoint(4, 0, 5)) < 1e-9);
}
