// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Polygon: regular polygons by centre and corner, circumscribed round a circle, by an edge, and stars.
// See docs/commands/polygon.md.

#include <optional>
#include <vector>

#include "core/Command.h"

namespace dn {

class PolygonCommand : public Command {
public:
    const char* name() const override { return "Polygon"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

    // The corners of a regular polygon of `n` sides round `center` in `plane`'s directions, one corner
    // at angle `a0` (radians from the plane's x axis) and `R` from the centre (counterclockwise).
    static std::vector<ON_3dPoint> corners(const ON_Plane& plane, const ON_3dPoint& center, int n, double R, double a0);

    // For Pyramid's base: no Star, a Vertical option, prompts say "base", and instead of adding a curve the
    // command ends with the corners in base().
    void setBaseOnly() { m_baseOnly = true; }
    const std::vector<ON_3dPoint>& base() const { return m_base; }

private:
    enum class Mode { Center, Edge, Star };
    Prompt prompt() const;
    bool option(const std::string& typed);
    int sides() const;
    // The polygon the next point (or typed size) would give; empty when it has no size.
    std::vector<ON_3dPoint> shapeWith(const CommandContext& ctx, const ON_3dPoint& p) const;
    Step finish(CommandContext& ctx, const std::vector<ON_3dPoint>& pts);

    Mode m_mode = Mode::Center;
    bool m_circumscribed = false;
    std::optional<int> m_fixedSides;   // the square buttons: four sides, without changing the remembered count
    bool m_askSides = false;
    bool m_baseOnly = false;
    bool m_vertical = false;           // base only: upright, the first point's plane holding the cursor
    std::vector<ON_3dPoint> m_base;
    std::vector<ON_3dPoint> m_points;  // centre (and outer corner for Star), or the edge's first end
    std::optional<double> m_size;      // a typed radius (or edge length); the next point gives the direction
    ON_Plane m_plane = ON_xy_plane;
    mutable std::optional<ON_3dPoint> m_cursor;
};

}  // namespace dn
