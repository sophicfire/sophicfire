// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// A polygon mesh for the Mesh nodes (docs/commands/mesh_nodes.md): points, and faces as lists of point indices with any
// number of corners (an ON_Mesh only has triangles and quads, with n-gons laid over them). Every face remembers the face
// of the mesh it was made from (`parent`), so a subdivided or framed face can be traced back.
//
// The operations are written from the textbook descriptions of each scheme (Catmull-Clark 1978, Loop 1987, Doo-Sabin
// 1978, Laplacian smoothing ...), in our own code. Faces keep their direction: a new face faces the way the face it
// came from did.

#include <string>
#include <array>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct PolyMesh {
    std::vector<ON_3dPoint> v;
    std::vector<std::vector<int>> f;
    std::vector<int> parent;  // one per face: the face of the input it came from

    // Each face its own parent (0, 1, 2 ...).
    void resetParents();
    // Points no face uses dropped (faces renumbered).
    void compact();
};

// ---- to and from ON_Mesh
// Points at one place (the mesh's topology vertices) become one point, so unwelded faces still share their corners; an
// n-gon of the mesh is one face (its outer corners), other faces are its triangles and quads, in the mesh's face order.
PolyMesh polyFromMesh(const ON_Mesh& mesh);
// Triangles and quads as they are; faces of five corners or more cut into triangles grouped as one n-gon (its outer
// corners the face's corners). Card 39S: a face whose corners all lie round its centre (seen from the centre, each side
// turns the same way: convex faces and most bent ones) is cut into a fan round a point added at its centre (an inner
// point of the n-gon, after all the face points); a face that is not is cut by ears in its own plane. Points keep
// their indices. Normals worked out, each face's share at a point weighted by its angle there (setAngleWeightedNormals).
ON_Mesh meshFromPoly(const PolyMesh& pm);
// Card 39S: the n-gon cut meshFromPoly uses for a face of five corners or more: triangles over the corners, where index
// p.size() is the face's centre (the corners' average) when the fan round it is used.
std::vector<std::array<int, 3>> ngonTriangles(const std::vector<ON_3dPoint>& p, bool* centre = nullptr);
// The ear cut meshFromPoly used before card 39S (and still uses for faces the centre does not see).
std::vector<std::array<int, 3>> earTriangles(const std::vector<ON_3dPoint>& p);
// Card 39S: vertex normals weighted by angle: at each point, every face round it adds its normal at that corner (a
// quad's corner: the normal of its two sides there) times the corner's angle. Unwelded corners each get their own.
void setAngleWeightedNormals(ON_Mesh& mesh);

// ---- faces
ON_3dPoint faceCentre(const PolyMesh& pm, int face);    // the corners' average
ON_3dVector faceNormalOf(const PolyMesh& pm, int face);  // Newell's normal, unit (zero for a face with no area)
double faceAreaOf(const PolyMesh& pm, int face);         // half the length of Newell's (unnormalised) normal

// The edges (each once, smaller index first) and which faces use each.
struct PolyEdges {
    std::vector<std::pair<int, int>> ends;
    std::vector<std::vector<int>> faces;     // per edge
    std::vector<std::vector<int>> faceEdge;  // per face, per corner i: the edge from corner i to corner i + 1
    bool naked(int e) const { return faces[size_t(e)].size() != 2; }
};
PolyEdges polyEdges(const PolyMesh& pm);
// Points on a naked edge (one face, or more than two).
std::vector<bool> borderPoints(const PolyMesh& pm, const PolyEdges& e);

