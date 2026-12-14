// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63C: what comes out of the cloth (core/ClothOut.h): the stretch map, the shape set as a SubD (or NURBS, thickened),
// and patterns out (flattened pieces with seam allowance, notches, names and seam numbers; DXF).
#include "core/ClothOut.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <numeric>
#include <set>
#include <sstream>

#include "core/Annotation.h"
#include "core/CurveMath.h"
#include "core/Offset.h"
#include "core/ScatterBrush.h"
#include "core/Squish.h"
#include "core/SubD.h"

namespace dn {

namespace ph = nodes::physics;

namespace {

std::string fmt(const char* f, double v)
{
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}
std::string pct(double v) { return fmt("%.2f%%", 100 * v); }

ON_3dPoint vertexOf(const ON_Mesh& m, int i)
{
    if (m.HasDoublePrecisionVertices() && m.m_dV.Count() == m.m_V.Count()) return m.m_dV[i];
    return ON_3dPoint(m.m_V[i]);
}

bool hasFlat(const ON_Mesh& m) { return m.m_T.Count() == m.m_V.Count() && m.m_V.Count() > 0; }

ON_2dPoint flatOf(const ON_Mesh& m, int i) { return ON_2dPoint(m.m_T[i].x, m.m_T[i].y); }

std::string userString(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

// One user text key set (empty: taken off), the others kept.
void setUserString(Document& doc, ObjectId id, const std::string& key, const std::string& value)
{
    const Object* o = doc.find(id);
    if (!o) return;
    auto s = o->userStrings;
    std::erase_if(s, [&](const auto& kv) { return kv.first == key; });
    if (!value.empty()) s.push_back({key, value});
    doc.setObjectUserStrings(id, s);
}

std::vector<std::string> split(const std::string& s, char c)
{
    std::vector<std::string> out;
    std::string w;
    for (char ch : s) {
        if (ch == c) {
            if (!w.empty()) out.push_back(w);
            w.clear();
        } else w += ch;
    }
    if (!w.empty()) out.push_back(w);
    return out;
}

const Object* pieceOfResult(const Document& doc, const Object& result)
{
    const std::string u = userString(result, kClothOfKey);
    if (u.empty()) return nullptr;
    return pieceByUuid(doc, ON_UuidFromString(u.c_str()));
}

double signedArea(const std::vector<ON_3dPoint>& loop)
{
    double a = 0;
    for (size_t i = 0; i + 1 < loop.size(); ++i) a += loop[i].x * loop[i + 1].y - loop[i + 1].x * loop[i].y;
    return a / 2;
}

ON_3dPoint centroid(const std::vector<ON_3dPoint>& loop)
{
    double a = 0, cx = 0, cy = 0;
    for (size_t i = 0; i + 1 < loop.size(); ++i) {
        const double c = loop[i].x * loop[i + 1].y - loop[i + 1].x * loop[i].y;
        a += c, cx += (loop[i].x + loop[i + 1].x) * c, cy += (loop[i].y + loop[i + 1].y) * c;
    }
    if (std::fabs(a) < 1e-12) {
        ON_BoundingBox b;
        for (const auto& p : loop) b.Set(p, b.IsValid());
        return b.Center();
    }
    return ON_3dPoint(cx / (3 * a), cy / (3 * a), 0);
}

}  // namespace

// ---- flat places ----------------------------------------------------------------------------------------------------------------

bool clothStartFromLast(const ClothPieceMesh& pm, const ON_Mesh& last, std::vector<ON_3dPoint>& out)
{
    if (!hasFlat(last) || last.m_F.Count() == 0 || pm.flat.empty()) return false;
    // Both flat sets in their boxes.
    ON_BoundingBox ob, nb;
    for (int i = 0; i < last.m_T.Count(); ++i) ob.Set(ON_3dPoint(last.m_T[i].x, last.m_T[i].y, 0), ob.IsValid());
    std::vector<ON_2dPoint> now;
    for (const ON_3dPoint& f : pm.flat) {
        double u = 0, v = 0;
        pm.plane.ClosestPointTo(f, &u, &v);
        now.emplace_back(u, v);
        nb.Set(ON_3dPoint(u, v, 0), nb.IsValid());
    }
    const double ow = std::max(ob.m_max.x - ob.m_min.x, 1e-12), oh = std::max(ob.m_max.y - ob.m_min.y, 1e-12);
    const double nw = std::max(nb.m_max.x - nb.m_min.x, 1e-12), nh = std::max(nb.m_max.y - nb.m_min.y, 1e-12);
    // The old flat triangles in a grid.
    const int nt = last.m_F.Count();
    const int g = std::clamp(int(std::sqrt(double(nt) / 2)), 1, 256);
    std::vector<std::vector<int>> cells(size_t(g * g));
    auto cellOf = [&](double x, double y, int& cx, int& cy) {
        cx = std::clamp(int((x - ob.m_min.x) / ow * g), 0, g - 1);
        cy = std::clamp(int((y - ob.m_min.y) / oh * g), 0, g - 1);
    };
    for (int t = 0; t < nt; ++t) {
        const ON_MeshFace& f = last.m_F[t];
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (int k = 0; k < 3; ++k) {
            const ON_2dPoint p = flatOf(last, f.vi[k]);
            x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y);
        }
        int ax, ay, bx, by;
        cellOf(x0, y0, ax, ay);
        cellOf(x1, y1, bx, by);
        for (int y = ay; y <= by; ++y)
            for (int x = ax; x <= bx; ++x) cells[size_t(y * g + x)].push_back(t);
    }
    auto bary = [&](int t, const ON_2dPoint& p, double w[3]) {
        const ON_MeshFace& f = last.m_F[t];
        const ON_2dPoint a = flatOf(last, f.vi[0]), b = flatOf(last, f.vi[1]), c = flatOf(last, f.vi[2]);
        const double d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
        if (std::fabs(d) < 1e-30) return false;
        w[0] = ((b.y - c.y) * (p.x - c.x) + (c.x - b.x) * (p.y - c.y)) / d;
        w[1] = ((c.y - a.y) * (p.x - c.x) + (a.x - c.x) * (p.y - c.y)) / d;
        w[2] = 1 - w[0] - w[1];
        return true;
    };
    out.clear();
    for (const ON_2dPoint& q : now) {
        const ON_2dPoint p(ob.m_min.x + (q.x - nb.m_min.x) / nw * ow, ob.m_min.y + (q.y - nb.m_min.y) / nh * oh);
        int cx, cy;
        cellOf(p.x, p.y, cx, cy);
        int best = -1;
        double bw[3] = {0, 0, 0}, bestOut = 1e300;
        // The cell first, then rings round it until a triangle holds it (or the nearest one is taken).
        for (int r = 0; r < g && (best < 0 || bestOut > 1e-9); ++r) {
            for (int y = std::max(0, cy - r); y <= std::min(g - 1, cy + r); ++y)
                for (int x = std::max(0, cx - r); x <= std::min(g - 1, cx + r); ++x) {
                    if (std::max(std::abs(x - cx), std::abs(y - cy)) != r) continue;
                    for (int t : cells[size_t(y * g + x)]) {
                        double w[3];
                        if (!bary(t, p, w)) continue;
                        const double outBy = std::max({0.0, -w[0], -w[1], -w[2]});
                        if (outBy < bestOut) bestOut = outBy, best = t, bw[0] = w[0], bw[1] = w[1], bw[2] = w[2];
                    }
                }
            if (best >= 0 && r >= 1) break;
        }
        if (best < 0) return false;
        // Clamped into the triangle.
        double s = 0;
        for (double& x : bw) x = std::max(0.0, x), s += x;
        const ON_MeshFace& f = last.m_F[best];
        ON_3dPoint at(0, 0, 0);
        for (int k = 0; k < 3; ++k) at += vertexOf(last, f.vi[k]) * (bw[k] / std::max(s, 1e-30));
        // The piece's change of size carried through the old triangle's own stretch (flat to 3D): a point that moved 100
        // further from the box's corner moves 100 further along the draped cloth there.
        const ON_2dPoint fa = flatOf(last, f.vi[0]), fb = flatOf(last, f.vi[1]), fc = flatOf(last, f.vi[2]);
        const ON_3dVector A = vertexOf(last, f.vi[1]) - vertexOf(last, f.vi[0]), B = vertexOf(last, f.vi[2]) - vertexOf(last, f.vi[0]);
        const double a11 = fb.x - fa.x, a12 = fc.x - fa.x, a21 = fb.y - fa.y, a22 = fc.y - fa.y;
        const double det = a11 * a22 - a12 * a21;
        if (std::fabs(det) > 1e-30) {
            const double dx = (q.x - nb.m_min.x) - (p.x - ob.m_min.x), dy = (q.y - nb.m_min.y) - (p.y - ob.m_min.y);
            // (s, t) with s (b - a) + t (c - a) = (dx, dy) flat; the same s, t of the 3D sides.
            const double s1 = (a22 * dx - a12 * dy) / det, t1 = (-a21 * dx + a11 * dy) / det;
            at += A * s1 + B * t1;
        }
        out.push_back(at);
    }
    return out.size() == pm.flat.size();
}

bool clothResultCurrent(const ClothPieceMesh& pm, const ON_Mesh& r)
{
    if (!hasFlat(r) || size_t(r.m_V.Count()) != pm.flat.size() || size_t(r.m_F.Count()) != pm.triangles.size()) return false;
    ON_BoundingBox b;
    for (const ON_3dPoint& p : pm.flat) b.Set(p, b.IsValid());
    const double tol = 1e-4 * std::max(b.Diagonal().Length(), 1.0);
    for (size_t i = 0; i < pm.flat.size(); ++i) {
        double u = 0, v = 0;
        pm.plane.ClosestPointTo(pm.flat[i], &u, &v);
        if (std::fabs(u - r.m_T[int(i)].x) > tol || std::fabs(v - r.m_T[int(i)].y) > tol) return false;
    }
    for (size_t t = 0; t < pm.triangles.size(); ++t)
        for (int k = 0; k < 3; ++k)
            if (r.m_F[int(t)].vi[k] != pm.triangles[t][size_t(k)]) return false;
    return true;
}

// ---- the stretch map ----------------------------------------------------------------------------------------------------------------

ClothStretchMap clothStretchOf(const ON_Mesh& m, double shrink)
{
    ClothStretchMap s;
    if (!hasFlat(m)) return s;
    s.ok = true;
    s.max = -1e300, s.min = 1e300;
    const double sc = std::clamp(shrink, 0.6, 1.4);
    double sum = 0;
    for (int t = 0; t < m.m_F.Count(); ++t) {
        const ON_MeshFace& f = m.m_F[t];
        const int n = f.IsQuad() ? 4 : 3;
        double worst = -1e300;
        for (int k = 0; k < n; ++k) {
            const int a = f.vi[k], b = f.vi[(k + 1) % n];
            const double rest = flatOf(m, a).DistanceTo(flatOf(m, b)) * sc;
            if (!(rest > 0)) continue;
            worst = std::max(worst, vertexOf(m, a).DistanceTo(vertexOf(m, b)) / rest - 1);
        }
        if (worst < -1e299) worst = 0;
        s.triangle.push_back(worst);
        s.max = std::max(s.max, worst), s.min = std::min(s.min, worst), sum += worst;
    }
    if (s.triangle.empty()) s.max = s.min = 0;
    s.mean = s.triangle.empty() ? 0 : sum / double(s.triangle.size());
    return s;
}

ON_Color clothStretchColour(double st)
{
    // The house grammar, not a rainbow: white where it is about right (within 1%), red as it stretches (full red at 12%,
    // darker beyond), a pale grey-blue where it is squashed (cloth that wrinkles).
    auto mix = [](const ON_Color& a, const ON_Color& b, double t) {
        t = std::clamp(t, 0.0, 1.0);
        return ON_Color(int(std::lround(a.Red() + (b.Red() - a.Red()) * t)), int(std::lround(a.Green() + (b.Green() - a.Green()) * t)),
                        int(std::lround(a.Blue() + (b.Blue() - a.Blue()) * t)));
    };
    const ON_Color white(250, 250, 248), pink(246, 196, 182), red(232, 71, 43), deep(150, 34, 20), blue(176, 190, 205);
    if (st < -0.01) return mix(white, blue, (-st - 0.01) / 0.07);
    if (st <= 0.01) return white;
    if (st <= 0.04) return mix(white, pink, (st - 0.01) / 0.03);
    if (st <= 0.12) return mix(pink, red, (st - 0.04) / 0.08);
    return mix(red, deep, (st - 0.12) / 0.15);
}

bool paintClothStretch(ON_Mesh& m, double shrink)
{
    const ClothStretchMap s = clothStretchOf(m, shrink);
    if (!s.ok) return false;
    std::vector<double> sum(size_t(m.m_V.Count()), 0);
    std::vector<int> n(size_t(m.m_V.Count()), 0);
    for (int t = 0; t < m.m_F.Count(); ++t) {
        const ON_MeshFace& f = m.m_F[t];
        for (int k = 0; k < (f.IsQuad() ? 4 : 3); ++k) sum[size_t(f.vi[k])] += s.triangle[size_t(t)], ++n[size_t(f.vi[k])];
    }
    m.m_C.SetCount(0);
    m.m_C.Reserve(m.m_V.Count());
    for (int i = 0; i < m.m_V.Count(); ++i) m.m_C.Append(clothStretchColour(n[size_t(i)] ? sum[size_t(i)] / n[size_t(i)] : 0));
    m.SetUserString(kShowVertexColours, L"1");
    return true;
}

void unpaintClothStretch(ON_Mesh& m)
{
    m.m_C.SetCount(0);
    m.m_C.Destroy();
    m.SetUserString(kShowVertexColours, nullptr);
}

bool clothStretchShown(const Object& o)
{
    if (!isClothResult(o) || !o.geometry) return false;
    ON_wString v;
    return o.geometry->GetUserString(kShowVertexColours, v) && v == L"1";
}

bool writeClothStretch(Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    const ON_Mesh* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
    if (!m) return false;
    if (!clothStretchShown(*o)) {
        setUserString(doc, id, kClothStretchKey, {});
        setUserString(doc, id, "DNURBS.ClothStretchMax", {});
        return true;
    }
    const Object* p = pieceOfResult(doc, *o);
    const ClothStretchMap s = clothStretchOf(*m, p && p->pattern ? p->pattern->shrink : 1);
    if (!s.ok) return false;
    std::string v;
    v.reserve(s.triangle.size() * 8);
    char b[32];
    for (double x : s.triangle) {
        std::snprintf(b, sizeof b, "%.5g ", x);
        v += b;
    }
    if (!v.empty()) v.pop_back();
    setUserString(doc, id, kClothStretchKey, v);
    setUserString(doc, id, "DNURBS.ClothStretchMax", fmt("%.5g", s.max));
    return true;
}

ClothStretchRun setClothStretchMap(Document& doc, const std::vector<ObjectId>& results, std::optional<bool> on)
{
    ClothStretchRun r;
    std::vector<ObjectId> ids;
    for (ObjectId id : results)
        if (const Object* o = doc.find(id); o && isClothResult(*o)) ids.push_back(id);
    if (results.empty())
        for (const Object& o : doc.objects())
            if (isClothResult(o) && ON_Mesh::Cast(o.geometry.get())) ids.push_back(o.id);
    if (ids.empty()) {
        r.words = "There are no cloth results: ClothSim (Enter keeps the cloth) or ClothBake first.";
        return r;
    }
    if (!on) {
        bool any = false;
        for (ObjectId id : ids) any = any || clothStretchShown(*doc.find(id));
        on = !any;
    }
    double sum = 0;
    int n = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        const ON_Mesh* m = ON_Mesh::Cast(o->geometry.get());
        if (!m) continue;
        ON_Mesh copy(*m);
        const Object* p = pieceOfResult(doc, *o);
        const double shrink = p && p->pattern ? p->pattern->shrink : 1;
        if (*on) {
            if (!paintClothStretch(copy, shrink)) continue;
            const ClothStretchMap s = clothStretchOf(copy, shrink);
            r.max = std::max(r.max, s.max);
            for (double x : s.triangle) sum += std::fabs(x), ++n;
            ++r.shown;
        } else {
            unpaintClothStretch(copy);
            ++r.hidden;
        }
        doc.replace(id, copy);
        writeClothStretch(doc, id);
    }
    r.mean = n ? sum / n : 0;
    if (*on)
        r.words = "Stretch map on " + std::to_string(r.shown) + " cloth result" + (r.shown == 1 ? "" : "s") + ": the most a triangle is stretched " + pct(r.max) +
                  ", on average " + pct(r.mean) + " (white: about its rest, red: stretched, grey-blue: squashed). Each triangle's value is the result's user text " +
                  kClothStretchKey + ".";
    else
        r.words = "Stretch map off on " + std::to_string(r.hidden) + " cloth result" + (r.hidden == 1 ? "" : "s") + ".";
    return r;
}

