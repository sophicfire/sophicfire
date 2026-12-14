// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Plane: a rectangle (drawn as with Rectangle) as a flat, untrimmed surface. See docs/commands/plane.md.

#include "core/Command.h"
#include "core/PrimitiveShape.h"
#include "core/commands/RectangleCommand.h"

namespace dn {

class PlaneCommand : public Command {
public:
    PlaneCommand();
    const char* name() const override { return "Plane"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override { return m_base.preview(ctx, cursor); }
    // Hands the shape to `sink` instead of making a solid (the mesh primitives, docs/commands/mesh_primitives.md).
    void setShapeSink(PrimitiveSink sink) { m_sink = std::move(sink); }

private:
    Step after(CommandContext& ctx, Step s);
    RectangleCommand m_base;
    PrimitiveSink m_sink;
};

}  // namespace dn
