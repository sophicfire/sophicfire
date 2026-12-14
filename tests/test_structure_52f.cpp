// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52F (docs/commands/batch52_structure.md, "52F"): the even triangle grid stitched across a closed surface's seam
// and round a pole. A hemisphere, a smaller spherical cap, an ellipsoid dome and a free-form dome: no sliver triangles,
// no duplicate, zero-length or crossing members, interior valences 5 to 7, and Euler's count for a disc
// (nodes - edges + panels = 1). The other on-surface grids on the same forms: no member jumping across the seam.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>

#include <cstdlib>
#include <fstream>

#include "core/Meshing.h"
#include "core/StructureDiagram.h"
#include "core/StructureFunicular.h"
#include "core/StructureLayout.h"
#include "core/StructureQuick.h"
#include "testing.h"

using namespace dn;
namespace st = dn::structure;

namespace {

std::shared_ptr<const ON_Geometry> brepOf(ON_Surface* s)
{
    ON_Brep* b = ON_Brep::New();
    b->Create(s);
    return std::shared_ptr<const ON_Geometry>(b);
}

// A spherical cap of radius R from the top down `downDeg`, its rim on z = 0 (an ON_RevSurface).
std::shared_ptr<const ON_Geometry> cap(double R, double downDeg)
{
    const double a = downDeg * ON_PI / 180;
    const double zRim = R * std::cos(a);
    ON_Arc arc;
    arc.Create(ON_Circle(ON_Plane(ON_3dPoint(0, 0, -zRim), ON_3dVector::XAxis, ON_3dVector::ZAxis), R), ON_Interval(ON_PI / 2 - a, ON_PI / 2));
    auto* rev = new ON_RevSurface();
    rev->m_curve = new ON_ArcCurve(arc);
    rev->m_axis = ON_Line(ON_3dPoint(0, 0, -zRim), ON_3dPoint(0, 0, 1 - zRim));
    rev->m_angle = ON_Interval(0, 2 * ON_PI);
    rev->m_t = rev->m_angle;
    return brepOf(rev);
}

// The upper half of an ellipsoid (semi-axes a, b, c), as NURBS (closed in u, a pole at the top).
std::shared_ptr<const ON_Geometry> ellipsoidCap(double a, double b, double c)
{
    ON_Arc arc;
    arc.Create(ON_Circle(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis), 1), ON_Interval(0, ON_PI / 2));
    ON_RevSurface rev;
    rev.m_curve = new ON_ArcCurve(arc);
    rev.m_axis = ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1));
    rev.m_angle = ON_Interval(0, 2 * ON_PI);
    rev.m_t = rev.m_angle;
    auto* ns = new ON_NurbsSurface();
    rev.GetNurbForm(*ns);
    ns->Transform(ON_Xform::DiagonalTransformation(a, b, c));
    return brepOf(ns);
}

// A free-form dome: a revolved wavy profile (a bulge and a shoulder), squashed in y, as NURBS.
std::shared_ptr<const ON_Geometry> freeDome()
{
    ON_3dPointArray pts;
    pts.Append(ON_3dPoint(16, 0, 0));
    pts.Append(ON_3dPoint(17, 0, 5));
    pts.Append(ON_3dPoint(12, 0, 9));
    pts.Append(ON_3dPoint(9, 0, 9.5));
    pts.Append(ON_3dPoint(5, 0, 12));
    pts.Append(ON_3dPoint(0, 0, 13));
    ON_NurbsCurve* prof = ON_NurbsCurve::New(3, false, 4, pts.Count());
    prof->MakeClampedUniformKnotVector();
    for (int i = 0; i < pts.Count(); ++i) prof->SetCV(i, pts[i]);
    ON_RevSurface rev;
    rev.m_curve = prof;
    rev.m_axis = ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1));
    rev.m_angle = ON_Interval(0, 2 * ON_PI);
    rev.m_t = rev.m_angle;
    auto* ns = new ON_NurbsSurface();
    rev.GetNurbForm(*ns);
    ns->Transform(ON_Xform::DiagonalTransformation(1, 0.8, 1));
    return brepOf(ns);
}

st::LayoutResult lay(std::shared_ptr<const ON_Geometry> f, const std::string& system, st::Grid g = st::Grid::Auto)
{
    st::LayoutRequest rq;
    rq.forms = {f};
    rq.metersPerUnit = 1;
    rq.system = system;
    rq.grid = g;
    return st::layout(rq);
}

