// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// An object's own display mode (docs/commands/display_modes_more.md, SetObjectDisplayMode): the object is drawn in that
// mode in every viewport, whatever the viewport's mode. Kept by name ("Wireframe", "X-Ray" ...), as the viewports call
// the modes; empty means the viewport's own mode (UseViewport). In a 3dm file it is the object attributes' display mode
// reference (a display material reference for all viewports whose id is the standard mode's id), which Rhino reads.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// The modes an object can take, in menu order.
const std::vector<std::string>& objectDisplayModeNames();
// The mode a typed name means (any case; "XRay", "x_ray" too), as objectDisplayModeNames spells it; empty when none
// ("UseViewport" or an unknown name).
std::string objectDisplayModeNamed(const std::string& typed);
// The standard id a 3dm file keeps for a mode (Sketch, DNURBS's own, has an id of its own); nil for none.
ON_UUID displayModeFileId(const std::string& name);
// The mode a file's id means; empty when it is not one of these.
std::string displayModeFromFileId(const ON_UUID& id);

// Card CMDFIX2 (12): the face colour the Rendered (and Balloon) mode draws an object with, from its own colour
// (`objectColor`, UnsetColor: by layer) and its layer's (`layerColor`). Only a black by-layer colour (the default
// layer's, nobody chose it) becomes a plain light material, so the model is not a black shape; a colour given to the
// object, or a dark layer colour other than black, is drawn as it is (30,30,32 came out light grey before).
ON_Color renderedFaceColor(const ON_Color& objectColor, const ON_Color& layerColor);

}  // namespace dn
