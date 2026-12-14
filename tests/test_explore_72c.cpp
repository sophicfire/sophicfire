// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72C (docs/commands/batch72_node_ecosystem.md, "72C 设计空间"): several objectives (NSGA-II) on a ZDT1-like
// problem reach the analytic front and keep it non-dominated; picks bias the next interactive generation toward them;
// the catalogue is saved and read back (file and node props), filtered, clustered into obvious groups, and a solution
// restored from it gives the same geometry; the solver node's Front outputs; thumbnails without a renderer.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Evolve.h"
#include "core/nodes/Explore.h"
#include "core/nodes/NodeFile.h"
#include "opennurbs.h"
#include "core/Assets.h"
#include "core/SceneExport.h"
#include "testing.h"

using namespace dn::nodes;
namespace ex = dn::nodes::explore;

namespace {

std::vector<evolve::Gene> unitGenes(int n, double lo = 0, double hi = 1, int decimals = -1)
{
    std::vector<evolve::Gene> g(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) g[size_t(i)].min = lo, g[size_t(i)].max = hi, g[size_t(i)].decimals = decimals, g[size_t(i)].label = "x" + std::to_string(i + 1);
    return g;
}

std::optional<std::vector<double>> zdt1(const std::vector<double>& x)
{
    double s = 0;
    for (size_t i = 1; i < x.size(); ++i) s += x[i];
    const double g = 1 + 9 * s / double(x.size() - 1);
    const double f1 = x[0];
    return std::vector<double>{f1, g * (1 - std::sqrt(f1 / g))};
}

double nearestNorm(const std::vector<double>& a, const std::vector<std::vector<double>>& picks, const std::vector<evolve::Gene>& genes)
{
    double best = 1e300;
    for (const auto& p : picks) {
        double s = 0;
        for (size_t i = 0; i < a.size(); ++i) {
            const double d = (a[i] - p[i]) / (genes[i].max - genes[i].min);
            s += d * d;
        }
        best = std::min(best, std::sqrt(s));
    }
    return best;
}

std::shared_ptr<const ON_Geometry> boxOf(double x, double y, double z)
{
    const ON_3dPoint p[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(x, 0, 0), ON_3dPoint(x, y, 0), ON_3dPoint(0, y, 0),
                             ON_3dPoint(0, 0, z), ON_3dPoint(x, 0, z), ON_3dPoint(x, y, z), ON_3dPoint(0, y, z)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(p));
}

double numberOut(const Graph& g, NodeId id, const char* port)
{
    const NodeKind* k = g.kindOf(id);
    const int o = k ? k->outputIndex(port) : -1;
    const NodeState* s = g.state(id);
    if (!s || o < 0 || size_t(o) >= s->outputs.size() || s->outputs[size_t(o)].empty()) return NAN;
    const auto v = convert(s->outputs[size_t(o)][0], Type::Number);
    return v ? *v->asNumber() : NAN;
}

// A small mass: width W, depth D, floors F (3.5 m each) as a box standing on the ground; objectives floor area (max) and
// facade area (min); metric: the plan depth (the smaller side).
struct Mass {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    NodeId w = 0, d = 0, f = 0, solver = 0, box = 0;
    Mass()
    {
        ctx.model = &model;
        w = g.add("slider"), d = g.add("slider"), f = g.add("slider");
        auto slider = [&](NodeId id, double lo, double hi, double v, const char* name, int decimals) {
            g.setValue(id, "Min", {Value::number(lo)});
            g.setValue(id, "Max", {Value::number(hi)});
            g.setValue(id, "Value", {Value::number(v)});
            g.setProp(id, "name", name);
            g.setProp(id, "slider.decimals", std::to_string(decimals));
        };
        slider(w, 10, 60, 30, "W", 1);
        slider(d, 10, 40, 20, "D", 1);
        slider(f, 2, 20, 6, "F", 0);
        const NodeId list = g.add("list");
        g.connect(w, "Value", list, "A");
        g.connect(d, "Value", list, "B");
        g.connect(f, "Value", list, "C");
        auto expr = [&](const char* e, const char* name) {
            const NodeId x = g.add("expression");
            g.setValue(x, "Expression", {Value::text(e)});
            g.connect(w, "Value", x, "x");
            g.connect(d, "Value", x, "y");
            g.connect(f, "Value", x, "z");
            g.setProp(x, "name", name);
            return x;
        };
        const NodeId area = expr("x * y * z", "Area"), facade = expr("2 * (x + y) * z * 3.5", "Facade"), depth = expr("min(x, y)", "Depth");
        // The box: half sizes, lifted so it stands on z 0.
        const NodeId hx = g.add("expression"), hy = g.add("expression"), hz = g.add("expression");
        g.setValue(hx, "Expression", {Value::text("x / 2")});
        g.setValue(hy, "Expression", {Value::text("x / 2")});
        g.setValue(hz, "Expression", {Value::text("x * 3.5 / 2")});
        g.connect(w, "Value", hx, "x");
        g.connect(d, "Value", hy, "x");
        g.connect(f, "Value", hz, "x");
        box = g.add("sf.center_box");
        g.connect(hx, "Result", box, "X");
        g.connect(hy, "Result", box, "Y");
        g.connect(hz, "Result", box, "Z");
        solver = g.add("solver.evolve");
        g.connect(list, "List", solver, "Genome");
        g.addLink(area, "Result", solver, "Fitness");
        g.addLink(facade, "Result", solver, "Fitness");
        g.connect(depth, "Result", solver, "Metrics");
        g.connect(box, "Box", solver, "Show");
        g.setProp(solver, "evolve.goals", "max,min");
    }
    void run()
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
};

}  // namespace

