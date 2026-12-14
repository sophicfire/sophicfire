// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Clash (docs/commands/clash.md, section 5).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "testing.h"
#include "timing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
ON_Brep box(double x, double y, double z, double sx, double sy, double sz)
{
    ON_3dPoint c[8] = {P(x, y, z), P(x + sx, y, z), P(x + sx, y + sy, z), P(x, y + sy, z),
                       P(x, y, z + sz), P(x + sx, y, z + sz), P(x + sx, y + sy, z + sz), P(x, y + sy, z + sz)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    return *b;
}
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    // Clash on `first` (and `second`, or within the first when empty), with `distance` set first.
    void clash(std::vector<dn::ObjectId> first, std::vector<dn::ObjectId> second, const char* distance = nullptr)
    {
        said.clear();
        doc.clearSelection();
        run.typed("Clash");
        if (distance) {
            run.typed("Distance");
            run.typed(distance);
        }
        doc.setSelection(first);
        run.input(dn::Input::enter());
        doc.setSelection(second);
        run.input(dn::Input::enter());
    }
    void end() { run.input(dn::Input::enter()); }
};
}  // namespace

TEST(clash_1_5_pairs)
{
    // 1: two boxes through each other: intersect, with red lines where they cross.
    Session s;
    const auto a = s.doc.add(box(0, 0, 0, 10, 10, 10)), b = s.doc.add(box(5, 5, 5, 10, 10, 10));
    const bool couldUndo = s.doc.canUndo();
    s.clash({a, b}, {});
    CHECK(has(s.said, "1 pair clashes (of 1 checked):") && has(s.said, ": intersect"));
    const dn::Preview pv = s.run.preview(ON_3dPoint::UnsetPoint);
    CHECK(!pv.marks.empty() && !pv.marks[0].curves.empty());
    // The crossing lines lie where the boxes' faces cross: on the faces x=10, y=10, z=10 and x=5, y=5, z=5 within both.
    bool onFaces = true;
    for (const auto& c : pv.marks[0].curves)
        for (const ON_3dPoint& p : {c->PointAtStart(), c->PointAtEnd()})
            onFaces = onFaces && p.x > 4.999 && p.x < 10.001 && p.y > 4.999 && p.y < 10.001 && p.z > 4.999 && p.z < 10.001;
    CHECK(onFaces);
    // 8: Select: both.
    s.run.typed("Select");
    CHECK(s.doc.selected().size() == 2);
    s.end();
    // 10: nothing changed.
    CHECK(!s.run.active() && s.run.preview(ON_3dPoint::UnsetPoint).marks.empty() && s.doc.canUndo() == couldUndo);

    // 2, 3: boxes 1 apart: nothing at Distance 0; 1 apart at Distance 2.
    Session g;
    const auto c = g.doc.add(box(0, 0, 0, 10, 10, 10)), d = g.doc.add(box(11, 0, 0, 10, 10, 10));
    g.clash({c, d}, {});
    CHECK(has(g.said, "0 pairs clash (of 1 checked)."));
    g.end();
    g.clash({c, d}, {}, "2");
    CHECK(has(g.said, ": 1.000 mm apart (less than 2)"));
    g.end();
    g.clash({c, d}, {}, "0");  // back to the default for the other tests
    g.end();

    // Overlapping with their faces lined up (nothing crosses through): intersect all the same.
    Session o;
    const auto o1 = o.doc.add(box(0, 0, 0, 2, 2, 2)), o2 = o.doc.add(box(1.5, 0, 0, 2, 2, 2));
    o.clash({o1, o2}, {});
    CHECK(has(o.said, "1 pair clashes") && has(o.said, ": intersect"));
    o.end();

    // 4: face to face: touch.
    Session t;
    const auto e = t.doc.add(box(0, 0, 0, 10, 10, 10)), f = t.doc.add(box(10, 2, 2, 5, 5, 5));
    t.clash({e, f}, {});
    CHECK(has(t.said, "1 pair clashes") && has(t.said, ": touch"));
    t.end();

    // 5: a small box wholly inside a big one.
    Session n;
    const auto big = n.doc.add(box(0, 0, 0, 10, 10, 10)), small = n.doc.add(box(3, 3, 3, 2, 2, 2));
    n.clash({big, small}, {});
    CHECK(has(n.said, ": intersect (one inside the other)"));
    n.end();
}

