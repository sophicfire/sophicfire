// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Slab (docs/commands/slab.md).

#include <string>

#include "core/Command.h"

namespace dn {

class SlabCommand : public Command {
public:
    const char* name() const override { return "Slab"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Thickness, Height };
    Prompt prompt(const CommandContext& ctx) const;
    Step take(CommandContext& ctx, ObjectId id);
    double signedThickness(const CommandContext& ctx, const ON_3dPoint& p) const;  // from a point: side and distance
    Step finish(CommandContext& ctx, double height);
    Stage m_stage = Stage::Select;
    ObjectId m_curve = 0;
    bool m_bothSides = false;
    double m_thickness = 0;  // signed: positive to the curve's left
    ON_3dPoint m_base;
};

}  // namespace dn