// ---- the net -------------------------------------------------------------------------------------------------------------------------

ClothNet clothNet(const ClothMeshing& m, const std::vector<std::vector<ON_3dPoint>>& points)
{
    ClothNet out;
    std::vector<int> off(m.pieces.size() + 1, 0);
    for (size_t i = 0; i < m.pieces.size(); ++i) off[i + 1] = off[i] + int(m.pieces[i].flat.size());
    const int total = off.back();
    std::vector<int> parent(static_cast<size_t>(total), 0);
    std::iota(parent.begin(), parent.end(), 0);
    std::function<int(int)> find = [&](int x) {
        while (parent[size_t(x)] != x) x = parent[size_t(x)] = parent[size_t(parent[size_t(x)])];
        return x;
    };
    for (const ClothSeamPairs& s : m.seams) {
        if (!s.matched) {
            out.unwelded.push_back(s.name);
            continue;
        }
        for (const auto& q : s.pairs) {
            const int a = find(off[size_t(q[0])] + q[1]), b = find(off[size_t(q[2])] + q[3]);
            if (a != b) parent[size_t(std::max(a, b))] = std::min(a, b);
        }
    }
    // Points: one per root, at the mean of the points welded into it.
    std::vector<int> index(size_t(total), -1);
    std::vector<ON_3dVector> sum;
    std::vector<int> count;
    for (size_t i = 0; i < m.pieces.size(); ++i)
        for (size_t k = 0; k < m.pieces[i].flat.size(); ++k) {
            const int g = off[i] + int(k), r = find(g);
            if (index[size_t(r)] < 0) {
                index[size_t(r)] = int(sum.size());
                sum.push_back(ON_3dVector::ZeroVector), count.push_back(0);
                out.pieceOfPoint.push_back(int(i));
            }
            const ON_3dPoint p = k < points[i].size() ? points[i][k] : m.pieces[i].placed[k];
            sum[size_t(index[size_t(r)])] += ON_3dVector(p);
            ++count[size_t(index[size_t(r)])];
        }
    for (size_t i = 0; i < sum.size(); ++i) out.net.pts.push_back(ON_3dPoint(sum[i] / double(count[i])));
    auto at = [&](size_t piece, int k) { return index[size_t(find(off[piece] + k))]; };
    // Faces: each piece's triangles paired into four-sided faces where the four corners are near right angles (best first),
    // judged flat (Inflate's rule).
    for (size_t i = 0; i < m.pieces.size(); ++i) {
        const ClothPieceMesh& pm = m.pieces[i];
        const ON_3dVector z = pm.plane.zaxis;
        std::map<std::pair<int, int>, std::vector<int>> byEdge;
        for (size_t t = 0; t < pm.triangles.size(); ++t)
            for (int k = 0; k < 3; ++k) byEdge[SubDNet::key(pm.triangles[t][size_t(k)], pm.triangles[t][size_t((k + 1) % 3)])].push_back(int(t));
        struct Pair {
            double score;
            int t1, t2;
            std::array<int, 4> quad;
        };
        std::vector<Pair> pairs;
        for (const auto& [e, ts] : byEdge) {
            if (ts.size() != 2) continue;
            const auto &A = pm.triangles[size_t(ts[0])], &B = pm.triangles[size_t(ts[1])];
            int a = -1, b = -1, c = -1, d = -1;
            for (int k = 0; k < 3; ++k) {
                const int p = A[size_t(k)], q = A[size_t((k + 1) % 3)];
                if (SubDNet::key(p, q) == e) a = p, b = q, c = A[size_t((k + 2) % 3)];
            }
            for (int v : B)
                if (v != a && v != b) d = v;
            if (a < 0 || d < 0) continue;
            const std::array<int, 4> quad{a, d, b, c};
            double worst = 0;
            bool convex = true;
            for (int k = 0; k < 4; ++k) {
                const ON_3dPoint &p = pm.flat[size_t(quad[size_t((k + 3) % 4)])], &q = pm.flat[size_t(quad[size_t(k)])],
                                 &r = pm.flat[size_t(quad[size_t((k + 1) % 4)])];
                if (ON_CrossProduct(q - p, r - q) * z <= 0) convex = false;
                ON_3dVector u = p - q, w = r - q;
                u.Unitize(), w.Unitize();
                worst = std::max(worst, std::abs(std::acos(std::clamp(u * w, -1.0, 1.0)) - ON_PI / 2));
            }
            if (convex && worst < 50 * ON_PI / 180) pairs.push_back({worst, ts[0], ts[1], quad});
        }
        std::sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) { return x.score < y.score; });
        std::vector<char> paired(pm.triangles.size(), 0);
        auto addFace = [&](std::vector<int> f) {
            for (int& v : f) v = at(i, v);
            std::set<int> seen(f.begin(), f.end());
            if (seen.size() != f.size()) return false;  // welded onto itself: dropped
            out.net.faces.push_back(std::move(f));
            return true;
        };
        for (const Pair& p : pairs) {
            if (paired[size_t(p.t1)] || paired[size_t(p.t2)]) continue;
            paired[size_t(p.t1)] = paired[size_t(p.t2)] = 1;
            if (addFace({p.quad[0], p.quad[1], p.quad[2], p.quad[3]})) ++out.quads;
        }
        for (size_t t = 0; t < pm.triangles.size(); ++t)
            if (!paired[t] && addFace({pm.triangles[t][0], pm.triangles[t][1], pm.triangles[t][2]})) ++out.triangles;
    }
    // The seams' edges: a piece's open edge whose two ends both lie on one seam (welded, so the edge is now inside).
    std::set<std::pair<int, int>> seamEdges;
    for (const ClothSeamPairs& s : m.seams) {
        if (!s.matched) continue;
        std::set<int> on;
        for (const auto& q : s.pairs) on.insert(at(size_t(q[0]), q[1])), on.insert(at(size_t(q[2]), q[3]));
        for (size_t i = 0; i < m.pieces.size(); ++i) {
            std::map<std::pair<int, int>, int> uses;
            for (const auto& t : m.pieces[i].triangles)
                for (int k = 0; k < 3; ++k) ++uses[SubDNet::key(t[size_t(k)], t[size_t((k + 1) % 3)])];
            for (const auto& [e, n] : uses) {
                if (n != 1) continue;
                const int a = at(i, e.first), b = at(i, e.second);
                if (a != b && on.count(a) && on.count(b)) seamEdges.insert(SubDNet::key(a, b));
            }
        }
    }
    out.seamEdges.assign(seamEdges.begin(), seamEdges.end());
    for (const auto& e : seamEdges) out.net.creases.insert(e);
    // The pieces may face different ways: turned to agree.
    orientFaces(out.net);
    return out;
}

