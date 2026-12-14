// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SK-ROUND: Sketch objects after NURBS edits (SketchNurbsEdit.h).
#include "core/SketchNurbsEdit.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <optional>
#include <memory>
#include <set>
#include <vector>

#include "core/Document.h"
#include "core/History.h"
#include "core/SketchModel.h"
#include "core/Tr.h"

namespace dn {

namespace {

int g_roundSegments = 12;

// A curve's points if it is straight or a polyline.
bool straightPoints(const ON_Curve& c, double tol, std::vector<ON_3dPoint>& pts)
{
    pts.clear();
    ON_SimpleArray<ON_3dPoint> a;
    if (c.IsPolyline(&a) >= 2) {
        for (int i = 0; i < a.Count(); ++i) pts.push_back(a[i]);
        return true;
    }
    if (c.IsLinear(tol)) {
        pts = {c.PointAtStart(), c.PointAtEnd()};
        return true;
    }
    return false;
}

// A curve divided into n pieces of about equal length (openNURBS has no arc length: dense chords).
std::vector<ON_3dPoint> dividedPoints(const ON_Curve& c, int n)
{
    const ON_Interval d = c.Domain();
    const int m = std::max(64, 24 * n);
    std::vector<double> t(size_t(m) + 1), len(size_t(m) + 1, 0.0);
    ON_3dPoint prev = c.PointAt(d.Min());
    for (int i = 0; i <= m; ++i) {
        t[size_t(i)] = d.ParameterAt(double(i) / m);
        const ON_3dPoint p = c.PointAt(t[size_t(i)]);
        if (i > 0) len[size_t(i)] = len[size_t(i) - 1] + p.DistanceTo(prev);
        prev = p;
    }
    std::vector<ON_3dPoint> out;
    out.push_back(c.PointAtStart());
    size_t k = 1;
    for (int j = 1; j < n; ++j) {
        const double want = len.back() * j / n;
        while (k < len.size() - 1 && len[k] < want) ++k;
        const double span = len[k] - len[k - 1];
        const double f = span > 0 ? (want - len[k - 1]) / span : 0;
        out.push_back(c.PointAt(t[k - 1] + f * (t[k] - t[k - 1])));
    }
    out.push_back(c.PointAtEnd());
    return out;
}

// Newell's normal of a loop (not unitized).
ON_3dVector newell(const std::vector<ON_3dPoint>& pts)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < pts.size(); ++i) {
        const ON_3dPoint& a = pts[i];
        const ON_3dPoint& b = pts[(i + 1) % pts.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

bool planarWithin(const std::vector<ON_3dPoint>& pts, double tol)
{
    if (pts.size() <= 3) return true;
    ON_3dVector n = newell(pts);
    if (!n.Unitize()) return false;
    for (const auto& p : pts)
        if (std::abs((p - pts[0]) * n) > tol) return false;
    return true;
}

std::string lowerText(std::string s)
{
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

// The step rounds edges (its curved faces become facets): FilletEdge, BlendEdge, SketchFilletEdge (ChamferEdge's faces
// are flat already).
bool roundingStep(const std::string& name)
{
    const std::string n = lowerText(name);
    return n.find("filletedge") != std::string::npos || n.find("blendedge") != std::string::npos ||
           n.find("chamferedge") != std::string::npos;
}

// Edge flags of `before` put on the edges of `now` between the same two points (soft, hidden, the curve it is a piece of).
void keepFlags(SketchModel& now, const SketchModel& before)
{
    for (const auto& e : before.edges()) {
        if (!e.alive || (!e.soft && !e.hidden && e.curve < 0)) continue;
        const int a = now.findVertex(before.point(e.v[0])), b = now.findVertex(before.point(e.v[1]));
        if (a < 0 || b < 0) continue;
        const int ne = now.findEdge(a, b);
        if (ne < 0) continue;
        if (e.soft) now.setEdgeSoft(ne, true);
        if (e.hidden) now.setEdgeHidden(ne, true);
        if (e.curve >= 0 && now.edges()[size_t(ne)].curve < 0) now.setEdgeCurve(ne, e.curve);
    }
}

int maxCurve(const SketchModel& m)
{
    int c = -1;
    for (const auto& e : m.edges())
        if (e.alive) c = std::max(c, e.curve);
    return c;
}

bool sameTopologyCounts(const ON_Geometry& a, const ON_Geometry& b)
{
    const auto* x = ON_Brep::Cast(&a);
    const auto* y = ON_Brep::Cast(&b);
    if (!x || !y) return ON_Curve::Cast(&a) && ON_Curve::Cast(&b);
    return x->m_F.Count() == y->m_F.Count() && x->m_E.Count() == y->m_E.Count() && x->m_V.Count() == y->m_V.Count() &&
           x->m_C3.Count() == y->m_C3.Count();
}

}  // namespace

int sketchRoundSegments() { return g_roundSegments; }
void setSketchRoundSegments(int n) { g_roundSegments = std::clamp(n, 1, 1000); }

bool sketchFromRoundedBrep(const ON_Brep& b, int segments, double tol, SketchModel& out, std::string* why, int firstCurve)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    segments = std::max(1, segments);
    out = SketchModel(tol);
    // Every edge as points along it (from its start vertex to its end vertex), curved ones divided.
    const int ne = b.m_E.Count();
    std::vector<std::vector<ON_3dPoint>> edgePts(static_cast<size_t>(ne));
    std::vector<char> curved(static_cast<size_t>(ne), 0);
    for (int ei = 0; ei < ne; ++ei) {
        const ON_BrepEdge& E = b.m_E[ei];
        if (E.m_edge_index < 0) continue;
        std::vector<ON_3dPoint> pts;
        if (!straightPoints(E, tol, pts)) {
            pts = dividedPoints(E, segments);
            curved[size_t(ei)] = 1;
        }
        pts.front() = b.m_V[E.m_vi[0]].point;
        pts.back() = b.m_V[E.m_vi[1]].point;
        edgePts[size_t(ei)] = std::move(pts);
    }
    // A trim's points in the loop's direction.
    auto trimPts = [&](const ON_BrepTrim& T) {
        std::vector<ON_3dPoint> p = edgePts[size_t(T.m_ei)];
        if (T.m_bRev3d) std::reverse(p.begin(), p.end());
        return p;
    };
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> softPairs;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& F = b.m_F[fi];
        const ON_Surface* S = F.SurfaceOf();
        if (!S) return fail("A face has no surface.");
        const ON_Color pc = F.PerFaceColor();
        const ON_Color color = pc != ON_Color::UnsetColor ? pc : ON_Color::UnsetColor;
        ON_Plane pl;
        if (S->IsPlanar(&pl, tol)) {
            const ON_Interval du = S->Domain(0), dv = S->Domain(1);
            const ON_3dVector sn = S->NormalAt(du.Mid(), dv.Mid());
            ON_3dVector z = pl.zaxis;
            if (sn.IsValid() && sn * z < 0) z = -z;
            if (F.m_bRev) z = -z;
            std::vector<ON_3dPoint> outer;
            std::vector<std::vector<ON_3dPoint>> holes;
            for (int k = 0; k < F.m_li.Count(); ++k) {
                const ON_BrepLoop& L = b.m_L[F.m_li[k]];
                std::vector<ON_3dPoint> loop;
                for (int t = 0; t < L.m_ti.Count(); ++t) {
                    const ON_BrepTrim& T = b.m_T[L.m_ti[t]];
                    if (T.m_ei < 0) continue;
                    const auto p = trimPts(T);
                    for (size_t i = 0; i + 1 < p.size(); ++i) loop.push_back(p[i]);
                }
                if (loop.size() < 3) continue;
                if (L.m_type == ON_BrepLoop::outer && outer.empty()) outer = std::move(loop);
                else holes.push_back(std::move(loop));
            }
            if (outer.empty()) return fail("A face has no outer loop.");
            if (out.addFaceRaw(outer, holes, z, color) < 0) return fail("A flat face could not be read.");
            continue;
        }
        // A curved face: one loop, two curved sides (runs of curved edges) and straight ones between them.
        if (F.m_li.Count() != 1) return fail("A curved face has holes: it cannot be made flat facets.");
        const ON_BrepLoop& L = b.m_L[F.m_li[0]];
        struct Run {
            bool curved = false;
            std::vector<ON_3dPoint> pts;
        };
        std::vector<Run> runs;
        for (int t = 0; t < L.m_ti.Count(); ++t) {
            const ON_BrepTrim& T = b.m_T[L.m_ti[t]];
            if (T.m_ei < 0) continue;  // a collapsed side (a point)
            const bool c = curved[size_t(T.m_ei)] != 0;
            const auto p = trimPts(T);
            if (runs.empty() || runs.back().curved != c) runs.push_back({c, {}});
            auto& r = runs.back().pts;
            for (const auto& q : p)
                if (r.empty() || r.back().DistanceTo(q) > tol) r.push_back(q);
        }
        if (runs.size() > 1 && runs.front().curved == runs.back().curved) {  // the loop's start fell inside a run
            auto& last = runs.back().pts;
            for (const auto& q : runs.front().pts)
                if (last.empty() || last.back().DistanceTo(q) > tol) last.push_back(q);
            runs.erase(runs.begin());
        }
        std::vector<size_t> cr;
        for (size_t i = 0; i < runs.size(); ++i)
            if (runs[i].curved) cr.push_back(i);
        const double sign = F.m_bRev ? -1.0 : 1.0;
        if (cr.size() != 2) {
            // A corner where rounds meet (or another patch): triangles from a point of the surface in its middle (the
            // middle of its trims in the surface's parameters) to each piece of its sides.
            std::vector<ON_3dPoint> loop;
            for (const auto& r : runs)
                for (const auto& q : r.pts)
                    if (loop.empty() || loop.back().DistanceTo(q) > tol) loop.push_back(q);
            while (loop.size() > 1 && loop.front().DistanceTo(loop.back()) <= tol) loop.pop_back();
            if (loop.size() < 3) return fail("A curved face is too small to be made flat facets.");
            ON_2dPoint mid(0, 0);
            int count = 0;
            for (int t = 0; t < L.m_ti.Count(); ++t) {
                const ON_BrepTrim& T = b.m_T[L.m_ti[t]];
                for (int i = 0; i < 8; ++i) {
                    const ON_3dPoint q = T.PointAt(T.Domain().ParameterAt(i / 8.0));
                    mid.x += q.x, mid.y += q.y, ++count;
                }
            }
            if (count == 0) return fail("A curved face has no sides.");
            mid.x /= count, mid.y /= count;
            const ON_3dPoint c = S->PointAt(mid.x, mid.y);
            for (size_t i = 0; i < loop.size(); ++i) {
                const ON_3dPoint& p0 = loop[i];
                const ON_3dPoint& p1 = loop[(i + 1) % loop.size()];
                std::vector<ON_3dPoint> tri{p0, p1, c};
                ON_3dVector n = newell(tri);
                if (!n.Unitize()) continue;
                if (out.addFaceRaw(tri, {}, sign * n, color) < 0) return fail("A facet could not be made.");
                softPairs.emplace_back(p0, c);
            }
            continue;
        }
        const std::vector<ON_3dPoint>& A = runs[cr[0]].pts;
        std::vector<ON_3dPoint> B = runs[cr[1]].pts;
        std::reverse(B.begin(), B.end());
        // Which way the facets face (`sign`): the loop goes round the surface's normal, the face's front is it (or reversed).
        auto addFacet = [&](std::vector<ON_3dPoint> poly) {
            std::vector<ON_3dPoint> clean;
            for (const auto& q : poly)
                if (clean.empty() || clean.back().DistanceTo(q) > tol) clean.push_back(q);
            while (clean.size() > 1 && clean.front().DistanceTo(clean.back()) <= tol) clean.pop_back();
            if (clean.size() < 3) return true;
            ON_3dVector n = newell(clean);
            if (!n.Unitize()) return true;  // no area
            return out.addFaceRaw(clean, {}, sign * n, color) >= 0;
        };
        // Facets between A[i..i+1] and B[j..j+1], walked by how far along each side they are.
        auto along = [](const std::vector<ON_3dPoint>& p) {
            std::vector<double> s(p.size(), 0.0);
            for (size_t i = 1; i < p.size(); ++i) s[i] = s[i - 1] + p[i].DistanceTo(p[i - 1]);
            if (s.back() > 0)
                for (double& x : s) x /= s.back();
            return s;
        };
        if (A.size() < 2 || B.size() < 2) return fail("A round's side is too short.");
        if (A.size() == B.size()) {
            for (size_t i = 0; i + 1 < A.size(); ++i) {
                std::vector<ON_3dPoint> quad{A[i], A[i + 1], B[i + 1], B[i]};
                if (planarWithin(quad, tol)) {
                    if (!addFacet(quad)) return fail("A facet could not be made.");
                } else {
                    if (!addFacet({A[i], A[i + 1], B[i + 1]}) || !addFacet({A[i], B[i + 1], B[i]})) return fail("A facet could not be made.");
                    softPairs.emplace_back(A[i], B[i + 1]);
                }
                if (i > 0) softPairs.emplace_back(A[i], B[i]);
            }
        } else {
            const auto sa = along(A), sb = along(B);
            size_t i = 0, j = 0;
            while (i + 1 < A.size() || j + 1 < B.size()) {
                const bool stepA = j + 1 >= B.size() || (i + 1 < A.size() && sa[i + 1] <= sb[j + 1]);
                if (stepA) {
                    if (!addFacet({A[i], A[i + 1], B[j]})) return fail("A facet could not be made.");
                    ++i;
                } else {
                    if (!addFacet({A[i], B[j + 1], B[j]})) return fail("A facet could not be made.");
                    ++j;
                }
                if (i + 1 < A.size() || j + 1 < B.size()) softPairs.emplace_back(A[i], B[j]);
            }
        }
    }
    // The edges inside rounds soft, each curved edge's pieces one curve.
    for (const auto& [p, q] : softPairs) {
        const int a = out.findVertex(p), c = out.findVertex(q);
        const int e = a >= 0 && c >= 0 ? out.findEdge(a, c) : -1;
        if (e >= 0) out.setEdgeSoft(e, true);
    }
    int curveId = firstCurve;
    for (int ei = 0; ei < ne; ++ei) {
        if (!curved[size_t(ei)]) continue;
        const auto& p = edgePts[size_t(ei)];
        for (size_t i = 0; i + 1 < p.size(); ++i) {
            const int a = out.findVertex(p[i]), c = out.findVertex(p[i + 1]);
            const int e = a >= 0 && c >= 0 ? out.findEdge(a, c) : -1;
            if (e >= 0) out.setEdgeCurve(e, curveId);
        }
        ++curveId;
    }
    if (b.IsSolid())
        for (int e = 0; e < int(out.edges().size()); ++e)
            if (out.edges()[size_t(e)].alive && out.facesOfEdge(e).size() != 2) return fail("The facets do not close.");
    if (out.faceCount() == 0) return fail("No faces.");
    return true;
}

std::string followSketchNurbsEdit(Document& doc, std::uint64_t id, const ON_Geometry* before, const std::string& stepName)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return {};
    // Marked now, or a Sketch object before the step whose result came back without the mark (a kernel builds a new
    // brep: ChamferEdge's own kernel does).
    const bool markedNow = SketchModel::isSketch(*o->geometry);
    const bool markedBefore = before && SketchModel::isSketch(*before);
    if (!markedNow && !markedBefore) return {};
    const double tol = doc.absoluteTolerance();
    std::optional<SketchModel> was;
    if (markedBefore) {
        SketchModel m(tol);
        if (m.fromGeometry(*before)) was = std::move(m);
    }
    const std::shared_ptr<const ON_Geometry> geom = o->geometry;  // kept while the object is replaced
    const auto* brep = ON_Brep::Cast(geom.get());
    if (!markedNow && !brep) return {};  // made something else of it (a mesh, a SubD): not a Sketch object any more
    SketchModel m(tol);
    if (m.fromGeometry(*geom, markedNow)) {
        // Moved, or its faces moved: the brep's order is the same, so are its flags. Added (copied): as it was.
        if (markedNow && (!before || !was || sameTopologyCounts(*before, *geom))) return {};
        // Its edges were made again (ChamferEdge ...): the flags go by where the edges are, written back as a Sketch model.
        for (int e = 0; e < int(m.edges().size()); ++e) {
            m.setEdgeSoft(e, false);
            m.setEdgeHidden(e, false);
            m.setEdgeCurve(e, -1);
        }
        if (was) keepFlags(m, *was);
        storeSketch(doc, id, m);
        return {};
    }
    std::string why;
    if (brep && roundingStep(stepName)) {
        SketchModel f(tol);
        const bool ok = sketchFromRoundedBrep(*brep, sketchRoundSegments(), tol, f, &why, was ? maxCurve(*was) + 1 : 0);
        if (ok) {
            if (was) keepFlags(f, *was);
            storeSketch(doc, id, f);
            return tr("%1: object %2 stays a Sketch object, its rounds made of flat facets (%3 across each; Segments= of "
                      "SketchFilletEdge sets how many). For a true NURBS round, run SketchToPolysurface first.",
                      stepName, std::to_string(id), std::to_string(sketchRoundSegments()));
        }
    }
    // Not readable as a Sketch model: a polysurface (or curve) now, the mark taken off.
    if (markedNow) {
        std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(geom->Duplicate()));
        if (!g) return {};
        g->SetUserString(kSketchKey, nullptr);
        g->SetUserString(kSketchGroupKey, nullptr);
        doc.replace(id, *g);
    }
    return tr("Object %1 is now a polysurface (Sketch editing off); SketchFromPolysurface turns it back where faces are planar.",
              std::to_string(id));
}

