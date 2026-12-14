// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72D (docs/commands/batch72_node_ecosystem.md, 72D 物理目标库): each new goal alone against its analytic target,
// a hanging chain against the catenary, goals together with their residuals, the run limits, grabbing, the uses
// (membrane, planar facade panels with batch 59's Planarize, a developable strip, a folded plate) and the nodes.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>

#include "core/Document.h"
#include "core/FlowForms.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Physics.h"
#include "core/nodes/PhysicsGoals.h"
#include "testing.h"
#include "timing.h"

using namespace dn::nodes;
namespace ph = dn::nodes::physics;

namespace {

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

// A grid of quads, nx × ny faces over sx × sy centred on the origin, z = f(x, y).
std::shared_ptr<ON_Mesh> grid(int nx, int ny, double sx, double sy, const std::function<double(double, double)>& f)
{
    auto m = std::make_shared<ON_Mesh>();
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) {
            const double x = -sx / 2 + sx * i / nx, y = -sy / 2 + sy * j / ny;
            m->SetVertex(j * (nx + 1) + i, ON_3dPoint(x, y, f(x, y)));
        }
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int a = j * (nx + 1) + i;
            m->SetQuad(j * nx + i, a, a + 1, a + nx + 2, a + nx + 1);
        }
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
}

std::vector<ON_3dPoint> verticesOf(const ON_Mesh& m)
{
    std::vector<ON_3dPoint> v;
    for (int i = 0; i < m.m_V.Count(); ++i) v.push_back(m.Vertex(i));
    return v;
}

// The solver's mesh back (the first shape that is a mesh).
std::shared_ptr<ON_Mesh> solvedMesh(const ph::Solver& s)
{
    for (const auto& g : s.shapes())
        if (auto m = std::dynamic_pointer_cast<ON_Mesh>(g)) return m;
    return nullptr;
}

ph::RunReport solve(ph::Solver& s, std::vector<ph::GoalPtr> goals, long long steps = 20000, double momentum = 0.9)
{
    ph::Settings st;
    st.momentum = momentum;
    st.threshold = 1e-9;
    s.setup(std::move(goals), st);
    ph::RunLimit l;
    l.steps = steps;
    return s.solve(l);
}

double worstOf(const std::vector<double>& v)
{
    double w = 0;
    for (double x : v) w = std::max(w, std::fabs(x));
    return w;
}

double curvature3(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector e1 = b - a, e2 = c - b;
    return 2 * ON_CrossProduct(e1, e2).Length() / (e1.Length() * e2.Length() * (c - a).Length());
}

double secondsSince(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(); }

}  // namespace

