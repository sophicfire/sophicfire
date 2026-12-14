// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MoveHole, CopyHole, RotateHole, ArrayHole, ArrayHolePolar (docs/commands/hole_edit.md).

#include <string>
#include <vector>

#include "core/Command.h"
#include "core/HoleEdit.h"

namespace dn {

class HoleEditCommand : public Command {
public:
    enum class Kind { Move, Copy, Rotate, Array, Polar };
    explicit HoleEditCommand(Kind kind);
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Holes, Base, Target, Centre, Angle, CountX, CountY, SpaceX, SpaceY, Count, TotalAngle };
    Prompt prompt() const;
    Step afterHoles();
    Step finish(CommandContext& ctx, const std::vector<ON_Xform>& places, bool keep);
    std::vector<ON_Xform> grid(double dx, double dy) const;
    std::vector<ON_Xform> ring(int count, double degrees) const;
    ON_Xform turn(double radians) const;
    double angleTo(const ON_3dPoint& p) const;  // from the first hole's centre to p, about the face normal
    ON_3dVector along(const ON_3dVector& v) const;  // v laid into the face's plane, unit
    bool multi() const { return m_kind == Kind::Move || m_kind == Kind::Copy || m_kind == Kind::Rotate; }

    Kind m_kind;
    bool m_copy = false;
    Stage m_stage = Stage::Holes;
    ObjectId m_object = 0;
    std::vector<HoleShape> m_holes;
    ON_3dPoint m_base, m_centre;
    ON_3dVector m_ux = ON_3dVector::XAxis, m_uy = ON_3dVector::YAxis;
    int m_nx = 3, m_ny = 1, m_count = 6;
    double m_dx = 0, m_dy = 0;
};

}  // namespace dn
