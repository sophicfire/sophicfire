// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// PointCloud, ReducePointCloud (docs/commands/point_cloud.md); SelPtCloud is a SelectByKindCommand.

#include "core/Command.h"

namespace dn {

class PointCloudCommand : public Command {
public:
    const char* name() const override { return "PointCloud"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    // Add, Remove (docs/commands/toolbar_variants_1.md): points put into, or taken out of, one cloud picked first.
    enum class Mode { Make, Add, Remove };
    Prompt prompt() const;
    Step run(CommandContext& ctx);
    Step switchTo(CommandContext& ctx, Mode m);
    Step takeCloud(CommandContext& ctx);  // the one cloud selected becomes the one to change
    Step add(CommandContext& ctx);
    Step remove(CommandContext& ctx);
    void pointsBack(CommandContext& ctx);  // the cloud's points off again if this run turned them on
    bool m_explode = false;
    Mode m_mode = Mode::Make;
    ObjectId m_cloud = 0;  // Add, Remove: the cloud, once picked
    bool m_deleteInput = true;
    bool m_turnedOn = false;
};

class ReducePointCloudCommand : public Command {
public:
    const char* name() const override { return "ReducePointCloud"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    enum class Ask { None, Keep, Spacing };
    Prompt prompt() const;
    Step run(CommandContext& ctx);
    Ask m_ask = Ask::None;
    double m_keep = 50;    // percent
    double m_spacing = 0;  // above 0: by spacing instead
};

}  // namespace dn
