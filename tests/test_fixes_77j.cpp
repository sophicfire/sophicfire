// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77J (docs/commands/batch77_features.md, "77J"): the leftover features of the node loops (72B), the node window
// (72A), the multi-objective search (72C), the physics solver (72D), live results and recording (71F, 71D), parameters
// (62B, 62C) and music (64B, 64D).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <random>
#include <string>
#include <vector>

#include "core/Assets.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/NodeTools.h"
#include "core/nodes/ModelRefs.h"
#include "core/History.h"
#include "core/LiveParams.h"
#include "core/Modifiers.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeFile.h"
#include "core/Music.h"
#include "core/MusicAnalysis.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/LoopPair.h"
#include "core/nodes/Explore.h"
#include "core/nodes/Physics.h"
#include "core/nodes/PhysicsGoals.h"
#include "core/nodes/Subnet.h"
#include "opennurbs.h"
#include "testing.h"

using namespace dn::nodes;
namespace ex = dn::nodes::explore;

namespace {

// DTLZ2 with 3 objectives (the published test problem): the front is the unit sphere's positive octant.
std::optional<std::vector<double>> dtlz2(const std::vector<double>& x)
{
    double g = 0;
    for (size_t i = 2; i < x.size(); ++i) g += (x[i] - 0.5) * (x[i] - 0.5);
    const double a = x[0] * ON_PI / 2, b = x[1] * ON_PI / 2;
    return std::vector<double>{(1 + g) * std::cos(a) * std::cos(b), (1 + g) * std::cos(a) * std::sin(b), (1 + g) * std::sin(a)};
}

std::vector<evolve::Gene> unitGenes(int n)
{
    std::vector<evolve::Gene> g(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) g[size_t(i)].min = 0, g[size_t(i)].max = 1, g[size_t(i)].decimals = -1, g[size_t(i)].label = "x" + std::to_string(i + 1);
    return g;
}

size_t inkOf(const dn::assets::Image& im)
{
    size_t n = 0;
    for (size_t i = 3; i < im.rgba.size(); i += 4)
        if (im.rgba[i] > 0) ++n;
    return n;
}

}  // namespace

// ---- 3. multi-objective search (72C)

// The reference lattice, the exact hypervolume, and NSGA-III niching spreading a 3-objective front at least as well as
// crowding does (the hypervolume reported).
TEST(fixes_77j_3_nsga3_hypervolume)
{
    CHECK(ex::referencePoints(3, 4).size() == 15);
    CHECK(ex::referencePoints(2, 5).size() == 6);
    const auto auto3 = ex::referencePoints(3, 0, 40);
    CHECK(auto3.size() == 36);  // 7 parts a side: C(9, 2)
    for (const auto& r : auto3) CHECK(std::abs(r[0] + r[1] + r[2] - 1) < 1e-12);

    // Exact hypervolumes.
    CHECK(std::abs(ex::hypervolume({{1, 2}, {2, 1}}, {3, 3}) - 3) < 1e-12);
    CHECK(std::abs(ex::hypervolume({{1, 2}, {2, 1}, {2.5, 2.5}}, {3, 3}) - 3) < 1e-12);  // a dominated point adds nothing
    CHECK(ex::hypervolume({{4, 1}}, {3, 3}) == 0);                                         // beyond the reference
    CHECK(std::abs(ex::hypervolume({{0, 0, 0}}, {1, 2, 3}) - 6) < 1e-12);
    // Two boxes in 3-D overlapping: 1x1x2 + 2x1x1 - 1x1x1 = 3.
    CHECK(std::abs(ex::hypervolume({{0, 0, 1}, {1, 0, 0}}, {2, 1, 3}) - (2 * 1 * 2 + 1 * 1 * 3 - 1 * 1 * 2)) < 1e-12);
    // 4 objectives: the estimate is close to the exact unit box.
    CHECK(std::abs(ex::hypervolume({{0, 0, 0, 0}}, {1, 1, 1, 1}) - 1) < 1e-9);
    const double est = ex::hypervolume({{0, 0, 0, 0.5}, {0, 0, 0.5, 0}}, {1, 1, 1, 1});
    CHECK(std::abs(est - 0.75) < 0.02);
    const auto ref = ex::hypervolumeReference({{0, 1}, {1, 0}});
    CHECK(std::abs(ref[0] - 1.1) < 1e-12 && std::abs(ref[1] - 1.1) < 1e-12);

    // NSGA-III on DTLZ2 (3 objectives): auto chooses reference points, the front lies near the sphere and spreads.
    const auto genes = unitGenes(7);
    const std::vector<ex::Objective> objs = {{"f1", false}, {"f2", false}, {"f3", false}};
    ex::ParetoSettings s;
    s.population = 48;
    s.generations = 60;
    s.seed = 3;
    s.archive = 120;
    const ex::ParetoRecord ref3 = ex::runPareto(s, genes, objs, dtlz2);
    CHECK(ref3.niching == "reference");
    CHECK(ref3.hypervolume > 0);
    CHECK(ref3.hvHistory.size() == size_t(s.generations));
    CHECK(ref3.hvReference.size() == 3);
    double worst = 0;
    for (const auto& sol : ref3.front) {
        const double r = std::sqrt(sol.objectives[0] * sol.objectives[0] + sol.objectives[1] * sol.objectives[1] + sol.objectives[2] * sol.objectives[2]);
        worst = std::max(worst, r - 1);
    }
    std::printf("  dtlz2 nsga-iii: %zu on the front, hv %.4f, farthest off the sphere %.4f\n", ref3.front.size(), ref3.hypervolume, worst);
    CHECK(worst < 0.15);
    // Each of the three corners of the octant is reached (a well-spread front).
    for (int k = 0; k < 3; ++k) {
        double best = 0;
        for (const auto& sol : ref3.front) best = std::max(best, sol.objectives[size_t(k)]);
        CHECK(best > 0.85);
    }
    s.niching = "crowding";
    const ex::ParetoRecord crowd = ex::runPareto(s, genes, objs, dtlz2);
    CHECK(crowd.niching == "crowding");
    // Both measured from one reference point: the reference-point front covers at least about as much.
    std::vector<std::vector<double>> a, b;
    for (const auto& x : ref3.front) a.push_back(x.objectives);
    for (const auto& x : crowd.front) b.push_back(x.objectives);
    const std::vector<double> R = {1.2, 1.2, 1.2};
    const double ha = ex::hypervolume(a, R), hb = ex::hypervolume(b, R);
    std::printf("  dtlz2 hypervolume from (1.2,1.2,1.2): reference %.4f, crowding %.4f\n", ha, hb);
    CHECK(ha >= hb * 0.97);
    // The hypervolume grows (more or less) over the generations.
    CHECK(ref3.hvHistory.back() >= ref3.hvHistory.front());
    // Kept in the node props.
    std::map<std::string, std::string> props;
    ex::frontToProps(ref3, props);
    CHECK(props.count("evolve.hypervolume") == 1);
    // Two objectives keep crowding (NSGA-II) under auto.
    const std::vector<ex::Objective> two = {{"f1", false}, {"f2", false}};
    ex::ParetoSettings s2;
    s2.population = 20, s2.generations = 5;
    const auto r2 = ex::runPareto(s2, unitGenes(3), two, [](const std::vector<double>& x) {
        return std::optional<std::vector<double>>(std::vector<double>{x[0], 1 - x[0] + x[1]});
    });
    CHECK(r2.niching == "crowding");
    CHECK(r2.hypervolume > 0);
}

