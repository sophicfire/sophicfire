// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Clash (docs/commands/clash.md): one group of objects (and a second, or within the first), the pairs that pass into,
// touch or come near each other listed and marked, until Enter.

#include <vector>

#include "core/Clash.h"
#include "core/Command.h"

namespace dn {

class ClashCommand : public Command {
public:
    const char* name() const override { return "Clash"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { First, Second, Shown, Distance };
    Prompt prompt() const;
    Step check(CommandContext& ctx);
    Stage m_stage = Stage::First, m_before = Stage::First;
    std::vector<ObjectId> m_first, m_second, m_ids;  // m_ids: the objects measured, as indexed in the results
    std::vector<ClashResult> m_found;
    double m_distance = 0;
    int m_zoom = -1;
};

}  // namespace dn
