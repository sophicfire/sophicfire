// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41B (docs/commands/diagram.md): the diagram engine (see Diagram.h).
//
// How a tile is drawn:
//  1. Each object is meshed (a brep face by face, a SubD as its limit surface mesh); every triangle facing the viewer
//     gets one of three tones from its normal (top white, a light grey facing the drawing's left, a darker grey facing
//     right). Triangles of one face (or one mesh) with the same tone that touch make a "piece", whose outline is the
//     boundary of those triangles: a planar face is one polygon, a curved one a few tone bands, and no triangle edge
//     is ever drawn.
//  2. The pieces are put in order back to front: wherever two pieces overlap in the drawing (found triangle by
//     triangle), the one further away at a point of the overlap goes first; the order is a topological sort of those
//     relations (a cycle is broken at the furthest piece).
//  3. The lines come from Make2D (core/Make2D.h): edges and outlines, split where something hides them; visible ones
//     black, hidden ones grey dashes (the subject only). Context blocks get their own visible lines, faint; the step
//     before and what is removed get all their edges dashed, on top.
//  4. Everything is laid out with one scale for all tiles (a step sequence stays put from tile to tile) and fitted
//     above the text band; arrows, sun, people and trees are drawn at drawing size (figures at true size).
#include "core/Diagram.h"
#include "core/DiagramMaterials.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <numeric>
#include <queue>
#include <set>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

#include "core/Document.h"
#include "core/Meshing.h"
#include "core/NamedItems.h"
#include "core/SubD.h"

namespace dn {

const char* const kDiagramRoleKey = "Diagram.Role";
const char* const kDiagramOutlineKey = "Diagram.Outline";
const char* const kDiagramTextKey = "Diagram.Text";
const char* const kDiagramMaterialKey = "Material";
const char* const kDiagramLayer = "Diagram";

std::string diagramRoleOf(const std::vector<std::pair<std::string, std::string>>& userStrings)
{
    for (const auto& [k, v] : userStrings)
        if (k == kDiagramRoleKey) return v;
    return {};
}

std::vector<std::string> diagramRoleNames()
{
    return {"",          "operated", "removed",          "previous",         "sun",              "landscape",
            "water",     "context",  "program:res",      "program:off",      "program:pub",      "program:com",
            "program:edu", "program:trn", "program:her", "arrow",            "arrow_red",        "drop",
            "guide",     "lot",      "sun_icon",         "sun_light",        "person",           "tree",
            "north",     "label",    "contour",          "contour_major",    "hidden",
            "joint"};  // 45D: contour lines; 46C: paving joints
}

ON_BoundingBox DiagramItem::box() const
{
    ON_BoundingBox b;
    if (kind == Kind::Text) {
        // An estimate: a CJK character is about one em wide, others about 0.6 em (a monospaced face).
        double w = 0;
        for (size_t i = 0; i < text.size();) {
            const unsigned char c = (unsigned char)text[i];
            const int len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
            w += (len >= 3 ? 1.0 : 0.6) * size + letterSpacing;
            i += size_t(len);
        }
        const double x0 = anchorEnd ? center.x - w : center.x;
        b.Set(ON_3dPoint(x0, center.y - 0.8 * size, 0), true);
        b.Set(ON_3dPoint(x0 + w, center.y + 0.25 * size, 0), true);
        return b;
    }
    if (kind == Kind::Circle) {
        b.Set(ON_3dPoint(center.x - radius, center.y - radius, 0), true);
        b.Set(ON_3dPoint(center.x + radius, center.y + radius, 0), true);
        return b;
    }
    const double half = stroke ? width / 2 : 0;
    for (const auto& r : rings)
        for (const auto& p : r) {
            b.Set(ON_3dPoint(p.x - half, p.y - half, 0), true);
            b.Set(ON_3dPoint(p.x + half, p.y + half, 0), true);
        }
    return b;
}

namespace {

// ---------------------------------------------------------------- the view

struct View {
    ON_3dVector right, up, forward;  // forward: the way the view looks
    bool section = false;
    bool plan = false;               // looking straight down: figures drawn as seen from above
    ON_PlaneEquation keep;           // a section keeps where this is <= 0
    std::vector<ON_PlaneEquation> keeps;  // everything drawn lies where each of these is <= 0 (section, ground)
    ON_Plane plane;
    // Card 42B: a section perspective looks from an eye; sizes are as they are `focal` from it (Make2D's own rule: the
    // distance to the middle of what it draws).
    bool perspective = false;
    ON_3dPoint eye = ON_3dPoint::Origin;
    double focal = 1;
    ON_2dPoint at(const ON_3dPoint& p) const  // model units, y down
    {
        if (perspective) {
            const ON_3dVector q = p - eye;
            const double z = std::max(q * forward, 1e-9 * std::max(1.0, focal));
            return ON_2dPoint(focal * (q * right) / z, -focal * (q * up) / z);
        }
        const ON_3dVector q(p.x, p.y, p.z);
        return ON_2dPoint(q * right, -(q * up));
    }
    double depth(const ON_3dPoint& p) const
    {
        if (perspective) return (p - eye) * forward;
        return ON_3dVector(p.x, p.y, p.z) * forward;
    }
    Make2DView make2d() const
    {
        Make2DView v;
        v.name = "Diagram";
        v.perspective = perspective;
        v.eye = perspective ? eye : ON_3dPoint::Origin;
        v.focal = focal;
        v.right = right, v.up = up, v.forward = forward;
        return v;
    }
};

View makeView(const DiagramView& dv, const DiagramStyle& style, const ON_BoundingBox& box)
{
    View v;
    auto fromDirection = [&](ON_3dVector from) {
        if (!from.IsValid() || from.Length() < 1e-12) from = style.viewFrom;
        from.Unitize();
        v.forward = -from;
        ON_3dVector right = ON_CrossProduct(v.forward, ON_3dVector::ZAxis);
        if (right.Length() < 1e-9) right = ON_3dVector::XAxis;  // straight down
        right.Unitize();
        v.right = right;
        v.up = ON_CrossProduct(v.right, v.forward);
        v.up.Unitize();
    };
    switch (dv.kind) {
    case DiagramViewKind::Plan:
        v.forward = -ON_3dVector::ZAxis, v.right = ON_3dVector::XAxis, v.up = ON_3dVector::YAxis;
        break;
    case DiagramViewKind::Section: {
        ON_Plane pl = dv.section;
        if (!pl.IsValid()) pl = ON_Plane(box.IsValid() ? box.Center() : ON_3dPoint::Origin, -ON_3dVector::YAxis);
        ON_3dVector n = pl.zaxis;
        n.Unitize();
        v.forward = -n;
        ON_3dVector right = ON_CrossProduct(v.forward, ON_3dVector::ZAxis);
        if (right.Length() < 1e-9) right = pl.xaxis;
        right.Unitize();
        v.right = right;
        v.up = ON_CrossProduct(v.right, v.forward);
        v.up.Unitize();
        v.section = true;
        v.plane = pl;
        v.keep = ON_PlaneEquation(n.x, n.y, n.z, -(n * ON_3dVector(pl.origin)));
        break;
    }
    case DiagramViewKind::Custom: {
        v.forward = dv.custom.forward, v.right = dv.custom.right, v.up = dv.custom.up;
        v.forward.Unitize(), v.right.Unitize(), v.up.Unitize();
        break;
    }
    default:
        fromDirection(dv.from);
    }
    return v;
}

// ---------------------------------------------------------------- pieces (faces to fill)

enum Tone { Top = 0, Light = 1, Dark = 2 };

struct Tri {
    ON_2dPoint p[3];
    double d[3];
    int piece = -1;
    ON_2dPoint lo, hi;
};

struct Piece {
    std::vector<std::vector<ON_2dPoint>> rings;  // model units, y down
    int tone = Top;
    int source = -1;     // index of the object
    std::string group;   // "context", "subject", "removed"
    double depth = 0;    // area-weighted mean
    double area = 0;
    int priority = 0;    // where two pieces lie in one plane, the higher goes in front (a tint on a face)
    // Card 65D: a planar brep face's plane (for its material's hatching), model units.
    bool planar = false;
    ON_3dPoint origin;
    ON_3dVector normal;
    std::vector<ON_3dPoint> corners;  // the face's points (their extent in the face's plane)
};

struct Scene {
    View view;
    std::vector<Tri> tris;
    std::vector<Piece> pieces;
};

struct Mesh3 {
    std::vector<ON_3dPoint> v;
    std::vector<std::array<int, 3>> t;
    std::vector<ON_3dVector> n;  // per triangle: unit, its front
    bool closed = false;
};

// A brep face by face (each its own mesh, so a planar face is one piece).
std::vector<Mesh3> meshesOfBrep(const ON_Brep& b, double size)
{
    std::vector<Mesh3> out;
    MeshSettings ms;
    ms.maxDeviation = 1.5e-3 * size;
    ms.maxAngle = 7;
    ms.maxPerSpan = 48;
    const bool solid = b.IsSolid();
    const bool flip = solid && b.SolidOrientation() == -1;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
        if (!one) continue;
        const DisplayMesh dm = meshBrepShrunk(*one, ms);  // card 61E: an OCCT fillet's surface larger than the fillet
        Mesh3 m;
        m.closed = solid;
        m.v = dm.vertices;
        for (const auto& f : dm.faces) {
            auto add = [&](int a, int bb, int c) {
                const ON_3dPoint &A = m.v[size_t(a)], &B = m.v[size_t(bb)], &C = m.v[size_t(c)];
                ON_3dVector n = ON_CrossProduct(B - A, C - A);
                if (n.Length() < 1e-300) return;
                n.Unitize();
                ON_3dVector avg = ON_3dVector::ZeroVector;
                if (dm.normals.size() == dm.vertices.size())
                    avg = dm.normals[size_t(a)] + dm.normals[size_t(bb)] + dm.normals[size_t(c)];
                if (avg.Length() > 1e-12) {
                    avg.Unitize();
                    if (n * avg < 0) n = -n;
                    n = avg;  // the surface's own normal: smoother tones on curved faces
                }
                if (flip) n = -n;
                m.t.push_back({a, bb, c});
                m.n.push_back(n);
            };
            add(f[0], f[1], f[2]);
            if (f[2] != f[3]) add(f[0], f[2], f[3]);
        }
        out.push_back(std::move(m));
    }
    return out;
}

Mesh3 meshOfMesh(const ON_Mesh& src)
{
    ON_Mesh copy(src);
    copy.ComputeFaceNormals();
    Mesh3 m;
    m.closed = copy.IsClosed();
    const bool flip = m.closed && copy.SolidOrientation() == -1;
    for (int i = 0; i < copy.VertexCount(); ++i) m.v.push_back(ON_3dPoint(copy.m_V[i]));
    const bool vn = copy.HasVertexNormals();
    for (int fi = 0; fi < copy.FaceCount(); ++fi) {
        const ON_MeshFace& f = copy.m_F[fi];
        auto add = [&](int a, int b, int c) {
            ON_3dVector n = ON_CrossProduct(m.v[size_t(b)] - m.v[size_t(a)], m.v[size_t(c)] - m.v[size_t(a)]);
            if (n.Length() < 1e-300) return;
            n.Unitize();
            if (vn) {
                ON_3dVector avg = ON_3dVector(copy.m_N[a]) + ON_3dVector(copy.m_N[b]) + ON_3dVector(copy.m_N[c]);
                if (avg.Length() > 1e-12) {
                    avg.Unitize();
                    if (avg * n > 0) n = avg;
                }
            }
            if (flip) n = -n;
            m.t.push_back({a, b, c});
            m.n.push_back(n);
        };
        add(f.vi[0], f.vi[1], f.vi[2]);
        if (f.IsQuad()) add(f.vi[0], f.vi[2], f.vi[3]);
    }
    return m;
}

int toneOf(const ON_3dVector& n, const View& v, double topMinZ)
{
    if (n.z >= topMinZ) return Top;
    return (n * v.right) <= 0 ? Light : Dark;
}

// Clipped to what a section keeps; as triangles again.
std::vector<std::array<ON_3dPoint, 3>> keptPart(const View& v, const std::array<ON_3dPoint, 3>& t)
{
    if (v.keeps.empty()) return {t};
    std::vector<ON_3dPoint> next(t.begin(), t.end());
    for (const ON_PlaneEquation& e : v.keeps) {
        bool all = true;
        for (const ON_3dPoint& p : next) all = all && e.ValueAt(p) <= 0;
        if (all) continue;
        std::vector<ON_3dPoint> poly = std::move(next);
        next.clear();
        for (size_t i = 0; i < poly.size(); ++i) {
            const ON_3dPoint& a = poly[i];
            const ON_3dPoint& b = poly[(i + 1) % poly.size()];
            const double va = e.ValueAt(a), vb = e.ValueAt(b);
            if (va <= 0) next.push_back(a);
            if ((va <= 0) != (vb <= 0)) next.push_back(a + (b - a) * (va / (va - vb)));
        }
        if (next.size() < 3) return {};
    }
    std::vector<std::array<ON_3dPoint, 3>> out;
    for (size_t i = 1; i + 1 < next.size(); ++i) out.push_back({next[0], next[i], next[i + 1]});
    return out;
}

// Where a plane cuts a welded mesh, as closed loops: each triangle crossing it gives a segment between two of its edges,
// and segments are chained through the edges they share (exact, whatever the spacing of the points).
std::vector<std::vector<ON_3dPoint>> sectionLoops(const DisplayMesh& m, const ON_PlaneEquation& e)
{
    using Key = std::pair<int, int>;
    std::map<Key, ON_3dPoint> at;
    std::map<Key, std::vector<Key>> links;
    auto edgeKey = [](int a, int b) { return a < b ? Key{a, b} : Key{b, a}; };
    for (const auto& f : m.faces) {
        const int n = f[2] == f[3] ? 3 : 4;
        std::vector<Key> hits;
        for (int k = 0; k < n; ++k) {
            const int a = f[size_t(k)], b = f[size_t((k + 1) % n)];
            if (a == b) continue;
            const double va = e.ValueAt(m.vertices[size_t(a)]), vb = e.ValueAt(m.vertices[size_t(b)]);
            if ((va > 0) == (vb > 0)) continue;
            const Key key = edgeKey(a, b);
            at[key] = m.vertices[size_t(a)] + (m.vertices[size_t(b)] - m.vertices[size_t(a)]) * (va / (va - vb));
            hits.push_back(key);
        }
        for (size_t k = 0; k + 1 < hits.size(); k += 2) {
            links[hits[k]].push_back(hits[k + 1]);
            links[hits[k + 1]].push_back(hits[k]);
        }
    }
    std::vector<std::vector<ON_3dPoint>> loops;
    std::set<Key> used;
    for (const auto& [start, nb] : links) {
        if (used.count(start)) continue;
        std::vector<ON_3dPoint> loop;
        Key prev{-1, -1}, cur = start;
        bool closed = false;
        for (size_t guard = 0; guard <= links.size(); ++guard) {
            used.insert(cur);
            loop.push_back(at[cur]);
            Key next{-1, -1};
            for (const Key& k : links[cur])
                if (k != prev && !used.count(k)) {
                    next = k;
                    break;
                }
            if (next.first < 0) {
                for (const Key& k : links[cur])
                    if (k == start && loop.size() > 2) closed = true;
                break;
            }
            prev = cur, cur = next;
        }
        if (closed && loop.size() >= 3) {
            loop.push_back(loop.front());
            loops.push_back(std::move(loop));
        }
    }
    return loops;
}

// Adds a mesh's triangles facing the viewer as pieces: same tone, touching (by welded corners).
void addPieces(Scene& sc, const Mesh3& m, int source, const std::string& group, double topMinZ, double size)
{
    const View& v = sc.view;
    // Weld corners by position (a mesh may repeat a point per face).
    const double q = 1e-7 * std::max(size, 1e-9);
    std::map<std::array<long long, 3>, int> weld;
    std::vector<std::array<ON_3dPoint, 3>> tris;
    std::vector<int> tones;
    // Card 42B (42C's finding): on a curved surface the tones change along a smooth line, not along the triangles'
    // edges (a sawtooth). Each corner gets the surface's normal there (the neighbours' normals within 35 degrees,
    // averaged), and a triangle is cut where the interpolated normal crosses a tone's threshold.
    std::vector<std::array<ON_3dVector, 3>> corner(m.t.size());
    {
        const double qq = 1e-7 * std::max(size, 1e-9);
        std::map<std::array<long long, 3>, std::vector<size_t>> at;
        auto pk = [&](const ON_3dPoint& p) { return std::array<long long, 3>{std::llround(p.x / qq), std::llround(p.y / qq), std::llround(p.z / qq)}; };
        for (size_t i = 0; i < m.t.size(); ++i)
            for (int c = 0; c < 3; ++c) at[pk(m.v[size_t(m.t[i][size_t(c)])])].push_back(i);
        const double cosLimit = std::cos(35.0 * ON_PI / 180.0);
        // The same normal at a point for every triangle there (so cut points on a shared edge meet); at a crease (a
        // neighbour more than 35 degrees off) the triangle keeps its own.
        // Card 44G (dg_11's dome): each triangle counts by its angle at the point. A plain average leans towards the side
        // with more triangles there (a degree or so, the other way on the next row up), and on a near-vertical band that
        // moved the light / dark line by a fifth of a triangle each row: a sawtooth. Weighted by angle it is the surface's
        // own normal to well within that.
        auto angleAt = [&](size_t t, const std::array<long long, 3>& k) {
            for (int c = 0; c < 3; ++c) {
                const ON_3dPoint& p = m.v[size_t(m.t[t][size_t(c)])];
                if (pk(p) != k) continue;
                ON_3dVector a = m.v[size_t(m.t[t][size_t((c + 1) % 3)])] - p, b = m.v[size_t(m.t[t][size_t((c + 2) % 3)])] - p;
                if (!a.Unitize() || !b.Unitize()) return 0.0;
                return std::acos(std::clamp(a * b, -1.0, 1.0));
            }
            return 0.0;
        };
        std::map<std::array<long long, 3>, ON_3dVector> avg;
        for (const auto& [k, list] : at) {
            ON_3dVector sum = ON_3dVector::ZeroVector, plain = ON_3dVector::ZeroVector;
            for (size_t j : list) sum += m.n[j] * angleAt(j, k), plain += m.n[j];
            if (sum.Length() < 1e-12) sum = plain;
            if (sum.Length() > 1e-12) sum.Unitize();
            avg[k] = sum;
        }
        for (size_t i = 0; i < m.t.size(); ++i)
            for (int c = 0; c < 3; ++c) {
                const ON_3dVector a = avg[pk(m.v[size_t(m.t[i][size_t(c)])])];
                bool smooth = a.Length() > 0.5;
                for (size_t j : at[pk(m.v[size_t(m.t[i][size_t(c)])])]) smooth = smooth && m.n[j] * m.n[i] >= cosLimit;
                corner[i][size_t(c)] = smooth ? a : m.n[i];
            }
    }
    struct P {
        ON_3dPoint p;
        ON_3dVector n;
    };
    // A polygon cut by f(normal) = 0 into the part where f >= 0 and the part where f < 0.
    auto cut = [](const std::vector<P>& poly, const std::function<double(const ON_3dVector&)>& f, std::vector<P>& pos, std::vector<P>& neg) {
        for (size_t k = 0; k < poly.size(); ++k) {
            const P& a = poly[k];
            const P& b = poly[(k + 1) % poly.size()];
            const double fa = f(a.n), fb = f(b.n);
            (fa >= 0 ? pos : neg).push_back(a);
            if ((fa >= 0) != (fb >= 0)) {
                // Card 44G: the same point from either triangle along a shared edge (worked from the edge's lower end), so
                // the pieces weld there; a crossing at an end is that end (no zero-length side), on the side it lacks.
                const bool fromA = a.p.x < b.p.x || (a.p.x == b.p.x && (a.p.y < b.p.y || (a.p.y == b.p.y && a.p.z <= b.p.z)));
                const P& lo = fromA ? a : b;
                const P& hi = fromA ? b : a;
                const double flo = fromA ? fa : fb, fhi = fromA ? fb : fa;
                const double t = flo / (flo - fhi);
                const P x{lo.p + (hi.p - lo.p) * t, lo.n + (hi.n - lo.n) * t};
                const double ta = fromA ? t : 1 - t;  // from a
                if (ta > 1e-12) (fa >= 0 ? pos : neg).push_back(x);  // else x is a, already on a's side
                if (ta < 1 - 1e-12) (fa >= 0 ? neg : pos).push_back(x);  // else x is b, which goes on b's side next
            }
        }
    };
    for (size_t i = 0; i < m.t.size(); ++i) {
        ON_3dVector n = m.n[i];
        const double facing = n * v.forward;  // < 0: towards the viewer
        double sign = 1;
        if (facing >= -1e-9) {
            if (m.closed && !v.section) continue;  // a solid's back
            if (std::abs(facing) < 1e-9) continue;  // edge-on
            n = -n;                                  // an open surface's (or a cut solid's) other side
            sign = -1;
        }
        std::vector<std::vector<P>> parts{{}};
        for (int c = 0; c < 3; ++c) parts[0].push_back({m.v[size_t(m.t[i][size_t(c)])], corner[i][size_t(c)] * sign});
        bool curved = false;
        for (int c = 0; c < 3; ++c) curved = curved || (parts[0][size_t(c)].n * n) < 0.99999;
        if (curved)
            for (const std::function<double(const ON_3dVector&)> f :
                 {std::function<double(const ON_3dVector&)>([&](const ON_3dVector& x) { return x.z / std::max(x.Length(), 1e-300) - topMinZ; }),
                  std::function<double(const ON_3dVector&)>([&](const ON_3dVector& x) { return x * v.right; })}) {
                std::vector<std::vector<P>> next;
                for (const auto& poly : parts) {
                    std::vector<P> a, b;
                    cut(poly, f, a, b);
                    if (a.size() >= 3) next.push_back(std::move(a));
                    if (b.size() >= 3) next.push_back(std::move(b));
                }
                parts = std::move(next);
            }
        for (const auto& poly : parts) {
            int tone = toneOf(n, v, topMinZ);
            if (curved) {
                ON_3dVector c = ON_3dVector::ZeroVector;
                for (const P& x : poly) c += x.n;
                if (c.Length() > 1e-12) {
                    c.Unitize();
                    tone = toneOf(c, v, topMinZ);
                }
            }
            for (size_t k = 1; k + 1 < poly.size(); ++k) {
                const std::array<ON_3dPoint, 3> t3 = {poly[0].p, poly[k].p, poly[k + 1].p};
                for (const auto& kk : keptPart(v, t3)) {
                    tris.push_back(kk);
                    tones.push_back(tone);
                }
            }
        }
    }
    if (tris.empty()) return;
    auto key = [&](const ON_3dPoint& p) {
        return std::array<long long, 3>{std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q)};
    };
    std::vector<std::array<int, 3>> ids(tris.size());
    std::vector<ON_3dPoint> pts;
    for (size_t i = 0; i < tris.size(); ++i)
        for (int k = 0; k < 3; ++k) {
            auto [it, fresh] = weld.emplace(key(tris[i][size_t(k)]), int(pts.size()));
            if (fresh) pts.push_back(tris[i][size_t(k)]);
            ids[i][size_t(k)] = it->second;
        }
    // Union-find over triangles sharing an edge and a tone.
    std::vector<int> parent(tris.size());
    std::iota(parent.begin(), parent.end(), 0);
    std::function<int(int)> findp = [&](int x) { return parent[size_t(x)] == x ? x : parent[size_t(x)] = findp(parent[size_t(x)]); };
    std::map<std::pair<int, int>, std::vector<int>> edges;
    for (size_t i = 0; i < tris.size(); ++i)
        for (int k = 0; k < 3; ++k) {
            int a = ids[i][size_t(k)], b = ids[i][size_t((k + 1) % 3)];
            if (a > b) std::swap(a, b);
            if (a != b) edges[{a, b}].push_back(int(i));
        }
    for (const auto& [e, ts] : edges)
        for (size_t j = 1; j < ts.size(); ++j)
            if (tones[size_t(ts[0])] == tones[size_t(ts[j])]) parent[size_t(findp(ts[j]))] = findp(ts[0]);
    std::map<int, int> pieceOf;  // root -> piece index
    for (size_t i = 0; i < tris.size(); ++i) {
        const int r = findp(int(i));
        auto [it, fresh] = pieceOf.emplace(r, int(sc.pieces.size()));
        if (fresh) {
            Piece p;
            p.tone = tones[i];
            p.source = source;
            p.group = group;
            sc.pieces.push_back(p);
        }
        Tri t;
        for (int k = 0; k < 3; ++k) {
            t.p[k] = v.at(tris[i][size_t(k)]);
            t.d[k] = v.depth(tris[i][size_t(k)]);
        }
        t.piece = it->second;
        t.lo = ON_2dPoint(std::min({t.p[0].x, t.p[1].x, t.p[2].x}), std::min({t.p[0].y, t.p[1].y, t.p[2].y}));
        t.hi = ON_2dPoint(std::max({t.p[0].x, t.p[1].x, t.p[2].x}), std::max({t.p[0].y, t.p[1].y, t.p[2].y}));
        const double area = 0.5 * std::abs((t.p[1].x - t.p[0].x) * (t.p[2].y - t.p[0].y) - (t.p[2].x - t.p[0].x) * (t.p[1].y - t.p[0].y));
        Piece& p = sc.pieces[size_t(t.piece)];
        p.depth += area * (t.d[0] + t.d[1] + t.d[2]) / 3;
        p.area += area;
        sc.tris.push_back(t);
    }
    // Each piece's outline: its boundary edges (used by one of its triangles), chained into rings.
    std::map<int, std::vector<std::pair<int, int>>> boundary;  // piece -> directed edges
    {
        std::map<std::pair<int, int>, std::vector<int>> count;  // undirected edge -> triangles of the same piece
        for (size_t i = 0; i < tris.size(); ++i)
            for (int k = 0; k < 3; ++k) {
                int a = ids[i][size_t(k)], b = ids[i][size_t((k + 1) % 3)];
                if (a == b) continue;
                count[{std::min(a, b), std::max(a, b)}].push_back(int(i));
            }
        for (size_t i = 0; i < tris.size(); ++i) {
            const int pc = pieceOf[findp(int(i))];
            for (int k = 0; k < 3; ++k) {
                const int a = ids[i][size_t(k)], b = ids[i][size_t((k + 1) % 3)];
                if (a == b) continue;
                int same = 0;
                for (int j : count[{std::min(a, b), std::max(a, b)}])
                    if (pieceOf[findp(j)] == pc) ++same;
                if (same == 1) boundary[pc].push_back({a, b});
            }
        }
    }
    for (auto& [pc, es] : boundary) {
        std::multimap<int, size_t> from;
        for (size_t i = 0; i < es.size(); ++i) from.emplace(es[i].first, i);
        std::vector<char> used(es.size(), 0);
        for (size_t s = 0; s < es.size(); ++s) {
            if (used[s]) continue;
            std::vector<ON_2dPoint> ring;
            size_t cur = s;
            for (size_t guard = 0; guard <= es.size(); ++guard) {
                used[cur] = 1;
                ring.push_back(v.at(pts[size_t(es[cur].first)]));
                const int end = es[cur].second;
                if (end == es[s].first) break;
                size_t next = es.size();
                for (auto [it, stop] = from.equal_range(end); it != stop; ++it)
                    if (!used[it->second]) {
                        next = it->second;
                        break;
                    }
                if (next == es.size()) break;
                cur = next;
            }
            // Drop points in line with their neighbours (a planar face's mesh adds them along its edges).
            std::vector<ON_2dPoint> clean;
            for (size_t i = 0; i < ring.size(); ++i) {
                const ON_2dPoint& a = ring[(i + ring.size() - 1) % ring.size()];
                const ON_2dPoint& b = ring[i];
                const ON_2dPoint& c = ring[(i + 1) % ring.size()];
                const double cross = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
                const double scale = std::max(1e-300, a.DistanceTo(b) * b.DistanceTo(c));
                if (std::abs(cross) / scale > 1e-7) clean.push_back(b);
            }
            if (clean.size() >= 3) sc.pieces[size_t(pc)].rings.push_back(std::move(clean));
        }
    }
}

