// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Undo and redo (docs/commands/line.md, acceptance 8).
#include "core/CommandRunner.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
};
}  // namespace

TEST(line_8_undo_and_redo)
{
    Session s;
    s.type({"Line", "1,2,3", "4,5,6"});
    CHECK(s.doc.objects().size() == 1);
    const dn::ObjectId id = s.doc.objects()[0].id;
    CHECK(s.doc.canUndo() && s.doc.undoName() == "Line");
    s.type({"Undo"});
    CHECK(s.doc.objects().empty());
    CHECK(s.doc.canRedo());
    s.type({"Redo"});
    CHECK(s.doc.objects().size() == 1);
    const auto* l = s.doc.objects().empty() ? nullptr : ON_LineCurve::Cast(s.doc.objects()[0].geometry.get());
    CHECK(l && l->m_line.from == ON_3dPoint(1, 2, 3) && l->m_line.to == ON_3dPoint(4, 5, 6));
    CHECK(!s.doc.objects().empty() && s.doc.objects()[0].id == id);  // the same object comes back
}

TEST(undo_steps_are_per_command)
{
    Session s;
    s.type({"Line", "0,0", "1,0", "Line", "0,0", "0,1"});
    CHECK(s.doc.objects().size() == 2);
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 1);
    s.type({"Undo"});
    CHECK(s.doc.objects().empty());
    s.type({"Undo"});  // nothing left: harmless
    CHECK(s.doc.objects().empty());
    s.type({"Redo", "Redo"});
    CHECK(s.doc.objects().size() == 2);
}

TEST(a_new_command_clears_redo)
{
    Session s;
    s.type({"Line", "0,0", "1,0", "Undo"});
    CHECK(s.doc.canRedo());
    s.type({"Line", "0,0", "0,1"});
    CHECK(!s.doc.canRedo());
}

TEST(cancelled_command_leaves_no_undo_step)
{
    Session s;
    s.type({"Line", "0,0"});
    s.run.input(dn::Input::escape());
    CHECK(!s.doc.canUndo());
    CHECK(!s.doc.recording());
}

TEST(cancel_reverts_partial_changes)
{
    // A command that has already added objects when it is cancelled leaves nothing behind.
    dn::Document doc;
    doc.beginUndo("Test");
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 1, 0)));
    doc.cancelUndo();
    CHECK(doc.objects().empty());
    CHECK(!doc.canUndo());
}

TEST(opening_a_model_clears_history)
{
    Session s;
    s.type({"Line", "0,0", "1,0"});
    s.doc.reset(s.doc.layers(), 0);
    CHECK(!s.doc.canUndo() && !s.doc.canRedo());
}
