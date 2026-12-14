// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// InsertControlPoint, RemoveControlPoint, InsertEditPoint and InsertKink (docs/commands/control_point_edit.md):
// pick a curve (or, for InsertControlPoint, a surface), then click places one after another; Enter keeps them all.

#include <vector>

#include "core/Command.h"

namespace dn {

class ControlPointEditCommand : public Command {
public:
    enum class Kind { InsertControlPoint, RemoveControlPoint, InsertEditPoint, InsertKink };
    explicit ControlPointEditCommand(Kind kind);
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    std::vector<PreviewPolyline> snapTargets() const override { return m_polygons; }

private:
    Prompt prompt() const;
    Step take(CommandContext& ctx, ObjectId id);
    Step click(CommandContext& ctx, const ON_3dPoint& at);
    void refresh(const CommandContext& ctx);
    Step end(CommandContext& ctx, bool keep);

    Kind m_kind;
    ObjectId m_object = 0;
    bool m_isCurve = false, m_changed = false, m_pointsWereOn = false;
    int m_direction;  // surfaces: 0 U, 1 V, 2 both
    int m_done = 0;   // places changed in this run
    std::vector<PreviewPolyline> m_polygons;  // the control polygon (net) of the object, for snaps
};

}  // namespace dn
