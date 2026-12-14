// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Hatch (docs/commands/hatch.md, section 5).
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Hatch.h"
#include "core/Picking.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
ON_PolylineCurve rect(double x0, double y0, double x1, double y1, double z = 0)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z), P(x1, y0, z), P(x1, y1, z), P(x0, y1, z), P(x0, y0, z)}) pl.Append(p);
    return ON_PolylineCurve(pl);
}
int solid() { return 0; }
int hatch1() { return 1; }
}  // namespace

TEST(hatch_core)
{
    // 1: a 20 x 10 rectangle, solid: area 200.
    const ON_PolylineCurve r = rect(0, 0, 20, 10);
    auto hs = dn::makeHatches({&r}, ON_xy_plane, solid(), 0, 1, 0.001);
    CHECK(hs.size() == 1);
    if (hs.size() == 1) {
        CHECK(std::abs(dn::hatchArea(*hs[0]) - 200) < 1e-9);
        CHECK(hs[0]->LoopCount() == 1 && hs[0]->PatternIndex() == 0);
        CHECK(dn::hatchLines(*hs[0], dn::standardHatchPatterns()[0]).empty());  // solid: no lines
    }
    // 2: a circle inside: one hatch with a hole; no pattern line inside the circle.
    const ON_ArcCurve c(ON_Circle(P(10, 5), 3));
    auto holed = dn::makeHatches({&r, &c}, ON_xy_plane, hatch1(), 0, 1, 0.001);
    CHECK(holed.size() == 1);
    if (holed.size() == 1) {
        CHECK(holed[0]->LoopCount() == 2);
        CHECK(std::abs(dn::hatchArea(*holed[0]) - (200 - ON_PI * 9)) < 0.05);
        const auto lines = dn::hatchLines(*holed[0], dn::standardHatchPatterns()[1]);
        CHECK(!lines.empty());
        bool inHole = false, outside = false;
        for (const auto& l : lines)
            for (int k = 1; k < 10; ++k) {
                const ON_3dPoint m = l[0] + (k / 10.0) * (l[1] - l[0]);
                inHole = inHole || m.DistanceTo(P(10, 5)) < 3 - 1e-6;
                outside = outside || m.x < -1e-6 || m.x > 20 + 1e-6 || m.y < -1e-6 || m.y > 10 + 1e-6;
            }
        CHECK(!inHole && !outside);
    }
    // 3: two separate rectangles: two hatches.
    const ON_PolylineCurve r2 = rect(30, 0, 40, 10);
    CHECK(dn::makeHatches({&r, &r2}, ON_xy_plane, solid(), 0, 1, 0.001).size() == 2);
    // 4: an open curve: none, counted.
    const ON_LineCurve open(P(0, 0), P(10, 10));
    int skipped = 0;
    CHECK(dn::makeHatches({&open}, ON_xy_plane, solid(), 0, 1, 0.001, &skipped).empty() && skipped == 1);
    // 5: scale 2 doubles the spacing; rotation 45 turns the lines.
    auto spacing = [&](double scale, double rotDeg, ON_3dVector* dir) {
        auto h = dn::makeHatches({&r}, ON_xy_plane, hatch1(), rotDeg * ON_PI / 180, scale, 0.001);
        const auto lines = dn::hatchLines(*h[0], dn::standardHatchPatterns()[1]);
        ON_3dVector d = lines[0][1] - lines[0][0];
        d.Unitize();
        if (dir) *dir = d;
        const ON_3dVector n(-d.y, d.x, 0);
        std::vector<double> at;
        for (const auto& l : lines) at.push_back(std::round((l[0] - ON_3dPoint::Origin) * n * 1e6) / 1e6);
        std::sort(at.begin(), at.end());
        at.erase(std::unique(at.begin(), at.end()), at.end());
        return at.size() > 1 ? at[1] - at[0] : 0.0;
    };
    ON_3dVector d1, d2;
    const double s1 = spacing(1, 0, &d1), s2 = spacing(2, 45, &d2);
    CHECK(s1 > 0 && std::abs(s2 - 2 * s1) < 1e-6);
    CHECK(std::abs(std::abs(d1 * d2) - std::cos(ON_PI / 4)) < 1e-9);
    // 6: curves in the Front plane: the hatch lies in it.
    ON_Polyline fp;
    for (const auto& p : {P(0, 0, 0), P(10, 0, 0), P(10, 0, 5), P(0, 0, 5), P(0, 0, 0)}) fp.Append(p);
    const ON_PolylineCurve front(fp);
    auto fh = dn::makeHatches({&front}, ON_Plane(P(0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1)), solid(), 0, 1, 0.001);
    CHECK(fh.size() == 1 && std::abs(std::abs(fh[0]->Plane().zaxis.y) - 1) < 1e-9 && std::abs(dn::hatchArea(*fh[0]) - 50) < 1e-9);
}

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    std::vector<const ON_Hatch*> hatches() const
    {
        std::vector<const ON_Hatch*> out;
        for (const auto& o : doc.objects())
            if (const auto* h = ON_Hatch::Cast(o.geometry.get())) out.push_back(h);
        return out;
    }
};
}  // namespace

