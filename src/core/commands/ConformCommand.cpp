// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card BASE-A (docs/commands/base_surface.md): ConformTo puts the selected details onto a guide (a base surface) as a
// Conform modifier layer (core/Conform.h, core/Modifiers.h): they stay on it and follow it when it changes.
//   select the details, then  ConformTo Guide=12 Offset=1.5 Enter
//   ConformTo Guide=12 Method=Direction Direction=0,0,-1        ribs dropped onto a roof from above
//   ConformTo Guide=12 Height=Keep                              keeps each point's height above the guide: follows only
//   ConformTo Guide=12 Height=Relief                            laid on the guide keeping its own relief (a pad, a boss)
// The layer is edited afterwards with EditModifiers Layer=Conform Offset=2 (Rebind=Yes: bound to the guide as it is now).
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>

#include "core/Command.h"
#include "core/Conform.h"
#include "core/Document.h"
#include "core/Modifiers.h"

namespace dn {

namespace {

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}

class ConformToCommand : public Command {
public:
    const char* name() const override { return "ConformTo"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream is(args);
        std::string w, said;
        while (is >> w) take(w, said);
        if (!said.empty()) return cont(ctx, said);
        if (!m_guide.empty() && !details(ctx).empty() && !ctx.optionsWaiting) return apply(ctx);
        return cont(ctx, {});
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            take(in.text, said);
            return cont(ctx, said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_guide.empty()) return cont(ctx, "ConformTo: give the guide, Guide=ID (the base surface the details go onto).");
            if (details(ctx).empty()) return {Step::State::Cancelled, {}, "ConformTo: select the details to put on the guide (not the guide itself)."};
            return apply(ctx);
        }
        return cont(ctx, {});
    }

private:
    std::string m_guide;
    std::vector<std::pair<std::string, std::string>> m_values;

    void take(const std::string& text, std::string& said)
    {
        const size_t eq = text.find('=');
        if (eq == std::string::npos) {
            said += "ConformTo: options are Name=Value (Guide, Offset, Method, Direction, Height, Amount, Reach, Falloff, KeepEdges). ";
            return;
        }
        const std::string k = text.substr(0, eq), v = text.substr(eq + 1);
        if (lowerOf(k) == "guide") {
            m_guide = v;
            if (!m_guide.empty() && m_guide.front() == '#') m_guide.erase(m_guide.begin());
            return;
        }
        static const char* known[] = {"offset", "method", "direction", "height", "amount", "reach", "falloff", "keepedges", "mask"};
        if (std::find(std::begin(known), std::end(known), lowerOf(k)) == std::end(known)) {
            said += "ConformTo has no option " + k + " (Guide, Offset, Method, Direction, Height, Amount, Reach, Falloff, KeepEdges). ";
            return;
        }
        m_values.emplace_back(k, v);
    }

    std::vector<ObjectId> details(const CommandContext& ctx) const
    {
        std::vector<ObjectId> out;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && o->geometry && std::to_string(id) != m_guide) out.push_back(id);
        return out;
    }

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        const bool none = details(ctx).empty();
        p.selectObjects = none;
        p.enterAfterOptions = true;
        p.text = m_guide.empty() ? "Guide=ID: the base surface the details go onto" : none ? "Select the details to put on the guide. Press Enter when done"
                                                                                           : "Press Enter to conform the details to the guide";
        for (const ModParamSpec& s : modifierKind(ModKind::Conform).params)
            if (s.type != ModParamType::Geometry) p.options.push_back({s.name, ""});
        return p;
    }
    Step cont(const CommandContext& ctx, std::string msg) const { return {Step::State::Continue, prompt(ctx), std::move(msg)}; }

    Step apply(CommandContext& ctx)
    {
        const Object* guide = ctx.doc.find(ObjectId(std::atoll(m_guide.c_str())));
        if (!guide || !guide->geometry) return {Step::State::Cancelled, {}, "ConformTo: no object " + m_guide + " for the guide."};
        const auto g = conformGuideOf(guide->geometry);
        if (!g) return {Step::State::Cancelled, {}, "ConformTo: object " + m_guide + " has no surface to conform to (give a SubD, mesh, surface or polysurface)."};
        std::string said;
        int added = 0;
        for (ObjectId id : details(ctx)) {
            const Object* o = ctx.doc.find(id);
            auto s = stackOf(ctx.doc, *o);
            const auto input = evaluateStack(*s, ctx.doc.absoluteTolerance(), true).geometry;
            Modifier m = defaultModifier(ModKind::Conform, input ? *input : *o->geometry, ctx.cplane);
            m.id = "m" + std::to_string(s->nextId++);
            std::string why;
            if (!setParam(m, "Guide", "#" + m_guide, &ctx.doc, why)) return {Step::State::Cancelled, {}, "ConformTo: " + why};
            for (const auto& [k, v] : m_values)
                if (!setParam(m, k, v, &ctx.doc, why)) return {Step::State::Continue, prompt(ctx), "ConformTo: " + why};
            // How far it moves, for the answer.
            ConformSettings cs;
            cs.alongDirection = lowerOf(m.param("Method")->text) == "direction";
            cs.direction = m.param("Direction")->vector;
            cs.keepHeight = lowerOf(m.param("Height")->text) == "keep";
            cs.relief = lowerOf(m.param("Height")->text) == "relief";
            cs.offset = m.number("Offset");
            cs.amount = m.number("Amount");
            cs.reach = m.number("Reach");
            cs.falloff = m.number("Falloff");
            cs.limitSurface = m.param("KeepEdges")->flag;
            ConformStats st;
            std::string w;
            const auto probe = conformGeometry(input ? *input : *o->geometry, *g, *g, cs, ctx.doc.absoluteTolerance(), w, &st);
            s->layers.push_back(m);
            s->cache.resize(s->layers.size());
            std::vector<std::string> problems;
            if (!applyStack(ctx.doc, id, s, &why, &problems)) {
                said += "Object " + std::to_string(id) + ": " + why + ". ";
                continue;
            }
            ++added;
            said += "Object " + std::to_string(id) + ": Conform added as " + m.id + " on guide " + m_guide + " (" + std::to_string(st.points) +
                    " points put on it, the furthest moved " + num(st.maxMove) + (cs.offset != 0 ? ", offset " + num(cs.offset) : std::string()) + ").";
            for (const std::string& p : problems) said += " " + p + ".";
            said += " ";
        }
        if (!added) return {Step::State::Cancelled, {}, said};
        return {Step::State::Done, {},
                said + "The details follow the guide when it changes (EditModifiers Layer=Conform Offset=... changes the layer; Rebind=Yes binds "
                       "to the guide as it is now; CollapseModifiers bakes it)."};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ConformTo", dn::ConformToCommand())
