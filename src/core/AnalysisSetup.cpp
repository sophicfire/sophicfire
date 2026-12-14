// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41F: the Analysis command's graph (AnalysisSetup.h).
#include "core/AnalysisSetup.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/CountLimit.h"
#include "core/TerrainField.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeKinds.h"

namespace dn {

using namespace dn::nodes;

namespace {

constexpr const char* kPack = "native:Environment/";

std::shared_ptr<const ON_Geometry> inMetres(const std::shared_ptr<const ON_Geometry>& g, double s)
{
    if (!g || s == 1) return g;
    ON_Geometry* d = g->Duplicate();
    if (!d) return g;
    d->Transform(ON_Xform::DiagonalTransformation(s));
    return std::shared_ptr<const ON_Geometry>(d);
}

ON_3dPoint scaled(const ON_3dPoint& p, double s) { return p.IsValid() ? ON_3dPoint(p.x * s, p.y * s, p.z * s) : p; }

}  // namespace

std::shared_ptr<const Terrain> analysisGround(const ON_Geometry& g, double cell)
{
    ON_Mesh mesh;
    if (const auto* m = ON_Mesh::Cast(&g)) {
        mesh = *m;
    } else {
        std::shared_ptr<const ON_Geometry> sp(&g, [](const ON_Geometry*) {});
        for (const auto& t : geometryTriangles({sp})) {
            const int v = mesh.m_V.Count();
            for (const auto& p : t) mesh.SetVertex(mesh.m_V.Count(), p);
            mesh.SetTriangle(mesh.m_F.Count(), v, v + 1, v + 2);
        }
    }
    if (mesh.FaceCount() < 1) return nullptr;
    tfield::FitSettings fs;
    const ON_BoundingBox b = mesh.BoundingBox();
    // About a million points at most (Terrain's limit): a coarser grid for a huge ground.
    const double area = std::max(1e-12, (b.m_max.x - b.m_min.x) * (b.m_max.y - b.m_min.y));
    fs.cell = std::max(cell, std::sqrt(area / 6e5));
    auto t = tfield::fromMesh(mesh, fs);
    if (!t || !t->valid()) return nullptr;
    return std::make_shared<const Terrain>(std::move(*t));
}

ON_BoundingBox analysisSiteFor(const AnalysisSetup& setup)
{
    if (setup.site.IsValid()) return setup.site;
    ON_BoundingBox b;
    for (const auto& g : setup.buildings)
        if (g) g->GetBoundingBox(b, true);
    if (!b.IsValid())
        for (const auto& g : setup.context)
            if (g) g->GetBoundingBox(b, true);
    const double m = 1 / std::max(1e-12, setup.metersPerUnit);  // one metre in model units
    if (!b.IsValid()) return ON_BoundingBox(ON_3dPoint(-50 * m, -50 * m, 0), ON_3dPoint(50 * m, 50 * m, 0));
    const double size = std::max(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y);
    const double pad = std::max(15 * m, 0.2 * size);
    ON_BoundingBox s(ON_3dPoint(b.m_min.x - pad, b.m_min.y - pad, b.m_min.z), ON_3dPoint(b.m_max.x + pad, b.m_max.y + pad, b.m_min.z));
    return s;
}

void analysisDefaultSight(const AnalysisSetup& setup, const ON_BoundingBox& site, std::vector<ON_3dPoint>& eyes, std::vector<ON_3dPoint>& targets)
{
    const double m = 1 / std::max(1e-12, setup.metersPerUnit);
    const double z = site.m_min.z + 1.6 * m, w = site.m_max.x - site.m_min.x, h = site.m_max.y - site.m_min.y;
    eyes = {ON_3dPoint(site.m_min.x + 0.25 * w, site.m_min.y + 0.05 * h, z), ON_3dPoint(site.m_min.x + 0.85 * w, site.m_min.y + 0.05 * h, z)};
    targets.clear();
    for (int k = 0; k <= 8; ++k) targets.push_back(ON_3dPoint(site.m_min.x + w * (0.05 + 0.9 * k / 8), site.m_min.y + 0.96 * h, z));
}

void scaleAnalysisLayer(AnalysisLayer& l, double s)
{
    if (s == 1) return;
    for (auto* ls : {&l.lines, &l.lines2, &l.arcs})
        for (auto& line : *ls)
            for (auto& p : line) p = scaled(p, s);
    for (auto& p : l.points) p = scaled(p, s);
    for (auto& p : l.hits) p = scaled(p, s);
    l.centre = scaled(l.centre, s);
}

SunlightParams sunlightParamsOf(const AnalysisSetup& s)
{
    SunlightParams p;
    p.latitude = s.latitude, p.longitude = s.longitude, p.timeZone = s.timeZone, p.north = s.north;
    p.metersPerUnit = s.metersPerUnit;
    p.required = s.sunlightHours;
    p.sill = s.sill, p.floorHeight = s.floorHeight, p.spacing = s.sampleSpacing;
    p.stepMinutes = s.quality <= 1 ? 5 : s.quality >= 3 ? 1 : 2;
    std::string day;
    if (const SunlightStandard* st = sunlightStandard(s.sunlightDay)) {
        p.month = st->month, p.day = st->day, p.start = st->start, p.end = st->end;
        day = st->zh;
    } else {
        p.month = s.month, p.day = s.day;
        p.start = std::clamp(s.sunlightStart, 0.0, 24.0), p.end = std::clamp(s.sunlightEnd, p.start, 24.0);
        day = std::to_string(s.month) + "月" + std::to_string(s.day) + "日";
    }
    char b[96];
    std::snprintf(b, sizeof b, "%s %g–%g 时 ≥ %g h", day.c_str(), p.start, p.end, p.required);
    p.label = b;
    return p;
}

AnalysisGraph buildAnalysisGraph(const AnalysisSetup& setup, Graph& g, bool modelRefs, double x0, double y0)
{
    AnalysisGraph ag;
    if (!setup.sun && !setup.field && !setup.wind && !setup.sight && !setup.sunlightCode && !setup.facadeRadiation && !setup.annualWind) {
        ag.error = "Nothing to analyse: tick sun, sun hours or radiation, wind, sight, sunlight to the code, radiation on buildings or the year's wind.";
        return ag;
    }
    {
        // Card 58G: buildings kilometres across (millimetre numbers in a metre model) are refused, not sampled every
        // 3 m over their walls until the memory runs out.
        ON_BoundingBox bb;
        for (const auto& b : setup.buildings)
            if (b) b->GetBoundingBox(bb, true);
        if (bb.IsValid()) {
            const std::string w = tooBigForBuildings(std::max(bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y) * std::max(1e-12, setup.metersPerUnit), (bb.m_max.z - bb.m_min.z) * std::max(1e-12, setup.metersPerUnit), "The buildings are");
            if (!w.empty()) return ag.error = w, ag;
        }
    }
    if (!findKind(std::string(kPack) + "sun.position")) {
        ag.error = "The Environment node pack is not loaded (Tools > Node Packs).";
        return ag;
    }
    const double mpu = std::max(1e-12, setup.metersPerUnit);
    ag.site = analysisSiteFor(setup);
    // The site in metres.
    const ON_BoundingBox site(scaled(ag.site.m_min, mpu), scaled(ag.site.m_max, mpu));
    const ON_3dPoint centre = site.Center();
    const double w = site.m_max.x - site.m_min.x, h = site.m_max.y - site.m_min.y, size = std::max(w, h);
    const int cellsAcross = setup.quality <= 1 ? 36 : setup.quality >= 3 ? 90 : 60;
    ag.cell = std::max(1.0, size / cellsAcross);
    // Card 46B: the ground (metres): heights under the grids, the wind's slice and the drawing.
    std::shared_ptr<const ON_Geometry> terrainM;
    std::shared_ptr<const Terrain> ground;
    if (setup.terrain) {
        terrainM = inMetres(setup.terrain, mpu);
        ground = analysisGround(*terrainM, std::max(0.5, ag.cell / 2));
        if (!ground) terrainM.reset();
    }
    auto groundAt = [&](double x, double y) { return ground ? ground->heightAt(x, y) : site.m_min.z; };

    // Layout: columns of nodes, the sources on the left.
    double col[4] = {x0, x0 + 300, x0 + 600, x0 + 900};
    double rowY[4] = {y0, y0, y0, y0};
    auto add = [&](const std::string& kind, int c, double weight = 0.02) {
        const NodeId id = g.add(kind == "mesh.plane" ? kind : std::string(kPack) + kind, col[c], rowY[c]);
        rowY[c] += 190;
        if (id) ag.nodes.push_back(id), ag.weight[id] = weight;
        return id;
    };
    auto set = [&](NodeId n, const char* in, Data d) { g.setValue(n, in, std::move(d)); };
    auto num = [&](NodeId n, const char* in, double v) { g.setValue(n, in, {Value::number(v)}); };
    auto inte = [&](NodeId n, const char* in, long long v) { g.setValue(n, in, {Value::integer(v)}); };
    bool linksOk = true;
    auto link = [&](NodeId a, const char* o, NodeId b, const char* i) {
        std::string why;
        if (!g.connect(a, o, b, i, &why)) {
            linksOk = false;
            if (ag.error.empty()) ag.error = std::string("link ") + o + " -> " + i + ": " + why;
        }
    };
    auto location = [&](NodeId n) {
        num(n, "Latitude", setup.latitude), num(n, "Longitude", setup.longitude), num(n, "Time Zone", setup.timeZone);
    };
    // Card 42A: what is kept with the graph.
    ag.extras = std::make_shared<AnalysisExtras>();
    ag.extras->setup = setup;
    ag.extras->ground = ground;
    // A simple clear sky over the year at the latitude, thinned for clouds on average (no weather file).
    auto clearSky = [&](NodeId rad) {
        location(rad);
        Data dni, dhi;
        dni.reserve(8760), dhi.reserve(8760);
        const double phi = setup.latitude * ON_PI / 180;
        for (int hr = 0; hr < 8760; ++hr) {
            const double n = hr / 24 + 1, t = hr % 24 + 0.5;
            const double dec = 23.45 * std::sin(2 * ON_PI * (284 + n) / 365) * ON_PI / 180, om = 15 * (t - 12) * ON_PI / 180;
            const double s = std::sin(phi) * std::sin(dec) + std::cos(phi) * std::cos(dec) * std::cos(om);
            dni.push_back(Value::number(s > 0.02 ? 0.55 * 900 * std::exp(-0.16 / s) : 0));
            dhi.push_back(Value::number(s > 0 ? 40 + 110 * s : 0));
        }
        set(rad, "Direct Normal", dni);
        set(rad, "Diffuse Horizontal", dhi);
    };
    auto weather = [&](NodeId rad) {
        if (!setup.epw.empty()) {
            const NodeId epw = add("epw.read", 1);
            set(epw, "Path", {Value::text(setup.epw)});
            link(epw, "Latitude", rad, "Latitude"), link(epw, "Longitude", rad, "Longitude"), link(epw, "Time Zone", rad, "Time Zone");
            link(epw, "Direct Normal", rad, "Direct Normal"), link(epw, "Diffuse Horizontal", rad, "Diffuse Horizontal");
        } else {
            clearSky(rad);
        }
    };
    // The wind given on a grid over the site only (not every cell of the solver's larger domain): what the drawing
    // reads, at a fraction of the memory (a value is not small, and each output keeps two copies).
    Data windPts;
    Data windFlat;  // card 46B: the same points flat at the seeds' height, for the streamlines (a slice's lines are flat)
    {
        const int across = setup.quality <= 1 ? 70 : setup.quality >= 3 ? 140 : 100;
        const double step = size / across;
        for (double y = site.m_min.y + step / 2; y < site.m_max.y; y += step)
            for (double x = site.m_min.x + step / 2; x < site.m_max.x; x += step) {
                const double z = groundAt(x, y) + 1.5;  // card 46B: on the ground
                windPts.push_back(Value::point(ON_3dPoint(x, y, z)));
                if (ground) windFlat.push_back(Value::point(ON_3dPoint(x, y, site.m_min.z + 1.5)));
                ag.extras->windPoints.push_back(ON_3dPoint(x, y, z));
            }
    }
    // Seeds of the streamlines for a wind from `direction`: along the site's upwind edges, and a loose lattice inside so
    // every street gets a line (the drawing keeps them apart and leaves out the calm).
    auto streamSeeds = [&](double direction) {
        const double a = (direction - setup.north) * ON_PI / 180;
        const ON_2dVector from(std::sin(a), std::cos(a));  // towards where the wind comes from
        Data seeds;
        const double step = size / 28;
        const double z = site.m_min.z + 1.5;
        if (std::abs(from.x) > 0.2)
            for (double y = site.m_min.y + step / 2; y < site.m_max.y; y += step)
                seeds.push_back(Value::point(ON_3dPoint(from.x > 0 ? site.m_max.x - 0.5 : site.m_min.x + 0.5, y, z)));
        if (std::abs(from.y) > 0.2)
            for (double x = site.m_min.x + step / 2; x < site.m_max.x; x += step)
                seeds.push_back(Value::point(ON_3dPoint(x, from.y > 0 ? site.m_max.y - 0.5 : site.m_min.y + 0.5, z)));
        const double lat = size / 7;
        for (double y = site.m_min.y + lat / 2; y < site.m_max.y; y += lat)
            for (double x = site.m_min.x + lat / 2; x < site.m_max.x; x += lat) seeds.push_back(Value::point(ON_3dPoint(x, y, z)));
        return seeds;
    };

    // The buildings and their surroundings: one source each (Pick from Model, or the geometry in metres).
    std::vector<std::shared_ptr<const ON_Geometry>> all;
    for (const auto& b : setup.buildings) all.push_back(inMetres(b, mpu));
    for (const auto& b : setup.context) all.push_back(inMetres(b, mpu));
    NodeId pick = 0, source = 0, groundPick = 0;
    const char* sourceOut = "Geometry";
    const char* groundOut = "Geometry";
    if (modelRefs) {
        pick = g.add(kPickKind, col[0], rowY[0]);
        rowY[0] += 190;
        if (pick) {
            ag.nodes.push_back(pick), ag.weight[pick] = 0.01;
            std::vector<std::string> refs = setup.buildingRefs;
            refs.insert(refs.end(), setup.contextRefs.begin(), setup.contextRefs.end());
            g.setRefs(pick, refs);
            source = pick;
            // A model not in metres: the buildings scaled to metres by the Scale command's node (in the app; the core
            // alone has no command nodes), as the pack works in metres. The layers come out in metres too: the Diagram
            // command scales them back (MainWindowDiagramAnalysis.cpp).
            if (mpu != 1 && findKind("cmd:transform.scale")) {
                const NodeId sc = g.add("cmd:transform.scale", col[0], rowY[0]);
                rowY[0] += 190;
                if (sc) {
                    ag.nodes.push_back(sc), ag.weight[sc] = 0.01;
                    link(pick, "Geometry", sc, "Geometry");
                    set(sc, "Origin", {Value::point(ON_3dPoint::Origin)});
                    num(sc, "Factor", mpu);
                    source = sc, sourceOut = "Result";
                }
            }
        }
        // Card 46B: the ground from the model too (scaled the same way).
        if (terrainM && !setup.terrainRef.empty()) {
            groundPick = g.add(kPickKind, col[0], rowY[0]);
            rowY[0] += 190;
            if (groundPick) {
                ag.nodes.push_back(groundPick), ag.weight[groundPick] = 0.01;
                g.setRefs(groundPick, {setup.terrainRef});
                g.setProp(groundPick, "name", "Ground", false);
                if (mpu != 1 && findKind("cmd:transform.scale")) {
                    const NodeId sc = g.add("cmd:transform.scale", col[0], rowY[0]);
                    rowY[0] += 190;
                    if (sc) {
                        ag.nodes.push_back(sc), ag.weight[sc] = 0.01;
                        link(groundPick, "Geometry", sc, "Geometry");
                        set(sc, "Origin", {Value::point(ON_3dPoint::Origin)});
                        num(sc, "Factor", mpu);
                        groundPick = sc, groundOut = "Result";
                    }
                }
            }
        }
    }
    // Card 46B: the ground as the wind's Terrain (geometry, or the node editor's Pick from Model).
    auto feedGround = [&](NodeId n, const char* in) {
        if (groundPick) link(groundPick, groundOut, n, in);
        else if (terrainM) set(n, in, {Value::geometry(terrainM)});
    };
    auto feed = [&](NodeId n, const char* in, bool withGround = false) {
        if (source) {
            link(source, sourceOut, n, in);  // (the node editor's version: the ground is the wind's Terrain only)
        } else {
            Data d;
            for (const auto& x : all) d.push_back(Value::geometry(x));
            if (withGround && terrainM) d.push_back(Value::geometry(terrainM));
            set(n, in, d);
        }
    };
    char when[48];
    std::snprintf(when, sizeof when, "%d/%d %02d:%02d", setup.month, setup.day, int(setup.hour), int(std::lround((setup.hour - std::floor(setup.hour)) * 60)) % 60);

    if (setup.sun) {
        const NodeId pos = add("sun.position", 1);
        location(pos);
        inte(pos, "Month", setup.month), inte(pos, "Day", setup.day), num(pos, "Hour", setup.hour), num(pos, "North", setup.north);
        const NodeId path = add("sun.path", 1);
        location(path);
        inte(path, "Start Month", setup.month), inte(path, "Start Day", setup.day), inte(path, "End Month", setup.month), inte(path, "End Day", setup.day);
        set(path, "Centre", {Value::point(ON_3dPoint(centre.x, centre.y, site.m_min.z))});
        num(path, "Radius", 0.6 * size), num(path, "North", setup.north);
        const NodeId shadow = add("sun.shadow", 2, 0.03);
        feed(shadow, "Geometry");
        set(shadow, "Plane", {Value::plane(ON_Plane(ON_3dPoint(0, 0, site.m_min.z), ON_3dVector::ZAxis))});
        link(pos, "Vector", shadow, "Sun");
        ag.sun = add("diagram.sun", 3);
        link(shadow, "Outlines", ag.sun, "Shadows");
        link(pos, "Vector", ag.sun, "Sun");
        link(path, "Day Arcs", ag.sun, "Day Arcs");
        link(path, "Points", ag.sun, "Sun Points");
        set(ag.sun, "Centre", {Value::point(ON_3dPoint(centre.x, centre.y, site.m_min.z))});
        set(ag.sun, "Label", {Value::text(when)});
    }
    if (setup.field) {
        // The ground grid: quads of `cell`, facing up, over the site.
        const NodeId plane = add("mesh.plane", 0, 0.01);
        set(plane, "Plane", {Value::plane(ON_Plane(ON_3dPoint(centre.x, centre.y, site.m_min.z), ON_3dVector::ZAxis))});
        num(plane, "Width", w), num(plane, "Height", h);
        inte(plane, "Width Count", std::max(4L, std::lround(w / ag.cell))), inte(plane, "Height Count", std::max(4L, std::lround(h / ag.cell)));
        // Card 46B: on a terrain the grid's points take its heights (a little above it, so a face's middle is never
        // under the ground it stands on), given straight to the analysis nodes in place of the flat plane.
        std::shared_ptr<const ON_Geometry> draped;
        if (ground) {
            const int nx = int(std::max(4L, std::lround(w / ag.cell))), ny = int(std::max(4L, std::lround(h / ag.cell)));
            auto m = std::make_shared<ON_Mesh>((nx) * (ny), (nx + 1) * (ny + 1), false, false);
            const double lift = 0.25;
            for (int j = 0; j <= ny; ++j)
                for (int i = 0; i <= nx; ++i) {
                    const double x = site.m_min.x + w * i / nx, y = site.m_min.y + h * j / ny;
                    m->SetVertex(j * (nx + 1) + i, ON_3dPoint(x, y, groundAt(x, y) + lift));
                }
            for (int j = 0; j < ny; ++j)
                for (int i = 0; i < nx; ++i) {
                    const int a = j * (nx + 1) + i;
                    m->SetQuad(j * nx + i, a, a + 1, a + nx + 2, a + nx + 1);
                }
            m->ComputeVertexNormals();
            m->BoundingBox();
            draped = m;
        }
        auto meshInto = [&](NodeId n) {
            if (draped) set(n, "Mesh", {Value::geometry(draped)});
            else link(plane, "Mesh", n, "Mesh");
        };
        // Card 42D: sun hours and radiation both (two sheets on the one grid) when fieldBoth; the first is setup.radiation's.
        for (int pass = 0; pass < (setup.fieldBoth ? 2 : 1); ++pass) {
        const bool radiation = pass == 0 ? setup.radiation : !setup.radiation;
        NodeId& fieldNode = pass == 0 ? ag.field : ag.field2;
        fieldNode = add("diagram.field", 3);
        meshInto(fieldNode);
        if (!radiation) {
            const NodeId path = add("sun.path", 1);
            location(path);
            inte(path, "Start Month", setup.month), inte(path, "Start Day", setup.day), inte(path, "End Month", setup.month), inte(path, "End Day", setup.day);
            num(path, "Hour Step", 0.25), num(path, "North", setup.north);
            const NodeId hours = add("sun.hours", 2, 0.15);
            meshInto(hours);
            feed(hours, "Context", true);
            link(path, "Vectors", hours, "Sun");
            num(hours, "Hours Per Vector", 0.25);
            link(hours, "Hours", fieldNode, "Values");
            set(fieldNode, "Quantity", {Value::text("hours")});
            set(fieldNode, "Unit", {Value::text("h")});
        } else {
            const NodeId rad = add("solar.radiation", 2, 0.2);
            meshInto(rad);
            feed(rad, "Context", true);
            inte(rad, "Sky Density", setup.quality >= 3 ? 2 : 1);
            num(rad, "Albedo", 0), num(rad, "North", setup.north);
            weather(rad);
            link(rad, "Values", fieldNode, "Values");
            set(fieldNode, "Quantity", {Value::text("radiation")});
        }
        }
    }
    if (setup.wind) {
        const NodeId wind = add("wind.field", 1, 0.7);
        feed(wind, "Buildings");
        feedGround(wind, "Terrain");
        set(wind, "Follow Ground", {Value::boolean(true)});  // card 46B: canopies let the wind through; the slice on the ground
        num(wind, "Direction", setup.windDirection), num(wind, "Speed", setup.windSpeed), num(wind, "North", setup.north);
        inte(wind, "Quality", std::clamp(setup.quality, 1, 3));
        inte(wind, "Seed", setup.windSeed);
        set(wind, "Points", windPts);
        const NodeId stream = add("wind.streamlines", 2, 0.03);
        if (ground) set(stream, "Points", windFlat);  // card 46B: on a terrain the lines are traced flat (drawn on the ground)
        else link(wind, "Points", stream, "Points");
        link(wind, "Vectors", stream, "Vectors");
        set(stream, "Seeds", streamSeeds(setup.windDirection));
        ag.wind = add("diagram.wind", 3);
        link(wind, "Points", ag.wind, "Points");
        link(wind, "Vectors", ag.wind, "Vectors");
        link(wind, "Speeds", ag.wind, "Speeds");
        link(wind, "Ratios", ag.wind, "Ratios");
        link(stream, "Streamlines", ag.wind, "Streamlines");
        link(stream, "Speeds", ag.wind, "Line Speeds");
        link(stream, "Counts", ag.wind, "Counts");
    }
    if (setup.sight) {
        std::vector<ON_3dPoint> eyes = setup.eyes, targets = setup.targets;
        if (eyes.empty() || targets.empty()) {
            std::vector<ON_3dPoint> e, t;
            analysisDefaultSight(setup, ag.site, e, t);
            if (eyes.empty()) eyes = e;
            if (targets.empty()) targets = t;
        }
        const NodeId sight = add("view.lines", 2, 0.03);
        Data pe, pt;
        for (const auto& p : eyes) pe.push_back(Value::point(scaled(p, mpu)));
        for (const auto& p : targets) pt.push_back(Value::point(scaled(p, mpu)));
        set(sight, "Points", pe);
        set(sight, "Targets", pt);
        feed(sight, "Obstacles");
        ag.sight = add("diagram.sight", 3);
        link(sight, "Visible", ag.sight, "Visible");
        link(sight, "Blocked", ag.sight, "Blocked");
    }
    if (setup.facadeRadiation && !setup.buildings.empty()) {
        // Card 42A: the roofs and facades cut into patches (metres), a year's radiation on each.
        std::vector<std::shared_ptr<const ON_Geometry>> bm;
        for (const auto& b : setup.buildings) bm.push_back(inMetres(b, mpu));
        const double patch = setup.patchSize > 0 ? setup.patchSize : setup.quality <= 1 ? 3.0 : setup.quality >= 3 ? 1.2 : 2.0;
        ag.extras->patches = facadePatches(bm, patch);
        if (!ag.extras->patches.rings.empty()) {
            ag.facade = add("solar.radiation", 2, 0.25);
            set(ag.facade, "Mesh", {Value::geometry(std::shared_ptr<const ON_Geometry>(facadeMesh(ag.extras->patches)))});
            feed(ag.facade, "Context");
            inte(ag.facade, "Sky Density", setup.quality >= 3 ? 2 : 1);
            num(ag.facade, "Albedo", 0.2), num(ag.facade, "North", setup.north), num(ag.facade, "Offset", 0.05);
            weather(ag.facade);
        }
    }
    if (setup.annualWind) {
        // Card 42A: the wind from every direction, weighted later by how often it blows (AnalysisCode.h).
        const int n = setup.windDirections >= 12 ? 16 : 8;
        std::string why;
        if (setup.epw.empty() || !windClimateFromEpw(setup.epw, n, ag.extras->climate, &why))
            ag.extras->climate = windClimateGiven(n, setup.windFrequencies, setup.windSpeed);
        const int prevailing = windPrevailing(ag.extras->climate);
        for (int k = 0; k < n; ++k) {
            const double dir = k * 360.0 / n;
            const NodeId w = add("wind.field", 1, 0.7);
            feed(w, "Buildings");
            feedGround(w, "Terrain");
            set(w, "Follow Ground", {Value::boolean(true)});  // card 46B
            num(w, "Direction", dir), num(w, "Speed", 5), num(w, "North", setup.north);
            inte(w, "Quality", std::clamp(setup.quality, 1, 3));
            inte(w, "Seed", setup.windSeed);
            set(w, "Points", windPts);
            ag.extras->windByDirection.push_back(w);
            if (k == prevailing) {
                ag.extras->annualStream = add("wind.streamlines", 2, 0.03);
                if (ground) set(ag.extras->annualStream, "Points", windFlat);  // card 46B
                else link(w, "Points", ag.extras->annualStream, "Points");
                link(w, "Vectors", ag.extras->annualStream, "Vectors");
                set(ag.extras->annualStream, "Seeds", streamSeeds(dir));
            }
        }
    }
    if (setup.sunlightCode) ag.extras->sunlightWeight = 0.15;
    for (const NodeId id : ag.nodes)
        if (!id) linksOk = false;
    if (std::find(ag.nodes.begin(), ag.nodes.end(), NodeId(0)) != ag.nodes.end() || (setup.sun && !ag.sun) || (setup.field && !ag.field) ||
        (setup.wind && !ag.wind) || (setup.sight && !ag.sight)) {
        if (ag.error.empty()) ag.error = "A node kind of the Environment pack is missing (an older pack?).";
        return ag;
    }
    ag.ok = linksOk;
    // Normalise the weights.
    double total = ag.extras->sunlightWeight;
    for (const auto& [id, wt] : ag.weight) total += wt;
    for (auto& [id, wt] : ag.weight) wt /= std::max(1e-9, total);
    ag.extras->sunlightWeight /= std::max(1e-9, total);
    if (pick) g.setProp(pick, "name", "Buildings", false);
    return ag;
}

bool runAnalysisGraph(Graph& g, const AnalysisGraph& ag, const std::atomic<bool>* cancel, const std::function<void(double, const std::string&)>& progress,
                      std::string* why)
{
    EvalContext ctx;
    ctx.cancel = cancel;
    Evaluator ev(g);
    double done = 0;
    std::string what;
    auto nowWhat = [&](NodeId id) {
        const Node* n = g.node(id);
        const NodeKind* k = n ? findKind(n->kind) : nullptr;
        return k ? k->name : std::string();
    };
    ctx.progress = [&](const std::string&, double f) {
        const NodeId cur = ev.current();
        const auto it = ag.weight.find(cur);
        const double wt = it == ag.weight.end() ? 0 : it->second;
        if (progress) progress(std::min(1.0, done + wt * std::clamp(f, 0.0, 1.0)), nowWhat(cur));
        return !(cancel && cancel->load());
    };
    ev.finished = [&](NodeId id, const NodeState&) {
        const auto it = ag.weight.find(id);
        if (it != ag.weight.end()) done += it->second;
        if (progress) progress(std::min(1.0, done), nowWhat(id));
    };
    if (progress) progress(0, std::string());
    while (ev.step(ctx)) {
        if (cancel && cancel->load()) {
            ev.stop();
            break;
        }
    }
    if (!(cancel && cancel->load()) && ag.extras && ag.extras->setup.sunlightCode) {
        // Card 42A: residential sunlight, straight on the geometry (model units).
        const AnalysisSetup& s = ag.extras->setup;
        std::vector<std::shared_ptr<const ON_Geometry>> blockers = s.buildings;
        blockers.insert(blockers.end(), s.context.begin(), s.context.end());
        if (s.terrain) blockers.push_back(s.terrain);  // card 46B: the ground shades the windows too (a hill behind, a slope in front)
        const double w = ag.extras->sunlightWeight;
        if (progress) progress(std::min(1.0, done), "Sunlight to the code");
        SunlightParams sp = sunlightParamsOf(s);
        for (const auto& b : s.buildings) sp.blank.push_back(b ? sunlightBlankFaces(*b) : std::vector<std::array<ON_3dPoint, 3>>{});  // card 46B
        ag.extras->sunlight = computeSunlight(s.buildings, blockers, sp, cancel, [&](double f) {
            if (progress) progress(std::min(1.0, done + w * f), "Sunlight to the code");
        });
        ag.extras->sunlightDone = !(cancel && cancel->load());
        done += w;
        if (progress) progress(std::min(1.0, done), "Sunlight to the code");
    }
    if (cancel && cancel->load()) {
        if (why) *why = "stopped";
        return false;
    }
    std::string errs;
    for (const NodeId id : ag.nodes)
        if (const NodeState* s = g.state(id); s && !s->error.empty()) {
            if (!errs.empty()) errs += "; ";
            errs += nowWhat(id) + ": " + s->error;
        }
    if (why) *why = errs;
    return true;
}

AnalysisRequest analysisRequestFor(const AnalysisSetup& setup, const Graph& g, const AnalysisGraph& ag, std::vector<DiagramObject> masses)
{
    AnalysisRequest rq;
    rq.masses = std::move(masses);
    rq.site = ag.site;
    rq.metersPerUnit = setup.metersPerUnit;
    rq.north = setup.north;
    const double back = 1 / std::max(1e-12, setup.metersPerUnit);
    // Card 46B: the ground (metres in the graph) for the drawing, in model units; its contours every 1, 2, 5 or 10 m.
    if (ag.extras && ag.extras->ground) {
        const std::shared_ptr<const Terrain> t = ag.extras->ground;
        const double mpu = std::max(1e-12, setup.metersPerUnit);
        rq.groundAt = [t, mpu](double x, double y) { return t->heightAt(x * mpu, y * mpu) / mpu; };
        const double lo = t->lowest(), hi = t->highest();
        if (hi - lo > 0.5) {
            double step = 1;
            for (double s : {1.0, 2.0, 5.0, 10.0, 20.0, 50.0})
                if ((hi - lo) / s <= 25) {
                    step = s;
                    break;
                }
            std::vector<double> levels;
            const auto lines = tfield::contours(*t, step, 0, levels);
            for (size_t i = 0; i < lines.size(); ++i) {
                std::vector<ON_3dPoint> l;
                for (int k = 0; k < lines[i].Count(); ++k) l.push_back(ON_3dPoint(lines[i][k].x * back, lines[i][k].y * back, lines[i][k].z * back));
                rq.groundLines.push_back(std::move(l));
                const double lv = i < levels.size() ? levels[i] : 0;
                rq.groundMajor.push_back(std::fabs(lv / (5 * step) - std::round(lv / (5 * step))) < 1e-6);
            }
        }
    }
    auto layerOf = [&](NodeId id) -> std::optional<AnalysisLayer> {
        const NodeState* s = id ? g.state(id) : nullptr;
        if (!s || s->outputs.empty() || s->outputs[0].empty()) return std::nullopt;
        const std::string* t = s->outputs[0][0].asText();
        if (!t) return std::nullopt;
        auto l = parseAnalysisLayer(*t);
        if (l) scaleAnalysisLayer(*l, back);
        return l;
    };
    // Card 42D: view "plan" / "axon" puts the four sheets in that view (else each kind's own).
    auto sheet = [&](NodeId id, const std::string& kind, DiagramViewKind view) {
        if (auto l = layerOf(id)) {
            AnalysisSheet s;
            s.kind = kind;
            s.view = setup.view == "plan" ? DiagramViewKind::Plan : setup.view == "axon" ? DiagramViewKind::Axon : view;
            s.viewGiven = setup.view == "plan" || setup.view == "axon";  // card 44G
            s.heatMap = setup.heatMap;
            s.layers = {*l};
            rq.sheets.push_back(std::move(s));
        }
    };
    sheet(ag.sun, "sun", DiagramViewKind::Axon);
    sheet(ag.field, setup.radiation ? "radiation" : "hours", DiagramViewKind::Axon);
    sheet(ag.field2, setup.radiation ? "hours" : "radiation", DiagramViewKind::Axon);  // card 42D: both asked for
    sheet(ag.wind, "wind", DiagramViewKind::Plan);
    sheet(ag.sight, "sight", DiagramViewKind::Plan);
    auto own = [&](AnalysisLayer l, const std::string& kind, DiagramViewKind view) {
        AnalysisSheet s;
        s.kind = kind;
        s.view = view;
        s.heatMap = setup.heatMap;
        s.layers = {std::move(l)};
        rq.sheets.push_back(std::move(s));
    };
    const AnalysisExtras* x = ag.extras.get();
    // Card 42A: residential sunlight on the facades, and each building's worst floor in plan.
    if (x && setup.sunlightCode && x->sunlightDone) {
        const SunlightResult& r = x->sunlight;
        AnalysisLayer l;
        l.type = "sunlight";
        l.unit = "h";
        l.label = r.params.label;
        l.thresholds = {r.params.required};
        for (const auto& sm : r.samples) {
            l.points.push_back(sm.p), l.vectors.push_back(sm.n), l.values.push_back(sm.hours);
            l.owners.push_back(sm.building), l.levels.push_back(sm.floor);
        }
        l.names = r.names;
        // Each building's footprint box (where its label goes in plan).
        for (const auto& b : setup.buildings) {
            ON_BoundingBox bb;
            if (b) b->GetBoundingBox(bb, false);
            if (!bb.IsValid()) bb = ON_BoundingBox(ON_3dPoint::Origin, ON_3dPoint::Origin);
            const double z = bb.m_max.z;
            l.lines.push_back({ON_3dPoint(bb.m_min.x, bb.m_min.y, z), ON_3dPoint(bb.m_max.x, bb.m_min.y, z), ON_3dPoint(bb.m_max.x, bb.m_max.y, z),
                               ON_3dPoint(bb.m_min.x, bb.m_max.y, z)});
        }
        own(l, "sunlight_code", DiagramViewKind::Axon);
        own(l, "sunlight_plan", DiagramViewKind::Plan);
    }
    // Card 42A: a year's radiation on the roofs and facades.
    if (x && ag.facade) {
        const NodeState* s = g.state(ag.facade);
        if (s && !s->outputs.empty() && s->outputs[0].size() == x->patches.rings.size()) {
            AnalysisLayer l;
            l.type = "facade";
            l.quantity = "radiation";
            l.unit = "kWh/m²";
            for (size_t i = 0; i < x->patches.rings.size(); ++i) {
                std::vector<ON_3dPoint> ring;
                for (const auto& p : x->patches.rings[i]) ring.push_back(ON_3dPoint(p.x * back, p.y * back, p.z * back));
                l.lines.push_back(std::move(ring));
                const auto& c = x->patches.centres[i];
                l.points.push_back(ON_3dPoint(c.x * back, c.y * back, c.z * back));
                l.vectors.push_back(x->patches.normals[i]);
                const double* v = s->outputs[0][i].asNumber();
                l.values.push_back(v ? *v : 0);
            }
            own(l, "facade_radiation", DiagramViewKind::Axon);
        }
    }
    // Card 42A: the year's wind: at each point the speed exceeded 5% of the time, from every direction's field weighted
    // by how often it blows (Lawson's measure), banded by the comfort criteria; the prevailing wind's streamlines.
    if (x && setup.annualWind && !x->windByDirection.empty()) {
        const size_t np = x->windPoints.size();
        std::vector<std::vector<double>> per(x->windByDirection.size());
        bool all = true;
        for (size_t k = 0; k < x->windByDirection.size(); ++k) {
            const NodeState* s = g.state(x->windByDirection[k]);
            if (!s || s->outputs.size() < 3 || s->outputs[2].size() != np) {
                all = false;
                break;
            }
            for (const auto& v : s->outputs[2]) per[k].push_back(v.asNumber() ? *v.asNumber() / 5.0 : 0);  // per 1 m/s at 10 m
        }
        if (all && np) {
            AnalysisLayer l;
            l.type = "wind";
            l.quantity = "annual";
            l.unit = "m/s";
            std::vector<double> ratio(per.size());
            const int prev = windPrevailing(x->climate);
            const NodeState* ps = g.state(x->windByDirection[size_t(prev)]);
            for (size_t i = 0; i < np; ++i) {
                for (size_t k = 0; k < per.size(); ++k) ratio[k] = per[k][i];
                l.points.push_back(ON_3dPoint(x->windPoints[i].x * back, x->windPoints[i].y * back, x->windPoints[i].z * back));
                l.values.push_back(windSpeedExceeded(x->climate, ratio, 0.05));
                const double* r = ps && ps->outputs.size() > 3 && i < ps->outputs[3].size() ? ps->outputs[3][i].asNumber() : nullptr;
                l.ratios.push_back(r ? *r : 1);
                ON_3dVector v = ON_3dVector::ZeroVector;
                if (ps && ps->outputs.size() > 1 && i < ps->outputs[1].size())
                    if (const auto* vv = ps->outputs[1][i].asVector()) v = *vv;
                l.vectors.push_back(v);
            }
            // The prevailing wind's lines, their speeds scaled to the year's (the site's median of both).
            if (const NodeState* st = x->annualStream ? g.state(x->annualStream) : nullptr; st && st->outputs.size() >= 3) {
                std::vector<double> a = l.values, b;
                for (size_t i = 0; i < np; ++i) b.push_back(per[size_t(prev)][i] * 5.0);
                std::nth_element(a.begin(), a.begin() + std::ptrdiff_t(a.size() / 2), a.end());
                std::nth_element(b.begin(), b.begin() + std::ptrdiff_t(b.size() / 2), b.end());
                const double k = b[b.size() / 2] > 1e-9 ? a[a.size() / 2] / b[b.size() / 2] : 1;
                size_t at = 0;
                std::vector<double> speeds;
                for (const auto& v : st->outputs[1]) speeds.push_back(v.asNumber() ? *v.asNumber() * k : 0);
                for (size_t li = 0; li < st->outputs[0].size(); ++li) {
                    std::vector<ON_3dPoint> line;
                    if (const auto* c = st->outputs[0][li].asGeometry())
                        if (const auto* pc = ON_PolylineCurve::Cast(c->get()))
                            for (int q = 0; q < pc->PointCount(); ++q) {
                                const ON_3dPoint p = pc->m_pline[q];
                                line.push_back(ON_3dPoint(p.x * back, p.y * back, p.z * back));
                            }
                    const long long cnt = li < st->outputs[2].size() && st->outputs[2][li].asInteger() ? *st->outputs[2][li].asInteger() : (long long)line.size();
                    std::vector<double> lv(speeds.begin() + std::ptrdiff_t(std::min(at, speeds.size())),
                                           speeds.begin() + std::ptrdiff_t(std::min(at + size_t(cnt), speeds.size())));
                    at += size_t(cnt);
                    if (line.size() >= 2 && lv.size() == line.size()) l.lines.push_back(std::move(line)), l.lineValues.push_back(std::move(lv));
                }
            }
            l.rose = x->climate.frequency;
            char b[96];
            std::snprintf(b, sizeof b, "%d 向 · %s", x->climate.sectors,
                          x->climate.source == "EPW" ? "EPW 频率" : x->climate.source == "given" ? "给定频率" : "均匀频率");
            l.label = b;
            own(l, "annual_wind", DiagramViewKind::Plan);
        }
    }
    for (auto& s : rq.sheets) {
        if (const auto t = setup.titles.find(s.kind); t != setup.titles.end()) s.title = t->second;
        if (const auto c = setup.captions.find(s.kind); c != setup.captions.end()) s.caption = c->second;
    }
    return rq;
}

}  // namespace dn
