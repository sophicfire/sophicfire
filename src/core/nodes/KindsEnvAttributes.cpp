// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 43D (docs/commands/nodes_attributes.md, "分析结果写成属性"): the Environment pack's results written as attributes
// on the elements they belong to, so Element Code, groups, For Each and Branch can act on them.
//
//  - Sun Hours on Faces, Radiation on Faces: run the pack's Sunlight Hours / Solar Radiation (the same kinds, the same
//    inputs and numbers) and give the analysed mesh with each face's value as a face attribute.
//  - Wind on Points: the pack's Wind Field then Wind Comfort; a point cloud whose points carry the speed, the speed-up,
//    the wind vector, the comfort band and an "unsafe" group.
//  - Code Sunlight on Windows: residential sunlight to the code (AnalysisCode.h, card 42A, in the app) at window points
//    (sampled on each floor of each facade, or given); each point carries its hours and "pass" / "fail" groups.
//
// The pack's own kinds and the diagram kinds are not touched: these are new kinds beside them (a native pack's values
// cannot carry attributes across its C interface, so the attributes are added here, after the pack has run). Without
// the Environment pack loaded the first three say so; Code Sunlight on Windows needs no pack.
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>

#include "core/AnalysisCode.h"
#include "core/CountLimit.h"
#include "core/Document.h"
#include "core/Interrupt.h"
#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Lengths.h"
#include "core/nodes/NativePacks.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;

constexpr const char* kCat = "Environment";

// Runs one of the Environment pack's kinds with these inputs (in its order, converted to its ports' types already);
// `out` gets its outputs. False with `error` when the pack is not there or the kind failed.
bool runPack(const char* key, RunArgs& a, const std::vector<Data>& in, std::vector<Data>& out, std::string& error)
{
    const std::string full = std::string("native:Environment/") + key;
    const NodeKind* k = findKind(full);
    if (!k || !k->run) {
        error = tr("This node uses the Environment pack (%1), which is not loaded: turn it on in Tools > Node Packs.", key);
        return false;
    }
    Node inner;
    inner.id = a.node.id;
    inner.kind = full;
    out.assign(k->outputs.size(), Data{});
    std::vector<Data> args = in;
    args.resize(k->inputs.size());
    RunArgs r{inner, args, out, a.warnings, a.ctx};
    r.item = a.item, r.items = a.items;
    return k->run(r, error);
}

std::string nameOf(const Data& d, const char* fallback)
{
    std::string n = words(d);
    while (!n.empty() && (n.front() == ' ' || n.front() == '@')) n.erase(n.begin());
    while (!n.empty() && n.back() == ' ') n.pop_back();
    return n.empty() ? std::string(fallback) : n;
}

// The analysed mesh `outMesh` (the pack's) with the input's attributes carried over (shared when the faces are the same)
// and `values` written on its faces as `name`.
Value meshWithFaceValues(const Data& input, const Data& outMesh, const Data& values, const std::string& name, std::vector<std::string>& warnings)
{
    const Value* mv = outMesh.empty() ? nullptr : &outMesh.front();
    const auto* g = mv ? mv->asGeometry() : nullptr;
    if (!g || !*g) return Value{};
    const size_t faces = elementCount(**g, Domain::Face);
    std::shared_ptr<Column> col = makeColumn(name, Domain::Face, AType::Number, faces);
    for (size_t i = 0; i < faces && i < values.size(); ++i)
        if (const double* d = values[i].asNumber()) col->num[i] = *d;
    AttrPtr base;
    if (!input.empty())
        if (const auto* ig = input.front().asGeometry(); ig && *ig)
            if (const AttrPtr ia = attributesOf(*ig); ia && !ia->empty()) {
                bool byNearest = false;
                std::vector<std::string> dropped;
                base = carry({*ig}, 0, **g, byNearest, dropped);
                if (byNearest) warnings.push_back(tr("The mesh's attributes were carried over from the nearest face (the analysis meshed it again)."));
            }
    const Attributes empty;
    const auto attrs = (base ? *base : empty).with(col);
    return Value::geometry(withAttributes(bareGeometry(*g), attrs));
}

