// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Circle: center and radius (or diameter), 2Point, 3Point, Vertical. See docs/commands/circle.md.

#include <functional>
#include <memory>

#include "core/Command.h"

namespace dn {

class CircleCommand : public Command {
public:
    const char* name() const override { return "Circle"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

    // For other commands that need a circle (Cylinder's base): prompts say "base", and instead of
    // adding a curve the command ends with the circle in base().
    void setBaseOnly() { m_baseOnly = true; }
    // The word after "Center of" while base-only (Torus: "torus"); "base" unless set.
    void setBaseNoun(const char* noun) { m_noun = noun; }
    // For Sphere: as base-only, the prompts say "sphere", there is no Vertical option, and the option
    // for two diameter ends is called Diameter.
    void setForSphere()
    {
        m_baseOnly = true;
        m_sphere = true;
    }
    // ---- batch 29B (docs/commands/mcp_ai_round3.md): Cylinder, Cone, TruncatedCone and Tube offer Axis=X|Y|Z at the
    // centre: the base circle is drawn square to that axis of the construction plane (Z, the default, as before), so
    // the solid's height runs along it. Not remembered; Vertical still works (and puts Axis back to Z).
    void setAxisOption() { m_axisOption = true; }
    const std::optional<ON_Circle>& base() const { return m_base; }
    // The circle the next point would give (for previews of commands built on this one).
    std::optional<ON_Circle> circleAt(const CommandContext& ctx, const ON_3dPoint& p) const { return circleWith(ctx, p); }

private:
    enum class Mode { CenterRadius, TwoPoint, ThreePoint };
    Prompt prompt() const;
    bool option(const std::string& typed);
    // The circle the command would make with `p` as the next point; nullopt if degenerate.
    std::optional<ON_Circle> circleWith(const CommandContext& ctx, const ON_3dPoint& p) const;
    // Center and radius with a typed size: in the construction plane, or upright when Vertical.
    std::optional<ON_Circle> circleOfSize(const CommandContext& ctx, double radius) const;
    Step finish(CommandContext& ctx, const ON_Circle& c);
    // Card B-A: base-only (Sphere, Cylinder ...), the circle a tangent, around-curve or fit-points way made becomes the
    // base instead of a curve in the model; otherwise none.
    std::function<Step(CommandContext&, const ON_Circle&)> baseSink()
    {
        if (!m_baseOnly) return {};
        return [this](CommandContext& ctx, const ON_Circle& c) { return finish(ctx, c); };
    }
    // The plane a centre-and-radius or two-point circle lies in (without Vertical): the construction plane, or square
    // to its X or Y axis (Axis=X|Y), through `origin`.
    ON_Plane axisPlane(const ON_Plane& cplane, const ON_3dPoint& origin) const;

    Mode m_mode = Mode::CenterRadius;
    std::vector<ON_3dPoint> m_points;  // points given so far
    bool m_diameter = false;           // numbers and the readout are diameters
    bool m_vertical = false;
    bool m_baseOnly = false;
    bool m_sphere = false;
    bool m_axisOption = false;
    char m_axis = 'Z';
    const char* m_noun = "base";
    std::optional<ON_Circle> m_base;
    // ---- docs/commands/draw_partials_finish.md: Around Curve, the tangent ways and Fit Points are run by this command;
    // Deformable makes a NURBS curve of m_degree with m_count points instead of a true circle.
    std::unique_ptr<Command> m_sub;
    bool m_deformable = false;
    int m_degree = 3, m_count = 8;
    int m_ask = 0;  // 1: the degree, 2: the point count
};

}  // namespace dn