TEST(explore_72c_1_pareto_zdt1)
{
    // The sort and the crowding on a hand example (all minimised).
    const std::vector<std::vector<double>> pts{{1, 5}, {2, 3}, {4, 1}, {3, 4}, {5, 5}, {2, 6}};
    const auto fronts = ex::nonDominatedSort(pts);
    CHECK(fronts.size() == 3);
    CHECK((fronts[0] == std::vector<int>{0, 1, 2}));
    CHECK(ex::dominates(pts[1], pts[3]) && !ex::dominates(pts[0], pts[1]));
    const auto cd = ex::crowdingDistance(pts, fronts[0]);
    CHECK(std::isinf(cd[0]) && std::isinf(cd[2]) && std::abs(cd[1] - (3.0 / 3 + 4.0 / 4)) < 1e-12);

    // ZDT1 on 6 genes: f2 = 1 - sqrt(f1) on the front.
    const auto genes = unitGenes(6);
    ex::ParetoSettings s;
    s.population = 60;
    s.generations = 150;
    s.seed = 7;
    const auto t0 = std::chrono::steady_clock::now();
    const ex::ParetoRecord r = ex::runPareto(s, genes, {{"f1", false}, {"f2", false}}, zdt1);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.front.size() >= 30);
    CHECK(r.evaluations > 5000 && r.evaluations <= 60 * 150);
    CHECK(int(r.frontSizes.size()) == 150);
    bool nonDominated = true;
    for (const auto& a : r.front)
        for (const auto& b : r.front)
            if (ex::dominates(a.objectives, b.objectives)) nonDominated = false;
    CHECK(nonDominated);
    double sum = 0, worst = 0, lo = 1, hi = 0;
    for (const auto& sol : r.front) {
        const double err = std::abs(sol.objectives[1] - (1 - std::sqrt(sol.objectives[0])));
        sum += err, worst = std::max(worst, err);
        lo = std::min(lo, sol.objectives[0]), hi = std::max(hi, sol.objectives[0]);
    }
    const double mean = sum / double(r.front.size());
    std::printf("  ZDT1: %zu on the front, %d computed, mean distance %.4f, worst %.4f, f1 %.3f..%.3f, %.3f s\n", r.front.size(), r.evaluations, mean,
                worst, lo, hi, secs);
    CHECK(mean < 0.02);
    CHECK(worst < 0.08);
    CHECK(lo < 0.02 && hi > 0.95);  // spread along the whole front
    // Sorted by the first objective.
    CHECK(std::is_sorted(r.front.begin(), r.front.end(), [](const ex::Solution& a, const ex::Solution& b) { return a.objectives[0] < b.objectives[0]; }));

    // A maximised objective: max -f1 is the same front (objectives read as given, not negated).
    const ex::ParetoRecord m = ex::runPareto(s, genes, {{"negf1", true}, {"f2", false}}, [](const std::vector<double>& x) -> std::optional<std::vector<double>> {
        auto v = *zdt1(x);
        v[0] = -v[0];
        return v;
    });
    double msum = 0;
    for (const auto& sol : m.front) msum += std::abs(sol.objectives[1] - (1 - std::sqrt(-sol.objectives[0])));
    CHECK(!m.front.empty() && msum / double(m.front.size()) < 0.02);
    CHECK(m.front.front().objectives[0] <= 0);

    // Seeds (earlier picks) go into the first population: a seed on the front is kept on it.
    ex::ParetoSettings sd = s;
    sd.generations = 1;
    sd.seeds = {{0.25, 0, 0, 0, 0, 0}};
    const ex::ParetoRecord one = ex::runPareto(sd, genes, {{"f1", false}, {"f2", false}}, zdt1);
    bool seedKept = false;
    for (const auto& sol : one.front) seedKept = seedKept || sol.genes == sd.seeds[0];
    CHECK(seedKept);

    // Stopped by progress.
    int calls = 0;
    const ex::ParetoRecord st = ex::runPareto(s, genes, {{"f1", false}, {"f2", false}}, zdt1, [&](int, const ex::ParetoRecord&) { return ++calls < 3; });
    CHECK(st.stopped && calls == 3);
}

