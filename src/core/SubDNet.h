// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Editing a SubD's control net (docs/commands/subd_edit.md). Public openNURBS has no SubD editing functions, so the
// net is taken out as plain lists (points, faces as point indices, crease edges, corner points), changed here, and
// made into a SubD again (ON_SubD::AddVertex / AddEdge / AddFace with the creases and corners as tags); openNURBS
// subdivides it for display as before.
//
// Point i of a net is the SubD's control point i (the order of its vertex ids, as subdControlPoints), face j its j-th
// face by id. A SubD made from a net numbers its vertices 1, 2, ... and its faces 1, 2, ... in the net's order.

#include <functional>
#include <array>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct SubDNet {
    std::vector<ON_3dPoint> pts;
    std::vector<std::vector<int>> faces;  // each a loop of point indices, turning anticlockwise seen from outside
    std::set<std::pair<int, int>> creases;  // edges (smaller index first) between two faces made creases
    std::set<int> corners;                  // points kept sharp (corner tags)

    static std::pair<int, int> key(int a, int b) { return a < b ? std::make_pair(a, b) : std::make_pair(b, a); }
    bool isCrease(int a, int b) const { return creases.count(key(a, b)) != 0; }
    // Faces using the edge a-b (each with the place of a in it).
    std::vector<std::pair<int, int>> facesOf(int a, int b) const;
    // Whether face f runs from a straight to b.
    bool runs(int f, int a, int b) const;
    // Every edge with how many faces use it.
    std::vector<std::pair<std::pair<int, int>, int>> edges() const;
    bool isBoundary(int a, int b) const { return facesOf(a, b).size() == 1; }
    // Newell normal of a face (unit).
    ON_3dVector normal(int f) const;
    ON_3dPoint center(int f) const;
    // Points no face uses dropped and the rest numbered again; gives old -> new (-1 for dropped).
    std::vector<int> compact();
    // Another net added (its points numbered after these); gives the offset of its points.
    int append(const SubDNet& other);
};

// The net of a SubD (its active level).
SubDNet subdNet(const ON_SubD& s);
// The SubD of a net, shown like `like` (smooth or flat) and with its symmetry when given; null with `why` when
// openNURBS does not take the net (faces that do not join edge to edge ...).
std::unique_ptr<ON_SubD> subdOfNet(const SubDNet& net, const ON_SubD* like = nullptr, std::string* why = nullptr);

// Component ids of a SubD (its active level) as net indices: vertex id -> point index, face id -> face index, edge id
// -> (point, point); and back.
struct SubDIndex {
    std::vector<unsigned> vertexIds, faceIds;          // by net index
    std::vector<std::pair<unsigned, std::pair<int, int>>> edges;  // edge id, its two points
    int point(unsigned vertexId) const;
    int face(unsigned faceId) const;
    std::pair<int, int> edge(unsigned edgeId) const;   // (-1, -1) when unknown
    unsigned edgeId(int a, int b) const;               // 0 when no edge joins them
};
SubDIndex subdIndex(const ON_SubD& s);

// The points joined to point v by an edge, in order round it (the faces' turning order); `closed` false when v lies on
// an open edge (then the first and last are along open edges).
std::vector<int> neighboursInOrder(const SubDNet& net, int v, bool& closed);

// ---- changes (each false with `why` when it cannot be done; the net is left as it was then)

// Cuts the edge a-b at `t` (0 at a): a new point on it, the faces on either side get it. Gives its index.
int splitEdge(SubDNet& net, int a, int b, double t);
// InsertEdge: a cut across the four-sided faces next to the edge a-b at `t` from a, on round the ring of four-sided
// faces (`ring`) or only through the faces on either side of it. Gives the point made on a-b (-1 when nothing was cut).
int insertEdgeRing(SubDNet& net, int a, int b, double t, bool ring, std::string* why = nullptr);
// The faces joined into one (they must share edges and make one outline).
bool mergeFaces(SubDNet& net, const std::vector<int>& faces, std::string* why = nullptr);
// The faces taken out (and points no longer used).
void deleteFaces(SubDNet& net, const std::vector<int>& faces);
// ExtrudeSubD of faces: they move out by `distance` along their normals (or by `free` when it is set), and a side face
// grows from each edge round them. Gives the side faces' indices.
// Card FIT-D: with `mirrorOpen`, a half model's open edges on a world plane (x, y or z = 0, the whole net on one side of
// it) get no side face, and the points there move in that plane only, so the half still meets its mirror image
// (Reflect then joins it); `mirrorEdges` (when given) counts the edges left open so.
std::vector<int> extrudeFaces(SubDNet& net, const std::vector<int>& faces, double distance, const ON_3dVector& free,
                              std::string* why = nullptr, bool mirrorOpen = false, int* mirrorEdges = nullptr);
