// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card HARD (docs/commands/hard_cases.md): a loft through a section with a corner is one face that folds along lines
// (creases) running from the bottom to the top and fading out there. Three things went wrong on it:
// - a level cut round it came in pieces that ended 0.036 apart at each fold ("The cut must run from edge to edge");
// - a fillet of its top edge was refused with "The radius is too large for the faces' curvature", whatever the radius;
// - a shell was refused with "The distance is larger than the surface's bend radius", far under what the face allows.
// Now the cut is made; the fillet is made on the faces divided along the folds where OCCT is in the program (the
// kernel ladder's 11_free_loft_rim and tests/mcp/test_creased_loft_live.py check that), and here, without OCCT, both
// refusals name the folds.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/Cutting.h"
#include "core/DivideCreases.h"
#include "core/Loft.h"
#include "core/Measure.h"
#include "core/MoveFace.h"
#include "core/SolidKernel.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {

const double kTol = 0.001;

std::unique_ptr<ON_NurbsCurve> circleAt(double x, double y, double z, double r)
{
    auto c = std::make_unique<ON_NurbsCurve>();
    ON_Circle(ON_Plane(ON_3dPoint(x, y, z), ON_3dVector::ZAxis), r).GetNurbForm(*c);
    return c;
}

// A circle, a dented section (one point pulled in: a corner of 44 degrees; one pushed out), a smaller circle; capped.
std::unique_ptr<ON_Brep> creasedLoft()
{
    auto c0 = circleAt(0, 0, 0, 4), c1 = circleAt(0.5, 0, 5, 5), c2 = circleAt(0, 0.5, 10, 3);
    ON_4dPoint cv;
    c1->GetCV(2, cv);
    c1->SetCV(2, ON_4dPoint(cv.x * 0.6, cv.y * 0.6, cv.z, cv.w));
    c1->GetCV(5, cv);
    c1->SetCV(5, ON_4dPoint(cv.x * 1.3, cv.y * 1.3, cv.z, cv.w));
    dn::LoftResult lr = dn::loftCurves({c0.get(), c1.get(), c2.get()}, dn::LoftStyle::Normal, false, kTol);
    if (!lr.brep) return nullptr;
    return std::move(dn::capPlanarHoles(*lr.brep, kTol).brep);
}

std::unique_ptr<ON_Brep> levelSquare(double z)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : {ON_3dPoint(-9, -9, z), ON_3dPoint(9, -9, z), ON_3dPoint(9, 9, z), ON_3dPoint(-9, 9, z), ON_3dPoint(-9, -9, z)}) pl.Append(p);
    const ON_PolylineCurve outline(pl);
    auto made = dn::planarSurfaces({&outline}, ON_3dVector::ZAxis, kTol);
    return made.breps.size() == 1 ? std::move(made.breps[0]) : nullptr;
}

std::vector<int> rim(const ON_Brep& b)
{
    std::vector<int> e;
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (std::abs(b.m_E[i].PointAtStart().z - 10) < 1e-6 && std::abs(b.m_E[i].PointAt(b.m_E[i].Domain().Mid()).z - 10) < 1e-6) e.push_back(i);
    return e;
}

}  // namespace

TEST(creased_loft_folds)
{
    auto b = creasedLoft();
    CHECK(b && b->IsSolid() && b->m_F.Count() == 3);
    if (!b) return;
    // the side is one face, folding along lines: the three the dented section makes, and the eight a loft through
    // circles on different centres has where their quarter points fall
    int side = -1;
    for (int i = 0; i < b->m_F.Count(); ++i)
        if (!b->m_F[i].SurfaceOf()->IsPlanar(nullptr, kTol)) side = i;
    CHECK(side >= 0);
    if (side < 0) return;
    const size_t folds = dn::creasesOf(b->m_F[side], false, ON_PI / 180).size();
    std::printf("    folds of more than a degree: %zu\n", folds);
    CHECK(folds == 11);
}

