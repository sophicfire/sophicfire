// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// UnrollSrf (docs/commands/unroll_srf.md, unroll_srf_2.md): select surfaces, then curves to lay out with them (or
// none), Enter; the flat pieces are laid beside them.

#include <vector>

#include "core/Command.h"

namespace dn {

class UnrollSrfCommand : public Command {
public:
    const char* name() const override { return "UnrollSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    enum class Stage { Surfaces, Curves };
    Prompt prompt() const;
    Step run(CommandContext& ctx);
    Stage m_stage = Stage::Surfaces;
    std::vector<ObjectId> m_surfaces, m_curves;
    bool m_explode = false;
};

}  // namespace dn
