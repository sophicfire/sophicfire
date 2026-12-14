// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72G (docs/commands/batch72_node_ecosystem.md, 72G 网格工艺和结构网): mesh craft (Butterfly, crystals, facets, hair,
// pores, weaving), structural nets (reciprocal frames, Chebyshev nets, stress lines, shortest paths and straightest
// geodesics on meshes), unfolding with glue tabs, n-gon planarising and lattices between meshes, each against what it
// must be (interpolation, lengths, flatness, counts), then every node from simple inputs.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <set>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/MeshCraft.h"
#include "core/nodes/StructNets.h"
#include "testing.h"

using namespace dn::nodes;
namespace cr = dn::nodes::craft;
namespace nt = dn::nodes::nets;
using dn::PolyMesh;

namespace {

double since(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }

// nx × ny quads over sx × sy centred on the origin, z = f(x, y).
PolyMesh quadGrid(int nx, int ny, double sx, double sy, const std::function<double(double, double)>& f)
{
    PolyMesh m;
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) {
            const double x = -sx / 2 + sx * i / nx, y = -sy / 2 + sy * j / ny;
            m.v.push_back(ON_3dPoint(x, y, f(x, y)));
        }
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int a = j * (nx + 1) + i;
            m.f.push_back({a, a + 1, a + nx + 2, a + nx + 1});
        }
    m.resetParents();
    return m;
}

// A regular triangle grid (every inner point has six neighbours), spacing h, z = f(x, y).
PolyMesh triGrid(int n, double h, const std::function<double(double, double)>& f)
{
    PolyMesh m;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            const double x = (i + 0.5 * j) * h - 0.75 * n * h, y = j * h * std::sqrt(3.0) / 2 - 0.43 * n * h;
            m.v.push_back(ON_3dPoint(x, y, f(x, y)));
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i, b = a + 1, c = a + n + 1, d = c + 1;
            m.f.push_back({a, b, c});
            m.f.push_back({b, d, c});
        }
    m.resetParents();
    return m;
}

// A UV sphere of quads (triangles at the poles), radius r.
PolyMesh sphere(double r, int nu, int nv)
{
    PolyMesh m;
    m.v.push_back(ON_3dPoint(0, 0, -r));
    for (int j = 1; j < nv; ++j)
        for (int i = 0; i < nu; ++i) {
            const double th = ON_PI * j / nv - ON_PI / 2, ph = 2 * ON_PI * i / nu;
            m.v.push_back(ON_3dPoint(r * std::cos(th) * std::cos(ph), r * std::cos(th) * std::sin(ph), r * std::sin(th)));
        }
    m.v.push_back(ON_3dPoint(0, 0, r));
    const int top = int(m.v.size()) - 1;
    auto at = [&](int j, int i) { return 1 + (j - 1) * nu + (i % nu); };
    for (int i = 0; i < nu; ++i) m.f.push_back({0, at(1, i + 1), at(1, i)});
    for (int j = 1; j + 1 < nv; ++j)
        for (int i = 0; i < nu; ++i) m.f.push_back({at(j, i), at(j, i + 1), at(j + 1, i + 1), at(j + 1, i)});
    for (int i = 0; i < nu; ++i) m.f.push_back({at(nv - 1, i), at(nv - 1, i + 1), top});
    m.resetParents();
    return m;
}

// An open cylinder of quads round the z axis.
PolyMesh cylinder(double r, double h, int around, int up)
{
    PolyMesh m;
    for (int j = 0; j <= up; ++j)
        for (int i = 0; i < around; ++i) {
            const double t = 2 * ON_PI * i / around;
            m.v.push_back(ON_3dPoint(r * std::cos(t), r * std::sin(t), h * j / up));
        }
    for (int j = 0; j < up; ++j)
        for (int i = 0; i < around; ++i) {
            const int a = j * around + i, b = j * around + (i + 1) % around;
            m.f.push_back({a, b, b + around, a + around});
        }
    m.resetParents();
    return m;
}

PolyMesh cube(double s)
{
    PolyMesh m;
    for (int k = 0; k < 8; ++k) m.v.push_back(ON_3dPoint((k & 1) ? s : 0, (k & 2) ? s : 0, (k & 4) ? s : 0));
    m.f = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    m.resetParents();
    return m;
}

double area(const ON_Mesh& m)
{
    double a = 0;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint p0 = m.Vertex(F.vi[0]), p1 = m.Vertex(F.vi[1]), p2 = m.Vertex(F.vi[2]), p3 = m.Vertex(F.vi[3]);
        a += 0.5 * ON_CrossProduct(p1 - p0, p2 - p0).Length();
        if (F.IsQuad()) a += 0.5 * ON_CrossProduct(p2 - p0, p3 - p0).Length();
    }
    return a;
}

