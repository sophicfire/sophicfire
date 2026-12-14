// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Which kernel rounds and chamfers edges (docs/commands/fillet_drag.md, docs/commands/occt_boolean_fillet.md): the
// setting Kernel=Auto|DNURBS|OCCT (Settings > Modeling). The core does not link OCCT: a program built with it installs
// OCCT's way of rounding edges here (setOcctEdgeRounding) as it starts; without it OCCT is simply not there and the
// current algorithm (FilletEdge.h) is used.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/FilletEdge.h"

namespace dn {

enum class SolidKernel { Auto, DNURBS, OCCT };

SolidKernel solidKernel();
void setSolidKernel(SolidKernel k);
const char* kernelName(SolidKernel k);  // "Auto", "Sophicfire", "OCCT"
std::optional<SolidKernel> parseKernel(const std::string& name);  // case-insensitive

// OCCT's answer for a set of edges of one brep: the rounded brep (null: not done), the input edges it could not do
// (indices into b.m_E), and why.
struct OcctEdgeResult {
    std::unique_ptr<ON_Brep> brep;
    std::vector<int> failed;
    std::string why;
};
using OcctEdgeRounding =
    std::function<OcctEdgeResult(const ON_Brep& b, const std::vector<int>& edges, double size, bool chamfer, double tol)>;
void setOcctEdgeRounding(OcctEdgeRounding f);
bool occtAvailable();

// FilletEdge / ChamferEdge's edges rounded with the kernel the setting asks for. Auto: OCCT first; when it fails, or
// what it made does not pass the checks (a valid brep; closed when the input was; no fewer faces than the input; inside
// the input's box), the current algorithm. `kernel` says which one made the result ("OCCT" or "DNURBS"), `fallback` why
// OCCT was not used (empty when it was, or was not asked).
struct EdgeRoundResult : FilletResult {
    std::string kernel;
    std::string fallback;
};
EdgeRoundResult roundEdges(const ON_Brep& b, const std::vector<int>& edges, double size, bool chamfer, double tol,
                           SolidKernel kernel = solidKernel());

// Separate chains of `edges` rounded one after another, each with whichever kernel does it (Auto); fails as a whole.
EdgeRoundResult roundByChains(const ON_Brep& b, const std::vector<int>& edges, double size, bool chamfer, double tol);

// Card 37B: `edges` in groups that touch (share a vertex): the separate chains, in the order first met.
std::vector<std::vector<int>> separateChains(const ON_Brep& b, const std::vector<int>& edges);
// Card 37B: the separate chains of `edges` finished one after another by `one` (on the result of the chain before; each
// chain's edges found again by where their middles were). Null brep, every edge of the chain that failed in `failed`,
// when one fails. Fewer than two chains: nothing done (failed = edges).
using ChainFinisher = std::function<EdgeRoundResult(const ON_Brep& b, const std::vector<int>& edges)>;
EdgeRoundResult finishByChains(const ON_Brep& b, const std::vector<int>& edges, double tol, const ChainFinisher& one);

// The checks OCCT's result has to pass (empty) or the first it fails.
std::string checkRounded(const ON_Brep& before, const ON_Brep& after, double tol);

// ---- batch 25D (docs/commands/fillet_variable.md): variable radius fillets and chamfers with two distances, or a
// distance and an angle. Only OCCT does these.
struct EdgeShape {
    int edge = -1;  // index into b.m_E
    // Fillet: the radius at points along the edge (its ends among them, in any order). The radius between them follows
    // a smooth law through them along the whole tangent chain the edge is in.
    std::vector<std::pair<ON_3dPoint, double>> radii;
    // Chamfer: `d1` measured on face `face` (index into b.m_F, one of the edge's two), `d2` on the other; or, with
    // `angle` (degrees, > 0), `d1` on `face` and the chamfer's angle to that face instead of d2.
    double d1 = 0, d2 = 0, angle = 0;
    int face = -1;
};
using OcctEdgeShaping =
    std::function<OcctEdgeResult(const ON_Brep& b, const std::vector<EdgeShape>& edges, bool chamfer, double tol)>;
void setOcctEdgeShaping(OcctEdgeShaping f);
bool occtShapingAvailable();
// The edges shaped by OCCT, its result checked as roundEdges checks it (checkRounded). Without OCCT nothing is made:
// every edge fails with why "needs OCCT". `kernel` is "OCCT".
EdgeRoundResult shapeEdges(const ON_Brep& b, const std::vector<EdgeShape>& edges, bool chamfer, double tol);
// Card SDF-CONV: OCCT's answer as it comes (no checkRounded; the caller checks what it needs).
OcctEdgeResult occtShapeEdgesUnchecked(const ON_Brep& b, const std::vector<EdgeShape>& edges, bool chamfer, double tol);
// What shapeEdges says without OCCT.
extern const char* const kShapingNeedsOcct;

}  // namespace dn
