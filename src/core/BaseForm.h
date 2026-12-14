// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card BASE-C (docs/commands/base_surface.md): big-form handles on a base surface. An AI client adjusts the base as a
// whole, not point by point:
//   formHandle   the overall length, width and height (about the ground and the mirror plane), one section along the main
//                axis scaled, moved or tilted with its neighbours fading off, a taper, twist, lean or bow over the whole
//                length, or a named set of points (a feature loop: the beltline) moved, scaled or turned as one with a few
//                rings round it following;
//   fitBase      a lean cage fitted to a reference as a whole: each round the limit surface's points (at the cage's points
//                and the middles of its edges) are compared with the reference, the misfit is smoothed over the cage so
//                the few points move together (Stiffness), a fairness pull keeps panels from pillowing (Fair), the mirror
//                plane's points stay on it, and locked points stay put. First, optionally, the box is matched (Affine).
// Both work on control points only (the topology stays), so the Conform details on the base follow (core/Conform.h).
// No Qt.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/MirrorPlane.h"

namespace dn {

class TriangleTree;

struct FormFrame {
    int axis = 0;            // the main axis (0 x, 1 y, 2 z)
    int mirror = -1;         // the mirror plane's world axis, -1 none (or turned: see plane)
    double mirrorAt = 0;     // card CAGE2: where the plane crosses that axis (0: the world plane; a cage moved off it: elsewhere)
    MirrorPlane plane;       // card CAGE2: the plane itself, found wherever the cage stands (turned too)
    ON_BoundingBox box;      // the control points' box (a half model: its half)
};
// The frame a SubD suggests: the main axis its longest horizontal side (`axis` >= 0: given), the mirror plane found as
// check base_surface finds it.
FormFrame formFrameOf(const ON_SubD& s, int axis = -1);

struct FormHandleOp {
    int axis = -1;  // main axis; -1 the longest horizontal
    // overall sizes (a half model's width is the whole width)
    std::optional<double> length, width, height;
    // one section along the main axis, `falloff` either side fading off (0: a quarter of the length)
    std::optional<double> at;
    double falloff = 0;
    ON_3dVector scale = ON_3dVector(1, 1, 1);  // across the section: the main axis' component unused
    ON_3dVector move = ON_3dVector::ZeroVector;
    double tilt = 0;  // degrees, the section turned about its across axis (front and rear leaning)
    // over the whole length, from the start (0) to the end (1) of the main axis
    double taper = 1;                                // the section's size at the end over at the start
    double twist = 0;                                // degrees at the end
    ON_3dVector lean = ON_3dVector::ZeroVector;      // the end moved by this, the start not (a shear)
    ON_3dVector bow = ON_3dVector::ZeroVector;       // the middle moved by this, the ends not (a parabola)
    // a named set of control points (vertex ids), and `rings` of neighbours fading off
    std::vector<unsigned> vertices;
    int rings = 1;
    ON_3dVector setMove = ON_3dVector::ZeroVector;
    double setScale = 1;
    double setTurn = 0;  // degrees about the main axis through the set's middle
};

struct FormHandleResult {
    std::unique_ptr<ON_SubD> subd;
    int moved = 0;
    double maxMove = 0;
    std::string what;  // what was done, in words
    std::string why;   // when not done
};
FormHandleResult formHandle(const ON_SubD& s, const FormHandleOp& op);

struct FitBaseSettings {
    int iterations = 30;
    double stiffness = 0.6;  // 0..1: how far the misfit is smoothed over the cage (more: the cage moves more as a whole)
    double fair = 0.15;      // 0..1: the pull of each point towards its neighbours' middle each round
    bool affine = true;      // first match the box (per axis, about the ground and the mirror plane)
    bool keepMirror = true;
    bool keepCreases = false;  // points on creased edges stay (open edges too: a sill, an opening's rim; not the mirror plane's)
    std::vector<unsigned> locked;
};
struct FitBaseResult {
    std::unique_ptr<ON_SubD> subd;
    double meanBefore = 0, p95Before = 0, meanAfter = 0, p95After = 0;  // the limit surface's samples to the reference
    int samples = 0, rounds = 0, held = 0;
    std::string why;
};
FitBaseResult fitBase(const ON_SubD& s, const TriangleTree& target, const FitBaseSettings& p);

}  // namespace dn
