// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MergeSrf (docs/commands/merge_srf.md): pick an edge of each surface.

#include "core/Command.h"

namespace dn {

class MergeSrfCommand : public Command {
public:
    const char* name() const override { return "MergeSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    ObjectId m_first = 0;
    int m_edge = -1;
    bool m_smooth = true;
};

}  // namespace dn
