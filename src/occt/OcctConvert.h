// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ON_Brep <-> TopoDS_Shape (docs/commands/occt_boolean_fillet.md, step two). Only built when OCCT is found
// (DNURBS_WITH_OCCT); nothing in dnurbs_core depends on it yet.
//
// openNURBS to OCCT: every vertex, edge and face of the brep becomes one OCCT vertex, edge and face, shared the same
// way, so the shell is connected without sewing. Surfaces and curves are carried over exactly (ON_PlaneSurface as a
// Geom_Plane, which has the same parameters; everything else as its NURBS form). Each trim becomes the edge's curve on
// that face's surface, put into the edge's parameter range (an affine change of its knots, exact). Where the trim and
// the edge curve do not then run at the same speed, OCCT's SameParameter makes them do so (within tolerance). A trim
// with no edge (the pole of a sphere) becomes a degenerated edge; an edge used twice by one face (a seam) gets its two
// curves on that face.
//
// OCCT to openNURBS: vertices, edges with their 3D curves (as NURBS), faces with their loops and trims (the outer wire as
// the outer loop), degenerated edges as singular trims. Planes come back as ON_PlaneSurface and B-spline surfaces as
// they are; cylinders, cones, spheres and tori as ON_RevSurface with OCCT's own parameters (so the curves on them copy
// over exactly; batch 16, docs/commands/fillet_drag.md); any other surface through OCCT's NurbsConvert of that face
// alone (BRepBuilderAPI_NurbsConvert, which keeps the curves on the face consistent).

#include <memory>
#include <string>
#include <vector>

#include <Geom_BSplineCurve.hxx>
#include <Geom_Curve.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>

#include "opennurbs.h"

namespace dn::occt {

// The brep as an OCCT solid (a closed brep), shell (an open one) or compound (several pieces). Null with `why` when a
// piece of it has no NURBS form or OCCT finds the result broken. `edges` and `faces`, when given, get the OCCT edge and
// face made from each of b.m_E and b.m_F (in their order), to pick them for OCCT's algorithms.
TopoDS_Shape toShape(const ON_Brep& b, std::string& why, std::vector<TopoDS_Edge>* edges = nullptr,
                     std::vector<TopoDS_Face>* faces = nullptr);

// Each solid of the shape as a brep (or each shell, when there are no solids; or all faces as one brep). Empty with
// `why` when one could not be made valid.
std::vector<std::unique_ptr<ON_Brep>> toBreps(const TopoDS_Shape& s, std::string& why);

// The OCCT checker's verdict on a shape (BRepCheck_Analyzer).
bool shapeValid(const TopoDS_Shape& s);
// Whether every shell of the shape is closed and it holds at least one solid.
bool shapeClosedSolid(const TopoDS_Shape& s);
// OCCT's own volume of the shape (BRepGProp).
double shapeVolume(const TopoDS_Shape& s);
int shapeFaceCount(const TopoDS_Shape& s);
int shapeEdgeCount(const TopoDS_Shape& s);  // degenerated edges not counted (openNURBS has none)

// Card STEP-IGES (docs/commands/step_iges.md): a curve on its own as OCCT's B-spline, and an OCCT curve over
// [first, last] as NURBS.
Handle(Geom_BSplineCurve) toBSplineCurve(const ON_NurbsCurve& c);
ON_NurbsCurve toNurbsCurve(const Handle(Geom_Curve)& c, double first, double last);

}  // namespace dn::occt