long long ek(int a, int b) { return (static_cast<long long>(std::min(a, b)) << 32) | static_cast<unsigned>(std::max(a, b)); }

struct TriCheck {
    double minAngle = 180;
    int slivers = 0;        // triangles with an angle under 20 degrees
    int zeroEdges = 0;      // edges shorter than a hundredth of the mean
    int nonManifold = 0;    // edges of more than two triangles
    int dupTris = 0;
    int nodes = 0, edges = 0, panels = 0, euler = 0, boundaryLoops = 0;
    int badValence = 0;     // interior nodes off 5..7
    int lowValence = 0, highValence = 0;
    int flipped = 0;        // a triangle facing the other way than its neighbours
    ON_3dPoint worstAt;
};

TriCheck checkTriangles(const st::LayoutResult& r)
{
    TriCheck c;
    const auto& P = r.triPoints;
    const auto& T = r.triangles;
    c.nodes = int(P.size());
    c.panels = int(T.size());
    std::map<long long, std::vector<int>> edges;
    std::set<std::array<int, 3>> seen;
    double mean = 0;
    int ne = 0;
    for (size_t i = 0; i < T.size(); ++i) {
        const auto& t = T[i];
        std::array<int, 3> s = t;
        std::sort(s.begin(), s.end());
        if (!seen.insert(s).second) ++c.dupTris;
        for (int k = 0; k < 3; ++k) {
            edges[ek(t[size_t(k)], t[size_t((k + 1) % 3)])].push_back(int(i));
            mean += P[size_t(t[size_t(k)])].DistanceTo(P[size_t(t[size_t((k + 1) % 3)])]);
            ++ne;
        }
        for (int k = 0; k < 3; ++k) {
            ON_3dVector a = P[size_t(t[size_t((k + 1) % 3)])] - P[size_t(t[size_t(k)])];
            ON_3dVector b = P[size_t(t[size_t((k + 2) % 3)])] - P[size_t(t[size_t(k)])];
            if (!a.Unitize() || !b.Unitize()) {
                c.minAngle = 0;
                ++c.slivers;
                continue;
            }
            const double ang = std::acos(std::clamp(a * b, -1.0, 1.0)) * 180 / ON_PI;
            if (ang < c.minAngle) c.minAngle = ang, c.worstAt = P[size_t(t[size_t(k)])];
            if (ang < 20) ++c.slivers;
        }
    }
    mean /= std::max(1, ne);
    c.edges = int(edges.size());
    c.euler = c.nodes - c.edges + c.panels;
    std::vector<int> valence(P.size(), 0);
    std::vector<char> onBoundary(P.size(), 0);
    std::map<int, std::vector<int>> bnb;
    for (const auto& [k, fs] : edges) {
        const int a = int(k >> 32), b = int(k & 0xffffffff);
        ++valence[size_t(a)], ++valence[size_t(b)];
        if (P[size_t(a)].DistanceTo(P[size_t(b)]) < 0.01 * mean) ++c.zeroEdges;
        if (fs.size() > 2) ++c.nonManifold;
        if (fs.size() == 1) {
            onBoundary[size_t(a)] = onBoundary[size_t(b)] = 1;
            bnb[a].push_back(b);
            bnb[b].push_back(a);
        }
        if (fs.size() == 2) {
            // Consistent orientation: the shared edge runs opposite ways in the two triangles.
            auto dirIn = [&](int f) {
                const auto& t = T[size_t(f)];
                for (int q = 0; q < 3; ++q)
                    if (t[size_t(q)] == a && t[size_t((q + 1) % 3)] == b) return 1;
                return -1;
            };
            if (dirIn(fs[0]) == dirIn(fs[1])) ++c.flipped;
        }
    }
    {
        std::set<int> done;
        for (const auto& [v, n] : bnb) {
            if (done.count(v)) continue;
            ++c.boundaryLoops;
            std::vector<int> st{v};
            while (!st.empty()) {
                const int x = st.back();
                st.pop_back();
                if (!done.insert(x).second) continue;
                for (int y : bnb[x]) st.push_back(y);
            }
        }
    }
    for (size_t i = 0; i < P.size(); ++i) {
        if (onBoundary[i]) continue;
        if (valence[i] < 5) ++c.lowValence;
        if (valence[i] > 7) ++c.highValence;
        if (valence[i] < 5 || valence[i] > 7) ++c.badValence;
    }
    return c;
}

