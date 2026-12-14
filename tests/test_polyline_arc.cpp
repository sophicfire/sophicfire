// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Polyline's Arc mode (docs/commands/polyline_arc.md, section 7).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/Picking.h"
#include "core/Snap.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_PolyCurve* poly() const
    {
        return doc.objects().empty() ? nullptr : ON_PolyCurve::Cast(doc.objects().back().geometry.get());
    }
};
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
ON_2dPoint screen(double x, double y) { return top(ON_3dPoint(x, y, 0)); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
bool same(const ON_3dVector& a, const ON_3dVector& b) { return (a - b).Length() <= 1e-9; }
const ON_ArcCurve* arcSeg(const ON_PolyCurve* pc, int i) { return pc ? ON_ArcCurve::Cast(pc->SegmentCurve(i)) : nullptr; }
const ON_LineCurve* lineSeg(const ON_PolyCurve* pc, int i) { return pc ? ON_LineCurve::Cast(pc->SegmentCurve(i)) : nullptr; }
ON_3dVector startTangent(const ON_Curve* c) { return c->TangentAt(c->Domain()[0]); }
ON_3dVector endTangent(const ON_Curve* c) { return c->TangentAt(c->Domain()[1]); }
}  // namespace

TEST(polyarc_1_line_then_tangent_arc)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Mode", "10,10", ""});
    CHECK(!s.run.active());
    const auto* pc = s.poly();
    CHECK(pc && pc->Count() == 2);
    const auto* l = lineSeg(pc, 0);
    const auto* a = arcSeg(pc, 1);
    CHECK(l && near(l->m_line.from, ON_3dPoint(0, 0, 0)) && near(l->m_line.to, ON_3dPoint(10, 0, 0)));
    CHECK(a && near(a->m_arc.Center(), ON_3dPoint(10, 5, 0)) && std::abs(a->m_arc.Radius() - 5) < 1e-9);
    CHECK(a && near(a->PointAtEnd(), ON_3dPoint(10, 10, 0)));
    CHECK(a && same(startTangent(a), ON_3dVector(1, 0, 0)));  // tangent to the line
}

TEST(polyarc_2_closed_racetrack)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Mode", "10,10", "Mode", "0,10", "Mode", "Close"});
    CHECK(!s.run.active());
    const auto* pc = s.poly();
    CHECK(pc && pc->Count() == 4 && pc->IsClosed());
    CHECK(lineSeg(pc, 0) && arcSeg(pc, 1) && lineSeg(pc, 2) && arcSeg(pc, 3));
    CHECK(pc && near(pc->PointAtStart(), pc->PointAtEnd()));
    const auto* a = arcSeg(pc, 3);
    CHECK(a && near(a->m_arc.Center(), ON_3dPoint(0, 5, 0)) && std::abs(a->m_arc.Radius() - 5) < 1e-9);
    CHECK(a && same(endTangent(a), ON_3dVector(1, 0, 0)));  // runs back into the first line
}

TEST(polyarc_3_arcs_in_a_row_stay_tangent)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Mode", "20,10", "30,0", "40,10", ""});
    const auto* pc = s.poly();
    CHECK(pc && pc->Count() == 4);
    for (int i = 1; i < 4 && pc; ++i)
        CHECK(same(endTangent(pc->SegmentCurve(i - 1)), startTangent(pc->SegmentCurve(i))));
}

TEST(polyarc_4_first_segment_is_an_arc)
{
    Session s;
    s.type({"Polyline", "0,0", "Mode"});
    CHECK(s.run.prompt().text == "Direction at start of arc");
    s.type({"0,10", "10,0"});
    CHECK(s.run.prompt().text.rfind("End of arc", 0) == 0);
    s.type({""});
    const auto* a = s.doc.objects().empty() ? nullptr : ON_ArcCurve::Cast(s.doc.objects().back().geometry.get());
    CHECK(a && near(a->m_arc.Center(), ON_3dPoint(5, 0, 0)) && same(startTangent(a), ON_3dVector(0, 1, 0)));
}

TEST(polyarc_5_direction_override)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Mode", "Direction"});
    CHECK(s.run.prompt().text == "Direction at start of arc");
    s.type({"10,5", "20,0", ""});  // leave straight up from the corner, land at (20,0)
    const auto* a = arcSeg(s.poly(), 1);
    CHECK(a && same(startTangent(a), ON_3dVector(0, 1, 0)));
    CHECK(a && near(a->m_arc.Center(), ON_3dPoint(15, 0, 0)));
}

