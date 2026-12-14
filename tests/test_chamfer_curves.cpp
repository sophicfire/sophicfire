// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Chamfer of curves (docs/commands/chamfer_curves.md, section 6).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId line(double x0, double y0, double x1, double y1)
    {
        return doc.add(ON_LineCurve(ON_3dPoint(x0, y0, 0), ON_3dPoint(x1, y1, 0)));
    }
    void pick(dn::ObjectId id, double x, double y) { run.input(dn::Input::pickedCurve(id, ON_3dPoint(x, y, 0))); }
    // Chamfer with distances d1, d2: pick a at (ax,ay), then b at (bx,by).
    void chamfer(const char* d1, const char* d2, dn::ObjectId a, double ax, double ay, dn::ObjectId b, double bx, double by)
    {
        type({"Chamfer", "Distance1", d1, "Distance2", d2});
        pick(a, ax, ay);
        pick(b, bx, by);
    }
    ON_Line lineOf(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        const auto* l = o ? ON_LineCurve::Cast(o->geometry.get()) : nullptr;
        return l ? l->m_line : ON_Line(ON_3dPoint::UnsetPoint, ON_3dPoint::UnsetPoint);
    }
    // The newest object, as a line.
    ON_Line newest() const { return lineOf(doc.objects().back().id); }
};
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
ON_3dPoint P(double x, double y) { return ON_3dPoint(x, y, 0); }
}  // namespace

TEST(chamfercrv_1_even)
{
    Session s;
    const auto a = s.line(0, 0, 10, 0), b = s.line(0, 0, 0, 10);
    s.chamfer("2", "2", a, 5, 0, b, 0, 5);
    CHECK(!s.run.active() && s.doc.objects().size() == 3 && s.doc.selected().empty());
    CHECK(near(s.lineOf(a).from, P(2, 0)) && near(s.lineOf(a).to, P(10, 0)));
    CHECK(near(s.lineOf(b).from, P(0, 2)) && near(s.lineOf(b).to, P(0, 10)));
    CHECK(near(s.newest().from, P(2, 0)) && near(s.newest().to, P(0, 2)));
}

TEST(chamfercrv_2_uneven)
{
    Session s;
    const auto a = s.line(0, 0, 10, 0), b = s.line(0, 0, 0, 10);
    s.chamfer("3", "1", a, 5, 0, b, 0, 5);
    CHECK(near(s.newest().from, P(3, 0)) && near(s.newest().to, P(0, 1)));
    // The first picked curve takes Distance1 whichever it is.
    Session t;
    const auto c = t.line(0, 0, 10, 0), d = t.line(0, 0, 0, 10);
    t.chamfer("3", "1", d, 0, 5, c, 5, 0);
    CHECK(near(t.newest().from, P(0, 3)) && near(t.newest().to, P(1, 0)));
}

TEST(chamfercrv_3_extended)
{
    Session s;
    const auto a = s.line(0, 0, 5, 0), b = s.line(8, 3, 8, 10);
    s.chamfer("1", "1", a, 2, 0, b, 8, 6);
    CHECK(near(s.lineOf(a).from, P(0, 0)) && near(s.lineOf(a).to, P(7, 0)));
    CHECK(near(s.lineOf(b).from, P(8, 1)) && near(s.lineOf(b).to, P(8, 10)));
    CHECK(near(s.newest().from, P(7, 0)) && near(s.newest().to, P(8, 1)));
}

TEST(chamfercrv_4_crossing_keeps_the_picked_side)
{
    Session s;
    const auto a = s.line(-10, 0, 10, 0), b = s.line(0, -10, 0, 10);
    s.chamfer("1", "1", a, -5, 0, b, 0, 5);
    CHECK(near(s.lineOf(a).from, P(-10, 0)) && near(s.lineOf(a).to, P(-1, 0)));
    CHECK(near(s.lineOf(b).from, P(0, 1)) && near(s.lineOf(b).to, P(0, 10)));
    CHECK(near(s.newest().from, P(-1, 0)) && near(s.newest().to, P(0, 1)));
}

TEST(chamfercrv_5_zero_makes_a_corner)
{
    Session s;
    const auto a = s.line(0, 0, 5, 0), b = s.line(8, 3, 8, 10);
    s.chamfer("0", "0", a, 2, 0, b, 8, 6);
    CHECK(s.doc.objects().size() == 2);
    CHECK(near(s.lineOf(a).to, P(8, 0)) && near(s.lineOf(b).from, P(8, 0)));
}

TEST(chamfercrv_6_join_and_no_trim)
{
    Session s;
    const auto a = s.line(0, 0, 10, 0), b = s.line(0, 0, 0, 10);
    s.type({"Chamfer", "Join"});
    s.type({"Distance1", "2", "Distance2", "2"});
    s.pick(a, 5, 0);
    s.pick(b, 0, 5);
    CHECK(s.doc.objects().size() == 1);
    const auto* pl = ON_PolylineCurve::Cast(s.doc.objects()[0].geometry.get());
    CHECK(pl && pl->m_pline.Count() == 4 && pl->IsValid());
    Session t;
    const auto c = t.line(0, 0, 10, 0), d = t.line(0, 0, 0, 10);
    t.type({"Chamfer", "Trim", "2"});
    t.pick(c, 5, 0);
    t.pick(d, 0, 5);
    CHECK(t.doc.objects().size() == 3 && near(t.lineOf(c).from, P(0, 0)) && near(t.lineOf(d).from, P(0, 0)));
    CHECK(near(t.newest().from, P(2, 0)) && near(t.newest().to, P(0, 2)));
}

