// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ShrinkTrimmedSrf / ShrinkTrimmedSrfToEdge (docs/commands/shrink_trimmed_srf.md): select surfaces, Enter.

#include "core/Command.h"

namespace dn {

class ShrinkSrfCommand : public Command {
public:
    explicit ShrinkSrfCommand(bool toEdge) : m_toEdge(toEdge) {}
    const char* name() const override { return m_toEdge ? "ShrinkTrimmedSrfToEdge" : "ShrinkTrimmedSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step run(CommandContext& ctx);
    bool m_toEdge = false;
};

}  // namespace dn
