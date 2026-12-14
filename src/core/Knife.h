// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Knife and KnifeProject (docs/commands/knife.md): a cut along a path of points across a polygon net, a SubD's control
// net or a mesh's faces (as a net, core/MeshExtrudePatch.h meshNetOf). Written from the idea of a knife tool only (a
// path clicked across faces, cut where the screen line between two points crosses them); no other program's code.
//
// How a cut is worked out: each piece of the path, from one point to the next, lies in a plane through both points and
// the way the view looks (a perspective view: through the eye). That plane crosses the net's faces in short pieces from
// edge to edge; the way from the first point to the next along them (the shortest, faces turned from the viewer
// costing more) is the cut on the surface. With Through the plane's pieces between the two points' sight lines on every
// other face are cut too (the back of the object). Each point put on an edge goes into every face using that edge (no
// cracks); points already near (an edge's end, another cut's point) are used again.

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "core/Make2D.h"
#include "core/SubDNet.h"

namespace dn {

// Where a point of the path lies on the net.
struct KnifeSpot {
    enum class Kind { None, Vertex, Edge, Face };
    Kind kind = Kind::None;
    int v = -1;          // Vertex: the point
    int a = -1, b = -1;  // Edge: its ends
    double t = 0;        // Edge: 0 at a, 1 at b
    int f = -1;          // Face (inside it); for Vertex and Edge a face next to it
    ON_3dPoint at = ON_3dPoint::UnsetPoint;
    explicit operator bool() const { return kind != Kind::None; }
};

// How the path is seen: a parallel view (all sight lines along `forward`) or a perspective one (from `eye`). Unset:
// no view (typed points); each piece's plane then stands on the surface (along the mean of the normals at its ends).
struct KnifeView {
    bool set = false, perspective = false;
    ON_3dPoint eye = ON_3dPoint::Origin;
    ON_3dVector right = ON_3dVector::XAxis, up = ON_3dVector::YAxis, forward = -ON_3dVector::ZAxis;
    double focal = 1;
    // Where a point shows in the view's own plane (right and up; a perspective view divided by depth).
    ON_2dPoint screen(const ON_3dPoint& p) const;
    // The sight line through a place of that plane, starting as far back as `like` starts (its direction forward).
    ON_Line rayAt(const ON_2dPoint& s, const ON_Line& like) const;
    // The way the view looks at p.
    ON_3dVector lookAt(const ON_3dPoint& p) const;
    // The view moved by a transform (a symmetric copy's).
    KnifeView transformed(const ON_Xform& x) const;
};
KnifeView knifeView(const Make2DView& v);
// A parallel view looking along `dir` (KnifeProject's projection).
KnifeView knifeViewAlong(const ON_3dVector& dir);

// The size used for "near" on a net: its bounding box's diagonal.
double knifeNetSize(const SubDNet& net);

// The spot a sight line meets first (faces in `skipFaces` passed over): a vertex within `vertexPx` pixels of the line,
// else a point on an edge within `edgePx` (with `midpoint`, the middle of the edge's side when within `midPx`), else the
// face's point there. `pixel`: the size of one pixel at a point (model units); 0 when not known (a small share of the
// net's size then). None when it meets no face.
struct KnifePick {
    bool midpoint = true;
    bool snapParts = true;  // false: the face's point only, then an edge it lies on (the angle constraint)
    double vertexPx = 10, edgePx = 8, midPx = 14;
};
KnifeSpot knifeRayPick(const SubDNet& net, const ON_Line& ray, const std::function<double(const ON_3dPoint&)>& pixel,
                       const KnifePick& how, double* depth = nullptr);
// The spot of a typed point: the nearest place on the net, a vertex or an edge when within `tol` of one. `off` gets how
// far the point was from the net.
KnifeSpot knifeLocate(const SubDNet& net, const ON_3dPoint& p, double tol, double* off = nullptr);
// The middle of the side of face f that the edge a-b lies on (a side may have points put on it: faceCorners), as a
// spot: on a-b, or at a point already there.
KnifeSpot knifeSideMiddle(const SubDNet& net, int f, int a, int b);
// The angle constraint: the sight line moved so that, seen in `view`, the line from `from` to it turns in steps of
// `stepDegrees` (the length along the new direction kept as the cursor's).
ON_Line knifeAngleRay(const KnifeView& view, const ON_3dPoint& from, const ON_Line& ray, double stepDegrees);

// A cut worked out, not yet made: pieces across faces, each from the face's edge (or corner) to its edge, through the
// points clicked inside the face; and loops lying wholly inside one face.
struct KnifeNode {
    enum class Kind { Vertex, Edge, Inner };
    Kind kind = Kind::Inner;
    int v = -1, a = -1, b = -1;  // Edge: a < b, t from a
    double t = 0;
    int id = -1;  // Inner: which inner point (shared by the pieces through it)
    ON_3dPoint at;
};
struct KnifeChord {
    int face = -1;  // the face it crosses (in the net it was worked out on)
    std::vector<KnifeNode> nodes;
};
struct KnifePlan {
    std::vector<KnifeChord> chords;
    std::vector<std::pair<int, std::vector<KnifeNode>>> holes;  // (face, a closed loop of inner points)
    int dropped = 0;    // pieces left out: a path's end inside a face (nothing to cut to)
    int blocked = 0;    // pieces from one point to the next with no way across the surface
    std::string why;
    // What the preview draws: the cut lines and the points the cut makes.
    std::vector<std::vector<ON_3dPoint>> lines() const;
    std::vector<ON_3dPoint> dots() const;
    bool empty() const { return chords.empty() && holes.empty(); }
};
struct KnifeSettings {
    bool through = false;    // the plane's pieces on the far side too
    bool keepInner = true;   // points inside faces kept (KnifeProject on a SubD: off, the cut runs straight edge to edge)
};
KnifePlan planKnife(const SubDNet& net, const std::vector<KnifeSpot>& path, bool closed, const KnifeView& view,
                    const KnifeSettings& how);

// The plan made on the net. `tol`: points nearer than this are one. Gives the new points and edges (net indices) and
// the faces made or cut; false with `why` when nothing could be cut or the cut would leave the net broken (then the
// net is as it was).
struct KnifeMade {
    std::vector<int> points, faces;
    std::vector<std::pair<int, int>> edges;
    int skipped = 0;  // pieces that found no face to cut (crossing another piece, or along an edge)
};
bool applyKnife(SubDNet& net, const KnifePlan& plan, double tol, KnifeMade& made, std::string& why);

// The whole cut: the plan and its making, with the symmetric copies' paths (each transform in `copies`: the path moved
// by it and cut too, unless it lies on itself). Says what was done in `report`.
bool knifeCut(SubDNet& net, const std::vector<KnifeSpot>& path, bool closed, const KnifeView& view, const KnifeSettings& how,
              const std::vector<ON_Xform>& copies, KnifeMade& made, std::string& report, std::string& why);

// A mesh of a cut net: three- and four-sided (convex) faces as they are, others in triangles (cut by ears, so faces
// that are not convex come out right) grouped as one n-gon; sharp where faces meet at more than 60 degrees.
// Card 75B (L88): with `source` (the mesh that was cut), each corner takes the texture coordinates, surface parameters
// and vertex colours of the place it lies on in the source face it came from (interpolated across that face's
// triangle), so a cut keeps UVs and colours; a vertex where the corners differ (a UV seam) is split.
ON_Mesh knifeMeshOfNet(const SubDNet& net, const ON_Mesh* source = nullptr);

// Knife's and KnifeProject's remembered options back to their defaults (tests).
void knifeResetOptions();

}  // namespace dn