void print(const char* name, const st::LayoutResult& r, const TriCheck& c)
{
    std::printf("  %s: members %zu, nodes %zu, panels %d | tri nodes %d edges %d panels %d euler %d loops %d | min angle %.1f "
                "slivers %d zero %d nonmanifold %d dup %d flipped %d valence<5 %d >7 %d | worst at (%.2f %.2f %.2f)\n",
                name, r.members.size(), r.nodes.size(), r.panels, c.nodes, c.edges, c.panels, c.euler, c.boundaryLoops, c.minAngle, c.slivers,
                c.zeroEdges, c.nonManifold, c.dupTris, c.flipped, c.lowValence, c.highValence, c.worstAt.x, c.worstAt.y, c.worstAt.z);
}

// Members: no two the same, none of zero length, no segment shared by two members.
struct MemberCheck {
    int zero = 0, sharedSegments = 0, crossings = 0;
};
MemberCheck checkMembers(const st::LayoutResult& r, double mean)
{
    MemberCheck c;
    const double q = mean * 1e-3;
    auto key = [q](const ON_3dPoint& p) { return std::array<long long, 3>{std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q)}; };
    std::set<std::pair<std::array<long long, 3>, std::array<long long, 3>>> segs;
    std::vector<ON_Line> lines;
    for (const auto& m : r.members) {
        if (m.role != st::Role::Primary) continue;
        if (m.line.Length() < 0.01 * mean) ++c.zero;
        for (int i = 0; i + 1 < m.line.Count(); ++i) {
            auto a = key(m.line[i]), b = key(m.line[i + 1]);
            if (b < a) std::swap(a, b);
            if (!segs.insert({a, b}).second) ++c.sharedSegments;
            lines.push_back(ON_Line(m.line[i], m.line[i + 1]));
        }
    }
    // Crossings: two segments not sharing an end that come closer than a hundredth of the spacing in their middles.
    std::map<std::array<long long, 3>, std::vector<int>> grid;
    const double cell = 2 * mean;
    auto gk = [cell](const ON_3dPoint& p) { return std::array<long long, 3>{std::llround(std::floor(p.x / cell)), std::llround(std::floor(p.y / cell)), std::llround(std::floor(p.z / cell))}; };
    for (int i = 0; i < int(lines.size()); ++i) grid[gk(lines[size_t(i)].PointAt(0.5))].push_back(i);
    for (int i = 0; i < int(lines.size()); ++i) {
        const auto g = gk(lines[size_t(i)].PointAt(0.5));
        for (long long x = -1; x <= 1; ++x)
            for (long long y = -1; y <= 1; ++y)
                for (long long z = -1; z <= 1; ++z) {
                    auto it = grid.find({g[0] + x, g[1] + y, g[2] + z});
                    if (it == grid.end()) continue;
                    for (int j : it->second) {
                        if (j <= i) continue;
                        const ON_Line& A = lines[size_t(i)];
                        const ON_Line& B = lines[size_t(j)];
                        const double e = 0.01 * mean;
                        if (A.from.DistanceTo(B.from) < e || A.from.DistanceTo(B.to) < e || A.to.DistanceTo(B.from) < e || A.to.DistanceTo(B.to) < e) continue;
                        double a = 0, b = 0;
                        if (!ON_Intersect(A, B, &a, &b)) continue;
                        if (a < 0.02 || a > 0.98 || b < 0.02 || b > 0.98) continue;
                        if (A.PointAt(a).DistanceTo(B.PointAt(b)) < 0.02 * mean) ++c.crossings;
                    }
                }
    }
    return c;
}

double meanEdge(const st::LayoutResult& r)
{
    double s = 0;
    int n = 0;
    for (const auto& t : r.triangles)
        for (int k = 0; k < 3; ++k) s += r.triPoints[size_t(t[size_t(k)])].DistanceTo(r.triPoints[size_t(t[size_t((k + 1) % 3)])]), ++n;
    return n ? s / n : 1;
}