// Card 46B: a polysurface (or extrusion, or surface) meshed face by face for the per-face analyses, its triangles split
// until no edge is longer than a thirtieth of its size, so every face is sampled at many points; `owner` gets each
// triangle's brep face. Null when the input is not one.
std::shared_ptr<ON_Mesh> brepFacesMesh(const Data& input, std::vector<int>& owner, std::shared_ptr<const ON_Brep>& brep)
{
    if (input.empty()) return nullptr;
    const auto* gp = input.front().asGeometry();
    if (!gp || !*gp) return nullptr;
    const GeomPtr bare = bareGeometry(*gp);
    if (const auto* b = ON_Brep::Cast(bare.get())) {
        brep = std::shared_ptr<const ON_Brep>(bare, b);
    } else {
        ON_Brep* made = nullptr;
        if (const auto* e = ON_Extrusion::Cast(bare.get())) made = e->BrepForm();
        else if (const auto* s = ON_Surface::Cast(bare.get())) made = s->BrepForm();
        if (!made) return nullptr;
        brep = std::shared_ptr<const ON_Brep>(made);
    }
    if (!brep || brep->m_F.Count() < 1) return nullptr;
    const ON_BoundingBox box = brep->BoundingBox();
    const double longest = std::max(1e-9, box.Diagonal().Length() / 30);
    auto mesh = std::make_shared<ON_Mesh>();
    owner.clear();
    std::function<void(const std::array<ON_3dPoint, 3>&, int, int)> add = [&](const std::array<ON_3dPoint, 3>& t, int face, int depth) {
        const double e = std::max({t[0].DistanceTo(t[1]), t[1].DistanceTo(t[2]), t[2].DistanceTo(t[0])});
        if (e > longest && depth < 6) {
            const ON_3dPoint a = (t[0] + t[1]) * 0.5, b = (t[1] + t[2]) * 0.5, c = (t[2] + t[0]) * 0.5;
            add({t[0], a, c}, face, depth + 1), add({a, t[1], b}, face, depth + 1), add({c, b, t[2]}, face, depth + 1), add({a, b, c}, face, depth + 1);
            return;
        }
        const int v = mesh->m_V.Count();
        for (const auto& p : t) mesh->SetVertex(mesh->m_V.Count(), p);
        mesh->SetTriangle(mesh->m_F.Count(), v, v + 1, v + 2);
        owner.push_back(face);
    };
    for (int fi = 0; fi < brep->m_F.Count(); ++fi) {
        std::unique_ptr<ON_Brep> f(brep->DuplicateFace(fi, false));
        if (!f) continue;
        for (const auto& t : geometryTriangles({GeomPtr(f.release())})) add(t, fi, 0);
    }
    if (mesh->m_F.Count() < 1) return nullptr;
    mesh->ComputeFaceNormals();
    mesh->ComputeVertexNormals();
    mesh->BoundingBox();
    return mesh;
}

