// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41D (docs/commands/diagram.md, section 10): one small site analysed by the Environment pack's own nodes (sun,
// shadow, radiation, wind, sight lines) wired to its diagram kinds, drawn as four analysis sheets in the diagram grammar
// and, for comparison, as plain heat maps. No window.
// Usage: dnurbs_analysis_render OUTDIR [hour]   (hour: the sun's local time on 21 March, default 15)
// Writes analysis.{png,svg,pdf}, heatmap.{png,svg,pdf}, one PNG per sheet, and compare.png (the two sets side by side).
#include <unistd.h>

#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "DiagramPaint.h"
#include "core/AnalysisSetup.h"
#include "core/DiagramAnalysis.h"
#include "core/File3dm.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/ScriptNode.h"

using namespace dn;
using namespace dn::nodes;
using P = ON_3dPoint;

namespace {

std::shared_ptr<const ON_Geometry> box(double x0, double y0, double x1, double y1, double h)
{
    ON_3dPoint c[8] = {P(x0, y0, 0), P(x1, y0, 0), P(x1, y1, 0), P(x0, y1, 0), P(x0, y0, h), P(x1, y0, h), P(x1, y1, h), P(x0, y1, h)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

// The ground grid the radiation is measured on: quads of `cell`, facing up.
std::shared_ptr<ON_Mesh> ground(double x0, double y0, double x1, double y1, double cell)
{
    auto m = std::make_shared<ON_Mesh>();
    const int nx = int(std::lround((x1 - x0) / cell)), ny = int(std::lround((y1 - y0) / cell));
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) m->m_V.Append(ON_3fPoint(float(x0 + i * cell), float(y0 + j * cell), 0.f));
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int a = j * (nx + 1) + i;
            m->SetQuad(m->m_F.Count(), a, a + 1, a + nx + 2, a + nx + 1);
        }
    m->ComputeVertexNormals();
    return m;
}

double seconds(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }

// Card 41F: what the Analysis command does, without the window: two buildings and their surroundings (in model units
// of 1/unitsPerMetre m), the setup's defaults, the hidden graph computed, four sheets. Writes analysis41f.{png,svg,pdf}
// and analysis41f_1..4.png.
int renderSetup41f(const QString& out, double unitsPerMetre, double hour)
{
    const double u = unitsPerMetre;
    auto boxU = [&](double x0, double y0, double x1, double y1, double h) { return box(x0 * u, y0 * u, x1 * u, y1 * u, h * u); };
    AnalysisSetup setup;
    setup.metersPerUnit = 1 / u;
    setup.hour = hour;
    setup.buildings = {boxU(10, 30, 62, 46, 24), boxU(70, 12, 88, 30, 54)};
    for (const auto& b : {std::array<double, 5>{-38, 4, -14, 40, 15}, {-38, 50, -14, 86, 24}, {0, 76, 44, 96, 12}, {54, 74, 96, 94, 20},
                          {114, 8, 136, 40, 10}, {114, 52, 138, 84, 28}, {8, -36, 58, -16, 9}, {70, -38, 106, -18, 16}})
        setup.context.push_back(boxU(b[0], b[1], b[2], b[3], b[4]));
    const std::filesystem::path user = std::filesystem::temp_directory_path() / ("sf41f_render_" + std::to_string(::getpid()));
    std::filesystem::create_directories(user);
    setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    loadNodePacks(user.string(), {});
    Graph g;
    const AnalysisGraph ag = buildAnalysisGraph(setup, g);
    if (!ag.ok) {
        std::printf("graph: %s\n", ag.error.c_str());
        return 1;
    }
    const auto t0 = std::chrono::steady_clock::now();
    std::string why;
    double lastShown = -1;
    runAnalysisGraph(g, ag, nullptr, [&](double f, const std::string& what) {
        if (f - lastShown >= 0.1) std::printf("  %3.0f%% %s\n", 100 * f, what.c_str()), lastShown = f;
    }, &why);
    std::printf("graph (%zu nodes) computed in %.1f s%s%s\n", ag.nodes.size(), seconds(t0), why.empty() ? "" : ": ", why.c_str());
    std::vector<DiagramObject> masses;
    for (const auto& b : setup.buildings) masses.push_back(DiagramObject{b, {}, {}, {}, 0});
    for (const auto& b : setup.context) masses.push_back(DiagramObject{b, "context", {}, {}, 0});
    const AnalysisRequest rq = analysisRequestFor(setup, g, ag, masses);
    const auto t1 = std::chrono::steady_clock::now();
    const DiagramSheet sh = buildAnalysisDiagram(rq);
    const DiagramCheck c = checkAnalysisDiagram(sh, rq);
    size_t items = 0;
    for (const auto& t : sh.tiles) items += t.items.size();
    std::printf("%zu sheets, %zu items, drawn in %.0f ms, checks %s\n", sh.tiles.size(), items, seconds(t1) * 1000, c.ok() ? "ok" : "FAILED");
    for (const auto& p : c.problems) std::printf("  %s\n", p.c_str());
    for (const QString& ext : {QStringLiteral("svg"), QStringLiteral("pdf"), QStringLiteral("png")}) {
        QString w;
        if (!writeDiagramFile(sh, out + QStringLiteral("/analysis41f.") + ext, &w)) std::printf("%s: %s\n", qPrintable(ext), qPrintable(w));
    }
    const QImage all = diagramImage(sh, 2);
    for (const auto& t : sh.tiles)
        all.copy(int(t.x * 2), int(t.y * 2), int(t.w * 2), int(t.h * 2)).save(out + QStringLiteral("/analysis41f_") + QString::number(t.index + 1) + QStringLiteral(".png"));
    std::filesystem::remove_all(user);
    unloadNativePacks();
    return c.ok() && sh.tiles.size() == 4 ? 0 : 1;
}

// Card 42A: a small residential estate (six slabs in three rows, the back row taller, a street of blocks to the south)
// with sunlight to the code, radiation on the buildings and the year's wind. Writes estate42a.{png,svg,pdf},
// estate42a_1..n.png and estate42a_table.tsv.
int renderEstate42a(const QString& out, int quality, bool heat)
{
    AnalysisSetup setup;
    setup.sun = setup.field = setup.wind = setup.sight = false;
    setup.sunlightCode = setup.facadeRadiation = setup.annualWind = true;
    setup.quality = quality;
    setup.heatMap = heat;
    setup.windSpeed = 3.2;
    setup.windFrequencies = {9, 6, 5, 8, 10, 7, 5, 4, 3, 3, 4, 5, 6, 6, 9, 10};  // a monsoon year: north in winter, south-east in summer
    setup.windDirections = 16;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 2; ++col) {
            const double x0 = col * 66, y0 = row * 38;
            setup.buildings.push_back(box(x0, y0, x0 + 54, y0 + 12, row == 2 ? 45 : 33));
        }
    for (const auto& b : {std::array<double, 5>{-50, -46, -8, -30, 18}, {4, -46, 52, -30, 24}, {66, -46, 120, -30, 15}, {150, 0, 170, 50, 30},
                          {150, 60, 172, 96, 21}, {-52, 40, -30, 100, 12}})
        setup.context.push_back(box(b[0], b[1], b[2], b[3], b[4]));
    const std::filesystem::path user = std::filesystem::temp_directory_path() / ("sf42a_render_" + std::to_string(::getpid()));
    std::filesystem::create_directories(user);
    setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    loadNodePacks(user.string(), {});
    Graph g;
    const AnalysisGraph ag = buildAnalysisGraph(setup, g);
    if (!ag.ok) {
        std::printf("graph: %s\n", ag.error.c_str());
        return 1;
    }
    const auto t0 = std::chrono::steady_clock::now();
    std::string why;
    double lastShown = -1;
    runAnalysisGraph(g, ag, nullptr, [&](double f, const std::string& what) {
        if (f - lastShown >= 0.1) std::printf("  %3.0f%% %s (%.1f s)\n", 100 * f, what.c_str(), seconds(t0)), lastShown = f;
    }, &why);
    std::printf("graph (%zu nodes) computed in %.1f s; sunlight %.2f s (%zu points), %zu facade patches%s%s\n", ag.nodes.size(), seconds(t0),
                ag.extras->sunlight.seconds, ag.extras->sunlight.samples.size(), ag.extras->patches.rings.size(), why.empty() ? "" : ": ", why.c_str());
    std::vector<DiagramObject> masses;
    for (const auto& b : setup.buildings) masses.push_back(DiagramObject{b, {}, {}, {}, 0});
    for (const auto& b : setup.context) masses.push_back(DiagramObject{b, "context", {}, {}, 0});
    const AnalysisRequest rq = analysisRequestFor(setup, g, ag, masses);
    const auto t1 = std::chrono::steady_clock::now();
    const DiagramSheet sh = buildAnalysisDiagram(rq);
    const DiagramCheck c = checkAnalysisDiagram(sh, rq);
    size_t items = 0;
    for (const auto& t : sh.tiles) items += t.items.size();
    std::printf("%zu sheets, %zu items, drawn in %.0f ms, checks %s\n", sh.tiles.size(), items, seconds(t1) * 1000, c.ok() ? "ok" : "FAILED");
    for (const auto& p : c.problems) std::printf("  %s\n", p.c_str());
    const QString name = heat ? QStringLiteral("estate42a_heat") : QStringLiteral("estate42a");
    for (const QString& ext : {QStringLiteral("svg"), QStringLiteral("pdf"), QStringLiteral("png")}) {
        QString w;
        if (!writeDiagramFile(sh, out + u'/' + name + u'.' + ext, &w)) std::printf("%s: %s\n", qPrintable(ext), qPrintable(w));
    }
    const QImage all = diagramImage(sh, 2);
    for (const auto& t : sh.tiles)
        all.copy(int(t.x * 2), int(t.y * 2), int(t.w * 2), int(t.h * 2)).save(out + u'/' + name + u'_' + QString::number(t.index + 1) + QStringLiteral(".png"));
    if (FILE* f = std::fopen((out + u'/' + name + QStringLiteral("_table.tsv")).toLocal8Bit().constData(), "w")) {
        std::fputs(sunlightTable(ag.extras->sunlight).c_str(), f);
        std::fclose(f);
    }
    std::filesystem::remove_all(user);
    unloadNativePacks();
    return c.ok() ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    initOpenNurbs();
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s OUTDIR [hour]\n", argv[0]);
        return 2;
    }
    const QString out = QString::fromLocal8Bit(argv[1]);
    QDir().mkpath(out);
    loadDiagramFonts();
    if (argc > 2 && std::string(argv[2]) == "estate") return renderEstate42a(out, argc > 3 ? std::atoi(argv[3]) : 2, argc > 4 && std::string(argv[4]) == "heat");
    if (argc > 2 && std::string(argv[2]) == "setup") return renderSetup41f(out, argc > 3 ? std::atof(argv[3]) : 1.0, argc > 4 ? std::atof(argv[4]) : 15.0);
    const double hour = argc > 2 ? std::atof(argv[2]) : 15;

    // ---- the site: a lot of 120 x 96 m, five masses, surrounding blocks.
    std::vector<DiagramObject> masses;
    auto mass = [&](std::shared_ptr<const ON_Geometry> g, const std::string& role = {}) { masses.push_back(DiagramObject{std::move(g), role, {}, {}, 0}); };
    mass(box(8, 56, 52, 72, 18));   // the north bar
    mass(box(8, 24, 22, 56, 18));   // its west wing
    mass(box(70, 46, 86, 62, 45));  // the tower
    mass(box(38, 10, 96, 20, 12));  // the south slab
    mass(box(30, 30, 44, 42, 6));   // the pavilion
    for (const auto& b : {std::array<double, 5>{-40, 10, -16, 40, 15}, {-40, 50, -16, 84, 24}, {-6, 100, 40, 118, 12}, {52, 100, 96, 116, 20},
                          {126, 14, 146, 46, 10}, {126, 58, 148, 90, 28}, {10, -40, 60, -18, 9}, {72, -42, 110, -20, 16}})
        mass(box(b[0], b[1], b[2], b[3], b[4]), "context");
    std::vector<std::shared_ptr<const ON_Geometry>> buildings;
    for (const auto& m : masses) buildings.push_back(m.geometry);
    const ON_BoundingBox site(P(0, 0, 0), P(120, 96, 0));

    // ---- the graph: the pack's analysis nodes wired to its diagram nodes.
    const std::filesystem::path user = std::filesystem::temp_directory_path() / ("sf41d_render_" + std::to_string(::getpid()));
    std::filesystem::create_directories(user);
    setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    loadNodePacks(user.string(), {});
    Graph g;
    auto geom = [&](NodeId n, const char* in, const std::vector<std::shared_ptr<const ON_Geometry>>& gs) {
        Data d;
        for (const auto& x : gs) d.push_back(Value::geometry(x));
        g.setValue(n, in, d);
    };
    auto num = [&](NodeId n, const char* in, double v) { g.setValue(n, in, {Value::number(v)}); };
    auto inte = [&](NodeId n, const char* in, long long v) { g.setValue(n, in, {Value::integer(v)}); };
    auto link = [&](NodeId a, const char* o, NodeId b, const char* i) {
        std::string why;
        if (!g.connect(a, o, b, i, &why)) std::printf("link %s -> %s: %s\n", o, i, why.c_str());
    };
    const double lat = 31.2, lon = 121.5, tz = 8;
    // Sun.
    const NodeId pos = g.add("native:Environment/sun.position");
    num(pos, "Latitude", lat), num(pos, "Longitude", lon), num(pos, "Time Zone", tz);
    inte(pos, "Month", 3), inte(pos, "Day", 21), num(pos, "Hour", hour);
    const NodeId path = g.add("native:Environment/sun.path");
    num(path, "Latitude", lat), num(path, "Longitude", lon), num(path, "Time Zone", tz);
    inte(path, "Start Month", 3), inte(path, "Start Day", 21), inte(path, "End Month", 3), inte(path, "End Day", 21);
    const NodeId shadow = g.add("native:Environment/sun.shadow");
    geom(shadow, "Geometry", {buildings.begin(), buildings.begin() + 5});
    link(pos, "Vector", shadow, "Sun");
    const NodeId dsun = g.add("native:Environment/diagram.sun");
    link(shadow, "Outlines", dsun, "Shadows");
    link(pos, "Vector", dsun, "Sun");
    link(path, "Day Arcs", dsun, "Day Arcs");
    link(path, "Points", dsun, "Sun Points");
    char when[32];
    std::snprintf(when, sizeof when, "3/21 %02d:%02d", int(hour), int(std::lround((hour - std::floor(hour)) * 60)));
    g.setValue(dsun, "Label", {Value::text(when)});
    // Radiation over a year, from a simple clear sky (no weather file needed for the demonstration).
    std::vector<Value> dni, dhi;
    for (int h = 0; h < 8760; ++h) {
        const double n = h / 24 + 1, t = h % 24 + 0.5;
        const double dec = 23.45 * std::sin(2 * ON_PI * (284 + n) / 365) * ON_PI / 180, w = 15 * (t - 12) * ON_PI / 180, phi = lat * ON_PI / 180;
        const double s = std::sin(phi) * std::sin(dec) + std::cos(phi) * std::cos(dec) * std::cos(w);
        dni.push_back(Value::number(s > 0.02 ? 0.55 * 900 * std::exp(-0.16 / s) : 0));  // 0.55: clouds, on average
        dhi.push_back(Value::number(s > 0 ? 40 + 110 * s : 0));
    }
    const NodeId rad = g.add("native:Environment/solar.radiation");
    geom(rad, "Mesh", {ground(site.m_min.x, site.m_min.y, site.m_max.x, site.m_max.y, 2)});
    geom(rad, "Context", buildings);
    num(rad, "Latitude", lat), num(rad, "Longitude", lon), num(rad, "Time Zone", tz);
    g.setValue(rad, "Direct Normal", dni);
    g.setValue(rad, "Diffuse Horizontal", dhi);
    inte(rad, "Sky Density", 1);
    num(rad, "Albedo", 0);
    const NodeId dfield = g.add("native:Environment/diagram.field");
    geom(dfield, "Mesh", {ground(site.m_min.x, site.m_min.y, site.m_max.x, site.m_max.y, 2)});
    link(rad, "Values", dfield, "Values");
    g.setValue(dfield, "Quantity", {Value::text("radiation")});
    // Wind from the south-west.
    const NodeId wind = g.add("native:Environment/wind.field");
    geom(wind, "Buildings", buildings);
    num(wind, "Direction", 225), num(wind, "Speed", 7);
    inte(wind, "Quality", 2);
    const NodeId stream = g.add("native:Environment/wind.streamlines");
    link(wind, "Points", stream, "Points");
    link(wind, "Vectors", stream, "Vectors");
    {  // seeds over the whole site as well as along the upwind edge, so the lee is drawn too
        Data seeds;
        for (double y = 4; y < 96; y += 9)
            for (double x = 4; x < 120; x += 9) seeds.push_back(Value::point(P(x + 3 * std::sin(y), y, 1.5)));
        g.setValue(stream, "Seeds", seeds);
    }
    const NodeId dwind = g.add("native:Environment/diagram.wind");
    link(wind, "Points", dwind, "Points");
    link(wind, "Vectors", dwind, "Vectors");
    link(wind, "Speeds", dwind, "Speeds");
    link(wind, "Ratios", dwind, "Ratios");
    link(stream, "Streamlines", dwind, "Streamlines");
    link(stream, "Speeds", dwind, "Line Speeds");
    link(stream, "Counts", dwind, "Counts");
    // Sight lines: two places on the ground look at the river edge to the north and at the tower's top.
    const NodeId sight = g.add("native:Environment/view.lines");
    g.setValue(sight, "Points", {Value::point(P(30, 6, 1.6)), Value::point(P(104, 30, 1.6))});
    Data targets;
    for (int k = 0; k <= 8; ++k) targets.push_back(Value::point(P(6 + k * 13.5, 92, 1.6)));
    g.setValue(sight, "Targets", targets);
    geom(sight, "Obstacles", {buildings.begin(), buildings.begin() + 5});
    const NodeId dsight = g.add("native:Environment/diagram.sight");
    link(sight, "Visible", dsight, "Visible");
    link(sight, "Blocked", dsight, "Blocked");

    const auto t0 = std::chrono::steady_clock::now();
    {
        EvalContext ctx;
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    std::printf("graph computed in %.1f s\n", seconds(t0));
    for (const NodeId n : {pos, path, shadow, rad, wind, stream, sight, dsun, dfield, dwind, dsight}) {
        const NodeState* s = g.state(n);
        if (s && !s->error.empty()) std::printf("node %s: %s\n", g.node(n)->kind.c_str(), s->error.c_str());
        if (s) std::printf("  %-36s %7.0f ms\n", g.node(n)->kind.c_str(), s->ms);
    }
    const auto layers = analysisLayersFromGraph(g);
    std::printf("%zu analysis layers in the graph\n", layers.size());

    auto sheetOf = [&](const std::string& type) {
        AnalysisSheet s;
        for (const auto& l : layers)
            if (l.layer.type == type) s.layers.push_back(l.layer);
        return s;
    };
    AnalysisRequest rq;
    rq.masses = masses;
    rq.site = site;
    {
        AnalysisSheet sun = sheetOf("sun");
        sun.kind = "sun";
        AnalysisSheet radiation = sheetOf("field");
        radiation.kind = "radiation";
        AnalysisSheet w = sheetOf("wind");
        w.kind = "wind";
        w.view = DiagramViewKind::Plan;
        AnalysisSheet s = sheetOf("sight");
        s.kind = "sight";
        s.view = DiagramViewKind::Plan;
        rq.sheets = {sun, radiation, w, s};
    }
    int bad = 0;
    auto write = [&](const QString& name, const AnalysisRequest& r) {
        const auto t1 = std::chrono::steady_clock::now();
        const DiagramSheet sh = buildAnalysisDiagram(r);
        const double ms = seconds(t1) * 1000;
        const DiagramCheck c = checkAnalysisDiagram(sh, r);
        size_t items = 0;
        for (const auto& t : sh.tiles) items += t.items.size();
        std::printf("%s: %zu tiles, %zu items, drawn in %.0f ms, checks %s\n", qPrintable(name), sh.tiles.size(), items, ms, c.ok() ? "ok" : "FAILED");
        for (const auto& p : c.problems) std::printf("  %s\n", p.c_str());
        if (!c.ok()) ++bad;
        for (const QString& ext : {QStringLiteral("svg"), QStringLiteral("pdf"), QStringLiteral("png")}) {
            QString why;
            if (!writeDiagramFile(sh, out + u'/' + name + u'.' + ext, &why)) std::printf("%s.%s: %s\n", qPrintable(name), qPrintable(ext), qPrintable(why)), ++bad;
        }
        // One PNG per sheet.
        const QImage all = diagramImage(sh, 2);
        for (const auto& t : sh.tiles)
            all.copy(int(t.x * 2), int(t.y * 2), int(t.w * 2), int(t.h * 2)).save(out + u'/' + name + u'_' + QString::number(t.index + 1) + QStringLiteral(".png"));
        return all;
    };
    const QImage a = write(QStringLiteral("analysis"), rq);
    AnalysisRequest hq = rq;
    for (auto& s : hq.sheets) s.heatMap = true;
    const QImage h = write(QStringLiteral("heatmap"), hq);
    // Side by side: the diagrams left, the heat maps right.
    {
        const int pad = 40, head = 70;
        QImage c(a.width() + h.width() + 3 * pad, std::max(a.height(), h.height()) + head + pad, QImage::Format_RGB32);
        c.fill(QColor(236, 236, 232));
        QPainter p(&c);
        p.drawImage(pad, head, a);
        p.drawImage(2 * pad + a.width(), head, h);
        QFont f;
        f.setPixelSize(30);
        p.setFont(f);
        p.setPen(QColor(40, 40, 40));
        p.drawText(pad, 48, QStringLiteral("Diagram grammar (41D)"));
        p.drawText(2 * pad + a.width(), 48, QStringLiteral("Plain heat maps"));
        p.end();
        c.save(out + QStringLiteral("/compare.png"));
    }
    std::filesystem::remove_all(user);
    unloadNativePacks();
    return bad ? 1 : 0;
}
