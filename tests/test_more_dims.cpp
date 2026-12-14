// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// DimRotated, DimOrdinate, DimCurveLength, DimArea, Centermark, DimRecenterText (docs/commands/more_dims.md, section 5).
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Dimension.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/MoreDims.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const ON_DimStyle& St() { return dn::defaultDimStyle(); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    template <class T> std::vector<const T*> all() const
    {
        std::vector<const T*> out;
        for (const auto& o : doc.objects())
            if (const auto* d = T::Cast(o.geometry.get())) out.push_back(d);
        return out;
    }
};

std::string leaderText(const ON_Leader& l)
{
    ON_wString w = l.PlainText();
    ON_String s(w);
    return std::string(static_cast<const char*>(s));
}
}  // namespace

// Row 1: (0,0)-(10,10), angle 0: 10. Other angles measure along them.
TEST(more_dims_rotated)
{
    auto d = dn::makeRotatedDimension(ON_xy_plane, 0, P(0, 0), P(10, 10), P(5, 15));
    CHECK(d && std::abs(d->Measurement() - 10) < 1e-9);
    if (d) CHECK(dn::anyDimensionDrawing(*d, St()).text == "10.00");
    auto d45 = dn::makeRotatedDimension(ON_xy_plane, ON_PI / 4, P(0, 0), P(10, 10), P(0, 10));
    CHECK(d45 && std::abs(d45->Measurement() - std::sqrt(200.0)) < 1e-9);
    auto d30 = dn::makeRotatedDimension(ON_xy_plane, ON_PI / 6, P(0, 0), P(10, 0), P(0, 10));
    CHECK(d30 && std::abs(d30->Measurement() - 10 * std::cos(ON_PI / 6)) < 1e-9);
    // Square to the angle: nothing.
    CHECK(!dn::makeRotatedDimension(ON_xy_plane, ON_PI / 2, P(0, 0), P(10, 0), P(5, 5)));

    Session s;
    s.run.typed("DimRotated");
    s.run.typed("0");
    for (const char* t : {"0,0,0", "10,10,0", "5,15,0"}) s.run.typed(t);
    CHECK(!s.run.active() && s.all<ON_DimLinear>().size() == 1 && std::abs(s.all<ON_DimLinear>()[0]->Measurement() - 10) < 1e-9);
    // The angle from two points: 45 degrees.
    s.run.typed("DimRotated");
    for (const char* t : {"0,0,0", "1,1,0", "0,0,0", "10,10,0", "0,10,0"}) s.run.typed(t);
    CHECK(s.all<ON_DimLinear>().size() == 2 && std::abs(s.all<ON_DimLinear>()[1]->Measurement() - std::sqrt(200.0)) < 1e-9);
    s.run.typed("Undo");
    CHECK(s.all<ON_DimLinear>().size() == 1);
}

