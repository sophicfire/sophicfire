// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77M: the tutorial books' pictures: lines doubled, missing or broken off in the ink display modes.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "core/Meshing.h"
#include "core/Picking.h"
#include "core/Terrain.h"
#include "testing.h"

namespace {

size_t inkLines(const std::shared_ptr<const ON_Geometry>& g)
{
    const auto e = dn::cachedEdges(g);
    return e ? e->size() : 0;
}

std::shared_ptr<ON_Brep> tube(const ON_Curve& section, double height)
{
    auto* s = new ON_SumSurface();
    CHECK(s->Create(section, ON_3dVector(0, 0, height)));
    auto b = std::make_shared<ON_Brep>();
    ON_Surface* srf = s;
    CHECK(b->Create(srf));
    return b;
}

}  // namespace

// A face's own smooth seam is no edge of the form: a sphere, a torus, a cylinder and a cone show their outlines and
// rims, not a second line or a hook beside them.
TEST(fixes_77m_smooth_seams_not_drawn_in_ink)
{
    const ON_Circle c(ON_xy_plane, 5);
    CHECK(inkLines(std::shared_ptr<const ON_Geometry>(ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, 0), 5)))) == 0);
    CHECK(inkLines(std::shared_ptr<const ON_Geometry>(ON_BrepTorus(ON_Torus(ON_xy_plane, 8, 2)))) == 0);
    CHECK(inkLines(std::shared_ptr<const ON_Geometry>(ON_BrepCylinder(ON_Cylinder(c, 9), true, true))) == 2);
    CHECK(inkLines(std::shared_ptr<const ON_Geometry>(ON_BrepCone(ON_Cone(ON_xy_plane, 9, 5), true))) == 1);
}

// ... but a seam where the surface folds is an edge like any other: a square tube of one closed surface starts at a
// corner, and a round one does not.
TEST(fixes_77m_folding_seam_kept)
{
    ON_Polyline square;
    for (const auto& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(4, 0, 0), ON_3dPoint(4, 4, 0), ON_3dPoint(0, 4, 0), ON_3dPoint(0, 0, 0)}) square.Append(p);
    const auto folded = tube(ON_PolylineCurve(square), 6);
    const auto round = tube(ON_ArcCurve(ON_Circle(ON_xy_plane, 3)), 6);
    int kept = 0, dropped = 0;
    for (int i = 0; i < folded->m_E.Count(); ++i)
        if (folded->m_E[i].TrimCount() == 2) kept += !dn::smoothSeam(folded->m_E[i]);
    for (int i = 0; i < round->m_E.Count(); ++i)
        if (round->m_E[i].TrimCount() == 2) dropped += dn::smoothSeam(round->m_E[i]);
    CHECK(kept == 1);
    CHECK(dropped == 1);
    CHECK(inkLines(round) == 2);
    CHECK(dn::cachedCreaseEdges(folded)->size() > dn::cachedCreaseEdges(round)->size());
}

// A cone's outline runs to its tip: the cells narrowing to a pole are one triangle each, which knows the face's
// direction at one side of the cell only; the display mesh keeps the pole's other corner for the outline.
TEST(fixes_77m_outline_reaches_the_pole)
{
    const std::shared_ptr<const ON_Geometry> cone(ON_BrepCone(ON_Cone(ON_xy_plane, 9, 5), true));
    const auto m = dn::cachedMesh(cone);
    CHECK(m && !m->poleFlats.empty());
    if (!m) return;
    int turning = 0;
    for (const auto& f : m->poleFlats) {
        for (int i : f) CHECK(i >= 0 && size_t(i) < m->vertices.size());
        // Two of its corners are the pole, with the directions of the cell's two sides.
        for (int a = 0; a < 3; ++a) {
            const int i = f[size_t(a)], j = f[size_t((a + 1) % 3)];
            if (ON_3dPoint(m->vertices[size_t(i)]).DistanceTo(ON_3dPoint(m->vertices[size_t(j)])) < 1e-6)
                turning += ON_3dVector(m->normals[size_t(i)]) * ON_3dVector(m->normals[size_t(j)]) < 0.99999;
        }
    }
    std::printf("  cone: %zu flats at the tip, %d turning\n", m->poleFlats.size(), turning);
    CHECK(turning > 0);
    const std::shared_ptr<const ON_Geometry> torus(ON_BrepTorus(ON_Torus(ON_xy_plane, 8, 2)));
    CHECK(dn::cachedMesh(torus)->poleFlats.empty());
}

