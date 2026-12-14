// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// TextObject (docs/commands/text_object.md): the letters' outlines of some text in a font, read by Qt from the fonts
// installed on the system, as closed curves in the xy plane.

#include <QString>

#include "core/TextObject.h"

struct TextSettings {
    QString text;
    QString family;
    bool bold = false, italic = false;
    double height = 10;  // of a capital letter (H), in model units
    enum class Align { Left, Center, Right } align = Align::Left;
    dn::TextOutput output = dn::TextOutput::Curves;
    double thickness = 1;
};

// Each line's baseline at y = 0, -1.6 h, -3.2 h, ...; the first line's start (Left), middle (Center) or end
// (Right) at the origin. Spaces and empty lines give nothing.
std::vector<std::shared_ptr<const ON_Curve>> textOutlines(const TextSettings& s);
