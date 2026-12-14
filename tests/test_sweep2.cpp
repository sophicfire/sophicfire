// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sweep2 (docs/commands/sweep2.md, section 5).
#include <algorithm>
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    dn::ObjectId add(const ON_Curve& c) { return doc.add(c); }
    const ON_Curve* curve(dn::ObjectId id) const { return ON_Curve::Cast(doc.find(id)->geometry.get()); }
    // Sweep2 with these rails and profiles, then `in` (options), then Enter. The result, or null.
    const ON_Brep* sweep(dn::ObjectId r1, dn::ObjectId r2, const std::vector<dn::ObjectId>& profiles,
                         std::initializer_list<const char*> in = {})
    {
        run.typed("Sweep2");
        run.input(dn::Input::pickedCurve(r1, curve(r1)->PointAtStart()));
        run.input(dn::Input::pickedCurve(r2, curve(r2)->PointAtStart()));
        doc.setSelection(profiles);
        run.typed("");
        for (const char* t : in) run.typed(t);
        if (!run.active()) return nullptr;
        run.typed("");
        const auto sel = doc.selected();
        return sel.size() == 1 ? ON_Brep::Cast(doc.find(sel[0])->geometry.get()) : nullptr;
    }
    // MaintainHeight is remembered: set it before Enter.
    void height(bool on)
    {
        if (run.active() && run.prompt().options.size() && (run.prompt().options[0].value == "Yes") != on) run.typed("MaintainHeight");
    }
};

// A half circle from a to b, bulging up (+z), in the vertical plane through them.
ON_ArcCurve halfCircle(const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dPoint c = 0.5 * (a + b);
    return ON_ArcCurve(ON_Arc(a, c + ON_3dVector(0, 0, a.DistanceTo(b) / 2), b));
}

double away(const ON_Curve& c, const ON_Brep& b)
{
    double worst = 0;
    for (int k = 0; k <= 40; ++k) {
        const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(k / 40.0));
        double best = 1e300;
        for (int f = 0; f < b.m_F.Count(); ++f) {
            double u, v;
            best = std::min(best, dn::nearestOnSurface(*b.m_F[f].SurfaceOf(), p, u, v));
        }
        worst = std::max(worst, best);
    }
    return worst;
}

ON_BoundingBox box(const ON_Brep& b)
{
    ON_BoundingBox bb;
    for (const auto& v : dn::meshBrep(b).vertices) bb.Set(v, bb.IsValid());
    return bb;
}

int maxCVs(const ON_Brep& b)
{
    int m = 0;
    for (int f = 0; f < b.m_F.Count(); ++f) {
        ON_NurbsSurface ns;
        b.m_F[f].SurfaceOf()->GetNurbForm(ns);
        m = std::max({m, ns.CVCount(0), ns.CVCount(1)});
    }
    return m;
}
}  // namespace

TEST(sweep2_1_half_cylinder)
{
    Session s;
    const auto r1 = s.add(ON_LineCurve(P(0, 0), P(0, 20))), r2 = s.add(ON_LineCurve(P(10, 0), P(10, 20)));
    const auto pr = s.add(halfCircle(P(0, 0), P(10, 0)));
    const ON_Brep* b = s.sweep(r1, r2, {pr});
    CHECK(b && b->IsValid());
    double worst = 0;
    if (b)
        for (const auto& v : dn::meshBrep(*b).vertices) worst = std::max(worst, std::abs(std::hypot(v.x - 5, v.z) - 5));
    CHECK(worst < 0.01);  // the display mesh's own deviation
    CHECK(b && away(*s.curve(r1), *b) < 0.001 && away(*s.curve(r2), *b) < 0.001 && away(*s.curve(pr), *b) < 0.001);
    CHECK(b && maxCVs(*b) <= 20);
    CHECK(s.said.find("lie within") != std::string::npos);
}

TEST(sweep2_2_widening_rails_scale_or_keep_height)
{
    for (bool keep : {false, true}) {
        Session s;
        const auto r1 = s.add(ON_LineCurve(P(0, 0), P(0, 20))), r2 = s.add(ON_LineCurve(P(10, 0), P(20, 20)));
        const auto pr = s.add(halfCircle(P(0, 0), P(10, 0)));
        s.run.typed("Sweep2");
        s.run.input(dn::Input::pickedCurve(r1, P(0, 0)));
        s.run.input(dn::Input::pickedCurve(r2, P(10, 0)));
        s.doc.setSelection({pr});
        s.run.typed("");
        s.height(keep);
        s.run.typed("");
        const auto sel = s.doc.selected();
        const ON_Brep* b = sel.size() == 1 ? ON_Brep::Cast(s.doc.find(sel[0])->geometry.get()) : nullptr;
        CHECK(b && b->IsValid());
        // At the far end the rails are 20 apart: the section is twice as wide; twice as high unless kept.
        CHECK(b && std::abs(box(*b).m_max.z - (keep ? 5 : 10)) < 0.02);
        CHECK(b && maxCVs(*b) <= 20);
        if (keep) {  // put it back for the other tests
            s.doc.setSelection({pr});
            s.run.typed("Sweep2");
            s.run.input(dn::Input::pickedCurve(r1, P(0, 0)));
            s.run.input(dn::Input::pickedCurve(r2, P(10, 0)));
            s.doc.setSelection({pr});
            s.run.typed("");
            s.height(false);
            s.run.input(dn::Input::escape());
        }
    }
}

