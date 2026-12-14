// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Sweep2 (docs/commands/sweep2.md): profiles carried along two rails.

#include <memory>
#include <vector>

#include "core/Command.h"

namespace dn {

class Sweep2Command : public Command {
public:
    const char* name() const override { return "Sweep2"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Rail1, Rail2, Profiles, Options };
    Prompt prompt() const;
    bool railsClosed(const CommandContext& ctx) const;
    Step options(CommandContext& ctx, std::string msg = {});
    Step make(CommandContext& ctx);

    Stage m_stage = Stage::Rail1;
    ObjectId m_rails[2] = {0, 0};
    std::vector<ObjectId> m_profiles;
    bool m_closed = false;
    std::shared_ptr<const ON_Brep> m_result;
    double m_deviation = 0;
};

}  // namespace dn