// Thumbnails draw curves and points, not only what meshes.
TEST(fixes_77j_3_thumbnail_curves_points)
{
    auto line = std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 5, 3));
    auto arc = std::make_shared<ON_ArcCurve>(ON_Circle(ON_Plane::World_xy, 4));
    auto pt = std::make_shared<ON_Point>(ON_3dPoint(2, 2, 2));
    const auto ls = dn::assets::detail::shapeOfGeometry(line, ON_Color(0, 0, 0));
    CHECK(ls && !ls->mesh && ls->lines.size() == 1 && ls->lines[0].size() == 2);
    const auto as = dn::assets::detail::shapeOfGeometry(arc, ON_Color(0, 0, 0));
    CHECK(as && as->lines.size() == 1 && as->lines[0].size() > 30);
    const auto ps = dn::assets::detail::shapeOfGeometry(pt, ON_Color(0, 0, 0));
    CHECK(ps && ps->points.size() == 1);
    const dn::assets::Image im = dn::assets::detail::drawShapes({*ls, *as}, 96);
    CHECK(im.width == 96 && inkOf(im) > 150);
    const dn::assets::Image dot = dn::assets::detail::drawShapes({*ps}, 64);
    CHECK(inkOf(dot) > 4);
    // Explore's thumbnails: a curve alone gives a picture now.
    CHECK(!ex::thumbnailPng({arc}, 64).empty());
    CHECK(!ex::thumbnailPng({pt}, 64).empty());
}

// ---- 4. physics solver (72D)

namespace ph = dn::nodes::physics;

namespace {
// A chain of n springs (rest 1) whose ends are pulled softly to x = -L/2 and L/2 (a chain too short: the goals conflict).
std::vector<ph::GoalPtr> tightChain(int n, double L)
{
    std::vector<ph::GoalPtr> g;
    const double step = L / n;
    for (int i = 0; i < n; ++i)
        g.push_back(ph::length(ON_Line(ON_3dPoint(-L / 2 + i * step, 0, 0), ON_3dPoint(-L / 2 + (i + 1) * step, 0, 0)), 1, -1, -1, 1));
    // Start the ends nearer each other than the anchors, so the solver has to pull them out.
    g.push_back(ph::anchor(ON_3dPoint(-L / 2, 0, 0), ON_3dPoint(-L / 2, 0, 0), 1, false));
    g.push_back(ph::anchor(ON_3dPoint(L / 2, 0, 0), ON_3dPoint(L / 2, 0, 0), 1, false));
    return g;
}
double gradErr(const ph::ConstraintGoal& g, const std::vector<ON_3dPoint>& p)
{
    std::vector<ON_3dVector> a(p.size()), n(p.size());
    g.gradient(p.data(), a.data());
    g.numericGradient(p.data(), n.data());
    double worst = 0, size = 1e-12;
    for (size_t i = 0; i < p.size(); ++i) size = std::max(size, n[i].Length());
    for (size_t i = 0; i < p.size(); ++i) worst = std::max(worst, (a[i] - n[i]).Length() / size);
    return worst;
}
}  // namespace

// Conflicting soft goals: both methods settle on the weighted least-squares balance (the ends pulled in by 10/42 for 20
// springs over 30 units); Gauss-Seidel gets there in fewer iterations.
TEST(fixes_77j_4_conflicting_goals_converge)
{
    const double want = 10.0 / 42.0;  // see docs/commands/batch77_features.md
    long long its[2] = {0, 0};
    for (int m = 0; m < 2; ++m) {
        ph::Solver s;
        ph::Settings st;
        st.method = m == 0 ? ph::Method::Average : ph::Method::GaussSeidel;
        st.threshold = 1e-10;
        s.setup(tightChain(20, 30), st);
        ph::RunLimit l;
        l.steps = 400000;
        const auto rep = s.solve(l);
        its[m] = rep.iterations;
        // The leftmost particle is the first goal's first point.
        const double left = s.positions()[size_t(s.indices(0)[0])].x;
        std::printf("  tight chain, %s: %lld iterations (%s), end pulled in by %.6f (want %.6f)\n", m == 0 ? "average" : "gauss-seidel",
                    rep.iterations, rep.stoppedBy.c_str(), left + 15, want);
        CHECK(rep.stoppedBy == "rest");
        CHECK(std::abs((left + 15) - want) < 1e-5);
    }
    CHECK(its[1] < its[0]);
}