TEST(explore_72c_2_interactive_breeding)
{
    const auto genes = unitGenes(4, 0, 10, 2);
    // The first generation covers each range: one sample in each tenth.
    const auto first = ex::firstGeneration(unitGenes(4, 0, 10, -1), 10, 3);  // unrounded: a sample stays in its tenth
    CHECK(first.size() == 10);
    for (size_t i = 0; i < genes.size(); ++i) {
        std::vector<int> seen(10, 0);
        for (const auto& g : first) ++seen[size_t(std::min(9.0, std::floor(g[i])))];
        CHECK(std::all_of(seen.begin(), seen.end(), [](int c) { return c == 1; }));
    }
    // Picks in one corner: the next generation stays near them.
    const std::vector<std::vector<double>> picks{{1, 1, 1.5, 2}, {2, 1.5, 1, 1}};
    const auto next = ex::breed(genes, picks, 12, 0.1, 5);
    CHECK(next.size() == 12);
    CHECK(next[0] == picks[0] && next[1] == picks[1]);  // the picks kept first
    double nearNext = 0, nearFirst = 0, meanGene = 0;
    for (const auto& g : next) nearNext += nearestNorm(g, picks, genes), meanGene += (g[0] + g[1] + g[2] + g[3]) / 4;
    for (const auto& g : first) nearFirst += nearestNorm(g, picks, genes);
    nearNext /= double(next.size());
    nearFirst /= double(first.size());
    meanGene /= double(next.size());
    std::printf("  breeding: mean distance to the picks %.3f (bred) vs %.3f (first generation); mean gene %.2f\n", nearNext, nearFirst, meanGene);
    CHECK(nearNext < 0.35 * nearFirst);
    CHECK(meanGene < 3.5);
    // Picks in the other corner: bred toward it.
    const auto far = ex::breed(genes, {{9, 9, 8.5, 9}, {8, 9.5, 9, 8}}, 12, 0.1, 5);
    double farMean = 0;
    for (const auto& g : far) farMean += (g[0] + g[1] + g[2] + g[3]) / 4;
    CHECK(farMean / 12 > 6.5);
    // Distinct children, in range, rounded to the genes' decimals.
    bool ok = true;
    for (size_t i = 0; i < next.size(); ++i) {
        for (size_t j = i + 1; j < next.size(); ++j) ok = ok && next[i] != next[j];
        for (double v : next[i]) ok = ok && v >= 0 && v <= 10 && std::abs(v * 100 - std::round(v * 100)) < 1e-6;
    }
    CHECK(ok);
    // One pick: its mutants. No pick: a first generation.
    const auto lone = ex::breed(genes, {{5, 5, 5, 5}}, 6, 0.05, 2);
    double loneD = 0;
    for (const auto& g : lone) loneD += nearestNorm(g, {{5, 5, 5, 5}}, genes);
    CHECK(lone.size() == 6 && loneD / 6 < 0.15);
    CHECK(ex::breed(genes, {}, 5, 0.1, 1).size() == 5);
}

