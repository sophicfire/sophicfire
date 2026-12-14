// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SketchPaint's colours (docs/commands/sketch_groups_paint.md, decision 3): the six of the user's DONG SKETCH tool (warm
// white, brick, ochre, grey blue, grey green, dark grey) and a few more; "Default" takes a face's own colour away (it
// shows the object's). A colour typed as #RRGGBB, or taken from a face, is added at the end.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct PaletteColor {
    std::string name;
    ON_Color color;  // ON_Color::UnsetColor for Default
};
const std::vector<PaletteColor>& sketchPalette();
// The entry named so (any case, a leading part is enough) or written #RRGGBB (added when new); -1 when neither.
int paletteIndexNamed(const std::string& text);
// The entry of a colour (added when new).
int paletteIndex(const ON_Color& c);

}  // namespace dn
