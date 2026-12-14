// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// OffsetSrf (docs/commands/offset_srf.md): move surfaces along their normals; Solid thickens them.

#include <map>
#include <memory>
#include <vector>

#include "core/Command.h"

namespace dn {

class OffsetSrfCommand : public Command {
public:
    const char* name() const override { return "OffsetSrf"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Distance };
    Prompt prompt() const;
    Step take(CommandContext& ctx, const std::vector<ObjectId>& ids);
    Step make(CommandContext& ctx, double distance);
    // The results for one surface at this distance (two surfaces for BothSides without Solid).
    std::vector<std::unique_ptr<ON_Brep>> results(const ON_Brep& b, double distance, double tol, std::string& why) const;

    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_surfaces;
    bool m_flip = false, m_bothSides = false, m_deleteInput = false;
    // The preview's offsets, worked out once per setting (fitting a free-form offset takes a moment).
    mutable std::string m_previewKey;
    mutable std::vector<PreviewPolyline> m_previewShapes;
};

}  // namespace dn
