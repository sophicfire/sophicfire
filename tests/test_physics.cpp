// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Goal-based form finding (docs/commands/physics_nodes.md; batch 23 card B): each goal on its own, the solver
// (averaging, momentum, hard goals, rest), a hanging net and its vault, a soap film between two rings against the
// catenoid, and the Physics nodes in a graph (Solver, Live Solver, words, bake).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/Document.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Physics.h"
#include "testing.h"

using namespace dn::nodes;
namespace ph = dn::nodes::physics;

namespace dn::nodes::kindlib {
const std::vector<std::string>& physicsWords();
}

namespace {

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

const ON_Geometry* geometryOf(const Value& v)
{
    const auto* g = v.asGeometry();
    return g ? g->get() : nullptr;
}

// A flat grid of quads, n × n faces over size × size, centred on the origin.
std::shared_ptr<ON_Mesh> grid(int n, double size)
{
    auto m = std::make_shared<ON_Mesh>();
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) m->SetVertex(j * (n + 1) + i, ON_3dPoint(-size / 2 + size * i / n, -size / 2 + size * j / n, 0));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i;
            m->SetQuad(j * n + i, a, a + 1, a + n + 2, a + n + 1);
        }
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
}

// An open tube of quads: `around` faces round, `along` faces from z0 to z1, radius r.
std::shared_ptr<ON_Mesh> tube(int around, int along, double r, double z0, double z1)
{
    auto m = std::make_shared<ON_Mesh>();
    for (int j = 0; j <= along; ++j)
        for (int i = 0; i < around; ++i) {
            const double t = 2 * ON_PI * i / around;
            m->SetVertex(j * around + i, ON_3dPoint(r * std::cos(t), r * std::sin(t), z0 + (z1 - z0) * j / along));
        }
    int f = 0;
    for (int j = 0; j < along; ++j)
        for (int i = 0; i < around; ++i) {
            const int a = j * around + i, b = j * around + (i + 1) % around;
            m->SetQuad(f++, a, b, b + around, a + around);
        }
    m->ComputeFaceNormals();
    return m;
}

ON_3dPoint solved(const ph::Solver& s, const ON_3dPoint& start)
{
    for (size_t i = 0; i < s.starts().size(); ++i)
        if (s.starts()[i].DistanceTo(start) < 1e-9) return s.positions()[i];
    return ON_3dPoint::UnsetPoint;
}

// The hanging net (or the vault, force up): corners held, every vertex loaded.
struct Net {
    std::shared_ptr<ON_Mesh> mesh = grid(8, 10);
    ph::Solver solver;
    explicit Net(double fz, bool hard = true)
    {
        ph::MeshSprings s = ph::meshSprings(mesh, 1.0, 1.0);
        std::vector<ph::GoalPtr> goals = s.goals;
        for (const ON_3dPoint& c : s.corners) goals.push_back(ph::anchor(c, c, 10000, hard));
        std::vector<ON_3dPoint> all;
        for (int i = 0; i < mesh->m_V.Count(); ++i) all.push_back(mesh->Vertex(i));
        goals.push_back(ph::load(all, ON_3dVector(0, 0, fz), 1));
        CHECK(s.corners.size() == 4 && s.naked.size() == 32 && s.lines.size() == 144);
        solver.setup(goals, {});
        solver.run(20000);
    }
};

}  // namespace

