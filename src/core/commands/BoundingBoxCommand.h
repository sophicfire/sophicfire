// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// BoundingBox (docs/commands/bounding_box.md): a box (a rectangle when flat, a line along a line) holding the
// objects, along the world or the construction plane; one for all of them or one each.

#include "core/Command.h"

namespace dn {

class BoundingBoxCommand : public Command {
public:
    const char* name() const override { return "BoundingBox"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;

private:
    Prompt prompt() const;
    Step make(CommandContext& ctx);
    bool m_rightButton = false;  // started as "CPlane orientation": its own remembered settings
    bool m_cplane = false, m_each = false, m_curves = false;
};

}  // namespace dn
