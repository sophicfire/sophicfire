// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Linear dimensions (docs/commands/dim_linear.md, section 5).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "core/Annotation.h"
#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/DimPlacement.h"
#include "core/Dimension.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/MoreDims.h"
#include "core/Snap.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
}  // namespace

TEST(dimension_core)
{
    const ON_DimStyle& st = dn::defaultDimStyle();
    // Pulled up: horizontal, 30.
    auto h = dn::makeLinearDimension(dn::DimKind::Auto, ON_xy_plane, P(0, 0), P(30, 0), P(15, 10));
    CHECK(h && std::abs(h->Measurement() - 30) < 1e-9 && dn::dimensionText(*h, st) == "30.00");
    if (h) {
        const dn::DimDrawing dr = dn::dimensionDrawing(*h, st);
        CHECK(dr.lines.size() == 3 && dr.arrows.size() == 2);
        CHECK(std::abs(dr.lines[2][0].y - 10) < 1e-9 && std::abs(dr.lines[2][1].y - 10) < 1e-9);  // the dimension line at y = 10
        CHECK(dr.textCenter.y > 10 && std::abs(dr.textCenter.x - 15) < 1e-9);                    // the number above its middle
    }
    // Pulled to the right of (0,0)-(30,40): vertical, 40.
    auto v = dn::makeLinearDimension(dn::DimKind::Auto, ON_xy_plane, P(0, 0), P(30, 40), P(45, 20));
    CHECK(v && std::abs(v->Measurement() - 40) < 1e-9);
    // Fixed directions, whichever way pulled.
    auto hv = dn::makeLinearDimension(dn::DimKind::Horizontal, ON_xy_plane, P(0, 0), P(30, 40), P(45, 20));
    CHECK(hv && std::abs(hv->Measurement() - 30) < 1e-9);
    auto vv = dn::makeLinearDimension(dn::DimKind::Vertical, ON_xy_plane, P(0, 0), P(30, 40), P(15, 50));
    CHECK(vv && std::abs(vv->Measurement() - 40) < 1e-9);
    // Aligned: 50, its line parallel to the two points.
    auto a = dn::makeLinearDimension(dn::DimKind::Aligned, ON_xy_plane, P(0, 0), P(30, 40), P(-8, 6));
    CHECK(a && std::abs(a->Measurement() - 50) < 1e-9);
    if (a) {
        const dn::DimDrawing dr = dn::dimensionDrawing(*a, st);
        ON_3dVector dir = dr.lines[2][1] - dr.lines[2][0];
        dir.Unitize();
        CHECK(std::abs(std::abs(dir * ON_3dVector(0.6, 0.8, 0)) - 1) < 1e-9);
    }
    // In the Front plane: the dimension lies in it.
    ON_Plane front(P(0, 0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1));
    auto f = dn::makeLinearDimension(dn::DimKind::Auto, front, P(0, 0, 0), P(20, 0, 0), P(10, 0, 8));
    CHECK(f && std::abs(f->Measurement() - 20) < 1e-9 && std::abs(f->Plane().zaxis * front.zaxis) > 0.999999);
    // Scaled twice: the number follows.
    if (h) {
        ON_Xform s = ON_Xform::DiagonalTransformation(2.0);
        CHECK(h->Transform(s) && std::abs(h->Measurement() - 60) < 1e-9);
    }
    // No length that way: none.
    CHECK(!dn::makeLinearDimension(dn::DimKind::Horizontal, ON_xy_plane, P(0, 0), P(0, 10), P(5, 5)));
}

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    std::vector<const ON_DimLinear*> dims() const
    {
        std::vector<const ON_DimLinear*> out;
        for (const auto& o : doc.objects())
            if (const auto* d = ON_DimLinear::Cast(o.geometry.get())) out.push_back(d);
        return out;
    }
};
}  // namespace