double polyArea(const PolyMesh& m)
{
    double a = 0;
    for (size_t f = 0; f < m.f.size(); ++f) a += dn::faceAreaOf(m, int(f));
    return a;
}

std::shared_ptr<ON_Brep> brepOfSurface(ON_Surface* s)
{
    auto b = std::make_shared<ON_Brep>();
    b->Create(s);
    return b;
}

double distToLine(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    ON_Line l(a, b);
    double t = 0;
    l.ClosestPointTo(p, &t);
    return p.DistanceTo(l.PointAt(t));
}

}  // namespace

TEST(mesh_craft_72g_1_butterfly)
{
    // Interpolating: every old point stays; four times the triangles.
    const PolyMesh g = triGrid(10, 1.0, [](double x, double) { return 0.05 * x * x * x; });
    const PolyMesh b = cr::butterfly(g, 1);
    CHECK(b.f.size() == 4 * g.f.size());
    double kept = 0;
    for (size_t i = 0; i < g.v.size(); ++i) kept = std::max(kept, b.v[i].DistanceTo(g.v[i]));
    CHECK(kept == 0);
    // On a regular grid the scheme reproduces cubics: new points away from the border lie on z = 0.05 x³.
    double worst = 0;
    int inner = 0;
    for (size_t i = g.v.size(); i < b.v.size(); ++i) {
        const ON_3dPoint& p = b.v[i];
        if (std::fabs(p.x) > 2.0 || std::fabs(p.y) > 2.0) continue;
        ++inner;
        worst = std::max(worst, std::fabs(p.z - 0.05 * p.x * p.x * p.x));
    }
    std::printf("  butterfly: %zu -> %zu faces, %d inner new points off the cubic by %.3g at most\n", g.f.size(), b.f.size(), inner, worst);
    CHECK(inner > 10 && worst < 1e-9);
    // A sphere of quads: cut into triangles, two levels, the new points near the sphere (interpolating keeps it round).
    const PolyMesh s = cr::butterfly(sphere(5, 12, 8), 2);
    double far = 0;
    for (const auto& p : s.v) far = std::max(far, std::fabs(p.DistanceTo(ON_3dPoint::Origin) - 5));
    std::printf("  butterfly sphere: %zu faces, radius off by %.3f at most\n", s.f.size(), far);
    CHECK(far < 0.35);
}

