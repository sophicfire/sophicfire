// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Divide (docs/commands/divide.md): point objects at equal lengths along curves; with "Segments" (the
// button's right click) the curves are cut there instead.

#include <vector>

#include "core/Command.h"
#include "core/Divide.h"

namespace dn {

class DivideCommand : public Command {
public:
    const char* name() const override { return "Divide"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Stage { Select, Value };
    Prompt prompt() const;
    Step cont(std::string msg = {}) const;
    bool option(const std::string& typed);
    std::vector<const ON_Curve*> curves(const CommandContext& ctx) const;
    // Divides with `spec`; nullopt-like empty message on success, the reason on failure.
    Step make(CommandContext& ctx, const DivideSpec& spec);

    Stage m_stage = Stage::Select;
    bool m_segments = false;  // cut the curves instead of placing points
    std::vector<ObjectId> m_curves;
    DivideSpec m_spec;
};

}  // namespace dn