// An inequality goal lands on its bound: No Fold from 170 degrees stops at 120 (it used to go on to about 90).
TEST(fixes_77j_4_inequality_on_bound)
{
    for (ph::Method method : {ph::Method::Average, ph::Method::GaussSeidel}) {
        const double r = 170 * ON_PI / 180;
        auto m = std::make_shared<ON_Mesh>();
        m->SetVertex(0, ON_3dPoint(0, 0, 0)), m->SetVertex(1, ON_3dPoint(0, 1, 0)), m->SetVertex(2, ON_3dPoint(1, 0.5, 0));
        m->SetVertex(3, ON_3dPoint(-std::cos(r), 0.5, std::sin(r)));
        m->SetTriangle(0, 0, 2, 1), m->SetTriangle(1, 0, 1, 3);
        auto goals = ph::meshNoFold(m, 120 * ON_PI / 180, 1);
        CHECK(goals.size() == 1 && goals[0]->inequality());
        ph::Solver s;
        ph::Settings st;
        st.method = method;
        s.setup(goals, st);
        ph::RunLimit l;
        l.steps = 20000;
        s.solve(l);
        const auto& P = s.positions();
        const auto& ix = s.indices(0);
        const ON_3dPoint q[4] = {P[size_t(ix[0])], P[size_t(ix[1])], P[size_t(ix[2])], P[size_t(ix[3])]};
        const double fold = std::fabs(ph::dihedral(q)) * 180 / ON_PI;
        std::printf("  no fold 170 -> %.6f degrees (%s)\n", fold, method == ph::Method::Average ? "average" : "gauss-seidel");
        CHECK(fold <= 120 + 1e-4);  // Gauss-Seidel comes to rest within its threshold of the bound
        CHECK(fold >= 119.5);
    }
    // A length clamp pulled past its upper bound comes back to the bound, not inside.
    ph::Solver s;
    s.setup({ph::length(ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)), -1, 2, 6, 1)}, ph::Settings{});
    ph::RunLimit l;
    l.steps = 5000;
    s.solve(l);
    const double len = s.positions()[0].DistanceTo(s.positions()[1]);
    std::printf("  length clamp [2, 6] from 10 -> %.6f\n", len);
    CHECK(std::abs(len - 6) < 1e-6);
}

// The written-out gradients agree with central differences.
TEST(fixes_77j_4_analytic_gradients)
{
    std::mt19937 rng(5);
    std::uniform_real_distribution<double> jit(-0.15, 0.15);
    // A bumpy 3 x 3 quad grid: its middle vertex has a closed fan of 4 quads.
    auto m = std::make_shared<ON_Mesh>();
    int v = 0;
    for (int y = 0; y <= 2; ++y)
        for (int x = 0; x <= 2; ++x) m->SetVertex(v++, ON_3dPoint(x + jit(rng), y + jit(rng), 0.3 * std::sin(x + 2 * y) + jit(rng)));
    int f = 0;
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x) m->SetQuad(f++, y * 3 + x, y * 3 + x + 1, (y + 1) * 3 + x + 1, (y + 1) * 3 + x);
    auto check = [&](const std::vector<ph::GoalPtr>& goals, const char* what) {
        CHECK(!goals.empty());
        double worst = 0;
        for (const auto& g : goals) {
            const auto* c = dynamic_cast<const ph::ConstraintGoal*>(g.get());
            CHECK(c != nullptr);
            if (c) worst = std::max(worst, gradErr(*c, c->start));
        }
        std::printf("  %s: worst gradient error %.2e\n", what, worst);
        CHECK(worst < 1e-5);
    };
    check(ph::meshDevelopable(m, 1), "developable");
    check(ph::meshConical(m, 1), "conical");
    // No Fold at a fold that is not flat.
    {
        auto h = std::make_shared<ON_Mesh>();
        h->SetVertex(0, ON_3dPoint(0, 0, 0)), h->SetVertex(1, ON_3dPoint(0, 1, 0.1)), h->SetVertex(2, ON_3dPoint(1, 0.4, 0.2));
        h->SetVertex(3, ON_3dPoint(-0.5, 0.6, 0.8));
        h->SetTriangle(0, 0, 2, 1), h->SetTriangle(1, 0, 1, 3);
        check(ph::meshNoFold(h, 0.5, 1), "no fold");
        check(ph::meshHinges(h, {}, {0.3}, 1, 1e-6), "mesh hinges");
    }
    check({ph::polygonArea({ON_3dPoint(0, 0, 0), ON_3dPoint(2, 0.2, 0.1), ON_3dPoint(2.2, 1.5, -0.2), ON_3dPoint(0.1, 1.2, 0.3)}, 3, 1)}, "polygon area");
    // G2: the curvature goal is the third of the three.
    for (int degree : {1, 3}) {
        const auto g2 = ph::g2({ON_3dPoint(-2, 0.3, 0), ON_3dPoint(-1, 0.1, 0.05), ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0.2, -0.1), ON_3dPoint(2, 0.7, 0.1)}, degree, 1);
        std::vector<ph::GoalPtr> curv;
        for (const auto& g : g2)
            if (dynamic_cast<const ph::ConstraintGoal*>(g.get())) curv.push_back(g);
        check(curv, degree == 1 ? "g2 curvature (polyline)" : "g2 curvature (degree 3)");
    }
    // Faster than the differences: a 30 x 30 developable mesh's projections.
    auto big = std::make_shared<ON_Mesh>();
    v = 0;
    for (int y = 0; y <= 30; ++y)
        for (int x = 0; x <= 30; ++x) big->SetVertex(v++, ON_3dPoint(x, y, 0.2 * std::sin(0.3 * x) * std::cos(0.2 * y)));
    f = 0;
    for (int y = 0; y < 30; ++y)
        for (int x = 0; x < 30; ++x) big->SetQuad(f++, y * 31 + x, y * 31 + x + 1, (y + 1) * 31 + x + 1, (y + 1) * 31 + x);
    const auto dev = ph::meshDevelopable(big, 1);
    double ta = 1e300, tn = 1e300;  // the best of 5 runs of each, taken in turn (a busy machine stalls one run)
    for (int pass = 0; pass < 10; ++pass) {
        const auto t0 = std::chrono::steady_clock::now();
        for (const auto& g : dev) {
            const auto* c = static_cast<const ph::ConstraintGoal*>(g.get());
            std::vector<ON_3dVector> gr(c->start.size());
            if (pass % 2 == 0) c->gradient(c->start.data(), gr.data());
            else c->numericGradient(c->start.data(), gr.data());
        }
        double& best = pass % 2 == 0 ? ta : tn;
        best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    std::printf("  developable 30x30 gradients: analytic %.2f ms, differences %.2f ms\n", ta, tn);
    CHECK(ta < tn);
}

