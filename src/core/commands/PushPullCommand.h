// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// PushPull (docs/commands/push_pull.md).

#include <optional>
#include <string>

#include "core/Command.h"
#include "core/PushPull.h"

namespace dn {

class PushPullCommand : public Command {
public:
    const char* name() const override { return "PushPull"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Face, Curve, Distance };
    Prompt prompt() const;
    Step takeCurve(CommandContext& ctx, ObjectId curve);
    Step finish(CommandContext& ctx, double distance);
    Stage m_stage = Stage::Face;
    ObjectId m_solid = 0, m_curve = 0;
    std::shared_ptr<PushPullRegion> m_region;
    ON_3dPoint m_base;
};

}  // namespace dn
