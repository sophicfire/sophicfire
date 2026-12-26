// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Boolean union, difference and intersection of closed solids (step three of docs/commands/boolean.md):
// both solids are cut along where they meet, each piece is found to lie inside or outside the other
// solid (or on its boundary, for faces in the same plane), and the pieces wanted are joined into
// closed solids.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class BooleanOp { Union, Difference, Intersection };

struct BooleanResult {
    std::vector<std::unique_ptr<ON_Brep>> breps;  // closed solids, normals out (may be none)
    bool meet = false;   // the solids' boundaries cut or touch each other
    std::string error;   // set when nothing could be made (open input, tangent contact, failed join)
    // booleanSets only: per result, the input it is (unchanged: an index into first, then second), or -1.
    std::vector<int> unchanged;
    // Card 42D: how a result was made when the plain way failed (faces lying in one plane: made with OCCT's Boolean, or
    // the second solid moved a hair and tried again), in words for the user; empty when nothing special was done.
    std::string note;
    bool imprinted = false;  // card 77L: made with faces in one plane cut along each other's edges first
};

// Batch 32A: whether a union merges the faces it leaves lying in one plane (and hands what DNURBS's own Boolean cannot
// join to the Boolean installed with OCCT): on by default; MergeAllCoplanarFaces's tests turn it off to get the pieces.
void setUnionTidies(bool on);
bool unionTidies();

// a op b (for Difference: a minus b).
// When the boundaries do not meet: Union gives the outer one if one holds the other, else both as
// they are; Difference gives a as it is, nothing if b holds a, and a with a hollow if a holds b (one
// brep of two closed parts, b's faces turned; `meet` is then true); Intersection gives the inner one, or
// nothing. A closed part of any result that faces in is a hollow of the solid it lies in, in one brep with it.
BooleanResult booleanSolids(const ON_Brep& a, const ON_Brep& b, BooleanOp op, double tol);

// Several solids at once: Union joins them all; Difference takes every one of `second` from every one
// of `first`; Intersection gives what lies in both the union of `first` and the union of `second`.
// `error` is set (and nothing returned) if any step fails.
BooleanResult booleanSets(const std::vector<const ON_Brep*>& first, const std::vector<const ON_Brep*>& second,
                          BooleanOp op, double tol);

// BooleanSplit (docs/commands/boolean_split.md): solid `a` divided by `cutter` into closed solids.
// A closed cutter gives the parts of a inside it and outside it; an open surface or polysurface must pass
// right through a, and each side is closed with the part of the cutter lying inside a. Parts that do
// not touch are separate solids. `error` is set (and nothing returned) when a is not divided; `meet`
// says whether the cutter met a at all.
BooleanResult booleanSplit(const ON_Brep& a, const ON_Brep& cutter, double tol);

// Boolean2Objects (docs/commands/boolean2_objects.md): the five results of two solids. Split gives the parts only in
// a, only in b and in both, each part a solid of its own.
enum class Boolean2Result { Union, AMinusB, BMinusA, Intersection, Split };
BooleanResult boolean2(const ON_Brep& a, const ON_Brep& b, Boolean2Result kind, double tol);

// Card 42D (batch42_plan.md, item 3): solid `a` cut across at the heights `zs` (world z; those outside it are left out),
// for a programme colour a band. Each piece with its band: how many of the heights lie below its middle. Nothing (and
// `why`) when a cut fails; `note` says how faces in one plane were dealt with.
struct HeightPiece {
    std::unique_ptr<ON_Brep> brep;
    int band = 0;
};
std::vector<HeightPiece> splitAtHeights(const ON_Brep& a, std::vector<double> zs, double tol, std::string& why, std::string* note = nullptr);

// Whether p lies inside the closed brep (by the winding number of its display mesh).
bool insideSolid(const ON_Brep& b, const ON_3dPoint& p);

}  // namespace dn
