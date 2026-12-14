// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41D (docs/commands/diagram.md, section 10): analysis results drawn in the diagram grammar.
//  - analysis_41d_superlevel: the marching-squares regions (a bump: one ring of the right area; a ring-shaped field: two).
//  - analysis_41d_band_edges: round, rising band edges inside the values' range.
//  - analysis_41d_layer_json: a layer through its JSON text and back; what is and is not a layer.
//  - analysis_41d_first_hit: where a sight line first meets a mass.
//  - analysis_41d_sheets: four sheets from made-up layers: the grammar's rules (band clear, red only for windy arrows and
//    blocked dashes), one hue a ramp, bands under the masses, legend + scale bar + north arrow in every band; the heat-map
//    version is the only one with rainbow cells.
//  - analysis_41d_nodes: the Environment pack's diagram kinds fed by its analysis kinds; a changed sun hour changes the
//    layer and the drawing; bad inputs fail plainly.
#include <unistd.h>

#include <cmath>
#include <filesystem>
#include <set>

#include "core/DiagramAnalysis.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/ScriptNode.h"
#include "testing.h"

using namespace dn;
using P = ON_3dPoint;

namespace {

std::shared_ptr<const ON_Geometry> box41d(double x0, double y0, double x1, double y1, double h)
{
    ON_3dPoint c[8] = {P(x0, y0, 0), P(x1, y0, 0), P(x1, y1, 0), P(x0, y1, 0), P(x0, y0, h), P(x1, y0, h), P(x1, y1, h), P(x0, y1, h)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

double area41d(const std::vector<ON_2dPoint>& r)
{
    double a = 0;
    for (size_t i = 0; i < r.size(); ++i) {
        const auto& p = r[i];
        const auto& q = r[(i + 1) % r.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return std::fabs(a) / 2;
}

double hue41d(const DiagramColor& c)
{
    const double r = c.r / 255.0, g = c.g / 255.0, b = c.b / 255.0;
    const double mx = std::max({r, g, b}), mn = std::min({r, g, b});
    if (mx - mn < 1e-6) return -1;
    double h = mx == r ? std::fmod((g - b) / (mx - mn), 6.0) : mx == g ? (b - r) / (mx - mn) + 2 : (r - g) / (mx - mn) + 4;
    h *= 60;
    return h < 0 ? h + 360 : h;
}

// Made-up layers on a 100 x 80 site with two masses.
AnalysisRequest made41d()
{
    AnalysisRequest rq;
    rq.masses = {DiagramObject{box41d(20, 30, 40, 50, 20), "", {}, {}, 0}, DiagramObject{box41d(60, 20, 75, 60, 40), "", {}, {}, 0}};
    rq.site = ON_BoundingBox(P(0, 0, 0), P(100, 80, 0));
    AnalysisLayer sun;
    sun.type = "sun";
    sun.sun = ON_3dVector(-0.5, -0.6, 0.6);
    sun.lines = {{P(20, 30, 0), P(40, 30, 0), P(60, 55, 0), P(40, 55, 0), P(20, 30, 0)}};
    sun.centre = P(0, 0, 0);
    std::vector<P> arc;
    for (int k = 0; k <= 24; ++k) {
        const double a = ON_PI * k / 24;
        arc.push_back(P(100 * std::cos(a), -40 * std::sin(a), 90 * std::sin(a)));
    }
    sun.arcs = {arc};
    sun.label = "3/21 15:00";
    AnalysisLayer field;
    field.type = "field";
    field.quantity = "radiation";
    field.unit = "kWh/m²";
    for (int j = 0; j < 40; ++j)
        for (int i = 0; i < 50; ++i) {
            const double x = 1 + 2 * i, y = 1 + 2 * j;
            field.points.push_back(P(x, y, 0));
            field.values.push_back(300 + 900 * std::exp(-((x - 80) * (x - 80) + (y - 20) * (y - 20)) / 900.0) + 2 * y);
        }
    AnalysisLayer wind;
    wind.type = "wind";
    for (int j = 0; j < 40; ++j)
        for (int i = 0; i < 50; ++i) {
            const double x = 1 + 2 * i, y = 1 + 2 * j;
            const double s = 3 + 7 * std::exp(-((y - 65) * (y - 65)) / 40.0);
            wind.points.push_back(P(x, y, 1.5));
            wind.values.push_back(s);
            wind.ratios.push_back(s / 5);
            wind.vectors.push_back(ON_3dVector(s, 0, 0));
        }
    for (int k = 0; k < 8; ++k) {
        std::vector<P> l;
        std::vector<double> v;
        for (int i = 0; i <= 50; ++i) l.push_back(P(2 * i, 5 + 10 * k, 1.5)), v.push_back(3 + 7 * std::exp(-((5 + 10 * k - 65.0) * (5 + 10 * k - 65)) / 40.0));
        wind.lines.push_back(l);
        wind.lineValues.push_back(v);
    }
    AnalysisLayer sight;
    sight.type = "sight";
    sight.lines = {{P(10, 5, 1.6), P(10, 75, 1.6)}};
    sight.lines2 = {{P(50, 5, 1.6), P(68, 75, 1.6)}};
    AnalysisSheet a, b, c, d;
    a.layers = {sun}, b.layers = {field}, c.layers = {wind}, d.layers = {sight};
    a.kind = "sun", b.kind = "radiation", c.kind = "wind", d.kind = "sight";
    c.view = d.view = DiagramViewKind::Plan;
    rq.sheets = {a, b, c, d};
    return rq;
}

}  // namespace

TEST(analysis_41d_superlevel)
{
    // A round bump of radius 1 at level 0.5 (value 1 - r^2): a disc of area pi * 0.5.
    const int n = 81;
    std::vector<double> g(size_t(n * n));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const double x = -2 + 4.0 * i / (n - 1), y = -2 + 4.0 * j / (n - 1);
            g[size_t(j * n + i)] = 1 - (x * x + y * y);
        }
    const double d = 4.0 / (n - 1);
    auto rings = analysisSuperlevel(g, n, n, -2, -2, d, d, 0.5);
    CHECK(rings.size() == 1);
    if (!rings.empty()) CHECK(std::fabs(area41d(rings[0]) - ON_PI * 0.5) < 0.01);
    CHECK(analysisSuperlevel(g, n, n, -2, -2, d, d, 1.5).empty());
    // A ring-shaped field (high between radius 0.5 and 1.5): an outer and an inner ring.
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const double x = -2 + 4.0 * i / (n - 1), y = -2 + 4.0 * j / (n - 1);
            g[size_t(j * n + i)] = 1 - std::fabs(std::sqrt(x * x + y * y) - 1);
        }
    rings = analysisSuperlevel(g, n, n, -2, -2, d, d, 0.5);
    CHECK(rings.size() == 2);
    double total = 0;
    for (const auto& r : rings) total += area41d(r);
    CHECK(std::fabs(total - (ON_PI * 2.25 + ON_PI * 0.25)) < 0.03);
    // A field above the level everywhere: one ring along the border.
    std::fill(g.begin(), g.end(), 2.0);
    rings = analysisSuperlevel(g, n, n, -2, -2, d, d, 0.5);
    CHECK(rings.size() == 1);
    if (!rings.empty()) CHECK(std::fabs(area41d(rings[0]) - 16) < 1e-6);
}

TEST(analysis_41d_band_edges)
{
    std::vector<double> v;
    for (int i = 0; i <= 1000; ++i) v.push_back(250 + i);
    const auto e = analysisBandEdges(v, 5);
    CHECK(e.size() == 4);
    for (size_t i = 0; i < e.size(); ++i) {
        CHECK(e[i] > 250 && e[i] < 1250);
        CHECK(std::fabs(e[i] / 50 - std::round(e[i] / 50)) < 1e-9);  // round numbers
        if (i) CHECK(e[i] > e[i - 1]);
    }
    CHECK(analysisBandEdges({}, 5).empty());
    CHECK(analysisBandEdges({3, 3, 3}, 5).size() == 1);
}

TEST(analysis_41d_layer_json)
{
    AnalysisLayer l;
    l.type = "wind";
    l.unit = "m/s";
    l.points = {P(1, 2, 3), P(4.5, 5, 6)};
    l.values = {2.5, 7};
    l.vectors = {ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0)};
    l.lines = {{P(0, 0, 0), P(1, 1, 0)}};
    l.lineValues = {{1, 2}};
    l.sun = ON_3dVector(0, -1, 1);
    const std::string t = analysisLayerJson(l);
    CHECK(isAnalysisLayerText(t));
    CHECK(isAnalysisLayerText("  " + t));
    CHECK(!isAnalysisLayerText("{\"type\":\"wind\"}"));
    CHECK(!isAnalysisLayerText("hello"));
    const auto r = parseAnalysisLayer(t);
    CHECK(r.has_value());
    if (r) {
        CHECK(r->type == "wind" && r->unit == "m/s");
        CHECK(r->points.size() == 2 && r->points[1].DistanceTo(P(4.5, 5, 6)) < 1e-9);
        CHECK(r->values.size() == 2 && r->values[0] == 2.5);
        CHECK(r->vectors.size() == 2 && r->lines.size() == 1 && r->lineValues.size() == 1 && r->lineValues[0].size() == 2);
        CHECK(r->sun.IsValid() && std::fabs(r->sun.z - 1) < 1e-9);
    }
    std::string why;
    CHECK(!parseAnalysisLayer("{\"sophicfire_diagram_layer\":1}", &why) && !why.empty());
    CHECK(!parseAnalysisLayer("not json", &why));
}

TEST(analysis_41d_first_hit)
{
    const auto tris = analysisTriangles({DiagramObject{box41d(10, -5, 20, 5, 10), "", {}, {}, 0}});
    CHECK(tris.size() == 12);
    const P h = analysisFirstHit(P(0, 0, 2), P(30, 0, 2), tris);
    CHECK(h.IsValid() && std::fabs(h.x - 10) < 1e-9);
    CHECK(!analysisFirstHit(P(0, 10, 2), P(30, 10, 2), tris).IsValid());
    CHECK(!analysisFirstHit(P(0, 0, 2), P(9, 0, 2), tris).IsValid());
    // Context blocks do not block (they are not in the triangles).
    CHECK(analysisTriangles({DiagramObject{box41d(10, -5, 20, 5, 10), "context", {}, {}, 0}}).empty());
}

TEST(analysis_41d_sheets)
{
    const AnalysisRequest rq = made41d();
    const DiagramSheet sh = buildAnalysisDiagram(rq);
    CHECK(sh.tiles.size() == 4);
    const AnalysisStyle as = analysisStyleFor(diagramStyle());
    CHECK(std::fabs(sh.width - 2 * as.width) < 1e-9 && std::fabs(sh.height - 2 * as.height) < 1e-9);
    const DiagramCheck c = checkAnalysisDiagram(sh, rq);
    for (const auto& p : c.problems) std::printf("  %s\n", p.c_str());
    CHECK(c.ok());
    const DiagramColor red = diagramStyle().color("op");
    for (const auto& t : sh.tiles) {
        // Every band: title, caption, a legend, a scale bar and a north arrow.
        int legend = 0, scale = 0, north = 0, heat = 0, firstBand = -1, firstFill = -1;
        bool titled = false;
        for (size_t i = 0; i < t.items.size(); ++i) {
            const auto& it = t.items[i];
            if (it.layer == "legend") ++legend;
            if (it.role == "scale") ++scale;
            if (it.role == "north") ++north;
            if (it.role == "heat") ++heat;
            if (it.layer == "text" && it.text == t.title) titled = true;
            if (it.role == "band" && firstBand < 0) firstBand = int(i);
            if (it.layer == "fill" && firstFill < 0) firstFill = int(i);
            if (it.layer == "legend" || it.layer == "text") CHECK(it.box().m_min.y >= t.drawingBottom - 1e-6);
            // Red: only the windy arrows (filled) and the blocked part of a view (dashed).
            if (it.kind != DiagramItem::Kind::Text && it.fill && it.fillColor == red && it.fillOpacity > 0.3) CHECK(it.role == "arrow_red");
            if (it.stroke && it.strokeColor == red) CHECK(!it.dash.empty());
        }
        CHECK(titled && legend >= 4 && scale == 2 && north == 1 && heat == 0);
        if (firstBand >= 0) CHECK(firstFill > firstBand);  // bands under the masses
    }
    // Radiation: 5 bands, one hue (yellow), contours, no mesh lines.
    {
        std::set<std::string> fills;
        int contours = 0;
        for (const auto& it : sh.tiles[1].items) {
            if (it.role == "band") {
                fills.insert(it.fillColor.hex());
                const double h = hue41d(it.fillColor);
                CHECK(h >= 35 && h <= 55);
                CHECK(!it.stroke);
            }
            if (it.role == "contour") ++contours;
        }
        CHECK(fills.size() == 5);
        CHECK(contours >= 4);
    }
    // Sun: shadow, wedge, sun path and the sun.
    {
        int shadow = 0, path = 0, sun = 0;
        for (const auto& it : sh.tiles[0].items) {
            shadow += it.role == "shadow";
            path += it.role == "sunpath";
            sun += it.role == "sun";
        }
        CHECK(shadow == 1 && path == 1 && sun >= 3);
    }
    // Wind: dashes of streamlines, wider where faster; red arrows where windy (the band along y 65).
    {
        AnalysisRequest wq = rq;  // alone, so the sheet's projection is this tile's (a plan)
        wq.sheets = {rq.sheets[2]};
        const DiagramSheet ws = buildAnalysisDiagram(wq);
        double thin = 1e9, thick = 0;
        int arrows = 0;
        for (const auto& it : ws.tiles[0].items) {
            if (it.role == "stream") thin = std::min(thin, it.width), thick = std::max(thick, it.width);
            if (it.role == "arrow_red" && it.layer == "analysis") {
                ++arrows;
                const ON_BoundingBox b = it.box();
                const ON_2dPoint lo = ws.project(ws.tiles[0], P(0, 50, 0)), hi = ws.project(ws.tiles[0], P(0, 80, 0));
                CHECK(b.m_min.y > hi.y - 8 && b.m_max.y < lo.y + 8);
            }
        }
        CHECK(thick > 2 * thin);
        CHECK(arrows >= 4);
    }
    // Sight: the blocked line splits at the tall mass: a seen part, then red dashes.
    {
        int seen = 0, blocked = 0;
        for (const auto& it : sh.tiles[3].items) seen += it.role == "seen", blocked += it.role == "blocked";
        CHECK(seen == 2 && blocked == 1);
    }
    // The plain heat maps for comparison: rainbow cells with mesh lines.
    AnalysisRequest hq = rq;
    for (auto& s : hq.sheets) s.heatMap = true;
    const DiagramSheet hs = buildAnalysisDiagram(hq);
    int heat = 0;
    std::set<int> hues;
    for (const auto& it : hs.tiles[1].items)
        if (it.role == "heat") ++heat, hues.insert(int(hue41d(it.fillColor) / 60));
    CHECK(heat > 500 && hues.size() >= 4);
    // SVG keeps the layers.
    const std::string svg = diagramSvg(sh);
    CHECK(svg.find("SUN") != std::string::npos && svg.find("kWh") != std::string::npos);
}

TEST(analysis_41d_nodes)
{
    using namespace dn::nodes;
    namespace fs = std::filesystem;
    const fs::path user = fs::temp_directory_path() / ("sf41d_" + std::to_string(::getpid()));
    fs::remove_all(user);
    fs::create_directories(user);
    setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    loadNodePacks(user.string(), {});
    bool loaded = false;
    for (const NativePackStatus& s : nativePacks())
        if (s.name == "Environment") loaded = s.loaded;
    CHECK(loaded);
    Graph g;
    const auto b = box41d(20, 20, 40, 40, 30);
    const NodeId pos = g.add("native:Environment/sun.position");
    CHECK(pos != 0);
    g.setValue(pos, "Hour", {Value::number(10)});
    const NodeId shadow = g.add("native:Environment/sun.shadow");
    g.setValue(shadow, "Geometry", {Value::geometry(b)});
    CHECK(g.connect(pos, "Vector", shadow, "Sun"));
    const NodeId ds = g.add("native:Environment/diagram.sun");
    CHECK(ds != 0);
    CHECK(g.connect(shadow, "Outlines", ds, "Shadows"));
    CHECK(g.connect(pos, "Vector", ds, "Sun"));
    const NodeId sight = g.add("native:Environment/view.lines");
    g.setValue(sight, "Points", {Value::point(P(30, 0, 1.6))});
    g.setValue(sight, "Targets", {Value::point(P(30, 60, 1.6)), Value::point(P(75, 60, 1.6))});
    g.setValue(sight, "Obstacles", {Value::geometry(b)});
    const NodeId dv = g.add("native:Environment/diagram.sight");
    CHECK(g.connect(sight, "Visible", dv, "Visible"));
    CHECK(g.connect(sight, "Blocked", dv, "Blocked"));
    const NodeId df = g.add("native:Environment/diagram.field");
    g.setValue(df, "Points", {Value::point(P(0, 0, 0)), Value::point(P(10, 0, 0)), Value::point(P(0, 10, 0))});
    g.setValue(df, "Values", {Value::number(1), Value::number(2), Value::number(3)});
    auto run = [&] {
        EvalContext ctx;
        Evaluator ev(g);
        ev.runAll(ctx);
    };
    run();
    for (const NodeId n : {pos, shadow, ds, sight, dv, df}) {
        const NodeState* s = g.state(n);
        CHECK(s && s->error.empty());
        if (s && !s->error.empty()) std::printf("  %s: %s\n", g.node(n)->kind.c_str(), s->error.c_str());
    }
    auto layers = analysisLayersFromGraph(g);
    CHECK(layers.size() == 3);
    AnalysisLayer sun10, sightL;
    for (const auto& l : layers) {
        if (l.layer.type == "sun") {
            sun10 = l.layer;
            CHECK(l.node == ds);
        }
        if (l.layer.type == "sight") sightL = l.layer;
    }
    CHECK(sun10.sun.IsValid() && !sun10.lines.empty());
    CHECK(sightL.lines.size() == 1 && sightL.lines2.size() == 1);
    // A changed hour: the layer and the drawing follow.
    g.setValue(pos, "Hour", {Value::number(15)});
    run();
    layers = analysisLayersFromGraph(g);
    AnalysisLayer sun15;
    for (const auto& l : layers)
        if (l.layer.type == "sun") sun15 = l.layer;
    CHECK(sun15.sun.IsValid() && (sun15.sun - sun10.sun).Length() > 0.1);
    auto shadowBox = [&](const AnalysisLayer& l) {
        AnalysisRequest rq;
        rq.masses = {DiagramObject{b, "", {}, {}, 0}};
        rq.site = ON_BoundingBox(P(-20, -20, 0), P(80, 80, 0));
        AnalysisSheet s;
        s.kind = "sun";
        s.layers = {l};
        rq.sheets = {s};
        const DiagramSheet sh = buildAnalysisDiagram(rq);
        ON_BoundingBox bb;
        for (const auto& it : sh.tiles.front().items)
            if (it.role == "shadow") bb.Union(it.box());
        return bb;
    };
    const ON_BoundingBox a = shadowBox(sun10), c = shadowBox(sun15);
    CHECK(a.IsValid() && c.IsValid() && a.m_min.DistanceTo(c.m_min) + a.m_max.DistanceTo(c.m_max) > 5);
    // Bad inputs fail plainly: values that do not match the points; thresholds that fall.
    g.setValue(df, "Values", {Value::number(1)});
    run();
    CHECK(g.state(df) && !g.state(df)->error.empty());
    g.setValue(df, "Values", {Value::number(1), Value::number(2), Value::number(3)});
    g.setValue(df, "Thresholds", {Value::number(5), Value::number(2)});
    run();
    CHECK(g.state(df) && !g.state(df)->error.empty());
    g.setValue(df, "Thresholds", {Value::number(1.5), Value::number(std::nan(""))});
    run();
    CHECK(g.state(df) && !g.state(df)->error.empty());
    unloadNativePacks();
    setBuiltInNativePackFolders({});
    loadNodePacks(user.string(), {});
    fs::remove_all(user);
}
