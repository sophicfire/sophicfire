// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 34C (docs/commands/ai_freeform.md): a SubD's (and a mesh's) parts picked by a condition instead of by indices an
// AI client works out from coordinates, named face groups, and what a SubD's net is like (extraordinary points,
// creases, symmetry). No Qt; nothing here changes a document.
//
// Parts are numbered as core/MeshSubDParts.h numbers them (the numbers list_faces / list_edges / list_vertices give and
// select_parts takes). A condition ("where") is a JSON object; every key given must hold (they are ANDed):
//   plane     {"origin": [x, y, z], "normal": [x, y, z]}   the part lies on the plane (a face: every corner, an edge: both
//             ends); "x": 0, "y": 5 or "z": 0 is short for the plane square to that axis there.
//   side      {"origin", "normal"} or "+x", "-y" ...       its centre is on that side of the plane (through the origin
//             for the words): one half, for symmetric work.
//   boundary  true / false                                 on an open edge (a face: one of its edges is open).
//   loop      an edge index                                the edge loop through that edge (straight on through points
//             with four edges, along the boundary on an open edge); faces: those on either side; vertices: its points.
//   ring      an edge index                                the edge ring across four-sided faces through that edge;
//             faces: the strip of faces it crosses; vertices: the ring's points.
//   normal    [x, y, z] (with angle, default 30)           facing within angle degrees of it.
//   box       {"min": [x, y, z], "max": [x, y, z]}         its centre inside the box.
//   group     "name"                                       faces named so (name_object), or tagged so; edges and
//             vertices: those of the group's faces.
//   group_border "name"                                    edges between the group's faces and the rest (vertices: their
//             points; faces: the group's faces along it).
//   creased   true / false                                 a creased edge (a SubD's; vertices: on a crease).
//   extraordinary true                                     vertices with other than 4 edges (3 on an open edge); faces
//             with other than 4 corners.
//   centre    {"z": 300} (any of x, y, z)                  its centre (list_faces' centre) there, within tol (card 39G3);
//             "center" too.
//   tol       a length                                     how near counts as on a plane or a centre value (default:
//             partsWhereTolerance: card 39K-bug, in scale with the object).

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/MeshSubDParts.h"
#include "core/nodes/Json.h"

namespace dn {

// A mesh's or SubD's parts with what joins them (as MeshSubDParts numbers them).
struct PartTopo {
    bool subd = false;
    std::vector<ON_3dPoint> pts;
    std::vector<std::vector<int>> faces;
    std::vector<std::pair<int, int>> edges;
    std::vector<std::vector<int>> faceEdges, edgeFaces, vertexEdges, vertexFaces;
    std::vector<char> creased, corner;
    std::vector<ON_3dVector> faceNormal;
    std::vector<ON_3dPoint> faceCentre;
    std::vector<std::vector<std::string>> faceNames;  // each face's label name and tags (name_object)
    double size = 1;  // the box's diagonal

