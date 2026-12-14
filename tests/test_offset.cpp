// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Offset (docs/commands/offset.md).
#include <cmath>
#include <chrono>
#include <cstdio>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Offset.h"
#include "testing.h"
#include "timing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double kTol = 0.001;

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }  // every line
    void pick(const ON_3dPoint& p) { run.input(dn::Input::picked(p)); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Curve* last() const { return doc.objects().empty() ? nullptr : ON_Curve::Cast(doc.objects().back().geometry.get()); }
    // Offset the curve: select it, run Offset with these inputs, click at `side`.
    void offset(dn::ObjectId id, std::initializer_list<const char*> opts, const ON_3dPoint& side)
    {
        doc.setSelection({id});
        type({"Offset"});
        type(opts);
        pick(side);
    }
};

std::unique_ptr<ON_Curve> polyline(std::initializer_list<ON_3dPoint> pts)
{
    ON_Polyline pl;
    for (const auto& p : pts) pl.Append(p);
    return std::make_unique<ON_PolylineCurve>(pl);
}

// Every point of `off` is `d` from `c` (within tol), sampled densely; distances to `c` piece by piece
// (a nearest point just past a corner is found on its own segment).
double worstDistanceError(const ON_Curve& off, const ON_Curve& c, double d)
{
    const auto pieces = dn::explodeCurve(c, kTol);
    double worst = 0;
    for (int i = 0; i <= 400; ++i) {
        const ON_3dPoint p = off.PointAt(off.Domain().ParameterAt(i / 400.0));
        double best = 1e300;
        for (const auto& s : pieces) best = std::min(best, s->PointAt(dn::closestParameter(*s, p)).DistanceTo(p));
        worst = std::max(worst, std::abs(best - d));
    }
    return worst;
}

std::vector<ON_3dPoint> vertices(const ON_Curve* c)
{
    std::vector<ON_3dPoint> v;
    if (const auto* pl = c ? ON_PolylineCurve::Cast(c) : nullptr)
        for (int i = 0; i < pl->m_pline.Count(); ++i) v.push_back(pl->m_pline[i]);
    return v;
}
bool sameBox(const ON_Curve* c, const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    if (!c) return false;
    const ON_BoundingBox b = c->BoundingBox();
    return b.m_min.DistanceTo(lo) < 1e-6 && b.m_max.DistanceTo(hi) < 1e-6;
}
}  // namespace

TEST(offset_1_line)
{
    Session s;
    const auto id = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.offset(id, {"2"}, P(5, -3));
    const auto* l = ON_LineCurve::Cast(s.last());
    CHECK(!s.run.active() && s.doc.objects().size() == 2 && l);
    CHECK(l && l->m_line.from.DistanceTo(P(0, -2)) < 1e-9 && l->m_line.to.DistanceTo(P(10, -2)) < 1e-9);
    CHECK(s.doc.selected().size() == 1 && s.doc.selected()[0] != id);  // the new curve is selected, the original stays
}

TEST(offset_2_circle)
{
    Session s;
    const auto id = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 5)));
    s.offset(id, {"1"}, P(8, 0));  // outside
    const auto* a = ON_ArcCurve::Cast(s.last());
    CHECK(a && a->IsCircle() && std::abs(a->m_arc.Radius() - 6) < 1e-9 && a->m_arc.Center().DistanceTo(P(0, 0)) < 1e-9);
    s.offset(id, {"1"}, P(2, 0));  // inside
    a = ON_ArcCurve::Cast(s.last());
    CHECK(a && std::abs(a->m_arc.Radius() - 4) < 1e-9);
    // Farther in than the radius: nothing, with a message; the command waits.
    const size_t n = s.doc.objects().size();
    s.offset(id, {"6"}, P(1, 0));
    CHECK(s.doc.objects().size() == n && s.run.active() && s.said.find("nothing would be left") != std::string::npos);
    s.run.input(dn::Input::escape());
}

