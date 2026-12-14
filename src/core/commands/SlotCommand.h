// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Slot (batch 32D, docs/commands/slot.md): an obround slot, Length long and Width wide (overall), cut into a face of a
// solid (Depth deep or right through) at each click; a point off the solids gives the slot's outline as a closed curve
// on the construction plane instead.

#include <memory>
#include <string>

#include "core/Command.h"

namespace dn {

// The slot's outline: a closed curve (two lines, two half circles) in `frame`, centred on its origin, its length
// along the frame's x turned by `angleRadians` about its z. Null unless length >= width > 0 (equal: a circle).
std::unique_ptr<ON_Curve> slotOutline(const ON_Plane& frame, double length, double width, double angleRadians);

class SlotCommand : public Command {
public:
    const char* name() const override { return "Slot"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    enum class Ask { None, Length, Width, Depth, Angle };
    Prompt prompt(const CommandContext& ctx) const;
    Step done() const;
    Step outlineAt(CommandContext& ctx, const ON_3dPoint& at);
    Ask m_ask = Ask::None;
    int m_slots = 0;   // cut into solids this run
    int m_curves = 0;  // outlines drawn on the construction plane this run
};

}  // namespace dn
