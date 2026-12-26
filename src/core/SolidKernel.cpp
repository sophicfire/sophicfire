// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SolidKernel.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <mutex>
#include <set>

#include "core/CurveMath.h"
#include "core/DivideCreases.h"

namespace dn {

namespace {

std::atomic<SolidKernel> s_kernel{SolidKernel::Auto};

std::mutex& occtLock()
{
    static std::mutex m;
    return m;
}
OcctEdgeRounding& occtRounding()
{
    static OcctEdgeRounding f;
    return f;
}

EdgeRoundResult current(const ON_Brep& b, const std::vector<int>& edges, double size, bool chamfer, double tol)
{
    EdgeRoundResult r;
    r.kernel = "Sophicfire";
    // Corners the current algorithm cannot do yet (docs/commands/fillet_corners.md): nothing is made, those edges fail.
    std::string why;
    const std::vector<int> corner = cornersNotDone(b, edges, chamfer, why);
    if (!corner.empty()) {
        r.failed = corner;
        r.why.assign(corner.size(), why);
        return r;
    }
    FilletResult f = chamfer ? chamferEdges(b, edges, size, tol) : filletEdges(b, edges, size, tol);
    static_cast<FilletResult&>(r) = std::move(f);
    return r;
}

}  // namespace

SolidKernel solidKernel() { return s_kernel.load(); }
void setSolidKernel(SolidKernel k) { s_kernel.store(k); }

const char* kernelName(SolidKernel k)
{
    switch (k) {
    case SolidKernel::Auto: return "Auto";
    case SolidKernel::DNURBS: return "Sophicfire";
    case SolidKernel::OCCT: return "OCCT";
    }
    return "Auto";
}

std::optional<SolidKernel> parseKernel(const std::string& name)
{
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (n == "auto") return SolidKernel::Auto;
    if (n == "sophicfire" || n == "dnurbs") return SolidKernel::DNURBS;  // dnurbs: the name before 2026-11-24
    if (n == "occt") return SolidKernel::OCCT;
    return std::nullopt;
}

void setOcctEdgeRounding(OcctEdgeRounding f)
{
    std::lock_guard<std::mutex> g(occtLock());
    occtRounding() = std::move(f);
}

bool occtAvailable()
{
    std::lock_guard<std::mutex> g(occtLock());
    return bool(occtRounding());
}

std::string checkRounded(const ON_Brep& before, const ON_Brep& after, double tol)
{
    if (!after.IsValid()) return "the result is not a valid polysurface";
    if (before.IsSolid() && !after.IsSolid()) return "the result is not closed";
    if (after.m_F.Count() < before.m_F.Count()) return "faces were lost";
    // Rounding and chamfering only take material off or fill an inner corner: nothing goes outside the object's box.
    ON_BoundingBox box = before.BoundingBox();
    const double pad = std::max(10 * tol, 1e-6 * box.Diagonal().Length());
    box.m_min -= ON_3dVector(pad, pad, pad);
    box.m_max += ON_3dVector(pad, pad, pad);
    // The edges' tight box: the faces' surfaces may reach past their trims (OCCT's do), and a NURBS curve's control points
    // past the curve.
    ON_BoundingBox got;
    for (int i = 0; i < after.m_E.Count(); ++i) after.m_E[i].GetTightBoundingBox(got, got.IsValid());
    if (!got.IsValid() || !box.Includes(got)) return "the result goes outside the object";
    return {};
}

const char* const kShapingNeedsOcct = "variable radii and chamfers with two distances need OCCT, which is not in this build";

namespace {
OcctEdgeShaping& occtShaping()
{
    static OcctEdgeShaping f;
    return f;
}
}  // namespace

void setOcctEdgeShaping(OcctEdgeShaping f)
{
    std::lock_guard<std::mutex> g(occtLock());
    occtShaping() = std::move(f);
}

bool occtShapingAvailable()
{
    std::lock_guard<std::mutex> g(occtLock());
    return bool(occtShaping());
}

OcctEdgeResult occtShapeEdgesUnchecked(const ON_Brep& b, const std::vector<EdgeShape>& edges, bool chamfer, double tol)
{
    OcctEdgeShaping occt;
    {
        std::lock_guard<std::mutex> g(occtLock());
        occt = occtShaping();
    }
    if (!occt) {
        OcctEdgeResult r;
        r.why = kShapingNeedsOcct;
        return r;
    }
    return occt(b, edges, chamfer, tol);
}

EdgeRoundResult shapeEdges(const ON_Brep& b, const std::vector<EdgeShape>& edges, bool chamfer, double tol)
{
    OcctEdgeShaping occt;
    {
        std::lock_guard<std::mutex> g(occtLock());
        occt = occtShaping();
    }
    EdgeRoundResult r;
    r.kernel = "OCCT";
    std::vector<int> asked;
    for (const auto& e : edges) asked.push_back(e.edge);
    if (!occt) {
        r.failed = asked;
        r.why.assign(asked.size(), kShapingNeedsOcct);
        return r;
    }
    OcctEdgeResult o = occt(b, edges, chamfer, tol);
    std::string why = o.why;
    if (o.brep && o.failed.empty()) {
        const std::string bad = checkRounded(b, *o.brep, tol);
        if (bad.empty()) {
            r.brep = std::move(o.brep);
            return r;
        }
        why = "OCCT's result failed the check: " + bad;
    }
    r.failed = o.failed.empty() ? asked : o.failed;
    r.why.assign(r.failed.size(), why.empty() ? std::string("OCCT could not do it") : why);
    return r;
}

namespace {

// The chosen edges in groups that touch (share a vertex): the separate chains.
std::vector<std::vector<int>> edgeChains(const ON_Brep& b, const std::vector<int>& edges)
{
    std::vector<std::vector<int>> groups;
    std::vector<bool> used(edges.size(), false);
    for (size_t i = 0; i < edges.size(); ++i) {
        if (used[i]) continue;
        std::vector<int> g{edges[i]};
        used[i] = true;
        for (bool grew = true; grew;) {
            grew = false;
            for (size_t j = 0; j < edges.size(); ++j) {
                if (used[j] || edges[j] < 0 || edges[j] >= b.m_E.Count()) continue;
                const ON_BrepEdge& ej = b.m_E[edges[j]];
                bool touches = false;
                for (int e : g)
                    if (e >= 0 && e < b.m_E.Count())
                        for (int a = 0; a < 2; ++a)
                            for (int c = 0; c < 2; ++c) touches = touches || b.m_E[e].m_vi[a] == ej.m_vi[c];
                if (touches) {
                    g.push_back(edges[j]);
                    used[j] = true;
                    grew = true;
                }
            }
        }
        groups.push_back(std::move(g));
    }
    return groups;
}

ON_3dPoint edgeMiddle(const ON_BrepEdge& e) { return e.PointAt(e.Domain().Mid()); }

// The edge of `b` whose middle is at `p` (an edge an earlier rounding left as it was), or -1.
int edgeAt(const ON_Brep& b, const ON_3dPoint& p, double tol)
{
    int best = -1;
    double bestD = std::max(tol * 10, 1e-6);
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const double d = edgeMiddle(b.m_E[i]).DistanceTo(p);
        if (d < bestD) bestD = d, best = i;
    }
    return best;
}

}  // namespace

