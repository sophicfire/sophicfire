// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SoftEditCrv (docs/commands/soft_edit_crv.md): pick a point on a curve, then where it goes.

#include <optional>

#include "core/Command.h"

namespace dn {

class SoftEditCrvCommand : public Command {
public:
    const char* name() const override { return "SoftEditCrv"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Curve, Target, Length };
    Prompt prompt() const;
    double length(const CommandContext& ctx) const;

    Stage m_stage = Stage::Curve;
    ObjectId m_curve = 0;
    ON_3dPoint m_from = ON_3dPoint::UnsetPoint;
    std::optional<double> m_length;  // set by typing (else the remembered one, else a quarter of the curve)
    double m_shownLength = 0;
    bool m_fixEnds = false, m_copy = false;
};

// SoftEditSrf (docs/commands/soft_edit_srf.md): pick a point on a surface, then where it goes (or a distance along the
// normal there).
class SoftEditSrfCommand : public Command {
public:
    const char* name() const override { return "SoftEditSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Surface, Target, Length };
    Prompt prompt() const;
    double length(const CommandContext& ctx) const;
    Step finish(CommandContext& ctx, const ON_3dVector& move);

    Stage m_stage = Stage::Surface;
    ObjectId m_object = 0;
    ON_3dPoint m_from = ON_3dPoint::UnsetPoint;
    std::optional<double> m_length;
    double m_shownLength = 0;
    bool m_fixEdges = false, m_copy = false;
};

}  // namespace dn
