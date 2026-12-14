// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Point and Points (docs/commands/point.md): point objects at the picked locations.

#include <vector>

#include "core/Command.h"

namespace dn {

// Point: one point object.
class PointCommand : public Command {
public:
    const char* name() const override { return "Point"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
};

// Points: one point object per pick until Enter (or Esc); Undo takes back the last one.
class MultiPointCommand : public Command {
public:
    const char* name() const override { return "Points"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    std::vector<ObjectId> m_added;
};

}  // namespace dn
