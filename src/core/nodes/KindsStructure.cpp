// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52A (docs/commands/structure.md): Structure Suggest (struct.suggest), and card 52B: Structure Funicular
// (struct.funicular, the StructureFunicular command as a node), and card 52C: Structure Layout (struct.layout, the
// StructureLayout command as a node: one system laid on the form). Structure Suggest is the
// node form of the StructureSuggest command: the form read for a structure (curvature regions, supports, span, rise,
// cantilever, openings) and the candidate structural systems ranked, with reasons, risks and rule-of-thumb sizes.
// Concept only, to be confirmed by a structural engineer. Geometry and the ground level are in the model's units; the
// report says lengths in metres.
#include <algorithm>
#include <cmath>
#include <sstream>

#include "core/Document.h"
#include "core/StructureFunicular.h"
#include "core/StructureLayout.h"
#include "core/StructureSuggest.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace st = dn::structure;

std::vector<NodeKind> structureKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("struct.suggest", "Structure Suggest", "Structure");
        k.inputs = {whole("Forms", Type::Geometry),       maybe(in("Ground", Type::Number)), maybe(in("Terrain", Type::Geometry)),
                    maybe(whole("Supports", Type::Point)), in("Use", Type::Text, text("auto")), in("Show", Type::Integer, integer(3)),
                    in("Material", Type::Text, text("default")), maybe(in("Add", Type::Text))};
        Port systems = out("Systems", Type::Text), scores = out("Scores", Type::Number), regions = out("Regions", Type::Geometry),
             kinds = out("Kinds", Type::Text), supports = out("Supports", Type::Geometry);
        systems.list = scores.list = regions.list = kinds.list = supports.list = true;
        k.outputs = {out("Report", Type::Text), systems, scores, regions, kinds, supports, out("Features", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            st::Request rq;
            for (const Value& v : a.in[0])
                if (const auto* g = v.asGeometry(); g && *g) rq.forms.push_back(*g);
            if (rq.forms.empty()) {
                error = tr("Forms takes surfaces, polysurfaces, SubD or meshes.");
                return false;
            }
            if (!a.in[1].empty()) rq.groundZ = number(a.in[1]);
            if (!a.in[2].empty())
                if (const auto* g = a.in[2][0].asGeometry(); g && *g) rq.terrain = *g;
            for (const Value& v : a.in[3])
                if (const ON_3dPoint* p = v.asPoint()) rq.supports.push_back(*p);
            const std::string use = words(a.in[4]);
            rq.use = use == "roof" ? st::Use::Roof : (use == "floors" || use == "floor") ? st::Use::Floors : st::Use::Unknown;
            rq.count = int(std::max<long long>(0, integerOf(a.in[5])));
            const std::string mat = words(a.in[6]);
            if (mat == "steel" || mat == "timber" || mat == "concrete") rq.material = mat;
            if (!a.in[7].empty()) {
                std::stringstream ss(words(a.in[7]));
                for (std::string item; std::getline(ss, item, ',');) {
                    item.erase(0, item.find_first_not_of(' '));
                    item.erase(item.find_last_not_of(' ') + 1);
                    if (!item.empty()) rq.add.push_back(item);
                }
            }
            rq.metersPerUnit = a.ctx.model ? ON::UnitScale(a.ctx.model->units(), ON::LengthUnitSystem::Meters) : 1.0;
            if (!(rq.metersPerUnit > 0)) rq.metersPerUnit = 1;
            const st::Result r = st::suggest(rq);
            if (!r.ok) {
                error = r.error;
                return false;
            }
            const bool zh = languageStore().current && languageStore().current() == "zh_CN";
            a.out[0].push_back(Value::text(st::report(r, zh)));
            for (size_t i : r.shown) {
                a.out[1].push_back(Value::text(r.ranked[i].system->id));
                a.out[2].push_back(Value::number(std::round(r.ranked[i].score)));
            }
            for (const st::Region& reg : r.regions) {
                auto m = std::make_unique<ON_Mesh>(reg.mesh);
                const ON_Color c = st::curvColor(reg.kind);
                m->m_C.SetCount(0);
                for (int i = 0; i < m->m_V.Count(); ++i) m->m_C.Append(c);
                a.out[3].push_back(geometry(std::move(m)));
                a.out[4].push_back(Value::text(st::curvKey(reg.kind)));
            }
            for (const st::SupportGroup& g : r.supports) {
                if (g.lines.empty()) a.out[5].push_back(Value::point(g.centre));
                for (const ON_Line& l : g.lines) a.out[5].push_back(geometry(std::make_unique<ON_LineCurve>(l)));
            }
            a.out[6].push_back(Value::text(json::write(st::resultJson(r), 1)));
            for (const std::string& n : r.notes) a.warnings.push_back(n);
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Reads a form for a structure (curvature regions, supports, span, rise, cantilever, openings) and lists candidate structural systems with reasons, risks and rule-of-thumb sizes. Concept only, to be confirmed by a structural engineer"));
        ks.push_back(std::move(k));
    }
    {
        // Card 52B: the form against the compression-only (or, for a saddle, the tension) form on the same supports.
        NodeKind k = kind("struct.funicular", "Structure Funicular", "Structure");
        k.inputs = {whole("Forms", Type::Geometry), maybe(whole("Supports", Type::Geometry)), in("Density", Type::Integer, integer(st::kFunicularNodesDefault)),
                    in("Mode", Type::Text, text("auto")), in("Blend", Type::Number, num(0)), maybe(in("Ground", Type::Number))};
        Port map = out("Map", Type::Geometry), deviation = out("Deviation", Type::Number), zones = out("Zones", Type::Geometry);
        map.list = deviation.list = zones.list = true;
        k.outputs = {out("Funicular", Type::Geometry), out("Mesh", Type::Geometry), deviation, map, zones, out("Max", Type::Number),
                     out("Reading", Type::Text), out("Blended", Type::Geometry), out("Report", Type::Text), out("Data", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            st::FunicularRequest rq;
            for (const Value& v : a.in[0])
                if (const auto* g = v.asGeometry(); g && *g) rq.forms.push_back(*g);
            if (rq.forms.empty()) {
                error = tr("Forms takes surfaces, polysurfaces, SubD or meshes.");
                return false;
            }
            // Supports: points, or curves (points along them).
            for (const Value& v : a.in[1]) {
                if (const ON_3dPoint* p = v.asPoint()) {
                    rq.supports.push_back(*p);
                    continue;
                }
                const ON_Geometry* g = geometryOf(v);
                if (const ON_Curve* c = ON_Curve::Cast(g)) {
                    const ON_Interval d = c->Domain();
                    const int n = c->IsLinear() ? 24 : 64;
                    for (int i = 0; i <= n; ++i) rq.supports.push_back(c->PointAt(d.ParameterAt(double(i) / n)));
                } else if (const ON_Point* p = ON_Point::Cast(g)) {
                    rq.supports.push_back(p->point);
                }
            }
            rq.nodes = int(std::clamp<long long>(integerOf(a.in[2]), st::kFunicularNodesMin, st::kFunicularNodesMax));
            const std::string mode = words(a.in[3]);
            rq.mode = mode.rfind("comp", 0) == 0 ? st::FunicularMode::Compression : mode.rfind("tens", 0) == 0 ? st::FunicularMode::Tension : st::FunicularMode::Auto;
            rq.blend = std::clamp(number(a.in[4]), 0.0, 100.0) / 100;
            if (!a.in[5].empty()) rq.groundZ = number(a.in[5]);
            rq.metersPerUnit = a.ctx.model ? ON::UnitScale(a.ctx.model->units(), ON::LengthUnitSystem::Meters) : 1.0;
            if (!(rq.metersPerUnit > 0)) rq.metersPerUnit = 1;
            const st::FunicularResult r = st::funicular(rq);
            if (!r.ok) {
                error = r.needSupports ? tr("Nothing touches the ground: give Supports (points or curves).") : r.error;
                return false;
            }
            const bool zh = languageStore().current && languageStore().current() == "zh_CN";
            a.out[0].push_back(geometry(std::make_unique<ON_Mesh>(r.found)));
            a.out[1].push_back(geometry(std::make_unique<ON_Mesh>(r.design)));
            for (double d : r.deviation) a.out[2].push_back(Value::number(std::isnan(d) ? 0.0 : std::round(d / r.rise * 1000) / 10));
            for (const st::DeviationBand& b : r.bands) {
                if (b.mesh.m_F.Count() == 0) continue;
                auto m = std::make_unique<ON_Mesh>(b.mesh);
                m->m_C.SetCount(0);
                for (int i = 0; i < m->m_V.Count(); ++i) m->m_C.Append(b.color);
                a.out[3].push_back(geometry(std::move(m)));
            }
            for (const st::DeviationZone& z : r.zones)
                for (const ON_Polyline& pl : z.outline) a.out[4].push_back(geometry(std::make_unique<ON_PolylineCurve>(pl)));
            a.out[5].push_back(Value::number(std::round(r.maxShare * 1000) / 10));
            a.out[6].push_back(Value::text(st::deviationLevelKey(r.level)));
            if (r.blend > 0) a.out[7].push_back(geometry(std::make_unique<ON_Mesh>(r.blended)));
            a.out[8].push_back(Value::text(st::funicularReport(r, zh)));
            a.out[9].push_back(Value::text(json::write(st::funicularJson(r), 1)));
            for (const std::string& n : r.notes) a.warnings.push_back(n);
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Finds the compression-only form (the hanging net turned upside down; for a saddle a prestressed tension net) on the form's supports and gives the deviation of the form from it, as a share of the rise, banded, with the zones above 5% outlined; Blend moves a copy toward it. Concept only, to be confirmed by a structural engineer"));
        ks.push_back(std::move(k));
    }
    {
        // Card 52C: one system laid out on the form (the StructureLayout command as a node).
        NodeKind k = kind("struct.layout", "Structure Layout", "Structure");
        k.inputs = {whole("Forms", Type::Geometry), in("System", Type::Text, text("auto")), in("Grid", Type::Text, text("auto")),
                    in("Spacing", Type::Number, num(0)),   in("Material", Type::Text, text("default")), maybe(whole("Supports", Type::Geometry)),
                    maybe(in("Ground", Type::Number))};
        Port primary = out("Primary", Type::Geometry), secondary = out("Secondary", Type::Geometry), supports = out("Supports", Type::Geometry),
             solids = out("Solids", Type::Geometry), shells = out("Shells", Type::Geometry), nodesOut = out("Nodes", Type::Point);
        primary.list = secondary.list = supports.list = solids.list = shells.list = nodesOut.list = true;
        k.outputs = {primary, secondary, supports, solids, shells, nodesOut, out("Length", Type::Number), out("Panels", Type::Integer),
                     out("Not Flat", Type::Integer), out("Report", Type::Text), out("Data", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            st::LayoutRequest rq;
            for (const Value& v : a.in[0])
                if (const auto* g = v.asGeometry(); g && *g) rq.forms.push_back(*g);
            if (rq.forms.empty()) {
                error = tr("Forms takes surfaces, polysurfaces, SubD or meshes.");
                return false;
            }
            const std::string sys = words(a.in[1]);
            if (sys != "auto" && !sys.empty()) rq.system = sys;
            const std::string grid = words(a.in[2]);
            if (grid != "auto" && !grid.empty()) {
                const auto g = st::gridNamed(grid);
                if (!g) {
                    error = tr("Grid is auto, triangles, quads, curvature, geodesic, slices, arches, ribs or diagrid.");
                    return false;
                }
                rq.grid = *g;
            }
            rq.spacing = std::max(0.0, number(a.in[3]));
            const std::string mat = words(a.in[4]);
            if (mat == "steel" || mat == "timber" || mat == "concrete") rq.material = mat;
            for (const Value& v : a.in[5]) {
                if (const ON_3dPoint* p = v.asPoint()) {
                    rq.supports.push_back(*p);
                    continue;
                }
                const ON_Geometry* g = geometryOf(v);
                if (const ON_Curve* c = ON_Curve::Cast(g)) {
                    const ON_Interval d = c->Domain();
                    const int n = c->IsLinear() ? 24 : 64;
                    for (int i = 0; i <= n; ++i) rq.supports.push_back(c->PointAt(d.ParameterAt(double(i) / n)));
                } else if (const ON_Point* p = ON_Point::Cast(g))
                    rq.supports.push_back(p->point);
            }
            if (!a.in[6].empty()) rq.groundZ = number(a.in[6]);
            rq.metersPerUnit = a.ctx.model ? ON::UnitScale(a.ctx.model->units(), ON::LengthUnitSystem::Meters) : 1.0;
            if (!(rq.metersPerUnit > 0)) rq.metersPerUnit = 1;
            if (a.ctx.model) rq.tolerance = a.ctx.model->absoluteTolerance();
            const st::LayoutResult r = st::layout(rq);
            if (!r.ok) {
                error = r.needSupports ? tr("Nothing touches the ground: give Supports (points or curves).") : r.error;
                return false;
            }
            const bool zh = languageStore().current && languageStore().current() == "zh_CN";
            for (const st::Member& m : r.members) a.out[size_t(st::roleLayer(m.role))].push_back(geometry(std::make_unique<ON_PolylineCurve>(m.line)));
            for (int L = 0; L < 3; ++L) {
                std::vector<st::Role> roles;
                for (int i = 0; i < 6; ++i)
                    if (st::roleLayer(st::Role(i)) == L) roles.push_back(st::Role(i));
                ON_Mesh mesh = st::memberMesh(r.members, roles);
                if (mesh.m_F.Count()) a.out[3].push_back(geometry(std::make_unique<ON_Mesh>(std::move(mesh))));
            }
            for (const auto& g : r.shells)
                if (g) a.out[4].push_back(geometry(std::unique_ptr<ON_Geometry>(g->Duplicate())));
            for (const ON_3dPoint& p : r.nodes) a.out[5].push_back(Value::point(p));
            a.out[6].push_back(Value::number(std::round(r.totalLength * r.metersPerUnit * 10) / 10));
            a.out[7].push_back(Value::integer(r.panels));
            a.out[8].push_back(Value::integer(r.nonPlanar));
            a.out[9].push_back(Value::text(st::layoutReport(r, zh)));
            a.out[10].push_back(Value::text(json::write(st::layoutJson(r), 1)));
            for (const std::string& n : r.notes) a.warnings.push_back(n);
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Lays one structural system on the form: its grid (the system's own, or Grid: triangles, quads, principal curvature lines, geodesics, slices, arches, ribs, diagrid), members with sections and rule-of-thumb sizes, shells thickened, supports; Length is the total member length in metres, Panels and Not Flat the panels and those not flat. Concept only, to be confirmed by a structural engineer"));
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool structureKindsAdded = addKindSource([] { return structureKinds(); });

}  // namespace

// The words the Structure nodes' names, ports and category use (for tools/i18n; the editor translates each).
const std::vector<std::string>& structureWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Structure"), QT_TRANSLATE_NOOP("DNURBS", "Structure Suggest"), QT_TRANSLATE_NOOP("DNURBS", "Forms"),
        QT_TRANSLATE_NOOP("DNURBS", "Terrain"),   QT_TRANSLATE_NOOP("DNURBS", "Supports"),          QT_TRANSLATE_NOOP("DNURBS", "Use"),
        QT_TRANSLATE_NOOP("DNURBS", "Show"),      QT_TRANSLATE_NOOP("DNURBS", "Material"),          QT_TRANSLATE_NOOP("DNURBS", "Add"),
        QT_TRANSLATE_NOOP("DNURBS", "Report"),    QT_TRANSLATE_NOOP("DNURBS", "Systems"),           QT_TRANSLATE_NOOP("DNURBS", "Scores"),
        QT_TRANSLATE_NOOP("DNURBS", "Regions"),   QT_TRANSLATE_NOOP("DNURBS", "Kinds"),             QT_TRANSLATE_NOOP("DNURBS", "Features"),
        QT_TRANSLATE_NOOP("DNURBS", "Ground"),
        // Card 52B: Structure Funicular.
        QT_TRANSLATE_NOOP("DNURBS", "Structure Funicular"), QT_TRANSLATE_NOOP("DNURBS", "Density"), QT_TRANSLATE_NOOP("DNURBS", "Mode"),
        QT_TRANSLATE_NOOP("DNURBS", "Blend"), QT_TRANSLATE_NOOP("DNURBS", "Funicular"), QT_TRANSLATE_NOOP("DNURBS", "Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Deviation"), QT_TRANSLATE_NOOP("DNURBS", "Map"), QT_TRANSLATE_NOOP("DNURBS", "Zones"),
        QT_TRANSLATE_NOOP("DNURBS", "Max"), QT_TRANSLATE_NOOP("DNURBS", "Reading"), QT_TRANSLATE_NOOP("DNURBS", "Blended"),
        QT_TRANSLATE_NOOP("DNURBS", "Data"),
        // Card 52C: Structure Layout.
        QT_TRANSLATE_NOOP("DNURBS", "Structure Layout"), QT_TRANSLATE_NOOP("DNURBS", "System"), QT_TRANSLATE_NOOP("DNURBS", "Grid"),
        QT_TRANSLATE_NOOP("DNURBS", "Spacing"), QT_TRANSLATE_NOOP("DNURBS", "Primary"), QT_TRANSLATE_NOOP("DNURBS", "Secondary"),
        QT_TRANSLATE_NOOP("DNURBS", "Solids"), QT_TRANSLATE_NOOP("DNURBS", "Shells"), QT_TRANSLATE_NOOP("DNURBS", "Nodes"),
        QT_TRANSLATE_NOOP("DNURBS", "Length"), QT_TRANSLATE_NOOP("DNURBS", "Panels"), QT_TRANSLATE_NOOP("DNURBS", "Not Flat"),
    };
    return w;
}

}  // namespace dn::nodes::kindlib
