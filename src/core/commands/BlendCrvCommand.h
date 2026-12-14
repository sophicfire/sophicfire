// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// BlendCrv (docs/commands/blend_crv.md): a curve blending an end of one curve into an end of another.
// `quick`: Blend, the right-click: both ends Curvature, made as soon as the second curve is picked.

#include <memory>
#include <optional>

#include "core/Blend.h"
#include "core/Command.h"

namespace dn {

class BlendCrvCommand : public Command {
public:
    explicit BlendCrvCommand(bool quick = false);
    const char* name() const override { return m_quick ? "Blend" : "BlendCrv"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    struct End {
        ObjectId id = 0;
        bool atEnd = true;
        int edge = -1;  // with Edges: a surface's edge (its index in the object's brep); -1: a curve object
    };
    const ON_Curve* curveOf(const CommandContext& ctx, const End& e) const;
    enum class Stage { First, Second, Confirm, Bulge };
    Prompt prompt() const;
    std::unique_ptr<ON_NurbsCurve> blend(const CommandContext& ctx, std::string& why) const;
    Step make(CommandContext& ctx);

    bool m_quick = false;
    Stage m_stage = Stage::First, m_back = Stage::First;
    int m_askBulge = 0;  // 1 or 2 while asking for that bulge
    std::optional<End> m_a, m_b;
    // As last time a blend was made (kept only then, so trying options and cancelling leaves them).
    Continuity m_cont[2];
    double m_bulge[2];
    bool m_join = false;
    // Edges (docs/commands/toolbar_variants_1.md): the ends may be surface edges too. Set by the button's argument or
    // the option; not kept between runs.
    bool m_edges = false;
};

}  // namespace dn
