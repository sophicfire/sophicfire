// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Contour and Section (docs/commands/contour.md).

#include <vector>

#include "core/Command.h"

namespace dn {

class ContourCommand : public Command {
public:
    const char* name() const override { return "Contour"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Start, End, Spacing };
    Prompt prompt() const;
    Step make(CommandContext& ctx, double spacing);

    Stage m_stage = Stage::Select;
    std::vector<ObjectId> m_objects;
    ON_3dPoint m_start = ON_3dPoint::UnsetPoint, m_end = ON_3dPoint::UnsetPoint;
};

class SectionCommand : public Command {
public:
    const char* name() const override { return "Section"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    std::vector<ObjectId> m_objects;
    bool m_selecting = true;
    ON_3dPoint m_start = ON_3dPoint::UnsetPoint;
    std::vector<ObjectId> m_made;
};

// Adds what `plane` cuts out of `objects` (curves, and points where curves cross it), as one group.
std::vector<ObjectId> addPlaneCut(Document& doc, const std::vector<ObjectId>& objects, const ON_Plane& plane);

}  // namespace dn
