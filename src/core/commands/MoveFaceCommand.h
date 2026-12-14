// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MoveFace: faces of a planar solid moved (docs/commands/move_face.md).

#include <optional>
#include <string>
#include <vector>

#include "core/Command.h"

namespace dn {

class MoveFaceCommand : public Command {
public:
    const char* name() const override { return "MoveFace"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Faces, Base, Target, Boundary };
    Prompt prompt() const;
    Step finish(CommandContext& ctx, const ON_3dVector& move);
    Step finishToBoundary(CommandContext& ctx, ObjectId boundary);

    Stage m_stage = Stage::Faces;
    ObjectId m_object = 0;
    std::vector<int> m_faces;
    ON_3dPoint m_base = ON_3dPoint::UnsetPoint;
    bool m_free = false;
    bool m_toBoundary = false;  // "ToBoundary" (docs/commands/move_face_to_boundary.md)
};

// Shell: a planar solid hollowed, the faces picked opened (docs/commands/shell.md).
class ShellCommand : public Command {
public:
    const char* name() const override { return "Shell"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    Step finish(CommandContext& ctx);
    ObjectId m_object = 0;
    std::vector<int> m_faces;
    bool m_askThickness = false;
};

}  // namespace dn
