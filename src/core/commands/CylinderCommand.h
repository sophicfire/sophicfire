// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Cylinder: a base circle (drawn as with Circle) raised into a closed cylinder. See
// docs/commands/cylinder.md.

#include <optional>

#include "core/Command.h"
#include "core/PrimitiveShape.h"
#include "core/commands/CircleCommand.h"

namespace dn {

class CylinderCommand : public Command {
public:
    CylinderCommand();
    const char* name() const override { return "Cylinder"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    // Hands the shape to `sink` instead of making a solid (the mesh primitives, docs/commands/mesh_primitives.md).
    void setShapeSink(PrimitiveSink sink) { m_sink = std::move(sink); }

private:
    Prompt heightPrompt() const;
    Step baseStep(const CommandContext& ctx, Step s);  // after the base command answered
    double heightTo(const ON_3dPoint& p) const { return (p - m_circle.Center()) * m_circle.Normal(); }
    ON_Circle bottomFor(double height) const;          // the bottom circle (moved down for BothSides)
    ON_3dVector extentFor(double height) const;        // bottom to top
    Step make(CommandContext& ctx, double height);
    Step makeTo(CommandContext& ctx, const ON_3dPoint& end);  // batch 34B: DirectionConstraint=None

    bool m_free = false;  // batch 34B: DirectionConstraint=None (the height prompt takes the axis's other end)

    CircleCommand m_base;
    std::optional<ON_Circle> m_circleSet;
    ON_Circle m_circle;
    bool m_bothSides = false;
    std::optional<ON_3dPoint> m_lastBasePoint;  // the last point given for the base
    mutable std::optional<ON_3dPoint> m_cursor;
    PrimitiveSink m_sink;
};

}  // namespace dn