TEST(physics_goals_one_by_one)
{
    // Length: two points a unit apart pulled to 2.
    {
        ph::Solver s;
        s.setup({ph::length(ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)), 2, -1, -1, 1)}, {});
        s.run(5000);
        CHECK(s.atRest());
        CHECK(near(s.positions()[0].DistanceTo(s.positions()[1]), 2, 1e-5));
        // The middle stays where it was: both ends move the same.
        CHECK(near((s.positions()[0].x + s.positions()[1].x) / 2, 0.5, 1e-6));
    }
    // A clamp acts only outside its range: 1 inside [0.5, 3] stays, 4 comes down to 3.
    {
        ph::Solver s;
        s.setup({ph::length(ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)), 0, 0.5, 3, 1),
                 ph::length(ON_Line(ON_3dPoint(0, 5, 0), ON_3dPoint(4, 5, 0)), 0, 0.5, 3, 1)},
                {});
        s.run(5000);
        CHECK(near(s.positions()[0].DistanceTo(s.positions()[1]), 1, 1e-9));
        CHECK(near(s.positions()[2].DistanceTo(s.positions()[3]), 3, 1e-5));
    }
    // Anchor XYZ holds only Z; a load along X slides it, a load along Z does not move it.
    {
        ph::Solver s;
        const ON_3dPoint p(1, 2, 3);
        s.setup({ph::anchorXYZ(p, false, false, true, 1, true), ph::load({p}, ON_3dVector(0.1, 0, -0.1), 1)}, {});
        s.run(10);
        CHECK(s.positions()[0].x > 1.5 && near(s.positions()[0].z, 3, 1e-12) && near(s.positions()[0].y, 2, 1e-12));
    }
    // Floor: a falling point stops on the plane z = 0.
    {
        ph::Solver s;
        const ON_3dPoint p(0, 0, 5);
        s.setup({ph::floorGoal({p}, ON_Plane::World_xy, 1, true), ph::load({p}, ON_3dVector(0, 0, -0.5), 1)}, {});
        s.run(200);
        CHECK(near(s.positions()[0].z, 0, 1e-9));
    }
    // On Plane, On Curve, On Mesh pull a point onto them.
    {
        ph::Solver s;
        auto circle = std::make_shared<ON_ArcCurve>(ON_Circle(ON_Plane::World_xy, 3));
        auto plate = grid(2, 4);
        s.setup({ph::onPlane(ON_3dPoint(1, 1, 2), ON_Plane(ON_3dPoint(0, 0, 1), ON_3dVector::ZAxis), 1, false),
                 ph::onCurve(ON_3dPoint(1, 0, 1), circle, 1, false), ph::onMesh(ON_3dPoint(0.5, 0.5, 2), plate, 1, false),
                 ph::onMesh(ON_3dPoint(9, 0, 0), plate, 1, false)},
                {});
        s.run(5000);
        CHECK(near(s.positions()[0].z, 1, 1e-6) && near(s.positions()[0].x, 1, 1e-9));
        CHECK(near(ON_3dVector(s.positions()[1]).Length(), 3, 1e-5));
        CHECK(near(s.positions()[2].z, 0, 1e-6) && near(s.positions()[2].x, 0.5, 1e-6));
        CHECK(near(s.positions()[3].x, 2, 1e-6));  // off the plate: to its nearest edge
    }
    // Co-planar, co-linear, co-circular.
    {
        const std::vector<ON_3dPoint> pts = {ON_3dPoint(0, 0, 0), ON_3dPoint(2, 0, 0.3), ON_3dPoint(2, 2, -0.2), ON_3dPoint(0, 2, 0.4), ON_3dPoint(1, 1, 0.1)};
        for (int which = 0; which < 3; ++which) {
            ph::Solver s;
            s.setup({which == 0 ? ph::coplanar(pts, 1) : which == 1 ? ph::colinear(pts, 1) : ph::cocircular({pts[0], pts[1], pts[2], pts[3]}, 1)}, {});
            s.run(5000);
            CHECK(s.atRest());
            const auto& q = s.positions();
            if (which == 0) {
                ON_Plane pl(q[0], q[1], q[2]);
                for (const ON_3dPoint& x : q) CHECK(std::fabs(pl.DistanceTo(x)) < 1e-5);
            } else if (which == 1) {
                const ON_Line l(q[0], q[1]);
                for (const ON_3dPoint& x : q) CHECK(l.DistanceTo(x) < 1e-5);
            } else {
                ON_Circle c(q[0], q[1], q[2]);
                CHECK(c.IsValid() && std::fabs(c.Center().DistanceTo(q[3]) - c.Radius()) < 1e-4);
                CHECK(std::fabs(c.plane.DistanceTo(q[3])) < 1e-4);
            }
        }
    }
    // Equal Length: 1 and 3 meet at 2.
    {
        ph::Solver s;
        s.setup({ph::equalLength({ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)), ON_Line(ON_3dPoint(0, 5, 0), ON_3dPoint(3, 5, 0))}, 1)}, {});
        s.run(5000);
        CHECK(near(s.positions()[0].DistanceTo(s.positions()[1]), 2, 1e-5) && near(s.positions()[2].DistanceTo(s.positions()[3]), 2, 1e-5));
    }
    // Angle: two lines at 30° opened to 90°.
    {
        ph::Solver s;
        const double a = 30 * ON_PI / 180;
        s.setup({ph::angle(ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)), ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(std::cos(a), std::sin(a), 0)), ON_PI / 2, 1)},
                {});
        s.run(5000);
        ON_3dVector da = s.positions()[1] - s.positions()[0], db = s.positions()[2] - s.positions()[0];
        da.Unitize(), db.Unitize();
        CHECK(std::fabs(da * db) < 1e-4);
    }
    // Rod: a bent polyline of three straightens (its middle comes into line).
    {
        ph::Solver s;
        s.setup({ph::rod({ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0.5, 0), ON_3dPoint(2, 0, 0)}, 1)}, {});
        s.run(5000);
        CHECK(ON_Line(s.positions()[0], s.positions()[2]).DistanceTo(s.positions()[1]) < 1e-5);
    }
    // Hinge: a fold of 90° flattened (rest 0), the hinge itself held.
    {
        ph::Solver s;
        const ON_3dPoint a(0, 0, 0), b(1, 0, 0), c(0.5, 1, 0), d(0.5, 0, 1);
        s.setup({ph::hinge(a, b, c, d, 0, 1), ph::anchor(a, a, 1, true), ph::anchor(b, b, 1, true)}, {});
        s.run(5000);
        const auto& q = s.positions();
        CHECK(std::fabs(ON_Plane(q[0], q[1], q[2]).DistanceTo(q[3])) < 1e-4);
        CHECK(q[2].DistanceTo(q[3]) > 1.5);  // flat, the tips on either side
    }
    // Sphere Collide: two points 0.2 apart with radius 0.5 end 1 apart.
    {
        ph::Solver s;
        s.setup({ph::sphereCollide({ON_3dPoint(0, 0, 0), ON_3dPoint(0.2, 0, 0)}, 0.5, 1)}, {});
        s.run(5000);
        CHECK(near(s.positions()[0].DistanceTo(s.positions()[1]), 1, 1e-5));
    }
    // Planarize: a bent quad flattens.
    {
        auto m = grid(1, 2);
        m->SetVertex(2, ON_3dPoint(1, 1, 0.6));
        auto goals = ph::meshGoals("Planarize", m, 0, 1);
        CHECK(goals.size() == 1);
        ph::Solver s;
        s.setup(goals, {});
        s.run(5000);
        const auto& q = s.positions();
        CHECK(std::fabs(ON_Plane(q[0], q[1], q[2]).DistanceTo(q[3])) < 1e-5);
        CHECK(s.shapes().size() == 1 && ON_Mesh::Cast(s.shapes()[0].get()));
    }
}

