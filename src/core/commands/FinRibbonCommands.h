// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Fin and Ribbon (docs/commands/fin_ribbon.md).

#include "core/Command.h"
#include "core/Offset.h"

namespace dn {

class FinCommand : public Command {
public:
    const char* name() const override { return "Fin"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Curve, Surface, Distance };
    Prompt prompt() const;
    const ON_Curve* curve(const CommandContext& ctx) const;
    Step make(CommandContext& ctx, double d);

    Stage m_stage = Stage::Curve;
    ObjectId m_curveObject = 0, m_srfObject = 0;
    int m_edge = -1, m_face = -1;  // the curve is edge m_edge of m_curveObject when >= 0
    bool m_bothSides = false, m_flip = false;
};

class RibbonCommand : public Command {
public:
    const char* name() const override { return "Ribbon"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Curve, Side, Distance };
    Prompt prompt() const;
    Stage m_stage = Stage::Curve;
    ObjectId m_curve = 0;
    ON_Plane m_plane;
    OffsetCorner m_corner = OffsetCorner::Sharp;
};

}  // namespace dn
