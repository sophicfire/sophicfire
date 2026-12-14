// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Voxel objects (docs/commands/voxel.md, batch 18). See Voxel.h.
#include "core/Voxel.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <limits>
#include <map>
#include <unordered_set>

#include "core/Meshing.h"
#include "core/MeshWeld.h"

namespace dn {

namespace {

constexpr int kOff = 1 << 20;
constexpr std::uint64_t kMask = (std::uint64_t(1) << 21) - 1;

const int kDir[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};

// ---------------------------------------------------------------- the user data

// The cells a voxel object's mesh carries. The cells' place is the user data's own transform (m_userdata_xform), which
// openNURBS turns with the mesh; the cells themselves are shared between copies (never changed once made).
class DnVoxelData : public ON_UserData {
    ON_OBJECT_DECLARE(DnVoxelData);

public:
    DnVoxelData()
    {
        m_userdata_uuid = ON_CLASS_ID(DnVoxelData);
        m_application_uuid = ON_UuidFromString("6b0a3f6e-6a5d-4d43-9c2e-2f3f5e0d6b71");  // DNURBS
        m_userdata_copycount = 1;
    }
    std::shared_ptr<const VoxelGrid> grid;  // toWorld unused (m_userdata_xform holds it)
    int vertexCount = 0, faceCount = 0;     // the mesh the cells were saved with

    bool GetDescription(ON_wString& description) override
    {
        description = L"Sophicfire voxel cells";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
        bool ok = true;
        const VoxelGrid empty;
        const VoxelGrid& g = grid ? *grid : empty;
        ok = ok && a.WriteInt(vertexCount) && a.WriteInt(faceCount) && a.WriteDouble(g.gap);
        ok = ok && a.WriteInt(int(g.palette.size()));
        for (const ON_Color& c : g.palette) ok = ok && a.WriteColor(c);
        // The cells in key order (the same file for the same cells), as packed records: i, j, k (int32) and colour (uint16).
        std::vector<std::pair<std::uint64_t, std::uint16_t>> sorted(g.cells.begin(), g.cells.end());
        std::sort(sorted.begin(), sorted.end());
        std::vector<unsigned char> bytes;
        bytes.reserve(sorted.size() * 14);
        for (const auto& [key, c] : sorted) {
            int ijk[3];
            VoxelGrid::unkey(key, ijk[0], ijk[1], ijk[2]);
            for (int v : ijk) {
                const std::uint32_t u = std::uint32_t(v);
                for (int b = 0; b < 4; ++b) bytes.push_back((unsigned char)((u >> (8 * b)) & 0xff));
            }
            bytes.push_back((unsigned char)(c & 0xff));
            bytes.push_back((unsigned char)(c >> 8));
        }
        ok = ok && a.WriteInt(int(sorted.size()));
        ok = ok && a.WriteCompressedBuffer(bytes.size(), bytes.data());
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        bool ok = major == 1;
        auto g = std::make_shared<VoxelGrid>();
        int np = 0, nc = 0;
        ok = ok && a.ReadInt(&vertexCount) && a.ReadInt(&faceCount) && a.ReadDouble(&g->gap) && a.ReadInt(&np) && np >= 0;
        for (int i = 0; ok && i < np; ++i) {
            ON_Color c;
            ok = a.ReadColor(c);
            g->palette.push_back(c);
        }
        ok = ok && a.ReadInt(&nc) && nc >= 0;
        if (ok) {
            size_t size = 0;
            bool failed = false;
            ok = a.ReadCompressedBufferSize(&size) && size == size_t(nc) * 14;
            std::vector<unsigned char> bytes(ok ? size : 0);
            ok = ok && a.ReadCompressedBuffer(size, bytes.data(), &failed) && !failed;
            if (ok) {
                g->cells.reserve(size_t(nc));
                for (size_t r = 0; r < size_t(nc); ++r) {
                    const unsigned char* p = &bytes[r * 14];
                    int ijk[3];
                    for (int v = 0; v < 3; ++v) {
                        std::uint32_t u = 0;
                        for (int b = 0; b < 4; ++b) u |= std::uint32_t(p[v * 4 + b]) << (8 * b);
                        ijk[v] = int(u);
                    }
                    g->set(ijk[0], ijk[1], ijk[2], std::uint16_t(p[12] | (p[13] << 8)));
                }
            }
        }
        if (ok) grid = std::move(g);
        return a.EndRead3dmChunk() && ok;
    }
};

ON_OBJECT_IMPLEMENT(DnVoxelData, ON_UserData, "4a9e2c71-5b3d-4f08-9d6e-1c7a3b8f2e64");

const DnVoxelData* voxelData(const ON_Geometry& geometry)
{
    const auto* m = ON_Mesh::Cast(&geometry);
    if (!m) return nullptr;
    const auto* d = DnVoxelData::Cast(m->GetUserData(ON_CLASS_ID(DnVoxelData)));
    if (!d || !d->grid) return nullptr;
    if (d->vertexCount != m->VertexCount() || d->faceCount != m->FaceCount()) return nullptr;  // edited as a mesh since
    return d;
}

// ---------------------------------------------------------------- faces

// One face of a block, or a rectangle of them: on the plane axis `a` = `level` (own space), facing +a (`dir` 0) or -a
// (1), covering [u0, u1] x [v0, v1] along axes (a+1)%3 and (a+2)%3.
struct Rect {
    int a, dir, level, u0, v0, u1, v1;
    std::uint16_t colour;
};

// The faces showing, by colour and plane; with `merge` same-colour neighbours on one plane made into rectangles (taking
// the longest run along u, then as many rows along v as match).
std::vector<Rect> showingFaces(const VoxelGrid& g, bool merge, int onlyColour)
{
    // (axis, dir, level, colour) -> the cells' (u, v) on it.
    std::map<std::array<int, 4>, std::vector<std::pair<int, int>>> planes;
    for (const auto& [key, c] : g.cells) {
        if (onlyColour >= 0 && c != onlyColour) continue;
        int p[3];
        VoxelGrid::unkey(key, p[0], p[1], p[2]);
        for (int d = 0; d < 6; ++d) {
            if (g.has(p[0] + kDir[d][0], p[1] + kDir[d][1], p[2] + kDir[d][2])) continue;
            const int a = d / 2, dir = d % 2;
            const int level = p[a] + (dir == 0 ? 1 : 0);
            planes[{a, dir, level, int(c)}].emplace_back(p[(a + 1) % 3], p[(a + 2) % 3]);
        }
    }
    std::vector<Rect> out;
    for (auto& [k, cells] : planes) {
        const int a = k[0], dir = k[1], level = k[2];
        const auto colour = std::uint16_t(k[3]);
        if (!merge) {
            for (const auto& [u, v] : cells) out.push_back({a, dir, level, u, v, u + 1, v + 1, colour});
            continue;
        }
        // Sorted by v then u; greedy rectangles.
        std::sort(cells.begin(), cells.end(), [](const auto& x, const auto& y) { return x.second != y.second ? x.second < y.second : x.first < y.first; });
        auto key2 = [](int u, int v) { return (std::uint64_t(std::uint32_t(u + kOff)) << 32) | std::uint32_t(v + kOff); };
        std::unordered_set<std::uint64_t> left;
        left.reserve(cells.size() * 2);
        for (const auto& [u, v] : cells) left.insert(key2(u, v));
        for (const auto& [u, v] : cells) {
            if (!left.count(key2(u, v))) continue;
            int w = 1;
            while (left.count(key2(u + w, v))) ++w;
            int h = 1;
            for (;;) {
                bool row = true;
                for (int x = 0; x < w && row; ++x) row = left.count(key2(u + x, v + h)) != 0;
                if (!row) break;
                ++h;
            }
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) left.erase(key2(u + x, v + y));
            out.push_back({a, dir, level, u, v, u + w, v + h, colour});
        }
    }
    return out;
}

// A rectangle's corners in the own space, counter-clockwise seen from the side it faces.
std::array<ON_3dPoint, 4> corners(const Rect& r)
{
    auto pt = [&](int u, int v) {
        double p[3];
        p[r.a] = r.level, p[(r.a + 1) % 3] = u, p[(r.a + 2) % 3] = v;
        return ON_3dPoint(p[0], p[1], p[2]);
    };
    std::array<ON_3dPoint, 4> c = {pt(r.u0, r.v0), pt(r.u1, r.v0), pt(r.u1, r.v1), pt(r.u0, r.v1)};
    if (r.dir == 1) std::swap(c[1], c[3]);
    return c;
}

bool mirrors(const ON_Xform& xf) { return xf.Determinant() < 0; }

// The six faces' normals in the model (through the inverse transpose).
std::array<ON_3dVector, 6> modelNormals(const ON_Xform& xf)
{
    ON_Xform inv = xf;
    inv.Invert();
    std::array<ON_3dVector, 6> n;
    for (int d = 0; d < 6; ++d) {
        // (inverse)^T * n: row-vector times inverse.
        ON_3dVector v(0, 0, 0);
        for (int r = 0; r < 3; ++r) v[r] = inv[0][r] * kDir[d][0] + inv[1][r] * kDir[d][1] + inv[2][r] * kDir[d][2];
        v.Unitize();
        n[size_t(d)] = v;
    }
    return n;
}

ON_Mesh meshOfRects(const VoxelGrid& g, const std::vector<Rect>& rects)
{
    ON_Mesh m;
    const bool flip = mirrors(g.toWorld);
    const auto normals = modelNormals(g.toWorld);
    // Points joined within one plane and colour (flat shading in Rhino; the topology still finds the mesh closed).
    std::vector<std::unordered_map<std::uint64_t, int>> joined(1);
    std::map<std::array<int, 4>, int> group;  // (axis, dir, level, colour) -> a number for the joining key
    m.m_V.Reserve(int(rects.size()) * 2);
    m.m_F.Reserve(int(rects.size()));
    for (const Rect& r : rects) {
        const auto c = corners(r);
        const int gid = group.emplace(std::array<int, 4>{r.a, r.dir, r.level, int(r.colour)}, int(group.size())).first->second;
        if (size_t(gid) >= joined.size()) joined.resize(size_t(gid) + 1);
        int vi[4];
        for (int k = 0; k < 4; ++k) {
            const int x = int(std::lround(c[size_t(k)].x)), y = int(std::lround(c[size_t(k)].y)), z = int(std::lround(c[size_t(k)].z));
            const std::uint64_t key = VoxelGrid::key(x, y, z);
            auto& J = joined[size_t(gid)];
            auto it = J.find(key);
            if (it == J.end()) {
                const int n = m.m_V.Count();
                m.SetVertex(n, g.toWorld * c[size_t(k)]);
                m.m_C.Append(g.colourOf(r.colour));
                m.m_N.Append(ON_3fVector(normals[size_t(r.a * 2 + r.dir)]));
                it = J.emplace(key, n).first;
            }
            vi[k] = it->second;
        }
        if (flip) std::swap(vi[1], vi[3]);
        m.SetQuad(m.m_F.Count(), vi[0], vi[1], vi[2], vi[3]);
    }
    if (m.m_F.Count() == 0) return ON_Mesh();
    m.ComputeFaceNormals();
    return m;
}


}  // namespace