    int count(PartKind k) const;
    ON_3dPoint centre(PartKind k, int i) const;
    ON_3dVector normal(PartKind k, int i) const;
    bool open(int edge) const { return edgeFaces[size_t(edge)].size() == 1; }
    int edgeOf(int a, int b) const;  // -1 when no edge joins them
    bool inGroup(int face, const std::string& name) const;
};
// Nothing for objects that are not a mesh or a SubD.
std::optional<PartTopo> partTopo(const Object& o);
PartTopo subdTopo(const ON_SubD& s);

// The parts of kind `k` the condition picks, ascending; nothing with `why` when the condition cannot be read (an
// unknown key, a seed edge that is not there ...). An empty list is a fine answer (nothing matches).
std::optional<std::vector<int>> partsWhere(const PartTopo& t, PartKind k, const json::Value& where, std::string* why);
// Card 39K-bug: the tolerance partsWhere uses for planes and centre values (a box and a side keep 1e-4 of the size
// unless tol= is given): where's "tol" when given, else in
// scale with the object: 0.2 % of its box's diagonal, but no more than a fifth of its shortest edge (so the next loop of
// a SubD or a fine mesh is not taken too), and no less than 1e-4 of the diagonal. A SubD face whose centre is 304.875
// is found by {"z": 305} on an object 600 across.
double partsWhereTolerance(const PartTopo& t, const json::Value& where);
// Card 39G3: when the condition picked nothing, the `n` parts nearest to its plane, centre values or box (their
// centres and how far off), and a hint when parts have their centre on the plane without lying in it; empty when the
// condition has no place to be near.
std::string partsWhereNearest(const PartTopo& t, PartKind k, const json::Value& where, int n = 4);
// The keys a condition takes (for messages and the tools' descriptions).
const std::vector<std::string>& whereKeys();

// The edge loop and the edge ring through edge e (edge indices, in order along them; `closed` when they come round).
std::vector<int> edgeLoop(const PartTopo& t, int e, bool* closed = nullptr);
std::vector<int> edgeRing(const PartTopo& t, int e, std::vector<int>* faces = nullptr, bool* closed = nullptr);

// Each part's partner across the plane (-1 when none is there): the same kind with its centre (and points) mirrored.
std::vector<int> mirrorPartners(const PartTopo& t, PartKind k, const std::vector<int>& parts, const ON_Plane& mirror, double tol);
// The plane for "x", "y", "z" (square to that axis through the world origin) or {"origin", "normal"}; nothing when
// neither.
std::optional<ON_Plane> planeOf(const json::Value& v);
// Batch 35 (34F issue 6): the mirror plane for one object's parts. "x", "y", "z" (or "+x" ...): square to that axis
// through the object's own middle: the plane of its Symmetry setting when that is a reflection square to the axis,
// else the middle of its points' box (not the world origin: a SubD built off the origin has its partners about its own
// middle). {"origin", "normal"} as given. `how` says which plane was used, for the answer.
std::optional<ON_Plane> objectMirrorPlane(const json::Value& v, const std::vector<ON_3dPoint>& pts, const ON_Symmetry& sym, std::string* how);

// How symmetric the net is across a plane: every point's mirror image measured to the nearest point.
struct SymmetryReport {
    bool symmetric = false;
    int unmatched = 0;      // points whose mirror image has no point within tol
    double worst = 0;       // the largest distance from a mirror image to the nearest point
    ON_3dPoint worstAt = ON_3dPoint::UnsetPoint;
    std::string text() const;
};
SymmetryReport symmetryOf(const std::vector<ON_3dPoint>& pts, const ON_Plane& mirror, double tol);
SymmetryReport symmetryOf(const std::vector<ON_3dPoint>& pts, const ON_Xform& mirror, double tol);

// What a SubD's net is like: extraordinary points (valence other than 4; 3 on an open edge), faces with other than 4
// corners, creased / smooth / open edges, corners, and its face groups with their sizes.
struct SubDQuality {
    std::vector<int> extraordinary;  // vertex indices
    std::vector<int> valence;        // by vertex
    int triangles = 0, ngons = 0, quads = 0;
    int creased = 0, smooth = 0, open = 0;
    int corners = 0;
    std::map<std::string, int> groups;  // face group -> faces
};
SubDQuality subdQuality(const PartTopo& t);
// get_object's lines for a SubD (added to its row): extraordinary points (count and the first few), edges by kind, face
// groups.
// Batch 35: also `nurbs_continuity`, how the NURBS form (ToNURBS) meets at its patch seams (subdNurbsContinuity), for
// SubDs of up to 3000 faces; `tol` the model's tolerance.
void addSubDQuality(const Object& o, Info& row, double tol = 0.001);

// Batch 35 (34A's numbers): a SubD's NURBS form (subdToBrep: a patch a control face) measured seam by seam as check
// continuity does: how many seams are G2 / G1 / G0 / apart, the worst angle and where. Made once per geometry.
struct SubDNurbsContinuity {
    bool measured = false;
    std::string why;
    int seams = 0, g2 = 0, g1 = 0, g0 = 0, gap = 0;
    double worstAngle = 0;  // degrees
    ON_3dPoint worstAt = ON_3dPoint::UnsetPoint;
    std::string text() const;  // "84 seams: 36 G2, 24 G1, 24 G0; worst angle 7.2° at ..."
};
SubDNurbsContinuity subdNurbsContinuity(const std::shared_ptr<const ON_Geometry>& g, double tol);
// Whether it has been measured for this geometry already (kept while the geometry lives): `out` gets it. Costs nothing.
bool subdNurbsContinuityKnown(const std::shared_ptr<const ON_Geometry>& g, double tol, SubDNurbsContinuity* out);

// ---- named face groups (Object::faceLabels on a SubD: the faces' name, followed through edits, kept in the 3dm file)

// A SubD face's middle and normal (to find it again); false when there is no such face.
bool placeSubDFaceLabel(const ON_SubD& s, int face, FaceLabel& label);
// The labels of `before`'s faces carried to `after`'s: a face with the same corners keeps its label; a face that kept
// its number while its corners moved (ExtrudeSubD's tops) keeps it; faces cut out of a labelled face (subdivided, an
// edge inserted) get its label.
std::map<int, FaceLabel> followSubDFaceLabels(const ON_SubD& before, const ON_SubD& after, const std::map<int, FaceLabel>& labels,
                                              double tol);
// The faces named (or tagged) `name`, ascending.
std::vector<int> groupFaces(const Object& o, const std::string& name);
// Every group's name with its face count.
std::map<std::string, int> faceGroups(const Object& o);

}  // namespace dn