// Card FIT-D: the world planes a half model is cut on: for each axis 0..2, true when the whole net lies on one side of
// that coordinate's 0 and two or more points of open edges lie on it.
std::array<bool, 3> halfModelPlanes(const SubDNet& net, double* tol = nullptr);
// ExtrudeSubD of open edges: a face grows out of each, `distance` outward across the edge in its face's plane (or by
// `free`). Gives the new faces.
std::vector<int> extrudeEdges(SubDNet& net, const std::vector<std::pair<int, int>>& edges, double distance,
                              const ON_3dVector& free, std::string* why = nullptr);
// OffsetSubD: every point moved by `distance` along `normals` (one per point); with `solid` the moved net is added to
// the old one turned inside out, joined at their open edges.
bool offsetNet(SubDNet& net, double distance, const std::vector<ON_3dVector>& normals, bool solid, std::string* why = nullptr);
// Bevel of edges: each becomes a narrow face, its sides `distance` from it along the faces next to it; `segments`
// faces across. Gives the new faces.
std::vector<int> bevelEdges(SubDNet& net, const std::vector<std::pair<int, int>>& edges, double distance, int segments,
                            std::string* why = nullptr);
// Bevel of points: each point cut off by a face whose corners lie `distance` along its edges.
std::vector<int> bevelPoints(SubDNet& net, const std::vector<int>& points, double distance, std::string* why = nullptr);
// SubDExpandEdges: a narrow loop of faces either side of each edge (at `fraction` of the next edge's length).
bool expandEdges(SubDNet& net, const std::vector<std::pair<int, int>>& edges, double fraction, std::string* why = nullptr);
// Open edges put in order: chains of joined edges, each as its points in the direction its faces run, and whether it
// closes.
struct EdgeChain {
    std::vector<int> pts;
    bool closed = false;
};
std::vector<EdgeChain> openEdgeChains(const SubDNet& net, const std::vector<std::pair<int, int>>& edges, std::string* why = nullptr);
// Bridge: faces from chain a to chain b (`segments` rows). Different numbers of edges are matched by length along
// each, with three-sided faces where one side has a point more. Gives the new faces.
// Which way round b is joined to a: the way its points meet a's best; `otherWay`: the other of the two (b's first point
// to a's last), for when the best is not the one meant.
std::vector<int> bridgeChains(SubDNet& net, const EdgeChain& a, const EdgeChain& b, int segments, std::string* why = nullptr, bool otherWay = false);
// b's points in the order they are joined to a's (a loop: from the point that meets a's first).
std::vector<int> bridgeOrder(const std::vector<ON_3dPoint>& pts, const EdgeChain& a, const EdgeChain& b, bool otherWay = false);
// Fill: a closed chain of open edges closed with faces (one face for 3 or 4 edges, four-sided faces round a middle
// point otherwise).
std::vector<int> fillChain(SubDNet& net, const EdgeChain& c, std::string* why = nullptr);
// Stitch: chain b's points welded to chain a's (point to point, both to their middle). Same number of points.
bool stitchChains(SubDNet& net, const EdgeChain& a, const EdgeChain& b, std::string* why = nullptr);
// Points nearer than `tol` joined (only points on open edges, or all with `all`); faces left with fewer than three
// corners dropped. Gives how many points were joined.
int weldPoints(SubDNet& net, double tol, bool all);
// RepairSubD: points at one place joined, faces with repeated or too few corners and repeated faces dropped, unused
// points dropped, faces turned to agree with their neighbours. Says what it did in `report` (empty: nothing to do).
bool repairNet(SubDNet& net, double tol, std::string& report);
// Faces turned so each edge is run one way by one face and the other way by the other (from face 0 of each piece).
// Gives how many were turned.
int orientFaces(SubDNet& net);

// ---- after the user's three.js SubD tool (docs/commands/subd_extrude_cap.md, docs/commands/subd_cut_loopcut.md)

