// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Split and Trim with surfaces and points (docs/commands/split_trim_surfaces.md, section 5).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }

// A flat rectangle through four corners (in order), as PlanarSrf makes it, its normal to the side of `up`.
std::unique_ptr<ON_Brep> rect(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d,
                              const ON_3dVector& up = ON_3dVector::ZAxis)
{
    ON_3dPointArray pts;
    for (const auto& p : {a, b, c, d, a}) pts.Append(p);
    const ON_PolylineCurve pl(pts);
    auto r = dn::planarSurfaces({&pl}, up, 0.001);
    return r.breps.empty() ? nullptr : std::move(r.breps[0]);
}
std::unique_ptr<ON_Brep> square(double x0, double y0, double x1, double y1, double z = 0)
{
    return rect(P(x0, y0, z), P(x1, y0, z), P(x1, y1, z), P(x0, y1, z));
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId add(const ON_Geometry& g) { return doc.add(g); }
    dn::ObjectId last() const { return doc.objects().back().id; }
    dn::ObjectId line(const ON_3dPoint& a, const ON_3dPoint& b) { return add(ON_LineCurve(a, b)); }
    dn::ObjectId point(const ON_3dPoint& p) { return add(ON_Point(p)); }
    // Split `targets` with `cutters` (empty: Enter alone).
    void split(const std::vector<dn::ObjectId>& targets, const std::vector<dn::ObjectId>& cutters)
    {
        doc.setSelection(targets);
        type({"Split"});
        doc.setSelection(cutters);
        type({""});
    }
    template <class T> std::vector<const T*> all() const
    {
        std::vector<const T*> v;
        for (const auto& o : doc.objects())
            if (const auto* g = T::Cast(o.geometry.get())) v.push_back(g);
        return v;
    }
    std::vector<const ON_Geometry*> selected() const
    {
        std::vector<const ON_Geometry*> v;
        for (auto id : doc.selected()) v.push_back(doc.find(id)->geometry.get());
        return v;
    }
};

double area(const ON_Brep& b) { return dn::meshBrep(b).area(); }
// The box of what is drawn (a cut face keeps its whole surface, trimmed: its own box is the surface's).
ON_BoundingBox box(const ON_Brep& b)
{
    ON_BoundingBox bb;
    for (const auto& v : dn::meshBrep(b).vertices) bb.Set(v, bb.IsValid());
    return bb;
}
double length(const ON_Geometry* g)
{
    double l = 0;
    if (const auto* c = ON_Curve::Cast(g)) l = dn::arcLength(*c, c->Domain()[0], c->Domain()[1]);
    return l;
}
}  // namespace

// ---- Split

TEST(splitsrf_1_line_by_a_plane)
{
    Session s;
    const auto ln = s.line(P(5, 5, -5), P(5, 5, 5));
    const auto pl = s.add(*square(0, 0, 10, 10));
    s.split({ln}, {pl});
    const auto sel = s.selected();
    CHECK(sel.size() == 2);
    CHECK(sel.size() == 2 && near(length(sel[0]), 5, 1e-9) && near(length(sel[1]), 5, 1e-9));
    CHECK(sel.size() == 2 && ON_Curve::Cast(sel[0])->PointAtEnd().DistanceTo(P(5, 5, 0)) < 1e-6);
}

TEST(splitsrf_2_line_by_a_sphere)
{
    Session s;
    const auto ln = s.line(P(-10, 0, 0), P(10, 0, 0));
    s.type({"Sphere", "0,0,0", "5"});
    const auto sp = s.last();
    s.split({ln}, {sp});
    const auto sel = s.selected();
    CHECK(sel.size() == 3);
    bool middle = false;
    for (const auto* g : sel) middle = middle || near(length(g), 10, 1e-6);
    CHECK(middle);
}

TEST(splitsrf_3_line_by_points)
{
    Session s;
    const auto ln = s.line(P(0, 0), P(10, 0));
    const auto a = s.point(P(3, 0)), b = s.point(P(7, 0)), far = s.point(P(5, 4));
    s.split({ln}, {a, b, far});
    const auto sel = s.selected();
    CHECK(sel.size() == 3);
    double total = 0;
    for (const auto* g : sel) total += length(g);
    CHECK(near(total, 10, 1e-9));
    CHECK(s.all<ON_Point>().size() == 3);  // the points stay
}

