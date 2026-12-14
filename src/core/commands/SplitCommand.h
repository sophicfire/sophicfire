// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Split: cut curves, surfaces and polysurfaces into pieces where cutting curves, surfaces or points
// meet them, or curves at picked points. See docs/commands/split.md and split_trim_surfaces.md.

#include "core/Command.h"
#include "core/SplitIso.h"

namespace dn {

class SplitCommand : public Command {
public:
    const char* name() const override { return "Split"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Curves, Cutters, Points, IsoFace, IsoPoints };  // Curves: the objects to split
    Prompt prompt() const;
    Step takeCurves(CommandContext& ctx, const std::vector<ObjectId>& ids);
    // Splits each target at its cut positions (from cutters, or from the picked points).
    Step split(CommandContext& ctx, const std::vector<ObjectId>& cutters);
    // Isocurve: the lines through a point of the chosen face, in the current direction(s).
    std::vector<IsoLine> linesAt(const CommandContext& ctx, const ON_3dPoint& p) const;
    Step splitIso(CommandContext& ctx);

    Stage m_stage = Stage::Curves;
    std::vector<ObjectId> m_targets;
    std::vector<ON_3dPoint> m_points;
    ObjectId m_isoObject = 0;               // Isocurve: the surface and its face
    int m_isoFace = -1;
    std::vector<std::vector<IsoLine>> m_iso;  // per click, the lines it gave
};

}  // namespace dn