TEST(goals_72d_1_lengths_angles_shapes)
{
    // Length Snap: 2.3 snaps to 2 of {1, 2, 3}.
    {
        ph::Solver s;
        solve(s, {ph::lengthSnap(ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(2.3, 0, 0)), {1, 2, 3}, 1)});
        CHECK(near(s.positions()[0].DistanceTo(s.positions()[1]), 2, 1e-6));
        CHECK(s.worstResidual() < 1e-6);
    }
    // Angle Clamp: 10° opens to 30, 90° closes to 60, 45° stays.
    for (const auto& [deg, want] : {std::pair{10.0, 30.0}, std::pair{90.0, 60.0}, std::pair{45.0, 45.0}}) {
        ph::Solver s;
        const double r = deg * ON_PI / 180;
        solve(s, {ph::angleClamp(ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)), ON_Line(ON_3dPoint(0, 2, 0), ON_3dPoint(std::cos(r), 2 + std::sin(r), 0)),
                                 30 * ON_PI / 180, 60 * ON_PI / 180, 1)});
        ON_3dVector a = s.positions()[1] - s.positions()[0], b = s.positions()[3] - s.positions()[2];
        a.Unitize(), b.Unitize();
        const double got = std::acos(a * b) * 180 / ON_PI;
        if (!near(got, want, 1e-3)) std::printf("  angle clamp %g -> %g (want %g)\n", deg, got, want);
        CHECK(near(got, want, 1e-3));
    }
    // G2: a polyline on a circle of radius 2 meets one on a circle of radius 1; the far ends held: the curvature either
    // side of the joint comes out the same, the tangent continuous.
    {
        std::vector<ON_3dPoint> a, b;
        for (int i = 0; i < 5; ++i) a.push_back(ON_3dPoint(2 * std::sin(-0.4 + 0.1 * i), 2 - 2 * std::cos(-0.4 + 0.1 * i), 0));
        for (int i = 0; i < 5; ++i) b.push_back(ON_3dPoint(std::sin(0.2 * i), 1 - std::cos(0.2 * i), 0));
        b[0] = a.back();
        std::vector<ph::GoalPtr> goals = ph::g2({a[2], a[3], a[4], b[1], b[2]}, 0, 1);
        CHECK(goals.size() == 3);
        for (size_t i = 0; i + 1 < a.size(); ++i) goals.push_back(ph::length(ON_Line(a[i], a[i + 1]), -1, -1, -1, 1));
        for (size_t i = 0; i + 1 < b.size(); ++i) goals.push_back(ph::length(ON_Line(b[i], b[i + 1]), -1, -1, -1, 1));
        goals.push_back(ph::anchor(a[0], a[0], 1, true));
        goals.push_back(ph::anchor(a[1], a[1], 1, true));
        goals.push_back(ph::anchor(b[4], b[4], 1, true));
        ph::Solver s;
        const ph::RunReport r = solve(s, goals, 200000);
        auto at = [&](const ON_3dPoint& p) {
            for (size_t i = 0; i < s.starts().size(); ++i)
                if (s.starts()[i].DistanceTo(p) < 1e-9) return s.positions()[i];
            return ON_3dPoint::UnsetPoint;
        };
        const double ka = curvature3(at(a[2]), at(a[3]), at(a[4])), kb = curvature3(at(b[0]), at(b[1]), at(b[2]));
        ON_3dVector t1 = at(a[4]) - at(a[3]), t2 = at(b[1]) - at(b[0]);
        t1.Unitize(), t2.Unitize();
        std::printf("  G2: before 0.5 | 1.0, after %.6f | %.6f, tangent turn %.2e rad, %lld iterations (%s)\n", ka, kb, std::acos(std::min(1.0, t1 * t2)),
                    r.iterations, r.stoppedBy.c_str());
        CHECK(near(ka, kb, 1e-3 * std::max(ka, kb)));
        CHECK(std::acos(std::min(1.0, t1 * t2)) < 1e-3);
    }
    // Align Faces: a square in z = 0 and one tilted 30° come out parallel.
    {
        const std::vector<ON_3dPoint> sa = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0)};
        std::vector<ON_3dPoint> sb;
        for (const ON_3dPoint& p : sa) sb.push_back(ON_3dPoint(p.x + 3, p.y, 2 + p.x * std::tan(ON_PI / 6)));
        ph::Solver s;
        solve(s, {ph::alignFaces(sa, sb, 1)});
        const ON_Plane pa = ph::fitPlane(s.positions().data(), 4), pb = ph::fitPlane(s.positions().data() + 4, 4);
        CHECK(ON_CrossProduct(pa.zaxis, pb.zaxis).Length() < 1e-6);
        CHECK(s.worstResidual() < 1e-6);
    }
    // Concentric: circles of radius 2 round the origin and 3 round (1, 0.5) end with one centre, still radius 2 and 3.
    {
        std::vector<std::vector<ON_3dPoint>> sets(2);
        for (int i = 0; i < 12; ++i) {
            const double t = 2 * ON_PI * i / 12;
            sets[0].push_back(ON_3dPoint(2 * std::cos(t), 2 * std::sin(t), 0));
            sets[1].push_back(ON_3dPoint(1 + 3 * std::cos(t), 0.5 + 3 * std::sin(t), 0));
        }
        ph::Solver s;
        solve(s, {ph::concentric(sets, 1)});
        ON_3dPoint c0(0, 0, 0), c1(0, 0, 0);
        for (int i = 0; i < 12; ++i) c0 += s.positions()[size_t(i)] / 12, c1 += s.positions()[size_t(12 + i)] / 12;
        std::printf("  concentric: centres (%g %g %g) (%g %g %g), radii %g %g\n", c0.x, c0.y, c0.z, c1.x, c1.y, c1.z, s.positions()[0].DistanceTo(c0), s.positions()[12].DistanceTo(c1));
        CHECK(c0.DistanceTo(c1) < 1e-6);
        CHECK(near(s.positions()[0].DistanceTo(c0), 2, 1e-6) && near(s.positions()[12].DistanceTo(c1), 3, 1e-6));
    }
    // Rigid Body: a tetrahedron one corner of which is pulled 1 along X: it moves (and turns) as a whole.
    {
        const std::vector<ON_3dPoint> t = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(0, 1, 0), ON_3dPoint(0, 0, 1)};
        ph::Solver s;
        solve(s, {ph::rigid(t, 100), ph::anchor(t[3], t[3] + ON_3dVector(1, 0, 0), 1, false)});
        for (int i = 0; i < 4; ++i)
            for (int j = i + 1; j < 4; ++j) CHECK(near(s.positions()[size_t(i)].DistanceTo(s.positions()[size_t(j)]), t[size_t(i)].DistanceTo(t[size_t(j)]), 1e-3));
        CHECK(s.positions()[3].x > 0.9);
    }
    // Polygon Area: a unit square grows to area 4 (and stays flat).
    {
        const std::vector<ON_3dPoint> sq = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0)};
        ph::Solver s;
        solve(s, {ph::polygonArea(sq, 4, 1)});
        CHECK(near(ph::polygonAreaOf(s.positions().data(), 4), 4, 1e-6));
    }
}