TEST(mesh_craft_72g_2_crystals_facets_hair_pores)
{
    // Crystallise: a cube, no randomness: each face a ring, a prism and a tip (12 faces a face), the tip Height (1 + Tip) up.
    cr::CrystalOptions o;
    o.height = 1, o.inset = 0.25, o.tip = 0.5, o.randomness = 0;
    const PolyMesh c = cr::crystallise(cube(2), {1.0}, o);
    double top = -1e9;
    for (const auto& p : c.v) top = std::max(top, p.z);
    std::printf("  crystallise: %zu faces, top %.3f\n", c.f.size(), top);
    CHECK(c.f.size() == 6 * 12 && std::fabs(top - (2 + 1.5)) < 1e-9);
    o.randomness = 1;
    int bare = 0;
    const PolyMesh c2 = cr::crystallise(sphere(5, 16, 10), {1.0}, o, &bare);
    CHECK(bare > 0 && bare < 160 && c2.f.size() > 160);
    // Facets: a sphere chiselled, about 1 apart: most faces lie on one of the seed planes (flat facets), all outside the
    // sphere (tangent planes of a convex form).
    int seeds = 0, levels = 0;
    const PolyMesh sp = sphere(5, 24, 16);
    const auto t0 = std::chrono::steady_clock::now();
    const PolyMesh f = cr::facet(sp, 1.5, 1, 3, &seeds, &levels);
    const double ms = since(t0);
    double inside = 0;
    for (const auto& p : f.v) inside = std::min(inside, p.DistanceTo(ON_3dPoint::Origin) - 5);
    // Faces whose normal matches a neighbour's (flat stretches): most.
    const dn::PolyEdges E = dn::polyEdges(f);
    int flatPairs = 0, pairs = 0;
    for (size_t e = 0; e < E.ends.size(); ++e) {
        if (E.faces[e].size() != 2) continue;
        ++pairs;
        if (dn::faceNormalOf(f, E.faces[e][0]) * dn::faceNormalOf(f, E.faces[e][1]) > std::cos(0.5 * ON_PI / 180)) ++flatPairs;
    }
    std::printf("  facets: %d seeds, %d levels, %zu faces, %.0f%% of edges flat, deepest inside %.3g, %.0f ms\n", seeds, levels, f.f.size(),
                100.0 * flatPairs / std::max(1, pairs), inside, ms);
    // Cut in no deeper than a facet's reach allows: (0.75 Size)^2 / 2R.
    CHECK(seeds > 40 && double(flatPairs) / pairs > 0.5 && inside > -(0.75 * 1.5) * (0.75 * 1.5) / (2 * 5));
    // Hair: straight out without gravity (each strand its length from the surface), drooping with it.
    cr::HairOptions h;
    h.count = 200, h.length = 2, h.gravity = 0, h.randomness = 0;
    const auto straight = cr::hair(sphere(5, 16, 10), h);
    double worstLen = 0;
    for (const auto& s : straight) worstLen = std::max(worstLen, std::fabs(s.Length() - 2));
    CHECK(straight.size() == 200 && worstLen < 1e-9);
    h.gravity = 1;
    const auto hanging = cr::hair(quadGrid(4, 4, 4, 4, [](double, double) { return 0.0; }), h);
    int droop = 0;
    for (const auto& s : hanging) droop += s[s.Count() - 1].z < s[s.Count() / 2].z;
    std::printf("  hair: straight lengths off %.3g; %d of %zu drooping\n", worstLen, droop, hanging.size());
    CHECK(droop > 180);
    // Pores: pits Depth deep, the rest flat.
    int count = 0, lv = 0;
    const PolyMesh p = cr::pores(quadGrid(4, 4, 10, 10, [](double, double) { return 0.0; }), 0.3, 0.1, 1.0, 5, &count, &lv);
    double low = 0;
    int flat = 0;
    for (const auto& q : p.v) low = std::min(low, q.z), flat += std::fabs(q.z) < 1e-12;
    std::printf("  pores: %d pits, %d levels, %zu points (%d untouched), deepest %.4f\n", count, lv, p.v.size(), flat, low);
    CHECK(count > 50 && std::fabs(low + 0.1) < 1e-9 && flat > int(p.v.size()) / 3);
}

TEST(mesh_craft_72g_3_weave)
{
    // Continuous: a 6 × 6 net of quads, six strands each way, over and under alternately at the centres.
    cr::WeaveOptions o;
    const cr::WeaveResult r = cr::weave(quadGrid(6, 6, 6, 6, [](double, double) { return 0.0; }), o);
    int fam0 = 0, fam1 = 0;
    for (int f : r.family) (f == 0 ? fam0 : fam1)++;
    std::printf("  continuous: %zu strands (%d + %d), %d clashes, %d faces\n", r.strands.size(), fam0, fam1, r.clashes, r.solid.m_F.Count());
    CHECK(r.strands.size() == 12 && fam0 == 6 && fam1 == 6 && r.clashes == 0 && r.solid.m_F.Count() > 0);
    // Along a strand the height changes sign from one face to the next (over, under, over ...).
    {
        const ON_Polyline& s = r.strands[0];
        int flips = 0;
        double prev = 0;
        for (int i = 0; i < s.Count(); ++i) {
            if (std::fabs(s[i].z) < 0.6 * 0.42 * 0.2 * 0.8) continue;
            if (prev != 0 && (s[i].z > 0) != (prev > 0)) ++flips;
            prev = s[i].z;
        }
        CHECK(flips >= 4);
    }
    // Strands that come round a cylinder close.
    const cr::WeaveResult rc = cr::weave(cylinder(3, 4, 12, 4), o);
    int loops = 0;
    for (bool c : rc.closed) loops += c;
    std::printf("  cylinder: %zu strands, %d closed\n", rc.strands.size(), loops);
    CHECK(loops == 4 && rc.strands.size() == 16);
    // Chain mail: a ring per face and one across each inner edge.
    o.style = cr::WeaveStyle::Chain;
    const cr::WeaveResult ch = cr::weave(quadGrid(3, 3, 3, 3, [](double, double) { return 0.0; }), o);
    CHECK(ch.strands.size() == 9 + 12);
    // Each edge ring passes through its face rings' holes: it crosses the plane inside both rings.
    {
        const ON_Polyline& edgeRing = ch.strands[9];
        int crossings = 0;
        for (int i = 0; i + 1 < edgeRing.Count(); ++i)
            if ((edgeRing[i].z > 0) != (edgeRing[i + 1].z > 0)) ++crossings;
        CHECK(crossings == 2);
    }
    // Thatch: Straws a face.
    o.style = cr::WeaveStyle::Thatch;
    o.straws = 10;
    const cr::WeaveResult th = cr::weave(quadGrid(4, 3, 4, 3, [](double, double y) { return -0.8 * y; }), o);
    int downhill = 0;
    for (const auto& s : th.strands) downhill += s[s.Count() - 1].y > s[0].y;  // the roof falls towards +y
    std::printf("  chain: %zu rings; thatch: %zu straws, %d laid down the slope\n", ch.strands.size(), th.strands.size(), downhill);
    CHECK(th.strands.size() == 120 && downhill == 120);
}

