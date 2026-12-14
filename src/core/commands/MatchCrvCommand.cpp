// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MatchCrvCommand.h"

#include <algorithm>
#include <cctype>

#include "core/CurveTools.h"

namespace dn {

namespace {

Continuity s_continuity = Continuity::Curvature;
Preserve s_preserve = Preserve::Position;
bool s_average = false, s_join = false;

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
const char* preserveName(Preserve p)
{
    return p == Preserve::None ? "None" : p == Preserve::Position ? "Position" : p == Preserve::Tangency ? "Tangency" : "Curvature";
}
Preserve next(Preserve p)
{
    return p == Preserve::None ? Preserve::Position : p == Preserve::Position ? Preserve::Tangency
                                                    : p == Preserve::Tangency ? Preserve::Curvature : Preserve::None;
}
Preserve asPreserve(Continuity c)
{
    return c == Continuity::Position ? Preserve::Position : c == Continuity::Tangency ? Preserve::Tangency : Preserve::Curvature;
}

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

bool nearerEnd(const ON_Curve& c, const ON_3dPoint& p) { return p.DistanceTo(c.PointAtEnd()) < p.DistanceTo(c.PointAtStart()); }

std::string addedText(const MatchResult& r)
{
    std::string s;
    if (r.weightsRemoved) s += " The curve was refitted without weights first.";
    if (r.degreeRaised) s += " The line was raised to degree 3.";
    if (r.knotsAdded) s += " " + std::to_string(r.knotsAdded) + (r.knotsAdded == 1 ? " knot" : " knots") + " added.";
    return s;
}

}  // namespace

MatchCrvCommand::MatchCrvCommand()
    : m_continuity(s_continuity), m_preserve(s_preserve), m_average(s_average), m_join(s_join)
{
}

Prompt MatchCrvCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Confirm) p.text = "Press Enter to match";
    else if (m_stage == Stage::Curve) {
        p.text = "Select the curve to change (near the end to match)";
        p.pickCurve = true;
    } else {
        p.text = "Select the curve or edge to match to (near its end)";
        p.curveUnderCursor = true;
    }
    p.options = {{"Continuity", contName(m_continuity)},
                 {"Preserve", preserveName(m_preserve)},
                 {"Average", m_average ? "Yes" : "No"},
                 {"Join", m_join ? "Yes" : "No"}};
    return p;
}

Step MatchCrvCommand::start(CommandContext& ctx, const std::string&)
{
    ctx.doc.clearSelection();
    return cont(prompt());
}

const ON_Curve* MatchCrvCommand::target(const CommandContext& ctx) const
{
    const Object* o = ctx.doc.find(m_targetObject);
    if (!o) return nullptr;
    if (m_targetEdge < 0) return ON_Curve::Cast(o->geometry.get());
    const auto* b = ON_Brep::Cast(o->geometry.get());
    return b && m_targetEdge < b->m_E.Count() ? &b->m_E[m_targetEdge] : nullptr;
}

std::string MatchCrvCommand::refresh(const CommandContext& ctx)
{
    m_result = {};
    m_other = {};
    const ON_Curve* a = curveOf(ctx, m_object);
    const ON_Curve* b = target(ctx);
    if (!a || !b) return "The curves are gone.";
    const double tol = ctx.doc.absoluteTolerance();
    const MatchFrame fa = endFrame(*a, m_atEnd), fb = endFrame(*b, m_targetAtEnd);
    const bool self = m_targetObject == m_object && m_targetEdge < 0;
    // Both ends of one curve: the end matched to stays as smooth as the match asks, so the curve really closes.
    const Preserve keep = self ? asPreserve(m_continuity) : m_preserve;
    if (m_average && !self && m_targetEdge < 0) {
        MatchFrame forB;
        const MatchFrame forA = averageFrame(fa, fb, forB);
        m_result = matchCurveEnd(*a, m_atEnd, forA, m_continuity, keep, tol);
        if (m_result.curve) m_other = matchCurveEnd(*b, m_targetAtEnd, forB, m_continuity, keep, tol);
        if (m_result.curve && !m_other.curve) {
            m_result.curve.reset();
            return m_other.why;
        }
    } else {
        m_result = matchCurveEnd(*a, m_atEnd, fb, m_continuity, keep, tol);
    }
    return m_result.why;
}

