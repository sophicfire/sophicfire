// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FoldedShell (docs/commands/folded_shell.md, batch 18): planar centerlines become strips with alternating ridge and valley
// folds, mitred where they meet, then pushed upward with Verlet springs (ends pinned) into a folded shell. The method is
// the user's own WIRE SIM (shell/corrugated-shell-12.html), rewritten here.
//
// Everything is worked out in plane coordinates (x, y on the construction plane, z up from it); the command maps the
// result back onto the plane the curves lie in.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class FoldedShellOutput { SubD, Mesh, Surfaces, Lines };
enum class FoldedShellSupports { Ends, Pick };

struct FoldedShellOptions {
    double width = 40;      // strip width
    int folds = 8;          // panels across each strip (ridge and valley folds alternate between them)
    int segments = 16;      // segments along each strip
    double force = 300;     // upward push
    double ridge = 2;       // stiffness along ridge folds (0..100; lower rises more)
    double valley = 5;      // along valley folds and the strips' long edges
    FoldedShellSupports supports = FoldedShellSupports::Ends;
    bool live = true;       // Iterations=Live: runs until Enter
    int iterations = 200;   // Iterations=n
    FoldedShellOutput output = FoldedShellOutput::SubD;
};

// The centerline network: nodes in plane coordinates, edges between them (each a straight piece).
struct FoldedShellGraph {
    std::vector<ON_2dPoint> nodes;
    std::vector<std::pair<int, int>> edges;
    int degree(int node) const;
};
// The network of straight pieces: ends within `tol` joined, pieces split where they cross or one ends on another.
FoldedShellGraph foldedShellGraph(const std::vector<std::pair<ON_2dPoint, ON_2dPoint>>& pieces, double tol);

// A strip's flat lines before the push: the long edges (mitred where strips meet) and the fold lines (cut on the miter
// lines). Per edge, `lines[0]` and `lines[folds]` are the long edges, the rest the folds (odd: ridge, even: valley).
struct FoldedShellLine {
    ON_2dPoint from, to;
    bool fixFrom = false, fixTo = false;  // an end of the network (a node used by one edge)
};
std::vector<std::vector<FoldedShellLine>> foldedShellLines(const FoldedShellGraph& g, double width, int folds);

// The spring model and its state.
struct FoldedShellSim {
    struct Constraint {
        int a = 0, b = 0;
        double rest = 0, stiff = 1;
        bool flat = false;  // keeps only the distance in the plane (height free)
    };
    enum LineKind { Valley = 0, Ridge = 1, Edge = 2 };
    struct Strip {
        std::vector<std::vector<int>> grid;  // [line][0..segments] particle index
        std::vector<int> kind;               // per line: LineKind
        bool flipped = false;                // faces run the other way round (so they all face up)
        bool capFrom = false, capTo = false; // the free ends (the network's ends)
    };
    std::vector<ON_3dPoint> pos, prev;
    std::vector<char> fixed;
    std::vector<Constraint> constraints;
    std::vector<Strip> strips;
    double force = 300;
    int steps = 0;        // steps run so far
    double lastMove = 0;  // the largest move of the last step

    // `n` steps (dt 0.016, damping 0.98, upward FORCE x 0.1, z >= 0, four relaxation passes).
    void step(int n);
    bool settled() const { return steps > 0 && lastMove < 1e-6; }
};

// The model of a network (empty strips with `why` when nothing can be made). `pins`: Supports=Pick's points (plane
// coordinates); each pins the particles within half a width of it (at least the nearest).
FoldedShellSim buildFoldedShell(const FoldedShellGraph& g, const FoldedShellOptions& o, const std::vector<ON_2dPoint>& pins,
                                std::string* why = nullptr);

// Results from the model's current state, mapped by `toWorld` (plane coordinates to the world).
struct FoldedShellLines {
    std::vector<std::vector<ON_3dPoint>> ridge, valley, edge;
};
FoldedShellLines foldedShellPolylines(const FoldedShellSim& s, const ON_Xform& toWorld);
// The quad net: SubD (fold lines as creases) or mesh. Null with `why`.
std::unique_ptr<ON_SubD> foldedShellSubD(const FoldedShellSim& s, const ON_Xform& toWorld, std::string* why = nullptr);
std::unique_ptr<ON_Mesh> foldedShellMesh(const FoldedShellSim& s, const ON_Xform& toWorld);
// One NURBS surface per panel (degree 1 across, up to 3 along, the grid as control points).
std::vector<std::unique_ptr<ON_NurbsSurface>> foldedShellSurfaces(const FoldedShellSim& s, const ON_Xform& toWorld);
// How many fold line segments the model has (the SubD's crease edges).
int foldedShellFoldSegments(const FoldedShellSim& s);

}  // namespace dn
