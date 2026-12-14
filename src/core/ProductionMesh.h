// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66E (docs/commands/batch66_jewelry_language.md, "66E" and 66S's MakeReady): the geometry the production checks
// (check jewelry_ready) and MakeReady share. A closed solid as triangles with a grid over them: whether a point is
// inside, how far it is from the surface, where a line crosses it; the volume several solids fill together (overlaps
// counted once); the faces that hang down past an angle (overhangs) and where supports would stand under them; whether
// two solids touch; and a few simple meshes (a tube, a cone, a box) the trees, sprues and supports are made of.
// Everything in model units. Plain C++, no Qt.

#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::production {

// One closed solid as triangles (model units), with a uniform grid of cells listing the triangles in each.
class SolidMesh {
public:
    SolidMesh() = default;
    // From a mesh (quads cut in two).
    explicit SolidMesh(const ON_Mesh& m);
    // A polysurface (its closed mesh at `quality` 0 coarse, 1 medium, 2 fine, as Export meshes it), an extrusion, a mesh
    // or a SubD (its smooth surface); empty for anything else.
    static SolidMesh of(const ON_Geometry& g, int quality = 1);
    // Card 75C: several at once, each as `of` makes it, side by side on a few threads (a piece of hundreds of parts was
    // meshed one after another before its floating parts were looked for). The same geometry given twice is meshed once.
    static std::vector<SolidMesh> ofAll(const std::vector<const ON_Geometry*>& gs, int quality = 1);

    bool empty() const { return m_tris.empty(); }
    const ON_BoundingBox& box() const { return m_box; }
    const std::vector<ON_3dPoint>& points() const { return m_pts; }
    const std::vector<std::array<int, 3>>& triangles() const { return m_tris; }
    // A triangle's unit normal (by its winding: out of a solid whose faces face out) and area.
    ON_3dVector normal(size_t t) const;
    double area(size_t t) const;
    ON_3dPoint centre(size_t t) const;
    double totalArea() const;
    // The volume it encloses (faces facing out: positive).
    double volume() const;
    // Whether the faces face out (a positive volume); turns them when they face in.
    void faceOut();

    // Whether p is inside (crossings along three slightly different lines through p, the majority).
    bool inside(const ON_3dPoint& p) const;
    // Every crossing of the line from p along d (unit): the distance along it and whether the surface faces against
    // the line there (the line goes in). Sorted.
    struct Crossing {
        double t = 0;
        bool entering = false;
        size_t triangle = 0;
    };
    std::vector<Crossing> crossings(const ON_3dPoint& p, const ON_3dVector& d, double maxT = std::numeric_limits<double>::infinity()) const;
    // The nearest distance from p to the surface (the nearest point and its triangle when asked).
    // Card 75C: `within` given, a surface no nearer than that is not looked for (infinity comes back instead).
    double distance(const ON_3dPoint& p, ON_3dPoint* nearest = nullptr, size_t* triangle = nullptr,
                    double within = std::numeric_limits<double>::infinity()) const;

    // Whether some of the surface lies within `tol` of p (only the cells round p are looked at).
    bool within(const ON_3dPoint& p, double tol) const;

    // Moved, turned or scaled (the grid made again).
    void transform(const ON_Xform& xf);
    // As an ON_Mesh (faces facing out, normals computed).
    ON_Mesh toMesh() const;

private:
    std::vector<ON_3dPoint> m_pts;
    std::vector<std::array<int, 3>> m_tris;
    ON_BoundingBox m_box;
    // The grid.
    int m_n[3] = {0, 0, 0};
    double m_cell = 0;
    std::vector<std::vector<int>> m_cells;
    // Triangles met in one query (a stamp each, not a fresh array every query).
    mutable std::vector<unsigned> m_seen;
    mutable unsigned m_stamp = 0;
    unsigned nextStamp() const;
    void build();
    int cellIndex(int i, int j, int k) const { return (k * m_n[1] + j) * m_n[0] + i; }
    void cellOf(const ON_3dPoint& p, int& i, int& j, int& k) const;
};

// The volume several solids fill together (where they overlap, once), sampled along lines `spacing` apart (0: about
// 160 lines across the larger side).
double unionVolume(const std::vector<const SolidMesh*>& solids, double spacing = 0);

// Whether two solids touch or overlap (a point of one inside the other or within `tol` of its surface).
bool touching(const SolidMesh& a, const SolidMesh& b, double tol);
// The solids that hang together (touching), as groups of indices, largest first.
std::vector<std::vector<int>> touchingGroups(const std::vector<const SolidMesh*>& solids, double tol);

// Faces hanging down more than `limitDeg` from the vertical (a horizontal ceiling is 90): those a printer cannot build
// in the air. Faces within `bedTol` of the bed (`bed`, along `up`; NaN: this mesh's lowest point) are left out.
struct Overhang {
    double area = 0;          // of the faces past the limit
    double worstDeg = 0;      // the steepest (90: facing straight down)
    ON_3dPoint worst;         // the middle of the largest region
    double worstRegionArea = 0;
    int regions = 0;          // separate patches
    std::vector<size_t> triangles;
};
Overhang overhangs(const SolidMesh& m, const ON_3dVector& up, double limitDeg, double bedTol, double bed = NAN);

// Wall samples: about `target` points spread over the surface (a fine mesh's triangles taken in turn, each standing
// for those skipped; a coarse one's large triangles cut into a grid), each with its face's normal and the area it
// stands for, and the ray from it straight in to the far side (t NaN: it met nothing squarely, running along a wall).
struct WallRay {
    ON_3dPoint p;
    ON_3dVector n;
    double t = NAN, area = 0;
};
std::vector<WallRay> wallRays(const SolidMesh& m, size_t target = 1500);
// The thinnest and thickest wall, where, and the share of the surface under `thinBelow` (rays under `ignoreBelow`
// are faces doubled inside the solid, not walls, and left out).
struct WallStats {
    bool measured = false;
    double thinnest = 0, thickest = 0, thinShare = 0;
    ON_3dPoint at;
};
WallStats wallStats(const std::vector<WallRay>& rays, double thinBelow, double ignoreBelow = 0);

// Supports: columns straight down from where the solids hang over the air (faces past `limitDeg`) to the bed (`bedZ`)
// or to a solid below, one every `spacing` (across the up direction, world z).
struct Support {
    ON_3dPoint top, bottom;   // top: where it meets the overhang; bottom: on the bed or a part below
    bool onPart = false;      // stands on a part, not the bed
};
std::vector<Support> supportsUnder(const std::vector<const SolidMesh*>& solids, double limitDeg, double spacing, double bedZ, double minHeight);

// Simple closed meshes, faces facing out.
ON_Mesh tubeMesh(const ON_3dPoint& a, const ON_3dPoint& b, double radiusA, double radiusB, int sides = 16);
ON_Mesh boxMesh(const ON_BoundingBox& b);
// Several meshes put in one (not joined: shells side by side, as a slicer reads them).
ON_Mesh appendMeshes(const std::vector<const ON_Mesh*>& meshes);

// A rough point-in-polygon and polygon area for the 2D layouts.
double polygonArea(const std::vector<ON_2dPoint>& poly);
bool insidePolygon(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p);

}  // namespace dn::production
