// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52A (docs/commands/structure.md): StructureSuggest. Select the form (surfaces, polysurfaces, SubD, meshes), set
// the options, Enter: the form is read (curvature regions, supports, span, rise, cantilever, openings) and the candidate
// structural systems are listed with reasons, risks and rule-of-thumb sizes. The regions are coloured on the form (a mesh
// per kind on the layer "Structure suggest::Regions", the supports and openings on their own sublayers; a new reading
// replaces them). When nothing touches the ground it asks for support points. Concept only, to be confirmed by a
// structural engineer.
//   StructureSuggest [Ground=Auto|z] [Terrain=None|Pick] [Supports=Auto|Pick] [Use=Auto|Roof|Floors] [Show=3|All|n]
//                    [Material=Default|Steel|Timber|Concrete] [Add=<system>] [Regions=Yes|No] [Deviation=No|Yes]
// Card 52B: Deviation=Yes ranks with the found-form deviation (StructureFunicular's finding, nothing drawn).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/StructureFunicular.h"
#include "core/StructureSuggest.h"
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

const char* kRegionsLayer = "Structure suggest::Regions";
const char* kSupportsLayer = "Structure suggest::Supports";
const char* kOpeningsLayer = "Structure suggest::Openings";

// Ground edges chained into polylines.
std::vector<ON_Polyline> chain(const std::vector<ON_Line>& lines, double tol)
{
    std::vector<ON_Polyline> out;
    std::vector<char> used(lines.size(), 0);
    for (size_t s = 0; s < lines.size(); ++s) {
        if (used[s]) continue;
        used[s] = 1;
        ON_Polyline pl;
        pl.Append(lines[s].from);
        pl.Append(lines[s].to);
        for (bool grew = true; grew;) {
            grew = false;
            for (size_t i = 0; i < lines.size(); ++i) {
                if (used[i]) continue;
                const ON_Line& l = lines[i];
                if (l.from.DistanceTo(*pl.Last()) < tol) pl.Append(l.to);
                else if (l.to.DistanceTo(*pl.Last()) < tol) pl.Append(l.from);
                else if (l.to.DistanceTo(pl[0]) < tol) pl.Insert(0, l.from);
                else if (l.from.DistanceTo(pl[0]) < tol) pl.Insert(0, l.to);
                else continue;
                used[i] = 1;
                grew = true;
            }
        }
        out.push_back(pl);
    }
    return out;
}