TEST(goals_72d_2_onto_and_collisions)
{
    // On Surface: a point onto a sphere of radius 2.
    {
        ON_Sphere sph(ON_3dPoint(0, 0, 0), 2);
        std::shared_ptr<const ON_Surface> srf(sph.RevSurfaceForm(true));
        ph::Solver s;
        solve(s, {ph::onSurface(ON_3dPoint(3, 1, 2), srf, 1, false)});
        CHECK(near(ON_3dVector(s.positions()[0]).Length(), 2, 1e-6));
    }
    // Snap to Points: the nearest target, and none beyond the radius.
    {
        ph::Solver s;
        solve(s, {ph::snapToPoints(ON_3dPoint(0.9, 0.1, 0), {ON_3dPoint(1, 0, 0), ON_3dPoint(5, 5, 0)}, 0, 1), ph::snapToPoints(ON_3dPoint(9, 9, 0), {ON_3dPoint(1, 0, 0)}, 2, 1)});
        CHECK(s.positions()[0].DistanceTo(ON_3dPoint(1, 0, 0)) < 1e-9);
        CHECK(s.positions()[1].DistanceTo(ON_3dPoint(9, 9, 0)) < 1e-12);
    }
    // Planar Collide: 20 points bunched near the origin, a little off the plane, end in z = 0 at least 2r apart.
    {
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i < 20; ++i) pts.push_back(ON_3dPoint(0.1 * std::cos(i * 2.4), 0.1 * std::sin(i * 2.4), 0.05 * (i % 3)));
        ph::Solver s;
        ph::Settings st;
        st.tolerance = 1e-6;
        s.setup({ph::collidePlanar(pts, 0.5, ON_Plane::World_xy, 1)}, st);
        ph::RunLimit l;
        l.steps = 50000;
        s.solve(l);
        double closest = 1e9, z = 0;
        for (size_t i = 0; i < 20; ++i) {
            z = std::max(z, std::fabs(s.positions()[i].z));
            for (size_t j = i + 1; j < 20; ++j) closest = std::min(closest, s.positions()[i].DistanceTo(s.positions()[j]));
        }
        std::printf("  planar collide: closest pair %.6f (want >= 1), off the plane %.1e\n", closest, z);
        CHECK(closest > 1 - 1e-4 && z < 1e-9);
    }
    // Curve Collide: points near a line are pushed out to radius 1.
    {
        auto line = std::make_shared<ON_LineCurve>(ON_3dPoint(-5, 0, 0), ON_3dPoint(5, 0, 0));
        ph::Solver s;
        solve(s, {ph::collideCurve({ON_3dPoint(0, 0.2, 0), ON_3dPoint(1, 0, 0.5), ON_3dPoint(2, 3, 0)}, line, 1, 1)});
        CHECK(near(std::hypot(s.positions()[0].y, s.positions()[0].z), 1, 1e-6));
        CHECK(near(std::hypot(s.positions()[1].y, s.positions()[1].z), 1, 1e-6));
        CHECK(s.positions()[2].DistanceTo(ON_3dPoint(2, 3, 0)) < 1e-12);
    }
    // Solid Collide: points inside a sphere, a box, a cylinder and a closed mesh end on the surface plus the margin.
    {
        const std::vector<ON_3dPoint> in = {ON_3dPoint(0.1, 0.2, 0.3), ON_3dPoint(-0.5, 0.1, 0), ON_3dPoint(0, 0, -0.9)};
        auto check = [&](ph::BodyPtr body, const char* what) {
            ph::Solver s;
            solve(s, {ph::collideBody(in, body, 0.1, 1)});
            double worst = 0;
            for (const ON_3dPoint& p : s.positions()) {
                ON_3dPoint c;
                ON_3dVector n;
                worst = std::max(worst, std::fabs(body->distance(p, c, n) - 0.1));
            }
            if (worst > 1e-6) std::printf("  %s: off by %g\n", what, worst);
            CHECK(worst < 1e-6);
        };
        check(ph::sphereBody(ON_3dPoint(0, 0, 0), 2), "sphere");
        check(ph::boxBody(ON_Plane::World_xy, ON_Interval(-1, 1), ON_Interval(-1, 1), ON_Interval(-1, 1)), "box");
        check(ph::cylinderBody(ON_3dPoint(0, 0, -1), ON_3dVector(0, 0, 2), 1), "cylinder");
        // A closed box mesh (six quads, normals out).
        auto box = std::make_shared<ON_Mesh>();
        for (int i = 0; i < 8; ++i) box->SetVertex(i, ON_3dPoint((i & 1) ? 1 : -1, (i & 2) ? 1 : -1, (i & 4) ? 1 : -1));
        const int q[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
        for (int f = 0; f < 6; ++f) box->SetQuad(f, q[f][0], q[f][1], q[f][2], q[f][3]);
        auto mb = ph::meshBody(box);
        ON_3dPoint c;
        ON_3dVector n;
        CHECK(mb->distance(ON_3dPoint(0, 0, 0), c, n) < 0 && mb->distance(ON_3dPoint(3, 0, 0), c, n) > 0);
        check(mb, "mesh");
    }
}

