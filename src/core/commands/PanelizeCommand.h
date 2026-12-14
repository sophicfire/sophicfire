// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Panelize (batch 34B, docs/commands/ai_freeform.md): the selected surfaces (each face of a polysurface) divided into
// building panels: curved quads, flat quads (planar-quad approximation) or flat triangles, a joint left between them.
// The panels are grouped; the message gives their count, side and area range, warp, cut sizes and how many types
// (core/SurfacePanels.h). The surfaces are kept unless DeleteInput=Yes.

#include <vector>

#include "core/Command.h"
#include "core/SurfacePanels.h"

namespace dn {

class PanelizeCommand : public Command {
public:
    const char* name() const override { return "Panelize"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Settings, Value };
    enum class Field { UCount, VCount, Size, MinSize, MaxSize, Gap, TypeTolerance };
    Prompt prompt() const;
    Step take(CommandContext& ctx);
    Step finish(CommandContext& ctx);
    double& field(Field f);

    Stage m_stage = Stage::Select;
    Field m_field = Field::Size;
    std::vector<ObjectId> m_ids;
    PanelizeOptions m_o;
    double m_uCount = 0, m_vCount = 0;  // as typed (0: from the sizes)
    bool m_deleteInput = false;
};

}  // namespace dn
