// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 58H, item C17 (docs/commands/batch58_plan.md, Pen; the tutorial's ring and sculpt pictures): the lines Pen draws
// for a face folded inside itself and for a dense mesh with small kinks.
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/MeshPrimitives.h"
#include "core/Picking.h"
#include "testing.h"

// C17 (batch58_plan, Pen): a dense mesh with small kinks (a sculpt) draws no scraps of "sharp" edges in Pen; a box mesh
// keeps its real creases.
TEST(fixes_58h_pen_dense_mesh_no_scraps)
{
    auto ball = dn::meshEllipsoid(ON_xy_plane, 10, 10, 10, 64, 96);
    CHECK(ball && ball->FaceCount() > 4000);
    // Kinks: every 211th point pushed out a little, apart from each other.
    for (int i = 0; i < ball->VertexCount(); i += 211) {
        ON_3dVector d(ball->m_V[i]);
        d.Unitize();
        ball->m_V[i] = ON_3fPoint(ON_3dPoint(ball->m_V[i]) + 0.6 * d);
    }
    ball->m_N.Destroy();
    ball->ComputeVertexNormals();
    const size_t scraps = dn::meshEdgeRuns(*ball, true, std::cos(30.0 * ON_PI / 180.0)).size();
    std::shared_ptr<const ON_Geometry> g(ball.release());
    const auto drawn = dn::cachedEdges(g);
    std::printf("  pen: %zu sharp runs in the mesh, %zu drawn\n", scraps, drawn ? drawn->size() : 0);
    // As many lines as the same ball without the kinks draws (its seam and poles, if open): the kinks add none.
    std::shared_ptr<const ON_Geometry> smooth(dn::meshEllipsoid(ON_xy_plane, 10, 10, 10, 64, 96).release());
    const auto plain = dn::cachedEdges(smooth);
    std::printf("  pen: without the kinks %zu drawn\n", plain ? plain->size() : 0);
    CHECK(scraps > 10);
    CHECK(drawn && plain && drawn->size() <= plain->size() + 2);
    std::array<ON_3dPoint, 8> c{ON_3dPoint(0, 0, 0),   ON_3dPoint(20, 0, 0),  ON_3dPoint(20, 20, 0), ON_3dPoint(0, 20, 0),
                                ON_3dPoint(0, 0, 10),  ON_3dPoint(20, 0, 10), ON_3dPoint(20, 20, 10), ON_3dPoint(0, 20, 10)};
    std::shared_ptr<const ON_Geometry> box(dn::meshBox(c, 40, 40, 20).release());
    const auto boxEdges = dn::cachedEdges(box);
    CHECK(boxEdges && !boxEdges->empty());  // its 12 creases (in runs)
}

// C17 (the tutorial's ring shanks, coordinator 2026-12-12): a section with corners turned whole is one face folded at
// each corner, with no edge there; Pen drew no line at the folds and the band's rim went missing. The folds are drawn
// with the edges now (Pen, Arctic, Sketch) and with the creases (Technical, Artistic).
TEST(fixes_58h_pen_draws_folds_inside_a_face)
{
    // A D section: a half ellipse outside (x 8 to 10), flat inside (x 8); its two corners folds; turned whole about z.
    ON_Arc half(ON_3dPoint(8, 0, -1.5), ON_3dPoint(9.5, 0, 0), ON_3dPoint(8, 0, 1.5));
    ON_PolyCurve section;
    section.Append(new ON_ArcCurve(half));
    section.Append(new ON_LineCurve(ON_3dPoint(8, 0, 1.5), ON_3dPoint(8, 0, -1.5)));
    ON_NurbsCurve whole;
    CHECK(section.GetNurbForm(whole) > 0);
    ON_RevSurface* rs = ON_RevSurface::New();
    rs->m_curve = whole.DuplicateCurve();
    rs->m_axis = ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1));
    auto brep = std::make_shared<ON_Brep>();
    CHECK(brep->Create(rs));
    CHECK(brep->m_F.Count() == 1);
    int realEdges = 0;
    for (int i = 0; i < brep->m_E.Count(); ++i) realEdges += brep->m_E[i].m_edge_index >= 0;
    const auto drawn = dn::cachedEdges(std::shared_ptr<const ON_Geometry>(brep));
    std::printf("  folded band: %d edges, %zu lines drawn in Pen\n", realEdges, drawn ? drawn->size() : 0);
    // The two corners: one is the seam along the profile, the other a fold. The seam round the axis is smooth (77M), as
    // the arc's own knots.
    CHECK(realEdges == 2);
    CHECK(drawn && drawn->size() == 2);
    // A smooth surface gets no extra lines: a torus.
    ON_Torus tor(ON_xy_plane, 8, 2);
    auto torus = std::make_shared<ON_Brep>();
    ON_RevSurface* ts = tor.RevSurfaceForm();
    CHECK(ts && torus->Create(ts));
    const auto tdrawn = dn::cachedEdges(std::shared_ptr<const ON_Geometry>(torus));
    CHECK(tdrawn && tdrawn->empty());  // card 77M: nor its smooth seams
}