TEST(goals_72d_3_mesh_goals)
{
    // Planarize: a hyperbolic paraboloid's quads (twisted) come out flat; every quad's out-of-plane distance tiny.
    {
        auto m = grid(6, 6, 6, 6, [](double x, double y) { return 0.15 * x * y; });
        CHECK(worstOf(ph::facePlanarity(*m)) > 0.03);
        ph::Solver s;
        auto goals = ph::meshGoals("Planarize", m, 0, 1);
        const ph::RunReport r = solve(s, goals, 100000);
        const double worst = worstOf(ph::facePlanarity(*solvedMesh(s)));
        std::printf("  planarize: worst quad %.2e off its plane after %lld iterations (%s)\n", worst, r.iterations, r.stoppedBy.c_str());
        CHECK(worst < 1e-6);
    }
    // Developable: a dome (positive Gaussian curvature) whose angle defects go to zero.
    {
        auto m = grid(8, 8, 8, 8, [](double x, double y) { return -0.05 * (x * x + y * y); });
        CHECK(worstOf(ph::angleDefects(*m)) > 1e-3);
        ph::Solver s;
        auto goals = ph::meshDevelopable(m, 1);
        CHECK(goals.size() == 49);
        const auto t0 = std::chrono::steady_clock::now();
        const ph::RunReport r = solve(s, goals, 200000);
        const double worst = worstOf(ph::angleDefects(*solvedMesh(s)));
        std::printf("  developable: worst angle defect %.2e rad after %lld iterations (%s), %.3f s\n", worst, r.iterations, r.stoppedBy.c_str(), secondsSince(t0));
        CHECK(worst < 1e-5);
    }
    // Conical with Planarize: a perturbed grid; the alternate angle sums equal at every inner vertex, quads flat.
    {
        auto m = grid(6, 6, 6, 6, [](double x, double y) { return 0.04 * x * x + 0.02 * y * y + 0.03 * std::sin(1.3 * x + 0.7 * y); });
        CHECK(worstOf(ph::conicalDefects(*m)) > 1e-3);
        auto goals = ph::meshConical(m, 1);
        CHECK(goals.size() == 25);
        const auto flat = ph::meshGoals("Planarize", m, 0, 1);
        goals.insert(goals.end(), flat.begin(), flat.end());
        ph::Solver s;
        const ph::RunReport r = solve(s, goals, 200000);
        const auto got = solvedMesh(s);
        std::printf("  conical: worst defect %.2e rad, worst planarity %.2e after %lld iterations (%s)\n", worstOf(ph::conicalDefects(*got)),
                    worstOf(ph::facePlanarity(*got)), r.iterations, r.stoppedBy.c_str());
        CHECK(worstOf(ph::conicalDefects(*got)) < 1e-5 && worstOf(ph::facePlanarity(*got)) < 1e-5);
    }
    // Isothermal: a sheared grid's quads come out squares (diagonals equal and at right angles).
    {
        auto m = grid(4, 4, 4, 4, [](double, double) { return 0.0; });
        for (int i = 0; i < m->m_V.Count(); ++i) {
            const ON_3dPoint p = m->Vertex(i);
            m->SetVertex(i, ON_3dPoint(p.x + 0.4 * p.y, p.y * 0.8, 0));
        }
        ph::Solver s;
        solve(s, ph::meshIsothermal(m, 1), 100000);
        const auto got = solvedMesh(s);
        double worst = 0;
        for (int f = 0; f < got->m_F.Count(); ++f) {
            const ON_MeshFace& F = got->m_F[f];
            const ON_3dVector d1 = got->Vertex(F.vi[2]) - got->Vertex(F.vi[0]), d2 = got->Vertex(F.vi[3]) - got->Vertex(F.vi[1]);
            worst = std::max({worst, std::fabs(d1.Length() - d2.Length()) / d1.Length(), std::fabs(d1 * d2) / (d1.Length() * d2.Length())});
        }
        std::printf("  isothermal: worst square error %.2e\n", worst);
        CHECK(worst < 1e-5);
    }
    // No Fold: two triangles folded to 170° come back within the 120° limit; folded 60° they stay; and a tip pushed to
    // fold over by a load (the other triangle held, the tip's edges kept) stops on the limit.
    for (const auto& [deg, loaded] : {std::pair{170.0, false}, std::pair{60.0, false}, std::pair{100.0, true}}) {
        const double r = deg * ON_PI / 180;
        auto m = std::make_shared<ON_Mesh>();
        m->SetVertex(0, ON_3dPoint(0, 0, 0)), m->SetVertex(1, ON_3dPoint(0, 1, 0)), m->SetVertex(2, ON_3dPoint(1, 0.5, 0));
        m->SetVertex(3, ON_3dPoint(-std::cos(r), 0.5, std::sin(r)));
        m->SetTriangle(0, 0, 2, 1), m->SetTriangle(1, 0, 1, 3);
        ph::Solver s;
        auto goals = ph::meshNoFold(m, 120 * ON_PI / 180, 1);
        CHECK(goals.size() == 1);
        if (loaded) {
            for (int v = 0; v < 3; ++v) goals.push_back(ph::anchor(m->Vertex(v), m->Vertex(v), 1, true));
            goals.push_back(ph::length(ON_Line(m->Vertex(0), m->Vertex(3)), -1, -1, -1, 1));
            goals.push_back(ph::length(ON_Line(m->Vertex(1), m->Vertex(3)), -1, -1, -1, 1));
            goals.push_back(ph::load({m->Vertex(3)}, ON_3dVector(1e-4, 0, 0), 1));
        }
        solve(s, goals, 200000);
        const auto got = solvedMesh(s);
        // The fold is the angle between the face normals.
        ON_3dVector n1 = ON_CrossProduct(got->Vertex(2) - got->Vertex(0), got->Vertex(1) - got->Vertex(0));
        ON_3dVector n2 = ON_CrossProduct(got->Vertex(1) - got->Vertex(0), got->Vertex(3) - got->Vertex(0));
        n1.Unitize(), n2.Unitize();
        const double fold = std::acos(std::clamp(n1 * n2, -1.0, 1.0)) * 180 / ON_PI;
        std::printf("  no fold: %g -> %.4f (limit 120%s)\n", deg, fold, loaded ? ", loaded" : "");
        if (deg == 60) CHECK(near(fold, 60, 1e-9));
        else if (loaded) CHECK(near(fold, 120, 0.05));
        else CHECK(fold <= 120 + 1e-6);
    }
    // Mesh Hinges: a flat strip of two quads folds 90° on its middle edge (and -90° the other way).
    for (double deg : {90.0, -90.0}) {
        auto m = grid(2, 1, 2, 1, [](double, double) { return 0.0; });
        auto goals = ph::meshHinges(m, {ON_Line(ON_3dPoint(0, -0.5, 0), ON_3dPoint(0, 0.5, 0))}, {deg * ON_PI / 180}, 1, 1e-6);
        CHECK(goals.size() == 1);
        auto springs = ph::meshSprings(m, 1, 1);
        const auto flatq = ph::meshGoals("Planarize", m, 0, 1);
        goals.insert(goals.end(), flatq.begin(), flatq.end());
        goals.insert(goals.end(), springs.goals.begin(), springs.goals.end());
        ph::Solver s;
        solve(s, goals, 100000);
        CHECK(s.worstResidual() < 1e-5);
        const auto got = solvedMesh(s);
        const ON_3dPoint h[4] = {got->Vertex(1), got->Vertex(4), got->Vertex(5), got->Vertex(3)};
        const double fold = std::fabs(ph::dihedral(h)) * 180 / ON_PI;
        std::printf("  hinge %g: fold %g, residual %g\n", deg, fold, s.worstResidual());
        CHECK(near(fold, 90, 0.01));
    }
}