TEST(offset_3_4_rectangle_sharp_round_inward)
{
    Session s;
    const auto id = s.doc.add(*polyline({P(0, 0), P(10, 0), P(10, 6), P(0, 6), P(0, 0)}));
    s.offset(id, {"1"}, P(12, 3));  // outside, Sharp
    auto v = vertices(s.last());
    CHECK(v.size() == 5 && sameBox(s.last(), P(-1, -1), P(11, 7)) && s.last()->IsClosed());
    s.offset(id, {"1", "Corner"}, P(12, 3));  // outside, Round: four quarter arcs of radius 1
    const auto* pc = ON_PolyCurve::Cast(s.last());
    int arcs = 0;
    for (int i = 0; pc && i < pc->Count(); ++i)
        if (const auto* a = ON_ArcCurve::Cast(pc->SegmentCurve(i))) arcs += std::abs(a->m_arc.Radius() - 1) < 1e-9 ? 1 : 0;
    CHECK(pc && pc->IsClosed() && arcs == 4 && sameBox(s.last(), P(-1, -1), P(11, 7)));
    s.offset(id, {"1"}, P(5, 3));  // inside
    v = vertices(s.last());
    CHECK(v.size() == 5 && sameBox(s.last(), P(1, 1), P(9, 5)));
}

TEST(offset_5_rounded_rectangle)
{
    // A rounded rectangle (corner radius 2), as Rectangle makes it.
    Session s;
    s.type({"Rectangle", "Rounded", "0,0", "10,6", "2"});
    const auto id = s.doc.objects().back().id;
    const ON_Curve* orig = ON_Curve::Cast(s.doc.objects().back().geometry.get());
    s.offset(id, {"1"}, P(12, 3));  // out: corner radius 3
    auto arcRadii = [](const ON_Curve* c) {
        std::vector<double> r;
        if (const auto* pc = c ? ON_PolyCurve::Cast(c) : nullptr)
            for (int i = 0; i < pc->Count(); ++i)
                if (const auto* a = ON_ArcCurve::Cast(pc->SegmentCurve(i))) r.push_back(a->m_arc.Radius());
        return r;
    };
    auto r = arcRadii(s.last());
    CHECK(r.size() == 4 && std::abs(r[0] - 3) < 1e-9 && worstDistanceError(*s.last(), *orig, 1) < kTol);
    s.offset(id, {"1"}, P(5, 3));  // in by 1: radius 1
    r = arcRadii(s.last());
    CHECK(r.size() == 4 && std::abs(r[0] - 1) < 1e-9 && worstDistanceError(*s.last(), *orig, 1) < kTol);
    s.offset(id, {"2.5"}, P(5, 3));  // in past the radius: sharp corners, a rectangle 5 x 1
    auto v = vertices(s.last());
    CHECK(v.size() == 5 && sameBox(s.last(), P(2.5, 2.5), P(7.5, 3.5)));
}

TEST(offset_6_u_shape_inward_does_not_cross_itself)
{
    // A U whose slot (1 wide) is narrower than twice the distance (0.75 x 2): the slot closes up.
    Session s;
    const auto id = s.doc.add(*polyline({P(0, 0), P(5, 0), P(5, 6), P(3, 6), P(3, 2), P(2, 2), P(2, 6), P(0, 6), P(0, 0)}));
    s.offset(id, {"0.75"}, P(1, 1));  // inside
    const ON_Curve* c = s.last();
    CHECK(c && c->IsClosed() && s.doc.objects().size() == 2);
    // No crossing: every segment meets only its neighbours.
    auto segs = c ? dn::explodeCurve(*c, kTol) : std::vector<std::unique_ptr<ON_Curve>>{};
    bool crosses = false;
    for (size_t i = 0; i < segs.size(); ++i)
        for (size_t j = i + 2; j < segs.size(); ++j)
            if (!(i == 0 && j + 1 == segs.size()) && !dn::intersectCurves(*segs[i], *segs[j], kTol).empty()) crosses = true;
    CHECK(!crosses && !segs.empty());
    // Every point is at least the distance from the U.
    const ON_Curve* orig = ON_Curve::Cast(s.doc.find(id)->geometry.get());
    bool clear = true;
    for (int i = 0; c && i <= 200; ++i) {
        const ON_3dPoint p = c->PointAt(c->Domain().ParameterAt(i / 200.0));
        clear = clear && orig->PointAt(dn::closestParameter(*orig, p)).DistanceTo(p) > 0.75 - 1e-6;
    }
    CHECK(clear);
}

TEST(offset_7_freeform_within_tolerance)
{
    Session s;
    s.type({"Curve", "0,0", "3,4", "6,-1", "10,3", "13,0", ""});
    const auto id = s.doc.objects().back().id;
    const ON_Curve* orig = ON_Curve::Cast(s.doc.objects().back().geometry.get());
    s.offset(id, {"0.5"}, P(6, 5));
    CHECK(s.last() && worstDistanceError(*s.last(), *orig, 0.5) < kTol);
}