TEST(explore_72c_3_catalogue_save_filter_cluster)
{
    ex::Catalogue c;
    c.name = "Masses";
    c.paramNames = {"W", "D"};
    c.metricNames = {"Area", "Facade", "Depth"};
    c.metricGoals = {1, -1, 0};
    std::mt19937_64 rng(11);
    std::uniform_real_distribution<double> jitter(-2, 2);
    // Two obvious groups: small squat (W, D about 12) and large (about 45).
    for (int i = 0; i < 30; ++i) {
        const double base = i % 2 ? 45 : 12;
        ex::Entry e;
        e.source = "pareto";
        e.round = 1 + i / 15;
        e.params = {base + jitter(rng), base + jitter(rng)};
        e.metrics = {e.params[0] * e.params[1], 2 * (e.params[0] + e.params[1]) * 3.5, std::min(e.params[0], e.params[1])};
        e.pareto = i % 3 == 0;
        e.picked = i == 4;
        if (i < 2) {
            auto brep = boxOf(e.params[0], e.params[1], 10);
            e.thumbnail = ex::thumbnailPng({brep}, 64);
            e.shape = ex::shapeSignature({brep});
        }
        c.add(e);
    }
    CHECK(c.entries.size() == 30 && c.nextId == 31);
    // The same params again: not added twice.
    ex::Entry dup = c.entries[3];
    CHECK(c.add(dup) == c.entries[3].id && c.entries.size() == 30);

    // Save and read back (a file of its own, and the solver node's props in a graph saved and read).
    const std::string text = ex::writeCatalogue(c);
    ex::Catalogue back;
    std::string why;
    CHECK(ex::readCatalogue(text, back, &why));
    CHECK(back.name == "Masses" && back.paramNames == c.paramNames && back.metricNames == c.metricNames && back.metricGoals == c.metricGoals);
    CHECK(back.entries.size() == 30 && back.nextId == c.nextId);
    bool same = true;
    for (size_t i = 0; i < c.entries.size(); ++i) {
        const auto &a = c.entries[i], &b = back.entries[i];
        same = same && a.id == b.id && a.params == b.params && a.metrics == b.metrics && a.round == b.round && a.pareto == b.pareto && a.picked == b.picked &&
               a.thumbnail == b.thumbnail && a.shape == b.shape;
    }
    CHECK(same);
    CHECK(!back.entries[0].thumbnail.empty() && back.entries[0].thumbnail.substr(1, 3) == "PNG");
    CHECK(!ex::readCatalogue("{\"format\": \"other\"}", back, &why) && !why.empty());
    Graph g;
    const NodeId s = g.add("solver.evolve");
    ex::storeCatalogue(g, s, c);
    Graph g2;
    CHECK(readGraph(writeGraph(g), g2));
    const ex::Catalogue fromGraph = ex::catalogueOf(*g2.node(s));
    CHECK(fromGraph.entries.size() == 30 && fromGraph.entries[1].thumbnail == c.entries[1].thumbnail);

    // Filter.
    const auto big = ex::filterIds(c, "Area > 1000", &why);
    CHECK(big.size() == 15);
    for (int id : big) CHECK(c.find(id)->params[0] > 40);
    CHECK(ex::filterIds(c, "area>1000 and Facade < 200", &why).empty());
    CHECK(ex::filterIds(c, "w <= 14, d <= 14", &why).size() <= 15);
    CHECK(ex::filterIds(c, "Depth >= 0 && Area < 1000", &why).size() == 15);
    CHECK(ex::filterIds(c, "", &why).size() == 30);
    why.clear();
    CHECK(ex::filterIds(c, "Height > 3", &why).empty() && why.find("no column Height") != std::string::npos);
    why.clear();
    CHECK(!ex::parseFilter(c, "Area is big", &why) && !why.empty());

    // Clustering separates the two groups, given k or by the silhouette.
    std::vector<int> all;
    for (const auto& e : c.entries) all.push_back(e.id);
    for (int k : {2, 0}) {
        const ex::Clusters cl = ex::cluster(c, all, k, 3);
        CHECK(cl.k == 2);
        bool split = true;
        for (size_t i = 0; i < cl.ids.size(); ++i) {
            const bool large = c.find(cl.ids[i])->params[0] > 30;
            const bool firstLarge = c.find(cl.ids[0])->params[0] > 30;
            split = split && ((cl.label[i] == cl.label[0]) == (large == firstLarge));
        }
        CHECK(split);
        CHECK(cl.sizes.size() == 2 && cl.sizes[0] == 15 && cl.sizes[1] == 15);
        CHECK(cl.silhouette > 0.7);
        CHECK(cl.representative.size() == 2 && (c.find(cl.representative[0])->params[0] > 30) != (c.find(cl.representative[1])->params[0] > 30));
    }
    ex::applyClusters(c, ex::cluster(c, all, 0, 3));
    CHECK(c.k == 2 && std::all_of(c.entries.begin(), c.entries.end(), [](const ex::Entry& e) { return e.cluster == 0 || e.cluster == 1; }));
    // Three representatives of thirty.
    CHECK(ex::representatives(c, all, 3).size() == 3);
    CHECK(ex::representatives(c, {all[0], all[1]}, 4).size() == 2);
    // A line about one.
    const std::string line = ex::entryLine(c, c.entries[4]);
    CHECK(line.find("#5") == 0 && line.find("picked") != std::string::npos && line.find("Area") != std::string::npos && line.find("(max)") != std::string::npos);
}