TEST(goals_72d_4_catenary)
{
    // A hanging chain of 60 links (each 0.25 long: 15 in all) between (-5, 0, 0) and (5, 0, 0), every joint loaded the
    // same. It is the catenary z = a cosh(x / a) - a cosh(5 / a) whose length over the span is the chain's.
    const int n = 60;
    const double link = 0.25;
    std::vector<ON_3dPoint> p;
    for (int i = 0; i <= n; ++i) p.push_back(ON_3dPoint(-5 + 10.0 * i / n, 0, 0));
    std::vector<ph::GoalPtr> goals;
    for (int i = 0; i < n; ++i) goals.push_back(ph::length(ON_Line(p[size_t(i)], p[size_t(i + 1)]), link, -1, -1, 1));
    std::vector<ON_3dPoint> inner(p.begin() + 1, p.end() - 1);
    goals.push_back(ph::load(inner, ON_3dVector(0, 0, -1e-4), 1));
    goals.push_back(ph::anchor(p.front(), p.front(), 1, true));
    goals.push_back(ph::anchor(p.back(), p.back(), 1, true));
    ph::Solver s;
    const auto t0 = std::chrono::steady_clock::now();
    const ph::RunReport r = solve(s, goals, 400000, 0.95);
    // The length it hangs at (the links stretch a little under the load).
    double len = 0;
    for (int i = 0; i < n; ++i) len += s.positions()[size_t(i)].DistanceTo(s.positions()[size_t(i + 1)]);
    // a from 2 a sinh(5 / a) = len, by bisection.
    double lo = 0.1, hi = 100;
    for (int k = 0; k < 200; ++k) {
        const double a = (lo + hi) / 2;
        (2 * a * std::sinh(5 / a) > len ? lo : hi) = a;
    }
    const double a = (lo + hi) / 2;
    const double sag = a * std::cosh(5 / a) - a;
    double worst = 0;
    for (const ON_3dPoint& q : s.positions()) worst = std::max(worst, std::fabs(q.z - (a * std::cosh(q.x / a) - a * std::cosh(5 / a))));
    std::printf("  catenary: length %.4f, a %.4f, sag %.4f, worst off %.2e (%.3f %% of the sag), %lld iterations (%s), %.3f s\n", len, a, sag, worst,
                100 * worst / sag, r.iterations, r.stoppedBy.c_str(), secondsSince(t0));
    CHECK(r.stoppedBy == "rest");
    CHECK(worst < 0.01 * sag);
}

TEST(goals_72d_5_combined_residuals_limits)
{
    // A membrane (form finding): a 10×10 net, springs of rest length 0, corners alternately high and low (a saddle),
    // plus Smooth, plus No Fold. It converges, and the residuals are reported per kind.
    auto m = grid(10, 10, 10, 10, [](double, double) { return 0.0; });
    auto springs = ph::meshSprings(m, 0, 1);
    std::vector<ph::GoalPtr> goals = springs.goals;
    for (const ON_3dPoint& c : springs.corners) goals.push_back(ph::anchor(c, c + ON_3dVector(0, 0, c.x * c.y > 0 ? 3 : -3), 1, true));
    auto smooth = ph::meshGoals("Smooth", m, 0, 0.1);
    goals.insert(goals.end(), smooth.begin(), smooth.end());
    auto nofold = ph::meshNoFold(m, 120 * ON_PI / 180, 1);
    goals.insert(goals.end(), nofold.begin(), nofold.end());
    ph::Solver s;
    const ph::RunReport r = solve(s, goals, 100000);
    const auto res = s.residuals();
    std::printf("  membrane: %lld iterations (%s);", r.iterations, r.stoppedBy.c_str());
    for (const ph::Residual& x : res) std::printf(" %s %d max %.2e;", x.kind.c_str(), x.goals, x.max);
    std::printf("\n");
    CHECK(r.stoppedBy == "rest");
    CHECK(res.size() == 4);
    CHECK(res[0].kind == "Length" && res[0].goals == 220 && res[1].kind == "Anchor" && res[1].max < 1e-9);
    CHECK(res[3].kind == "No Fold" && res[3].max < 1e-9);
    const auto got = solvedMesh(s);
    CHECK(got && got->BoundingBox().m_max.z > 2.9 && got->BoundingBox().m_min.z < -2.9);

    // A load is never "met": no residual for it.
    {
        ph::Solver t;
        solve(t, {ph::load({ON_3dPoint(0, 0, 0)}, ON_3dVector(0, 0, -1), 1), ph::length(ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)), -1, -1, -1, 1)}, 3);
        CHECK(t.residuals().size() == 1 && t.residuals()[0].kind == "Length");
    }
    // Limits: a step limit, a time limit and a stop say why they stopped; a pressure far too strong diverges.
    {
        ph::Solver t;
        ph::Settings st;
        st.threshold = 0;  // never at rest: only the limits stop it
        t.setup(goals, st);
        ph::RunLimit l;
        l.steps = 37;
        ph::RunReport rr = t.solve(l);
        CHECK(rr.iterations == 37 && rr.stoppedBy == "steps" && t.iterations() == 37);
        t.reset();
        l.steps = 100000000;
        l.seconds = 0.2;
        const auto t0 = std::chrono::steady_clock::now();
        rr = t.solve(l);
        const double took = secondsSince(t0);
        CHECK(rr.stoppedBy == "time" && took < testing::loadScaled(1.0));
        int asked = 0;
        l.seconds = 0;
        l.stop = [&] { return ++asked >= 5; };
        rr = t.solve(l);
        CHECK(rr.stoppedBy == "stop" && rr.iterations == 5 * 16);
    }
    {
        auto box = grid(2, 2, 2, 2, [](double, double) { return 0.0; });
        ph::Solver t;
        ph::RunLimit l;
        l.steps = 100000;
        t.setup(ph::meshGoals("Pressure", box, 1e6, 1), {});
        CHECK(t.solve(l).stoppedBy == "diverged");
    }
    // A ramp: the goal comes in over its first iterations (a seam): after 1 of 10 iterations it has moved a tenth as far.
    {
        auto seam = std::const_pointer_cast<ph::Goal>(ph::length(ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(4, 0, 0)), 0, -1, -1, 1));
        seam->ramp = 10;
        ph::Solver t;
        ph::Settings st;
        st.momentum = 0;
        t.setup({seam}, st);
        t.step();
        CHECK(near(t.positions()[0].DistanceTo(t.positions()[1]), 4 - 0.4, 1e-9));
    }
}

