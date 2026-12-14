// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52B (docs/commands/structure.md section 4): StructureFunicular. Select the form, set the options, Enter: on 52A's
// supports the form is meshed, the hanging net (or, for a saddle, a prestressed tension net) is found on the same
// supports and the form compared with it point by point. Drawn on sublayers of "Structure funicular": the deviation in
// bands of one colour (Deviation), the found form (Funicular), the zones above 5 % outlined (Zones), the largest
// deviations marked with their share of the rise (Marks) and, when asked, the form blended toward the found one (Blend:
// a new mesh; the form is never changed). A new run replaces the last one's objects (a blend stays until the next
// blend). The numbers are on the command line and in the objects' user strings (struct.funicular.*). Concept only.
//   StructureFunicular [Ground=Auto|z] [Supports=Auto|Pick] [Mode=Auto|Compression|Tension] [Density=1000]
//                      [Blend=0..100] [Marks=3] [Found=Yes|No]
// A command of its own rather than an option of StructureSuggest: it makes its own objects and takes its own options
// (density, mode, blend), and it takes a few seconds where StructureSuggest is instant; StructureSuggest Deviation=Yes
// runs the same finding (without drawing) to rank with the deviation.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/Annotation.h"
#include "core/Command.h"
#include "core/PointInput.h"
#include "core/StructureFunicular.h"
#include "core/Tr.h"
#include "core/nodes/ModelContent.h"

