// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Check.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <sstream>

#include "core/CurveMath.h"
#include "core/SolidOrientation.h"

namespace dn {

namespace {

std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3g", v);
    return buf;
}

std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// openNURBS's first complaint in a few words (its own text follows in the details).
std::string reasonFrom(const std::string& log)
{
    auto has = [&](const char* s) { return log.find(s) != std::string::npos; };
    if (const size_t at = log.find(" to 3d edge is "); at != std::string::npos && has("Distance from"))
        return "an edge does not lie on its face (off by " + num(std::atof(log.c_str() + at + 15)) + ")";
    if (has("IsClosed() is false")) return "a closed edge's curve does not close";
    if (has("m_vi") || has("vertex")) return "a corner is not at the end of its edges";
    if (has("loop") && (has("not closed") || has("gap"))) return "a face's trim loop does not close";
    if (has("m_S[") || has("surface is not valid") || has("ON_Surface")) return "a face's surface itself is broken";
    if (has("m_T[") || has("trim")) return "a trim curve is not valid";
    if (has("m_E[") || has("edge")) return "an edge is not valid";
    if (has("m_F[") || has("face")) return "a face is not valid";
    return "openNURBS reports a problem";
}

std::vector<std::string> firstLines(const std::string& text, size_t n)
{
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line;
    while (out.size() < n && std::getline(in, line)) {
        line.erase(0, line.find_first_not_of(" \t"));
        if (!line.empty()) out.push_back(line);
    }
    return out;
}

// The farthest any edge lies from a face it bounds: points along each trim on the face's surface, against the edge.
// Edges farther from a face than 10 x tol but within their own recorded tolerance (joined with a gap, JoinEdge) are
// counted in `loose`, not as the worst gap.
struct Gap {
    double distance = 0;
    int edge = -1, face = -1;
    int loose = 0;
    double looseMax = 0;
};
Gap worstGap(const ON_Brep& b, double tol)
{
    Gap g;
    std::vector<char> counted(size_t(b.m_E.Count()), 0);
    for (int ti = 0; ti < b.m_T.Count(); ++ti) {
        const ON_BrepTrim& t = b.m_T[ti];
        const ON_BrepEdge* e = t.Edge();
        const ON_BrepFace* f = t.Face();
        if (!e || !f || !f->SurfaceOf()) continue;
        const ON_Interval d = t.Domain();
        for (int k = 0; k <= 8; ++k) {
            const ON_3dPoint uv = t.PointAt(d.ParameterAt(k / 8.0));
            const ON_3dPoint p = f->SurfaceOf()->PointAt(uv.x, uv.y);
            const double dist = e->PointAt(closestParameter(*e, p)).DistanceTo(p);
            if (dist > 10 * tol && dist <= e->m_tolerance * (1 + 1e-6) + tol) {
                if (!counted[size_t(e->m_edge_index)]) counted[size_t(e->m_edge_index)] = 1, ++g.loose;
                g.looseMax = std::max(g.looseMax, dist);
                continue;
            }
            if (dist > g.distance) g.distance = dist, g.edge = e->m_edge_index, g.face = f->m_face_index;
        }
    }
    return g;
}

}  // namespace

