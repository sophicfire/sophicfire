// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// EdgeSrf (docs/commands/edge_srf.md): a surface from 2, 3 or 4 edge curves.

#include "core/Command.h"

namespace dn {

class EdgeSrfCommand : public Command {
public:
    const char* name() const override { return "EdgeSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step make(CommandContext& ctx);
};

}  // namespace dn
