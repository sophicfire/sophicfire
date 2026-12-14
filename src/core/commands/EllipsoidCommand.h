// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Ellipsoid (docs/commands/pyramid_ellipsoid.md): an ellipse drawn as with Ellipse, then the third axis; from foci,
// the ellipse turned round the line through them.

#include <optional>

#include "core/Command.h"
#include "core/PrimitiveShape.h"
#include "core/commands/EllipseCommand.h"

namespace dn {

class EllipsoidCommand : public Command {
public:
    EllipsoidCommand();
    const char* name() const override { return "Ellipsoid"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    // Hands the shape to `sink` instead of making a solid (the mesh primitives, docs/commands/mesh_primitives.md).
    void setShapeSink(PrimitiveSink sink) { m_sink = std::move(sink); }

private:
    Step after(CommandContext& ctx, Step s);
    Prompt thirdPrompt() const;
    Step make(CommandContext& ctx, const ON_Plane& frame, double a, double b, double c);

    EllipseCommand m_base;
    std::optional<EllipseShape> m_shape;
    std::optional<ON_3dPoint> m_lastPoint;
    PrimitiveSink m_sink;
};

}  // namespace dn