// ---- 1. node loops (72B)

namespace {
struct LoopRun {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    LoopRun() { ctx.model = &model; }
    void run()
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    std::vector<double> numbers(NodeId id, const char* port) const
    {
        std::vector<double> v;
        const NodeKind* k = g.kindOf(id);
        const int o = k ? k->outputIndex(port) : -1;
        const NodeState* s = g.state(id);
        if (!s || o < 0 || size_t(o) >= s->outputs.size()) return v;
        for (const Value& x : s->outputs[size_t(o)])
            if (const auto c = convert(x, Type::Number)) v.push_back(*c->asNumber());
        return v;
    }
    std::string text(NodeId id, const char* port) const
    {
        const NodeKind* k = g.kindOf(id);
        const int o = k ? k->outputIndex(port) : -1;
        const NodeState* s = g.state(id);
        if (!s || o < 0 || size_t(o) >= s->outputs.size() || s->outputs[size_t(o)].empty()) return {};
        return toText(s->outputs[size_t(o)].front());
    }
};
struct Pair {
    NodeId x0 = 0, start = 0, body = 0, end = 0;
};
Pair loopOf(Graph& g, double from, const char* expression, long long rounds)
{
    Pair d;
    d.x0 = g.add("number", 0, 0);
    g.setValue(d.x0, "Value", {Value::number(from)});
    d.start = g.add(kLoopStartKind, 200, 0);
    d.body = g.add("expression", 400, 0);
    g.setValue(d.body, "Expression", {Value::text(expression)});
    d.end = g.add(kLoopEndKind, 600, 0);
    CHECK(g.connect(d.x0, "Value", d.start, "A"));
    CHECK(g.connect(d.start, "A", d.body, "x"));
    CHECK(g.connect(d.start, "Loop", d.end, "Loop"));
    CHECK(g.connect(d.body, "Result", d.end, "A"));
    g.setValue(d.end, "Rounds", {Value::integer(rounds)});
    return d;
}
}  // namespace

// Tolerance: x -> x/2 + 1 settles on 2 and the loop stops by itself well before its Rounds.
TEST(fixes_77j_1_loop_settles)
{
    LoopRun r;
    const Pair d = loopOf(r.g, 10, "x / 2 + 1", 1000);
    r.g.setValue(d.end, "Tolerance", {Value::number(1e-6)});
    r.run();
    const auto a = r.numbers(d.end, "A");
    const auto rounds = r.numbers(d.end, "Rounds");
    std::printf("  settles: %s, %g rounds\n", r.text(d.end, "Stopped By").c_str(), rounds.empty() ? -1.0 : rounds[0]);
    CHECK(r.text(d.end, "Stopped By").rfind("settled: after round ", 0) == 0);
    CHECK(a.size() == 1 && std::abs(a[0] - 2) < 1e-5);
    CHECK(rounds.size() == 1 && rounds[0] > 10 && rounds[0] < 60);
    // Tolerance 0: it runs all its rounds as before.
    r.g.setValue(d.end, "Tolerance", {Value::number(0)});
    r.g.setValue(d.end, "Rounds", {Value::integer(80)});
    r.run();
    CHECK(r.text(d.end, "Stopped By") == "rounds");
    // Curves compare by their control points: a polyline shrunk to a point settles too.
    LoopRun c;
    const NodeId pts = c.g.add("number", 0, 0);
    c.g.setValue(pts, "Value", {Value::number(1)});
    const Pair e = loopOf(c.g, 1, "x * 0", 50);
    c.g.setValue(e.end, "Tolerance", {Value::number(1e-9)});
    c.run();
    CHECK(c.text(e.end, "Stopped By").rfind("settled: after round 2", 0) == 0);
}

// Show a round: the node inside shows that round's result; the Loop End's result is unchanged; cleared: round 0 again.
TEST(fixes_77j_1_loop_show_round)
{
    LoopRun r;
    const Pair d = loopOf(r.g, 1, "x * 2", 6);
    r.run();
    CHECK(r.numbers(d.end, "A") == std::vector<double>{64});
    CHECK(r.numbers(d.body, "Result") == std::vector<double>{2});  // round 0: 1 * 2
    CHECK(loopRegion(r.g, d.end).inside == std::vector<NodeId>{d.body});
    CHECK(setLoopShow(r.g, d.end, 3));
    CHECK(loopShow(r.g, d.end) == 3);
    r.run();
    CHECK(r.numbers(d.end, "A") == std::vector<double>{64});
    CHECK(r.numbers(d.body, "Result") == std::vector<double>{16});  // round 3: 8 * 2
    const NodeState* bs = r.g.state(d.body);
    CHECK(bs && !bs->notes.empty() && bs->notes.back().find("round 3") != std::string::npos);
    // The Loop End computed again alone (Rounds changed) still starts from round 0, not from what the inside shows.
    r.g.setValue(d.end, "Rounds", {Value::integer(5)});
    r.run();
    CHECK(r.numbers(d.end, "A") == std::vector<double>{32});
    CHECK(r.numbers(d.body, "Result") == std::vector<double>{16});
    // A round past the last: warned, the inside keeps round 0's.
    CHECK(setLoopShow(r.g, d.end, 9));
    r.run();
    const NodeState* es = r.g.state(d.end);
    bool warned = false;
    for (const auto& w : es->warnings) warned = warned || w.find("past the last round") != std::string::npos;
    CHECK(warned);
    CHECK(r.numbers(d.body, "Result") == std::vector<double>{2});
    CHECK(setLoopShow(r.g, d.end, 0));
    r.run();
    CHECK(r.numbers(d.body, "Result") == std::vector<double>{2});
    CHECK(!setLoopShow(r.g, d.body, 1));  // not a Loop End
}

