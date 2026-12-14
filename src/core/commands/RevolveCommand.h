// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Revolve: turn profile curves round an axis into surfaces. See docs/commands/revolve.md.

#include <optional>

#include "core/Command.h"
#include "core/SurfaceTools.h"

namespace dn {

class RevolveCommand : public Command {
public:
    const char* name() const override { return "Revolve"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, AxisStart, AxisEnd, Angle };
    Prompt prompt() const;
    Step takeCurves(CommandContext& ctx, const std::vector<ObjectId>& ids);
    // The angle (radians, 0 to 2 pi) a picked point gives: from the first profile's start round the axis.
    std::optional<double> angleTo(const ON_3dPoint& p) const;
    Step make(CommandContext& ctx, double angle);

    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_curves;
    ON_3dPoint m_axisStart;
    ON_Line m_axis;
    ON_3dPoint m_reference;  // where angles are measured from
    // Batch 19 (docs/commands/revolve.md 第 9 节): StartAngle, SplitAtTangents, Deformable with PointCount, DeleteInput;
    // `m_asking`: the next number typed is the start angle or the point count.
    RevolveOptions m_opt;
    bool m_deleteInput = false;
    enum class Asking { None, StartAngle, PointCount };
    Asking m_asking = Asking::None;
    Step axisFromCPlane(CommandContext& ctx, int which);
};

}  // namespace dn
