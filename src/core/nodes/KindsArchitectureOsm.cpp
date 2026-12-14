// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45E (docs/commands/procedural_architecture.md, 地图导入): Import OSM (arch.osm), an OpenStreetMap XML file the user
// downloaded read as site context, in the Architecture category. The same reading as the ImportOSM command
// (core/arch/Osm.h): buildings as extruded masses (courtyards as holes), road centre lines and their surfaces, water and
// green areas, each object carrying its layer (Buildings, Roads ...), name and user text (type, name, levels, height,
// every OSM tag as osm:<key>) for Bake, and the same values as whole-object attributes (43A) for the nodes after it.
// The road centre lines go on to 45B's blocks and lots. Lengths in the model's unit; -1 inputs take real sizes. File is
// the file's path, or the OSM XML itself when it starts with '<'.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <mutex>

#include "core/Document.h"
#include "core/Tr.h"
#include "core/arch/Osm.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Lengths.h"
#include "core/nodes/ModelContent.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;
namespace osm = dn::arch::osm;

// The whole-object attributes of a placed object: class, type, name, levels, height (m), width (m).
AttrPtr detailOf(const osm::Feature& f)
{
    auto a = std::make_shared<Attributes>();
    auto txt = [&](const char* name, const std::string& v) {
        auto c = makeColumn(name, Domain::Detail, AType::Text, 1);
        c->txt[0] = v;
        a->columns.push_back(c);
    };
    auto numc = [&](const char* name, double v) {
        auto c = makeColumn(name, Domain::Detail, AType::Number, 1);
        c->num[0] = v;
        a->columns.push_back(c);
    };
    txt("class", osm::className(f.cls));
    txt("type", f.type);
    txt("name", f.name);
    if (f.cls == osm::Class::Building) {
        auto c = makeColumn("levels", Domain::Detail, AType::Integer, 1);
        c->ints[0] = f.levels;
        a->columns.push_back(c);
        numc("height", f.height);
        numc("base", f.base);
        if (!f.roof.empty()) txt("roof", f.roof);  // 46E: 45A's roof type from roof:shape (Building Rules reads it too)
    }
    if (!f.line.empty()) numc("width", f.width);
    return a;
}

// The map read from a file, kept while the file stays the same (its time and size): changing a slider after it does not
// read and parse the file again. The last two files are kept.
std::shared_ptr<const osm::Data> mapFile(const std::string& path, std::string& why)
{
    struct Entry {
        std::string path;
        std::filesystem::file_time_type time;
        std::uintmax_t size = 0;
        std::shared_ptr<const osm::Data> data;
    };
    static std::mutex lock;
    static std::vector<Entry> kept;
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(std::filesystem::path(path), ec);
    const auto size = ec ? 0 : std::filesystem::file_size(std::filesystem::path(path), ec);
    if (!ec) {
        std::lock_guard<std::mutex> g(lock);
        for (const Entry& e : kept)
            if (e.path == path && e.time == time && e.size == size) return e.data;
    }
    auto d = std::make_shared<osm::Data>();
    if (!osm::readFile(path, *d, why)) return nullptr;
    if (!ec) {
        std::lock_guard<std::mutex> g(lock);
        kept.erase(std::remove_if(kept.begin(), kept.end(), [&](const Entry& e) { return e.path == path; }), kept.end());
        kept.push_back({path, time, size, d});
        if (kept.size() > 2) kept.erase(kept.begin());
    }
    return d;
}

