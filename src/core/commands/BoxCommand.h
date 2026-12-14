// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Box: a base rectangle (drawn as with Rectangle) raised into a closed box. See docs/commands/box.md.

#include <optional>

#include "core/Command.h"
#include "core/PrimitiveShape.h"
#include "core/commands/RectangleCommand.h"

namespace dn {

class BoxCommand : public Command {
public:
    BoxCommand();
    const char* name() const override { return "Box"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    // Hands the shape to `sink` instead of making a solid (the mesh primitives, docs/commands/mesh_primitives.md).
    void setShapeSink(PrimitiveSink sink) { m_sink = std::move(sink); }

private:
    Prompt heightPrompt() const;
    Step baseStep(Step s);                  // after the base command answered
    double heightTo(const ON_3dPoint& p) const { return (p - m_corners[0]) * m_normal; }
    // The box's eight corners for a signed height (bottom four, then top four).
    std::array<ON_3dPoint, 8> cornersFor(double height) const;
    Step make(CommandContext& ctx, double height);
    // Diagonal (card B-A): the first corner, then the opposite one.
    Prompt diagonalPrompt() const;
    Step diagonalInput(CommandContext& ctx, const Input& in);
    // The base from the first corner to `p` across the construction plane, and the height `p` is above it.
    std::optional<RectangleCommand::Corners> diagonalBase(const CommandContext& ctx, const ON_3dPoint& p, double* height) const;
    bool m_diagonal = false;
    std::optional<ON_3dPoint> m_diagonalStart;

    RectangleCommand m_base;
    bool m_vertical = false;               // the base was drawn upright (Vertical)
    std::optional<RectangleCommand::Corners> m_cornersSet;
    RectangleCommand::Corners m_corners;
    ON_3dVector m_normal = ON_3dVector::ZAxis;  // unit, square to the base
    bool m_bothSides = false;
    mutable std::optional<ON_3dPoint> m_cursor;
    std::optional<ON_3dPoint> m_lastBasePoint;  // the last point given for the base
    PrimitiveSink m_sink;
};

}  // namespace dn
