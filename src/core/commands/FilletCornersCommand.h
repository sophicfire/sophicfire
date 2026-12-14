// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FilletCorners (docs/commands/crv_fillet_corners.md): select curves, give a radius, every sharp corner rounded.

#include <vector>

#include "core/Command.h"

namespace dn {

class FilletCornersCommand : public Command {
public:
    const char* name() const override { return "FilletCorners"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    enum class Stage { Select, Radius };
    Prompt prompt() const;
    Step round(CommandContext& ctx, double radius);

    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_curves;
    bool m_curvature = false;  // card 34D: Continuity=Curvature (from the last run's, kept when it runs)
};

}  // namespace dn