// Row 2: (25,40), pulled across: 25; pulled up: 40. XDatum / YDatum force the axis; Base moves the base point.
TEST(more_dims_ordinate)
{
    auto x = dn::makeOrdinateDimension(ON_xy_plane, P(0, 0), P(25, 40), P(45, 42));
    CHECK(x && x->GetMeasuredDirection() == ON_DimOrdinate::MeasuredDirection::Xaxis && std::abs(x->Measurement() - 25) < 1e-9);
    if (x) CHECK(dn::anyDimensionDrawing(*x, St()).text == "25.00");
    auto y = dn::makeOrdinateDimension(ON_xy_plane, P(0, 0), P(25, 40), P(27, 60));
    CHECK(y && y->GetMeasuredDirection() == ON_DimOrdinate::MeasuredDirection::Yaxis && std::abs(y->Measurement() - 40) < 1e-9);
    if (y) CHECK(dn::anyDimensionDrawing(*y, St()).text == "40.00");
    auto forced = dn::makeOrdinateDimension(ON_xy_plane, P(0, 0), P(25, 40), P(45, 42), dn::OrdinateAxis::Y);
    CHECK(forced && std::abs(forced->Measurement() - 40) < 1e-9);
    // The drawing: a leader from just off the point to the leader point.
    if (x) {
        const dn::DimDrawing dr = dn::anyDimensionDrawing(*x, St());
        CHECK(dr.lines.size() == 1 && dr.lines[0].back().DistanceTo(P(45, 42)) < 1e-9);
    }

    Session s;
    s.run.typed("DimOrdinate");
    s.run.typed("25,40,0");
    s.run.typed("45,40,0");
    s.run.typed("DimOrdinate");
    s.run.typed("25,40,0");
    s.run.typed("25,60,0");
    s.run.typed("DimOrdinate");
    s.run.typed("XDatum");
    s.run.typed("25,40,0");
    s.run.typed("25,60,0");  // pulled up, but X forced
    s.run.typed("DimOrdinate");
    s.run.typed("Base");
    s.run.typed("5,10,0");
    s.run.typed("25,40,0");
    s.run.typed("45,40,0");
    const auto o = s.all<ON_DimOrdinate>();
    CHECK(o.size() == 4);
    if (o.size() == 4) {
        CHECK(std::abs(o[0]->Measurement() - 25) < 1e-9);
        CHECK(std::abs(o[1]->Measurement() - 40) < 1e-9);
        CHECK(std::abs(o[2]->Measurement() - 25) < 1e-9);
        CHECK(std::abs(o[3]->Measurement() - 20) < 1e-9);
    }
}

// Row 3: a half circle of radius 10: 31.42, written beside the curve.
TEST(more_dims_curve_length)
{
    const ON_ArcCurve half(ON_Arc(ON_Circle(P(0, 0), 10), ON_Interval(0, ON_PI)));
    CHECK(dn::curveLengthText(half) == "31.42");
    auto l = dn::makeCurveLengthDimension(half, ON_xy_plane, P(0, 13), dn::curveLengthText(half));
    CHECK(l != nullptr);
    if (l) {
        CHECK(leaderText(*l) == "31.42");
        // Its points run 3 out from the arc, all the way along.
        bool beside = l->PointCount() > 10;
        for (unsigned i = 0; i < l->PointCount(); ++i) {
            ON_3dPoint q;
            l->Point3d(i, q);
            beside = beside && std::abs(q.DistanceTo(P(0, 0)) - 13) < 1e-6;
        }
        CHECK(beside);
    }
    Session s;
    const auto c = s.doc.add(half);
    s.run.typed("DimCurveLength");
    s.run.input(dn::Input::pickedCurve(c, P(0, 10)));
    s.run.typed("0,13,0");
    const auto ls = s.all<ON_Leader>();
    CHECK(!s.run.active() && ls.size() == 1 && leaderText(*ls[0]) == "31.42");
}

// Row 4: a 10 x 20 rectangle: 200 mm².
TEST(more_dims_area)
{
    Session s;
    s.doc.setUnits(ON::LengthUnitSystem::Millimeters);
    ON_Polyline r;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 20), P(0, 20), P(0, 0)}) r.Append(p);
    const auto id = s.doc.add(ON_PolylineCurve(r));
    s.doc.setSelection({id});
    s.run.typed("DimArea");
    s.run.typed("5,10,0");
    s.run.typed("20,30,0");
    const auto ls = s.all<ON_Leader>();
    CHECK(!s.run.active() && ls.size() == 1 && leaderText(*ls[0]) == "200.00 mm\xC2\xB2");
    // An open curve has none.
    CHECK(!dn::areaOf(ON_LineCurve(P(0, 0), P(1, 0)), 0.001));
    // A planar surface does.
    ON_Brep b;
    ON_NurbsSurface ns(3, false, 2, 2, 2, 2);
    ns.MakeClampedUniformKnotVector(0, 1);
    ns.MakeClampedUniformKnotVector(1, 1);
    ns.SetCV(0, 0, P(0, 0)), ns.SetCV(1, 0, P(10, 0)), ns.SetCV(0, 1, P(0, 20)), ns.SetCV(1, 1, P(10, 20));
    ON_Surface* srf = new ON_NurbsSurface(ns);
    b.Create(srf);
    const auto a = dn::areaOf(b, 0.001);
    CHECK(a && std::abs(*a - 200) < 1e-6);
}