// ---- the bake ------------------------------------------------------------------------------------------------------------------------

bool isClothBake(const Object& o) { return !userString(o, kClothBakeKey).empty(); }

const Object* clothBakeOf(const Document& doc)
{
    for (const Object& o : doc.objects())
        if (isClothBake(o)) return &o;
    return nullptr;
}

std::vector<ON_UUID> clothBakePieces(const Object& o)
{
    std::vector<ON_UUID> out;
    for (const std::string& s : split(userString(o, kClothBakeKey), ',')) {
        const ON_UUID u = ON_UuidFromString(s.c_str());
        if (u != ON_nil_uuid) out.push_back(u);
    }
    return out;
}

std::vector<std::string> clothBakeSeams(const Object& o) { return split(userString(o, kClothBakeSeamsKey), ','); }

ClothBakeResult bakeCloth(Document& doc, const ClothBakeOptions& o)
{
    ClothBakeResult r;
    const ClothParams params = clothParams(doc);
    ClothMeshing mesh = meshPattern(doc, clothCellSize(doc, params.meshDensity));
    if (mesh.pieces.empty()) {
        r.why = mesh.problems.empty() ? "There are no pattern pieces: Pattern makes one from a closed planar curve, Seam sews two." : mesh.problems.front();
        return r;
    }
    // The kept results: draped again when one is missing or its piece changed (or asked).
    std::vector<std::vector<ON_3dPoint>> points(mesh.pieces.size());
    bool anyResult = false;
    for (size_t i = 0; i < mesh.pieces.size(); ++i) {
        const ClothPieceMesh& pm = mesh.pieces[i];
        const Object* res = clothResultOf(doc, pm.uuid);
        const ON_Mesh* m = res ? ON_Mesh::Cast(res->geometry.get()) : nullptr;
        anyResult = anyResult || m;
        if (!m) r.drapedBecause.push_back(pm.name + " has no cloth result");
        else if (!clothResultCurrent(pm, *m)) r.drapedBecause.push_back(pm.name + " changed since its cloth was kept");
        else
            for (int k = 0; k < m->m_V.Count(); ++k) points[i].push_back(vertexOf(*m, k));
    }
    if (o.redrape) r.drapedBecause.push_back("asked (Redrape)");
    const ClothMeshing* used = &mesh;
    ClothSim sim;
    if (!r.drapedBecause.empty()) {
        ClothRunOptions ro = o.run;
        ro.params = params;
        ro.fromLast = anyResult;
        if (!sim.setup(doc, ro, &r.why)) return r;
        ph::RunLimit l;
        l.steps = 200000;
        l.seconds = o.seconds > 0 ? o.seconds : 60;
        r.iterations = sim.run(l).iterations;
        applyClothResult(doc, sim);
        r.draped = true, r.fromLast = anyResult;
        used = &sim.meshing();
        points.resize(used->pieces.size());
        for (size_t i = 0; i < used->pieces.size(); ++i) points[i] = sim.piecePoints(i);
        const ClothStatus st = sim.status();
        r.maxStretch = st.maxStretch, r.meanStretch = st.meanStretch;
    }
    ClothNet cn = clothNet(*used, points);
    r.unwelded = cn.unwelded;
    if (cn.net.faces.empty()) {
        r.why = "The cloth made no faces.";
        return r;
    }
    SubDNet net = cn.net;
    r.seamEdges = int(cn.seamEdges.size());
    if (o.thickness) {
        // The shell: every point moved in along its normal by its piece's thickness, the rim closed and creased.
        std::vector<ON_3dVector> normals(net.pts.size(), ON_3dVector::ZeroVector);
        for (size_t f = 0; f < net.faces.size(); ++f) {
            const ON_3dVector n = net.normal(int(f));
            for (int v : net.faces[f]) normals[size_t(v)] += n;
        }
        for (size_t i = 0; i < normals.size(); ++i) {
            normals[i].Unitize();
            const ClothPieceMesh& pm = used->pieces[size_t(cn.pieceOfPoint[i])];
            const Object* po = doc.find(pm.object);
            const double t = po && po->pattern ? std::max(po->pattern->thickness, 0.0) : 0.5;
            r.thickness = std::max(r.thickness, t);
            normals[i] *= -t;
        }
        std::vector<std::pair<int, int>> rim;
        for (const auto& [k, n] : net.edges())
            if (n == 1) rim.push_back(k);
        const int off = int(net.pts.size());
        if (!offsetNet(net, 1.0, normals, true, &r.why)) return r;
        for (const auto& [a, b] : rim) net.creases.insert(SubDNet::key(a, b)), net.creases.insert(SubDNet::key(a + off, b + off));
    }
    std::unique_ptr<ON_SubD> subd = subdOfNet(net, nullptr, &r.why);
    if (!subd) return r;
    {
        const SubDNet made = subdNet(*subd);
        r.controlPoints = int(made.pts.size());
        r.faces = int(made.faces.size());
        r.creases = int(made.creases.size());
        // Each seam edge found in the SubD by its two points' places, and whether it is a crease there.
        std::map<std::pair<long long, long long>, int> byPlace;
        auto key = [](const ON_3dPoint& p) { return std::make_pair((long long)std::llround(p.x * 1e6), (long long)std::llround((p.y + 7.3 * p.z) * 1e6)); };
        for (size_t i = 0; i < made.pts.size(); ++i) byPlace[key(made.pts[i])] = int(i);
        for (const auto& [a, b] : cn.seamEdges) {
            const auto ia = byPlace.find(key(cn.net.pts[size_t(a)])), ib = byPlace.find(key(cn.net.pts[size_t(b)]));
            if (ia != byPlace.end() && ib != byPlace.end() && made.isCrease(ia->second, ib->second)) ++r.seamEdgesCreased;
        }
    }
    r.quads = cn.quads, r.triangles = cn.triangles;
    std::unique_ptr<ON_Geometry> out;
    if (o.nurbs) {
        auto b = subdToBrep(*subd, doc.absoluteTolerance(), nullptr, &r.why);
        if (!b) return r;
        r.brepFaces = b->m_F.Count();
        out = std::move(b);
    } else {
        out = std::move(subd);
    }
    // Into the document: the linked result made again in place, else a new one on the 布料 layer.
    int layer = -1;
    for (size_t i = 0; i < doc.layers().size(); ++i)
        if (doc.layers()[i].name == kClothLayer && doc.layers()[i].parent < 0) layer = int(i);
    if (layer < 0) {
        Layer l;
        l.name = kClothLayer;
        l.color = ON_Color(150, 110, 90);
        layer = doc.addLayer(l);
    }
    std::string pieces, seams;
    char u[37];
    for (const ClothPieceMesh& pm : used->pieces) {
        pieces += (pieces.empty() ? "" : ",") + std::string(ON_UuidToString(pm.uuid, u));
        r.pieces.push_back(pm.name);
    }
    for (const ClothSeamPairs& s : used->seams) {
        seams += (seams.empty() ? "" : ",") + s.name;
        r.seams.push_back(s.name);
    }
    if (const Object* old = clothBakeOf(doc)) {
        r.object = old->id;
        r.replaced = true;
        if (!doc.replace(r.object, *out)) {
            r.why = "The result could not be put in place of the last one.";
            return r;
        }
    } else {
        r.object = doc.add(*out, layer);
        if (!r.object) {
            r.why = "The result could not be added.";
            return r;
        }
        doc.setObjectName(r.object, "布料 定形");
        doc.setObjectColor(r.object, used->pieces.front().color);
    }
    setUserString(doc, r.object, kClothBakeKey, pieces);
    setUserString(doc, r.object, kClothBakeSeamsKey, seams);
    setUserString(doc, r.object, kClothBakeOptionsKey, std::string("output=") + (o.nurbs ? "nurbs" : "subd") + ";thickness=" + (o.thickness ? "yes" : "no"));
    r.ok = true;
    // The words.
    std::string w = std::string(o.nurbs ? "NURBS" : "SubD") + (r.replaced ? " made again in place" : " made") + ": " + std::to_string(r.pieces.size()) +
                    (r.pieces.size() == 1 ? " piece" : " pieces") + " welded at " + std::to_string(r.seams.size() - r.unwelded.size()) + " seams, " +
                    std::to_string(r.quads) + " four-sided and " + std::to_string(r.triangles) + " three-sided faces";
    if (o.thickness) w += ", " + fmt("%g", r.thickness) + " thick (each piece's thickness)";
    w += "; " + std::to_string(r.seamEdgesCreased) + " of " + std::to_string(r.seamEdges) + " seam edges creased";
    if (o.nurbs) w += "; " + std::to_string(r.brepFaces) + " NURBS faces";
    w += ".";
    if (r.draped) {
        w += " Draped first (" + std::to_string(r.iterations) + " iterations" + (r.fromLast ? ", from the last cloth" : ", from the placements") + "): ";
        for (size_t i = 0; i < r.drapedBecause.size(); ++i) w += (i ? "; " : "") + r.drapedBecause[i];
        w += ".";
    }
    if (!r.unwelded.empty()) {
        w += " Not welded (their points do not pair one to one): ";
        for (size_t i = 0; i < r.unwelded.size(); ++i) w += (i ? ", " : "") + r.unwelded[i];
        w += ".";
    }
    r.words = w;
    return r;
}