TEST(hatch_command)
{
    Session s;
    const auto a = s.doc.add(rect(0, 0, 20, 10));
    const auto b = s.doc.add(ON_ArcCurve(ON_Circle(P(10, 5), 3)));
    s.doc.setSelection({a, b});
    s.run.typed("Hatch");
    CHECK(s.run.active() && s.run.prompt().options.size() == 3);
    s.run.typed("Pattern");
    s.run.typed("Grid");
    s.run.typed("Scale");
    s.run.typed("2");
    s.run.typed("Rotation");
    s.run.typed("30");
    s.run.typed("");
    const auto h = s.hatches();
    CHECK(!s.run.active() && h.size() == 1);
    if (h.size() == 1) {
        CHECK(std::abs(h[0]->PatternScale() - 2) < 1e-12 && std::abs(h[0]->PatternRotation() - ON_PI / 6) < 1e-12);
        CHECK(s.doc.hatchPattern(h[0]->PatternIndex()).Name() == ON_wString(L"Grid"));
    }
    // The choices are kept for next time.
    const auto c = s.doc.add(rect(30, 0, 40, 10));
    s.doc.setSelection({c});
    s.run.typed("Hatch");
    CHECK(s.run.prompt().options[0].value == "Grid" && s.run.prompt().options[1].value == "2");
    s.run.typed("Solid");
    s.run.typed("");
    CHECK(s.hatches().size() == 2);
    // 4: an open curve only: nothing, said why.
    const auto l = s.doc.add(ON_LineCurve(P(0, 20), P(10, 30)));
    s.doc.setSelection({l});
    s.run.typed("Hatch");
    s.run.typed("");
    CHECK(s.hatches().size() == 2 && s.said.find("not closed") != std::string::npos);
    // 8: a click inside the region picks the hatch (not in its hole).
    const dn::Projector top = [](const ON_3dPoint& q) { return ON_2dPoint(q.x * 10, -q.y * 10); };
    const dn::ObjectId first = s.doc.objects()[2].id;
    s.doc.setState(a, true, false);  // the curves out of the way
    s.doc.setState(b, true, false);
    CHECK(dn::pickNearest(s.doc, top, ON_2dPoint(30, -20), 6) == first);  // at (3, 2)
    CHECK(dn::pickNearest(s.doc, top, ON_2dPoint(100, -50), 6) == 0);    // the circle's middle: its hole
    // 7: scale 2: the pattern grows with it; move; undo.
    s.doc.setSelection({first});
    for (const char* t : {"Scale", "0,0,0", "2"}) s.run.typed(t);
    const auto* scaled = ON_Hatch::Cast(s.doc.find(first)->geometry.get());
    CHECK(scaled && std::abs(scaled->PatternScale() - 4) < 1e-9 && std::abs(dn::hatchArea(*scaled) - 4 * (200 - ON_PI * 9)) < 0.5);
    s.run.typed("Undo");
    CHECK(std::abs(ON_Hatch::Cast(s.doc.find(first)->geometry.get())->PatternScale() - 2) < 1e-9);
}

TEST(hatch_file)
{
    Session s;
    const auto a = s.doc.add(rect(0, 0, 20, 10));
    s.doc.setSelection({a});
    s.run.typed("Hatch");
    s.run.typed("Hatch2");
    s.run.typed("Scale");
    s.run.typed("3");
    s.run.typed("Rotation");
    s.run.typed("15");
    s.run.typed("");
    // Put a pattern from later in the table first in use, so the file's table and ours differ in nothing.
    const char* keep = std::getenv("DNURBS_HATCH_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_hatch.3dm").string();
    CHECK(dn::write3dm(s.doc, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file));
    int n = 0;
    for (const auto& o : back.objects())
        if (const auto* h = ON_Hatch::Cast(o.geometry.get())) {
            ++n;
            CHECK(back.hatchPattern(h->PatternIndex()).Name() == ON_wString(L"Hatch2"));
            CHECK(std::abs(h->PatternScale() - 3) < 1e-12 && std::abs(h->PatternRotation() - 15 * ON_PI / 180) < 1e-12);
            CHECK(std::abs(dn::hatchArea(*h) - 200) < 1e-9);
            CHECK(dn::canShow(*h));
        }
    CHECK(n == 1);
    if (!keep) std::filesystem::remove(file);
}
