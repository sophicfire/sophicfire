// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "BlendCrvCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/CurveTools.h"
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

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

const ON_Curve* BlendCrvCommand::curveOf(const CommandContext& ctx, const End& e) const
{
    if (e.edge < 0) return dn::curveOf(ctx, e.id);
    const Object* o = ctx.doc.find(e.id);
    const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    return b && e.edge < b->m_E.Count() ? &b->m_E[e.edge] : nullptr;
}

BlendCrvCommand::BlendCrvCommand(bool quick) : m_quick(quick)
{
    for (int k = 0; k < 2; ++k) {
        m_cont[k] = quick ? Continuity::Curvature : s_cont[k];
        m_bulge[k] = quick ? 1 : s_bulge[k];
    }
}

Prompt BlendCrvCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Bulge) {
        p.text = m_askBulge == 1 ? "Bulge at the first end" : "Bulge at the second end";
        return p;
    }
    if (m_stage == Stage::Confirm) p.text = "Press Enter to make the blend";
    else {
        const char* what = m_edges ? "curve or edge" : "curve";
        p.text = m_stage == Stage::First ? std::string("Select the first ") + what + " to blend (near the end to blend from)"
                                         : std::string("Select the second ") + what + " to blend (near the end to blend to)";
        if (m_edges) {
            p.curveUnderCursor = true;
        } else {
            p.pickCurve = true;
        }
    }
    if (!m_quick)
        p.options = {{"Continuity1", contName(m_cont[0])}, {"Continuity2", contName(m_cont[1])}, {"Bulge1", number(m_bulge[0])},
                     {"Bulge2", number(m_bulge[1])}, {"Join", m_join ? "Yes" : "No"}};
    return p;
}

Step BlendCrvCommand::start(CommandContext& ctx, const std::string& args)
{
    std::string a = args;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    // Curve ends and surface edges are both taken, always: the everyday button is plain BlendCrv, and a surface edge
    // clicked there was refused (marked 20261114-092843). The "Edges" button (and option) changes nothing now.
    (void)a;
    m_edges = true;
    ctx.doc.clearSelection();
    return cont(prompt());
}

std::unique_ptr<ON_NurbsCurve> BlendCrvCommand::blend(const CommandContext& ctx, std::string& why) const
{
    const ON_Curve* ca = m_a ? curveOf(ctx, *m_a) : nullptr;
    const ON_Curve* cb = m_b ? curveOf(ctx, *m_b) : nullptr;
    if (!ca || !cb) return nullptr;
    return blendCurves({ca, m_a->atEnd, m_cont[0], m_bulge[0]}, {cb, m_b->atEnd, m_cont[1], m_bulge[1]}, why);
}

Step BlendCrvCommand::make(CommandContext& ctx)
{
    std::string why;
    auto c = blend(ctx, why);
    if (!c) return cont(prompt(), why.empty() ? "The blend could not be made." : why);
    if (!m_quick)
        for (int k = 0; k < 2; ++k) s_cont[k] = m_cont[k], s_bulge[k] = m_bulge[k];
    const Object* first = ctx.doc.find(m_a->id);
    const int layer = first->layer;
    // A curve's direction frame goes to the blend; from an edge the blend starts with world axes.
    const ON_Plane frame = m_a->edge < 0 ? first->frame : ON_Plane::World_xy;
    // Only curve objects are joined to the blend; surface edges stay where they are.
    const bool joinA = m_a->edge < 0, joinB = m_b->edge < 0 && !(m_b->id == m_a->id && joinA);
    if (!m_join || (!joinA && !joinB)) {
        const ObjectId id = ctx.doc.add(*c, layer, &frame);
        ctx.doc.setSelection({id});
        return {Step::State::Done, {}, "Blend made."};
    }
    const double tol = ctx.doc.absoluteTolerance();
    std::vector<const ON_Curve*> parts;
    if (joinA) parts.push_back(curveOf(ctx, *m_a));
    parts.push_back(c.get());
    if (joinB) parts.push_back(curveOf(ctx, *m_b));
    JoinResult j = joinCurves(parts, tol);
    if (j.curves.size() != 1) return cont(prompt(), "The blend could not be joined to the curves.");
    if (joinA) ctx.doc.remove(m_a->id);
    if (joinB) ctx.doc.remove(m_b->id);
    const ObjectId id = ctx.doc.add(*j.curves[0], layer, &frame);
    ctx.doc.setSelection({id});
    return {Step::State::Done, {}, "Blend made and joined."};
}

Step BlendCrvCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::Bulge) {
            m_stage = m_back;
            return cont(prompt());
        }
        ctx.doc.clearSelection();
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
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text && !m_quick) {
        for (int k = 0; k < 2; ++k) {
            if (isOption(in.text, k == 0 ? "continuity1" : "continuity2")) {
                m_cont[k] = next(m_cont[k]);
                return cont(prompt());
            }
            if (isOption(in.text, k == 0 ? "bulge1" : "bulge2")) {
                m_back = m_stage;
                m_stage = Stage::Bulge;
                m_askBulge = k + 1;
                return cont(prompt());
            }
        }
        if (isOption(in.text, "join")) {
            m_join = !m_join;
            return cont(prompt());
        }
        if (isOption(in.text, "edges")) return cont(prompt());  // edges are always taken
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (m_stage == Stage::Confirm) {
        if (in.kind == Input::Kind::Enter) return make(ctx);
        return cont(prompt(), "Press Enter to make the blend, or change the options.");
    }
    if (in.kind == Input::Kind::Enter) {
        ctx.doc.clearSelection();
        return {Step::State::Cancelled, {}, {}};
    }
    const char* clickHint = m_edges ? "Click near the end of a curve or a surface edge." : "Click near the end of a curve.";
    if (in.kind != Input::Kind::Curve && !(m_edges && in.kind == Input::Kind::Edge)) return cont(prompt(), clickHint);
    End e{ObjectId(in.object), true, in.kind == Input::Kind::Edge ? in.part : -1};
    const ON_Curve* c = in.object ? curveOf(ctx, e) : nullptr;
    if (!c) return cont(prompt(), clickHint);
    if (c->IsClosed()) return cont(prompt(), "That curve is closed: it has no end to blend from.");
    e.atEnd = in.point.DistanceTo(c->PointAtEnd()) < in.point.DistanceTo(c->PointAtStart());
    if (m_stage == Stage::First) {
        m_a = e;
        m_stage = Stage::Second;
        if (e.edge < 0) ctx.doc.setSelection({e.id});
        return cont(prompt());
    }
    if (e.id == m_a->id && e.edge == m_a->edge && e.atEnd == m_a->atEnd) return cont(prompt(), "Pick the other end, or another curve.");
    m_b = e;
    if (m_quick) return make(ctx);
    std::string why;
    if (!blend(ctx, why)) {
        m_b.reset();
        return cont(prompt(), why);
    }
    m_stage = Stage::Confirm;
    return cont(prompt());
}

Preview BlendCrvCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    for (const auto& e : {m_a, m_b})
        if (e)
            if (const ON_Curve* c = curveOf(ctx, *e)) pv.markers.push_back(e->atEnd ? c->PointAtEnd() : c->PointAtStart());
    if (m_stage == Stage::Confirm || (m_stage == Stage::Bulge && m_b)) {
        std::string why;
        if (auto c = blend(ctx, why)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
    }
    return pv;
}

}  // namespace dn
