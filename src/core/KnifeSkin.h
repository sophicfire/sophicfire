// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// What the Knife is seen on (docs/commands/knife.md, decision 3 as changed on 2026-12-12): a net's points and edges as
// the object shows them. A SubD shown smooth: its nodes (the limit points of the control points) and structure lines
// (the limit curves under the control edges); a SubD shown as its control net, or a mesh: the points and edges
// themselves. Either way a place on it is a KnifeSpot of the net, at the same parameter along the edge, so the same
// node or the same place along a line gives the same cut whichever way the object is shown.

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "core/Knife.h"
#include "core/SubDSmoothEdit.h"

namespace dn {

struct KnifeSkin {
    struct Line {
        ON_3dPoint middle = ON_3dPoint::Origin;  // of its box, and half its diagonal: far lines are passed over
        double radius = 0;
        int a = -1, b = -1;           // the edge's ends, a < b
        int face = -1;                // a face using it
        std::vector<ON_3dPoint> pts;  // from a to b at even steps of the parameter
        ON_3dPoint at(double t) const;
    };
    bool smooth = false;
    int levels = 0;                   // the smooth surface's, as drawn
    std::vector<ON_3dPoint> nodes;    // per point of the net
    std::vector<Line> lines;
    std::map<std::pair<int, int>, int> lineOf;
    // The surface that hides what lies behind it: triangles, sorted by the net's faces (face f: from[f] to from[f + 1]).
    std::vector<ON_3dPoint> pts;
    std::vector<std::array<int, 3>> triangles;
    std::vector<int> from;
    std::vector<ON_BoundingBox> boxes;
    ON_BoundingBox box;
    double size = 1;

    // Where a spot of the net shows.
    ON_3dPoint seen(const SubDNet& net, const KnifeSpot& s) const;
    // The place on the net of a point on face f's part of the smooth surface (the point itself when not smooth).
    ON_3dPoint onNet(const SubDNet& net, int f, const ON_3dPoint& p) const;

private:
    const FaceLimit& faceOf(const SubDNet& net, int f) const;
    mutable std::map<int, FaceLimit> m_faces;  // made when a point inside a face is asked for
};
// The skin of `net` (the object's `geometry` as a net): the smooth surface as drawn with `smooth`.
KnifeSkin knifeSkin(const SubDNet& net, const std::shared_ptr<const ON_Geometry>& geometry, bool smooth);

struct KnifeAim {
    bool midpoint = true;   // the middle of an edge (or of the side it lies on) takes a pick near it
    bool inFace = false;    // a point inside a face allowed (Option held, InFace=Yes)
    double angle = 0;       // the piece from `last` held to steps of this many degrees as seen in the view (0: free)
    ON_3dPoint last = ON_3dPoint::UnsetPoint;  // where the last point shows
    // Pixels. A node or a line within these is taken at once; without inFace, the nearest line round the face under the
    // cursor up to `reachPx`, farther off nothing.
    double nodePx = 10, linePx = 8, middlePx = 14, reachPx = 32;
};
// The spot under a sight line: a node, else a place on a line, else (inFace) a place inside the face there. Nodes and
// lines behind the surface are passed over. None when nothing is near enough. `depth` gets how far along the line the
// surface lies (1e300 when it misses it), `gap` how many pixels off the spot is.
KnifeSpot knifeAim(const SubDNet& net, const KnifeSkin& skin, const KnifeView& view, const ON_Line& ray,
                   const std::function<double(const ON_3dPoint&)>& pixel, const KnifeAim& how, double* depth = nullptr, double* gap = nullptr);

// What the cut will look like where the object is shown: the new edges and points of the net cut by Knife (`cut`,
// `made`: knifeCut's), on the smooth surface after the cut when the skin is smooth.
struct KnifeLook {
    std::vector<std::vector<ON_3dPoint>> lines;
    std::vector<ON_3dPoint> dots;
};
KnifeLook knifeLook(const SubDNet& cut, const KnifeMade& made, const KnifeSkin& skin);

}  // namespace dn
