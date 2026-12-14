// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "BlendSrfCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Continuity s_cont[2] = {Continuity::Curvature, Continuity::Curvature};
double s_bulge[2] = {1, 1};

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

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

BlendSrfCommand::BlendSrfCommand()
{
    for (int k = 0; k < 2; ++k) {
        m_cont[k] = s_cont[k];
        m_bulge[k] = s_bulge[k];
    }
}

Prompt BlendSrfCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Bulge) {
        p.text = m_askBulge == 1 ? "Bulge at the first edge" : "Bulge at the second edge";
        return p;
    }
    if (m_stage == Stage::Confirm) {
        p.text = "Press Enter to make the blend";
    } else {
        p.text = m_stage == Stage::First ? "Select the first edge to blend" : "Select the second edge to blend";
        p.pickEdges = true;
    }
    p.options = {{"Continuity1", contName(m_cont[0])}, {"Continuity2", contName(m_cont[1])}, {"Bulge1", number(m_bulge[0])}, {"Bulge2", number(m_bulge[1])}};
    return p;
}

Step BlendSrfCommand::start(CommandContext& ctx, const std::string&)
{
    ctx.doc.clearSelection();
    return cont(prompt());
}

std::string BlendSrfCommand::refresh(const CommandContext& ctx)
{
    m_result.reset();
    m_wire.clear();
    const ON_Brep* a = brepOf(ctx, m_object[0]), *b = brepOf(ctx, m_object[1]);
    if (!a || !b) return "The surfaces are gone.";
    std::string why;
    m_result = blendSurfaces({a, m_edge[0], m_cont[0], m_bulge[0]}, {b, m_edge[1], m_cont[1], m_bulge[1]}, ctx.doc.absoluteTolerance(), why);
    if (m_result) m_wire = wireframe(*m_result);
    return why;
}

Step BlendSrfCommand::make(CommandContext& ctx)
{
    const std::string why = refresh(ctx);
    if (!m_result) return cont(prompt(), why.empty() ? "The blend could not be made." : why);
    for (int k = 0; k < 2; ++k) s_cont[k] = m_cont[k], s_bulge[k] = m_bulge[k];
    ON_NurbsSurface n;
    m_result->m_F[0].GetNurbForm(n);
    const ObjectId id = ctx.doc.add(*m_result);
    ctx.doc.setSelection({id});
    return {Step::State::Done, {}, "Blend made: " + std::to_string(n.CVCount(0)) + " x " + std::to_string(n.CVCount(1)) + " control points."};
}

Step BlendSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::Bulge) {
            m_stage = m_back;
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Bulge) {
        if (in.kind == Input::Kind::Enter) {
            m_stage = m_back;
            return cont(prompt());
        }
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!v || !(*v > 0)) return cont(prompt(), "The bulge is a positive number.");
        m_bulge[m_askBulge - 1] = *v;
        m_stage = m_back;
        return cont(prompt(), m_stage == Stage::Confirm ? refresh(ctx) : std::string());
    }
    if (in.kind == Input::Kind::Text) {
        for (int k = 0; k < 2; ++k) {
            if (isOption(in.text, k == 0 ? "continuity1" : "continuity2")) {
                m_cont[k] = next(m_cont[k]);
                return cont(prompt(), m_stage == Stage::Confirm ? refresh(ctx) : std::string());
            }
            if (isOption(in.text, k == 0 ? "bulge1" : "bulge2")) {
                m_back = m_stage;
                m_stage = Stage::Bulge;
                m_askBulge = k + 1;
                return cont(prompt());
            }
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (m_stage == Stage::Confirm) {
        if (in.kind == Input::Kind::Enter) return make(ctx);
        return cont(prompt(), "Press Enter to make the blend, or change the options.");
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Edge) return cont(prompt(), "Click an edge of a surface.");
    const ON_Brep* b = in.object ? brepOf(ctx, in.object) : nullptr;
    if (!b) return cont(prompt());
    const std::string why = blendEdgeRefusal(*b, in.part);
    if (!why.empty()) return cont(prompt(), why);
    if (m_stage == Stage::First) {
        m_object[0] = in.object;
        m_edge[0] = in.part;
        m_stage = Stage::Second;
        return cont(prompt());
    }
    if (in.object == m_object[0] && in.part == m_edge[0]) return cont(prompt(), "Pick a different edge.");
    m_object[1] = in.object;
    m_edge[1] = in.part;
    const std::string problem = refresh(ctx);
    if (!m_result) return cont(prompt(), problem.empty() ? "The blend could not be made." : problem);
    m_stage = Stage::Confirm;
    return cont(prompt());
}

Preview BlendSrfCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    pv.highlight = true;
    for (int k = 0; k < 2; ++k)
        if (m_object[k])
            if (const ON_Brep* b = brepOf(ctx, m_object[k]); b && m_edge[k] >= 0 && m_edge[k] < b->m_E.Count())
                if (ON_Curve* c = b->m_E[m_edge[k]].DuplicateCurve()) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c));
    for (const auto& line : m_wire) pv.shapes.push_back(line);
    return pv;
}

}  // namespace dn
