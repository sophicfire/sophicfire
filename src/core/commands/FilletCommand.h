// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Fillet between two lines, polyline end segments, or two adjacent segments of one polyline.
// See docs/commands/fillet.md.

#include <optional>

#include "core/Command.h"

namespace dn {

class FilletCommand : public Command {
public:
    // `chamfer`: Chamfer (docs/commands/chamfer_curves.md): a straight line Distance1 / Distance2 from the
    // corner instead of an arc.
    explicit FilletCommand(bool chamfer = false) : m_chamfer(chamfer) {}
    const char* name() const override { return m_chamfer ? "Chamfer" : "Fillet"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    // Before the second pick: the fillet (or chamfer) the curve under the cursor would give (docs/commands/
    // draw_partials_finish.md).
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

    // The radius used last (kept while the program runs); 1 mm at first.
    static double lastRadius();
    static void setLastRadius(double r);

private:
    struct Pick {
        ObjectId id = 0;
        ON_3dPoint at;
        int segment = 0;  // segment index for polylines
    };
    Prompt prompt() const;
    std::optional<Pick> resolve(const CommandContext& ctx, const Input& in, std::string& why) const;
    Step fillet(CommandContext& ctx, const Pick& first, const Pick& second);
    Step corner(CommandContext& ctx, const Pick& first, const Pick& second);  // same polyline
    // Arcs and free-form curves (docs/commands/fillet_chamfer_curves_2.md): two curves, or two
    // neighbouring segments of one curve.
    Step general(CommandContext& ctx, const Pick& first, const Pick& second);
    Step generalCorner(CommandContext& ctx, const Pick& first, const Pick& second);
    Step done(CommandContext& ctx, std::string msg);

    // The corner between two segments: filletLines or chamferLines; `firstIsA`: the first pick is `a`.
    struct LineFilletResult corner(const ON_Line& a, const ON_3dPoint& keepA, const ON_Line& b, const ON_3dPoint& keepB,
                               bool firstIsA, double tol) const;
    std::string tooLarge(const CommandContext& ctx, const struct LineFilletResult& r, bool firstIsA) const;

    bool m_chamfer = false;
    std::optional<Pick> m_first;
    bool m_askRadius = false;
    int m_askDistance = 0;  // Chamfer: 1 or 2 while asking for that distance
    bool m_join = false;
    bool m_trim = true;
    // Repeat (docs/commands/toolbar_variants_1.md): after each corner wait for the next pair, each corner its own
    // undo step, until Enter or Esc. Set by the button's argument or the option; not kept between runs.
    bool m_repeat = false;
    int m_made = 0;  // corners made in this run (with Repeat)
};

}  // namespace dn