TEST(goals_72d_6_grab)
{
    // A hanging net; grabbing its middle particle and pulling it up 3: the hand gets it there and the neighbours follow.
    auto m = grid(8, 8, 8, 8, [](double, double) { return 0.0; });
    auto springs = ph::meshSprings(m, 0.9, 1);
    std::vector<ph::GoalPtr> goals = springs.goals;
    for (const ON_3dPoint& c : springs.corners) goals.push_back(ph::anchor(c, c, 1, true));
    goals.push_back(ph::load(verticesOf(*m), ON_3dVector(0, 0, -0.01), 1));
    ph::Solver s;
    solve(s, goals, 50000);
    const int mid = s.nearest(ON_Line(ON_3dPoint(0, 0, 10), ON_3dPoint(0, 0, -10)), 0.01);
    int side = -1;
    for (size_t i = 0; i < s.starts().size(); ++i)
        if (s.starts()[i].DistanceTo(ON_3dPoint(1, 0, 0)) < 1e-9) side = int(i);
    CHECK(mid >= 0 && side >= 0);
    const double sideBefore = s.positions()[size_t(side)].z, midBefore = s.positions()[size_t(mid)].z;
    const ON_3dPoint target = s.positions()[size_t(mid)] + ON_3dVector(0, 0, 3);
    CHECK(s.grab(mid, target) == 0);
    ph::RunLimit l;
    l.steps = 20000;
    s.solve(l);
    std::printf("  grab: middle %.3f -> %.3f (target %.3f), neighbour %.3f -> %.3f\n", midBefore, s.positions()[size_t(mid)].z, target.z, sideBefore,
                s.positions()[size_t(side)].z);
    CHECK(s.positions()[size_t(mid)].DistanceTo(target) < 0.05);
    CHECK(s.positions()[size_t(side)].z > sideBefore + 1);
    // A second hand on another particle; dragging the first; letting the first go.
    int other = -1;
    for (size_t i = 0; i < s.starts().size(); ++i)
        if (s.starts()[i].DistanceTo(ON_3dPoint(-2, -2, 0)) < 1e-9) other = int(i);
    CHECK(s.grab(other, s.positions()[size_t(other)] + ON_3dVector(0, 0, -2)) == 1 && s.grabs().size() == 2);
    s.moveGrab(0, target + ON_3dVector(1, 0, 0));
    s.solve(l);
    CHECK(s.positions()[size_t(mid)].DistanceTo(target + ON_3dVector(1, 0, 0)) < 0.05);
    s.releaseGrab(0);
    CHECK(s.grabs().size() == 1 && s.grabs()[0].particle == other && s.held() == other);
    s.release();
    s.solve(l);
    CHECK(near(s.positions()[size_t(mid)].z, midBefore, 1e-3));
    // A goal added while it runs (a pin clicked onto the cloth): it joins the particle there.
    const size_t particles = s.positions().size();
    s.addGoal(ph::anchor(s.starts()[size_t(side)], s.starts()[size_t(side)], 1, true));
    CHECK(s.positions().size() == particles);
    s.solve(l);
    CHECK(s.positions()[size_t(side)].DistanceTo(s.starts()[size_t(side)]) < 1e-9);
    // Dragging: the plane facing the view through the grabbed point, and where the next ray meets it.
    const ON_Plane pl = ph::dragPlane(ON_Line(ON_3dPoint(0, -10, 0), ON_3dPoint(0, 0, 0)), ON_3dPoint(0, 0, 0));
    ON_3dPoint to;
    CHECK(ph::dragTarget(ON_Line(ON_3dPoint(1, -10, 2), ON_3dPoint(1, 0, 2)), pl, to) && to.DistanceTo(ON_3dPoint(1, 0, 2)) < 1e-9);
}

