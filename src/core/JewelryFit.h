// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66A (docs/commands/batch66_jewelry_language.md, "66A"): check style_fit for jewelry. A type's or style's
// recognition layer lists 3-5 traits one sees at a glance, each a measure with a min and/or max ({"measure":
// "centre_rise", "min": 0.4, "what": "the centre stone stands high over the band"}). The measures here look at a piece
// (core/JewelryStyle.h): its gems (their GemData), its metal parts by role, each unit's face. Most are read from the
// piece seen from the front (a grid over the face, the top-most part in each cell: what share is beads, wire, relief,
// open), the rest from the gems and the faces. They are registered in the shared measure table (core/StyleFit.h,
// registerMeasure), next to the form languages' and the architecture's. Lengths in millimetres. Plain C++, no Qt.

#include <string>
#include <utility>
#include <vector>

#include "core/StyleFit.h"
#include "core/nodes/Json.h"

namespace dn {
class Document;
struct Object;
}  // namespace dn

namespace dn::jewelry {
struct Piece;
}

namespace dn::jewelry::fit {

using Json = dn::json::Value;

// The jewelry measures, added to the shared table (done once; also when the program starts).
void registerMeasures();
// Their names, in the order they are listed.
std::vector<std::string> measureNames();

// The entry's recognition criteria measured on the piece.
dn::form::FitResult fit(const Piece& p, const Json& entry);
// Every jewelry measure that can be measured on the piece, in measureNames() order.
std::vector<std::pair<std::string, double>> measureAll(const Piece& p);

// The user text keys JewelryStyle puts on what it builds, so a check reads the piece back as made: its role, unit, the
// unit's face ("ox,oy,oz,xx,xy,xz,yx,yy,yz,radius" in model units) and for a ring or bangle the band
// ("ax,ay,az,bx,by,bz,inner radius").
extern const char* const kRoleKey;   // "Jewelry.Role"
extern const char* const kUnitKey;   // "Jewelry.Unit"
extern const char* const kFaceKey;   // "Jewelry.Face"
extern const char* const kBandKey;   // "Jewelry.Band"
extern const char* const kPieceKey;  // "Jewelry.Piece": the entry and the test piece ("art-deco ring")
extern const char* const kFabricationKey;  // card 66G: "Jewelry.Fabrication": "hand" on a hand-made style's parts (unset: cast)
std::string faceText(const ON_Plane& face, double radius);
std::string bandText(const ON_Line& axis, double innerRadius);

// The piece among these objects: gems by their GemData, the other parts by the role JewelryStyle wrote on them (or the
// last part of their name, "Jewel / art-deco / bead"; a small sphere is a bead; else "metal"). The faces and the band as
// written; without them one unit facing up (+z) over the objects' top. Lengths read in the document's units.
Piece fromDocument(const Document& doc, const std::vector<const Object*>& objs);

}  // namespace dn::jewelry::fit