// ---- subdivision. `levels` 1 and up; `keepBorders`: points on the open edges stay where they are and the open edges
// stay straight (else they are smoothed as a curve). Each new face's parent is the input face it lies in.
// Card 39R: `creaseAngle` (degrees, 0 = none): edges whose two faces' normals differ by more are creases, and stay
// creases at every level (their halves are creases). The usual sharp-crease rules: a crease edge's new point is its
// midpoint; a point on two crease edges moves as a curve (1/8, 6/8, 1/8 with its two crease neighbours); a point on
// three or more stays; a point on one (a dart) moves as a smooth one.
// Pairs of triangles lying flat on one plane whose shared edge is the long way across (the angles facing it add up to more
// than half a turn) get the other diagonal, until none is left: a flat face's long thin fans (an ear-clipped outline)
// made Delaunay, its shape unchanged. The smoothing subdivision nodes do it first: the fans folded over each other once
// smoothed (the user, 2026-12-07: a meshed flat star looked like overlapping faces after Loop, Catmull-Clark or
// Doo-Sabin). Returns how many edges were flipped.
int flipFlatTriangles(PolyMesh& pm);
// Card NPICK-2: inner points of flat all-triangle stretches moved in their plane towards the middle of their neighbours
// where none of their triangles gets worse (smallest angle), flipping to Delaunay after each round; border points and
// points where the mesh bends never move, so the outline and the shape stay. Returns how many moves were made.
int relaxFlatTriangles(PolyMesh& pm, int rounds = 4);
PolyMesh catmullClark(const PolyMesh& pm, int levels, bool keepBorders, double creaseAngle = 0);
// Faces that are not triangles are cut first into a fan of triangles round their centre (card 39R: not along one
// diagonal, which made quads lopsided).
PolyMesh loopSubdivide(const PolyMesh& pm, int levels, bool keepBorders, double creaseAngle = 0);
// Each face shrinks to a face of its own (its corners the standard Doo-Sabin weights of the face's points: for corner i
// of an n-gon, (n + 5) / 4n on P_i and (3 + 2 cos(2 pi (i - j) / n)) / 4n on each other P_j); each inner edge gets a
// quad, each inner point an n-gon. With `keepBorders`, open edges get a quad to the old edge and points on them an
// n-gon to the old point, so the border stays; without, the mesh draws in from its border. Card 39R: crease edges are
// kept as open edges with Keep Borders are (each side gets a quad to the old edge, which stays where it was), so a
// crease stays a sharp, unmoved polyline.
PolyMesh dooSabin(const PolyMesh& pm, int levels, bool keepBorders, double creaseAngle = 0);
// The crease edges of `pm` at `creaseAngle` degrees, as point pairs (smaller index first). Edges of two faces only.
std::vector<std::pair<int, int>> creaseEdges(const PolyMesh& pm, double creaseAngle);
// Linear splits (no point moves): each face into quads round its centre; into triangles (a triangle into four, other
// faces into a ring of triangles round their centre); Sierpinski: a triangle into its three corner triangles (the
// middle one left open), other faces into their corner triangles.
PolyMesh quadSplit(const PolyMesh& pm, int levels);
PolyMesh triangleSplit(const PolyMesh& pm, int levels);
PolyMesh sierpinski(const PolyMesh& pm, int levels);
// Card 38B (docs/commands/batch38_nodes_from_gh.md): each edge into `n` equal parts, each triangle into n * n triangles
// on that grid (neighbours share the points on their common edge); a quad is cut on its diagonal from corner 0 first,
// a larger face into a fan from its corner 0. No point moves. n 1: the triangles as they are.
PolyMesh triangleDivide(const PolyMesh& pm, int n);
// How many faces `levels` of a scheme would make (to refuse runaway levels before working them out).
double subdividedFaceCount(const PolyMesh& pm, int levels, const std::string& scheme);

// ---- changing faces
// Points at the faces' centres; a face round each inner point (points on an open edge get none). Parents: the point.
PolyMesh dualMesh(const PolyMesh& pm);
// Each face opened, leaving a frame: `width` from each edge, in the face's plane (or, with `byRatio`, that fraction of
// the way from each corner to the centre, 0..1). `openings` (if given) gets the faces of the holes. A corner that
// would pass the centre stops short of it (`clamped` counts them).
PolyMesh frameFaces(const PolyMesh& pm, double width, bool byRatio, PolyMesh* openings = nullptr, int* clamped = nullptr);
// Card N-C (docs/commands/node_editor_gh.md): the same with a width per face (`widths[f]`; a shorter list repeats its last
// value), and likewise a distance per point for thicken and offset and a height per face for stellate.
// Card 39R: `joints` says how the frames meet at the mesh's points. Point (as before): every frame runs to the point,
// so five or six frames meet in one point and a sharp corner's frame ends in a long spike. Node: the frames stop short
// of each point (about a width away, more at sharp corners, at most 0.4 of the edge) and meet a small face there (a
// polygon round the point, one side for each edge; on an open edge it closes through the point itself); the holes'
// corners are cut the same way, so no frame ends in a spike.
enum class FrameJoints { Point, Node };
PolyMesh frameFaces(const PolyMesh& pm, const std::vector<double>& widths, bool byRatio, PolyMesh* openings = nullptr, int* clamped = nullptr,
                    FrameJoints joints = FrameJoints::Point);
