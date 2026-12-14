// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44E (docs/commands/nodes_wedge.md): wedging. Values typed as lists and ranges; every combination in order (the
// first parameter slowest) and seeded random samples (the same for the same seed, distinct, capped); a run computes each
// variant once and keeps it (memory and files): running again reads them, a new value computes only the new
// combinations, moving a node changes nothing, a new salt computes all again; metrics summed up (first, sum, mean of
// yes/no as a share, min, max, count); the best per metric by its goal; a variant applied back into the graph; the CSV
// and the comparison sheet (one tile a variant, one scale); Stop.
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <unistd.h>

#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/Wedge.h"
#include "testing.h"

using namespace dn::nodes;
namespace wg = dn::nodes::wedge;

namespace {

std::atomic<int> g_runs{0};

// A block: Width x 10 x Height (a box mesh), its floor area (Width * 10 * whole floors of 3), and one yes/no per floor
// (a floor passes when it is above Sill, or every floor when Flip).
void registerBlockKind()
{
    static const bool done = [] {
        NodeKind k;
        k.key = "test44e.block";
        k.name = "Block Test";
        k.category = "Test";
        k.inputs = {Port{"Height", Type::Number, {Value::number(9)}}, Port{"Width", Type::Integer, {Value::integer(10)}},
                    Port{"Flip", Type::Boolean, {Value::boolean(false)}}, Port{"Sill", Type::Number, {Value::number(5)}}};
        k.outputs = {Port{"Block", Type::Geometry}, Port{"Area", Type::Number}, Port{"Pass", Type::Boolean}};
        k.run = [](RunArgs& a, std::string&) {
            ++g_runs;
            const double h = *a.in[0][0].asNumber();
            const double w = double(*a.in[1][0].asInteger());
            const bool flip = *a.in[2][0].asBoolean();
            const double sill = *a.in[3][0].asNumber();
            auto m = std::make_shared<ON_Mesh>();
            const double x[2] = {0, w}, y[2] = {0, 10}, z[2] = {0, h};
            for (int kz = 0; kz < 2; ++kz)
                for (int ky = 0; ky < 2; ++ky)
                    for (int kx = 0; kx < 2; ++kx) m->m_V.Append(ON_3fPoint(float(x[kx]), float(y[ky]), float(z[kz])));
            const int f[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
            for (const auto& q : f) m->SetQuad(m->FaceCount(), q[0], q[1], q[2], q[3]);
            m->ComputeVertexNormals();
            a.out[0].push_back(Value::geometry(m));
            const int floors = int(std::floor(h / 3 + 1e-9));
            a.out[1].push_back(Value::number(w * 10 * floors));
            for (int i = 0; i < floors; ++i) a.out[2].push_back(Value::boolean(flip || i * 3.0 >= sill));
            return true;
        };
        addKindSource([k] { return std::vector<NodeKind>{k}; });
        return true;
    }();
    (void)done;
}

struct Fixture {
    Graph g;
    NodeId h = 0, w = 0, flip = 0, block = 0, wedge = 0, list = 0;
    Fixture()
    {
        registerBlockKind();
        h = g.add("slider");
        g.setValue(h, "Min", {Value::number(0)});
        g.setValue(h, "Max", {Value::number(60)});
        g.setValue(h, "Value", {Value::number(9)});
        g.setProp(h, "name", "H");
        w = g.add("integer");
        g.setValue(w, "Value", {Value::integer(10)});
        g.setProp(w, "name", "W");
        flip = g.add("boolean");
        g.setProp(flip, "name", "Flip");
        block = g.add("test44e.block", 300, 0);
        CHECK(g.connect(h, "Value", block, "Height"));
        CHECK(g.connect(w, "Value", block, "Width"));
        CHECK(g.connect(flip, "Value", block, "Flip"));
        list = g.add("list", 200, 200);
        CHECK(g.connect(w, "Value", list, "A"));
        CHECK(g.connect(flip, "Value", list, "B"));
        wedge = g.add("wedge", 600, 0);
        CHECK(g.connect(h, "Value", wedge, "Parameters"));
        CHECK(g.addLink(list, "List", wedge, "Parameters"));  // W and Flip through a List
        CHECK(g.connect(block, "Area", wedge, "Metrics"));
        CHECK(g.addLink(block, "Pass", wedge, "Metrics"));
        g.setProp(wedge, "wedge.values." + std::to_string(h), "9..15:3", false);  // 9, 12, 15
        g.setProp(wedge, "wedge.values." + std::to_string(w), "10, 20, 30", false);
        g.setProp(wedge, "wedge.values." + std::to_string(flip), "no, yes", false);
        g.setProp(wedge, "wedge.metric." + std::to_string(block) + ".Area", "summary=first;goal=max;label=Area", false);
        g.setProp(wedge, "wedge.metric." + std::to_string(block) + ".Pass", "summary=mean;goal=max;label=Pass rate", false);
        EvalContext ctx;
        Evaluator(g).runAll(ctx);
    }
};

std::string scratchCache()
{
    static const std::string dir = [] {
        const std::string d = (std::filesystem::temp_directory_path() / ("wedge44e_" + std::to_string(getpid()))).string();
        std::filesystem::remove_all(d);
        std::filesystem::create_directories(d);
        setenv("DNURBS_NODE_CACHE_DIR", d.c_str(), 1);
        return d;
    }();
    return dir;
}

double area(double h, double w) { return w * 10 * std::floor(h / 3 + 1e-9); }
double passRate(double h, bool flip)
{
    const int floors = int(std::floor(h / 3 + 1e-9));
    if (floors == 0) return NAN;
    int ok = 0;
    for (int i = 0; i < floors; ++i) ok += flip || i * 3.0 >= 5;
    return double(ok) / floors;
}

}  // namespace

TEST(wedge_44e_values)
{
    std::string why;
    CHECK((wg::parseValues("10, 20,30", "slider") == std::vector<double>{10, 20, 30}));
    CHECK((wg::parseValues("10..30:5", "slider") == std::vector<double>{10, 15, 20, 25, 30}));
    CHECK((wg::parseValues("0..10 step 2.5", "number") == std::vector<double>{0, 2.5, 5, 7.5, 10}));
    CHECK((wg::parseValues("30..10:3", "number") == std::vector<double>{30, 20, 10}));
    CHECK((wg::parseValues("1..4", "integer") == std::vector<double>{1, 2, 3, 4}));
    CHECK((wg::parseValues("1.4, 2.6; 3", "integer") == std::vector<double>{1, 3}));  // rounded, the repeat kept once
    CHECK((wg::parseValues("yes, no, on", "boolean") == std::vector<double>{1, 0}));
    CHECK((wg::parseValues("1, 5..9:3", "number") == std::vector<double>{1, 5, 7, 9}));
    CHECK(wg::parseValues("ten", "number", &why).empty() && why.find("ten") != std::string::npos);
    CHECK(wg::parseValues("1..5", "number", &why).empty() && why.find("step") != std::string::npos);
    CHECK(wg::parseValues("0..1:20000", "number", &why).empty() && why.find("10,000") != std::string::npos);
    CHECK(wg::valuesText({1, 0}, "boolean") == "yes, no");
    CHECK(wg::valuesText({10, 12.5}, "slider") == "10, 12.5");
    CHECK(wg::summaryFromName("average") == wg::Summary::Mean && !wg::summaryFromName("median"));
}

TEST(wedge_44e_combinations_and_sampling)
{
    Fixture f;
    std::vector<std::string> problems;
    wg::Spec s = wg::readSpec(f.g, f.wedge, &problems);
    CHECK(problems.empty());
    CHECK(s.params.size() == 3 && s.metrics.size() == 2);
    CHECK(s.params[0].node == f.h && s.params[1].node == f.w && s.params[2].node == f.flip);  // link order, through the List
    CHECK(s.params[0].label == "H" && s.params[1].kind == "integer" && s.params[2].kind == "boolean");
    CHECK(s.metrics[1].summary == wg::Summary::Mean && s.metrics[1].label == "Pass rate");
    CHECK(wg::combinationCount(s) == 18);
    CHECK((wg::combination(s, 0) == std::vector<double>{9, 10, 0}));
    CHECK((wg::combination(s, 1) == std::vector<double>{9, 10, 1}));   // the last parameter fastest
    CHECK((wg::combination(s, 2) == std::vector<double>{9, 20, 0}));
    CHECK((wg::combination(s, 17) == std::vector<double>{15, 30, 1}));
    bool capped = true;
    auto all = wg::variantIndices(s, &capped);
    CHECK(all.size() == 18 && !capped && all.front() == 0 && all.back() == 17);
    s.cap = 10;
    all = wg::variantIndices(s, &capped);
    CHECK(all.size() == 10 && capped);
    // Random: distinct, sorted, the same for a seed, another for another seed.
    s.cap = 200;
    s.random = true, s.sample = 6, s.seed = 7;
    const auto a = wg::variantIndices(s), b = wg::variantIndices(s);
    CHECK(a == b && a.size() == 6);
    CHECK(std::is_sorted(a.begin(), a.end()) && std::adjacent_find(a.begin(), a.end()) == a.end());
    s.seed = 8;
    CHECK(wg::variantIndices(s) != a);
    s.sample = 100;  // more than there are: all of them
    CHECK(wg::variantIndices(s).size() == 18);
    s.sample = 6, s.cap = 4;
    CHECK(wg::variantIndices(s, &capped).size() == 4 && capped);
    // A big space (10 parameters of 10 values: 10^10): a sample without listing them all.
    wg::Spec big;
    for (int i = 0; i < 10; ++i) {
        wg::Param p;
        p.kind = "number";
        p.values = wg::parseValues("1..10:10", "number");
        big.params.push_back(p);
    }
    big.random = true, big.sample = 50, big.seed = 3;
    CHECK(wg::combinationCount(big) == 10000000000ull);
    const auto bi = wg::variantIndices(big);
    CHECK(bi.size() == 50 && bi == wg::variantIndices(big) && bi.back() < 10000000000ull);
    // Problems said plainly: a parameter fed by a link, no metrics.
    Graph g2;
    const NodeId sl = g2.add("slider"), num = g2.add("number"), wd = g2.add("wedge");
    g2.connect(sl, "Value", num, "Value");
    g2.connect(num, "Value", wd, "Parameters");
    problems.clear();
    const auto s2 = wg::readSpec(g2, wd, &problems);
    CHECK(s2.params.empty() && problems.size() >= 2);
}

TEST(wedge_44e_run_cache_metrics)
{
    scratchCache();
    wg::clearMemoryCache();
    Fixture f;
    wg::Spec s = wg::readSpec(f.g, f.wedge);
    const auto idx = wg::variantIndices(s);
    int uncached = -1;
    wg::estimateMs(f.g, s, idx, nullptr, &uncached);
    CHECK(uncached == 18);
    Graph copy(f.g);
    EvalContext ctx;
    std::vector<wg::Variant> out;
    int told = 0;
    g_runs = 0;
    auto st = wg::run(copy, s, idx, ctx, out, [&](size_t, const wg::Variant&) { ++told; });
    CHECK(st.computed == 18 && st.cached == 0 && st.failed == 0 && !st.stopped && told == 18);
    CHECK(g_runs == 18);  // the block once a variant (nothing else follows the parameters)
    CHECK(out.size() == 18);
    bool right = true;
    for (const auto& v : out) {
        right = right && v.metrics.size() == 2 && v.metrics[0] && std::fabs(*v.metrics[0] - area(v.values[0], v.values[1])) < 1e-9;
        right = right && v.metrics[1] && std::fabs(*v.metrics[1] - passRate(v.values[0], v.values[2] > 0.5)) < 1e-9;
        right = right && v.shown.size() == 1 && !v.cached && v.error.empty();  // only the block is geometry
        ON_BoundingBox bb;
        if (!v.shown.empty()) v.shown[0]->GetBoundingBox(bb, false);
        right = right && std::fabs(bb.m_max.z - v.values[0]) < 1e-6 && std::fabs(bb.m_max.x - v.values[1]) < 1e-6;
    }
    CHECK(right);
    // The copy went back to the values it started with; the graph itself never changed.
    CHECK(*copy.inputData(f.h, "Value")[0].asNumber() == 9 && *f.g.inputData(f.h, "Value")[0].asNumber() == 9);
    // The best: area largest at H 15, W 30; pass rate 1 first reached by H 9 W 10 with Flip.
    const auto best = wg::bestPerMetric(s, out);
    CHECK(best.size() == 2 && out[size_t(best[0])].values[0] == 15 && out[size_t(best[0])].values[1] == 30);
    CHECK(*out[size_t(best[1])].metrics[1] == 1.0 && best[1] == 1);
    // Minimise the area instead: the smallest.
    s.metrics[0].maximize = false;
    CHECK(out[size_t(wg::bestPerMetric(s, out)[0])].values == (std::vector<double>{9, 10, 0}));
    s.metrics[0].maximize = true;
    // Summaries from the kept numbers, no recompute: the pass list's count is the floors.
    s.metrics[1].summary = wg::Summary::Count;
    wg::summarizeAll(s, out[5]);
    CHECK(*out[5].metrics[1] == std::floor(out[5].values[0] / 3 + 1e-9));
    s.metrics[1].summary = wg::Summary::Min;
    wg::summarizeAll(s, out[0]);  // H 9: floors at 0, 3, 6 against a sill of 5: no, no, yes
    CHECK(*out[0].metrics[1] == 0);
    s.metrics[1].summary = wg::Summary::Mean;

    // Again: all read back (memory), nothing computed.
    std::vector<wg::Variant> again;
    g_runs = 0;
    st = wg::run(copy, s, idx, ctx, again);
    CHECK(st.computed == 0 && st.cached == 18 && g_runs == 0 && again.size() == 18 && again[7].cached);
    CHECK(again[7].metrics == out[7].metrics && again[7].shown.size() == 1);
    // From the files (a new session): the same.
    wg::clearMemoryCache();
    CHECK(wg::memoryCacheSize() == 0);
    again.clear();
    st = wg::run(copy, s, idx, ctx, again);
    CHECK(st.cached == 18 && g_runs == 0 && *again[11].metrics[0] == *out[11].metrics[0] && again[11].shown.size() == 1);
    CHECK(std::filesystem::exists(wg::variantFile(again[3].key)));
    // Moving a node changes no key.
    f.g.move(f.block, 999, -50);
    CHECK(wg::variantKey(f.g, s, out[4].values) == out[4].key);
    // A new value for W: only the six new combinations are computed.
    f.g.setProp(f.wedge, "wedge.values." + std::to_string(f.w), "10, 20, 30, 40", false);
    s = wg::readSpec(f.g, f.wedge);
    const auto idx2 = wg::variantIndices(s);
    CHECK(idx2.size() == 24);
    wg::estimateMs(f.g, s, idx2, nullptr, &uncached);
    CHECK(uncached == 6);
    Graph copy2(f.g);
    again.clear();
    g_runs = 0;
    st = wg::run(copy2, s, idx2, ctx, again);
    CHECK(st.computed == 6 && st.cached == 18 && g_runs == 6);
    // A change in the graph itself (the sill): every key is new.
    f.g.setValue(f.block, "Sill", {Value::number(4)});
    CHECK(wg::variantKey(f.g, s, again[0].values) != again[0].key);
    // A new salt (Clear Cache): computed again.
    f.g.setValue(f.block, "Sill", {Value::number(5)});
    f.g.setProp(f.wedge, "wedge.salt", "x1", false);
    s = wg::readSpec(f.g, f.wedge);
    CHECK(wg::variantKey(f.g, s, again[0].values) != again[0].key);
}

TEST(wedge_44e_stop_apply_csv_sheet)
{
    scratchCache();
    wg::clearMemoryCache();
    Fixture f;
    f.g.setProp(f.wedge, "wedge.salt", "stop-test", false);
    wg::Spec s = wg::readSpec(f.g, f.wedge);
    const auto idx = wg::variantIndices(s);
    Graph copy(f.g);
    EvalContext ctx;
    std::vector<wg::Variant> out;
    std::atomic<bool> stop{false};
    auto st = wg::run(copy, s, idx, ctx, out, [&](size_t k, const wg::Variant&) {
        if (k == 2) stop = true;
    }, &stop);
    CHECK(st.stopped && out.size() == 3 && st.computed == 3);
    stop = false;
    out.clear();
    st = wg::run(copy, s, idx, ctx, out, {}, &stop);
    CHECK(!st.stopped && st.cached == 3 && st.computed == 15);

    // Apply variant 13 (H 15, W 10, Flip yes): the graph computes to its metrics.
    const wg::Variant& v = out[13];
    CHECK((v.values == std::vector<double>{15, 10, 1}));
    std::string why;
    CHECK(wg::apply(f.g, s, v, &why));
    CHECK(f.g.node(f.flip)->values.at("Value")[0].asBoolean() && *f.g.node(f.flip)->values.at("Value")[0].asBoolean());
    CHECK(f.g.node(f.w)->values.at("Value")[0].asInteger() && *f.g.node(f.w)->values.at("Value")[0].asInteger() == 10);
    Evaluator(f.g).runAll(ctx);
    CHECK(*f.g.state(f.block)->outputs[1][0].asNumber() == *v.metrics[0]);
    CHECK(f.g.node(f.wedge)->prop("wedge.applied") == "13");
    CHECK(f.g.state(f.wedge)->outputs[0].size() == 1 && *f.g.state(f.wedge)->outputs[0][0].asInteger() == 14);
    wg::Variant wrong = v;
    wrong.values.pop_back();
    CHECK(!wg::apply(f.g, s, wrong, &why) && !why.empty());

    // CSV: a header and a row a variant; the best named.
    const std::string c = wg::csv(s, out);
    CHECK(c.rfind("variant,H,W,Flip,Area (first),Pass rate (mean),best,cached,ms,error\n", 0) == 0);
    CHECK(std::count(c.begin(), c.end(), '\n') == 19);
    CHECK(c.find("\n17,15,30,no,1500,0.6,Area,") != std::string::npos);
    CHECK(c.find(",Pass rate,") != std::string::npos);

    // The sheet: a tile a variant, in one scale; the bands name the values and the metrics, the best marked.
    const auto sh = wg::sheet(s, out);
    CHECK(sh.tiles.size() == 18);
    CHECK(sh.tiles[0].title == "H 9 \xC2\xB7 W 10 \xC2\xB7 FLIP NO");  // card 46C: " · " between
    CHECK(sh.tiles[16].caption.find("Area 1500 ▲") != std::string::npos);
    CHECK(sh.tiles[0].number == "01" && sh.tiles[17].number == "18");
    CHECK(sh.width > 0 && sh.height > 0 && sh.scale > 0);
    int drawn = 0;
    for (const auto& t : sh.tiles) {
        int polys = 0;
        for (const auto& it : t.items) polys += it.kind == dn::DiagramItem::Kind::Polygon;
        drawn += polys > 0;
    }
    CHECK(drawn == 18);
    CHECK(dn::checkDiagram(sh).textBandClear);
    const std::string svg = dn::diagramSvg(sh);
    CHECK(svg.find("FLIP YES") != std::string::npos);

    // The definition written back as props reads the same.
    s.params[0].text = "9, 18";
    s.random = true, s.sample = 5, s.seed = 11, s.cap = 50;
    s.metrics[0].summary = wg::Summary::Sum, s.metrics[0].maximize = false;
    wg::writeSpecProps(f.g, s);
    const wg::Spec back = wg::readSpec(f.g, f.wedge);
    CHECK(back.params[0].values == (std::vector<double>{9, 18}) && back.random && back.sample == 5 && back.seed == 11 && back.cap == 50);
    CHECK(back.metrics[0].summary == wg::Summary::Sum && !back.metrics[0].maximize && back.metrics[0].label == "Area");
    // The file keeps it all (an old reader would keep the unknown kind's props too).
    Graph read;
    CHECK(readGraph(writeGraph(f.g), read));
    const wg::Spec again = wg::readSpec(read, f.wedge);
    CHECK(again.params.size() == 3 && again.metrics.size() == 2 && again.sample == 5);
}
