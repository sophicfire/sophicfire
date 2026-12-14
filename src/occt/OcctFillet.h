// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FilletEdge and ChamferEdge with OCCT (docs/commands/fillet_drag.md, OCCT step three): the brep is turned into an OCCT
// shape (OcctConvert), its edges rounded (BRepFilletAPI_MakeFillet) or chamfered (BRepFilletAPI_MakeChamfer), checked
// by OCCT and brought back. The core does not link OCCT: the program installs this with dn::setOcctEdgeRounding.

#include <cstdio>
#include <functional>
#include <vector>

#include "core/SolidKernel.h"

namespace dn::occt {

// One brep's edges (indices into b.m_E) rounded with `size` (the radius, or the chamfer's distance). Never throws.
OcctEdgeResult roundEdges(const ON_Brep& b, const std::vector<int>& edges, double size, bool chamfer, double tol);

// Variable radius fillets and chamfers with two distances (docs/commands/fillet_variable.md): the edges added, each tangent
// chain (OCCT's contour) given the radius law through the points of its edges (by their place along the whole chain).
OcctEdgeResult shapeEdges(const ON_Brep& b, const std::vector<EdgeShape>& edges, bool chamfer, double tol);

// Card 75B (docs/commands/batch75_leftover_fixes.md, 一 2): OCCT's fillet and chamfer builders can crash the process
// (a segmentation fault in ChFi3d_FilBuilder::PerformTwoCorner on some rims) or run for minutes without looking at the
// interrupt. `work` is run in a child process (fork) that is thrown away: the answer comes back through a pipe (the brep
// as a 3dm archive); a crash, a run past `seconds`, or the caller's interrupt (core/Interrupt.h) kills the child and is an
// answer with no brep, every edge in `failed` (`edges`) and why in words. seconds <= 0: run here, as before.
OcctEdgeResult inChild(const std::function<OcctEdgeResult()>& work, const std::vector<int>& edges, double seconds);
// The time a child gets (default 30 s; DNURBS_OCCT_SECONDS sets it at start, 0 runs OCCT in this process).
void setChildSeconds(double seconds);
double childSeconds();

// dn::setOcctEdgeRounding and dn::setOcctEdgeShaping: roundEdges and shapeEdges, each in a child (inChild).
void installEdgeRounding();

#ifdef _WIN32
// The whole of SophicfireEdgeWorker.exe (src/occt/EdgeWorker.cpp): one request read from `in`, its answer written
// to `out`.
int edgeWorkerMain(std::FILE* in, std::FILE* out);
#endif

}  // namespace dn::occt
