// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtractIsocurve, ExtractWireframe (docs/commands/extract_isocurve_wireframe.md).

#include <vector>

#include "core/Command.h"
#include "core/SplitIso.h"

namespace dn {

// ExtractIsocurve: click points on any surface or face; each gives the parameter line(s) through it (U, V or both), the
// parts inside the face. Enter or Esc ends, keeping what was made.
class ExtractIsocurveCommand : public Command {
public:
    const char* name() const override { return "ExtractIsocurve"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Direction { U, V, Both };
    Prompt prompt() const;
    // The lines through a point of a face.
    std::vector<IsoLine> linesAt(const ON_BrepFace& f, const ON_3dPoint& p) const;
    Step finish(CommandContext& ctx);
    Direction m_dir = Direction::U;
    std::vector<ObjectId> m_made;
};

// ExtractWireframe: the chosen objects' edges and structure lines (as drawn) as curves.
class ExtractWireframeCommand : public Command {
public:
    const char* name() const override { return "ExtractWireframe"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Step make(CommandContext& ctx);
};

}  // namespace dn
