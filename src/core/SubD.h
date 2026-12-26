// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SubD objects (docs/commands/subd_basics.md): drawing them, their control nets, the SubD primitives, ToSubD and
// ToNURBS.
//
// The smooth surface comes from openNURBS's own subdivision: the control net is subdivided a few times
// (ON_SubD::GlobalSubdivide) and every vertex of the finest net is put on its limit point (ON_SubDVertex::SurfacePoint),
// with the limit surface's normal there. No subdivision rule of our own.

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/PrimitiveShape.h"

namespace dn {
class Document;

// Whether a SubD is drawn smooth (its limit surface) or as its flat control net (SubDDisplayToggle).
bool subdShownSmooth(const ON_SubD& s);
// Whether it is drawn smooth now: shown smooth and the SubD panel's level not 0 (docs/commands/subd_panel_display.md).
bool subdDrawnSmooth(const ON_SubD& s);
// A copy shown the other way.
std::unique_ptr<ON_SubD> subdWithAppearanceToggled(const ON_SubD& s);

// How many times the net is subdivided for drawing: the most (up to 4, at least 1) that keeps the drawn quads under
// about 400,000.
int subdDisplayLevels(const ON_SubD& s);
// The quads its control net counts as (a quad 1, another face one for each of its edges).
double subdControlQuads(const ON_SubD& s);
// 2026-12-23: the budget for all the SubDs shown together (core/SubDView.h) worked out from the document's visible
// SubDs; asked before each frame is drawn (it does nothing when neither the document nor the panel's level changed).
// True when the levels changed.
bool updateSubDBudget(const Document& doc);

// The smooth surface as a mesh of quads: the net subdivided `levels` times (-1: subdDisplayLevels), each vertex on the
// limit surface, normals the limit surface's (a vertex on a crease gets one copy per side, so creases stay sharp).
ON_Mesh subdSurfaceMesh(const ON_SubD& s, int levels = -1);
// The control net as a flat mesh (one face per SubD face; n-gons cut into triangles from their middle).
ON_Mesh subdControlNetMesh(const ON_SubD& s, std::vector<unsigned>* owners = nullptr);  // `owners`: each mesh face's SubD face id
// What SubD shows as faces: the smooth mesh, or the control net when it is toggled flat.
ON_Mesh subdDisplayMesh(const ON_SubD& s);
// The lines drawn for it: the limit curves under the control net's edges (smooth display), or the net's edges (flat).
std::vector<std::vector<ON_3dPoint>> subdWire(const ON_SubD& s);

// What a SubD shows, with which control net part each piece belongs to (docs/commands/subd_select.md, picking its
// faces, edges and vertices): the faces' mesh (faceOwner: per mesh face, the control face's id), the lines (wireOwner:
// per line, the control edge's id) and each control vertex's id with its shown point (its limit point when smooth).
struct SubDShown {
    ON_Mesh mesh;
    std::vector<std::vector<ON_3dPoint>> wire;
    std::vector<unsigned> faceOwner, wireOwner;
    std::vector<std::pair<unsigned, ON_3dPoint>> vertices;
};
std::shared_ptr<const SubDShown> cachedSubDShown(const std::shared_ptr<const ON_Geometry>& g);
// Card BASE-B: the smooth surface and the limit curves under the control edges at `levels`, whichever way the SubD is
// shown (for measuring, not drawing).
SubDShown subdSmoothShown(const ON_SubD& s, int levels);

// `to` is `from` moved or turned by `xf` (a rigid one): what was made to show `from` is moved along instead of made again
// (a large SubD took about a second). Nothing happens when nothing was made yet, or the two do not match.
void carrySubDShown(const std::shared_ptr<const ON_Geometry>& from, const std::shared_ptr<const ON_Geometry>& to, const ON_Xform& xf);

// A SubD's display mesh, made once per geometry (null for other geometry).
std::shared_ptr<const ON_Mesh> cachedSubDMesh(const std::shared_ptr<const ON_Geometry>& g);
// The mesh a command that works on meshes takes from an object: a mesh object itself, a SubD's display mesh; null for
// anything else.
std::shared_ptr<const ON_Mesh> meshOfObject(const std::shared_ptr<const ON_Geometry>& g);

// Its control points, in the order its vertices are listed (PointsOn); the net's edges between them, by index.
// After g.Transform(xf), when g is a SubD and xf is not a similarity (Scale1D, a gumball's one-way scale): a SubD's
// corner points carry weights that depend on the angle between their sharp edges, and openNURBS leaves them unset when
// the angles change; unset, the SubD is not valid, and the document refused it without a word (the user, 2026-12-26: a
// membrane with a hole "cannot be scaled"). They are worked out again. Nothing for anything else.
void subdAfterTransform(ON_Geometry& g, const ON_Xform& xf);
std::vector<ON_3dPoint> subdControlPoints(const ON_SubD& s);
std::vector<std::pair<int, int>> subdNetEdges(const ON_SubD& s);
// A copy with control point i at points[i]; null when the count does not match.
std::unique_ptr<ON_SubD> subdWithControlPoints(const ON_SubD& s, const std::vector<ON_3dPoint>& points);

// ---- making SubD objects

struct SubDFaceCounts {
    int x = 2, y = 2, z = 2;        // SubDBox (SubDPlane: x and y)
    int around = 8, vertical = 4;   // round shapes; SubDTorus: `vertical` round the tube
    bool quadSphere = true;         // SubDSphere / SubDEllipsoid: QuadSphere (a cube's net) or GlobeSphere (poles)
    int sphereFaces = 2;            // QuadSphere: faces along each side of the cube
    bool caps = true;               // SubDCylinder, SubDCone, SubDTruncatedCone
    bool sharpCorners = true;       // SubDPlane: the smooth form fills the rectangle; else its four corners are rounded
};
// A SubD for a primitive's shape (the same input as the NURBS primitives). The box's control net is the box itself
// (its smooth surface lies inside it, rounded); the round shapes' control points are moved so the smooth surface
// passes through the shape's points. Null when it cannot be made.
std::unique_ptr<ON_SubD> subdForShape(const PrimitiveShape& shape, const SubDFaceCounts& counts);

// ToSubD: a SubD whose control net is the mesh (each mesh face a control face, points at one place joined). With
// `sharp`, the mesh's creases (edges whose faces do not share their points, or turn by more than 60 degrees) are
// creases; otherwise smooth. The corners of its open edges (a point on one face) always stay corners.
std::unique_ptr<ON_SubD> subdFromMesh(const ON_Mesh& mesh, bool sharp, std::string* why = nullptr);
// ToSubD of a polysurface whose faces are all untrimmed four-sided ones (the user, 2026-11-14: a ToNURBS result turned
// back gave a net of tangled triangles): each face sampled on a d x d grid (d the fewest spans any face has, at most 8),
// the grids joined where faces meet, made a SubD and its points moved so the smooth surface runs through the samples.
// Nothing when a face is trimmed.
std::unique_ptr<ON_SubD> subdFromBrep(const ON_Brep& b, bool sharp, std::string* why = nullptr);

// ToNURBS: a SubD that is one open grid of quads gives one NURBS surface (fitted through its limit points, a span per
// face, two when needed; the user, 2026-11-15). Otherwise one NURBS patch per quad of the control net (an n-gon gives n patches, from its first subdivision), joined
// into one polysurface (a closed SubD gives a closed one). A quad whose surroundings are regular gets the exact bicubic
// patch openNURBS gives (ON_SubDFace::GetQuadSurface); others a cubic patch fitted through a grid of limit points.
// `fitted` (if given) counts those. Null with `why`.
//
// Card FORMFIX, `merge` (ToNURBS Merge=Yes): neighbouring patches are joined into larger ones where the surface is one
// smooth piece across them: a rectangle of quads whose exact bicubic patches are spans of one uniform B-spline (their
// 4 x 4 points agree where they overlap, every point inside the rectangle on four faces, no crease inside) becomes one
// surface, a span a quad, its points the net's limit-surface points (exact: the same surface, not a fit). Creases and
// the fitted patches round an extraordinary point stay borders. Our own; openNURBS has no packed-face conversion here.
// `stats` (if given) says how many patches there were and how many faces came out.
struct SubDToBrepStats {
    int patches = 0;   // one per quad (an n-gon's n): what the conversion makes without merging
    int faces = 0;     // the faces of the result
    int merged = 0;    // surfaces made of two or more patches
    int largest = 0;   // the most patches in one surface
};
std::unique_ptr<ON_Brep> subdToBrep(const ON_SubD& s, double tol, int* fitted = nullptr, std::string* why = nullptr, bool merge = false,
                                    SubDToBrepStats* stats = nullptr);

// Each quad of the control net (a net with other faces is subdivided once first) with (N + 1) x (N + 1) points of the limit
// surface over it, N = 2^depth: Q[i][j], i from corner 0 towards corner 1, j from corner 0 towards corner 3 (corners
// anticlockwise seen from outside). `vertex`: numbers shared by quads that meet; `crease[k]`: the edge from corner k on.
struct SubDLimitQuad {
    std::array<unsigned, 4> vertex{};
    std::array<bool, 4> crease{}, corner{};
    std::vector<std::vector<ON_3dPoint>> Q;
};
std::vector<SubDLimitQuad> subdLimitQuads(const ON_SubD& s, int depth);

// The area of a mesh's faces (each quad as two triangles).
double meshFacesArea(const ON_Mesh& m);

}  // namespace dn
