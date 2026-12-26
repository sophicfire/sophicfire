// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SCULPT-AI-D (docs/commands/sculpt_ai.md): the deviation check says which side (where ours has too much: it lies
// outside the reference; where too little: inside it), and volume_diff compares the two by volume on a grid of cells.
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Document.h"
#include "core/FitDeviation.h"
#include "core/MeshPrimitives.h"
#include "core/ModelCheck.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::array<ON_3dPoint, 8> boxCorners(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    return {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
            P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
}

ON_Mesh ball(double r, const ON_3dPoint& centre = ON_3dPoint::Origin)
{
    ON_Plane frame = ON_Plane::World_xy;
    frame.SetOrigin(centre);
    return *dn::meshEllipsoid(frame, r, r, r, 40, 60);
}

bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }

}  // namespace

// A ball a unit larger than the reference lies outside it everywhere, a smaller one inside; told from both ways.
TEST(sculpt_d_signed_larger_and_smaller)
{
    dn::Document doc;
    const auto ref = doc.add(ball(10));
    const auto big = doc.add(ball(11));
    const auto small = doc.add(ball(9));
    dn::FitDeviationRequest r;
    r.reference = {ref};
    r.ours = {big};
    const auto b = dn::measureFitDeviation(doc, r);
    CHECK(b.why.empty());
    std::printf("  larger: to: too much %.3f (mean %.3f max %.3f), too little %.3f, signed mean %+.3f, by %s; from: too much %.3f, too little %.3f\n",
                b.to.all.moreShare, b.to.all.moreMean, b.to.all.moreMax, b.to.all.lessShare, b.to.all.signedMean, b.to.sidesBy.c_str(), b.from.all.moreShare,
                b.from.all.lessShare);
    CHECK(b.to.all.sided && b.from.all.sided);
    CHECK(b.to.sidesBy == "winding" && b.from.sidesBy == "winding");
    CHECK(b.to.all.moreShare > 0.999 && b.to.all.lessShare < 0.001);
    CHECK(near(b.to.all.moreMean, 1, 0.03) && near(b.to.all.signedMean, 1, 0.03));
    CHECK(b.from.all.moreShare > 0.999 && b.from.all.lessShare < 0.001);  // every point of the reference is inside ours
    CHECK(near(b.from.all.signedMean, 1, 0.03));
    r.ours = {small};
    const auto s = dn::measureFitDeviation(doc, r);
    std::printf("  smaller: to: too much %.3f, too little %.3f (mean %.3f), signed mean %+.3f; from: too little %.3f\n", s.to.all.moreShare, s.to.all.lessShare,
                s.to.all.lessMean, s.to.all.signedMean, s.from.all.lessShare);
    CHECK(s.to.all.lessShare > 0.999 && s.to.all.moreShare < 0.001);
    CHECK(near(s.to.all.lessMean, 1, 0.03) && near(s.to.all.signedMean, -1, 0.03));
    CHECK(s.from.all.lessShare > 0.999);
    // The same ball as the reference: on it everywhere, neither side.
    const auto same = doc.add(ball(10));
    r.ours = {same};
    const auto e = dn::measureFitDeviation(doc, r);
    CHECK(e.to.all.sided && e.to.all.moreShare < 0.001 && e.to.all.lessShare < 0.001 && std::abs(e.to.all.signedMean) < 1e-6);
}

// A ball moved two units along x: outside the reference on the far side (55 of 100 of its area), inside on the near
// side, the largest of each 2 at the two poles of the move. The reference turned inside out tells the same sides.
TEST(sculpt_d_signed_moved)
{
    dn::Document doc;
    const ON_Mesh refMesh = ball(10);
    const auto ref = doc.add(refMesh);
    const auto ours = doc.add(ball(10, P(2, 0, 0)));
    dn::FitDeviationRequest r;
    r.reference = {ref};
    r.ours = {ours};
    const auto m = dn::measureFitDeviation(doc, r);
    const dn::FitStats& t = m.to.all;
    std::printf("  moved: too much %.3f max %.3f at (%.2f, %.2f, %.2f); too little %.3f max %.3f at (%.2f, %.2f, %.2f); signed mean %+.3f\n", t.moreShare, t.moreMax,
                t.moreMaxAt.x, t.moreMaxAt.y, t.moreMaxAt.z, t.lessShare, t.lessMax, t.lessMaxAt.x, t.lessMaxAt.y, t.lessMaxAt.z, t.signedMean);
    CHECK(near(t.moreShare, 0.55, 0.02) && near(t.lessShare, 0.45, 0.02));
    CHECK(near(t.moreMax, 2, 0.05) && t.moreMaxAt.x > 11.5);
    CHECK(near(t.lessMax, 2, 0.05) && t.lessMaxAt.x < -7.5);
    CHECK(t.signedMean > 0);
    // From the reference: its far side (x > 1) lies inside ours (too much there), its near side outside.
    CHECK(near(m.from.all.moreShare, 0.45, 0.02) && near(m.from.all.lessShare, 0.55, 0.02));
    CHECK(m.from.all.moreMaxAt.x > 9 && m.from.all.lessMaxAt.x < -9);
    ON_Mesh flipped = refMesh;
    flipped.Flip();
    const auto ref2 = doc.add(flipped);
    r.reference = {ref2};
    const auto f = dn::measureFitDeviation(doc, r);
    CHECK(f.to.sidesBy == "winding");
    CHECK(near(f.to.all.moreShare, t.moreShare, 1e-9) && near(f.to.all.lessShare, t.lessShare, 1e-9));
}

