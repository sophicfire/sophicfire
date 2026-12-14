// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Selecting by kind and by property (docs/commands/select_by_type.md, section 5).
#include <memory>

#include "core/Annotation.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::unique_ptr<ON_Brep> box()
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(0, 0, 1), P(1, 0, 1), P(1, 1, 1), P(0, 1, 1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
std::unique_ptr<ON_Brep> plane()
{
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(0, 5), true);
    ps->SetExtents(1, ON_Interval(0, 5), true);
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* s = ps;
    b->Create(s);
    return b;
}
std::unique_ptr<ON_Mesh> mesh()
{
    auto m = std::make_unique<ON_Mesh>(1, 4, false, false);
    m->SetVertex(0, P(0, 0, 5)), m->SetVertex(1, P(1, 0, 5)), m->SetVertex(2, P(1, 1, 5)), m->SetVertex(3, P(0, 1, 5));
    m->SetQuad(0, 0, 1, 2, 3);
    return m;
}
}  // namespace

TEST(select_by_kind)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    doc.add(ON_Point(P(0, 0))), doc.add(ON_Point(P(1, 1)));
    doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 2)));
    doc.add(ON_LineCurve(P(0, 3), P(5, 3)));
    doc.add(*plane());
    doc.add(*box());
    doc.add(*mesh());
    doc.add(*dn::makeText("note", ON_xy_plane, 1));
    // 1: each kind.
    auto count = [&](const char* cmd) {
        doc.clearSelection();
        run.typed(cmd);
        return doc.selected().size();
    };
    CHECK(count("SelPt") == 2);
    CHECK(count("SelCrv") == 3);
    CHECK(count("SelSrf") == 1);
    CHECK(count("SelPolysrf") == 1);
    CHECK(count("SelMesh") == 1);
    CHECK(count("SelText") == 1);
    // 2: added to what is selected.
    doc.clearSelection();
    run.typed("SelCrv");
    run.typed("SelPt");
    CHECK(doc.selected().size() == 5);
    // 7: none of a kind: the selection stays.
    run.typed("SelHatch");
    CHECK(doc.selected().size() == 5);
}

TEST(select_by_kind_hidden_and_off)
{
    // 3: a hidden curve and one on a layer that is off are left.
    dn::Document doc;
    dn::CommandRunner run{doc};
    doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    const auto hidden = doc.add(ON_LineCurve(P(0, 1), P(5, 1)));
    doc.setState(hidden, true, false);
    dn::Layer off;
    off.name = "Off";
    off.visible = false;
    const int l = doc.addLayer(off);
    doc.add(ON_LineCurve(P(0, 2), P(5, 2)), l);
    run.typed("SelCrv");
    CHECK(doc.selected().size() == 1);
}

TEST(select_duplicates)
{
    // 4: two same lines, the same line the other way round, one different: SelDup 2, SelDupAll 3.
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto a = doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    doc.add(ON_LineCurve(P(5, 0), P(0, 0)));
    doc.add(ON_LineCurve(P(0, 1), P(5, 1)));
    doc.add(ON_LineCurve(P(0, 0), P(4, 0)));  // a shorter line on the first: not the same
    run.typed("SelDup");
    CHECK(doc.selected().size() == 2 && !doc.isSelected(a));
    doc.clearSelection();
    run.typed("SelDupAll");
    CHECK(doc.selected().size() == 3 && doc.isSelected(a));
    // Boxes: the same box twice is a duplicate; one moved is not.
    dn::Document d2;
    dn::CommandRunner r2{d2};
    d2.add(*box()), d2.add(*box());
    auto moved = box();
    moved->Translate(ON_3dVector(3, 0, 0));
    d2.add(*moved);
    r2.typed("SelDup");
    CHECK(d2.selected().size() == 1);
}

TEST(select_same_colour_and_layer)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    // 5: two red, one blue: a red one picked gives both red.
    const auto r1 = doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    const auto r2 = doc.add(ON_LineCurve(P(0, 1), P(1, 1)));
    const auto b1 = doc.add(ON_LineCurve(P(0, 2), P(1, 2)));
    doc.setObjectColor(r1, ON_Color(255, 0, 0)), doc.setObjectColor(r2, ON_Color(255, 0, 0)), doc.setObjectColor(b1, ON_Color(0, 0, 255));
    doc.setSelection({r1});
    run.typed("SelColor");
    CHECK(doc.selected().size() == 2 && doc.isSelected(r2) && !doc.isSelected(b1));
    // 6: layer A with three objects, by its name.
    dn::Layer la;
    la.name = "A";
    const int a = doc.addLayer(la);
    for (int i = 0; i < 3; ++i) doc.add(ON_Point(P(i, 5)), a);
    doc.clearSelection();
    run.typed("SelLayer");
    CHECK(run.active() && run.prompt().selectObjects);
    run.typed("a");
    CHECK(!run.active() && doc.selected().size() == 3);
    // Picking an object on it does the same.
    doc.clearSelection();
    doc.setSelection({r1});
    run.typed("SelLayer");
    CHECK(doc.selected().size() == 3);  // the three lines on the default layer (r1 picked, r2, b1)
}