TEST(dimension_commands)
{
    Session s;
    s.type({"Dim", "0,0,0", "30,0,0", "15,10,0"});
    CHECK(!s.run.active() && s.dims().size() == 1 && std::abs(s.dims()[0]->Measurement() - 30) < 1e-9);
    CHECK(s.doc.selected().size() == 1);
    // Horizontal fixed, pulled sideways: still horizontal.
    s.run.start("Dimension", "Horizontal");
    s.type({"0,0,0", "30,40,0", "45,20,0"});
    CHECK(s.dims().size() == 2 && std::abs(s.dims()[1]->Measurement() - 30) < 1e-9);
    s.type({"DimAligned", "0,0,0", "30,40,0", "-8,6,0"});
    CHECK(s.dims().size() == 3 && std::abs(s.dims()[2]->Measurement() - 50) < 1e-9);
    // Continue: three in a row, their lines on one line (y = 10).
    Session c;
    c.run.start("Dim", "Continue");
    c.type({"0,0,0", "10,0,0", "5,10,0", "25,0,0", "45,0,0", ""});
    CHECK(!c.run.active() && c.dims().size() == 3);
    double total = 0;
    for (const auto* d : c.dims()) {
        total += d->Measurement();
        ON_3dPoint a1, a2;
        d->Get3dPoints(nullptr, nullptr, &a1, &a2, nullptr, nullptr);
        CHECK(std::abs(a1.y - 10) < 1e-9 && std::abs(a2.y - 10) < 1e-9);
    }
    CHECK(std::abs(total - 45) < 1e-9);
    // One undo takes the whole run away.
    c.type({"Undo"});
    CHECK(c.dims().empty());
    // Esc before any: nothing.
    c.type({"Dim", "0,0,0"});
    c.run.input(dn::Input::escape());
    CHECK(!c.run.active() && c.dims().empty());
}

TEST(dimension_8_9_edit_like_others)
{
    Session s;
    s.type({"Dim", "0,0,0", "30,0,0", "15,10,0"});
    const auto id = s.doc.objects().front().id;
    // Copy, move, scale: like any object; the number follows its own points.
    s.doc.setSelection({id});
    s.type({"Scale", "0,0,0", "2"});
    CHECK(s.dims().size() == 1 && std::abs(s.dims()[0]->Measurement() - 60) < 1e-9);
    s.doc.setSelection({s.doc.objects().front().id});
    s.type({"Move", "0,0,0", "0,50,0"});
    CHECK(s.dims().size() == 1 && std::abs(s.dims()[0]->Measurement() - 60) < 1e-9);
    s.doc.setSelection({s.doc.objects().front().id});
    s.type({"Delete"});
    CHECK(s.dims().empty());
    s.type({"Undo"});
    CHECK(s.dims().size() == 1);
}

TEST(dimension_10_11_file)
{
    Session s;
    s.type({"Dim", "0,0,0", "30,0,0", "15,10,0"});
    s.type({"Dim", "0,0,0", "30,40,0", "45,20,0"});
    s.type({"DimAligned", "0,0,0", "30,40,0", "-8,6,0"});
    const char* keep = std::getenv("DNURBS_DIM_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_dims.3dm").string();
    CHECK(dn::write3dm(s.doc, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file));
    std::vector<double> m;
    for (const auto& o : back.objects())
        if (const auto* d = ON_DimLinear::Cast(o.geometry.get())) m.push_back(d->Measurement());
    CHECK(m.size() == 3 && std::abs(m[0] - 30) < 1e-9 && std::abs(m[1] - 40) < 1e-9 && std::abs(m[2] - 50) < 1e-9);
    // Its style came back too.
    bool own = false;
    for (const auto& st : back.dimStyles()) own = own || st->Id() == dn::defaultDimStyle().Id();
    CHECK(own);
    if (!keep) std::filesystem::remove(file);
}

TEST(dimension_style_sizes)
{
    const ON_DimStyle& st = dn::defaultDimStyle();
    // Model units as they are: text and arrows 2.5.
    CHECK(std::abs(st.TextHeight() * st.DimScale() - 2.5) < 1e-9 && std::abs(st.ArrowSize() * st.DimScale() - 2.5) < 1e-9);
}

TEST(dimension_height_in_perspective)
{
    // Picked as in testfiles/标注/20261110-201457: a box edge's foot and top (one above the other), the line point on
    // the ground to one side.
    Session s;
    s.type({"Dim", "-21.2658,9.83323,0", "-21.2658,9.83323,5", "-26.2799,9.83323,0"});
    CHECK(!s.run.active() && s.dims().size() == 1);
    if (s.dims().size() != 1) return;
    const ON_DimLinear* d = s.dims()[0];
    CHECK(std::abs(d->Measurement() - 5) < 1e-9);
    // Standing: its plane holds the up direction; its line beside the edge, 5.01 away on the line point's side.
    CHECK(std::abs(d->Plane().zaxis.z) < 1e-9);
    ON_3dPoint a1, a2;
    d->Get3dPoints(nullptr, nullptr, &a1, &a2, nullptr, nullptr);
    CHECK(std::abs(a1.x - (-26.2799)) < 1e-6 && std::abs(a2.x - (-26.2799)) < 1e-6);
    CHECK(std::abs(std::abs(a2.z - a1.z) - 5) < 1e-9);
    // DimAligned too; Horizontal refuses (nothing to measure across).
    s.type({"DimAligned", "0,0,0", "0,0,8", "0,4,0"});
    CHECK(s.dims().size() == 2 && std::abs(s.dims()[1]->Measurement() - 8) < 1e-9);
    s.run.start("Dimension", "Horizontal");
    s.type({"0,0,0", "0,0,8"});
    CHECK(s.run.active() && s.said.find("must differ") != std::string::npos);
    s.run.input(dn::Input::escape());
}