Step MatchCrvCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        ctx.doc.clearSelection();
        return {Step::State::Cancelled, {}, {}};
    }
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "continuity")) m_continuity = next(m_continuity);
        else if (isOption(in.text, "preserve")) m_preserve = next(m_preserve);
        else if (isOption(in.text, "average")) m_average = !m_average;
        else if (isOption(in.text, "join")) m_join = !m_join;
        else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt(), m_stage == Stage::Confirm ? refresh(ctx) : std::string());
    }
    if (m_stage == Stage::Confirm) {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Press Enter to match, or change the options.");
        const std::string why = refresh(ctx);
        if (!m_result.curve) return cont(prompt(), why.empty() ? "The curve could not be matched." : why);
        s_continuity = m_continuity, s_preserve = m_preserve, s_average = m_average, s_join = m_join;
        std::string said = "Matched." + addedText(m_result) + addedText(m_other);
        const bool self = m_targetObject == m_object && m_targetEdge < 0;
        if (m_join && !self && m_targetEdge < 0) {
            const Object* first = ctx.doc.find(m_object);
            const int layer = first->layer;
            const ON_Plane frame = first->frame;
            const ON_Curve* b = m_other.curve ? m_other.curve.get() : target(ctx);
            JoinResult j = joinCurves({m_result.curve.get(), b}, ctx.doc.absoluteTolerance());
            if (j.curves.size() == 1) {
                ctx.doc.remove(m_object);
                ctx.doc.remove(m_targetObject);
                const ObjectId id = ctx.doc.add(*j.curves[0], layer, &frame);
                ctx.doc.setSelection({id});
                return {Step::State::Done, {}, "Matched and joined." + addedText(m_result) + addedText(m_other)};
            }
            said += " The curves could not be joined.";
        }
        ctx.doc.replace(m_object, *m_result.curve);
        if (m_other.curve) ctx.doc.replace(m_targetObject, *m_other.curve);
        ctx.doc.clearSelection();
        return {Step::State::Done, {}, said};
    }
    if (in.kind == Input::Kind::Enter) {
        ctx.doc.clearSelection();
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Curve) {
        const ON_Curve* c = in.kind == Input::Kind::Curve && in.object ? curveOf(ctx, in.object) : nullptr;
        if (!c) return cont(prompt(), "Click near the end of a curve.");
        if (c->IsClosed()) return cont(prompt(), "That curve is closed: it has no end to match.");
        m_object = in.object;
        m_atEnd = nearerEnd(*c, in.point);
        m_stage = Stage::Target;
        ctx.doc.setSelection({m_object});
        return cont(prompt());
    }
    // The target: a curve, or an edge of a surface.
    if (in.kind != Input::Kind::Curve && in.kind != Input::Kind::Edge) return cont(prompt(), "Click near the end of a curve or an edge.");
    const ObjectId id = in.object;
    const int edge = in.kind == Input::Kind::Edge ? in.part : -1;
    const ObjectId oldId = m_targetObject;
    const int oldEdge = m_targetEdge;
    m_targetObject = id;
    m_targetEdge = edge;
    const ON_Curve* t = target(ctx);
    if (!t) {
        m_targetObject = oldId, m_targetEdge = oldEdge;
        return cont(prompt(), "Click near the end of a curve or an edge.");
    }
    if (t->IsClosed()) {
        m_targetObject = oldId, m_targetEdge = oldEdge;
        return cont(prompt(), "That curve is closed: it has no end to match to.");
    }
    m_targetAtEnd = nearerEnd(*t, in.point);
    if (id == m_object && edge < 0 && m_targetAtEnd == m_atEnd) {
        m_targetObject = oldId, m_targetEdge = oldEdge;
        return cont(prompt(), "Pick the other end, or another curve.");
    }
    const std::string why = refresh(ctx);
    if (!m_result.curve) return cont(prompt(), why.empty() ? "The curve could not be matched." : why);
    m_stage = Stage::Confirm;
    return cont(prompt());
}

Preview MatchCrvCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    pv.highlight = true;
    if (const ON_Curve* a = curveOf(ctx, m_object)) pv.markers.push_back(m_atEnd ? a->PointAtEnd() : a->PointAtStart());
    if (m_stage != Stage::Confirm) return pv;
    for (const MatchResult* r : {&m_result, &m_other}) {
        if (!r->curve) continue;
        pv.curves.push_back(std::shared_ptr<const ON_Curve>(r->curve->DuplicateCurve()));
        ON_NurbsCurve n;
        if (!r->curve->GetNurbForm(n)) continue;
        PreviewPolyline poly;
        for (int i = 0; i < n.CVCount(); ++i) {
            ON_3dPoint p;
            n.GetCV(i, p);
            poly.push_back(p);
            pv.dots.push_back(p);
        }
        pv.guides.push_back(poly);
    }
    pv.quiet = {m_object};
    if (m_other.curve) pv.quiet.push_back(m_targetObject);
    return pv;
}

}  // namespace dn
