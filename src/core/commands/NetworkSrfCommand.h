// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// NetworkSrf (docs/commands/network_srf.md): a surface through a network of curves in two directions.

#include "core/Command.h"

namespace dn {

class NetworkSrfCommand : public Command {
public:
    const char* name() const override { return "NetworkSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step make(CommandContext& ctx, const std::vector<ObjectId>& ids);
};

}  // namespace dn
