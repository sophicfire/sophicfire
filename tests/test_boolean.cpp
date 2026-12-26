// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Boolean union, difference and intersection of solids (docs/commands/boolean.md, step three).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include <chrono>
#include <cstdlib>
#include <filesystem>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"
#include "timing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double kTol = 0.001;

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, z1 - z0), true, kTol, why);
}
std::unique_ptr<ON_Brep> cylinder(const ON_Plane& base, double r, double h)
{
    std::string why;
    return dn::extrudeCurve(ON_ArcCurve(ON_Circle(base, r)), h * base.zaxis, true, kTol, why);
}
std::unique_ptr<ON_Brep> sphere(double r, const ON_3dPoint& c)
{
    const ON_ArcCurve hc(ON_Arc(c + ON_3dVector(0, 0, -r), c + ON_3dVector(r, 0, 0), c + ON_3dVector(0, 0, r)));
    std::string why;
    return dn::revolveCurve(hc, ON_Line(c, c + ON_3dVector(0, 0, 1)), 2 * ON_PI, kTol, why);
}

bool valid(const ON_Brep& b)
{
    ON_wString s;
    ON_TextLog log(s);
    if (b.IsValid(&log)) return true;
    std::fprintf(stderr, "%ls\n", static_cast<const wchar_t*>(s));
    return false;
}

// Volume from a fine display mesh (the default one is a little inside curved surfaces).
double volume(const ON_Brep& b)
{
    dn::MeshSettings s;
    s.maxDeviation = 0.002;
    s.maxAngle = 5;
    const dn::DisplayMesh m = dn::meshBrep(b, s);
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        v += ON_3dVector(m.vertices[size_t(i)]) * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)])) / 6;
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return v;
}

// One closed valid solid of the expected volume (from its display mesh, within 0.1%).
bool solidOf(const dn::BooleanResult& r, double expected, const char* name, size_t count = 1)
{
    bool ok = r.error.empty() && r.breps.size() == count;
    double v = 0;
    for (const auto& b : r.breps) {
        ok = ok && valid(*b) && b->IsSolid();
        v += volume(*b);
    }
    ok = ok && std::abs(v - expected) <= 0.001 * expected;
    if (!ok)
        std::fprintf(stderr, "  %s: error '%s', %zu breps, volume %.4f (expected %.4f)\n", name, r.error.c_str(), r.breps.size(), v,
                     expected);
    return ok;
}
}  // namespace

TEST(boolean_7_box_minus_cylinder_through)
{
    auto bx = box(0, 0, 0, 10, 10, 10);
    auto cyl = cylinder(ON_Plane(P(5, 5, -5), ON_3dVector(0, 0, 1)), 3, 20);
    auto r = dn::booleanSolids(*bx, *cyl, dn::BooleanOp::Difference, kTol);
    CHECK(solidOf(r, 1000 - ON_PI * 9 * 10, "box - cylinder"));
    CHECK(r.meet);
}

TEST(boolean_8_union_of_offset_boxes)
{
    auto a = box(0, 0, 0, 10, 10, 10), b = box(5, 5, 5, 15, 15, 15);
    CHECK(solidOf(dn::booleanSolids(*a, *b, dn::BooleanOp::Union, kTol), 2000 - 125, "union"));
}

TEST(boolean_9_intersection_of_boxes)
{
    auto a = box(0, 0, 0, 10, 10, 10), b = box(5, 5, 5, 15, 15, 15);
    CHECK(solidOf(dn::booleanSolids(*a, *b, dn::BooleanOp::Intersection, kTol), 125, "intersection"));
    CHECK(solidOf(dn::booleanSolids(*a, *b, dn::BooleanOp::Difference, kTol), 875, "difference"));
}

TEST(boolean_10_sphere_minus_box_corner)
{
    // A box takes the octant x, y, z > 0 out of a sphere round the origin.
    auto s = sphere(5, P(0, 0, 0));
    auto b = box(0, 0, 0, 10, 10, 10);
    const double full = 4.0 / 3 * ON_PI * 125;
    CHECK(solidOf(dn::booleanSolids(*s, *b, dn::BooleanOp::Difference, kTol), full * 7 / 8, "sphere - box"));
    // Off-centre too: the box's corner inside the sphere.
    auto c = box(1, 1, 1, 10, 10, 10);
    auto r = dn::booleanSolids(*s, *c, dn::BooleanOp::Difference, kTol);
    CHECK(r.error.empty() && r.breps.size() == 1 && r.breps[0]->IsSolid());
}

