// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// TextObject (docs/commands/text_object.md): text as curves, flat surfaces or solids. The letters' outlines come
// from the window (fonts are read there); this part makes the geometry from them.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class TextOutput { Curves, Surfaces, Solids };

// What the text window gives: the letters' closed outlines in the xy plane (x along the line, y up, the point the
// text is placed by at the origin), and what to make of them.
struct TextRequest {
    std::vector<std::shared_ptr<const ON_Curve>> loops;
    TextOutput output = TextOutput::Curves;
    double thickness = 1;  // Solids: along +z
};

// Card 39M2c: the window's settings given as options instead (TextObject Text="ABC" Height=5 Output=Solids ...), for
// an AI client or a script, which cannot answer a window. Unset ones keep the window's last settings.
struct TextGiven {
    std::string text;
    std::string font;  // a family installed on the system; empty: the last one used
    std::optional<bool> bold, italic;
    std::optional<double> height, thickness;
    std::optional<int> align;  // 0 left, 1 center, 2 right
    std::optional<TextOutput> output;
};

// The geometry, still in the xy plane. `why` says what went wrong when some outline could not be used.
std::vector<std::unique_ptr<ON_Geometry>> textGeometry(const TextRequest& r, double tol, std::string& why);

}  // namespace dn
