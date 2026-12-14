// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// PlanarSrf: flat surfaces from closed planar curves. See docs/commands/planar_srf.md.

#include "core/Command.h"

namespace dn {

class PlanarSrfCommand : public Command {
public:
    const char* name() const override { return "PlanarSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step run(CommandContext& ctx);
};

}  // namespace dn