TEST(physics_volume_pressure)
{
    // A closed box mesh (the cube's six quads) inflates under pressure held by its springs, and a volume goal holds it.
    auto box = std::make_shared<ON_Mesh>();
    const double c[8][3] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
    for (int i = 0; i < 8; ++i) box->SetVertex(i, ON_3dPoint(c[i][0], c[i][1], c[i][2]));
    const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (int i = 0; i < 6; ++i) box->SetQuad(i, f[i][0], f[i][1], f[i][2], f[i][3]);
    CHECK(box->IsClosed());
    auto volumeOf = [](const ph::Solver& s) {
        for (const auto& g : s.shapes())
            if (const auto* m = ON_Mesh::Cast(g.get())) {
                double v = 0;
                for (int i = 0; i < m->m_F.Count(); ++i) {
                    const ON_MeshFace& fc = m->m_F[i];
                    const ON_3dVector a(m->Vertex(fc.vi[0])), b(m->Vertex(fc.vi[1])), cc(m->Vertex(fc.vi[2])), d(m->Vertex(fc.vi[3]));
                    v += a * ON_CrossProduct(b, cc) / 6 + a * ON_CrossProduct(cc, d) / 6;
                }
                return v;
            }
        return 0.0;
    };
    {
        ph::Solver s;
        auto goals = ph::meshSprings(box, 1, 1).goals;
        for (auto& g : ph::meshGoals("Pressure", box, 0.2, 1)) goals.push_back(g);
        s.setup(goals, {});
        s.run(5000);
        CHECK(volumeOf(s) > 1.05);
    }
    {
        ph::Solver s;
        std::vector<ph::GoalPtr> goals = {ph::volume(box, 2, 1)};
        s.setup(goals, {});
        s.run(5000);
        CHECK(near(volumeOf(s), 2, 1e-4));
    }
}