TEST(dimension_height_placing)
{
    // As in testfiles/标注/20261110-202533: the box's corner edge, 60.7191 high.
    Session s;
    // A slanting line point: the dimension still stands out straight along -x, as far as the point lies that way.
    s.type({"Dim", "-20.2845,-19.1003,0", "-20.2845,-19.1003,60.7191", "-30.2845,-25.1003,0"});
    CHECK(s.dims().size() == 1);
    if (s.dims().size() == 1) {
        ON_3dPoint a1, a2;
        s.dims()[0]->Get3dPoints(nullptr, nullptr, &a1, &a2, nullptr, nullptr);
        CHECK(std::abs(a1.x - (-30.2845)) < 1e-6 && std::abs(a1.y - (-19.1003)) < 1e-6);
        CHECK(std::abs(s.dims()[0]->Measurement() - 60.7191) < 1e-9);
    }
    // A distance typed in: 12 out (along -x when nothing showed another way).
    s.type({"Dim", "-20.2845,-19.1003,0", "-20.2845,-19.1003,60.7191", "12"});
    CHECK(s.dims().size() == 2);
    if (s.dims().size() == 2) {
        ON_3dPoint a1;
        s.dims()[1]->Get3dPoints(nullptr, nullptr, &a1, nullptr, nullptr, nullptr);
        CHECK(std::abs(a1.x - (-32.2845)) < 1e-6 && std::abs(a1.y - (-19.1003)) < 1e-6);
    }
    // The preview shows which way and how far, and a number then goes that way: towards -y here.
    s.type({"Dim", "-20.2845,-19.1003,0", "-20.2845,-19.1003,60.7191"});
    const dn::Preview pv = s.run.preview(P(-21, -40, 0));
    CHECK(pv.readout.find("off 20.90") != std::string::npos);
    s.type({"5"});
    CHECK(s.dims().size() == 3);
    if (s.dims().size() == 3) {
        ON_3dPoint a1;
        s.dims()[2]->Get3dPoints(nullptr, nullptr, &a1, nullptr, nullptr, nullptr);
        CHECK(std::abs(a1.x - (-20.2845)) < 1e-6 && std::abs(a1.y - (-24.1003)) < 1e-6);
    }
}

// ---- section 7 (the user, 2026-12-28): dimensions on an elevation made in a Perspective view.

namespace {
// A Perspective view: the mouse at the pixel where `world` is seen (over nothing, unless it is a snap's point).
struct Eye {
    ON_3dPoint eye;
    ON_3dVector look;
    Eye(const ON_3dPoint& e, const ON_3dPoint& target) : eye(e), look(target - e) { look.Unitize(); }
    ON_3dPoint point(dn::CommandRunner& run, const ON_3dPoint& world, bool snap) const
    {
        const ON_Line ray(eye, world);
        run.setCursorRay(ray, {});
        run.setCursorView(look, snap);
        if (snap) return world;
        double t = 0;  // as the window: where the ray meets the construction plane, else somewhere on it
        if (ON_Intersect(ray, ON_xy_plane, &t) && t > 0) return ray.PointAt(t);
        return ray.PointAt(2);
    }
    dn::Preview over(dn::CommandRunner& run, const ON_3dPoint& world, bool snap = false) const
    {
        const ON_3dPoint p = point(run, world, snap);
        return run.preview(p);
    }
    void click(dn::CommandRunner& run, const ON_3dPoint& world, bool snap = false) const
    {
        const ON_3dPoint p = point(run, world, snap);
        run.input(dn::Input::picked(p));
    }
};
// The dimension line's two ends.
std::pair<ON_3dPoint, ON_3dPoint> lineOf(const ON_DimLinear& d)
{
    const auto dr = dn::dimensionDrawing(d, dn::defaultDimStyle());
    return {dr.lines[2][0], dr.lines[2][1]};
}
bool at(const ON_3dPoint& a, const ON_3dPoint& b) { return a.DistanceTo(b) < 1e-6; }
// Reads the right way round from the eye: its normal towards the viewer.
bool facing(const ON_DimLinear& d, const Eye& e) { return d.Plane().zaxis * e.look < 0; }
}  // namespace

