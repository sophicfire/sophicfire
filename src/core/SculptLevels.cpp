// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SCULPT-AI-F (docs/commands/sculpt_ai.md, section 8): subdivision levels and sculpt layers of a mesh. See
// SculptLevels.h for what is kept and why the subdivision rules live here.
#include "core/SculptLevels.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <unordered_map>

#include "core/Measure.h"

namespace dn {

namespace {

using Face = std::array<int, 4>;  // [3] < 0: a triangle
inline int cornersOf(const Face& f) { return f[3] < 0 ? 3 : 4; }

struct Shape {
    std::vector<ON_3dPoint> p;
    std::vector<Face> f;
};

struct Layer {
    std::string name;
    int level = 0;
    double strength = 1;
    bool on = true;
    std::vector<ON_3dVector> d;  // a point's offset in its frame (t1, t2, normal); empty: none
};

struct Data {
    int scheme = 0;  // 0: Loop (triangles), 1: Catmull-Clark
    std::vector<ON_3dPoint> base;  // level 0's points, without its layers
    std::vector<Face> faces;       // level 0's faces
    std::vector<std::vector<ON_3dVector>> detail;  // [k - 1]: level k's offsets from the level below subdivided; empty: none
    int current = 0;
    std::vector<Layer> layers;
    int currentLayer = -1;
};

// ---------------------------------------------------------------- kept on the mesh

class DnSculptLevelsData : public ON_UserData {
    ON_OBJECT_DECLARE(DnSculptLevelsData);

public:
    DnSculptLevelsData()
    {
        m_userdata_uuid = ON_CLASS_ID(DnSculptLevelsData);
        m_application_uuid = ON_UuidFromString("6b0a3f6e-6a5d-4d43-9c2e-2f3f5e0d6b71");  // DNURBS
        m_userdata_copycount = 1;
    }
    std::shared_ptr<const Data> data;  // shared by the copies of a mesh (a stroke copies the mesh, not this)

    bool GetDescription(ON_wString& description) override
    {
        description = L"Sophicfire sculpt levels and layers";
        return true;
    }
    bool Archive() const override { return data != nullptr; }

    // The object moved, turned or scaled evenly: the kept points go along (the offsets are in each point's own frame, so
    // turning leaves them as they are and an even scale scales them). Any other transformation (uneven scale, mirror,
    // shear): the levels cannot follow and are dropped; the mesh shown stays.
    bool Transform(const ON_Xform& x) override
    {
        if (data) {
            const ON_3dVector cx(x[0][0], x[1][0], x[2][0]), cy(x[0][1], x[1][1], x[2][1]), cz(x[0][2], x[1][2], x[2][2]);
            const double sx = cx.Length(), sy = cy.Length(), sz = cz.Length();
            const double s = (sx + sy + sz) / 3.0;
            const bool affine = x[3][0] == 0 && x[3][1] == 0 && x[3][2] == 0 && x[3][3] == 1;
            const bool even = s > 0 && std::abs(sx - s) <= 1e-9 * s && std::abs(sy - s) <= 1e-9 * s && std::abs(sz - s) <= 1e-9 * s &&
                              std::abs(cx * cy) <= 1e-9 * s * s && std::abs(cy * cz) <= 1e-9 * s * s && std::abs(cx * cz) <= 1e-9 * s * s;
            if (affine && even && x.Determinant() > 0) {
                auto d = std::make_shared<Data>(*data);
                for (ON_3dPoint& p : d->base) p = x * p;
                if (std::abs(s - 1.0) > 1e-12) {
                    for (auto& level : d->detail)
                        for (ON_3dVector& v : level) v *= s;
                    for (Layer& l : d->layers)
                        for (ON_3dVector& v : l.d) v *= s;
                }
                data = std::move(d);
            } else {
                return false;  // opennurbs takes this user data off the mesh
            }
        }
        return ON_UserData::Transform(x);
    }