// The part of convex polygon `a` inside triangle `b` (screen, any winding).
std::vector<ON_2dPoint> clipToTriangle(std::vector<ON_2dPoint> a, const ON_2dPoint* b)
{
    const double orient = (b[1].x - b[0].x) * (b[2].y - b[0].y) - (b[1].y - b[0].y) * (b[2].x - b[0].x);
    if (std::abs(orient) < 1e-300) return {};
    const double sgn = orient > 0 ? 1 : -1;
    for (int e = 0; e < 3 && !a.empty(); ++e) {
        const ON_2dPoint &p = b[e], &q = b[(e + 1) % 3];
        auto side = [&](const ON_2dPoint& x) { return sgn * ((q.x - p.x) * (x.y - p.y) - (q.y - p.y) * (x.x - p.x)); };
        std::vector<ON_2dPoint> out;
        for (size_t i = 0; i < a.size(); ++i) {
            const ON_2dPoint &s = a[i], &t = a[(i + 1) % a.size()];
            const double ss = side(s), st = side(t);
            if (ss >= 0) out.push_back(s);
            if ((ss >= 0) != (st >= 0)) out.push_back(s + (t - s) * (ss / (ss - st)));
        }
        a = std::move(out);
    }
    return a;
}

double polyArea(const std::vector<ON_2dPoint>& a, ON_2dPoint* centroid = nullptr)
{
    double A = 0, cx = 0, cy = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        const ON_2dPoint &p = a[i], &q = a[(i + 1) % a.size()];
        const double c = p.x * q.y - q.x * p.y;
        A += c, cx += (p.x + q.x) * c, cy += (p.y + q.y) * c;
    }
    if (centroid && std::abs(A) > 1e-300) *centroid = ON_2dPoint(cx / (3 * A), cy / (3 * A));
    return std::abs(A) / 2;
}

// Card 75C: clipToTriangle and polyArea for a triangle against a triangle, on a fixed array (pieceOrder does this for
// every overlapping pair; a vector a call was a tenth of a tower's tile). The same arithmetic in the same order.
struct SmallPoly {
    ON_2dPoint p[12];
    int n = 0;
};
void clipTriangleSmall(SmallPoly& a, const ON_2dPoint* b)
{
    const double orient = (b[1].x - b[0].x) * (b[2].y - b[0].y) - (b[1].y - b[0].y) * (b[2].x - b[0].x);
    if (std::abs(orient) < 1e-300) {
        a.n = 0;
        return;
    }
    const double sgn = orient > 0 ? 1 : -1;
    for (int e = 0; e < 3 && a.n > 0; ++e) {
        const ON_2dPoint &p = b[e], &q = b[(e + 1) % 3];
        auto side = [&](const ON_2dPoint& x) { return sgn * ((q.x - p.x) * (x.y - p.y) - (q.y - p.y) * (x.x - p.x)); };
        SmallPoly out;
        for (int i = 0; i < a.n && out.n < 11; ++i) {
            const ON_2dPoint &s = a.p[i], &t = a.p[(i + 1) % a.n];
            const double ss = side(s), st = side(t);
            if (ss >= 0) out.p[out.n++] = s;
            if ((ss >= 0) != (st >= 0)) out.p[out.n++] = s + (t - s) * (ss / (ss - st));
        }
        a = out;
    }
}
double polyAreaSmall(const SmallPoly& a, ON_2dPoint* centroid)
{
    double A = 0, cx = 0, cy = 0;
    for (int i = 0; i < a.n; ++i) {
        const ON_2dPoint &p = a.p[i], &q = a.p[(i + 1) % a.n];
        const double c = p.x * q.y - q.x * p.y;
        A += c, cx += (p.x + q.x) * c, cy += (p.y + q.y) * c;
    }
    if (centroid && std::abs(A) > 1e-300) *centroid = ON_2dPoint(cx / (3 * A), cy / (3 * A));
    return std::abs(A) / 2;
}

double depthAt(const Tri& t, const ON_2dPoint& x)
{
    const double det = (t.p[1].x - t.p[0].x) * (t.p[2].y - t.p[0].y) - (t.p[2].x - t.p[0].x) * (t.p[1].y - t.p[0].y);
    if (std::abs(det) < 1e-300) return (t.d[0] + t.d[1] + t.d[2]) / 3;
    const double l1 = ((x.x - t.p[0].x) * (t.p[2].y - t.p[0].y) - (t.p[2].x - t.p[0].x) * (x.y - t.p[0].y)) / det;
    const double l2 = ((t.p[1].x - t.p[0].x) * (x.y - t.p[0].y) - (x.x - t.p[0].x) * (t.p[1].y - t.p[0].y)) / det;
    return t.d[0] + l1 * (t.d[1] - t.d[0]) + l2 * (t.d[2] - t.d[0]);
}

}  // namespace

// The back-to-front order of a scene's pieces (exposed to the tests through diagramPieceOrderForTest below).
static std::vector<int> pieceOrder(const Scene& sc)
{
    const size_t n = sc.pieces.size();
    std::vector<int> order;
    if (n == 0) return order;
    // A grid over the drawing.
    ON_2dPoint lo(ON_DBL_MAX, ON_DBL_MAX), hi(-ON_DBL_MAX, -ON_DBL_MAX);
    for (const Tri& t : sc.tris) {
        lo.x = std::min(lo.x, t.lo.x), lo.y = std::min(lo.y, t.lo.y), hi.x = std::max(hi.x, t.hi.x), hi.y = std::max(hi.y, t.hi.y);
    }
    const double w = std::max(hi.x - lo.x, 1e-9), h = std::max(hi.y - lo.y, 1e-9);
    const double span = std::max(w, h);
    // Card 75C: square cells sized by the drawing's area, not its longer side (a tall tower's drawing filled a few
    // columns of a square grid, a hundred triangles a cell: the pairs in a cell took most of a tower's tile).
    const double want = std::clamp(1.44 * double(sc.tris.size()), 1.0, 65536.0);
    const double cell = std::max(std::sqrt(w * h / want), span / 1024);
    const int nx = std::clamp(int(std::ceil(w / cell)), 1, 1024), ny = std::clamp(int(std::ceil(h / cell)), 1, 1024);
    auto cellX = [&](double x) { return std::clamp(int((x - lo.x) / cell), 0, nx - 1); };
    auto cellY = [&](double y) { return std::clamp(int((y - lo.y) / cell), 0, ny - 1); };
    std::vector<std::vector<int>> grid(size_t(nx * ny));
    for (size_t i = 0; i < sc.tris.size(); ++i) {
        const Tri& t = sc.tris[i];
        const int ax = cellX(t.lo.x), bx = cellX(t.hi.x), ay = cellY(t.lo.y), by = cellY(t.hi.y);
        for (int y = ay; y <= by; ++y)
            for (int x = ax; x <= bx; ++x) grid[size_t(y * nx + x)].push_back(int(i));
    }
    // Votes: vote[a][b] > 0 when a lies behind b where they overlap (weighted by the overlap's area).
    std::map<std::pair<int, int>, double> vote;
    const double minArea = 1e-10 * span * span, minDepth = 1e-7 * span;
    for (size_t ci = 0; ci < grid.size(); ++ci) {
        const auto& cellTris = grid[ci];
        const int cx = int(ci % size_t(nx)), cy = int(ci / size_t(nx));
        for (size_t i = 0; i < cellTris.size(); ++i)
            for (size_t j = i + 1; j < cellTris.size(); ++j) {
                int a = cellTris[i], b = cellTris[j];
                const Tri &A = sc.tris[size_t(a)], &B = sc.tris[size_t(b)];
                if (A.piece == B.piece) continue;
                if (A.hi.x <= B.lo.x || B.hi.x <= A.lo.x || A.hi.y <= B.lo.y || B.hi.y <= A.lo.y) continue;
                // Card 75C: each pair looked at once, in the cell holding the low corner of their boxes' overlap (both
                // are in that cell; a set of the pairs tested took a third of the time).
                if (cellX(std::max(A.lo.x, B.lo.x)) != cx || cellY(std::max(A.lo.y, B.lo.y)) != cy) continue;
                if (a > b) std::swap(a, b);
                SmallPoly overlap;
                overlap.p[0] = A.p[0], overlap.p[1] = A.p[1], overlap.p[2] = A.p[2], overlap.n = 3;
                clipTriangleSmall(overlap, B.p);
                if (overlap.n < 3) continue;
                ON_2dPoint c;
                const double area = polyAreaSmall(overlap, &c);
                if (area < minArea) continue;
                const Tri &TA = sc.tris[size_t(a)], &TB = sc.tris[size_t(b)];
                const double da = depthAt(TA, c), db = depthAt(TB, c);
                int pa = TA.piece, pb = TB.piece;
                const double wv = area;
                if (std::abs(da - db) < minDepth) {
                    const int qa = sc.pieces[size_t(pa)].priority, qb = sc.pieces[size_t(pb)].priority;
                    if (qa == qb) continue;
                    if (qa > qb) std::swap(pa, pb);  // the higher one in front
                } else if (da < db) {
                    std::swap(pa, pb);  // pa is the one behind
                }
                if (pa > pb) vote[{pb, pa}] -= wv;
                else vote[{pa, pb}] += wv;
            }
    }
    std::vector<std::vector<int>> after(n);  // after[a]: pieces drawn after a
    std::vector<int> indeg(n, 0);
    for (const auto& [k, val] : vote) {
        if (val == 0) continue;
        const int behind = val > 0 ? k.first : k.second, front = val > 0 ? k.second : k.first;
        after[size_t(behind)].push_back(front);
        ++indeg[size_t(front)];
    }
    auto meanDepth = [&](int i) { const Piece& p = sc.pieces[size_t(i)]; return p.area > 0 ? p.depth / p.area : 0.0; };
    // Furthest first among those free to go.
    auto cmp = [&](int a, int b) { return meanDepth(a) < meanDepth(b); };
    std::priority_queue<int, std::vector<int>, decltype(cmp)> ready(cmp);
    std::vector<char> done(n, 0);
    for (size_t i = 0; i < n; ++i)
        if (indeg[i] == 0) ready.push(int(i));
    while (order.size() < n) {
        if (ready.empty()) {
            // A cycle: the furthest piece left goes next.
            int best = -1;
            for (size_t i = 0; i < n; ++i)
                if (!done[i] && (best < 0 || meanDepth(int(i)) > meanDepth(best))) best = int(i);
            indeg[size_t(best)] = 0;
            ready.push(best);
        }
        const int p = ready.top();
        ready.pop();
        if (done[size_t(p)]) continue;
        done[size_t(p)] = 1;
        order.push_back(p);
        for (int f : after[size_t(p)])
            if (!done[size_t(f)] && --indeg[size_t(f)] == 0) ready.push(f);
    }
    return order;
}

namespace {

// ---------------------------------------------------------------- objects

struct Prepared {
    std::shared_ptr<const ON_Geometry> g;  // a brep, a mesh, a curve or a point
    std::string role, outline, text;
    std::string material;                  // card 65D: its material's name
    bool flat = false;                     // an open planar surface (a tint lying on something)
    int src = -1;                          // card 44G: its index in the step's objects
};

std::shared_ptr<const ON_Geometry> drawable(const std::shared_ptr<const ON_Geometry>& g)
{
    if (!g) return nullptr;
    if (ON_Brep::Cast(g.get()) || ON_Mesh::Cast(g.get()) || ON_Curve::Cast(g.get()) || ON_Point::Cast(g.get())) return g;
    if (const auto* s = ON_SubD::Cast(g.get())) {
        auto m = std::make_shared<ON_Mesh>(subdSurfaceMesh(*s, 3));
        return m;
    }
    if (const auto* e = ON_Extrusion::Cast(g.get())) {
        if (ON_Brep* b = e->BrepForm()) return std::shared_ptr<const ON_Geometry>(b);
        return nullptr;
    }
    if (const auto* s = ON_Surface::Cast(g.get())) {
        if (ON_Brep* b = s->BrepForm()) return std::shared_ptr<const ON_Geometry>(b);
        return nullptr;
    }
    return nullptr;
}

bool isFlatSheet(const ON_Geometry& g)
{
    // Card 46C: a flat open mesh too (Tile by Rules' planting beds): level, no thickness.
    if (const auto* m = ON_Mesh::Cast(&g)) {
        const ON_BoundingBox bb = m->BoundingBox();
        const double span = std::max(bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y);
        return m->FaceCount() > 0 && span > 0 && bb.m_max.z - bb.m_min.z <= 1e-6 * span && !m->IsClosed();
    }
    const auto* b = ON_Brep::Cast(&g);
    if (!b || b->IsSolid()) return false;
    for (int fi = 0; fi < b->m_F.Count(); ++fi) {
        const ON_Surface* s = b->m_F[fi].SurfaceOf();
        if (!s || !s->IsPlanar(nullptr, 1e-6)) return false;
    }
    return true;
}

bool isMark(const std::string& r)
{
    static const std::set<std::string> marks = {"arrow", "arrow_red", "drop", "guide", "lot", "sun_icon", "sun_light", "person", "tree", "north", "label",
                                                "align", "tag",  // card 42B: an exploded axon's alignment dashes and part names
                                                "contour", "contour_major",  // card 45D: a terrain's contour lines
                                                "joint"};                    // card 46C: paving joints (Tile by Rules' Plan)
    return marks.count(r) != 0;
}

// Card 45D: a terrain's contour lines (thin, and a little heavier every fifth), drawn where no mass hides them.
// Card 46C: paving joints (Tile by Rules' Plan output) are drawn the same way, fainter (lines.joint).
bool isContour(const std::string& r) { return r == "contour" || r == "contour_major" || r == "joint"; }

std::vector<ON_3dPoint> curvePoints(const ON_Curve& c, int n = 64)
{
    std::vector<ON_3dPoint> out;
    ON_SimpleArray<ON_3dPoint> pl;
    if (c.IsPolyline(&pl) >= 2) {
        for (int i = 0; i < pl.Count(); ++i) out.push_back(pl[i]);
        return out;
    }
    const ON_Interval d = c.Domain();
    for (int i = 0; i <= n; ++i) out.push_back(c.PointAt(d.ParameterAt(double(i) / n)));
    return out;
}

std::vector<std::vector<ON_2dPoint>> curvesTo2d(const std::vector<std::unique_ptr<ON_Curve>>& curves)
{
    // Make2D's curves lie in its xy plane (x along right, y along up): drawing units have y down.
    std::vector<std::vector<ON_2dPoint>> out;
    for (const auto& c : curves) {
        if (!c) continue;
        std::vector<ON_2dPoint> pts;
        for (const ON_3dPoint& p : curvePoints(*c, 48)) pts.push_back(ON_2dPoint(p.x, -p.y));
        if (pts.size() >= 2) out.push_back(std::move(pts));
    }
    return out;
}

// Card 41C: a brep's back edges in the view (each edge whose faces all turn away from the eye: the corner behind a
// block), as drawing polylines in model units.
std::vector<std::vector<ON_2dPoint>> backEdges(const ON_Brep& b, const View& v)
{
    std::vector<std::vector<ON_2dPoint>> out;
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        if (e.m_ti.Count() < 1) continue;
        bool back = true;
        for (int k = 0; k < e.m_ti.Count() && back; ++k) {
            const ON_BrepTrim& t = b.m_T[e.m_ti[k]];
            if (t.m_li < 0 || t.m_li >= b.m_L.Count()) {
                back = false;
                break;
            }
            const int fi = b.m_L[t.m_li].m_fi;
            if (fi < 0 || fi >= b.m_F.Count()) {
                back = false;
                break;
            }
            const ON_BrepFace& f = b.m_F[fi];
            const ON_2dPoint uv = ON_2dPoint(t.PointAt(t.Domain().Mid()));
            ON_3dVector n = f.NormalAt(uv.x, uv.y);
            if (f.m_bRev) n = -n;
            back = n * v.forward > 1e-6;
        }
        if (!back) continue;
        std::vector<ON_2dPoint> pts;
        for (const ON_3dPoint& q : curvePoints(e, 32)) pts.push_back(v.at(q));
        if (pts.size() >= 2) out.push_back(std::move(pts));
    }
    return out;
}

double distanceToPolyline(const ON_2dPoint& p, const std::vector<ON_2dPoint>& l)
{
    double best = 1e300;
    for (size_t i = 0; i + 1 < l.size(); ++i) {
        const ON_2dVector d = l[i + 1] - l[i];
        const double L2 = d.x * d.x + d.y * d.y;
        double t = L2 > 0 ? ((p - l[i]) * d) / L2 : 0;
        t = std::clamp(t, 0.0, 1.0);
        best = std::min(best, (p - (l[i] + d * t)).Length());
    }
    return best;
}

// The point half way along a polyline.
ON_2dPoint midOf(const std::vector<ON_2dPoint>& l)
{
    double total = 0;
    for (size_t i = 0; i + 1 < l.size(); ++i) total += (l[i + 1] - l[i]).Length();
    double run = 0;
    for (size_t i = 0; i + 1 < l.size(); ++i) {
        const double s = (l[i + 1] - l[i]).Length();
        if (run + s >= total / 2 && s > 0) return l[i] + (l[i + 1] - l[i]) * ((total / 2 - run) / s);
        run += s;
    }
    return l.front();
}

// ---------------------------------------------------------------- items in model units, then placed

struct Raw {
    DiagramItem item;  // rings / center in model units (y down) until placed
};

struct MarkRaw {
    std::string role;
    std::vector<ON_2dPoint> pts;  // model units (y down)
    ON_3dPoint foot;              // person / tree / drop
    double height = 0;            // person / tree: model units
    bool visible = true;
    std::string text;             // label, sun icon, north arrow
    bool plan = false;            // figures seen from above
    ON_2dPoint north;             // north arrow: the drawing's direction of +y (unit, y down)
    double fade = 0;              // card 42B: drawn this much towards the paper (a section perspective's far figures)
    int source = -1;              // card 44G: the step's object it is drawn for
    bool ticks = false;           // card 44G: a dimension line ("dim"): a short slash at each end
};

struct TileRaw {
    std::vector<DiagramItem> items;  // model units
    std::vector<diagram_detail::HatchRaw> hatches;  // card 65D: drawn once the scale is known, after their face's fill
    double hatchNear = 0, hatchFar = 0;              // card 65D: the depth range of the hatched faces
    std::vector<MarkRaw> marks;
    ON_BoundingBox box;              // of what sets the scale
    std::vector<std::string> programs;
};

DiagramColor blend(const DiagramColor& base, const DiagramColor& over, double a)
{
    auto mix = [&](unsigned char x, unsigned char y) { return (unsigned char)std::lround(x * (1 - a) + y * a); };
    return DiagramColor{mix(base.r, over.r), mix(base.g, over.g), mix(base.b, over.b)};
}

DiagramItem polylineItem(const std::vector<ON_2dPoint>& pts, const DiagramLine& l, const std::string& layer, const std::string& role = {})
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Polyline;
    it.layer = layer;
    it.role = role;
    it.rings = {pts};
    it.stroke = true;
    it.strokeColor = l.color;
    it.strokeOpacity = l.opacity;
    it.width = l.width;
    it.dash = l.dash;
    it.round = l.round;
    return it;
}

const DiagramTint* tintFor(const DiagramStyle& st, const std::string& role)
{
    if (role.rfind("program:", 0) == 0) {
        auto it = st.programs.find(role.substr(8));
        return it != st.programs.end() ? &it->second : nullptr;
    }
    // Card 59D: "tint:#rrggbb" (a style's material on a mass, a coloured pixel cell): that colour over the tones.
    if (role.rfind("tint:#", 0) == 0 && role.size() == 12) {
        thread_local std::map<std::string, DiagramTint> made;
        auto [it, fresh] = made.try_emplace(role);
        if (fresh) {
            it->second.color = DiagramColor::parse(role.substr(5));
            it->second.top = 0.8, it->second.side = 0.72;
        }
        return &it->second;
    }
    auto it = st.roles.find(role);
    return it != st.roles.end() ? &it->second : nullptr;
}

// Section caps: where the plane cuts closed objects of the subject (and context), as loops in 3d (card 42B: shared by
// the section perspective).
struct SectionCaps {
    std::vector<std::vector<std::vector<ON_3dPoint>>> covers;  // per object: its loops (Make2D's covers)
    std::vector<std::vector<ON_3dPoint>> rings;                // every loop, kept at the ground below it
    std::vector<char> context;                                 // per ring: a context block's
    std::vector<std::string> role;
    std::vector<char> roof;                                    // card 46C: per ring: a roof's (roofLike)
};

// Card 46C: whether a closed mesh reads as a roof: most of what faces up slopes (or a dome), little stands upright, and it
// has an underside. A box, a slab, a house mass with tall walls are not.
bool roofLike(const DisplayMesh& m)
{
    double sloped = 0, flat = 0, upright = 0, under = 0;
    for (const auto& f : m.faces) {
        const int n = f[2] == f[3] ? 3 : 4;
        for (int k = 1; k + 1 < n; ++k) {
            const ON_3dPoint &a = m.vertices[size_t(f[0])], &b = m.vertices[size_t(f[k])], &c = m.vertices[size_t(f[k + 1])];
            const ON_3dVector cr = ON_CrossProduct(b - a, c - a);
            const double A = 0.5 * cr.Length();
            if (!(A > 0)) continue;
            const double nz = cr.z / (2 * A);
            if (nz >= 0.97) flat += A;
            else if (nz > 0.15) sloped += A;
            else if (nz > -0.15) upright += A;
            else under += A;
        }
    }
    const double outer = sloped + flat + upright;
    return outer > 0 && under > 0 && sloped >= 0.4 * outer && upright <= 0.35 * outer;
}

