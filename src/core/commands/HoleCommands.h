// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// RoundHole and MakeHole (docs/commands/holes.md).

#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

class RoundHoleCommand : public Command {
public:
    const char* name() const override { return "RoundHole"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Ask { None, Diameter, Depth, HeadDiameter, HeadDepth, HeadAngle };  // Head*: batch 33A
    Prompt prompt(const CommandContext& ctx) const;
    Step done() const;
    ON_3dVector direction(const CommandContext& ctx, const ON_Brep& b, int face, const ON_3dPoint& at) const;
    Ask m_ask = Ask::None;
    bool m_cplaneZ = false;  // this run's Direction (kept for the next run when the command ends)
    int m_headKind = 0;      // batch 33A: this run's Head (HoleHead::Kind; kept for the next run when the command ends)
    int m_holes = 0;
    std::vector<Input> m_picked;  // card 37E: faces picked before it, a hole in each middle on Enter
};

class MakeHoleCommand : public Command {
public:
    const char* name() const override { return "MakeHole"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt(const CommandContext& ctx) const;
    bool m_askDepth = false;
    std::vector<ObjectId> m_curves;  // set once the curves are chosen; then a solid is asked for
};

// PlaceHole (Make hole's right click) and RevolvedHole (docs/commands/place_revolved_hole.md): a shape given once,
// then put down on faces of solids one click at a time.
class PlaceHoleCommand : public Command {
public:
    explicit PlaceHoleCommand(bool revolved) : m_revolved(revolved) {}
    const char* name() const override { return m_revolved ? "RevolvedHole" : "PlaceHole"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Curve, Base, AxisFrom, AxisTo, Place, Depth, Rotation };
    Prompt prompt() const;
    Step done(CommandContext& ctx);
    bool m_revolved;
    Stage m_stage = Stage::Curve;
    ObjectId m_curve = 0;
    ON_3dPoint m_base, m_axisFrom;
    ON_Line m_axis;
    int m_holes = 0;
};

}  // namespace dn