TEST(splitsrf_4_plane_by_a_line_on_it)
{
    Session s;
    const auto pl = s.add(*square(0, 0, 10, 10));
    const auto ln = s.line(P(-1, 5), P(11, 5));
    s.split({pl}, {ln});
    const auto sel = s.selected();
    CHECK(sel.size() == 2);
    for (const auto* g : sel) {
        const auto* b = ON_Brep::Cast(g);
        CHECK(b && b->IsValid() && b->m_F.Count() == 1 && near(area(*b), 50, 1e-6));
    }
}

TEST(splitsrf_5_plane_by_a_line_above_it)
{
    Session s;
    const auto pl = s.add(*square(0, 0, 10, 10));
    const auto ln = s.line(P(-1, 5, 5), P(11, 5, 5));  // straight above, seen from the Top
    s.split({pl}, {ln});
    const auto sel = s.selected();
    CHECK(sel.size() == 2);
    for (const auto* g : sel) CHECK(ON_Brep::Cast(g) && near(area(*ON_Brep::Cast(g)), 50, 1e-6));
}

TEST(splitsrf_6_plane_by_a_circle_inside)
{
    Session s;
    const auto pl = s.add(*square(0, 0, 10, 10));
    const auto ci = s.add(ON_ArcCurve(ON_Circle(P(5, 5), 2)));
    s.split({pl}, {ci});
    const auto sel = s.selected();
    CHECK(sel.size() == 2);
    std::vector<double> areas;
    for (const auto* g : sel)
        if (const auto* b = ON_Brep::Cast(g)) {
            CHECK(b->IsValid());
            areas.push_back(area(*b));
        }
    std::sort(areas.begin(), areas.end());
    // Display-mesh areas: the circle is drawn as a polygon, so each is within 1%; together exactly 100.
    CHECK(areas.size() == 2 && near(areas[0], 4 * ON_PI, 0.01) && near(areas[1], 100 - 4 * ON_PI, 0.01));
    CHECK(areas.size() == 2 && near(areas[0] + areas[1], 100, 1e-9));
}

TEST(splitsrf_7_box_by_a_plane)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto bx = s.last();
    const auto pl = s.add(*square(-5, -5, 15, 15, 5));
    s.split({bx}, {pl});
    const auto sel = s.selected();
    CHECK(sel.size() == 2);
    for (const auto* g : sel) {
        const auto* b = ON_Brep::Cast(g);
        CHECK(b && b->IsValid() && !b->IsSolid() && b->m_F.Count() == 5);
        CHECK(b && near(box(*b).Diagonal().z, 5, 1e-6));
    }
    CHECK(s.all<ON_Brep>().size() == 3);  // the plane stays whole
}

TEST(splitsrf_8_two_planes_split_each_other)
{
    Session s;
    const auto a = s.add(*square(-5, -5, 5, 5));
    const auto b = s.add(*rect(P(0, -5, -5), P(0, 5, -5), P(0, 5, 5), P(0, -5, 5), ON_3dVector::XAxis));
    s.split({a, b}, {});  // Enter alone: each cuts the other
    const auto sel = s.selected();
    CHECK(sel.size() == 4);
    for (const auto* g : sel) CHECK(ON_Brep::Cast(g) && near(area(*ON_Brep::Cast(g)), 50, 1e-6));
}

TEST(splitsrf_9_cut_ending_inside)
{
    Session s;
    const auto pl = s.add(*square(0, 0, 10, 10));
    const auto ln = s.line(P(-1, 5), P(5, 5));
    s.split({pl}, {ln});
    CHECK(s.all<ON_Brep>().size() == 1 && s.all<ON_Brep>()[0]->m_F.Count() == 1);
    CHECK(s.said.find("edge to edge") != std::string::npos);
}

