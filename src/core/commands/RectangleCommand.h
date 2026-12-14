// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Rectangle: corner to corner (default), Center, 3Point, Vertical, each optionally Rounded.
// See docs/commands/rectangle.md.

#include <array>
#include <memory>
#include <optional>

#include "core/Command.h"

namespace dn {

class RectangleCommand : public Command {
public:
    const char* name() const override { return "Rectangle"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

    enum class Mode { Corner, Center, ThreePoint, Vertical };
    using Corners = std::array<ON_3dPoint, 4>;
    // For other commands that need a rectangle (Box's base): no Rounded option, prompts say "base", and
    // instead of adding a curve the command ends with the corners in base().
    void setBaseOnly() { m_baseOnly = true; }
    // The word in "First corner of ..." while base-only (Plane: "plane"); "base" unless set.
    void setBaseNoun(const char* noun) { m_noun = noun; }
    // Drawn with 3Point or Vertical (its plane does not come from the construction plane's own directions).
    bool drawnFreely() const { return m_mode == Mode::ThreePoint || m_mode == Mode::Vertical; }
    const std::optional<Corners>& base() const { return m_base; }
    // The closed curve for `c` with corner radius `r` (0: a plain closed polyline).
    // With rho in (0, 1) the corners are conics of that shape instead of arcs (docs/commands/draw_partials_finish.md).
    static std::unique_ptr<ON_Curve> curveFor(const Corners& c, double r, double tol, double rho = 0);

private:
    Prompt prompt() const;
    ON_Plane cornerPlane(const CommandContext& ctx) const;
    bool option(const std::string& typed);
    // The rectangle the next point would give; nullopt if it has no size.
    std::optional<Corners> cornersWith(const CommandContext& ctx, const ON_3dPoint& p) const;
    // The rectangle a typed number gives at the current step (width, height, ...).
    std::optional<Corners> cornersWithNumber(const CommandContext& ctx, double value) const;
    // Rectangle in the construction plane from signed sizes along its x and y axes.
    std::optional<Corners> planar(const CommandContext& ctx, const ON_3dPoint& origin, double dx, double dy) const;
    // Rectangle from an edge (p0 -> p1) and a signed offset along `side`.
    std::optional<Corners> fromEdge(const CommandContext& ctx, const ON_3dVector& side, double offset) const;
    ON_3dVector widthDirection(const CommandContext& ctx) const;  // 3Point / Vertical
    // 3Point: from the edge's line square to it out to p (N-G2: in the plane of the three points); none on the line.
    std::optional<ON_3dVector> acrossEdge(const ON_3dPoint& p) const;
    double cursorSign(const CommandContext& ctx, int axis) const;  // +1 / -1 from the last cursor
    Step defined(CommandContext& ctx, const Corners& c);           // ask for the radius, or finish
    Step finish(CommandContext& ctx, const Corners& c, double radius);

    Mode m_mode = Mode::Corner;
    bool m_baseOnly = false;
    const char* m_noun = "base";
    std::optional<Corners> m_base;
    bool m_rounded = false;
    // Rounded corners as conics (Corner=Conic) of shape m_rho (docs/commands/draw_partials_finish.md).
    bool m_conic = false;
    double m_rho = 0.5;
    bool m_askRho = false;
    std::vector<ON_3dPoint> m_points;
    std::optional<double> m_length;   // typed length (Corner, Center)
    std::optional<Corners> m_corners;  // set once the rectangle is fixed and a radius is wanted
    ON_Plane m_plane = ON_xy_plane;    // construction plane when the first point was given
    mutable std::optional<ON_3dPoint> m_cursor;  // last cursor position, for the side of typed sizes
};

}  // namespace dn