Info clothBakeInfo(const ClothBakeResult& r)
{
    Info o = Info::mapOf();
    o.set("ok", Info::of(r.ok));
    if (!r.ok) {
        o.set("error", Info::of(r.why));
        return o;
    }
    o.set("object", Info::of(double(r.object)));
    o.set("replaced", Info::of(r.replaced));
    o.set("draped", Info::of(r.draped));
    o.set("from_last", Info::of(r.fromLast));
    o.set("iterations", Info::of(double(r.iterations)));
    std::vector<Info> because, pieces, seams, unwelded;
    for (const auto& s : r.drapedBecause) because.push_back(Info::of(s));
    for (const auto& s : r.pieces) pieces.push_back(Info::of(s));
    for (const auto& s : r.seams) seams.push_back(Info::of(s));
    for (const auto& s : r.unwelded) unwelded.push_back(Info::of(s));
    o.set("draped_because", Info::listOf(because));
    o.set("control_points", Info::of(r.controlPoints));
    o.set("faces", Info::of(r.faces));
    o.set("quads", Info::of(r.quads));
    o.set("triangles", Info::of(r.triangles));
    o.set("creases", Info::of(r.creases));
    o.set("seam_edges", Info::of(r.seamEdges));
    o.set("seam_edges_creased", Info::of(r.seamEdgesCreased));
    o.set("thickness", Info::of(r.thickness));
    o.set("nurbs_faces", Info::of(r.brepFaces));
    o.set("pieces", Info::listOf(pieces));
    o.set("seams", Info::listOf(seams));
    o.set("unwelded", Info::listOf(unwelded));
    if (r.draped) {
        o.set("max_stretch", Info::of(r.maxStretch));
        o.set("mean_stretch", Info::of(r.meanStretch));
    }
    o.set("words", Info::of(r.words));
    return o;
}