TEST(splitsrf_10_undo_and_file)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto bx = s.last();
    const auto ci = s.add(ON_ArcCurve(ON_Circle(P(5, 5, 20), 3)));  // above: cuts a round hole through top and bottom
    s.split({bx}, {ci});
    CHECK(s.all<ON_Brep>().size() == 3);  // the box without the core, and the two discs (top, bottom)
    s.type({"Undo"});
    CHECK(s.all<ON_Brep>().size() == 1 && s.all<ON_Brep>()[0]->IsSolid());
    s.type({"Redo"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_splitsrf.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    double total = 0;
    int valid = 0, breps = 0;
    for (const auto& o : back.objects())
        if (const auto* b = ON_Brep::Cast(o.geometry.get())) ++breps, valid += b->IsValid(), total += area(*b);
    CHECK(breps == 3 && valid == 3 && near(total, 600, 1e-3));
    std::filesystem::remove(path);
}

// ---- Trim

namespace {
// The face of `b` whose drawn middle is nearest `p`.
int faceNear(const ON_Brep& b, const ON_3dPoint& p)
{
    int best = -1;
    double bestD = 1e300;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        std::unique_ptr<ON_Brep> one(b.DuplicateFace(i, false));
        const auto m = dn::meshBrep(*one);
        for (const auto& v : m.vertices)
            if (v.DistanceTo(p) < bestD) bestD = v.DistanceTo(p), best = i;
    }
    return best;
}
struct TrimSession : Session {
    void trim(const std::vector<dn::ObjectId>& cutters)
    {
        doc.setSelection(cutters);
        type({"Trim"});
        if (cutters.empty()) type({""});
    }
    void clickFace(dn::ObjectId id, const ON_3dPoint& at)
    {
        const auto* b = ON_Brep::Cast(doc.find(id)->geometry.get());
        run.input(dn::Input::pickedFace(id, faceNear(*b, at), at));
    }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
};
}  // namespace

TEST(trimsrf_11_line_by_a_plane)
{
    TrimSession s;
    const auto ln = s.line(P(5, 5, -5), P(5, 5, 5));
    const auto pl = s.add(*square(0, 0, 10, 10));
    s.trim({pl});
    CHECK(s.run.prompt().pickCurve && s.run.prompt().pickFaces);
    s.run.input(dn::Input::pickedCurve(ln, P(5, 5, -3)));
    s.type({""});
    const auto* c = ON_Curve::Cast(s.doc.find(ln)->geometry.get());
    CHECK(c && c->PointAtStart().DistanceTo(P(5, 5, 0)) < 1e-6 && c->PointAtEnd().DistanceTo(P(5, 5, 5)) < 1e-9);
}

TEST(trimsrf_12_plane_by_a_line)
{
    TrimSession s;
    const auto pl = s.add(*square(0, 0, 10, 10));
    const auto ln = s.line(P(-1, 5), P(11, 5));
    s.trim({ln});
    s.clickFace(pl, P(5, 2));
    s.type({""});
    const auto* b = s.brep(pl);  // still the same object
    CHECK(b && b->IsValid() && near(area(*b), 50, 1e-6) && near(box(*b).m_min.y, 5, 1e-6));
    CHECK(s.all<ON_Brep>().size() == 1);
}

TEST(trimsrf_13_circle_hole_or_disc)
{
    {
        TrimSession s;
        const auto pl = s.add(*square(0, 0, 10, 10));
        const auto ci = s.add(ON_ArcCurve(ON_Circle(P(5, 5), 2)));
        s.trim({ci});
        s.clickFace(pl, P(5, 5));  // inside: a hole
        s.type({""});
        CHECK(s.brep(pl) && s.brep(pl)->IsValid() && near(area(*s.brep(pl)), 100 - 4 * ON_PI, 0.01));
        CHECK(s.brep(pl) && s.brep(pl)->m_L.Count() == 2);  // outer boundary and the hole
    }
    {
        TrimSession s;
        const auto pl = s.add(*square(0, 0, 10, 10));
        const auto ci = s.add(ON_ArcCurve(ON_Circle(P(5, 5), 2)));
        s.trim({ci});
        s.clickFace(pl, P(1, 1));  // outside: only the disc is left
        s.type({""});
        CHECK(s.brep(pl) && s.brep(pl)->IsValid() && near(area(*s.brep(pl)), 4 * ON_PI, 0.01));
    }
}