// ---------------------------------------------------------------- VoxelGrid

std::uint64_t VoxelGrid::key(int i, int j, int k)
{
    return ((std::uint64_t(i + kOff) & kMask) << 42) | ((std::uint64_t(j + kOff) & kMask) << 21) | (std::uint64_t(k + kOff) & kMask);
}

void VoxelGrid::unkey(std::uint64_t key, int& i, int& j, int& k)
{
    i = int((key >> 42) & kMask) - kOff;
    j = int((key >> 21) & kMask) - kOff;
    k = int(key & kMask) - kOff;
}

std::optional<std::uint16_t> VoxelGrid::at(int i, int j, int k) const
{
    auto it = cells.find(key(i, j, k));
    if (it == cells.end()) return std::nullopt;
    return it->second;
}

std::uint16_t VoxelGrid::colourIndex(const ON_Color& c)
{
    const ON_Color plain(c.Red(), c.Green(), c.Blue());
    for (size_t i = 0; i < palette.size(); ++i)
        if (palette[i].Red() == plain.Red() && palette[i].Green() == plain.Green() && palette[i].Blue() == plain.Blue())
            return std::uint16_t(i);
    if (palette.size() >= 65535) return 0;
    palette.push_back(plain);
    return std::uint16_t(palette.size() - 1);
}

ON_Color VoxelGrid::colourOf(std::uint16_t index) const
{
    return index < palette.size() ? palette[index] : ON_Color(200, 200, 200);
}

bool VoxelGrid::bounds(int lo[3], int hi[3]) const
{
    if (cells.empty()) return false;
    for (int a = 0; a < 3; ++a) lo[a] = std::numeric_limits<int>::max(), hi[a] = std::numeric_limits<int>::min();
    for (const auto& [key, c] : cells) {
        int p[3];
        unkey(key, p[0], p[1], p[2]);
        for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
    }
    return true;
}

std::vector<size_t> VoxelGrid::counts() const
{
    std::vector<size_t> n(palette.size(), 0);
    for (const auto& [key, c] : cells)
        if (c < n.size()) ++n[c];
    return n;
}

std::uint16_t VoxelGrid::mostUsed() const
{
    const auto n = counts();
    if (n.empty()) return 0;
    return std::uint16_t(std::max_element(n.begin(), n.end()) - n.begin());
}

double VoxelGrid::cellSize() const
{
    return (toWorld * ON_3dVector(1, 0, 0)).Length();
}

ON_3dPoint VoxelGrid::toLocal(const ON_3dPoint& p) const
{
    ON_Xform inv = toWorld;
    inv.Invert();
    return inv * p;
}

void VoxelGrid::compactPalette()
{
    const auto n = counts();
    std::vector<int> renumber(palette.size(), -1);
    std::vector<ON_Color> kept;
    for (size_t i = 0; i < palette.size(); ++i)
        if (n[i]) renumber[i] = int(kept.size()), kept.push_back(palette[i]);
    for (auto& [key, c] : cells)
        if (c < renumber.size() && renumber[c] >= 0) c = std::uint16_t(renumber[c]);
    palette = std::move(kept);
}

ON_Xform voxelPlacement(const ON_Plane& plane, double cellSize)
{
    ON_Xform toPlane;
    toPlane.Rotation(ON_xy_plane, plane);  // the own space's axes onto the plane's
    return toPlane * ON_Xform::DiagonalTransformation(cellSize > 0 ? cellSize : 1);
}

// ---------------------------------------------------------------- the object

ON_Mesh voxelBlockyMesh(const VoxelGrid& g, bool merge, int onlyColour)
{
    return meshOfRects(g, showingFaces(g, merge, onlyColour));
}

ON_Mesh voxelObjectMesh(const VoxelGrid& g)
{
    ON_Mesh m = voxelBlockyMesh(g);
    if (m.FaceCount() == 0) return m;
    auto* d = new DnVoxelData;
    auto own = std::make_shared<VoxelGrid>(g);
    own->toWorld = ON_Xform::IdentityTransformation;
    d->grid = std::move(own);
    d->m_userdata_xform = g.toWorld;
    d->vertexCount = m.VertexCount();
    d->faceCount = m.FaceCount();
    if (!m.AttachUserData(d)) delete d;
    return m;
}

std::optional<VoxelGrid> voxelOf(const ON_Geometry& geometry)
{
    const DnVoxelData* d = voxelData(geometry);
    if (!d) return std::nullopt;
    VoxelGrid g = *d->grid;
    g.toWorld = d->m_userdata_xform;
    return g;
}

bool isVoxel(const ON_Geometry& geometry) { return voxelData(geometry) != nullptr; }

