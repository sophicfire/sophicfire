// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Ellipse (docs/commands/ellipse.md): from the centre, by a diameter, in a bounding rectangle (Corner) or
// from its foci; Vertical, Deformable (a plain cubic curve) and MarkFoci options.

#include <optional>
#include <vector>

#include "core/Command.h"

namespace dn {

// An ellipse: centre and axes in `plane` (x along the first axis), half axes a (along x) and b.
struct EllipseShape {
    ON_Plane plane;
    double a = 0, b = 0;
};
// The curve for an ellipse: exact (rational quadratic NURBS), or with `deformable` a periodic cubic
// through the ellipse at its knots with `points` control points.
std::unique_ptr<ON_Curve> ellipseCurve(const EllipseShape& e, bool deformable, int points);
// Its two foci (on the longer axis; the centre twice for a circle).
std::pair<ON_3dPoint, ON_3dPoint> ellipseFoci(const EllipseShape& e);

class EllipseCommand : public Command {
public:
    const char* name() const override { return "Ellipse"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

    // For Ellipsoid: no Deformable or MarkFoci, prompts say "ellipsoid", and instead of adding a curve the
    // command ends with the shape in base().
    void setBaseOnly() { m_baseOnly = true; }
    const std::optional<EllipseShape>& base() const { return m_base; }
    bool fromFoci() const { return m_mode == Mode::Foci; }

private:
    enum class Mode { Center, Diameter, Corner, Foci };
    Prompt prompt() const;
    bool option(const std::string& typed);
    // The ellipse with `p` as the next point (or, when `size` is set, that typed half axis); nullopt while
    // more points are needed or when it would be degenerate.
    std::optional<EllipseShape> shapeWith(const CommandContext& ctx, const ON_3dPoint& p) const;
    // The first axis from the points given so far (Center, Diameter): centre, unit direction, half length.
    bool firstAxis(const CommandContext& ctx, ON_3dPoint& center, ON_3dVector& dir, double& a) const;
    Step finish(CommandContext& ctx, const EllipseShape& e);
    // The drawing in a plane (the construction plane, or AroundCurve's plane square to the curve).
    Step inputInPlane(CommandContext& ctx, const Input& in);
    Preview previewInPlane(const CommandContext& ctx, const ON_3dPoint& cursor) const;
    // AroundCurve (card B-A, docs/commands/buttons_finish.md): the centre picked on a curve, the plane square to it there.
    bool m_around = false;
    std::optional<ON_Plane> m_aroundPlane;

    Mode m_mode = Mode::Center;
    std::vector<ON_3dPoint> m_points;
    bool m_vertical = false;
    bool m_deformable = false;
    bool m_markFoci = false;
    bool m_baseOnly = false;
    std::optional<EllipseShape> m_base;
    bool m_askCount = false;  // waiting for the PointCount number
};

}  // namespace dn
