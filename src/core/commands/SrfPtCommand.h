// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SrfPt (docs/commands/srf_pt.md): a surface from 3 or 4 corner points.

#include <memory>
#include <vector>

#include "core/Command.h"

namespace dn {

// The surface through corners a, b, c, d (in that order round it): straight edges, bilinear inside.
// With three corners (d unset) the last side shrinks to a point: a triangle.
std::unique_ptr<ON_Brep> cornerSurface(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c,
                                       const ON_3dPoint& d = ON_3dPoint::UnsetPoint);

class SrfPtCommand : public Command {
public:
    const char* name() const override { return "SrfPt"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    std::vector<PreviewPolyline> snapTargets() const override { return {m_points}; }

private:
    Prompt prompt() const;
    Step make(CommandContext& ctx);
    std::vector<ON_3dPoint> m_points;
};

}  // namespace dn