std::vector<std::pair<ON_Color, std::shared_ptr<const DisplayMesh>>> voxelDisplayPieces(const std::shared_ptr<const ON_Geometry>& geometry)
{
    using Pieces = std::vector<std::pair<ON_Color, std::shared_ptr<const DisplayMesh>>>;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, Pieces>> cache;
    if (!geometry) return {};
    auto it = cache.find(geometry.get());
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == geometry) return it->second.second;
    for (auto e = cache.begin(); e != cache.end();) e = e->second.first.expired() ? cache.erase(e) : std::next(e);
    Pieces pieces;
    const DnVoxelData* d = voxelData(*geometry);
    if (!d) {
        cache[geometry.get()] = {geometry, pieces};
        return pieces;
    }
    VoxelGrid g = *d->grid;  // shares nothing changeable; copied for its transform
    g.toWorld = d->m_userdata_xform;
    const bool flip = mirrors(g.toWorld);
    const auto normals = modelNormals(g.toWorld);
    std::vector<DisplayMesh> meshes(g.palette.size() + 1);
    auto addQuad = [&](DisplayMesh& dm, std::array<ON_3dPoint, 4> c, int dir) {
        if (flip) std::swap(c[1], c[3]);
        const int base = int(dm.vertices.size());
        for (const ON_3dPoint& p : c) {
            dm.vertices.push_back(g.toWorld * p);
            dm.normals.push_back(normals[size_t(dir)]);
        }
        dm.faces.push_back({base, base + 1, base + 2, base + 3});
    };
    auto slot = [&](std::uint16_t c) -> DisplayMesh& { return meshes[c < g.palette.size() ? c : g.palette.size()]; };
    const double gap = std::clamp(g.gap, 0.0, 0.5);
    if (gap <= 0) {
        for (const Rect& r : showingFaces(g, true, -1)) addQuad(slot(r.colour), corners(r), r.a * 2 + r.dir);
    } else {
        // Every block showing drawn whole, a little smaller (its hidden sides show through the gaps).
        const double s = gap / 2;
        for (const auto& [key, c] : g.cells) {
            int p[3];
            VoxelGrid::unkey(key, p[0], p[1], p[2]);
            bool showing = false;
            for (int k = 0; k < 6 && !showing; ++k) showing = !g.has(p[0] + kDir[k][0], p[1] + kDir[k][1], p[2] + kDir[k][2]);
            if (!showing) continue;
            DisplayMesh& dm = slot(c);
            const double lo[3] = {p[0] + s, p[1] + s, p[2] + s}, hi[3] = {p[0] + 1 - s, p[1] + 1 - s, p[2] + 1 - s};
            for (int k = 0; k < 6; ++k) {
                const int a = k / 2, dir = k % 2, u = (a + 1) % 3, v = (a + 2) % 3;
                auto pt = [&](bool uh, bool vh) {
                    double q[3];
                    q[a] = dir == 0 ? hi[a] : lo[a];
                    q[u] = uh ? hi[u] : lo[u];
                    q[v] = vh ? hi[v] : lo[v];
                    return ON_3dPoint(q[0], q[1], q[2]);
                };
                std::array<ON_3dPoint, 4> cs = {pt(false, false), pt(true, false), pt(true, true), pt(false, true)};
                if (dir == 1) std::swap(cs[1], cs[3]);
                addQuad(dm, cs, k);
            }
        }
    }
    for (size_t i = 0; i < meshes.size(); ++i) {
        if (meshes[i].faces.empty()) continue;
        const ON_Color c = i < g.palette.size() ? g.palette[i] : ON_Color(200, 200, 200);
        pieces.emplace_back(c, std::make_shared<const DisplayMesh>(std::move(meshes[i])));
    }
    cache[geometry.get()] = {geometry, pieces};
    return pieces;
}

// ---------------------------------------------------------------- picking

void VoxelHit::placeCell(int out[3]) const
{
    for (int a = 0; a < 3; ++a) out[a] = onPlate ? cell[a] : cell[a] + normal[a];
}

std::optional<VoxelHit> voxelRayHit(const VoxelGrid& g, const ON_Line& ray, int plateSize)
{
    const ON_3dPoint o = g.toLocal(ray.from);
    const ON_3dVector d = g.toLocal(ray.to) - o;
    if (d.Length() <= 0) return std::nullopt;
    std::optional<VoxelHit> best;
    double bestT = std::numeric_limits<double>::max();
    int lo[3], hi[3];
    if (g.bounds(lo, hi)) {
        // The box round the cells, then cell by cell along the line (Amanatides and Woo).
        double t0 = 0, t1 = std::numeric_limits<double>::max();
        int enterAxis = -1;
        bool miss = false;
        for (int a = 0; a < 3 && !miss; ++a) {
            const double bmin = lo[a], bmax = hi[a] + 1;
            if (std::abs(d[a]) < 1e-300) {
                if (o[a] < bmin || o[a] > bmax) miss = true;
                continue;
            }
            double ta = (bmin - o[a]) / d[a], tb = (bmax - o[a]) / d[a];
            if (ta > tb) std::swap(ta, tb);
            if (ta > t0) t0 = ta, enterAxis = a;
            t1 = std::min(t1, tb);
            if (t0 > t1) miss = true;
        }
        if (!miss) {
            const double tStart = t0;
            int c[3], step[3];
            double tMax[3], tDelta[3];
            for (int a = 0; a < 3; ++a) {
                const double p = o[a] + d[a] * (tStart + 1e-9 * (1 + std::abs(tStart)));
                c[a] = std::clamp(int(std::floor(p)), lo[a], hi[a]);
                step[a] = d[a] > 0 ? 1 : d[a] < 0 ? -1 : 0;
                if (step[a] == 0) {
                    tMax[a] = tDelta[a] = std::numeric_limits<double>::max();
                } else {
                    const double next = step[a] > 0 ? c[a] + 1 : c[a];
                    tMax[a] = (next - o[a]) / d[a];
                    tDelta[a] = std::abs(1 / d[a]);
                }
            }
            int normalAxis = enterAxis;
            double tHere = tStart;
            for (int guard = 0; guard < 1 << 22; ++guard) {
                if (g.has(c[0], c[1], c[2])) {
                    VoxelHit h;
                    for (int a = 0; a < 3; ++a) h.cell[a] = c[a], h.normal[a] = 0;
                    if (normalAxis < 0) {  // started inside the box: the axis the line runs along most, towards the viewer
                        normalAxis = 0;
                        for (int a = 1; a < 3; ++a)
                            if (std::abs(d[a]) > std::abs(d[normalAxis])) normalAxis = a;
                    }
                    h.normal[normalAxis] = d[normalAxis] > 0 ? -1 : 1;
                    h.point = g.toModel(o + d * tHere);
                    best = h;
                    bestT = tHere;
                    break;
                }
                int a = 0;
                if (tMax[1] < tMax[a]) a = 1;
                if (tMax[2] < tMax[a]) a = 2;
                tHere = tMax[a];
                if (tHere > t1) break;
                c[a] += step[a];
                tMax[a] += tDelta[a];
                normalAxis = a;
                if (c[a] < lo[a] || c[a] > hi[a]) break;
            }
        }
    }
    if (plateSize > 0 && std::abs(d.z) > 1e-300) {
        const double t = -o.z / d.z;
        if (t > 0 && t < bestT) {
            const ON_3dPoint p = o + d * t;
            const int half = plateSize / 2;
            const int i = int(std::floor(p.x)), j = int(std::floor(p.y));
            if (i >= -half && i < plateSize - half && j >= -half && j < plateSize - half) {
                VoxelHit h;
                h.cell[0] = i, h.cell[1] = j, h.cell[2] = d.z < 0 ? 0 : -1;  // from below: the cell under the floor
                h.onPlate = true;
                h.normal[0] = h.normal[1] = 0, h.normal[2] = d.z < 0 ? 1 : -1;
                h.point = g.toModel(p);
                best = h;
            }
        }
    }
    return best;
}

// ---------------------------------------------------------------- whole-object edits

size_t voxelHollow(VoxelGrid& g)
{
    std::vector<std::uint64_t> inner;
    for (const auto& [key, c] : g.cells) {
        int p[3];
        VoxelGrid::unkey(key, p[0], p[1], p[2]);
        bool all = true;
        for (int d = 0; d < 6 && all; ++d) all = g.has(p[0] + kDir[d][0], p[1] + kDir[d][1], p[2] + kDir[d][2]);
        if (all) inner.push_back(key);
    }
    for (auto k : inner) g.cells.erase(k);
    return inner.size();
}