namespace dn {

namespace {

namespace st = dn::structure;

std::string lowerOf(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lowerOf(typed), n = lowerOf(name);
    return t.size() >= 2 && n.rfind(t, 0) == 0;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const char* kDeviationLayer = "Structure funicular::Deviation";
const char* kFoundLayer = "Structure funicular::Funicular";
const char* kZonesLayer = "Structure funicular::Zones";
const char* kMarksLayer = "Structure funicular::Marks";
const char* kBlendLayer = "Structure funicular::Blend";

std::string pc(double share)
{
    char b[24];
    std::snprintf(b, sizeof b, share < 0.095 ? "%.1f%%" : "%.0f%%", share * 100);
    return b;
}
std::string pt(const ON_3dPoint& p)
{
    char b[96];
    std::snprintf(b, sizeof b, "%.6g,%.6g,%.6g", p.x, p.y, p.z);
    return b;
}

class StructureFunicularCommand : public Command {
public:
    const char* name() const override { return "StructureFunicular"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) {
            Step s = take(ctx);
            if (s.state == Step::State::Continue && ctx.optionsWaiting) s.prompt.enterAfterOptions = true;
            return s;
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_stage == Stage::Supports) {
                m_stage = Stage::Settings;
                return cont(prompt());
            }
            return {Step::State::Cancelled, {}, {}};
        }
        if (m_stage == Stage::Select) {
            if (in.kind == Input::Kind::Enter) return take(ctx);
            return cont(prompt(), "Select the form (surfaces, polysurfaces, SubD or meshes), then press Enter.");
        }
        if (m_stage == Stage::Supports) {
            if (in.kind == Input::Kind::Point) {
                m_points.push_back(in.point);
                return cont(prompt(), std::to_string(m_points.size()) + " support point(s).");
            }
            if (in.kind == Input::Kind::Text)
                if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
                    m_points.push_back(*p);
                    return cont(prompt(), std::to_string(m_points.size()) + " support point(s).");
                }
            if (in.kind == Input::Kind::Enter) {
                m_stage = Stage::Settings;
                if (m_points.empty()) return cont(prompt(), "No support points: Supports is Auto again.");
                return finish(ctx);
            }
            if (in.kind != Input::Kind::Text) return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return finish(ctx);
        if (in.kind != Input::Kind::Text) return cont(prompt());
        std::string name = in.text, value;
        if (const size_t eq = in.text.find('='); eq != std::string::npos) name = in.text.substr(0, eq), value = in.text.substr(eq + 1);
        const std::string v = lowerOf(value);
        if (isOption(name, "Ground")) {
            if (v.empty() || v == "auto") m_ground.reset();
            else if (const auto n = parseNumber(value)) m_ground = *n;
            else return cont(prompt(), "Ground is Auto (the form's lowest point) or a level (a z value).");
            return cont(prompt());
        }
        if (isOption(name, "Supports")) {
            if (v == "auto") {
                m_points.clear();
                return cont(prompt());
            }
            m_stage = Stage::Supports;
            return cont(prompt());
        }
        if (isOption(name, "Mode")) {
            if (v.empty()) m_mode = st::FunicularMode((int(m_mode) + 1) % 3);
            else if (v == "auto") m_mode = st::FunicularMode::Auto;
            else if (v.rfind("comp", 0) == 0) m_mode = st::FunicularMode::Compression;
            else if (v.rfind("tens", 0) == 0) m_mode = st::FunicularMode::Tension;
            else return cont(prompt(), "Mode is Auto (tension for a saddle), Compression or Tension.");
            return cont(prompt());
        }
        if (isOption(name, "Density")) {
            const auto n = parseNumber(value);
            if (!n || *n < st::kFunicularNodesMin || *n > st::kFunicularNodesMax)
                return cont(prompt(), "Density is about how many nodes the net has: " + std::to_string(st::kFunicularNodesMin) + " to " +
                                          std::to_string(st::kFunicularNodesMax) + " (" + std::to_string(st::kFunicularNodesDefault) + " by default).");
            m_nodes = int(std::lround(*n));
            return cont(prompt());
        }
        if (isOption(name, "Blend")) {
            std::string t = value;
            if (!t.empty() && t.back() == '%') t.pop_back();
            const auto n = parseNumber(t);
            if (!n || *n < 0 || *n > 100) return cont(prompt(), "Blend is 0 to 100 (% of the way toward the found form; 0: none).");
            m_blend = *n;
            return cont(prompt());
        }
        if (isOption(name, "Marks")) {
            const auto n = parseNumber(value);
            if (!n || *n < 0 || *n > 20) return cont(prompt(), "Marks is how many of the largest deviations are marked (0 to 20).");
            m_marks = int(std::lround(*n));
            return cont(prompt());
        }
        if (isOption(name, "Found")) {
            m_found = v.empty() ? !m_found : (v == "yes" || v == "true" || v == "on");
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        pv.markers = m_points;
        return pv;
    }

private:
    enum class Stage { Select, Settings, Supports };
    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_ids;
    std::optional<double> m_ground;
    std::vector<ON_3dPoint> m_points;
    st::FunicularMode m_mode = st::FunicularMode::Auto;
    int m_nodes = st::kFunicularNodesDefault;
    double m_blend = 0;
    int m_marks = 3;
    bool m_found = true;

    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Select:
            p.text = "Select the form to compare (surfaces, polysurfaces, SubD, meshes). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes | SelectSubD;
            return p;
        case Stage::Supports:
            p.text = "Pick the support points (" + std::to_string(m_points.size()) + " so far). Press Enter when done";
            return p;
        case Stage::Settings: break;
        }
        p.text = "Press Enter to find the form";
        char g[40] = "Auto";
        if (m_ground) std::snprintf(g, sizeof g, "%g", *m_ground);
        char b[16];
        std::snprintf(b, sizeof b, "%g", m_blend);
        p.options = {{"Ground", g},
                     {"Supports", m_points.empty() ? "Auto" : std::to_string(m_points.size()) + " points"},
                     {"Mode", m_mode == st::FunicularMode::Compression ? "Compression" : m_mode == st::FunicularMode::Tension ? "Tension" : "Auto"},
                     {"Density", std::to_string(m_nodes)},
                     {"Blend", b},
                     {"Marks", std::to_string(m_marks)},
                     {"Found", m_found ? "Yes" : "No"}};
        return p;
    }

