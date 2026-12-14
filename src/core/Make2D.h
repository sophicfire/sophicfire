// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Make2D (docs/commands/make2d.md): a flat line drawing of objects as seen in a view: their edges, their outlines
// (silhouettes) and curves, split where something hides them, laid flat in the world xy plane.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct Make2DView {
    std::string name = "Top";
    bool perspective = false;
    ON_3dPoint eye = ON_3dPoint::Origin;         // a perspective view's eye; a parallel view's: any point on its axis
    ON_3dVector right = ON_3dVector::XAxis;      // unit; the drawing's x
    ON_3dVector up = ON_3dVector::YAxis;         // unit; the drawing's y
    ON_3dVector forward = -ON_3dVector::ZAxis;   // unit; the way the view looks
    double focal = 1;                            // perspective: drawing units per unit of slope (sizes come out
                                                 // as they are at this distance from the eye)
    // How much the viewport shows (SelVisible, RevCloud's arc length), 0 when not known: the half width and height of
    // what it shows round `center` (a point in the middle of the window), across `right` and `up`; for a perspective
    // view, at center's distance from the eye (nearer, less; further, more).
    ON_3dPoint center = ON_3dPoint::UnsetPoint;
    double halfWidth = 0, halfHeight = 0;
    // The standard parallel views: Top, Front, Right (and the like for Bottom, Back, Left).
    static Make2DView standard(const std::string& name);
};

struct Make2DOptions {
    bool hidden = false;    // also the hidden lines
    bool tangents = true;   // edges between faces that meet smoothly
    bool structure = false; // structure lines: the isocurves at the surfaces' knots, as the viewports show them
    // Card 41B (docs/commands/diagram.md): a mesh's outline in this view too (edges between a face turned to the viewer
    // and one turned away), so a smooth mesh or SubD gets its silhouette without its triangle edges. Off for Make2D.
    bool meshOutlines = false;
    // Clipping drawings (docs/commands/clipping_drawings.md): only what lies where every one of these is <= 0 is drawn
    // and hides anything (the part a clipping plane keeps, up to a depth); empty: everything.
    std::vector<ON_PlaneEquation> keep;
    // Regions hiding what lies behind them (a section's cut faces, which the clipped objects no longer have): each one a
    // set of closed loops in 3d, flat and facing the view (even-odd: a loop inside another is a hole).
    std::vector<std::vector<std::vector<ON_3dPoint>>> covers;
    // Objects that hide what lies behind them but draw no lines of their own (a diagram's context blocks in front of
    // its subject, the user 2026-11-27: "这个前后叠加次序对吗？"). What they hide is dropped, not drawn as hidden: a
    // hidden line is the objects' own back edge. Surfaces, polysurfaces and meshes.
    std::vector<std::shared_ptr<const ON_Geometry>> occluders;
    // Called now and then with how far the work has got (0..1); false stops it (Make2DResult::stopped).
    std::function<bool(double)> progress;
    // Card 59D2 (line weights for curved forms): say what each visible line is (Make2DResult::visibleKind, ::visibleSource,
    // ::visibleOuter). With it on, mesh edges folding between softAngle and 30 degrees come out too, as MeshSoft (left
    // out otherwise); brep edges folding less than softAngle (but more than tangent) are SoftEdge.
    bool kinds = false;
    double softAngle = 12;
};

// Card 59D2: what a visible line is.
enum class Make2DLine {
    Curve,       // a curve object, a structure line
    Outline,     // a surface's or a mesh's outline (where it turns away from the viewer)
    Edge,        // a brep edge where its faces fold (more than softAngle)
    SoftEdge,    // a brep edge where they nearly meet smoothly
    Boundary,    // a naked edge, a mesh's boundary
    MeshCrease,  // a mesh edge folding more than 30 degrees
    MeshSoft,    // a mesh edge folding between softAngle and 30 degrees (only with kinds on)
};

struct Make2DResult {
    std::vector<std::unique_ptr<ON_Curve>> visible, hidden;  // in the world xy plane, in the view's own place
    ON_BoundingBox box;                                       // round all of them
    bool stopped = false;                                     // Make2DOptions::progress said stop: nothing made
    // Card 59D2, with Make2DOptions::kinds: per visible line, what it is, the object it came from (its index in the
    // objects given) and whether it lies on the drawing's outer silhouette (nothing of the objects on one side of it).
    std::vector<Make2DLine> visibleKind;
    std::vector<int> visibleSource;
    std::vector<char> visibleOuter;
};

// The drawing of `objects` (surfaces and polysurfaces, meshes, curves) seen in `view`. They hide one another; nothing
// else does.
Make2DResult make2D(const std::vector<std::shared_ptr<const ON_Geometry>>& objects, const Make2DView& view,
                    const Make2DOptions& options, double tol);

}  // namespace dn
