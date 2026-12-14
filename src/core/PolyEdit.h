// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 44B (docs/commands/nodes_poly_edit.md, docs/commands/batch44_plan.md): polygon edits on chosen faces or edges of
// a polygon mesh, each new element remembering what it came from, so the nodes can carry attributes and groups to it
// exactly: extrude (each face on its own or a connected region), inset (with a depth), bevel of edges (one segment, a
// strip along each edge and a small face where three or more meet), bridge (two boundary loops joined by a band of
// quads), split (faces detached, or the mesh cut along edges), and a repair pass (fuse points, drop degenerate and
// duplicate faces, drop small pieces, unify normals, fill holes) that counts what it fixed.
//
// Our own design and code, written from the plain geometric descriptions of these operations; no other program's code.
// Faces keep the turning of the faces they come from: a side or strip face runs so its edges meet its neighbours' the
// other way round, as in any well-made mesh.

#include <string>
#include <utility>
#include <vector>

#include "core/PolyMesh.h"

namespace dn {

// A polygon mesh with where each element came from: `pm.parent[f]` the face of the input a face came from, `ptSrc[p]`
// the point of the input a point came from (a copy or a moved point: the point it was made from).
struct PolyEdit {
    PolyMesh pm;
    std::vector<int> ptSrc;
    // Flags per face of `pm` (same length) for the faces an edit made or changed, by role: "top", "side", "inner",
    // "ring", "strip", "corner", "bridge", "fill" ... (what each edit sets is said at it).
    std::vector<std::pair<std::string, std::vector<unsigned char>>> roles;

    void begin();  // every face its own parent, every point its own source, no roles
    int addPoint(const ON_3dPoint& p, int src);
    int addFace(std::vector<int> corners, int parent);
    size_t role(const std::string& name);  // its index in `roles` (made, all 0, when new); kept as long as the faces
    void mark(size_t role, int face) { roles[role].second[size_t(face)] = 1; }
    const std::vector<unsigned char>* flags(const std::string& name) const;
    void removeFaces(const std::vector<unsigned char>& gone);  // parents and roles follow
    void compact();  // unused points dropped (ptSrc follows)
};

using EdgeKey = std::pair<int, int>;  // smaller point first
inline EdgeKey edgeKey(int a, int b) { return a < b ? EdgeKey(a, b) : EdgeKey(b, a); }

// ---- extrude: the faces marked in `sel` move out by `distance[f]` (one per face of pm; a shorter list repeats its
// last) along their normal, or along `direction` when it is not zero (then `distance` scales it). `separate`: each face
// on its own (its own points, a side on every edge); else connected regions move as one (points shared inside a region,
// sides only round its border). Roles: "top" the moved faces (in their old places in the list), "side" the new ones.
bool extrudeFaces(PolyEdit& e, const std::vector<unsigned char>& sel, const std::vector<double>& distance, const ON_3dVector& direction,
                  bool separate, std::string& error);

// ---- inset: each marked face (or, not `separate`, each connected region) shrinks by `width` in its own plane and moves
// `depth` along its normal; a ring of quads joins it to where it was. Roles: "inner" the shrunk faces, "ring" the ring.
// Corners that would pass the face's centre stop short of it (`clamped` counts them).
bool insetFaces(PolyEdit& e, const std::vector<unsigned char>& sel, double width, double depth, bool separate, int* clamped, std::string& error);

// ---- bevel: each edge in `edges` (an edge of two faces; others are left) becomes a strip `width` wide; where three or
// more strips (or a strip and an edge left sharp) meet, a small face closes the corner. Roles: "strip", "corner".
// `done` counts the edges bevelled.
bool bevelEdges(PolyEdit& e, const std::vector<EdgeKey>& edges, double width, int* done, std::string& error);
// The edges round the marked faces' regions (between a marked face and an unmarked one), for a face bevel.
std::vector<EdgeKey> regionBorderEdges(const PolyMesh& pm, const std::vector<unsigned char>& sel);

// ---- bridge: two closed loops (or two open chains) of points joined by quads. The loops are given as faces to remove
// (`selA`, `selB`: their regions' borders are the loops; the faces go) or as edges (`edgesA`, `edgesB`, each forming one
// loop or chain on the mesh's open border). The loops must have as many points; the band starts where the two are
// nearest. Role "bridge".
bool bridgeFaceRegions(PolyEdit& e, const std::vector<unsigned char>& selA, const std::vector<unsigned char>& selB, std::string& error);
bool bridgeEdgeLoops(PolyEdit& e, const std::vector<EdgeKey>& edgesA, const std::vector<EdgeKey>& edgesB, std::string& error);

// ---- split: the marked faces get points of their own (detached from the rest, still in the same mesh); or the mesh is
// cut along `edges` (each point on a cut gets a copy for each fan of faces round it the cuts part). `made` counts the
// points added.
void detachFaces(PolyEdit& e, const std::vector<unsigned char>& sel, int* made);
void cutAlongEdges(PolyEdit& e, const std::vector<EdgeKey>& edges, int* made);
// The connected pieces (faces joined through shared edges), as a piece number per face; gives how many.
int facePieces(const PolyMesh& pm, std::vector<int>& pieceOf);

// ---- repair
struct RepairOptions {
    bool fuse = true;
    double tolerance = 0.001;      // points nearer than this become one
    bool dropDegenerate = true;    // faces with fewer than three different points or no area
    bool dropDuplicates = true;    // faces on the same points as an earlier face (either way round)
    bool unifyNormals = true;      // faces turned to agree with their neighbours; closed pieces facing out
    bool fillHoles = true;
    int maxHoleEdges = 64;         // holes with more edges are left open (0: no limit)
    bool dropSmall = true;
    int minFaces = 1;              // pieces with fewer faces go
    double minShare = 0.01;        // pieces with less than this share of the whole area go (0: none for area)
};
struct RepairReport {
    int fused = 0, degenerate = 0, duplicates = 0, flipped = 0, holes = 0, holesLeft = 0, pieces = 0, nonManifold = 0;
    std::vector<std::string> lines() const;  // English lines, one per thing fixed (or "nothing to fix")
};
// The repaired mesh (roles: "fill" for the faces closing holes). Works on the points as given (not welded first).
void repairMesh(PolyEdit& e, const RepairOptions& o, RepairReport& r);

}  // namespace dn