// The ground outside the contours it is made from takes the height of the nearest place on them: a level lowest contour
// leaves a level border, and one that rises evenly a border without steps (each small step of the grid used to be
// carried out to it).
TEST(fixes_77m_terrain_border_not_ragged)
{
    std::vector<ON_3dPoint> pts;
    for (int k = 0; k < 180; ++k) {
        const double a = k * ON_PI / 90.0;
        pts.emplace_back(70 * std::cos(a), 50 * std::sin(a), 0);
        pts.emplace_back(30 * std::cos(a), 20 * std::sin(a), 12);
    }
    const auto t = dn::terrainFromSamples(pts, 1.0);
    CHECK(t.has_value());
    if (!t) return;
    double worst = 0;
    for (int i = 0; i < t->nx; ++i) worst = std::max({worst, std::abs(t->at(i, 0)), std::abs(t->at(i, t->ny - 1))});
    for (int j = 0; j < t->ny; ++j) worst = std::max({worst, std::abs(t->at(0, j)), std::abs(t->at(t->nx - 1, j))});
    std::printf("  a level lowest contour: the border at most %.5f off\n", worst);
    CHECK(worst < 0.01);
    // A triangle of ground sloping along x: outside it the heights follow its side, without jumps.
    const auto s = dn::terrainFromSamples({ON_3dPoint(0, 0, 0), ON_3dPoint(40, 0, 10), ON_3dPoint(20, 30, 5)}, 1.0);
    CHECK(s.has_value());
    if (!s) return;
    double jump = 0;
    for (int j = 0; j < s->ny; ++j)
        for (int i = 1; i < s->nx; ++i) jump = std::max(jump, std::abs(s->at(i, j) - s->at(i - 1, j)));
    CHECK(jump < 0.26);
}

// A style's round column is a ring of flat facets, its seams not drawn: the facets share their directions there, so the
// column has an outline; where the facets fold (its foot) they keep their own.
TEST(fixes_77m_facets_standing_for_a_round_form_have_an_outline)
{
    ON_Brep column;
    const int n = 24;
    const auto at = [&](int k, double z) { return ON_3dPoint(200 * std::cos(k * 2 * ON_PI / n), 200 * std::sin(k * 2 * ON_PI / n), z); };
    for (int k = 0; k < n; ++k) {
        ON_Brep side;
        ON_Surface* quad = ON_NurbsSurfaceQuadrilateral(at(k, 0), at(k + 1, 0), at(k + 1, 3500), at(k, 3500));
        CHECK(side.Create(quad));
        column.Append(side);
    }
    column.SetUserString(L"DNURBS.Facets", L"1");
    const auto turning = [](const dn::DisplayMesh& m) {
        int t = 0;
        for (const auto& f : m.faces) t += ON_3dVector(m.normals[size_t(f[0])]) * ON_3dVector(m.normals[size_t(f[1])]) < 0.999 ||
                                           ON_3dVector(m.normals[size_t(f[1])]) * ON_3dVector(m.normals[size_t(f[2])]) < 0.999;
        return t;
    };
    const auto smooth = dn::cachedMesh(std::shared_ptr<const ON_Geometry>(std::make_shared<ON_Brep>(column)));
    CHECK(smooth && turning(*smooth) >= n);
    column.SetUserString(L"DNURBS.Facets", nullptr);
    const auto flat = dn::cachedMesh(std::shared_ptr<const ON_Geometry>(std::make_shared<ON_Brep>(column)));
    CHECK(flat && turning(*flat) == 0);
}

// A mesh result of the node graph had no edges in its preview: the creases' curves are dropped once sampled (card 56E) and
// only those with a curve were taken. Its border and folds come back as polylines now.
TEST(fixes_77m_mesh_result_has_its_edges)
{
    auto roof = std::make_shared<ON_Mesh>();  // two sloping quads meeting at a ridge, open all round
    roof->SetVertex(0, ON_3dPoint(0, 0, 0));
    roof->SetVertex(1, ON_3dPoint(10, 0, 0));
    roof->SetVertex(2, ON_3dPoint(10, 5, 5));
    roof->SetVertex(3, ON_3dPoint(0, 5, 5));
    roof->SetVertex(4, ON_3dPoint(10, 10, 0));
    roof->SetVertex(5, ON_3dPoint(0, 10, 0));
    roof->SetQuad(0, 0, 1, 2, 3);
    roof->SetQuad(1, 3, 2, 4, 5);
    const auto creases = dn::meshCreases(roof);
    double length = 0;
    for (const auto& c : creases) {
        CHECK(c);
        if (const auto* pl = ON_PolylineCurve::Cast(c.get()))
            for (int i = 1; i < pl->m_pline.Count(); ++i) length += pl->m_pline[i - 1].DistanceTo(pl->m_pline[i]);
    }
    std::printf("  a roof of two slopes: %zu lines, %.3f long in all\n", creases.size(), length);
    CHECK(std::abs(length - (30 + 4 * std::sqrt(50.0))) < 1e-6);  // three level lines of 10, four slopes
    CHECK(dn::meshCreases(std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0))).empty());
}
