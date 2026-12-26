// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Variable surfaces (docs/commands/variable_surfaces.md): a fillet, chamfer or blend between two surfaces whose size
// changes along where they meet, set by handles there (each a place along the rail and a value, smooth cubic
// interpolation between them); VariableOffsetSrf's distance set by handles on the surface; FilletSrfToRail (one side
// of the fillet runs along a curve on a surface), FilletSrfCrv (a fillet from a curve to a surface) and ConnectSrf
// (two surfaces extended to meet, trimmed there, filleted).

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// A handle: where along the rail (0 at its start, 1 at its end) and its value there.
struct SrfHandle {
    double t = 0;
    double value = 1;
};
// The value at t: a natural cubic spline through the handles (sorted by t), straight with two, constant with one;
// past the ends the end values.
double handleValueAt(std::vector<SrfHandle> handles, double t);

enum class VariableKind { Fillet, Chamfer, Blend };
enum class RailType { RollingBall, DistFromEdge };  // a fillet's value: the ball's radius, or the feet's distance from the edge

// A section of the variable surface at one place along the rail: the centre of the arc (a fillet's ball), its feet
// on the two surfaces (and their (u, v)); `ok` false where it cannot be made there (with why).
struct SrfStation {
    double t = 0;
    bool ok = false;
    ON_3dPoint rail, centre, foot1, foot2;
    ON_2dPoint uv1, uv2;
    double radius = 0;
    std::string why;
};

struct VariableSrfResult {
    std::unique_ptr<ON_Brep> surface, first, second;  // null surface: failed (see why); first/second trimmed when asked
    std::string why;
    std::vector<std::pair<double, double>> bad;  // the runs of t where it cannot be made (shown red)
};

// The setup between two picked surfaces: where they meet (the rail), which side the corner is on. Built once per pair;
// the stations and the surface are worked out from it for any handles.
class VariableSrf {
public:
    // Two single surfaces picked on the parts to keep. Null with `why` when they do not meet.
    static std::unique_ptr<VariableSrf> between(const ON_Brep& a, const ON_3dPoint& pickA, const ON_Brep& b, const ON_3dPoint& pickB,
                                                double tol, std::string& why);
    // FilletSrfToRail: the fillet's first side runs along `rail` (a curve on surface `a`), its second touches `b`
    // (picked on the part to keep).
    static std::unique_ptr<VariableSrf> toRail(const ON_Brep& a, const ON_Curve& rail, const ON_Brep& b, const ON_3dPoint& pickB,
                                               double tol, std::string& why);
    // FilletSrfCrv: a fillet from `curve` (its first side) to surface `b`, picked on the part to keep.
    static std::unique_ptr<VariableSrf> fromCurve(const ON_Curve& curve, const ON_Brep& b, const ON_3dPoint& pickB, double tol,
                                                  std::string& why);
    ~VariableSrf();

    // The rail's point at t (0..1), where handles sit.
    ON_3dPoint railAt(double t) const;
    // t of the rail's point nearest p.
    double railParamNear(const ON_3dPoint& p) const;
    // The rail as a curve (for drawing it).
    std::shared_ptr<const ON_Curve> railCurve() const;

    // The section at t with value `value` (and `width`, a blend's feet distance from the edge).
    SrfStation station(double t, double value, VariableKind kind, RailType rail, double width, const SrfStation* seed = nullptr) const;
    // Sections at n + 1 places along the rail, for the preview (each as a polyline of `arcPoints` points), and which
    // are bad.
    std::vector<SrfStation> stations(const std::vector<SrfHandle>& handles, VariableKind kind, RailType rail, double width, int n) const;
    std::vector<ON_3dPoint> sectionPoints(const SrfStation& s, VariableKind kind, double bulge, int arcPoints) const;

    // The surface, and (with `trim`) the two surfaces cut where it touches them, the picked parts kept.
    VariableSrfResult make(const std::vector<SrfHandle>& handles, VariableKind kind, RailType rail, double width, bool trim,
                           double tol) const;

    struct Impl;

private:
    VariableSrf();
    std::unique_ptr<Impl> m;
};

// VariableOffsetSrf: the handles' (u, v) on the surface (normalised to 0..1 over its domain) and distances; the
// distance at any (u, v) of the normalised domain: smooth between the four corners, bent smoothly through the others.
struct OffsetHandle {
    double u = 0, v = 0;
    double value = 1;
};
double offsetHandleValueAt(const std::vector<OffsetHandle>& handles, double u, double v);
// The offset (one face): `handles` in the face surface's normalised (u, v). Null with `why`.
std::unique_ptr<ON_Brep> variableOffset(const ON_Brep& b, const std::vector<OffsetHandle>& handles, double tol, std::string& why);

// ConnectSrf: both surfaces grown past the edges nearest the picks until they meet, cut where they meet (the picked
// parts kept) and, with `radius` > 0, filleted there. The pieces to add (the two surfaces and the fillet).
struct ConnectSurfacesResult {
    std::unique_ptr<ON_Brep> first, second, fillet;
    std::string why;
};
ConnectSurfacesResult connectSurfaces(const ON_Brep& a, const ON_3dPoint& pickA, const ON_Brep& b, const ON_3dPoint& pickB, double radius,
                              double tol);

}  // namespace dn