TEST(dimension_7_width_on_a_wall)
{
    // A wall 600 x 400 at y = 100, seen from the front left, a little above.
    Session s;
    s.type({"Box", "0,100,0", "600,110,0", "400"});
    CHECK(s.doc.objects().size() == 1);
    const Eye e(P(-500, -1500, 900), P(300, 100, 200));
    // Its top edge, pulled up over the sky or the floor behind: the line where the cursor is, 80 above, in the wall's plane.
    s.type({"Dim"});
    e.click(s.run, P(0, 100, 400), true);
    e.click(s.run, P(600, 100, 400), true);
    const dn::Preview pv = e.over(s.run, P(250, 100, 480));
    CHECK(pv.readout == "600.00   off 80.00");
    e.click(s.run, P(250, 100, 480));
    CHECK(!s.run.active() && s.dims().size() == 1);
    if (s.dims().size() == 1) {
        const auto [a, b] = lineOf(*s.dims()[0]);
        CHECK(at(a, P(0, 100, 480)) && at(b, P(600, 100, 480)));
        CHECK(std::abs(s.dims()[0]->Measurement() - 600) < 1e-9 && facing(*s.dims()[0], e));
        CHECK(s.dims()[0]->Plane().yaxis.z > 0.999);
    }
    // The two ends of a slant on the wall: pulled up its width, pulled aside its height; DimAligned its length.
    for (const auto& [kind, mouse, length] : {std::tuple{"Dim", P(200, 100, 500), 300.0}, std::tuple{"Dim", P(-90, 100, 150), 400.0},
                                              std::tuple{"DimAligned", P(100, 100, 300), 500.0}}) {
        const size_t before = s.dims().size();
        s.type({kind});
        e.click(s.run, P(0, 100, 0), true);
        e.click(s.run, P(300, 100, 400), true);
        e.click(s.run, mouse);
        CHECK(s.dims().size() == before + 1);
        const auto* d = s.dims().back();
        CHECK(std::abs(d->Measurement() - length) < 1e-9 && std::abs(d->Plane().zaxis.y) > 0.999999 && facing(*d, e));
    }
    // From behind, it is read from behind.
    const Eye back(P(900, 1500, 700), P(300, 100, 200));
    s.type({"Dim"});
    back.click(s.run, P(0, 110, 400), true);
    back.click(s.run, P(600, 110, 400), true);
    back.click(s.run, P(250, 110, 460));
    CHECK(facing(*s.dims().back(), back) && std::abs(lineOf(*s.dims().back()).first.z - 460) < 1e-6);
}

TEST(dimension_7_height_beside_a_wall)
{
    Session s;
    s.type({"Box", "0,100,0", "600,110,0", "400"});
    const Eye e(P(-500, -1500, 900), P(300, 100, 200));
    // The left edge pulled to the left: beside the wall, in its plane, where the cursor is.
    s.type({"Dim"});
    e.click(s.run, P(0, 100, 0), true);
    e.click(s.run, P(0, 100, 400), true);
    e.click(s.run, P(-70, 100, 220));
    CHECK(s.dims().size() == 1);
    auto [a, b] = lineOf(*s.dims().back());
    CHECK(std::abs(a.x + 70) < 1e-6 && std::abs(a.y - 100) < 1e-6 && std::abs(b.x + 70) < 1e-6 && std::abs(std::abs(a.z - b.z) - 400) < 1e-6);
    CHECK(facing(*s.dims().back(), e));
    // Vertical works too, and a distance typed goes the way last shown.
    s.run.start("Dimension", "Vertical");
    e.click(s.run, P(600, 100, 0), true);
    e.click(s.run, P(600, 100, 400), true);
    CHECK(e.over(s.run, P(680, 100, 200)).readout == "400.00   off 80.00");
    s.type({"50"});
    CHECK(s.dims().size() == 2 && std::abs(lineOf(*s.dims().back()).first.x - 650) < 1e-6);
    // Continue: on up the wall in one row, and the line of another dimension snapped to brings this one level with it.
    s.run.start("Dim", "Continue");
    e.click(s.run, P(0, 100, 0), true);
    e.click(s.run, P(0, 100, 100), true);
    e.click(s.run, P(-70, 100, 0), true);
    e.click(s.run, P(0, 100, 250), true);
    e.click(s.run, P(0, 100, 400), true);
    s.type({""});
    CHECK(s.dims().size() == 5);
    double total = 0;
    for (size_t i = 2; i < s.dims().size(); ++i) {
        total += s.dims()[i]->Measurement();
        CHECK(std::abs(lineOf(*s.dims()[i]).first.x + 70) < 1e-6 && std::abs(lineOf(*s.dims()[i]).first.y - 100) < 1e-6);
    }
    CHECK(std::abs(total - 400) < 1e-9);
}