// ---- patterns out ----------------------------------------------------------------------------------------------------------------

namespace {

// A flat closed loop (last == first, anticlockwise) offset outwards: the house Offset on the loop, the points thinned
// first (within a hair); a mitred offset of the points when that fails.
std::vector<ON_3dPoint> allowanceOf(const std::vector<ON_3dPoint>& loop, double d, double tol)
{
    if (loop.size() < 4 || !(d > 0)) return loop;
    // Thinned: points that lie on the line through their neighbours (within tol) dropped.
    std::vector<ON_3dPoint> thin{loop.front()};
    for (size_t i = 1; i + 1 < loop.size(); ++i) {
        const ON_Line l(thin.back(), loop[i + 1]);
        double t = 0;
        l.ClosestPointTo(loop[i], &t);
        if (l.PointAt(t).DistanceTo(loop[i]) > tol) thin.push_back(loop[i]);
    }
    thin.push_back(loop.front());
    ON_Polyline pl;
    for (const auto& p : thin) pl.Append(p);
    ON_PolylineCurve c(pl);
    std::vector<ON_3dPoint> out;
    OffsetResult r = offsetCurve(c, ON_xy_plane, -d, OffsetCorner::Sharp, tol);
    const ON_Curve* best = nullptr;
    double bestLen = 0;
    for (const auto& oc : r.curves) {
        const double len = arcLength(*oc, oc->Domain().Min(), oc->Domain().Max());
        if (oc->IsClosed() && len > bestLen) bestLen = len, best = oc.get();
    }
    if (best) {
        ON_SimpleArray<ON_3dPoint> pts;
        ON_Polyline opl;
        if (best->IsPolyline(&pts) >= 4) {
            for (int i = 0; i < pts.Count(); ++i) out.push_back(pts[i]);
        } else {
            const ON_Interval dom = best->Domain();
            const int n = std::max(64, int(thin.size()) * 4);
            for (int i = 0; i <= n; ++i) out.push_back(best->PointAt(dom.ParameterAt(double(i) / n)));
        }
        if (signedArea(out) < 0) std::reverse(out.begin(), out.end());
        if (std::fabs(signedArea(out)) > std::fabs(signedArea(loop))) return out;
    }
    // Mitred by hand (each point out along the mean of its two sides' normals).
    out.clear();
    const size_t n = loop.size() - 1;
    for (size_t i = 0; i < n; ++i) {
        const ON_3dPoint &p = loop[(i + n - 1) % n], &q = loop[i], &s = loop[(i + 1) % n];
        ON_3dVector a = q - p, b = s - q;
        a.Unitize(), b.Unitize();
        ON_3dVector na(a.y, -a.x, 0), nb(b.y, -b.x, 0), m = na + nb;
        if (!m.Unitize()) m = na;
        const double c = std::max(m * na, 0.3);
        out.push_back(q + m * (d / c));
    }
    out.push_back(out.front());
    return out;
}

// A point at `along` (a length) round an open chain of points; and the chain's direction there.
ON_3dPoint alongChain(const std::vector<ON_3dPoint>& pts, double along, ON_3dVector* dir = nullptr)
{
    double acc = 0;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        const double l = pts[i].DistanceTo(pts[i + 1]);
        if (acc + l >= along || i + 2 == pts.size()) {
            const double t = l > 0 ? std::clamp((along - acc) / l, 0.0, 1.0) : 0;
            if (dir) *dir = pts[i + 1] - pts[i], dir->Unitize();
            return pts[i] + (pts[i + 1] - pts[i]) * t;
        }
        acc += l;
    }
    if (dir) *dir = ON_3dVector::XAxis;
    return pts.empty() ? ON_3dPoint::Origin : pts.back();
}
double chainLength(const std::vector<ON_3dPoint>& pts)
{
    double l = 0;
    for (size_t i = 0; i + 1 < pts.size(); ++i) l += pts[i].DistanceTo(pts[i + 1]);
    return l;
}

// The cut line, a notch and a label for a seam at a point of the stitch line going `dir` (anticlockwise round the piece:
// its outside is to the right).
void markSeam(PatternOut& p, const ON_3dPoint& at, const ON_3dVector& dir, int seam, const PatternsOutOptions& o, double inset, bool notch)
{
    const ON_3dVector out(dir.y, -dir.x, 0);
    if (notch && o.notches) {
        const double len = o.notch > 0 ? o.notch : std::max(0.8 * o.allowance, 1e-3);
        const ON_3dPoint c = at + out * o.allowance;
        p.notches.push_back({c, c - out * std::min(len, o.allowance + 0.5 * inset), seam});
    }
    p.labels.push_back({at - out * inset, std::to_string(seam), false});
}

void finishPiece(PatternOut& p, const PatternsOutOptions& o, double tol)
{
    if (signedArea(p.stitch) < 0) std::reverse(p.stitch.begin(), p.stitch.end());
    p.areaAfter = std::fabs(signedArea(p.stitch));
    p.cut = allowanceOf(p.stitch, o.allowance, tol);
    p.labels.insert(p.labels.begin(), {centroid(p.stitch), p.name, true});
}

// The flat mesh's open edges in a loop (the longest one), anticlockwise.
std::vector<int> outlineOf(const ON_Mesh& m)
{
    std::map<std::pair<int, int>, int> uses;
    std::map<std::pair<int, int>, std::pair<int, int>> dir;
    for (int t = 0; t < m.m_F.Count(); ++t) {
        const ON_MeshFace& f = m.m_F[t];
        const int n = f.IsQuad() ? 4 : 3;
        for (int k = 0; k < n; ++k) {
            const int a = f.vi[k], b = f.vi[(k + 1) % n];
            ++uses[SubDNet::key(a, b)];
            dir[SubDNet::key(a, b)] = {a, b};
        }
    }
    std::map<int, int> next;
    for (const auto& [k, n] : uses)
        if (n == 1) next[dir[k].first] = dir[k].second;
    std::vector<int> best;
    std::set<int> done;
    for (const auto& [s, _] : next) {
        if (done.count(s)) continue;
        std::vector<int> loop{s};
        done.insert(s);
        int v = next[s];
        while (v != s && next.count(v) && !done.count(v) && loop.size() <= next.size()) loop.push_back(v), done.insert(v), v = next[v];
        if (loop.size() > best.size()) best = loop;
    }
    return best;
}

double meshArea(const ON_Mesh& m)
{
    double a = 0;
    for (int t = 0; t < m.m_F.Count(); ++t) {
        const ON_MeshFace& f = m.m_F[t];
        const ON_3dPoint p0 = vertexOf(m, f.vi[0]), p1 = vertexOf(m, f.vi[1]), p2 = vertexOf(m, f.vi[2]), p3 = vertexOf(m, f.vi[3]);
        a += 0.5 * ON_CrossProduct(p1 - p0, p2 - p0).Length();
        if (f.IsQuad()) a += 0.5 * ON_CrossProduct(p2 - p0, p3 - p0).Length();
    }
    return a;
}

// A mesh pressed flat, turned so it reads as seen from the side its faces turn anticlockwise.
bool flatMesh(const ON_Mesh& m, double tol, ON_Mesh& flat, SquishResult& r, std::string& why)
{
    r = squishMesh(m, tol);
    if (!r.mesh) {
        why = r.why.empty() ? "It could not be pressed flat." : r.why;
        return false;
    }
    flat = *r.mesh;
    double a = 0;
    for (int t = 0; t < flat.m_F.Count(); ++t) {
        const ON_MeshFace& f = flat.m_F[t];
        const ON_3dPoint p0 = vertexOf(flat, f.vi[0]), p1 = vertexOf(flat, f.vi[1]), p2 = vertexOf(flat, f.vi[2]);
        a += ON_CrossProduct(p1 - p0, p2 - p0).z;
    }
    if (a < 0) {
        ON_Xform mirror(ON_Xform::IdentityTransformation);
        mirror.m_xform[0][0] = -1;
        flat.Transform(mirror);
    }
    return true;
}