TEST(explore_72c_4_mass_restore_and_front_outputs)
{
    Mass m;
    m.run();
    // Two objectives into Fitness, named by their sources, goals from the node.
    const auto objs = ex::objectivesOf(m.g, m.solver);
    CHECK(objs.size() == 2 && objs[0].name == "Area" && objs[0].maximize && objs[1].name == "Facade" && !objs[1].maximize);
    CHECK(ex::objectiveValues(m.g, m.solver) == (std::vector<double>{30 * 20 * 6, 2 * 50 * 6 * 3.5}));
    const auto mv = ex::metricValues(m.g, m.solver);
    CHECK(mv.size() == 1 && mv[0].first == "Depth" && mv[0].second == 20);
    CHECK(ex::shownGeometry(m.g, m.solver).size() == 1);

    // The search on a copy, as the window does.
    std::string why;
    const auto genes = evolve::solverGenes(m.g, m.solver, &why);
    CHECK(genes.size() == 3 && genes[0].label == "W" && genes[2].decimals == 0);
    Graph copy(m.g);
    ex::ParetoSettings s;
    s.population = 20;
    s.generations = 12;
    s.seed = 2;
    const ex::ParetoRecord r = ex::runPareto(s, genes, objs, ex::graphObjectives(copy, m.solver, genes, m.ctx));
    CHECK(r.front.size() >= 5);
    // On this front a larger area always costs more facade.
    bool monotone = true;
    for (size_t i = 1; i < r.front.size(); ++i) monotone = monotone && r.front[i].objectives[0] >= r.front[i - 1].objectives[0] && r.front[i].objectives[1] >= r.front[i - 1].objectives[1] - 1e-9;
    CHECK(monotone);
    // Catalogue entries from the front (thumbnails drawn), then each restored on the user's graph: same geometry.
    ex::Catalogue c;
    CHECK(!ex::prepareCatalogue(c, genes, objs, {"Depth"}));
    CHECK(c.metricNames == (std::vector<std::string>{"Area", "Facade", "Depth"}) && c.metricGoals == (std::vector<int>{1, -1, 0}));
    for (size_t i = 0; i < r.front.size() && i < 6; ++i) {
        const ex::Evaluated ev = ex::evaluate(copy, m.solver, genes, r.front[i].genes, m.ctx);
        CHECK(ev.ok && ev.geometry.size() == 1);
        ex::Entry e = ex::makeEntry(ev, evolve::currentGenes(copy, genes), 64);
        e.source = "pareto", e.pareto = true, e.round = 1;
        CHECK(!e.thumbnail.empty() && e.metrics.size() == 3);
        c.add(e);
    }
    CHECK(ex::prepareCatalogue(c, genes, objs, {"Depth"}));  // the same columns: kept
    const std::string before = ex::shapeSignature(ex::shownGeometry(m.g, m.solver));
    for (const ex::Entry& e : c.entries) {
        evolve::setGenes(m.g, genes, e.params);
        m.run();
        CHECK(ex::shapeSignature(ex::shownGeometry(m.g, m.solver)) == e.shape);
        const auto ov = ex::objectiveValues(m.g, m.solver);
        CHECK(ov.size() == 2 && std::abs(ov[0] - e.metrics[0]) < 1e-9 && std::abs(ov[1] - e.metrics[1]) < 1e-9);
        // The box is W x D x 3.5 F.
        const ON_BoundingBox bb = ex::shownGeometry(m.g, m.solver)[0]->BoundingBox();
        CHECK(std::abs(bb.Diagonal().x - e.params[0]) < 1e-6 && std::abs(bb.Diagonal().z - 3.5 * e.params[2]) < 1e-6);
    }
    CHECK(c.entries.size() >= 2 && c.entries[0].shape != c.entries[1].shape && c.entries[0].shape != before);
    // Different genes: a catalogue's entries are dropped.
    auto other = genes;
    other.pop_back();
    CHECK(!ex::prepareCatalogue(c, other, objs, {"Depth"}) && c.entries.empty());

    // The node's outputs: Front a branch a solution, Front Genes beside it.
    std::map<std::string, std::string> props;
    ex::frontToProps(r, props);
    for (const auto& [k, v] : props) m.g.setProp(m.solver, k, v);
    m.run();
    const auto back = ex::frontFromProps(*m.g.node(m.solver));
    CHECK(back.size() == r.front.size() && back[0].objectives.size() == 2 && back[0].genes.size() == 3);
    const NodeKind* k = m.g.kindOf(m.solver);
    const int fo = k->outputIndex("Pareto Front"), go = k->outputIndex("Pareto Genes");
    CHECK(fo == 2 && go == 3);
    const NodeState* st = m.g.state(m.solver);
    CHECK(st && st->outputs[size_t(fo)].size() == 2 * r.front.size() && st->outputs[size_t(go)].size() == 3 * r.front.size());
    CHECK(st && st->trees.size() > size_t(fo) && st->trees[size_t(fo)].branches.size() == r.front.size());
    CHECK(numberOut(m.g, m.solver, "Fitness") > 0);
}