size_t voxelFill(VoxelGrid& g, std::uint16_t colour)
{
    int lo[3], hi[3];
    if (!g.bounds(lo, hi)) return 0;
    // The box one cell larger all round; flood the outside from its corner.
    const long nx = hi[0] - lo[0] + 3, ny = hi[1] - lo[1] + 3, nz = hi[2] - lo[2] + 3;
    if (double(nx) * double(ny) * double(nz) > 256e6) return 0;
    std::vector<char> outside(size_t(nx * ny * nz), 0);
    auto idx = [&](long x, long y, long z) { return (size_t(z) * size_t(ny) + size_t(y)) * size_t(nx) + size_t(x); };
    auto taken = [&](long x, long y, long z) { return g.has(int(x) + lo[0] - 1, int(y) + lo[1] - 1, int(z) + lo[2] - 1); };
    std::vector<size_t> stack = {0};
    outside[0] = 1;
    while (!stack.empty()) {
        const size_t id = stack.back();
        stack.pop_back();
        const long x = long(id % size_t(nx)), y = long((id / size_t(nx)) % size_t(ny)), z = long(id / (size_t(nx) * size_t(ny)));
        for (const auto& dd : kDir) {
            const long X = x + dd[0], Y = y + dd[1], Z = z + dd[2];
            if (X < 0 || Y < 0 || Z < 0 || X >= nx || Y >= ny || Z >= nz) continue;
            const size_t n = idx(X, Y, Z);
            if (outside[n] || taken(X, Y, Z)) continue;
            outside[n] = 1;
            stack.push_back(n);
        }
    }
    size_t added = 0;
    for (long z = 1; z + 1 < nz; ++z)
        for (long y = 1; y + 1 < ny; ++y)
            for (long x = 1; x + 1 < nx; ++x)
                if (!outside[idx(x, y, z)] && !taken(x, y, z)) {
                    g.set(int(x) + lo[0] - 1, int(y) + lo[1] - 1, int(z) + lo[2] - 1, colour);
                    ++added;
                }
    return added;
}

size_t voxelBox(VoxelGrid& g, const int a[3], const int b[3], VoxelBoxAction action, std::uint16_t colour)
{
    int lo[3], hi[3];
    double volume = 1;
    for (int k = 0; k < 3; ++k) lo[k] = std::min(a[k], b[k]), hi[k] = std::max(a[k], b[k]), volume *= double(hi[k] - lo[k] + 1);
    if (volume > double(kVoxelMaxCells)) return 0;
    size_t n = 0;
    for (int k = lo[2]; k <= hi[2]; ++k)
        for (int j = lo[1]; j <= hi[1]; ++j)
            for (int i = lo[0]; i <= hi[0]; ++i) {
                if (action == VoxelBoxAction::Remove) {
                    n += g.erase(i, j, k) ? 1 : 0;
                    continue;
                }
                auto it = g.cells.find(VoxelGrid::key(i, j, k));
                if (action == VoxelBoxAction::Paint) {
                    if (it != g.cells.end() && it->second != colour) it->second = colour, ++n;
                } else if (it == g.cells.end() || it->second != colour) {
                    g.set(i, j, k, colour);
                    ++n;
                }
            }
    return n;
}

std::vector<std::uint64_t> voxelMove(VoxelGrid& g, const std::vector<std::uint64_t>& moved, int di, int dj, int dk)
{
    std::vector<std::pair<std::uint64_t, std::uint16_t>> taken;
    for (auto k : moved)
        if (auto it = g.cells.find(k); it != g.cells.end()) taken.emplace_back(k, it->second);
    for (const auto& [k, c] : taken) g.cells.erase(k);
    std::vector<std::uint64_t> now;
    for (const auto& [k, c] : taken) {
        int p[3];
        VoxelGrid::unkey(k, p[0], p[1], p[2]);
        const auto nk = VoxelGrid::key(p[0] + di, p[1] + dj, p[2] + dk);
        g.cells[nk] = c;
        now.push_back(nk);
    }
    return now;
}

// ---------------------------------------------------------------- VoxelFromImage

const char* voxelImageShapeName(VoxelImageShape s)
{
    switch (s) {
    case VoxelImageShape::Round: return "Round";
    case VoxelImageShape::Relief: return "Relief";
    case VoxelImageShape::Flat: return "Flat";
    }
    return "Round";
}

namespace {

double colourDistance(int r1, int g1, int b1, double r2, double g2, double b2)
{
    return std::sqrt((r1 - r2) * (r1 - r2) + (g1 - g2) * (g1 - g2) + (b1 - b2) * (b1 - b2));
}
int red(std::uint32_t p) { return int((p >> 16) & 0xff); }
int green(std::uint32_t p) { return int((p >> 8) & 0xff); }
int blue(std::uint32_t p) { return int(p & 0xff); }
int alpha(std::uint32_t p) { return int(p >> 24); }

// The background's average colour (the border's pixels), as doubles.
std::array<double, 3> borderAverage(const RgbaImage& img)
{
    std::array<double, 3> sum = {0, 0, 0};
    double n = 0;
    auto add = [&](int x, int y) {
        const auto p = img.at(x, y);
        sum[0] += red(p), sum[1] += green(p), sum[2] += blue(p), n += 1;
    };
    for (int x = 0; x < img.width; ++x) add(x, 0), add(x, img.height - 1);
    for (int y = 0; y < img.height; ++y) add(0, y), add(img.width - 1, y);
    if (n > 0)
        for (double& v : sum) v /= n;
    return sum;
}

// Down to w x h by the nearest pixel (no blending, as DONG VOXEL draws it).
RgbaImage nearestScaled(const RgbaImage& img, int w, int h)
{
    RgbaImage out;
    out.width = w, out.height = h;
    out.pixels.resize(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y) {
        const int sy = std::min(img.height - 1, int((y + 0.5) * img.height / h));
        for (int x = 0; x < w; ++x) {
            const int sx = std::min(img.width - 1, int((x + 0.5) * img.width / w));
            out.pixels[size_t(y) * size_t(w) + size_t(x)] = img.at(sx, sy);
        }
    }
    return out;
}

}  // namespace

ON_Color imageBackground(const RgbaImage& img)
{
    if (img.width <= 0 || img.height <= 0) return ON_Color::White;
    const auto b = borderAverage(img);
    return ON_Color(int(std::lround(b[0])), int(std::lround(b[1])), int(std::lround(b[2])));
}

std::vector<ON_Color> medianCut(std::vector<ON_Color> colours, int n)
{
    if (colours.empty()) return {ON_Color(128, 128, 128)};
    n = std::max(1, n);
    auto ch = [](const ON_Color& c, int k) { return k == 0 ? c.Red() : k == 1 ? c.Green() : c.Blue(); };
    if (int(colours.size()) <= n) {
        std::vector<ON_Color> out;
        for (const ON_Color& c : colours)
            if (std::none_of(out.begin(), out.end(), [&](const ON_Color& o) { return o == c; })) out.push_back(c);
        return out;
    }
    std::vector<std::vector<ON_Color>> buckets = {std::move(colours)};
    while (int(buckets.size()) < n) {
        int best = -1, bestRange = -1, bestCh = 0;
        for (size_t i = 0; i < buckets.size(); ++i) {
            if (buckets[i].size() < 2) continue;
            for (int k = 0; k < 3; ++k) {
                int mn = 255, mx = 0;
                for (const ON_Color& c : buckets[i]) mn = std::min(mn, ch(c, k)), mx = std::max(mx, ch(c, k));
                if (mx - mn > bestRange) bestRange = mx - mn, best = int(i), bestCh = k;
            }
        }
        if (best < 0 || bestRange <= 0) break;
        auto bucket = std::move(buckets[size_t(best)]);
        std::sort(bucket.begin(), bucket.end(), [&](const ON_Color& a, const ON_Color& b) { return ch(a, bestCh) < ch(b, bestCh); });
        const size_t mid = bucket.size() / 2;
        std::vector<ON_Color> left(bucket.begin(), bucket.begin() + long(mid)), right(bucket.begin() + long(mid), bucket.end());
        buckets[size_t(best)] = std::move(left);
        buckets.insert(buckets.begin() + best + 1, std::move(right));
    }
    std::vector<ON_Color> out;
    for (const auto& b : buckets) {
        if (b.empty()) {
            out.emplace_back(128, 128, 128);
            continue;
        }
        double s[3] = {0, 0, 0};
        for (const ON_Color& c : b) s[0] += c.Red(), s[1] += c.Green(), s[2] += c.Blue();
        out.emplace_back(int(std::lround(s[0] / double(b.size()))), int(std::lround(s[1] / double(b.size()))),
                         int(std::lround(s[2] / double(b.size()))));
    }
    return out;
}

