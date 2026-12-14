// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Edge and trim repair (docs/commands/edge_trim_repair.md): ZoomNaked, ShowEdgesOff, RemoveAllNakedMicroEdges,
// RefitTrim, ReplaceEdge, EdgeTools (the Edge Tools flyout).

#include <memory>
#include <vector>

#include "core/Command.h"
#include "core/EdgeRepair.h"

namespace dn {

// ZoomNaked: the active view zoomed to each naked edge of the chosen objects in turn (Enter / Next, Previous, All,
// Current), the current one called out. The list is kept after the command, so ZoomNaked Next / Previous (the
// toolbar's buttons) go on from where it was.
class ZoomNakedCommand : public Command {
public:
    const char* name() const override { return "ZoomNaked"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step mark(CommandContext& ctx);
    Step go(CommandContext& ctx, const std::string& what);
    bool m_marked = false;
};

// ShowEdgesOff: the edges kept shown by ShowEdges (Keep=Yes) no longer shown.
class ShowEdgesOffCommand : public Command {
public:
    const char* name() const override { return "ShowEdgesOff"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

// RemoveAllNakedMicroEdges: choose polysurfaces (or have them chosen), Enter; option Tolerance (10 x the document's).
class RemoveMicroEdgesCommand : public Command {
public:
    const char* name() const override { return "RemoveAllNakedMicroEdges"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step run(CommandContext& ctx);
    double m_length = 0;  // 0: 10 x the document's tolerance
    bool m_asking = false;
};

// RefitTrim: click edges of trimmed faces; each one's trims fitted again to it. Options Tolerance, DeleteInput.
class RefitTrimCommand : public Command {
public:
    const char* name() const override { return "RefitTrim"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    double m_tol = 0;  // 0: the document's
    bool m_delete = true;
    bool m_asking = false;
};

// ReplaceEdge: click an edge, then a curve on (or near) its face: the curve, pulled onto the face, becomes the edge.
class ReplaceEdgeCommand : public Command {
public:
    const char* name() const override { return "ReplaceEdge"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    ObjectId m_object = 0;
    int m_edge = -1;
};

// EdgeTools: opens the Edge Tools flyout (the window's toolbar of edge commands) where the cursor is.
class EdgeToolsCommand : public Command {
public:
    const char* name() const override { return "EdgeTools"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

}  // namespace dn