TEST(boolean_11_boxes_touching_on_a_face)
{
    auto a = box(0, 0, 0, 10, 10, 10), b = box(0, 0, 10, 10, 10, 20);
    CHECK(solidOf(dn::booleanSolids(*a, *b, dn::BooleanOp::Union, kTol), 2000, "stacked"));
    // Offset on top: part of the faces shared.
    auto c = box(5, 5, 10, 15, 15, 20);
    CHECK(solidOf(dn::booleanSolids(*a, *c, dn::BooleanOp::Union, kTol), 2000, "offset stack"));
    // Side by side, flush on three faces.
    auto d = box(10, 0, 0, 20, 10, 10);
    CHECK(solidOf(dn::booleanSolids(*a, *d, dn::BooleanOp::Union, kTol), 2000, "side by side"));
    // A notch: a box flush with the top, taken out.
    auto e = box(2, 2, 5, 8, 8, 10);
    CHECK(solidOf(dn::booleanSolids(*a, *e, dn::BooleanOp::Difference, kTol), 1000 - 180, "notch"));
}

TEST(boolean_not_meeting)
{
    auto a = box(0, 0, 0, 10, 10, 10), far = box(20, 0, 0, 30, 10, 10), in = box(2, 2, 2, 4, 4, 4);
    auto u = dn::booleanSolids(*a, *far, dn::BooleanOp::Union, kTol);
    CHECK(!u.meet && u.breps.size() == 2);
    auto i = dn::booleanSolids(*a, *far, dn::BooleanOp::Intersection, kTol);
    CHECK(i.error.empty() && i.breps.empty());
    CHECK(solidOf(dn::booleanSolids(*a, *in, dn::BooleanOp::Union, kTol), 1000, "contained union"));
    CHECK(solidOf(dn::booleanSolids(*a, *in, dn::BooleanOp::Intersection, kTol), 8, "contained intersection"));
    // 2026-12-25 (card HARD, 12_void_inside): the contained box taken out leaves a hollow (it was refused before).
    CHECK(solidOf(dn::booleanSolids(*a, *in, dn::BooleanOp::Difference, kTol), 992, "contained difference: a hollow"));
    CHECK(dn::booleanSolids(*a, *in, dn::BooleanOp::Difference, kTol).meet);
}

TEST(boolean_quick)
{
    // An everyday boolean stays well under a second.
    auto bx = box(0, 0, 0, 10, 10, 10);
    auto cyl = cylinder(ON_Plane(P(5, 5, -5), ON_3dVector(0, 0, 1)), 3, 20);
    auto s = sphere(5, P(0, 0, 0));
    const auto t0 = std::chrono::steady_clock::now();
    auto r1 = dn::booleanSolids(*bx, *cyl, dn::BooleanOp::Difference, kTol);
    const auto t1 = std::chrono::steady_clock::now();
    auto r2 = dn::booleanSolids(*s, *bx, dn::BooleanOp::Difference, kTol);
    const auto t2 = std::chrono::steady_clock::now();
    const double a = std::chrono::duration<double, std::milli>(t1 - t0).count(), b = std::chrono::duration<double, std::milli>(t2 - t1).count();
    std::fprintf(stderr, "  box - cylinder %.0f ms, sphere - box %.0f ms\n", a, b);
    CHECK(a < testing::loadScaled(0.3) * 1000 && b < testing::loadScaled(0.3) * 1000);  // card 56A: under load too
}