std::vector<std::vector<int>> separateChains(const ON_Brep& b, const std::vector<int>& edges) { return edgeChains(b, edges); }

EdgeRoundResult finishByChains(const ON_Brep& b, const std::vector<int>& edges, double tol, const ChainFinisher& one)
{
    EdgeRoundResult out;
    const auto chains = edgeChains(b, edges);
    if (chains.size() < 2) {
        out.failed = edges;
        return out;
    }
    // Where each chain's edges are, to find them again after the chains before it changed the brep.
    std::vector<std::vector<ON_3dPoint>> at;
    for (const auto& c : chains) {
        at.emplace_back();
        for (int e : c) at.back().push_back(edgeMiddle(b.m_E[e]));
    }
    std::unique_ptr<ON_Brep> cur(b.Duplicate());
    std::vector<std::string> kernels;
    for (size_t ci = 0; ci < chains.size(); ++ci) {
        std::vector<int> now;
        for (const ON_3dPoint& p : at[ci])
            if (const int e = edgeAt(*cur, p, tol); e >= 0) now.push_back(e);
        if (now.size() != chains[ci].size()) {
            out.failed = chains[ci];
            out.why.assign(out.failed.size(), "chain " + std::to_string(ci + 1) + "'s edges were not found again after the chains before it");
            return out;
        }
        EdgeRoundResult r = one(*cur, now);
        if (!r.brep || !r.failed.empty()) {
            out.failed = chains[ci];
            out.why.assign(out.failed.size(), "chain " + std::to_string(ci + 1) + " of " + std::to_string(chains.size()) + ": " +
                                                  (r.why.empty() ? std::string("the kernel made nothing") : r.why[0]));
            return out;
        }
        cur = std::move(r.brep);
        if (!r.kernel.empty() && std::find(kernels.begin(), kernels.end(), r.kernel) == kernels.end()) kernels.push_back(r.kernel);
    }
    out.brep = std::move(cur);
    out.kernel = kernels.empty() ? std::string("Sophicfire") : kernels.front();
    for (size_t k = 1; k < kernels.size(); ++k) out.kernel += " + " + kernels[k];
    out.notes.push_back("rounded one chain at a time (" + std::to_string(chains.size()) + " chains)");
    return out;
}

