// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Pyramid and TruncatedPyramid (docs/commands/pyramid_ellipsoid.md): a base drawn as with Polygon, a height, and
// for the truncated one the top's size.

#include <optional>
#include <vector>

#include "core/Command.h"
#include "core/commands/PolygonCommand.h"

namespace dn {

class PyramidCommand : public Command {
public:
    explicit PyramidCommand(bool truncated);
    const char* name() const override { return m_truncated ? "TruncatedPyramid" : "Pyramid"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Base, Height, Top };
    Prompt prompt() const;
    Step baseStep(const CommandContext& ctx, Step s);
    Step acceptHeight(CommandContext& ctx, double h);
    Step acceptTop(CommandContext& ctx, double r);
    Step make(CommandContext& ctx, double scale);
    double heightTo(const ON_3dPoint& p) const { return (p - m_center) * m_normal; }
    double fromAxis(const ON_3dPoint& p) const;
    double fullHeight(double h) const { return m_bothSides ? 2 * h : h; }
    std::vector<ON_3dPoint> bottomFor(double h) const;

    bool m_truncated;
    Stage m_stage = Stage::Base;
    PolygonCommand m_base;
    std::vector<ON_3dPoint> m_corners;
    ON_3dPoint m_center;
    ON_3dVector m_normal = ON_3dVector::ZAxis;
    double m_radius = 0;  // centre to corner
    std::optional<double> m_height;
    bool m_bothSides = false, m_diameter = false;
    std::optional<ON_3dPoint> m_lastPoint;
    mutable std::optional<ON_3dPoint> m_cursor;
};

}  // namespace dn