VoxelGrid voxelsFromImage(const RgbaImage& src, const VoxelImageSettings& s, std::string* why)
{
    VoxelGrid g;
    g.gap = std::clamp(s.gap, 0.0, 0.5);
    if (src.width <= 0 || src.height <= 0 || src.pixels.size() < size_t(src.width) * size_t(src.height)) {
        if (why) *why = "The picture is empty.";
        return g;
    }
    const int res = std::clamp(s.resolution, 1, 1000);
    const double aspect = double(src.width) / double(src.height);
    int w, h;
    if (aspect >= 1) w = res, h = std::max(1, int(std::lround(res / aspect)));
    else h = res, w = std::max(1, int(std::lround(res * aspect)));
    const RgbaImage img = nearestScaled(src, w, h);
    const auto bg = borderAverage(img);
    // What stands out from the background (and is not see-through).
    std::vector<char> mask(size_t(w) * size_t(h), 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const auto p = img.at(x, y);
            if (alpha(p) < 100) continue;
            if (colourDistance(red(p), green(p), blue(p), bg[0], bg[1], bg[2]) < 45) continue;
            mask[size_t(y) * size_t(w) + size_t(x)] = 1;
        }
    // Steps in from the outline (the outline's pixels 1).
    std::vector<int> dist(mask.size(), 0);
    std::deque<std::pair<int, int>> queue;
    const int nb[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            if (!mask[size_t(y) * size_t(w) + size_t(x)]) continue;
            bool edge = false;
            for (const auto& d : nb) {
                const int X = x + d[0], Y = y + d[1];
                if (X < 0 || X >= w || Y < 0 || Y >= h || !mask[size_t(Y) * size_t(w) + size_t(X)]) edge = true;
            }
            if (edge) dist[size_t(y) * size_t(w) + size_t(x)] = 1, queue.emplace_back(x, y);
        }
    while (!queue.empty()) {
        const auto [cx, cy] = queue.front();
        queue.pop_front();
        const int cd = dist[size_t(cy) * size_t(w) + size_t(cx)];
        for (const auto& d : nb) {
            const int X = cx + d[0], Y = cy + d[1];
            if (X < 0 || X >= w || Y < 0 || Y >= h) continue;
            const size_t i = size_t(Y) * size_t(w) + size_t(X);
            if (!mask[i] || dist[i] > 0) continue;
            dist[i] = cd + 1;
            queue.emplace_back(X, Y);
        }
    }
    const int maxDist = std::max(1, *std::max_element(dist.begin(), dist.end()));
    const int T = std::clamp(s.thickness, 1, 1000);
    // The colours: median cut over the picture's pixels (not the background's).
    std::vector<ON_Color> all;
    for (size_t i = 0; i < mask.size(); ++i)
        if (mask[i]) all.emplace_back(red(img.pixels[i]), green(img.pixels[i]), blue(img.pixels[i]));
    if (all.empty()) {
        if (why) *why = "Nothing in the picture stands out from its background.";
        return g;
    }
    const std::vector<ON_Color> palette = medianCut(all, s.colours);
    auto nearest = [&](std::uint32_t p) {
        int best = 0;
        double bestD = std::numeric_limits<double>::max();
        for (size_t i = 0; i < palette.size(); ++i) {
            const double dr = red(p) - palette[i].Red(), dg = green(p) - palette[i].Green(), db = blue(p) - palette[i].Blue();
            const double dd = dr * dr + dg * dg + db * db;
            if (dd < bestD) bestD = dd, best = int(i);
        }
        return best;
    };
    g.palette = palette;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t idx = size_t(y) * size_t(w) + size_t(x);
            if (!mask[idx]) continue;
            int depth = T;
            if (s.shape == VoxelImageShape::Relief) {
                const auto p = img.pixels[idx];
                const double lum = (red(p) * 0.299 + green(p) * 0.587 + blue(p) * 0.114) / 255;
                depth = std::max(1, int(std::lround(T * (0.3 + lum * 0.7))));
            } else if (s.shape == VoxelImageShape::Round) {
                const double t = double(dist[idx]) / maxDist;
                depth = std::max(1, int(std::lround(T * std::sqrt(std::max(0.0, 1 - (1 - t) * (1 - t))))));
            }
            const auto colour = std::uint16_t(nearest(img.pixels[idx]));
            const int i = x - w / 2, k = h - 1 - y;
            if (s.centered) {
                const int half = depth / 2;
                for (int z = -half; z <= half; ++z) g.set(i, -z, k, colour);
            } else {
                for (int z = 0; z < depth; ++z) g.set(i, -z, k, colour);
            }
        }
    // The palette by how many cells have each colour, unused ones dropped (as DONG VOXEL lists it).
    const auto n = g.counts();
    std::vector<int> order(g.palette.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return n[size_t(a)] > n[size_t(b)]; });
    std::vector<int> renumber(g.palette.size(), 0);
    std::vector<ON_Color> sorted;
    for (int o : order)
        if (n[size_t(o)]) renumber[size_t(o)] = int(sorted.size()), sorted.push_back(g.palette[size_t(o)]);
    for (auto& [key, c] : g.cells) c = std::uint16_t(renumber[c]);
    g.palette = std::move(sorted);
    return g;
}

// ---------------------------------------------------------------- VoxelFromObjects

