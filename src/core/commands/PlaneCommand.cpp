// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PlaneCommand.h"

#include <utility>

#include "core/commands/SrfPtCommand.h"

namespace dn {

PlaneCommand::PlaneCommand()
{
    m_base.setBaseOnly();
    m_base.setBaseNoun("plane");
}

Step PlaneCommand::start(CommandContext& ctx, const std::string& args) { return after(ctx, m_base.start(ctx, args)); }

Step PlaneCommand::input(CommandContext& ctx, const Input& in) { return after(ctx, m_base.input(ctx, in)); }

Step PlaneCommand::after(CommandContext& ctx, Step s)
{
    if (s.state != Step::State::Done) return s;
    if (!m_base.base()) return {Step::State::Cancelled, {}, {}};
    RectangleCommand::Corners c = *m_base.base();
    // Lying in the construction plane: faces its z direction whichever way the corners were dragged.
    // 3Point and Vertical: as the corners go round.
    if (!m_base.drawnFreely() && ON_CrossProduct(c[1] - c[0], c[3] - c[0]) * ctx.cplane.zaxis < 0) std::swap(c[1], c[3]);
    if (m_sink) {
        PrimitiveShape shape;
        shape.kind = PrimitiveShape::Kind::Plane;
        for (size_t i = 0; i < 4; ++i) shape.corners[i] = c[i];
        return sendShape(ctx, m_sink, shape);
    }
    auto b = cornerSurface(c[0], c[1], c[2], c[3]);
    if (!b) return {Step::State::Cancelled, {}, "The plane could not be made."};
    if (const ObjectId id = ctx.doc.add(*b)) {
        ctx.doc.clearSelection();
        ctx.doc.setSelection({id});
    }
    return {Step::State::Done, {}, {}};
}

}  // namespace dn
