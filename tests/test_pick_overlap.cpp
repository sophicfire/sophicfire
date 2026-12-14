// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Picking overlapping objects (docs/commands/pick_overlapping.md, section 5).
#include "core/Document.h"
#include "core/Picking.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
// The Top view, 10 pixels a unit.
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
using Mode = dn::PickCycle::Mode;
}  // namespace

TEST(pick_overlap_cycle)
{
    dn::Document doc;
    const auto a = doc.add(ON_LineCurve(P(0, 0), P(5, 0)));  // first added
    const auto b = doc.add(ON_LineCurve(P(0, 0), P(5, 0)));  // the same, later
    const ON_2dPoint at = top(P(2, 0));
    const auto under = dn::pickAll(doc, top, at, 6);
    // 1: the later one first.
    CHECK(under.size() == 2 && under[0] == b && under[1] == a && dn::pickNearest(doc, top, at, 6) == b);
    dn::PickCycle cyc;
    size_t k = 9;
    CHECK(cyc.next(doc, under, at, Mode::Replace, &k) == b && k == 0);
    // 2: again without moving: the next, then round to the first.
    CHECK(cyc.next(doc, under, at + ON_2dVector(2, 1), Mode::Replace, &k) == a && k == 1);
    CHECK(cyc.next(doc, under, at, Mode::Replace) == b);
    // 3: moved 10 pixels (still on the lines): from the first again.
    CHECK(cyc.next(doc, under, at + ON_2dVector(10, 0), Mode::Replace) == b);
    CHECK(cyc.next(doc, under, at + ON_2dVector(10, 0), Mode::Replace) == a);
}

TEST(pick_overlap_add_remove)
{
    dn::Document doc;
    const auto a = doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    const auto b = doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    const ON_2dPoint at = top(P(2, 0));
    const auto under = dn::pickAll(doc, top, at, 6);
    // 4: adding twice takes both.
    dn::PickCycle cyc;
    doc.select(cyc.next(doc, under, at, Mode::Add), true);
    doc.select(cyc.next(doc, under, at, Mode::Add), true);
    CHECK(doc.isSelected(a) && doc.isSelected(b));
    // Removing twice takes both out again.
    doc.select(cyc.next(doc, under, at, Mode::Remove), false);
    CHECK(!doc.isSelected(b) && doc.isSelected(a));
    doc.select(cyc.next(doc, under, at, Mode::Remove), false);
    CHECK(doc.selected().empty());
}

TEST(pick_overlap_single_and_points)
{
    dn::Document doc;
    const auto c = doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    // 5: one object: always it.
    dn::PickCycle cyc;
    const ON_2dPoint at = top(P(2, 0));
    const auto one = dn::pickAll(doc, top, at, 6);
    CHECK(one.size() == 1 && cyc.next(doc, one, at, Mode::Replace) == c && cyc.next(doc, one, at, Mode::Replace) == c);
    // 7: a point object on the line: the point first, then the line.
    const auto p = doc.add(ON_Point(P(2, 0)));
    const auto both = dn::pickAll(doc, top, at, 6);
    CHECK(both.size() == 2 && both[0] == p && both[1] == c);
    // The label says what it is and its layer.
    CHECK(dn::objectLabel(doc, c).rfind("curve, ", 0) == 0 && dn::objectLabel(doc, p).rfind("point, ", 0) == 0);
}