std::string sketchOnPolysurfaceNote(const Document& doc, const std::vector<ON_3dPoint>& pts, std::uint64_t target)
{
    if (target || pts.empty()) return {};
    const double tol = doc.absoluteTolerance();
    for (const Object& o : doc.objects()) {
        if (!o.geometry || !doc.isVisible(o) || SketchModel::isSketch(*o.geometry)) continue;
        const auto* b = ON_Brep::Cast(o.geometry.get());
        if (!b) continue;
        ON_BoundingBox bb = b->BoundingBox();
        bb.m_min -= ON_3dVector(tol, tol, tol);
        bb.m_max += ON_3dVector(tol, tol, tol);
        for (const auto& p : pts) {
            if (!bb.IsPointIn(p)) continue;
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                const ON_Surface* S = b->m_F[fi].SurfaceOf();
                ON_Plane pl;
                if (!S || !S->IsPlanar(&pl, tol) || std::abs(pl.DistanceTo(p)) > tol) continue;
                ON_BoundingBox fb = b->m_F[fi].BoundingBox();
                fb.m_min -= ON_3dVector(tol, tol, tol);
                fb.m_max += ON_3dVector(tol, tol, tol);
                if (fb.IsPointIn(p))
                    return tr("Drawn as a new Sketch object: the solid under it is a polysurface (SketchFromPolysurface "
                              "makes it a Sketch object, then drawing on it cuts into it).");
            }
        }
    }
    return {};
}

namespace {

// Sketch's own commands write Sketch models; every other step is looked at.
bool sketchOwnStep(const std::string& name)
{
    return name.rfind("Sketch", 0) == 0 && name != "SketchFilletEdge" && name != "SketchChamferEdge";
}

[[maybe_unused]] const bool kHook = addStepEndHook([](Document& doc) {
    const std::string name = doc.openStepName();
    if (sketchOwnStep(name)) return;
    for (const auto& [id, before] : doc.openStepObjects()) {
        const std::string line = followSketchNurbsEdit(doc, id, before.get(), name);
        if (!line.empty()) stepMessage(line);
    }
}, StepPass::Sketch);

}  // namespace

}  // namespace dn
