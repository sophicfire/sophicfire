// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52C (docs/commands/batch52_structure.md, "52C" item 2): CurvatureLines. Select surfaces or polysurfaces (SubD is
// turned into NURBS first), Enter: the lines along the principal curvature directions, both families or one, evenly
// apart, as curves on "Curvature lines::Larger" (along the direction the surface bends most) and "::Smaller"; the
// umbilics found (where it bends alike every way, so the lines have no direction) marked with dots on ::Umbilics and
// said. A sphere or a plane has no curvature lines: isoparametric lines are given instead, and said.
//   CurvatureLines [Spacing=Auto|length] [Family=Both|Larger|Smaller] [Umbilics=Yes|No]
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/Annotation.h"
#include "core/Command.h"
#include "core/CurvatureLines.h"
#include "core/PointInput.h"
#include "core/SubD.h"
#include "core/Tr.h"
#include "core/nodes/ModelContent.h"

namespace dn {

namespace {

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

class CurvatureLinesCommand : public Command {
public:
    const char* name() const override { return "CurvatureLines"; }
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
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return m_selecting ? take(ctx) : finish(ctx);
        if (in.kind != Input::Kind::Text) return cont(prompt(), m_selecting ? "Select surfaces or polysurfaces, then press Enter." : std::string());
        std::string name = in.text, value;
        if (const size_t eq = in.text.find('='); eq != std::string::npos) name = in.text.substr(0, eq), value = in.text.substr(eq + 1);
        const std::string v = lowerOf(value);
        if (isOption(name, "Spacing")) {
            if (v.empty() || v == "auto") m_spacing = 0;
            else if (const auto n = parseNumber(value); n && *n > 0) m_spacing = *n;
            else return cont(prompt(), "Spacing is Auto (a twelfth of the size) or a length in model units.");
            return cont(prompt());
        }
        if (isOption(name, "Family")) {
            if (v.empty()) m_families = m_families == 3 ? 1 : m_families == 1 ? 2 : 3;
            else if (v.rfind("bo", 0) == 0) m_families = 3;
            else if (v.rfind("la", 0) == 0 || v.rfind("max", 0) == 0) m_families = 1;
            else if (v.rfind("sm", 0) == 0 || v.rfind("min", 0) == 0) m_families = 2;
            else return cont(prompt(), "Family is Both, Larger (along the direction it bends most) or Smaller.");
            return cont(prompt());
        }
        if (isOption(name, "Umbilics")) {
            m_umbilics = v.empty() ? !m_umbilics : (v == "yes" || v == "true" || v == "on");
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }

private:
    bool m_selecting = true;
    std::vector<ObjectId> m_ids;
    double m_spacing = 0;
    int m_families = 3;
    bool m_umbilics = true;

    Prompt prompt() const
    {
        Prompt p;
        if (m_selecting) {
            p.text = "Select surfaces or polysurfaces for their curvature lines. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectSubD;
            return p;
        }
        p.text = "Press Enter to draw the curvature lines";
        char s[40] = "Auto";
        if (m_spacing > 0) std::snprintf(s, sizeof s, "%g", m_spacing);
        p.options = {{"Spacing", s}, {"Family", m_families == 3 ? "Both" : m_families == 1 ? "Larger" : "Smaller"}, {"Umbilics", m_umbilics ? "Yes" : "No"}};
        return p;
    }

    Step take(CommandContext& ctx)
    {
        m_ids.clear();
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            const ON_Geometry* g = o ? o->geometry.get() : nullptr;
            if (ON_Brep::Cast(g) || ON_SubD::Cast(g) || ON_Extrusion::Cast(g)) m_ids.push_back(id);
        }
        if (m_ids.empty()) return {Step::State::Cancelled, {}, "CurvatureLines works on surfaces, polysurfaces and SubD: select one first."};
        ctx.doc.clearSelection();
        m_selecting = false;
        return cont(prompt());
    }

    Step finish(CommandContext& ctx)
    {
        Document& doc = ctx.doc;
        const bool zh = languageStore().current && languageStore().current() == "zh_CN";
        int lines[2] = {0, 0}, umbilics = 0;
        std::vector<std::string> notes;
        double spacingUsed = 0;
        for (ObjectId id : m_ids) {
            const Object* o = doc.find(id);
            if (!o) continue;
            std::unique_ptr<ON_Brep> owned;
            const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
            if (const auto* e = ON_Extrusion::Cast(o->geometry.get())) owned.reset(e->BrepForm()), b = owned.get();
            if (const auto* sd = ON_SubD::Cast(o->geometry.get())) owned = subdToBrep(*sd, doc.absoluteTolerance()), b = owned.get();
            if (!b) continue;
            CurvatureLineOptions opt;
            opt.spacing = m_spacing;
            opt.families = m_families;
            const CurvatureLinesResult r = curvatureLines(*b, opt);
            spacingUsed = r.spacing;
            for (const std::string& n : zh ? r.notesZh : r.notes) notes.push_back(n);
            const int layers[2] = {nodes::model::ensureLayer(doc, "Curvature lines::Larger"), nodes::model::ensureLayer(doc, "Curvature lines::Smaller")};
            for (const CurvatureLine& l : r.lines) {
                ON_PolylineCurve c(l.points);
                const ObjectId cid = doc.add(c, layers[l.family]);
                if (!cid) continue;
                doc.setObjectColor(cid, l.family == 0 ? ON_Color(200, 62, 40) : ON_Color(40, 92, 170));
                doc.setObjectUserStrings(cid, {{"curvature.family", l.family == 0 ? "larger" : "smaller"}, {"curvature.iso", l.iso ? "yes" : "no"}});
                ++lines[l.family];
            }
            if (m_umbilics && !r.umbilics.empty()) {
                const int ul = nodes::model::ensureLayer(doc, "Curvature lines::Umbilics");
                for (const UmbilicPoint& u : r.umbilics) {
                    if (auto dot = makeDot(u.at, u.flat ? "flat" : "umbilic"))
                        if (const ObjectId did = doc.add(*dot, ul)) {
                            char rad[32];
                            std::snprintf(rad, sizeof rad, "%.6g", u.radius);
                            doc.setObjectUserStrings(did, {{"curvature.umbilic", u.flat ? "flat" : "umbilic"}, {"curvature.radius", rad}});
                            ++umbilics;
                        }
                }
            }
        }
        char b[300];
        if (zh)
            std::snprintf(b, sizeof b, "CurvatureLines：大曲率方向 %d 条，小曲率方向 %d 条，间距 %g，脐点 %d 个（图层 Curvature lines）。", lines[0], lines[1], spacingUsed, umbilics);
        else
            std::snprintf(b, sizeof b, "CurvatureLines: %d along the larger curvature, %d along the smaller, spacing %g, %d umbilic(s) (layers Curvature lines).", lines[0],
                          lines[1], spacingUsed, umbilics);
        std::string text = b;
        for (const std::string& n : notes) text += "\n" + n;
        if (lines[0] + lines[1] == 0) return {Step::State::Cancelled, {}, text};
        return {Step::State::Done, {}, text};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("CurvatureLines", dn::CurvatureLinesCommand())
