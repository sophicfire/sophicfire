// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// EndBulge (docs/commands/end_bulge.md): pick a curve near one of its ends, or a surface edge; then drag the bulge point
// along the end's tangent (or type a ratio). Option Preserve (Curvature / Tangency).

#include "core/Command.h"

namespace dn {

class EndBulgeCommand : public Command {
public:
    EndBulgeCommand();
    const char* name() const override { return "EndBulge"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step apply(CommandContext& ctx, double ratio);
    double ratioAt(const ON_3dPoint& p) const;
    bool m_picked = false;
    ObjectId m_object = 0;
    int m_edge = -1;      // -1: the curve object itself
    bool m_atEnd = false;  // a curve's end (else its start)
    ON_3dPoint m_end, m_second;
    bool m_keepCurvature = true;
};

}  // namespace dn
