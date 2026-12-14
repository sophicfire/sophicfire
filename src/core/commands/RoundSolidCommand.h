// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Cone, TruncatedCone, Tube, Torus (docs/commands/cone_tube_torus.md): a base circle drawn as with Circle,
// then a height and/or one more radius.

#include <optional>

#include "core/Command.h"
#include "core/PrimitiveShape.h"
#include "core/commands/CircleCommand.h"

namespace dn {

class RoundSolidCommand : public Command {
public:
    enum class Kind { Cone, TruncatedCone, Tube, Torus };
    explicit RoundSolidCommand(Kind kind);
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    // Hands the shape to `sink` instead of making a solid (the mesh primitives, docs/commands/mesh_primitives.md).
    void setShapeSink(PrimitiveSink sink) { m_sink = std::move(sink); }

private:
    enum class Stage { Base, Height, Radius };
    Prompt prompt() const;
    Step baseStep(const CommandContext& ctx, Step s);
    Step acceptHeight(CommandContext& ctx, double h);
    Step acceptRadius(CommandContext& ctx, double r);
    Step make(CommandContext& ctx);
    double heightTo(const ON_3dPoint& p) const { return (p - m_circle.Center()) * m_circle.Normal(); }
    double fromAxis(const ON_3dPoint& p) const;
    bool hasBothSides() const { return m_kind == Kind::TruncatedCone || m_kind == Kind::Tube; }
    ON_Circle bottomFor(double h) const;
    double fullHeight(double h) const { return m_bothSides ? 2 * h : h; }

    Kind m_kind;
    Stage m_stage = Stage::Base;
    CircleCommand m_base;
    ON_Circle m_circle;
    std::optional<double> m_height, m_radius;
    bool m_bothSides = false;
    bool m_diameter = false;
    std::optional<ON_3dPoint> m_lastPoint;  // the last point given for the base or the second radius
    mutable std::optional<ON_3dPoint> m_cursor;
    PrimitiveSink m_sink;
};

}  // namespace dn
