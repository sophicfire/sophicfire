// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Curvature, Radius, Diameter (docs/commands/point_curvature.md): how much a curve or surface bends at a point,
// shown under the cursor and written out for each click, until Enter.

#include "core/Command.h"

namespace dn {

class RadiusCommand : public Command {
public:
    explicit RadiusCommand(bool diameter) : m_diameter(diameter) {}
    const char* name() const override { return m_diameter ? "Diameter" : "Radius"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    bool m_diameter;
};

class CurvatureCommand : public Command {
public:
    const char* name() const override { return "Curvature"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
};

}  // namespace dn
