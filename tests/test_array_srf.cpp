// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ArraySrf and ArrayCrvOnSrf (docs/commands/array_srf.md, section 5).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-3) { return a.DistanceTo(b) < tol; }
const double kTol = 0.001;

std::unique_ptr<ON_Brep> sheet(double x0, double y0, double x1, double y1, double z)
{
    ON_PlaneSurface ps(ON_Plane(P(0, 0, z), ON_3dVector(0, 0, 1)));
    ps.SetExtents(0, ON_Interval(x0, x1), true);
    ps.SetExtents(1, ON_Interval(y0, y1), true);
    auto b = std::make_unique<ON_Brep>();
    b->NewFace(ps);
    return b;
}
std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, z1 - z0), true, kTol, why);
}
std::unique_ptr<ON_Brep> tubeSide(double r, double h)  // an open cylinder about the z axis
{
    std::string why;
    return dn::extrudeCurve(ON_ArcCurve(ON_Circle(ON_xy_plane, r)), ON_3dVector(0, 0, h), false, kTol, why);
}
std::unique_ptr<ON_Brep> sphere(double r)
{
    const ON_ArcCurve hc(ON_Arc(P(0, 0, -r), P(r, 0, 0), P(0, 0, r)));
    std::string why;
    return dn::revolveCurve(hc, ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, kTol, why);
}
int faceAtHeight(const ON_Brep& b, double z)
{
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const ON_BoundingBox bb = b.m_F[i].BoundingBox();
        if (std::abs(bb.m_min.z - z) < 1e-6 && std::abs(bb.m_max.z - z) < 1e-6) return i;
    }
    return -1;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    // ArraySrf of `objects`, base point `base`, Enter for the up direction (or `up`), on face `face` of `srf`.
    void grid(const std::vector<dn::ObjectId>& objects, const ON_3dPoint& base, dn::ObjectId srf, int face,
              std::initializer_list<const char*> counts, const ON_3dPoint* up = nullptr)
    {
        doc.setSelection(objects);
        run.typed("ArraySrf");
        run.input(dn::Input::picked(base));
        if (up) run.input(dn::Input::picked(*up));
        else run.typed("");
        run.input(dn::Input::pickedFace(srf, face, ON_3dPoint::UnsetPoint));
        for (const char* c : counts) run.typed(c);
        run.typed("");
    }
    std::vector<ON_Line> copies(const std::vector<dn::ObjectId>& except) const
    {
        std::vector<ON_Line> out;
        for (const auto& o : doc.objects()) {
            if (std::find(except.begin(), except.end(), o.id) != except.end()) continue;
            if (const auto* c = ON_LineCurve::Cast(o.geometry.get())) out.push_back(c->m_line);
        }
        return out;
    }
};
}  // namespace

TEST(array_srf_1_6_plane)
{
    Session s;
    const auto srf = s.doc.add(*sheet(0, 0, 10, 10, 0));
    const auto post = s.doc.add(ON_LineCurve(P(-20, 0, 0), P(-20, 0, 2)));
    const auto tick = s.doc.add(ON_LineCurve(P(-20, 0, 0), P(-19, 0, 0)));
    s.grid({post, tick}, P(-20, 0, 0), srf, 0, {"3", "2"});
    CHECK(!s.run.active() && s.said == "12 copies made.");
    const auto l = s.copies({srf, post, tick});
    CHECK(l.size() == 12);
    int posts = 0;
    for (const auto& line : l) {
        const ON_3dVector d = line.Direction();
        const bool isPost = std::abs(d.z - 2) < 1e-6;
        posts += isPost;
        if (!isPost) CHECK(std::abs(d.x - 1) < 1e-6);  // the object's x along the surface's u
        bool onGrid = false;
        for (double x : {0.0, 5.0, 10.0})
            for (double y : {0.0, 10.0}) onGrid = onGrid || near(line.from, P(x, y));
        CHECK(onGrid);
    }
    CHECK(posts == 6);
    CHECK(s.doc.selected().size() == 12);  // the copies only
    CHECK(s.doc.find(post) && s.doc.find(tick));
}

