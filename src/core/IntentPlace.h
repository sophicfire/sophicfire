// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 33B (docs/commands/ai_native_intents.md): the arithmetic of MCP's placement intents (intent op=place, drop,
// gap, align, distribute, pattern, respace, mirror). The MCP bridge reads the objects, faces, edges and features it
// needs from the window, asks these for the numbers, and runs the existing commands (Move, Rotate3D, Copy, CopyHole,
// MoveHole, Mirror, Boss ...) with them. Nothing here touches a document.

#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::intent {

// A span along one axis (a box's min and max there).
struct Span {
    double min = 0, max = 0;
    double centre() const { return 0.5 * (min + max); }
    double size() const { return max - min; }
};

// The order of spans by their centres, smallest first (equal centres keep their given order).
std::vector<int> orderByCentre(const std::vector<Span>& spans);

// Align: which side lines up.
enum class Side { Min, Max, Centre };
// How far each span moves so that its `side` is at `to`; with no `to`, at the group's (the smallest min, the largest
// max, or the centre of the group's span).
std::vector<double> alignShifts(const std::vector<Span>& spans, Side side, std::optional<double> to = std::nullopt);

// Distribute: the spans in order along the axis (orderByCentre). Even: the first and the last stay and the gaps between
// neighbours become equal; Gap: the first stays and every gap is `value`; Step: the first stays and the centres are
// `value` apart. How far each moves, in the spans' own order; empty with `why` set when it cannot.
enum class Spread { Even, Gap, Step };
std::vector<double> distributeShifts(const std::vector<Span>& spans, Spread how, double value, std::string* why);

// Respace a row: positions along the row (any order), the new spacing between neighbours, and which stays: the first
// (smallest position) or the centre of the row. The new position of each, in the given order.
enum class Keep { First, Centre, Last };
std::vector<double> respacePositions(const std::vector<double>& positions, double spacing, Keep keep);
// The order to move them in so that none is moved onto a place another still holds: outward ones first when the row
// grows, inward ones first when it shrinks (indices into positions).
std::vector<int> respaceOrder(const std::vector<double>& positions, const std::vector<double>& moved);

// The rotation that turns `from` into `to` (unit or not): an axis and an angle in degrees. A half turn gets an axis
// across `from` (preferring one across `hint` too, when given). False when either is zero.
bool rotationBetween(const ON_3dVector& from, const ON_3dVector& to, ON_3dVector& axis, double& degrees,
                     const ON_3dVector& hint = ON_3dVector::ZeroVector);
// The angle in degrees from a to b turning about n (both taken across n), in (-180, 180].
double signedAngle(const ON_3dVector& a, const ON_3dVector& b, const ON_3dVector& n);
// Of the two turns that make a line along a parallel to a line along b (a and a + 180), the one with the smaller angle.
double lineAngle(const ON_3dVector& a, const ON_3dVector& b, const ON_3dVector& n);

// A point mirrored across the plane through `origin` with normal `normal`; a direction mirrored.
ON_3dPoint mirrorPoint(const ON_3dPoint& p, const ON_3dPoint& origin, const ON_3dVector& normal);
ON_3dVector mirrorVector(const ON_3dVector& v, const ON_3dVector& normal);
// Three points on that plane, not in a line (for Mirror 3Point=Yes).
std::vector<ON_3dPoint> planePoints(const ON_3dPoint& origin, const ON_3dVector& normal, double size);

// The angles of a polar pattern's copies (the original not included): count items in all filling `total` degrees
// (360: count steps round; less: the two ends both have one).
std::vector<double> polarAngles(int count, double total);
// A point turned about the axis through `centre`.
ON_3dPoint rotated(const ON_3dPoint& p, const ON_3dPoint& centre, const ON_3dVector& axis, double degrees);

// "x", "-y", "z" ... or a vector given as three numbers: a unit direction; nothing when neither.
std::optional<ON_3dVector> axisWord(const std::string& word);
// Which axis of the world (0, 1, 2) `v` is along, when it is within `tol` of one (either way); -1 when not.
int worldAxisOf(const ON_3dVector& v, double tol = 1e-6);

// A point as typed on the command line: "x,y,z" with up to 6 decimals, no spaces.
std::string pointText(const ON_3dPoint& p);
std::string numberText(double v);

// Card N-G3 (docs/commands/node_editor_gh.md): the placement ops plain words ask for, best first ("drop to the ground":
// drop; "put the lamp on top of the table": place), for find_commands to name them before the commands.
std::vector<std::string> placeOpsForQuery(const std::string& query);

}  // namespace dn::intent
