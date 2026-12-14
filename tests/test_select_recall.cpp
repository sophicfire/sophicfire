// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SelLast, SelPrev, SelName (docs/commands/select_last_prev_name.md, section 5).
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/commands/SelectByCommands.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
}  // namespace

TEST(select_last)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto a = doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    // 1: a new line made by a command, then nothing selected: SelLast picks it.
    for (const char* w : {"Line", "0,3", "5,3"}) run.typed(w);
    CHECK(!run.active() && doc.objects().size() == 2);
    const auto made = doc.objects().back().id;
    doc.clearSelection();
    run.typed("SelLast");
    CHECK(doc.selected().size() == 1 && doc.isSelected(made));
    // 2: two lines moved: both are the result.
    doc.setSelection({a, made});
    for (const char* w : {"Move", "0,0", "0,1"}) run.typed(w);
    doc.clearSelection();
    run.typed("SelLast");
    CHECK(doc.selected().size() == 2);
    // 7: after an undo there is no last result.
    run.typed("Undo");
    doc.clearSelection();
    run.typed("SelLast");
    CHECK(doc.selected().empty());
}

TEST(select_prev)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::vector<dn::ObjectId> ids;
    for (int i = 0; i < 4; ++i) ids.push_back(doc.add(ON_Point(P(i, 0))));
    // 3: three selected, cleared, back again.
    doc.setSelection({ids[0], ids[1], ids[2]});
    run.typed("SelNone");
    run.typed("SelPrev");
    CHECK(doc.selected().size() == 3);
    // 4: one more added (Shift): not remembered on its own; after clearing all four come back.
    doc.select(ids[3], true);
    doc.clearSelection();
    run.typed("SelPrev");
    CHECK(doc.selected().size() == 4);
}

TEST(select_name)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto w1 = doc.add(ON_Point(P(0, 0)));
    const auto w2 = doc.add(ON_Point(P(1, 0)));
    const auto d = doc.add(ON_Point(P(2, 0)));
    doc.setObjectName(w1, "wall-1"), doc.setObjectName(w2, "Wall-2"), doc.setObjectName(d, "door");
    // 5: wall* (any case): two.
    run.typed("SelName");
    CHECK(run.active());
    run.typed("wall*");
    CHECK(!run.active() && doc.selected().size() == 2 && !doc.isSelected(d));
    // 6: no match: the selection stays.
    run.typed("SelName");
    run.typed("nothing");
    CHECK(doc.selected().size() == 2);
    // ? matches one character.
    CHECK(dn::nameMatches("d??r", "door") && !dn::nameMatches("d?r", "door") && dn::nameMatches("*-?", "wall-2"));
}