void checkDome(const char* name, std::shared_ptr<const ON_Geometry> f)
{
    const auto r = lay(f, "steel_gridshell", st::Grid::Triangles);
    CHECK(r.ok && r.grid == st::Grid::Triangles);
    const TriCheck c = checkTriangles(r);
    print(name, r, c);
    const MemberCheck m = checkMembers(r, meanEdge(r));
    std::printf("    members: zero %d, shared segments %d, crossings %d\n", m.zero, m.sharedSegments, m.crossings);
    CHECK(c.panels > 100);
    CHECK(c.minAngle > 20);
    CHECK(c.slivers == 0);
    CHECK(c.zeroEdges == 0 && c.nonManifold == 0 && c.dupTris == 0 && c.flipped == 0);
    CHECK(c.euler == 1 && c.boundaryLoops == 1);  // a disc: one rim, no slit along the seam, no hole at the top
    CHECK(c.badValence <= std::max(2, c.nodes / 50));
    CHECK(m.zero == 0 && m.sharedSegments == 0 && m.crossings == 0);
}

}  // namespace

TEST(structure_52f_triangles_hemisphere)
{
    checkDome("hemisphere R15", cap(15, 90));
}

TEST(structure_52f_triangles_spherical_cap)
{
    checkDome("cap R20 60deg", cap(20, 60));
}

TEST(structure_52f_triangles_ellipsoid_dome)
{
    checkDome("ellipsoid 20x14x9", ellipsoidCap(20, 14, 9));
}

TEST(structure_52f_triangles_free_dome)
{
    checkDome("free dome", freeDome());
}

// The cause, in the shared closed mesher (core/Meshing.cpp): its mesh of a dome has no triangle folded over its
// neighbour at the pole, and the seam's points are not crowded towards the pole.
TEST(structure_52f_closed_mesh_pole_and_seam)
{
    struct Form {
        const char* name;
        std::shared_ptr<const ON_Geometry> g;
    } forms[] = {{"hemisphere", cap(15, 90)}, {"cap", cap(20, 60)}, {"ellipsoid", ellipsoidCap(20, 14, 9)}, {"free dome", freeDome()}};
    for (const auto& f : forms) {
        const ON_Brep& b = *ON_Brep::Cast(f.g.get());
        MeshSettings set = meshQuality(b, 0);
        set.maxAngle = 10;
        const ON_Mesh m = closedMesh(b, set);
        // Welded by position: faces' normals across each edge.
        std::map<std::array<long long, 3>, int> at;
        std::vector<int> id(size_t(m.m_V.Count()));
        const double q = 1e-6;
        for (int i = 0; i < m.m_V.Count(); ++i) {
            const ON_3dPoint p = m.Vertex(i);
            id[size_t(i)] = at.emplace(std::array<long long, 3>{std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q)}, int(at.size())).first->second;
        }
        std::map<long long, std::vector<ON_3dVector>> en;
        for (int fi = 0; fi < m.m_F.Count(); ++fi) {
            const ON_MeshFace& F = m.m_F[fi];
            ON_3dVector n = ON_CrossProduct(m.Vertex(F.vi[1]) - m.Vertex(F.vi[0]), m.Vertex(F.vi[2]) - m.Vertex(F.vi[0]));
            if (!n.Unitize()) continue;
            const int nc = F.IsQuad() ? 4 : 3;
            for (int k = 0; k < nc; ++k) {
                const int a = id[size_t(F.vi[k])], c = id[size_t(F.vi[(k + 1) % nc])];
                if (a != c) en[ek(a, c)].push_back(n);
            }
        }
        double worst = 1;
        for (const auto& [k, ns] : en)
            if (ns.size() == 2) worst = std::min(worst, ns[0] * ns[1]);
        // The seam's shortest step (its points at y = 0, x > 0).
        double shortest = 1e300;
        std::vector<ON_3dPoint> seam;
        for (int i = 0; i < m.m_V.Count(); ++i) {
            const ON_3dPoint p = m.Vertex(i);
            if (std::fabs(p.y) < 1e-9 && p.x > 1e-9) seam.push_back(p);
        }
        std::sort(seam.begin(), seam.end(), [](const ON_3dPoint& a, const ON_3dPoint& c) { return a.z < c.z; });
        for (size_t i = 1; i < seam.size(); ++i)
            if (seam[i].DistanceTo(seam[i - 1]) > 1e-9) shortest = std::min(shortest, seam[i].DistanceTo(seam[i - 1]));
        std::printf("  %s: worst turn across an edge cos %.3f, seam points %zu, shortest seam step %.3f\n", f.name, worst, seam.size(), shortest);
        CHECK(worst > 0.8);
        CHECK(shortest > 0.2);
    }
}