TEST(mesh_craft_72g_4_unfold)
{
    // A cube: one piece (a net), five folds, seven cut edges each with one tab and its number twice.
    cr::UnfoldOptions o;
    o.maxAngle = 180;
    const cr::UnfoldResult r = cr::unfold(cube(2), o);
    CHECK(r.pieces.size() == 1);
    if (r.pieces.empty()) return;
    const cr::UnfoldPiece& p = r.pieces[0];
    int mountains = 0;
    for (bool m : p.mountain) mountains += m;
    std::printf("  cube: %zu piece, %d cuts, %zu folds (%d mountain), %zu tabs, %zu labels, %zu outline loops, flat area %.4f\n", r.pieces.size(),
                r.cuts, p.folds.size(), mountains, p.tabs.size(), p.labels.size(), p.outline.size(), area(p.flat));
    CHECK(r.cuts == 7 && int(p.tabs.size()) + r.tabless == 7 && p.tabs.size() >= 5 && p.labels.size() == 14 && p.outline.size() == 1);
    CHECK(mountains == 5 && p.folds.size() == 5 + p.tabs.size());  // the five cube edges, and the tabs' fold lines
    CHECK(std::fabs(area(p.flat) - 24) < 1e-9);
    // Everything flat on z 0, the outline closed.
    CHECK(p.outline[0].IsClosed());
    // A sphere: several pieces, none overlapping itself, no stretch (each face keeps its size), every cut with one tab.
    const PolyMesh s = sphere(5, 24, 14);
    o.maxAngle = 35;
    const auto t0 = std::chrono::steady_clock::now();
    const cr::UnfoldResult rs = cr::unfold(s, o);
    const double ms = since(t0);
    double flatArea = 0;
    size_t tabs = 0, faces = 0;
    for (const auto& pc : rs.pieces) flatArea += area(pc.flat), tabs += pc.tabs.size(), faces += pc.faces.size();
    // The triangles of each flat piece do not overlap: their areas add up to the area of the piece's outline.
    double worstOverlap = 0;
    for (const auto& pc : rs.pieces) {
        double outlineArea = 0;
        for (const ON_Polyline& q : pc.outline) {
            double a2 = 0;
            for (int i = 0; i + 1 < q.Count(); ++i) a2 += q[i].x * q[i + 1].y - q[i + 1].x * q[i].y;
            outlineArea += a2 / 2;  // signed: holes and pinched loops count as they should
        }
        double tabArea = 0;
        for (const auto& t : pc.tabs) {
            double a2 = 0;
            for (int i = 0; i < t.Count(); ++i) a2 += t[i].x * t[(i + 1) % t.Count()].y - t[(i + 1) % t.Count()].x * t[i].y;
            tabArea += std::fabs(a2) / 2;
        }
        worstOverlap = std::max(worstOverlap, std::fabs(outlineArea - tabArea - area(pc.flat)) / area(pc.flat));
    }
    std::printf("  sphere: %zu pieces, %d cuts (%d without a tab), %d faces moved for overlaps, %zu tabs, area %.4f flat vs %.4f, outline mismatch %.2g, %.0f ms\n",
                rs.pieces.size(), rs.cuts, rs.tabless, rs.overlaps, tabs, flatArea, polyArea(s), worstOverlap, ms);
    CHECK(rs.pieces.size() >= 6 && int(tabs) + rs.tabless == rs.cuts && faces == s.f.size());
    CHECK(std::fabs(flatArea - polyArea(s)) < 1e-6 * polyArea(s));
    CHECK(worstOverlap < 1e-6);
    // Weights keep faces of like weight together: a plane's two halves by weight become two pieces.
    cr::UnfoldOptions ow;
    ow.maxAngle = 30;
    const PolyMesh plane = quadGrid(6, 4, 6, 4, [](double, double) { return 0.0; });
    for (size_t f = 0; f < plane.f.size(); ++f) ow.weights.push_back(f % 6 < 3 ? 0 : 1);
    ow.weightScale = 90;
    const cr::UnfoldResult rw = cr::unfold(plane, ow);
    CHECK(rw.pieces.size() == 2);
}

