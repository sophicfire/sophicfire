// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cutting faces along intersection curves (docs/commands/boolean.md, step two).
#include <cmath>
#include <cstdio>

#include <chrono>

#include "core/Meshing.h"
#include "core/SplitBrep.h"
#include "core/SurfaceIntersect.h"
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

// Both breps split along where they cut each other.
std::pair<dn::SplitResult, dn::SplitResult> splitBoth(const ON_Brep& a, const ON_Brep& b, dn::BrepCuts& cuts)
{
    cuts = dn::cutsBetween(a, b, kTol);
    std::vector<dn::FaceCurve> ca, cb;
    for (const auto& c : cuts.cuts) {
        ca.push_back({c.faceA, c.uvA.get(), c.curve.get()});
        cb.push_back({c.faceB, c.uvB.get(), c.curve.get()});
    }
    return {dn::splitFaces(a, ca, kTol), dn::splitFaces(b, cb, kTol)};
}

bool valid(const ON_Brep& b)
{
    ON_wString s;
    ON_TextLog log(s);
    if (b.IsValid(&log)) return true;
    std::fprintf(stderr, "%ls\n", static_cast<const wchar_t*>(s));
    return false;
}
}  // namespace

TEST(split_1_box_by_half_inserted_cylinder)
{
    auto bx = box(0, 0, 0, 10, 10, 10);
    auto cyl = cylinder(ON_Plane(P(10, 5, -5), ON_3dVector(0, 0, 1)), 3, 20);
    dn::BrepCuts cuts;
    auto [sa, sb] = splitBoth(*bx, *cyl, cuts);
    CHECK(sa.brep && valid(*sa.brep) && sa.brep->IsSolid());
    // Top and bottom each in two, the side at x = 10 in three (two vertical cuts).
    CHECK(sa.brep && sa.brep->m_F.Count() == 10 && sa.fromFace.size() == 10);
    CHECK(sb.brep && valid(*sb.brep) && sb.brep->IsSolid());
    // The cylinder's side in two (inside the box, outside it), plus its two ends.
    CHECK(sb.brep && sb.brep->m_F.Count() == 4);
}

namespace {
std::unique_ptr<ON_Brep> sphere(double r, const ON_3dPoint& c)
{
    const ON_ArcCurve hc(ON_Arc(c + ON_3dVector(0, 0, -r), c + ON_3dVector(r, 0, 0), c + ON_3dVector(0, 0, r)));
    std::string why;
    return dn::revolveCurve(hc, ON_Line(c, c + ON_3dVector(0, 0, 1)), 2 * ON_PI, kTol, why);
}
}  // namespace

TEST(split_2_more_shapes)
{
    struct Case {
        const char* name;
        std::unique_ptr<ON_Brep> a, b;
        int fa, fb;  // expected face counts
    };
    std::vector<Case> cases;
    // Crossing cylinders: each side cut by two loops into three pieces; the upright one's seam runs
    // through one of its pieces, which so is two faces.
    cases.push_back({"cylinders", cylinder(ON_Plane(P(0, 0, -10), ON_3dVector(0, 0, 1)), 4, 20),
                     cylinder(ON_Plane(P(-10, 0, 0), ON_3dVector(1, 0, 0)), 3, 20), 6, 5});
    // Two boxes overlapping at a corner: three faces of each cut.
    cases.push_back({"boxes", box(0, 0, 0, 10, 10, 10), box(5, 5, 5, 15, 15, 15), 9, 9});
    // A sphere taking a bite out of a box's corner region (through its top face).
    cases.push_back({"sphere", box(0, 0, 0, 10, 10, 10), sphere(4, P(5, 5, 10)), 7, 2});
    for (auto& c : cases) {
        dn::BrepCuts cuts;
        auto [sa, sb] = splitBoth(*c.a, *c.b, cuts);
        const int na = sa.brep ? sa.brep->m_F.Count() : -1, nb = sb.brep ? sb.brep->m_F.Count() : -1;
        const bool ok = sa.brep && sb.brep && valid(*sa.brep) && valid(*sb.brep) && sa.brep->IsSolid() && sb.brep->IsSolid() &&
                        na == c.fa && nb == c.fb;
        if (!ok) std::fprintf(stderr, "  %s: faces %d / %d\n", c.name, na, nb);
        CHECK(ok);
        // Cut into pieces, each still encloses the same volume (the pieces' meshes cover it all).
        if (sa.brep && sb.brep) {
            const double va = dn::meshVolume(*c.a), vb = dn::meshVolume(*c.b);
            const double wa = dn::meshVolume(*sa.brep), wb = dn::meshVolume(*sb.brep);
            if (std::abs(wa - va) > 0.002 * va || std::abs(wb - vb) > 0.002 * vb)
                std::fprintf(stderr, "  %s: volumes %.4f -> %.4f, %.4f -> %.4f\n", c.name, va, wa, vb, wb);
            CHECK(std::abs(wa - va) <= 0.002 * va && std::abs(wb - vb) <= 0.002 * vb);
        }
    }
}

TEST(split_3_quick)
{
    // Cutting and then meshing the pieces for display stays quick.
    auto a = cylinder(ON_Plane(P(0, 0, -10), ON_3dVector(0, 0, 1)), 4, 20);
    auto b = cylinder(ON_Plane(P(-10, 0, 0), ON_3dVector(1, 0, 0)), 3, 20);
    const auto t0 = std::chrono::steady_clock::now();
    dn::BrepCuts cuts;
    auto [sa, sb] = splitBoth(*a, *b, cuts);
    const auto t1 = std::chrono::steady_clock::now();
    const auto ma = dn::meshBrep(*sa.brep), mb = dn::meshBrep(*sb.brep);
    const auto t2 = std::chrono::steady_clock::now();
    const double cut = std::chrono::duration<double, std::milli>(t1 - t0).count(), mesh = std::chrono::duration<double, std::milli>(t2 - t1).count();
    std::fprintf(stderr, "  cut %.1f ms, mesh %.1f ms\n", cut, mesh);
    CHECK(cut < testing::loadScaled(0.3) * 1000 && mesh < testing::loadScaled(0.3) * 1000);  // card 56A: under load too
}