class StructureSuggestCommand : public Command {
public:
    const char* name() const override { return "StructureSuggest"; }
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
            if (m_stage == Stage::Supports || m_stage == Stage::Terrain) {
                m_stage = Stage::Settings;
                return cont(prompt());
            }
            return {Step::State::Cancelled, {}, {}};
        }
        if (m_stage == Stage::Select) {
            if (in.kind == Input::Kind::Enter) return take(ctx);
            return cont(prompt(), "Select the form (surfaces, polysurfaces, SubD or meshes), then press Enter.");
        }
        if (m_stage == Stage::Terrain) {
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            m_terrain = 0;
            for (ObjectId id : ctx.doc.selected())
                if (std::find(m_ids.begin(), m_ids.end(), id) == m_ids.end()) m_terrain = id;
            ctx.doc.clearSelection();
            m_stage = Stage::Settings;
            return cont(prompt(), m_terrain ? "Terrain picked." : "No terrain picked: the ground is a level.");
        }
        if (m_stage == Stage::Supports) {
            if (in.kind == Input::Kind::Point) {
                m_points.push_back(in.point);
                return cont(prompt(), std::to_string(m_points.size()) + " support point(s).");
            }
            if (in.kind == Input::Kind::Text) {
                if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
                    m_points.push_back(*p);
                    return cont(prompt(), std::to_string(m_points.size()) + " support point(s).");
                }
            }
            if (in.kind == Input::Kind::Enter) {
                m_askedSupports = true;
                m_stage = Stage::Settings;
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
        if (isOption(name, "Terrain")) {
            if (v == "none" || v == "no") {
                m_terrain = 0;
                return cont(prompt());
            }
            m_stage = Stage::Terrain;
            ctx.doc.clearSelection();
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
        if (isOption(name, "Use")) {
            if (v.empty()) m_use = st::Use((int(m_use) + 1) % 3);
            else if (v == "auto" || v == "unknown") m_use = st::Use::Unknown;
            else if (v == "roof") m_use = st::Use::Roof;
            else if (v == "floors" || v == "floor") m_use = st::Use::Floors;
            else return cont(prompt(), "Use is Auto, Roof or Floors.");
            return cont(prompt());
        }
        if (isOption(name, "Show")) {
            if (v == "all") m_count = 0;
            else if (const auto n = parseNumber(value); n && *n >= 1 && *n == std::floor(*n)) m_count = int(*n);
            else return cont(prompt(), "Show is a number of candidates (3 by default) or All.");
            return cont(prompt());
        }
        if (isOption(name, "Material")) {
            if (v.empty() || v == "default") m_material.clear();
            else if (v == "steel" || v == "timber" || v == "concrete") m_material = v;
            else return cont(prompt(), "Material is Default (each system's own), Steel, Timber or Concrete.");
            return cont(prompt());
        }
        if (isOption(name, "Add")) {
            if (value.empty() || v == "list") {
                std::string ids;
                for (const auto& s : st::builtInLibrary().systems) ids += (ids.empty() ? "" : ", ") + s.id;
                return cont(prompt(), "Systems: " + ids + ".");
            }
            if (!st::builtInLibrary().find(value)) return cont(prompt(), "No system called \"" + value + "\" (Add=List lists them).");
            m_add.push_back(value);
            return cont(prompt());
        }
        if (isOption(name, "Deviation")) {  // card 52B: rank with the found-form deviation
            m_deviation = v.empty() ? !m_deviation : (v == "yes" || v == "true" || v == "on");
            return cont(prompt());
        }
        if (isOption(name, "Regions")) {
            m_regions = v.empty() ? !m_regions : (v == "yes" || v == "true" || v == "on");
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
    enum class Stage { Select, Settings, Supports, Terrain };
    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_ids;
    std::optional<double> m_ground;
    ObjectId m_terrain = 0;
    std::vector<ON_3dPoint> m_points;
    st::Use m_use = st::Use::Unknown;
    int m_count = 3;
    std::string m_material;
    std::vector<std::string> m_add;
    bool m_regions = true;
    bool m_askedSupports = false;
    bool m_deviation = false;

    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Select:
            p.text = "Select the form to read (surfaces, polysurfaces, SubD, meshes). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes | SelectSubD;
            return p;
        case Stage::Terrain:
            p.text = "Select the terrain (a surface or mesh). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes;
            return p;
        case Stage::Supports:
            p.text = "Pick the support points (" + std::to_string(m_points.size()) + " so far). Press Enter when done";
            return p;
        case Stage::Settings: break;
        }
        p.text = "Press Enter to read the form";
        char g[40] = "Auto";
        if (m_ground) std::snprintf(g, sizeof g, "%g", *m_ground);
        p.options = {{"Ground", g},
                     {"Terrain", m_terrain ? "Picked" : "None"},
                     {"Supports", m_points.empty() ? "Auto" : std::to_string(m_points.size()) + " points"},
                     {"Use", m_use == st::Use::Roof ? "Roof" : m_use == st::Use::Floors ? "Floors" : "Auto"},
                     {"Show", m_count == 0 ? "All" : std::to_string(m_count)},
                     {"Material", m_material.empty() ? "Default" : m_material},
                     {"Add", m_add.empty() ? "None" : std::to_string(m_add.size())},
                     {"Regions", m_regions ? "Yes" : "No"},
                     {"Deviation", m_deviation ? "Yes" : "No"}};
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
        if (m_ids.empty()) return {Step::State::Cancelled, {}, "StructureSuggest reads surfaces, polysurfaces, SubD and meshes: select the form first."};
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

    void bake(CommandContext& ctx, const st::Result& r)
    {
        Document& doc = ctx.doc;
        clearLayer(doc, kRegionsLayer);
        clearLayer(doc, kSupportsLayer);
        clearLayer(doc, kOpeningsLayer);
        const int regions = nodes::model::ensureLayer(doc, kRegionsLayer);
        for (const st::Region& reg : r.regions) {
            const ObjectId id = doc.add(reg.mesh, regions);
            if (!id) continue;
            const double share = r.f.area > 0 ? reg.area / r.f.area : 0;
            char pc[16];
            std::snprintf(pc, sizeof pc, "%.0f%%", share * 100);
            doc.setObjectColor(id, st::curvColor(reg.kind));
            doc.setObjectName(id, std::string(st::curvName(reg.kind)) + " " + pc);
            doc.setObjectUserStrings(id, {{"struct.region", st::curvKey(reg.kind)}, {"struct.share", pc}});
        }
        if (!r.supports.empty()) {
            const int layer = nodes::model::ensureLayer(doc, kSupportsLayer);
            for (const st::SupportGroup& g : r.supports) {
                if (g.lines.empty()) {
                    const ObjectId id = doc.add(ON_Point(g.centre), layer);
                    if (id) doc.setObjectColor(id, ON_Color(23, 25, 28));
                    continue;
                }
                for (const ON_Polyline& pl : chain(g.lines, r.f.size * 1e-6 + doc.absoluteTolerance())) {
                    const ObjectId id = doc.add(ON_PolylineCurve(pl), layer);
                    if (id) doc.setObjectColor(id, ON_Color(23, 25, 28));
                }
            }
        }
        if (!r.openings.empty()) {
            const int layer = nodes::model::ensureLayer(doc, kOpeningsLayer);
            for (const st::Opening& o : r.openings) {
                ON_Polyline pl;
                for (const ON_3dPoint& p : o.loop) pl.Append(p);
                const ObjectId id = doc.add(ON_PolylineCurve(pl), layer);
                if (id) doc.setObjectColor(id, ON_Color(205, 30, 120));
            }
        }
    }

    Step finish(CommandContext& ctx)
    {
        st::Request rq;
        for (ObjectId id : m_ids)
            if (const Object* o = ctx.doc.find(id)) rq.forms.push_back(o->geometry);
        if (rq.forms.empty()) return {Step::State::Cancelled, {}, "StructureSuggest: the form is gone."};
        rq.groundZ = m_ground;
        if (m_terrain)
            if (const Object* o = ctx.doc.find(m_terrain)) rq.terrain = o->geometry;
        rq.supports = m_points;
        rq.use = m_use;
        rq.count = m_count;
        rq.material = m_material;
        rq.add = m_add;
        rq.metersPerUnit = ON::UnitScale(ctx.doc.units(), ON::LengthUnitSystem::Meters);
        st::Result r = st::suggest(rq);
        if (!r.ok) return {Step::State::Cancelled, {}, r.error};
        // Card 52B: Deviation=Yes finds the compression-only (or tension) form on the same supports and ranks again with
        // how far the form is from it (StructureFunicular's finding, nothing drawn).
        const bool zh = languageStore().current && languageStore().current() == "zh_CN";
        std::string deviationLine;
        if (m_deviation && !r.needSupports) {
            st::FunicularRequest fr;
            fr.forms = rq.forms;
            fr.groundZ = rq.groundZ;
            fr.terrain = rq.terrain;
            fr.supports = rq.supports;
            fr.metersPerUnit = rq.metersPerUnit;
            fr.use = rq.use;
            fr.count = rq.count;
            fr.material = rq.material;
            fr.add = rq.add;
            fr.marks = 0;
            st::FunicularResult f = st::funicular(fr);
            if (f.ok) {
                r = std::move(f.read);
                char b[320];
                const char* level = st::deviationLevelKey(f.level);
                if (zh)
                    std::snprintf(b, sizeof b, "找形偏差（%s）：%s（九成面积在矢高的 %.1f%% 以内，最大 %.1f%%；%d 个节点，%.0f 毫秒），已用于排序。",
                                  f.tension ? "和受拉找形比" : "和只受压的形状比",
                                  f.level == st::DeviationLevel::Small ? "小" : f.level == st::DeviationLevel::Medium ? "中等" : "大", f.p90Share * 100,
                                  f.maxShare * 100, f.nodes, f.ms);
                else
                    std::snprintf(b, sizeof b,
                                  "Deviation from the %s form: %s (90%% of the area within %.1f%% of the rise, largest %.1f%%; %d nodes, %.0f ms), used in the ranking.",
                                  f.tension ? "tension" : "compression-only", level, f.p90Share * 100, f.maxShare * 100, f.nodes, f.ms);
                deviationLine = b;
            } else {
                deviationLine = (zh ? "没算出找形偏差：" : "Deviation not found: ") + f.error;
            }
        }
        if (r.needSupports && !m_askedSupports) {
            m_stage = Stage::Supports;
            return cont(prompt(), r.notes.empty() ? std::string("No supports found: pick the support points.") : r.notes.back());
        }
        if (m_regions) bake(ctx, r);
        std::string text = st::report(r, zh);
        if (!deviationLine.empty()) {  // before the concept line
            const size_t at = text.rfind(st::conceptNote());
            text.insert(at == std::string::npos ? text.size() : at, deviationLine + "\n");
        }
        if (ctx.showText && ctx.windows()) {
            ctx.showText("StructureSuggest", text);
            std::string first;
            if (!r.shown.empty()) first = zh ? r.ranked[r.shown[0]].system->nameZh : r.ranked[r.shown[0]].system->name;
            return {Step::State::Done, {}, "StructureSuggest: " + first + " first of " + std::to_string(r.shown.size()) + ". " + st::conceptNote()};
        }
        return {Step::State::Done, {}, text};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("StructureSuggest", dn::StructureSuggestCommand())