// A closed object's mesh with the points at one place made one (a SubD's mesh repeats them along creases), so a plane's
// cut through it chains into loops; false for an open polysurface or another kind. `deviation` times `size`.
bool weldedMeshOf(const ON_Geometry* g, double size, DisplayMesh& local, double deviation = 1e-3)
{
    local = DisplayMesh{};
    if (const auto* b = ON_Brep::Cast(g)) {
        if (!b->IsSolid()) return false;
        MeshSettings ms;
        ms.maxDeviation = deviation * size;
        ms.maxAngle = 6;
        // Card 75C: at most 64 cells a span, as Make2D's mesh of what hides lines (the ground cut below is to lie on
        // that mesh); 256 made a tall shell's two faces millions of points (most of Toyo Ito's tower tile).
        ms.maxPerSpan = 64;
        local = meshBrepShrunk(*b, ms);
    } else if (const auto* m = ON_Mesh::Cast(g)) {
        for (int i = 0; i < m->VertexCount(); ++i) local.vertices.push_back(ON_3dPoint(m->m_V[i]));
        for (int fi = 0; fi < m->FaceCount(); ++fi) {
            const ON_MeshFace& f = m->m_F[fi];
            local.faces.push_back({f.vi[0], f.vi[1], f.vi[2], f.vi[3]});
        }
    } else {
        return false;
    }
    const double q = 1e-6 * size;
    std::map<std::array<long long, 3>, int> at;
    std::vector<ON_3dPoint> pts;
    std::vector<int> remap(local.vertices.size());
    for (size_t i = 0; i < local.vertices.size(); ++i) {
        const ON_3dPoint& v = local.vertices[i];
        auto [it, fresh] = at.emplace(std::array<long long, 3>{std::llround(v.x / q), std::llround(v.y / q), std::llround(v.z / q)}, int(pts.size()));
        if (fresh) pts.push_back(v);
        remap[i] = it->second;
    }
    for (auto& f : local.faces)
        for (int& k : f) k = remap[size_t(k)];
    local.vertices = std::move(pts);
    return !local.faces.empty();
}

SectionCaps sectionCaps(const std::vector<Prepared>& objs, const std::function<std::string(const Prepared&)>& group, const View& view,
                        double ground, double size)
{
    SectionCaps out;
    {
        for (const Prepared& p : objs) {
            const std::string g = group(p);
            if (g != "subject" && g != "context") continue;
            DisplayMesh local;
            if (!weldedMeshOf(p.g.get(), size, local)) continue;
            const auto closed = sectionLoops(local, view.keep);
            const bool roof = g == "subject" && roofLike(local);
            if (closed.empty()) continue;
            out.covers.push_back(closed);
            for (const auto& l : closed) {
                std::vector<ON_3dPoint> ring;
                for (const ON_3dPoint& q : l) {
                    // Below the ground: kept at the ground (the cut stops there).
                    ON_3dPoint c = q;
                    if (std::find_if(view.keeps.begin(), view.keeps.end(), [&](const ON_PlaneEquation& e) { return e.z == -1; }) != view.keeps.end())
                        c.z = std::max(c.z, ground);
                    ring.push_back(c);
                }
                out.rings.push_back(std::move(ring));
                out.context.push_back(g == "context");
                out.role.push_back(p.role);
                out.roof.push_back(roof);
            }
        }
    }
    return out;
}

// Card 46C: a pitched roof cut in a section. 45A's roofs (and 45C's) are closed solids, so the cut filled the whole roof
// black. A ring of a roof (roofLike) with a flat underside, not too many corners and much taller than the roof's
// thickness is drawn as its shell instead: a band `t` thick inside every side but the underside
// (`bands`, convex pieces in the cut's plane), and the underside as a thin line (`ceiling`). False: not a roof's ring
// (a box, a slab, a dome, a wall), drawn filled as before.
bool roofShell(const std::vector<ON_3dPoint>& ring3, double t, std::vector<std::vector<ON_3dPoint>>& bands,
               std::vector<std::vector<ON_3dPoint>>& ceiling)
{
    if (!(t > 0) || ring3.size() < 3) return false;
    ON_3dVector n(0, 0, 0);  // Newell's normal of the cut
    for (size_t i = 0; i < ring3.size(); ++i) {
        const ON_3dPoint &a = ring3[i], &b = ring3[(i + 1) % ring3.size()];
        n.x += (a.y - b.y) * (a.z + b.z), n.y += (a.z - b.z) * (a.x + b.x), n.z += (a.x - b.x) * (a.y + b.y);
    }
    if (!n.Unitize() || std::abs(n.z) > 0.2) return false;  // not an upright cut
    ON_3dVector h = ON_CrossProduct(ON_3dVector::ZAxis, n);
    if (!h.Unitize()) return false;
    const ON_3dPoint o = ring3[0];
    std::vector<ON_2dPoint> q;
    for (const ON_3dPoint& p : ring3) {
        const ON_2dPoint x((p - o) * h, p.z - o.z);
        if (q.empty() || x.DistanceTo(q.back()) > 1e-6 * t) q.push_back(x);
    }
    if (q.size() > 1 && q.front().DistanceTo(q.back()) <= 1e-6 * t) q.pop_back();
    // Corners only (points along a straight side dropped).
    for (bool again = true; again && q.size() > 3;) {
        again = false;
        for (size_t i = 0; i < q.size() && q.size() > 3; ++i) {
            const ON_2dPoint &a = q[(i + q.size() - 1) % q.size()], &b = q[i], &c = q[(i + 1) % q.size()];
            ON_2dVector u = b - a, v = c - b;
            if (!u.Unitize() || !v.Unitize() || std::abs(u.x * v.y - u.y * v.x) < 0.01) {
                q.erase(q.begin() + std::ptrdiff_t(i));
                again = true;
                break;
            }
        }
    }
    const size_t N = q.size();
    if (N < 3 || N > 96) return false;
    double area2 = 0;
    for (size_t i = 0; i < N; ++i) area2 += q[i].x * q[(i + 1) % N].y - q[(i + 1) % N].x * q[i].y;
    if (area2 < 0) std::reverse(q.begin(), q.end());  // anticlockwise: the inside on the left of each side
    double lo = q[0].y, hi = q[0].y, left = q[0].x, right = q[0].x;
    for (const auto& p : q) lo = std::min(lo, p.y), hi = std::max(hi, p.y), left = std::min(left, p.x), right = std::max(right, p.x);
    if (hi - lo < 2.5 * t) return false;  // thin already: a slab, a roof's edge
    std::vector<ON_2dVector> in(N);
    std::vector<char> under(N);
    double bottom = 0, outer = 0, sloped = 0, upright = 0;
    const double s8 = std::sin(8 * ON_PI / 180), s82 = std::sin(82 * ON_PI / 180);
    for (size_t i = 0; i < N; ++i) {
        ON_2dVector d = q[(i + 1) % N] - q[i];
        const double L = d.Length();
        if (L <= 0) return false;
        d = d / L;
        in[i] = ON_2dVector(-d.y, d.x);
        under[i] = in[i].y > 0.7;  // the inside above it: an underside
        if (under[i]) {
            bottom += L;
            continue;
        }
        outer += L;
        const double rise = std::abs(d.y);
        if (rise > s8 && rise < s82) sloped += L;
        if (rise >= s82) upright += L;
    }
    // (Whether the object is a roof is roofLike's; a ring along a gable roof's ridge has no sloped side but is a shell too.)
    (void)sloped, (void)upright, (void)outer;
    if (bottom < 0.4 * (right - left)) return false;

    // The band: each outer side moved in by t, mitred where two outer sides meet, square where an outer side meets the
    // underside; each side's quad clipped to the ring (triangulated) so a band never pokes out past a thin eave.
    auto offsetAt = [&](size_t i, bool start) {  // side i's moved end (start: at q[i], else at q[i + 1])
        const size_t v = start ? i : (i + 1) % N;
        const size_t other = start ? (i + N - 1) % N : (i + 1) % N;
        if (under[other]) return q[v] + in[i] * t;
        const ON_2dVector m = in[i] + in[other];
        const double k = 1 + in[i] * in[other];
        if (k < 0.15) return q[v] + in[i] * t;  // a very sharp corner: square
        return q[v] + m * (t / k);
    };
    // Ear clipping (few corners).
    std::vector<std::array<ON_2dPoint, 3>> tris;
    {
        std::vector<size_t> idx(N);
        for (size_t i = 0; i < N; ++i) idx[i] = i;
        auto cross = [](const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); };
        int guard = 0;
        while (idx.size() > 3 && guard++ < 1000) {
            bool cut = false;
            for (size_t k = 0; k < idx.size(); ++k) {
                const ON_2dPoint &a = q[idx[(k + idx.size() - 1) % idx.size()]], &b = q[idx[k]], &c = q[idx[(k + 1) % idx.size()]];
                if (cross(a, b, c) <= 0) continue;
                bool empty = true;
                for (size_t j : idx) {
                    const ON_2dPoint& p = q[j];
                    if (&p == &a || &p == &b || &p == &c) continue;
                    if (cross(a, b, p) > 0 && cross(b, c, p) > 0 && cross(c, a, p) > 0) {
                        empty = false;
                        break;
                    }
                }
                if (!empty) continue;
                tris.push_back({a, b, c});
                idx.erase(idx.begin() + std::ptrdiff_t(k));
                cut = true;
                break;
            }
            if (!cut) return false;
        }
        if (idx.size() == 3) tris.push_back({q[idx[0]], q[idx[1]], q[idx[2]]});
    }
    auto to3 = [&](const ON_2dPoint& x) { return o + h * x.x + ON_3dVector::ZAxis * x.y; };
    bands.clear(), ceiling.clear();
    for (size_t i = 0; i < N; ++i) {
        if (under[i]) {
            ceiling.push_back({to3(q[i]), to3(q[(i + 1) % N])});
            continue;
        }
        const std::vector<ON_2dPoint> quad = {q[i], q[(i + 1) % N], offsetAt(i, false), offsetAt(i, true)};
        for (const auto& tr : tris) {
            const auto piece = clipToTriangle(quad, tr.data());
            if (piece.size() < 3 || polyArea(piece) < 1e-9 * t * t) continue;
            std::vector<ON_3dPoint> p3;
            for (const ON_2dPoint& x : piece) p3.push_back(to3(x));
            bands.push_back(std::move(p3));
        }
    }
    return !bands.empty();
}

