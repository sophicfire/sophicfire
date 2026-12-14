// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MakeUniform, MakePeriodic, MakeNonPeriodic (docs/commands/curve_structure.md): pick curves and surfaces; each is changed
// in place and the command line says how far the shape moved. MakePeriodic asks for Direction (surfaces) and Smooth.

#include "core/Command.h"

namespace dn {

class CurveStructureCommand : public Command {
public:
    enum class Kind { Uniform, Periodic, NonPeriodic };
    explicit CurveStructureCommand(Kind kind);
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

    // MakePeriodic's options the next run starts from (0 U, 1 V, 2 Both; saved when a run finishes; tests reset them).
    static int& rememberedDirection();
    static bool& rememberedSmooth();

private:
    Prompt selectPrompt() const;
    Prompt optionsPrompt(const CommandContext& ctx) const;
    Step picked(CommandContext& ctx);
    Step run(CommandContext& ctx);

    Kind m_kind;
    bool m_asking = false;  // MakePeriodic: showing its options
    int m_direction;
    bool m_smooth;
};

}  // namespace dn