// An open reference (a flat sheet): the side its normals point to is outside.
TEST(sculpt_d_signed_open_reference)
{
    dn::Document doc;
    const auto sheet = doc.add(*dn::meshPlane({P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0)}, 4, 4));  // facing +z
    const auto above = doc.add(*dn::meshPlane({P(2, 2, 1), P(8, 2, 1), P(8, 8, 1), P(2, 8, 1)}, 3, 3));
    const auto below = doc.add(*dn::meshPlane({P(2, 2, -1), P(8, 2, -1), P(8, 8, -1), P(2, 8, -1)}, 3, 3));
    dn::FitDeviationRequest r;
    r.reference = {sheet};
    r.way = "to";
    r.ours = {above};
    const auto a = dn::measureFitDeviation(doc, r);
    CHECK(a.to.sidesBy == "normals");
    CHECK(a.to.all.sided && a.to.all.moreShare > 0.999 && near(a.to.all.signedMean, 1, 1e-6));
    r.ours = {below};
    const auto b = dn::measureFitDeviation(doc, r);
    CHECK(b.to.all.lessShare > 0.999 && near(b.to.all.signedMean, -1, 1e-6));
}

// Through check: the answer has the sides for each way, in numbers and in the summary; without way= it points to it.
TEST(sculpt_d_signed_check)
{
    dn::Document doc;
    const auto ref = doc.add(ball(10));
    const auto ours = doc.add(ball(10, P(2, 0, 0)));
    dn::CheckRequest q;
    q.ids = {ours};
    q.against = {ref};
    q.checks = {"deviation"};
    q.fitWay = "both";
    const std::string j = dn::runChecks(doc, q).json();
    std::printf("  check: %s\n", j.substr(0, 1500).c_str());
    for (const char* w : {"\"too_much\"", "\"too_little\"", "\"signed_mean\"", "\"share\"", "\"sides_by\"", "too much (the ids outside the reference) over 55%", "too little (inside it) over 45%"})
        CHECK(j.find(w) != std::string::npos);
    dn::CheckRequest plain;
    plain.ids = {ours};
    plain.against = {ref};
    plain.checks = {"deviation"};
    const std::string p = dn::runChecks(doc, plain).json();
    CHECK(p.find("too_much") == std::string::npos);
    CHECK(p.find("way=\\\"both\\\" gives each way apart and the sides") != std::string::npos);
    // Ids alone: no reference in the model, said; a reference marked, measured against it with the sides.
    dn::CheckRequest alone;
    alone.ids = {ours};
    alone.checks = {"deviation"};
    const std::string none = dn::runChecks(doc, alone).json();
    CHECK(none.find("ids alone are measured against the model's references") != std::string::npos);
    CHECK(doc.setReference(ref, true));
    const std::string a = dn::runChecks(doc, alone).json();
    std::printf("  ids alone: %s\n", a.substr(0, 300).c_str());
    CHECK(a.find("\"too_much\"") != std::string::npos && a.find("against: the model's references") != std::string::npos);
}