TEST(polyarc_6_end_on_the_tangent_is_refused)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Mode", "20,0"});
    CHECK(s.run.active());
    CHECK(s.run.prompt().text.rfind("End of arc", 0) == 0);
    s.type({"Close"});  // the start lies on the tangent line too
    CHECK(s.run.active());
    s.type({"5"});  // numbers are not taken in Arc mode
    CHECK(s.run.active() && s.doc.objects().empty());
}

TEST(polyarc_7_undo_removes_an_arc_and_keeps_the_mode)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Mode", "10,10", "Undo"});
    CHECK(s.run.prompt().text.rfind("End of arc", 0) == 0);
    s.type({"20,10", ""});  // the arc now goes from (10,0) to (20,10)
    const auto* a = arcSeg(s.poly(), 1);
    CHECK(s.poly() && s.poly()->Count() == 2 && a && near(a->PointAtEnd(), ON_3dPoint(20, 10, 0)));
}

TEST(polyarc_8_lines_makes_separate_curves)
{
    Session s;
    s.type({"Lines", "0,0", "10,0", "Mode", "10,10", ""});
    CHECK(s.doc.objects().size() == 2);
    CHECK(ON_LineCurve::Cast(s.doc.objects()[0].geometry.get()));
    CHECK(ON_ArcCurve::Cast(s.doc.objects()[1].geometry.get()));
}

TEST(polyarc_9_snaps_on_segments)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Mode", "10,10", ""});
    dn::SnapSettings st;
    st.on = {dn::SnapKind::End, dn::SnapKind::Mid, dn::SnapKind::Cen};
    auto r = dn::findSnap(s.doc, top, screen(10, 0) + ON_2dVector(2, 1), st);
    CHECK(r.kind == dn::SnapKind::End && near(r.point, ON_3dPoint(10, 0, 0)));
    r = dn::findSnap(s.doc, top, screen(15, 5) + ON_2dVector(1, 2), st);  // middle of the half circle
    CHECK(r.kind == dn::SnapKind::Mid && near(r.point, ON_3dPoint(15, 5, 0)));
    r = dn::findSnap(s.doc, top, screen(5, 0) + ON_2dVector(1, 2), st);  // middle of the line
    CHECK(r.kind == dn::SnapKind::Mid && near(r.point, ON_3dPoint(5, 0, 0)));
    r = dn::findSnap(s.doc, top, screen(10, 5) + ON_2dVector(2, 2), st);
    CHECK(r.kind == dn::SnapKind::Cen && near(r.point, ON_3dPoint(10, 5, 0)));
    // While drawing: the arc segment already drawn can be snapped to.
    Session w;
    w.type({"Polyline", "0,0", "10,0", "Mode", "10,10"});
    std::vector<const ON_Curve*> extra;
    const auto curves = w.run.snapCurves();
    for (const auto& c : curves) extra.push_back(c.get());
    r = dn::findSnap(w.doc, top, screen(15, 5) + ON_2dVector(1, 2), st, std::nullopt, w.run.snapTargets(), extra);
    CHECK(r.kind == dn::SnapKind::Mid && near(r.point, ON_3dPoint(15, 5, 0)));
}

TEST(polyarc_10_picking)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Mode", "10,10", ""});
    const dn::ObjectId id = s.doc.objects().back().id;
    CHECK(dn::pickNearest(s.doc, top, screen(15, 5) + ON_2dVector(3, 0), 6) == id);
    CHECK(dn::pickNearest(s.doc, top, screen(10, 5), 6) == 0);  // the arc's center
}

TEST(polyarc_11_saved_and_reopened)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Mode", "10,10", "Mode", "0,10", "Mode", "Close"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_polyarc.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* pc = back.objects().empty() ? nullptr : ON_PolyCurve::Cast(back.objects()[0].geometry.get());
    CHECK(pc && pc->Count() == 4 && pc->IsClosed() && pc->IsValid());
    CHECK(lineSeg(pc, 0) && arcSeg(pc, 1) && lineSeg(pc, 2) && arcSeg(pc, 3));
    std::filesystem::remove(path);
}

TEST(polyarc_12_preview)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Mode"});
    const auto pv = s.run.preview(ON_3dPoint(10, 10, 0));
    CHECK(pv.shapes.size() == 2);  // the line drawn so far, and the arc to the cursor
    CHECK(pv.guides.size() == 1);  // the tangent direction
    CHECK(pv.readout == "R 5.00 mm");
    CHECK(s.run.prompt().options.size() >= 1 && s.run.prompt().options[0].name == "Mode" &&
          s.run.prompt().options[0].value == "Arc");
}
