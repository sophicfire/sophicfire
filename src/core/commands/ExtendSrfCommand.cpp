// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ExtendSrfCommand.h"

#include "core/ExtendSrf.h"
#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}
}  // namespace

Prompt ExtendSrfCommand::prompt() const
{
    Prompt p;
    if (m_object) {
        p.text = "Distance to extend";
    } else {
        p.text = "Select an edge to extend";
        p.pickEdges = true;
    }
    return p;
}

Step ExtendSrfCommand::start(CommandContext& ctx, const std::string&)
{
    ctx.doc.clearSelection();
    return cont(prompt());
}

Step ExtendSrfCommand::apply(CommandContext& ctx, double distance)
{
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return {Step::State::Cancelled, {}, {}};
    if (distance <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The distance must be greater than zero.");
    std::string why;
    auto out = extendSurface(*b, m_edge, distance, why);
    if (!out) return {Step::State::Cancelled, {}, why};
    ctx.doc.replace(m_object, *out);
    return {Step::State::Done, {}, {}};
}

Step ExtendSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (!m_object) {
        if (in.kind != Input::Kind::Edge) return cont(prompt(), "Click one edge of a surface.");
        const ON_Brep* b = brepOf(ctx, in.object);
        if (!b) return cont(prompt());
        const std::string why = extendRefusal(*b, in.part);
        if (!why.empty()) return cont(prompt(), why);
        m_object = in.object;
        m_edge = in.part;
        return cont(prompt());
    }
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return {Step::State::Cancelled, {}, {}};
    const ON_3dPoint middle = extendEdgeMiddle(*b, m_edge);
    if (in.kind == Input::Kind::Point) return apply(ctx, middle.DistanceTo(in.point));
    if (in.kind != Input::Kind::Text) return cont(prompt());
    if (auto n = parseNumber(in.text)) return apply(ctx, *n);
    if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
        ctx.lastPoint = p;
        return apply(ctx, middle.DistanceTo(*p));
    }
    return cont(prompt(), "Unknown input: \"" + in.text + "\"");
}

Preview ExtendSrfCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!m_object) return pv;
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return pv;
    pv.highlight = true;
    if (ON_Curve* c = b->m_E[m_edge].DuplicateCurve()) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c));
    if (!cursor.IsValid()) return pv;
    const double d = extendEdgeMiddle(*b, m_edge).DistanceTo(cursor);
    pv.readout = lengthText(ctx.doc, d);
    if (d <= ctx.doc.absoluteTolerance()) return pv;
    std::string why;
    if (auto g = extendSurface(*b, m_edge, d, why))
        for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
    return pv;
}

}  // namespace dn