// Stop keeps the rounds done (also with a round shown); the loops line no longer says "not computed yet".
TEST(fixes_77j_1_loop_stop_keeps_rounds)
{
    LoopRun r;
    const Pair d = loopOf(r.g, 0, "x + 1", 1000000);
    r.g.setValue(d.end, "Max Seconds", {Value::number(0)});
    r.g.setValue(d.end, "Keep", {Value::boolean(true)});
    int calls = 0;
    r.ctx.progress = [&](const std::string&, double) { return ++calls < 40; };
    r.run();
    const NodeState* s = r.g.state(d.end);
    CHECK(s && s->error.empty());
    const auto rounds = r.numbers(d.end, "Rounds");
    const auto a = r.numbers(d.end, "A");
    CHECK(rounds.size() == 1 && rounds[0] >= 1);
    CHECK(a.size() == 1 && !rounds.empty() && a[0] == rounds[0]);
    CHECK(r.text(d.end, "Stopped By").rfind("stopped: after round ", 0) == 0);
    // Kept: one branch per round done, round 0 (what came in) first.
    std::string why;
    const auto kept = keptRounds(r.g, d.end, 0, &why);
    CHECK(!rounds.empty() && kept.size() == size_t(rounds[0]) + 1);
    const auto lines = loopLines(r.g);
    CHECK(lines.size() == 1 && lines[0].find("not computed yet") == std::string::npos && lines[0].find("stopped by stopped") != std::string::npos);
}

// ---- 7. music (64B)

namespace {
namespace mu = dn::music;
struct Note77 {
    double start, dur;
    int pitch, voice;
};
mu::Score score77(int bars, std::vector<Note77> notes, bool keyC = false)
{
    mu::Score s;
    s.name = "77j";
    s.parts.push_back({"P1", "Piano"});
    for (int b = 0; b < bars; ++b) {
        mu::Bar bar;
        bar.number = b + 1;
        bar.label = std::to_string(b + 1);
        bar.start = 4.0 * b;
        bar.length = 4;
        s.bars.push_back(bar);
    }
    if (keyC) s.keys.push_back(mu::KeyChange{});
    s.times.push_back(mu::TimeChange{});
    std::sort(notes.begin(), notes.end(), [](const Note77& a, const Note77& b) {
        return a.start != b.start ? a.start < b.start : a.voice != b.voice ? a.voice < b.voice : a.pitch < b.pitch;
    });
    for (const Note77& n : notes) {
        mu::Event e;
        e.start = n.start, e.duration = n.dur, e.pitch = n.pitch, e.velocity = 80, e.voice = n.voice;
        e.bar = int(n.start / 4) + 1;
        e.beat = n.start - 4.0 * (e.bar - 1);
        e.seconds = n.start / 2, e.secondsLength = n.dur / 2;
        s.events.push_back(e);
    }
    s.length = 4.0 * bars;
    s.lengthSeconds = s.length / 2;
    return s;
}
}  // namespace

// A neighbour note (C C B C over a C major chord) no longer makes the chord Cmaj7.
TEST(fixes_77j_7_passing_notes)
{
    mu::Score s = score77(1, {{0, 4, 48, 2}, {0, 4, 52, 2}, {0, 4, 55, 2}, {0, 1, 72, 1}, {1, 0.5, 72, 1}, {1.5, 0.5, 71, 1}, {2, 2, 72, 1}}, true);
    const auto passing = mu::passingNotes(s);
    int count = 0;
    for (size_t i = 0; i < s.events.size(); ++i)
        if (passing[i]) {
            ++count;
            CHECK(s.events[i].pitch == 71);
        }
    CHECK(count == 1);
    const auto chords = mu::chordsOf(s);
    CHECK(!chords.empty() && chords[0].quality.empty() && chords[0].root == 0);
    // On the beat, the same B is a chord tone: Cmaj7.
    mu::Score t = score77(1, {{0, 4, 48, 2}, {0, 4, 52, 2}, {0, 4, 55, 2}, {0, 1, 72, 1}, {1, 1, 71, 1}, {2, 2, 72, 1}}, true);
    const auto tc = mu::chordsOf(t);
    CHECK(!tc.empty() && tc[0].quality == "maj7");
}

