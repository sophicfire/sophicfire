// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Arc: center, start, angle (default); 3Point (start, point, end); StartEnd with a point on the arc,
// a direction at the start or a radius. See docs/commands/arc.md.

#include <memory>
#include <optional>

#include "core/Command.h"

namespace dn {

class ArcCommand : public Command {
public:
    const char* name() const override { return "Arc"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    // StartDirEnd: start, direction at start, end (docs/commands/draw_partials_finish.md).
    enum class Mode { CenterStartAngle, ThreePoint, StartEnd, StartDirEnd };
    enum class Third { Point, Direction, Radius };  // how StartEnd sets the bend
    Prompt prompt() const;
    bool option(const std::string& typed);
    // The arc with `p` as the last point; nullopt if degenerate. Center mode: the sweep follows `p`
    // from the last tracked sweep (see m_sweep).
    std::optional<ON_Arc> arcWith(const CommandContext& ctx, const ON_3dPoint& p) const;
    double sweepTo(const CommandContext& ctx, const ON_3dPoint& p) const;  // center mode, radians
    Step finish(CommandContext& ctx, const ON_Arc& a);

    Mode m_mode = Mode::CenterStartAngle;
    Third m_third = Third::Point;
    std::vector<ON_3dPoint> m_points;  // points given so far
    std::optional<double> m_radius;    // StartEnd + Radius, once typed
    ON_3dVector m_normal = ON_3dVector::ZAxis;  // center mode: cplane normal when the center was given
    // Center mode: the sweep the arc had at the last cursor position, so it follows the cursor
    // continuously past 180 degrees. Updated by preview(), which the UI calls on every move.
    mutable double m_sweep = 0;
    // Tangent ways and Extension (docs/commands/draw_partials_finish.md) are run by this command.
    std::unique_ptr<Command> m_sub;
    std::optional<ON_3dVector> m_dir;  // StartDirEnd: the direction given
};

}  // namespace dn
