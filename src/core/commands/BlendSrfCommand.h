// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// BlendSrf (docs/commands/blend_srf.md): a surface between two open edges.

#include <memory>
#include <vector>

#include "core/BlendSrf.h"
#include "core/Command.h"

namespace dn {

class BlendSrfCommand : public Command {
public:
    BlendSrfCommand();
    const char* name() const override { return "BlendSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { First, Second, Confirm, Bulge };
    Prompt prompt() const;
    std::string refresh(const CommandContext& ctx);  // the blend for the current options; why not
    Step make(CommandContext& ctx);

    Stage m_stage = Stage::First, m_back = Stage::First;
    int m_askBulge = 0;
    ObjectId m_object[2] = {0, 0};
    int m_edge[2] = {-1, -1};
    Continuity m_cont[2];
    double m_bulge[2];
    std::unique_ptr<ON_Brep> m_result;
    std::vector<std::vector<ON_3dPoint>> m_wire;
};

}  // namespace dn