// Row 5: a centre mark at the circle's centre; Extend runs its lines out past the circle.
TEST(more_dims_centermark)
{
    auto m = dn::makeCentermark(ON_Circle(P(3, 4), 10), false);
    CHECK(m != nullptr);
    if (m) {
        const dn::DimDrawing dr = dn::anyDimensionDrawing(*m, St());
        CHECK(dr.lines.size() == 2 && dr.text.empty());
        bool through = dr.lines.size() == 2;
        for (const auto& l : dr.lines) through = through && (0.5 * (l.front() + l.back())).DistanceTo(P(3, 4)) < 1e-9;
        CHECK(through);
    }
    auto e = dn::makeCentermark(ON_Circle(P(3, 4), 10), true);
    if (e) {
        const dn::DimDrawing dr = dn::anyDimensionDrawing(*e, St());
        double reach = 0;
        for (const auto& l : dr.lines) reach = std::max(reach, l.back().DistanceTo(P(3, 4)));
        CHECK(dr.lines.size() == 6 && reach > 10);
    }
    Session s;
    const auto c = s.doc.add(ON_ArcCurve(ON_Circle(P(3, 4), 10)));
    const auto a = s.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(P(40, 0), 5), ON_Interval(0, ON_PI / 2))));
    const auto line = s.doc.add(ON_LineCurve(P(0, 50), P(10, 50)));
    s.run.typed("Centermark");
    s.run.input(dn::Input::pickedCurve(line, P(5, 50)));
    CHECK(s.said.find("circle") != std::string::npos);
    s.run.input(dn::Input::pickedCurve(c, P(13, 4)));
    s.run.input(dn::Input::pickedCurve(a, P(45, 0)));
    s.run.input(dn::Input::enter());
    const auto ms = s.all<ON_Centermark>();
    CHECK(!s.run.active() && ms.size() == 2);
    if (ms.size() == 2) {
        CHECK(ms[0]->Plane().origin.DistanceTo(P(3, 4)) < 1e-9 && std::abs(ms[0]->Radius() - 10) < 1e-9);
        CHECK(ms[1]->Plane().origin.DistanceTo(P(40, 0)) < 1e-9);
    }
    s.run.typed("Undo");  // one step
    CHECK(s.all<ON_Centermark>().empty());
}

// Row 7: a dimension's number dragged away; DimRecenterText puts it back.
TEST(more_dims_recenter_text)
{
    Session s;
    s.run.typed("Dim");
    for (const char* t : {"0,0,0", "10,0,0", "5,5,0"}) s.run.typed(t);
    s.run.typed("DimRadius");
    const auto c = s.doc.add(ON_ArcCurve(ON_Circle(P(50, 0), 5)));
    s.run.input(dn::Input::pickedCurve(c, P(55, 0)));
    s.run.typed("60,5,0");
    const auto lin = s.all<ON_DimLinear>();
    const auto rad = s.all<ON_DimRadial>();
    CHECK(lin.size() == 1 && rad.size() == 1);
    if (lin.size() != 1 || rad.size() != 1) return;
    const ON_3dPoint home = dn::anyDimensionDrawing(*lin[0], St()).textCenter;
    // Drag both numbers away.
    std::vector<dn::ObjectId> ids;
    for (const auto& o : s.doc.objects()) {
        auto* d = ON_Dimension::Cast(o.geometry.get());
        if (!d) continue;
        std::unique_ptr<ON_Geometry> g(d->Duplicate());
        dn::moveDimensionText(*ON_Dimension::Cast(g.get()), d == lin[0] ? P(30, 20) : P(80, 20));
        ids.push_back(o.id);
        s.doc.replace(o.id, *g);
    }
    const auto moved = s.all<ON_DimLinear>()[0];
    CHECK(dn::dimensionTextMoved(*moved) && dn::anyDimensionDrawing(*moved, St()).textCenter.DistanceTo(P(30, 20)) < 1e-9);
    s.doc.setSelection(ids);
    s.run.typed("DimRecenterText");
    CHECK(!s.run.active());
    const auto back = s.all<ON_DimLinear>()[0];
    CHECK(!dn::dimensionTextMoved(*back) && dn::anyDimensionDrawing(*back, St()).textCenter.DistanceTo(home) < 1e-9);
    CHECK(!dn::dimensionTextMoved(*s.all<ON_DimRadial>()[0]));
    s.run.typed("Undo");
    CHECK(dn::dimensionTextMoved(*s.all<ON_DimLinear>()[0]));
}