TEST(boolean_more_shapes_add_up)
{
    // For each pair: union + intersection = a + b, and a - b = a - (a and b); every result a closed solid.
    struct Case {
        const char* name;
        std::unique_ptr<ON_Brep> a, b;
    };
    std::vector<Case> cases;
    cases.push_back({"crossing cylinders", cylinder(ON_Plane(P(0, 0, -10), ON_3dVector(0, 0, 1)), 4, 20),
                     cylinder(ON_Plane(P(-10, 0, 0), ON_3dVector(1, 0, 0)), 3, 20)});
    cases.push_back({"two spheres", sphere(5, P(0, 0, 0)), sphere(4, P(6, 1, 0.5))});
    cases.push_back({"sphere and box top", box(0, 0, 0, 10, 10, 10), sphere(4, P(5, 5, 10))});
    cases.push_back({"half-inserted cylinder", box(0, 0, 0, 10, 10, 10), cylinder(ON_Plane(P(10, 5, -5), ON_3dVector(0, 0, 1)), 3, 20)});
    cases.push_back({"slanted cylinder", box(0, 0, 0, 10, 10, 10), cylinder(ON_Plane(P(2, 3, -4), ON_3dVector(0.3, 0.2, 1)), 2, 18)});
    cases.push_back({"cylinder flush with bottom", box(0, 0, 0, 10, 10, 10), cylinder(ON_Plane(P(10, 5, 0), ON_3dVector(0, 0, 1)), 3, 15)});
    // Standing on the same plane, different heights; the box's side face passes through the cylinder's
    // axis and its seam (user report): the seam line was found twice and the bottom edge split twice
    // a hair apart.
    cases.push_back({"seam on a box face", cylinder(ON_Plane(P(0, 0, 0), ON_3dVector(0, 0, 1)), 5.29, 11.83),
                     box(0.16, 0, 0, 16.26, 15.6, 11.46)});
    cases.push_back({"box corner on the axis", cylinder(ON_Plane(P(0, 0, 0), ON_3dVector(0, 0, 1)), 5, 12), box(0, 0, 0, 10, 10, 8)});
    cases.push_back({"seam on a face, box taller", cylinder(ON_Plane(P(0, 0, 0), ON_3dVector(0, 0, 1)), 5, 8), box(-2, 0, 0, 10, 10, 12)});
    for (auto& c : cases) {
        auto u = dn::booleanSolids(*c.a, *c.b, dn::BooleanOp::Union, kTol);
        auto i = dn::booleanSolids(*c.a, *c.b, dn::BooleanOp::Intersection, kTol);
        auto d = dn::booleanSolids(*c.a, *c.b, dn::BooleanOp::Difference, kTol);
        auto total = [&](const dn::BooleanResult& r, bool& ok) {
            double v = 0;
            ok = ok && r.error.empty() && !r.breps.empty();
            for (const auto& b : r.breps) {
                ok = ok && valid(*b) && b->IsSolid();
                v += volume(*b);
            }
            return v;
        };
        bool ok = true;
        const double va = volume(*c.a), vb = volume(*c.b);
        const double vu = total(u, ok), vi = total(i, ok), vd = total(d, ok);
        ok = ok && std::abs(vu + vi - va - vb) <= 0.002 * (va + vb) && std::abs(vd - (va - vi)) <= 0.002 * va;
        if (!ok)
            std::fprintf(stderr, "  %s: errors '%s' '%s' '%s'; a %.3f b %.3f union %.3f inter %.3f diff %.3f\n", c.name, u.error.c_str(),
                         i.error.c_str(), d.error.c_str(), va, vb, vu, vi, vd);
        CHECK(ok);
    }
}

TEST(boolean_commands)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    // The reason, not the "...: cancelled" line after it (batch 27C: a Boolean that changes nothing ends cancelled).
    run.onMessage([&](const std::string& m) {
        if (m.find(": cancelled") == std::string::npos) said = m;
    });
    auto a = box(0, 0, 0, 10, 10, 10), b = box(5, 5, 5, 15, 15, 15);
    const auto ia = doc.add(*a), ib = doc.add(*b);
    // Union of two selected boxes: one solid in their place, selected.
    doc.setSelection({ia, ib});
    run.typed("BooleanUnion");
    CHECK(!run.active() && doc.objects().size() == 1 && !doc.find(ia) && !doc.find(ib));
    CHECK(said == "2 solids replaced by 1 solid." && doc.selected().size() == 1);
    const auto* u = doc.selected().empty() ? nullptr : ON_Brep::Cast(doc.find(doc.selected()[0])->geometry.get());
    CHECK(u && u->IsSolid() && std::abs(volume(*u) - 1875) < 2);
    // One undo brings both boxes back.
    run.typed("Undo");
    CHECK(doc.find(ia) && doc.find(ib) && doc.objects().size() == 2);
    // Difference, selecting after starting: from the first box, subtract the second.
    doc.clearSelection();
    run.typed("BooleanDifference");
    CHECK(run.active());
    doc.setSelection({ia});
    run.typed("");
    CHECK(run.active() && doc.selected().empty());
    doc.setSelection({ib});
    run.typed("");
    CHECK(!run.active() && doc.objects().size() == 1);
    const auto* d = doc.objects().empty() ? nullptr : ON_Brep::Cast(doc.objects().begin()->geometry.get());
    CHECK(d && d->IsSolid() && std::abs(volume(*d) - 875) < 2);
    run.typed("Undo");
    // Intersection with the first set chosen beforehand.
    doc.setSelection({ia});
    run.typed("BooleanIntersection");
    CHECK(run.active());
    doc.setSelection({ib});
    run.typed("");
    CHECK(!run.active() && doc.objects().size() == 1);
    run.typed("Undo");
    // Apart: nothing changes. An open surface: refused.
    auto far = box(50, 0, 0, 60, 10, 10);
    const auto ifar = doc.add(*far);
    doc.setSelection({ia, ifar});
    run.typed("BooleanUnion");
    CHECK(said.find("do not intersect") != std::string::npos && doc.find(ia) && doc.find(ifar));
    ON_Brep open(*a);
    open.DeleteFace(open.m_F[0], true);
    open.Compact();
    const auto iopen = doc.add(open);
    doc.setSelection({ib, iopen});
    run.typed("BooleanUnion");
    CHECK(said.find("Only closed solids") != std::string::npos && doc.find(ib) && doc.find(iopen));
}