// One step drawn in model units.
TileRaw drawStep(const DiagramStep& step, const View& view, const DiagramStyle& st, double tol, double ground, double mpu,
                 std::vector<std::string>& notes, bool hiddenFiguresOnTop, bool groundPlate = false, bool materialsOn = false)
{
    TileRaw out;
    std::vector<Prepared> objs;
    ON_BoundingBox all;
    for (size_t oi = 0; oi < step.objects.size(); ++oi) {
        const DiagramObject& o = step.objects[oi];
        if (o.role == "hidden" || ON_ClippingPlaneSurface::Cast(o.geometry.get())) continue;  // a clipping plane is the cut
        auto g = drawable(o.geometry);
        if (!g) {
            const std::string note = "objects of a kind the diagram does not draw (text, dimensions ...) were left out";
            if (std::find(notes.begin(), notes.end(), note) == notes.end()) notes.push_back(note);
            continue;
        }
        Prepared p;
        p.g = g;
        p.role = o.role;
        p.outline = o.outline;
        p.text = o.text;
        p.material = o.material;
        p.flat = isFlatSheet(*g);
        p.src = int(oi);
        g->GetBoundingBox(all, true);
        objs.push_back(std::move(p));
    }
    if (!all.IsValid()) return out;
    const double size = std::max(all.Diagonal().Length(), 1e-6);

    auto group = [&](const Prepared& p) -> std::string {
        if (p.role == "context") return "context";
        if (p.role == "previous") return "previous";
        if (p.role == "removed") return "removed";
        if (isMark(p.role)) return "mark";
        return "subject";
    };

    // ---- fills
    auto piecesOf = [&](const std::string& grp, Scene& sc) {
        for (size_t i = 0; i < objs.size(); ++i) {
            const Prepared& p = objs[i];
            if (group(p) != grp) continue;
            const size_t first = sc.pieces.size();
            if (const auto* b = ON_Brep::Cast(p.g.get())) {
                for (const Mesh3& m : meshesOfBrep(*b, size)) {
                    const size_t from = sc.pieces.size();
                    addPieces(sc, m, int(i), grp, st.topMinZ, size);
                    // Card 65D: a planar face keeps its plane, for its material's hatching.
                    if (p.material.empty() || sc.pieces.size() == from || m.t.empty() || m.v.size() < 3) continue;
                    bool flatFace = true;
                    const ON_3dVector n0 = m.n.front();
                    for (const ON_3dVector& n : m.n)
                        if (n * n0 < 0.9999) flatFace = false;
                    for (const ON_3dPoint& q : m.v)
                        if (std::fabs((q - m.v.front()) * n0) > 1e-4 * size) flatFace = false;
                    if (!flatFace) continue;
                    for (size_t k = from; k < sc.pieces.size(); ++k) {
                        Piece& pc = sc.pieces[k];
                        pc.planar = true, pc.origin = m.v.front(), pc.normal = n0, pc.corners = m.v;
                    }
                }
            } else if (const auto* m = ON_Mesh::Cast(p.g.get())) {
                addPieces(sc, meshOfMesh(*m), int(i), grp, st.topMinZ, size);
            }
            if (p.flat && tintFor(st, p.role))
                for (size_t k = first; k < sc.pieces.size(); ++k) sc.pieces[k].priority = 1;
        }
    };
    auto toneColor = [&](int tone) {
        return tone == Top ? st.color("top") : tone == Light ? st.color("side_light") : st.color("side_dark");
    };
    // Card 65D: the depth range of the subject's faces (the furthest hatching fades).
    double hatchNear = 1e300, hatchFar = -1e300;
    auto fillItems = [&](Scene& sc, const std::string& layer, std::function<void(const Piece&, DiagramItem&)> paint) {
        if (materialsOn)
            for (const Piece& p : sc.pieces)
                if (p.planar && p.group == "subject") hatchNear = std::min(hatchNear, p.depth), hatchFar = std::max(hatchFar, p.depth);
        for (int pi : pieceOrder(sc)) {
            const Piece& p = sc.pieces[size_t(pi)];
            if (p.rings.empty()) continue;
            DiagramItem it;
            it.kind = DiagramItem::Kind::Polygon;
            it.layer = layer;
            it.role = objs[size_t(p.source)].role;
            it.source = objs[size_t(p.source)].src;
            it.rings = p.rings;
            it.fill = true;
            it.fillColor = toneColor(p.tone);
            paint(p, it);
            out.items.push_back(std::move(it));
            // Card 65D: the face's material, hatched in its own plane once the scale is known (right after its fill, so
            // what lies in front covers it as it covers the fill).
            if (materialsOn && p.planar && p.group == "subject") {
                const Prepared& o = objs[size_t(p.source)];
                const DiagramMaterialMatch mm = diagramMaterialOf(st, o.material);
                if (!mm.pattern) continue;
                diagram_detail::HatchRaw h;
                h.after = out.items.size() - 1;
                h.pattern = mm.pattern;
                h.variant = mm.variant;
                h.rings = p.rings;
                h.source = o.src;
                h.metre = 1 / std::max(mpu, 1e-12);
                ON_3dVector n = p.normal;
                if (n * view.forward > 0) n = -n;  // towards the eye
                // u level along the face (a nearly level face: x laid into its plane), v up it (or up the slope).
                ON_3dVector u = std::fabs(n.z) < 0.95 ? ON_CrossProduct(ON_3dVector::ZAxis, n) : ON_3dVector::XAxis - n * n.x;
                u.Unitize();
                ON_3dVector v = ON_CrossProduct(n, u);
                v.Unitize();
                h.wall = std::fabs(n.z) < 0.2;
                h.nz = n.z;
                const double c = ON_3dVector(p.origin) * n;
                const ON_2dPoint q0 = view.at(ON_3dPoint(0, 0, 0) + n * c), qu = view.at(ON_3dPoint(0, 0, 0) + n * c + u),
                                 qv = view.at(ON_3dPoint(0, 0, 0) + n * c + v);
                h.q0 = q0, h.pu = qu - q0, h.pv = qv - q0;
                h.a0 = h.b0 = 1e300, h.a1 = h.b1 = -1e300;
                for (const ON_3dPoint& q : p.corners) {
                    const double a = ON_3dVector(q) * u, b = ON_3dVector(q) * v;
                    h.a0 = std::min(h.a0, a), h.a1 = std::max(h.a1, a), h.b0 = std::min(h.b0, b), h.b1 = std::max(h.b1, b);
                }
                h.depth = p.depth;
                out.hatches.push_back(std::move(h));
            }
        }
    };
    // Make2D's lines for some of the objects.
    // `hideBy`: other objects that hide these lines without drawing their own (the user, 2026-11-27: a context block in
    // front of the subject hides it, and the subject hides the context behind it).
    // Card 59D2: `from` (when given) gets, per object handed to Make2D, the prepared object it is; any of them asking for
    // weighted lines turns Make2D's line kinds on.
    // Card 61E: `extra`, more lines drawn with these objects' (hidden by them as theirs are), each with the object it
    // belongs to (the ground's cut round a sunk mass).
    using Extra = std::vector<std::pair<std::shared_ptr<const ON_Geometry>, const Prepared*>>;
    auto lines = [&](const std::function<bool(const Prepared&)> which, bool hidden, const std::vector<std::vector<std::vector<ON_3dPoint>>>& covers,
                     const std::function<bool(const Prepared&)>& hideBy = nullptr, std::vector<const Prepared*>* from = nullptr,
                     const Extra* extra = nullptr) {
        std::vector<std::shared_ptr<const ON_Geometry>> geo;
        bool weighted = false;
        for (const Prepared& p : objs)
            if (which(p) && (ON_Brep::Cast(p.g.get()) || ON_Mesh::Cast(p.g.get()))) {
                geo.push_back(p.g);
                if (from) from->push_back(&p);
                weighted = weighted || p.outline == "weighted" || p.outline == "weighted-fine";
            }
        if (extra)
            for (const auto& [g, owner] : *extra) {
                geo.push_back(g);
                if (from) from->push_back(owner);
            }
        Make2DResult r;
        if (geo.empty()) return r;
        Make2DOptions o;
        o.kinds = from && weighted;
        if (hideBy)
            for (const Prepared& p : objs)
                if (!which(p) && hideBy(p) && !p.flat && (ON_Brep::Cast(p.g.get()) || ON_Mesh::Cast(p.g.get()))) o.occluders.push_back(p.g);
        o.hidden = hidden;
        o.tangents = false;
        o.meshOutlines = true;
        o.keep = view.keeps;
        o.covers = covers;
        return make2D(geo, view.make2d(), o, tol);
    };

    // Section caps: where the plane cuts closed objects of the subject (and context), filled and outlined heavy.
    std::vector<std::vector<std::vector<ON_3dPoint>>> covers;
    std::vector<std::vector<ON_2dPoint>> capRings;
    std::vector<char> capContext;  // per cap ring: a context block's (drawn faint)
    std::vector<std::string> capRole;
    if (view.section) {
        SectionCaps caps = sectionCaps(objs, group, view, ground, size);
        covers = std::move(caps.covers);
        for (auto& r : caps.rings) {
            std::vector<ON_2dPoint> ring;
            for (const ON_3dPoint& q : r) ring.push_back(view.at(q));
            capRings.push_back(std::move(ring));
        }
        capContext = std::move(caps.context);
        capRole = std::move(caps.role);
    }

    // Context: white blocks, faint lines. Its fills are ordered with the subject's by depth further down (a context block
    // in front of the subject covers it); its lines are what neither the subject nor other context hides.
    std::vector<DiagramItem> contextLines;
    {
        auto isSubjectMass = [&](const Prepared& p) { return group(p) == "subject"; };
        const Make2DResult r = lines([&](const Prepared& p) { return group(p) == "context"; }, false, covers, isSubjectMass);
        // Faint as the layer's opacity, as a solid lighter colour (lines meeting at a corner do not darken there).
        DiagramLine l = st.line("context");
        l.color = blend(st.color("paper"), l.color, l.opacity * st.contextOpacity);
        l.opacity = 1;
        for (auto& pts : curvesTo2d(r.visible)) contextLines.push_back(polylineItem(pts, l, "context", "context"));
    }
    // Card 44G: the site step (a lot and no mass of the subject yet): the lot is this step's object: pale red inside red
    // dashes, its front side dimensioned, a north arrow when the step has none (the grammar's 01 SITE).
    bool siteStep = false, hasNorth = false;
    {
        bool lot = false, mass = false;
        for (const Prepared& p : objs) {
            lot = lot || (p.role == "lot" && ON_Curve::Cast(p.g.get()) && ON_Curve::Cast(p.g.get())->IsClosed());
            hasNorth = hasNorth || p.role == "north";
            if (group(p) == "subject" && !p.flat && (ON_Brep::Cast(p.g.get()) || ON_Mesh::Cast(p.g.get()))) mass = true;
        }
        siteStep = lot && !mass && !view.section;
    }
    std::vector<MarkRaw> siteMarks;
    // Card 46C (44G's fresh agent: dg_11, dg_13's masses floated): masses standing on nothing (no lot, no context, no
    // sheet or terrain on the ground) get a faint plate under them, drawn first.
    if (groundPlate && st.groundPlate > 0 && !view.section && std::abs(view.forward.z) < 0.98) {
        bool onSomething = false, mass = false;
        ON_BoundingBox mb;
        std::vector<ON_2dPoint> plan;  // the masses' points in plan (a turned block gets a plate turned with it)
        const double eps = 1e-3 * size;
        for (const Prepared& p : objs) {
            if (p.role == "lot" || p.role == "context" || isContour(p.role)) onSomething = true;
            const std::string g = group(p);
            if (g != "subject" && g != "previous" && g != "removed") continue;
            if (!ON_Brep::Cast(p.g.get()) && !ON_Mesh::Cast(p.g.get())) continue;
            ON_BoundingBox b;
            // Tight: a solid from OCCT keeps its faces' surfaces larger than the faces (its box reaches below the ground).
            if (const auto* br = ON_Brep::Cast(p.g.get()))
                for (int ei = 0; ei < br->m_E.Count(); ++ei) {
                    const ON_Interval d = br->m_E[ei].Domain();
                    for (int k = 0; k <= 8; ++k) b.Set(br->m_E[ei].PointAt(d.ParameterAt(k / 8.0)), true);
                }
            if (!b.IsValid()) p.g->GetBoundingBox(b, false);
            if (!b.IsValid()) continue;
            if (p.flat && b.m_max.z <= ground + eps) onSomething = true;  // a sheet on the ground: a lot, a lawn, paving
            if (g == "subject" && b.m_min.z < ground - eps) onSomething = true;  // a terrain, a basement: in the ground (not a ghost)
            if (!p.flat) mass = true;
            mb.Union(b);
            if (const auto* br = ON_Brep::Cast(p.g.get()))
                for (int vi = 0; vi < br->m_V.Count(); ++vi) plan.emplace_back(br->m_V[vi].point.x, br->m_V[vi].point.y);
            else if (const auto* me = ON_Mesh::Cast(p.g.get()))
                for (int vi = 0; vi < me->VertexCount(); ++vi) plan.emplace_back(me->m_V[vi].x, me->m_V[vi].y);
        }
        if (mass && !onSomething && mb.IsValid() && mb.m_min.z <= ground + 0.02 * size) {
            // The smallest rectangle round the masses' plan (along one of their hull's sides), grown by the margin.
            ON_2dVector axis(1, 0);
            {
                std::sort(plan.begin(), plan.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
                std::vector<ON_2dPoint> hull;
                auto turn = [](const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
                for (int pass = 0; pass < 2; ++pass) {
                    const size_t start = hull.size();
                    for (size_t i = 0; i < plan.size(); ++i) {
                        const ON_2dPoint& q = pass ? plan[plan.size() - 1 - i] : plan[i];
                        while (hull.size() >= start + 2 && turn(hull[hull.size() - 2], hull.back(), q) <= 0) hull.pop_back();
                        hull.push_back(q);
                    }
                    hull.pop_back();
                }
                double best = 1e300;
                for (size_t i = 0; i + 1 < hull.size() + 1 && hull.size() >= 3; ++i) {
                    ON_2dVector d = hull[(i + 1) % hull.size()] - hull[i];
                    if (!d.Unitize()) continue;
                    double a0 = 1e300, a1 = -1e300, b0 = 1e300, b1 = -1e300;
                    for (const ON_2dPoint& q : hull) {
                        const double u = q.x * d.x + q.y * d.y, v = -q.x * d.y + q.y * d.x;
                        a0 = std::min(a0, u), a1 = std::max(a1, u), b0 = std::min(b0, v), b1 = std::max(b1, v);
                    }
                    if ((a1 - a0) * (b1 - b0) < best * (1 - 1e-9)) best = (a1 - a0) * (b1 - b0), axis = d;
                }
            }
            const ON_2dVector side(-axis.y, axis.x);
            double a0 = 1e300, a1 = -1e300, b0 = 1e300, b1 = -1e300;
            for (const ON_2dPoint& q : plan) {
                const double u = q.x * axis.x + q.y * axis.y, v = q.x * side.x + q.y * side.y;
                a0 = std::min(a0, u), a1 = std::max(a1, u), b0 = std::min(b0, v), b1 = std::max(b1, v);
            }
            if (plan.empty()) a0 = mb.m_min.x, a1 = mb.m_max.x, b0 = mb.m_min.y, b1 = mb.m_max.y;
            const double m = st.groundPlateMargin * std::max(a1 - a0, b1 - b0);
            std::vector<ON_2dPoint> ring;
            for (const auto& [u, v] : {std::pair<double, double>{a0 - m, b0 - m}, {a1 + m, b0 - m}, {a1 + m, b1 + m}, {a0 - m, b1 + m}}) {
                const ON_2dPoint q = ON_2dPoint(0, 0) + axis * u + side * v;
                ring.push_back(view.at(ON_3dPoint(q.x, q.y, ground)));
            }
            DiagramItem f;
            f.kind = DiagramItem::Kind::Polygon;
            f.layer = "ground";
            f.role = "ground";
            f.rings = {ring};
            f.fill = true;
            f.fillColor = blend(st.color("paper"), st.color("ink"), st.groundPlate);
            const DiagramLine l = st.line("ground_plate");
            f.stroke = true;
            f.strokeColor = blend(st.color("paper"), l.color, l.opacity);
            f.width = l.width;
            f.round = true;
            out.items.push_back(f);
        }
    }
    // Lot lines lie on the ground, under the subject.
    for (const Prepared& p : objs)
        if (p.role == "lot")
            if (const auto* c = ON_Curve::Cast(p.g.get())) {
                std::vector<ON_2dPoint> pts;
                for (const ON_3dPoint& q : curvePoints(*c)) pts.push_back(view.at(q));
                if (!(siteStep && c->IsClosed())) {
                    out.items.push_back(polylineItem(pts, st.line("lot"), "mark", "lot"));
                    out.items.back().source = p.src;
                    continue;
                }
                DiagramItem f;
                f.kind = DiagramItem::Kind::Polygon;
                f.layer = "mark";
                f.role = "lot";
                f.source = p.src;
                f.rings = {pts};
                f.fill = true;
                f.fillColor = st.color("op");
                f.fillOpacity = st.siteLotFill;
                out.items.push_back(f);
                out.items.push_back(polylineItem(pts, st.line("cut"), "mark", "lot"));
                out.items.back().source = p.src;
                // The front side measured: the longest side facing the eye, a dimension line just outside it.
                const std::vector<ON_3dPoint> q3 = curvePoints(*c);
                ON_BoundingBox lb;
                for (const ON_3dPoint& q : q3) lb.Set(q, true);
                const ON_3dPoint mid = lb.Center();
                const double span = std::max(lb.m_max.x - lb.m_min.x, lb.m_max.y - lb.m_min.y);
                ON_3dVector eyeH(-view.forward.x, -view.forward.y, 0);
                const bool plan = !eyeH.Unitize();
                int best = -1;
                double bestScore = 0;
                for (size_t k = 0; k + 1 < q3.size(); ++k) {
                    ON_3dVector e = q3[k + 1] - q3[k];
                    e.z = 0;
                    const double L = e.Length();
                    if (L < 0.05 * span) continue;
                    ON_3dVector n(e.y, -e.x, 0);
                    n.Unitize();
                    if (n * (ON_3dVector(0.5 * (q3[k] + q3[k + 1])) - ON_3dVector(mid)) < 0) n = -n;
                    const double facing = plan ? -n.y : n * eyeH;  // a plan: the bottom side
                    if (facing < 0.2) continue;
                    const double score = L * (0.5 + facing);
                    if (score > bestScore) bestScore = score, best = int(k);
                }
                if (st.siteDimension && best >= 0) {
                    const ON_3dPoint A = q3[size_t(best)], B = q3[size_t(best) + 1];
                    ON_3dVector e = B - A;
                    e.z = 0;
                    ON_3dVector n(e.y, -e.x, 0);
                    n.Unitize();
                    if (n * (ON_3dVector(0.5 * (A + B)) - ON_3dVector(mid)) < 0) n = -n;
                    const double off = 0.12 * span;
                    MarkRaw d;
                    d.role = "dim";
                    d.source = p.src;
                    d.ticks = true;
                    d.pts = {view.at(A + n * off), view.at(B + n * off)};
                    siteMarks.push_back(d);
                    for (const ON_3dPoint& end : {A, B}) {  // extension lines from the lot out past the dimension line
                        MarkRaw x;
                        x.role = "dim";
                        x.source = p.src;
                        x.pts = {view.at(end + n * (0.25 * off)), view.at(end + n * (1.25 * off))};
                        siteMarks.push_back(x);
                    }
                    const double metres = A.DistanceTo(B) * mpu;
                    char t[32];
                    std::snprintf(t, sizeof t, metres >= 10 ? "%.0f m" : "%.1f m", metres);
                    MarkRaw lab;
                    lab.role = "label";
                    lab.source = p.src;
                    lab.text = t;
                    lab.pts = {view.at(0.5 * (A + B) + n * (1.75 * off))};
                    siteMarks.push_back(lab);
                }
                if (st.siteNorth && !hasNorth) {
                    // A north arrow off the lot's far corner (north-west: the top of the default axonometric).
                    MarkRaw nm;
                    nm.role = "north";
                    nm.source = p.src;
                    nm.foot = ON_3dPoint(lb.m_min.x - 0.12 * span, lb.m_max.y + 0.12 * span, lb.m_min.z);
                    nm.pts = {view.at(nm.foot)};
                    const ON_2dPoint a0 = view.at(nm.foot), b0 = view.at(nm.foot + ON_3dVector(0, 1, 0));
                    ON_2dVector d0 = b0 - a0;
                    nm.north = d0.Length() > 1e-12 ? ON_2dPoint(d0.x / d0.Length(), d0.y / d0.Length()) : ON_2dPoint(0, -1);
                    hasNorth = true;
                    siteMarks.push_back(nm);
                }
            }
    // The subject: tones, tinted by role; flat tints without outline unless asked. Drawn in one depth order with the
    // context's blocks, so whichever is in front covers the other.
    Scene subject;
    subject.view = view;
    piecesOf("subject", subject);
    Scene both;
    both.view = view;
    piecesOf("context", both);
    piecesOf("subject", both);
    const DiagramColor contextFill = st.color(st.contextFill);
    fillItems(both, "fill", [&](const Piece& p, DiagramItem& it) {
        if (p.group == "context") {
            it.layer = "context";
            it.fillColor = contextFill;
            return;
        }
        const Prepared& o = objs[size_t(p.source)];
        if (const DiagramTint* t = tintFor(st, o.role)) {
            const double a = p.tone == Top ? t->top : t->side;
            it.fillColor = blend(it.fillColor, t->color, a);
            it.layer = o.flat ? "overlay" : "fill";
        }
        // Thin same-colour edges close the hairline gaps between neighbouring pieces.
        it.stroke = true;
        it.strokeColor = it.fillColor;
        it.width = 0.35;  // model-independent: scaled to drawing units later as a fixed width
    });
    out.hatchNear = hatchNear, out.hatchFar = hatchFar;  // card 65D
    for (auto& it : contextLines) out.items.push_back(std::move(it));
    // Card 42B (42C's finding): the legend lists only what is in sight: an object counts when one of its triangles'
    // middles is not behind another piece.
    auto inSight = [&](size_t source) {
        std::vector<const Tri*> own;
        for (const Tri& t : subject.tris)
            if (t.piece >= 0 && subject.pieces[size_t(t.piece)].source == int(source)) own.push_back(&t);
        const size_t stride = std::max<size_t>(1, own.size() / 60);  // some 60 triangles spread over the object
        for (size_t oi = 0; oi < own.size(); oi += stride) {
            const Tri& t = *own[oi];
            // A few points of the triangle (a large flat triangle may be half hidden).
            static const double bary[7][3] = {{1 / 3., 1 / 3., 1 / 3.}, {0.8, 0.1, 0.1}, {0.1, 0.8, 0.1}, {0.1, 0.1, 0.8},
                                              {0.1, 0.45, 0.45}, {0.45, 0.1, 0.45}, {0.45, 0.45, 0.1}};
            for (const auto& w : bary) {
            const ON_2dPoint c(w[0] * t.p[0].x + w[1] * t.p[1].x + w[2] * t.p[2].x, w[0] * t.p[0].y + w[1] * t.p[1].y + w[2] * t.p[2].y);
            const double d = depthAt(t, c);
            bool covered = false;
            for (const Tri& o : subject.tris) {
                if (&o == &t || c.x < o.lo.x || c.x > o.hi.x || c.y < o.lo.y || c.y > o.hi.y) continue;
                if (o.piece >= 0 && subject.pieces[size_t(o.piece)].source == int(source)) continue;
                const ON_2dPoint tri[3] = {o.p[0], o.p[1], o.p[2]};
                const auto in = clipToTriangle({c + ON_2dVector(-1e-9, -1e-9), c + ON_2dVector(1e-9, -1e-9), c + ON_2dVector(0, 1e-9)}, tri);
                if (in.size() >= 3 && depthAt(o, c) < d - 1e-4 * size) {
                    covered = true;
                    break;
                }
            }
            if (!covered) return true;
            }
        }
        return false;
    };
    for (size_t i = 0; i < objs.size(); ++i) {
        const Prepared& p = objs[i];
        if (group(p) != "subject") continue;
        const std::string role = p.role;
        if (!role.empty() && role != "operated" && role.rfind("program:", 0) != 0 && role != "sun" && role != "landscape" && role != "water") continue;
        if (role.rfind("program:", 0) == 0 && inSight(i)) {
            const std::string key = role.substr(8);
            if (std::find(out.programs.begin(), out.programs.end(), key) == out.programs.end()) out.programs.push_back(key);
        }
    }
    for (size_t i = 0; i < objs.size(); ++i)
        if (group(objs[i]) == "subject" && objs[i].role == "landscape" && inSight(i) &&
            std::find(out.programs.begin(), out.programs.end(), "landscape") == out.programs.end())
            out.programs.push_back("landscape");
    // Section caps: on top of the fills.
    for (size_t ci = 0; ci < capRings.size(); ++ci) {
        DiagramItem it;
        it.kind = DiagramItem::Kind::Polygon;
        it.layer = capContext[ci] ? "context" : "section";
        it.role = capContext[ci] ? "context" : "";
        it.rings = {capRings[ci]};
        it.fill = true;
        it.fillColor = st.color("top");
        it.role = capRole[ci];
        if (const DiagramTint* t = capContext[ci] ? nullptr : tintFor(st, capRole[ci])) it.fillColor = blend(it.fillColor, t->color, t->side);
        DiagramLine l = st.line(capContext[ci] ? "context" : "section");
        if (capContext[ci]) l.color = blend(st.color("paper"), l.color, l.opacity * st.contextOpacity);
        it.stroke = true;
        it.strokeColor = l.color;
        it.width = l.width;
        it.round = true;
        out.items.push_back(std::move(it));
    }
    // Subject lines: visible black, hidden grey dashes. Flat tints have none (unless their outline is asked for).
    {
        auto drawsLines = [&](const Prepared& p) {
            if (group(p) != "subject") return false;
            if (p.flat && tintFor(st, p.role)) return p.outline == "solid";
            return p.outline != "none";
        };
        // Card 61E (the user, 2026-12-01: "the lower outline lines next to the pale ground shadow are not drawn"): a mass
        // reaching below the ground is cut there (clipBelowGround keeps what stands above it), and nothing drew the cut,
        // so a form grown about its middle, a terrain or a sunk block lost its foot. Where the ground cuts a closed mass
        // is part of its outline: those loops drawn with its lines, hidden by it as its edges are.
        Extra groundCuts;
        const bool clipsGround = !view.section && std::any_of(view.keeps.begin(), view.keeps.end(), [](const ON_PlaneEquation& e) {
            return e.x == 0 && e.y == 0 && e.z == -1;
        });
        if (clipsGround)
            for (const Prepared& p : objs) {
                if (!drawsLines(p) || p.flat) continue;
                // Tight heights: an OCCT solid keeps faces' surfaces larger than the faces (its box reaches further).
                double z0 = 1e300, z1 = -1e300;
                if (const auto* b = ON_Brep::Cast(p.g.get())) {
                    for (int ei = 0; ei < b->m_E.Count(); ++ei) {
                        const ON_Interval d = b->m_E[ei].Domain();
                        for (int k = 0; k <= 8; ++k) {
                            const double z = b->m_E[ei].PointAt(d.ParameterAt(k / 8.0)).z;
                            z0 = std::min(z0, z), z1 = std::max(z1, z);
                        }
                    }
                } else if (const auto* m = ON_Mesh::Cast(p.g.get())) {
                    for (int vi = 0; vi < m->VertexCount(); ++vi) z0 = std::min(z0, double(m->m_V[vi].z)), z1 = std::max(z1, double(m->m_V[vi].z));
                }
                const double eps = 1e-4 * size;
                if (!(z0 < ground - eps && z1 > ground + eps)) continue;
                DisplayMesh m;
                // As fine as Make2D's own mesh of what hides lines, so the loop lies on the surface it hides them with.
                if (!weldedMeshOf(p.g.get(), size, m, 1.5e-4)) continue;
                for (const auto& loop : sectionLoops(m, ON_PlaneEquation(0, 0, 1, -ground))) {
                    if (loop.size() < 3) continue;
                    ON_Polyline pl;
                    for (const ON_3dPoint& q : loop) pl.Append(ON_3dPoint(q.x, q.y, ground));
                    if (pl[0].DistanceTo(pl[pl.Count() - 1]) > 1e-9 * size) pl.Append(pl[0]);
                    groundCuts.push_back({std::make_shared<ON_PolylineCurve>(pl), &p});
                }
            }
        std::vector<const Prepared*> from;
        const Make2DResult r = lines(drawsLines, true, covers, [&](const Prepared& p) { return group(p) == "context"; }, &from,
                                     groundCuts.empty() ? nullptr : &groundCuts);
        // Card 41C: the style says which hidden edges: all, none, or only the back ones (the grammar's corner behind).
        std::vector<std::vector<ON_2dPoint>> back;
        if (st.hiddenEdges == "back")
            for (const Prepared& p : objs)
                if (drawsLines(p))
                    if (const auto* b = ON_Brep::Cast(p.g.get()))
                        for (auto& l : backEdges(*b, view)) back.push_back(std::move(l));
        const double near = 2e-3 * size;
        for (auto& pts : curvesTo2d(r.hidden)) {
            if (st.hiddenEdges == "none") break;
            if (st.hiddenEdges == "back") {
                const ON_2dPoint m = midOf(pts);
                if (std::none_of(back.begin(), back.end(), [&](const std::vector<ON_2dPoint>& l) { return distanceToPolyline(m, l) < near; })) continue;
            }
            out.items.push_back(polylineItem(pts, st.line("hidden"), "hidden"));
        }
        if (r.visibleKind.size() != r.visible.size()) {
            for (auto& pts : curvesTo2d(r.visible)) out.items.push_back(polylineItem(pts, st.line("outline"), "line"));
        } else {
            // Card 59D2 (the user, 2026-11-28: "lines and faces aren't clean"): an object asking for weighted lines (a
            // curved style's mass) draws its outer silhouette at the outline's weight, its folds, edges and inner
            // outlines lighter, its soft seams and curves faint (a soft mesh seam not at all); others draw as before.
            const DiagramLine heavy = st.line("outline");
            DiagramLine medium = heavy, light = heavy;
            medium.width = 0.55 * heavy.width;
            light.width = 0.3 * heavy.width;
            light.color = blend(st.color("paper"), heavy.color, 0.55);
            for (size_t i = 0; i < r.visible.size(); ++i) {
                const int s = r.visibleSource[i];
                const Prepared* p = s >= 0 && size_t(s) < from.size() ? from[size_t(s)] : nullptr;
                const Make2DLine k = r.visibleKind[i];
                // "weighted-fine" (a building on a curved form: storeys of slab and wall edges): its edges faint too.
                const bool fine = p && p->outline == "weighted-fine";
                const bool w = p && (p->outline == "weighted" || fine);
                if (!w && k == Make2DLine::MeshSoft) continue;  // not drawn without kinds
                // A weighted object's soft seams (a SubD's patch edges, faces meeting almost smoothly) are not drawn at
                // all inside it (the coordinator, 2026-11-28: no cage lines over a smooth mass); on its outline they are.
                if (w && !r.visibleOuter[i] && (k == Make2DLine::SoftEdge || k == Make2DLine::MeshSoft)) continue;
                std::vector<ON_2dPoint> pts;
                for (const ON_3dPoint& q : curvePoints(*r.visible[i], 48)) pts.push_back(ON_2dPoint(q.x, -q.y));
                if (pts.size() < 2) continue;
                const DiagramLine* l = &heavy;
                if (w && !r.visibleOuter[i]) {
                    if (k == Make2DLine::SoftEdge || k == Make2DLine::MeshSoft || k == Make2DLine::Curve) l = &light;
                    else if (fine && k != Make2DLine::Outline) l = &light;
                    else l = &medium;
                }
                out.items.push_back(polylineItem(pts, *l, "line"));
            }
        }
        // Dashed outlines of flat tints (a lot marked red as the step's object).
        for (const Prepared& p : objs) {
            if (group(p) != "subject" || !p.flat || p.outline != "dashed") continue;
            const auto* b = ON_Brep::Cast(p.g.get());
            if (!b) continue;
            const DiagramLine l = st.line(p.role == "operated" ? "cut" : "prev");
            for (int ei = 0; ei < b->m_E.Count(); ++ei) {
                std::vector<ON_2dPoint> pts;
                for (const ON_3dPoint& q : curvePoints(b->m_E[ei], 32)) pts.push_back(view.at(q));
                out.items.push_back(polylineItem(pts, l, "line", p.role));
                out.items.back().source = p.src;
            }
        }
    }
    // The step before (black dashes) and what is removed (red dashes, faint red faces): all their edges, on top.
    for (const std::string& kind : {std::string("previous"), std::string("removed")}) {
        const DiagramTint* t = tintFor(st, kind);
        for (size_t i = 0; i < objs.size(); ++i) {
            if (group(objs[i]) != kind) continue;
            // Card 46C: an entrance cut at a mass's foot: dashes only (outline "dashed"), the opening seen through them.
            if (kind == "removed" && t && objs[i].outline != "dashed") {
                Scene sc;
                sc.view = view;
                for (const Mesh3& m : ON_Brep::Cast(objs[i].g.get()) ? meshesOfBrep(*ON_Brep::Cast(objs[i].g.get()), size)
                                                                         : std::vector<Mesh3>{})
                    addPieces(sc, m, int(i), kind, st.topMinZ, size);
                if (const auto* mm = ON_Mesh::Cast(objs[i].g.get())) addPieces(sc, meshOfMesh(*mm), int(i), kind, st.topMinZ, size);
                for (int pi : pieceOrder(sc)) {
                    const Piece& p = sc.pieces[size_t(pi)];
                    if (p.rings.empty()) continue;
                    DiagramItem it;
                    it.kind = DiagramItem::Kind::Polygon;
                    it.layer = "removed";
                    it.role = "removed";
                    it.source = objs[i].src;
                    it.rings = p.rings;
                    it.fill = true;
                    it.fillColor = t->color;
                    it.fillOpacity = p.tone == Top ? t->top : t->side;
                    out.items.push_back(std::move(it));
                }
            }
            const Make2DResult r = lines([&](const Prepared& p) { return &p == &objs[i]; }, true, {});
            const DiagramLine vis = st.line(t && !t->line.empty() ? t->line : (kind == "removed" ? "cut" : "prev"));
            const DiagramLine hid = st.line(t && !t->hiddenLine.empty() ? t->hiddenLine : (kind == "removed" ? "cut_hidden" : "prev_hidden"));
            for (auto& pts : curvesTo2d(r.hidden)) out.items.push_back(polylineItem(pts, hid, kind, kind)), out.items.back().source = objs[i].src;
            for (auto& pts : curvesTo2d(r.visible)) out.items.push_back(polylineItem(pts, vis, kind, kind)), out.items.back().source = objs[i].src;
        }
    }

    // What sets the scale: everything drawn so far, and the marks' points.
    for (const auto& it : out.items) {
        const ON_BoundingBox b = it.box();
        if (b.IsValid()) out.box.Union(b);
    }
    // A section stands on a ground line drawn a little past everything.
    if (view.section && out.box.IsValid()) {
        const double y = view.at(ON_3dPoint(view.plane.origin.x, view.plane.origin.y, ground)).y;
        const double pad = 0.06 * (out.box.m_max.x - out.box.m_min.x);
        out.items.push_back(polylineItem({ON_2dPoint(out.box.m_min.x - pad, y), ON_2dPoint(out.box.m_max.x + pad, y)}, st.line("ground"), "line", "ground"));
    }

    // ---- marks (drawn at drawing size once the scale is known)
    // Whether a point is hidden by the subject's faces (people behind a block are not drawn).
    // Card 42B: which object hides it (-1: none).
    auto hiddenByWhom = [&](const ON_3dPoint& q) {
        const ON_2dPoint s = view.at(q);
        const double d = view.depth(q);
        for (const Tri& t : subject.tris) {
            if (s.x < t.lo.x || s.x > t.hi.x || s.y < t.lo.y || s.y > t.hi.y) continue;
            const ON_2dPoint tri[3] = {t.p[0], t.p[1], t.p[2]};
            const auto in = clipToTriangle({s + ON_2dVector(-1e-9, -1e-9), s + ON_2dVector(1e-9, -1e-9), s + ON_2dVector(0, 1e-9)}, tri);
            if (in.size() < 3) continue;
            if (depthAt(t, s) < d - 1e-4 * size) return t.piece >= 0 ? subject.pieces[size_t(t.piece)].source : 0;
        }
        return -1;
    };
    auto hiddenBySubject = [&](const ON_3dPoint& q) { return hiddenByWhom(q) >= 0; };
    for (const Prepared& p : objs) {
        if (!isMark(p.role) || p.role == "lot") continue;
        // Card 42B: an exploded axon's alignment dashes, drawn only where they are in sight.
        if (isContour(p.role)) {  // card 45D: broken where a mass stands over the ground
            if (const auto* c = ON_Curve::Cast(p.g.get())) {
                std::vector<ON_2dPoint> run;
                auto flush = [&] {
                    if (run.size() >= 2) {
                        MarkRaw m;
                        m.role = p.role;
                        m.source = p.src;
                        m.pts = run;
                        out.marks.push_back(std::move(m));
                    }
                    run.clear();
                };
                for (const ON_3dPoint& q : curvePoints(*c)) {
                    if (hiddenBySubject(q)) flush();
                    else run.push_back(view.at(q));
                }
                flush();
            }
            continue;
        }
        if (p.role == "align") {
            if (const auto* c = ON_Curve::Cast(p.g.get())) {
                const ON_3dPoint a = c->PointAtStart(), b = c->PointAtEnd();
                const int n = 40;
                std::vector<ON_2dPoint> run;
                auto flush = [&] {
                    if (run.size() >= 2) {
                        MarkRaw m;
                        m.role = "align";
                        m.pts = run;
                        out.marks.push_back(std::move(m));
                    }
                    run.clear();
                };
                for (int k = 0; k <= n; ++k) {
                    const ON_3dPoint q = a + (b - a) * (double(k) / n);
                    if (hiddenBySubject(q)) flush();
                    else run.push_back(view.at(q));
                }
                flush();
            }
            continue;
        }
        MarkRaw m;
        m.role = p.role;
        m.source = p.src;
        if (const auto* pt = ON_Point::Cast(p.g.get())) {
            m.foot = pt->point;
            m.pts.push_back(view.at(pt->point));
        } else if (const auto* c = ON_Curve::Cast(p.g.get())) {
            for (const ON_3dPoint& q : curvePoints(*c)) m.pts.push_back(view.at(q));
            m.foot = c->PointAtStart();
        } else {
            continue;
        }
        if (p.role == "drop") {
            // A point: down to the ground (or the top of what is under it... the grammar drops to the ground).
            ON_3dPoint top = m.foot, bottom = m.foot;
            if (const auto* c = ON_Curve::Cast(p.g.get())) top = c->PointAtStart(), bottom = c->PointAtEnd();
            else bottom.z = ground;
            m.pts = {view.at(top), view.at(bottom)};
        }
        m.text = p.text;
        m.plan = view.plan;
        if (p.role == "north") {
            const ON_2dPoint a = view.at(m.foot), b = view.at(m.foot + ON_3dVector(0, 1, 0));
            ON_2dVector d = b - a;
            m.north = d.Length() > 1e-12 ? ON_2dPoint(d.x / d.Length(), d.y / d.Length()) : ON_2dPoint(0, -1);
        }
        if (p.role == "person" || p.role == "tree") {
            m.height = (p.role == "person" ? st.personHeight * st.personExaggerate : st.treeHeight * st.treeExaggerate) * st.figureScale /
                       std::max(mpu, 1e-12);
            // Drawn when its head (a tree: its crown) is in sight; a figure fully behind a block is left out, or drawn over
            // it when the style says so (card 41C).
            const double up = m.height * (p.role == "person" ? 0.85 : 0.66);
            // Drawn over the mass hiding it only when it stands within that mass's plan (the grammar's courtyard tree),
            // not when a nearer, separate building hides it (card 42C's finding).
            const int by = hiddenByWhom(m.foot + ON_3dVector(0, 0, up));
            m.visible = by < 0;
            if (by >= 0 && hiddenFiguresOnTop) {
                const ON_BoundingBox b = objs[size_t(by)].g->BoundingBox();
                m.visible = m.foot.x >= b.m_min.x && m.foot.x <= b.m_max.x && m.foot.y >= b.m_min.y && m.foot.y <= b.m_max.y;
            }
        }
        for (const auto& q : m.pts) out.box.Set(ON_3dPoint(q.x, q.y, 0), true);
        // A tree in sight is landscape in the legend too (a planted courtyard hidden behind its wings).
        if (m.role == "tree" && m.visible && std::find(out.programs.begin(), out.programs.end(), "landscape") == out.programs.end())
            out.programs.push_back("landscape");
        out.marks.push_back(std::move(m));
    }
    for (MarkRaw& m : siteMarks) {  // card 44G: the site step's dimension and north arrow
        for (const auto& q : m.pts) out.box.Set(ON_3dPoint(q.x, q.y, 0), true);
        out.marks.push_back(std::move(m));
    }
    return out;
}

// ---------------------------------------------------------------- card 42B: the section perspective

// The nearest surface at a drawing point: the kept triangles projected, depth interpolated as 1/depth (exact in a
// perspective), in a grid of cells.
struct DepthGrid {
    struct T {
        ON_2dPoint p[3];
        double iz[3];
        ON_2dPoint lo, hi;
    };
    std::vector<T> tris;
    double x0 = 0, y0 = 0, cell = 1;
    int nx = 1, ny = 1;
    std::vector<std::vector<int>> cells;
    double farDepth = 0;

    void add(const View& v, const std::array<ON_3dPoint, 3>& t3, bool counts)
    {
        for (const auto& k : keptPart(v, t3)) {
            T t;
            bool ok = true;
            for (int i = 0; i < 3; ++i) {
                const double d = v.depth(k[size_t(i)]);
                if (d <= 1e-9) ok = false;
                t.p[i] = v.at(k[size_t(i)]);
                t.iz[i] = d > 1e-9 ? 1 / d : 0;
                if (counts) farDepth = std::max(farDepth, d);
            }
            if (!ok) continue;
            t.lo = ON_2dPoint(std::min({t.p[0].x, t.p[1].x, t.p[2].x}), std::min({t.p[0].y, t.p[1].y, t.p[2].y}));
            t.hi = ON_2dPoint(std::max({t.p[0].x, t.p[1].x, t.p[2].x}), std::max({t.p[0].y, t.p[1].y, t.p[2].y}));
            tris.push_back(t);
        }
    }
    void build()
    {
        if (tris.empty()) return;
        ON_2dPoint lo(1e300, 1e300), hi(-1e300, -1e300);
        for (const T& t : tris) lo.x = std::min(lo.x, t.lo.x), lo.y = std::min(lo.y, t.lo.y), hi.x = std::max(hi.x, t.hi.x), hi.y = std::max(hi.y, t.hi.y);
        const int n = std::clamp(int(std::sqrt(double(tris.size())) * 1.5), 8, 160);
        cell = std::max({(hi.x - lo.x) / n, (hi.y - lo.y) / n, 1e-12});
        x0 = lo.x, y0 = lo.y;
        nx = int((hi.x - lo.x) / cell) + 1, ny = int((hi.y - lo.y) / cell) + 1;
        cells.assign(size_t(nx) * size_t(ny), {});
        for (size_t i = 0; i < tris.size(); ++i) {
            const T& t = tris[i];
            const int ax = std::clamp(int((t.lo.x - x0) / cell), 0, nx - 1), bx = std::clamp(int((t.hi.x - x0) / cell), 0, nx - 1);
            const int ay = std::clamp(int((t.lo.y - y0) / cell), 0, ny - 1), by = std::clamp(int((t.hi.y - y0) / cell), 0, ny - 1);
            for (int y = ay; y <= by; ++y)
                for (int x = ax; x <= bx; ++x) cells[size_t(y) * size_t(nx) + size_t(x)].push_back(int(i));
        }
    }
    // The depth of the nearest surface at s (infinity: none).
    double at(const ON_2dPoint& s) const
    {
        double best = 1e300;
        if (cells.empty()) return best;
        const int x = int(std::floor((s.x - x0) / cell)), y = int(std::floor((s.y - y0) / cell));
        if (x < 0 || y < 0 || x >= nx || y >= ny) return best;
        for (int i : cells[size_t(y) * size_t(nx) + size_t(x)]) {
            const T& t = tris[size_t(i)];
            if (s.x < t.lo.x || s.x > t.hi.x || s.y < t.lo.y || s.y > t.hi.y) continue;
            const double det = (t.p[1].x - t.p[0].x) * (t.p[2].y - t.p[0].y) - (t.p[2].x - t.p[0].x) * (t.p[1].y - t.p[0].y);
            if (std::abs(det) < 1e-300) continue;
            const double l1 = ((s.x - t.p[0].x) * (t.p[2].y - t.p[0].y) - (t.p[2].x - t.p[0].x) * (s.y - t.p[0].y)) / det;
            const double l2 = ((t.p[1].x - t.p[0].x) * (s.y - t.p[0].y) - (s.x - t.p[0].x) * (t.p[1].y - t.p[0].y)) / det;
            const double l0 = 1 - l1 - l2;
            const double e = -1e-6;
            if (l0 < e || l1 < e || l2 < e) continue;
            const double iz = l0 * t.iz[0] + l1 * t.iz[1] + l2 * t.iz[2];
            if (iz > 1e-300) best = std::min(best, 1 / iz);
        }
        return best;
    }
    // The nearest surface at s or just round it (a line on an outline belongs to the object in front).
    double near(const ON_2dPoint& s, double r) const
    {
        double d = at(s);
        for (const ON_2dVector o : {ON_2dVector(r, 0), ON_2dVector(-r, 0), ON_2dVector(0, r), ON_2dVector(0, -r)}) d = std::min(d, at(s + o));
        return d;
    }
};

// A section perspective (card 42B): a line drawing of what lies behind the cut, seen from an eye in front of it; the cut
// filled (the style's cut fill), the lines fading and thinning with depth in bands; people and trees in place.
TileRaw drawSectionPerspective(const DiagramStep& step, const View& view, const DiagramStyle& st, double tol, double ground, double mpu,
                               std::vector<std::string>& notes)
{
    TileRaw out;
    std::vector<Prepared> objs;
    ON_BoundingBox all;
    for (const auto& o : step.objects) {
        if (o.role == "hidden" || o.role == "previous" || o.role == "removed" || ON_ClippingPlaneSurface::Cast(o.geometry.get())) continue;
        auto g = drawable(o.geometry);
        if (!g) {
            const std::string note = "objects of a kind the diagram does not draw (text, dimensions ...) were left out";
            if (std::find(notes.begin(), notes.end(), note) == notes.end()) notes.push_back(note);
            continue;
        }
        Prepared p;
        p.g = g;
        p.role = o.role;
        p.outline = o.outline;
        p.text = o.text;
        p.flat = isFlatSheet(*g);
        g->GetBoundingBox(all, true);
        objs.push_back(std::move(p));
    }
    if (!all.IsValid()) return out;
    const double size = std::max(all.Diagonal().Length(), 1e-6);
    auto group = [&](const Prepared& p) -> std::string {
        if (p.role == "context") return "context";
        if (isMark(p.role)) return "mark";
        return "subject";
    };
    const SectionCaps caps = sectionCaps(objs, group, view, ground, size);

    // What hides what, and how deep things are.
    DepthGrid grid;
    std::vector<std::shared_ptr<const ON_Geometry>> geo;
    for (size_t i = 0; i < objs.size(); ++i) {
        const Prepared& p = objs[i];
        const std::string g = group(p);
        if (g == "mark") continue;
        const bool counts = g == "subject";
        std::vector<Mesh3> ms;
        if (const auto* b = ON_Brep::Cast(p.g.get())) ms = meshesOfBrep(*b, size), geo.push_back(p.g);
        else if (const auto* m = ON_Mesh::Cast(p.g.get())) ms.push_back(meshOfMesh(*m)), geo.push_back(p.g);
        for (const Mesh3& m : ms)
            for (const auto& t : m.t) grid.add(view, {m.v[size_t(t[0])], m.v[size_t(t[1])], m.v[size_t(t[2])]}, counts);
    }
    grid.build();
    const double dNear = std::max(1e-9, view.depth(view.plane.origin));
    const double dFar = std::max(dNear * 1.05, grid.farDepth);
    const int bands = std::max(1, st.sectionBands);
    auto bandOf = [&](double d) {
        if (d > 1e299) return -1;
        const double t = std::clamp((d - dNear) / (dFar - dNear), 0.0, 1.0);
        return std::min(bands - 1, int(t * bands));
    };
    auto tOf = [&](int band) { return bands > 1 ? double(band) / double(bands - 1) : 0.0; };
    const DiagramColor ink = st.color("ink"), paper = st.color("paper");
    auto lineOf = [&](int band, bool context) {
        DiagramLine l;
        const double t = tOf(band);
        l.color = blend(ink, paper, std::clamp(st.sectionFade * t + (context ? 0.35 : 0), 0.0, 0.95));
        l.width = st.sectionNearWidth + (st.sectionFarWidth - st.sectionNearWidth) * t;
        l.round = true;
        return l;
    };

    // The lines: Make2D in the view (it scales the drawing by its own focal length: brought back to the view's).
    std::vector<std::vector<ON_2dPoint>> polylines;
    if (!geo.empty()) {
        Make2DOptions o;
        o.hidden = false;
        o.tangents = false;
        o.meshOutlines = true;
        o.keep = view.keeps;
        o.covers = caps.covers;
        Make2DView mv = view.make2d();
        const Make2DResult r = make2D(geo, mv, o, tol);
        ON_BoundingBox gb;
        for (const auto& g : geo) g->GetBoundingBox(gb, true);
        const double f2d = std::max(1e-12, (gb.Center() - view.eye) * view.forward);
        const double k = view.focal / f2d;
        for (auto& pts : curvesTo2d(r.visible)) {
            for (auto& q : pts) q = ON_2dPoint(q.x * k, q.y * k);
            polylines.push_back(std::move(pts));
        }
    }
    // Each line split where its depth band changes, far bands first.
    std::vector<std::vector<DiagramItem>> byBand(static_cast<size_t>(bands));
    const double slack = 1.5e-3 * size * view.focal / dNear;
    for (const auto& pts : polylines) {
        std::vector<ON_2dPoint> run;
        int runBand = -1;
        auto flush = [&]() {
            if (run.size() >= 2 && runBand >= 0) byBand[size_t(runBand)].push_back(polylineItem(run, lineOf(runBand, false), runBand == 0 ? "line" : "depth", "depth"));
            run.clear();
        };
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const ON_2dPoint m = pts[i] + (pts[i + 1] - pts[i]) * 0.5;
            int b = bandOf(grid.near(m, slack));
            if (b < 0) b = runBand >= 0 ? runBand : 0;
            if (b != runBand) {
                if (!run.empty()) {
                    const ON_2dPoint last = run.back();
                    flush();
                    run.push_back(last);
                }
                runBand = b;
            }
            if (run.empty()) run.push_back(pts[i]);
            run.push_back(pts[i + 1]);
        }
        flush();
    }
    for (int b = bands - 1; b >= 0; --b)
        for (auto& it : byBand[size_t(b)]) out.items.push_back(std::move(it));

    // The cut: filled, its own colour round it (no hairline gaps); context blocks paler.
    const DiagramColor cut = st.color(st.sectionCutFill);
    for (size_t ci = 0; ci < caps.rings.size(); ++ci) {
        // Card 46C: a pitched roof's cut drawn as its shell (a band the roof's thickness, a thin line under it).
        std::vector<std::vector<ON_3dPoint>> shell, ceiling;
        if (!caps.context[ci] && st.sectionRoofShell > 0 && mpu > 0 && caps.roof[ci] &&
            roofShell(caps.rings[ci], st.sectionRoofShell / mpu, shell, ceiling)) {
            for (const auto& b : shell) {
                std::vector<ON_2dPoint> ring;
                for (const ON_3dPoint& q : b) ring.push_back(view.at(q));
                DiagramItem it;
                it.kind = DiagramItem::Kind::Polygon;
                it.layer = "section";
                it.role = caps.role[ci];
                it.rings = {std::move(ring)};
                it.fill = true;
                it.fillColor = cut;
                it.stroke = true;
                it.strokeColor = cut;
                it.width = 0.5;
                it.round = true;
                out.items.push_back(std::move(it));
            }
            DiagramLine l;
            l.color = cut;
            l.width = std::max(0.5, 0.6 * st.sectionNearWidth);
            l.round = true;
            for (const auto& c : ceiling) {
                std::vector<ON_2dPoint> pts;
                for (const ON_3dPoint& q : c) pts.push_back(view.at(q));
                out.items.push_back(polylineItem(pts, l, "section", caps.role[ci]));
            }
            continue;
        }
        std::vector<ON_2dPoint> ring;
        for (const ON_3dPoint& q : caps.rings[ci]) ring.push_back(view.at(q));
        DiagramItem it;
        it.kind = DiagramItem::Kind::Polygon;
        it.layer = "section";
        it.role = caps.context[ci] ? "context" : caps.role[ci];
        it.rings = {std::move(ring)};
        it.fill = true;
        it.fillColor = caps.context[ci] ? blend(paper, cut, 0.18) : cut;
        it.stroke = true;
        it.strokeColor = it.fillColor;
        it.width = 0.5;
        it.round = true;
        out.items.push_back(std::move(it));
    }
    for (const auto& it : out.items) {
        const ON_BoundingBox b = it.box();
        if (b.IsValid()) out.box.Union(b);
    }
    // The ground where the cut meets it: a heavy line a little past everything. Card 46C: a building standing on a terrace
    // above the ground (45G's hillside) stands on the line, not above it: the line at the foot of what is drawn when all
    // of it is higher than the ground.
    if (out.box.IsValid()) {
        double foot = ground;
        {
            ON_BoundingBox sb;
            for (const Prepared& p : objs)
                if (group(p) == "subject" && (ON_Brep::Cast(p.g.get()) || ON_Mesh::Cast(p.g.get()))) p.g->GetBoundingBox(sb, true);
            if (sb.IsValid() && sb.m_min.z > ground) foot = sb.m_min.z;
        }
        const double y = view.at(ON_3dPoint(view.plane.origin.x, view.plane.origin.y, foot)).y;        const double pad = 0.08 * (out.box.m_max.x - out.box.m_min.x);
        DiagramLine l = st.line("ground");
        l.width = std::max(l.width, st.line("section").width * 0.8);
        out.items.push_back(polylineItem({ON_2dPoint(out.box.m_min.x - pad, y), ON_2dPoint(out.box.m_max.x + pad, y)}, l, "section", "ground"));
    }

    // People, trees and the other marks, where they are; the further, the smaller and paler.
    auto kept = [&](const ON_3dPoint& q) {
        return std::all_of(view.keeps.begin(), view.keeps.end(), [&](const ON_PlaneEquation& e) { return e.ValueAt(q) <= 1e-6 * size; });
    };
    for (const Prepared& p : objs) {
        if (!isMark(p.role) || p.role == "align" || p.role == "tag") continue;
        MarkRaw m;
        m.role = p.role;
        m.source = p.src;
        if (const auto* pt = ON_Point::Cast(p.g.get())) {
            m.foot = pt->point;
            m.pts.push_back(view.at(pt->point));
        } else if (const auto* c = ON_Curve::Cast(p.g.get())) {
            for (const ON_3dPoint& q : curvePoints(*c)) m.pts.push_back(view.at(q));
            m.foot = c->PointAtStart();
        } else {
            continue;
        }
        if (!kept(m.foot)) continue;
        m.text = p.text;
        const double d = std::max(view.depth(m.foot), 1e-9);
        if (p.role == "person" || p.role == "tree") {
            // A tree as the grammar draws it (its own exaggeration, a 7 m tree at 0.6), a person true to size.
            const double trueH = (p.role == "person" ? st.personHeight : st.treeHeight * std::min(1.0, st.treeExaggerate)) * st.sectionFigureExaggerate *
                                 st.figureScale / std::max(mpu, 1e-12);
            m.height = trueH * view.focal / d;
            const ON_3dPoint head = m.foot + ON_3dVector(0, 0, trueH * (p.role == "person" ? 0.85 : 0.66));
            m.visible = grid.near(view.at(head), 0) >= view.depth(head) - 2e-3 * size;
            m.fade = std::clamp(st.sectionFade * tOf(std::max(0, bandOf(d))) * 0.85, 0.0, 0.9);
        }
        if (p.role == "drop") continue;  // no drop lines in a perspective
        for (const auto& q : m.pts) out.box.Set(ON_3dPoint(q.x, q.y, 0), true);
        out.marks.push_back(std::move(m));
    }
    if (std::any_of(step.objects.begin(), step.objects.end(), [](const DiagramObject& o) { return o.role == "previous" || o.role == "removed"; })) {
        const std::string note = "a section perspective leaves out the step before and what was removed";
        if (std::find(notes.begin(), notes.end(), note) == notes.end()) notes.push_back(note);
    }
    return out;
}

// ---------------------------------------------------------------- placing

void placeItem(DiagramItem& it, double s, const ON_2dPoint& from, const ON_2dPoint& to)
{
    for (auto& r : it.rings)
        for (auto& p : r) p = ON_2dPoint(to.x + s * (p.x - from.x), to.y + s * (p.y - from.y));
    it.center = ON_2dPoint(to.x + s * (it.center.x - from.x), to.y + s * (it.center.y - from.y));
    it.radius *= s;
}

ON_2dPoint place(const ON_2dPoint& p, double s, const ON_2dPoint& from, const ON_2dPoint& to)
{
    return ON_2dPoint(to.x + s * (p.x - from.x), to.y + s * (p.y - from.y));
}

DiagramItem polygonItem(std::vector<ON_2dPoint> pts, const DiagramColor& c, double opacity, const std::string& layer, const std::string& role)
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Polygon;
    it.layer = layer;
    it.role = role;
    it.rings = {std::move(pts)};
    it.fill = true;
    it.fillColor = c;
    it.fillOpacity = opacity;
    return it;
}