TEST(physics_cushion_hard_edge_holds)
{
    // Card N-F (docs/commands/node_editor_gh.md): N-E saw a 60 x 40 cushion of 12 x 8 faces, its naked edge on Hard
    // anchors, at Pressure 0.02 come out 3 wider than its edge, at rest after 465 iterations with Energy 1222. The held
    // edge does not move at all; what grows past it is the cushion bulging out over its own edge. The Energy is the
    // springs stretched against the pressure.
    auto m = std::make_shared<ON_Mesh>();
    const int nx = 12, ny = 8;
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) m->SetVertex(j * (nx + 1) + i, ON_3dPoint(-30 + 60.0 * i / nx, -20 + 40.0 * j / ny, 0));
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int a = j * (nx + 1) + i;
            m->SetQuad(j * nx + i, a, a + 1, a + nx + 2, a + nx + 1);
        }
    m->ComputeFaceNormals();
    ph::MeshSprings sp = ph::meshSprings(m, 1, 1);
    std::vector<ph::GoalPtr> goals = sp.goals;
    for (const ON_3dPoint& p : sp.naked) goals.push_back(ph::anchor(p, p, 10000, true));
    for (auto& g : ph::meshGoals("Pressure", m, 0.02, 1)) goals.push_back(g);
    ph::Solver s;
    s.setup(goals, {});
    s.run(100000);
    double moved = 0;
    for (const ON_3dPoint& p : sp.naked) moved = std::max(moved, solved(s, p).DistanceTo(p));
    ON_BoundingBox box;
    for (const ON_3dPoint& p : s.positions()) box.Set(p, true);
    std::printf("cushion: at rest %d after %d, energy %g, edge moved %g, box %g..%g x %g..%g z %g\n", int(s.atRest()), s.iterations(),
                s.energy(), moved, box.m_min.x, box.m_max.x, box.m_min.y, box.m_max.y, box.m_max.z);
    CHECK(moved < 1e-9);
    CHECK(s.atRest());
    // It bulges out past the held edge (what read as "the edge pushed out 3"): the box is wider than the edge, the edge is not.
    CHECK(box.m_max.x > 31 && box.m_max.z > 25);
    // Energy there is the springs stretched to balance the pressure (above 0 at rest, as for a hanging net under load).
    // The pressure itself always pushes and is not counted, like a load: every point held, only pressure, Energy 0.
    CHECK(s.energy() > 0);
    {
        std::vector<ph::GoalPtr> held;
        for (int i = 0; i < m->m_V.Count(); ++i) held.push_back(ph::anchor(m->Vertex(i), m->Vertex(i), 10000, true));
        for (auto& g : ph::meshGoals("Pressure", m, 0.02, 1)) held.push_back(g);
        ph::Solver p;
        p.setup(held, {});
        p.run(10);
        CHECK(p.atRest() && p.energy() == 0);
    }
}