TEST(sweep2_3_curved_rails_two_profiles)
{
    Session s;
    const auto r1 = s.add(*dn::curveThrough({P(0, 0), P(-2, 10, 1), P(0, 20, 0)}, false));
    const auto r2 = s.add(*dn::curveThrough({P(10, 0), P(14, 10, 2), P(12, 20, 0)}, false));
    const auto p1 = s.add(halfCircle(P(0, 0), P(10, 0)));
    const auto p2 = s.add(ON_PolylineCurve([] {
        ON_3dPointArray a;
        a.Append(P(0, 20));
        a.Append(P(6, 20, 4));
        a.Append(P(12, 20));
        return a;
    }()));
    const ON_Brep* b = s.sweep(r1, r2, {p1, p2});
    CHECK(b && b->IsValid());
    const double tol = s.doc.absoluteTolerance();
    if (b)
        for (auto id : {r1, r2, p1, p2}) CHECK(away(*s.curve(id), *b) < tol);
}

TEST(sweep2_4_one_profile_in_the_middle)
{
    Session s;
    const auto r1 = s.add(ON_LineCurve(P(0, 0), P(0, 20))), r2 = s.add(ON_LineCurve(P(10, 0), P(10, 20)));
    const auto pr = s.add(halfCircle(P(0, 10), P(10, 10)));
    const ON_Brep* b = s.sweep(r1, r2, {pr});
    CHECK(b && std::abs(box(*b).m_min.y) < 1e-6 && std::abs(box(*b).m_max.y - 20) < 1e-6);
}

TEST(sweep2_5_direction_and_order_do_not_matter)
{
    Session a, b;
    const auto a1 = a.add(ON_LineCurve(P(0, 0), P(0, 20))), a2 = a.add(ON_LineCurve(P(10, 0), P(10, 20)));
    const auto ap = a.add(halfCircle(P(0, 0), P(10, 0)));
    const ON_Brep* sa = a.sweep(a1, a2, {ap});
    const auto b1 = b.add(ON_LineCurve(P(0, 20), P(0, 0))), b2 = b.add(ON_LineCurve(P(10, 0), P(10, 20)));
    const auto bp = b.add(halfCircle(P(10, 0), P(0, 0)));
    const ON_Brep* sb = b.sweep(b2, b1, {bp});  // the right-hand rail first, the other reversed
    CHECK(sa && sb);
    double worst = 0;
    if (sa && sb)
        for (const auto& v : dn::meshBrep(*sa).vertices) {
            double u, w;
            worst = std::max(worst, dn::nearestOnSurface(*sb->m_F[0].SurfaceOf(), v, u, w));
        }
    CHECK(worst < 0.001);
}

TEST(sweep2_6_closed_rails)
{
    Session s;
    const auto r1 = s.add(ON_ArcCurve(ON_Circle(P(0, 0), 10))), r2 = s.add(ON_ArcCurve(ON_Circle(P(0, 0), 20)));
    const auto pr = s.add(halfCircle(P(10, 0), P(20, 0)));
    const ON_Brep* b = s.sweep(r1, r2, {pr}, {"Closed"});
    CHECK(b && b->IsValid());
    // Every open edge lies on one of the rails (no seam left open).
    bool onRails = b != nullptr;
    if (b)
        for (int e = 0; e < b->m_E.Count(); ++e) {
            if (b->m_E[e].m_ti.Count() != 1) continue;
            const ON_3dPoint m = b->m_E[e].PointAt(b->m_E[e].Domain().Mid());
            const double r = std::hypot(m.x, m.y);
            onRails = onRails && std::abs(m.z) < 1e-3 && (std::abs(r - 10) < 1e-3 || std::abs(r - 20) < 1e-3);
        }
    CHECK(onRails);
    CHECK(b && std::abs(box(*b).m_max.z - 5) < 0.02);
}

TEST(sweep2_7_profile_misses_a_rail)
{
    Session s;
    const auto r1 = s.add(ON_LineCurve(P(0, 0), P(0, 20))), r2 = s.add(ON_LineCurve(P(10, 0), P(10, 20)));
    const auto pr = s.add(halfCircle(P(0, 0), P(9, 0)));  // one end 1 short of the second rail
    const ON_Brep* b = s.sweep(r1, r2, {pr});
    CHECK(!b && s.said.find("does not touch both rails") != std::string::npos);
    CHECK(s.doc.selected().size() == 1 && s.doc.selected()[0] == pr);
}

TEST(sweep2_9_undo_and_file)
{
    Session s;
    const auto r1 = s.add(ON_LineCurve(P(0, 0), P(0, 20))), r2 = s.add(ON_LineCurve(P(10, 0), P(10, 20)));
    const auto pr = s.add(halfCircle(P(0, 0), P(10, 0)));
    CHECK(s.sweep(r1, r2, {pr}));
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == 3);
    s.run.typed("Redo");
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_sweep2.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int valid = 0;
    for (const auto& o : back.objects())
        if (const auto* x = ON_Brep::Cast(o.geometry.get())) valid += x->IsValid();
    CHECK(valid == 1);
    std::filesystem::remove(path);
}
