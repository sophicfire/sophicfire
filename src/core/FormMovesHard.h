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

// One stretch of a plane's cut through the shape's mesh (FormMovesSculpt.cpp cutsOf): where it lies across an axis, and
// the box of the part of the cut in it.
struct CutStretch {
    double lo = 0, hi = 0;
    ON_BoundingBox box;
};

// Where round holes along axis `a` (0 x, 1 y, 2 z) can go, read off the shape's mesh: each centre (its coordinate on `a`
// does not matter) moved, across the third axis, onto the middle of the body where the plane square to `along` through it
// cuts the shape (the widest stretch of the cut: one body, or the bigger of two legs), and the room there: how far from
// the centre, the least over 16 directions square to `a`, the shape's outline seen along `a` reaches (looked for up to
// `most`; a hole of that radius just touches the outline, a wider one cuts the body in two). room 0: the centre is off
// the body. The shape's box says neither where a bent body is nor how thick: a hole through an S-bent bar came out a
// notch in its side, and one as wide as the bar is thick cut it in two.
struct HoleSpot {
    ON_3dPoint centre;
    double room = 0;
    bool moved = false;
};
std::vector<HoleSpot> holeSpots(const ON_Brep& b, int a, int along, const std::vector<ON_3dPoint>& centres, double most);

// The body's own stretch across axis `w` where each plane square to `along` (at the coordinates `at` on it) cuts the
// shape's mesh: from, to (the widest stretch when the cut is in several; from > to where the plane misses the shape).
// Bosses and perforations the box's width put beside the body are laid across this instead. (FormMovesSculpt.cpp)
std::vector<std::pair<double, double>> stretchesAcross(const ON_Brep& b, int along, const std::vector<double>& at, int w);

}  // namespace dn::form
