// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SelLine, SelPolyline, SelSmall, SelVisible, SelSelfIntersectingCrv (docs/commands/sel_curve_kinds.md, section 5).
#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CurveKinds.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

bool selected(const dn::Document& d, dn::ObjectId id)
{
    const auto s = d.selected();
    return std::find(s.begin(), s.end(), id) != s.end();
}

ON_PolylineCurve polyline(const std::vector<ON_3dPoint>& pts)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : pts) pl.Append(p);
    return ON_PolylineCurve(pl);
}

ON_NurbsCurve twoPointNurbs(const ON_3dPoint& a, const ON_3dPoint& b)
{
    ON_NurbsCurve n(3, false, 2, 2);
    n.m_knot[0] = 0, n.m_knot[1] = 1;
    n.SetCV(0, a), n.SetCV(1, b);
    return n;
}

// A smooth closed figure eight.
ON_NurbsCurve figureEight()
{
    ON_3dPointArray pts;
    for (int i = 0; i < 16; ++i) {
        const double t = 2 * ON_PI * i / 16;
        pts.Append(P(10 * std::cos(t), 10 * std::sin(t) * std::cos(t)));
    }
    ON_NurbsCurve n;
    n.CreatePeriodicUniformNurbs(3, 4, pts.Count(), pts.Array());
    return n;
}

ON_Brep* box(const ON_3dPoint& at, double size)
{
    ON_3dPoint c[8] = {at, at + ON_3dVector(size, 0, 0), at + ON_3dVector(size, size, 0), at + ON_3dVector(0, size, 0)};
    for (int i = 0; i < 4; ++i) c[4 + i] = c[i] + ON_3dVector(0, 0, size);
    return ON_BrepBox(c);
}

}  // namespace

TEST(sel_curve_kinds_1_2_lines_polylines)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const auto seg = doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto nurbsLine = doc.add(twoPointNurbs(P(0, 5), P(10, 7)));
    const auto circle = doc.add(ON_ArcCurve(ON_Circle(P(30, 0), 5)));
    const auto pline = doc.add(polyline({P(0, 20), P(10, 20), P(10, 30), P(20, 35)}));
    // 1: SelLine: the segment and the straight two-point curve.
    run.typed("SelLine");
    CHECK(selected(doc, seg) && selected(doc, nurbsLine) && !selected(doc, circle) && !selected(doc, pline));
    CHECK(said.find("2 lines added to the selection.") != std::string::npos);
    // 2: SelPolyline: only the polyline.
    doc.clearSelection();
    run.typed("SelPolyline");
    CHECK(doc.selected().size() == 1 && selected(doc, pline));

    // The kinds one by one.
    const double tol = 0.001;
    CHECK(dn::isLineCurve(polyline({P(0, 0), P(3, 4)}), tol));                  // a two-point polyline
    CHECK(!dn::isLineCurve(polyline({P(0, 0), P(3, 4), P(6, 8)}), tol));        // three points: a polyline
    CHECK(dn::isPolylineCurve(polyline({P(0, 0), P(3, 4), P(6, 8)}), tol));
    ON_NurbsCurve straightCubic(3, false, 4, 4);  // looks like a line: counted as one
    ON_MakeClampedUniformKnotVector(4, 4, straightCubic.m_knot, 1.0);
    for (int i = 0; i < 4; ++i) straightCubic.SetCV(i, P(i * 2.0, i * 1.0));
    CHECK(dn::isLineCurve(straightCubic, tol) && !dn::isPolylineCurve(straightCubic, tol));
    ON_PolyCurve lines;  // a polycurve of lines: a polyline
    lines.Append(new ON_LineCurve(P(0, 0), P(5, 0)));
    lines.Append(new ON_LineCurve(P(5, 0), P(5, 5)));
    CHECK(dn::isPolylineCurve(lines, tol) && !dn::isLineCurve(lines, tol));
    ON_PolyCurve oneLine;
    oneLine.Append(new ON_LineCurve(P(0, 0), P(5, 0)));
    CHECK(dn::isLineCurve(oneLine, tol));
    const ON_ArcCurve arc(ON_Arc(P(0, 0), 5, 1.0));
    CHECK(!dn::isLineCurve(arc, tol) && !dn::isPolylineCurve(arc, tol));
    CHECK(dn::isPolylineCurve(polyline({P(0, 0), P(5, 0), P(5, 5), P(0, 0)}), tol));  // closed: still a polyline
}