VoxelGrid voxelsFromMeshes(const std::vector<std::pair<const ON_Mesh*, ON_Color>>& meshes, double h, std::string* why)
{
    VoxelGrid g;
    if (!(h > 0)) {
        if (why) *why = "The cell size must be more than 0.";
        return g;
    }
    g.toWorld = ON_Xform::DiagonalTransformation(h);
    ON_BoundingBox box;
    for (const auto& [m, c] : meshes)
        if (m && m->VertexCount()) box.Union(m->BoundingBox());
    if (!box.IsValid()) {
        if (why) *why = "Nothing to fill.";
        return g;
    }
    int lo[3], n[3];
    double cells = 1;
    for (int a = 0; a < 3; ++a) {
        lo[a] = int(std::floor(box.m_min[a] / h)) - 1;
        n[a] = int(std::ceil(box.m_max[a] / h)) + 1 - lo[a];
        cells *= n[a];
    }
    if (cells > 128e6) {
        if (why) *why = "That would make too many cells; use a larger CellSize.";
        return g;
    }
    const size_t N = size_t(n[0]) * size_t(n[1]) * size_t(n[2]);
    auto at = [&](int i, int j, int k) { return (size_t(k) * size_t(n[1]) + size_t(j)) * size_t(n[0]) + size_t(i); };
    for (const auto& [mesh, colour] : meshes) {
        if (!mesh || mesh->FaceCount() == 0) continue;
        std::vector<std::array<ON_3dPoint, 3>> tris;
        for (int f = 0; f < mesh->FaceCount(); ++f) {
            const ON_MeshFace& F = mesh->m_F[f];
            tris.push_back({mesh->Vertex(F.vi[0]), mesh->Vertex(F.vi[1]), mesh->Vertex(F.vi[2])});
            if (F.IsQuad()) tris.push_back({mesh->Vertex(F.vi[0]), mesh->Vertex(F.vi[2]), mesh->Vertex(F.vi[3])});
        }
        std::vector<unsigned char> votes(N, 0);
        // Along each axis a: lines through the cells' middles; each face crossed changes the winding number by one
        // (+1 going in: the face's normal against the line).
        for (int a = 0; a < 3; ++a) {
            const int u = (a + 1) % 3, v = (a + 2) % 3;
            std::vector<std::vector<std::pair<double, int>>> lines(size_t(n[u]) * size_t(n[v]));
            for (const auto& t : tris) {
                double pu[3], pv[3], pa[3];
                for (int q = 0; q < 3; ++q) pu[q] = t[size_t(q)][u] / h - lo[u] - 0.5, pv[q] = t[size_t(q)][v] / h - lo[v] - 0.5, pa[q] = t[size_t(q)][a] / h - lo[a] - 0.5;
                const double area = (pu[1] - pu[0]) * (pv[2] - pv[0]) - (pu[2] - pu[0]) * (pv[1] - pv[0]);
                if (area == 0) continue;
                const int sign = area > 0 ? -1 : 1;  // normal along +a (area > 0): leaving, the winding drops
                int o[3] = {0, 1, 2};
                if (area < 0) std::swap(o[1], o[2]);  // counter-clockwise for the inside test
                const int u0 = std::max(0, int(std::ceil(std::min({pu[0], pu[1], pu[2]})))),
                          u1 = std::min(n[u] - 1, int(std::floor(std::max({pu[0], pu[1], pu[2]}))));
                const int v0 = std::max(0, int(std::ceil(std::min({pv[0], pv[1], pv[2]})))),
                          v1 = std::min(n[v] - 1, int(std::floor(std::max({pv[0], pv[1], pv[2]}))));
                for (int jv = v0; jv <= v1; ++jv)
                    for (int iu = u0; iu <= u1; ++iu) {
                        // Inside with the top-left rule, so a line through an edge shared by two faces counts once.
                        bool in = true;
                        double w[3];
                        for (int e = 0; e < 3 && in; ++e) {
                            const int A = o[e], B = o[(e + 1) % 3];
                            const double ex = pu[B] - pu[A], ey = pv[B] - pv[A];
                            const double val = ex * (jv - pv[A]) - ey * (iu - pu[A]);
                            w[e] = val;
                            if (val < 0) in = false;
                            else if (val == 0 && !(ey < 0 || (ey == 0 && ex > 0))) in = false;
                        }
                        if (!in) continue;
                        // Where along a: barycentric weights (w[e] is the weight of the corner opposite edge e).
                        const double sum = w[0] + w[1] + w[2];
                        if (sum <= 0) continue;
                        const double depth = (w[1] * pa[o[0]] + w[2] * pa[o[1]] + w[0] * pa[o[2]]) / sum;
                        lines[size_t(jv) * size_t(n[u]) + size_t(iu)].emplace_back(depth, sign);
                    }
            }
            for (int jv = 0; jv < n[v]; ++jv)
                for (int iu = 0; iu < n[u]; ++iu) {
                    auto& L = lines[size_t(jv) * size_t(n[u]) + size_t(iu)];
                    if (L.empty()) continue;
                    std::sort(L.begin(), L.end());
                    int wind = 0;
                    size_t next = 0;
                    for (int ia = 0; ia < n[a]; ++ia) {
                        while (next < L.size() && L[next].first < ia) wind += L[next++].second;
                        if (wind == 0) continue;
                        int c[3];
                        c[a] = ia, c[u] = iu, c[v] = jv;
                        ++votes[at(c[0], c[1], c[2])];
                    }
                }
        }
        const std::uint16_t ci = g.colourIndex(colour);
        for (int k = 0; k < n[2]; ++k)
            for (int j = 0; j < n[1]; ++j)
                for (int i = 0; i < n[0]; ++i)
                    if (votes[at(i, j, k)] >= 2 && !g.has(i + lo[0], j + lo[1], k + lo[2])) {
                        if (g.size() >= kVoxelMaxCells) {
                            if (why) *why = "That would make too many cells; use a larger CellSize.";
                            return VoxelGrid();
                        }
                        g.set(i + lo[0], j + lo[1], k + lo[2], ci);
                    }
    }
    g.compactPalette();
    if (g.empty() && why) *why = "No cell's middle is inside; try a smaller CellSize, or close the objects.";
    return g;
}


// ---------------------------------------------------------------- VoxelToMesh

std::vector<std::pair<ON_Color, ON_Mesh>> voxelBlockyMeshes(const VoxelGrid& g)
{
    std::vector<std::pair<ON_Color, ON_Mesh>> out;
    const auto n = g.counts();
    for (size_t c = 0; c < g.palette.size(); ++c) {
        if (!n[c]) continue;
        ON_Mesh m = voxelBlockyMesh(g, true, int(c));
        if (m.FaceCount()) out.emplace_back(g.palette[c], std::move(m));
    }
    return out;
}

// ---------------------------------------------------------------- DONG VOXEL project files

namespace {

// A small JSON reader: enough for a project file (objects, arrays, numbers, strings, true / false / null).
struct Json {
    enum class T { Null, Bool, Num, Str, Arr, Obj } t = T::Null;
    double num = 0;
    bool b = false;
    std::string str;
    std::vector<Json> arr;
    std::vector<std::pair<std::string, Json>> obj;
    const Json* get(const char* k) const
    {
        for (const auto& [n, v] : obj)
            if (n == k) return &v;
        return nullptr;
    }
    double number(const char* k, double fallback) const
    {
        const Json* v = get(k);
        return v && v->t == T::Num ? v->num : fallback;
    }
};

class JsonReader {
public:
    explicit JsonReader(const std::string& s) : m_s(s) {}
    bool value(Json& out, int depth = 0)
    {
        if (depth > 64) return false;
        space();
        if (m_i >= m_s.size()) return false;
        const char c = m_s[m_i];
        if (c == '{') {
            out.t = Json::T::Obj;
            ++m_i;
            space();
            if (peek('}')) return ++m_i, true;
            for (;;) {
                space();
                std::string k;
                if (!string(k)) return false;
                space();
                if (!peek(':')) return false;
                ++m_i;
                Json v;
                if (!value(v, depth + 1)) return false;
                out.obj.emplace_back(std::move(k), std::move(v));
                space();
                if (peek(',')) {
                    ++m_i;
                    continue;
                }
                if (peek('}')) return ++m_i, true;
                return false;
            }
        }
        if (c == '[') {
            out.t = Json::T::Arr;
            ++m_i;
            space();
            if (peek(']')) return ++m_i, true;
            for (;;) {
                Json v;
                if (!value(v, depth + 1)) return false;
                out.arr.push_back(std::move(v));
                space();
                if (peek(',')) {
                    ++m_i;
                    continue;
                }
                if (peek(']')) return ++m_i, true;
                return false;
            }
        }
        if (c == '"') {
            out.t = Json::T::Str;
            return string(out.str);
        }
        if (word("true")) return out.t = Json::T::Bool, out.b = true, true;
        if (word("false")) return out.t = Json::T::Bool, out.b = false, true;
        if (word("null")) return out.t = Json::T::Null, true;
        const char* start = m_s.c_str() + m_i;
        char* end = nullptr;
        out.num = std::strtod(start, &end);
        if (end == start) return false;
        out.t = Json::T::Num;
        m_i += size_t(end - start);
        return true;
    }
    bool atEnd()
    {
        space();
        return m_i >= m_s.size();
    }

private:
    const std::string& m_s;
    size_t m_i = 0;
    void space()
    {
        while (m_i < m_s.size() && std::isspace((unsigned char)m_s[m_i])) ++m_i;
    }
    bool peek(char c) const { return m_i < m_s.size() && m_s[m_i] == c; }
    bool word(const char* w)
    {
        const size_t n = std::strlen(w);
        if (m_s.compare(m_i, n, w) != 0) return false;
        m_i += n;
        return true;
    }
    bool string(std::string& out)
    {
        if (!peek('"')) return false;
        ++m_i;
        while (m_i < m_s.size()) {
            const char c = m_s[m_i++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (m_i >= m_s.size()) return false;
            const char e = m_s[m_i++];
            switch (e) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                if (m_i + 4 > m_s.size()) return false;
                const unsigned cp = unsigned(std::strtoul(m_s.substr(m_i, 4).c_str(), nullptr, 16));
                m_i += 4;
                if (cp < 0x80) out += char(cp);
                else if (cp < 0x800) out += char(0xc0 | (cp >> 6)), out += char(0x80 | (cp & 0x3f));
                else out += char(0xe0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3f)), out += char(0x80 | (cp & 0x3f));
                break;
            }
            default: out += e;
            }
        }
        return false;
    }
};