// Card 46B: the values on the triangles back on the brep's faces (each face's area-weighted mean) as the face attribute
// `name`, with the brep's own attributes kept; `perFace` gets them in face order.
Value brepWithFaceValues(const Data& input, const std::shared_ptr<const ON_Brep>& brep, const ON_Mesh& mesh, const std::vector<int>& owner,
                         const Data& values, const std::string& name, std::vector<double>& perFace)
{
    const size_t nf = size_t(brep->m_F.Count());
    std::vector<double> sum(nf, 0), area(nf, 0);
    for (size_t i = 0; i < owner.size() && i < values.size() && int(i) < mesh.m_F.Count(); ++i) {
        const double* d = values[i].asNumber();
        if (!d) continue;
        const ON_MeshFace& q = mesh.m_F[int(i)];
        const double ar = 0.5 * ON_CrossProduct(ON_3dPoint(mesh.m_V[q.vi[1]]) - ON_3dPoint(mesh.m_V[q.vi[0]]), ON_3dPoint(mesh.m_V[q.vi[2]]) - ON_3dPoint(mesh.m_V[q.vi[0]])).Length();
        sum[size_t(owner[i])] += *d * ar, area[size_t(owner[i])] += ar;
    }
    std::shared_ptr<Column> col = makeColumn(name, Domain::Face, AType::Number, nf);
    perFace.assign(nf, 0);
    for (size_t f = 0; f < nf; ++f) perFace[f] = col->num[f] = area[f] > 0 ? sum[f] / area[f] : 0;
    AttrPtr base;
    if (const auto* ig = input.front().asGeometry(); ig && *ig)
        if (const AttrPtr ia = attributesOf(*ig); ia && !ia->empty() && ON_Brep::Cast(bareGeometry(*ig).get())) base = ia;
    const Attributes empty;
    const auto attrs = (base ? *base : empty).with(col);
    return Value::geometry(withAttributes(GeomPtr(brep), attrs));
}