TEST(physics_hanging_net_and_vault)
{
    Net hang(-0.05);
    CHECK(hang.solver.atRest());
    const ON_3dPoint middle = solved(hang.solver, ON_3dPoint(0, 0, 0));
    const ON_3dPoint corner = solved(hang.solver, ON_3dPoint(-5, -5, 0));
    CHECK(middle.z < -1.0);
    CHECK(near(corner.z, 0, 1e-9) && near(corner.x, -5, 1e-9));
    // It hangs lowest in the middle and is symmetric.
    const ON_3dPoint edge = solved(hang.solver, ON_3dPoint(0, -5, 0));
    CHECK(edge.z > middle.z && edge.z < 0);
    CHECK(near(solved(hang.solver, ON_3dPoint(-2.5, 0, 0)).z, solved(hang.solver, ON_3dPoint(2.5, 0, 0)).z, 1e-4));
    CHECK(near(solved(hang.solver, ON_3dPoint(0, -2.5, 0)).z, solved(hang.solver, ON_3dPoint(-2.5, 0, 0)).z, 1e-4));
    // Flipped load: the same shape upside down, a vault.
    Net vault(0.05);
    CHECK(vault.solver.atRest());
    CHECK(near(solved(vault.solver, ON_3dPoint(0, 0, 0)).z, -middle.z, 1e-3));
    // The mesh comes back once (all its springs share it), moved.
    const auto shapes = hang.solver.shapes();
    CHECK(shapes.size() == 1);
    const auto* m = ON_Mesh::Cast(shapes[0].get());
    CHECK(m && m->m_V.Count() == 81 && m->IsValid());
    ON_BoundingBox bb = m->BoundingBox();
    CHECK(near(bb.m_min.z, middle.z, 1e-4));
    std::printf("  net: middle z %.4f after %d iterations, energy %.3g\n", middle.z, hang.solver.iterations(), hang.solver.energy());
    // Soft anchors (strength 10000) hold nearly as well.
    Net soft(-0.05, false);
    CHECK(soft.solver.atRest());
    CHECK(solved(soft.solver, ON_3dPoint(-5, -5, 0)).DistanceTo(ON_3dPoint(-5, -5, 0)) < 0.01);
    CHECK(near(solved(soft.solver, ON_3dPoint(0, 0, 0)).z, middle.z, 0.02));
}

TEST(physics_soap_film_catenoid)
{
    // Two rings of radius 1 at z = ±0.4, held; the film between them narrows like a catenoid. The catenoid through
    // them, r = a·cosh(z/a), has a = 0.9105 (a·cosh(0.4/a) = 1), the neck's radius.
    auto t = tube(32, 8, 1.0, -0.4, 0.4);
    std::vector<ph::GoalPtr> goals = ph::meshGoals("Soap Film", t, 0, 1);
    CHECK(goals.size() == 32 * 7);
    for (int i = 0; i < 32; ++i) {
        goals.push_back(ph::anchor(t->Vertex(i), t->Vertex(i), 1, true));
        goals.push_back(ph::anchor(t->Vertex(8 * 32 + i), t->Vertex(8 * 32 + i), 1, true));
    }
    ph::Solver s;
    s.setup(goals, {});
    s.run(20000);
    CHECK(s.atRest());
    double neck = 0;
    for (int i = 0; i < 32; ++i) neck += ON_2dVector(solved(s, t->Vertex(4 * 32 + i)).x, solved(s, t->Vertex(4 * 32 + i)).y).Length() / 32;
    std::printf("  soap film neck radius %.4f (catenoid 0.9105) after %d iterations\n", neck, s.iterations());
    CHECK(neck < 0.95 && neck > 0.88);
    // Uneven smoothing pulls it in too.
    std::vector<ph::GoalPtr> sm = ph::meshGoals("Smooth", t, 0, 1);
    CHECK(sm.size() == 32 * 7);
}

