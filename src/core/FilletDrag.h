// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The geometry behind FilletEdge and ChamferEdge's drag (docs/commands/fillet_drag.md): the arrow on an edge, the size
// read from where it is dragged to, and the tangent chain a double click takes.

#include <utility>
#include <vector>

#include "core/Command.h"
#include "opennurbs.h"

namespace dn {

// The arrow of an edge: from its middle (`base`) towards where the fillet or chamfer lies (`dir`, unit): into the object
// at an outer edge, into the corner's empty side at an inner one. Not valid for an edge without two faces.
struct EdgeHandle {
    ON_3dPoint base = ON_3dPoint::UnsetPoint;
    ON_3dVector dir = ON_3dVector::ZeroVector;
    bool convex = true;
    bool valid() const { return base.IsValid() && !dir.IsZero(); }
    ON_3dPoint tip(double size) const { return base + size * dir; }
};
EdgeHandle edgeHandle(const ON_Brep& b, int edge);
// The same at `t` along the edge (0 its start, 1 its end; taken just inside the ends), for FilletEdge Variable's arrows
// at the ends and at points added (batch 25D, docs/commands/fillet_variable.md).
EdgeHandle edgeHandleAt(const ON_Brep& b, int edge, double t);
// At `t` along the edge: the point there and, for each of its two faces (its trims m_ti[0], m_ti[1]), the direction
// along that face, square to the edge and away from it (ChamferEdge TwoDistances' arrows). False without two faces.
bool edgeFaceDirections(const ON_Brep& b, int edge, double t, ON_3dPoint& at, ON_3dVector inward[2]);
// The face ChamferEdge measures its first distance on (index into b.m_F): of the edge's two, the one whose outward
// normal points more up (Z), then along Y, then X; -1 without two faces.
int firstChamferFace(const ON_Brep& b, int edge);
// Which of the edge's trims (0 or 1) is on `face`; -1 when neither is.
int edgeFaceSlot(const ON_Brep& b, int edge, int face);

// Where along the arrow's line the mouse ray passes nearest (the parameter: distance from base along dir).
double alongHandle(const EdgeHandle& h, const ON_Line& ray);

// A size kept to steps of `step` (none when step <= 0), never less than one step (or `least`).
double snapSize(double size, double step, double least);

// The distance from a point to an edge (an object snap dragged to: its distance from the edge is the size).
double distanceToEdge(const ON_Brep& b, int edge, const ON_3dPoint& p);

// The edges joined to `edge` end to end and tangent there (within `degrees`), each between two faces: `edge` first,
// then the rest of the chain. A closed chain stops where it began.
std::vector<int> tangentEdgeChain(const ON_Brep& b, int edge, double degrees = 2.0);

// Edges picked on their own (Document::edgeParts), drawn called out.
std::vector<PreviewMarks> edgePartMarks(const Document& doc);

}  // namespace dn
