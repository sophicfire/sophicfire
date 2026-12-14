// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Selection and Delete acceptance tests (docs/commands/select_delete.md, items 1-7).
#include "core/CommandRunner.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::vector<dn::ObjectId> ids;
    Session()
    {
        for (double y : {0.0, 10.0, 20.0}) ids.push_back(doc.add(ON_LineCurve(ON_3dPoint(0, y, 0), ON_3dPoint(10, y, 0))));
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
};
}  // namespace

TEST(select_1_selall)
{
    Session s;
    s.type({"SelAll"});
    CHECK(s.doc.selected().size() == 3);
    CHECK(!s.doc.canUndo());  // selection is not an undo step
}

TEST(select_2_selnone)
{
    Session s;
    s.type({"SelAll", "SelNone"});
    CHECK(s.doc.selected().empty());
}

TEST(select_3_invert)
{
    Session s;
    s.doc.select(s.ids[1]);
    s.type({"Invert"});
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 2 && sel[0] == s.ids[0] && sel[1] == s.ids[2]);
}

TEST(select_4_delete_selected_with_undo)
{
    Session s;
    s.doc.select(s.ids[0]);
    s.doc.select(s.ids[2]);
    s.type({"Delete"});
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 1 && s.doc.objects()[0].id == s.ids[1]);
    CHECK(s.doc.selected().empty());
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 3);
    CHECK(s.doc.find(s.ids[0]) && s.doc.find(s.ids[2]));  // same ids come back
    CHECK(s.doc.selected().empty());                      // restored objects are not selected
    s.type({"Redo"});
    CHECK(s.doc.objects().size() == 1);
}

TEST(select_5_delete_asks_for_objects)
{
    Session s;
    s.type({"Delete"});
    CHECK(s.run.active());
    CHECK(s.run.prompt().selectObjects);
    s.doc.select(s.ids[1]);  // what a click in a viewport does while the prompt waits for objects
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 2 && !s.doc.find(s.ids[1]));
}

TEST(select_6_delete_with_nothing_selected_cancels)
{
    Session s;
    s.type({"Delete", ""});
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 3);
    CHECK(!s.doc.canUndo());
}

TEST(select_7_hidden_or_locked_layers_are_not_selectable)
{
    Session s;
    const int hidden = s.doc.addLayer({"Hidden", ON_Color(0, 0, 0), false, false});
    const int locked = s.doc.addLayer({"Locked", ON_Color(0, 0, 0), true, true});
    const dn::ObjectId h = s.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, 1)), hidden);
    const dn::ObjectId l = s.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 1, 1)), locked);
    s.type({"SelAll"});
    CHECK(s.doc.selected().size() == 3);
    CHECK(!s.doc.isSelected(h) && !s.doc.isSelected(l));
    s.doc.select(h);
    CHECK(!s.doc.isSelected(h));
}

TEST(cancel_button_cancels_the_command_and_deselects)
{
    Session s;
    s.doc.select(s.ids[0]);
    s.type({"Line", "0,0"});
    CHECK(s.run.active());
    s.run.start("Cancel");
    CHECK(!s.run.active());
    CHECK(s.doc.selected().empty());
    CHECK(s.doc.objects().size() == 3);
}

TEST(cancel_all_right_click)
{
    // Cancel's right click, "Cancel, All": DNURBS runs one command at a time (no nested ones), so it
    // stops that command and deselects, as Cancel does.
    Session s;
    s.doc.select(s.ids[0]);
    s.type({"Line", "0,0"});
    s.run.start("Cancel", "All");
    CHECK(!s.run.active() && s.doc.selected().empty() && s.doc.objects().size() == 3);
}