TEST(physics_live_and_grab)
{
    ph::Solver s;
    const ON_3dPoint a(0, 0, 0), b(1, 0, 0);
    std::vector<ph::GoalPtr> goals = {ph::length(ON_Line(a, b), 1, -1, -1, 1), ph::anchor(a, a, 1, true)};
    s.setup(goals, {});
    s.run(50);
    CHECK(s.atRest());
    // Grabbing the free end pulls it, the spring keeps it at 1 from the anchor more or less (a strong hand wins).
    const int free = s.nearest(ON_Line(ON_3dPoint(1, 0, 10), ON_3dPoint(1, 0, -10)), 0.1);
    CHECK(free == 1);
    s.hold(free, ON_3dPoint(0, 3, 0));
    s.run(300);
    CHECK(s.positions()[1].y > 2.5);
    s.release();
    s.run(5000);
    CHECK(near(s.positions()[1].DistanceTo(s.positions()[0]), 1, 1e-4));
    // A solver set up again from goals starting at the same places keeps where its particles got to.
    ph::Solver next;
    next.setup(goals, {}, &s);
    CHECK(next.positions()[1].DistanceTo(s.positions()[1]) < 1e-12);
    next.reset();
    CHECK(next.positions()[1].DistanceTo(b) < 1e-12);
}

TEST(physics_nodes_in_a_graph)
{
    dn::Document model;
    Graph g;
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    auto mesh = grid(6, 10);
    const NodeId springs = g.add("phys.meshsprings"), anchor = g.add("phys.anchor"), load = g.add("phys.load"), solver = g.add("phys.solver");
    CHECK(springs && anchor && load && solver);
    g.setValue(springs, "Mesh", {Value::geometry(mesh)});
    g.setValue(load, "Points", {Value::geometry(mesh)});
    g.setValue(load, "Force", {Value::vector(ON_3dVector(0, 0, -0.05))});
    g.setValue(anchor, "Hard", {Value::boolean(true)});
    CHECK(g.connect(springs, "Corners", anchor, "Point"));
    CHECK(g.connect(springs, "Goals", solver, "Goals"));
    CHECK(g.connect(anchor, "Goal", solver, "Goals 2"));
    CHECK(g.connect(load, "Goal", solver, "Goals 3"));
    ev.runAll(ctx);
    const NodeState* st = g.state(solver);
    CHECK(st && st->error.empty());
    CHECK(st->outputs[0].size() == 1);           // Geometry: the mesh, once
    CHECK(*st->outputs[1][0].asInteger() > 10);  // Iterations
    CHECK(*st->outputs[2][0].asNumber() >= 0);   // Energy
    const auto* hung = ON_Mesh::Cast(geometryOf(st->outputs[0][0]));
    CHECK(hung && hung->BoundingBox().m_min.z < -0.5);
    // Goals are neither previewed nor baked; the hung mesh bakes.
    CHECK(g.geometryOf(springs).size() == 84 + 24 + 4);  // its Lines, Naked and Corners; not its Goals
    CHECK(g.geometryOf(anchor).empty());
    const size_t before = model.objects().size();
    const auto baked = bake(g, {solver}, model);
    CHECK(baked.size() == 1 && model.objects().size() == before + 1);
    int meshes = 0;
    for (const auto& o : model.objects()) meshes += ON_Mesh::Cast(o.geometry.get()) ? 1 : 0;
    CHECK(meshes == 1);

    // The Live Solver steps only while Play is on, keeps its place between runs, and Reset starts it again.
    const NodeId live = g.add("phys.live");
    CHECK(g.connect(springs, "Goals", live, "Goals"));
    CHECK(g.connect(anchor, "Goal", live, "Goals 2"));
    CHECK(g.connect(load, "Goal", live, "Goals 3"));
    ev.runAll(ctx);
    CHECK(*g.state(live)->outputs[1][0].asInteger() == 0);
    g.setValue(live, "Play", {Value::boolean(true)});
    ev.runAll(ctx);
    CHECK(*g.state(live)->outputs[1][0].asInteger() == 10);
    for (int frame = 0; frame < 5; ++frame) {
        g.markDirty(live);
        ev.runAll(ctx);
    }
    CHECK(*g.state(live)->outputs[1][0].asInteger() == 60);
    CHECK(!ph::livesOf(live).empty() && ph::livesOf(live)[0]->playing);
    // A stronger load upstream: same particles, it carries on from where it was.
    g.setValue(load, "Force", {Value::vector(ON_3dVector(0, 0, -0.1))});
    ev.runAll(ctx);
    CHECK(*g.state(live)->outputs[1][0].asInteger() == 70);
    g.setValue(live, "Play", {Value::boolean(false)});
    ev.runAll(ctx);
    CHECK(*g.state(live)->outputs[1][0].asInteger() == 70);
    ph::forgetLives(live);
    g.markDirty(live);
    ev.runAll(ctx);
    CHECK(*g.state(live)->outputs[1][0].asInteger() == 0);

    // Show: a shape handed through comes back moved; a polyline along the net's middle row hangs with it.
    const NodeId show = g.add("phys.show");
    auto row = std::make_shared<ON_PolylineCurve>();
    for (int i = 0; i <= 6; ++i) row->m_pline.Append(ON_3dPoint(-5 + 10.0 * i / 6, 0, 0));
    row->SetDomain(0, 6);
    g.setValue(show, "Geometry", {Value::geometry(row)});
    CHECK(g.connect(show, "Goal", solver, "Goals 4"));
    ev.runAll(ctx);
    st = g.state(solver);
    CHECK(st->outputs[0].size() == 2);
    const auto* crv = ON_PolylineCurve::Cast(geometryOf(st->outputs[0][1]));
    // Its middle point is the net's middle particle (lowest); its ends are on the free edges, higher up.
    CHECK(crv && crv->m_pline[3].z < -0.5 && crv->m_pline[0].z > crv->m_pline[3].z && near(crv->m_pline[0].z, crv->m_pline[6].z, 1e-6));
    const auto* now = ON_Mesh::Cast(geometryOf(st->outputs[0][0]));
    CHECK(crv && now && near(crv->m_pline[3].z, now->BoundingBox().m_min.z, 1e-3));

    // Errors: a solver without goals, a goal that wants a mesh.
    const NodeId bad = g.add("phys.smooth");
    g.setValue(bad, "Mesh", {Value::point(ON_3dPoint(0, 0, 0))});
    ev.runAll(ctx);
    CHECK(!g.state(bad)->error.empty());
}

