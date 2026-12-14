// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 72G (docs/commands/batch72_node_ecosystem.md, 72G 网格工艺和结构网): mesh craft and structural nets, without Qt.
// The ideas are the public descriptions of mesh add-ons (subdivision schemes, weaving, faceting, reciprocal frames,
// Chebyshev nets, unfolding with glue tabs) and the textbook methods named at each function; the code is our own.
//
// Part 1, craft on a mesh: Butterfly subdivision, crystals, chiselled facets, hair, pores, weaving (continuous, chain
// link, thatch). Part 3: unfolding a mesh into flat pieces with glue tabs. Part 4: n-gon planarisation and a lattice
// between two meshes. The structural nets (part 2) are in StructNets.h. Loop, Doo-Sabin, Sierpinski, face frames
// (a window in each face), bevelled edges, thickening and the dual were there already (PolyMesh.h, mesh.* nodes).

#include <string>
#include <vector>

#include "core/PolyMesh.h"
#include "opennurbs.h"

namespace dn::nodes::craft {

// ---- shared helpers
// A small seeded random source (the same numbers for the same seed on every machine).
struct Rand {
    unsigned long long s;
    explicit Rand(long long seed) : s(0x9E3779B97F4A7C15ull ^ (unsigned long long)(seed * 2654435761LL + 1)) { next(); }
    unsigned long long next()
    {
        s ^= s >> 12, s ^= s << 25, s ^= s >> 27;
        return s * 2685821657736338717ull;
    }
    double uniform() { return double(next() >> 11) / 9007199254740992.0; }  // [0, 1)
    double range(double a, double b) { return a + (b - a) * uniform(); }
};

// The mean edge length of a mesh (0 with no edges).
double meanEdge(const PolyMesh& pm);
// Each face cut into triangles (n-gons by their fan round the centre or by ears; quads along the shorter diagonal).
// Parents kept.
PolyMesh trianglesOf(const PolyMesh& pm);
// Split triangles at their edges' midpoints (no point moves) until the mean edge is at most `edge`, or until about
// `maxFaces`. Returns how many levels it took.
int refineTo(PolyMesh& pm, double edge, double maxFaces);
// Unit normals at the points (area weighted).
std::vector<ON_3dVector> normalsAt(const PolyMesh& pm);

// A profile swept along a polyline: `ups` (one per point, or empty: any) sets the profile's y axis, its x axis across.
// `closed`: the polyline is a loop (its last point not repeated). Profiles are closed polygons in (x across, y up).
void sweep(ON_Mesh& out, const ON_Polyline& line, const std::vector<ON_3dVector>& ups, const std::vector<ON_2dPoint>& profile, bool closed,
           const std::vector<double>& scale = {});
// A round profile of `sides` corners, radius r.
std::vector<ON_2dPoint> roundProfile(double r, int sides);
// A flat rectangle width × thickness (x across, y up).
std::vector<ON_2dPoint> ribbonProfile(double width, double thickness);
// Smooth a polyline by Catmull-Rom, `per` points a segment (closed: a loop).
ON_Polyline smoothPolyline(const ON_Polyline& p, int per, bool closed);

// ---- part 1: subdivision and ornament
// Butterfly subdivision (Dyn, Levin and Gregory 1990, with Zorin, Schröder and Sweldens' 1996 rules round points that do
// not have six neighbours, and the four-point rule along open edges): interpolating, every old point stays, each
// triangle becomes four. Other faces are cut into triangles first.
PolyMesh butterfly(const PolyMesh& pm, int levels);

struct CrystalOptions {
    double height = 1;      // the crystal's body above the face
    double inset = 0.25;    // its foot, a share of the way from the face's corners to its centre
    double tip = 0.6;       // the point above the body, a share of the height
    double randomness = 0.5;  // 0: all alike; 1: heights from 0 to twice, tips leaning, some faces left bare
    long long seed = 1;
};
// A crystal standing on each face: a ring round the face (the foot), a prism of the face's shape tapering up, and a
// pointed tip, its height per face (`heights`, one per face or one for all). The faces left bare stay as they were.
PolyMesh crystallise(const PolyMesh& pm, const std::vector<double>& heights, const CrystalOptions& o, int* bare = nullptr);

// Chiselled facets (a hammered or cut-stone finish): seeds about `size` apart over the mesh, each a flat plane tangent
// there; each point moves along its normal to the nearest of the planes round it (the lowest on a convex form), so the
// surface becomes many flat facets with crisp edges. `depth` 0..1 blends from the mesh (0) to full facets (1). The mesh
// is refined first so a facet has points to be flat with (about six edges a facet).
PolyMesh facet(const PolyMesh& pm, double size, double depth, long long seed, int* seeds = nullptr, int* levels = nullptr);

struct HairOptions {
    int count = 500;        // strands in all, spread by area
    double length = 1;
    double gravity = 0.3;   // how far each strand droops (0 straight out, 1 hanging)
    double curl = 0;        // turns along a strand
    double randomness = 0.3;
    int segments = 8;
    long long seed = 1;
};
// Strands grown from the surface: from random places (by area), along the normal, drooping under gravity and curling.
std::vector<ON_Polyline> hair(const PolyMesh& pm, const HairOptions& o);

// Pores: round pits `radius` across and `depth` deep at random places about `spacing` apart (dart throwing), the mesh
// refined first so a pit has points to sink.
PolyMesh pores(const PolyMesh& pm, double radius, double depth, double spacing, long long seed, int* count = nullptr, int* levels = nullptr);

enum class WeaveStyle { Continuous, Chain, Thatch };
struct WeaveOptions {
    WeaveStyle style = WeaveStyle::Continuous;
    double width = 0;       // a ribbon's width, a link's wire radius × 2, a straw's thickness (0: from the mesh)
    double thickness = 0;   // a ribbon's thickness (0: a fifth of its width)
    double lift = 0;        // how far strands pass over and under (0: from the thickness)
    int straws = 12;        // thatch: straws a face
    double length = 0;      // thatch: a straw's length (0: twice a face across)
    ON_3dVector down = ON_3dVector(0, 0, -1);  // thatch: which way the straws hang where the face is level
    long long seed = 1;
};
struct WeaveResult {
    std::vector<ON_Polyline> strands;  // centre lines
    std::vector<bool> closed;          // per strand: a loop
    std::vector<int> family;           // per strand: 0, 1 (the two ways), 2 (links round faces), 3 (links across edges)
    ON_Mesh solid;                     // ribbons, links or straws as one mesh
    int clashes = 0;                   // continuous: faces where over and under could not alternate (odd rings)
    int stopped = 0;                   // continuous: strands that stopped at a face not a quad
};
// Weaving over a mesh's faces. Continuous: ribbons through the middles of opposite edges of each quad, two ways, passing
// over and under each other at the faces' centres (faces coloured like a chequerboard), smooth and closing where they
// come round. Chain: chain mail, a ring lying in each face and a standing ring across each inner edge through the two.
// Thatch: overlapping straws laid down the slope on each face.
WeaveResult weave(const PolyMesh& pm, const WeaveOptions& o);

// ---- part 3: unfolding for making
struct UnfoldOptions {
    double maxAngle = 25;   // degrees: a piece's faces turn at most this far from its first face
    int maxFaces = 0;       // a piece's faces at most (0: no limit)
    std::vector<double> weights;  // per face (empty: none): a piece prefers to keep faces of like weight together
    double weightScale = 1; // degrees of turn one unit of weight difference counts as
    double tab = 0;         // glue tab width (0: from the mesh, a quarter of the mean edge); < 0: no tabs
    double spacing = 0;     // between pieces laid out (0: from the mesh)
    double sheetWidth = 0;  // 0: about square
};
struct UnfoldPiece {
    std::vector<int> faces;                    // faces of the mesh in this piece
    ON_Mesh flat;                              // its faces flat, laid out (z 0)
    std::vector<ON_Polyline> outline;          // what is cut: the piece's edge with its tabs (closed loops; the first the outer)
    std::vector<ON_Line> folds;                // valley and mountain lines (edges kept whole whose faces are not flat to each other)
    std::vector<bool> mountain;                // per fold: the faces fold away from the printed side
    std::vector<ON_Polyline> tabs;             // the glue tabs (open: the edge's two ends and the tab's two outer corners)
    std::vector<std::pair<ON_3dPoint, std::string>> labels;  // edge numbers where pieces meet (same number on both)
    double stretch = 0;                        // the largest gap where a cut inside the piece opens (0: one flat sheet)
};
struct UnfoldResult {
    std::vector<UnfoldPiece> pieces;
    std::vector<int> pieceOf;  // per mesh face
    int cuts = 0;              // edges cut (each with one tab and a number)
    int overlaps = 0;          // faces a piece could not take without overlapping itself (they started other pieces)
    int tabless = 0;           // cut edges where a tab would lie over a piece on either side (glued edge to edge)
    std::string why;
};
// The mesh split into pieces that each unfold flat in one piece without overlapping (grown face by face from the
// flattest places, a face joining a piece across its least folded edge while it stays within the angle, the size and
// does not overlap what is laid), unfolded across those edges (each face keeps its size: no stretch), glue tabs on one
// side of each cut edge, numbers on both sides, laid out in rows (FlatLayout).
UnfoldResult unfold(const PolyMesh& pm, const UnfoldOptions& o);

// ---- part 4: dual, n-gon planarisation, lattices
struct PlanarizeReport {
    int iterations = 0;
    double worstBefore = 0, worst = 0;  // the largest distance of a face's corner from its best plane
    std::vector<double> perFace;
};
// Every face made flat (any number of corners): each round every face's best plane (least squares) is found and its
// corners projected on it; each point goes to the average of its projections, pulled back towards where it started by
// `closeness` (0..1); `fixBorders` keeps the open edges' points. Stops when every face is within `tol` or after
// `iterations`.
PolyMesh planarize(const PolyMesh& pm, int iterations, double closeness, bool fixBorders, double tol, PlanarizeReport* rep = nullptr);
// The plane nearest the points (least squares): its normal the direction of least spread.
ON_Plane bestPlane(const std::vector<ON_3dPoint>& p);

enum class LatticePattern { Vertical, Cross, Pyramid, Octet };
struct LatticeResult {
    std::vector<ON_Line> struts;
    std::vector<ON_3dPoint> nodes;
    ON_Mesh solid;   // struts as tubes and balls at the nodes (empty when the radius is 0)
    bool matched = false;  // the two meshes had the same points (else B's nearest points were used)
};
// A lattice in the space between two meshes (a skin and its inner skin, a mesh and its offset): `layers` layers of cells
// between them, each cell the face's shape; Vertical: the edges and posts; Cross: an X in each side; Pyramid: the face's
// centre half way up tied to its corners above and below; Octet: both. Meshes with the same points pair point by point;
// otherwise each point of A pairs with B's nearest point.
LatticeResult latticeBetween(const PolyMesh& a, const PolyMesh& b, int layers, LatticePattern pattern, double radius);

}  // namespace dn::nodes::craft
