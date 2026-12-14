// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Offset: a planar curve offset to the side clicked, by a distance or through a point. See
// docs/commands/offset.md.

#include "core/Command.h"
#include "core/Offset.h"

namespace dn {

class OffsetCommand : public Command {
public:
    const char* name() const override { return "Offset"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Side, Distance };
    Prompt prompt() const;
    Step take(CommandContext& ctx, const std::vector<ObjectId>& ids);
    // The offsets for a point on the side wanted (empty with `why` set when there are none).
    std::vector<std::unique_ptr<ON_Curve>> offsetsFor(const CommandContext& ctx, const ON_3dPoint& p, std::string& why) const;
    Step make(CommandContext& ctx, const ON_3dPoint& p);
    // Card 58F: the sides the curve `i` is offset to for a point p (the first curve's side; the others alike: a closed
    // one inside or outside as the first, an open one to p's side of it).
    std::vector<double> signsFor(const CommandContext& ctx, size_t i, const ON_3dPoint& p) const;

    Stage m_stage = Stage::Select;
    ObjectId m_curve = 0;  // the first curve: the side and a through point are measured from it
    ON_Plane m_plane;
    // Card 58F: every curve selected (the first is m_curve), each with its plane; all are offset at once.
    std::vector<ObjectId> m_curves;
    std::vector<ON_Plane> m_planes;
    bool m_through = false, m_bothSides = false;
    OffsetCorner m_corner = OffsetCorner::Sharp;
    mutable std::vector<std::vector<double>> m_distances;  // each curve's signed distances of the last offsets (history)
};

}  // namespace dn
