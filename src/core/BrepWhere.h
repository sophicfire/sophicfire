// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 35L-B (docs/commands/ai_modeling_logic.md): a polysurface's faces and edges by what they are instead of by
// index. Indices change with every edit; "the circular edge of radius 40 at z 120" does not. list_faces and list_edges
// give each row a `find_again` condition, and take the same condition as where= (with select_parts) to find it again.
//
// A condition is a JSON object; every key given must hold:
//   type      edges: "line", "arc", "circle" (a full circle), "curve"; faces: "plane", "cylinder", "cone", "sphere",
//             "torus", "freeform"
//   radius    an arc's, circle's, cylinder's, cone's (at the face's middle), sphere's radius (within tol)
//   x, y, z   lies on that plane: an edge with its points along it there, a planar face lying in it
//   normal    [x, y, z] (with angle, default 30): a face facing within angle degrees of it; an edge: its faces' mean
//   box       {"min": [x, y, z], "max": [x, y, z]}: its middle inside
//   side      "+x", "-y" ...: its middle on that side of the polysurface's middle
//   open      true / false: an edge with one face (open) or two
//   plane     card 39H3: lies in that plane: {"origin": [x, y, z], "normal": [x, y, z]} ("point" for "origin"), or
//             {"z": 30} (x, y, z as above); an edge with its points along it in it, a planar face lying in it
//   loop      card 39H3, edges: the edges in a loop with edge e: e (the boundary loop through e of one of its faces: the
//             planar one, of two the more level), {"edge": e, "face": f} (face f's loop through e) or
//             {"edge": e, "tangent": true} (e and the edges tangent to it end to end)
//   card 39J3: x, y, z (and plane's) also "max" / "min": the polysurface's box there ({"z": "max"}: its top)
//   face      edges: those of the faces meeting this face condition ({"face": {"normal": [0, 0, 1]}}: the edges round
//             the faces facing up)
//   near      [x, y, z]: the part nearest that point (a face inside its trims); with within=d every part within d of it
//   tol       how near counts (default: 1e-4 of the polysurface's size, at least the model tolerance)

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/ObjectInfo.h"
#include "core/nodes/Json.h"

namespace dn {

// The faces (faces true) or edges the condition picks, ascending; nothing with `why` for a key it does not know.
std::optional<std::vector<int>> brepPartsWhere(const ON_Brep& b, bool faces, const json::Value& where, double tol, std::string* why);

// A condition that picks this one part again (as few keys as do it) and the same in words ("circular edge, radius 40,
// at z 120"). `unique` false when even the box picks others too (parts lying on top of each other).
struct FindAgain {
    Info where;
    std::string says;
    bool unique = true;
};
FindAgain brepFindAgain(const ON_Brep& b, bool face, int index, double tol);
// For many rows of one listing: the parts read once (brepWhereCache), then each row's condition from them.
std::shared_ptr<const void> brepWhereCache(const ON_Brep& b, bool faces, double tol);
FindAgain brepFindAgain(const ON_Brep& b, bool face, int index, const std::shared_ptr<const void>& cache);

// The keys a condition takes, for messages.
const std::vector<std::string>& brepWhereKeys();

// Card 39H3: the edges `loop` (as the where key above) names, ascending; `says` which loop it was in words ("the
// boundary loop of face 5 through edge 12 (4 edges); edge 12's other face is 2: {"edge": 12, "face": 2} for its loop").
// Nothing with `why` for a wrong edge, face or form.
std::optional<std::vector<int>> brepLoopEdges(const ON_Brep& b, const json::Value& loop, std::string* why, std::string* says = nullptr);

}  // namespace dn
