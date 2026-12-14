// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// OrientOnCrv (docs/commands/orient_on_crv.md).

#include <vector>

#include "core/Command.h"

namespace dn {

class OrientOnCrvCommand : public Command {
public:
    const char* name() const override { return "OrientOnCrv"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Base, Place, Angle };
    Prompt prompt() const;
    Step take(CommandContext& ctx);
    // The move onto `object`'s edge `edge` (-1: the curve object itself) at p (Nan when not possible: an object being
    // placed, or no direction there).
    ON_Xform moveTo(const CommandContext& ctx, ObjectId object, int edge, const ON_3dPoint& p) const;
    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_objects;
    std::vector<ObjectId> m_copies;
    ON_3dPoint m_base;
    ON_Plane m_from;
    bool m_copy = true, m_perpendicular = false, m_flip = false;
    double m_angle = 0;
};

}  // namespace dn