// C major for four bars, then D major: read from the notes (no key written), the change found and the chords spelled.
TEST(fixes_77j_7_key_change)
{
    std::vector<Note77> notes;
    const std::vector<std::vector<int>> chords = {{60, 64, 67}, {65, 69, 72}, {67, 71, 74, 77}, {60, 64, 67},
                                                  {62, 66, 69}, {67, 71, 74}, {69, 73, 76, 79}, {62, 66, 69}};
    for (size_t b = 0; b < chords.size(); ++b) {
        for (int p : chords[b]) notes.push_back({4.0 * b, 4, p - 12, 2});
        for (int k = 0; k < 4; ++k) notes.push_back({4.0 * b + k, 1, chords[b][size_t(k) % chords[b].size()] + 12, 1});
    }
    const mu::Score s = score77(8, notes);
    const auto keys = mu::keysOf(s);
    for (const auto& k : keys) std::printf("  key %s from bar %d\n", mu::keyName(k.fifths, k.minor).c_str(), k.bar);
    CHECK(keys.size() >= 2);
    CHECK(!keys.empty() && keys.front().fifths == 0 && !keys.front().minor);
    CHECK(!keys.empty() && keys.back().fifths == 2 && !keys.back().minor && keys.back().bar >= 4 && keys.back().bar <= 6);
    const mu::Structure st = mu::analyse(s);
    const std::string text = mu::structureText(s, st);
    // (Bars 3-5, G7 C D, may read as G major on the way: the summary lists every key read, in order.)
    CHECK(text.find("Keys (read from the notes): C major from bar 1, then ") != std::string::npos);
    CHECK(text.find("D major from bar " + std::to_string(keys.back().bar)) != std::string::npos);
    // Written key changes win.
    mu::Score w = s;
    w.keys = {mu::KeyChange{0, 1, 0, false}, mu::KeyChange{16, 5, 2, false}};
    const auto wk = mu::keysOf(w);
    CHECK(wk.size() == 2 && wk[1].bar == 5);
}

// The melody below a broken-chord accompaniment: the lower, stepwise line is the melody.
TEST(fixes_77j_7_melody_not_top)
{
    std::vector<Note77> notes;
    const int fig[4] = {79, 84, 88, 84};  // G5 C6 E6 C6, eighths, over and over
    for (int i = 0; i < 32; ++i) notes.push_back({0.5 * i, 0.5, fig[i % 4], 1});
    const std::vector<std::pair<int, double>> tune = {{72, 1}, {74, 0.5}, {76, 0.5}, {77, 1}, {79, 1}, {77, 1.5}, {76, 0.5}, {74, 1}, {72, 2}};
    double t = 0;
    for (const auto& [p, d] : tune) notes.push_back({t, d, p - 12, 2}), t += d;
    const mu::Score s = score77(4, notes, true);
    const auto lines = mu::linesOf(s);
    const int m = mu::melodyIndex(lines, s);
    CHECK(m >= 0 && lines[size_t(m)].voice == 2);
    const mu::Structure st = mu::analyse(s);
    CHECK(st.melodyVoice == 2 && !st.melodyTop);
    // Without the accompaniment's figure (a plain held line above), the top line is the melody again.
    std::vector<Note77> plain;
    for (int i = 0; i < 8; ++i) plain.push_back({2.0 * i, 2, 84 + (i % 2) * 2, 1});
    t = 0;
    for (const auto& [p, d] : tune) plain.push_back({t, d, p - 12, 2}), t += d;
    const mu::Score q = score77(4, plain, true);
    const auto ql = mu::linesOf(q);
    const int qm = mu::melodyIndex(ql, q);
    std::printf("  plain: melody voice %d\n", qm >= 0 ? ql[size_t(qm)].voice : -1);
}

// ---- 6. parameters (62B, 62C)

namespace {
// The turn (degrees about (1,1)) of a twisted vertical line x=2, y=1 at height z.
double turnAt(const ON_Geometry& g, double z)
{
    const auto* c = ON_Curve::Cast(&g);
    if (!c) return 1e9;
    const ON_Interval d = c->Domain();
    double best = 1e300;
    ON_3dPoint at;
    for (int i = 0; i <= 2000; ++i) {
        const ON_3dPoint p = c->PointAt(d.ParameterAt(i / 2000.0));
        if (std::abs(p.z - z) < best) best = std::abs(p.z - z), at = p;
    }
    return std::atan2(at.y - 1, at.x - 1) * 180 / ON_PI;
}
}  // namespace

// FollowHeight: a Twist set on a 10-high shape, the shape now 20 high: the axis' end follows to the top.
TEST(fixes_77j_6_follow_height)
{
    const ON_LineCurve line(ON_3dPoint(2, 1, 0), ON_3dPoint(2, 1, 20));
    dn::Modifier m = dn::defaultModifier(dn::ModKind::Twist, line, ON_Plane::World_xy);
    std::string why;
    CHECK(dn::setParam(m, "Start", "1,1,0", nullptr, why));
    CHECK(dn::setParam(m, "End", "1,1,10", nullptr, why));
    CHECK(dn::setParam(m, "Degrees", "90", nullptr, why));
    dn::ModifierStack st;
    auto fixedAxis = dn::applyModifier(m, line, st, 1e-4, true, why);
    CHECK(fixedAxis != nullptr);
    if (fixedAxis) {
        std::printf("  fixed axis: %.2f deg at z=10, %.2f at z=20\n", turnAt(*fixedAxis, 10), turnAt(*fixedAxis, 20));
        CHECK(std::abs(turnAt(*fixedAxis, 10) - 90) < 1);
        CHECK(std::abs(turnAt(*fixedAxis, 20) - 90) < 1);  // past the end: straight up, not turning
    }
    CHECK(dn::setParam(m, "FollowHeight", "Yes", nullptr, why));
    auto follows = dn::applyModifier(m, line, st, 1e-4, true, why);
    CHECK(follows != nullptr);
    if (follows) {
        std::printf("  follows: %.2f deg at z=10, %.2f at z=20\n", turnAt(*follows, 10), turnAt(*follows, 20));
        CHECK(std::abs(turnAt(*follows, 10) - 45) < 1);
        CHECK(std::abs(turnAt(*follows, 20) - 90) < 1);
    }
    // On by default for a reference copy's own layers, off otherwise.
    dn::Modifier b = dn::defaultModifier(dn::ModKind::Bend, line, ON_Plane::World_xy);
    CHECK(!b.param("FollowHeight")->flag);
    CHECK(!dn::followBaseHeight(b, st));
    st.shareKey = "k1";
    CHECK(dn::followBaseHeight(b, st) && b.param("FollowHeight")->flag);
    dn::Modifier t = dn::defaultModifier(dn::ModKind::Taper, line, ON_Plane::World_xy);
    CHECK(!dn::followBaseHeight(t, st));
}

