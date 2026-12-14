// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52C (docs/commands/batch52_structure.md, "52C"): StructureLayout. Select the form, pick a system (52A's first
// candidate by default, or any by id or name) and Enter: the system's structural lines and members are laid on the
// form and drawn on "Structure layout::<system>::Primary / Secondary / Supports" (members as curves and as solids, shells
// thickened), with a summary dot on ::Marks. Generate=Candidates lays out 52A's candidates side by side (the first on
// the form, the others beside it with a light copy of the form), Generate=All every system, with a comparison table:
// total member length, nodes, panels and panels not flat, 52B's deviation. The structure follows the form: changed, it
// is drawn again after a second of no changes (Live=No keeps it as it is). Concept only.
//   StructureLayout [System=Auto|id] [Generate=One|Candidates|All] [Grid=Auto|Triangles|Quads|Curvature|Geodesic|Slices|
//                   Arches|Ribs|Diagrid] [Spacing=Auto|length] [Material=Default|Steel|Timber|Concrete] [Ground=Auto|z]
//                   [Supports=Auto|Pick] [Storeys=Auto|n] [Direction=Auto|X|Y] [Shell=Yes|No] [Solids=Yes|No]
//                   [Deviation=Yes|No] [Live=Yes|No]
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/StructureLayoutDoc.h"
#include "core/Tr.h"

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

const char* kGridValues = "Auto, Triangles, Quads, Curvature, Geodesic, Slices, Arches, Ribs or Diagrid";