// A fat arrow from a to b (drawing units): shaft half-width w, head as the style says.
std::vector<ON_2dPoint> fatArrow(const ON_2dPoint& a, const ON_2dPoint& b, double w, double headLength, double headWidth)
{
    ON_2dVector d = b - a;
    const double L = d.Length();
    if (L < 1e-9) return {};
    d = d / L;
    const ON_2dVector n(-d.y, d.x);
    const double hl = std::min(headLength, 0.7 * L), hw = w * headWidth;
    const ON_2dPoint e = b - d * hl;
    return {a + n * w, e + n * w, e + n * hw, b, e - n * hw, e - n * w, a - n * w};
}

DiagramItem textItem(const std::string& text, const DiagramText& t, double x, double y, const std::string& layer);

void drawMark(const MarkRaw& m, const DiagramStyle& st, double s, const ON_2dPoint& from, const ON_2dPoint& to, std::vector<DiagramItem>& items)
{
    std::vector<ON_2dPoint> pts;
    for (const auto& q : m.pts) pts.push_back(place(q, s, from, to));
    if (pts.empty()) return;
    if (m.role == "arrow" || m.role == "arrow_red") {
        if (pts.size() < 2) return;
        const bool red = m.role == "arrow_red";
        const double k = st.drawScale;
        const double w = (red ? st.arrowRedWidth : st.arrowWidth) * k;
        auto poly = fatArrow(pts.front(), pts.back(), w, st.arrowHeadLength * k * (red ? 0.8 : 1), st.arrowHeadWidth);
        if (poly.empty()) return;
        items.push_back(polygonItem(poly, red ? st.arrowRedColor : st.arrowColor, red ? st.arrowRedOpacity : st.arrowOpacity, "mark", m.role));
    } else if (m.role == "drop" || m.role == "guide" || m.role == "align" || isContour(m.role)) {
        items.push_back(polylineItem(pts, st.line(m.role), "mark", m.role));
    } else if (m.role == "dim") {  // card 44G: a dimension line (a short slash at each end) or an extension line
        DiagramLine l = st.line("dim");
        items.push_back(polylineItem(pts, l, "mark", "dim"));
        if (m.ticks && pts.size() >= 2) {
            const double k = 3.2 * st.drawScale;
            for (const ON_2dPoint& e : {pts.front(), pts.back()})
                items.push_back(polylineItem({ON_2dPoint(e.x - k, e.y + k), ON_2dPoint(e.x + k, e.y - k)}, l, "mark", "dim"));
        }
    } else if (m.role == "tag") {  // card 42B: a part's name, right-aligned at its point, centred on it
        DiagramText t{0, 0, st.explodedLabelSize, 400, 0.04, st.color("ink")};
        DiagramItem n = textItem(m.text, t, pts.front().x, pts.front().y + st.explodedLabelSize * 0.33, "mark");
        n.anchorEnd = true;
        n.role = "tag";
        items.push_back(n);
    } else if (m.role == "sun_light") {
        items.push_back(polygonItem(pts, st.color("sun"), st.sunLightOpacity, "mark", "sun"));
    } else if (m.role == "sun_icon") {
        const ON_2dPoint c = pts.front();
        DiagramItem disc;
        disc.kind = DiagramItem::Kind::Circle;
        disc.layer = "mark";
        disc.role = "sun";
        disc.center = c;
        disc.radius = st.sunRadius * st.drawScale;
        disc.fill = true;
        disc.fillColor = st.color("sun");
        items.push_back(disc);
        if (!m.text.empty()) {  // a letter under the sun ("S")
            DiagramText t{0, 0, 8, 400, 0, st.color("ink2")};
            items.push_back(textItem(m.text, t, c.x - 2.4, c.y + st.sunRayOuter * st.drawScale + 9, "mark"));
        }
        for (int k = 0; k < st.sunRays; ++k) {
            const double a = k * 2 * ON_PI / std::max(1, st.sunRays);
            const ON_2dVector u(std::cos(a), std::sin(a));
            DiagramLine l;
            l.color = st.color("sun");
            l.width = st.sunRayWidth * st.drawScale;
            l.round = true;
            items.push_back(polylineItem({c + u * st.sunRayInner * st.drawScale, c + u * st.sunRayOuter * st.drawScale}, l, "mark", "sun"));
        }
    } else if (m.role == "north") {
        // A small fat arrow pointing north, "N" past its tip.
        const double k = st.drawScale;
        const ON_2dPoint a = pts.front();
        const ON_2dVector d(m.north.x, m.north.y);
        const ON_2dPoint b = a + d * (16 * k);
        auto poly = fatArrow(a, b, 1.6 * k, 6 * k, 2.4);
        if (!poly.empty()) items.push_back(polygonItem(poly, st.color("ink"), 1, "mark", "north"));
        DiagramText t{0, 0, 8, 500, 0, st.color("ink")};
        const ON_2dPoint c = b + d * 7;
        DiagramItem n = textItem(m.text.empty() ? std::string("N") : m.text, t, c.x - 2.4, c.y + 3, "mark");
        items.push_back(n);
    } else if (m.role == "label") {
        DiagramText t{0, 0, 8, 400, 0, st.color("ink2")};
        DiagramItem n = textItem(m.text, t, pts.front().x, pts.front().y + 3, "mark");
        const ON_BoundingBox b = n.box();
        n.center.x -= (b.m_max.x - b.m_min.x) / 2;  // centred on its point
        if (st.labelHalo > 0) {  // card 41C: a paper backing, so no line runs through the text
            const ON_BoundingBox nb = n.box();
            const double h = st.labelHalo;
            DiagramItem halo = polygonItem({ON_2dPoint(nb.m_min.x - h, nb.m_min.y - h), ON_2dPoint(nb.m_max.x + h, nb.m_min.y - h),
                                            ON_2dPoint(nb.m_max.x + h, nb.m_max.y + h), ON_2dPoint(nb.m_min.x - h, nb.m_max.y + h)},
                                           st.color("paper"), 1, "mark", "label");
            items.push_back(halo);
        }
        items.push_back(n);
    } else if ((m.role == "person" || m.role == "tree") && m.plan) {
        // From above: a tree is its crown, a person a dot.
        const double H = m.height * s;
        DiagramItem c;
        c.kind = DiagramItem::Kind::Circle;
        c.layer = "figure";
        c.role = m.role;
        c.center = pts.front();
        c.fill = true;
        if (m.role == "tree") {
            c.radius = std::max(H * 0.3, st.figureMinPx / 2);
            c.fillColor = st.color(st.treeFill);
            c.fillOpacity = st.treeFillOpacity;
            c.stroke = true;
            c.strokeColor = st.line("tree").color;
            c.width = 0.6;
        } else {
            c.radius = std::max(H * 0.14, 0.9);
            c.fillColor = st.color("ink");
        }
        items.push_back(c);
    } else if (m.role == "person" || m.role == "tree") {
        if (!m.visible) return;
        // Card 42B (42C's finding): never smaller than the style's minimum (a tree half as tall again).
        const double H = std::max(m.height * s, st.figureMinPx * (m.role == "tree" ? 1.6 : 1.0));
        const ON_2dPoint f = pts.front();
        if (m.role == "person") {
            // Our own figure, standing (card 46C, after 44G's fresh agent found the old one small and astride): a round
            // head, a body, the arms hanging a little out from the shoulders, the legs close together down to the feet;
            // all in one stroke weight.
            DiagramLine l = st.line("figure");
            l.width = std::clamp(H * 0.1, 0.55, l.width);
            DiagramItem head;
            head.kind = DiagramItem::Kind::Circle;
            head.layer = "figure";
            head.role = "person";
            head.center = ON_2dPoint(f.x, f.y - H * 0.905);
            head.radius = std::max(H * 0.095, 0.75);
            head.fill = true;
            head.fillColor = l.color;
            items.push_back(head);
            const ON_2dPoint neck(f.x, f.y - H * 0.8), hip(f.x, f.y - H * 0.47);
            items.push_back(polylineItem({neck, hip}, l, "figure", "person"));
            items.push_back(polylineItem({ON_2dPoint(f.x - H * 0.065, f.y), ON_2dPoint(f.x - H * 0.02, hip.y), ON_2dPoint(f.x + H * 0.02, hip.y),
                                          ON_2dPoint(f.x + H * 0.065, f.y)},
                                         l, "figure", "person"));
            const ON_2dPoint shoulderL(f.x - H * 0.06, f.y - H * 0.76), shoulderR(f.x + H * 0.06, f.y - H * 0.76);
            items.push_back(polylineItem({ON_2dPoint(f.x - H * 0.12, f.y - H * 0.5), shoulderL, shoulderR, ON_2dPoint(f.x + H * 0.12, f.y - H * 0.5)},
                                         l, "figure", "person"));
        } else {
            DiagramLine trunk = st.line("tree");
            trunk.width = std::clamp(H * 0.06, 0.4, trunk.width);
            items.push_back(polylineItem({f, ON_2dPoint(f.x, f.y - H * 0.42)}, trunk, "figure", "tree"));
            DiagramItem crown;
            crown.kind = DiagramItem::Kind::Circle;
            crown.layer = "figure";
            crown.role = "tree";
            crown.center = ON_2dPoint(f.x, f.y - H * 0.66);
            crown.radius = H * 0.3;
            crown.fill = true;
            crown.fillColor = st.color(st.treeFill);
            crown.fillOpacity = st.treeFillOpacity;
            crown.stroke = true;
            crown.strokeColor = trunk.color;
            crown.width = trunk.width;
            items.push_back(crown);
        }
    }
}