std::optional<ON_Color> colourOfJson(const Json& v)
{
    if (const Json* hex = v.get("hex"); hex && hex->t == Json::T::Str && hex->str.size() == 7 && hex->str[0] == '#') {
        const unsigned long c = std::strtoul(hex->str.c_str() + 1, nullptr, 16);
        return ON_Color(int((c >> 16) & 0xff), int((c >> 8) & 0xff), int(c & 0xff));
    }
    const Json *r = v.get("r"), *g = v.get("g"), *b = v.get("b");
    if (r && g && b && r->t == Json::T::Num && g->t == Json::T::Num && b->t == Json::T::Num)
        return ON_Color(std::clamp(int(std::lround(r->num)), 0, 255), std::clamp(int(std::lround(g->num)), 0, 255),
                        std::clamp(int(std::lround(b->num)), 0, 255));
    return std::nullopt;
}

}  // namespace

bool looksLikeDongVoxel(const std::string& text)
{
    const auto f = text.find("\"format\"");
    if (f == std::string::npos || f > 4096) return false;
    const auto d = text.find("\"dong-voxel\"", f);
    return d != std::string::npos && d < f + 64;
}

std::optional<VoxelGrid> readDongVoxel(const std::string& text, std::string* why)
{
    Json root;
    JsonReader r(text);
    if (!r.value(root) || !r.atEnd() || root.t != Json::T::Obj) {
        if (why) *why = "It is not a JSON file Sophicfire can read.";
        return std::nullopt;
    }
    const Json* format = root.get("format");
    if (!format || format->t != Json::T::Str || format->str != "dong-voxel") {
        if (why) *why = "It is not a DONG VOXEL project (its \"format\" is not \"dong-voxel\").";
        return std::nullopt;
    }
    VoxelGrid g;
    g.gap = std::clamp(root.number("gap", 0), 0.0, 0.5);
    if (const Json* p = root.get("palette"); p && p->t == Json::T::Arr)
        for (const Json& c : p->arr)
            if (const auto col = colourOfJson(c)) g.colourIndex(*col);
    const Json* voxels = root.get("voxels");
    if (!voxels || voxels->t != Json::T::Arr) {
        if (why) *why = "The project has no \"voxels\".";
        return std::nullopt;
    }
    for (const Json& v : voxels->arr) {
        if (v.t != Json::T::Obj) continue;
        const Json *x = v.get("x"), *y = v.get("y"), *z = v.get("z");
        if (!x || !y || !z || x->t != Json::T::Num || y->t != Json::T::Num || z->t != Json::T::Num) continue;
        const int X = int(std::lround(x->num)), Y = int(std::lround(y->num)), Z = int(std::lround(z->num));
        const auto col = colourOfJson(v).value_or(ON_Color(200, 200, 200));
        // Its y is up: the model's z; its z (towards its viewer) is the model's -y. The first block found at a place wins.
        if (!g.has(X, -Z, Y)) g.set(X, -Z, Y, g.colourIndex(col));
        if (g.size() > kVoxelMaxCells) {
            if (why) *why = "The project has too many blocks.";
            return std::nullopt;
        }
    }
    // Its blocks are centred on whole numbers; here a cell runs from i to i + 1: half a cell back across, standing on z = 0.
    g.toWorld = ON_Xform::TranslationTransformation(-0.5, -0.5, -0.0);
    return g;
}

std::string writeDongVoxel(const VoxelGrid& g)
{
    auto hex = [](const ON_Color& c) {
        char buf[8];
        std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
        return std::string(buf);
    };
    std::string s = "{\n  \"format\": \"dong-voxel\",\n  \"version\": 1,\n  \"palette\": [";
    for (size_t i = 0; i < g.palette.size(); ++i) {
        const ON_Color& c = g.palette[i];
        s += (i ? ", " : "") + std::string("{\"r\": ") + std::to_string(c.Red()) + ", \"g\": " + std::to_string(c.Green()) +
             ", \"b\": " + std::to_string(c.Blue()) + ", \"hex\": \"" + hex(c) + "\"}";
    }
    char gap[32];
    std::snprintf(gap, sizeof gap, "%g", g.gap);
    s += "],\n  \"gap\": " + std::string(gap) + ",\n  \"voxels\": [";
    std::vector<std::pair<std::uint64_t, std::uint16_t>> sorted(g.cells.begin(), g.cells.end());
    std::sort(sorted.begin(), sorted.end());
    bool first = true;
    for (const auto& [key, ci] : sorted) {
        int i, j, k;
        VoxelGrid::unkey(key, i, j, k);
        const ON_Color c = g.colourOf(ci);
        s += (first ? "\n    " : ",\n    ") + std::string("{\"x\": ") + std::to_string(i) + ", \"y\": " + std::to_string(k) +
             ", \"z\": " + std::to_string(-j) + ", \"r\": " + std::to_string(c.Red()) + ", \"g\": " + std::to_string(c.Green()) +
             ", \"b\": " + std::to_string(c.Blue()) + ", \"hex\": \"" + hex(c) + "\"}";
        first = false;
    }
    s += "\n  ]\n}\n";
    return s;
}

}  // namespace dn

// ---------------------------------------------------------------- solids (fix 2026-11-17)