// The faces in groups joined edge to edge (each group in the given order).
std::vector<std::vector<int>> faceRegions(const SubDNet& net, const std::vector<int>& faces);
// The mean length of the faces' sides and the edges.
double meanEdgeLength(const SubDNet& net, const std::vector<int>& faces, const std::vector<std::pair<int, int>>& edges = {});
// ExtrudeSubD Mode=Region: each group of faces joined edge to edge extruded together (extrudeFaces); Mode=Individual:
// each face out along its own normal with side faces on all its edges. The faces keep their indices (they are the new
// tops). Gives the side faces.
std::vector<int> extrudeFaceRegions(SubDNet& net, const std::vector<int>& faces, double distance, const ON_3dVector& free,
                                    std::string* why = nullptr);
std::vector<int> extrudeFacesEach(SubDNet& net, const std::vector<int>& faces, double distance, const ON_3dVector& free,
                                  std::string* why = nullptr);
// Extrude of edges as one strip: each end point copied once (joined edges share it), moved `distance` along the mean
// normal of the faces at it that use a picked edge (or by `free`); a face between each edge and its copy. Gives them.
std::vector<int> extrudeEdgeStrip(SubDNet& net, const std::vector<std::pair<int, int>>& edges, double distance,
                                  const ON_3dVector& free, std::string* why = nullptr,
                                  const std::function<ON_3dVector(int)>& way = {});  // `way`: how far each point goes, instead
// The way a point of the strip moves (unit; unset when no face uses a picked edge at it).
ON_3dVector edgeStripDirection(const SubDNet& net, int v, const std::set<std::pair<int, int>>& picked);
// A polygon with corners that turn inwards cut into convex parts, or into triangles (its points' indices, the way round it
// runs). Empty when it needs no cutting, or crosses itself.
std::vector<std::vector<int>> concaveParts(const std::vector<ON_3dPoint>& polygon, bool triangles);
// The way on past the picked open edges at v, in their faces: square to an edge, and at a corner as far out as keeps the
// strip's width (unset when no open edge is picked at it).
ON_3dVector edgeOutwardDirection(const SubDNet& net, int v, const std::set<std::pair<int, int>>& picked);
// The closed loop of open edges through the open edge a-b, its points in the way its faces run (empty pts when the
// open edges there branch or do not close).
EdgeChain openLoopThrough(const SubDNet& net, int a, int b);
// SubDCap: one face on a closed chain of open edges, running against the faces next to it (so it faces the same way).
// Gives the face (-1 with `why`).
int capChain(SubDNet& net, const EdgeChain& c, std::string* why = nullptr);

// SubDSplit / SubDLoopCut: which way a four-sided face is cut. Vertical and Horizontal go by the screen: `right` and
// `up` are the active viewport's screen directions in the world.
enum class CutDirection { Auto, Vertical, Horizontal };
struct CutView {
    ON_3dVector right = ON_3dVector::XAxis, up = ON_3dVector::YAxis;
};
// The corners of face f: its points where it turns. A point lying on the line between the points either side of it (a
// point put on a side) is no corner, so a four-sided face with a point added on a side still counts as four-sided.
std::vector<int> faceCorners(const SubDNet& net, int f);
// For four corners q: 0 to cut between the middles of sides q0-q1 and q2-q3, 1 for q1-q2 and q3-q0. Auto takes the
// shorter link, Vertical the one standing more upright on the screen, Horizontal the one lying flatter.
int quadCutPair(const SubDNet& net, const std::vector<int>& q, CutDirection d, const CutView& view);
// A point already near the middle of a-b: joined by edges to both, 15-85 % along, close to the line (-1 when none).
int existingMidpoint(const SubDNet& net, int a, int b);
// The middle of the side from corner a to corner b of face f: the point already there (existingMidpoint), or a new
// point put into every face using the edge it lies on. -1 when a-b is no side of f.
int midpointOnSide(SubDNet& net, int f, int a, int b);
// Face f cut in two by an edge from its point a to its point b (not next to each other). The first part stays face f;
// gives the index of the other (-1 when it cannot be cut so).
int splitFace(SubDNet& net, int f, int a, int b);
// SubDSplit of a face: four corners cut between the middles of two opposite sides (quadCutPair), more corners from one
// to the opposite one (Auto: the first; Vertical / Horizontal: the link standing / lying most on the screen); three
// corners not cut. Gives the other part (-1 when not cut).
int splitFaceMiddle(SubDNet& net, int f, CutDirection d, const CutView& view);
// SubDLoopCut: from each face (four points) across the ring of four-sided faces, cut at the middle; stops at open
// edges and at faces with other numbers of points (those get the middle point and so one point more). Gives the faces
// cut (both parts of each).
std::vector<int> loopCut(SubDNet& net, const std::vector<int>& faces, CutDirection d, const CutView& view,
                         std::string* why = nullptr);