CheckResult checkGeometry(const ON_Geometry& g, double tol)
{
    CheckResult r;
    ON_wString ws;
    ON_TextLog log(ws);
    const bool ok = g.IsValid(&log);
    const std::string text = ON_String(ws).Array() ? ON_String(ws).Array() : "";
    if (!ok) {
        r.valid = false;
        r.summary = std::string("NOT valid — ") + reasonFrom(text) + ".";
        r.details = firstLines(text, 4);
        return r;
    }
    if (const auto* b = ON_Brep::Cast(&g)) {
        const Gap gap = worstGap(*b, tol);
        if (gap.distance > 10 * tol) {
            r.valid = false;
            r.summary = "NOT valid — an edge does not lie on its face (edge " + std::to_string(gap.edge) + ", face " +
                        std::to_string(gap.face) + ", off by " + num(gap.distance) + ").";
            return r;
        }
        size_t naked = 0, nonManifold = 0, shortEdges = 0;
        double shortest = ON_DBL_MAX;
        for (int ei = 0; ei < b->m_E.Count(); ++ei) {
            const ON_BrepEdge& e = b->m_E[ei];
            naked += e.m_ti.Count() == 1;
            nonManifold += e.m_ti.Count() > 2;
            const double len = arcLength(e, e.Domain().Min(), e.Domain().Max());
            if (len < 10 * tol) ++shortEdges, shortest = std::min(shortest, len);
        }
        const size_t faces = size_t(b->m_F.Count()), edges = size_t(b->m_E.Count());
        r.summary = "valid. ";
        if (b->IsSolid()) r.summary += faces == 1 ? "Closed surface" : "Closed solid";
        else r.summary += "Open: " + plural(naked, "naked edge", "naked edges");
        r.summary += ", " + plural(faces, "face", "faces") + ", " + plural(edges, "edge", "edges") + ".";
        if (nonManifold) r.summary += " " + plural(nonManifold, "non-manifold edge", "non-manifold edges") + ".";
        if (shortEdges)
            r.summary += " " + plural(shortEdges, "very short edge", "very short edges") + " (the shortest " + num(shortest) + ").";
        if (gap.loose)
            r.summary += " " + plural(size_t(gap.loose), "edge", "edges") + " joined with a gap (up to " + num(gap.looseMax) + ").";
        if (b->IsSolid()) {  // card 35L-B: the normals' side, from the volume's sign
            r.volume = signedSolidVolume(*b);
            if (r.volume < 0) {
                r.inward = true;
                r.summary += " Normals face INWARD (volume " + num(r.volume) + "): Booleans, weight and printing go wrong; Flip turns it outward.";
            }
        }
        return r;
    }
    if (const auto* c = ON_Curve::Cast(&g)) {
        r.summary = std::string("valid. ") + (c->IsClosed() ? "Closed" : "Open") + ", " +
                    num(arcLength(*c, c->Domain().Min(), c->Domain().Max())) + " long.";
        return r;
    }
    if (const auto* m = ON_Mesh::Cast(&g)) {
        size_t degenerate = 0;
        for (int fi = 0; fi < m->m_F.Count(); ++fi) {
            const ON_MeshFace& f = m->m_F[fi];
            const ON_3dPoint a(m->m_V[f.vi[0]]), b(m->m_V[f.vi[1]]), c(m->m_V[f.vi[2]]), d(m->m_V[f.vi[3]]);
            double area = ON_CrossProduct(b - a, c - a).Length();
            if (f.IsQuad()) area += ON_CrossProduct(c - a, d - a).Length();
            degenerate += area <= tol * tol;
        }
        r.summary = std::string("valid. ") + (m->IsClosed() ? "Closed" : "Open") + ", " + plural(size_t(m->m_F.Count()), "face", "faces") + ".";
        if (degenerate) r.summary += " " + plural(degenerate, "face with no area", "faces with no area") + ".";
        if (m->IsClosed()) {  // card 35L-B
            const ON_3dPoint o = m->BoundingBox().Center();
            double v = 0;
            for (int fi = 0; fi < m->m_F.Count(); ++fi) {
                const ON_MeshFace& f = m->m_F[fi];
                const ON_3dPoint a(m->m_V[f.vi[0]]), b(m->m_V[f.vi[1]]), c(m->m_V[f.vi[2]]), d(m->m_V[f.vi[3]]);
                v += ON_CrossProduct(a - o, b - o) * (c - o) / 6;
                if (f.IsQuad()) v += ON_CrossProduct(a - o, c - o) * (d - o) / 6;
            }
            r.volume = v;
            if (r.volume < 0) {
                r.inward = true;
                r.summary += " Normals face INWARD (volume " + num(r.volume) + "): Flip turns it outward.";
            }
        }
        return r;
    }
    r.summary = "valid.";
    return r;
}

bool& checkNewObjects()
{
    static bool on = false;
    return on;
}

}  // namespace dn