namespace dn {

namespace {

// One face of a solid: its corners (own space, counter-clockwise from outside) and the boundary walked in whole steps.
struct SolidFace {
    std::array<ON_3dPoint, 4> c;
    int a = 0, dir = 0;                 // the face's axis and side (0: +a)
    std::vector<std::array<int, 3>> ring;  // the boundary's grid points, in order (closing back to the first)
};

std::array<int, 3> gridPoint(const ON_3dPoint& p)
{
    return {int(std::lround(p.x)), int(std::lround(p.y)), int(std::lround(p.z))};
}

}  // namespace

std::unique_ptr<ON_Brep> voxelPieceSolid(const VoxelGrid& piece)
{
    const std::vector<Rect> rects = showingFaces(piece, true, -1);
    if (rects.empty()) return nullptr;
    // Every grid point on the rectangles' sides becomes a vertex, so each side is cut into unit edges that the
    // neighbouring face shares exactly (merged faces would otherwise meet along T-junctions).
    std::vector<SolidFace> faces;
    faces.reserve(rects.size());
    for (const Rect& r : rects) {
        SolidFace f;
        f.c = corners(r);
        f.a = r.a, f.dir = r.dir;
        for (int k = 0; k < 4; ++k) {
            const auto p = gridPoint(f.c[size_t(k)]), q = gridPoint(f.c[size_t((k + 1) % 4)]);
            int step[3], n = 0;
            for (int x = 0; x < 3; ++x) {
                step[x] = q[size_t(x)] > p[size_t(x)] ? 1 : q[size_t(x)] < p[size_t(x)] ? -1 : 0;
                n = std::max(n, std::abs(q[size_t(x)] - p[size_t(x)]));
            }
            for (int s = 0; s < n; ++s) f.ring.push_back({p[0] + step[0] * s, p[1] + step[1] * s, p[2] + step[2] * s});
        }
        faces.push_back(std::move(f));
    }
    // The unit edges and the faces using them (face, position in its ring). An edge used by four faces (two blocks
    // touching only there) is split by block: the two faces of one block share an edge.
    struct Use {
        int face, seg;
        std::uint64_t owner;  // the block the face belongs to, beside this edge
    };
    auto pairKey = [](const std::array<int, 3>& p, const std::array<int, 3>& q) {
        const auto a = VoxelGrid::key(p[0], p[1], p[2]), b = VoxelGrid::key(q[0], q[1], q[2]);
        return a < b ? std::make_pair(a, b) : std::make_pair(b, a);
    };
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::vector<Use>> uses;
    for (size_t fi = 0; fi < faces.size(); ++fi) {
        const SolidFace& f = faces[fi];
        ON_3dVector n(0, 0, 0);
        n[f.a] = f.dir == 0 ? 1 : -1;
        for (size_t s = 0; s < f.ring.size(); ++s) {
            const auto& p = f.ring[s];
            const auto& q = f.ring[(s + 1) % f.ring.size()];
            const ON_3dVector d(q[0] - p[0], q[1] - p[1], q[2] - p[2]);
            // The block inside the face, beside this edge: half a step into the face (left of the edge seen from
            // outside) and half a step in from the face.
            const ON_3dPoint mid(0.5 * (p[0] + q[0]), 0.5 * (p[1] + q[1]), 0.5 * (p[2] + q[2]));
            const ON_3dPoint in = mid + 0.5 * ON_CrossProduct(n, d) - 0.5 * n;
            const auto owner = VoxelGrid::key(int(std::floor(in.x)), int(std::floor(in.y)), int(std::floor(in.z)));
            uses[pairKey(p, q)].push_back({int(fi), int(s), owner});
        }
    }
    auto b = std::make_unique<ON_Brep>();
    const ON_Xform& X = piece.toWorld;
    const bool flip = mirrors(X);
    std::unordered_map<std::uint64_t, int> vertexOf;
    auto vertex = [&](const std::array<int, 3>& p) {
        const auto k = VoxelGrid::key(p[0], p[1], p[2]);
        auto it = vertexOf.find(k);
        if (it != vertexOf.end()) return it->second;
        const int vi = b->m_V.Count();
        b->NewVertex(X * ON_3dPoint(p[0], p[1], p[2]), 0.0);
        vertexOf.emplace(k, vi);
        return vi;
    };
    // Edges: for each use, the edge it goes along.
    std::map<std::pair<int, int>, int> edgeOfUse;  // (face, seg) -> edge
    for (auto& [key, list] : uses) {
        std::vector<std::vector<const Use*>> groups;
        if (list.size() == 4) {  // two blocks meeting along this edge only: an edge for each block
            std::map<std::uint64_t, std::vector<const Use*>> byOwner;
            for (const Use& u : list) byOwner[u.owner].push_back(&u);
            for (auto& [o, us] : byOwner) groups.push_back(us);
        } else {
            groups.emplace_back();
            for (const Use& u : list) groups.back().push_back(&u);
        }
        for (const auto& grp : groups) {
            const Use& u0 = *grp.front();
            const SolidFace& f = faces[size_t(u0.face)];
            const auto& p = f.ring[size_t(u0.seg)];
            const auto& q = f.ring[(size_t(u0.seg) + 1) % f.ring.size()];
            const int v0 = vertex(p), v1 = vertex(q);
            const int ci = b->m_C3.Count();
            b->m_C3.Append(new ON_LineCurve(b->m_V[v0].point, b->m_V[v1].point));
            const int ei = b->m_E.Count();
            b->NewEdge(b->m_V[v0], b->m_V[v1], ci, nullptr, 0.0);
            for (const Use* u : grp) edgeOfUse[{u->face, u->seg}] = ei;
        }
    }
    // Faces: a plane surface over each rectangle, its loop the unit edges in order.
    for (size_t fi = 0; fi < faces.size(); ++fi) {
        const SolidFace& f = faces[fi];
        const ON_3dPoint o = X * f.c[0];
        const ON_3dVector xv = X * f.c[1] - o, yv = X * f.c[3] - o;
        const double lx = xv.Length(), ly = yv.Length();
        ON_Plane plane(o, xv, yv);
        auto* srf = new ON_PlaneSurface(plane);
        srf->SetExtents(0, ON_Interval(0, lx), true);
        srf->SetExtents(1, ON_Interval(0, ly), true);
        const int si = b->m_S.Count();
        b->m_S.Append(srf);
        ON_BrepFace& face = b->NewFace(si);
        face.m_bRev = flip;  // a mirrored place turns the plane's normal inwards
        ON_BrepLoop& loop = b->NewLoop(ON_BrepLoop::outer, face);
        // Where a grid point lies on the rectangle (own space -> u, v).
        const ON_3dVector ex = f.c[1] - f.c[0], ey = f.c[3] - f.c[0];
        const double ex2 = ex * ex, ey2 = ey * ey;
        auto uv = [&](const std::array<int, 3>& p) {
            const ON_3dVector d = ON_3dPoint(p[0], p[1], p[2]) - f.c[0];
            return ON_2dPoint((d * ex) / ex2 * lx, (d * ey) / ey2 * ly);
        };
        for (size_t s = 0; s < f.ring.size(); ++s) {
            const auto& p = f.ring[s];
            const auto& q = f.ring[(s + 1) % f.ring.size()];
            const int c2 = b->m_C2.Count();
            b->m_C2.Append(new ON_LineCurve(uv(p), uv(q)));
            ON_BrepEdge& e = b->m_E[edgeOfUse[{int(fi), int(s)}]];
            const bool rev = e.m_vi[0] != vertex(p);
            ON_BrepTrim& t = b->NewTrim(e, rev, loop, c2);
            t.m_tolerance[0] = t.m_tolerance[1] = 0;
            t.m_type = ON_BrepTrim::mated;
        }
    }
    for (int ei = 0; ei < b->m_E.Count(); ++ei)
        if (b->m_E[ei].m_ti.Count() == 1) b->m_T[b->m_E[ei].m_ti[0]].m_type = ON_BrepTrim::boundary;
    b->SetTrimIsoFlags();
    b->SetTolerancesBoxesAndFlags(true);
    return b;
}

std::vector<VoxelSolid> voxelBlockySolids(const VoxelGrid& g)
{
    std::vector<VoxelSolid> out;
    std::unordered_set<std::uint64_t> done;
    done.reserve(g.cells.size() * 2);
    // Pieces in a steady order (by key), each grown face to face through cells of its colour.
    std::vector<std::uint64_t> keys;
    keys.reserve(g.cells.size());
    for (const auto& [k, c] : g.cells) keys.push_back(k);
    std::sort(keys.begin(), keys.end());
    for (std::uint64_t start : keys) {
        if (done.count(start)) continue;
        const std::uint16_t colour = g.cells.at(start);
        VoxelGrid piece;
        piece.toWorld = g.toWorld;
        std::vector<std::uint64_t> stack = {start};
        done.insert(start);
        while (!stack.empty()) {
            const auto k = stack.back();
            stack.pop_back();
            int p[3];
            VoxelGrid::unkey(k, p[0], p[1], p[2]);
            piece.set(p[0], p[1], p[2], 0);
            for (const auto& d : kDir) {
                const auto nk = VoxelGrid::key(p[0] + d[0], p[1] + d[1], p[2] + d[2]);
                auto it = g.cells.find(nk);
                if (it == g.cells.end() || it->second != colour || done.count(nk)) continue;
                done.insert(nk);
                stack.push_back(nk);
            }
        }
        if (auto b = voxelPieceSolid(piece)) out.push_back({g.colourOf(colour), std::move(b)});
    }
    return out;
}

std::vector<VoxelSolid> voxelCubeSolids(const VoxelGrid& g)
{
    std::vector<std::pair<std::uint64_t, std::uint16_t>> sorted(g.cells.begin(), g.cells.end());
    std::sort(sorted.begin(), sorted.end());
    std::vector<VoxelSolid> out;
    out.reserve(sorted.size());
    for (const auto& [k, c] : sorted) {
        int p[3];
        VoxelGrid::unkey(k, p[0], p[1], p[2]);
        ON_3dPoint box[8];
        // ON_BrepBox's order: the bottom counter-clockwise, then the top.
        const double x0 = p[0], y0 = p[1], z0 = p[2], x1 = x0 + 1, y1 = y0 + 1, z1 = z0 + 1;
        const ON_3dPoint local[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                                     ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
        for (int i = 0; i < 8; ++i) box[i] = g.toWorld * local[i];
        std::unique_ptr<ON_Brep> b(ON_BrepBox(box));
        if (b && mirrors(g.toWorld)) b->Flip();
        if (b) out.push_back({g.colourOf(c), std::move(b)});
    }
    return out;
}

}  // namespace dn