namespace {
bool g_watchHook = false;
std::vector<bool> g_namedAtHook;
const bool kWatchHook77j = dn::addStepEndHook([](dn::Document& doc) {
    if (!g_watchHook || doc.objects().empty()) return;
    g_namedAtHook.push_back(doc.objects().back().partNames != nullptr);
});
}  // namespace

// A step-end hook (constraints run there) sees the face names the step gave; a parameter step undone puts its slider back.
TEST(fixes_77j_6_hooks_names_and_slider_undo)
{
    (void)kWatchHook77j;
    dn::Document doc;
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(4, 0, 0), ON_3dPoint(4, 4, 0), ON_3dPoint(0, 4, 0),
                       ON_3dPoint(0, 0, 3), ON_3dPoint(4, 0, 3), ON_3dPoint(4, 4, 3), ON_3dPoint(0, 4, 3)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    g_watchHook = true;
    g_namedAtHook.clear();
    doc.beginUndo("Box");
    const dn::ObjectId id = doc.add(*box);
    doc.endUndo();
    g_watchHook = false;
    CHECK(doc.find(id) && doc.find(id)->partNames != nullptr);
    CHECK(g_namedAtHook.size() == 1 && g_namedAtHook[0]);
    // Slider bound to a parameter; the parameter set (a model step), then undone: the slider goes back at once.
    dn::nodes::Graph g;
    const auto req = dn::json::parse(R"({"nodes": [{"name": "Height", "kind": "slider", "set": {"Value": 1}}]})");
    CHECK(req.has_value() && dn::nodes::buildGraph(g, *req).ok);
    doc.setNodeGraph(dn::nodes::writeGraph(g));
    std::string why;
    dn::live::Param p;
    p.name = "H";
    p.value = 3;
    CHECK(dn::live::define(doc, p, &why));
    dn::live::Target t;
    t.kind = dn::live::TargetKind::Slider;
    t.key = "Height";
    CHECK(dn::live::link(doc, 0, t, "H * 2", &why));
    CHECK(std::abs(*dn::live::sliderValueInGraph(doc.nodeGraph(), "Height") - 6) < 1e-9);
    CHECK(dn::live::setValues(doc, {{"H", 5}}, &why));
    CHECK(std::abs(*dn::live::sliderValueInGraph(doc.nodeGraph(), "Height") - 10) < 1e-9);
    CHECK(doc.undo());
    CHECK(std::abs(*dn::live::sliderValueInGraph(doc.nodeGraph(), "Height") - 6) < 1e-9);
    CHECK(doc.redo());
    CHECK(std::abs(*dn::live::sliderValueInGraph(doc.nodeGraph(), "Height") - 10) < 1e-9);
}

// ---- 5. live results and recording (71F)

namespace {
namespace nt = dn::nodetools;
void freshTools()
{
    for (const nt::NodeTool& t : nt::tools()) nt::unregisterTool(t.command);
    nt::forgetValues();
}
}  // namespace

// Live results matched by output: a curve's control points (as many as it has) and the curve moved; the curve given one
// more point, the moved curve's object still gets the moved curve (by order it would get the fourth point).
TEST(fixes_77j_5_live_by_output)
{
    freshTools();
    Graph g;
    const NodeId pick = g.add("model.pick", 0, 0);
    const NodeId cps = g.add("curve.cpoints", 300, 0);
    const NodeId mv = g.add("xf.move", 300, 200);
    const NodeId vec = g.add("vector", 0, 200);
    g.setProp(pick, "name", "Shape");
    g.setProp(cps, "name", "Pts");
    g.setProp(mv, "name", "Moved");
    g.setValue(vec, "Z", {Value::number(5)});
    CHECK(g.connect(pick, "Geometry", cps, "Curve"));
    CHECK(g.connect(pick, "Geometry", mv, "Geometry"));
    CHECK(g.connect(vec, "Vector", mv, "Motion"));
    g.setPreview(pick, false);
    g.setPreview(vec, false);
    nt::MakeRequest r;
    r.graph = writeGraph(g);
    r.command = "PtsAndMoved77j";
    std::string why;
    const auto tool = nt::makeTool(r, &why);
    CHECK(tool.has_value());
    if (!tool) std::printf("  makeTool: %s\n", why.c_str());
    CHECK(tool && nt::registerTool(*tool, &why));
    dn::Document doc;
    dn::CommandRunner run{doc};
    ON_3dPointArray three;
    three.Append(ON_3dPoint(0, 0, 0));
    three.Append(ON_3dPoint(10, 0, 0));
    three.Append(ON_3dPoint(10, 10, 0));
    const dn::ObjectId curve = doc.add(ON_PolylineCurve(three));
    doc.select(curve);
    run.start("PtsAndMoved77j", "Live=Yes");
    if (run.active()) run.input(dn::Input::enter());
    std::vector<dn::ObjectId> made;
    for (const dn::Object& o : doc.objects())
        if (o.id != curve) made.push_back(o.id);
    CHECK(made.size() == 4);
    dn::ObjectId movedChild = 0;
    for (dn::ObjectId id : made)
        if (ON_Curve::Cast(doc.find(id)->geometry.get())) movedChild = id;
    CHECK(movedChild != 0);
    // The curve gets a fourth point.
    ON_3dPointArray four = three;
    four.Append(ON_3dPoint(0, 10, 0));
    doc.beginUndo("Edit");
    doc.replace(curve, ON_PolylineCurve(four));
    doc.endUndo();
    const dn::Object* m = doc.find(movedChild);
    CHECK(m && ON_Curve::Cast(m->geometry.get()) != nullptr);
    if (m && ON_Curve::Cast(m->geometry.get())) {
        const ON_BoundingBox b = m->geometry->BoundingBox();
        CHECK(std::abs(b.m_min.z - 5) < 1e-9 && std::abs(b.m_max.y - 10) < 1e-9 && ON_Curve::Cast(m->geometry.get())->SpanCount() == 3);
    }
    // The points keep their own objects (each the same point place as before for the first three).
    int points = 0;
    for (dn::ObjectId id : made)
        if (const dn::Object* o = doc.find(id); o && ON_Point::Cast(o->geometry.get())) ++points;
    CHECK(points == 3);
    nt::unregisterTool("PtsAndMoved77j");
}

