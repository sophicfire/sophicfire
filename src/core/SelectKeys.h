// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Selecting by user text and by control points (docs/commands/select_keys_more.md): SelKey, SelKeyValue, SelValue,
// SelControlPointRegion, Deselectconnectedpoints.

#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"

namespace dn {

// Every key = value an object carries: its attributes' (Object::userStrings) first, then its geometry's user strings.
std::vector<std::pair<ON_wString, ON_wString>> userTextOf(const Object& o);
// `text` matched by `pattern` whatever the case; * stands for any letters, ? for one. An empty pattern matches only
// empty text.
bool userTextMatches(const ON_wString& text, const std::string& pattern);

// The shown control point an input names (object, index; 0 and -1 for none): the one the window found under the click
// (Prompt::pickControlPoint), else one at the point given (an object snap's, or typed) within a small distance.
std::pair<ObjectId, int> controlPointOf(const Document& d, const Input& in, const ON_Plane& cplane,
                                        const std::optional<ON_3dPoint>& last);
// The control points joined to `start` through the points in `among` (next to each other along U or V; a closed
// direction wraps round), `start` included; empty when `start` is not in `among`. A point with no U or V (a solid's
// corner, a mesh's vertex) joins none.
std::vector<int> connectedControlPoints(const ON_Geometry& g, int start, const std::set<int>& among);
// A single surface's control points whose grid (i, j) lie between those of control points `a` and `b`, both ends
// included, sorted; empty when `g` is not a single surface.
std::vector<int> controlPointRegion(const ON_Geometry& g, int a, int b);

}  // namespace dn
