// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ShowEdges (docs/commands/show_edges.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ShowEdges.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(double x0 = 0)
{
    ON_3dPoint c[8] = {P(x0, 0, 0), P(x0 + 10, 0, 0), P(x0 + 10, 10, 0), P(x0, 10, 0),
                       P(x0, 0, 10), P(x0 + 10, 0, 10), P(x0 + 10, 10, 10), P(x0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

ON_Brep topless()
{
    ON_Brep b(*box());
    for (int f = 0; f < b.m_F.Count(); ++f)
        if (std::abs(b.m_F[f].BoundingBox().m_min.z - 10) < 1e-9) {
            b.DeleteFace(b.m_F[f], true);
            break;
        }
    b.Compact();
    return b;
}

std::unique_ptr<ON_Brep> square(double x0, double y0, double size)
{
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(x0, x0 + size), true);
    ps->SetExtents(1, ON_Interval(y0, y0 + size), true);
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* s = ps;
    b->Create(s);
    return b;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    ON_BoundingBox zoomed;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setZoomTo([this](const ON_BoundingBox& b) { zoomed = b; });
    }
    size_t marked(const ON_Color& c) const
    {
        size_t n = 0;
        for (const auto& m : run.preview(ON_3dPoint::UnsetPoint).marks)
            if (m.color == c) n += m.curves.size();
        return n;
    }
};
const ON_Color kNaked(230, 0, 140), kBlue(31, 111, 235);
}  // namespace

TEST(show_edges_1_2_box)
{
    Session s;
    const auto open = s.doc.add(topless());
    const auto closed = s.doc.add(*box(20));
    const bool couldUndo = s.doc.canUndo();
    const size_t objects = s.doc.objects().size();
    // 1: the box without its top: four naked edges, round one opening, with their total length.
    s.doc.setSelection({open});
    s.run.typed("ShowEdges");
    CHECK(s.run.active() && s.marked(kNaked) == 4);
    CHECK(s.said.find("4 naked edges (total length 40.00 mm) in 1 opening on 1 object.") != std::string::npos);
    CHECK(s.run.preview(ON_3dPoint::UnsetPoint).marks.size() == 1 && s.run.preview(ON_3dPoint::UnsetPoint).marks[0].dots.size() == 8);
    // 7: Enter ends it: nothing shown, nothing changed, no undo step.
    s.run.typed("");
    CHECK(!s.run.active() && s.run.preview(ON_3dPoint::UnsetPoint).marks.empty() && s.doc.canUndo() == couldUndo &&
          s.doc.objects().size() == objects && s.said.find("ShowEdges: cancelled") == std::string::npos);
    // 2: the closed box: none.
    s.doc.setSelection({closed});
    s.run.typed("ShowEdges");
    CHECK(s.marked(kNaked) == 0 && s.said.find("No naked edges: the objects are closed.") != std::string::npos);
    // 5: EdgeType All: all twelve, in blue (none naked).
    s.run.typed("EdgeType");  // Naked -> NonManifold
    s.run.typed("EdgeType");  // -> All
    CHECK(s.marked(kBlue) == 12 && s.said.find("12 edges, 0 naked, 0 non-manifold on 1 object.") != std::string::npos);
    s.run.typed("");
    // Remembered: All next time; back to Naked by name.
    s.doc.setSelection({closed});
    s.run.typed("ShowEdges");
    CHECK(s.marked(kBlue) == 12);
    s.run.typed("Naked");
    s.run.typed("");
}

TEST(show_edges_3_4_6_groups_meshes_zoom)
{
    Session s;
    // 3: two squares touching along an edge, not joined: each its own four: 8.
    const auto a = s.doc.add(*square(0, 0, 5)), b = s.doc.add(*square(5, 0, 5));
    s.doc.setSelection({a, b});
    s.run.typed("ShowEdges");
    CHECK(s.marked(kNaked) == 8 && s.said.find("on 2 objects") != std::string::npos);
    s.run.typed("");
    // 4: a polysurface with a small hole (a box without its top and a side's small square taken out is two
    // openings): Zoom goes to the longest first, then the next.
    ON_Brep open = topless();
    const auto o = s.doc.add(open);
    std::vector<const ON_Geometry*> g = {&open};
    const dn::EdgeReport r = dn::findEdges(g, 0.001);
    CHECK(r.nakedGroups.size() == 1 && std::abs(r.nakedGroups[0].length - 40) < 1e-6);
    // Two openings: the box without its top, plus a separate small open square beside it.
    const auto small = s.doc.add(*square(30, 0, 1));
    s.doc.setSelection({o, small});
    s.run.typed("ShowEdges");
    s.run.typed("Zoom");
    CHECK(s.zoomed.IsValid() && s.zoomed.m_max.x > 9 && s.zoomed.m_min.x < 1);  // the 40 long one first
    CHECK(s.said.find("Opening 1 of 2: 4 edges, 40.00 mm long.") != std::string::npos);
    s.run.typed("Zoom");
    CHECK(s.zoomed.m_min.x > 28 && s.said.find("Opening 2 of 2: 4 edges, 4.00 mm long.") != std::string::npos);
    s.run.typed("");
    // 6: a mesh plane of 2 x 2 cells: eight naked edges.
    ON_Mesh m;
    for (int j = 0; j <= 2; ++j)
        for (int i = 0; i <= 2; ++i) m.m_V.Append(ON_3fPoint(float(i), float(j), 0));
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) {
            ON_MeshFace f;
            f.vi[0] = j * 3 + i, f.vi[1] = j * 3 + i + 1, f.vi[2] = (j + 1) * 3 + i + 1, f.vi[3] = (j + 1) * 3 + i;
            m.m_F.Append(f);
        }
    const auto mesh = s.doc.add(m);
    s.doc.setSelection({mesh});
    s.run.typed("ShowEdges");
    CHECK(s.marked(kNaked) == 8);
    s.run.typed("");
}
