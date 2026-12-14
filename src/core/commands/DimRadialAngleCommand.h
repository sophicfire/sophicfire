// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// DimRadius, DimDiameter and DimAngle (right click: from points). See docs/commands/dim_radial_angle.md.

#include <memory>
#include <optional>
#include <string>

#include "core/Command.h"
#include "core/Dimension.h"

namespace dn {

class DimRadiusCommand : public Command {
public:
    explicit DimRadiusCommand(bool diameter) : m_diameter(diameter) {}
    const char* name() const override { return m_diameter ? "DimDiameter" : "DimRadius"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    bool m_diameter;
    std::optional<ON_Circle> m_circle;
};

class DimAngleCommand : public Command {
public:
    const char* name() const override { return "DimAngle"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { First, Second, Arc, Vertex, Point1, Point2 };
    Prompt prompt() const;
    std::unique_ptr<ON_DimAngular> dimWith(const ON_3dPoint& arcPoint) const;

    Stage m_stage = Stage::First;
    bool m_fromPoints = false;
    std::optional<ON_Arc> m_arc;  // an arc picked first: its angle
    ON_Line m_l1, m_l2;
    ON_3dPoint m_on1 = ON_3dPoint::UnsetPoint, m_on2 = ON_3dPoint::UnsetPoint;
    ON_3dPoint m_vertex = ON_3dPoint::UnsetPoint, m_p1 = ON_3dPoint::UnsetPoint, m_p2 = ON_3dPoint::UnsetPoint;
};

}  // namespace dn
