// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// What the node kind files share (docs/commands/nodes.md, 节点; batch 22 card A): building ports and kinds, reading
// values, and the kinds of each category. Inside the core only; the editor sees kinds through nodeKinds().

#include <deque>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include "core/nodes/NodeKinds.h"

namespace dn::nodes::kindlib {

// ---- building
Port in(const char* name, Type t, Data d = {});
// An input that takes its whole list in one run (List Item's List).
Port whole(const char* name, Type t, Data d = {});
// An input that may stay empty.
Port maybe(Port p);
Port out(const char* name, Type t);
NodeKind kind(const char* key, const char* name, const char* category);

Data num(double d);
Data integer(long long i);
Data boolean(bool b);
Data text(const char* s);
Data point(double x, double y, double z);
Data vector(double x, double y, double z);
Data plane(const ON_Plane& p);

// ---- reading (an item input holds one value, already of the port's type; these give 0 / false / "" when empty)
double number(const Data& d);
long long integerOf(const Data& d);
bool yes(const Data& d);
std::string words(const Data& d);
ON_3dPoint pointOf(const Data& d);
ON_3dVector vectorOf(const Data& d);
ON_Plane planeOf(const Data& d);
const ON_Geometry* geometryOf(const Value& v);
const ON_Geometry* geometryOf(const Data& d);
// A curve, surface or polysurface (an extrusion counts as one: its brep form, kept in `keep`), else null.
const ON_Curve* curveOf(const Data& d);
const ON_Brep* brepOf(const Data& d, std::shared_ptr<const ON_Brep>& keep);
// The model's tolerance (0.001 without a model).
double tolerance(const EvalContext& ctx);

// Hands geometry over as a value.
Value geometry(std::unique_ptr<ON_Geometry> g);
Value geometry(ON_Geometry* g);

// Applies `x` to a value: points and planes move, vectors turn (and stretch), geometry is copied and moved. False when
// the geometry cannot take it (`why` set).
bool transformValue(const Value& v, const ON_Xform& x, Value& out, std::string& why);

// A finite number, or an error (the result is not a finite number).
bool finite(double d, std::string& error);

// ---- card 40G (docs/commands/batch40_plan.md): inputs that crashed, hung or ate memory in the 40B random graphs
// The items of a whole-list input with its empty items (an upstream run that gave nothing leaves one in its place)
// left out, and a warning naming the input when there were any. Kinds that read every item as their type (*v.asPoint())
// use it first.
Data withoutEmpty(RunArgs& a, size_t input, const char* name);
// The product of whole-number counts (grid extents, array counts) when each is at least `least` and the product is at
// most `most`; else -1. Checked one factor at a time, so an infinite count or 2^40 cannot wrap round to a small number.
long long countProduct(std::initializer_list<long long> counts, long long most, long long least = 1);
// A point or number far enough out (beyond 1e12, or not finite) that geometry made from it loses all its precision:
// Voronoi, hulls and grids refuse it with an error rather than hang or make nonsense.
bool farOut(double d);
bool farOut(const ON_3dPoint& p);

// ---- the kinds of each category (KindsMath.cpp, KindsVector.cpp ...), in the order the library lists them
std::vector<NodeKind> mathKinds();
std::vector<NodeKind> vectorKinds();
std::vector<NodeKind> listKinds();
std::vector<NodeKind> textKinds();
std::vector<NodeKind> logicKinds();
std::vector<NodeKind> curveKinds();
std::vector<NodeKind> surfaceKinds();
std::vector<NodeKind> transformKinds();

// Card N-C (docs/commands/node_editor_gh.md): the nodes that take angles in degrees get a Radians switch (KindsAngles.cpp),
// added once every kind is made; radiansKinds() lists them.
void addAngleUnits(std::deque<NodeKind>& kinds);
const std::vector<std::string>& radiansKinds();

}  // namespace dn::nodes::kindlib