TEST(chamfercrv_7_rectangle_corner)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,5"});
    const dn::ObjectId id = s.doc.objects()[0].id;
    s.chamfer("1", "1", id, 5, 0, id, 10, 2.5);  // bottom edge, right edge
    const auto* pl = ON_PolylineCurve::Cast(s.doc.find(id)->geometry.get());
    CHECK(pl && pl->IsClosed() && pl->m_pline.Count() == 6 && pl->IsValid());
    bool cut = false;
    for (int i = 0; pl && i + 1 < pl->m_pline.Count(); ++i)
        cut = cut || (near(pl->m_pline[i], P(9, 0)) && near(pl->m_pline[i + 1], P(10, 1)));
    CHECK(cut);
    // The corner where the polyline starts and ends.
    Session t;
    t.type({"Rectangle", "0,0", "10,5"});
    const dn::ObjectId r = t.doc.objects()[0].id;
    t.chamfer("1", "1", r, 5, 0, r, 0, 2.5);
    const auto* q = ON_PolylineCurve::Cast(t.doc.find(r)->geometry.get());
    CHECK(q && q->IsClosed() && q->m_pline.Count() == 6 && q->IsValid());
    bool corner = false;
    for (int i = 0; q && i < q->m_pline.Count(); ++i) corner = corner || near(q->m_pline[i], P(0, 0));
    CHECK(q && !corner);
}

TEST(chamfercrv_8_polyline_end_and_a_line)
{
    Session s;
    s.type({"Polyline", "0,10", "0,0", "5,0", ""});
    const dn::ObjectId pl = s.doc.objects()[0].id;
    const auto b = s.line(8, 3, 8, 10);
    s.chamfer("1", "1", pl, 3, 0, b, 8, 6);
    const auto* p = ON_PolylineCurve::Cast(s.doc.find(pl)->geometry.get());
    CHECK(p && p->m_pline.Count() == 3 && near(p->m_pline[0], P(0, 10)) && near(p->m_pline[1], P(0, 0)));
    CHECK(p && near(p->m_pline[2], P(7, 0)));
    CHECK(near(s.newest().from, P(7, 0)) && near(s.newest().to, P(8, 1)));
}

TEST(chamfercrv_9_refused)
{
    Session s;
    const auto a = s.line(0, 0, 10, 0), b = s.line(0, 5, 10, 5);  // parallel
    s.chamfer("1", "1", a, 5, 0, b, 5, 5);
    CHECK(s.run.active() && s.doc.objects().size() == 2);
    s.run.input(dn::Input::escape());
    Session t;
    std::string said;
    t.run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const auto c = t.line(0, 0, 10, 0), d = t.line(0, 0, 0, 3);
    t.chamfer("1", "5", c, 5, 0, d, 0, 2);  // too long for the short line
    CHECK(t.run.active() && t.doc.objects().size() == 2 && near(t.lineOf(d).to, ON_3dPoint(0, 3, 0)));
    CHECK(said.find("at most") != std::string::npos);
    t.run.input(dn::Input::escape());
    Session u;
    u.type({"Circle", "0,0", "5", "Chamfer"});
    u.pick(u.doc.objects()[0].id, 5, 0);
    // A closed curve is taken now (docs/commands/draw_partials_finish.md): the second curve is asked for.
    CHECK(u.run.active() && u.run.prompt().text == "Select second curve to chamfer");
    u.run.input(dn::Input::escape());
}

TEST(chamfercrv_10_distances_kept_apart_from_the_radius)
{
    Session s;
    s.type({"Fillet"});
    const std::string radius = s.run.prompt().options[0].value;
    s.run.input(dn::Input::escape());
    s.type({"Chamfer", "Distance1", "2.5", "Distance2", "0.5"});
    s.run.input(dn::Input::escape());
    s.type({"Chamfer"});
    const auto& o = s.run.prompt().options;
    CHECK(o[0].name == "Distance1" && o[0].value == "2.5" && o[1].name == "Distance2" && o[1].value == "0.5");
    CHECK(o[2].value == "No" && o[3].value == "Yes");
    s.run.input(dn::Input::escape());
    s.type({"Fillet"});
    CHECK(s.run.prompt().options[0].value == radius);
    s.run.input(dn::Input::escape());
    // A number at the curve prompt sets both.
    s.type({"Chamfer", "1"});
    CHECK(s.run.prompt().options[0].value == "1" && s.run.prompt().options[1].value == "1");
    s.run.input(dn::Input::escape());
}

TEST(chamfercrv_11_escape_undo_file)
{
    Session s;
    const auto a = s.line(0, 0, 10, 0), b = s.line(0, 0, 0, 10);
    s.type({"Chamfer", "2"});
    s.pick(a, 5, 0);
    CHECK(s.doc.isSelected(a));
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().size() == 2 && s.doc.selected().empty());
    s.chamfer("2", "2", a, 5, 0, b, 0, 5);
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 2 && near(s.lineOf(a).from, P(0, 0)));
    s.type({"Redo"});
    Session t;
    t.type({"Rectangle", "0,0", "10,5"});
    const dn::ObjectId id = t.doc.objects()[0].id;
    t.chamfer("1", "1", id, 5, 0, id, 10, 2.5);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_chamfercrv.3dm").string();
    CHECK(dn::write3dm(t.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* pl = back.objects().size() == 1 ? ON_PolylineCurve::Cast(back.objects()[0].geometry.get()) : nullptr;
    CHECK(pl && pl->IsValid() && pl->IsClosed() && pl->m_pline.Count() == 6);
    std::filesystem::remove(path);
}