TEST(boolean_12_saved_and_reopened)
{
    // The results of cases 7-11, side by side, saved and read back: valid closed solids, same volumes.
    // (DNURBS_BOOLEAN_3DM names a file to keep, for opening elsewhere.)
    std::vector<std::pair<dn::BooleanResult, double>> made;
    {
        auto bx = box(0, 0, 0, 10, 10, 10);
        made.push_back({dn::booleanSolids(*bx, *cylinder(ON_Plane(P(5, 5, -5), ON_3dVector(0, 0, 1)), 3, 20), dn::BooleanOp::Difference, kTol),
                        1000 - ON_PI * 90});
        made.push_back({dn::booleanSolids(*bx, *box(5, 5, 5, 15, 15, 15), dn::BooleanOp::Union, kTol), 1875});
        made.push_back({dn::booleanSolids(*bx, *box(5, 5, 5, 15, 15, 15), dn::BooleanOp::Intersection, kTol), 125});
        made.push_back({dn::booleanSolids(*sphere(5, P(0, 0, 0)), *bx, dn::BooleanOp::Difference, kTol), 4.0 / 3 * ON_PI * 125 * 7 / 8});
        made.push_back({dn::booleanSolids(*bx, *box(5, 5, 10, 15, 15, 20), dn::BooleanOp::Union, kTol), 2000});
    }
    dn::Document doc;
    std::vector<double> expect;
    for (size_t i = 0; i < made.size(); ++i) {
        CHECK(made[i].first.breps.size() == 1);
        if (made[i].first.breps.size() != 1) continue;
        ON_Brep b(*made[i].first.breps[0]);
        b.Translate(ON_3dVector(18.0 * double(i), 0, 0));
        doc.add(b);
        expect.push_back(made[i].second);
    }
    const char* keep = std::getenv("DNURBS_BOOLEAN_3DM");
    const std::string path = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_boolean.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == expect.size());
    for (size_t i = 0; i < back.objects().size() && i < expect.size(); ++i) {
        const auto* b = ON_Brep::Cast(back.objects()[i].geometry.get());
        CHECK(b && valid(*b) && b->IsSolid() && std::abs(volume(*b) - expect[i]) <= 0.002 * expect[i]);
    }
    if (!keep) std::filesystem::remove(path);
}