TEST(dimension_7_a_turned_wall_and_blocks)
{
    // A wall turned 30 degrees: its own plane, its true width, though the second point is on a pier 5 in front of it.
    Session s;
    s.type({"Box", "0,0,0", "600,10,0", "400"});
    s.doc.setSelection({s.doc.objects().front().id});
    s.type({"Rotate", "0,0,0", "30"});
    const double c = std::cos(ON_PI / 6), n = std::sin(ON_PI / 6);
    auto W = [&](double along, double out, double z) { return P(along * c + out * n, along * n - out * c, z); };
    const Eye e(W(-300, 1500, 700), W(300, 0, 200));
    s.type({"Dim"});
    e.click(s.run, W(0, 0, 300), true);
    e.click(s.run, W(500, 5, 300), true);
    e.click(s.run, W(250, 0, 450));
    CHECK(s.dims().size() == 1);
    CHECK(std::abs(s.dims().back()->Measurement() - 500) < 1e-6 && std::abs(lineOf(*s.dims().back()).first.z - 450) < 1e-6);
    // Its edge's height, beside it along the wall.
    s.type({"Dim"});
    e.click(s.run, W(0, 0, 0), true);
    e.click(s.run, W(0, 0, 400), true);
    e.click(s.run, W(-60, 0, 200));
    CHECK(s.dims().size() == 2 && at(lineOf(*s.dims().back()).first - ON_3dVector(0, 0, lineOf(*s.dims().back()).first.z), W(-60, 0, 0)));
}

TEST(dimension_7_flat_or_upright)
{
    const Eye e(P(-500, -1500, 900), P(300, 100, 200));
    Session s;
    // On the ground: flat, as ever.
    s.type({"Dim"});
    e.click(s.run, P(0, 0, 0), true);
    e.click(s.run, P(600, 0, 0), true);
    CHECK(s.run.prompt().tabTyped == "Plane=Upright" && s.run.prompt().options.size() == 1);
    e.click(s.run, P(300, -90, 0));
    CHECK(s.dims().size() == 1 && std::abs(s.dims()[0]->Plane().zaxis.z) > 0.999 && std::abs(lineOf(*s.dims()[0]).first.y + 90) < 1e-6);
    // Tab: upright. And back.
    s.type({"Dim"});
    e.click(s.run, P(0, 0, 0), true);
    e.click(s.run, P(600, 0, 0), true);
    s.type({s.run.prompt().tabTyped.c_str()});
    CHECK(s.run.prompt().tabTyped == "Plane=Flat");
    e.click(s.run, P(300, 0, 70));
    CHECK(s.dims().size() == 2 && at(lineOf(*s.dims()[1]).first, P(0, 0, 70)));
    // Given with the command's name; at the points' own height.
    s.run.holdOptions({{"Plane", "Flat"}});
    s.run.start("Dim");
    e.click(s.run, P(0, 0, 300), true);
    e.click(s.run, P(600, 0, 300), true);
    e.click(s.run, P(300, -50, 300));
    CHECK(s.dims().size() == 3 && at(lineOf(*s.dims()[2]).first, P(0, -50, 300)));
    // A point snapped to above the ground takes the plane through it.
    s.type({"Dim"});
    e.click(s.run, P(0, 0, 0), true);
    e.click(s.run, P(600, 0, 0), true);
    e.click(s.run, P(0, 0, 70), true);
    CHECK(s.dims().size() == 4 && at(lineOf(*s.dims()[3]).first, P(0, 0, 70)));
    // Level points pulled aside still have their length (nothing was shown there).
    s.type({"Dim", "0,0,0", "30,0,0", "45,0,0"});
    CHECK(s.dims().size() == 5 && std::abs(s.dims()[4]->Measurement() - 30) < 1e-9);
    // Typed in space: where the points are, not on the ground under them.
    s.type({"Dim", "0,0,300", "600,0,300", "300,0,350"});
    CHECK(s.dims().size() == 6 && at(lineOf(*s.dims()[5]).first, P(0, 0, 350)));
    // Straight down from above (a Top view) everything is measured in the construction plane as before.
    const Eye top(P(300, 0, 5000), P(300, 0, 0));
    s.type({"Dim"});
    top.click(s.run, P(0, 0, 300), true);
    top.click(s.run, P(600, 40, 0), true);
    CHECK(s.run.prompt().options.empty());
    top.click(s.run, P(300, 200, 0));
    CHECK(s.dims().size() == 7 && std::abs(s.dims()[6]->Plane().zaxis.z) > 0.999 && std::abs(s.dims()[6]->Measurement() - 600) < 1e-9);
}

