// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Group, Ungroup, UngroupAll, AddToGroup, RemoveFromGroup, SetGroupName, SelGroup (docs/commands/group.md).
#include <algorithm>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Picking.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    dn::ObjectId a = 0, b = 0, c = 0;  // three horizontal lines, 5 apart
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        a = doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
        b = doc.add(ON_LineCurve(P(0, 5), P(10, 5)));
        c = doc.add(ON_LineCurve(P(0, 10), P(10, 10)));
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    // As a click in the viewport does: the picked object and its group.
    std::vector<dn::ObjectId> click(dn::ObjectId id) const { return doc.withGroups({id}); }
    bool same(std::vector<dn::ObjectId> x, std::vector<dn::ObjectId> y) const
    {
        std::sort(x.begin(), x.end());
        std::sort(y.begin(), y.end());
        return x == y;
    }
    std::size_t groupCount() const { return doc.groups().size(); }
};
}  // namespace

TEST(group_1_group_two)
{
    Session s;
    s.doc.setSelection({s.a, s.b});
    s.type({"Group", ""});
    CHECK(!s.run.active() && s.groupCount() == 1 && s.doc.groups()[0].name == "Group01");
    s.type({"Undo"});
    CHECK(s.groupCount() == 0);
}

TEST(group_2_3_4_picking)
{
    Session s;
    s.doc.setSelection({s.a, s.b});
    s.type({"Group", ""});
    CHECK(s.same(s.click(s.a), {s.a, s.b}));  // a click on one picks both
    CHECK(s.same(s.click(s.c), {s.c}));
    // A crossing box touching only b picks both too.
    const auto boxed = dn::pickInRect(s.doc, top, ON_2dPoint(140, 40), ON_2dPoint(160, 60), true);
    CHECK(boxed.size() == 1 && s.same(s.doc.withGroups(boxed), {s.a, s.b}));
    // Hidden members are not brought along.
    s.doc.setState(s.b, true, false);
    CHECK(s.same(s.click(s.a), {s.a}));
}

TEST(group_5_move_together)
{
    Session s;
    s.doc.setSelection({s.a, s.b});
    s.type({"Group", ""});
    s.doc.setSelection(s.click(s.a));
    s.type({"Move", "0,0", "0,1"});
    const auto* la = ON_LineCurve::Cast(s.doc.find(s.a)->geometry.get());
    const auto* lb = ON_LineCurve::Cast(s.doc.find(s.b)->geometry.get());
    CHECK(la && lb && la->m_line.from == P(0, 1) && lb->m_line.from == P(0, 6));
}

TEST(group_6_7_nested_and_ungroup)
{
    Session s;
    s.doc.setSelection({s.a, s.b});
    s.type({"Group", ""});
    s.doc.setSelection({s.a, s.b, s.c});
    s.type({"Group", "Outer"});
    CHECK(s.groupCount() == 2);
    CHECK(s.same(s.click(s.a), {s.a, s.b, s.c}));
    s.doc.setSelection({s.c});
    s.type({"Ungroup"});  // takes off the outer level only
    CHECK(s.groupCount() == 1 && s.same(s.click(s.a), {s.a, s.b}) && s.same(s.click(s.c), {s.c}));
    s.doc.setSelection({s.a, s.b});
    s.type({"Group", "", "SelNone"});
    s.doc.setSelection({s.a});
    s.type({"UngroupAll"});
    CHECK(s.groupCount() == 0);
}

TEST(group_8_add_and_remove)
{
    Session s;
    s.doc.setSelection({s.a, s.b});
    s.type({"Group", ""});
    s.doc.setSelection({s.c});
    s.type({"AddToGroup"});  // c selected already: now the group to add to
    s.doc.setSelection(s.click(s.a));
    s.type({""});
    CHECK(!s.run.active() && s.doc.groupMembers(s.doc.groups()[0].id).size() == 3);
    s.doc.setSelection({s.c});  // Cmd+Shift: c alone
    s.type({"RemoveFromGroup"});
    CHECK(s.doc.groupMembers(s.doc.groups()[0].id).size() == 2);
    s.doc.setSelection({s.b});
    s.type({"RemoveFromGroup"});
    CHECK(s.groupCount() == 0);  // one member left: the group ended
}

TEST(group_9_name_and_select_by_name)
{
    Session s;
    s.doc.setSelection({s.a, s.b});
    s.type({"Group", ""});
    s.doc.setSelection({s.a});
    s.type({"SetGroupName", "Chair"});
    CHECK(s.doc.groups().size() == 1 && s.doc.groups()[0].name == "Chair");
    s.type({"SelNone", "SelGroup", "Chair"});
    CHECK(s.same(s.doc.selected(), {s.a, s.b}));
    s.type({"SelGroup", "Table"});
    CHECK(s.run.active() && s.said.find("No group is called") != std::string::npos);
    s.run.input(dn::Input::escape());
    // Names are unique.
    s.doc.setSelection({s.c, s.a});
    s.type({"Group", "Chair"});
    CHECK(s.run.active());
}

TEST(group_10_copies_form_their_own_group)
{
    Session s;
    s.doc.setSelection({s.a, s.b});
    s.type({"Group", ""});
    s.doc.setSelection(s.click(s.a));
    s.type({"Copy", "0,0", "20,0", ""});
    CHECK(s.groupCount() == 2);
    // The copies: a group of their own, not mixed with the originals.
    std::vector<dn::ObjectId> copies;
    for (const auto& o : s.doc.objects())
        if (o.id != s.a && o.id != s.b && o.id != s.c) copies.push_back(o.id);
    CHECK(copies.size() == 2 && s.same(s.click(copies[0]), copies) && s.same(s.click(s.a), {s.a, s.b}));
    // Array: each copy a group.
    s.doc.setSelection(s.click(s.a));
    s.type({"ArrayLinear", "3", "0,0", "0,20"});
    CHECK(s.groupCount() == 4);
}

TEST(group_11_delete_ends_lone_group)
{
    Session s;
    s.doc.setSelection({s.a, s.b});
    s.type({"Group", ""});
    s.doc.setSelection({s.a});
    s.type({"Delete"});
    CHECK(s.groupCount() == 0);
    s.type({"Undo"});
    CHECK(s.groupCount() == 1 && s.same(s.click(s.a), {s.a, s.b}));
}

TEST(group_12_file)
{
    Session s;
    s.doc.setSelection({s.a, s.b});
    s.type({"Group", "Chair"});
    s.doc.setSelection({s.a, s.b, s.c});
    s.type({"Group", "Room"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_group.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto gs = back.groups();
    CHECK(gs.size() == 2);
    std::size_t chair = 0, room = 0;
    for (const auto& g : gs) (g.name == "Chair" ? chair : room) = back.groupMembers(g.id).size();
    CHECK(chair == 2 && room == 3);
    // Nesting kept: picking the first line picks all three (Room is outermost).
    CHECK(back.withGroups({back.objects()[0].id}).size() == 3);
    std::filesystem::remove(path);
}
