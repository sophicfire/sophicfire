// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FoldFace (docs/commands/fold_face.md).

#include <vector>

#include "core/Command.h"

namespace dn {

class FoldFaceCommand : public Command {
public:
    const char* name() const override { return "FoldFace"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Face, Start, End, Side, Angle };
    Prompt prompt() const;
    Step finish(CommandContext& ctx, double degrees);
    Stage m_stage = Stage::Face;
    ObjectId m_object = 0;
    int m_face = -1;
    ON_3dPoint m_a, m_z, m_side;
    bool m_bothSides = false;
    // The user, 2026-12-03 ("FoldFace能不能也加个操作轴"): at the angle, an arrow standing on the side that folds, square
    // to the face; dragged up or down, the side follows it (the angle shown), released, it is folded.
    ON_3dPoint m_handleBase = ON_3dPoint::UnsetPoint;
    ON_3dVector m_handleDir = ON_3dVector::ZeroVector;
    double m_handleLength = 1, m_grabAlong = 0, m_dragged = 0;
    bool m_dragging = false;
    void makeHandle(const CommandContext& ctx);
    double draggedDegrees(const CommandContext& ctx) const;
};

}  // namespace dn