DiagramItem textItem(const std::string& text, const DiagramText& t, double x, double y, const std::string& layer)
{
    DiagramItem it;
    it.kind = DiagramItem::Kind::Text;
    it.layer = layer;
    // Runs of spaces show as one (as SVG text does): "EXTRUDE  挤出" reads EXTRUDE 挤出 with the letter spacing.
    std::string t1;
    for (char ch : text)
        if (!(ch == ' ' && !t1.empty() && t1.back() == ' ')) t1 += ch;
    it.text = t1;
    it.center = ON_2dPoint(x, y);
    it.size = t.size;
    it.weight = t.weight;
    it.letterSpacing = t.letterSpacing * t.size;
    it.fill = true;
    it.fillColor = t.color;
    return it;
}

// ---------------------------------------------------------------- card 42B: exploded axon and programme stack

bool isPart(const DiagramObject& o)
{
    if (!o.geometry || o.role == "context" || o.role == "previous" || o.role == "removed" || o.role == "hidden" || isMark(o.role)) return false;
    return ON_Brep::Cast(o.geometry.get()) || ON_Mesh::Cast(o.geometry.get()) || ON_Extrusion::Cast(o.geometry.get()) ||
           ON_SubD::Cast(o.geometry.get()) || ON_Surface::Cast(o.geometry.get());
}

// The corners of a part's plan (its points' convex hull, nearly straight corners dropped).
std::vector<ON_2dPoint> planCorners(const std::vector<ON_3dPoint>& pts, double size)
{
    std::vector<ON_2dPoint> p;
    for (const auto& q : pts) p.push_back(ON_2dPoint(q.x, q.y));
    std::sort(p.begin(), p.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    p.erase(std::unique(p.begin(), p.end(), [&](const ON_2dPoint& a, const ON_2dPoint& b) { return a.DistanceTo(b) < 1e-6 * size; }), p.end());
    if (p.size() < 3) return p;
    auto cross = [](const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
    std::vector<ON_2dPoint> h(2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], p[i]) <= 0) --k;
        h[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && cross(h[k - 2], h[k - 1], p[i]) <= 0) --k;
        h[k++] = p[i];
    }
    h.resize(k - 1);
    // Keep the real corners (a curved plan's hull has many points: the sharpest few).
    std::vector<std::pair<double, ON_2dPoint>> turn;
    for (size_t i = 0; i < h.size(); ++i) {
        ON_2dVector a = h[i] - h[(i + h.size() - 1) % h.size()], b = h[(i + 1) % h.size()] - h[i];
        if (a.Length() < 1e-12 || b.Length() < 1e-12) continue;
        a.Unitize(), b.Unitize();
        const double ang = std::acos(std::clamp(a * b, -1.0, 1.0));
        if (ang > 0.35) turn.emplace_back(ang, h[i]);
    }
    if (turn.size() > 8) {
        std::stable_sort(turn.begin(), turn.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        turn.resize(8);
    }
    std::vector<ON_2dPoint> out;
    for (const auto& t : turn) out.push_back(t.second);
    return out;
}

std::vector<ON_3dPoint> pointsOf(const ON_Geometry& g)
{
    std::vector<ON_3dPoint> out;
    if (const auto* b = ON_Brep::Cast(&g)) {
        for (int i = 0; i < b->m_V.Count(); ++i) out.push_back(b->m_V[i].point);
        for (int ei = 0; ei < b->m_E.Count(); ++ei)
            if (!b->m_E[ei].IsLinear()) {
                const ON_Interval d = b->m_E[ei].Domain();
                for (int k = 0; k <= 16; ++k) out.push_back(b->m_E[ei].PointAt(d.ParameterAt(k / 16.0)));
            }
    } else if (const auto* m = ON_Mesh::Cast(&g)) {
        for (int i = 0; i < m->VertexCount(); ++i) out.push_back(ON_3dPoint(m->m_V[i]));
    } else {
        ON_BoundingBox bb = g.BoundingBox();
        ON_3dPointArray c;
        bb.GetCorners(c);
        for (int i = 0; i < c.Count(); ++i) out.push_back(c[i]);
    }
    return out;
}

struct Level {
    double bottom = 0, top = 0, offset = 0;
    std::vector<size_t> parts;  // indices into the step's objects
    std::string name;
};

// A step pulled apart (card 42B): its parts grouped into levels (by floor, layer or part), each level raised so a gap
// opens under it; alignment dashes join each level's plan corners to the level below; the levels' names in a column on
// the left. `stack`: the programme stack (floors, programme colours from layer names, no legend in the band).
DiagramStep explodeStep(const DiagramStep& step, const DiagramRequest& rq, const DiagramStyle& st, bool stack, const View& view,
                        std::vector<std::string>* names)
{
    DiagramStep out = step;
    out.objects.clear();
    if (stack) out.legend = false;
    const double mpu = std::max(rq.metersPerUnit, 1e-12);
    ON_BoundingBox all;
    std::vector<size_t> parts;
    std::vector<ON_BoundingBox> boxes(step.objects.size());
    for (size_t i = 0; i < step.objects.size(); ++i) {
        const DiagramObject& o = step.objects[i];
        if (!isPart(o)) continue;
        boxes[i] = o.geometry->BoundingBox();
        if (!boxes[i].IsValid()) continue;
        all.Union(boxes[i]);
        parts.push_back(i);
    }
    if (parts.empty()) return step;
    const double size = std::max(all.Diagonal().Length(), 1e-9);
    const double tolZ = std::max(0.3 / mpu, 1e-4 * size);
    // A floor: what starts within half a storey of its lowest part (a wall on its slab, a step on the floor).
    const double storey = (rq.floorHeight > 0 ? rq.floorHeight : st.stackFloorHeight) / mpu;
    const double tolFloor = std::max(tolZ, 0.45 * storey);
    const std::string by = stack ? std::string("floor") : rq.explodeBy;

    // Levels.
    std::vector<Level> levels;
    if (by == "layer") {
        std::map<std::string, size_t> at;
        for (size_t i : parts) {
            const std::string key = step.objects[i].layer;
            auto [it, fresh] = at.emplace(key, levels.size());
            if (fresh) {
                Level l;
                l.bottom = boxes[i].m_min.z, l.top = boxes[i].m_max.z;
                l.name = key.empty() ? std::string("—") : key;
                levels.push_back(l);
            }
            Level& l = levels[it->second];
            l.parts.push_back(i);
            l.bottom = std::min(l.bottom, boxes[i].m_min.z), l.top = std::max(l.top, boxes[i].m_max.z);
        }
    } else if (by == "part") {
        for (size_t i : parts) {
            Level l;
            l.parts = {i};
            l.bottom = boxes[i].m_min.z, l.top = boxes[i].m_max.z;
            l.name = !step.objects[i].text.empty() ? step.objects[i].text : std::string();
            levels.push_back(l);
        }
    } else if (std::all_of(parts.begin(), parts.end(), [&](size_t i) { return !step.objects[i].floor.empty(); })) {
        // Card 45G: every part names its storey (Building Rules bakes "Building 1 / 7F / wall"): a level a storey, named
        // as the building names it, whatever the storey heights and the model's unit (a setback, a tall shop floor, a
        // building drawn in metres in a millimetre model no longer merge or skip floors).
        std::map<std::string, size_t> at;
        for (size_t i : parts) {
            const std::string& key = step.objects[i].floor;
            auto [it, fresh] = at.emplace(key, levels.size());
            if (fresh) {
                Level l;
                l.bottom = boxes[i].m_min.z, l.top = boxes[i].m_max.z;
                l.name = key;
                levels.push_back(l);
            }
            Level& l = levels[it->second];
            l.parts.push_back(i);
            l.bottom = std::min(l.bottom, boxes[i].m_min.z), l.top = std::max(l.top, boxes[i].m_max.z);
        }
    } else {  // floor: what starts at one height
        std::vector<size_t> sorted = parts;
        std::stable_sort(sorted.begin(), sorted.end(), [&](size_t a, size_t b) { return boxes[a].m_min.z < boxes[b].m_min.z; });
        std::vector<size_t> flat;  // a sheet lying on a floor's roof (a roof garden) goes with that floor
        for (size_t i : sorted) {
            // A part joins the floor it starts in: near the floor's bottom, or (a short piece: a window head, a step, a
            // parapet) anywhere below the floor's top.
            const double h = boxes[i].m_max.z - boxes[i].m_min.z;
            if (h < tolZ && !levels.empty()) {
                flat.push_back(i);
                continue;
            }
            const bool joins = !levels.empty() && (boxes[i].m_min.z <= levels.back().bottom + tolFloor ||
                                                   (h < 0.9 * storey && boxes[i].m_min.z < levels.back().top - tolZ));
            if (!joins) {
                Level l;
                l.bottom = boxes[i].m_min.z, l.top = boxes[i].m_max.z;
                levels.push_back(l);
            }
            levels.back().parts.push_back(i);
            levels.back().top = std::max(levels.back().top, boxes[i].m_max.z);
        }
        for (size_t i : flat) {
            const double z = boxes[i].m_min.z;
            int on = -1, in = 0;
            for (size_t k = 0; k < levels.size(); ++k) {
                if (std::abs(levels[k].top - z) <= tolZ) on = int(k);
                if (levels[k].bottom <= z + tolZ) in = int(k);
            }
            levels[size_t(on >= 0 ? on : in)].parts.push_back(i);
        }
    }
    std::stable_sort(levels.begin(), levels.end(), [](const Level& a, const Level& b) { return a.bottom < b.bottom - 1e-12; });
    // Names: floors counted from the ground (B1 below it), parts in order.
    {
        int floor = 0, below = 0;
        for (const Level& l : levels)
            if (l.bottom < rq.ground - tolZ) ++below;
        for (size_t k = 0; k < levels.size(); ++k) {
            Level& l = levels[k];
            if (!l.name.empty()) continue;
            if (by == "part") l.name = "P" + std::to_string(k + 1);
            else if (l.bottom < rq.ground - tolZ) l.name = "B" + std::to_string(below--);
            else if (k + 1 == levels.size() && k > 0 && l.top - l.bottom < 0.5 * storey) l.name = "RF";  // a roof: a slab, a parapet
            else l.name = std::to_string(++floor) + "F";
        }
    }
    // Card 42D: a floor drawn simply (the default by floor): its slab, its outer walls and its large parts (a core, a
    // block); mullions, stairs, columns, partitions and other small pieces left out, so the exploded axon of a detailed
    // building reads like a layers diagram. A floor nothing of which would stay keeps everything.
    std::vector<bool> dropped(step.objects.size(), false);
    if (!stack && by == "floor" && rq.explodeDetail != "full")
        for (Level& l : levels) {
            ON_BoundingBox lb;
            for (size_t i : l.parts) lb.Union(boxes[i]);
            const double lx = lb.m_max.x - lb.m_min.x, ly = lb.m_max.y - lb.m_min.y;
            const double area = std::max(lx * ly, 1e-12), longest = std::max(std::max(lx, ly), 1e-9), edge = 0.02 * longest;
            std::vector<size_t> keep;
            for (size_t i : l.parts) {
                const ON_BoundingBox& b = boxes[i];
                const double dx = b.m_max.x - b.m_min.x, dy = b.m_max.y - b.m_min.y, h = b.m_max.z - b.m_min.z;
                const double plan = dx * dy, side = std::max(dx, dy);
                const bool slab = h < 0.35 * storey && plan >= 0.25 * area;
                const bool outer = side >= 0.3 * longest && (b.m_min.x <= lb.m_min.x + edge || b.m_max.x >= lb.m_max.x - edge ||
                                                             b.m_min.y <= lb.m_min.y + edge || b.m_max.y >= lb.m_max.y - edge);
                const bool large = plan >= 0.03 * area && h >= 0.5 * storey;  // a core, a stair, a block
                const bool marked = !step.objects[i].role.empty();             // a roof garden, a programme: the drawing's point
                if (slab || (outer && h >= 0.2 * storey) || large || marked) keep.push_back(i);
            }
            if (keep.empty()) continue;
            for (size_t i : l.parts)
                if (std::find(keep.begin(), keep.end(), i) == keep.end()) dropped[i] = true;
            l.parts = keep;
        }
    // The gap: times the typical level height (the median).
    std::vector<double> heights;
    for (const Level& l : levels) heights.push_back(std::max(l.top - l.bottom, 1e-9));
    std::sort(heights.begin(), heights.end());
    const double typical = heights[heights.size() / 2];
    const double factor = rq.explodeGap >= 0 ? rq.explodeGap : stack ? st.stackGap : st.explodedGap;
    const double gap = factor * typical;
    for (size_t k = 1; k < levels.size(); ++k) {
        const Level& b = levels[k - 1];
        levels[k].offset = std::max(b.offset, b.top + b.offset + gap - levels[k].bottom);
    }
    std::vector<int> levelOf(step.objects.size(), -1);
    for (size_t k = 0; k < levels.size(); ++k)
        for (size_t i : levels[k].parts) levelOf[i] = int(k);
    // Marks go with the level they stand on (people on a floor, a label at its height); the context and lot stay.
    for (size_t i = 0; i < step.objects.size(); ++i) {
        const DiagramObject& o = step.objects[i];
        if (levelOf[i] >= 0 || !o.geometry || !isMark(o.role) || o.role == "lot") continue;
        ON_BoundingBox b = o.geometry->BoundingBox();
        if (!b.IsValid()) continue;
        const double z = b.m_min.z;
        int best = -1;
        for (size_t k = 0; k < levels.size(); ++k)
            if (levels[k].bottom <= z + tolZ && z <= levels[k].top + tolZ) best = int(k);
        if (best > 0 || (best == 0 && z > levels[0].bottom + tolZ)) levelOf[i] = best;
    }
    for (size_t i = 0; i < step.objects.size(); ++i) {
        DiagramObject o = step.objects[i];
        if (o.role == "previous" || o.role == "removed") continue;  // a step's ghosts: not in a drawing of parts
        if (dropped[i]) continue;                                    // card 42D: a floor drawn simply
        if (stack && isPart(o) && o.role.empty()) {
            const std::string p = diagramProgramOf(o, st);
            if (!p.empty()) o.role = "program:" + p;
        }
        if (levelOf[i] >= 0 && levels[size_t(levelOf[i])].offset > 0 && o.geometry) {
            std::shared_ptr<ON_Geometry> g(o.geometry->Duplicate());
            if (g) {
                g->Translate(ON_3dVector(0, 0, levels[size_t(levelOf[i])].offset));
                o.geometry = g;
            }
        }
        out.objects.push_back(std::move(o));
    }
    if (names)
        for (const Level& l : levels) names->push_back(l.name);
    if (levels.size() < 2 && by != "part") return out;

    // Alignment dashes: each level's plan corners down to the top of the level below (in sight only, drawn later).
    std::vector<std::vector<ON_3dPoint>> levelPts(levels.size());
    for (size_t k = 0; k < levels.size(); ++k)
        for (size_t i : levels[k].parts) {
            auto p = pointsOf(*step.objects[i].geometry);
            levelPts[k].insert(levelPts[k].end(), p.begin(), p.end());
        }
    if (gap > 1e-9)
        for (size_t k = 1; k < levels.size(); ++k) {
            const double z1 = levels[k].bottom + levels[k].offset, z0 = levels[k - 1].top + levels[k - 1].offset;
            if (z1 - z0 < 1e-6 * size) continue;
            for (const ON_2dPoint& c : planCorners(levelPts[k], size)) {
                DiagramObject a;
                a.geometry = std::make_shared<ON_LineCurve>(ON_3dPoint(c.x, c.y, z1), ON_3dPoint(c.x, c.y, z0));
                a.role = "align";
                out.objects.push_back(std::move(a));
            }
        }
    // Names in a column on the left: each at its level's leftmost corner, half way up, moved left along the drawing's x.
    if (rq.partLabels) {
        double colX = 1e300, minX = 1e300, maxX = -1e300;
        std::vector<ON_3dPoint> leftmost(levels.size());
        for (size_t k = 0; k < levels.size(); ++k) {
            double best = 1e300;
            const double zm = (levels[k].bottom + levels[k].top) / 2 + levels[k].offset;
            for (const ON_2dPoint& c : planCorners(levelPts[k], size)) {
                const ON_3dPoint q(c.x, c.y, zm);
                const double x = ON_3dVector(q) * view.right;
                if (x < best) best = x, leftmost[k] = q;
            }
            if (best > 1e299) leftmost[k] = ON_3dPoint(all.m_min.x, all.m_min.y, zm), best = ON_3dVector(leftmost[k]) * view.right;
            colX = std::min(colX, best);
        }
        for (const auto& q : levelPts)
            for (const auto& p : q) {
                const double x = ON_3dVector(p) * view.right;
                minX = std::min(minX, x), maxX = std::max(maxX, x);
            }
        colX -= 0.07 * std::max(maxX - minX, 1e-9);
        for (size_t k = 0; k < levels.size(); ++k) {
            DiagramObject t;
            const ON_3dPoint q = leftmost[k] + view.right * (colX - ON_3dVector(leftmost[k]) * view.right);
            t.geometry = std::make_shared<ON_Point>(q);
            t.role = "tag";
            t.text = levels[k].name;
            out.objects.push_back(std::move(t));
        }
    }
    return out;
}

std::string areaText(double a)
{
    const long long v = std::llround(a);
    std::string s = std::to_string(std::llabs(v)), out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (i && (s.size() - i) % 3 == 0) out += ',';
        out += s[i];
    }
    return v < 0 ? "-" + out : out;
}

// The programme stack's table beside the drawing (card 42B): programme, floor area in m2, floors; a thin bar per
// programme as long as its share; the total.
void stackTable(DiagramTile& tile, const std::vector<DiagramProgramArea>& areas, const DiagramStyle& st, double x0, double x1, double top, double bottom)
{
    if (areas.empty()) return;
    const double rowH = 22, headH = 18;
    const double h = headH + rowH * double(areas.size()) + rowH + 4;
    double y = std::max(top + 4, (top + bottom) / 2 - h / 2);
    const DiagramColor ink = st.color("ink"), ink2 = st.color("ink2");
    const double colArea = x0 + (x1 - x0) * 0.74, colFloors = x1;
    DiagramText head{0, 0, 9, 400, 0.04, ink2};
    DiagramText body{0, 0, 10, 400, 0, ink};
    auto text = [&](const std::string& s, const DiagramText& t, double x, double yy, bool end) {
        DiagramItem it = textItem(s, t, x, yy, "legend");
        it.anchorEnd = end;
        tile.items.push_back(it);
    };
    text("用途", head, x0, y + 11, false);
    text("面积 m²", head, colArea, y + 11, true);
    text("层", head, colFloors, y + 11, true);
    y += headH;
    tile.items.push_back(polylineItem({ON_2dPoint(x0, y), ON_2dPoint(x1, y)}, st.line("table"), "legend", "table"));
    double total = 0, most = 0;
    for (const auto& a : areas) total += a.area, most = std::max(most, a.area);
    for (const auto& a : areas) {
        const DiagramTint* t = tintFor(st, "program:" + a.key);
        const DiagramColor c = t ? t->color : ink2;
        const double op = t ? std::max(t->side, 0.6) : 1;
        const double sw = 9, ty = y + 14;
        tile.items.push_back(polygonItem({ON_2dPoint(x0, ty - sw + 1), ON_2dPoint(x0 + sw, ty - sw + 1), ON_2dPoint(x0 + sw, ty + 1), ON_2dPoint(x0, ty + 1)},
                                         c, op, "legend", "program:" + a.key));
        text(a.labelZh.empty() ? a.key : a.labelZh, body, x0 + sw + 7, ty, false);
        text(areaText(a.area), body, colArea, ty, true);
        text(std::to_string(a.floors), body, colFloors, ty, true);
        if (st.stackBars && most > 0) {
            const double bx = x0 + sw + 7, bw = (colArea - bx) * a.area / most, by = y + rowH - 5;
            tile.items.push_back(polygonItem({ON_2dPoint(bx, by), ON_2dPoint(bx + bw, by), ON_2dPoint(bx + bw, by + 2), ON_2dPoint(bx, by + 2)},
                                             c, std::min(1.0, op + 0.15), "legend", "program:" + a.key));
        }
        y += rowH;
        tile.items.push_back(polylineItem({ON_2dPoint(x0, y), ON_2dPoint(x1, y)}, st.line("table_row"), "legend", "table"));
    }
    DiagramText bold{0, 0, 10, 700, 0.04, ink};
    text("合计", bold, x0, y + 15, false);
    text(areaText(total), bold, colArea, y + 15, true);
}

}  // namespace

std::string diagramKindName(DiagramKind k)
{
    switch (k) {
    case DiagramKind::Exploded: return "exploded";
    case DiagramKind::ProgramStack: return "program_stack";
    case DiagramKind::SectionPerspective: return "section_perspective";
    default: return "steps";
    }
}

std::optional<DiagramKind> diagramKindFromName(const std::string& name)
{
    std::string n;
    for (char c : name)
        if (c != '_' && c != '-' && c != ' ') n += char(std::tolower(static_cast<unsigned char>(c)));
    if (n.empty() || n == "steps" || n == "step") return DiagramKind::Steps;
    if (n == "exploded" || n == "explodedaxon" || n == "explode") return DiagramKind::Exploded;
    if (n == "programstack" || n == "program" || n == "programme" || n == "programmestack" || n == "stack") return DiagramKind::ProgramStack;
    if (n == "sectionperspective" || n == "perspective" || n == "sectionpersp") return DiagramKind::SectionPerspective;
    return std::nullopt;
}