void sumUp(PatternsOutResult& r)
{
    r.areaBefore = r.areaAfter = r.longer = r.shorter = 0;
    for (const PatternOut& p : r.pieces) {
        r.areaBefore += p.areaBefore, r.areaAfter += p.areaAfter;
        r.longer = std::max(r.longer, p.longer), r.shorter = std::max(r.shorter, p.shorter);
    }
    r.ok = !r.pieces.empty();
}

}  // namespace

PatternsOutResult patternsFromBrep(const ON_Brep& b, const std::string& name, const PatternsOutOptions& o, double tol)
{
    PatternsOutResult r;
    r.from = "surface";
    // Seams: the edges two trims use (between faces, or a closed face's own seam), numbered in edge order.
    std::map<int, int> seamOf;
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].m_ti.Count() >= 2) seamOf[e] = int(seamOf.size()) + 1;
    r.seams = int(seamOf.size());
    ON_BoundingBox all = b.BoundingBox();
    const double size = std::max(all.Diagonal().Length(), 1e-9);
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& face = b.m_F[fi];
        const ON_BrepLoop* loop = face.OuterLoop();
        const ON_Surface* srf = face.SurfaceOf();
        if (!loop || !srf) continue;
        std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
        if (!one) continue;
        SquishResult sq = squishBrep(*one, {}, {}, SquishMode::Squish, tol);
        if (sq.faces.empty() || !sq.faces.front() || sq.faces.front()->m_F.Count() == 0) {
            r.why = "face " + std::to_string(fi + 1) + ": " + (sq.why.empty() ? "could not be pressed flat" : sq.why);
            continue;
        }
        const ON_Surface* flatSrf = sq.faces.front()->m_F[0].SurfaceOf();
        PatternOut p;
        p.name = (name.empty() ? std::string("piece") : name) + "." + std::to_string(fi + 1);
        p.areaBefore = sq.areaBefore, p.longer = sq.longer, p.shorter = sq.shorter, p.folded = sq.folded;
        // The outer loop sampled trim by trim: on the surface (3D) and flat.
        struct Run {
            int edge = -1;
            std::vector<ON_3dPoint> flat, space;
        };
        std::vector<Run> runs;
        for (int ti = 0; ti < loop->TrimCount(); ++ti) {
            const ON_BrepTrim* t = loop->Trim(ti);
            if (!t) continue;
            Run run;
            run.edge = t->m_ei;
            const ON_Interval d = t->Domain();
            double len3 = 0;
            if (t->m_ei >= 0) len3 = arcLength(b.m_E[t->m_ei], b.m_E[t->m_ei].Domain().Min(), b.m_E[t->m_ei].Domain().Max());
            const int n = t->m_ei < 0 ? 1 : std::clamp(int(len3 / (size / 300)), 8, 400);
            for (int k = 0; k <= n; ++k) {
                const ON_3dPoint uv = t->PointAt(d.ParameterAt(double(k) / n));
                run.space.push_back(srf->PointAt(uv.x, uv.y));
                run.flat.push_back(flatSrf->PointAt(uv.x, uv.y));
            }
            runs.push_back(std::move(run));
        }
        for (const Run& run : runs)
            for (size_t k = 0; k + 1 < run.flat.size(); ++k) p.stitch.push_back(run.flat[k]);
        if (p.stitch.size() < 3) continue;
        p.stitch.push_back(p.stitch.front());
        const bool turned = signedArea(p.stitch) < 0;
        ON_BoundingBox fb;
        for (const auto& q : p.stitch) fb.Set(q, fb.IsValid());
        const double inset = std::max(o.allowance, 0.05 * std::min(fb.m_max.x - fb.m_min.x, fb.m_max.y - fb.m_min.y));
        // Each seam: a notch at the edge's middle (the same point of the edge on both of its pieces), its number beside.
        for (const Run& run : runs) {
            auto it = seamOf.find(run.edge);
            if (it == seamOf.end()) continue;
            p.seams.push_back(it->second);
            // The edge's middle in space, then the trim's flat point nearest it.
            const ON_BrepEdge& e = b.m_E[run.edge];
            const ON_3dPoint mid = e.PointAt(e.Domain().Mid());
            size_t best = 0;
            double bd = 1e300;
            for (size_t k = 0; k < run.space.size(); ++k)
                if (run.space[k].DistanceTo(mid) < bd) bd = run.space[k].DistanceTo(mid), best = k;
            ON_3dVector dir = run.flat[std::min(best + 1, run.flat.size() - 1)] - run.flat[best > 0 ? best - 1 : 0];
            dir.Unitize();
            if (turned) dir = -dir;
            markSeam(p, run.flat[best], dir, it->second, o, inset, true);
        }
        finishPiece(p, o, tol);
        r.pieces.push_back(std::move(p));
    }
    sumUp(r);
    if (!r.ok && r.why.empty()) r.why = "No face could be pressed flat.";
    return r;
}

PatternsOutResult patternsFromMesh(const ON_Mesh& m, const std::string& name, const PatternsOutOptions& o, double tol)
{
    PatternsOutResult r;
    r.from = "mesh";
    ON_Mesh flat;
    SquishResult sq;
    if (!flatMesh(m, tol, flat, sq, r.why)) return r;
    PatternOut p;
    p.name = name.empty() ? "piece" : name;
    for (int v : outlineOf(flat)) p.stitch.push_back(ON_3dPoint(vertexOf(flat, v).x, vertexOf(flat, v).y, 0));
    if (p.stitch.size() < 3) {
        r.why = "The mesh has no open edge to cut along.";
        return r;
    }
    p.stitch.push_back(p.stitch.front());
    p.areaBefore = sq.areaBefore > 0 ? sq.areaBefore : meshArea(m);
    p.longer = sq.longer, p.shorter = sq.shorter, p.folded = sq.folded;
    finishPiece(p, o, tol);
    r.pieces.push_back(std::move(p));
    sumUp(r);
    return r;
}

