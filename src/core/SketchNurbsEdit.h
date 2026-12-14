// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card SK-ROUND (docs/commands/sketch_face_model.md, "NURBS edits of Sketch objects"): what becomes of a Sketch object a
// NURBS command changed. At the end of every undo step (a step-end hook, core/History.h) each Sketch-marked object the
// step changed is read again:
//   - readable (planar faces, straight edges; ChamferEdge, MoveFace ...): written back as a Sketch model, its soft and
//     hidden edges kept where they still are, so drawing on it and push/pull work as on any Sketch object;
//   - rounded by FilletEdge / BlendEdge (or SketchFilletEdge): the curved faces made flat facets (Segments of them across
//     the round, the edges between them soft), so it stays a Sketch object;
//   - anything else (curved faces from a boolean, a shell ...): the Sketch mark goes and the command line says it is a
//     polysurface now. Never half a Sketch object.

#include <cstdint>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
class SketchModel;

// The facets across a round (FilletEdge on a Sketch object; SketchFilletEdge's Segments option), remembered; 12 at first,
// as SketchArc's sides.
int sketchRoundSegments();
void setSketchRoundSegments(int n);

// A brep of planar faces and rounds into a Sketch model: curved edges divided into `segments` straight pieces, each
// curved face (bounded by two curved sides and straight ones, as a fillet or blend along a straight edge is) made flat
// facets between its two curved sides, the edges between the facets soft; each divided curved edge's pieces one curve
// (Edge::curve, ids from `firstCurve`). False with `why` when a face cannot be made flat facets (or they do not close).
bool sketchFromRoundedBrep(const ON_Brep& b, int segments, double tol, SketchModel& out, std::string* why = nullptr,
                           int firstCurve = 0);

// What the step-end hook does to one object (for tests and the window): the object read again as above. Returns the line
// it says (empty when nothing needed saying).
std::string followSketchNurbsEdit(Document& doc, std::uint64_t id, const ON_Geometry* before, const std::string& stepName);

// Card SK-ROUND: drawing (points `pts`) that went into no Sketch object (`target` 0) on a face of a polysurface: the line
// saying so ("drawn as a new Sketch object: the solid under it is a polysurface"); empty otherwise.
std::string sketchOnPolysurfaceNote(const Document& doc, const std::vector<ON_3dPoint>& pts, std::uint64_t target);

}  // namespace dn
