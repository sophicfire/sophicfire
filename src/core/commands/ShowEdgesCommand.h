// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ShowEdges (docs/commands/show_edges.md).

#include <optional>

#include "core/Command.h"
#include "core/ShowEdges.h"

namespace dn {

class ShowEdgesCommand : public Command {
public:
    const char* name() const override { return "ShowEdges"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Kind { Naked, NonManifold, All };
    Prompt prompt() const;
    Step show(CommandContext& ctx);
    bool option(const std::string& word);  // "Keep=Yes", "EdgeType=All"
    std::string summary(const Document& doc) const;
    Kind m_kind = Kind::Naked;
    std::optional<EdgeReport> m_report;  // set once the objects are chosen
    int m_objects = 0;
    int m_zoom = -1;  // the group Zoom went to last
    std::vector<ObjectId> m_ids;  // the objects shown
    bool m_keep = false;  // Keep: stay shown after Enter (remembered when the command finishes)
};

// The edges kept shown after ShowEdges with Keep=Yes (until ShowEdgesOff), as the viewports draw them; worked out again
// only when an object's geometry or kind changes (docs/commands/edge_trim_repair.md).
std::vector<PreviewMarks> keptEdgeMarks(const Document& doc);

}  // namespace dn