std::string capital(std::string s)
{
    if (!s.empty()) s[0] = char(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

class StructureLayoutCommand : public Command {
public:
    const char* name() const override { return "StructureLayout"; }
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
            if (in.kind != Input::Kind::Text) return cont(prompt(), "Select the form (surfaces, polysurfaces, SubD or meshes), then press Enter.");
        }
        if (m_stage == Stage::Supports) {
            if (in.kind == Input::Kind::Point) {
                m_args.supports.push_back(in.point);
                return cont(prompt(), std::to_string(m_args.supports.size()) + " support point(s).");
            }
            if (in.kind == Input::Kind::Text)
                if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
                    m_args.supports.push_back(*p);
                    return cont(prompt(), std::to_string(m_args.supports.size()) + " support point(s).");
                }
            if (in.kind == Input::Kind::Enter) {
                m_stage = Stage::Settings;
                if (m_args.supports.empty()) return cont(prompt(), "No support points: Supports is Auto again.");
                return finish(ctx);
            }
            if (in.kind != Input::Kind::Text) return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return m_stage == Stage::Select ? take(ctx) : finish(ctx);
        if (in.kind != Input::Kind::Text) return cont(prompt());
        std::string name = in.text, value;
        if (const size_t eq = in.text.find('='); eq != std::string::npos) name = in.text.substr(0, eq), value = in.text.substr(eq + 1);
        const std::string v = lowerOf(value);
        if (isOption(name, "System")) {
            if (v.empty() || v == "auto") {
                m_args.system.clear();
                return cont(prompt());
            }
            const st::System* s = st::builtInLibrary().find(value);
            if (!s)
                for (const st::System& x : st::builtInLibrary().systems)
                    if (x.id.rfind(v, 0) == 0) {
                        s = &x;
                        break;
                    }
            if (!s) return cont(prompt(), "System is Auto (52A's first candidate) or a system's id or name (StructureSuggest Show=All lists them).");
            m_args.system = s->id;
            m_generate = 0;
            return cont(prompt());
        }
        if (isOption(name, "Generate")) {
            if (v.empty()) m_generate = (m_generate + 1) % 3;
            else if (v.rfind("one", 0) == 0) m_generate = 0;
            else if (v.rfind("cand", 0) == 0) m_generate = 1;
            else if (v == "all") m_generate = 2;
            else return cont(prompt(), "Generate is One (the system), Candidates (52A's, side by side) or All (every system, side by side).");
            return cont(prompt());
        }
        if (isOption(name, "Grid")) {
            if (v.empty() || v == "auto") m_args.grid = "auto";
            else if (const auto g = st::gridNamed(v)) {
                const auto& sg = st::surfaceGrids();
                if (std::find(sg.begin(), sg.end(), *g) == sg.end()) return cont(prompt(), std::string("Grid is ") + kGridValues + ".");
                m_args.grid = st::gridKey(*g);
            } else
                return cont(prompt(), std::string("Grid is ") + kGridValues + ".");
            return cont(prompt());
        }
        if (isOption(name, "Spacing")) {
            if (v.empty() || v == "auto") m_args.spacing = 0;
            else if (const auto n = parseNumber(value); n && *n > 0) m_args.spacing = *n;
            else return cont(prompt(), "Spacing is Auto (the system's) or a length in model units.");
            return cont(prompt());
        }
        if (isOption(name, "Material")) {
            if (v.empty() || v == "default" || v == "auto") m_args.material.clear();
            else if (v == "steel" || v == "timber" || v == "concrete") m_args.material = v;
            else return cont(prompt(), "Material is Default (the system's), Steel, Timber or Concrete.");
            return cont(prompt());
        }
        if (isOption(name, "Ground")) {
            if (v.empty() || v == "auto") m_args.ground.reset();
            else if (const auto n = parseNumber(value)) m_args.ground = *n;
            else return cont(prompt(), "Ground is Auto (the form's lowest point) or a level (a z value).");
            return cont(prompt());
        }
        if (isOption(name, "Supports")) {
            if (v == "auto") {
                m_args.supports.clear();
                return cont(prompt());
            }
            m_stage = Stage::Supports;
            return cont(prompt());
        }
        if (isOption(name, "Storeys")) {
            if (v.empty() || v == "auto") m_args.storeys = 0;
            else if (const auto n = parseNumber(value); n && *n >= 1 && *n <= 12) m_args.storeys = int(std::lround(*n));
            else return cont(prompt(), "Storeys is Auto or how many storeys a diagrid module is (1 to 12).");
            return cont(prompt());
        }
        if (isOption(name, "Direction")) {
            if (v.empty() || v == "auto") m_args.direction = "auto";
            else if (v == "x" || v == "y") m_args.direction = v;
            else return cont(prompt(), "Direction is Auto (span the short way), X or Y: the way arches and trusses span.");
            return cont(prompt());
        }
        auto yesNo = [&](bool& flag) {
            flag = v.empty() ? !flag : (v == "yes" || v == "true" || v == "on");
            return cont(prompt());
        };
        if (isOption(name, "Shell")) return yesNo(m_args.shell);
        if (isOption(name, "Solids")) return yesNo(m_args.solids);
        if (isOption(name, "Deviation")) return yesNo(m_deviation);
        if (isOption(name, "Live")) return yesNo(m_args.live);
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        pv.markers = m_args.supports;
        return pv;
    }

private:
    enum class Stage { Select, Settings, Supports };
    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_ids;
    st::LayoutArgs m_args;
    int m_generate = 0;  // 0 one, 1 candidates, 2 all
    bool m_deviation = true;

    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Select:
            p.text = "Select the form to lay a structure on (surfaces, polysurfaces, SubD, meshes). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes | SelectSubD;
            return p;
        case Stage::Supports:
            p.text = "Pick the support points (" + std::to_string(m_args.supports.size()) + " so far). Press Enter when done";
            return p;
        case Stage::Settings: break;
        }
        p.text = "Press Enter to lay out the structure";
        char g[40] = "Auto", s[40] = "Auto";
        if (m_args.ground) std::snprintf(g, sizeof g, "%g", *m_args.ground);
        if (m_args.spacing > 0) std::snprintf(s, sizeof s, "%g", m_args.spacing);
        p.options = {{"System", m_args.system.empty() ? "Auto" : m_args.system},
                     {"Generate", m_generate == 0 ? "One" : m_generate == 1 ? "Candidates" : "All"},
                     {"Grid", capital(m_args.grid)},
                     {"Spacing", s},
                     {"Material", m_args.material.empty() ? "Default" : capital(m_args.material)},
                     {"Ground", g},
                     {"Supports", m_args.supports.empty() ? "Auto" : std::to_string(m_args.supports.size()) + " points"},
                     {"Storeys", m_args.storeys ? std::to_string(m_args.storeys) : "Auto"},
                     {"Direction", m_args.direction == "auto" ? "Auto" : m_args.direction == "x" ? "X" : "Y"},
                     {"Shell", m_args.shell ? "Yes" : "No"},
                     {"Solids", m_args.solids ? "Yes" : "No"},
                     {"Deviation", m_deviation ? "Yes" : "No"},
                     {"Live", m_args.live ? "Yes" : "No"}};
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
        if (m_ids.empty()) return {Step::State::Cancelled, {}, "StructureLayout lays a structure on surfaces, polysurfaces, SubD and meshes: select the form first."};
        ctx.doc.clearSelection();
        m_stage = Stage::Settings;
        return cont(prompt(), other ? std::to_string(other) + " object(s) skipped: not a surface, polysurface, SubD or mesh." : std::string());
    }

    Step finish(CommandContext& ctx)
    {
        const bool zh = languageStore().current && languageStore().current() == "zh_CN";
        std::string text;
        if (m_generate == 0) {
            const st::LayoutRun run = st::layoutAndBake(ctx.doc, m_ids, m_args);
            if (run.result.needSupports && m_args.supports.empty()) {
                m_stage = Stage::Supports;
                return cont(prompt(), "No supports found: pick the support points.");
            }
            if (!run.result.ok) return {Step::State::Cancelled, {}, run.result.error};
            text = st::layoutReport(run.result, zh);
            const std::string where = zh ? "画在图层 " + run.layer + "::Primary（主结构）、Secondary（次结构）、Supports（支座），数字在 ::Marks 的点上；形体改了，停手一秒后结构跟着重画。"
                                         : "Drawn on " + run.layer + "::Primary, Secondary and Supports, the numbers on the dot on ::Marks; when the form "
                                           "changes the structure is drawn again after a second.";
            const size_t at = text.rfind(st::conceptNote());
            text.insert(at == std::string::npos ? text.size() : at, where + "\n");
            if (ctx.showText && ctx.windows()) {
                ctx.showText("StructureLayout", text);
                char b[240];
                std::snprintf(b, sizeof b, "StructureLayout: %s, %.0f m of members, %zu nodes, %d panels (%d not flat), %.0f ms. ", run.result.system->id.c_str(),
                              run.result.totalLength * run.result.metersPerUnit, run.result.nodes.size(), run.result.panels, run.result.nonPlanar, run.result.ms);
                return {Step::State::Done, {}, std::string(b) + st::conceptNote()};
            }
            return {Step::State::Done, {}, text};
        }
        const st::CandidatesRun all = st::layoutCandidates(ctx.doc, m_ids, m_args, m_generate == 1 ? 3 : 0, m_deviation);
        if (all.needSupports && m_args.supports.empty()) {
            m_stage = Stage::Supports;
            return cont(prompt(), "No supports found: pick the support points.");
        }
        if (!all.error.empty()) return {Step::State::Cancelled, {}, all.error};
        text = st::compareTable(all.rows, zh);
        // Card 51C: the candidates are design options of the group "Structure" (core/DesignOptions.h).
        const std::string where = zh ? "每个体系是设计选项组 Structure 的一个选项，都画在形体上；第一个是主选项，其他的藏着。在设计选项面板里切换、对比、定下一个。"
                                     : "Each system is an option of the design option group Structure, drawn on the form; the first is primary, the others hidden. "
                                       "Switch, compare and accept one in the Design Options panel (SwitchOption, AcceptOption).";
        const size_t at = text.rfind(st::conceptNote());
        text.insert(at == std::string::npos ? text.size() : at, where + "\n");
        if (ctx.showText && ctx.windows()) {
            ctx.showText("StructureLayout", text);
            return {Step::State::Done, {}, "StructureLayout: " + std::to_string(all.rows.size()) + " systems as the design options of Structure. " + st::conceptNote()};
        }
        return {Step::State::Done, {}, text};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("StructureLayout", dn::StructureLayoutCommand())
