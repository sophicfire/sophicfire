// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Linear dimensions (docs/commands/dim_linear.md, section 5).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Dimension.h"
#include "core/Document.h"
#include "core/File3dm.h"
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
