// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 75B (docs/commands/batch75_leftover_fixes.md, 75B 清单): kernel bugs left from batch 46.
//   - 一 1 (L99): BooleanDifference with many separate cutters at once (a plate and thirty cylinders that do not touch
//     one another, packed close, or balls sunk in as seats) takes every cutter, in one Boolean (a few seconds, not 12-18).
//   - 一 3 (L96): a twisted mass's storey plan (Form::planAt, the flat cut) is the same in metres and in millimetres, with
//     each document's own tolerance (0.001 m and 0.001 mm); the twist move's building has the same pieces (its faces
//     still differ by a few: open, see kernel75b_twist_move_units_pieces).
//   - 二 5 (L17): closedMesh on an edge whose speed is zero at its ends (not reproduced this way: kept as a guard).
//   - 二 6 (L79): the shared Delaunay on a regular lattice and on a square grid covers the hull once.
//   - 二 8 (L04): a sphere less a box at its equator (and a hair off it): one closed solid of the right volume.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/SurfaceTools.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/MassForm.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "testing.h"
#include "timing.h"

namespace ms = dn::arch::mass;
namespace bld = dn::arch::building;
namespace st = dn::arch::style;

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1, double tol)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, z1 - z0), true, tol, why);
}

std::unique_ptr<ON_Brep> cylinder(const ON_3dPoint& c, double r, double h, double tol)
{
    std::string why;
    return dn::extrudeCurve(ON_ArcCurve(ON_Circle(ON_Plane(c, ON_3dVector::ZAxis), r)), ON_3dVector(0, 0, h), true, tol, why);
}

double volume(const ON_Brep& b) { return dn::brepVolume(b).value; }

std::unique_ptr<ON_Brep> sphere(double r, const ON_3dPoint& c, double tol)
{
    const ON_ArcCurve hc(ON_Arc(c + ON_3dVector(0, 0, -r), c + ON_3dVector(r, 0, 0), c + ON_3dVector(0, 0, r)));
    std::string why;
    return dn::revolveCurve(hc, ON_Line(c, c + ON_3dVector(0, 0, 1)), 2 * ON_PI, tol, why);
}

}  // namespace

TEST(kernel75b_sphere_difference_at_the_equator)
{
    // 二 8 (L04): a sphere less a box whose bottom is the equator (a dome), and less one whose top is (a bowl); also a
    // hair above and below the equator.
    const double tol = 0.001;
    const auto s = sphere(10, P(0, 0, 0), tol);
    CHECK(s && s->IsSolid());
    if (!s) return;
    const double full = 4.0 / 3 * ON_PI * 1000;
    for (double z : {0.0, 1e-4, -1e-4, 3.0}) {
        for (bool top : {true, false}) {
            const auto cutter = top ? box(-20, -20, z, 20, 20, 20, tol) : box(-20, -20, -20, 20, 20, z, tol);
            const dn::BooleanResult r = dn::booleanSolids(*s, *cutter, dn::BooleanOp::Difference, tol);
            // What is left: the cap below z (top) or above it; volume of a cap of height h: pi h^2 (3R - h) / 3.
            const double h = top ? 10 + z : 10 - z;
            const double want = ON_PI * h * h * (30 - h) / 3;
            const bool ok = r.error.empty() && r.breps.size() == 1 && r.breps[0]->IsSolid() &&
                            std::abs(volume(*r.breps[0]) - want) < 0.003 * full;
            CHECK(ok);
            if (!ok)
                std::printf("    z %g %s: %s, %zu solids%s\n", z, top ? "top off" : "bottom off", r.error.c_str(), r.breps.size(),
                            r.breps.empty() ? "" : (" volume " + std::to_string(volume(*r.breps[0])) + " want " + std::to_string(want)).c_str());
        }
    }
}