// ---- card 39H2 (docs/commands/batch39_plan.md): ExtrudeSubD inward (a recess with a rim), regions kept apart

// faceRegions, with faces that turn more than `splitAngle` degrees at the edge they share kept apart too (0, or 180
// and above: only sharing an edge counts). Faces that meet only at a corner point are never one region.
std::vector<std::vector<int>> faceRegions(const SubDNet& net, const std::vector<int>& faces, double splitAngle);
// Inset of one region (faces joined edge to edge): its rim pulled in across the faces by `width` (a mitre at each
// corner), a ring of faces between the old rim and the new one; the faces keep their indices. Gives the ring's faces.
// Says in `note` when the inset is wider than the faces allow (a face turned over or squeezed to nothing).
std::vector<int> insetRegion(SubDNet& net, const std::vector<int>& faces, double width, std::string* note = nullptr);
// Card 77P: the width at which insetRegion begins to turn one of the region's faces over or squeeze a side of it to
// nothing; narrower insets are sound. 0 for a region with no rim.
double insetWidthLimit(const SubDNet& net, const std::vector<int>& faces);
// The nearest crossing (t > 0) of the ray p + t d (d unit) with the net's faces other than those in `skip` (each face
// a fan of triangles); -1 when it crosses none.
double netRayHit(const SubDNet& net, const ON_3dPoint& p, const ON_3dVector& d, const std::set<int>& skip);

// ---- card 39J2: ExtrudeSubD's face extrusion (39H2's inset and warnings) shared by the command, the node and intents

struct FaceExtrude {
    bool individual = false;  // each face on its own (Mode=Individual), else regions joined edge to edge
    double inset = -1;        // the rim pulled in first by this much; -1 Auto: a fifth of the faces' side when pushing in
    double splitAngle = 0;    // regions split where faces turn more than this (degrees; 0 off)
    bool mirrorOpen = true;   // card FIT-D: no side faces on a half model's mirror plane (extrudeFaces)
};
struct FaceExtrudeReport {
    int regions = 0, cornerOnly = 0, sides = 0, inward = 0, knife = 0, crossing = 0;
    int mirrorEdges = 0;  // card FIT-D: edges on a half model's mirror plane left open (no side face)
    double insetUsed = 0, depth = 0, clearance = -1;
    std::vector<std::string> warnings;  // each a sentence's body ("the distance is 0: ...")
    std::vector<int> topFaces;          // the faces moved (the new tops or the recess floors)
    bool individual = false;
    double splitAngle = 0;
    // "1 region (...); inset 0.4 first ...; pushed in 2: a recess with a rim 0.4 wide. Warning: ..."
    std::string text(bool regionNote = true) const;
};
// The faces extruded `distance` along their normals (or by `free`) as ExtrudeSubD does: each region (or face) inset first
// when asked (Auto: when pushed in), then extruded; the report says what was done and warns of a knife-edge rim (pushed
// in with no inset: zero thickness), points passing through another face (self-intersecting, with the nearest
// distance) and a distance of 0. False with `why` when nothing could be extruded.
bool extrudeFacesInset(SubDNet& net, const std::vector<int>& faces, double distance, const ON_3dVector& free, const FaceExtrude& how,
                       FaceExtrudeReport& report, std::string& why);
// A socket (cup) in the end faces of a SubD (intent subd op=socket): the region's rim inset by `wall`, the inside pushed
// in `depth`; with `through` the recess floor taken out too (a real hole: an open rim in the surface). `wall` 0 takes the
// end faces out (the end left open, a rim of zero thickness). Gives the report (its topFaces: the floor, empty when
// taken out).
bool socketFaces(SubDNet& net, const std::vector<int>& faces, double wall, double depth, bool through, FaceExtrudeReport& report,
                 std::string& why);
// Card 39K-bug: of the faces given for a socket, the end faces only: in each joined region, those facing the region's
// way out (within 45 degrees of its area-weighted normal) and lying at its end along that way (within half a mean edge
// of the farthest): a box round an arm's end also took its side faces and, round an old cup, the cup's floor. `left`:
// the faces left out (ascending).
std::vector<int> socketEndFaces(const SubDNet& net, const std::vector<int>& faces, std::vector<int>* left = nullptr);

}  // namespace dn