TEST(mesh_craft_72g_5_planarize_lattice)
{
    // The dual of a triangulated sphere: hexagons and pentagons, made flat.
    const PolyMesh tri = cr::trianglesOf(sphere(5, 16, 10));
    const PolyMesh dual = dn::dualMesh(cr::butterfly(tri, 1));
    cr::PlanarizeReport rep;
    const auto t0 = std::chrono::steady_clock::now();
    const PolyMesh flat = cr::planarize(dual, 3000, 0, false, 1e-7, &rep);
    const double ms = since(t0);
    double radius = 0;
    for (const auto& p : flat.v) radius = std::max(radius, std::fabs(p.DistanceTo(ON_3dPoint::Origin) - 5));
    std::printf("  planarize: %zu faces, worst %.3g -> %.3g in %d iterations, %.0f ms, shape off the sphere by %.3f\n", dual.f.size(),
                rep.worstBefore, rep.worst, rep.iterations, ms, radius);
    CHECK(rep.worstBefore > 1e-3 && rep.worst <= 1e-7 && radius < 0.6);
    // Lattice between a plane and the same plane 1 higher: counts by pattern.
    const PolyMesh A = quadGrid(3, 3, 3, 3, [](double, double) { return 0.0; });
    const PolyMesh B = quadGrid(3, 3, 3, 3, [](double, double) { return 1.0; });
    const auto v = cr::latticeBetween(A, B, 1, cr::LatticePattern::Vertical, 0);
    const auto x = cr::latticeBetween(A, B, 1, cr::LatticePattern::Cross, 0);
    const auto p = cr::latticeBetween(A, B, 2, cr::LatticePattern::Pyramid, 0.05);
    std::printf("  lattice: vertical %zu, cross %zu, pyramid (2 layers) %zu struts %zu nodes, %d faces\n", v.struts.size(), x.struts.size(), p.struts.size(),
                p.nodes.size(), p.solid.m_F.Count());
    CHECK(v.matched && v.struts.size() == 2 * 24 + 16 && x.struts.size() == 2 * 24 + 16 + 48);
    CHECK(p.struts.size() == 3 * 24 + 2 * 9 * 8 && p.nodes.size() == 3 * 16 + 2 * 9 && p.solid.m_F.Count() > 0);
    // Another mesh: by nearest point.
    const auto n = cr::latticeBetween(A, quadGrid(5, 5, 4, 4, [](double, double) { return 2.0; }), 1, cr::LatticePattern::Vertical, 0);
    double zTop = 0;
    for (const auto& q : n.nodes) zTop = std::max(zTop, q.z);
    CHECK(!n.matched && std::fabs(zTop - 2) < 1e-12);
}

TEST(mesh_craft_72g_6_paths)
{
    // On a flat mesh the shortest path is the straight line.
    const PolyMesh plane = quadGrid(10, 10, 10, 10, [](double, double) { return 0.0; });
    const nt::PathResult f = nt::shortestPath(plane, ON_3dPoint(-4, -4, 0), ON_3dPoint(4, 3, 0));
    CHECK(f.ok && std::fabs(f.length - std::hypot(8, 7)) < 1e-6);
    // On a cylinder (polyhedral): the helix, as long as on the unrolled prism.
    const PolyMesh cyl = cylinder(3, 6, 48, 12);
    const double side = 2 * 3 * std::sin(ON_PI / 48);
    const ON_3dPoint a(3, 0, 0), b(3 * std::cos(ON_PI / 2), 3 * std::sin(ON_PI / 2), 5);  // a quarter round, 5 up
    const auto t0 = std::chrono::steady_clock::now();
    const nt::PathResult h = nt::shortestPath(cyl, a, b);
    const double ms = since(t0);
    const double expect = std::hypot(12 * side, 5.0);
    std::printf("  shortest path: flat %.6f (%.6f), cylinder %.6f against %.6f, %.1f ms\n", f.length, std::hypot(8, 7), h.length, expect, ms);
    CHECK(h.ok && std::fabs(h.length - expect) < 1e-6);
    // Straightest geodesic on the cylinder at 45 degrees: up as far as round (unrolled, a straight line).
    // From the middle of a face (the direction then lies in it exactly).
    const double half = ON_PI / 48;
    const ON_3dPoint mid(1.5 * (1 + std::cos(2 * half)), 1.5 * std::sin(2 * half), 0.5);
    const auto rays = nt::geodesicRays(cyl, {mid}, {ON_3dVector(-std::sin(half), std::cos(half), 1)}, 6);
    CHECK(rays.size() == 1);
    if (!rays.empty()) {
        const ON_Polyline& l = rays[0].line;
        std::printf("  geodesic ray: %d points, length %.6f, rise %.6f (%.6f)\n", l.Count(), l.Length(), l[l.Count() - 1].z - 0.5, 6 / std::sqrt(2.0));
        CHECK(std::fabs(l.Length() - 6) < 1e-9 && std::fabs(l[l.Count() - 1].z - 0.5 - 6 / std::sqrt(2.0)) < 1e-9);
    }
}