EdgeRoundResult roundByChains(const ON_Brep& b, const std::vector<int>& edges, double size, bool chamfer, double tol)
{
    return finishByChains(b, edges, tol, [&](const ON_Brep& cur, const std::vector<int>& now) {
        return roundEdges(cur, now, size, chamfer, tol, SolidKernel::Auto);
    });
}

namespace {

// 2026-12-26 (card HARD, 11_free_loft_rim). A face that folds along lines (creases: a loft through a section with a
// corner is one face with the fold in it) cannot be moved a distance as one surface: across a fold the moved surface
// would have to tear or cross itself. A fillet beside such a face was refused with "The radius is too large for the
// faces' curvature here", whatever the radius (r 0.1 on a face whose tightest bend is 1.8). Divided along its folds
// (as DivideAlongCreases does: more than a degree), every piece is smooth, and the edges are rounded across the folds'
// ends like any chain of edges; the result keeps the faces divided, which is said.
constexpr double kFold = ON_PI / 180.0;

// How many lines the faces beside `edges` fold along.
int foldsBeside(const ON_Brep& b, const std::vector<int>& edges)
{
    std::set<int> faces;
    for (int ei : edges) {
        if (ei < 0 || ei >= b.m_E.Count()) continue;
        const ON_BrepEdge& e = b.m_E[ei];
        for (int k = 0; k < e.m_ti.Count(); ++k) faces.insert(b.m_T[e.m_ti[k]].FaceIndexOf());
    }
    int folds = 0;
    for (int f : faces)
        if (f >= 0) folds += int(creasesOf(b.m_F[f], false, kFold).size());
    return folds;
}

// The edges of `divided` that lie on one of `edges` of `b` (an edge crossed by a fold's end is in pieces now).
std::vector<int> sameEdges(const ON_Brep& b, const std::vector<int>& edges, const ON_Brep& divided, double tol)
{
    std::vector<int> out;
    for (int i = 0; i < divided.m_E.Count(); ++i) {
        const ON_BrepEdge& e = divided.m_E[i];
        const ON_Interval d = e.Domain();
        for (int ei : edges) {
            if (ei < 0 || ei >= b.m_E.Count()) continue;
            const ON_BrepEdge& o = b.m_E[ei];
            bool on = true;
            for (double f : {0.0, 0.25, 0.5, 0.75, 1.0}) {
                const ON_3dPoint p = e.PointAt(d.ParameterAt(f));
                on = on && p.DistanceTo(o.PointAt(closestParameter(o, p))) <= 2 * tol;
            }
            if (on) {
                out.push_back(i);
                break;
            }
        }
    }
    return out;
}

thread_local bool t_dividing = false;

// The edges rounded on the brep divided along its faces' folds; nothing (no brep, no failed edges) when the faces beside
// the edges have none. `folds`: how many lines.
EdgeRoundResult roundAcrossFolds(const ON_Brep& b, const std::vector<int>& edges, double size, bool chamfer, double tol, int& folds)
{
    EdgeRoundResult r;
    folds = t_dividing ? 0 : foldsBeside(b, edges);
    if (!folds) return r;
    CreaseResult d = divideAlongCreases(b, false, kFold, tol);
    if (!d.brep) {
        r.failed = edges;
        r.why.assign(edges.size(), d.why.empty() ? "the face could not be divided along its folds" : d.why);
        return r;
    }
    const std::vector<int> now = sameEdges(b, edges, *d.brep, tol);
    if (now.empty()) {
        r.failed = edges;
        r.why.assign(edges.size(), "the edges were not found again on the divided faces");
        return r;
    }
    t_dividing = true;
    EdgeRoundResult made = roundEdges(*d.brep, now, size, chamfer, tol, SolidKernel::Auto);
    t_dividing = false;
    if (made.brep && made.failed.empty()) {
        made.notes.push_back("A face beside the edge" + std::string(edges.size() == 1 ? "" : "s") + " folds along " + std::to_string(folds) +
                             (folds == 1 ? " line (a crease)" : " lines (creases)") +
                             ": it was divided along them first, as DivideAlongCreases does, and stays divided.");
        return made;
    }
    r.failed = edges;
    r.why.assign(edges.size(), made.why.empty() ? "it could not be done on the divided faces either" : made.why[0]);
    return r;
}

}  // namespace