// Row 6: saved, and read back with openNURBS alone (as another program reads the file): every one there, the numbers
// right.
TEST(more_dims_file)
{
    Session s;
    s.doc.setUnits(ON::LengthUnitSystem::Millimeters);
    s.run.typed("DimRotated");
    s.run.typed("0");
    for (const char* t : {"0,0,0", "10,10,0", "5,15,0"}) s.run.typed(t);
    s.run.typed("DimOrdinate");
    s.run.typed("25,40,0");
    s.run.typed("45,40,0");
    s.run.typed("DimOrdinate");
    s.run.typed("25,40,0");
    s.run.typed("25,60,0");
    const auto half = s.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(P(100, 0), 10), ON_Interval(0, ON_PI))));
    s.run.typed("DimCurveLength");
    s.run.input(dn::Input::pickedCurve(half, P(100, 10)));
    s.run.typed("100,13,0");
    ON_Polyline r;
    for (const auto& p : {P(0, 100), P(10, 100), P(10, 120), P(0, 120), P(0, 100)}) r.Append(p);
    s.doc.setSelection({s.doc.add(ON_PolylineCurve(r))});
    s.run.typed("DimArea");
    s.run.typed("5,110,0");
    s.run.typed("20,130,0");
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(200, 0), 10)));
    s.run.typed("Centermark");
    s.run.input(dn::Input::pickedCurve(circle, P(210, 0)));
    s.run.input(dn::Input::enter());

    const char* keep = std::getenv("DNURBS_MOREDIMS_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_more_dims.3dm").string();
    CHECK(dn::write3dm(s.doc, file));
    ONX_Model model;
    CHECK(model.Read(file.c_str()));
    int rotated = 0, ordX = 0, ordY = 0, marks = 0;
    std::vector<std::string> words;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* mc = it.FirstComponent(); mc; mc = it.NextComponent()) {
        const auto* mg = ON_ModelGeometryComponent::Cast(mc);
        const ON_Geometry* g = mg ? mg->Geometry(nullptr) : nullptr;
        if (!g) continue;
        if (const auto* d = ON_DimLinear::Cast(g)) rotated += std::abs(d->Measurement() - 10) < 1e-9;
        if (const auto* d = ON_DimOrdinate::Cast(g)) {
            if (d->GetMeasuredDirection() == ON_DimOrdinate::MeasuredDirection::Xaxis && std::abs(d->Measurement() - 25) < 1e-9) ++ordX;
            if (d->GetMeasuredDirection() == ON_DimOrdinate::MeasuredDirection::Yaxis && std::abs(d->Measurement() - 40) < 1e-9) ++ordY;
        }
        if (const auto* d = ON_Centermark::Cast(g))
            marks += d->Plane().origin.DistanceTo(P(200, 0)) < 1e-9 && std::abs(d->Radius() - 10) < 1e-9;
        if (const auto* l = ON_Leader::Cast(g)) words.push_back(leaderText(*l));
    }
    CHECK(rotated == 1 && ordX == 1 && ordY == 1 && marks == 1);
    CHECK(words.size() == 2 && words[0] == "31.42" && words[1] == "200.00 mm\xC2\xB2");
    // And DNURBS reads them back as dimensions it shows.
    dn::Document back;
    CHECK(dn::read3dm(back, file));
    int shown = 0;
    for (const auto& o : back.objects()) shown += dn::isShownDimension(*o.geometry);
    CHECK(shown == 6);
    if (!keep) std::filesystem::remove(file);
}