std::string diagramProgramOf(const DiagramObject& o, const DiagramStyle& style)
{
    if (o.role.rfind("program:", 0) == 0) return o.role.substr(8);
    if (!o.role.empty() || o.layer.empty()) return {};
    auto lower = [](std::string s) {
        for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    // The layer's last part ("Building::L3 住宅"), its words.
    std::string name = o.layer;
    if (const size_t p = name.rfind("::"); p != std::string::npos) name = name.substr(p + 2);
    const std::string ln = lower(name);
    std::vector<std::string> words;
    {
        std::string w;
        for (char c : ln) {
            if (c == ' ' || c == '_' || c == '-' || c == '/' || c == ':' || c == '.') {
                if (!w.empty()) words.push_back(w), w.clear();
            } else {
                w += c;
            }
        }
        if (!w.empty()) words.push_back(w);
    }
    for (const auto& [key, t] : style.programs) {
        const std::string label = lower(t.label);
        for (const auto& w : words)
            if (w == key || (!label.empty() && w == label)) return key;
        if (!t.labelZh.empty() && name.find(t.labelZh) != std::string::npos) return key;
    }
    return {};
}

std::vector<DiagramProgramArea> diagramProgramAreas(const DiagramStep& step, const DiagramStyle& style, double metersPerUnit, double floorHeight)
{
    const double mpu = std::max(metersPerUnit, 1e-12);
    const double fh = (floorHeight > 0 ? floorHeight : style.stackFloorHeight) / mpu;  // model units
    std::map<std::string, DiagramProgramArea> by;
    std::map<std::string, std::set<long long>> floorsOf;
    std::map<std::string, std::set<std::string>> namedFloorsOf;  // card 45G
    double base = 1e300;
    for (const auto& o : step.objects)
        if (isPart(o)) base = std::min(base, o.geometry->BoundingBox().m_min.z);
    for (const auto& o : step.objects) {
        if (!isPart(o)) continue;
        const std::string key = diagramProgramOf(o, style);
        if (key.empty()) continue;
        // The plan area: the triangles' area seen from above, halved for a closed object (its top and bottom both count).
        double plan = 0;
        bool closed = false;
        if (const auto* b = ON_Brep::Cast(o.geometry.get())) {
            closed = b->IsSolid();
            const DisplayMesh m = meshBrep(*b);
            for (const auto& f : m.faces)
                for (const std::array<int, 3> t : {std::array<int, 3>{f[0], f[1], f[2]}, std::array<int, 3>{f[0], f[2], f[3]}}) {
                    if (t[1] == t[2]) continue;
                    const ON_3dPoint &A = m.vertices[size_t(t[0])], &B = m.vertices[size_t(t[1])], &C = m.vertices[size_t(t[2])];
                    plan += std::abs(ON_CrossProduct(B - A, C - A).z) / 2;
                }
        } else if (auto g = drawable(o.geometry)) {
            if (const auto* m = ON_Mesh::Cast(g.get())) {
                closed = m->IsClosed();
                for (int fi = 0; fi < m->FaceCount(); ++fi) {
                    const ON_MeshFace& f = m->m_F[fi];
                    for (const std::array<int, 3> t : {std::array<int, 3>{f.vi[0], f.vi[1], f.vi[2]}, std::array<int, 3>{f.vi[0], f.vi[2], f.vi[3]}}) {
                        if (t[1] == t[2]) continue;
                        const ON_3dPoint A(m->m_V[t[0]]), B(m->m_V[t[1]]), C(m->m_V[t[2]]);
                        plan += std::abs(ON_CrossProduct(B - A, C - A).z) / 2;
                    }
                }
            } else if (const auto* b2 = ON_Brep::Cast(g.get())) {
                closed = b2->IsSolid();
                const DisplayMesh m = meshBrep(*b2);
                for (const auto& f : m.faces)
                    for (const std::array<int, 3> t : {std::array<int, 3>{f[0], f[1], f[2]}, std::array<int, 3>{f[0], f[2], f[3]}}) {
                        if (t[1] == t[2]) continue;
                        const ON_3dPoint &A = m.vertices[size_t(t[0])], &B = m.vertices[size_t(t[1])], &C = m.vertices[size_t(t[2])];
                        plan += std::abs(ON_CrossProduct(B - A, C - A).z) / 2;
                    }
            }
        }
        if (closed) plan /= 2;
        const ON_BoundingBox bb = o.geometry->BoundingBox();
        // Card 45G: a part that names its storey is one storey (a 5 m shop floor no longer counts as two).
        const int floors = !o.floor.empty() ? 1 : std::max(1, int(std::lround((bb.m_max.z - bb.m_min.z) / std::max(fh, 1e-12))));
        DiagramProgramArea& a = by[key];
        a.key = key;
        if (const auto it = style.programs.find(key); it != style.programs.end()) a.label = it->second.label, a.labelZh = it->second.labelZh;
        a.area += plan * floors * mpu * mpu;
        if (!o.floor.empty()) {
            namedFloorsOf[key].insert(o.floor);
            continue;
        }
        const long long first = std::llround((bb.m_min.z - base) / std::max(fh, 1e-12));
        for (int k = 0; k < floors; ++k) floorsOf[key].insert(first + k);
    }
    std::vector<DiagramProgramArea> out;
    for (auto& [k, a] : by) {
        a.floors = int(floorsOf[k].size() + namedFloorsOf[k].size());
        out.push_back(a);
    }
    auto rank = [](const std::string& k) {
        int r = 0;
        for (const char* p : {"res", "off", "pub", "com", "edu", "trn", "her"}) {
            if (k == p) return r;
            ++r;
        }
        return 100;
    };
    std::stable_sort(out.begin(), out.end(), [&](const DiagramProgramArea& a, const DiagramProgramArea& b) { return rank(a.key) < rank(b.key); });
    return out;
}

namespace {

}  // namespace

// Tests (tests/test_diagram.cpp): the order of pieces for a set of breps in a view (furthest first), each as its object's
// index x 10 + its tone (0 top, 1 light, 2 dark).
std::vector<int> diagramPieceSourcesInOrder(const std::vector<std::shared_ptr<const ON_Geometry>>& objects, const ON_3dVector& from)
{
    DiagramView dv;
    dv.from = from;
    ON_BoundingBox box;
    for (const auto& g : objects) g->GetBoundingBox(box, true);
    Scene sc;
    sc.view = makeView(dv, diagramStyle(), box);
    const double size = box.Diagonal().Length();
    for (size_t i = 0; i < objects.size(); ++i)
        if (const auto* b = ON_Brep::Cast(objects[i].get()))
            for (const Mesh3& m : meshesOfBrep(*b, size)) addPieces(sc, m, int(i), "subject", 0.7, size);
    std::vector<int> out;
    for (int p : pieceOrder(sc)) out.push_back(sc.pieces[size_t(p)].source * 10 + sc.pieces[size_t(p)].tone);
    return out;
}

std::string diagramTitleFor(DiagramKind kind, const std::string& title)
{
    std::string t = title;
    while (!t.empty() && t.back() == ' ') t.pop_back();
    if (!t.empty() && t != "DIAGRAM  图解" && t != "DIAGRAM 图解" && t != "DIAGRAM") return title;
    switch (kind) {
    case DiagramKind::Exploded: return "EXPLODED AXON  爆炸轴测";
    case DiagramKind::ProgramStack: return "PROGRAMME  功能叠层";
    case DiagramKind::SectionPerspective: return "SECTION  剖透视";
    default: return title;
    }
}

DiagramSheet buildDiagram(const DiagramRequest& request)
{
    DiagramSheet sheet;
    const DiagramStyle& st = request.style ? *request.style : diagramStyle();
    sheet.style = &st;
    // Card 42B: the kind sets the tile (a programme stack's table beside the drawing, a section perspective wider).
    const DiagramKind kind = request.kind;
    sheet.kind = kind;
    const bool exploded = kind == DiagramKind::Exploded || kind == DiagramKind::ProgramStack;
    const bool persp = kind == DiagramKind::SectionPerspective;
    const double reserveRight = kind == DiagramKind::ProgramStack ? st.stackTableWidth : 0;
    const double tileW = persp ? st.tileWidth * st.sectionTileWidth : st.tileWidth + reserveRight;
    const double tileH = persp ? st.tileHeight * st.sectionTileHeight : st.tileHeight;
    const int columns = request.columns > 0 ? request.columns
                        : kind == DiagramKind::Steps || kind == DiagramKind::Exploded
                            ? std::min<int>(st.columns, std::max<int>(1, int(request.steps.size())))
                            : 1;
    const int rows = std::max(1, int((request.steps.size() + size_t(columns) - 1) / size_t(columns)));
    sheet.width = columns * tileW;
    sheet.height = rows * tileH;

    ON_BoundingBox all;
    for (const auto& step : request.steps)
        for (const auto& o : step.objects)
            if (o.geometry && o.role != "context" && (!persp || !isMark(o.role))) o.geometry->GetBoundingBox(all, true);
    DiagramView dv = request.view;
    if (persp && dv.kind != DiagramViewKind::Section) {
        // Through the middle, looking north (as the Section view does without a clipping plane).
        dv.kind = DiagramViewKind::Section;
        dv.section = ON_Plane(all.IsValid() ? all.Center() : ON_3dPoint::Origin, -ON_3dVector::YAxis);
    }
    View view = makeView(dv, st, all);
    if (view.section) view.keeps.push_back(view.keep);
    if (request.clipBelowGround) view.keeps.push_back(ON_PlaneEquation(0, 0, -1, request.ground));
    view.plan = view.forward.z < -0.95;
    if (persp && all.IsValid()) {
        // The eye in front of the cut, centred on it, at a share of the building's height; sizes as at the cut. Nothing
        // past the building's sides or back is drawn (a context street would run off to the vanishing point).
        ON_3dPoint corners[8];
        all.GetCorners(corners);
        double r0 = 1e300, r1 = -1e300, f1 = -1e300;
        for (const ON_3dPoint& c : corners) {
            const double r = ON_3dVector(c) * view.right, f = ON_3dVector(c) * view.forward;
            r0 = std::min(r0, r), r1 = std::max(r1, r), f1 = std::max(f1, f);
        }
        const double width = r1 - r0, height = std::max(all.m_max.z - request.ground, 1e-9);
        ON_3dPoint c = all.Center();
        c = c - view.forward * ((ON_3dVector(c) - ON_3dVector(view.plane.origin)) * view.forward);  // onto the cut
        const double D = st.sectionDistance * std::max(width, height);
        view.perspective = true;
        view.eye = c - view.forward * D;
        view.eye.z = request.ground + st.sectionEyeHeight * height;
        view.focal = D;
        const double m = 0.12 * width;
        const ON_3dVector R = view.right, F = view.forward;
        view.keeps.push_back(ON_PlaneEquation(R.x, R.y, R.z, -(r1 + m)));
        view.keeps.push_back(ON_PlaneEquation(-R.x, -R.y, -R.z, r0 - m));
        view.keeps.push_back(ON_PlaneEquation(F.x, F.y, F.z, -(f1 + 0.05 * D)));
    }
    sheet.viewRight = view.right, sheet.viewUp = view.up, sheet.viewForward = view.forward;  // card 41D
    double tol = 1e-3;
    if (all.IsValid()) tol = std::max(1e-6, 1e-5 * all.Diagonal().Length());

    std::vector<TileRaw> raws;
    ON_BoundingBox box;
    for (size_t si = 0; si < request.steps.size(); ++si) {
        const DiagramStep& step = request.steps[si];
        if (persp) raws.push_back(drawSectionPerspective(step, view, st, tol, request.ground, request.metersPerUnit, sheet.notes));
        else if (exploded)
            // Pulled apart, a figure inside a floor is behind the floor above: left out (drawn on top it would float).
            raws.push_back(drawStep(explodeStep(step, request, st, kind == DiagramKind::ProgramStack, view, si == 0 ? &sheet.partNames : nullptr), view, st,
                                    tol, request.ground, request.metersPerUnit, sheet.notes, false));
        else
            raws.push_back(drawStep(step, view, st, tol, request.ground, request.metersPerUnit, sheet.notes, st.hiddenFiguresOnTop, true,
                                    request.materials && !st.materials.patterns.empty()));
        if (raws.back().box.IsValid()) box.Union(raws.back().box);
    }
    const double areaW = tileW - 2 * st.marginSide - reserveRight;
    const double areaTop = st.marginTop, areaBottom = tileH - st.band - st.marginBottom;
    const double areaH = std::max(1.0, areaBottom - areaTop);
    double s = 1;
    ON_2dPoint from(0, 0);
    if (box.IsValid()) {
        const double w = std::max(box.m_max.x - box.m_min.x, 1e-9), h = std::max(box.m_max.y - box.m_min.y, 1e-9);
        s = std::min(areaW / w, areaH / h);
        from = ON_2dPoint((box.m_min.x + box.m_max.x) / 2, (box.m_min.y + box.m_max.y) / 2);
    }
    sheet.viewFrom = from;  // card 41D
    // Arrows, sun and figures reach past the points they stand on: shrink until the whole drawing clears the band.
    for (int pass = 0; pass < 4; ++pass) {
        sheet.tiles.clear();
        sheet.scale = s;
        for (size_t i = 0; i < raws.size(); ++i) {
            DiagramTile tile;
            tile.index = int(i);
            tile.x = double(int(i) % columns) * tileW;
            tile.y = double(int(i) / columns) * tileH;
            tile.w = tileW;
            tile.h = tileH;
            tile.drawingBottom = tile.y + tileH - st.band;
            const ON_2dPoint to(tile.x + (tileW - reserveRight) / 2, tile.y + (areaTop + areaBottom) / 2);
            tile.viewTo = to;  // card 41D
            size_t nextHatch = 0, hatchSegments = 0;
            for (size_t ii = 0; ii < raws[i].items.size(); ++ii) {
                DiagramItem it = raws[i].items[ii];
                placeItem(it, s, from, to);
                // Line weights and dashes as the style draws them at its drawing scale (the seams stay hairlines).
                if (it.stroke && !(it.strokeColor == it.fillColor && it.fill)) {
                    it.width *= st.drawScale;
                    for (double& d : it.dash) d *= st.drawScale;
                }
                tile.items.push_back(std::move(it));
                // Card 65D: the materials of the faces just filled, in their planes, now that the scale is known.
                while (nextHatch < raws[i].hatches.size() && raws[i].hatches[nextHatch].after == ii) {
                    const auto& h = raws[i].hatches[nextHatch++];
                    const double far = raws[i].hatchFar > raws[i].hatchNear ? (h.depth - raws[i].hatchNear) / (raws[i].hatchFar - raws[i].hatchNear) : 0;
                    for (DiagramItem& hi : diagram_detail::hatchItems(h, st, s, std::clamp(far, 0.0, 1.0), hatchSegments)) {
                        placeItem(hi, s, from, to);
                        hi.width *= st.drawScale;
                        tile.items.push_back(std::move(hi));
                    }
                }
            }
            // Marks: lot lines are placed already; sun light under the icon, arrows, figures last.
            std::vector<const MarkRaw*> order;
            for (const auto& m : raws[i].marks) order.push_back(&m);
            auto rank = [](const std::string& r) {
                if (r == "sun_light" || isContour(r)) return 0;
                if (r == "drop" || r == "guide") return 1;
                if (r == "sun_icon") return 2;
                if (r == "person" || r == "tree") return 4;
                return 3;
            };
            std::stable_sort(order.begin(), order.end(), [&](const MarkRaw* a, const MarkRaw* b) { return rank(a->role) < rank(b->role); });
            for (const MarkRaw* m : order) {
                const size_t first = tile.items.size();
                drawMark(*m, st, s, from, to, tile.items);
                for (size_t k = first; k < tile.items.size(); ++k) tile.items[k].source = m->source;  // card 44G
                if (m->fade > 0)  // card 42B: a far figure in a section perspective, paler
                    for (size_t k = first; k < tile.items.size(); ++k) {
                        DiagramItem& it = tile.items[k];
                        it.fillColor = blend(it.fillColor, st.color("paper"), m->fade);
                        it.strokeColor = blend(it.strokeColor, st.color("paper"), m->fade);
                    }
            }
            // Card 42B: the parts' names in one column, its left edge where the widest one starts.
            {
                double left = 1e300;
                for (const auto& it : tile.items)
                    if (it.role == "tag" && it.kind == DiagramItem::Kind::Text) left = std::min(left, it.box().m_min.x);
                for (auto& it : tile.items)
                    if (it.role == "tag" && it.kind == DiagramItem::Kind::Text) it.anchorEnd = false, it.center.x = left;
            }
            // The same-colour seam strokes stay hairlines whatever the scale.
            for (auto& it : tile.items)
                if (it.kind == DiagramItem::Kind::Polygon && it.stroke && it.strokeColor == it.fillColor && it.width == 0.35) it.width = 0.6;
            // The text band.
            const DiagramStep& step = request.steps[i];
            char num[8];
            std::snprintf(num, sizeof num, "%02d", step.number > 0 ? step.number : int(i) + 1);
            tile.number = num;
            // Card 45G: an exploded axon, programme stack or section perspective left with the generic title gets its
            // kind's title ("DIAGRAM  图解" read as a placeholder on a finished sheet).
            const std::string title = diagramTitleFor(kind, step.title);
            tile.title = title;
            tile.caption = step.caption;
            const double bottom = tile.y + tileH;
            if (st.drawNumber) tile.items.push_back(textItem(tile.number, st.number, tile.x + st.number.x, bottom - st.number.yFromBottom, "text"));
            tile.items.push_back(textItem(title, st.title, tile.x + st.title.x, bottom - st.title.yFromBottom, "text"));
            tile.items.push_back(textItem(step.caption, st.caption, tile.x + st.caption.x, bottom - st.caption.yFromBottom, "text"));
            // Legend: the programme colours used in this tile, right-aligned on the caption's line, in the style's order
            // (card 41C: housing, office, public, retail ... landscape last, as the grammar lists them).
            {
                auto rankOf = [&](const std::string& k) {
                    if (k == "landscape") return 1000;
                    int r = 0;
                    for (const char* p : {"res", "off", "pub", "com", "edu", "trn", "her"}) {
                        if (k == p) return r;
                        ++r;
                    }
                    return 500;
                };
                std::stable_sort(raws[i].programs.begin(), raws[i].programs.end(),
                                 [&](const std::string& a, const std::string& b) { return rankOf(a) < rankOf(b); });
            }
            if (step.legend && kind != DiagramKind::ProgramStack && !raws[i].programs.empty()) {  // 42B: the stack has its table
                double x = tile.x + tileW - st.legendRight;
                const double y = bottom - st.legendYFromBottom;
                const size_t firstLegend = tile.items.size();
                for (auto k = raws[i].programs.rbegin(); k != raws[i].programs.rend(); ++k) {
                    const DiagramTint* t = tintFor(st, *k == "landscape" ? "landscape" : "program:" + *k);
                    if (!t) continue;
                    DiagramText lt{0, 0, st.legendSize, 400, 0, st.color("ink2")};
                    DiagramItem label = textItem(t->labelZh, lt, x, y, "legend");
                    label.anchorEnd = true;
                    const ON_BoundingBox lb = label.box();
                    const double lw = lb.m_max.x - lb.m_min.x;
                    const double sx = x - lw - 4 - st.legendSwatch;
                    DiagramItem sw = polygonItem({ON_2dPoint(sx, y - st.legendSwatch + 1), ON_2dPoint(sx + st.legendSwatch, y - st.legendSwatch + 1),
                                                  ON_2dPoint(sx + st.legendSwatch, y + 1), ON_2dPoint(sx, y + 1)},
                                                 t->color, *k == "landscape" ? t->side : std::max(t->side, 0.6), "legend", "program:" + *k);
                    tile.items.push_back(sw);
                    tile.items.push_back(label);
                    tile.legend.push_back(*k);
                    x = sx - st.legendGap;
                }
                // Clear of the caption: else on the title's line, else on a line of its own under the caption.
                auto right = [&](size_t idx) { return tile.items[idx].box().m_max.x; };
                const double legendLeft = x + st.legendGap;
                const size_t title = firstLegend - 2, caption = firstLegend - 1;
                double dy = 0;
                if (right(caption) + 10 > legendLeft) {
                    if (right(title) + 10 < legendLeft) dy = (bottom - st.title.yFromBottom) - y;
                    else dy = st.caption.size + 6;
                }
                if (dy != 0)
                    for (size_t k = firstLegend; k < tile.items.size(); ++k) {
                        for (auto& r : tile.items[k].rings)
                            for (auto& p : r) p.y += dy;
                        tile.items[k].center.y += dy;
                    }
            }
            sheet.tiles.push_back(std::move(tile));
        }
        // Does the drawing clear the band and stay inside its tile? If not, shrink by what sticks out.
        double worst = 1;
        for (const auto& tile : sheet.tiles) {
            ON_BoundingBox b;
            for (const auto& it : tile.items)
                if (it.layer != "text" && it.layer != "legend") b.Union(it.box());
            if (!b.IsValid()) continue;
            const double cy = tile.y + (areaTop + areaBottom) / 2, cx = tile.x + (tileW - reserveRight) / 2;
            const double limBottom = tile.drawingBottom - st.ruleTextGap;
            auto need = [&](double reach, double allowed) { return reach > allowed && reach > 1e-9 ? allowed / reach : 1.0; };
            worst = std::min(worst, need(b.m_max.y - cy, limBottom - cy));
            worst = std::min(worst, need(cy - b.m_min.y, cy - (tile.y + 2)));
            worst = std::min(worst, need(b.m_max.x - cx, tile.x + tileW - reserveRight - 4 - cx));
            worst = std::min(worst, need(cx - b.m_min.x, cx - (tile.x + 4)));
        }
        if (worst >= 0.999) break;
        s *= worst * 0.98;
    }
    // Card 42B: the programme stack's table, in the room kept on the right.
    if (kind == DiagramKind::ProgramStack)
        for (size_t i = 0; i < sheet.tiles.size(); ++i) {
            DiagramTile& tile = sheet.tiles[i];
            const auto areas = diagramProgramAreas(request.steps[i], st, request.metersPerUnit, request.floorHeight);
            if (i == 0) sheet.programAreas = areas;
            stackTable(tile, areas, st, tile.x + tileW - reserveRight + 6, tile.x + tileW - st.marginSide * 0.7, tile.y + areaTop,
                       tile.y + areaBottom);
            for (const auto& a : areas) tile.legend.push_back(a.key);
        }
    return sheet;
}

// Card 41D: a model point on a tile, as buildDiagram placed everything.
ON_2dPoint DiagramSheet::project(const DiagramTile& tile, const ON_3dPoint& p) const
{
    const ON_3dVector q(p.x, p.y, p.z);
    const ON_2dPoint a(q * viewRight, -(q * viewUp));
    return ON_2dPoint(tile.viewTo.x + scale * (a.x - viewFrom.x), tile.viewTo.y + scale * (a.y - viewFrom.y));
}

double DiagramSheet::depth(const ON_3dPoint& p) const { return ON_3dVector(p.x, p.y, p.z) * viewForward; }

// ---------------------------------------------------------------- SVG

namespace {

std::string esc(const std::string& s)
{
    std::string o;
    for (char c : s) {
        if (c == '&') o += "&amp;";
        else if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else if (c == '"') o += "&quot;";
        else o += c;
    }
    return o;
}

std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", v);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s == "-0") s = "0";
    return s;
}

std::string pathData(const std::vector<std::vector<ON_2dPoint>>& rings, bool close)
{
    std::string d;
    for (const auto& r : rings) {
        for (size_t i = 0; i < r.size(); ++i) d += (i ? "L" : "M") + num(r[i].x) + " " + num(r[i].y);
        if (close) d += "Z";
    }
    return d;
}

std::string paintAttrs(const DiagramItem& it)
{
    std::string a;
    a += " fill=\"" + (it.fill ? it.fillColor.hex() : std::string("none")) + "\"";
    if (it.fill && it.fillOpacity < 1) a += " fill-opacity=\"" + num(it.fillOpacity) + "\"";
    if (it.stroke) {
        a += " stroke=\"" + it.strokeColor.hex() + "\" stroke-width=\"" + num(it.width) + "\"";
        if (it.strokeOpacity < 1) a += " stroke-opacity=\"" + num(it.strokeOpacity) + "\"";
        if (!it.dash.empty()) {
            a += " stroke-dasharray=\"";
            for (size_t i = 0; i < it.dash.size(); ++i) a += (i ? " " : "") + num(it.dash[i]);
            a += "\"";
        }
        a += it.round ? " stroke-linecap=\"round\" stroke-linejoin=\"round\"" : " stroke-linejoin=\"round\"";
    }
    if (it.opacity < 1) a += " opacity=\"" + num(it.opacity) + "\"";
    return a;
}

}  // namespace

std::string diagramSvg(const DiagramSheet& sheet)
{
    const DiagramStyle& st = sheet.style ? *sheet.style : diagramStyle();
    std::ostringstream o;
    o << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " << num(sheet.width) << " " << num(sheet.height)
      << "\" width=\"" << num(sheet.width) << "\" height=\"" << num(sheet.height) << "\">\n";
    o << "<!-- Sophicfire diagram, style " << esc(st.name) << " (" << esc(st.nameZh) << ") -->\n";
    o << "<rect width=\"100%\" height=\"100%\" fill=\"" << st.color("paper").hex() << "\"/>\n";
    const std::string fonts = "'" + st.fontLatin + "', '" + st.fontCjk + "', " + st.fontFallback;
    for (const auto& tile : sheet.tiles) {
        o << "<g id=\"tile-" << tile.number << "\">\n";
        std::string layer;
        bool open = false;
        for (const auto& it : tile.items) {
            if (it.layer != layer || !open) {
                if (open) o << "</g>\n";
                layer = it.layer;
                o << "<g class=\"" << esc(layer) << "\">\n";
                open = true;
            }
            switch (it.kind) {
            case DiagramItem::Kind::Polygon:
                o << "<path d=\"" << pathData(it.rings, true) << "\" fill-rule=\"evenodd\"" << paintAttrs(it) << "/>\n";
                break;
            case DiagramItem::Kind::Polyline:
                o << "<path d=\"" << pathData(it.rings, false) << "\"" << paintAttrs(it) << "/>\n";
                break;
            case DiagramItem::Kind::Circle:
                o << "<circle cx=\"" << num(it.center.x) << "\" cy=\"" << num(it.center.y) << "\" r=\"" << num(it.radius) << "\""
                  << paintAttrs(it) << "/>\n";
                break;
            case DiagramItem::Kind::Text:
                if (it.text.empty()) break;
                o << "<text x=\"" << num(it.center.x) << "\" y=\"" << num(it.center.y) << "\" font-family=\"" << esc(fonts)
                  << "\" font-size=\"" << num(it.size) << "\" font-weight=\"" << int(it.weight) << "\"";
                if (it.letterSpacing > 0) o << " letter-spacing=\"" << num(it.letterSpacing) << "\"";
                if (it.anchorEnd) o << " text-anchor=\"end\"";
                o << " fill=\"" << it.fillColor.hex() << "\">"
                  << esc(it.text) << "</text>\n";
                break;
            }
        }
        if (open) o << "</g>\n";
        o << "</g>\n";
    }
    o << "</svg>\n";
    return o.str();
}

// ---------------------------------------------------------------- checks

