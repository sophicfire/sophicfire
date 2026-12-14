// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 61B (docs/commands/batch61_form_styles.md): the moves and measures the hard-surface and organic hard-surface
// languages need, on top of 61A's executor (core/FormMoves.h) and style_fit (core/StyleFit.h).
//
// Moves (each runs existing commands: Copy, ScaleNU, Box, Cylinder, the Booleans):
//   - boss:   round (or square) bosses standing out of the shape's top (or bottom, ends), placed where a ray from outside
//             meets the surface, so they stand square to a curved face too: a row along the main direction, two rows,
//             or the four corners (bolts);
//   - rib:    raised bands square to an axis: a copy of the shape grown by the band's height across that axis, cut to
//             the band's width and joined on (all round, or over the top only: a spine);
//   - emboss: raised plates following the surface: a grown copy cut to each plate's zone (on the top, or all round),
//             plates apart by a gap (layered panels, carapace plates);
//   - recess: 61A's flat panel stays; on a curved face, or for several panels, or on=top / around, the panel is cut as
//             a layer: the zone less a shrunk copy, taken off the shape (so the panel's floor follows the surface).
// soften is still a gap (it needs a soft skin later moves can work on: SubD the moves cannot take, or batch 54's SDF).
//
// Positions along an axis: `at`, `span` (the stations from at to at + span) and `divide` (a proportion: 48B/48D's
// named ratios, "golden", "phi", "root2", "3:2", or a number; the first station at the minor part, 1 / (1 + r)).
//
// Measures (registered on style_fit's table): bosses, bands, dips, end_taper, feature_lines, detail_zone.

#include <string>
#include <vector>

#include "core/FormMoves.h"
#include "core/StyleFit.h"

namespace dn::form {

// Called once by 61A's tables when they are first built (FormMoves.cpp kinds(), StyleFit.cpp measures()).
void addHardMoves(std::vector<MoveKind>& kinds);
void addHardMeasures(std::vector<MeasureKind>& measures);

// A named proportion (48D's roots: phi, root2 ... 3:2, a number; or a 48B system or ratio: golden, root3, 1:2): long
// over short (> 1); 0 when the name is none of them.
double ratioNamed(const std::string& name);

// Where along an axis (shares 0..1) `count` lines or parts go for `move`: `at` (the first), `span` (from at to at +
// span), `divide` (a ratio name: the first at 1 / (1 + r), the minor part; "massing" takes massing.ratio). With none
// of them: one at `single` (0.5 by default), several spread from 1 / (count + 1) to its mirror.
std::vector<double> stationsOf(const Json& move, const Json& style, int count, double single = 0.5);

constexpr double kMostOfWall = 0.4;  // card 77N: a recess takes at most this share of the material behind it

// Card 77N: the material behind the surface where it is seen from outside along `from` -> `to` (pairs of points): how far in,
// square to the surface, the far side is. The thin end of what the rays meet (the lowest tenth left out: grazed edges); 0
// when nothing is met. A panel deeper than that goes through a container's wall or eats up its neck.
double materialBehind(const ON_Brep& b, const std::vector<std::pair<ON_3dPoint, ON_3dPoint>>& rays);

}  // namespace dn::form
