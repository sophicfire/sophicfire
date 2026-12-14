// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Line: one straight segment from two points. See docs/commands/line.md.
// Options: BothSides, Vertical; Angled, Bisector, FourPoint, Normal (docs/commands/line_options_1.md), which lock the
// line's direction before its last point, so that point only sets the length.

#include <memory>

#include "core/Command.h"

namespace dn {

class LineCommand : public Command {
public:
    const char* name() const override { return "Line"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    // PerpFrom ... TanPerp: docs/commands/line_options_2.md.
    enum class Mode { Plain, Angled, Bisector, FourPoint, Normal, PerpFrom, PerpTo, Perp2, TanFrom, Tan2, TanPerp };
    // RefStart, RefEnd: Angled's reference or FourPoint's direction; Angle: Angled's angle; Side1, Side2: Bisector's.
    // Curve1, Curve2: the curves of the two-curve ways (PerpTo picks its curve as Curve2, after its start).
    enum class Stage { RefStart, RefEnd, Angle, Start, Side1, Side2, Curve1, Curve2, End };
    Prompt prompt() const;
    bool toggleOption(const std::string& typed);
    void setMode(Mode m);
    Stage firstStage() const;
    // The line that would be created with `end` as the last point, if it is not degenerate.
    std::optional<ON_Line> lineTo(const CommandContext& ctx, const ON_3dPoint& end) const;
    Step finish(CommandContext& ctx, const ON_3dPoint& end);

    Mode m_mode = Mode::Plain;
    Stage m_stage = Stage::Start;
    ON_3dPoint m_start = ON_3dPoint::UnsetPoint;
    ON_3dPoint m_ref0 = ON_3dPoint::UnsetPoint, m_ref1 = ON_3dPoint::UnsetPoint;  // a reference direction, or a side
    std::optional<double> m_length;  // length typed at the end prompt
    std::optional<ON_3dVector> m_lock;  // the direction the end is kept to (unit)
    bool m_bothSides = false;
    bool m_vertical = false;
    bool m_flip = false;  // Normal: the other way
    ON_3dVector m_up = ON_3dVector::ZAxis;
    std::shared_ptr<ON_Curve> m_curve;  // the first curve picked (its piece there), and where
    double m_curveT = 0;
    // Extension (docs/commands/draw_partials_finish.md) is run by this command.
    std::unique_ptr<Command> m_sub;  // Vertical: the construction plane's normal when the start was given
};

}  // namespace dn