    bool Write(ON_BinaryArchive& a) const override
    {
        if (!data || !a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
        const Data& d = *data;
        auto vectors = [&](const std::vector<ON_3dVector>& v) {
            bool ok = a.WriteInt(int(v.size()));
            if (ok && !v.empty()) ok = a.WriteDouble(v.size() * 3, &v[0].x);
            return ok;
        };
        bool ok = a.WriteInt(d.scheme) && a.WriteInt(d.current) && a.WriteInt(d.currentLayer) && a.WriteInt(int(d.base.size()));
        if (ok && !d.base.empty()) ok = a.WriteDouble(d.base.size() * 3, &d.base[0].x);
        ok = ok && a.WriteInt(int(d.faces.size()));
        if (ok && !d.faces.empty()) ok = a.WriteInt(d.faces.size() * 4, d.faces[0].data());
        ok = ok && a.WriteInt(int(d.detail.size()));
        for (const auto& level : d.detail) ok = ok && vectors(level);
        ok = ok && a.WriteInt(int(d.layers.size()));
        for (const Layer& l : d.layers) {
            const ON_wString name(l.name.c_str());  // from UTF-8
            ok = ok && a.WriteString(name) && a.WriteInt(l.level) && a.WriteDouble(l.strength) && a.WriteBool(l.on) && vectors(l.d);
        }
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        auto d = std::make_shared<Data>();
        auto vectors = [&](std::vector<ON_3dVector>& v) {
            int n = 0;
            if (!a.ReadInt(&n) || n < 0) return false;
            v.resize(size_t(n));
            return n == 0 || a.ReadDouble(v.size() * 3, &v[0].x);
        };
        int nb = 0, nf = 0, nd = 0, nl = 0;
        bool ok = major == 1 && a.ReadInt(&d->scheme) && a.ReadInt(&d->current) && a.ReadInt(&d->currentLayer) && a.ReadInt(&nb) && nb >= 0;
        if (ok) {
            d->base.resize(size_t(nb));
            if (nb) ok = a.ReadDouble(d->base.size() * 3, &d->base[0].x);
        }
        ok = ok && a.ReadInt(&nf) && nf >= 0;
        if (ok) {
            d->faces.resize(size_t(nf));
            if (nf) ok = a.ReadInt(d->faces.size() * 4, d->faces[0].data());
        }
        ok = ok && a.ReadInt(&nd) && nd >= 0 && nd < 64;
        if (ok) {
            d->detail.resize(size_t(nd));
            for (auto& level : d->detail) ok = ok && vectors(level);
        }
        ok = ok && a.ReadInt(&nl) && nl >= 0 && nl < 100000;
        for (int k = 0; ok && k < nl; ++k) {
            Layer l;
            ON_wString name;
            ok = a.ReadString(name) && a.ReadInt(&l.level) && a.ReadDouble(&l.strength) && a.ReadBool(&l.on) && vectors(l.d);
            if (ok) {
                const ON_String utf8(name);
                l.name = utf8.Array() ? utf8.Array() : "";
                d->layers.push_back(std::move(l));
            }
        }
        // What does not hold together is not kept (a file written by something else, or damaged).
        if (ok) {
            for (const Face& f : d->faces)
                for (int i = 0; i < cornersOf(f); ++i) ok = ok && f[size_t(i)] >= 0 && f[size_t(i)] < nb;
            ok = ok && (d->scheme == 0 || d->scheme == 1) && d->current >= 0 && d->current <= nd && d->currentLayer >= -1 && d->currentLayer < nl;
            for (const Layer& l : d->layers) ok = ok && l.level >= 0 && l.level <= nd;
        }
        if (ok) data = std::move(d);
        return a.EndRead3dmChunk() && ok;
    }
};

ON_OBJECT_IMPLEMENT(DnSculptLevelsData, ON_UserData, "575ac6f2-968d-4df0-a41e-82ee86f7eba6");

std::shared_ptr<const Data> dataOf(const ON_Geometry& g)
{
    const auto* ud = DnSculptLevelsData::Cast(g.GetUserData(ON_CLASS_ID(DnSculptLevelsData)));
    return ud ? ud->data : nullptr;
}

void attach(ON_Mesh& m, Data d)
{
    if (ON_UserData* old = m.GetUserData(ON_CLASS_ID(DnSculptLevelsData))) delete old;
    auto* ud = new DnSculptLevelsData();
    ud->data = std::make_shared<const Data>(std::move(d));
    if (!m.AttachUserData(ud)) delete ud;
}

// ---------------------------------------------------------------- subdivision (part of the file format: see the header)

struct Edges {
    std::vector<std::array<int, 2>> ends;    // smaller point first; in the order the faces first use them
    std::vector<std::array<int, 2>> faces;   // the first two faces using it
    std::vector<int> count;                  // how many faces use it
    std::vector<std::array<int, 4>> ofFace;  // per face, per corner i: the edge from corner i to corner i + 1
};

Edges edgesOf(const Shape& s)
{
    Edges e;
    e.ofFace.assign(s.f.size(), {-1, -1, -1, -1});
    std::unordered_map<std::uint64_t, int> at;
    at.reserve(s.f.size() * 2);
    for (size_t fi = 0; fi < s.f.size(); ++fi) {
        const Face& f = s.f[fi];
        const int n = cornersOf(f);
        for (int i = 0; i < n; ++i) {
            const int a = f[size_t(i)], b = f[size_t((i + 1) % n)];
            const std::uint64_t key = (std::uint64_t(std::uint32_t(std::min(a, b))) << 32) | std::uint32_t(std::max(a, b));
            auto it = at.find(key);
            if (it == at.end()) {
                it = at.emplace(key, int(e.ends.size())).first;
                e.ends.push_back({std::min(a, b), std::max(a, b)});
                e.faces.push_back({-1, -1});
                e.count.push_back(0);
            }
            const int k = it->second;
            if (e.count[size_t(k)] < 2) e.faces[size_t(k)][size_t(e.count[size_t(k)])] = int(fi);
            ++e.count[size_t(k)];
            e.ofFace[fi][size_t(i)] = k;
        }
    }
    return e;
}

// What both schemes need of the points: the sum of each point's neighbours (along edges) and how many, and the same
// along the edges that are not between exactly two faces (the border).
struct Rings {
    std::vector<ON_3dVector> sum, borderSum;
    std::vector<int> count, borderCount;
};

Rings ringsOf(const Shape& s, const Edges& e)
{
    Rings r;
    const size_t nv = s.p.size();
    r.sum.assign(nv, ON_3dVector::ZeroVector), r.borderSum.assign(nv, ON_3dVector::ZeroVector);
    r.count.assign(nv, 0), r.borderCount.assign(nv, 0);
    for (size_t k = 0; k < e.ends.size(); ++k) {
        const size_t a = size_t(e.ends[k][0]), b = size_t(e.ends[k][1]);
        r.sum[a] += ON_3dVector(s.p[b]), r.sum[b] += ON_3dVector(s.p[a]);
        ++r.count[a], ++r.count[b];
        if (e.count[k] != 2) {
            r.borderSum[a] += ON_3dVector(s.p[b]), r.borderSum[b] += ON_3dVector(s.p[a]);
            ++r.borderCount[a], ++r.borderCount[b];
        }
    }
    return r;
}

// Loop's scheme on triangles. Points: the old ones in their order, then one an edge in the edges' order.
Shape loopStep(const Shape& s)
{
    const Edges e = edgesOf(s);
    const Rings r = ringsOf(s, e);
    const size_t nv = s.p.size(), ne = e.ends.size();
    Shape out;
    out.p.resize(nv + ne);
    std::vector<ON_3dVector> across(ne, ON_3dVector::ZeroVector);  // the corners facing each edge
    for (size_t fi = 0; fi < s.f.size(); ++fi)
        for (int i = 0; i < 3; ++i) across[size_t(e.ofFace[fi][size_t(i)])] += ON_3dVector(s.p[size_t(s.f[fi][size_t((i + 2) % 3)])]);
    for (size_t k = 0; k < ne; ++k) {
        const ON_3dVector ab = ON_3dVector(s.p[size_t(e.ends[k][0])]) + ON_3dVector(s.p[size_t(e.ends[k][1])]);
        out.p[nv + k] = ON_3dPoint(e.count[k] == 2 ? 0.375 * ab + 0.125 * across[k] : 0.5 * ab);
    }
    for (size_t v = 0; v < nv; ++v) {
        const ON_3dVector p(s.p[v]);
        if (r.borderCount[v] == 0 && r.count[v] >= 3) {
            const double n = double(r.count[v]), beta = r.count[v] == 3 ? 3.0 / 16.0 : 3.0 / (8.0 * n);
            out.p[v] = ON_3dPoint((1.0 - n * beta) * p + beta * r.sum[v]);
        } else if (r.borderCount[v] == 2) {
            out.p[v] = ON_3dPoint(0.75 * p + 0.125 * r.borderSum[v]);
        } else {
            out.p[v] = s.p[v];  // a corner, a point where more than two borders meet, a point of no face
        }
    }
    out.f.reserve(s.f.size() * 4);
    for (size_t fi = 0; fi < s.f.size(); ++fi) {
        const Face& f = s.f[fi];
        const int ab = int(nv) + e.ofFace[fi][0], bc = int(nv) + e.ofFace[fi][1], ca = int(nv) + e.ofFace[fi][2];
        out.f.push_back({f[0], ab, ca, -1});
        out.f.push_back({f[1], bc, ab, -1});
        out.f.push_back({f[2], ca, bc, -1});
        out.f.push_back({ab, bc, ca, -1});
    }
    return out;
}

// Catmull and Clark's scheme on triangles and quads. Points: the old ones, then one an edge, then one a face.
Shape catmullClarkStep(const Shape& s)
{
    const Edges e = edgesOf(s);
    const Rings r = ringsOf(s, e);
    const size_t nv = s.p.size(), ne = e.ends.size(), nf = s.f.size();
    Shape out;
    out.p.resize(nv + ne + nf);
    std::vector<ON_3dVector> faceSum(nv, ON_3dVector::ZeroVector);  // the face points round each point
    std::vector<int> faceCount(nv, 0);
    for (size_t fi = 0; fi < nf; ++fi) {
        const Face& f = s.f[fi];
        const int n = cornersOf(f);
        ON_3dVector c(0, 0, 0);
        for (int i = 0; i < n; ++i) c += ON_3dVector(s.p[size_t(f[size_t(i)])]);
        c = c / double(n);
        out.p[nv + ne + fi] = ON_3dPoint(c);
        for (int i = 0; i < n; ++i) faceSum[size_t(f[size_t(i)])] += c, ++faceCount[size_t(f[size_t(i)])];
    }
    for (size_t k = 0; k < ne; ++k) {
        const ON_3dVector ab = ON_3dVector(s.p[size_t(e.ends[k][0])]) + ON_3dVector(s.p[size_t(e.ends[k][1])]);
        if (e.count[k] == 2)
            out.p[nv + k] = ON_3dPoint(0.25 * (ab + ON_3dVector(out.p[nv + ne + size_t(e.faces[k][0])]) + ON_3dVector(out.p[nv + ne + size_t(e.faces[k][1])])));
        else out.p[nv + k] = ON_3dPoint(0.5 * ab);
    }
    for (size_t v = 0; v < nv; ++v) {
        const ON_3dVector p(s.p[v]);
        if (r.borderCount[v] == 0 && r.count[v] >= 2 && faceCount[v] > 0) {
            const double n = double(r.count[v]);
            const ON_3dVector faces = faceSum[v] / double(faceCount[v]);
            const ON_3dVector mids = 0.5 * p + r.sum[v] / (2.0 * n);  // the middles of the edges round it, averaged
            out.p[v] = ON_3dPoint((faces + 2.0 * mids + (n - 3.0) * p) / n);
        } else if (r.borderCount[v] == 2) {
            out.p[v] = ON_3dPoint(0.75 * p + 0.125 * r.borderSum[v]);
        } else {
            out.p[v] = s.p[v];
        }
    }
    size_t quads = 0;
    for (const Face& f : s.f) quads += size_t(cornersOf(f));
    out.f.reserve(quads);
    for (size_t fi = 0; fi < nf; ++fi) {
        const Face& f = s.f[fi];
        const int n = cornersOf(f), centre = int(nv + ne + fi);
        for (int i = 0; i < n; ++i)
            out.f.push_back({f[size_t(i)], int(nv) + e.ofFace[fi][size_t(i)], centre, int(nv) + e.ofFace[fi][size_t((i + n - 1) % n)]});
    }
    return out;
}

Shape subdivided(const Shape& s, int scheme) { return scheme == 0 ? loopStep(s) : catmullClarkStep(s); }

// ---------------------------------------------------------------- frames

struct Frames {
    std::vector<ON_3dVector> n, t1, t2;
    ON_3dVector world(size_t i, const ON_3dVector& d) const { return d.x * t1[i] + d.y * t2[i] + d.z * n[i]; }
    ON_3dVector local(size_t i, const ON_3dVector& w) const { return ON_3dVector(w * t1[i], w * t2[i], w * n[i]); }
};

// Each point's frame on a shape: its normal (the faces round it, each by its area), a direction across the surface
// (towards the next corner of the first face that uses the point), and the third at right angles to both.
Frames framesOf(const Shape& s)
{
    const size_t nv = s.p.size();
    Frames fr;
    fr.n.assign(nv, ON_3dVector::ZeroVector);
    std::vector<int> towards(nv, -1);
    for (const Face& f : s.f) {
        const int n = cornersOf(f);
        const ON_3dPoint& a = s.p[size_t(f[0])];
        const ON_3dPoint& b = s.p[size_t(f[1])];
        const ON_3dPoint& c = s.p[size_t(f[2])];
        const ON_3dVector normal = n == 3 ? ON_CrossProduct(b - a, c - a) : ON_CrossProduct(c - a, s.p[size_t(f[3])] - b);
        for (int i = 0; i < n; ++i) {
            const size_t v = size_t(f[size_t(i)]);
            fr.n[v] += normal;
            if (towards[v] < 0) towards[v] = f[size_t((i + 1) % n)];
        }
    }
    fr.t1.resize(nv), fr.t2.resize(nv);
    for (size_t v = 0; v < nv; ++v) {
        if (!fr.n[v].Unitize()) fr.n[v] = ON_3dVector::ZAxis;
        ON_3dVector t = towards[v] >= 0 ? s.p[size_t(towards[v])] - s.p[v] : ON_3dVector::ZeroVector;
        t -= (t * fr.n[v]) * fr.n[v];
        if (!t.Unitize()) {
            t.PerpendicularTo(fr.n[v]);
            t.Unitize();
        }
        fr.t1[v] = t;
        fr.t2[v] = ON_CrossProduct(fr.n[v], t);
    }
    return fr;
}

void addLocal(std::vector<ON_3dPoint>& p, const Frames& fr, const std::vector<ON_3dVector>& d, double k)
{
    const size_t n = std::min(p.size(), d.size());
    for (size_t i = 0; i < n; ++i)
        if (d[i].x != 0 || d[i].y != 0 || d[i].z != 0) p[i] += k * fr.world(i, d[i]);
}

// ---------------------------------------------------------------- the levels put together

struct Composed {
    Shape shape;    // the level as shown: with its own offsets and its layers
    Frames frames;  // of the level before its offsets and layers (what the level below, subdivided, gives; level 0: its points)
};

void addLayers(std::vector<ON_3dPoint>& p, const Frames& fr, const Data& d, int level)
{
    for (const Layer& l : d.layers)
        if (l.level == level && l.on && l.strength != 0) addLocal(p, fr, l.d, l.strength);
}

Composed composed(const Data& d, int level)
{
    Composed c;
    c.shape.p = d.base;
    c.shape.f = d.faces;
    c.frames = framesOf(c.shape);
    addLayers(c.shape.p, c.frames, d, 0);
    for (int k = 1; k <= level; ++k) {
        c.shape = subdivided(c.shape, d.scheme);
        c.frames = framesOf(c.shape);
        if (size_t(k - 1) < d.detail.size()) addLocal(c.shape.p, c.frames, d.detail[size_t(k - 1)], 1.0);
        addLayers(c.shape.p, c.frames, d, k);
    }
    return c;
}

inline ON_3dPoint vertexOf(const ON_Mesh& m, int i) { return m.HasDoublePrecisionVertices() ? m.m_dV[i] : ON_3dPoint(m.m_V[i]); }

double diagonalOf(const std::vector<ON_3dPoint>& p)
{
    ON_BoundingBox box;
    for (const ON_3dPoint& q : p) box.Set(q, box.IsValid());
    return box.IsValid() ? box.Diagonal().Length() : 0;
}

struct Pending {
    std::string why;  // not empty: the mesh no longer matches the level
    int count = 0;
    double most = 0;
    std::string to;
};

// What was sculpted on the mesh since the levels last made it: taken into `d` (into the current layer when it is on the
// shown level and on, else into the level itself). `take` false: only counted.
Pending absorb(Data& d, const ON_Mesh& mesh, bool take)
{
    Pending out;
    const Composed c = composed(d, d.current);
    const size_t nv = c.shape.p.size();
    if (size_t(mesh.VertexCount()) != nv || size_t(mesh.FaceCount()) != c.shape.f.size()) {
        out.why = "the mesh no longer matches level " + std::to_string(d.current) + " (" + std::to_string(mesh.VertexCount()) + " points and " +
                  std::to_string(mesh.FaceCount()) + " faces here, " + std::to_string(nv) + " and " + std::to_string(c.shape.f.size()) +
                  " kept): its faces were changed since (Remesh, dynamic topology, an edit of the mesh). SculptLevels Reset starts again from the mesh as it is";
        return out;
    }
    Layer* layer = d.currentLayer >= 0 && size_t(d.currentLayer) < d.layers.size() ? &d.layers[size_t(d.currentLayer)] : nullptr;
    if (layer && (layer->level != d.current || !layer->on || std::abs(layer->strength) < 1e-9)) layer = nullptr;
    out.to = layer ? "layer " + layer->name : "level " + std::to_string(d.current);
    const double tol = 5e-7 * std::max(diagonalOf(c.shape.p), 1e-12);
    std::vector<ON_3dVector>* into = nullptr;
    for (size_t i = 0; i < nv; ++i) {
        const ON_3dVector delta = vertexOf(mesh, int(i)) - c.shape.p[i];
        const double len = delta.Length();
        if (!(len > tol)) continue;
        ++out.count;
        out.most = std::max(out.most, len);
        if (!take) continue;
        if (layer) {
            if (layer->d.size() != nv) layer->d.resize(nv, ON_3dVector::ZeroVector);
            layer->d[i] += c.frames.local(i, delta) / layer->strength;
        } else if (d.current == 0) {
            d.base[i] += delta;
        } else {
            if (!into) {
                into = &d.detail[size_t(d.current - 1)];
                if (into->size() != nv) into->resize(nv, ON_3dVector::ZeroVector);
            }
            (*into)[i] += c.frames.local(i, delta);
        }
    }
    return out;
}

// ---------------------------------------------------------------- meshes

std::unique_ptr<ON_Mesh> meshOf(const Shape& s)
{
    auto m = std::make_unique<ON_Mesh>();
    const int nv = int(s.p.size());
    m->m_V.Reserve(nv), m->m_dV.Reserve(nv), m->m_N.Reserve(nv);
    const Frames fr = framesOf(s);
    for (int i = 0; i < nv; ++i) {
        m->m_V.Append(ON_3fPoint(s.p[size_t(i)]));
        m->m_dV.Append(s.p[size_t(i)]);
        m->m_N.Append(ON_3fVector(fr.n[size_t(i)]));
    }
    m->m_F.Reserve(int(s.f.size()));
    for (const Face& f : s.f) {
        ON_MeshFace mf;
        mf.vi[0] = f[0], mf.vi[1] = f[1], mf.vi[2] = f[2], mf.vi[3] = f[3] < 0 ? f[2] : f[3];
        m->m_F.Append(mf);
    }
    m->ComputeFaceNormals();
    return m;
}

// The same mesh with its points where `s` has them (what else it carries, a sculpt mask say, kept).
std::unique_ptr<ON_Mesh> movedMesh(const ON_Mesh& mesh, const Shape& s)
{
    auto m = std::make_unique<ON_Mesh>(mesh);
    const int nv = m->VertexCount();
    const bool dbl = m->HasDoublePrecisionVertices();
    if (!dbl) m->m_dV.SetCount(0), m->m_dV.Reserve(nv);
    const Frames fr = framesOf(s);
    for (int i = 0; i < nv; ++i) {
        m->m_V[i] = ON_3fPoint(s.p[size_t(i)]);
        if (dbl) m->m_dV[i] = s.p[size_t(i)];
        else m->m_dV.Append(s.p[size_t(i)]);
    }
    if (m->HasVertexNormals())
        for (int i = 0; i < nv; ++i) m->m_N[i] = ON_3fVector(fr.n[size_t(i)]);
    if (m->HasFaceNormals()) m->ComputeFaceNormals();
    m->InvalidateBoundingBoxes();
    m->InvalidateCurvatureStats();
    m->DestroyTree();
    return m;
}

// Level 0 from a mesh: its points joined where they lie at one place (as its topology joins them), its faces over them.
bool baseFrom(const ON_Mesh& mesh, Data& d, std::string& why)
{
    const ON_MeshTopology& top = mesh.Topology();
    const int nv = top.TopVertexCount();
    if (nv < 3 || mesh.FaceCount() < 1) return why = "the mesh has no faces", false;
    d.base.resize(size_t(nv));
    for (int i = 0; i < nv; ++i) d.base[size_t(i)] = top.m_topv[i].m_v_count > 0 ? vertexOf(mesh, top.m_topv[i].m_vi[0]) : ON_3dPoint::Origin;
    bool triangles = true;
    for (int fi = 0; fi < mesh.FaceCount(); ++fi) {
        const ON_MeshFace& mf = mesh.m_F[fi];
        std::array<int, 4> c{-1, -1, -1, -1};
        int n = 0;
        for (int i = 0; i < (mf.IsTriangle() ? 3 : 4); ++i) {
            const int v = top.m_topv_map[mf.vi[i]];
            if (std::find(c.begin(), c.begin() + n, v) == c.begin() + n) c[size_t(n++)] = v;
        }
        if (n < 3) continue;  // a face with no area
        d.faces.push_back(c);
        triangles = triangles && n == 3;
    }
    if (d.faces.empty()) return why = "the mesh has no faces with an area", false;
    d.scheme = triangles ? 0 : 1;
    return true;
}

// ---------------------------------------------------------------- reading the state

struct Counts {
    double points = 0, edges = 0, faces = 0, corners = 0;
};

Counts countsOf(const Data& d)
{
    Shape s;
    s.p.resize(d.base.size());
    s.f = d.faces;
    Counts c;
    c.points = double(d.base.size());
    c.faces = double(d.faces.size());
    for (const Face& f : d.faces) c.corners += cornersOf(f);
    c.edges = double(edgesOf(s).ends.size());
    return c;
}

Counts next(const Counts& c, int scheme)
{
    Counts n;
    if (scheme == 0) {
        n.points = c.points + c.edges, n.edges = 2 * c.edges + 3 * c.faces, n.faces = 4 * c.faces, n.corners = 3 * n.faces;
    } else {
        n.points = c.points + c.edges + c.faces, n.edges = 2 * c.edges + c.corners, n.faces = c.corners, n.corners = 4 * n.faces;
    }
    return n;
}

SculptLevelsState stateOf(const Data& d, const Pending* pending)
{
    SculptLevelsState s;
    s.has = true;
    s.scheme = d.scheme == 0 ? "Loop" : "CatmullClark";
    s.current = d.current;
    Counts c = countsOf(d);
    for (size_t k = 0; k <= d.detail.size(); ++k) {
        s.levels.push_back({int(c.points), int(c.faces)});
        c = next(c, d.scheme);
    }
    for (size_t k = 0; k < d.layers.size(); ++k) {
        const Layer& l = d.layers[k];
        SculptLayerInfo i;
        i.name = l.name, i.level = l.level, i.strength = l.strength, i.on = l.on, i.current = int(k) == d.currentLayer;
        for (const ON_3dVector& v : l.d) {
            const double len = v.Length();
            if (len > 0) ++i.moved, i.maxMove = std::max(i.maxMove, len);
        }
        s.layers.push_back(std::move(i));
    }
    if (pending) s.why = pending->why, s.pending = pending->count, s.pendingMax = pending->most, s.pendingTo = pending->to;
    return s;
}

SculptLevelsChange changeOf(const ON_Mesh& before, const ON_Mesh& after)
{
    SculptLevelsChange c;
    c.pointsBefore = before.VertexCount(), c.pointsAfter = after.VertexCount();
    c.facesBefore = before.FaceCount(), c.facesAfter = after.FaceCount();
    c.samePoints = c.pointsBefore == c.pointsAfter && c.facesBefore == c.facesAfter;
    if (c.samePoints) {
        ON_BoundingBox box = after.BoundingBox();
        const double tol = 5e-7 * std::max(box.IsValid() ? box.Diagonal().Length() : 0.0, 1e-12);
        double sum = 0;
        for (int i = 0; i < c.pointsAfter; ++i) {
            const double len = (vertexOf(after, i) - vertexOf(before, i)).Length();
            if (!(len > tol)) continue;
            ++c.moved, sum += len;
            if (len > c.maxMove) c.maxMove = len, c.maxAt = vertexOf(after, i);
        }
        c.meanMove = c.moved ? sum / c.moved : 0;
    }
    c.closed = before.IsClosed() && after.IsClosed();
    if (c.closed) c.volumeBefore = std::abs(meshVolume(before)), c.volumeAfter = std::abs(meshVolume(after));
    return c;
}

// The object as `d` has it now (level d.current), with `d` on it; the input mesh kept when only its points move.
SculptLevelsResult finished(const ON_Mesh& mesh, Data d, std::string note)
{
    SculptLevelsResult r;
    const Composed c = composed(d, d.current);
    const bool same = size_t(mesh.VertexCount()) == c.shape.p.size() && size_t(mesh.FaceCount()) == c.shape.f.size() && dataOf(mesh);
    std::unique_ptr<ON_Mesh> m = same ? movedMesh(mesh, c.shape) : meshOf(c.shape);
    r.state = stateOf(d, nullptr);
    attach(*m, std::move(d));
    r.change = changeOf(mesh, *m);
    r.note = std::move(note);
    r.geometry = std::shared_ptr<const ON_Geometry>(m.release());
    return r;
}

SculptLevelsResult refused(std::string why)
{
    SculptLevelsResult r;
    r.why = std::move(why);
    return r;
}

std::string plural(int n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }
std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

}  // namespace

bool hasSculptLevels(const ON_Geometry& g) { return dataOf(g) != nullptr; }

void keepSculptLevels(const ON_Geometry& from, ON_Geometry& to)
{
    const auto kept = dataOf(from);
    auto* mesh = ON_Mesh::Cast(&to);
    if (!kept || !mesh || dataOf(to)) return;
    auto* ud = new DnSculptLevelsData();
    ud->data = kept;
    if (!mesh->AttachUserData(ud)) delete ud;
}

SculptLevelsState sculptLevelsState(const ON_Geometry& g)
{
    const auto kept = dataOf(g);
    const auto* mesh = ON_Mesh::Cast(&g);
    if (!kept || !mesh) return {};
    Data d = *kept;
    const Pending p = absorb(d, *mesh, false);
    return stateOf(*kept, &p);
}

SculptLevelsResult sculptLevels(const ON_Mesh& mesh, SculptLevelsOp op, int level)
{
    const auto kept = dataOf(mesh);
    if (op == SculptLevelsOp::Reset) {
        if (!kept) return refused("the mesh has no levels or layers");
        auto m = std::make_unique<ON_Mesh>(mesh);
        if (ON_UserData* old = m->GetUserData(ON_CLASS_ID(DnSculptLevelsData))) delete old;
        SculptLevelsResult r;
        r.change = changeOf(mesh, *m);
        r.note = "levels and layers dropped; the mesh stays as it is shown";
        r.geometry = std::shared_ptr<const ON_Geometry>(m.release());
        return r;
    }
    Data d;
    std::string note;
    if (kept) {
        d = *kept;
        const Pending p = absorb(d, mesh, true);
        if (!p.why.empty()) return refused(p.why);
        if (p.count) note = plural(p.count, "point") + " sculpted since (most " + num(p.most) + ") kept in " + p.to;
    } else {
        if (op != SculptLevelsOp::Add) return refused("the mesh has no levels yet: SculptLevels Add makes it level 0 and subdivides it once");
        std::string why;
        if (!baseFrom(mesh, d, why)) return refused(why);
    }
    const int top = int(d.detail.size());
    auto addNote = [&](const std::string& more) { note += (note.empty() ? "" : "; ") + more; };
    switch (op) {
    case SculptLevelsOp::Add: {
        if (d.current != top)
            return refused("level " + std::to_string(d.current) + " of 0.." + std::to_string(top) + " is shown: go to the highest first (Level=" +
                           std::to_string(top) + "), or DeleteHigher");
        Counts c = countsOf(d);
        for (int k = 0; k < top; ++k) c = next(c, d.scheme);
        const Counts n = next(c, d.scheme);
        if (n.faces > kSculptLevelsMostFaces)
            return refused("one more level would have " + std::to_string(long(n.faces)) + " faces (level " + std::to_string(top) + " has " +
                           std::to_string(long(c.faces)) + "); the most is " + std::to_string(kSculptLevelsMostFaces));
        d.detail.emplace_back();
        d.current = top + 1;
        break;
    }
    case SculptLevelsOp::SetLevel:
        if (level < 0 || level > top) return refused("there is no level " + std::to_string(level) + ": the levels are 0.." + std::to_string(top));
        d.current = level;
        break;
    case SculptLevelsOp::DeleteHigher: {
        if (d.current == top) return refused("level " + std::to_string(top) + " is the highest: nothing above it");
        int dropped = 0;
        for (size_t k = d.layers.size(); k-- > 0;)
            if (d.layers[k].level > d.current) {
                d.layers.erase(d.layers.begin() + long(k));
                if (d.currentLayer == int(k)) d.currentLayer = -1;
                else if (d.currentLayer > int(k)) --d.currentLayer;
                ++dropped;
            }
        d.detail.resize(size_t(d.current));
        addNote(plural(top - d.current, "level") + " above level " + std::to_string(d.current) + " dropped" + (dropped ? " with " + plural(dropped, "layer") : ""));
        break;
    }
    case SculptLevelsOp::DeleteLower: {
        if (d.current == 0) return refused("level 0 is the lowest: nothing below it");
        // The level shown, without its own layers, becomes level 0; its layers stay layers, read in the new level 0's frames.
        const int c0 = d.current;
        Data without = d;
        without.layers.erase(std::remove_if(without.layers.begin(), without.layers.end(), [&](const Layer& l) { return l.level == c0; }), without.layers.end());
        const Composed bare = composed(without, c0);
        const Frames now = framesOf(bare.shape);
        int merged = 0;
        std::vector<Layer> layers;
        int current = -1;
        for (size_t k = 0; k < d.layers.size(); ++k) {
            Layer l = d.layers[k];
            if (l.level < c0) {
                ++merged;
                continue;
            }
            if (l.level == c0)
                for (size_t i = 0; i < l.d.size() && i < now.n.size(); ++i)
                    if (l.d[i].x != 0 || l.d[i].y != 0 || l.d[i].z != 0) l.d[i] = now.local(i, bare.frames.world(i, l.d[i]));
            l.level -= c0;
            if (int(k) == d.currentLayer) current = int(layers.size());
            layers.push_back(std::move(l));
        }
        d.base = bare.shape.p;
        d.faces = bare.shape.f;
        d.detail.erase(d.detail.begin(), d.detail.begin() + c0);
        d.layers = std::move(layers);
        d.currentLayer = current;
        d.current = 0;
        addNote(plural(c0, "level") + " below dropped: the level shown is level 0 now" +
                (merged ? "; " + plural(merged, "layer") + " of the lower levels became part of it" : ""));
        break;
    }
    case SculptLevelsOp::Reset: break;
    }
    return finished(mesh, std::move(d), std::move(note));
}

SculptLevelsResult sculptLayer(const ON_Mesh& mesh, SculptLayerOp op, const std::string& name, double strength)
{
    const auto kept = dataOf(mesh);
    Data d;
    std::string note;
    if (kept) {
        d = *kept;
        const Pending p = absorb(d, mesh, true);
        if (!p.why.empty()) return refused(p.why);
        if (p.count) note = plural(p.count, "point") + " sculpted since (most " + num(p.most) + ") kept in " + p.to;
    } else {
        // Layers without levels: the mesh as it is is level 0.
        if (op != SculptLayerOp::New) return refused("the mesh has no layers yet: SculptLayer New Name=... makes one");
        std::string why;
        if (!baseFrom(mesh, d, why)) return refused(why);
        if (int(d.base.size()) != mesh.VertexCount())
            note = "the mesh's points lying at one place were joined (" + std::to_string(mesh.VertexCount()) + " to " + std::to_string(d.base.size()) + ")";
    }
    auto addNote = [&](const std::string& more) { note += (note.empty() ? "" : "; ") + more; };
    auto find = [&](const std::string& n) {
        for (size_t k = 0; k < d.layers.size(); ++k)
            if (d.layers[k].name == n) return int(k);
        return -1;
    };
    auto names = [&] {
        std::string s;
        for (const Layer& l : d.layers) s += (s.empty() ? "" : ", ") + l.name;
        return s.empty() ? std::string("there are no layers") : "the layers are: " + s;
    };
    if (op == SculptLayerOp::New) {
        std::string n = name;
        if (n.empty())
            for (int k = int(d.layers.size()) + 1; n.empty() || find(n) >= 0; ++k) n = "Layer" + std::to_string(k);
        if (find(n) >= 0) return refused("there is a layer named " + n + " already");
        Layer l;
        l.name = n, l.level = d.current;
        d.layers.push_back(std::move(l));
        d.currentLayer = int(d.layers.size()) - 1;
        addNote("layer " + n + " made on level " + std::to_string(d.current) + ": what is sculpted from now on is kept in it");
        return finished(mesh, std::move(d), std::move(note));
    }
    if (op == SculptLayerOp::Current && name.empty()) {
        d.currentLayer = -1;
        addNote("what is sculpted from now on is kept in the level itself");
        return finished(mesh, std::move(d), std::move(note));
    }
    const int k = name.empty() ? d.currentLayer : find(name);
    if (k < 0) return refused((name.empty() ? std::string("no layer is the current one: give Name=") : "no layer named " + name) + "; " + names());
    Layer& l = d.layers[size_t(k)];
    const std::string shown = l.name;
    switch (op) {
    case SculptLayerOp::Strength:
        if (!std::isfinite(strength)) return refused("Strength is a number (1 is the layer as sculpted, 0 none of it)");
        l.strength = strength;
        addNote("layer " + shown + " at strength " + num(strength));
        break;
    case SculptLayerOp::On:
    case SculptLayerOp::Off:
        l.on = op == SculptLayerOp::On;
        addNote("layer " + shown + (l.on ? " on" : " off"));
        break;
    case SculptLayerOp::Current:
        d.currentLayer = k;
        addNote("what is sculpted from now on is kept in layer " + shown +
                (l.level != d.current ? " once its level (" + std::to_string(l.level) + ") is shown; on this level it is kept in the level itself" : ""));
        break;
    case SculptLayerOp::Merge:
    case SculptLayerOp::Delete: {
        if (op == SculptLayerOp::Merge) {
            const double e = l.on ? l.strength : 0;
            if (e != 0 && !l.d.empty()) {
                if (l.level == 0) {
                    Shape base;
                    base.p = d.base, base.f = d.faces;
                    addLocal(d.base, framesOf(base), l.d, e);
                } else {
                    auto& into = d.detail[size_t(l.level - 1)];
                    if (into.size() < l.d.size()) into.resize(l.d.size(), ON_3dVector::ZeroVector);
                    for (size_t i = 0; i < l.d.size(); ++i) into[i] += e * l.d[i];
                }
            }
            addNote("layer " + shown + " became part of level " + std::to_string(l.level) + " as it shows now");
        } else {
            addNote("layer " + shown + " deleted with what it held");
        }
        d.layers.erase(d.layers.begin() + k);
        if (d.currentLayer == k) d.currentLayer = -1;
        else if (d.currentLayer > k) --d.currentLayer;
        break;
    }
    case SculptLayerOp::New: break;
    }
    return finished(mesh, std::move(d), std::move(note));
}

}  // namespace dn