TEST(explore_72c_5_thumbnails_without_renderer)
{
    auto box = boxOf(30, 20, 21);
    const auto t0 = std::chrono::steady_clock::now();
    const std::string png = ex::thumbnailPng({box}, 96);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(png.size() > 100 && png.substr(1, 3) == "PNG");
    const auto size = dn::assets::decodePngSize(png);
    CHECK(size && size->width == 96 && size->height == 96);
    std::printf("  thumbnail 96 px: %zu bytes (compressed), %.1f ms\n", png.size(), ms);
    CHECK(png.size() < 12000);  // deflated: a stored PNG of 96 x 96 would be about 37 kB
    CHECK(ex::thumbnailPng({}, 96).empty());
    // A box seen from the fixed view fills a good part of the picture; nothing to draw, no picture.
    std::vector<dn::assets::detail::Shape> shapes(1);
    shapes[0].mesh = dn::exportMeshCached(box, 0);
    const auto im = dn::assets::detail::drawShapes(shapes, 64);
    CHECK(!im.empty() && im.opaquePixels() > 64 * 64 / 4);
    CHECK(dn::assets::detail::drawShapes({}, 64).empty());
    // One scale for a set: a box half the size covers about a quarter of the pixels the big one does.
    auto small = boxOf(15, 10, 10.5);
    const double span = ex::commonSpan({{box}, {small}});
    CHECK(std::abs(span - std::sqrt(30.0 * 30 + 20 * 20 + 21 * 21)) < 1e-9);
    std::vector<dn::assets::detail::Shape> two(1);
    two[0].mesh = dn::exportMeshCached(small, 0);
    const size_t bigPx = dn::assets::detail::drawShapes(shapes, 64, span).opaquePixels(), smallPx = dn::assets::detail::drawShapes(two, 64, span).opaquePixels();
    CHECK(smallPx > 0 && double(smallPx) / double(bigPx) > 0.15 && double(smallPx) / double(bigPx) < 0.35);
    CHECK(dn::assets::detail::drawShapes(two, 64).opaquePixels() > 2 * smallPx);  // fitted alone it fills the picture
    // base64 both ways.
    for (const std::string s : {std::string(""), std::string("a"), std::string("ab"), std::string("abc"), png}) CHECK(ex::unbase64(ex::base64(s)) == s);
}
