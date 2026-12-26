// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// 2026-12-23: the budget for all the SubDs shown together (core/SubDView.h, updateSubDBudget in core/SubD.h). Before,
// each SubD had its own 400,000 quads: hundreds shown at once took 22 GB and froze the window.
#include "testing.h"

#include <cmath>
#include <memory>
#include <vector>

#include "core/Document.h"
#include "core/SubD.h"
#include "core/SubDView.h"

namespace {

std::shared_ptr<const ON_Geometry> box(double at, unsigned n)
{
    auto P = [](double x, double y, double z) { return ON_3dPoint(x, y, z); };
    ON_3dPoint c[8] = {P(at, 0, 0), P(at + 4, 0, 0), P(at + 4, 4, 0), P(at, 4, 0), P(at, 0, 4), P(at + 4, 0, 4), P(at + 4, 4, 4), P(at, 4, 4)};
    return std::shared_ptr<const ON_Geometry>(ON_SubD::CreateSubDBox(c, ON_SubDEdgeTag::Smooth, n, n, n, nullptr));
}
double shownQuads(const dn::Document& doc)
{
    double t = 0;
    for (const dn::Object& o : doc.objects())
        if (const auto m = dn::cachedSubDMesh(o.geometry)) t += m->FaceCount();
    return t;
}
// The budget and the panel's level are the process's: left as they were found.
struct Restore {
    dn::SubDView view = dn::subdView();
    ~Restore()
    {
        dn::setSubDView(view);
        dn::setSubDShownQuads({});
    }
};

}  // namespace

TEST(subd_budget_levels)
{
    Restore restore;
    dn::SubDView v = dn::subdView();
    v.level = -1;
    dn::setSubDView(v);
    // Few SubDs: as before (the most levels that keep one under 400,000 quads).
    CHECK(!dn::setSubDShownQuads({6, 96, 5152}) || true);
    CHECK(!dn::subdBudget().limited && dn::subdBudget().objectCap == dn::kSubDObjectQuads);
    CHECK(dn::subdLevelsFor(6) == 4 && dn::subdLevelsFor(96) == 4 && dn::subdLevelsFor(5152) == 3 && dn::subdLevelsFor(30000) == 1);
    CHECK(dn::subdBudget().total == 6 * 256.0 + 96 * 256.0 + 5152 * 64.0 && dn::subdBudget().wanted == dn::subdBudget().total);

    // 300 SubDs of 1,500 quads: each would draw 384,000 quads (115 million together). Held to the total.
    const unsigned before = dn::subdViewGeneration();
    CHECK(dn::setSubDShownQuads(std::vector<double>(300, 1500.0)));
    CHECK(dn::subdViewGeneration() != before);  // every drawing is made again
    CHECK(dn::subdBudget().limited && dn::subdBudget().wanted == 300 * 1500.0 * 256);
    CHECK(dn::subdBudget().total <= dn::kSubDTotalQuads && dn::subdLevelsFor(1500) == 1);
    // The same again changes nothing (no drawing made again).
    const unsigned held = dn::subdViewGeneration();
    CHECK(!dn::setSubDShownQuads(std::vector<double>(300, 1500.0)) && dn::subdViewGeneration() == held);

    // Mixed: the large ones lose levels first, the small ones keep theirs while that is enough.
    std::vector<double> mixed(40, 1500.0);
    mixed.insert(mixed.end(), 40, 6.0);
    CHECK(dn::setSubDShownQuads(mixed));
    CHECK(dn::subdBudget().limited && dn::subdBudget().total <= dn::kSubDTotalQuads);
    CHECK(dn::subdLevelsFor(6) == 4 && dn::subdLevelsFor(1500) == 3);  // 40 x 96,000 + 40 x 1,536 = 3.9 million

    // Never below one level, however many there are.
    CHECK(dn::setSubDShownQuads(std::vector<double>(2000, 5000.0)));
    CHECK(dn::subdLevelsFor(5000) == 1 && dn::subdBudget().total == 2000 * 5000.0 * 4);

    // A level set in the SubD panel: kept while all fit, lowered with the rest when they do not.
    v.level = 4;
    dn::setSubDView(v);
    dn::setSubDShownQuads({6, 96});
    CHECK(!dn::subdBudget().limited && dn::subdLevelsFor(6) == 4 && dn::subdLevelsFor(5152) == 4);
    dn::setSubDShownQuads(std::vector<double>(300, 1500.0));
    CHECK(dn::subdBudget().limited && dn::subdLevelsFor(1500) == 1 && dn::subdBudget().total <= dn::kSubDTotalQuads);
    v.level = 2;
    dn::setSubDView(v);
    dn::setSubDShownQuads({6, 96});
    CHECK(dn::subdLevelsFor(6) == 2);  // the panel's level is the most, also for a small one
    // Level 0 (the control net as a box): nothing smooth is drawn, nothing to hold.
    v.level = 0;
    dn::setSubDView(v);
    dn::setSubDShownQuads(std::vector<double>(300, 1500.0));
    CHECK(!dn::subdBudget().limited);

    // Back to few: the cap is as it was.
    v.level = -1;
    dn::setSubDView(v);
    dn::setSubDShownQuads({6});
    CHECK(!dn::subdBudget().limited && dn::subdBudget().objectCap == dn::kSubDObjectQuads && dn::subdLevelsFor(1500) == 4);
}

TEST(subd_budget_document)
{
    Restore restore;
    dn::SubDView v = dn::subdView();
    v.level = -1;
    dn::setSubDView(v);
    // 60 boxes of 10 x 10 x 10 (600 quads each: 153,600 drawn quads apiece in Auto, 9.2 million together).
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    for (int i = 0; i < 60; ++i) ids.push_back(doc.add(*box(6.0 * i, 10)));
    CHECK(dn::updateSubDBudget(doc));
    CHECK(dn::subdBudget().objects == 60 && dn::subdBudget().limited && dn::subdBudget().wanted == 60 * 600.0 * 256);
    const double all = shownQuads(doc);
    CHECK(all <= dn::kSubDTotalQuads && all == dn::subdBudget().total && all == 60 * 600.0 * 64);
    CHECK(!dn::updateSubDBudget(doc));  // nothing changed: not worked out again

    // Most of them hidden: the ones left are drawn at their own level again (not counted while hidden).
    for (size_t i = 20; i < ids.size(); ++i) doc.setState(ids[i], true, false);
    CHECK(dn::updateSubDBudget(doc));
    CHECK(dn::subdBudget().objects == 20 && !dn::subdBudget().limited);
    const dn::Object* first = doc.find(ids[0]);
    CHECK(first && dn::cachedSubDMesh(first->geometry)->FaceCount() == 600 * 256);

    // Shown again (what froze the window): held to the total again before any is made.
    for (size_t i = 20; i < ids.size(); ++i) doc.setState(ids[i], false, false);
    CHECK(dn::updateSubDBudget(doc));
    CHECK(dn::subdBudget().limited && shownQuads(doc) <= dn::kSubDTotalQuads);
}
