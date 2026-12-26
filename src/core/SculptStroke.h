// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SculptStroke (docs/commands/sculpt_ai.md, card SCULPT-AI-A): one brush stroke put on an object at points given in
// model coordinates, its amount in model units, answered with a report of what it did: how far the surface went along
// the normals it had before the stroke (with a sign: out or in), how much volume that added or took, where. Made for AI
// clients, which cannot drag a mouse and cannot judge a stroke from "1 stroke".
//
// The brushes are Sculpt's own (core/Sculpt.h): the stroke is turned into the same dabs. What is added here is where
// the dabs go (the given points, brought onto the surface and joined along it, or left where they are in space), the
// strength found for an asked depth (tried on a copy of the net), and the measuring.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Sculpt.h"

namespace dn {

struct SculptStrokeRequest {
    SculptBrush brush = SculptBrush::Clay;
    double radius = 0;  // model units, more than 0
    // How much, one of three ways (by brush):
    //   depth: Clay, Standard, Inflate, Crease: after the stroke its middle line stands this far out along the normals as
    //          they were (negative: in). The strength is found by trying.
    //   by:    Move, SnakeHook: the place under the brush's middle goes exactly this far (the first point is where it is
    //          taken hold of).
    //   strength: 1 to kSculptMaxStrength, as in Sculpt (50 when nothing is given); nothing is found by trying.
    std::optional<double> depth;
    std::optional<ON_3dVector> by;
    std::optional<double> strength;
    SculptFalloff falloff = SculptFalloff::Brush;
    bool invert = false;
    bool symX = false, symY = false, symZ = false;
    SculptSettings::SymmetryFrame symFrame = SculptSettings::SymmetryFrame::World;
    double spacing = 0.15;  // dabs along the stroke, as a part of the radius
    bool dynTopo = true;    // SnakeHook on a mesh: faces split and merged as it pulls
    double detail = 0;      // its face size (0: the mesh's own mean edge length, at most half the radius)
    // Card SCULPT-AI-H. DynamicTopology= was given: with Yes, Clay, Standard, Inflate, Crease and Trim add and merge faces
    // under the brush too (Detail=: the edge length aimed at; 0: the mesh's own, at most a third of the radius), so a
    // coarse mesh takes a small brush. Line refines by itself unless DynamicTopology=No.
    bool dynTopoGiven = false;
    // Trim, Planar: the plane (Plane=ox,oy,oz;nx,ny,nz). Without it: the plane of the surface under the first point,
    // moved by Depth= (out; negative: in). Trim's default: 0.2 of the radius in.
    bool hasPlane = false;
    ON_3dPoint planeAt = ON_3dPoint::Origin;
    ON_3dVector planeNormal = ON_3dVector::ZAxis;
    std::optional<ON_3dVector> normal;  // Polish: the direction the polished face must have (Normal=); else the fitted one
    double angle = 35;                  // Polish: a point is of the face when its normal is within this of the face's
    double width = 0;                   // Line: the groove's width (the radius is half of it); its depth is Depth=
    // true: each point is brought to the nearest place on the object, and between two points the stroke follows the
    // surface; false: the dabs are exactly where the points (and the straight lines between them) are.
    bool onSurface = true;
    std::vector<ON_3dPoint> points;
};

struct SculptStrokeReport {
    SculptBrush brush = SculptBrush::Clay;
    double radius = 0;
    double strength = 0;       // the strength the stroke was made with
    bool strengthFound = false;  // found by trying (Depth=, By=), not given
    int tries = 0;             // how many trial strokes that took
    int dabs = 0;              // along the stroke (not counting the symmetric copies)
    int copies = 1;            // the stroke and its symmetric copies
    int dabsEmpty = 0;         // dabs with no point within the radius
    int pointsMoved = 0;       // points of the object (vertices, control points) that moved
    int maskChanged = 0;       // points whose mask changed (the Mask brush)
    int pointsAdded = 0;       // dynamic topology: points more (less: negative) than before
    bool changed = false;      // whether the stroke changed the object at all

    // How far the surface went along the normals it had before the stroke; out is positive, in negative.
    struct Normal {
        bool measured = false;
        double middle = 0;              // the median on the stroke's middle line
        std::optional<double> asked;    // Depth=
        double maxOut = 0, maxIn = 0;   // the furthest out (0 or more) and in (0 or less)
        double mean = 0;                // over the places that moved
        double outShare = 0, inShare = 0;  // parts of the places that moved (0 to 1)
    } normal;
    double sideways = 0;  // the furthest any place slid across its normal

    // Move, SnakeHook: how far the place taken hold of went.
    std::optional<ON_3dVector> byAsked;
    std::optional<ON_3dVector> byMoved;

    struct Volume {
        bool measured = false;
        double before = 0, after = 0;
        bool approximate = false;  // a SubD's: of the net of its limit points
        std::string why;           // why not measured
    } volume;
    ON_3dVector boxMin = ON_3dVector::ZeroVector, boxMax = ON_3dVector::ZeroVector;  // how the box's corners moved
    bool hasWhere = false;
    ON_3dPoint whereCentre = ON_3dPoint::Origin;
    ON_3dVector whereSize = ON_3dVector::ZeroVector;
    // Card SCULPT-AI-H.
    double detail = 0;                   // dynamic topology's edge length (0: it did not run)
    double edgeBefore = 0, edgeNow = 0;  // the mean edge length under the stroke, before and after
    struct Plane {  // Trim, Planar, Polish (Polish: the plane of its last dab)
        bool has = false;
        ON_3dPoint at = ON_3dPoint::Origin;
        ON_3dVector normal = ON_3dVector::ZAxis;
        double highest = 0, lowest = 0;  // of the points under the stroke afterwards, over the plane (+) and below it (-)
    } plane;
    struct Line {  // Line: as measured on the result
        bool has = false;
        double depth = 0, width = 0;
        int onLine = 0, onRims = 0;  // points put exactly on the groove's bottom line and on its two rims
    } line;
    struct Edge {  // the sharpest turn of the surface under the stroke afterwards (meshes)
        bool has = false;
        double turn = 0;      // degrees between the faces round one point (0: flat; 90: a square edge)
        ON_3dPoint at = ON_3dPoint::Origin;
        double within = 0;    // the turn is made within this length (the faces round that point)
        double radius = 0;    // so the edge is rounded by at most this radius
        bool convex = true;
    } edge;
    std::vector<ON_3dPoint> path;  // where the dabs were put (the stroke itself, not its symmetric copies)
    std::vector<std::string> notes;
    std::string suggest;  // a command line that helps (more points where the mesh is coarse); empty when none
};

struct SculptStrokeResult {
    bool ok = false;
    std::string why;                      // when not ok
    std::unique_ptr<ON_Geometry> geometry;  // the object after the stroke; null when the stroke changed nothing
    SculptStrokeReport report;
};

// What is wrong with a request (empty: nothing).
std::string sculptStrokeProblem(const SculptStrokeRequest& rq);
// The stroke on `g` (a mesh, SubD, surface or polysurface: what Sculpt takes). `g` itself is not changed. `cplane` and
// `objectFrame` are the symmetry frames (see sculptSymmetric, sculptObjectFrame).
SculptStrokeResult sculptStroke(const ON_Geometry& g, const SculptStrokeRequest& rq, const ON_Plane& cplane = ON_xy_plane,
                                const ON_Plane& objectFrame = ON_xy_plane);
// The report in words: a first line, then indented ones.
std::string sculptStrokeText(const SculptStrokeReport& r);

// What the last SculptStroke command did (its reports, for the MCP tool `sculpt`, which answers them as JSON).
struct SculptStrokeRun {
    unsigned long long serial = 0;  // counts the runs
    bool dry = false;
    std::vector<std::pair<ObjectId, SculptStrokeReport>> reports;
};
SculptStrokeRun& lastSculptStroke();

}  // namespace dn
