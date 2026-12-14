// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Sweep1: profiles carried along one rail. See docs/commands/sweep1.md.

#include <memory>

#include "core/Command.h"
#include "core/Sweep.h"

namespace dn {

class Sweep1Command : public Command {
public:
    const char* name() const override { return "Sweep1"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    // Surface (batch 19): AlignWithSurface's surface is picked.
    enum class Stage { Rail, Profiles, Options, Surface };
    Prompt prompt() const;
    Step takeProfiles(CommandContext& ctx);
    Step options(CommandContext& ctx, std::string msg = {});
    Step make(CommandContext& ctx);
    bool railClosed(const CommandContext& ctx) const;

    Stage m_stage = Stage::Rail;
    ObjectId m_rail = 0;
    ObjectId m_kept = 0;  // card 37B: a curve the last command left selected, kept for the cross-sections while the rail is asked for
    std::vector<ObjectId> m_profiles;
    SweepFrame m_frame = SweepFrame::Freeform;
    bool m_closed = false;
    std::shared_ptr<const ON_Brep> m_result;
    // Batch 19 (docs/commands/sweep1.md 第 11 节): Roadlike's axis (0 Top: construction plane z, 1 Front: its y, 2 Right:
    // its x); AlignWithSurface's surface; ShapeBlending=Local; the sections simplified (0 none, 1 Rebuild, 2 Refit) and
    // the number asked for next; point objects the sweep starts / ends at.
    int m_roadAxis = 0;
    ObjectId m_surface = 0;
    bool m_localBlend = false;
    int m_simplify = 0;
    int m_rebuildPoints = 10;
    double m_refitTolerance = 0.01;
    int m_asking = 0;  // 1: rebuild points, 2: refit tolerance
    ObjectId m_startPoint = 0, m_endPoint = 0;
    ON_3dVector up(const CommandContext& ctx) const;
};

}  // namespace dn