TEST(offset_8_through_point_and_both_sides)
{
    Session s;
    const auto id = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.offset(id, {"ThroughPoint"}, P(4, 3.5));
    const auto* l = ON_LineCurve::Cast(s.last());
    CHECK(l && std::abs(l->m_line.from.y - 3.5) < 1e-9);
    s.offset(id, {"2", "BothSides"}, P(4, 1));
    CHECK(s.doc.objects().size() == 4);
    const auto* a = ON_LineCurve::Cast(s.doc.objects()[2].geometry.get());
    const auto* b = ON_LineCurve::Cast(s.doc.objects()[3].geometry.get());
    CHECK(a && b && std::abs(a->m_line.from.y + b->m_line.from.y) < 1e-9 && std::abs(std::abs(a->m_line.from.y) - 2) < 1e-9);
}

TEST(offset_9_other_plane)
{
    // A rectangle drawn in Front (the plane y = 0): offset within that plane.
    Session s;
    const auto id = s.doc.add(*polyline({P(0, 0, 0), P(10, 0, 0), P(10, 0, 6), P(0, 0, 6), P(0, 0, 0)}));
    s.run.setCPlane(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis));
    s.offset(id, {"1"}, P(12, 0, 3));
    CHECK(sameBox(s.last(), P(-1, 0, -1), P(11, 0, 7)));
}

TEST(offset_10_non_planar_escape_undo)
{
    Session s;
    const auto bent = s.doc.add(*polyline({P(0, 0, 0), P(10, 0, 0), P(10, 5, 4), P(0, 5, 0)}));  // four points off one plane
    s.doc.setSelection({bent});
    s.type({"Offset"});
    CHECK(!s.run.active() && s.said.find("plane") != std::string::npos);
    const auto id = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.doc.setSelection({id});
    s.type({"Offset", "2"});
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().size() == 2);
    s.offset(id, {"2"}, P(5, 1));
    CHECK(s.doc.objects().size() == 3);
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 2);
}

TEST(offset_11_saved_and_reopened)
{
    Session s;
    const auto id = s.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(P(0, 0), 5), ON_PI / 2)));
    s.offset(id, {"1"}, P(1, 1));
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_offset.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path) && back.objects().size() == 2);
    const auto* a = back.objects().size() == 2 ? ON_ArcCurve::Cast(back.objects()[1].geometry.get()) : nullptr;
    CHECK(a && std::abs(a->m_arc.Radius() - 4) < 1e-9);
    std::filesystem::remove(path);
}

TEST(offset_distance_is_remembered)
{
    Session s;
    const auto id = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.offset(id, {"3"}, P(5, 1));
    s.offset(id, {}, P(5, 1));  // no distance typed: 3 again
    const auto* l = ON_LineCurve::Cast(s.last());
    CHECK(l && std::abs(l->m_line.from.y - 3) < 1e-9);
    s.offset(id, {"1"}, P(5, 1));  // leave 1 for later runs
}

TEST(offset_more_shapes_keep_their_distance)
{
    // Whatever is made lies at the distance from the original everywhere (corners of Sharp offsets
    // aside, which are farther), and nothing nearer.
    struct Case {
        const char* name;
        std::unique_ptr<ON_Curve> c;
        double d;
        bool sharpCorners;
    };
    std::vector<Case> cases;
    {
        std::vector<ON_3dPoint> pts{P(0, 0), P(2, 3), P(4, 0), P(6, -3), P(8, 0), P(10, 3)};
        cases.push_back({"S curve, far", dn::curveFromControlPoints(pts, 3, false), 1.5, false});
    }
    {
        // A slot: two half circles joined by lines.
        auto pc = std::make_unique<ON_PolyCurve>();
        pc->Append(new ON_LineCurve(P(0, 0), P(10, 0)));
        pc->Append(new ON_ArcCurve(ON_Arc(P(10, 0), P(12, 2), P(10, 4))));
        pc->Append(new ON_LineCurve(P(10, 4), P(0, 4)));
        pc->Append(new ON_ArcCurve(ON_Arc(P(0, 4), P(-2, 2), P(0, 0))));
        auto out = std::unique_ptr<ON_Curve>(pc->DuplicateCurve());
        cases.push_back({"slot, in", std::unique_ptr<ON_Curve>(pc->DuplicateCurve()), -1.0, false});
        cases.push_back({"slot, out", std::move(out), 1.0, false});
        delete pc.release();
    }
    cases.push_back({"zigzag", polyline({P(0, 0), P(3, 4), P(6, 0), P(9, 4), P(12, 0)}), 0.8, true});
    for (auto& k : cases) {
        ON_Plane pl;
        CHECK(dn::offsetPlane(*k.c, ON_xy_plane, kTol, pl));
        for (double sign : {1.0, -1.0}) {
            const double d = sign * k.d;
            dn::OffsetResult r = dn::offsetCurve(*k.c, pl, d, dn::OffsetCorner::Round, kTol);
            bool ok = !r.curves.empty();
            for (const auto& c : r.curves) ok = ok && c->IsValid() && worstDistanceError(*c, *k.c, std::abs(d)) < 10 * kTol;
            if (!ok) std::fprintf(stderr, "  %s, %g: %zu curves, %s, worst %.5f\n", k.name, d, r.curves.size(), r.why.c_str(), r.curves.empty() ? -1.0 : worstDistanceError(*r.curves[0], *k.c, std::abs(d)));
            CHECK(ok);
        }
        (void)k.sharpCorners;
    }
}

