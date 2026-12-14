// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MatchCrvDir and CrvSeam (docs/commands/crv_seam_dir.md).

#include <map>
#include <memory>
#include <vector>

#include "core/Command.h"

namespace dn {

class MatchCrvDirCommand : public Command {
public:
    const char* name() const override { return "MatchCrvDir"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    std::vector<ObjectId> m_curves;
    ObjectId m_ref = 0;      // once picked: the result is shown until Enter
    bool m_selecting = true;
    int m_reversed = 0;
};

class CrvSeamCommand : public Command {
public:
    const char* name() const override { return "CrvSeam"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step take(CommandContext& ctx);
    std::vector<ObjectId> m_curves;                         // in the order chosen
    std::map<ObjectId, std::shared_ptr<ON_Curve>> m_work;  // each as it would be
    bool m_selecting = true, m_flipNext = false;
};

}  // namespace dn
