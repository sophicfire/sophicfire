// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ShowEnds, CheckNewObjects, InvertandHide, ClearAnalysisMeshes (docs/commands/analyze_small_tools.md, section 5).
#include <memory>

#include "core/Check.h"
#include "core/CommandRunner.h"
#include "core/CurvatureAnalysis.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
};
std::unique_ptr<ON_Brep> box()
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
}  // namespace

TEST(show_ends_1_3)
{
    // 1: three lines end to end, one joint 0.05 apart: 6 ends, 1 pair nearly meeting.
    Session s;
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto b = s.doc.add(ON_LineCurve(P(10, 0), P(10, 10)));
    const auto c = s.doc.add(ON_LineCurve(P(10.05, 10), P(20, 10)));
    s.doc.setSelection({a, b, c});
    s.run.typed("ShowEnds");
    CHECK(has(s.said, "6 curve ends; 1 pair nearly meets but does not (0.05 apart)."));
    const dn::Preview pv = s.run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.marks.size() == 2 && pv.marks[0].dots.size() == 6 && pv.marks[1].curves.size() == 1);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.run.preview(ON_3dPoint::UnsetPoint).marks.empty());
    // 2: two lines 50 apart: 4 ends, none nearly meeting.
    const auto d = s.doc.add(ON_LineCurve(P(0, 100), P(10, 100))), e = s.doc.add(ON_LineCurve(P(60, 100), P(70, 100)));
    s.said.clear();
    s.doc.setSelection({d, e});
    s.run.typed("ShowEnds");
    CHECK(has(s.said, "4 curve ends; no ends nearly meet without meeting."));
    s.run.input(dn::Input::enter());
    // A curve that nearly closes on itself: its two ends.
    ON_3dPointArray sq;
    for (const auto& p : {P(0, 200), P(10, 200), P(10, 210), P(0, 210), P(0, 200.05)}) sq.Append(p);
    const auto open = s.doc.add(ON_PolylineCurve(sq));
    s.said.clear();
    s.doc.setSelection({open});
    s.run.typed("ShowEnds");
    CHECK(has(s.said, "2 curve ends; 1 pair nearly meets but does not (0.05 apart)."));
    s.run.input(dn::Input::enter());
    // 3: a circle: no ends.
    const auto ci = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 5)));
    s.said.clear();
    s.doc.setSelection({ci});
    s.run.typed("ShowEnds");
    CHECK(has(s.said, "0 curve ends"));
    s.run.input(dn::Input::enter());
}

TEST(check_new_objects_4_6)
{
    Session s;
    dn::checkNewObjects() = false;  // a switch for the whole program: start from off
    // 4: on, then a line drawn: nothing said.
    s.run.typed("CheckNewObjects");
    CHECK(has(s.said, "New objects will be checked.") && dn::checkNewObjects());
    s.said.clear();
    for (const char* t : {"Line", "0,0,0", "10,0,0"}) s.run.typed(t);
    CHECK(!has(s.said, "Check:"));
    // 5: a command that makes a broken object (a copy of one, kept broken): said.
    ON_Brep bad(*box());
    bad.m_C3[bad.m_E[0].m_c3i]->Translate(ON_3dVector(0, 0, 1));
    const auto broken = s.doc.add(bad, -1, nullptr, true);
    s.said.clear();
    s.doc.setSelection({broken});
    for (const char* t : {"Copy", "0,0,0", "20,0,0", ""}) s.run.typed(t);
    CHECK(has(s.said, "Check: 1 new object is not valid") && has(s.said, "NOT valid"));
    // 6: off again: nothing checked.
    s.run.typed("CheckNewObjects");
    CHECK(has(s.said, "New objects are no longer checked.") && !dn::checkNewObjects());
    s.said.clear();
    s.doc.setSelection({broken});
    for (const char* t : {"Copy", "0,0,0", "40,0,0", ""}) s.run.typed(t);
    CHECK(!has(s.said, "Check:"));
}

TEST(invert_and_hide_7_clear_8)
{
    // 7: five objects, two selected: three hidden, two still selected; Show brings them back.
    Session s;
    std::vector<dn::ObjectId> ids;
    for (int i = 0; i < 5; ++i) ids.push_back(s.doc.add(ON_LineCurve(P(i, 0), P(i, 5))));
    s.doc.setSelection({ids[1], ids[3]});
    s.run.typed("InvertandHide");
    size_t hidden = 0;
    for (auto id : ids) hidden += s.doc.find(id)->hidden;
    CHECK(hidden == 3 && s.doc.selected().size() == 2 && has(s.said, "3 objects hidden; 2 objects left shown and selected."));
    s.run.typed("Show");
    hidden = 0;
    for (auto id : ids) hidden += s.doc.find(id)->hidden;
    CHECK(hidden == 0);
    s.doc.clearSelection();
    s.said.clear();
    s.run.typed("InvertandHide");
    CHECK(has(s.said, "Nothing selected: nothing hidden."));

    // 8: curvature meshes cleared, and made again when asked for.
    const std::shared_ptr<const ON_Geometry> ball(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 5)));
    const auto first = dn::cachedCurvatureMesh(ball);
    CHECK(first && !first->k1.empty());
    s.said.clear();
    s.run.typed("ClearAnalysisMeshes");
    CHECK(has(s.said, "Analysis meshes cleared (about "));
    const auto again = dn::cachedCurvatureMesh(ball);
    CHECK(again && again != first && again->k1.size() == first->k1.size());
}
