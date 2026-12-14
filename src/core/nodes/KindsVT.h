// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// What batch 24 card K's node kinds share (docs/commands/vector_transform_nodes.md): fields, transformations and groups
// as values on a link, colours as text, kinds whose runs put their results in branches of their own, twisted boxes and
// deforming any value through a morph. Inside the core only.

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/Deform.h"
#include "core/nodes/DataTree.h"
#include "core/nodes/KindsCommon.h"

namespace dn::nodes::kindlib {

// ---------------------------------------------------------------- fields
// One source of a field. At a point it gives a vector; outside its bounds (when bounded) nothing.
struct FieldPart {
    enum Kind { PointCharge, LineCharge, Force, Spin } kind = PointCharge;
    ON_3dPoint a, b;           // the charge's point; a line's ends; a force's start and end
    ON_Plane plane;            // Spin: about its z axis
    double charge = 1, decay = 2, radius = 1;
    bool bounded = false;
    ON_BoundingBox bounds;
    ON_3dVector at(const ON_3dPoint& p) const;
};

// A field as a node value (a geometry nobody draws or bakes).
class FieldObject : public ON_Geometry {
    ON_OBJECT_DECLARE(FieldObject);

public:
    FieldObject() = default;
    explicit FieldObject(std::vector<FieldPart> p) : parts(std::move(p)) {}
    std::vector<FieldPart> parts;
    ON_3dVector at(const ON_3dPoint& p) const;
    int Dimension() const override { return 3; }
    bool GetBBox(double* boxmin, double* boxmax, bool grow = false) const override;
    bool Transform(const ON_Xform&) override { return false; }
    bool IsValid(ON_TextLog* = nullptr) const override { return true; }
};
const FieldObject* fieldOf(const Data& d);

// ---------------------------------------------------------------- transformations
// A transformation as a node value: the pieces it was put together from, the first applied first.
class XformObject : public ON_Geometry {
    ON_OBJECT_DECLARE(XformObject);

public:
    XformObject() = default;
    explicit XformObject(std::vector<ON_Xform> p) : parts(std::move(p)) {}
    std::vector<ON_Xform> parts;
    ON_Xform total() const;
    int Dimension() const override { return 3; }
    bool GetBBox(double*, double*, bool = false) const override { return false; }
    bool Transform(const ON_Xform&) override { return false; }
    bool IsValid(ON_TextLog* = nullptr) const override { return true; }
};
Value xformValue(const ON_Xform& x);
Value xformValue(std::vector<ON_Xform> parts);
const XformObject* xformOf(const Data& d);
const XformObject* xformOf(const Value& v);

// ---------------------------------------------------------------- groups
// Several values travelling together as one (Group, Ungroup ...). Not drawn: Ungroup shows what is in it.
class GroupObject : public ON_Geometry {
    ON_OBJECT_DECLARE(GroupObject);

public:
    GroupObject() = default;
    GroupObject(Data d, std::string n) : items(std::move(d)), name(std::move(n)) {}
    Data items;
    std::string name;
    int Dimension() const override { return 3; }
    bool GetBBox(double* boxmin, double* boxmax, bool grow = false) const override;
    // Every thing in it transformed (as the transform nodes do it).
    bool Transform(const ON_Xform& x) override;
    bool IsDeformable() const override { return true; }
    bool MakeDeformable() override { return true; }
    bool IsValid(ON_TextLog* = nullptr) const override { return true; }
};
const GroupObject* groupOf(const Data& d);
const GroupObject* groupOf(const Value& v);

// ---------------------------------------------------------------- colours
// "#rrggbb", "r,g,b" (0..255) or a few names ("red", "white" ...). False when it is none of these.
bool readColour(const std::string& s, ON_Color& c);
std::string colourText(const ON_Color& c);
// A colour between a and b (t 0..1).
ON_Color blendColour(const ON_Color& a, const ON_Color& b, double t);

// ---------------------------------------------------------------- kinds whose runs make branches
// The run of a branching kind: like any item run (RunArgs::in holds one item of each item input, the whole branch of a
// wholeList one; RunArgs::out goes into the branch the run belongs to), and `sub` (one tree per output) holds branches
// below it: {i} becomes {path;i} (with the run's index in between when the branch has more than one run).
using BranchRun = std::function<bool(RunArgs& a, std::vector<Tree>& sub, std::string& error)>;
// The kind made a whole-tree kind that matches branches and items as the evaluator does, then lets each run add
// branches (Grid points by column, Point Groups ...).
NodeKind branching(NodeKind k, BranchRun f);

// ---------------------------------------------------------------- boxes
// Eight corners: 0..3 round the bottom (u, v = 00, 10, 11, 01), 4..7 above them.
using Corners = std::array<ON_3dPoint, 8>;
// A twisted box: a polysurface of bilinear faces through the corners, which keeps them (user string) for Box Morph.
Value twistedBox(const Corners& c);
// The corners of a twisted box; of anything else, its world-aligned bounding box (padded a little when flat). False
// without geometry.
bool boxCorners(const Value& v, Corners& c);
ON_3dPoint trilinear(const Corners& c, double u, double v, double w);
// (u, v, w) of p in the box (Newton steps from the box's middle); exact for a box with straight sides.
ON_3dPoint boxParameters(const Corners& c, const ON_3dPoint& p);

// ---------------------------------------------------------------- deforming
// `v` sent through `m`: a point moves, a plane's origin moves and its axes follow; geometry is deformed within `tol`
// (core/Deform.h). `rigid`: the value only moves, as its box's middle does.
bool morphValue(const Value& v, const Morph& m, double tol, bool rigid, Value& out, std::string& why);
// Applies a transformation to a value and, when asked, adds its Transform output (out[1]).
bool transformInto(RunArgs& a, const Value& v, const ON_Xform& x, std::string& error);
// The transformation taking frame (o, x, y, z) onto (o2, x2, y2, z2) (axes as given, not made unit). False when the
// first frame is flat.
bool frameMap(const ON_3dPoint& o, const ON_3dVector& x, const ON_3dVector& y, const ON_3dVector& z, const ON_3dPoint& o2,
              const ON_3dVector& x2, const ON_3dVector& y2, const ON_3dVector& z2, ON_Xform& out);

// The corners of a polyline curve (a closed one's last point left out). Empty when it is not one.
std::vector<ON_3dPoint> polylineCorners(const ON_Curve& c);
// A surface of a value (a surface, or a one-face polysurface's face surface), kept alive in `keep`; null otherwise.
const ON_Surface* surfaceOf(const Data& d, std::shared_ptr<const ON_Geometry>& keep);
// Normalised (0..1) parameters to a surface's own.
void surfaceAt(const ON_Surface& s, double u, double v, double& su, double& sv);
// A point and outward normal of a surface at normalised (u, v).
bool surfaceFrame(const ON_Surface& s, double u, double v, ON_3dPoint& p, ON_3dVector& n);

// The node kinds of each file (KindsPoint.cpp ...), added with addKindSource.
std::vector<NodeKind> pointKinds();
std::vector<NodeKind> planeKinds();
std::vector<NodeKind> gridKinds();
std::vector<NodeKind> fieldKinds();
std::vector<NodeKind> transformMoreKinds();
std::vector<NodeKind> morphKinds();

}  // namespace dn::nodes::kindlib