TEST(mesh_craft_72g_7_reciprocal_chebyshev)
{
    // Reciprocal frame on a triangle grid: a fan round every point; every end rests on its support Diameter above its axis.
    const PolyMesh g = triGrid(5, 2, [](double x, double y) { return 0.05 * (x * x + y * y); });
    const double D = 0.1;
    const nt::ReciprocalResult r = nt::reciprocal(g, 0.2, D, false);
    std::printf("  reciprocal: %zu bars, %d fans, %zu contacts, settled to %.3g\n", r.bars.size(), r.fans, r.contacts.size(), r.moved);
    CHECK(r.bars.size() == dn::polyEdges(g).ends.size() && r.fans > 10 && r.contacts.size() > 40 && r.moved < 1e-9);
    // The contacts lie on bars' axes (each contact is half a diameter under the resting bar's end, on the lower bar).
    double worst = 0;
    for (const ON_3dPoint& c : r.contacts) {
        double best = 1e9;
        for (const auto& b : r.bars) best = std::min(best, distToLine(c, b.line[0], b.line[1]));
        worst = std::max(worst, best);
    }
    CHECK(worst < 0.6 * D);
    // Chebyshev net on a plane: a perfect rhombus grid.
    ON_PlaneSurface* ps = new ON_PlaneSurface(ON_Plane::World_xy);
    ps->SetExtents(0, ON_Interval(-5, 5));
    ps->SetExtents(1, ON_Interval(-5, 5));
    ps->SetDomain(0, -5, 5);
    ps->SetDomain(1, -5, 5);
    auto pb = brepOfSurface(ps);
    nt::ChebyshevOptions o;
    o.start = ON_3dPoint(0, 0, 0), o.angle = 30, o.between = 70, o.length = 1, o.count = 20;
    const nt::ChebyshevResult flat = nt::chebyshev(pb->m_F[0], o);
    std::printf("  chebyshev plane: %zu nodes, %zu quads, angles %.4f..%.4f, lengths off %.3g\n", flat.nodes.size(), flat.mesh.f.size(), flat.minAngle,
                flat.maxAngle, flat.worstLength);
    CHECK(flat.mesh.f.size() > 50 && std::fabs(flat.minAngle - 70) < 1e-6 && std::fabs(flat.maxAngle - 70) < 1e-6 && flat.worstLength < 1e-9);
    // On a sphere: every bar the length, the angles sheared.
    ON_Sphere sph(ON_3dPoint(0, 0, 0), 10);
    ON_Brep* sb = ON_BrepSphere(sph);
    CHECK(sb != nullptr);
    if (!sb) return;
    std::shared_ptr<ON_Brep> keep(sb);
    o.start = ON_3dPoint(-10, 0, 0), o.angle = 45, o.between = 90, o.length = 0.8, o.count = 25;
    const auto t0 = std::chrono::steady_clock::now();
    const nt::ChebyshevResult dome = nt::chebyshev(sb->m_F[0], o);
    const double ms = since(t0);
    std::printf("  chebyshev sphere: %zu nodes, %zu quads, angles %.1f..%.1f, lengths off %.3g, %.0f ms\n", dome.nodes.size(), dome.mesh.f.size(),
                dome.minAngle, dome.maxAngle, dome.worstLength, ms);
    CHECK(dome.mesh.f.size() > 300 && dome.worstLength < 1e-5 * 0.8 && dome.minAngle < 85 && dome.maxAngle > 95);
}

