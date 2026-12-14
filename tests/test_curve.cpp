// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Curve (docs/commands/curve.md, section 7).
#include <algorithm>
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
    const ON_NurbsCurve* curve() const
    {
        return doc.objects().empty() ? nullptr : ON_NurbsCurve::Cast(doc.objects().back().geometry.get());
    }
};
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
ON_3dPoint P(double x, double y) { return ON_3dPoint(x, y, 0); }
ON_3dPoint cv(const ON_NurbsCurve* c, int i)
{
    ON_3dPoint p;
    c->GetCV(i, p);
    return p;
}
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
}  // namespace

TEST(curve_1_cubic_through_control_points)
{
    Session s;
    s.type({"Curve", "0,0", "5,10", "10,0", "15,10", ""});
    CHECK(!s.run.active());
    const auto* c = s.curve();
    CHECK(c && c->Degree() == 3 && c->CVCount() == 4 && !c->IsRational());
    CHECK(c && near(cv(c, 0), P(0, 0)) && near(cv(c, 1), P(5, 10)) && near(cv(c, 2), P(10, 0)) && near(cv(c, 3), P(15, 10)));
    CHECK(c && near(c->PointAtStart(), P(0, 0)) && near(c->PointAtEnd(), P(15, 10)));
}

TEST(curve_2_degree_one)
{
    Session s;
    s.type({"Curve", "Degree", "1", "0,0", "5,5", "10,0", ""});
    const auto* c = s.curve();
    CHECK(c && c->Degree() == 1 && c->CVCount() == 3);
    CHECK(c && near(c->PointAt(c->Domain().Mid()), P(5, 5)));
    s.type({"Curve", "Degree", "3", ""});  // leave degree 3 for later tests
    s.run.input(dn::Input::escape());
}

TEST(curve_3_too_few_points_lowers_the_degree)
{
    Session s;
    s.type({"Curve", "0,0", "5,5", "10,0", ""});
    const auto* c = s.curve();
    CHECK(c && c->Degree() == 2 && c->CVCount() == 3);
}

TEST(curve_4_close_is_smooth_and_periodic)
{
    Session s;
    s.type({"Curve", "0,0", "10,0", "12,8", "5,12", "-2,8", "Close"});
    const auto* c = s.curve();
    CHECK(c && c->IsClosed() && c->IsPeriodic() && c->Degree() == 3);
    const ON_3dVector t0 = c->TangentAt(c->Domain()[0]), t1 = c->TangentAt(c->Domain()[1]);
    CHECK(c && (t0 - t1).Length() < 1e-9);
}

TEST(curve_5_back_at_the_start_closes)
{
    Session s;
    s.type({"Curve", "0,0", "10,0", "10,10", "0,0"});
    CHECK(!s.run.active() && s.curve() && s.curve()->IsClosed() && s.curve()->IsPeriodic());
}

TEST(curve_6_undo_a_point)
{
    Session s;
    s.type({"Curve", "0,0", "5,10", "10,0", "Undo", "10,10", "20,0", ""});
    const auto* c = s.curve();
    CHECK(c && c->CVCount() == 4 && near(cv(c, 2), P(10, 10)));
}

TEST(curve_7_refused_and_cancelled)
{
    Session s;
    s.type({"Curve", "0,0", "0,0"});  // repeated
    CHECK(s.run.active());
    s.type({""});  // only one point: cancelled
    CHECK(!s.run.active() && s.doc.objects().empty());
    s.type({"Curve", "0,0", "5,5"});
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().empty());
}

TEST(curve_8_undo)
{
    Session s;
    s.type({"Curve", "0,0", "5,10", "10,0", "15,10", "", "Undo"});
    CHECK(s.doc.objects().empty());
}

TEST(curve_9_end_snap)
{
    Session s;
    s.type({"Curve", "0,0", "5,10", "10,0", "15,10", ""});
    dn::SnapSettings st;
    st.on = {dn::SnapKind::End};
    const auto r = dn::findSnap(s.doc, top, top(P(15, 10)) + ON_2dVector(3, 2), st);
    CHECK(r.kind == dn::SnapKind::End && near(r.point, P(15, 10)));
}

TEST(curve_10_move_and_rotate)
{
    Session s;
    s.type({"Curve", "0,0", "5,10", "10,0", "15,10", ""});
    s.doc.setSelection({s.doc.objects().back().id});
    s.type({"Move", "0,0", "1,2"});
    const auto* c = s.curve();
    CHECK(c && near(cv(c, 1), P(6, 12)));
    s.type({"Rotate", "1,2", "90"});
    c = s.curve();
    CHECK(c && near(cv(c, 0), P(1, 2)) && near(cv(c, 3), P(-9, 17)));
}

TEST(curve_11_fillet_takes_free_form)
{
    // Free-form curves can be filleted since docs/commands/fillet_chamfer_curves_2.md: picking one is
    // taken as the first curve.
    Session s;
    s.type({"Curve", "0,-5", "3,5", "6,-5", "9,5", ""});
    const auto c = s.doc.objects().back().id;
    s.type({"Fillet"});
    s.run.input(dn::Input::pickedCurve(c, P(4.5, 0)));
    CHECK(s.run.active() && s.run.prompt().text == "Select second curve to fillet");
    s.run.input(dn::Input::escape());
}

