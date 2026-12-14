// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// A mesh's and a SubD's faces, edges and vertices by index (batch 29C, docs/commands/mcp_ai_round3.md): what batches 27A
// and 28A (PartsByIndex.h) give AI clients for polysurfaces, for meshes and SubD. Read with list_faces, list_edges and
// list_vertices; picked with select_parts; given to a waiting command with send_input part=.
//
// Numbering (the numbers the user's picks address):
//   mesh  faces    its own faces (ON_Mesh::m_F), as a click on a mesh face gives them (ExtractMeshFaces ...);
//         edges    its topology edges (ON_Mesh::Topology().m_tope), as a click on a mesh edge gives them;
//         vertices its topology vertices (m_topv: corners at one place count once), as a click on a mesh vertex gives them.
//   SubD  the control net's points, edges and faces as SubDNet / SubDParts number them (the numbers Deconstruct SubD
//         gives): vertex i the i-th by id, face j the j-th by id, edge k the k-th of the net's edges sorted by their two
//         points. A part picked with Ctrl+Shift (Document::subdParts, by openNURBS component id) has that number too.
// Answers are in English (they are for the AI client). No Qt.

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"
#include "core/ObjectInfo.h"
#include "core/SubDNet.h"

namespace dn {

enum class PartKind { Face, Edge, Vertex };
const char* partWord(PartKind k);  // "face", "edge", "vertex"
const char* partsWord(PartKind k);  // "faces", "edges", "vertices"
int subdKindOf(PartKind k);         // SubDPartFace / Edge / Vertex

// Whether the object's parts are numbered here (a mesh or a SubD).
bool hasMeshSubDParts(const ON_Geometry& g);

// A SubD's numbering: net indices and openNURBS component ids, both ways.
struct SubDNumbering {
    SubDNet net;
    std::vector<unsigned> vertexIds, faceIds;  // by index (ids ascending)
    std::vector<std::pair<int, int>> edges;    // by index: its two points (smaller first), sorted
    std::vector<unsigned> edgeIds;             // by index (0: no SubD edge found for it)
    int edgeIndex(int a, int b) const;         // -1 when no edge joins them
    // The index of a picked part; -1 when it is not there.
    int indexOf(const SubDPart& part) const;
    // The component id of part `index`; 0 when there is none.
    unsigned idOf(PartKind k, int index) const;
    int count(PartKind k) const;
};
SubDNumbering subdNumbering(const ON_SubD& s);

// How many parts of a kind the mesh or SubD has (0 for other objects).
int meshSubDPartCount(const ON_Geometry& g, PartKind k);

// list_faces / list_edges / list_vertices filters: `near` lists the parts nearest a point first (their centres; at most
// `count`), `normal` only those facing within `angle` degrees of a direction (an edge: the mean of its faces' normals; a
// vertex: of the faces round it).
// PartsFilter: core/ObjectInfo.h (batch 30C: polysurfaces filter too).

// A mesh's or SubD's parts of a kind, one row each: up to `limit` (at most kMaxRows) from `from` of those the filter
// leaves, with "next" when there are more. Each row: index, centre (a vertex: point), normal, its corners or ends,
// its neighbours; a SubD's edges say whether they are creased. "error" for other objects.
Info listMeshSubDParts(const Document& doc, const Object& o, PartKind k, int from = 0, int limit = kMaxRows,
                       const PartsFilter& filter = {});

// Batch 30C (docs/commands/ai_native_schema.md): a mesh's faces picked on their own (Document::meshFaceParts) for one
// object, ascending; the faces deleted (a mesh left with none goes), the answer saying how many (empty: none); their
// outlines, for the viewports.
std::vector<int> pickedMeshFaceIndices(const Document& doc, ObjectId id);
std::string deleteMeshFaces(Document& doc, const std::vector<std::pair<ObjectId, int>>& faces);
std::vector<PreviewMarks> meshFacePartMarks(const Document& doc);

// The indices of the object's parts of this kind picked on their own (a SubD's Ctrl+Shift picks), ascending.
std::vector<int> pickedSubDIndices(const Document& doc, ObjectId id, PartKind k);

// Empty when `id` is a visible mesh or SubD with all of `indices` among its parts of kind `k`; else why not.
std::string checkMeshSubDParts(const Document& doc, ObjectId id, const std::vector<int>& indices, PartKind k);

// The point a click on the part gives: a face's centre, an edge's midpoint, a vertex (a SubD's on its control net).
ON_3dPoint meshSubDPartPoint(const ON_Geometry& g, PartKind k, int index);

// select_parts for a mesh or SubD (`waiting`: the prompt of the command waiting, null when none).
//   SubD  sets ("set"), adds or removes the parts in the document's SubD picks (Document::subdParts), as Ctrl+Shift
//         clicks do; the objects' selection gives way. With a command waiting, only one that collects SubD parts of
//         this kind (Crease, Bevel, ExtrudeSubD ... before Enter).
//   mesh  only while a command waits for mesh faces, edges or vertices: `input` is what a box over exactly these gives it.
// `why` is set (and nothing changed) when it cannot be done.
struct PartsPicked {
    std::optional<Input> input;  // for the waiting command (a mesh's parts)
    std::string why;
};
PartsPicked selectMeshSubDParts(Document& doc, const Prompt* waiting, ObjectId id, const std::vector<int>& indices, PartKind k,
                                const std::string& mode);

// part= for a mesh or SubD: `input` for a command that takes the part itself (InsertEdge, a mesh face for
// ExtractMeshFaces ...), or `pick` for one collecting SubD parts (as a Ctrl+Shift click adds it); `why` when the command
// does not ask for this kind of part now or the part does not exist.
struct PartGiven {
    std::optional<Input> input;
    std::optional<SubDPart> pick;
    std::string why;
};
PartGiven meshSubDPartInput(const Document& doc, const Prompt& prompt, ObjectId id, PartKind k, int index);

}  // namespace dn