TEST(kernel75b_difference_many_separate_cutters)
{
    const double tol = 0.001;
    // A plate 120 x 50 x 4 and 30 cutters apart from one another, taken away at once with BooleanDifference: cylinders
    // through it far apart, cylinders packed close (a hexagonal pack 0.2 apart: their boxes overlap), and balls sunk
    // half into its top (stone seats: they do not pass through).
    enum class Layout { Apart, Packed, Seats };
    for (Layout layout : {Layout::Apart, Layout::Packed, Layout::Seats}) {
        const auto plate = box(0, 0, 0, 120, 50, 4, tol);
        std::vector<std::unique_ptr<ON_Brep>> cut;
        double each = 0;
        int faces = 0;
        for (int i = 0; i < 10; ++i)
            for (int j = 0; j < 3; ++j) {
                if (layout == Layout::Apart) cut.push_back(cylinder(P(8 + 11.5 * i, 10 + 15 * j, -2), 1.5, 8, tol));
                else if (layout == Layout::Packed) cut.push_back(cylinder(P(20 + 3.2 * i + (j % 2) * 1.6, 20 + 2.771 * j, -2), 1.5, 8, tol));
                else cut.push_back(sphere(1.4, P(20 + 3.0 * i + (j % 2) * 1.5, 20 + 2.6 * j, 4), tol));
            }
        each = layout == Layout::Seats ? 2.0 / 3 * ON_PI * 1.4 * 1.4 * 1.4 : ON_PI * 1.5 * 1.5 * 4;
        faces = layout == Layout::Seats ? 6 + 30 : 6 + 30;
        const char* name = layout == Layout::Apart ? "apart" : layout == Layout::Packed ? "packed" : "seats";
        dn::Document doc;
        dn::CommandRunner run{doc};
        std::string said;
        run.onMessage([&](const std::string& m) { said = m; });
        const dn::ObjectId ip = doc.add(*plate);
        std::vector<dn::ObjectId> ic;
        for (const auto& c : cut) ic.push_back(doc.add(*c));
        const auto t0 = std::chrono::steady_clock::now();
        run.typed("BooleanDifference");
        doc.setSelection({ip});
        run.typed("");
        doc.setSelection(ic);
        run.typed("");
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        CHECK(!run.active());
        CHECK(doc.objects().size() == 1);
        const ON_Brep* d = doc.objects().empty() ? nullptr : ON_Brep::Cast(doc.objects().begin()->geometry.get());
        const double want = 120 * 50 * 4 - 30 * each;
        CHECK(d && d->IsSolid() && d->IsValid());
        if (d) CHECK(std::abs(volume(*d) - want) < 0.002 * want);
        CHECK(d && d->m_F.Count() >= faces);
        std::printf("    %s: %.2f s, %zu objects, %d faces; %s\n", name, took, doc.objects().size(), d ? d->m_F.Count() : 0, said.c_str());
        CHECK(took < testing::loadScaled(60));  // card 56A
    }
}

TEST(kernel75b_flat_cut_same_in_metres_and_millimetres)
{
    // A twisted tower (as the twist move makes it): its storey plans at several heights, built in a metre document
    // (tolerance 0.001 m) and in a millimetre one (tolerance 0.001 mm).
    auto make = [](double m, double tol) {
        ms::Request rq;
        rq.m = m, rq.tol = tol;
        rq.plan = bld::Region{{bld::Pt(0, 0), bld::Pt(30 * m, 0), bld::Pt(30 * m, 20 * m), bld::Pt(0, 20 * m)}, {}};
        rq.height = 90 * m, rq.storeys = 24;
        std::string why;
        if (!ms::parseOps("twist 90", m, rq.ops, why)) std::printf("    read: %s\n", why.c_str());
        return ms::makeForm(rq);
    };
    const ms::Form M = make(1, 0.001), MM = make(1000, 0.001);
    CHECK(M.ok && MM.ok);
    if (!M.ok || !MM.ok) return;
    int differ = 0;
    for (double zm : {5.0, 22.0, 45.0, 61.0, 83.0}) {
        bld::Region a, b;
        const bool ha = M.planAt(zm, a), hb = MM.planAt(zm * 1000, b);
        CHECK(ha && hb);
        if (!ha || !hb) continue;
        const double areaA = a.area(), areaB = b.area() / 1e6;
        if (a.outer.size() != b.outer.size() || std::abs(areaA - areaB) > 1e-3 * areaA) {
            ++differ;
            std::printf("    at %g m: %zu corners (%.4f m2) in metres, %zu (%.4f m2) in millimetres\n", zm, a.outer.size(), areaA,
                        b.outer.size(), areaB);
        }
    }
    CHECK(differ == 0);
}

TEST(kernel75b_delaunay_regular_lattice)
{
    // 二 6 (L79): a perfectly regular lattice (rows offset half a cell) inside an evenly spaced outline, as Cloth and
    // Inflate lay them out, with no jitter: many points on one circle. The triangles cover the hull once.
    for (double cell : {0.5, 1.0, 0.25}) {
        std::vector<ON_2dPoint> pts;
        const double W = 10, H = 6;
        for (double x = 0; x < W - 1e-9; x += cell) pts.push_back(ON_2dPoint(x, 0));
        for (double y = 0; y < H - 1e-9; y += cell) pts.push_back(ON_2dPoint(W, y));
        for (double x = W; x > 1e-9; x -= cell) pts.push_back(ON_2dPoint(x, H));
        for (double y = H; y > 1e-9; y -= cell) pts.push_back(ON_2dPoint(0, y));
        const double dy = cell * 0.8660254037844386;
        int row = 0;
        for (double y = 0.5 * dy; y < H; y += dy, ++row)
            for (double x = (row % 2 ? 0.5 * cell : 0.0) + 0.25 * cell; x < W; x += cell)
                if (x > 0.55 * cell && x < W - 0.55 * cell && y > 0.55 * cell && y < H - 0.55 * cell) pts.push_back(ON_2dPoint(x, y));
        // And a square grid (every row the same), points on one circle four at a time everywhere.
        std::vector<ON_2dPoint> grid;
        for (double x = 0; x <= W + 1e-9; x += cell)
            for (double y = 0; y <= H + 1e-9; y += cell) grid.push_back(ON_2dPoint(x, y));
        for (const auto* set : {&pts, &grid}) {
            const auto tris = dn::delaunayTriangles(*set);
            double area = 0, neg = 0;
            for (const auto& t : tris) {
                const ON_2dPoint &a = (*set)[size_t(t[0])], &b = (*set)[size_t(t[1])], &c = (*set)[size_t(t[2])];
                const double ar = 0.5 * ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
                area += ar;
                if (ar < -1e-12) neg += ar;
            }
            CHECK(!tris.empty());
            CHECK(std::abs(area - W * H) < 1e-6 * W * H && neg == 0);
            // The triangles for a picture (DN_75B_DUMP=<folder>): "x y" points, then "a b c" triangles.
            if (const char* dump = std::getenv("DN_75B_DUMP"); dump && cell == 0.5) {
                FILE* f = std::fopen((std::string(dump) + (set == &pts ? "/delaunay_lattice.txt" : "/delaunay_grid.txt")).c_str(), "w");
                if (f) {
                    std::fprintf(f, "%zu %zu\n", set->size(), tris.size());
                    for (const auto& q : *set) std::fprintf(f, "%.9g %.9g\n", q.x, q.y);
                    for (const auto& t : tris) std::fprintf(f, "%d %d %d\n", t[0], t[1], t[2]);
                    std::fclose(f);
                }
            }
            if (tris.empty() || std::abs(area - W * H) >= 1e-6 * W * H)
                std::printf("    cell %g, %s: %zu triangles, area %g (want %g)\n", cell, set == &pts ? "lattice" : "grid", tris.size(), area, W * H);
        }
    }
}

