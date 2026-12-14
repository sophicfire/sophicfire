// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// WireCut (docs/commands/wire_cut.md).

#include <memory>
#include <vector>

#include "core/Command.h"
#include "core/WireCut.h"

namespace dn {

class WireCutCommand : public Command {
public:
    const char* name() const override { return "WireCut"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Curve, Solids, Depth1, Dir1, Dir2, Depth2, Side };
    Prompt prompt(const CommandContext& ctx) const;
    Step takeCurve(CommandContext& ctx, ObjectId id);
    bool setUp(CommandContext& ctx, std::string& why);  // m_setup from the curve, solids and direction
    Step depthsGiven(CommandContext& ctx, double from, double to);
    Step finish(CommandContext& ctx, const ON_Curve& region);
    std::optional<double> depthOf(const CommandContext& ctx, const Input& in) const;
    void unselect(CommandContext& ctx);
    Stage m_stage = Stage::Curve;
    ObjectId m_curve = 0;
    std::vector<ObjectId> m_solids;
    ON_3dVector m_dir = ON_3dVector::ZeroVector;  // zero: square to the curve's plane
    ON_3dPoint m_dirStart;
    bool m_bothSides = false, m_keepAll = false;
    double m_from = 0, m_to = 0;
    std::shared_ptr<WireCutSetup> m_setup;
};

}  // namespace dn