TEST(mesh_craft_72g_8_stress_lines)
{
    // A square slab, every edge held: lines both ways, at the centre along the sides (by symmetry), across the corners
    // at 45 degrees.
    ON_PlaneSurface* ps = new ON_PlaneSurface(ON_Plane::World_xy);
    ps->SetExtents(0, ON_Interval(0, 10));
    ps->SetExtents(1, ON_Interval(0, 10));
    ps->SetDomain(0, 0, 10);
    ps->SetDomain(1, 0, 10);
    auto b = brepOfSurface(ps);
    nt::StressOptions o;
    o.resolution = 48;
    o.spacing = 1;
    const auto t0 = std::chrono::steady_clock::now();
    const nt::StressResult r = nt::stressLines(b->m_F[0], o);
    const double ms = since(t0);
    std::printf("  stress lines: %zu + %zu lines, %d held of %d cells, %.0f ms\n", r.first.size(), r.second.size(), r.supported, r.cells, ms);
    CHECK(r.why.empty() && r.first.size() >= 5 && r.second.size() >= 5);
    // On the middle line (off the centre, where both moments are equal and no way is principal) the lines run along the
    // sides by symmetry; near a corner they run at 45 degrees.
    auto directionNear = [&](const ON_3dPoint& at) {
        double best = 1e9;
        ON_3dVector d;
        for (const auto* fam : {&r.first, &r.second})
            for (const auto& l : *fam)
                for (int i = 0; i + 1 < l.line.Count(); ++i) {
                    const double dd = l.line[i].DistanceTo(at);
                    if (dd < best) best = dd, d = l.line[i + 1] - l.line[i];
                }
        d.Unitize();
        return d;
    };
    const ON_3dVector mid = directionNear(ON_3dPoint(5, 2, 0)), corner = directionNear(ON_3dPoint(1.8, 1.8, 0));
    const double midAngle = std::fmod(std::atan2(std::fabs(mid.y), std::fabs(mid.x)) * 180 / ON_PI, 90.0);
    const double cornerAngle = std::atan2(std::fabs(corner.y), std::fabs(corner.x)) * 180 / ON_PI;
    std::printf("  middle %.1f deg, corner %.1f deg\n", midAngle, cornerAngle);
    CHECK(std::min(midAngle, 90 - midAngle) < 12);
    CHECK(std::fabs(cornerAngle - 45) < 15);
    // Held at its four corners only: lines all the same.
    nt::StressOptions o2;
    o2.supports = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0)};
    const nt::StressResult r2 = nt::stressLines(b->m_F[0], o2);
    CHECK(r2.why.empty() && !r2.first.empty() && r2.supported >= 4);
    // Nothing held: said.
    nt::StressOptions o3;
    o3.supports = {ON_3dPoint(50, 50, 50)};
    CHECK(!nt::stressLines(b->m_F[0], o3).why.empty());
}