TEST(array_srf_2_cylinder_round)
{
    Session s;
    const auto srf = s.doc.add(*tubeSide(10, 8));
    const auto post = s.doc.add(ON_LineCurve(P(-30, 0, 0), P(-30, 0, 2)));
    const auto* b = ON_Brep::Cast(s.doc.find(srf)->geometry.get());
    // The round way is u or v: give 6 that way and 2 the other.
    const bool roundU = b->m_S[0]->IsClosed(0);
    s.grid({post}, P(-30, 0, 0), srf, 0, roundU ? std::initializer_list<const char*>{"6", "2"} : std::initializer_list<const char*>{"2", "6"});
    const auto l = s.copies({srf, post});
    CHECK(l.size() == 12);
    for (const auto& line : l) {
        // The foot on the cylinder, the post square to it (along the radius).
        CHECK(std::abs(std::hypot(line.from.x, line.from.y) - 10) < 1e-3);
        ON_3dVector radial(line.from.x, line.from.y, 0), d = line.Direction();
        radial.Unitize();
        d.Unitize();
        CHECK(std::abs(std::abs(d * radial) - 1) < 1e-6);
    }
    // Six around at each height, 60 degrees apart, none twice at the seam.
    int atBottom = 0;
    for (const auto& line : l) atBottom += std::abs(line.from.z) < 1e-6;
    CHECK(atBottom == 6);
}

TEST(array_srf_3_sphere_out)
{
    Session s;
    const auto srf = s.doc.add(*sphere(10));
    const auto post = s.doc.add(ON_LineCurve(P(-30, 0, 0), P(-30, 0, 2)));
    s.grid({post}, P(-30, 0, 0), srf, 0, {"8", "5"});
    const auto l = s.copies({srf, post});
    // 8 x 3 round the middle, and one at each pole (the rest there would sit on top of it).
    CHECK(l.size() == 26);
    for (const auto& line : l) {
        CHECK(std::abs(ON_3dVector(line.from).Length() - 10) < 1e-3);
        ON_3dVector out(line.from), d = line.Direction();
        out.Unitize();
        d.Unitize();
        CHECK(std::abs(std::abs(d * out) - 1) < 1e-6);
    }
}

TEST(array_srf_4_10_hole_and_polysurface_face)
{
    // A box with a round hole down its middle: its top face has the hole.
    auto bx = box(0, 0, 0, 10, 10, 10);
    std::string why;
    auto drill = dn::extrudeCurve(ON_ArcCurve(ON_Circle(ON_Plane(P(5, 5, -5), ON_3dVector(0, 0, 1)), 2)), ON_3dVector(0, 0, 20), true, kTol, why);
    auto r = dn::booleanSolids(*bx, *drill, dn::BooleanOp::Difference, kTol);
    CHECK(r.error.empty() && r.breps.size() == 1);
    if (r.breps.size() != 1) return;
    Session s;
    const auto solid = s.doc.add(*r.breps[0]);
    const int top = faceAtHeight(*r.breps[0], 10);
    CHECK(top >= 0);
    const auto post = s.doc.add(ON_LineCurve(P(-30, 0, 0), P(-30, 0, 2)));
    s.grid({post}, P(-30, 0, 0), solid, top, {"3", "3"});
    const auto l = s.copies({solid, post});
    CHECK(l.size() == 8);  // the middle one falls in the hole
    for (const auto& line : l) {
        CHECK(std::abs(line.from.z - 10) < 1e-6 && std::abs(line.to.z - 12) < 1e-6);
        CHECK(!near(line.from, P(5, 5, 10)));
    }
}

