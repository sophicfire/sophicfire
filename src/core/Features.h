// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Features of a solid (batch 32B, docs/commands/ai_native_features.md; pillar 2 of docs/AI原生路线.md): the faces of a
// polysurface read as the design they make, for AI clients editing an existing part (list_features, send_input
// feature=). Recognised from the geometry and topology alone (no history needed):
//   hole     a round hole: diameter, depth, through or blind, axis, the face it starts on, counterbore / countersink,
//            a drill point; the pattern it belongs to
//   pattern  holes alike in a circle, a row or a grid
//   slot     a straight slot with round ends; pocket (blind) and cutout (through) for other recesses; keyway for a
//            flat-floored pocket along a shaft (batch 33C); each with `into`, the way from its face into the solid
//   notch    a gap cut through a wall from one side (a door opening up from the floor; batch 33C): width, height,
//            opens_to, into
//            (holes on a seam of the face they are drilled in, and radial holes round a shaft as a pattern: batch 33C)
//   boss     a protrusion standing on a planar face (round: diameter); rib for a thin wall standing up
//   fillet   tangent rounding faces (cylinder, torus, sphere corner, a variable one), grouped by the tangent chains
//            they make: radius (both ends when variable), convex or concave, the edges along it, the faces it joins
//   chamfer  flat (or conical) strips cut at an edge: the distances on its two faces
//   shell    a hollowed solid: its wall thickness and the inner faces
// This is the one place that says whether a face is a fillet: list_faces' 'fillet' flag reads filletFaces here (a
// plain side cylinder of a filleted boss is not one). Faces and edges are the polysurface's own indices (list_faces,
// list_edges); features are numbered from 0 in the order listed, and like the indices they may change after an edit.

#include <optional>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"
#include "core/ObjectInfo.h"
#include "opennurbs.h"

namespace dn {

struct Feature {
    std::string type;        // hole, pattern, slot, pocket, cutout, keyway, notch, boss, rib, fillet, chamfer, shell
    std::vector<int> faces;  // sorted (list_faces' indices)
    std::vector<int> edges;  // sorted: what a command asking for edges gets (a hole's rim, a fillet's sides ...)
    Info info = Info::mapOf();  // its sizes and position (no index, type, faces or edges)
};

struct FeatureSet {
    std::vector<Feature> features;
    std::vector<char> filletFace;    // per face: a fillet (list_faces' flag)
    std::vector<int> featureOfFace;  // per face: the feature listing it (a pattern's members win over the pattern), -1
};

// The features of the polysurface `b` (any brep; holes, bosses and shells are looked for in closed ones).
FeatureSet recognizeFeatures(const ON_Brep& b, double tol);

// Per face: whether it is a fillet (the same test recognizeFeatures uses).
std::vector<char> filletFaces(const ON_Brep& b, double tol);

// list_features: one row a feature ("index", "type", its sizes, "faces", "edges"), with a note; "error" for an object
// that is not a polysurface.
Info listFeatures(const Document& doc, const Object& o);

// send_input feature={"id": ID, "feature": N}: what the command waiting at `prompt` gets. A command asking for faces
// gets the feature's faces (one face as a click on it, several as a box over them: added, never toggled off); one asking
// for edges gets its edges the same way. `what` says what was given; `why` why nothing was (nothing changed then).
struct FeatureGiven {
    std::optional<Input> input;
    std::string what;
    std::string why;
};
FeatureGiven featureInput(const Document& doc, const Prompt& prompt, ObjectId id, int feature);

}  // namespace dn