    Step take(CommandContext& ctx)
    {
        m_ids.clear();
        size_t other = 0;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            const ON_Geometry* g = o ? o->geometry.get() : nullptr;
            if (ON_Brep::Cast(g) || ON_Mesh::Cast(g) || ON_SubD::Cast(g) || ON_Extrusion::Cast(g)) m_ids.push_back(id);
            else ++other;
        }
        if (m_ids.empty()) return {Step::State::Cancelled, {}, "StructureFunicular compares surfaces, polysurfaces, SubD and meshes: select the form first."};
        ctx.doc.clearSelection();
        m_stage = Stage::Settings;
        return cont(prompt(), other ? std::to_string(other) + " object(s) skipped: not a surface, polysurface, SubD or mesh." : std::string());
    }

    void clearLayer(Document& doc, const char* path)
    {
        const int layer = nodes::model::findLayer(doc, path);
        if (layer < 0) return;
        std::vector<ObjectId> ids;
        for (const Object& o : doc.objects())
            if (o.layer == layer) ids.push_back(o.id);
        for (ObjectId id : ids) doc.remove(id);
    }

    void bake(CommandContext& ctx, const st::FunicularResult& r)
    {
        Document& doc = ctx.doc;
        for (const char* l : {kDeviationLayer, kFoundLayer, kZonesLayer, kMarksLayer}) clearLayer(doc, l);
        const std::string mode = r.tension ? "tension" : "compression";
        const ON_Color ink(23, 25, 28), deep = st::deviationBandColor(st::kDeviationBands - 1);
        const int dev = nodes::model::ensureLayer(doc, kDeviationLayer);
        double bandArea = 0;
        for (const st::DeviationBand& band : r.bands) bandArea += band.area;
        for (int b = 0; b < int(r.bands.size()); ++b) {
            const st::DeviationBand& band = r.bands[size_t(b)];
            if (band.mesh.m_F.Count() == 0) continue;
            const ObjectId id = doc.add(band.mesh, dev);
            if (!id) continue;
            const std::string range = b + 1 < int(r.bands.size()) ? pc(band.lo) + "-" + pc(band.hi) : "over " + pc(band.lo);
            doc.setObjectColor(id, band.color);
            doc.setObjectName(id, "Deviation " + range);
            // struct.region: the viewport draws it as an analysis overlay (its colour in Shaded, no face edges).
            doc.setObjectUserStrings(id, {{"struct.region", "deviation"},
                                          {"struct.funicular.band", range},
                                          {"struct.funicular.area_share", pc(band.area / std::max(1e-12, bandArea))}});
        }
        if (m_found) {
            // The found form crosses the form and its map: its layer starts off (turn it on to see it); once there, the
            // user's switch is kept.
            const bool fresh = nodes::model::findLayer(doc, kFoundLayer) < 0;
            const int layer = nodes::model::ensureLayer(doc, kFoundLayer);
            if (fresh && layer >= 0) {
                Layer l = doc.layers()[size_t(layer)];
                l.visible = false;
                doc.setLayer(layer, l);
            }
            const ObjectId id = doc.add(r.found, layer);
            char idx[16];
            std::snprintf(idx, sizeof idx, "%.2f", r.index);
            if (id) {
                doc.setObjectColor(id, ON_Color(120, 124, 130));
                doc.setObjectName(id, r.tension ? "Tension form" : "Compression form");
                doc.setObjectUserStrings(id, {{"struct.funicular.mode", mode},
                                              {"struct.funicular.reading", st::deviationLevelKey(r.level)},
                                              {"struct.funicular.max_pct", pc(r.maxShare)},
                                              {"struct.funicular.max_at", pt(r.maxAt)},
                                              {"struct.funicular.p90_pct", pc(r.p90Share)},
                                              {"struct.funicular.mean_pct", pc(r.meanShare)},
                                              {"struct.funicular.index", idx},
                                              {"struct.funicular.zones", std::to_string(r.zones.size())},
                                              {"struct.funicular.nodes", std::to_string(r.nodes)},
                                              {"struct.funicular.rounds", std::to_string(r.rounds)},
                                              {"struct.funicular.ms", std::to_string(std::lround(r.ms))},
                                              {"struct.funicular.concept", st::conceptNote()}});
            }
        }
        if (!r.zones.empty()) {
            const int layer = nodes::model::ensureLayer(doc, kZonesLayer);
            int k = 0;
            for (const st::DeviationZone& z : r.zones) {
                ++k;
                for (const ON_Polyline& pl : z.outline) {
                    const ObjectId id = doc.add(ON_PolylineCurve(pl), layer);
                    if (!id) continue;
                    doc.setObjectColor(id, deep);
                    doc.setObjectName(id, "Zone " + std::to_string(k) + " up to " + pc(z.peak));
                    doc.setObjectUserStrings(id, {{"struct.funicular.zone", std::to_string(k)},
                                                  {"struct.funicular.zone_peak_pct", pc(z.peak)},
                                                  {"struct.funicular.zone_at", pt(z.at)},
                                                  {"struct.funicular.zone_side", z.sign > 0 ? "above" : "below"}});
                }
            }
        }
        if (!r.marks.empty()) {
            const int layer = nodes::model::ensureLayer(doc, kMarksLayer);
            for (const st::DeviationMark& m : r.marks) {
                const auto dot = makeDot(m.at, pc(m.share));
                const ObjectId id = dot ? doc.add(*dot, layer) : 0;
                if (!id) continue;
                doc.setObjectColor(id, ink);
                doc.setObjectUserStrings(id, {{"struct.funicular.mark_pct", pc(m.share)}, {"struct.funicular.mark_side", m.sign > 0 ? "above" : "below"}});
            }
        }
        if (r.blend > 0 && r.blended.m_F.Count()) {
            char nm[64];
            std::snprintf(nm, sizeof nm, "Blend %.0f%%", r.blend * 100);
            const int layer = nodes::model::ensureLayer(doc, kBlendLayer);
            const ObjectId id = doc.add(r.blended, layer);
            if (id) {
                doc.setObjectColor(id, ON_Color(205, 208, 212));  // a quiet grey: a reference form, not a result to read
                doc.setObjectName(id, std::string(nm) + (r.tension ? " toward the tension form" : " toward the compression form"));
                doc.setObjectUserStrings(id, {{"struct.funicular.blend_pct", std::to_string(std::lround(r.blend * 100))}, {"struct.funicular.mode", mode}});
            }
        }
    }

    Step finish(CommandContext& ctx)
    {
        st::FunicularRequest rq;
        for (ObjectId id : m_ids)
            if (const Object* o = ctx.doc.find(id)) rq.forms.push_back(o->geometry);
        if (rq.forms.empty()) return {Step::State::Cancelled, {}, "StructureFunicular: the form is gone."};
        rq.groundZ = m_ground;
        rq.supports = m_points;
        rq.mode = m_mode;
        rq.nodes = m_nodes;
        rq.blend = m_blend / 100;
        rq.marks = m_marks;
        rq.metersPerUnit = ON::UnitScale(ctx.doc.units(), ON::LengthUnitSystem::Meters);
        const st::FunicularResult r = st::funicular(rq);
        if (r.needSupports && m_points.empty()) {
            m_stage = Stage::Supports;
            return cont(prompt(), "No supports found: pick the support points.");
        }
        if (!r.ok) return {Step::State::Cancelled, {}, r.error};
        bake(ctx, r);
        const bool zh = languageStore().current && languageStore().current() == "zh_CN";
        std::string text = st::funicularReport(r, zh);
        {
            const std::string where = zh ? "画在图层 Structure funicular::Deviation（偏差分档）、Zones（区域轮廓）、Marks（最大的几处）；找形形状在 ::Funicular"
                                           "（第一次是关着的，打开就能看到）" + std::string(r.blend > 0 ? "，混合结果在 ::Blend。" : "。")
                                         : "Drawn on the layers Structure funicular::Deviation (bands), Zones (outlines), Marks (the largest); the found form on "
                                           "::Funicular (off at first: turn it on to see it)" + std::string(r.blend > 0 ? ", the blend on ::Blend." : ".");
            const size_t at = text.rfind(st::conceptNote());
            text.insert(at == std::string::npos ? text.size() : at, where + "\n");
        }
        if (ctx.showText && ctx.windows()) {
            ctx.showText("StructureFunicular", text);
            char b[200];
            std::snprintf(b, sizeof b, "StructureFunicular: %s deviation, largest %s, %d nodes, %d rounds, %.0f ms. ", st::deviationLevelKey(r.level),
                          pc(r.maxShare).c_str(), r.nodes, r.rounds, r.ms);
            return {Step::State::Done, {}, std::string(b) + st::conceptNote()};
        }
        return {Step::State::Done, {}, text};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("StructureFunicular", dn::StructureFunicularCommand())