TEST(kernel75b_closed_mesh_slow_ends)
{
    // 二 5 (L17): an edge whose parameter barely moves at its ends (a curve with its end control points doubled: the
    // speed is zero there). closedMesh is quick and keeps the mesh closed.
    ON_NurbsCurve c(3, false, 4, 9);
    const ON_3dPoint cv[9] = {P(0, 0), P(0, 0), P(10, -2), P(20, 0), P(22, 10), P(10, 14), P(-2, 10), P(0, 0), P(0, 0)};
    for (int i = 0; i < 9; ++i) c.SetCV(i, cv[i]);
    c.MakeClampedUniformKnotVector();
    CHECK(c.IsClosed());
    std::string why;
    const auto solid = dn::extrudeCurve(c, ON_3dVector(0, 0, 5), true, 0.001, why);
    CHECK(solid && solid->IsSolid());
    if (!solid) return;
    dn::MeshSettings set;
    set.maxDeviation = 0.01;
    const auto t0 = std::chrono::steady_clock::now();
    int lost = 0;
    const ON_Mesh m = dn::closedMesh(*solid, set, &lost);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    closedMesh: %.2f s, %d faces, %d not recovered\n", took, m.m_F.Count(), lost);
    CHECK(took < testing::loadScaled(5));  // card 56A
    CHECK(m.m_F.Count() > 0 && m.IsClosed());
}

TEST(kernel75b_twist_move_units_pieces)
{
    // 一 3 (L96), as the units fix compares styles (test_arch_units_fix): the twist move on the neutral style in a metre
    // and a millimetre model (Rules::unit). Checked: the same pieces. NOT fixed (left for batch 58, printed here): the faces
    // of some floor slabs and curtain panels still differ by a few (4006 / 4018 at 4 storeys). Found by card 75B: not the
    // flat cut of Form::planAt (a twist's storey plans come out the same in both); the mass is cut through
    // form::cutMesh's closedMesh, which is the same in both (checked: 13716 faces each); the slabs differ although the
    // storey plans match, so the cause is after the section, in the slab regions (BuildingRules combine of secAt at
    // s.z +- eLevel, Floors thinned / regionsOf).
    for (const char* move : {R"({"op":"twist"})", R"({"op":"twist","angle":90})", R"({"op":"twist","angle":45,"per":"storey"})"}) {
        dn::json::Value style, with;
        std::string why;
        CHECK(st::resolve("neutral", style, why));
        const auto mv = dn::json::parse(move);
        CHECK(mv && dn::arch::moves::withMove(style, *mv, with, why));
        for (int storeys : {4, 9}) {
            bld::Building A, B;
            for (double unit : {1.0, 1000.0}) {
                bld::Rules r;
                r.unit = unit;
                r.function = "residential", r.units = "off", r.detail = "full";
                st::toRules(with, r, [](const std::string&) { return false; });
                bld::Input in;
                in.footprint = bld::Region{{bld::Pt(0, 0), bld::Pt(24 * unit, 0), bld::Pt(24 * unit, 15 * unit), bld::Pt(0, 15 * unit)}, {}};
                in.storeys = storeys;
                (unit == 1 ? A : B) = bld::build(in, r, 1e-6 * unit);
            }
            int fa = 0, fb = 0;
            for (const auto& x : A.pieces) fa += x.brep ? x.brep->m_F.Count() : 0;
            for (const auto& x : B.pieces) fb += x.brep ? x.brep->m_F.Count() : 0;
            CHECK(A.ok && B.ok && A.pieces.size() == B.pieces.size());
            if (fa != fb) std::printf("    (open, batch 58) %s, %d storeys: %d / %d faces in m / mm\n", move, storeys, fa, fb);
        }
    }
}

