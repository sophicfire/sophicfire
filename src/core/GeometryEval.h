// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39D (docs/commands/batch39_plan.md): reading curves and surfaces at a parameter, a length or a point. One copy of
// the computation for both script languages: run_code's and the JavaScript script node's dn (dn.surfaceAt,
// dn.closestPoint ... through CodeEngine's host) and the Python script node's dn (dn.surface_at, dn.closest_point ...,
// ScriptNode.cpp). Answers are JSON objects with the fields both libraries give (point, normal, du, dv, u, v, tangent,
// t, face, distance); failures leave `why` without the function's name, which each caller puts in front.

#include <memory>
#include <string>
#include <vector>

#include "core/nodes/Json.h"
#include "opennurbs.h"

namespace dn::geval {

// A polysurface: a brep as it is, an extrusion as a brep (made into `holder`); null for anything else.
const ON_Brep* polysurfaceOf(const ON_Geometry& g, std::unique_ptr<ON_Brep>& holder);
// A surface, or face `face` of a polysurface. Null and `why` ("is not a surface", "has no face 3").
const ON_Surface* surfaceOf(const ON_Geometry& g, int face, std::unique_ptr<ON_Brep>& holder, std::string& why);

// {point, tangent, t} at t (a 0..1 fraction of the domain when normalized).
bool curveAt(const ON_Curve& c, double t, bool normalized, json::Value& out, std::string& why);
// [min, max]
json::Value curveDomain(const ON_Curve& c);
// The length from the curve's start to t (clamped to the domain).
double lengthAt(const ON_Curve& c, double t);
// The parameters at these lengths from the curve's start (each clamped to 0..the curve's length).
std::vector<double> parametersAtLengths(const ON_Curve& c, const std::vector<double>& lengths);
// The whole curve's length.
double curveLength(const ON_Curve& c);

// {point, normal, du, dv, u, v} at (u, v) (0..1 fractions of the domains when normalized).
bool surfaceAt(const ON_Surface& s, double u, double v, bool normalized, json::Value& out, std::string& why);
// {u: [min, max], v: [min, max]}
json::Value surfaceDomain(const ON_Surface& s);

// The point of an object nearest a point: on a curve {point, t, distance}; on a surface (or a polysurface's nearest
// face) {point, u, v, normal, face, distance}; on a mesh {point, distance}. Made once for an object, asked for many
// points (a batch).
class ClosestPoint {
public:
    explicit ClosestPoint(const ON_Geometry& g);
    bool at(const ON_3dPoint& q, json::Value& out, std::string& why) const;

private:
    const ON_Geometry& m_g;
    std::unique_ptr<ON_Brep> m_holder;
    std::vector<std::pair<int, const ON_Surface*>> m_faces;
    bool m_trimmed = false;
};

// The curve across a surface at one parameter: alongV false runs along u (at v = t), true along v (at u = t).
std::unique_ptr<ON_Curve> isocurve(const ON_Surface& s, bool alongV, double t, bool normalized, std::string& why);

// [x, y, z]
json::Value xyz(const ON_3dPoint& p);
json::Value xyz(const ON_3dVector& v);

}  // namespace dn::geval
