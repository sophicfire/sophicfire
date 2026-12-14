// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtendSrf (docs/commands/extend_srf.md): pick an edge, give a distance.

#include "core/Command.h"

namespace dn {

class ExtendSrfCommand : public Command {
public:
    const char* name() const override { return "ExtendSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step apply(CommandContext& ctx, double distance);

    ObjectId m_object = 0;
    int m_edge = -1;
};

}  // namespace dn