std::vector<NodeKind> osmKinds()
{
    std::vector<NodeKind> ks;
    NodeKind k = kind("arch.osm", "Import OSM", "Architecture");
    k.inputs = {in("File", Type::Text, text("")),
                maybe(in("Latitude", Type::Number)),
                maybe(in("Longitude", Type::Number)),
                in("Clip", Type::Text, text("none")),
                in("Radius", Type::Number, num(-1)),
                in("Box Width", Type::Number, num(-1)),
                in("Box Depth", Type::Number, num(-1)),
                in("Storey Height", Type::Number, num(-1)),
                in("Default Levels", Type::Integer, integer(3))};
    const char* lists[] = {"Buildings", "Footprints", "Roads", "Road Areas", "Water", "Green"};
    for (const char* n : lists) {
        Port p = out(n, Type::Geometry);
        p.list = true;
        k.outputs.push_back(p);
    }
    k.outputs.push_back(out("Latitude", Type::Number));
    k.outputs.push_back(out("Longitude", Type::Number));
    k.run = [](RunArgs& a, std::string& error) {
        const std::string path = words(a.in[0]);
        if (path.empty()) return error = tr("Give the path of an OpenStreetMap file (.osm) you downloaded."), false;
        std::string why;
        // The file's path; or the OSM XML itself (starting with '<': a small map written by hand or by an AI client).
        const size_t first = path.find_first_not_of(" \t\r\n");
        std::shared_ptr<const osm::Data> map;
        if (first != std::string::npos && path[first] == '<') {
            auto parsed = std::make_shared<osm::Data>();
            if (osm::parse(path, *parsed, why)) map = parsed;
        } else
            map = mapFile(path, why);
        if (!map) return error = tr("Cannot import the map: %1.", why), false;
        const osm::Data& d = *map;
        const double m = a.ctx.model ? ON::UnitScale(ON::LengthUnitSystem::Meters, a.ctx.model->units()) : 1.0;  // model units per metre
        osm::Options o;
        if (!a.in[1].empty() || !a.in[2].empty()) {
            if (a.in[1].empty() || a.in[2].empty()) return error = tr("Give both Latitude and Longitude (or neither: the map's middle)."), false;
            o.originGiven = true, o.lat0 = number(a.in[1]), o.lon0 = number(a.in[2]);
            if (!(std::fabs(o.lat0) <= 90 && std::fabs(o.lon0) <= 180)) return error = tr("Latitude is -90 to 90 and Longitude -180 to 180."), false;
        }
        std::string clip = words(a.in[3]);
        std::transform(clip.begin(), clip.end(), clip.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (clip.empty() || clip == "none" || clip == "no") o.clip = osm::Clip::None;
        else if (clip == "radius" || clip == "circle") o.clip = osm::Clip::Radius;
        else if (clip == "box" || clip == "rectangle") o.clip = osm::Clip::Box;
        else return error = tr("Clip is none, radius or box (not \"%1\").", words(a.in[3])), false;
        auto metres = [&](const Data& v, double dflt) { return number(v) > 0 ? number(v) / m : dflt; };
        o.radius = metres(a.in[4], 250);
        o.boxX = metres(a.in[5], 500);
        o.boxY = metres(a.in[6], 500);
        o.storey = metres(a.in[7], 3.0);
        o.defaultLevels = int(std::clamp<long long>(integerOf(a.in[8]), 1, 200));
        osm::Result r;
        if (!osm::features(d, o, r, why)) return error = tr("Nothing to import: %1.", why), false;
        for (const auto& w : r.warnings) a.warnings.push_back(w);
        osm::GeometryOptions g;
        g.unitScale = m;
        g.tolerance = tolerance(a.ctx);
        auto placed = osm::geometry(r, g);
        for (auto& p : placed) {
            const osm::Feature& f = r.features[p.feature];
            model::Attrs at;
            at.layer = p.layer;
            if (!p.name.empty()) at.name = p.name;
            at.userText = p.userText;
            // Baked: the quiet colours ImportOSM gives its layers (the bake makes the layers in turn colours).
            at.colour = osm::layerColour(p.cls);
            model::putAttrs(*p.geometry, at);
            size_t port = 0;
            switch (p.cls) {
            case osm::Class::Building: port = 0; break;
            case osm::Class::Road: port = 2; break;
            case osm::Class::RoadArea: port = 3; break;
            case osm::Class::Water: port = 4; break;
            case osm::Class::Green: port = 5; break;
            }
            const AttrPtr detail = detailOf(f);
            if (p.cls == osm::Class::Building) {
                // The footprints: each ring at the base.
                for (const auto& l : f.loops) {
                    ON_Polyline pl;
                    for (const auto& q : l) pl.Append(ON_3dPoint(q.x * m, q.y * m, f.base * m));
                    pl.Append(pl[0]);
                    auto c = std::make_unique<ON_PolylineCurve>(pl);
                    model::Attrs fa = at;
                    fa.layer = "Buildings";
                    model::putAttrs(*c, fa);
                    a.out[1].push_back(Value::geometry(withAttributes(GeomPtr(c.release()), detail)));
                }
            }
            a.out[port].push_back(Value::geometry(withAttributes(GeomPtr(p.geometry.release()), detail)));
        }
        a.out[6].push_back(Value::number(r.lat0));
        a.out[7].push_back(Value::number(r.lon0));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "An OpenStreetMap file (.osm) you downloaded, read as site context in metres round its middle (or Latitude, Longitude): buildings as masses from height, building:levels times Storey Height or Default Levels (courtyards as holes), road centre lines with widths by type, road surfaces, water and green areas; each on its layer with its name, type, levels and height as user text and attributes; Clip none, radius or box round the origin. roof:shape with roof:height or roof:levels gives a 45A roof (gable, hip, shed, half-hip, mansard; attribute roof); an outline with building:part ways is drawn by its parts; the vehicle roads' surfaces are one carriageway joined at the junctions with rounded kerbs (paths keep their own bands)"));
    withLengths(k, {LengthMode::Model, {{"Radius"}, {"Box Width"}, {"Box Depth"}, {"Storey Height"}}});  // card 46A
    ks.push_back(std::move(k));
    return ks;
}

[[maybe_unused]] const bool osmKindsAdded = addKindSource([] { return osmKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib
