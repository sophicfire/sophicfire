// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 45A (docs/commands/procedural_architecture.md, 直骨架): the weighted straight skeleton of a polygon with holes.
//
// Every edge moves into the polygon at its own speed (its weight) while the polygon's corners slide along the lines
// where neighbouring edges meet; the corners' paths are the skeleton, and the area each edge sweeps is its face. With
// the speed of an edge = 1 / tan(pitch), time is height: the faces lifted to their time are a roof whose every face
// rises at its edge's pitch (speed 0: a vertical gable wall).
//
// Our own implementation of the wavefront idea in the public papers (Aichholzer, Aurenhammer, Alberts, Gärtner 1995;
// Felkel & Obdržálek 1998; the weighted case after Eppstein & Erickson 1999 and Biedl et al. 2015): active corners in
// circular lists, a queue of edge events (an edge shrinks to nothing) and split events (a reflex corner reaches the
// line of another edge, checked against the wavefront as it is at that time when the event comes up), so simultaneous
// events, events at a corner and holes need no special cases. Collinear neighbouring edges of one speed are one edge;
// of different speeds they get a short vertical wall between them; two edges meeting head on (parallel, facing) are
// closed at once along their overlap. Plain C++ and openNURBS points, no Qt.

#include <limits>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::arch::skel {

// A closed loop of points (not repeated at the end); edge i runs from point i to point i + 1. `speeds` (empty: all 1)
// gives each edge's speed (>= 0). Loops may come in either direction: loops inside an odd number of others are holes.
struct Loop {
    std::vector<ON_2dPoint> pts;
    std::vector<double> speeds;
};

struct Options {
    double maxTime = std::numeric_limits<double>::infinity();  // stop here: what is left is the wavefront at that time
    int maxEvents = 0;  // 0: a limit from the size
};

// A point of the skeleton at a time (height).
struct Node {
    ON_2dPoint p;
    double t = 0;
};

// One edge of the input as the skeleton sees it: the edges of a loop after cleaning (collinear runs of one speed are
// one line); `sources` are the input edges (loop, index) it covers. Virtual lines (a wall between collinear edges of
// different speeds) have no sources.
struct Line {
    ON_2dVector n;  // unit normal into the polygon
    double c = 0;   // n . p = c + speed * t
    double speed = 1;
    std::vector<std::pair<int, int>> sources;
    int startNode = -1, endNode = -1;  // its ends at time 0 (equal for a virtual line)
};

// A piece of the skeleton from node a to node b: the face of line `left` lies to its left going from a to b, the face
// of `right` to its right. `reflex`: traced by a corner that was reflex (a valley on a roof), else convex (a hip or a
// ridge).
struct Arc {
    int a = -1, b = -1;
    int left = -1, right = -1;
    bool reflex = false;
};

// The area a line swept, as a loop of nodes going round it counterclockwise (seen from +z).
struct Face {
    int line = -1;
    std::vector<int> nodes;
};

struct Result {
    bool ok = false;
    std::string why;
    std::vector<Node> nodes;
    std::vector<Line> lines;
    std::vector<Arc> arcs;
    std::vector<Face> faces;
    // Stopped at maxTime: the wavefront left there, each loop as its nodes and the line of each piece (piece i runs from
    // node i to node i + 1, counterclockwise around what is left, clockwise around holes).
    std::vector<std::vector<int>> top;
    std::vector<std::vector<int>> topLines;
    double endTime = 0;  // the time of the last event (stopped: maxTime)
    int events = 0;
};

Result compute(const std::vector<Loop>& loops, const Options& opt = {});

// ---- small helpers for the callers
double signedArea(const std::vector<ON_2dPoint>& p);
bool pointInLoop(const ON_2dPoint& q, const std::vector<ON_2dPoint>& p);
// Loops given in any direction oriented outer counterclockwise, holes clockwise (by how many loops hold each).
std::vector<int> nestingDepth(const std::vector<Loop>& loops);

// Offsets with mitred corners through the skeleton (no self-overlaps, loops split and merge as they should): `d` > 0
// outward, < 0 inward. Each result loop comes with the input edge (loop, index) of each of its edges ({-1, -1}: none).
struct OffsetLoop {
    std::vector<ON_2dPoint> pts;
    std::vector<std::pair<int, int>> sources;
};
std::vector<OffsetLoop> offsetMitred(const std::vector<Loop>& loops, double d, std::string* why = nullptr);

// The skeleton's middle lines (an approximation of the medial axis, exact along straight corridors): the arcs that do
// not reach the outline, joined into polylines; `width` gives twice the time (the corridor's width) at each point.
// `extendEnds`: a dead end is carried on to the outline along its direction.
struct AxisLine {
    std::vector<ON_2dPoint> pts;
    std::vector<double> width;
};
std::vector<AxisLine> medialAxis(const std::vector<Loop>& loops, bool extendEnds, double prune, std::string* why = nullptr);

}  // namespace dn::arch::skel