TEST(goals_72d_7_uses)
{
    // Facade panels made planar: batch 59's Planarize on a doubly curved surface, its rounds done by the goal solver
    // (Planarize goals + On Surface), against its own rounds.
    {
        // A saddle-ish facade: a bilinear-twisted patch with bulge.
        ON_NurbsSurface face(3, false, 4, 4, 4, 4);
        for (int i = 0; i < 6; ++i) face.m_knot[0][i] = face.m_knot[1][i] = i < 3 ? 0 : 1;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) face.SetCV(i, j, ON_3dPoint(10.0 * i, 0.4 * i * j + 2 * std::sin(i + j), 8.0 * j));
        ON_Brep b;
        b.NewFace(face);
        int roundsQuads = 0;
        for (int useGoals = 0; useGoals < 2; ++useGoals) {
            dn::flow::PlanarizeOptions o;
            o.mode = dn::flow::PlanarMode::Auto;
            o.size = 3;
            o.goals = useGoals == 1;
            const auto t0 = std::chrono::steady_clock::now();
            const auto r = dn::flow::planarize(b, o, 0.001);
            std::printf("  planarize (%s): %d planar quads, %d folded, %d triangles, deviation %.3f, %.3f s\n", useGoals ? "goals" : "rounds", r.quads, r.folded,
                        r.triangles, r.maxDeviation, secondsSince(t0));
            CHECK(r.error.empty() && r.quads > 0);
            if (useGoals) CHECK(r.quads >= roundsQuads && r.quads + r.folded == 80);
            else roundsQuads = r.quads;
        }
    }
    // A developable strip: a twisted, bulged strip made developable with its edges kept roughly: angle defect ~ 0.
    {
        auto m = grid(12, 3, 12, 3, [](double x, double y) { return 0.4 * std::sin(0.5 * x) * (1 + 0.2 * y * y) + 0.05 * x * y; });
        std::vector<ph::GoalPtr> goals = ph::meshDevelopable(m, 1);
        auto springs = ph::meshSprings(m, 1, 0.05);
        goals.insert(goals.end(), springs.goals.begin(), springs.goals.end());
        ph::Solver s;
        const ph::RunReport r = solve(s, goals, 200000);
        const auto got = solvedMesh(s);
        std::printf("  developable strip: worst defect %.2e rad (was %.2e), %lld iterations (%s)\n", worstOf(ph::angleDefects(*got)), worstOf(ph::angleDefects(*m)),
                    r.iterations, r.stoppedBy.c_str());
        CHECK(worstOf(ph::angleDefects(*got)) < 1e-4);
    }
    // A folded plate: a 6 × 2 strip of panels, creases across it alternately mountain and valley at 60°, panels rigid
    // (planar, edges kept), one end held: the hinges reach their folds, the panels stay flat and keep their size.
    {
        auto m = grid(6, 2, 6, 2, [](double, double) { return 0.0; });
        std::vector<ON_Line> creases;
        std::vector<double> folds;
        for (int i = 1; i < 6; ++i)
            for (int j = 0; j < 2; ++j) {
                creases.push_back(ON_Line(ON_3dPoint(-3 + i, -1 + j, 0), ON_3dPoint(-3 + i, j, 0)));
                folds.push_back((i % 2 ? 60.0 : -60.0) * ON_PI / 180);
            }
        std::vector<ph::GoalPtr> goals = ph::meshHinges(m, creases, folds, 1, 1e-6);
        CHECK(goals.size() == 10);
        auto springs = ph::meshSprings(m, 1, 10);
        goals.insert(goals.end(), springs.goals.begin(), springs.goals.end());
        auto flat = ph::meshGoals("Planarize", m, 0, 10);
        goals.insert(goals.end(), flat.begin(), flat.end());
        // The long seams between the two rows stay flat (hinges at 0).
        std::vector<ON_Line> seams;
        for (int i = 0; i < 6; ++i) seams.push_back(ON_Line(ON_3dPoint(-3 + i, 0, 0), ON_3dPoint(-2 + i, 0, 0)));
        auto keep = ph::meshHinges(m, seams, {0.0}, 10, 1e-6);
        goals.insert(goals.end(), keep.begin(), keep.end());
        for (const ON_3dPoint& p : {ON_3dPoint(-3, -1, 0), ON_3dPoint(-3, 0, 0), ON_3dPoint(-3, 1, 0)}) goals.push_back(ph::anchor(p, p, 1, true));
        ph::Solver s;
        const auto t0 = std::chrono::steady_clock::now();
        const ph::RunReport r = solve(s, goals, 200000);
        const auto res = s.residuals();
        double hinge = 0, length = 0;
        for (const ph::Residual& x : res) {
            if (x.kind == "Hinge") hinge = x.max;
            if (x.kind == "Length") length = x.max;
        }
        const auto got = solvedMesh(s);
        std::printf("  folded plate: hinge off %.2e rad, length off %.2e, planarity %.2e, span %.3f (flat 6), %lld iterations (%s), %.3f s\n", hinge, length,
                    worstOf(ph::facePlanarity(*got)), got->BoundingBox().m_max.x - got->BoundingBox().m_min.x, r.iterations, r.stoppedBy.c_str(), secondsSince(t0));
        CHECK(hinge < 1e-4 && length < 1e-4 && worstOf(ph::facePlanarity(*got)) < 1e-5);
        // Folds of 60° alternating tilt every panel 30° off the strip's line: the span is 6 cos(30°) = 5.196.
        CHECK(near(got->BoundingBox().m_max.x - got->BoundingBox().m_min.x, 6 * std::cos(ON_PI / 6), 0.05));
    }
}