TEST(trimsrf_14_box_by_a_plane_then_cap)
{
    TrimSession s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto bx = s.last();
    const auto pl = s.add(*square(-5, -5, 15, 15, 5));
    s.trim({pl});
    s.clickFace(bx, P(5, 5, 10));  // the top: the upper part goes
    s.type({""});
    const auto* b = s.brep(bx);
    CHECK(b && b->IsValid() && !b->IsSolid() && b->m_F.Count() == 5);
    CHECK(b && near(box(*b).m_max.z, 5, 1e-6) && std::abs(box(*b).m_min.z) < 1e-9);
    s.doc.setSelection({bx});
    s.type({"Cap"});
    CHECK(s.brep(bx) && s.brep(bx)->IsSolid());
}

TEST(trimsrf_15_two_planes_trim_each_other)
{
    TrimSession s;
    const auto a = s.add(*square(-5, -5, 5, 5));
    const auto b = s.add(*rect(P(0, -5, -5), P(0, 5, -5), P(0, 5, 5), P(0, -5, 5), ON_3dVector::XAxis));
    s.trim({});  // Enter alone: both cut
    s.clickFace(a, P(3, 1, 0));
    s.clickFace(b, P(0, 1, 3));
    s.type({""});
    CHECK(s.brep(a) && near(area(*s.brep(a)), 50, 1e-6) && std::abs(box(*s.brep(a)).m_max.x) < 1e-6);
    CHECK(s.brep(b) && near(area(*s.brep(b)), 50, 1e-6) && std::abs(box(*s.brep(b)).m_max.z) < 1e-6);
}

TEST(trimsrf_16_undo_inside)
{
    TrimSession s;
    const auto pl = s.add(*square(0, 0, 10, 10));
    const auto ln = s.line(P(-1, 5), P(11, 5));
    s.trim({ln});
    s.clickFace(pl, P(5, 2));
    CHECK(near(area(*s.brep(pl)), 50, 1e-6));
    s.type({"Undo"});
    CHECK(s.run.active() && near(area(*s.brep(pl)), 100, 1e-9));
    s.clickFace(pl, P(5, 8));
    s.type({""});
    CHECK(near(area(*s.brep(pl)), 50, 1e-6) && near(box(*s.brep(pl)).m_max.y, 5, 1e-6));
}

TEST(trimsrf_17_undo_and_file)
{
    TrimSession s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto bx = s.last();
    const auto ci = s.add(ON_ArcCurve(ON_Circle(P(5, 5, 20), 3)));
    s.trim({ci});
    s.clickFace(bx, P(5, 5, 10));    // a round hole in the top
    s.clickFace(bx, P(5, 5, 0));     // and in the bottom
    s.type({""});
    CHECK(s.brep(bx) && s.brep(bx)->m_F.Count() == 6 && s.brep(bx)->IsValid());
    s.type({"Undo"});
    CHECK(s.brep(bx) && s.brep(bx)->IsSolid());
    s.type({"Redo"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_trimsrf.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int valid = 0;
    double total = 0;
    for (const auto& o : back.objects())
        if (const auto* b = ON_Brep::Cast(o.geometry.get())) valid += b->IsValid(), total += area(*b);
    CHECK(valid == 1 && near(total, 600 - 18 * ON_PI, 0.01));
    std::filesystem::remove(path);
}

TEST(trimsrf_points_trim_a_curve)
{
    // Asked for after the card (2026-11-08): point objects lying on a curve cut it for Trim too.
    TrimSession s;
    const auto ln = s.line(P(0, 0), P(10, 0));
    const auto a = s.point(P(3, 0)), b = s.point(P(7, 0));
    s.trim({a, b});
    s.run.input(dn::Input::pickedCurve(ln, P(5, 0)));  // the middle part goes
    s.type({""});
    const auto curves = s.all<ON_Curve>();
    CHECK(curves.size() == 2);
    double total = 0;
    for (const auto* c : curves) total += dn::arcLength(*c, c->Domain()[0], c->Domain()[1]);
    CHECK(near(total, 6, 1e-9));
    CHECK(s.all<ON_Point>().size() == 2);  // the points stay
}

TEST(trimsrf_point_off_the_curve_cuts_nothing)
{
    TrimSession s;
    const auto ln = s.line(P(0, 0), P(10, 0));
    const auto far = s.point(P(5, 3));
    s.trim({far});
    s.run.input(dn::Input::pickedCurve(ln, P(5, 0)));
    CHECK(s.said.find("does not cross") != std::string::npos);
    s.type({""});
    CHECK(s.all<ON_Curve>().size() == 1);
}