std::vector<NodeKind> envAttributeKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("env.sun_hours_faces", "Sun Hours on Faces", kCat);
        k.inputs = {in("Mesh", Type::Geometry), maybe(whole("Context", Type::Geometry)), whole("Sun", Type::Vector),
                    in("Hours Per Vector", Type::Number, num(1)), in("Offset", Type::Number, num(0.01)), in("Name", Type::Text, text("sun_hours"))};
        Port hours = out("Hours", Type::Number);
        hours.list = true;
        k.outputs = {out("Mesh", Type::Geometry), hours};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<Data> o;
            // Card 46B: a polysurface is meshed face by face and the hours come back on its faces.
            std::vector<int> owner;
            std::shared_ptr<const ON_Brep> brep;
            if (const auto mesh = brepFacesMesh(a.in[0], owner, brep)) {
                if (!runPack("sun.hours", a, {Data{Value::geometry(mesh)}, a.in[1], a.in[2], a.in[3], a.in[4]}, o, error)) return false;
                std::vector<double> perFace;
                a.out[0].push_back(brepWithFaceValues(a.in[0], brep, *mesh, owner, o[0], nameOf(a.in[5], "sun_hours"), perFace));
                for (double v : perFace) a.out[1].push_back(Value::number(v));
                return true;
            }
            if (!runPack("sun.hours", a, {a.in[0], a.in[1], a.in[2], a.in[3], a.in[4]}, o, error)) return false;
            const Value m = meshWithFaceValues(a.in[0], o[1], o[0], nameOf(a.in[5], "sun_hours"), a.warnings);
            if (m.asGeometry()) a.out[0].push_back(m);
            for (const Value& v : o[0]) a.out[1].push_back(v);
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Hours of direct sun on each face of a mesh (as Sunlight Hours), written on the faces as an attribute (sun_hours) for Element Code, groups and loops; a polysurface is meshed face by face and gets each face's mean hours on its own faces"));
        withLengths(k, {LengthMode::Model, {{"Offset", 0.01}}});  // card 46A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("env.radiation_faces", "Radiation on Faces", kCat);
        k.inputs = {in("Mesh", Type::Geometry),
                    maybe(whole("Context", Type::Geometry)),
                    in("Latitude", Type::Number, num(40)),
                    in("Longitude", Type::Number, num(-105)),
                    in("Time Zone", Type::Number, num(-7)),
                    maybe(whole("Direct Normal", Type::Number)),
                    maybe(whole("Diffuse Horizontal", Type::Number)),
                    in("Start Hour", Type::Integer, integer(1)),
                    in("End Hour", Type::Integer, integer(8760)),
                    in("Sky Density", Type::Integer, integer(2)),
                    in("Offset", Type::Number, num(0.01)),
                    in("North", Type::Number, num(0)),
                    in("Albedo", Type::Number, num(0.2)),
                    in("Name", Type::Text, text("radiation"))};
        Port values = out("Values", Type::Number);
        values.list = true;
        k.outputs = {out("Mesh", Type::Geometry), values, out("Total", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<Data> in(a.in.begin(), a.in.begin() + 13);
            if (in[5].empty() && in[6].empty()) {
                // No weather: the Analysis command's simple clear sky over the year at the latitude, thinned for clouds.
                const double phi = number(a.in[2]) * ON_PI / 180;
                in[5].reserve(8760), in[6].reserve(8760);
                for (int hr = 0; hr < 8760; ++hr) {
                    const double n = hr / 24 + 1, t = hr % 24 + 0.5;
                    const double dec = 23.45 * std::sin(2 * ON_PI * (284 + n) / 365) * ON_PI / 180, om = 15 * (t - 12) * ON_PI / 180;
                    const double sa = std::sin(phi) * std::sin(dec) + std::cos(phi) * std::cos(dec) * std::cos(om);
                    in[5].push_back(Value::number(sa > 0.02 ? 0.55 * 900 * std::exp(-0.16 / sa) : 0));
                    in[6].push_back(Value::number(sa > 0 ? 40 + 110 * sa : 0));
                }
            }
            std::vector<Data> o;
            // Card 46B: a polysurface face by face, the values back on its faces.
            std::vector<int> owner;
            std::shared_ptr<const ON_Brep> brep;
            if (const auto mesh = brepFacesMesh(a.in[0], owner, brep)) {
                in[0] = Data{Value::geometry(mesh)};
                if (!runPack("solar.radiation", a, in, o, error)) return false;
                std::vector<double> perFace;
                a.out[0].push_back(brepWithFaceValues(a.in[0], brep, *mesh, owner, o[0], nameOf(a.in[13], "radiation"), perFace));
                for (double v : perFace) a.out[1].push_back(Value::number(v));
                for (const Value& v : o[2]) a.out[2].push_back(v);
                return true;
            }
            if (!runPack("solar.radiation", a, in, o, error)) return false;
            const Value m = meshWithFaceValues(a.in[0], o[1], o[0], nameOf(a.in[13], "radiation"), a.warnings);
            if (m.asGeometry()) a.out[0].push_back(m);
            for (const Value& v : o[0]) a.out[1].push_back(v);
            for (const Value& v : o[2]) a.out[2].push_back(v);
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Solar radiation on each face of a mesh over a period (as Solar Radiation, kWh/m2), written on the faces as an attribute (radiation); without weather data a simple clear sky at the latitude; a polysurface is meshed face by face and gets each face's mean on its own faces"));
        withLengths(k, {LengthMode::Model, {{"Offset", 0.01}}});  // card 46A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("env.wind_points", "Wind on Points", kCat);
        k.inputs = {maybe(whole("Buildings", Type::Geometry)),
                    maybe(whole("Terrain", Type::Geometry)),
                    in("Direction", Type::Number, num(0)),
                    in("Speed", Type::Number, num(5)),
                    in("Reference Height", Type::Number, num(10)),
                    in("Exponent", Type::Number, num(0.22)),
                    in("3D", Type::Boolean, boolean(false)),
                    in("Height", Type::Number, num(1.5)),
                    in("Cell Size", Type::Number, num(0)),
                    maybe(whole("Points", Type::Point)),
                    in("Quality", Type::Integer, integer(2)),
                    in("Turbulence", Type::Number, num(0.1)),
                    in("North", Type::Number, num(0)),
                    in("Seed", Type::Integer, integer(12345)),
                    maybe(whole("Thresholds", Type::Number)),
                    in("Unsafe", Type::Number, num(15)),
                    in("Follow Ground", Type::Boolean, boolean(false))};  // card 46B
        k.outputs = {out("Points", Type::Geometry), out("Mesh", Type::Geometry), out("Report", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<Data> in(a.in.begin(), a.in.begin() + 14);
            in.push_back(a.in.size() > 16 ? a.in[16] : Data{});  // card 46B: Follow Ground
            std::vector<Data> w;
            if (!runPack("wind.field", a, in, w, error)) return false;
            // wind.field: Points, Vectors, Speeds, Ratios, Directions, Mesh, Cell Size, Report
            const Data& pts = w[0];
            const Data& vecs = w[1];
            const Data& speeds = w[2];
            const Data& ratios = w[3];
            std::vector<Data> c;
            if (!runPack("wind.comfort", a, {speeds, pts, Data{Value::number(0)}, a.in[14], a.in[15]}, c, error)) return false;
            // wind.comfort: Bands, Labels, Unsafe, Mesh, Shares
            const size_t n = pts.size();
            auto cloud = std::make_unique<ON_PointCloud>();
            cloud->m_P.Reserve(int(n));
            for (const Value& v : pts)
                if (const ON_3dPoint* p = v.asPoint()) cloud->m_P.Append(*p);
            if (size_t(cloud->m_P.Count()) != n || n == 0) {
                error = tr("Wind Field gave no points.");
                return false;
            }
            cloud->BoundingBox();
            auto speed = makeColumn("wind_speed", Domain::Point, AType::Number, n);
            auto ratio = makeColumn("wind_ratio", Domain::Point, AType::Number, n);
            auto wind = makeColumn("wind", Domain::Point, AType::Vector, n);
            auto band = makeColumn("comfort", Domain::Point, AType::Integer, n);
            auto unsafe = makeColumn("unsafe", Domain::Point, AType::Flag, n);
            for (size_t i = 0; i < n; ++i) {
                if (i < speeds.size())
                    if (const double* d = speeds[i].asNumber()) speed->num[i] = *d;
                if (i < ratios.size())
                    if (const double* d = ratios[i].asNumber()) ratio->num[i] = *d;
                if (i < vecs.size())
                    if (const ON_3dVector* d = vecs[i].asVector()) wind->vec[i] = *d;
                if (i < c[0].size()) {
                    if (const long long* b = c[0][i].asInteger()) band->ints[i] = *b;
                    else if (const double* b2 = c[0][i].asNumber()) band->ints[i] = (long long)std::llround(*b2);
                }
                if (i < c[2].size())
                    if (const bool* u = c[2][i].asBoolean()) unsafe->flag[i] = *u ? 1 : 0;
            }
            auto attrs = std::make_shared<Attributes>();
            attrs->columns = {speed, ratio, wind, band, unsafe};
            a.out[0].push_back(Value::geometry(withAttributes(GeomPtr(cloud.release()), attrs)));
            for (const Value& v : w[5]) a.out[1].push_back(v);
            for (const Value& v : w[7]) a.out[2].push_back(v);
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Wind round buildings (as Wind Field and Wind Comfort) as a point cloud whose points carry wind_speed, wind_ratio, wind (vector), comfort (0 sitting to 4 uncomfortable) and the group unsafe"));
        withLengths(k, {LengthMode::WorkInMetres, {{"Reference Height", 10}, {"Height", 1.5, 1, 0, 500, "a wind height"}, {"Cell Size"}}, {}, {}});  // card 46A
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("env.sunlight_code", "Code Sunlight on Windows", kCat);
        k.inputs = {whole("Buildings", Type::Geometry),
                    maybe(whole("Context", Type::Geometry)),
                    maybe(whole("Windows", Type::Point)),
                    maybe(whole("Facing", Type::Vector)),
                    in("Day", Type::Text, text("dahan")),
                    in("Hours", Type::Number, num(2)),
                    in("Start", Type::Number, num(0)),
                    in("End", Type::Number, num(0)),
                    in("Latitude", Type::Number, num(31.23)),
                    in("Longitude", Type::Number, num(121.47)),
                    in("Time Zone", Type::Number, num(8)),
                    in("North", Type::Number, num(0)),
                    in("Sill", Type::Number, num(0.9)),
                    in("Floor Height", Type::Number, num(3)),
                    in("Spacing", Type::Number, num(3)),
                    in("Step", Type::Number, num(2)),
                    in("Metres Per Unit", Type::Number, num(1))};
        Port hours = out("Hours", Type::Number);
        hours.list = true;
        Port pass = out("Pass", Type::Boolean);
        pass.list = true;
        k.outputs = {out("Windows", Type::Geometry), hours, pass, out("Table", Type::Text), out("Summary", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<GeomPtr> buildings, blockers;
            std::vector<std::vector<std::array<ON_3dPoint, 3>>> blank;  // card 46B: each building's blank walls
            for (const Value& v : a.in[0])
                if (const auto* g = v.asGeometry(); g && *g) {
                    buildings.push_back(bareGeometry(*g));
                    const AttrPtr at = attributesOf(*g);
                    blank.push_back(at ? sunlightBlankFaces(*buildings.back(), at.get()) : sunlightBlankFaces(*buildings.back()));
                }
            if (buildings.empty()) {
                error = tr("Buildings takes the residential buildings (closed polysurfaces, extrusions or meshes).");
                return false;
            }
            blockers = buildings;
            for (const Value& v : a.in[1])
                if (const auto* g = v.asGeometry(); g && *g) blockers.push_back(bareGeometry(*g));
            SunlightParams p;
            p.latitude = number(a.in[8]), p.longitude = number(a.in[9]), p.timeZone = number(a.in[10]), p.north = number(a.in[11]);
            p.required = std::max(0.0, number(a.in[5]));
            p.sill = std::max(0.0, number(a.in[12])), p.floorHeight = std::max(1.0, number(a.in[13])), p.spacing = std::max(0.5, number(a.in[14]));
            p.stepMinutes = std::clamp(number(a.in[15]), 0.25, 30.0);
            // Card 46A: Sill, Floor Height and Spacing arrive in metres; Metres Per Unit 0 (the default since 46A) is the model's.
            double mpu = number(a.in[16]);
            if (!(mpu > 0)) mpu = a.ctx.model ? ON::UnitScale(a.ctx.model->units(), ON::LengthUnitSystem::Meters) : 1;
            p.metersPerUnit = mpu;
            {
                // Card 58G: buildings kilometres across (millimetre numbers in a metre model) are refused, not sampled
                // every few metres until the memory runs out.
                ON_BoundingBox bb;
                for (const auto& b : buildings)
                    if (b) b->GetBoundingBox(bb, true);
                if (bb.IsValid())
                    if (std::string w = tooBigForBuildings(std::max(bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y) * mpu, (bb.m_max.z - bb.m_min.z) * mpu, "The buildings are");
                        !w.empty())
                        return error = w, false;
            }
            p.blank = std::move(blank);
            std::string day = words(a.in[4]);
            std::transform(day.begin(), day.end(), day.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
            if (day.empty() || day == "大寒" || day == "大寒日") day = "dahan";
            if (day == "冬至" || day == "冬至日") day = "dongzhi";
            std::string dayLabel;
            if (const SunlightStandard* st = sunlightStandard(day)) {
                p.month = st->month, p.day = st->day, p.start = st->start, p.end = st->end;
                dayLabel = st->zh;
            } else {
                int m = 0, d = 0;
                if (std::sscanf(day.c_str(), "%d/%d", &m, &d) != 2 || m < 1 || m > 12 || d < 1 || d > 31) {
                    error = tr("Day takes dahan (大寒), dongzhi (冬至) or a date as month/day (\"12/22\").");
                    return false;
                }
                p.month = m, p.day = d, p.start = 8, p.end = 16;
                dayLabel = std::to_string(m) + "/" + std::to_string(d);
            }
            const double s0 = number(a.in[6]), s1 = number(a.in[7]);
            if (s1 > s0) p.start = std::clamp(s0, 0.0, 24.0), p.end = std::clamp(s1, p.start, 24.0);
            std::vector<ON_3dPoint> pts;
            std::vector<ON_3dVector> facing;
            std::vector<double> hours;
            std::vector<int> building, floor;
            std::string table;
            const bool given = !a.in[2].empty();
            int skippedParty = 0, skippedBlank = 0;
            if (given) {
                for (const Value& v : a.in[2])
                    if (const ON_3dPoint* q = v.asPoint()) pts.push_back(*q);
                // Facing: given, else the nearest building face's outward normal.
                const auto tris = geometryTriangles(buildings);
                // The nearest triangle (the closest point on it); of those as near, a wall's (the least upward normal).
                auto nearestNormal = [&](const ON_3dPoint& q) {
                    double bestD = 1e300, bestZ = 2;
                    ON_3dVector bestN = ON_3dVector::ZeroVector;
                    for (const auto& t : tris) {
                        ON_3dVector tn = ON_CrossProduct(t[1] - t[0], t[2] - t[0]);
                        if (!tn.Unitize()) continue;
                        const ON_Plane pl(t[0], tn);
                        ON_3dPoint c = pl.ClosestPointTo(q);
                        const bool inside = ON_CrossProduct(t[1] - t[0], c - t[0]) * tn >= 0 && ON_CrossProduct(t[2] - t[1], c - t[1]) * tn >= 0 &&
                                            ON_CrossProduct(t[0] - t[2], c - t[2]) * tn >= 0;
                        if (!inside) {
                            double bd = 1e300;
                            for (int k = 0; k < 3; ++k) {
                                const ON_Line ln(t[size_t(k)], t[size_t((k + 1) % 3)]);
                                double tt = 0;
                                ln.ClosestPointTo(q, &tt);
                                const ON_3dPoint cc = ln.PointAt(std::clamp(tt, 0.0, 1.0));
                                if (cc.DistanceTo(q) < bd) bd = cc.DistanceTo(q), c = cc;
                            }
                        }
                        const double d = c.DistanceTo(q), z = std::fabs(tn.z);
                        const double eps = 1e-6 * std::max(1.0, d);
                        if (d < bestD - eps || (d <= bestD + eps && z < bestZ)) bestD = std::min(d, bestD), bestZ = z, bestN = tn;
                    }
                    return bestN;
                };
                for (size_t i = 0; i < pts.size(); ++i) {
                    ON_3dVector n = ON_3dVector::ZeroVector;
                    if (i < a.in[3].size())
                        if (const ON_3dVector* f = a.in[3][i].asVector()) n = *f;
                    if (n.IsZero()) n = nearestNormal(pts[i]);
                    n.Unitize();
                    facing.push_back(n);
                    // which building: the nearest one's box
                    int best = 0;
                    double bestD = 1e300;
                    for (size_t b = 0; b < buildings.size(); ++b) {
                        ON_BoundingBox box;
                        buildings[b]->GetBoundingBox(box, false);
                        const double dd = box.IsValid() ? box.ClosestPoint(pts[i]).DistanceTo(pts[i]) : 1e300;
                        if (dd < bestD) bestD = dd, best = int(b);
                    }
                    ON_BoundingBox box;
                    buildings[size_t(best)]->GetBoundingBox(box, false);
                    const double fh = p.floorHeight / std::max(1e-12, mpu);
                    building.push_back(best);
                    floor.push_back(1 + std::max(0, int(std::floor((pts[i].z - box.m_min.z) / fh + 1e-6))));
                }
                hours = sunlightHoursAtPoints(pts, facing, blockers, p, a.ctx.cancel);
            } else {
                const SunlightResult r = computeSunlight(buildings, blockers, p, a.ctx.cancel);
                skippedParty = r.partyFacades, skippedBlank = r.blankFacades;
                for (const SunlightSample& s : r.samples) {
                    pts.push_back(s.p), facing.push_back(s.n), hours.push_back(s.hours);
                    building.push_back(s.building), floor.push_back(s.floor);
                }
                table = sunlightTable(r);
            }
            if (dn::interrupted()) return error = tr("Stopped."), false;
            const size_t n = pts.size();
            if (given && table.empty()) {
                // the table: each building's floors, the worst point of each (as computeSunlight's)
                SunlightResult r;
                r.params = p;
                for (size_t b = 0; b < buildings.size(); ++b) r.names.push_back(std::to_string(b + 1) + "#");
                std::map<std::pair<int, int>, SunlightRow> rows;
                for (size_t i = 0; i < n; ++i) {
                    SunlightRow& row = rows[{building[i], floor[i]}];
                    if (row.samples == 0) row.building = building[i], row.floor = floor[i], row.minHours = hours[i];
                    row.minHours = std::min(row.minHours, hours[i]);
                    ++row.samples;
                    if (hours[i] < p.required - 1e-9) ++row.failing;
                }
                for (auto& [key, row] : rows) row.pass = row.failing == 0, r.rows.push_back(row);
                table = sunlightTable(r);
            }
            auto cloud = std::make_unique<ON_PointCloud>();
            for (size_t i = 0; i < n; ++i) cloud->m_P.Append(pts[i]), cloud->m_N.Append(facing[i]);
            cloud->BoundingBox();
            auto ch = makeColumn("sun_hours", Domain::Point, AType::Number, n);
            auto cpass = makeColumn("pass", Domain::Point, AType::Flag, n);
            auto cfail = makeColumn("fail", Domain::Point, AType::Flag, n);
            auto cfloor = makeColumn("floor", Domain::Point, AType::Integer, n);
            auto cb = makeColumn("building", Domain::Point, AType::Integer, n);
            auto cf = makeColumn("facing", Domain::Point, AType::Vector, n);
            size_t passing = 0;
            for (size_t i = 0; i < n; ++i) {
                const bool ok = hours[i] >= p.required - 1e-9;
                passing += ok;
                ch->num[i] = hours[i], cpass->flag[i] = ok, cfail->flag[i] = !ok;
                cfloor->ints[i] = floor[i], cb->ints[i] = building[i] + 1, cf->vec[i] = facing[i];
                a.out[1].push_back(Value::number(hours[i]));
                a.out[2].push_back(Value::boolean(ok));
            }
            if (n) {
                auto attrs = std::make_shared<Attributes>();
                attrs->columns = {ch, cpass, cfail, cfloor, cb, cf};
                a.out[0].push_back(Value::geometry(withAttributes(GeomPtr(cloud.release()), attrs)));
            } else {
                a.warnings.push_back(tr("No window points: no facade could get the hours on that day (or Windows was empty)."));
            }
            a.out[3].push_back(Value::text(table));
            char b[200];
            std::snprintf(b, sizeof b, "%s %g-%g h (true solar time), >= %g h: %zu of %zu windows pass", dayLabel.c_str(), p.start, p.end, p.required, passing, n);
            std::string summary = b;
            if (skippedParty || skippedBlank) {  // card 46B
                std::snprintf(b, sizeof b, "; %d facades against another building and %d blank walls have no windows", skippedParty, skippedBlank);
                summary += b;
            }
            a.out[4].push_back(Value::text(summary));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Residential sunlight to the code (大寒 / 冬至, true solar time) at window points on every floor of each facade, or at given points: each point carries sun_hours, floor, building, facing and the groups pass and fail"));
        withLengths(k, {LengthMode::Metres, {{"Sill", 0.9, 1, 0, 3, "a sill"}, {"Floor Height", 3, 1, 2, 30, "a storey"}, {"Spacing", 3, 1, 0.5, 100, "window spacing"}, {"Metres Per Unit", 0, 0}}});  // card 46A
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool envAttributeKindsAdded = addKindSource([] { return envAttributeKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib
