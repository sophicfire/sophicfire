// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshPrimitives.h"

#include "core/MeshWeld.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace dn {

namespace {

constexpr int kMaxFaces = 1000;  // per direction

bool countOk(int n, int least) { return n >= least && n <= kMaxFaces; }

void quad(ON_Mesh& m, int a, int b, int c, int d) { m.SetQuad(m.m_F.Count(), a, b, c, d); }
void tri(ON_Mesh& m, int a, int b, int c) { m.SetTriangle(m.m_F.Count(), a, b, c); }
int vertex(ON_Mesh& m, const ON_3dPoint& p)
{
    m.SetVertex(m.m_V.Count(), p);
    return m.m_V.Count() - 1;
}

std::unique_ptr<ON_Mesh> finish(std::unique_ptr<ON_Mesh> m, bool closed)
{
    // Closed: outward is where the enclosed volume comes out positive.
    if (closed && meshSignedVolume(*m) < 0) m->Flip();
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    if (!m->IsValid()) return nullptr;
    return m;
}

}  // namespace

double meshSignedVolume(const ON_Mesh& m)
{
    const ON_3dPoint o = m.BoundingBox().Center();
    double v = 0;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint a(m.m_V[F.vi[0]]), b(m.m_V[F.vi[1]]), c(m.m_V[F.vi[2]]), d(m.m_V[F.vi[3]]);
        v += ON_CrossProduct(a - o, b - o) * (c - o) / 6;
        if (F.IsQuad()) v += ON_CrossProduct(a - o, c - o) * (d - o) / 6;
    }
    return v;
}

int capRings(int around) { return std::max(1, int(std::lround(around / (2 * ON_PI)))); }

std::unique_ptr<ON_Mesh> meshBox(const std::array<ON_3dPoint, 8>& c, int nx, int ny, int nz)
{
    if (!countOk(nx, 1) || !countOk(ny, 1) || !countOk(nz, 1)) return nullptr;
    const int n[3] = {nx, ny, nz};
    auto m = std::make_unique<ON_Mesh>();
    // Vertices on the outside of the (nx+1) x (ny+1) x (nz+1) lattice, made when first used (so shared by the sides).
    std::vector<int> index(size_t(nx + 1) * size_t(ny + 1) * size_t(nz + 1), -1);
    auto at = [&](int i, int j, int k) {
        int& v = index[(size_t(k) * size_t(ny + 1) + size_t(j)) * size_t(nx + 1) + size_t(i)];
        if (v < 0) {
            const double u = double(i) / nx, w = double(j) / ny, h = double(k) / nz;
            auto bilinear = [&](int o) {
                return (1 - u) * (1 - w) * c[size_t(o)] + u * (1 - w) * c[size_t(o + 1)] + u * w * c[size_t(o + 2)] +
                       (1 - u) * w * c[size_t(o + 3)];
            };
            v = vertex(*m, (1 - h) * bilinear(0) + h * bilinear(4));
        }
        return v;
    };
    auto lattice = [&](int axis, int p, int q, int r) {
        // (p, q, r) along (axis, axis+1, axis+2) mod 3, back to (i, j, k).
        int ijk[3];
        ijk[axis] = p, ijk[(axis + 1) % 3] = q, ijk[(axis + 2) % 3] = r;
        return at(ijk[0], ijk[1], ijk[2]);
    };
    for (int axis = 0; axis < 3; ++axis) {
        const int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
        for (int side = 0; side < 2; ++side) {
            const int p = side ? n[axis] : 0;
            for (int q = 0; q < n[a1]; ++q)
                for (int r = 0; r < n[a2]; ++r) {
                    // Going q then r turns toward +axis (in the lattice's own directions): the far side as is.
                    const int v0 = lattice(axis, p, q, r), v1 = lattice(axis, p, q + 1, r), v2 = lattice(axis, p, q + 1, r + 1),
                              v3 = lattice(axis, p, q, r + 1);
                    if (side) quad(*m, v0, v1, v2, v3);
                    else quad(*m, v0, v3, v2, v1);
                }
        }
    }
    return finish(std::move(m), true);
}

std::unique_ptr<ON_Mesh> meshPlane(const std::array<ON_3dPoint, 4>& c, int nx, int ny)
{
    if (!countOk(nx, 1) || !countOk(ny, 1)) return nullptr;
    auto m = std::make_unique<ON_Mesh>();
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) {
            const double u = double(i) / nx, w = double(j) / ny;
            vertex(*m, (1 - u) * (1 - w) * c[0] + u * (1 - w) * c[1] + u * w * c[2] + (1 - u) * w * c[3]);
        }
    auto at = [&](int i, int j) { return j * (nx + 1) + i; };
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) quad(*m, at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1));
    return finish(std::move(m), false);
}

std::unique_ptr<ON_Mesh> meshEllipsoid(const ON_Plane& f, double a, double b, double c, int vertical, int around)
{
    if (!countOk(vertical, 2) || !countOk(around, 3) || !(a > 0 && b > 0 && c > 0)) return nullptr;
    auto m = std::make_unique<ON_Mesh>();
    const int south = vertex(*m, f.origin - c * f.zaxis);
    std::vector<int> rings;  // first vertex of each ring between the poles
    for (int k = 1; k < vertical; ++k) {
        const double lat = -ON_PI / 2 + ON_PI * k / vertical;
        rings.push_back(m->m_V.Count());
        for (int j = 0; j < around; ++j) {
            const double t = 2 * ON_PI * j / around;
            vertex(*m, f.origin + a * std::cos(lat) * std::cos(t) * f.xaxis + b * std::cos(lat) * std::sin(t) * f.yaxis +
                           c * std::sin(lat) * f.zaxis);
        }
    }
    const int north = vertex(*m, f.origin + c * f.zaxis);
    auto at = [&](size_t k, int j) { return rings[k] + (j % around); };
    for (int j = 0; j < around; ++j) tri(*m, south, at(0, j + 1), at(0, j));
    for (size_t k = 0; k + 1 < rings.size(); ++k)
        for (int j = 0; j < around; ++j) quad(*m, at(k, j), at(k, j + 1), at(k + 1, j + 1), at(k + 1, j));
    for (int j = 0; j < around; ++j) tri(*m, at(rings.size() - 1, j), at(rings.size() - 1, j + 1), north);
    return finish(std::move(m), true);
}

std::unique_ptr<ON_Mesh> meshRound(const ON_Circle& bottom, double height, double topRadius, int vertical, int around,
                                   MeshCapStyle cap)
{
    const double r0 = bottom.Radius();
    if (!countOk(vertical, 1) || !countOk(around, 3) || !(r0 > 0) || !(topRadius >= 0) || height == 0) return nullptr;
    const ON_Plane& pl = bottom.Plane();
    const ON_3dVector up = std::abs(height) * (height > 0 ? pl.zaxis : -pl.zaxis);
    // Built as if the height went along the frame's z (faces turned for that); turned round at the end otherwise.
    const ON_3dVector x = pl.xaxis, y = height > 0 ? pl.yaxis : -pl.yaxis;
    const bool point = topRadius <= ON_ZERO_TOLERANCE * r0;
    auto m = std::make_unique<ON_Mesh>();
    auto ringAt = [&](const ON_3dPoint& o, double r) {
        const int first = m->m_V.Count();
        for (int j = 0; j < around; ++j) {
            const double t = 2 * ON_PI * j / around;
            vertex(*m, o + r * std::cos(t) * x + r * std::sin(t) * y);
        }
        return first;
    };
    auto idx = [&](int first, int j) { return first + (j % around); };
    std::vector<int> side;
    const int rings = point ? vertical : vertical + 1;
    for (int k = 0; k < rings; ++k) {
        const double s = double(k) / vertical;
        side.push_back(ringAt(pl.origin + s * up, (1 - s) * r0 + s * topRadius));
    }
    for (size_t k = 0; k + 1 < side.size(); ++k)
        for (int j = 0; j < around; ++j) quad(*m, idx(side[k], j), idx(side[k], j + 1), idx(side[k + 1], j + 1), idx(side[k + 1], j));
    if (point) {
        const int apex = vertex(*m, pl.origin + up);
        for (int j = 0; j < around; ++j) tri(*m, idx(side.back(), j), idx(side.back(), j + 1), apex);
    }
    // A cap on the outer ring `edge` at `o`; `top` turns its faces up.
    auto capOn = [&](int edge, const ON_3dPoint& o, double r, bool top) {
        if (cap == MeshCapStyle::None) return;
        const int n = cap == MeshCapStyle::Quads ? capRings(around) : 1;
        std::vector<int> ring(size_t(n) + 1);  // ring[0] the middle point, ring[n] the edge
        ring[0] = vertex(*m, o);
        ring[size_t(n)] = edge;
        for (int i = 1; i < n; ++i) ring[size_t(i)] = ringAt(o, r * i / n);
        for (int j = 0; j < around; ++j) {
            if (top) tri(*m, ring[0], idx(ring[1], j), idx(ring[1], j + 1));
            else tri(*m, ring[0], idx(ring[1], j + 1), idx(ring[1], j));
        }
        for (int i = 1; i < n; ++i)
            for (int j = 0; j < around; ++j) {
                const int a = idx(ring[size_t(i)], j), b = idx(ring[size_t(i)], j + 1), c = idx(ring[size_t(i) + 1], j + 1),
                          d = idx(ring[size_t(i) + 1], j);
                if (top) quad(*m, a, d, c, b);
                else quad(*m, a, b, c, d);
            }
    };
    capOn(side.front(), pl.origin, r0, false);
    if (!point) capOn(side.back(), pl.origin + up, topRadius, true);
    return finish(std::move(m), cap != MeshCapStyle::None);
}

std::unique_ptr<ON_Mesh> meshTorus(const ON_Circle& path, double tube, int vertical, int around)
{
    const double big = path.Radius();
    if (!countOk(vertical, 3) || !countOk(around, 3) || !(tube > 0) || !(big > tube)) return nullptr;
    const ON_Plane& pl = path.Plane();
    auto m = std::make_unique<ON_Mesh>();
    for (int i = 0; i < vertical; ++i) {
        const double phi = 2 * ON_PI * i / vertical;
        for (int j = 0; j < around; ++j) {
            const double t = 2 * ON_PI * j / around;
            const ON_3dVector out = std::cos(t) * pl.xaxis + std::sin(t) * pl.yaxis;
            vertex(*m, pl.origin + (big + tube * std::cos(phi)) * out + tube * std::sin(phi) * pl.zaxis);
        }
    }
    auto at = [&](int i, int j) { return (i % vertical) * around + (j % around); };
    for (int i = 0; i < vertical; ++i)
        for (int j = 0; j < around; ++j) quad(*m, at(i, j), at(i, j + 1), at(i + 1, j + 1), at(i + 1, j));
    return finish(std::move(m), true);
}

namespace {
std::unique_ptr<ON_Mesh> made(const PrimitiveShape& s, const MeshFaceCounts& n);
}

// Along sharp edges (a box's, a cylinder's rim) each side gets its own vertices and normals: shared there, the normals
// were averaged across the edge and it showed rounded (marked 20261113-212459). Still closed: openNURBS judges that by
// where the vertices are. Curved sides (faces bending less than 60 degrees from one to the next) stay smooth.
std::unique_ptr<ON_Mesh> meshForShape(const PrimitiveShape& s, const MeshFaceCounts& n)
{
    auto m = made(s, n);
    if (!m) return m;
    unweldMesh(*m, 60.0, true);
    // A point many faces meet at round it (a cone's tip): its normal (their average) is far from each of them, and the
    // side shades wrong up to it. Each face gets its own copy there, its normal that of the face's other corners.
    const int faces = m->m_F.Count();
    for (int f = 0; f < faces; ++f) {
        ON_MeshFace& F = m->m_F[f];
        const int corners = F.IsQuad() ? 4 : 3;
        ON_3dVector fn = ON_CrossProduct(ON_3dPoint(m->m_V[F.vi[2]]) - ON_3dPoint(m->m_V[F.vi[0]]),
                                         ON_3dPoint(m->m_V[F.vi[3]]) - ON_3dPoint(m->m_V[F.vi[1]]));
        if (!fn.Unitize()) continue;
        for (int k = 0; k < corners; ++k) {
            ON_3dVector vn = m->m_N[F.vi[k]];
            if (!vn.Unitize() || vn * fn >= std::cos(40 * ON_PI / 180)) continue;
            ON_3dVector others(0, 0, 0);
            for (int j = 0; j < corners; ++j)
                if (j != k && F.vi[j] != F.vi[k]) others += ON_3dVector(m->m_N[F.vi[j]]);
            if (!others.Unitize()) others = fn;
            const int copy = m->m_V.Count();
            if (m->HasDoublePrecisionVertices()) m->m_dV.Append(ON_3dPoint(m->m_dV[F.vi[k]]));
            m->m_V.Append(m->m_V[F.vi[k]]);
            m->m_N.Append(ON_3fVector(float(others.x), float(others.y), float(others.z)));
            const int old = F.vi[k];
            for (int j = 0; j < 4; ++j)
                if (F.vi[j] == old) F.vi[j] = copy;
        }
    }
    m->CullUnusedVertices();  // the point's own vertex, now that every face has its copy
    m->InvalidateBoundingBoxes();
    return m;
}

namespace {
std::unique_ptr<ON_Mesh> made(const PrimitiveShape& s, const MeshFaceCounts& n)
{
    using K = PrimitiveShape::Kind;
    switch (s.kind) {
    case K::Box: return meshBox(s.corners, n.x, n.y, n.z);
    case K::Plane: return meshPlane({s.corners[0], s.corners[1], s.corners[2], s.corners[3]}, n.x, n.y);
    case K::Sphere: {
        const double r = s.circle.Radius();
        return meshEllipsoid(s.circle.Plane(), r, r, r, n.vertical, n.around);
    }
    case K::Ellipsoid: return meshEllipsoid(s.frame, s.a, s.b, s.c, n.vertical, n.around);
    case K::Cylinder: return meshRound(s.circle, s.height, s.circle.Radius(), n.vertical, n.around, n.cap);
    case K::Cone: return meshRound(s.circle, s.height, 0, n.vertical, n.around, n.cap);
    case K::TruncatedCone: return meshRound(s.circle, s.height, s.radius2, n.vertical, n.around, n.cap);
    case K::Torus: return meshTorus(s.circle, s.radius2, n.vertical, n.around);
    }
    return nullptr;
}
}  // namespace

}  // namespace dn
