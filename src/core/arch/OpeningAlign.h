// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card ALIGN (the user, 2026-12-07: a second window on a wall could not be lined up with the first; once placed it
// could only be moved by typed numbers). Windows and doors line up with the openings already on their wall:
//   - placing (SketchWindow, SketchDoor): the new opening's left side, right side and centre line snap to those of the
//     openings on the same wall plane, its sill and head to the sills and heads of every opening of the host, when
//     they come within a few pixels; the lines it lined up with are drawn dashed, and the distances to its neighbours
//     (or the wall's ends) and its sill are shown.
//   - dragging a placed window or door with the gumball: it stays in its wall (a door only slides along) and snaps the
//     same way.
//   - AlignTo=Heights / Centre / Both: the nearest opening's sill and head, its centre line, or both, taken exactly.
// Plain C++, no Qt.

#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/Document.h"

namespace dn::place {

// An opening as a rectangle on its wall: `frame` at its bottom middle on the wall's surface (x across, left to right
// seen from outside; y up; z out of the wall), spanning u0..u1 across and 0..h up.
struct OpeningBox {
    ON_Plane frame = ON_Plane::World_xy;
    double u0 = 0, u1 = 0, h = 0;
    ObjectId id = 0;  // the placed component (0: a hole in the wall's face)
    double left() const { return u0; }
    double right() const { return u1; }
    double centre() const { return (u0 + u1) / 2; }
    ON_3dPoint at(double u, double v) const { return frame.origin + u * frame.xaxis + v * frame.yaxis; }
    double bottomZ() const { return at(centre(), 0).z; }
    double topZ() const { return at(centre(), h).z; }
};

// The openings on a host: its placed components (Sketch windows and doors included) and, on a Sketch host, the holes
// in its standing faces. `except`: a component left out (the one being moved).
std::vector<OpeningBox> openingsOn(const Document& doc, ObjectId host, ObjectId except = 0);

// Whether two openings stand on the same wall plane (their faces parallel, facing the same way, within `tol`).
bool sameWall(const OpeningBox& a, const OpeningBox& b, double tol);

// The opening `me` moved by (dx across, dy up its wall), snapped: its left, right or centre to another's left, right or
// centre on the same wall plane; its bottom or top (when it may rise: a window) to another's bottom or top on any wall.
// Each way the nearest within `tol` (model units) wins. `guides`: the lines lined up with, through both openings;
// `said`: what it lined up with, in words.
struct Snapped {
    double dx = 0, dy = 0;
    std::vector<ON_Line> guides;
    std::vector<std::string> said;
};
Snapped snapOpening(const OpeningBox& me, double dx, double dy, bool rises, const std::vector<OpeningBox>& others, double tol);

// AlignTo: the opening nearest `me` to take its heights (any wall) or its centre line (its wall only). Null: none.
enum class AlignWhat { None, Heights, Centre, Both };
std::optional<AlignWhat> alignWhatOf(const std::string& word);  // "None", "Heights", "Centre" (or "Center"), "Both"
const OpeningBox* nearestOpening(const OpeningBox& me, const std::vector<OpeningBox>& others, bool sameWallOnly, double tol);

// The distances shown beside an opening: to the nearest opening (or the wall's ends lo..hi across, when given) on each
// side along the bottom, and its sill above `floorZ` (a window). Labels at the middle of each gap.
std::vector<std::pair<ON_3dPoint, std::string>> gapLabels(const Document& doc, const OpeningBox& me, const std::vector<OpeningBox>& others,
                                                          double lo, double hi, double floorZ, bool window, double tol);

// A placed component's opening (null: not placed, or not landed).
std::optional<OpeningBox> openingOf(const Document& doc, ObjectId id);
// MoveComponent AlignTo=<id>: the change (json fields ds, dz, height for MoveComponent's patch) that gives `id` the
// other's sill and head (`what` Heights; a door only its head), its centre line (Centre: on the same wall plane only),
// or both. Empty with `why` when it cannot.
struct AlignPatch {
    bool ok = false;
    double ds = 0, dz = 0, height = -1;
    bool across = false, up = false;
    std::string why;
};
AlignPatch alignPatch(const Document& doc, ObjectId id, ObjectId to, AlignWhat what);

// A gumball drag of one placed window or door: the drag `xf` (a move) kept in its wall (a door only along it) and
// snapped as placing does (`tol` model units, 0: not snapped). Null when `id` is no placed component or `xf` is no
// move. `labels`: the distances to its neighbours and its sill where it would land.
struct DragAligned {
    ON_Xform xf = ON_Xform::IdentityTransformation;
    std::vector<ON_Line> guides;
    std::vector<std::pair<ON_3dPoint, std::string>> labels;
    std::vector<std::string> said;
};
std::optional<DragAligned> dragOpening(const Document& doc, ObjectId id, const ON_Xform& xf, double tol);

}  // namespace dn::place