TEST(clash_6_7_groups)
{
    // 6: five objects, two pairs touching or crossing: 10 pairs checked, 2 found.
    Session s;
    std::vector<dn::ObjectId> ids;
    for (int i = 0; i < 5; ++i) ids.push_back(s.doc.add(box(20 * i, 0, 0, 10, 10, 10)));
    const auto x1 = s.doc.add(box(8, 5, 5, 4, 2, 2));    // through the first
    const auto x2 = s.doc.add(box(48, 5, 5, 4, 2, 2));   // through the third
    ids.push_back(x1);
    s.clash({ids[0], ids[1], ids[2], ids[3], x1}, {});
    CHECK(has(s.said, "1 pair clashes (of 10 checked)"));
    s.end();
    // 7: two groups: only the pairs between them.
    s.clash({x1, x2}, {ids[0], ids[1], ids[2]});
    CHECK(has(s.said, "2 pairs clash (of 6 checked)"));
    s.end();
}

TEST(clash_9_thousand_boxes)
{
    // 9: 1000 small boxes in a grid, one pushed into its neighbour: found in a few seconds.
    Session s;
    std::vector<dn::ObjectId> ids;
    for (int i = 0; i < 10; ++i)
        for (int j = 0; j < 10; ++j)
            for (int k = 0; k < 10; ++k) {
                const double shift = (i == 4 && j == 4 && k == 4) ? 1.5 : 0;  // into the next one along x
                ids.push_back(s.doc.add(box(3 * i + shift, 3 * j, 3 * k, 2, 2, 2)));
            }
    const auto t0 = std::chrono::steady_clock::now();
    s.clash(ids, {});
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (!has(s.said, "1 pair clashes (of 499500 checked)")) std::printf("%s secs %.2f\n", s.said.substr(0, 400).c_str(), secs);
    CHECK(has(s.said, "1 pair clashes (of 499500 checked)") && has(s.said, ": intersect"));
    CHECK(secs < testing::loadScaled(5));
    s.end();
}

namespace {
std::unique_ptr<ON_Brep> square(double x0, double y0, double size)
{
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(x0, x0 + size), true);
    ps->SetExtents(1, ON_Interval(y0, y0 + size), true);
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* sp = ps;
    b->Create(sp);
    return b;
}
// The marked lines, all of them, and whether each lies within a box (a little round it).
std::vector<ON_Line> markedLines(const dn::CommandRunner& run)
{
    std::vector<ON_Line> out;
    for (const auto& m : run.preview(ON_3dPoint::UnsetPoint).marks)
        for (const auto& c : m.curves) out.push_back(ON_Line(c->PointAtStart(), c->PointAtEnd()));
    return out;
}
double totalLength(const std::vector<ON_Line>& lines, double z)
{
    double sum = 0;
    for (const ON_Line& l : lines)
        if (std::abs(l.from.z - z) < 1e-6 && std::abs(l.to.z - z) < 1e-6) sum += l.Length();
    return sum;
}
}  // namespace

TEST(clash_shared_planes)
{
    // Two flat squares on z = 0, overlapping in a 5 x 5 square: an overlap, outlined by four sides of 5 (20 in all).
    Session s;
    const auto a = s.doc.add(*square(0, 0, 10)), b = s.doc.add(*square(5, 5, 10));
    s.clash({a, b}, {});
    CHECK(has(s.said, ": overlap (faces lying on each other)"));
    auto lines = markedLines(s.run);
    CHECK(std::abs(totalLength(lines, 0) - 20) < 1e-6);
    s.end();
    // Sharing only an edge: touch, no area.
    Session e;
    const auto c = e.doc.add(*square(0, 0, 10)), d = e.doc.add(*square(10, 0, 10));
    e.clash({c, d}, {});
    CHECK(has(e.said, ": touch") && !has(e.said, "overlap"));
    e.end();

    // Two boxes on z = 0 overlapping: the walls' crossings and the overlap's outline on the bottom (z = 0) and top (z = 10).
    Session g;
    const auto p = g.doc.add(box(0, 0, 0, 10, 10, 10)), q = g.doc.add(box(5, 5, 0, 10, 10, 10));
    g.clash({p, q}, {});
    CHECK(has(g.said, ": intersect"));
    lines = markedLines(g.run);
    CHECK(std::abs(totalLength(lines, 0) - 20) < 1e-6 && std::abs(totalLength(lines, 10) - 20) < 1e-6);
    g.end();

    // Boxes face to face: touch, with the contact's outline (a 5 x 5 square on x = 10) instead of a dot.
    Session t;
    const auto u = t.doc.add(box(0, 0, 0, 10, 10, 10)), v = t.doc.add(box(10, 2, 2, 5, 5, 5));
    t.clash({u, v}, {});
    CHECK(has(t.said, ": touch"));
    lines = markedLines(t.run);
    double onFace = 0;
    for (const ON_Line& l : lines)
        if (std::abs(l.from.x - 10) < 1e-6 && std::abs(l.to.x - 10) < 1e-6) onFace += l.Length();
    CHECK(std::abs(onFace - 20) < 1e-6);
    t.end();
}
