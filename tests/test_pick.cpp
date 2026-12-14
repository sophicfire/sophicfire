// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Picking (docs/commands/select_delete.md, items 8-9), with a simple top-view projection.
#include "core/Picking.h"
#include "testing.h"

namespace {
// Top view at 10 px per unit, origin at (100,100), screen y pointing down.
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };

struct Scene {
    dn::Document doc;
    dn::ObjectId horizontal, vertical, diagonal;
    Scene()
    {
        horizontal = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));   // screen (100,100)-(200,100)
        vertical = doc.add(ON_LineCurve(ON_3dPoint(15, 0, 0), ON_3dPoint(15, 5, 0)));    // screen (250,100)-(250,50)
        diagonal = doc.add(ON_LineCurve(ON_3dPoint(0, 2, 0), ON_3dPoint(3, 4, 0)));      // screen (100,80)-(130,60)
    }
};
}  // namespace

TEST(pick_8_nearest_within_tolerance)
{
    Scene s;
    CHECK(dn::pickNearest(s.doc, top, ON_2dPoint(150, 104), 6) == s.horizontal);  // 4 px away
    CHECK(dn::pickNearest(s.doc, top, ON_2dPoint(150, 107), 6) == 0);             // 7 px away: too far
    CHECK(dn::pickNearest(s.doc, top, ON_2dPoint(253, 70), 6) == s.vertical);
    // Closer of two candidates: (104,96) is 4 px from the horizontal line and further from the diagonal.
    CHECK(dn::pickNearest(s.doc, top, ON_2dPoint(104, 96), 6) == s.horizontal);
    CHECK(dn::pickNearest(s.doc, top, ON_2dPoint(115, 71), 6) == s.diagonal);
}

TEST(pick_8_beyond_the_ends_does_not_count)
{
    Scene s;
    CHECK(dn::pickNearest(s.doc, top, ON_2dPoint(210, 100), 6) == 0);  // 10 px past the end of the horizontal line
}

TEST(pick_9_window_and_crossing)
{
    Scene s;
    // A box around the horizontal line and half of the diagonal.
    const ON_2dPoint a(90, 70), b(210, 110);
    auto window = dn::pickInRect(s.doc, top, a, b, false);
    CHECK(window.size() == 1 && window[0] == s.horizontal);
    auto crossing = dn::pickInRect(s.doc, top, a, b, true);
    CHECK(crossing.size() == 2);
    // A crossing box that cuts through the middle of a segment with both ends outside it.
    auto through = dn::pickInRect(s.doc, top, ON_2dPoint(240, 70), ON_2dPoint(260, 80), true);
    CHECK(through.size() == 1 && through[0] == s.vertical);
    // The same box as a window selects nothing.
    CHECK(dn::pickInRect(s.doc, top, ON_2dPoint(240, 70), ON_2dPoint(260, 80), false).empty());
}

TEST(pick_ignores_unselectable_objects)
{
    Scene s;
    const int hidden = s.doc.addLayer({"Hidden", ON_Color(0, 0, 0), false, false});
    const dn::ObjectId h = s.doc.add(ON_LineCurve(ON_3dPoint(0, -1, 0), ON_3dPoint(10, -1, 0)), hidden);
    CHECK(dn::pickNearest(s.doc, top, ON_2dPoint(150, 110), 6) != h);
    for (dn::ObjectId id : dn::pickInRect(s.doc, top, ON_2dPoint(0, 0), ON_2dPoint(400, 400), true)) CHECK(id != h);
}

TEST(pick_ignores_parts_behind_the_camera)
{
    // A projection that cannot place points with x < 0 (as behind a perspective camera): a line running
    // from there to x = 10 can be picked on its visible part only, not where its hidden end would land.
    const dn::Projector partial = [](const ON_3dPoint& p) {
        if (p.x < 0) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y);
    };
    dn::Document doc;
    const auto line = doc.add(ON_LineCurve(ON_3dPoint(-50, 0, 0), ON_3dPoint(10, 0, 0)));
    CHECK(dn::pickNearest(doc, partial, ON_2dPoint(150, 102), 6) == line);  // x = 5: visible
    CHECK(dn::pickNearest(doc, partial, ON_2dPoint(60, 102), 6) == 0);      // x = -4: hidden
}