TEST(curve_12_saved_and_reopened)
{
    Session s;
    s.type({"Curve", "0,0", "5,10", "10,0", "15,10", "", "Curve", "0,20", "10,20", "12,28", "5,32", "-2,28", "Close"});
    const ON_NurbsCurve open = *ON_NurbsCurve::Cast(s.doc.objects()[0].geometry.get());
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_curve.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* a = back.objects().size() == 2 ? ON_NurbsCurve::Cast(back.objects()[0].geometry.get()) : nullptr;
    const auto* b = back.objects().size() == 2 ? ON_NurbsCurve::Cast(back.objects()[1].geometry.get()) : nullptr;
    CHECK(a && a->Degree() == open.Degree() && a->CVCount() == open.CVCount() && a->KnotCount() == open.KnotCount());
    for (int i = 0; a && i < a->KnotCount(); ++i) CHECK(a->Knot(i) == open.Knot(i));
    for (int i = 0; a && i < a->CVCount(); ++i) CHECK(near(cv(a, i), cv(&open, i), 0));
    CHECK(b && b->IsClosed() && b->IsPeriodic());
    std::filesystem::remove(path);
}

TEST(curve_13_preview)
{
    Session s;
    s.type({"Curve", "0,0", "5,10"});
    const auto pv = s.run.preview(P(10, 0));
    CHECK(pv.markers.size() == 2);
    CHECK(pv.guides.size() == 1 && pv.guides[0].size() == 3);  // the control polygon to the cursor
    CHECK(pv.curves.size() == 1 && pv.curves[0]->Degree() == 2);  // the exact curve, drawn smooth at any zoom
    s.run.input(dn::Input::escape());
}

TEST(curve_14_degree_is_remembered)
{
    Session s;
    s.type({"Curve", "Degree", "5", "0,0", "1,1", "2,0", "3,1", "4,0", "5,1", ""});
    CHECK(s.curve() && s.curve()->Degree() == 5);
    s.type({"Curve"});
    CHECK(s.run.prompt().options[0].value == "5");
    s.type({"Degree", "3"});
    s.run.input(dn::Input::escape());  // remembered as 3 again
    s.type({"Curve"});
    CHECK(s.run.prompt().options[0].value == "3");
    s.run.input(dn::Input::escape());
}

// Drawn at any zoom, the polyline stays within a fraction of a pixel of the true curve.
TEST(curve_15_smooth_on_screen_at_any_zoom)
{
    Session s;
    s.type({"Curve", "0,0", "5,10", "10,0", "15,10", ""});
    const auto* c = s.curve();
    for (double scale : {10.0, 1000.0, 100000.0}) {
        const dn::Projector view = [scale](const ON_3dPoint& p) { return ON_2dPoint(scale * p.x, -scale * p.y); };
        const auto pts = dn::screenPoints(*c, view);
        std::vector<ON_2dPoint> poly;
        for (const ON_3dPoint& p : pts) poly.push_back(view(p));
        double worst = 0;
        for (int i = 0; i <= 4000; ++i) {
            const ON_2dPoint q = view(c->PointAt(c->Domain().ParameterAt(i / 4000.0)));
            double d = ON_DBL_MAX;
            for (size_t k = 1; k < poly.size(); ++k) {
                const ON_2dVector ab = poly[k] - poly[k - 1];
                const double len2 = ab * ab;
                const double t = len2 > 0 ? std::clamp(((q - poly[k - 1]) * ab) / len2, 0.0, 1.0) : 0.0;
                d = std::min(d, q.DistanceTo(poly[k - 1] + t * ab));
            }
            worst = std::max(worst, d);
        }
        CHECK(worst < 0.5);
        if (scale == 10.0) CHECK(pts.size() < 200);  // and not wastefully many points when small
    }
    // Lines stay two points.
    const ON_LineCurve l(P(0, 0), P(10, 0));
    CHECK(dn::screenPoints(l, top).size() == 2);
}

TEST(curve_preview_closes_on_the_start_point)
{
    // With the cursor on the start point the preview is the closed curve a click there would make
    // (user request); elsewhere the open curve through the cursor.
    dn::Document doc;
    dn::CommandRunner run{doc};
    run.typed("Curve");
    for (const char* p : {"0,0", "10,0", "10,8", "0,8"}) run.typed(p);
    auto pv = run.preview(ON_3dPoint(5, 12, 0));
    CHECK(pv.curves.size() == 1 && !pv.curves[0]->IsClosed());
    pv = run.preview(ON_3dPoint(0, 0, 0));
    CHECK(pv.curves.size() == 1 && pv.curves[0]->IsClosed() && pv.guides.size() == 1 && pv.guides[0].size() == 5);
    // It is the same curve the click makes.
    run.input(dn::Input::picked(ON_3dPoint(0, 0, 0)));
    const auto* made = doc.objects().empty() ? nullptr : ON_Curve::Cast(doc.objects().back().geometry.get());
    CHECK(made && made->IsClosed());
    bool same = made != nullptr;
    for (int i = 0; same && i <= 20; ++i) {
        const double f = i / 20.0;
        same = made->PointAt(made->Domain().ParameterAt(f)).DistanceTo(pv.curves[0]->PointAt(pv.curves[0]->Domain().ParameterAt(f))) < 1e-9;
    }
    CHECK(same);
}
