// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Loft: a surface through section curves. See docs/commands/loft.md.

#include <memory>

#include "core/Command.h"
#include "core/Loft.h"

namespace dn {

class LoftCommand : public Command {
public:
    const char* name() const override { return "Loft"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Options };
    Prompt prompt() const;
    Step takeCurves(CommandContext& ctx, bool chosenBefore);
    Step options(CommandContext& ctx, std::string msg = {});
    Step make(CommandContext& ctx);

    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_curves;  // in loft order
    LoftStyle m_style = LoftStyle::Normal;
    bool m_closed = false;
    std::shared_ptr<const ON_Brep> m_result;  // for the current options (shown as the preview)
    double m_refitDeviation = 0;              // batch 34B: LoftResult::refitDeviation of m_result
    // Seams and directions (the user, 2026-11-16): clicked seam points, turned sections, Seam=Natural, and where each
    // section's seam is and which way it runs as matched (shown in the preview).
    SeamControl m_seams;
    bool m_flipping = false;  // FlipDirection: the next clicked curve turns round
    std::vector<std::pair<ON_3dPoint, ON_3dVector>> m_seamMarks;
    // Batch 19 (docs/commands/loft.md 第 11 节): point objects the loft starts / ends at (0: none); the sections simplified
    // first (Rebuild with a point count, or Refit within a tolerance); `m_asking`: the next number typed sets one.
    ObjectId m_startPoint = 0, m_endPoint = 0;
    // Card 59E-1: Auto (the default) brings smooth sections to one structure first (core/Loft.h, oneStructure); None
    // lofts them as drawn. The numbers are the history's (0 None, 1 Rebuild, 2 Refit, 3 Auto).
    enum class Simplify { None, Rebuild, Refit, Auto };
    Simplify m_simplify = Simplify::Auto;
    int m_autoPoints = 0;        // Auto: the control points each section was rebuilt with (0: kept as drawn)
    double m_autoDeviation = 0;  // and how far from them at most
    double m_autoLimit = 0;      // the limit it was rebuilt within
    bool m_autoJoined = false;   // matched piece to piece, exactly (chains of as many pieces each)
    int m_rebuildPoints = 10;
    double m_refitTolerance = 0.01;
    enum class Asking { None, RebuildPoints, RefitTolerance };
    Asking m_asking = Asking::None;
    LoftEnds ends(const CommandContext& ctx) const;
};

}  // namespace dn
