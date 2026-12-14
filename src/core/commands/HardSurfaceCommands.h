// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 34D (docs/commands/ai_freeform.md, 硬表面): the hard-surface commands (core/HardSurface.h).
//   Groove       a solid and a curve on it (selected first, or picked): a groove of Width and Depth cut along the curve,
//                across faces; Edge=None|Fillet|Chamfer|Blend with EdgeSize finishes its lips, FloorRadius its floor.
//   Recess       a flat face pressed in by Depth (a pad raised when negative) inside its border inset by Margin (or
//                inside a closed curve selected before), walls leaning by Draft degrees, Edge / EdgeSize on the rim,
//                FloorRadius on the floor.
//   FilletChain  an edge and the edges tangent to it end to end, or a face and the edges round it, rounded (or
//                chamfered, blended) in one go; Radius at the chain's start to EndRadius at its end (variable). Edges
//                and faces picked before it (select_parts) are taken too, several separate chains at once (card 37B).
// Each changes the solid in place (one undo step) and says what it measured: the groove's width and depth, the
// recess's depth and floor, the new faces' radius and how they meet their neighbours (G1 / G2).

#include <vector>

#include "core/Command.h"
#include "core/HardSurface.h"

namespace dn {

class GrooveCommand : public Command {
public:
    const char* name() const override { return "Groove"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    enum class Stage { Solid, Curve, Settings };
    Prompt prompt() const;
    Step run(CommandContext& ctx);
    Stage m_stage = Stage::Solid;
    EdgeFinish m_edge = EdgeFinish::None;  // Edge=, from the last run's (set in start)
    std::string m_pending;                 // an option named alone, its value asked next
    ObjectId m_solid = 0;
    std::vector<ObjectId> m_curves;
};

class RecessCommand : public Command {
public:
    const char* name() const override { return "Recess"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx, ObjectId id, int face);
    ObjectId m_region = 0;  // a closed curve selected before: the outline
    EdgeFinish m_edge = EdgeFinish::None;
    std::string m_pending;
};

class FilletChainCommand : public Command {
public:
    const char* name() const override { return "FilletChain"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx, ObjectId id, const std::vector<int>& edges, const std::string& what);
    EdgeFinish m_type = EdgeFinish::Fillet;
    std::string m_pending;
    // Card 37B: edges and faces picked before the command (select_parts, Ctrl+Shift): their chains, run at Enter (or at
    // once after options typed with the name).
    ObjectId m_preId = 0;
    std::vector<int> m_preEdges;
    std::string m_preWhat;
};

// MirrorFeature: the faces of a feature of a solid (a rib, a boss, and the hole through it; picked, or given with
// send_input feature=) put again at their mirror image across Plane=X|Y|Z through the solid's middle: the box round them
// (grown by Margin) cut out, mirrored into place (core/HardSurface.h mirrorRegion).
class MirrorFeatureCommand : public Command {
public:
    const char* name() const override { return "MirrorFeature"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx);
    ObjectId m_id = 0;
    std::vector<int> m_faces;
    int m_planeSel = 0;
    std::string m_pending;
};

}  // namespace dn