TEST(goals_72d_8_nodes)
{
    dn::Document model;
    Graph g;
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    // Developable + Mesh Check through the Solver node: Residuals and Stopped By, and the check's numbers.
    auto dome = grid(6, 6, 6, 6, [](double x, double y) { return -0.05 * (x * x + y * y); });
    const NodeId dev = g.add("phys.developable"), solver = g.add("phys.solver"), check = g.add("phys.mesh.check");
    CHECK(dev && solver && check);
    g.setValue(dev, "Mesh", {Value::geometry(dome)});
    CHECK(g.connect(dev, "Goals", solver, "Goals"));
    CHECK(g.connect(solver, "Geometry", check, "Mesh"));
    ev.runAll(ctx);
    const NodeState* st = g.state(solver);
    CHECK(st && st->error.empty());
    CHECK(st->outputs.size() == 7 && st->outputs[5].size() == 1 && st->outputs[6].size() == 1);
    const std::string resid = st->outputs[5].empty() ? "" : *st->outputs[5][0].asText();
    const std::string stopped = st->outputs[6].empty() ? "" : *st->outputs[6][0].asText();
    std::printf("  solver node: %s | %s\n", resid.c_str(), stopped.c_str());
    CHECK(resid.rfind("Developable: 25 goals, max ", 0) == 0);
    CHECK(stopped.rfind("rest: after ", 0) == 0);
    const NodeState* cs = g.state(check);
    CHECK(cs && cs->error.empty() && cs->outputs[2].size() == 25 && *cs->outputs[3][0].asNumber() < 1e-3 && cs->outputs[4].size() == 36);
    // A step limit through Iterations.
    g.setValue(solver, "Iterations", {Value::integer(5)});
    ev.runAll(ctx);
    CHECK(*g.state(solver)->outputs[1][0].asInteger() == 5 && *g.state(solver)->outputs[6][0].asText() == "steps: after 5 iterations");
    // Every new goal node makes goals from simple inputs.
    auto strip = grid(4, 1, 4, 1, [](double, double) { return 0.0; });
    auto line = std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(1.3, 0, 0));
    auto line2 = std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 1, 0));
    auto poly = std::make_shared<ON_PolylineCurve>();
    for (int i = 0; i <= 4; ++i) poly->m_pline.Append(ON_3dPoint(std::cos(i * ON_PI / 2), std::sin(i * ON_PI / 2), 0));
    auto poly2 = std::make_shared<ON_PolylineCurve>();
    for (int i = 0; i <= 4; ++i) poly2->m_pline.Append(ON_3dPoint(1 + 2 * std::cos(i * ON_PI / 2), 2 * std::sin(i * ON_PI / 2), 0));
    struct Case {
        const char* kind;
        std::vector<std::pair<const char*, Data>> in;
        size_t goals;
    };
    const std::vector<Case> cases = {
        {"phys.length.snap", {{"Line", {Value::geometry(line)}}, {"Values", {Value::number(1), Value::number(2)}}}, 1},
        {"phys.angle.clamp", {{"Line A", {Value::geometry(line)}}, {"Line B", {Value::geometry(line2)}}}, 1},
        {"phys.align", {{"Points A", {Value::geometry(poly)}}, {"Points B", {Value::geometry(poly2)}}}, 1},
        {"phys.concentric", {{"Curves", {Value::geometry(poly), Value::geometry(poly2)}}}, 1},
        {"phys.rigid", {{"Shape", {Value::geometry(strip)}}}, 1},
        {"phys.snap", {{"Point", {Value::point(ON_3dPoint(0, 0, 0))}}, {"Targets", {Value::point(ON_3dPoint(1, 0, 0))}}}, 1},
        {"phys.collide.plane", {{"Points", {Value::geometry(strip)}}}, 1},
        {"phys.collide.curve", {{"Points", {Value::geometry(strip)}}, {"Curve", {Value::geometry(line)}}}, 1},
        {"phys.collide.solid", {{"Points", {Value::geometry(strip)}}, {"Solid", {Value::geometry(dome)}}}, 1},
        {"phys.isothermal", {{"Mesh", {Value::geometry(strip)}}}, 4},
        {"phys.nofold", {{"Mesh", {Value::geometry(strip)}}}, 3},
        {"phys.hinges", {{"Mesh", {Value::geometry(strip)}}, {"Angles", {Value::number(30)}}}, 3},
        {"phys.conical", {{"Mesh", {Value::geometry(dome)}}}, 25},
        {"phys.area", {{"Polygon", {Value::geometry(poly)}}, {"Target Area", {Value::number(3)}}}, 1},
    };
    for (const Case& c : cases) {
        const NodeId id = g.add(c.kind);
        CHECK(id);
        for (const auto& [port, d] : c.in) g.setValue(id, port, d);
        ev.runAll(ctx);
        const NodeState* s = g.state(id);
        const bool ok = s && s->error.empty() && !s->outputs.empty() && s->outputs[0].size() == c.goals;
        if (!ok) std::printf("  %s: %s, %zu goals\n", c.kind, s ? s->error.c_str() : "no state", s && !s->outputs.empty() ? s->outputs[0].size() : 0);
        CHECK(ok);
    }
    // G2 Joint from two polylines that meet.
    {
        auto a = std::make_shared<ON_PolylineCurve>(), b = std::make_shared<ON_PolylineCurve>();
        for (int i = 0; i < 4; ++i) a->m_pline.Append(ON_3dPoint(i, 0.1 * i * i, 0));
        for (int i = 0; i < 4; ++i) b->m_pline.Append(ON_3dPoint(3 + i, 0.9 + 0.3 * i, 0));
        const NodeId id = g.add("phys.g2");
        g.setValue(id, "Curve A", {Value::geometry(a)});
        g.setValue(id, "Curve B", {Value::geometry(b)});
        ev.runAll(ctx);
        CHECK(g.state(id)->error.empty() && g.state(id)->outputs[0].size() == 3);
    }
}
