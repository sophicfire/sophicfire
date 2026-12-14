// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// DeleteFaces, UnjoinEdge, MergeCoplanarFace, SplitFace (docs/commands/face_edge_edit.md).

#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

class FaceEditCommand : public Command {
public:
    enum class Kind { DeleteFaces, UnjoinEdge, MergeTwo, SplitFace };
    explicit FaceEditCommand(Kind kind) : m_kind(kind) {}
    const char* name() const override;
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step apply(CommandContext& ctx);
    Kind m_kind;
    ObjectId m_object = 0;
    std::vector<int> m_parts;  // faces or edges picked
    std::vector<ON_3dPoint> m_points;
};

}  // namespace dn