TEST(offset_quick_enough_for_the_preview)
{
    // The preview offsets the curve again at every mouse move.
    std::vector<ON_3dPoint> pts{P(0, 0), P(2, 3), P(4, 0), P(6, -3), P(8, 0), P(10, 3), P(12, 0), P(14, -2)};
    auto c = dn::curveFromControlPoints(pts, 3, false);
    auto u = polyline({P(0, 0), P(5, 0), P(5, 6), P(3, 6), P(3, 2), P(2, 2), P(2, 6), P(0, 6), P(0, 0)});
    ON_Plane pl;
    dn::offsetPlane(*c, ON_xy_plane, kTol, pl);
    const auto t0 = std::chrono::steady_clock::now();
    auto a = dn::offsetCurve(*c, pl, -1.5, dn::OffsetCorner::Sharp, kTol);
    const auto t1 = std::chrono::steady_clock::now();
    auto b = dn::offsetCurve(*u, pl, 0.75, dn::OffsetCorner::Sharp, kTol);
    const auto t2 = std::chrono::steady_clock::now();
    const double fa = std::chrono::duration<double, std::milli>(t1 - t0).count(), fb = std::chrono::duration<double, std::milli>(t2 - t1).count();
    std::fprintf(stderr, "  free-form %.1f ms, U polyline %.1f ms\n", fa, fb);
    CHECK(!a.curves.empty() && !b.curves.empty() && fa < testing::loadScaled(0.06) * 1000 && fb < testing::loadScaled(0.03) * 1000);  // card 56A
}

TEST(offset_of_offsets_stays_light)
{
    // User report: offsetting the offset again and again got very slow (each result had about four
    // times the control points of the one before). Now each stays about as light as the first, quick,
    // and within tolerance of its parent, including after the inward bend has tightened into a cusp.
    std::vector<ON_3dPoint> pts{P(0, 0), P(4, -3), P(10, -2), P(12, 2), P(8, 4), P(4, 1), P(1, 4), P(-3, 2)};
    std::unique_ptr<ON_Curve> c = dn::curveFromControlPoints(pts, 3, true);
    ON_Plane pl;
    CHECK(dn::offsetPlane(*c, ON_xy_plane, kTol, pl));
    for (int g = 0; g < 6; ++g) {
        const auto t0 = std::chrono::steady_clock::now();
        const auto side = dn::offsetSideOf(*c, pl, P(40, 40));  // outward
        auto r = dn::offsetCurve(*c, pl, side.side * 0.8, dn::OffsetCorner::Sharp, kTol);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(r.curves.size() == 1);
        if (r.curves.size() != 1) break;
        int cvs = 0;
        for (const auto& sg : dn::explodeCurve(*r.curves[0], kTol))
            if (const auto* n = ON_NurbsCurve::Cast(sg.get())) cvs += n->CVCount();
        const double err = worstDistanceError(*r.curves[0], *c, 0.8);
        std::fprintf(stderr, "  generation %d: %d control points, %.1f ms, error %.5f, closed %d %s gap %.6f\n", g + 1, cvs, ms, err, r.curves[0]->IsClosed(), r.curves[0]->ClassId()->ClassName(), r.curves[0]->PointAtStart().DistanceTo(r.curves[0]->PointAtEnd()));
        CHECK(r.curves[0]->IsClosed() && cvs < 400 && ms < testing::loadScaled(150) && err < kTol);
        c = std::move(r.curves[0]);
    }
}