TEST(dimension_7_pulled_out_level)
{
    // The user, 2026-12-28 (a screenshot): the short top edge of a cabinet, its dimension wanted out level, to the right or
    // back over the top; it only ever stood up.
    using P = ON_3dPoint;
    const Eye e(P(-300, -1500, 2200), P(500, 150, 700));
    Session s;
    s.type({"Box", "0,0,0", "900,300,0", "1300"});
    auto pull = [&](const P& to) {
        const size_t n = s.dims().size();
        s.type({"Dim"});
        e.click(s.run, P(900, 0, 1300), true);
        e.click(s.run, P(900, 300, 1300), true);
        e.click(s.run, to);
        CHECK(s.dims().size() == n + 1);
        CHECK(std::abs(s.dims().back()->Measurement() - 300) < 1e-6);
        return lineOf(*s.dims().back()).first;
    };
    CHECK(at(pull(P(1300, 150, 1300)), P(1300, 0, 1300)));  // to the right
    CHECK(at(pull(P(500, 150, 1300)), P(500, 0, 1300)));    // over the top
    CHECK(at(pull(P(900, 150, 1500)), P(900, 0, 1500)));    // up: standing
    CHECK(at(pull(P(900, 40, 1700)), P(900, 0, 1700)));     // near one end too
    CHECK(at(pull(P(1050, 150, 1300)), P(1050, 0, 1300)));  // a little way, straight out from its middle
    {
        // Snapped somewhere along an edge behind (Near): the plane is the cursor's, its line where the cursor is.
        dn::DimCursor c;
        const P eye(-300, -1500, 2200), to(900, 150, 1500);
        c.ray = ON_Line(eye, to), c.look = to - eye, c.exact = c.loose = true;
        c.point = P(700, 300, 1300);
        const auto put = dn::placeDimension(dn::DimKind::Auto, dn::DimPlaneMode::Auto, ON_xy_plane, P(900, 0, 1300), P(900, 300, 1300), c, {}, 0.001);
        CHECK(put.upright && at(put.linePoint, to));
        c.point = P(900, 80, 1500);  // along a dimension standing there: level with it
        CHECK(at(dn::placeDimension(dn::DimKind::Auto, dn::DimPlaneMode::Auto, ON_xy_plane, P(900, 0, 1300), P(900, 300, 1300), c, {}, 0.001).linePoint, c.point));
    }
    // A long top edge at the front, pulled up near its ends: standing.
    for (double x : {20.0, 450.0, 880.0}) {
        s.type({"Dim"});
        e.click(s.run, P(0, 0, 1300), true);
        e.click(s.run, P(900, 0, 1300), true);
        e.click(s.run, P(x, 0, 1420));
        CHECK(at(lineOf(*s.dims().back()).first, P(0, 0, 1420)));
    }
    // Tab keeps it as wanted, whichever way it is pulled.
    s.type({"Dim"});
    e.click(s.run, P(900, 0, 1300), true);
    e.click(s.run, P(900, 300, 1300), true);
    s.type({"Plane=Upright"});
    e.click(s.run, P(900, 500, 1500));
    CHECK(at(lineOf(*s.dims().back()).first, P(900, 0, 1500)));
}

TEST(dimension_7_snap_to_dimension_lines)
{
    // The user, 2026-12-28: the lines of a dimension could not be snapped to. Front view, one pixel a unit.
    Session s;
    s.type({"Dim", "0,0,0", "600,0,0", "300,0,100"});
    ON_Plane front(P(0, 0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1));
    CHECK(s.dims().size() == 1 && std::abs(s.dims()[0]->Plane().zaxis.y) > 0.999);
    const dn::Projector proj = [](const ON_3dPoint& p) { return ON_2dPoint(p.x, -p.z); };
    dn::SnapSettings set;
    set.on = {dn::SnapKind::End, dn::SnapKind::Mid, dn::SnapKind::Near, dn::SnapKind::Int};
    auto snap = [&](double x, double z) { return dn::findSnap(s.doc, proj, ON_2dPoint(x, -z), set); };
    auto r = snap(3, 98);
    CHECK((r.kind == dn::SnapKind::End || r.kind == dn::SnapKind::Int) && at(r.point, P(0, 0, 100)));
    r = snap(598, 103);
    CHECK(at(r.point, P(600, 0, 100)));
    r = snap(303, 97);
    CHECK(r.kind == dn::SnapKind::Mid && at(r.point, P(300, 0, 100)));
    r = snap(150, 104);
    CHECK(r.kind == dn::SnapKind::Near && at(r.point, P(150, 0, 100)));
    r = snap(4, 50);  // an extension line: along it, and its foot (a gap off the point) is no End
    CHECK(r.kind == dn::SnapKind::Near && at(r.point, P(0, 0, 50)));
    r = snap(1, 2);
    CHECK(r.kind == dn::SnapKind::Near);
    // The point measured itself wins there.
    s.type({"Line", "0,0,0", "600,0,0"});
    r = snap(1, 2);
    CHECK(r.kind == dn::SnapKind::End && at(r.point, P(0, 0, 0)));
    // Hidden: none. Angle's arc and a leader's points too.
    s.type({"SelAll"});
    s.type({"Hide"});
    CHECK(!snap(303, 97));
    auto a = dn::makePointsAngleDimension(P(1000, 0, 0), P(1100, 0, 0), P(1000, 0, 100), P(1000 + 60 * std::sqrt(0.5), 0, 60 * std::sqrt(0.5)));
    CHECK(bool(a));
    if (a) s.doc.add(*a);
    r = snap(1059, 2);
    CHECK(r.kind == dn::SnapKind::End && at(r.point, P(1060, 0, 0)));
}