namespace {

// Card 44G: the tile's paint at a point, composited in drawing order as the picture is (text left out: it is checked
// for overlaps on its own). `skip`: leave out the items of that object; `top`: the object whose item was painted last
// there (-2: the paper, -1: an item of no single object).
struct Paint {
    double r = 255, g = 255, b = 255;
};

bool insideRings(const std::vector<std::vector<ON_2dPoint>>& rings, const ON_2dPoint& p)
{
    bool in = false;
    for (const auto& r : rings)
        for (size_t i = 0, j = r.size() ? r.size() - 1 : 0; i < r.size(); j = i++)
            if (((r[i].y > p.y) != (r[j].y > p.y)) && p.x < (r[j].x - r[i].x) * (p.y - r[i].y) / (r[j].y - r[i].y) + r[i].x) in = !in;
    return in;
}

double nearRing(const std::vector<ON_2dPoint>& l, const ON_2dPoint& p, bool closed)
{
    double best = distanceToPolyline(p, l);
    if (closed && l.size() > 2) best = std::min(best, distanceToPolyline(p, {l.back(), l.front()}));
    return best;
}

struct TilePaint {
    const DiagramTile& tile;
    DiagramColor paper;
    std::vector<ON_BoundingBox> boxes;
    TilePaint(const DiagramTile& t, const DiagramColor& p) : tile(t), paper(p)
    {
        for (const auto& it : t.items) {
            ON_BoundingBox b = it.box();
            if (b.IsValid() && it.stroke) {
                const double w = 0.5 * it.width + 0.5;
                b.m_min.x -= w, b.m_min.y -= w, b.m_max.x += w, b.m_max.y += w;
            }
            boxes.push_back(b);
        }
    }
    Paint at(const ON_2dPoint& p, int skip, int* top = nullptr, std::string* topRole = nullptr) const
    {
        Paint c{double(paper.r), double(paper.g), double(paper.b)};
        auto over = [&](const DiagramColor& k, double a) {
            a = std::clamp(a, 0.0, 1.0);
            c.r = c.r * (1 - a) + k.r * a, c.g = c.g * (1 - a) + k.g * a, c.b = c.b * (1 - a) + k.b * a;
        };
        if (top) *top = -2;
        for (size_t i = 0; i < tile.items.size(); ++i) {
            const DiagramItem& it = tile.items[i];
            if (it.kind == DiagramItem::Kind::Text || (skip >= 0 && it.source == skip)) continue;
            const ON_BoundingBox& b = boxes[i];
            if (!b.IsValid() || p.x < b.m_min.x || p.x > b.m_max.x || p.y < b.m_min.y || p.y > b.m_max.y) continue;
            bool hit = false;
            double duty = 1;
            if (!it.dash.empty()) {  // a dashed line: as see-through as its gaps
                double on = 0, tot = 0;
                for (size_t k = 0; k < it.dash.size(); ++k) on += k % 2 ? 0 : it.dash[k], tot += it.dash[k];
                duty = tot > 0 ? on / tot : 1;
            }
            const bool seam = it.fill && it.stroke && it.strokeColor == it.fillColor;
            if (it.kind == DiagramItem::Kind::Circle) {
                const double d = p.DistanceTo(it.center);
                if (it.fill && d <= it.radius) over(it.fillColor, it.fillOpacity * it.opacity), hit = true;
                if (it.stroke && std::abs(d - it.radius) <= 0.5 * it.width + 0.25) over(it.strokeColor, it.strokeOpacity * it.opacity * duty), hit = true;
            } else {
                const bool closed = it.kind == DiagramItem::Kind::Polygon;
                if (closed && it.fill && insideRings(it.rings, p)) over(it.fillColor, it.fillOpacity * it.opacity), hit = true;
                if (it.stroke && !seam)
                    for (const auto& r : it.rings)
                        if (nearRing(r, p, closed) <= 0.5 * it.width + 0.25) {
                            over(it.strokeColor, it.strokeOpacity * it.opacity * duty), hit = true;
                            break;
                        }
            }
            if (hit && top) *top = it.source;
            if (hit && topRole) *topRole = it.role;
        }
        return c;
    }
};

// Points on what an item paints: a grid inside a polygon, points along lines, a circle's middle.
void samplesOf(const DiagramItem& it, std::vector<ON_2dPoint>& fills, std::vector<ON_2dPoint>& strokes)
{
    if (it.kind == DiagramItem::Kind::Text) return;
    if (it.kind == DiagramItem::Kind::Circle) {
        (it.fill ? fills : strokes).push_back(it.fill ? it.center : it.center + ON_2dVector(it.radius, 0));
        if (it.fill && it.radius > 2)
            for (int k = 0; k < 4; ++k) fills.push_back(it.center + ON_2dVector(std::cos(k * ON_PI / 2), std::sin(k * ON_PI / 2)) * (0.6 * it.radius));
        return;
    }
    const bool seam = it.fill && it.stroke && it.strokeColor == it.fillColor;
    if (it.kind == DiagramItem::Kind::Polygon && it.fill) {
        const ON_BoundingBox b = it.box();
        if (b.IsValid())
            for (int i = 0; i < 7; ++i)
                for (int j = 0; j < 7; ++j) {
                    const ON_2dPoint q(b.m_min.x + (i + 0.5) / 7 * (b.m_max.x - b.m_min.x), b.m_min.y + (j + 0.5) / 7 * (b.m_max.y - b.m_min.y));
                    if (insideRings(it.rings, q)) fills.push_back(q);
                }
    }
    if (it.stroke && !seam)
        for (const auto& r : it.rings)
            for (size_t k = 0; k + 1 < r.size(); ++k)
                for (int t = 0; t < 4; ++t) strokes.push_back(r[k] + (r[k + 1] - r[k]) * ((t + 0.5) / 4));
}

std::string objectWords(const DiagramObject& o, int index)
{
    std::string kind = "object";
    if (ON_Curve::Cast(o.geometry.get())) kind = "curve";
    else if (ON_Point::Cast(o.geometry.get())) kind = "point";
    else if (const auto* b = ON_Brep::Cast(o.geometry.get())) kind = b->IsSolid() ? "solid" : "surface";
    else if (ON_Extrusion::Cast(o.geometry.get())) kind = "solid";
    else if (ON_Mesh::Cast(o.geometry.get()) || ON_SubD::Cast(o.geometry.get())) kind = "mesh";
    char b[160];
    if (o.id) std::snprintf(b, sizeof b, "object %llu (a %s, role %s)", (unsigned long long)o.id, kind.c_str(), o.role.empty() ? "plain" : o.role.c_str());
    else std::snprintf(b, sizeof b, "the tile's object #%d (a %s, role %s, made by the diagram)", index, kind.c_str(), o.role.empty() ? "plain" : o.role.c_str());
    return b;
}

bool massRole(const std::string& r)
{
    return r.empty() || r == "operated" || r == "sun" || r == "landscape" || r == "water" || r.rfind("program:", 0) == 0;
}

}  // namespace

// Card 44G: is every object with a role seen on its tile? Appends problems (and notes) to `c`.
static void checkSeen(const DiagramSheet& sheet, const DiagramRequest& request, DiagramCheck& c)
{
    const DiagramStyle& st = sheet.style ? *sheet.style : diagramStyle();
    const double minDiff = 30;  // of 255, the largest channel's change: about what an eye picks out on a sheet
    for (size_t ti = 0; ti < sheet.tiles.size() && ti < request.steps.size(); ++ti) {
        const DiagramTile& tile = sheet.tiles[ti];
        const DiagramStep& step = request.steps[ti];
        const TilePaint paint(tile, st.color("paper"));
        std::map<int, std::vector<size_t>> bySource;
        for (size_t i = 0; i < tile.items.size(); ++i)
            if (tile.items[i].source >= 0) bySource[tile.items[i].source].push_back(i);
        for (size_t k = 0; k < step.objects.size(); ++k) {
            const DiagramObject& o = step.objects[k];
            const std::string& r = o.role;
            if (!o.geometry || r == "hidden" || r == "context" || r == "previous" || r == "label" || r == "tag" || r == "align" || r == "joint") continue;  // 46C: joints are faint on purpose
            if (ON_ClippingPlaneSurface::Cast(o.geometry.get())) continue;
            const bool mass = massRole(r);
            if (mass && r.empty()) continue;  // a plain mass behind another is as the eye sees it
            // What the storyboard made itself (no document id: a laid-open face, the part taken off, a press arrow) is drawn
            // where it is; a laid-open courtyard wall facing away or behind the front wing is meant to be out of sight.
            if (o.id == 0) continue;
            const std::string who = "tile " + tile.number + ": " + objectWords(o, int(k));
            const auto own = bySource.find(int(k));
            if (own == bySource.end()) {
                if (r == "person" || r == "tree") {
                    c.notes.push_back(who + " stands behind a mass and is not drawn (as the grammar leaves it out); move it into sight to show it.");
                    continue;
                }
                std::string fix;
                if (mass && (ON_Curve::Cast(o.geometry.get()) || ON_Point::Cast(o.geometry.get())))
                    fix = " Only solids, surfaces and meshes take a mass role: give a curve the role lot (a site's outline), guide or drop "
                          "(a line), arrow or arrow_red; or make a surface from it first (PlanarSrf, ExtrudeCrv).";
                else if (!mass && !ON_Curve::Cast(o.geometry.get()) && !ON_Point::Cast(o.geometry.get()) && r != "removed")
                    fix = " The role " + r + " is drawn from a curve or a point: give it a curve (an arrow's line from tail to head) or a point.";
                else if (mass)
                    fix = " It is out of sight from this view (facing away, or below the ground): draw from another view, or check where it is.";
                else fix = " Check its role and geometry.";
                c.problems.push_back(who + " draws nothing." + fix);
                c.allSeen = false;
                continue;
            }
            // A programme or landscape tint behind another building is as the eye sees a group of buildings; this step's
            // own object (operated) and the marks must be seen.
            if (mass && r != "operated") continue;
            std::vector<ON_2dPoint> fills, strokes;
            for (size_t i : own->second) samplesOf(tile.items[i], fills, strokes);
            auto thin = [](std::vector<ON_2dPoint>& v, size_t n) {
                if (v.size() <= n) return;
                std::vector<ON_2dPoint> w;
                for (size_t i = 0; i < n; ++i) w.push_back(v[i * v.size() / n]);
                v.swap(w);
            };
            thin(fills, 60), thin(strokes, 60);
            // Seen where the picture with it differs from the picture without it; covered where something drawn later
            // paints over it; else what lies under it is the colour it is drawn in.
            std::map<int, int> under, coverBy;
            std::map<int, std::string> roleOf;
            auto share = [&](const std::vector<ON_2dPoint>& pts, double& seen) {
                if (pts.empty()) return false;
                int n = 0;
                for (const ON_2dPoint& p : pts) {
                    int topAll = -2, topWithout = -2;
                    std::string roleAll, roleWithout;
                    const Paint a = paint.at(p, -1, &topAll, &roleAll);
                    const Paint b = paint.at(p, int(k), &topWithout, &roleWithout);
                    const double d = std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)});
                    if (d >= minDiff) ++n;
                    else if (topAll != int(k)) ++coverBy[topAll], roleOf[topAll] = roleAll;
                    else ++under[topWithout], roleOf[topWithout] = roleWithout;
                }
                seen = double(n) / double(pts.size());
                return true;
            };
            double sf = 0, ss = 0;
            const bool hf = share(fills, sf), hs = share(strokes, ss);
            const double seen = std::max(hf ? sf : 0.0, hs ? ss : 0.0);
            if (seen >= 0.25) continue;
            auto most = [](const std::map<int, int>& m) {
                int best = -3, n = 0;
                for (const auto& [s, cnt] : m)
                    if (cnt > n) n = cnt, best = s;
                return std::pair<int, int>{best, n};
            };
            const auto [cov, nc] = most(coverBy);
            const auto [und, nu] = most(under);
            auto name = [&](int s) {
                if (s >= 0 && size_t(s) < step.objects.size()) return objectWords(step.objects[size_t(s)], s);
                if (s == -2) return std::string("the paper");
                return std::string("the masses' lines");
            };
            char pct[16];
            std::snprintf(pct, sizeof pct, "%d%%", int(std::lround(seen * 100)));
            std::string what;
            if (nc >= nu && nc > 0 && (r == "lot" || r == "guide" || r == "drop" || isContour(r))) continue;  // ground lines under a mass: as seen
            if (nc >= nu && nc > 0) {
                what = " is covered: " + name(cov) + " is drawn over it (" + pct + " of it shows). Move it clear of that, or draw from another view.";
            } else {
                const std::string ur = roleOf[und];
                const bool redOnRed = (r == "arrow_red" || r == "operated" || r == "removed" || r == "lot") &&
                                      (ur == "operated" || ur == "arrow_red" || ur == "lot" || ur == "removed");
                what = std::string(" can hardly be seen: it is drawn in nearly the colour of what lies under it, ") + name(und) + " (" + pct +
                       " of it stands out).";
                if (redOnRed && r == "arrow_red") what += " Red on red: use role arrow (the black arrow) or move it off the red faces.";
                else if (redOnRed) what += " Red on red: move it off this step's red, or make one of them plain.";
                else what += " Move it onto a plainer part of the drawing, or give it another role.";
            }
            if (mass && nc < nu) continue;  // red beside red (a wing and its new roof) is the drawing's business, not hidden
            c.problems.push_back(who + what);
            c.allSeen = false;
        }
    }
}

DiagramCheck checkDiagram(const DiagramSheet& sheet, const DiagramRequest* request)
{
    DiagramCheck c;
    const DiagramStyle& st = sheet.style ? *sheet.style : diagramStyle();
    const DiagramColor red = st.color("op");
    for (const auto& tile : sheet.tiles) {
        for (const auto& it : tile.items) {
            if (it.layer == "text" || it.layer == "legend") continue;
            const ON_BoundingBox b = it.box();
            if (b.IsValid() && b.m_max.y > tile.drawingBottom - st.ruleTextGap + 1e-6) {
                if (c.textBandClear) {
                    char buf[160];
                    std::snprintf(buf, sizeof buf, "tile %s: the drawing reaches into the text band (%.1f past its top)",
                                  tile.number.c_str(), b.m_max.y - (tile.drawingBottom - st.ruleTextGap));
                    c.problems.push_back(buf);
                }
                c.textBandClear = false;
            }
            // Red (as a fill, or a solid red line) only on what this step operates on; removed ones are red dashes and a
            // faint red, distributed arrows red too.
            const bool redFill = it.fill && it.fillColor == red && it.fillOpacity > 0.3;
            const bool redLine = it.stroke && it.strokeColor == red && it.dash.empty();
            if ((redFill || redLine) && it.role != "operated" && it.role != "arrow_red" && it.role != "fails" &&  // 42A: what fails a check
                !(it.role == "lot" && it.layer == "mark")) {  // 44G: the site step's lot
                if (c.redOnlyOperated) c.problems.push_back("tile " + tile.number + ": red used on something that is not this step's object");
                c.redOnlyOperated = false;
            }
        }
        // Text over text (a long caption under the legend).
        std::vector<ON_BoundingBox> texts;
        for (const auto& it : tile.items)
            if ((it.layer == "text" || it.layer == "legend") && it.kind == DiagramItem::Kind::Text && !it.text.empty()) texts.push_back(it.box());
        for (size_t a = 0; a < texts.size(); ++a)
            for (size_t b = a + 1; b < texts.size(); ++b) {
                const ON_BoundingBox &A = texts[a], &B = texts[b];
                if (A.m_min.x < B.m_max.x - 1 && B.m_min.x < A.m_max.x - 1 && A.m_min.y < B.m_max.y - 1 && B.m_min.y < A.m_max.y - 1) {
                    c.problems.push_back("tile " + tile.number + ": two texts overlap");
                    c.textBandClear = false;
                    a = texts.size();
                    break;
                }
            }
        // Titles must not overlap the drawing: text items lie below drawingBottom.
        for (const auto& it : tile.items)
            if (it.layer == "text" && !it.text.empty() && it.box().m_min.y < tile.drawingBottom - 1e-6) {
                c.problems.push_back("tile " + tile.number + ": text placed above the band");
                c.textBandClear = false;
            }
    }
    // Figures standing on something: a person or a tree point must lie on the ground or on a face's top.
    if (request) {
        for (size_t i = 0; i < request->steps.size(); ++i) {
            std::vector<const ON_Brep*> breps;
            for (const auto& o : request->steps[i].objects)
                if (const auto* b = ON_Brep::Cast(o.geometry.get())) breps.push_back(b);
            for (const auto& o : request->steps[i].objects) {
                if (o.role != "person" && o.role != "tree") continue;
                const auto* p = ON_Point::Cast(o.geometry.get());
                if (!p) continue;
                const double tolFig = st.ruleFiguresOnGround / std::max(request->metersPerUnit, 1e-12);
                bool on = std::abs(p->point.z - request->ground) <= tolFig;
                // On a floor: right above a face turned up (a triangle of its mesh), within the tolerance.
                for (const ON_Brep* b : breps) {
                    if (on) break;
                    const DisplayMesh m = meshBrep(*b);
                    for (const auto& f : m.faces) {
                        if (on) break;
                        for (const std::array<int, 3> t : {std::array<int, 3>{f[0], f[1], f[2]}, std::array<int, 3>{f[0], f[2], f[3]}}) {
                            const ON_3dPoint &A = m.vertices[size_t(t[0])], &B = m.vertices[size_t(t[1])], &C = m.vertices[size_t(t[2])];
                            ON_3dVector n = ON_CrossProduct(B - A, C - A);
                            if (n.Length() < 1e-300 || std::abs(n.z) < 0.5 * n.Length()) continue;
                            const double det = (B.x - A.x) * (C.y - A.y) - (C.x - A.x) * (B.y - A.y);
                            const double l1 = ((p->point.x - A.x) * (C.y - A.y) - (C.x - A.x) * (p->point.y - A.y)) / det;
                            const double l2 = ((B.x - A.x) * (p->point.y - A.y) - (p->point.x - A.x) * (B.y - A.y)) / det;
                            if (l1 < -1e-9 || l2 < -1e-9 || l1 + l2 > 1 + 1e-9) continue;
                            const double z = A.z + l1 * (B.z - A.z) + l2 * (C.z - A.z);
                            if (std::abs(z - p->point.z) <= tolFig) on = true;
                        }
                    }
                }
                if (!on) {
                    char buf[120];
                    std::snprintf(buf, sizeof buf, "tile %02d: a %s floats (not on the ground or a floor)", int(i) + 1, o.role.c_str());
                    c.problems.push_back(buf);
                    c.figuresOnGround = false;
                }
            }
        }
        // Card 41C: across a set, objects from the document (with ids) tell what changed from one tile to the next.
        auto isMass = [](const DiagramObject& o) {
            return o.id != 0 && o.geometry && o.role != "context" && o.role != "previous" && o.role != "removed" && o.role != "hidden" && !isMark(o.role);
        };
        for (size_t i = 1; i < request->steps.size() && i < sheet.tiles.size(); ++i) {
            char tile[8];
            std::snprintf(tile, sizeof tile, "%02d", int(i) + 1);
            std::map<ObjectId, const DiagramObject*> before, now;
            for (const auto& o : request->steps[i - 1].objects)
                if (isMass(o)) before[o.id] = &o;
            for (const auto& o : request->steps[i].objects)
                if (isMass(o)) now[o.id] = &o;
            // Red on something this step did not touch: operated in the tile before too, and unchanged since.
            for (const auto& [id, o] : now) {
                const auto b = before.find(id);
                if (o->role == "operated" && b != before.end() && b->second->role == "operated" && b->second->geometry == o->geometry) {
                    if (c.redOnlyOperated)
                        c.problems.push_back(std::string("tile ") + tile + ": red stays on an object this step did not change (it was this step's in the tile before)");
                    c.redOnlyOperated = false;
                    break;
                }
            }
            // A mass that changed or went away: the tile shows the step before (black dashes) or what was removed (red).
            bool changed = request->steps[i].changed;
            for (const auto& [id, o] : before) {
                const auto n = now.find(id);
                if (n != now.end() && n->second->geometry != o->geometry) changed = true;
            }
            if (changed && st.ruleGhosts) {
                bool ghost = false;
                for (const auto& it : sheet.tiles[i].items) ghost = ghost || it.layer == "previous" || it.layer == "removed";
                if (!ghost) {
                    c.problems.push_back(std::string("tile ") + tile + ": a mass changed from the tile before, but neither the step before (black dashes) "
                                         "nor what was removed (red dashes) is drawn");
                    c.ghostsPresent = false;
                }
            }
        }
    }
    // Card 41C: masses show their hidden edges (the corner behind), unless the style draws none (axonometric views only:
    // a plan or a section has none to show).
    if (st.ruleHiddenEdges && st.hiddenEdges != "none" && sheet.kind != DiagramKind::SectionPerspective &&
        (!request || request->view.kind == DiagramViewKind::Axon))
        for (const auto& tile : sheet.tiles) {
            bool solid = false, hidden = false, line = false;
            for (const auto& it : tile.items) {
                hidden = hidden || it.layer == "hidden";
                line = line || it.layer == "line";
                solid = solid || (it.layer == "fill" && it.kind == DiagramItem::Kind::Polygon);
            }
            if (solid && line && !hidden) {
                c.problems.push_back("tile " + tile.number + ": the masses show no hidden edges (the grey dashes behind them)");
                c.hiddenEdgesPresent = false;
            }
        }
    // Card 44G: what has a role is seen on the finished picture (a step tile per step).
    if (request && sheet.kind == DiagramKind::Steps && request->steps.size() == sheet.tiles.size()) checkSeen(sheet, *request, c);
    return c;
}

// ---------------------------------------------------------------- from a document

std::string diagramFloorFromName(const std::string& name)
{
    size_t from = 0;
    while (from <= name.size()) {
        size_t to = name.find('/', from);
        if (to == std::string::npos) to = name.size();
        std::string part = name.substr(from, to - from);
        while (!part.empty() && part.front() == ' ') part.erase(part.begin());
        while (!part.empty() && part.back() == ' ') part.pop_back();
        if (part == "RF") return part;
        if (part.size() >= 2 && part.size() <= 5) {
            const bool basement = part.front() == 'B' && part.back() != 'F';
            const std::string digits = basement ? part.substr(1) : part.substr(0, part.size() - 1);
            const bool tail = basement || part.back() == 'F';
            if (tail && !digits.empty() && digits.find_first_not_of("0123456789") == std::string::npos && digits != "0") return part;
        }
        if (to >= name.size()) break;
        from = to + 1;
    }
    return {};
}

DiagramStep diagramStepFromDocument(const Document& doc, const std::vector<ObjectId>& ids, const std::string& title,
                                    const std::string& caption)
{
    DiagramStep step;
    step.title = title;
    step.caption = caption;
    auto add = [&](const Object& o) {
        DiagramObject d;
        d.geometry = o.geometry;
        d.id = o.id;
        d.role = diagramRoleOf(o.userStrings);
        if (o.layer >= 0 && size_t(o.layer) < doc.layers().size()) d.layer = doc.layers()[size_t(o.layer)].name;  // card 42B
        d.floor = diagramFloorFromName(o.name);                                                                    // card 45G
        for (const auto& [k, v] : o.userStrings) {
            if (k == kDiagramOutlineKey) d.outline = v;
            if (k == kDiagramTextKey) d.text = v;
            if (k == kDiagramMaterialKey) d.material = v;  // card 65D
        }
        // Card 46C (45G: Scatter on Surface gives a point cloud; its trees did not draw): a point cloud is its points, each
        // a point object with the cloud's id and role (a tree or a person at each).
        if (const auto* pc = ON_PointCloud::Cast(o.geometry.get()); pc && pc->PointCount() > 0 && pc->PointCount() <= 5000) {
            for (int i = 0; i < pc->PointCount(); ++i) {
                DiagramObject e = d;
                e.geometry = std::make_shared<ON_Point>(pc->m_P[i]);
                step.objects.push_back(std::move(e));
            }
            return;
        }
        step.objects.push_back(std::move(d));
    };
    if (ids.empty()) {
        for (const Object& o : doc.objects())
            if (!o.hidden && doc.layerShown(o.layer) && o.space == ON_nil_uuid && !o.reference) add(o);
    } else {
        for (ObjectId id : ids)
            if (const Object* o = doc.find(id)) add(*o);
    }
    return step;
}

std::vector<DiagramStep> diagramStepsFromLayers(const Document& doc)
{
    std::vector<DiagramStep> steps;
    const auto& layers = doc.layers();
    int root = -1;
    for (size_t i = 0; i < layers.size(); ++i)
        if (layers[i].parent < 0 && layers[i].name == kDiagramLayer) root = int(i);
    if (root < 0) return steps;
    std::vector<ObjectId> common;
    for (const Object& o : doc.objects())
        if (o.layer == root && !o.hidden) common.push_back(o.id);
    for (size_t i = 0; i < layers.size(); ++i) {
        if (layers[i].parent != root) continue;
        std::vector<ObjectId> ids = common;
        for (const Object& o : doc.objects())
            if (o.layer == int(i) && !o.hidden) ids.push_back(o.id);
        const std::string caption = documentTextValue(doc, std::string("Diagram.Caption.") + layers[i].name);
        DiagramStep s = diagramStepFromDocument(doc, ids, layers[i].name, caption);
        if (ids.empty()) s.objects.clear();
        steps.push_back(std::move(s));
    }
    return steps;
}

}  // namespace dn
