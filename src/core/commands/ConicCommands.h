// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Parabola, Parabola3Pt, Hyperbola and Conic (docs/commands/conics.md): exact degree-2 curves from points.

#include <optional>
#include <vector>

#include "core/Command.h"
#include "core/Conics.h"

namespace dn {

class ParabolaCommand : public Command {
public:
    ParabolaCommand();
    const char* name() const override { return "Parabola"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    bool option(const std::string& typed);
    // The parabola reaching `end` (from the two points given), and how far across it reaches.
    std::optional<ParabolaShape> shapeWith(const CommandContext& ctx, const ON_3dPoint& end, double& reach) const;
    std::unique_ptr<ON_NurbsCurve> curveOf(const ParabolaShape& p, double reach) const;
    std::vector<ON_3dPoint> m_points;
    bool m_fromVertex, m_markFocus, m_oneSide;
};

class Parabola3PtCommand : public Command {
public:
    const char* name() const override { return "Parabola3Pt"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    std::vector<ON_3dPoint> m_points;
};

class HyperbolaCommand : public Command {
public:
    HyperbolaCommand();
    const char* name() const override { return "Hyperbola"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    // Card 39A: the menu's four ways. Center, Focus (the default) and Center, Coefficient start at the centre; From Foci
    // takes the two foci (the centre half way); Vertex, Focus takes a vertex, the focus beyond it, then the centre (or a).
    enum class Stage { Center, Focus, Vertex, A, B, Direction, Length, Focus1, Focus2, Apex, ApexFocus, ApexCenter };
    enum class Way { Center, Foci, Vertex };
    Stage firstStage() const { return m_way == Way::Foci ? Stage::Focus1 : m_way == Way::Vertex ? Stage::Apex : Stage::Center; }
    Prompt prompt() const;
    bool option(const std::string& typed);
    // The plane at the centre with x along `dir` (y across it, in the construction plane where it can be).
    ON_Plane planeAlong(const CommandContext& ctx, ON_3dVector dir) const;
    // The hyperbola once its axis and a are known; with a point in the Vertex stage, the one through that vertex.
    std::optional<HyperbolaShape> shape(const CommandContext& ctx, const ON_3dPoint* vertex = nullptr,
                                        const ON_3dPoint* direction = nullptr) const;
    double halfLength(const HyperbolaShape& h, const ON_3dPoint& p) const;
    Step finish(CommandContext& ctx, const HyperbolaShape& h, double half);
    Step apexCenter(CommandContext& ctx, double a);

    Stage m_stage = Stage::Center;
    bool m_coefficients = false, m_bothSides;
    Way m_way = Way::Center;
    ON_3dPoint m_center, m_focus, m_apex;
    double m_a = 0, m_b = 0;
    std::optional<HyperbolaShape> m_shape;  // known from the Length stage on
};

class ConicCommand : public Command {
public:
    ConicCommand();
    const char* name() const override { return "Conic"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    // How the start is given (docs/commands/toolbar_variants_2.md): a point; or a point on a curve, the conic leaving
    // along the curve's tangent there (Tangent) or square to it (Perpendicular). With `m_endTangent` the end is a point
    // on a second curve too, the conic arriving along its tangent: then the tangents' meeting point is worked out.
    enum class Way { Point, Tangent, Perpendicular };
    enum class Stage { Start, StartCurve, Apex, End, EndCurve, Rho };
    Prompt prompt() const;
    Step finish(CommandContext& ctx, double rho);
    Step pickedStart(CommandContext& ctx, const Input& in);
    Step pickedEnd(CommandContext& ctx, const Input& in);
    // The direction the conic leaves the start in (Tangent, Perpendicular), once the end is known.
    ON_3dVector startDirection(const ON_3dPoint& end) const;
    // The apex on the start's line nearest `p` (Tangent, Perpendicular with a point end).
    ON_3dPoint onStartLine(const ON_3dPoint& p) const;
    std::vector<ON_3dPoint> m_points;  // start, apex, end (all three once at Rho)
    double m_rho;
    Way m_way = Way::Point;
    bool m_endTangent = false;
    Stage m_stage = Stage::Start;
    ON_3dPoint m_start, m_end;
    ON_3dVector m_startTangent, m_dir;  // the curve's tangent at the start; the direction the conic leaves in
};

}  // namespace dn