TEST(array_srf_5_reference_normal)
{
    // A post lying along x; its up given as +x: it stands up on the plane.
    Session s;
    const auto srf = s.doc.add(*sheet(0, 0, 10, 10, 0));
    const auto post = s.doc.add(ON_LineCurve(P(-20, 0, 0), P(-18, 0, 0)));
    const ON_3dPoint up = P(-19, 0, 0);
    s.grid({post}, P(-20, 0, 0), srf, 0, {"2", "2"}, &up);
    const auto l = s.copies({srf, post});
    CHECK(l.size() == 4);
    for (const auto& line : l) CHECK(std::abs(line.Direction().z - 2) < 1e-6);
}

TEST(array_crv_on_srf_7_8_9)
{
    Session s;
    const auto srf = s.doc.add(*tubeSide(10, 10));
    // Half a circle round the cylinder at height 5: on the surface.
    const auto arc = s.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(ON_Plane(P(0, 0, 5), ON_3dVector(0, 0, 1)), 10), ON_Interval(0, ON_PI))));
    const auto post = s.doc.add(ON_LineCurve(P(-30, 0, 0), P(-30, 0, 2)));
    const auto tick = s.doc.add(ON_LineCurve(P(-30, 0, 0), P(-29, 0, 0)));
    s.doc.setSelection({post, tick});
    s.run.typed("ArrayCrvOnSrf");
    s.run.input(dn::Input::picked(P(-30, 0, 0)));
    s.run.typed("");
    s.run.input(dn::Input::pickedCurve(arc, P(10, 0, 5)));
    s.run.input(dn::Input::pickedFace(srf, 0, ON_3dPoint::UnsetPoint));
    s.run.typed("5");
    s.run.typed("");
    CHECK(!s.run.active() && s.said == "10 copies made.");
    const auto l = s.copies({srf, arc, post, tick});
    CHECK(l.size() == 10);
    for (const auto& line : l) {
        CHECK(std::abs(std::hypot(line.from.x, line.from.y) - 10) < 1e-3 && std::abs(line.from.z - 5) < 1e-3);
        ON_3dVector radial(line.from.x, line.from.y, 0), d = line.Direction();
        radial.Unitize();
        const bool isPost = std::abs(d.Length() - 2) < 1e-6;
        d.Unitize();
        if (isPost) CHECK(std::abs(std::abs(d * radial) - 1) < 1e-6);  // square to the cylinder
        else CHECK(std::abs(d * radial) < 1e-6 && std::abs(d.z) < 1e-6);  // along the curve
    }
    // By distance: a quarter of the circumference apart along the half circle: 3 places.
    Session t;
    const auto srf2 = t.doc.add(*tubeSide(10, 10));
    const auto arc2 = t.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(ON_Plane(P(0, 0, 5), ON_3dVector(0, 0, 1)), 10), ON_Interval(0, ON_PI))));
    const auto pt = t.doc.add(ON_Point(P(-30, 0, 0)));
    t.doc.setSelection({pt});
    t.run.typed("ArrayCrvOnSrf");
    t.run.input(dn::Input::picked(P(-30, 0, 0)));
    t.run.typed("");
    t.run.input(dn::Input::pickedCurve(arc2, P(10, 0, 5)));
    t.run.input(dn::Input::pickedFace(srf2, 0, ON_3dPoint::UnsetPoint));
    t.run.typed("Distance");
    t.run.typed(std::to_string(10 * ON_PI / 2));
    t.run.typed("");
    CHECK(t.said == "3 copies made.");
    // A curve in the air: refused.
    const auto air = t.doc.add(ON_LineCurve(P(30, 0, 0), P(40, 0, 0)));
    t.doc.setSelection({pt});
    t.run.typed("ArrayCrvOnSrf");
    t.run.input(dn::Input::picked(P(-30, 0, 0)));
    t.run.typed("");
    t.run.input(dn::Input::pickedCurve(air, P(30, 0, 0)));
    t.run.input(dn::Input::pickedFace(srf2, 0, ON_3dPoint::UnsetPoint));
    CHECK(t.run.active() && t.said.find("does not lie on") != std::string::npos);
    t.run.input(dn::Input::escape());
}