TEST(mesh_craft_72g_9_nodes)
{
    dn::Document model;
    EvalContext ctx;
    ctx.model = &model;
    auto meshOf = [](const PolyMesh& m) { return Value::geometry(std::make_shared<ON_Mesh>(dn::meshFromPoly(m))); };
    const Value plane = meshOf(quadGrid(4, 4, 4, 4, [](double x, double y) { return 0.1 * (x * x - y * y); }));
    const Value ball = meshOf(sphere(3, 12, 8));
    ON_PlaneSurface* ps = new ON_PlaneSurface(ON_Plane::World_xy);
    ps->SetExtents(0, ON_Interval(-4, 4));
    ps->SetExtents(1, ON_Interval(-4, 4));
    ps->SetDomain(0, -4, 4);
    ps->SetDomain(1, -4, 4);
    const Value srf = Value::geometry(brepOfSurface(ps));
    struct Case {
        const char* kind;
        std::vector<std::pair<const char*, Data>> in;
        const char* output;
        size_t least;
    };
    const std::vector<Case> cases = {
        {"mesh.butterfly", {{"Mesh", {plane}}}, "Mesh", 1},
        {"mesh.crystallise", {{"Mesh", {ball}}, {"Height", {Value::number(0.5)}}}, "Mesh", 1},
        {"mesh.facet", {{"Mesh", {ball}}, {"Size", {Value::number(1)}}}, "Mesh", 1},
        {"mesh.hair", {{"Mesh", {ball}}, {"Count", {Value::integer(50)}}, {"Thickness", {Value::number(0.05)}}}, "Curves", 50},
        {"mesh.pores", {{"Mesh", {plane}}, {"Radius", {Value::number(0.2)}}, {"Spacing", {Value::number(0.6)}}}, "Mesh", 1},
        {"mesh.weave", {{"Mesh", {plane}}}, "Strands", 8},
        {"mesh.weave", {{"Mesh", {plane}}, {"Style", {Value::text("Chain")}}}, "Strands", 16 + 24},
        {"mesh.weave", {{"Mesh", {plane}}, {"Style", {Value::text("Thatch")}}, {"Straws", {Value::integer(3)}}}, "Strands", 48},
        {"mesh.unfold", {{"Mesh", {ball}}}, "Cuts", 2},
        {"mesh.planarize", {{"Mesh", {plane}}}, "Mesh", 1},
        {"mesh.lattice_between", {{"Mesh A", {plane}}, {"Mesh B", {ball}}, {"Radius", {Value::number(0.05)}}}, "Struts", 40},
        {"mesh.shortest_path", {{"Mesh", {plane}}, {"Start", {Value::point(ON_3dPoint(-2, -2, 0))}}, {"End", {Value::point(ON_3dPoint(2, 1, 0))}}}, "Path", 1},
        {"mesh.geodesic_rays", {{"Mesh", {ball}}, {"Points", {Value::point(ON_3dPoint(3, 0, 0)), Value::point(ON_3dPoint(0, 3, 0))}}, {"Directions", {Value::vector(ON_3dVector(0, 0, 1))}}, {"Length", {Value::number(4)}}}, "Curves", 2},
        {"struct.reciprocal", {{"Mesh", {plane}}}, "Members", 1},
        {"struct.chebyshev", {{"Surface", {srf}}, {"Count", {Value::integer(5)}}}, "Members", 1},
        {"struct.stress_lines", {{"Surface", {srf}}, {"Resolution", {Value::integer(24)}}}, "Members", 1},
    };
    for (const Case& c : cases) {
        Graph g;
        Evaluator ev(g);
        const NodeId n = g.add(c.kind);
        CHECK(n != 0);
        if (!n) continue;
        for (const auto& [port, d] : c.in) g.setValue(n, port, d);
        ev.runAll(ctx);
        const NodeState* s = g.state(n);
        const NodeKind* k = g.kindOf(n);
        const int o = k ? k->outputIndex(c.output) : -1;
        const size_t got = s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)].size() : 0;
        if (!s || !s->error.empty() || got < c.least)
            std::printf("  %s: %s (%zu %s)\n", c.kind, s ? s->error.c_str() : "no state", got, c.output);
        CHECK(s && s->error.empty() && got >= c.least);
        CHECK(!kindDescription(c.kind).empty());
    }
    // Unfold's cuts go on to Lay Out Flat.
    {
        Graph g;
        Evaluator ev(g);
        const NodeId u = g.add("mesh.unfold"), l = g.add("flat.layout");
        g.setValue(u, "Mesh", {ball});
        CHECK(g.connect(u, "Cuts", l, "Pieces"));
        ev.runAll(ctx);
        const NodeState* s = g.state(l);
        CHECK(s && s->error.empty() && s->outputs[0].size() == g.state(u)->outputs[1].size());
        const std::string rep = g.state(u)->outputs[8].empty() ? "" : *g.state(u)->outputs[8][0].asText();
        std::printf("  unfold report: %s\n", rep.c_str());
    }
    // Unfold's cuts (each piece's outline, tabs included) go on to Make Ready, Process Cut (66S): nested on sheets.
    {
        Graph g;
        Evaluator ev(g);
        const NodeId u = g.add("mesh.unfold"), r = g.add("make.ready");
        g.setValue(u, "Mesh", {ball});
        g.setValue(r, "Process", {Value::text("Cut")});
        CHECK(g.connect(u, "Cuts", r, "Geometry"));
        ev.runAll(ctx);
        const NodeState* s = g.state(r);
        if (s && !s->error.empty()) std::printf("  make ready: %s\n", s->error.c_str());
        const std::string mr = s && !s->outputs[2].empty() ? *s->outputs[2][0].asText() : "";
        const size_t at = mr.find("Cut: ");
        std::printf("  make ready: %s\n", at == std::string::npos ? mr.substr(0, 300).c_str() : mr.substr(at, 160).c_str());
        CHECK(s && s->error.empty() && at != std::string::npos && mr.compare(at, 7, "Cut: 0 ") != 0);
    }
    // Errors say what is wrong.
    {
        Graph g;
        Evaluator ev(g);
        const NodeId n = g.add("mesh.weave");
        g.setValue(n, "Mesh", {plane});
        g.setValue(n, "Style", {Value::text("Knit")});
        ev.runAll(ctx);
        CHECK(g.state(n)->error.find("Continuous, Chain or Thatch") != std::string::npos);
    }
}
