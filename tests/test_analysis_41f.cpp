// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41F (docs/commands/diagram.md, section 11): the Analysis command's hidden graph and the two 41D taste fixes.
//  - analysis_41f_site: the analysed ground round the buildings (margin, flat at their foot); default sight points on it.
//  - analysis_41f_graph: two buildings and their surroundings -> the Environment pack's nodes and diagram kinds, computed
//    with a rising progress that ends at 1; four sheets that pass the checks; the same scene in millimetres gives the same
//    drawing (layers scaled back to model units).
//  - analysis_41f_stop: Stop during the run: false, "stopped", quickly.
//  - analysis_41f_refs: the node editor's version takes the buildings from one Pick from Model node holding their UUIDs.
//  - analysis_41f_wind_calm: streamlines end where the wind is calm (the lee is left to the comfort tint).
//  - analysis_41f_sun_hidden: the sun path behind a tower is drawn dashed and faint; in front of it, solid.
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <filesystem>

#include "core/AnalysisSetup.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/ScriptNode.h"
#include "testing.h"
#include "timing.h"

using namespace dn;
using P = ON_3dPoint;
#define CHECK_NEAR(a, b, tol) CHECK(std::abs(double(a) - double(b)) <= (tol))

namespace {

std::shared_ptr<const ON_Geometry> box41f(double x0, double y0, double x1, double y1, double h, double u = 1)
{
    ON_3dPoint c[8] = {P(x0, y0, 0), P(x1, y0, 0), P(x1, y1, 0), P(x0, y1, 0), P(x0, y0, h), P(x1, y0, h), P(x1, y1, h), P(x0, y1, h)};
    for (auto& p : c) p = P(p.x * u, p.y * u, p.z * u);
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

AnalysisSetup scene41f(double u = 1)
{
    AnalysisSetup s;
    s.metersPerUnit = 1 / u;
    s.buildings = {box41f(10, 30, 62, 46, 24, u), box41f(70, 12, 88, 30, 54, u)};
    s.context = {box41f(-38, 4, -14, 40, 15, u), box41f(0, 76, 44, 96, 12, u), box41f(114, 8, 136, 40, 10, u)};
    s.quality = 1;
    return s;
}

bool loadPack41f()
{
    namespace fs = std::filesystem;
    static bool done = false, loaded = false;
    if (done) return loaded;
    done = true;
    const fs::path user = fs::temp_directory_path() / ("sf41f_" + std::to_string(::getpid()));
    fs::create_directories(user);
    nodes::setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    nodes::loadNodePacks(user.string(), {});
    for (const nodes::NativePackStatus& s : nodes::nativePacks())
        if (s.name == "Environment") loaded = s.loaded;
    return loaded;
}

std::vector<DiagramObject> masses41f(const AnalysisSetup& s)
{
    std::vector<DiagramObject> m;
    for (const auto& b : s.buildings) m.push_back(DiagramObject{b, {}, {}, {}, 0});
    for (const auto& b : s.context) m.push_back(DiagramObject{b, "context", {}, {}, 0});
    return m;
}

}  // namespace

TEST(analysis_41f_site)
{
    AnalysisSetup s = scene41f();
    const ON_BoundingBox site = analysisSiteFor(s);
    // Buildings span 10..88 x 12..46: a fifth of 78 = 15.6 m round them, at their foot.
    CHECK_NEAR(site.m_min.x, 10 - 15.6, 1e-6);
    CHECK_NEAR(site.m_max.y, 46 + 15.6, 1e-6);
    CHECK_NEAR(site.m_min.z, 0, 1e-9);
    CHECK_NEAR(site.m_max.z, 0, 1e-9);
    std::vector<P> eyes, targets;
    analysisDefaultSight(s, site, eyes, targets);
    CHECK(eyes.size() == 2);
    CHECK(targets.size() == 9);
    for (const auto& p : eyes) CHECK(site.IsPointIn(P(p.x, p.y, 0)) && std::abs(p.z - 1.6) < 1e-9);
    // In millimetres: the same ground, a thousand times larger; the margin's 15 m floor in model units.
    AnalysisSetup mm = scene41f(1000);
    const ON_BoundingBox sm = analysisSiteFor(mm);
    CHECK_NEAR(sm.m_min.x, 1000 * site.m_min.x, 1e-3);
    mm.buildings = {box41f(0, 0, 2, 2, 3, 1000)};
    CHECK_NEAR(analysisSiteFor(mm).m_min.x, -15000, 1e-3);
}

TEST(analysis_41f_graph)
{
    using namespace dn::nodes;
    CHECK(loadPack41f());
    AnalysisSetup s = scene41f();
    Graph g;
    const AnalysisGraph ag = buildAnalysisGraph(s, g);
    CHECK(ag.ok);
    CHECK(ag.sun && ag.field && ag.wind && ag.sight);
    double wsum = 0;
    for (const auto& [id, w] : ag.weight) wsum += w;
    CHECK_NEAR(wsum, 1, 1e-9);
    double last = -1, top = 0;
    bool rising = true;
    std::string why;
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(runAnalysisGraph(g, ag, nullptr, [&](double f, const std::string&) {
        rising = rising && f >= last - 1e-9;
        last = f, top = std::max(top, f);
    }, &why));
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("analysis_41f_graph: %zu nodes in %.1f s %s\n", ag.nodes.size(), secs, why.c_str());
    CHECK(why.empty());
    CHECK(rising);
    CHECK_NEAR(top, 1, 1e-6);
    const AnalysisRequest rq = analysisRequestFor(s, g, ag, masses41f(s));
    CHECK(rq.sheets.size() == 4);
    if (rq.sheets.size() == 4) {
        CHECK(rq.sheets[0].kind == "sun" && rq.sheets[1].kind == "hours" && rq.sheets[2].kind == "wind" && rq.sheets[3].kind == "sight");
        CHECK(rq.sheets[2].view == DiagramViewKind::Plan);
        CHECK(!rq.sheets[1].layers[0].values.empty());
        double hmax = 0;
        for (double v : rq.sheets[1].layers[0].values) hmax = std::max(hmax, v);
        CHECK(hmax > 5 && hmax < 13);  // 21 March: about 12 hours of daylight at most
        CHECK(rq.sheets[3].layers[0].lines2.size() > 0);  // the tower blocks some views
    }
    const DiagramSheet sh = buildAnalysisDiagram(rq);
    CHECK(sh.tiles.size() == 4);
    const DiagramCheck c = checkAnalysisDiagram(sh, rq);
    for (const auto& p : c.problems) std::printf("  %s\n", p.c_str());
    CHECK(c.ok());

    // The same scene in millimetres: the sun layer's shadow comes back in model units (a thousand times the metres').
    AnalysisSetup mm = scene41f(1000);
    mm.field = mm.wind = mm.sight = false;
    Graph gm;
    const AnalysisGraph am = buildAnalysisGraph(mm, gm);
    CHECK(am.ok);
    CHECK(runAnalysisGraph(gm, am, nullptr, {}, &why));
    const AnalysisRequest rm = analysisRequestFor(mm, gm, am, masses41f(mm));
    CHECK(rm.sheets.size() == 1);
    if (rm.sheets.size() == 1 && rq.sheets.size() == 4) {
        const auto& a = rq.sheets[0].layers[0].lines;
        const auto& b = rm.sheets[0].layers[0].lines;
        CHECK(a.size() == b.size());
        if (!a.empty() && a.size() == b.size() && !a[0].empty() && a[0].size() == b[0].size()) CHECK(b[0][0].DistanceTo(P(a[0][0].x * 1000, a[0][0].y * 1000, a[0][0].z * 1000)) < 1);
        CHECK(rm.sheets[0].layers[0].centre.DistanceTo(P(rq.sheets[0].layers[0].centre.x * 1000, rq.sheets[0].layers[0].centre.y * 1000, 0)) < 1);
    }
    // Nothing asked for: refused plainly.
    AnalysisSetup none = scene41f();
    none.sun = none.field = none.wind = none.sight = false;
    Graph gn;
    const AnalysisGraph an = buildAnalysisGraph(none, gn);
    CHECK(!an.ok && !an.error.empty() && gn.nodes().empty());
}

TEST(analysis_41f_stop)
{
    using namespace dn::nodes;
    CHECK(loadPack41f());
    AnalysisSetup s = scene41f();
    s.sun = s.field = s.sight = false;
    s.quality = 3;
    Graph g;
    const AnalysisGraph ag = buildAnalysisGraph(s, g);
    CHECK(ag.ok);
    std::atomic<bool> cancel{false};
    std::string why;
    const auto t0 = std::chrono::steady_clock::now();
    const bool ok = runAnalysisGraph(g, ag, &cancel, [&](double f, const std::string&) {
        if (f > 0.02) cancel = true;
    }, &why);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("analysis_41f_stop: stopped after %.2f s\n", secs);
    CHECK(!ok);
    CHECK(why == "stopped");
    CHECK(secs < testing::loadScaled(20));
}

TEST(analysis_41f_refs)
{
    using namespace dn::nodes;
    CHECK(loadPack41f());
    AnalysisSetup s = scene41f();
    s.buildingRefs = {"{11111111-1111-1111-1111-111111111111}", "{22222222-2222-2222-2222-222222222222}"};
    s.contextRefs = {"{33333333-3333-3333-3333-333333333333}"};
    Graph g;
    const AnalysisGraph ag = buildAnalysisGraph(s, g, true, 500, 100);
    CHECK(ag.ok);
    int picks = 0;
    NodeId pick = 0;
    for (const Node& n : g.nodes())
        if (n.kind == kPickKind) ++picks, pick = n.id;
    CHECK(picks == 1);
    if (pick) {
        CHECK(g.node(pick)->refs.size() == 3);
        CHECK(g.node(pick)->x >= 500);
        // Every input that takes the buildings is linked to it, none holds geometry of its own.
        int fed = 0;
        for (const Link& l : g.links())
            if (l.from == pick) ++fed;
        CHECK(fed == 4);  // shadow, sun hours, wind, sight (radiation off)
        for (const Node& n : g.nodes())
            for (const auto& [name, d] : n.values)
                for (const auto& v : d) CHECK(!v.asGeometry());
    }
}

TEST(analysis_41f_wind_calm)
{
    // A field fast in its south half (8 m/s) and calm in its north half (1 m/s); lines run west to east through both.
    AnalysisRequest rq;
    rq.site = ON_BoundingBox(P(0, 0, 0), P(100, 80, 0));
    AnalysisLayer w;
    w.type = "wind";
    for (int j = 0; j < 40; ++j)
        for (int i = 0; i < 50; ++i) {
            const double x = 1 + 2 * i, y = 1 + 2 * j, s = y < 40 ? 8 : 1;
            w.points.push_back(P(x, y, 1.5)), w.values.push_back(s), w.ratios.push_back(s / 6), w.vectors.push_back(ON_3dVector(s, 0, 0));
        }
    for (int k = 0; k < 16; ++k) {
        const double y = 2.5 + 5 * k, s = y < 40 ? 8 : 1;
        std::vector<P> l;
        std::vector<double> v;
        for (int i = 0; i <= 100; ++i) l.push_back(P(i, y, 1.5)), v.push_back(s);
        w.lines.push_back(l), w.lineValues.push_back(v);
    }
    AnalysisSheet sh;
    sh.kind = "wind", sh.view = DiagramViewKind::Plan, sh.layers = {w};
    rq.sheets = {sh};
    const DiagramSheet d = buildAnalysisDiagram(rq);
    CHECK(d.tiles.size() == 1);
    if (d.tiles.empty()) return;
    const auto& t = d.tiles[0];
    // The calm half in sheet units (plan: y down), a little inside its edge.
    const ON_2dPoint a = d.project(t, P(0, 42, 0)), b = d.project(t, P(100, 80, 0));
    const double ylo = std::min(a.y, b.y), yhi = std::max(a.y, b.y);
    int fast = 0, calm = 0;
    for (const auto& it : t.items)
        if (it.role == "stream")
            for (const auto& r : it.rings)
                for (const auto& p : r) (p.y > ylo && p.y < yhi ? calm : fast)++;
    std::printf("analysis_41f_wind_calm: %d stream points in the fast half, %d in the calm half\n", fast, calm);
    CHECK(fast > 50);
    CHECK(calm == 0);
    CHECK(checkAnalysisDiagram(d, rq).ok());
}

TEST(analysis_41f_sun_hidden)
{
    // A tall wall across the site; the sun is in the south, so the drawing looks from the north and the path is behind it.
    AnalysisRequest rq;
    rq.site = ON_BoundingBox(P(0, 0, 0), P(100, 80, 0));
    rq.masses = {DiagramObject{box41f(-10, 45, 110, 52, 110), "", {}, {}, 0}};
    AnalysisLayer sun;
    sun.type = "sun";
    sun.sun = ON_3dVector(0.3, -0.7, 0.55);
    sun.centre = P(50, 40, 0);
    std::vector<P> arc;
    for (int k = 0; k <= 72; ++k) {
        const double a = ON_PI * k / 72;
        arc.push_back(P(50 + 100 * std::cos(a), 40 - 60 * std::sin(a), 80 * std::sin(a)));
    }
    sun.arcs = {arc};
    sun.points = {arc[18], arc[36], arc[54]};
    AnalysisSheet sh;
    sh.kind = "sun", sh.layers = {sun};
    rq.sheets = {sh};
    const DiagramSheet d = buildAnalysisDiagram(rq);
    CHECK(d.tiles.size() == 1);
    if (d.tiles.empty()) return;
    int seen = 0, hidden = 0;
    for (const auto& it : d.tiles[0].items) {
        if (it.role == "sunpath") ++seen;
        if (it.role == "sunpath_hidden") {
            ++hidden;
            CHECK(!it.dash.empty());
        }
    }
    std::printf("analysis_41f_sun_hidden: %d seen runs, %d hidden runs\n", seen, hidden);
    CHECK(seen >= 1);
    CHECK(hidden >= 1);
    // Without the wall the whole path is seen.
    rq.masses.clear();
    const DiagramSheet d2 = buildAnalysisDiagram(rq);
    int hidden2 = 0;
    for (const auto& it : d2.tiles[0].items) hidden2 += it.role == "sunpath_hidden";
    CHECK(hidden2 == 0);
}