TEST(sel_curve_kinds_3_small)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::unique_ptr<ON_Brep> tiny(box(P(0, 0, 0), 0.01)), big(box(P(5, 0, 0), 10));
    const auto small = doc.add(*tiny), large = doc.add(*big);
    run.typed("SelSmall");
    CHECK(run.promptLine().find("<0.1>") != std::string::npos);  // 100 x the tolerance (0.001)
    run.input(dn::Input::typed("0.1"));
    CHECK(doc.selected().size() == 1 && selected(doc, small) && !selected(doc, large));
    // Remembered; Escape keeps the last size.
    run.typed("SelSmall");
    run.input(dn::Input::typed("50"));
    CHECK(selected(doc, large));
    run.typed("SelSmall");
    CHECK(run.promptLine().find("<50>") != std::string::npos);
    run.input(dn::Input::escape());
    run.typed("SelSmall");
    CHECK(run.promptLine().find("<50>") != std::string::npos);
    run.input(dn::Input::escape());
}

TEST(sel_curve_kinds_4_self_intersecting)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const ON_NurbsCurve eight = figureEight();
    const auto e = doc.add(eight);
    const auto circle = doc.add(ON_ArcCurve(ON_Circle(P(40, 0), 5)));
    const auto rect = doc.add(polyline({P(0, 20), P(10, 20), P(10, 30), P(0, 30), P(0, 20)}));
    const auto open = doc.add(polyline({P(0, 40), P(10, 40), P(10, 50)}));
    run.typed("SelSelfIntersectingCrv");
    CHECK(selected(doc, e) && !selected(doc, circle) && !selected(doc, rect) && !selected(doc, open));
    CHECK(doc.selected().size() == 1);
    const double tol = 0.001;
    CHECK(dn::curveSelfIntersects(eight, tol));
    CHECK(dn::curveSelfIntersects(polyline({P(0, 0), P(10, 10), P(10, 0), P(0, 10)}), tol));  // a bow tie, open
    CHECK(!dn::curveSelfIntersects(ON_ArcCurve(ON_Circle(P(0, 0), 5)), tol));
    CHECK(!dn::curveSelfIntersects(polyline({P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}), tol));
}

TEST(sel_curve_kinds_5_6_visible)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    dn::Make2DView top = dn::Make2DView::standard("Top");
    top.center = P(0, 0);
    top.halfWidth = 50, top.halfHeight = 30;
    std::optional<dn::Make2DView> view = top;
    run.setViewLookup([&](const std::string&) { return view; });
    const auto in = doc.add(ON_LineCurve(P(-10, 0), P(10, 0)));
    const auto partly = doc.add(ON_LineCurve(P(40, 0), P(60, 0)));
    const auto out = doc.add(ON_LineCurve(P(200, 0), P(220, 0)));
    const auto above = doc.add(ON_LineCurve(P(0, 35), P(10, 40)));
    const auto hidden = doc.add(ON_LineCurve(P(0, 5), P(10, 5)));
    doc.setState(hidden, true, false);
    const auto pre = doc.add(ON_LineCurve(P(300, 0), P(310, 0)));  // outside, but selected first
    doc.setSelection({pre});
    // 5, 6: in the view, shown; what was selected stays so.
    run.typed("SelVisible");
    CHECK(selected(doc, in) && selected(doc, partly) && !selected(doc, out) && !selected(doc, above) && !selected(doc, hidden));
    CHECK(selected(doc, pre) && doc.selected().size() == 3);
    CHECK(said.find("2 visible objects added to the selection.") != std::string::npos);

    // A perspective view looking down from 100 above the origin, 50 x 30 wide at the origin.
    dn::Make2DView persp;
    persp.perspective = true;
    persp.eye = P(0, 0, 100);
    persp.right = ON_3dVector::XAxis, persp.up = ON_3dVector::YAxis, persp.forward = -ON_3dVector::ZAxis;
    persp.center = P(0, 0);
    persp.halfWidth = 50, persp.halfHeight = 30;
    ON_BoundingBox b(P(60, 0, 0), P(70, 1, 0));
    CHECK(!dn::boxInView(persp, b));
    b = ON_BoundingBox(P(60, 0, -50), P(70, 1, -50));  // further away the view is wider: 75 at that depth
    CHECK(dn::boxInView(persp, b));
    b = ON_BoundingBox(P(0, 0, 150), P(1, 1, 160));  // behind the eye
    CHECK(!dn::boxInView(persp, b));
    view = persp;
    doc.clearSelection();
    run.typed("SelVisible");
    CHECK(selected(doc, in) && selected(doc, partly) && !selected(doc, out) && !selected(doc, hidden));

    // Locked objects are not selected either.
    doc.clearSelection();
    doc.setState(in, false, true);
    run.typed("SelVisible");
    CHECK(!selected(doc, in) && selected(doc, partly));
}
