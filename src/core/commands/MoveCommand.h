// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Move and Copy: translate the selected objects from a base point to a target point.
// Copy leaves the originals and may repeat. See docs/commands/move_copy.md.

#include "core/Command.h"

namespace dn {

class MoveCommand : public Command {
public:
    explicit MoveCommand(bool copy) : m_copy(copy) {}
    const char* name() const override { return m_copy ? "Copy" : "Move"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, From, To };
    Prompt prompt() const;
    bool toggleOption(const std::string& typed);
    // Displacement from the base point to `to`, after the length lock and Vertical; nullopt if zero.
    std::optional<ON_3dVector> displacement(const CommandContext& ctx, const ON_3dPoint& to) const;
    void apply(CommandContext& ctx, const ON_3dVector& d);
    Step finish(CommandContext& ctx);
    // Card CMDFIX2 (7): after a copy, whether Copy asks for another target (Multiple), or ends.
    Step afterCopy(CommandContext& ctx);
    bool multiple(const CommandContext& ctx) const;

    bool m_copy;
    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_objects;  // what is moved or copied
    bool m_failed = false;            // control points could not be applied to a trimmed surface
    std::vector<ObjectId> m_copies;   // copies made so far (Copy)
    bool m_reference = false;
    // Card CMDFIX2 (7): Multiple=Yes asks for more targets after a copy (until Enter), No ends after one. Not set: Yes
    // when the targets are clicked or typed one by one, No when the target is the last word of a typed line
    // ("Copy 0,0,0 10,0,0" makes one copy and ends; "Copy 0,0,0 10,0,0 20,0,0 Enter" two).
    std::optional<bool> m_multiple;         // card 62B: Copy Reference=Yes, reference copies (share the base and the layers)
    ON_3dPoint m_from = ON_3dPoint::UnsetPoint;
    std::optional<double> m_length;
    bool m_vertical = false;
    // Move Normal (batch 19, docs/commands/move_copy.md 第 14 节): the base point is picked on a surface and the move
    // runs along the surface's normal there (the side it shows); `m_normal` holds that direction once picked.
    bool m_alongNormal = false;
    std::optional<ON_3dVector> m_normal;
};

}  // namespace dn
