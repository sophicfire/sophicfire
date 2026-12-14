// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FlowCommand.h"

#include <algorithm>
#include <cctype>

#include "core/ControlPoints.h"
#include "core/Deform.h"
#include "core/PointInput.h"
#include "core/commands/DeformCommand.h"
#include "core/commands/TransformCommand.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

// The curve picked, and whether the click was nearer its end (then it runs from there).
const ON_Curve* pickedCurve(const CommandContext& ctx, const Input& in, bool& fromEnd)
{
    const Object* o = ctx.doc.find(in.object);
    const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (c && in.point.IsValid()) fromEnd = !c->IsClosed() && in.point.DistanceTo(c->PointAtEnd()) < in.point.DistanceTo(c->PointAtStart());
    return c;
}

}  // namespace

Prompt FlowCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select objects to flow. Press Enter when done";
        p.selectObjects = true;
        return p;
    case Stage::Base: p.text = "Base curve: click near the end it starts from"; p.pickCurve = true; break;
    case Stage::LineStart: p.text = "Start of the base line"; break;
    case Stage::LineEnd: p.text = "End of the base line"; p.orthoFrom = m_lineStart; break;
    case Stage::Target:
        // Which side: what lies left of the base curve (looking from its start, seen from above the construction plane)
        // ends up left of the target curve looking from its start. Picking the target's other end swaps the sides.
        p.text = "Target curve: click near the end it starts from (left of the base stays left of the target)";
        p.pickCurve = true;
        break;
    }
    p.options = {{"Copy", m_copy ? "Yes" : "No"}, {"Rigid", m_rigid ? "Yes" : "No"}, {"Stretch", m_stretch ? "Yes" : "No"}};
    if (m_stage == Stage::Base) p.options.push_back({"Line", ""});
    return p;
}

Step FlowCommand::start(CommandContext& ctx, const std::string&)
{
    m_plane = ctx.cplane;
    m_objects = transformTargets(ctx.doc);
    m_stage = m_objects.empty() ? Stage::Select : Stage::Base;
    return cont(prompt());
}

Step FlowCommand::apply(CommandContext& ctx, const ON_Curve& target, bool targetFromEnd)
{
    const CurveFlow flow(*m_base, m_baseFromEnd, target, targetFromEnd, m_stretch, m_plane);
    if (!flow.ok()) return cont(prompt(), "These curves cannot be used: they have no length.");
    std::vector<ObjectId> copies;
    std::string problem;
    int added = 0;
    if (m_rigid) {
        // Each object moved and turned as a whole, placed by the middle of its box.
        for (ObjectId id : m_objects) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            const std::string p = applyTransform(ctx.doc, {id}, flow.rigid(o->geometry->BoundingBox().Center()), m_copy, copies);
            if (!p.empty()) problem = p;
        }
    } else {
        problem = applyMorph(ctx.doc, m_objects, flow.morph(), m_copy, copies, added);
    }
    if (m_copy) ctx.doc.setSelection(copies);
    std::string msg = added > 0 ? std::to_string(added) + " control points added to follow the shape." : "";
    if (!problem.empty()) msg += (msg.empty() ? "" : " ") + problem;
    return {Step::State::Done, {}, msg};
}

Step FlowCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Enter) {
            m_objects = ctx.doc.selected();
            if (m_objects.empty()) return {Step::State::Cancelled, {}, {}};
            m_plane = ctx.cplane;
            m_stage = Stage::Base;
            return cont(prompt());
        }
        return cont(prompt(), "Select objects in a viewport, then press Enter.");
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        bool* toggle = isOption(in.text, "copy") ? &m_copy : isOption(in.text, "rigid") ? &m_rigid : isOption(in.text, "stretch") ? &m_stretch : nullptr;
        if (toggle) {
            *toggle = !*toggle;
            return cont(prompt());
        }
        if (m_stage == Stage::Base && isOption(in.text, "line")) {
            m_stage = Stage::LineStart;
            return cont(prompt());
        }
    }
    if (m_stage == Stage::LineStart || m_stage == Stage::LineEnd) {
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Give a point.");
        ctx.lastPoint = p;
        if (m_stage == Stage::LineStart) {
            m_lineStart = *p;
            m_stage = Stage::LineEnd;
            return cont(prompt());
        }
        if (p->DistanceTo(m_lineStart) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The line needs two different points.");
        m_base = std::make_shared<ON_LineCurve>(m_lineStart, *p);
        m_baseFromEnd = false;
        m_stage = Stage::Target;
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Curve || !in.object) return cont(prompt(), "Click a curve.");
    bool fromEnd = false;
    const ON_Curve* c = pickedCurve(ctx, in, fromEnd);
    if (!c) return cont(prompt(), "Click a curve.");
    if (m_stage == Stage::Base) {
        m_base.reset(c->DuplicateCurve());
        m_baseFromEnd = fromEnd;
        m_stage = Stage::Target;
        return cont(prompt());
    }
    return apply(ctx, *c, fromEnd);
}

Preview FlowCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage == Stage::LineEnd && cursor.IsValid()) {
        pv.markers.push_back(m_lineStart);
        pv.guides.push_back({m_lineStart, cursor});
    }
    if (m_stage == Stage::Target && m_base) {
        pv.highlight = true;
        pv.curves.push_back(m_base);
        pv.markers.push_back(m_baseFromEnd ? m_base->PointAtEnd() : m_base->PointAtStart());  // where it starts
    }
    return pv;
}

}  // namespace dn
