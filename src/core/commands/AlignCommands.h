// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Align and Distribute (docs/commands/align.md).

#include <optional>
#include <vector>

#include "core/Align.h"
#include "core/Command.h"

namespace dn {

class AlignCommand : public Command {
public:
    const char* name() const override { return "Align"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Mode, Target };
    Prompt prompt() const;
    Step next(CommandContext& ctx);
    Step make(CommandContext& ctx, const std::optional<ON_3dPoint>& to);

    Stage m_stage = Stage::Select;
    std::optional<AlignMode> m_mode;
    std::vector<std::vector<ObjectId>> m_units;
};

class DistributeCommand : public Command {
public:
    const char* name() const override { return "Distribute"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step make(CommandContext& ctx, bool alongX);

    bool m_selecting = true;
    bool m_gaps = false;
    std::vector<std::vector<ObjectId>> m_units;
};

}  // namespace dn
