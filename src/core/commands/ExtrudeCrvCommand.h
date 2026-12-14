// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtrudeCrv: sweep curves straight into surfaces. See docs/commands/extrude_crv.md.

#include "core/Command.h"

namespace dn {

class ExtrudeCrvCommand : public Command {
public:
    ExtrudeCrvCommand();
    const char* name() const override { return "ExtrudeCrv"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    // Batch 19 (docs/commands/extrude_crv.md 第 11 节): Boundary (ToBoundary: the surfaces to stop at), BasePoint
    // (SetBasePoint: where distances are measured from).
    enum class Stage { Select, Distance, DirFrom, DirTo, Boundary, BasePoint };
    Prompt prompt() const;
    Step takeCurves(CommandContext& ctx, const std::vector<ObjectId>& ids);
    double distanceTo(const ON_3dPoint& p) const { return (p - m_base) * m_dir; }
    Step make(CommandContext& ctx, double distance);

    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_curves;
    ON_3dVector m_dir = ON_3dVector::ZAxis;  // unit
    ON_3dPoint m_base;                       // where distances are measured from
    ON_3dPoint m_dirFrom;
    bool m_bothSides = false, m_solid = false;
    bool m_deleteInput = false, m_splitAtTangents = true;
    Step toBoundary(CommandContext& ctx);
};

}  // namespace dn
