// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FilletSrf (docs/commands/fillet_srf.md): a fillet between two surfaces, picked on the halves to keep.

#include "core/Command.h"

namespace dn {

class FilletSrfCommand : public Command {
public:
    // `chamfer`: ChamferSrf (docs/commands/chamfer.md), a flat face cut Distance from where they meet.
    explicit FilletSrfCommand(bool chamfer = false) : m_chamfer(chamfer) {}
    const char* name() const override { return m_chamfer ? "ChamferSrf" : "FilletSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { First, Second, Radius };
    Prompt prompt() const;
    Step make(CommandContext& ctx, ObjectId second, const ON_3dPoint& at);

    double& size() const;  // the radius, or the chamfer's distance (each kept on its own)
    const char* sizeName() const { return m_chamfer ? "Distance" : "Radius"; }

    bool m_chamfer = false;
    Stage m_stage = Stage::First, m_back = Stage::First;
    ObjectId m_first = 0;
    ON_3dPoint m_firstAt;
    bool m_extend = true, m_trim = true;  // each run starts from Yes
};

}  // namespace dn