PatternsOutResult patternsFromCloth(const Document& doc, const PatternsOutOptions& o)
{
    PatternsOutResult r;
    r.from = "cloth";
    const double tol = doc.absoluteTolerance();
    const ClothParams params = clothParams(doc);
    const ClothMeshing mesh = meshPattern(doc, clothCellSize(doc, params.meshDensity));
    if (mesh.pieces.empty()) {
        r.why = "There are no pattern pieces.";
        return r;
    }
    // Each piece's flat points (squished from its result) and the outline's points in order.
    struct Flat {
        const ClothPieceMesh* pm = nullptr;
        ON_Mesh flat;
        size_t out = 0;  // its place in r.pieces
        bool ok = false;
    };
    std::vector<Flat> flats(mesh.pieces.size());
    for (size_t i = 0; i < mesh.pieces.size(); ++i) {
        const ClothPieceMesh& pm = mesh.pieces[i];
        flats[i].pm = &pm;
        const Object* res = clothResultOf(doc, pm.uuid);
        const ON_Mesh* m = res ? ON_Mesh::Cast(res->geometry.get()) : nullptr;
        if (!m) {
            r.why = pm.name + " has no cloth result (ClothSim, then Enter; or ClothBake)";
            continue;
        }
        if (!clothResultCurrent(pm, *m)) {
            r.why = pm.name + " changed since its cloth was kept: ClothBake (it drapes again) first";
            continue;
        }
        SquishResult sq;
        std::string why;
        if (!flatMesh(*m, tol, flats[i].flat, sq, why)) {
            r.why = pm.name + ": " + why;
            continue;
        }
        PatternOut p;
        p.name = pm.name;
        for (int v : pm.outline) {
            const ON_3dPoint q = vertexOf(flats[i].flat, v);
            p.stitch.push_back(ON_3dPoint(q.x, q.y, 0));
        }
        if (p.stitch.size() < 3) continue;
        p.stitch.push_back(p.stitch.front());
        p.areaBefore = sq.areaBefore > 0 ? sq.areaBefore : meshArea(*m);
        p.longer = sq.longer, p.shorter = sq.shorter, p.folded = sq.folded;
        flats[i].ok = true;
        flats[i].out = r.pieces.size();
        r.pieces.push_back(std::move(p));
    }
    // The seams, numbered in the pattern's order: a notch at the seam's middle on both sides (A at half its length, the B chain
    // at half of its whole length, on whichever of its segments that falls), each side's segments numbered.
    const std::vector<SeamAt> seams = allSeams(doc);
    r.seams = int(seams.size());
    auto pieceIndex = [&](const ON_UUID& u) -> int {
        for (size_t i = 0; i < mesh.pieces.size(); ++i)
            if (mesh.pieces[i].uuid == u) return int(i);
        return -1;
    };
    auto chainOf = [&](int pi, int segId, std::vector<ON_3dPoint>& pts) {
        pts.clear();
        if (pi < 0 || !flats[size_t(pi)].ok) return false;
        const ClothPieceMesh::Segment* sg = mesh.pieces[size_t(pi)].segment(segId);
        if (!sg) return false;
        for (int v : sg->points) {
            const ON_3dPoint q = vertexOf(flats[size_t(pi)].flat, v);
            pts.push_back(ON_3dPoint(q.x, q.y, 0));
        }
        return pts.size() >= 2;
    };
    std::vector<double> inset(r.pieces.size(), o.allowance);
    for (size_t k = 0; k < r.pieces.size(); ++k) {
        ON_BoundingBox fb;
        for (const auto& q : r.pieces[k].stitch) fb.Set(q, fb.IsValid());
        inset[k] = std::max(o.allowance, 0.05 * std::min(fb.m_max.x - fb.m_min.x, fb.m_max.y - fb.m_min.y));
    }
    auto mark = [&](int pi, const std::vector<ON_3dPoint>& chain, double along, int number, bool notch) {
        PatternOut& p = r.pieces[flats[size_t(pi)].out];
        ON_3dVector dir;
        const ON_3dPoint at = alongChain(chain, along, &dir);
        markSeam(p, at, dir, number, o, inset[flats[size_t(pi)].out], notch);
        if (std::find(p.seams.begin(), p.seams.end(), number) == p.seams.end()) p.seams.push_back(number);
    };
    for (size_t si = 0; si < seams.size(); ++si) {
        const PatternSeam& s = *seams[si].seam;
        const int number = int(si) + 1;
        std::vector<ON_3dPoint> a;
        const int pa = pieceIndex(s.a.piece);
        if (chainOf(pa, s.a.segment, a)) mark(pa, a, 0.5 * chainLength(a), number, true);
        // The B chain.
        std::vector<std::pair<int, std::vector<ON_3dPoint>>> bs;
        double total = 0;
        for (const SeamSide& b : s.b) {
            std::vector<ON_3dPoint> c;
            const int pb = pieceIndex(b.piece);
            if (!chainOf(pb, b.segment, c)) continue;
            total += chainLength(c);
            bs.push_back({pb, std::move(c)});
        }
        double acc = 0;
        bool notched = false;
        for (const auto& [pb, c] : bs) {
            const double l = chainLength(c);
            const bool here = !notched && acc + l >= 0.5 * total - 1e-9;
            // The notch on the segment holding the chain's middle; every segment of it gets the number.
            mark(pb, c, here ? 0.5 * total - acc : 0.5 * l, number, here);
            notched = notched || here;
            acc += l;
        }
    }
    for (PatternOut& p : r.pieces) finishPiece(p, o, tol);
    sumUp(r);
    if (r.ok && r.pieces.size() < mesh.pieces.size() && !r.why.empty()) r.why = "left out: " + r.why;
    return r;
}

PatternsOutResult patternsOut(Document& doc, const std::vector<ObjectId>& from, const PatternsOutOptions& o, bool add)
{
    PatternsOutResult r;
    const double tol = doc.absoluteTolerance();
    if (!(o.allowance >= 0)) {
        r.why = "The seam allowance is 0 or more.";
        return r;
    }
    // What to cut: a surface or polysurface, a mesh, or the cloth (its bake or results, or nothing chosen).
    bool cloth = from.empty();
    std::vector<const Object*> others;
    for (ObjectId id : from) {
        const Object* ob = doc.find(id);
        if (!ob) continue;
        if (isClothBake(*ob) || isClothResult(*ob)) cloth = true;
        else if (ON_Brep::Cast(ob->geometry.get()) || ON_Mesh::Cast(ob->geometry.get())) others.push_back(ob);
    }
    if (cloth) r = patternsFromCloth(doc, o);
    for (const Object* ob : others) {
        PatternsOutResult one;
        const std::string name = ob->name.empty() ? "piece" : ob->name;
        if (const ON_Brep* b = ON_Brep::Cast(ob->geometry.get())) one = patternsFromBrep(*b, name, o, tol);
        else one = patternsFromMesh(*ON_Mesh::Cast(ob->geometry.get()), name, o, tol);
        if (!one.ok) {
            if (r.why.empty()) r.why = one.why;
            continue;
        }
        if (r.from.empty()) r.from = one.from;
        else if (r.from != one.from) r.from += "+" + one.from;
        // Seam numbers after the ones there are.
        for (PatternOut& p : one.pieces) {
            for (int& s : p.seams) s += r.seams;
            for (auto& n : p.notches) n.seam += r.seams;
            for (auto& l : p.labels)
                if (!l.name) l.text = std::to_string(std::stoi(l.text) + r.seams);
            r.pieces.push_back(std::move(p));
        }
        r.seams += one.seams;
    }
    if (r.pieces.empty()) {
        r.ok = false;
        if (r.why.empty()) r.why = "Choose a surface, a polysurface, a mesh or the cloth (its baked shape or results).";
        return r;
    }
    sumUp(r);
    // Laid out in a row to the right of the model, on the XY plane.
    ON_BoundingBox model;
    for (const Object& ob : doc.objects())
        if (ob.geometry && doc.isVisible(ob)) model.Union(ob.geometry->BoundingBox());
    double maxSize = 0;
    for (const PatternOut& p : r.pieces) {
        ON_BoundingBox b;
        for (const auto& q : p.cut) b.Set(q, b.IsValid());
        maxSize = std::max(maxSize, std::max(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y));
    }
    const double gap = std::max(2 * o.allowance, 0.12 * maxSize);
    double x = model.IsValid() ? model.m_max.x + gap : 0;
    const double y = model.IsValid() ? model.m_min.y : 0;
    for (PatternOut& p : r.pieces) {
        ON_BoundingBox b;
        for (const auto& q : p.cut) b.Set(q, b.IsValid());
        for (const auto& q : p.stitch) b.Set(q, b.IsValid());
        const ON_3dVector move(x - b.m_min.x, y - b.m_min.y, -b.m_min.z);
        for (auto& q : p.stitch) q += move;
        for (auto& q : p.cut) q += move;
        for (auto& n : p.notches) n.a += move, n.b += move;
        for (auto& l : p.labels) l.at += move;
        x += (b.m_max.x - b.m_min.x) + gap;
    }
    if (add) {
        int layer = -1;
        for (size_t i = 0; i < doc.layers().size(); ++i)
            if (doc.layers()[i].name == kPatternsOutLayer && doc.layers()[i].parent < 0) layer = int(i);
        if (layer < 0) {
            Layer l;
            l.name = kPatternsOutLayer;
            l.color = ON_Color(23, 25, 28);
            layer = doc.addLayer(l);
        }
        const ON_Color ink(23, 25, 28), grey(130, 134, 140), red(232, 71, 43);
        for (const PatternOut& p : r.pieces) {
            std::vector<ObjectId> members;
            auto addPolyline = [&](const std::vector<ON_3dPoint>& pts, const std::string& nm, const ON_Color& c) {
                ON_Polyline pl;
                for (const auto& q : pts) pl.Append(q);
                ON_PolylineCurve pc(pl);
                const ObjectId id = doc.add(pc, layer);
                if (!id) return;
                doc.setObjectName(id, nm);
                doc.setObjectColor(id, c);
                members.push_back(id);
            };
            addPolyline(p.cut, p.name + " 裁剪线", ink);
            addPolyline(p.stitch, p.name + " 缝线", grey);
            for (const auto& n : p.notches) {
                ON_LineCurve lc(n.a, n.b);
                const ObjectId id = doc.add(lc, layer);
                if (!id) continue;
                doc.setObjectName(id, p.name + " 对位记号 " + std::to_string(n.seam));
                doc.setObjectColor(id, red);
                members.push_back(id);
            }
            for (const auto& l : p.labels) {
                const auto dot = makeDot(l.at, l.text);
                if (!dot) continue;
                const ObjectId id = doc.add(*dot, layer);
                if (!id) continue;
                doc.setObjectName(id, l.name ? p.name : p.name + " 缝线 " + l.text);
                doc.setObjectColor(id, l.name ? ink : red);
                members.push_back(id);
            }
            if (members.size() >= 2) {
                GroupRef g{doc.newGroupId(), p.name + " 裁片"};
                for (ObjectId id : members) doc.setGroups(id, {g});
            }
            r.made.insert(r.made.end(), members.begin(), members.end());
        }
    }
    // The words.
    char b[400];
    const double change = r.areaBefore > 0 ? r.areaAfter / r.areaBefore - 1 : 0;
    std::snprintf(b, sizeof b, "%d pattern piece%s from the %s, %d seam%s; flat area %.6g against %.6g on the surface (%+.2f%%), Squish: edges longer by at most %.3g%%, shorter by at most %.3g%%; seam allowance %g",
                  int(r.pieces.size()), r.pieces.size() == 1 ? "" : "s", r.from.c_str(), r.seams, r.seams == 1 ? "" : "s", r.areaAfter, r.areaBefore, 100 * change,
                  100 * r.longer, 100 * r.shorter, o.allowance);
    r.words = b;
    int notches = 0;
    for (const PatternOut& p : r.pieces) notches += int(p.notches.size());
    r.words += o.notches ? ", " + std::to_string(notches) + " notches." : ", no notches.";
    if (!r.why.empty()) r.words += " (" + r.why + ")";
    return r;
}