namespace {
// The points shown, one of them dragged to a place, and the drawing after it.
const ON_Geometry* dragged(Session& s, dn::ObjectId id, int point, const ON_3dPoint& to)
{
    const auto pts = dn::controlPoints(*s.doc.find(id)->geometry);
    if (point >= int(pts.size())) return nullptr;
    auto g = dn::withPointsTransformed(*s.doc.find(id)->geometry, {point}, ON_Xform::TranslationTransformation(to - pts[size_t(point)]));
    if (!g || !s.doc.replace(id, *g)) return nullptr;
    return s.doc.find(id)->geometry.get();
}
}  // namespace

TEST(dimension_8_points_of_a_linear_one)
{
    // The user, 2026-12-28: a dimension should have control points too. Standing on a wall at y 100.
    using P = ON_3dPoint;
    Session s;
    s.type({"Dim", "0,100,400", "600,100,400", "300,100,460"});
    CHECK(s.dims().size() == 1);
    const auto id = s.doc.objects().back().id;
    s.doc.setSelection({id});
    s.type({"PointsOn"});
    CHECK(s.doc.pointsOn(id));
    const auto pts = dn::controlPoints(*s.doc.find(id)->geometry);
    CHECK(pts.size() == 5 && dn::controlPolygons(*s.doc.find(id)->geometry).empty());
    auto d = [&] { return ON_DimLinear::Cast(s.doc.find(id)->geometry.get()); };
    const int far = pts[1].x > pts[0].x ? 1 : 0, near = 1 - far;
    CHECK(at(pts[size_t(far)], P(600, 100, 400)) && at(pts[size_t(2 + far)], P(600, 100, 460)));
    // A measured point: the length follows, the line stays level.
    CHECK(dragged(s, id, far, P(500, 100, 300)) && std::abs(d()->Measurement() - 500) < 1e-6 && std::abs(lineOf(*d()).first.z - 460) < 1e-6);
    // Off the wall: taken back onto it.
    CHECK(dragged(s, id, near, P(100, 50, 400)) && std::abs(d()->Measurement() - 400) < 1e-6 && std::abs(d()->Plane().DistanceTo(P(0, 100, 0))) < 1e-6);
    // The line, by either end, to the other side as well.
    for (int k : {2, 3}) {
        const double z = k == 2 ? 520 : 250;
        CHECK(dragged(s, id, k, P(777, 100, z)) && std::abs(lineOf(*d()).first.z - z) < 1e-6 && std::abs(d()->Measurement() - 400) < 1e-6);
    }
    // The number: where it is put; it goes along with the line afterwards, and DimRecenterText puts it back.
    CHECK(dragged(s, id, 4, P(550, 100, 230)) && dn::dimensionTextMoved(*d()));
    CHECK(at(dn::dimensionDrawing(*d(), dn::defaultDimStyle()).textCenter, P(550, 100, 230)));
    CHECK(dragged(s, id, 2, P(0, 100, 270)) && at(dn::dimensionDrawing(*d(), dn::defaultDimStyle()).textCenter, P(550, 100, 250)));
    // Both points in one place: nothing changes, and it says why.
    const auto now = dn::controlPoints(*d());
    CHECK(!dragged(s, id, 0, now[1]) && dn::pointsNotMovedWhy().find("no length") != std::string::npos);
    // All of them: the whole dimension, out of its plane too.
    auto g = dn::withPointsTransformed(*d(), {0, 1, 2, 3, 4}, ON_Xform::TranslationTransformation(ON_3dVector(10, 40, 5)));
    CHECK(g && std::abs(ON_DimLinear::Cast(g.get())->Plane().DistanceTo(P(0, 140, 0))) < 1e-6);
    // The style and what is kept with it stay.
    auto own = std::make_unique<ON_DimLinear>(*d());
    own->SetDimensionStyleId(dn::standardAnnotationStyles()[1]->Id());
    own->SetUserString(L"key", L"value");
    auto after = dn::withPointsTransformed(*own, {far}, ON_Xform::TranslationTransformation(ON_3dVector(30, 0, 0)));
    ON_wString kept;
    CHECK(after && ON_DimLinear::Cast(after.get())->DimensionStyleId() == own->DimensionStyleId() && after->GetUserString(L"key", kept) && kept == L"value");
    // Aligned: it turns with its points, as far off as before.
    s.type({"DimAligned", "0,0,0", "300,0,0", "150,40,0"});
    const auto al = s.doc.objects().back().id;
    CHECK(dragged(s, al, 1, P(0, 300, 0)) || dragged(s, al, 0, P(0, 300, 0)));
    const auto* a = ON_DimLinear::Cast(s.doc.find(al)->geometry.get());
    const auto line = lineOf(*a);
    const ON_Line measured(dn::controlPoints(*a)[0], dn::controlPoints(*a)[1]);
    CHECK(std::abs(a->Measurement() - measured.Length()) < 1e-6 && std::abs(measured.MinimumDistanceTo(ON_Line(line.first, line.second)) - 40) < 1e-6);
}

