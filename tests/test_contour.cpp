// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Contour and Section (docs/commands/contour.md).
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Terrain.h"
#include "testing.h"
#include "timing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    std::vector<const ON_Curve*> curves(std::size_t skip = 0) const
    {
        std::vector<const ON_Curve*> v;
        std::size_t i = 0;
        for (const auto& o : doc.objects())
            if (i++ >= skip)
                if (const auto* c = ON_Curve::Cast(o.geometry.get())) v.push_back(c);
        return v;
    }
    std::vector<ON_3dPoint> points() const
    {
        std::vector<ON_3dPoint> v;
        for (const auto& o : doc.objects())
            if (const auto* p = ON_Point::Cast(o.geometry.get())) v.push_back(p->point);
        return v;
    }
};
double length(const ON_Curve& c) { return dn::arcLength(c, c.Domain().Min(), c.Domain().Max()); }
}  // namespace

TEST(contour_1_sphere)
{
    Session s;
    s.type({"Sphere", "0,0,0", "10"});
    s.doc.setSelection({s.last()});
    s.type({"Contour", "0,0,-10", "0,0,10", "5"});
    const auto cs = s.curves(1);
    CHECK(!s.run.active() && cs.size() == 3);
    double big = 0, small = 0;
    for (const auto* c : cs) {
        const double l = length(*c);
        if (std::abs(l - 2 * ON_PI * 10) < 1e-3) ++big;
        else if (std::abs(l - 2 * ON_PI * std::sqrt(75.0)) < 1e-3) ++small;
    }
    CHECK(big == 1 && small == 2);
}

TEST(contour_2_box)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    s.doc.setSelection({s.last()});
    s.type({"Contour", "0,0,0", "0,0,10", "2.5"});
    const auto cs = s.curves(1);
    int squares = 0;
    for (const auto* c : cs) squares += c->IsClosed() && std::abs(length(*c) - 40) < 1e-6;
    CHECK(cs.size() == 5 && squares == 5);  // at z 0 and 10 too: the bottom's and top's outlines
    bool middle = true;  // one at every level
    for (double z : {0.0, 2.5, 5.0, 7.5, 10.0}) {
        bool found = false;
        for (const auto* c : cs) found = found || std::abs(c->PointAtStart().z - z) < 1e-9;
        middle = middle && found;
    }
    CHECK(middle);
}

TEST(contour_3_two_objects)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto a = s.last();
    s.type({"Sphere", "20,0,0", "5"});
    const auto b = s.last();
    s.doc.setSelection({a, b});
    s.type({"Contour", "0,0,0", "0,0,1", "2"});
    CHECK(s.curves(2).size() == 2 * 5);  // z -4 .. 4 in each sphere
}

TEST(contour_4_curve_gives_points)
{
    Session s;
    s.doc.setSelection({s.doc.add(ON_LineCurve(P(0, 0, 0), P(10, 0, 10)))});
    s.type({"Contour", "0,0,0", "0,0,1", "2.5"});
    const auto pts = s.points();
    CHECK(pts.size() == 5);  // z 0, 2.5, 5, 7.5, 10
}

TEST(contour_5_one_plane_one_group)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto a = s.last();
    s.type({"Sphere", "20,0,0", "5"});
    const auto b = s.last();
    s.doc.setSelection({a, b});
    s.type({"Contour", "0,0,0", "0,0,1", "10"});  // only z 0
    const auto cs = s.curves(2);
    CHECK(cs.size() == 2);
    const auto& objs = s.doc.objects();
    CHECK(objs.size() == 4 && s.doc.withGroups({objs[2].id}).size() == 2);
}

TEST(contour_6_spacing_refused)
{
    Session s;
    s.type({"Sphere", "0,0,0", "10"});
    s.doc.setSelection({s.last()});
    s.type({"Contour", "0,0,-10", "0,0,10", "0"});
    CHECK(s.run.active() && s.said.find("more than zero") != std::string::npos);
    s.type({"0.01"});  // 2000 planes
    CHECK(s.run.active() && s.said.find("more than 1000") != std::string::npos);
    s.run.input(dn::Input::escape());
    CHECK(s.curves(1).empty());
}

