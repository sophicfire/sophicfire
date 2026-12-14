// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// TextObject: text as curves, flat surfaces or solids, placed with a click. See docs/commands/text_object.md.

#include <optional>
#include <string>

#include "core/Command.h"
#include "core/TextObject.h"

namespace dn {

class TextObjectCommand : public Command {
public:
    const char* name() const override { return "TextObject"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;

private:
    Prompt prompt() const;
    ON_Xform placeAt(const ON_Plane& cplane, const ON_3dPoint& p) const;
    // Card 39M2c: the typed form (options instead of the window): one Name=Value or the text itself. Empty: not one.
    std::optional<Step> typedSetting(CommandContext& ctx, const std::string& typed);
    std::string remake(CommandContext& ctx);  // m_text from m_given; why not, or empty

    std::optional<TextRequest> m_text;
    bool m_typed = false;  // card 39M2c: settings given as options, not in the window
    TextGiven m_given;
};

}  // namespace dn