EdgeRoundResult roundEdges(const ON_Brep& b, const std::vector<int>& edges, double size, bool chamfer, double tol,
                           SolidKernel kernel)
{
    OcctEdgeRounding occt;
    {
        std::lock_guard<std::mutex> g(occtLock());
        occt = occtRounding();
    }
    if (kernel == SolidKernel::DNURBS) return current(b, edges, size, chamfer, tol);
    std::string fallback;
    if (!occt) {
        // Auto without OCCT is simply the current algorithm; OCCT asked for by name is worth a word.
        if (kernel == SolidKernel::OCCT) fallback = "OCCT is not in this build";
    } else {
        OcctEdgeResult o = occt(b, edges, size, chamfer, tol);
        if (o.brep && o.failed.empty()) {
            const std::string bad = checkRounded(b, *o.brep, tol);
            if (bad.empty()) {
                EdgeRoundResult r;
                r.kernel = "OCCT";
                r.brep = std::move(o.brep);
                return r;
            }
            fallback = "OCCT's result failed the check: " + bad;
        } else {
            fallback = "OCCT could not do it" + (o.why.empty() ? std::string() : ": " + o.why);
        }
        if (kernel == SolidKernel::OCCT) {
            // Only OCCT was asked for: its failure is the answer.
            EdgeRoundResult r;
            r.kernel = "OCCT";
            r.failed = o.failed.empty() ? edges : o.failed;
            r.why.assign(r.failed.size(), o.why.empty() ? fallback : o.why);
            return r;
        }
    }
    EdgeRoundResult r = current(b, edges, size, chamfer, tol);
    r.fallback = fallback;
    if (kernel == SolidKernel::Auto && (!r.brep || !r.failed.empty())) {
        // A face that folds along lines: divided along them, then again (see roundAcrossFolds).
        int folds = 0;
        EdgeRoundResult across = roundAcrossFolds(b, edges, size, chamfer, tol, folds);
        if (across.brep && across.failed.empty()) return across;
        if (folds) {
            // Not made either way: the reason is the folds, not the radius the first try named.
            const std::string lines = std::to_string(folds) + (folds == 1 ? " line (a crease)" : " lines (creases)");
            r.failed = r.failed.empty() ? edges : r.failed;
            r.why.assign(r.failed.size(), "A face beside the edge folds along " + lines + ", and the " + (chamfer ? "chamfer" : "fillet") +
                                              " across them could not be made" + (across.why.empty() ? std::string() : " (on the faces divided along them: " + across.why[0] + ")") +
                                              ". Make the face without the fold (a loft through smooth sections, or Rebuild), or round the edge's smooth stretches only.");
            return r;
        }
        // 2026-11-21: several separate chains (three collar seams on one body) that neither kernel did together, while
        // each chain alone worked, some with OCCT and one only with ours. Round them one chain at a time, each with
        // whichever kernel does it, on the result of the one before.
        if (EdgeRoundResult byChain = roundByChains(b, edges, size, chamfer, tol); byChain.brep && byChain.failed.empty()) {
            byChain.fallback = fallback;
            return byChain;
        }
    }
    return r;
}

}  // namespace dn
