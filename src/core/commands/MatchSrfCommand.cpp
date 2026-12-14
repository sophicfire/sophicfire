// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MatchSrfCommand.h"

#include <algorithm>
#include <cctype>

#include "core/MatchSrf.h"
#include "core/Picking.h"

namespace dn {

namespace {

Continuity s_continuity = Continuity::Curvature;

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const char* contName(Continuity c)
{
    return c == Continuity::Position ? "Position" : c == Continuity::Tangency ? "Tangency" : "Curvature";
}

Continuity next(Continuity c)
{
    return c == Continuity::Position ? Continuity::Tangency : c == Continuity::Tangency ? Continuity::Curvature : Continuity::Position;
}

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

MatchSrfCommand::MatchSrfCommand() : m_continuity(s_continuity) {}

Prompt MatchSrfCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Confirm) {
        p.text = "Press Enter to match";
    } else {
        p.text = m_stage == Stage::Edge ? "Select the edge of the surface to change" : "Select the edge to match it to";
        if (m_stage == Stage::Edge && m_multiple && m_matched) p.text = "Select the next edge to change. Press Enter when done";
        p.pickEdges = true;
    }
    p.options = {{"Continuity", contName(m_continuity)}};
    return p;
}

Step MatchSrfCommand::start(CommandContext& ctx, const std::string& args)
{
    // "Multiple Matches" (Surface Tools' right click, card B-A): one pair of edges after another in one run, each matched
    // as it is confirmed, until Enter; one undo step for them all.
    std::string a;
    for (char ch : args)
        if (std::isalpha(static_cast<unsigned char>(ch))) a += char(std::tolower(static_cast<unsigned char>(ch)));
    m_multiple = a.find("multiple") != std::string::npos;
    ctx.doc.clearSelection();
    return cont(prompt());
}

Step MatchSrfCommand::matchedSoFar() const
{
    return {Step::State::Done, {}, std::to_string(m_matched) + (m_matched == 1 ? " edge matched." : " edges matched.")};
}

std::string MatchSrfCommand::refresh(const CommandContext& ctx)
{
    m_result.reset();
    m_wire.clear();
    const ON_Brep* a = brepOf(ctx, m_object), *b = brepOf(ctx, m_targetObject);
    if (!a || !b) return "The surfaces are gone.";
    std::string why;
    m_result = matchSurface(*a, m_edge, *b, m_targetEdge, m_continuity, ctx.doc.absoluteTolerance(), m_added, why);
    if (m_result) m_wire = wireframe(*m_result);
    return why;
}

Step MatchSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_multiple && m_matched) return matchedSoFar();  // the pairs matched stay
        return {Step::State::Cancelled, {}, {}};
    }
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "continuity")) {
            m_continuity = next(m_continuity);
            return cont(prompt(), m_stage == Stage::Confirm ? refresh(ctx) : std::string());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (m_stage == Stage::Confirm) {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Press Enter to match, or change the option.");
        const std::string why = refresh(ctx);
        if (!m_result) return cont(prompt(), why.empty() ? "The edge could not be matched." : why);
        s_continuity = m_continuity;
        ctx.doc.replace(m_object, *m_result);
        const std::string said = m_added ? "Matched; " + std::to_string(m_added) + " control point rows added along the edge." : "Matched.";
        if (m_multiple) {  // on to the next pair
            ++m_matched;
            m_stage = Stage::Edge;
            m_object = m_targetObject = 0;
            m_edge = m_targetEdge = -1;
            m_result.reset();
            m_wire.clear();
            return cont(prompt(), said);
        }
        return {Step::State::Done, {}, said};
    }
    if (in.kind == Input::Kind::Enter) {
        if (m_multiple && m_matched && m_stage == Stage::Edge) return matchedSoFar();
        return {Step::State::Cancelled, {}, {}};
    }
    if (in.kind != Input::Kind::Edge) return cont(prompt(), "Click an edge of a surface.");
    const ON_Brep* b = in.object ? brepOf(ctx, in.object) : nullptr;
    if (!b) return cont(prompt());
    if (m_stage == Stage::Edge) {
        const std::string why = matchEdgeRefusal(*b, in.part);
        if (!why.empty()) return cont(prompt(), why);
        m_object = in.object;
        m_edge = in.part;
        m_stage = Stage::Target;
        return cont(prompt());
    }
    if (in.object == m_object && in.part == m_edge) return cont(prompt(), "Pick a different edge.");
    m_targetObject = in.object;
    m_targetEdge = in.part;
    const std::string problem = refresh(ctx);
    if (!m_result) return cont(prompt(), problem.empty() ? "The edge could not be matched." : problem);
    m_stage = Stage::Confirm;
    return cont(prompt());
}

Preview MatchSrfCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    pv.highlight = true;
    for (const auto& [id, e] : {std::make_pair(m_object, m_edge), std::make_pair(m_targetObject, m_targetEdge)})
        if (id)
            if (const ON_Brep* b = brepOf(ctx, id); b && e >= 0 && e < b->m_E.Count())
                if (ON_Curve* c = b->m_E[e].DuplicateCurve()) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c));
    for (const auto& line : m_wire) pv.shapes.push_back(line);
    return pv;
}

}  // namespace dn