// ---- DXF -----------------------------------------------------------------------------------------------------------------------------

namespace {

int dxfUnitsOf(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Inches: return 1;
    case ON::LengthUnitSystem::Feet: return 2;
    case ON::LengthUnitSystem::Millimeters: return 4;
    case ON::LengthUnitSystem::Centimeters: return 5;
    case ON::LengthUnitSystem::Meters: return 6;
    default: return 0;
    }
}

// DXF R2000 text: characters past ASCII as \U+XXXX.
std::string dxfText(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        if (c < 0x80) {
            out += char(c), ++i;
            continue;
        }
        unsigned cp = 0;
        int n = 0;
        if ((c & 0xE0) == 0xC0) cp = c & 0x1F, n = 1;
        else if ((c & 0xF0) == 0xE0) cp = c & 0x0F, n = 2;
        else cp = c & 0x07, n = 3;
        ++i;
        for (int k = 0; k < n && i < s.size(); ++k, ++i) cp = (cp << 6) | ((unsigned char)s[i] & 0x3F);
        char b[16];
        std::snprintf(b, sizeof b, "\\U+%04X", cp);
        out += b;
    }
    return out;
}

}  // namespace

std::string patternsDxf(const PatternsOutResult& r, ON::LengthUnitSystem units)
{
    std::ostringstream o;
    auto g = [&](int code, const std::string& v) { o << code << "\n" << v << "\n"; };
    auto gd = [&](int code, double v) {
        char b[40];
        std::snprintf(b, sizeof b, "%.6f", v);
        g(code, b);
    };
    g(0, "SECTION"), g(2, "HEADER");
    g(9, "$ACADVER"), g(1, "AC1015");
    g(9, "$INSUNITS"), g(70, std::to_string(dxfUnitsOf(units)));
    g(0, "ENDSEC");
    // The layers.
    g(0, "SECTION"), g(2, "TABLES"), g(0, "TABLE"), g(2, "LAYER"), g(70, "4");
    const std::pair<const char*, int> layers[] = {{"CUT", 7}, {"SEAM", 8}, {"NOTCH", 1}, {"TEXT", 7}};
    for (const auto& [name, colour] : layers) g(0, "LAYER"), g(2, name), g(70, "0"), g(62, std::to_string(colour)), g(6, "CONTINUOUS");
    g(0, "ENDTAB"), g(0, "ENDSEC");
    g(0, "SECTION"), g(2, "ENTITIES");
    auto poly = [&](const std::vector<ON_3dPoint>& pts, const char* layer) {
        std::vector<ON_3dPoint> p = pts;
        const bool closed = p.size() > 2 && p.front().DistanceTo(p.back()) < 1e-9;
        if (closed) p.pop_back();
        g(0, "LWPOLYLINE"), g(100, "AcDbEntity"), g(8, layer), g(100, "AcDbPolyline"), g(90, std::to_string(p.size())), g(70, closed ? "1" : "0");
        for (const auto& q : p) gd(10, q.x), gd(20, q.y);
    };
    double h = 0;
    for (const PatternOut& p : r.pieces) {
        ON_BoundingBox b;
        for (const auto& q : p.cut) b.Set(q, b.IsValid());
        h = std::max(h, 0.04 * std::min(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y));
    }
    for (const PatternOut& p : r.pieces) {
        poly(p.cut, "CUT");
        poly(p.stitch, "SEAM");
        for (const auto& n : p.notches) {
            g(0, "LINE"), g(100, "AcDbEntity"), g(8, "NOTCH"), g(100, "AcDbLine");
            gd(10, n.a.x), gd(20, n.a.y), gd(30, 0), gd(11, n.b.x), gd(21, n.b.y), gd(31, 0);
        }
        for (const auto& l : p.labels) {
            g(0, "TEXT"), g(100, "AcDbEntity"), g(8, "TEXT"), g(100, "AcDbText");
            gd(10, l.at.x), gd(20, l.at.y), gd(30, 0), gd(40, (l.name ? 1.5 : 1.0) * std::max(h, 1e-3)), g(1, dxfText(l.text));
            g(72, "1"), gd(11, l.at.x), gd(21, l.at.y), gd(31, 0), g(100, "AcDbText"), g(73, "2");
        }
    }
    g(0, "ENDSEC"), g(0, "EOF");
    return o.str();
}

bool writePatternsDxf(const PatternsOutResult& r, const std::string& path, ON::LengthUnitSystem units, std::string* why)
{
    std::ofstream f(path, std::ios::binary);
    if (!f) {
        if (why) *why = "Cannot write " + path + ".";
        return false;
    }
    f << patternsDxf(r, units);
    f.close();
    if (!f) {
        if (why) *why = "Writing " + path + " failed.";
        return false;
    }
    return true;
}

DxfCount countDxf(const std::string& text)
{
    DxfCount c;
    std::istringstream in(text);
    std::string code, value;
    bool entities = false, ended = false;
    std::string type, layer;
    auto flush = [&] {
        if (!entities || type.empty()) return;
        if (type == "LWPOLYLINE" || type == "POLYLINE") ++c.polylines;
        else if (type == "LINE") ++c.lines;
        else if (type == "TEXT" || type == "MTEXT") ++c.texts;
        else ++c.other;
        ++c.layers[layer];
    };
    std::string last0;
    while (std::getline(in, code) && std::getline(in, value)) {
        auto trim = [](std::string& s) {
            while (!s.empty() && (s.back() == '\r' || s.back() == ' ')) s.pop_back();
            while (!s.empty() && s.front() == ' ') s.erase(s.begin());
        };
        trim(code), trim(value);
        const int k = std::atoi(code.c_str());
        if (k == 0) {
            flush();
            type.clear(), layer.clear();
            if (value == "ENDSEC") {
                if (entities) ended = true;
                entities = false;
            } else if (value == "EOF") {
                c.ok = ended;
                break;
            } else if (entities) type = value;
            last0 = value;
            continue;
        }
        if (k == 2 && last0 == "SECTION" && value == "ENTITIES") entities = true;
        if (entities && k == 8) layer = value;
        if (entities && k == 1 && type == "TEXT") c.textValues.push_back(value);
    }
    return c;
}

Info patternsOutInfo(const PatternsOutResult& r)
{
    Info o = Info::mapOf();
    o.set("ok", Info::of(r.ok));
    if (!r.ok) {
        o.set("error", Info::of(r.why));
        return o;
    }
    o.set("from", Info::of(r.from));
    o.set("seams", Info::of(r.seams));
    o.set("area_surface", Info::of(r.areaBefore));
    o.set("area_flat", Info::of(r.areaAfter));
    o.set("squish_longer", Info::of(r.longer));
    o.set("squish_shorter", Info::of(r.shorter));
    std::vector<Info> pieces;
    for (const PatternOut& p : r.pieces) {
        Info e = Info::mapOf();
        e.set("name", Info::of(p.name));
        e.set("area_surface", Info::of(p.areaBefore));
        e.set("area_flat", Info::of(p.areaAfter));
        e.set("squish_longer", Info::of(p.longer));
        e.set("squish_shorter", Info::of(p.shorter));
        std::vector<Info> s;
        for (int x : p.seams) s.push_back(Info::of(x));
        e.set("seams", Info::listOf(s));
        e.set("notches", Info::of(int(p.notches.size())));
        if (p.folded) e.set("folded_triangles", Info::of(p.folded));
        pieces.push_back(e);
    }
    o.set("pieces", Info::listOf(pieces));
    std::vector<Info> made;
    for (ObjectId id : r.made) made.push_back(Info::of(double(id)));
    o.set("objects", Info::listOf(made));
    o.set("words", Info::of(r.words));
    return o;
}

}  // namespace dn