TEST(array_srf_11_memory_undo_and_file)
{
    Session s;
    const auto srf = s.doc.add(*sheet(0, 0, 10, 10, 0));
    const auto pt = s.doc.add(ON_Point(P(-20, 0, 0)));
    s.grid({pt}, P(-20, 0, 0), srf, 0, {"2", "5"});
    CHECK(s.doc.objects().size() == 12);
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == 2);
    // The counts are remembered; Esc makes nothing.
    s.doc.setSelection({pt});
    s.run.typed("ArraySrf");
    s.run.input(dn::Input::picked(P(-20, 0, 0)));
    s.run.typed("");
    s.run.input(dn::Input::pickedFace(srf, 0, ON_3dPoint::UnsetPoint));
    s.run.typed("");
    s.run.typed("");
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().size() == 2);
    s.grid({pt}, P(-20, 0, 0), srf, 0, {"", ""});
    CHECK(s.doc.objects().size() == 12);
    // Zero refused.
    s.doc.setSelection({pt});
    s.run.typed("ArraySrf");
    s.run.input(dn::Input::picked(P(-20, 0, 0)));
    s.run.typed("");
    s.run.input(dn::Input::pickedFace(srf, 0, ON_3dPoint::UnsetPoint));
    s.run.typed("0");
    CHECK(s.run.active() && s.said.find("whole number") != std::string::npos);
    s.run.input(dn::Input::escape());
    const char* keep = std::getenv("DNURBS_ARRAY_SRF_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_array_srf.3dm").string();
    CHECK(dn::write3dm(s.doc, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file) && back.objects().size() == 12);
    if (!keep) std::filesystem::remove(file);
}

TEST(array_srf_12_solids_to_file)
{
    // Boxes on a sphere (grid), on a cylinder (grid), and along a circle round another cylinder.
    Session s;
    const auto ball = s.doc.add(*sphere(10));
    const auto b1 = s.doc.add(*box(-31, -1, 0, -29, 1, 3));
    s.grid({b1}, P(-30, 0, 0), ball, 0, {"8", "5"});
    auto tube = tubeSide(10, 10);
    tube->Translate(ON_3dVector(40, 0, 0));
    const auto t1 = s.doc.add(*tube);
    const auto* tb = ON_Brep::Cast(s.doc.find(t1)->geometry.get());
    const bool roundU = tb->m_S[0]->IsClosed(0);
    const auto b2 = s.doc.add(*box(-31, 9, 0, -29, 11, 3));
    s.grid({b2}, P(-30, 10, 0), t1, 0, roundU ? std::initializer_list<const char*>{"10", "3"} : std::initializer_list<const char*>{"3", "10"});
    auto tube2 = tubeSide(10, 10);
    tube2->Translate(ON_3dVector(80, 0, 0));
    const auto t2 = s.doc.add(*tube2);
    const auto ring = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(80, 0, 5), ON_3dVector(0, 0, 1)), 10)));
    const auto b3 = s.doc.add(*box(-31, 19, 0, -29, 21, 1));
    s.doc.setSelection({b3});
    s.run.typed("ArrayCrvOnSrf");
    s.run.input(dn::Input::picked(P(-30, 20, 0)));
    s.run.typed("");
    s.run.input(dn::Input::pickedCurve(ring, P(90, 0, 5)));
    s.run.input(dn::Input::pickedFace(t2, 0, ON_3dPoint::UnsetPoint));
    s.run.typed("12");
    s.run.typed("");
    CHECK(s.doc.objects().size() == 7 + 26 + 30 + 12);
    const char* keep = std::getenv("DNURBS_ARRAY_SRF_SOLIDS_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_array_srf_solids.3dm").string();
    CHECK(dn::write3dm(s.doc, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file) && back.objects().size() == s.doc.objects().size());
    if (!keep) std::filesystem::remove(file);
}