TEST(contour_7_section_through_a_cylinder)
{
    Session s;
    s.type({"Cylinder", "0,0", "5,0", "0,0,10"});
    s.doc.setSelection({s.last()});
    s.type({"Section", "-10,0", "10,0", ""});  // in the top view: the plane y = 0, upright
    const auto cs = s.curves(1);
    CHECK(!s.run.active() && cs.size() == 1);
    if (cs.size() == 1) CHECK(cs[0]->IsClosed() && std::abs(length(*cs[0]) - 2 * (10 + 10)) < 1e-6);
}

TEST(contour_8_undo)
{
    Session s;
    s.type({"Sphere", "0,0,0", "10"});
    s.doc.setSelection({s.last()});
    s.type({"Contour", "0,0,-10", "0,0,10", "5", "Undo"});
    CHECK(s.curves(1).empty());
}

TEST(contour_9_file)
{
    Session s;
    s.type({"Sphere", "0,0,0", "10"});
    s.doc.setSelection({s.last()});
    s.type({"Contour", "0,0,-10", "0,0,10", "5"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_contour.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == s.doc.objects().size());
    std::filesystem::remove(path);
}


#include <chrono>
#include "core/Contour.h"
namespace {
// A wavy test surface: 7 x 4 control points 25 and 15 apart, these heights.
std::unique_ptr<ON_Brep> wavy(const double (&z)[28])
{
    ON_NurbsSurface s(3, false, 4, 4, 7, 4);
    for (int k = 0; k < 9; ++k) s.SetKnot(0, k, k < 3 ? 0.0 : k > 5 ? 1.0 : (k - 2) / 4.0);
    for (int k = 0; k < 6; ++k) s.SetKnot(1, k, k < 3 ? 0.0 : 1.0);
    for (int i = 0; i < 7; ++i)
        for (int j = 0; j < 4; ++j) s.SetCV(i, j, P(25.0 * i, 15.0 * j, z[i * 4 + j]));
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* srf = s.Duplicate();
    b->Create(srf);
    return b;
}
// The cut at `level` along a tilted direction: number of pieces and their total length.
std::pair<size_t, double> tiltedCut(const ON_Brep& b, double level)
{
    ON_3dVector n(0.05, 0.4, 0.91);
    n.Unitize();
    auto cut = dn::cutWithPlane({&b}, ON_Plane(ON_3dPoint(0, 0, 0) + level * n, n), 0.001);
    double total = 0;
    for (auto& c : cut.curves) total += length(*c);
    return {cut.curves.size(), total};
}
const double kWavy2[28] = {15.160105, 42.538841, 34.770314, 38.933957, 19.153829, 56.319313, -7.700867,
                           31.929508, 24.593082, 49.482526, -8.509759, 15.832348, 32.738666, 32.936784,
                           47.085331, 22.604608, -16.828312, -12.352132, 43.911598, 12.191079, 34.596156,
                           20.153879, 11.774225, 42.865335, 56.106891, 0.636368, 21.590534, 49.448284};
}  // namespace

TEST(contour_finds_every_piece_of_a_level)
{
    // At this level there are two pieces, one of them small at the surface's edge. Seeds taken only at
    // patch middles missed it (user's case, 2026-11-08: contours missing on part of a surface). The
    // lengths in these tests agree with a fine marching-squares estimate.
    const auto [n, total] = tiltedCut(*wavy(kWavy2), 14);
    CHECK(n == 2 && std::abs(total - 30.902) < 0.05);
}

TEST(contour_small_piece_across_a_corner)
{
    // Only a corner of the surface dips below the plane: a piece about 2.4 long across it, found from
    // where the surface's edges cross the plane.
    const double z[28] = {12.964997, 19.342747, 27.305012, 21.979901, 42.387189, 41.074901, -9.505472,
                          2.384926, -7.685680, -8.528146, 30.838387, -1.925365, 46.402056, 51.049893,
                          1.801815, 40.183624, 1.574476, -16.112349, 38.316889, 10.646481, 58.454287,
                          32.053258, -2.687937, 17.509458, -11.518697, 58.724076, 2.472602, -0.243092};
    const auto [n, total] = tiltedCut(*wavy(z), 2);
    CHECK(n == 1 && std::abs(total - 2.403) < 0.03);
}

TEST(contour_loop_not_traced_twice)
{
    // A loop whose last step passed its start: it used to be traced round again (469 instead of 212).
    const double z[28] = {-19.978227, 39.198972, 37.716565, 29.420938, -6.922530, 24.387088, 4.595971,
                          58.263352, 42.361630, -17.067504, -9.556648, -7.425739, 8.089747, -18.274041,
                          -9.372543, -2.451757, 44.067822, 20.600633, 21.159085, -9.665172, 13.277246,
                          -15.356868, -10.436889, 30.344959, -9.687060, -6.221777, 58.333044, 46.477191};
    const auto [n, total] = tiltedCut(*wavy(z), 14);
    CHECK(n >= 1 && std::abs(total - 212.09) < 0.02 * 212.09);
}

TEST(contour_backward_loop_ends)
{
    // A loop reached walking backwards from a seed: it used to be walked round until a step limit (a
    // minute for one cut).
    const auto t0 = std::chrono::steady_clock::now();
    const auto [n, total] = tiltedCut(*wavy(kWavy2), 44);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(s < testing::loadScaled(2) && std::abs(total - 125.693) < 0.02 * 125.693);
}

// Card 58E: Contour on a terrain (a mesh) said "Nothing to contour". A hill 40 x 40, 10 high: contours every 2 are rings
// round its top (closed, shrinking upward), each at its height.
TEST(contour_terrain_mesh)
{
    Session s;
    dn::Terrain t;
    t.x0 = -20, t.y0 = -20, t.dx = t.dy = 0.5, t.nx = t.ny = 81;
    t.z.resize(size_t(t.nx) * size_t(t.ny));
    for (int j = 0; j < t.ny; ++j)
        for (int i = 0; i < t.nx; ++i) {
            const double x = t.x0 + i * t.dx, y = t.y0 + j * t.dy;
            t.at(i, j) = 10 * std::exp(-(x * x + y * y) / 60.0) + 0.1;  // never quite on a contour plane
        }
    const dn::ObjectId id = s.doc.add(dn::terrainMesh(t));
    CHECK(dn::isTerrain(*s.doc.find(id)->geometry));
    const size_t before = s.doc.objects().size();
    s.doc.setSelection({id});
    s.type({"Contour", "0,0,0", "0,0,1", "2"});
    CHECK(!s.run.active());
    CHECK(s.said.find("Nothing to contour") == std::string::npos);
    const auto cs = s.curves(before);
    CHECK(cs.size() == 5);  // 2, 4, 6, 8, 10 (the top at 10.1)
    double lastLen = 1e300;
    for (const auto* c : cs) {
        const ON_BoundingBox b = c->BoundingBox();
        CHECK(c->IsClosed() && std::abs(b.m_max.z - b.m_min.z) < 1e-9);
        const double z = b.m_min.z;
        CHECK(std::abs(z / 2 - std::round(z / 2)) < 1e-9 && z > 1);
        // The ring at z: radius sqrt(60 ln(10 / (z - 0.1))).
        const double r = std::sqrt(60 * std::log(10 / (z - 0.1)));
        const double l = length(*c);
        if (std::abs(l - 2 * ON_PI * r) > 0.05 * 2 * ON_PI * r + 1.0) std::printf("  terrain contour z %g: length %g want %g\n", z, l, 2 * ON_PI * r);
        CHECK(std::abs(l - 2 * ON_PI * r) <= 0.05 * 2 * ON_PI * r + 1.0);
        CHECK(l < lastLen);  // going up, smaller
        lastLen = l;
    }
}
