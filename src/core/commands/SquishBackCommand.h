// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SquishBack (docs/commands/squish_back.md): select flat surfaces or meshes made by Squish, Smash or UnrollSrf, Enter;
// then curves and points drawn on them, Enter. They are put back on the surfaces the flat ones were made from.

#include <vector>

#include "core/Command.h"

namespace dn {

class SquishBackCommand : public Command {
public:
    const char* name() const override { return "SquishBack"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    enum class Stage { Flats, Objects };
    Prompt prompt() const;
    Step run(CommandContext& ctx);
    Stage m_stage = Stage::Flats;
    std::vector<ObjectId> m_flats, m_objects;
};

}  // namespace dn
