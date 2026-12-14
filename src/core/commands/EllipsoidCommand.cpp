// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "EllipsoidCommand.h"

#include <cmath>

#include "core/PointInput.h"
#include "core/RoundSolids.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

PreviewPolyline ellipseLine(const ON_3dPoint& o, const ON_3dVector& x, const ON_3dVector& y)
{
    PreviewPolyline pts;
    for (int i = 0; i <= 96; ++i) {
        const double t = 2 * ON_PI * i / 96;
        pts.push_back(o + std::cos(t) * x + std::sin(t) * y);
    }
    return pts;
}

}  // namespace

EllipsoidCommand::EllipsoidCommand() { m_base.setBaseOnly(); }

Prompt EllipsoidCommand::thirdPrompt() const
{
    Prompt p;
    p.text = "End of third axis";
    const ON_3dVector n = ON_CrossProduct(m_shape->plane.xaxis, m_shape->plane.yaxis);
    ON_3dPoint from = m_shape->plane.origin;
    if (m_lastPoint) from = *m_lastPoint - ((*m_lastPoint - from) * n) * n;
    p.constrainTo = ON_Line(from, from + n);
    p.orthoFrom = m_shape->plane.origin;
    return p;
}

Step EllipsoidCommand::start(CommandContext& ctx, const std::string& args) { return after(ctx, m_base.start(ctx, args)); }

Step EllipsoidCommand::after(CommandContext& ctx, Step s)
{
    if (s.state != Step::State::Done) return s;
    if (!m_base.base()) return {Step::State::Cancelled, {}, {}};
    m_shape = m_base.base();
    if (m_base.fromFoci()) {
        // Turned round the line through the foci (the first axis): poles at its ends.
        const ON_3dVector x = m_shape->plane.xaxis, y = m_shape->plane.yaxis;
        const ON_Plane frame(m_shape->plane.origin, y, ON_CrossProduct(x, y));
        return make(ctx, frame, m_shape->b, m_shape->b, m_shape->a);
    }
    return cont(thirdPrompt());
}

Step EllipsoidCommand::make(CommandContext& ctx, const ON_Plane& frame, double a, double b, double c)
{
    if (m_sink) {
        PrimitiveShape s;
        s.kind = PrimitiveShape::Kind::Ellipsoid;
        s.frame = frame;
        s.a = a, s.b = b, s.c = c;
        return sendShape(ctx, m_sink, s);
    }
    auto solid = ellipsoidSolid(frame, a, b, c, ctx.doc.absoluteTolerance());
    if (!solid) return {Step::State::Cancelled, {}, "The ellipsoid could not be made."};
    if (const ObjectId id = ctx.doc.add(*solid)) {
        ctx.doc.clearSelection();
        ctx.doc.setSelection({id});
    }
    return {Step::State::Done, {}, {}};
}

Step EllipsoidCommand::input(CommandContext& ctx, const Input& in)
{
    if (!m_shape) {
        if (in.kind == Input::Kind::Point) m_lastPoint = in.point;
        else if (in.kind == Input::Kind::Text)
            if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) m_lastPoint = p;
        return after(ctx, m_base.input(ctx, in));
    }
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    const ON_Plane& pl = m_shape->plane;
    const ON_3dVector n = ON_CrossProduct(pl.xaxis, pl.yaxis);
    double c = 0;
    if (in.kind == Input::Kind::Point) {
        c = std::abs((in.point - pl.origin) * n);
    } else if (in.kind == Input::Kind::Text) {
        if (auto v = parseNumber(in.text)) c = std::abs(*v);
        else if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
            ctx.lastPoint = p;
            c = std::abs((*p - pl.origin) * n);
        } else {
            return cont(thirdPrompt(), "Unknown input: \"" + in.text + "\"");
        }
    } else {
        return cont(thirdPrompt());
    }
    if (c <= ctx.doc.absoluteTolerance()) return cont(thirdPrompt(), "The axis must be longer than zero.");
    return make(ctx, ON_Plane(pl.origin, pl.xaxis, pl.yaxis), m_shape->a, m_shape->b, c);
}

Preview EllipsoidCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    if (!m_shape) return m_base.preview(ctx, cursor);
    Preview pv;
    if (!cursor.IsValid()) return pv;
    const ON_Plane& pl = m_shape->plane;
    const ON_3dVector n = ON_CrossProduct(pl.xaxis, pl.yaxis);
    const double c = std::abs((cursor - pl.origin) * n);
    pv.shapes.push_back(ellipseLine(pl.origin, m_shape->a * pl.xaxis, m_shape->b * pl.yaxis));
    pv.shapes.push_back(ellipseLine(pl.origin, m_shape->a * pl.xaxis, c * n));
    pv.shapes.push_back(ellipseLine(pl.origin, m_shape->b * pl.yaxis, c * n));
    pv.readout = lengthText(ctx.doc, c);
    return pv;
}

}  // namespace dn