// Card 39P: what thicken found and did, for the node to say. `nonManifold`: edges of the input with more than two faces
// (the result is not a clean solid there); `turned`: faces of the input turned to agree with their neighbours first;
// `shortened`: points whose offset was cut back so the offset faces do not pass through each other (at a sharp fold
// with narrow faces, where the full distance would cross); `thinnest`: the shortest offset left, as a share of the
// distance asked (1: none cut back).
// Card 39R: points first lose a fold's extra length (they move the plain distance along their normal) before they move
// less; `thinPlaces`: points whose offset ends up nearer than half the distance to one of their faces' planes (the wall
// there is that thin), `thinnestWall` the least such distance and `thinnestAt` where (on the mesh).
struct ThickenReport {
    int nonManifold = 0, turned = 0, shortened = 0;
    double thinnest = 1;
    int thinPlaces = 0;
    double thinnestWall = 0;
    ON_3dPoint thinnestAt = ON_3dPoint::UnsetPoint;
    int degenerate = 0;  // card NODEGAP: faces of no area for their size, left out of the directions and the wall measure
    int refolded = 0;    // card NODEGAP: points where a face folds back, given the direction of the points round them
    // Card NODEGAP2: of the thin places, those at sharp folds (the offset ran its full length nearly along a face: thin at
    // any distance), and the largest distance that keeps the others full (all but 1 in 100 points; 0 when none were
    // held back).
    int foldThin = 0;
    double suggestMax = 0;
};
PolyMesh thicken(const PolyMesh& pm, const std::vector<double>& distances, bool bothSides, ThickenReport* report = nullptr);
PolyMesh stellate(const PolyMesh& pm, const std::vector<double>& heights);
PolyMesh offsetPoly(const PolyMesh& pm, const std::vector<double>& distances);
// The value for item i of a list given per face or per point: a shorter list repeats its last value (0 when empty).
double perItem(const std::vector<double>& values, size_t i);
// A solid of the mesh: an offset copy `distance` along the points' normals (or, with `bothSides`, half each way), the
// two joined by walls along the open edges, every face facing out (its signed volume positive, whichever way the input
// faced). Parents: the face each face came from. Card 39P: the faces are first made to agree across their edges; where
// the full offset would make faces pass through each other (or turn inside out), the points there move less.
PolyMesh thicken(const PolyMesh& pm, double distance, bool bothSides);
// A pyramid on each face: its apex `height` above the centre along the face's normal (negative: sunk in).
PolyMesh stellate(const PolyMesh& pm, double height);
// Every point moved `distance` along its normal (scaled so faces move the full distance, as OffsetMesh does).
PolyMesh offsetPoly(const PolyMesh& pm, double distance);
// All the meshes in one (not welded).
PolyMesh joinPoly(const std::vector<PolyMesh>& meshes);
// Points within `tolerance` of each other made one; faces that lose corners that way drop to fewer corners (or go).
PolyMesh weldPoints(const PolyMesh& pm, double tolerance);
PolyMesh flipFaces(const PolyMesh& pm);
// Quads cut along their shorter diagonal, larger faces cut into triangles in their own plane.
PolyMesh triangulatePoly(const PolyMesh& pm);
// Two triangles across an edge made one quad where their normals differ by at most `angleDegrees` and the quad is
// convex; the flattest, most nearly rectangular pairs first.
PolyMesh quadrangulatePoly(const PolyMesh& pm, double angleDegrees);
// Each point moved `strength` (0..1) of the way to the average of its neighbours, `iterations` times. With
// `keepBorders` points on open edges stay; without, they move along the border only.
PolyMesh smoothPoly(const PolyMesh& pm, double strength, int iterations, bool keepBorders);

// The normal at each point: its faces' normals weighted by their corner angles there.
std::vector<ON_3dVector> pointNormals(const PolyMesh& pm);

// Faces as text and back: "0,1,2,3" ("{0;1;2}", "0 1 2" read as well). False when it is not a list of whole numbers.
std::string faceText(const std::vector<int>& face);
bool readFace(const std::string& text, std::vector<int>& face);

// Closed polylines made faces; corners within `tolerance` of each other are one point.
PolyMesh polyFromPolylines(const std::vector<ON_Polyline>& polylines, double tolerance);

}  // namespace dn