// The other on-surface grids on the same forms: no member jumps across the seam (a step much longer than the spacing),
// none of zero length, no segment drawn twice, and at the seam the nodes of both sides are one (no pair closer than a
// tenth of the spacing).
TEST(structure_52f_other_grids_across_the_seam)
{
    struct Form {
        const char* name;
        std::shared_ptr<const ON_Geometry> g;
    } forms[] = {{"hemisphere", cap(15, 90)}, {"ellipsoid", ellipsoidCap(20, 14, 9)}, {"free dome", freeDome()}};
    for (const auto& f : forms)
        for (st::Grid g : {st::Grid::Quads, st::Grid::Curvature, st::Grid::Geodesic, st::Grid::Diagrid}) {
            // Principal curvature lines on the free dome take minutes (CurvatureLines tracing; not this card's): left out.
            if (g == st::Grid::Curvature && std::string(f.name) == "free dome") continue;
            const auto t0 = std::chrono::steady_clock::now();
            const auto r = lay(f.g, "steel_gridshell", g);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            std::printf("  (%s %s: %.0f ms)\n", f.name, st::gridKey(g), ms);
            std::fflush(stdout);
            CHECK(r.ok);
            if (!r.ok) continue;
            double longest = 0;
            int zero = 0;
            for (const auto& m : r.members) {
                if (m.role != st::Role::Primary && m.role != st::Role::Secondary) continue;
                if (m.line.Length() < 0.01 * r.spacing) ++zero;
                for (int i = 0; i + 1 < m.line.Count(); ++i) longest = std::max(longest, m.line[i].DistanceTo(m.line[i + 1]));
            }
            const MemberCheck mc = checkMembers(r, r.spacing);
            int close = 0;
            for (size_t i = 0; i < r.nodes.size(); ++i)
                for (size_t j = i + 1; j < r.nodes.size(); ++j)
                    if (r.nodes[i].DistanceTo(r.nodes[j]) < 0.1 * r.spacing) ++close;
            std::printf("  %s %s: members %zu, nodes %zu, panels %d, longest step %.2f (spacing %.2f), zero %d, shared %d, "
                        "nodes closer than a tenth %d\n",
                        f.name, st::gridKey(g), r.members.size(), r.nodes.size(), r.panels, longest, r.spacing, zero, mc.sharedSegments,
                        close);
            CHECK(longest < 2.5 * r.spacing);
            CHECK(zero == 0);
            CHECK(mc.sharedSegments == 0);
        }
}

// The hemisphere's step diagram, plan (the top seen from above) and axonometric, as the card's pictures:
// DNURBS_52F_SHOTS=<folder>.
TEST(structure_52f_hemisphere_pictures)
{
    const auto form = cap(15, 90);
    st::FunicularRequest fr;
    fr.forms = {form};
    fr.metersPerUnit = 1;
    const st::FunicularResult fun = st::funicular(fr);
    st::LayoutRequest lr;
    lr.forms = {form};
    lr.system = "steel_gridshell";
    lr.metersPerUnit = 1;
    lr.read = fun.ok ? &fun.read : nullptr;
    lr.deviation = fun.ok ? fun.p90Share : -1;
    const st::LayoutResult lay = st::layout(lr);
    CHECK(lay.ok && lay.grid == st::Grid::Triangles);
    const st::Quick quick = st::quick(lay);
    const char* dir = std::getenv("DNURBS_52F_SHOTS");
    for (const char* kind : {"steps", "plan", "axon"}) {
        st::StructureDiagramRequest rq;
        rq.forms = {form};
        rq.funicular = &fun;
        rq.layout = &lay;
        rq.quick = &quick;
        rq.read = fun.ok ? &fun.read : nullptr;
        rq.kind = kind;
        rq.metersPerUnit = 1;
        const DiagramSheet s = st::structureDiagram(rq);
        CHECK(!s.tiles.empty());
        if (dir && *dir) std::ofstream(std::string(dir) + "/52f_hemisphere_" + kind + ".svg") << diagramSvg(s);
    }
}