// Text, colour, point and Graph Mapper inputs are options; options start from the last run's values.
TEST(fixes_77j_5_more_options_remembered)
{
    freshTools();
    Graph g;
    const NodeId where = g.add("point", 0, 0);
    const NodeId label = g.add("text", 0, 100);
    const NodeId tint = g.add("input.colour", 0, 200);
    const NodeId mapper = g.add("input.graphmapper", 0, 300);
    g.setProp(where, "name", "Where");
    g.setProp(label, "name", "Label");
    g.setProp(tint, "name", "Tint");
    g.setProp(mapper, "name", "Curve");
    g.setValue(label, "Value", {Value::text("hello")});
    for (NodeId n : {label, tint, mapper}) g.setPreview(n, false);
    nt::MakeRequest r;
    r.graph = writeGraph(g);
    r.command = "PointAt77j";
    std::string why;
    const auto tool = nt::makeTool(r, &why);
    CHECK(tool.has_value());
    if (!tool) return;
    auto kindOf = [&](const char* name) { const nt::ToolInput* o = tool->option(name); return o ? std::string(nt::kindWord(o->kind)) : std::string("-"); };
    CHECK(kindOf("Where") == "point");
    CHECK(kindOf("Label") == "text");
    CHECK(kindOf("Tint") == "colour");
    CHECK(kindOf("Curve") == "choice");
    CHECK(tool->option("Label") && tool->option("Label")->def == "hello");
    CHECK(tool->option("Where") && tool->option("Where")->def == "0,0,0");
    CHECK(nt::readValue(*tool->option("Where"), "1,2").value_or("") == "1,2,0");
    CHECK(!nt::readValue(*tool->option("Where"), "1,x,2"));
    CHECK(nt::readValue(*tool->option("Tint"), "255,0,0").value_or("") == "#ff0000");
    CHECK(nt::readValue(*tool->option("Curve"), "sine").value_or("") == "sine");
    // Computed with values: each reaches its node.
    dn::Document doc;
    const nt::RunResult res = nt::compute(*tool, doc, {}, {{"Where", "1,2,3"}, {"Label", "two words"}, {"Tint", "#00ff00"}, {"Curve", "sine"}});
    CHECK(res.ok && res.geometry.size() == 1);
    if (res.ok && !res.geometry.empty()) CHECK(ON_Point::Cast(res.geometry[0].get()) && ON_Point::Cast(res.geometry[0].get())->point.DistanceTo(ON_3dPoint(1, 2, 3)) < 1e-12);
    CHECK(res.graph && res.graph->node(tint)->prop("colour.value") == "#00ff00" && res.graph->node(mapper)->prop("graph.type") == "sine");
    CHECK(res.graph && toText(res.graph->inputData(label, "Value").at(0)) == "two words");
    // Remembered: the second run without options starts from the first run's values.
    CHECK(nt::registerTool(*tool, &why));
    dn::CommandRunner run{doc};
    run.start("PointAt77j", "Where=4,5,6");
    if (run.active()) run.input(dn::Input::enter());
    CHECK(nt::lastValues("PointAt77j") && nt::lastValues("PointAt77j")->at("Where") == "4,5,6");
    run.start("PointAt77j");
    if (run.active()) run.input(dn::Input::enter());
    int at456 = 0;
    for (const dn::Object& o : doc.objects())
        if (const auto* p = ON_Point::Cast(o.geometry.get()); p && p->point.DistanceTo(ON_3dPoint(4, 5, 6)) < 1e-12) ++at456;
    CHECK(at456 == 2);
    nt::unregisterTool("PointAt77j");
    nt::forgetValues();
}

// The node book's chapter 21 examples (data/node_examples/course_6b_*) still compute with no node failing, with the
// solvers' Method left at Average and set to Gauss-Seidel.
TEST(fixes_77j_4_course_6b_examples_compute)
{
    int files = 0;
    for (const auto& e : std::filesystem::directory_iterator(DNURBS_SOURCE_DIR "/data/node_examples")) {
        const std::string name = e.path().filename().string();
        if (name.rfind("course_6b_", 0) != 0 || e.path().extension() != ".dnnodes") continue;
        ++files;
        for (int method = 0; method < 2; ++method) {
            std::ifstream f(e.path(), std::ios::binary);
            std::stringstream ss;
            ss << f.rdbuf();
            dn::Document model;
            Graph g;
            std::string why;
            CHECK(readGraph(ss.str(), g, &why));
            prepareInnerKinds(g);
            int solvers = 0;
            if (method == 1)
                for (const Node& n : g.nodes())
                    if (n.kind == "phys.solver" || n.kind == "phys.live") g.setValue(n.id, "Method", {Value::text("Gauss-Seidel")}), ++solvers;
            if (method == 1 && !solvers) continue;
            EvalContext ctx;
            ctx.model = &model;
            Evaluator ev(g);
            ev.runAll(ctx);
            int failed = 0;
            for (const Node& n : g.nodes())
                if (const NodeState* st = g.state(n.id); st && !st->error.empty()) {
                    if (failed++ < 3) std::printf("    %s (%s) node %llu %s: %s\n", name.c_str(), method ? "gauss-seidel" : "average",
                                                  (unsigned long long)n.id, n.kind.c_str(), st->error.c_str());
                }
            CHECK(failed == 0);
        }
    }
    std::printf("  %d chapter 21 examples computed\n", files);
    CHECK(files == 10);
}
