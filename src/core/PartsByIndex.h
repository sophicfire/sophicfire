// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Faces and edges by index (batch 27A, docs/commands/mcp_ai_modeling.md): what an AI client gives through MCP in place
// of a click. The indices are list_faces' / list_edges' (core/ObjectInfo.h): a polysurface's own m_F / m_E indices.
//   select_parts  sets the document's picked faces or edges (Document::faceParts / edgeParts), as Ctrl+Shift clicks do.
//   part=         gives a command waiting for a face or an edge exactly that one (as a click at the face's middle or
//                 the edge's midpoint would, with no picking on the screen).
//   push_face     the gumball's push (core/DirectEdit.h) by a typed distance, one undo step, Boolean=Auto or None.
//   object=       (batch 28A, docs/commands/mcp_ai_followups.md) gives a command waiting for objects or a curve one
//                 object by its id, as a click on it would, with no picking on the screen.
// Every refusal changes nothing and says why; the answers are in English (they are for the AI client).

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/Command.h"
#include "core/DirectEdit.h"
#include "core/Document.h"

namespace dn {

// The reminder every answer carries: indices are the object's own and may change after an edit.
extern const char* const kPartsIndexNote;

// Empty when `id` is a polysurface with all of `indices` among its faces (or edges); else why not, naming the range.
std::string checkParts(const Document& doc, ObjectId id, const std::vector<int>& indices, bool faces);

// select_parts: mode "set" (only these), "add" or "remove". Faces and edges are picked one kind at a time (as with
// Ctrl+Shift clicks): picking faces drops the picked edges and the other way round; the objects' selection gives way.
// Empty on success; else why (nothing changed).
std::string selectParts(Document& doc, ObjectId id, const std::vector<int>& indices, bool faces, const std::string& mode);

// The point a click would give for the part: the face's middle (list_faces' 'point'), the edge's midpoint.
ON_3dPoint facePartPoint(const ON_Brep& b, int face);
ON_3dPoint edgePartPoint(const ON_Brep& b, int edge);
// Batch 33A: the point of face `face`'s surface nearest p (send_input part={"id", "face", "at"}); unset for a bad index.
ON_3dPoint pointOnFace(const ON_Brep& b, int face, const ON_3dPoint& p);

// part=: the input for the waiting command's prompt (a face when it asks for a face, an edge when it asks for an edge
// or a curve that may be an edge); nullopt with `why` when the part does not exist or the prompt does not ask for it.
std::optional<Input> partInput(const Document& doc, const Prompt& prompt, ObjectId id, int face, int edge, std::string& why);

// object= (batch 28A): what a command waiting at `prompt` gets for the object `id`, as a click on it would give.
//   input   for a prompt asking for one curve (Sweep1's rail, ArrayCrv's path: Input::Kind::Curve with a point on it),
//           a point on any curve (Input::Kind::Edge, edge -1), or the face of a one-face surface (Input::Kind::Face).
//   select  for a prompt selecting objects (Sweep1's cross-sections, Project's surfaces): the object is added to the
//           selection, as a click adds it; the command takes the selection when Enter is given.
// `end` ("start", "end" or empty: the middle) says where on a curve the point lies, for commands that go from the end
// nearer the click (ArrayCrv, Sweep1). `why` says why nothing can be given (nothing was changed then).
struct ObjectGiven {
    std::optional<Input> input;
    bool select = false;
    std::string why;
    std::string note;  // said with the answer (e.g. that `end` does not matter for a selection)
};
ObjectGiven objectInput(const Document& doc, const Prompt& prompt, ObjectId id, const std::string& end);

// The point on a curve object= gives: its start, its end, or its middle (by length) when `end` is empty.
ON_3dPoint curvePointFor(const ON_Curve& c, const std::string& end);

// Batch 28A (send_input click turning the view): the outward normals of the solids' faces the point lies on (within
// `tol`; two on an edge), for turning a view to look at them from outside; none when it lies on no closed polysurface.
std::vector<ON_3dVector> solidFaceNormalsAt(const Document& doc, const ON_3dPoint& p, double tol);

// push_face: `faces` of the solid `id` pushed `distance` along their outward normals (negative: in) as the gumball's
// push does, with Boolean=Auto (join what it pushes into, carve what it pushes through) or None. The document's picked
// faces are the pushed faces afterwards (where found again), as after a drag. `why` is set when nothing was done.
FaceDragApplied pushFaces(Document& doc, ObjectId id, const std::vector<int>& faces, double distance, PushBoolean boolean);

}  // namespace dn