TEST(boolean_three_cylinders_on_one_plane)
{
    // Three overlapping cylinders standing on z = 0 (user report): the union failed at the second step,
    // where a point carried over from the first union's edge split an edge a hair from its own end.
    // Any order gives one closed solid of the same volume; so do the other operations.
    struct C {
        double x, y, r, h;
    };
    const C cs[3] = {{-3.5054, -9.8033, 7.9833, 16.0358}, {-18.8763, -12.0768, 10.1143, 29.1790}, {-8.3293, 0.3817, 8.7070, 23.1921}};
    std::vector<std::unique_ptr<ON_Brep>> cyl;
    for (const C& c : cs) cyl.push_back(cylinder(ON_Plane(P(c.x, c.y, 0), ON_3dVector(0, 0, 1)), c.r, c.h));
    int order[3] = {0, 1, 2};
    double first = -1;
    do {
        std::vector<const ON_Brep*> in{cyl[size_t(order[0])].get(), cyl[size_t(order[1])].get(), cyl[size_t(order[2])].get()};
        auto r = dn::booleanSets(in, {}, dn::BooleanOp::Union, kTol);
        const bool ok = r.error.empty() && r.breps.size() == 1 && valid(*r.breps[0]) && r.breps[0]->IsSolid();
        const double v = ok ? volume(*r.breps[0]) : -1;
        if (first < 0) first = v;
        if (!ok || std::abs(v - first) > 0.001 * first)
            std::fprintf(stderr, "  order %d %d %d: error '%s', %zu breps, volume %.3f\n", order[0], order[1], order[2], r.error.c_str(), r.breps.size(), v);
        CHECK(ok && std::abs(v - first) <= 0.001 * first);
    } while (std::next_permutation(order, order + 3));
    // The first two united, then the third taken away / intersected.
    auto u = dn::booleanSolids(*cyl[0], *cyl[1], dn::BooleanOp::Union, kTol);
    CHECK(u.breps.size() == 1);
    if (u.breps.size() == 1) {
        auto d = dn::booleanSolids(*u.breps[0], *cyl[2], dn::BooleanOp::Difference, kTol);
        auto i = dn::booleanSolids(*u.breps[0], *cyl[2], dn::BooleanOp::Intersection, kTol);
        bool ok = d.error.empty() && i.error.empty() && !d.breps.empty() && !i.breps.empty();
        double vd = 0, vi = 0;
        for (auto& b : d.breps) ok = ok && b->IsSolid(), vd += volume(*b);
        for (auto& b : i.breps) ok = ok && b->IsSolid(), vi += volume(*b);
        // union of all + intersection = (first two) + third
        ok = ok && std::abs(first + vi - volume(*u.breps[0]) - volume(*cyl[2])) < 0.002 * first && std::abs(vd + vi - volume(*u.breps[0])) < 0.002 * first;
        CHECK(ok);
    }
}

TEST(boolean_two_spheres_quick)
{
    // User report: a union of two spheres felt slow. The boolean and the display mesh of its result
    // (two trimmed sphere faces) both stay well under a second.
    auto a = sphere(5, P(0, 0, 0)), b = sphere(4, P(6, 1, 0.5));
    const auto t0 = std::chrono::steady_clock::now();
    auto r = dn::booleanSolids(*a, *b, dn::BooleanOp::Union, kTol);
    const auto t1 = std::chrono::steady_clock::now();
    CHECK(r.breps.size() == 1);
    const auto m = r.breps.empty() ? dn::DisplayMesh{} : dn::meshBrep(*r.breps[0]);
    const auto t2 = std::chrono::steady_clock::now();
    const double tb = std::chrono::duration<double, std::milli>(t1 - t0).count(), tm = std::chrono::duration<double, std::milli>(t2 - t1).count();
    std::fprintf(stderr, "  union %.0f ms, display mesh %.0f ms (%zu faces)\n", tb, tm, m.faces.size());
    CHECK(tb < testing::loadScaled(0.15) * 1000 && tm < testing::loadScaled(0.15) * 1000 && !m.faces.empty());  // card 56A
}

TEST(boolean_cylinder_pointing_down_through_holed_plate)
{
    // A plate with a hole already through it, then a cylinder whose axis points down (from above the plate
    // to below it): its wall must be cut at the top and the bottom faces whatever its height.
    auto plate = box(0, 0, 0, 20, 20, 5);
    auto first = cylinder(ON_Plane(P(5, 5, -1), ON_3dVector(0, 0, 1)), 2, 7);
    auto holed = dn::booleanSolids(*plate, *first, dn::BooleanOp::Difference, kTol);
    CHECK(solidOf(holed, 2000 - ON_PI * 4 * 5, "plate - first hole"));
    if (holed.breps.size() != 1) return;
    for (double top : {6.0, 5.298, 5.5, 7.3}) {
        for (double sign : {-1.0, 1.0}) {
            const ON_Plane pl(P(15, 15, sign < 0 ? top : -0.6), ON_3dVector(0, 0, sign));
            auto c = cylinder(pl, 2, top + 0.6);
            auto r = dn::booleanSolids(*holed.breps[0], *c, dn::BooleanOp::Difference, kTol);
            char name[64];
            std::snprintf(name, sizeof name, "second hole, top %g, axis %+g", top, sign);
            CHECK(solidOf(r, 2000 - 2 * ON_PI * 4 * 5, name));
        }
    }
    // The same down-pointing cylinders through the plain plate.
    for (double top : {6.0, 5.298}) {
        auto c = cylinder(ON_Plane(P(15, 15, top), ON_3dVector(0, 0, -1)), 2, top + 0.6);
        CHECK(solidOf(dn::booleanSolids(*plate, *c, dn::BooleanOp::Difference, kTol), 2000 - ON_PI * 4 * 5, "plain plate"));
    }
}