TEST(creased_loft_level_cuts)
{
    auto b = creasedLoft();
    CHECK(b != nullptr);
    if (!b) return;
    const double whole = dn::brepAreaProperties(*b).size;
    for (double z : {3.0, 5.0, 8.0}) {  // between two sections; at the middle section (the surface's own knot line); near the top
        auto plane = levelSquare(z);
        CHECK(plane != nullptr);
        if (!plane) continue;
        // the curve round the side: its pieces end on one another
        dn::BrepCuts cuts = dn::cutsBetween(*b, *plane, kTol);
        double gap = 0;
        for (size_t i = 0; i < cuts.cuts.size(); ++i) {
            for (const ON_3dPoint& end : {cuts.cuts[i].curve->PointAtStart(), cuts.cuts[i].curve->PointAtEnd()}) {
                double nearest = 1e300;
                for (size_t j = 0; j < cuts.cuts.size(); ++j) {
                    if (j == i) continue;
                    nearest = std::min({nearest, end.DistanceTo(cuts.cuts[j].curve->PointAtStart()), end.DistanceTo(cuts.cuts[j].curve->PointAtEnd())});
                }
                gap = std::max(gap, nearest);
            }
        }
        std::printf("    z %g: %zu pieces of curve, ends at most %.2g apart\n", z, cuts.cuts.size(), gap);
        CHECK(cuts.cuts.size() >= 2 && gap <= kTol);
        dn::BrepPieces p = dn::cutBrep(*b, {plane.get()}, ON_3dVector::ZAxis, kTol);
        CHECK(p.whole != nullptr);
        CHECK(p.regions == 2);
        if (!p.whole) {
            std::printf("    z %g: %s\n", z, p.warning.c_str());
            continue;
        }
        double sum = 0;
        for (int r = 0; r < p.regions; ++r)
            if (auto piece = dn::regionBrep(p, r)) {
                CHECK(piece->IsValid());
                sum += dn::brepAreaProperties(*piece).size;
            }
        std::printf("    z %g: the two parts' areas %.6f, the whole %.6f\n", z, sum, whole);
        CHECK(std::abs(sum - whole) <= 1e-4 * whole);
    }
}

// Without OCCT (this program has none): the edge is not rounded, and the reason is the folds, at any radius.
TEST(creased_loft_rim_fillet_says_the_folds)
{
    auto b = creasedLoft();
    CHECK(b != nullptr);
    if (!b) return;
    for (double r : {0.5, 0.1}) {
        dn::EdgeRoundResult made = dn::roundEdges(*b, rim(*b), r, false, kTol);
        const std::string why = made.why.empty() ? std::string() : made.why[0];
        std::printf("    r %g: %s%s\n", r, made.brep ? "made. " : "", why.c_str());
        if (made.brep && made.failed.empty()) {  // a program with OCCT makes it
            CHECK(made.brep->IsSolid() && made.brep->IsValid());
            bool said = false;
            for (const auto& n : made.notes) said = said || n.find("folds along 11 lines") != std::string::npos;
            CHECK(said);
            continue;
        }
        CHECK(why.find("folds along 11 lines") != std::string::npos);
        CHECK(why.find("radius is too large") == std::string::npos);
    }
    // a loft without a corner in its sections is rounded as before, with no word about folds
    auto c0 = circleAt(0, 0, 0, 4), c1 = circleAt(0, 0, 5, 5), c2 = circleAt(0, 0, 10, 3);
    dn::LoftResult lr = dn::loftCurves({c0.get(), c1.get(), c2.get()}, dn::LoftStyle::Normal, false, kTol);
    CHECK(lr.brep != nullptr);
    if (!lr.brep) return;
    auto smooth = std::move(dn::capPlanarHoles(*lr.brep, kTol).brep);
    CHECK(smooth != nullptr);
    if (!smooth) return;
    dn::EdgeRoundResult made = dn::roundEdges(*smooth, rim(*smooth), 0.5, false, kTol);
    CHECK(made.brep && made.failed.empty() && made.notes.empty());
    if (made.brep) CHECK(made.brep->IsSolid() && made.brep->IsValid());
}

TEST(creased_loft_shell_says_the_folds)
{
    auto b = creasedLoft();
    CHECK(b != nullptr);
    if (!b) return;
    int top = -1;
    for (int i = 0; i < b->m_F.Count(); ++i) {
        ON_Plane pl;
        if (b->m_F[i].SurfaceOf()->IsPlanar(&pl, kTol) && std::abs(pl.origin.z - 10) < 1e-6) top = i;
    }
    CHECK(top >= 0);
    if (top < 0) return;
    dn::MoveFacesResult r = dn::shellSolid(*b, {top}, 0.5, kTol);
    std::printf("    shell 0.5: %s%s\n", r.brep ? "made. " : "", r.why.c_str());
    CHECK(!r.brep);
    CHECK(r.why.find("folds along 11 lines") != std::string::npos);
    CHECK(r.why.find("bend radius") == std::string::npos);
}
