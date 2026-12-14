// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Linetypes (docs/commands/linetypes.md): the standard ones, and how a linetype is drawn on the screen.

#include <array>
#include <vector>

#include "opennurbs.h"

namespace dn {

// The standard linetypes, in the order a new document's table has them: Continuous, Dashed, Hidden, Center, DashDot,
// Dots, Border (each with its index there set).
const std::vector<ON_Linetype>& standardLinetypes();

// A linetype on the screen: lengths in pixels, dash, gap, dash, gap, dash, gap (a dash of 0 is not drawn; a dot is
// 2.5 pixels). All zero: a solid line.
using ScreenPattern = std::array<float, 6>;
ScreenPattern screenPattern(const ON_Linetype& lt);
bool isSolid(const ScreenPattern& p);

}  // namespace dn
