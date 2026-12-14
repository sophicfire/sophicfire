// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// What the SubD selection and editing commands share (docs/commands/subd_select.md, docs/commands/subd_edit.md): the
// picked parts as net indices, symmetric copies of picked parts, a changed net put back into the document, and the
// symmetry makers (Reflect, Radiate, RadiateFind).

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/SubDNet.h"

namespace dn {

// The picked parts of the kinds wanted (SubDPick bits), by object.
std::map<ObjectId, std::vector<SubDPart>> partsByObject(const Document& doc, unsigned kinds);
// The selected SubD objects (in selection order).
std::vector<ObjectId> selectedSubDs(const Document& doc);

// Picked parts as net indices (vertex ids -> points, edge ids -> point pairs, face ids -> faces).
struct NetParts {
    std::vector<int> points;
    std::vector<std::pair<int, int>> edges;
    std::vector<int> faces;
};
NetParts netParts(const ON_SubD& s, const std::vector<SubDPart>& parts);
// With the symmetric copies of each part added (when the SubD has a symmetry): edits then change both sides alike.
NetParts withSymmetricCopies(const ON_SubD& s, const SubDNet& net, NetParts parts);

// The SubD made from `net` (like the old one: shown the same, its symmetry kept when it still holds) put in place of
// object `id` (one undo step with the command). False with `why`. `made` (if given) gets the new geometry.
bool replaceWithNet(Document& doc, ObjectId id, const SubDNet& net, std::string& why, const ON_SubD** made = nullptr);
// Parts of the SubD made from a net, by net indices (a SubD from a net numbers vertices and faces from 1 in order).
std::vector<SubDPart> partsFromNet(const ON_SubD& made, ObjectId id, const std::vector<int>& faces,
                                   const std::vector<std::pair<int, int>>& edges = {}, const std::vector<int>& points = {});

// Delete with SubD parts picked: picked faces taken out, picked edges dissolved (the faces either side merged),
// faces round picked vertices taken out. Gives what was done ("" when nothing).
std::string deleteSubDParts(Document& doc);

// Reflect: the side of `plane` with less of the SubD taken away, the other side mirrored onto it, joined along the
// plane; the symmetry set. Radiate: the SubD cut to the wedge from `zero` (a direction across the axis) round `axis`
// of 1/count of a turn, copies turned round to fill the turn, joined; the symmetry set. Null with `why`.
std::unique_ptr<ON_SubD> subdReflected(const ON_SubD& s, const ON_Plane& plane, std::string* why = nullptr);
std::unique_ptr<ON_SubD> subdRadiated(const ON_SubD& s, const ON_Line& axis, const ON_3dVector& zero, int count,
                                      std::string* why = nullptr);
// RadiateFind: the largest turning symmetry the control points already have, round an axis through their middle along
// one of `directions` (count 2..64); unset when none.
ON_Symmetry findRadiate(const ON_SubD& s, const std::vector<ON_3dVector>& directions);

}  // namespace dn
