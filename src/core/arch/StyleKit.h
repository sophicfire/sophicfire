// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 49B (docs/commands/style_components.md): the small solid kit the style components are made with. A component is
// a handful of closed polyhedra (planar faces, straight edges), each in a material group ("stone", "timber", "tile",
// "glass" ...), written in the component's own frame (x along the wall, y out towards
// the viewer, z up; lengths already in model units) and placed by a frame of the model. Planar faces keep a full
// classical portico or a Chinese hall light enough to orbit: no trimming by intersection, no fillets; a fluted shaft is
// a ring of planar strips, a dome a stack of rings. Shapes that are better exact (a 47C rose window's bars) come in as
// ready breps. Plain C++ and openNURBS, no Qt.

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::arch::kit {

struct V2 {
    double x = 0, y = 0;
};
using Ring2 = std::vector<V2>;

// A face: its outer loop and holes, as indices into the polyhedron's points (either way round: the kit turns them).
struct Face {
    std::vector<int> outer;
    std::vector<std::vector<int>> holes;
};
// A closed polyhedron. Faces may be given either way round as long as they agree with each other: the kit turns the
// whole solid outwards (by its signed volume) when it is placed.
struct Poly {
    std::vector<ON_3dPoint> p;
    std::vector<Face> f;
    int add(const ON_3dPoint& q)
    {
        p.push_back(q);
        return int(p.size()) - 1;
    }
};

// Where a component stands in the model: its origin and its three axes (x along, y out, z up; any lengths, a mirror is
// allowed).
struct Place {
    ON_3dPoint o = ON_3dPoint::Origin;
    ON_3dVector x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    ON_3dPoint at(const ON_3dPoint& l) const { return o + x * l.x + y * l.y + z * l.z; }
    ON_3dVector dir(const ON_3dVector& l) const { return x * l.x + y * l.y + z * l.z; }
    // A place inside this one: origin and axes given in this place's frame.
    Place inside(const ON_3dPoint& lo, const ON_3dVector& lx, const ON_3dVector& ly, const ON_3dVector& lz) const;
    Place moved(const ON_3dPoint& lo) const { return inside(lo, ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1)); }
};

// What a component is made of: closed solids by material group (and whole breps, already placed).
class Kit {
public:
    Place place;            // where the next shapes go (local coordinates are in it)
    std::string group = "main";
    int sides = 16;         // round things: sides of a full turn (the detail level sets it)

    // A box between two corners (local).
    void box(const ON_3dPoint& lo, const ON_3dPoint& hi);
    // A box from a corner and three edge vectors (local).
    void box(const ON_3dPoint& o, const ON_3dVector& u, const ON_3dVector& v, const ON_3dVector& w);
    // A polygon with holes in the plane (o, u, v) (local) pushed along `dir`.
    void extrude(const ON_3dPoint& o, const ON_3dVector& u, const ON_3dVector& v, const Ring2& outer, const std::vector<Ring2>& holes,
                 const ON_3dVector& dir);
    // Rings stacked up: ring k (points in the plane, round the axis) at height z[k] on the axis through `c` along `axis`
    // (local; `xdir` is the rings' x). Every ring has the same number of points; a ring of one point is an apex. Caps
    // close the ends.
    void stack(const ON_3dPoint& c, const ON_3dVector& axis, const ON_3dVector& xdir, const std::vector<double>& z, const std::vector<Ring2>& rings);
    // A solid of revolution about the local z axis through `c`: profile (radius, height) from the bottom up, `n` sides
    // (0: the kit's), turned by `phase` radians. A radius of 0 is a point on the axis.
    void lathe(const ON_3dPoint& c, const std::vector<V2>& profile, int n = 0, double phase = 0);
    // The same about any axis.
    void latheAxis(const ON_3dPoint& c, const ON_3dVector& axis, const ON_3dVector& xdir, const std::vector<V2>& profile, int n = 0, double phase = 0);
    // A round (or n-sided) bar from a to b.
    void tube(const ON_3dPoint& a, const ON_3dPoint& b, double r, int n = 0);
    // A section (a, b) swept along a polyline lying in a plane of normal K: at each corner the section stands in the
    // mitre plane; a is the offset to the left of the path's direction seen along -K (to the right when `right`), b the
    // distance along K. Closed paths make a ring; open ones are capped.
    void sweep(const std::vector<ON_3dPoint>& path, bool closed, const Ring2& section, const ON_3dVector& K, bool right = false);
    // A polyhedron given in local coordinates.
    void poly(Poly p);
    // A ready brep already in the model (taken over).
    void brep(std::unique_ptr<ON_Brep> b);

    // The solids by group, placed in the model.
    const std::map<std::string, std::vector<Poly>>& solids() const { return solids_; }
    std::map<std::string, std::vector<std::unique_ptr<ON_Brep>>>& breps() { return breps_; }
    int solidCount() const;
    int faceCount() const;
    void clear();

private:
    std::map<std::string, std::vector<Poly>> solids_;
    std::map<std::string, std::vector<std::unique_ptr<ON_Brep>>> breps_;
};

// A polyhedron's signed volume (positive when its faces look out).
double signedVolume(const Poly& p);
// Faces turned so the solid looks out.
void orient(Poly& p);
// A polyhedron's planar faces appended to a brep: shared edges are one edge (mated), each face a plane trimmed by its
// loops; a face that is not flat (beyond a millionth of its size) is split into triangles. The faces added.
int appendPoly(ON_Brep& B, const Poly& p);
// Marks a brep as made of facets: the viewport then leaves out the edges between facets meeting at less than 25
// degrees (core/Picking.cpp wireCurves), so a fluted shaft or a dome shows its outline, not its seams.
void markFacets(ON_Brep& b);
// Every solid of a group into one brep (null when there are none; marked as facets).
std::unique_ptr<ON_Brep> groupBrep(const Kit& k, const std::string& group);

// ---- 2D helpers
// Points round a circle (n, from angle a0).
Ring2 circle(double r, int n, double a0 = 0);
Ring2 rect(double x0, double y0, double x1, double y1);
double area(const Ring2& r);
// A polyline's points along an arc (centre, radius, start and signed sweep in radians), `n` pieces (n + 1 points).
std::vector<V2> arcPoints(V2 c, double r, double a0, double sweep, int n);

}  // namespace dn::arch::kit