TEST(dimension_8_points_of_the_others)
{
    using P = ON_3dPoint;
    Session s;
    const ON_Circle c(ON_xy_plane, P(0, 0, 0), 50);
    const auto r = s.doc.add(*dn::makeRadialDimension(false, c, P(100, 0, 0)));
    auto radius = [&] { return ON_DimRadial::Cast(s.doc.find(r)->geometry.get()); };
    CHECK(dn::controlPoints(*radius()).size() == 3);
    CHECK(dragged(s, r, 2, P(0, 90, 0)) && std::abs(radius()->Measurement() - 50) < 1e-9 && at(dn::controlPoints(*radius())[1], P(0, 50, 0)));
    CHECK(dragged(s, r, 1, P(0, 70, 0)) && std::abs(radius()->Measurement() - 70) < 1e-9);
    CHECK(dragged(s, r, 0, P(10, 0, 0)) && std::abs(radius()->Measurement() - 70) < 1e-9);
    const auto g = s.doc.add(*dn::makePointsAngleDimension(P(0, 0, 0), P(100, 0, 0), P(0, 100, 0), P(40, 40, 0)));
    auto angle = [&] { return ON_DimAngular::Cast(s.doc.find(g)->geometry.get()); };
    CHECK(dn::controlPoints(*angle()).size() == 5 && std::abs(angle()->Measurement() - ON_PI / 2) < 1e-9);
    const double out = angle()->Radius();
    CHECK(dragged(s, g, 2, P(-100, 100, 0)) && std::abs(angle()->Measurement() - 0.75 * ON_PI) < 1e-9 && std::abs(angle()->Radius() - out) < 1e-6);
    CHECK(dragged(s, g, 3, P(20, 60, 0)) && std::abs(angle()->Radius() - std::hypot(20.0, 60.0)) < 1e-6 && std::abs(angle()->Measurement() - 0.75 * ON_PI) < 1e-9);
    const auto o = s.doc.add(*dn::makeOrdinateDimension(ON_xy_plane, P(0, 0, 0), P(30, 10, 0), P(30, 60, 0), dn::OrdinateAxis::X));
    CHECK(dragged(s, o, 0, P(45, 10, 0)) && std::abs(ON_DimOrdinate::Cast(s.doc.find(o)->geometry.get())->Measurement() - 45) < 1e-9);
    const auto l = s.doc.add(*dn::makeLeader({P(0, 0, 0), P(10, 10, 0), P(30, 10, 0)}, ON_xy_plane, "Oak"));
    CHECK(dn::controlPoints(*s.doc.find(l)->geometry).size() == 3 && dragged(s, l, 0, P(-5, 0, 0)) &&
          at(dn::controlPoints(*s.doc.find(l)->geometry)[0], P(-5, 0, 0)) && dn::annotationText(*s.doc.find(l)->geometry) == "Oak");
    // Text has none: PointsOn says so instead of turning on nothing.
    CHECK(dn::controlPoints(*dn::makeText("A", ON_xy_plane)).empty());
}
