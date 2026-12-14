// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Curve: a NURBS curve from control points. See docs/commands/curve.md.
// InterpCrv: a curve through the points instead (docs/commands/interp_crv.md).

#include "core/Command.h"

namespace dn {

class CurveCommand : public Command {
public:
    explicit CurveCommand(bool throughPoints = false);
    const char* name() const override { return m_through ? "InterpCrv" : "Curve"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    std::vector<PreviewPolyline> snapTargets() const override;

private:
    Prompt prompt() const;
    Step finish(CommandContext& ctx, bool closed);

    std::unique_ptr<ON_NurbsCurve> make(const std::vector<ON_3dPoint>& pts, bool closed) const;

    bool m_through = false;
    std::vector<ON_3dPoint> m_points;
    int m_degree;             // starts as last time; remembered when the command ends
    bool m_askDegree = false;
};

}  // namespace dn
