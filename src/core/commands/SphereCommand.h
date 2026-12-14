// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Sphere: centre and radius, the two ends of a diameter, or a circle through three points as its
// equator (drawn as with Circle). See docs/commands/sphere.md. Card B-A (docs/commands/buttons_finish.md): the Sphere
// toolbar's 4Point (through four points) and FitPoints (the sphere nearest the selected points), and Tangent and
// AroundCurve (the equator drawn as Circle draws those).

#include <memory>
#include <optional>
#include <vector>

#include "core/Command.h"
#include "core/PrimitiveShape.h"
#include "core/commands/CircleCommand.h"

namespace dn {

class SphereCommand : public Command {
public:
    SphereCommand();
    const char* name() const override { return "Sphere"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    // Hands the shape to `sink` instead of making a solid (the mesh primitives, docs/commands/mesh_primitives.md).
    void setShapeSink(PrimitiveSink sink) { m_sink = std::move(sink); }

    // A closed sphere with this circle as its equator: poles along the circle's normal, the seam on its
    // x side. Null if it cannot be made.
    static std::unique_ptr<ON_Brep> sphereOn(const ON_Circle& equator, double tol);

    // Card B-A: the sphere nearest `points` (through them all when there are four): its centre and radius, and how far
    // the farthest point is off it. Nothing with fewer than four points, or with all of them in one plane.
    struct Fit {
        ON_3dPoint center;
        double radius = 0;
        double off = 0;
    };
    static std::optional<Fit> fitSphere(const std::vector<ON_3dPoint>& points);

private:
    Step after(CommandContext& ctx, Step s);  // after the circle command answered
    ON_Circle upright(const CommandContext& ctx, ON_Circle c) const;
    Step makeOn(CommandContext& ctx, const ON_Circle& equator, std::string msg = {});
    // 4Point and FitPoints (card B-A).
    enum class Mode { Circle, FourPoint, FitPoints };
    Step fourPointInput(CommandContext& ctx, const Input& in);
    Step fitSelected(CommandContext& ctx);
    Prompt modePrompt() const;

    CircleCommand m_circle;
    PrimitiveSink m_sink;
    Mode m_mode = Mode::Circle;
    std::vector<ON_3dPoint> m_points;  // 4Point: the points given so far
};

}  // namespace dn
