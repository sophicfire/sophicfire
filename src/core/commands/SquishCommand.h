// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Squish and Smash (docs/commands/squish.md): select surfaces or meshes, Enter; for Squish then curves and points on
// them to take along (or none), Enter. The flat result is laid beside them.

#include <vector>

#include "core/Command.h"
#include "core/Squish.h"

namespace dn {

class SquishCommand : public Command {
public:
    explicit SquishCommand(SquishMode mode) : m_mode(mode) {}
    const char* name() const override { return m_mode == SquishMode::Squish ? "Squish" : "Smash"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    enum class Stage { Objects, Along };
    Prompt prompt() const;
    Step run(CommandContext& ctx);
    SquishMode m_mode;
    Stage m_stage = Stage::Objects;
    std::vector<ObjectId> m_objects, m_along;
};

}  // namespace dn