// volume_diff: a block two units taller than the reference has 200 too much in one place on top and nothing too little; a
// block moved two units has 200 of each, one place a side.
TEST(sculpt_d_volume_diff)
{
    dn::Document doc;
    const auto ref = doc.add(*dn::meshBox(boxCorners(P(0, 0, 0), P(10, 10, 10)), 2, 2, 2));
    const auto tall = doc.add(*dn::meshBox(boxCorners(P(0, 0, 0), P(10, 10, 12)), 2, 2, 2));
    const auto moved = doc.add(*dn::meshBox(boxCorners(P(2, 0, 0), P(12, 10, 10)), 2, 2, 2));
    dn::VolumeDiffRequest r;
    r.reference = {ref};
    r.ours = {tall};
    r.cell = 0.25;
    const auto t = dn::measureVolumeDiff(doc, r);
    CHECK(t.why.empty());
    std::printf("  taller: ours %.1f, reference %.1f, common %.1f, too much %.1f in %d, too little %.1f in %d (cells of %.3g, %zu in the grid)\n", t.ours, t.reference,
                t.common, t.more, t.moreRegions, t.less, t.lessRegions, t.cell, t.cellsInGrid);
    CHECK(near(t.reference, 1000, 1) && near(t.ours, 1200, 1) && near(t.common, 1000, 1));
    CHECK(near(t.more, 200, 1) && t.moreRegions == 1 && t.less == 0 && t.lessRegions == 0);
    CHECK(t.regions.size() == 1);
    if (!t.regions.empty()) {
        const auto& g = t.regions[0];
        std::printf("    place: centre (%.2f, %.2f, %.2f), size (%.2f, %.2f, %.2f), thick %.2f at (%.2f, %.2f, %.2f)\n", g.centre.x, g.centre.y, g.centre.z, g.size.x,
                    g.size.y, g.size.z, g.thick, g.deepestAt.x, g.deepestAt.y, g.deepestAt.z);
        CHECK(g.more && near(g.volume, 200, 1));
        CHECK(near(g.centre.x, 5, 0.01) && near(g.centre.y, 5, 0.01) && near(g.centre.z, 11, 0.01));
        CHECK(near(g.size.x, 10, 0.01) && near(g.size.z, 2, 0.01));
        CHECK(near(g.thick, 2, 0.01) && g.deepestAt.z > 11.5);
    }
    r.ours = {moved};
    const auto m = dn::measureVolumeDiff(doc, r);
    std::printf("  moved: too much %.1f in %d, too little %.1f in %d\n", m.more, m.moreRegions, m.less, m.lessRegions);
    CHECK(near(m.more, 200, 1) && near(m.less, 200, 1) && m.moreRegions == 1 && m.lessRegions == 1);
    CHECK(m.regions.size() == 2);
    for (const auto& g : m.regions) CHECK(g.more ? g.centre.x > 10 : g.centre.x < 2);
    // Balls: 10 against 9 (inside): too little is the shell between them, 4/3 pi (1000 - 729).
    const auto b10 = doc.add(ball(10)), b9 = doc.add(ball(9));
    dn::VolumeDiffRequest rb;
    rb.reference = {b10};
    rb.ours = {b9};
    const auto s = dn::measureVolumeDiff(doc, rb);
    const double shell = 4.0 / 3.0 * ON_PI * (1000 - 729);
    std::printf("  ball 9 in ball 10: too little %.1f (the shell: %.1f), too much %.1f, cells of %.3g\n", s.less, shell, s.more, s.cell);
    CHECK(s.why.empty() && s.more == 0);
    CHECK(near(s.less, shell, 0.03 * shell));
    // The reference inside out: the same volumes.
    ON_Mesh flipped = ball(10);
    flipped.Flip();
    rb.reference = {doc.add(flipped)};
    const auto f = dn::measureVolumeDiff(doc, rb);
    CHECK(near(f.less, s.less, 1e-6) && f.more == 0);
    // An open sheet encloses nothing: said, not measured.
    dn::VolumeDiffRequest ro;
    ro.reference = {ref};
    ro.ours = {doc.add(*dn::meshPlane({P(0, 0, 5), P(10, 0, 5), P(10, 10, 5), P(0, 10, 5)}, 2, 2))};
    const auto o = dn::measureVolumeDiff(doc, ro);
    std::printf("  a sheet: %s\n", o.why.c_str());
    CHECK(o.why.find("encloses no volume") != std::string::npos);
}

// Through check: volume_diff by name, the references taken when no against is given, cell= taken.
TEST(sculpt_d_volume_diff_check)
{
    dn::Document doc;
    const auto ref = doc.add(*dn::meshBox(boxCorners(P(0, 0, 0), P(10, 10, 10)), 2, 2, 2));
    const auto moved = doc.add(*dn::meshBox(boxCorners(P(2, 0, 0), P(12, 10, 10)), 2, 2, 2));
    dn::CheckRequest q;
    q.ids = {moved};
    q.against = {ref};
    q.checks = {"volume_diff"};
    q.cell = 0.25;
    const std::string j = dn::runChecks(doc, q).json();
    std::printf("  check: %s\n", j.substr(0, 1800).c_str());
    for (const char* w : {"\"check\":\"volume_diff\"", "\"too_much\"", "\"too_little\"", "\"places\"", "\"deepest_at\"", "\"thick\"", "\"cell\":0.25", "too much (the ids fill, the reference does not) 200",
                          "too little 200", "(20.0% of the reference) in 1 place"})
        CHECK(j.find(w) != std::string::npos);
    dn::CheckRequest bad;
    bad.ids = {moved};
    bad.checks = {"volume_diff"};
    const std::string e = dn::runChecks(doc, bad).json();
    CHECK(e.find("give against (the reference), or mark it with SetReference") != std::string::npos);
    bool known = false;
    for (const auto& n : dn::checkNames()) known = known || n == "volume_diff";
    CHECK(known);
}
