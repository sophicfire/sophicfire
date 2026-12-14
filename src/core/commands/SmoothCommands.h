// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Smooth and SoftMove (docs/commands/smooth_softmove.md).
//
// Smooth: pick curves, surfaces or meshes (or have control points selected), Enter: the settings window opens (factor,
// steps, X / Y / Z, FixBoundaries, World / CPlane), the preview following each change; OK smooths. Without a window
// (tests, scripts) the settings are command-line options and Enter smooths. Objects whose points are selected (and not
// themselves) have only those points smoothed.
//
// SoftMove: pick objects (or have control points selected), Enter; the base point; the radius (typed, or a point at that
// distance; Enter keeps the last one); the point to move to: the control points within the radius follow by a smooth
// share of the move.

#include "core/Command.h"
#include "core/Smooth.h"

namespace dn {

class SmoothCommand : public Command {
public:
    const char* name() const override { return "Smooth"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

    // The settings the next run starts from (kept while the program runs; tests reset them).
    static SmoothSettings& remembered();

private:
    enum class Stage { Select, Options, Number };
    Prompt prompt() const;
    Step begin(CommandContext& ctx);
    Step apply(CommandContext& ctx);
    std::unique_ptr<ON_Geometry> result(const CommandContext& ctx, ObjectId id) const;

    Stage m_stage = Stage::Select;
    std::string m_asking;  // the option whose number is asked for
    SmoothSettings m_settings = remembered();
    std::vector<ObjectId> m_targets;
    bool m_shown = false;  // the preview shows (the window is open, or the options are asked for)
};

class SoftMoveCommand : public Command {
public:
    const char* name() const override { return "SoftMove"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

    // The radius the next run offers (kept while the program runs; tests reset it).
    static double& rememberedRadius();

private:
    enum class Stage { Select, Base, Radius, Target };
    Prompt prompt() const;
    std::unique_ptr<ON_Geometry> result(const CommandContext& ctx, ObjectId id, const ON_3dVector& move, int* moved = nullptr) const;
    Step finish(CommandContext& ctx, const ON_3dVector& move);

    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_targets;
    ON_3dPoint m_base = ON_3dPoint::UnsetPoint;
    double m_radius = rememberedRadius();
};

}  // namespace dn