TEST(physics_kinds_words)
{
    const auto& w = kindlib::physicsWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end(); };
    int n = 0;
    std::set<std::string> want = {"Anchor", "Anchor XYZ", "Load", "Ground", "Length", "Equal Length", "Angle", "Planarize", "Smooth", "Soap Film",
                                  "Pressure", "Volume", "Co-planar", "Co-linear", "Co-circular", "On Curve", "On Plane", "On Mesh",
                                  "Sphere Collide", "Rod", "Hinge", "Solver", "Live Solver", "Mesh Springs", "Show", "Wind"};
    for (const NodeKind& k : nodeKinds()) {
        if (k.key.rfind("phys.", 0) != 0) continue;
        ++n;
        want.erase(k.name);
        bool ok = has(k.name) && has(k.category) && k.category == "Physics";
        for (const Port& p : k.inputs) ok = ok && has(p.name);
        for (const Port& p : k.outputs) ok = ok && has(p.name);
        if (!ok) std::printf("  missing words for %s\n", k.key.c_str());
        CHECK(ok);
        CHECK(!kindDescription(k.key).empty());
    }
    CHECK(want.empty());
    CHECK(n == 26 + 18);  // card N-C (docs/commands/node_editor_gh.md): Wind; card 72D: the goal library's 18
    CHECK(std::find(basicCategories().begin(), basicCategories().end(), "Physics") != basicCategories().end());
}
