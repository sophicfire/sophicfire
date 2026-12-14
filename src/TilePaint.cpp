// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Pictures of tile units (TilePaint.h): a small z-buffer of our own, normals blended across each triangle.
#include "TilePaint.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/TileFaces.h"

namespace dn {

QImage tilePaintMesh(const ON_Mesh& in, int w, int h)
{
    const int ss = 2;  // drawn twice the size, then scaled down (smooth edges)
    const int W = w * ss, H = h * ss;
    QImage img(W, H, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    if (in.m_F.Count() == 0) return img.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    ON_Mesh m = in;
    if (!m.HasVertexNormals()) m.ComputeVertexNormals();
    // The view: from the front-left, above (x to the right and down, y to the right and up, z up).
    ON_3dVector toEye(-0.55, -1.0, 0.95);
    toEye.Unitize();
    ON_3dVector right(1.0, -0.55, 0);
    right.Unitize();
    const ON_3dVector up = ON_CrossProduct(toEye, right) * -1.0;
    ON_BoundingBox bb = m.BoundingBox();
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (int k = 0; k < 8; ++k) {
        const ON_3dPoint c(k & 1 ? bb.m_max.x : bb.m_min.x, k & 2 ? bb.m_max.y : bb.m_min.y, k & 4 ? bb.m_max.z : bb.m_min.z);
        const double sx = ON_3dVector(c) * right, sy = ON_3dVector(c) * up;
        x0 = std::min(x0, sx), x1 = std::max(x1, sx), y0 = std::min(y0, sy), y1 = std::max(y1, sy);
    }
    const double scale = 0.94 * std::min(W / std::max(1e-9, x1 - x0), H / std::max(1e-9, y1 - y0));
    const double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
    struct SV {
        double x, y, z;
        ON_3dVector n;
    };
    std::vector<SV> sv(size_t(m.m_V.Count()));
    for (int i = 0; i < m.m_V.Count(); ++i) {
        const ON_3dVector p(m.m_V[i]);
        sv[size_t(i)] = {W / 2.0 + (p * right - cx) * scale, H / 2.0 - (p * up - cy) * scale, p * toEye, ON_3dVector(m.m_N[i])};
    }
    std::vector<float> zbuf(size_t(W) * size_t(H), -1e30f);
    std::vector<QRgb> col(size_t(W) * size_t(H), 0);
    ON_3dVector key(-0.35, -0.55, 1.0), fill(0.8, 0.3, 0.35);
    key.Unitize(), fill.Unitize();
    auto shade = [&](ON_3dVector n) -> QRgb {
        if (!n.Unitize()) n = toEye;
        if (n * toEye < 0) n = -n;  // seen from behind (through gaps): lit like its front
        const double d = std::max(0.0, n * key), f = std::max(0.0, n * fill);
        ON_3dVector hv = key + toEye;
        hv.Unitize();
        const double spec = std::pow(std::max(0.0, n * hv), 40);
        const double rim = std::pow(1 - std::max(0.0, n * toEye), 3);
        const double r = 0.16 + 0.62 * d + 0.16 * f + 0.35 * spec + 0.12 * rim;
        const double g = 0.18 + 0.64 * d + 0.18 * f + 0.35 * spec + 0.12 * rim;
        const double b = 0.22 + 0.68 * d + 0.24 * f + 0.35 * spec + 0.14 * rim;
        auto c8 = [](double x) { return int(std::clamp(x, 0.0, 1.0) * 255); };
        return qRgb(c8(r * 0.86), c8(g * 0.88), c8(b * 0.94));
    };
    auto triangle = [&](int a, int b, int c) {
        const SV &A = sv[size_t(a)], &B = sv[size_t(b)], &C = sv[size_t(c)];
        const double area = (B.x - A.x) * (C.y - A.y) - (B.y - A.y) * (C.x - A.x);
        if (std::fabs(area) < 1e-12) return;
        const int minx = std::max(0, int(std::floor(std::min({A.x, B.x, C.x})))), maxx = std::min(W - 1, int(std::ceil(std::max({A.x, B.x, C.x}))));
        const int miny = std::max(0, int(std::floor(std::min({A.y, B.y, C.y})))), maxy = std::min(H - 1, int(std::ceil(std::max({A.y, B.y, C.y}))));
        for (int y = miny; y <= maxy; ++y)
            for (int x = minx; x <= maxx; ++x) {
                const double px = x + 0.5, py = y + 0.5;
                const double w0 = ((B.x - px) * (C.y - py) - (B.y - py) * (C.x - px)) / area;
                const double w1 = ((C.x - px) * (A.y - py) - (C.y - py) * (A.x - px)) / area;
                const double w2 = 1 - w0 - w1;
                if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) continue;
                const double z = w0 * A.z + w1 * B.z + w2 * C.z;
                const size_t k = size_t(y) * size_t(W) + size_t(x);
                if (z <= zbuf[k]) continue;
                zbuf[k] = float(z);
                col[k] = shade(w0 * A.n + w1 * B.n + w2 * C.n);
            }
    };
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        triangle(f.vi[0], f.vi[1], f.vi[2]);
        if (f.IsQuad()) triangle(f.vi[0], f.vi[2], f.vi[3]);
    }
    for (int y = 0; y < H; ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < W; ++x)
            if (zbuf[size_t(y) * size_t(W) + size_t(x)] > -1e29f) line[x] = col[size_t(y) * size_t(W) + size_t(x)];
    }
    return img.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

TileCage tileFlatCage(int n)
{
    TileCage c;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) c.pts.emplace_back(i, j, 0);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i;
            c.faces.push_back({a, a + 1, a + n + 2, a + n + 1});
        }
    c.normals.assign(c.pts.size(), ON_3dVector::ZAxis);
    return c;
}

TileCage tileRoundCage(double r, int splits)
{
    const double t = (1 + std::sqrt(5.0)) / 2;
    TileCage c;
    const double v[12][3] = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
                             {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
    for (const auto& p : v) c.pts.emplace_back(p[0], p[1], p[2]);
    const int f[20][3] = {{0, 11, 5}, {0, 5, 1},  {0, 1, 7},   {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
                          {11, 10, 2}, {10, 7, 6}, {7, 1, 8},  {3, 9, 4},  {3, 4, 2},   {3, 2, 6}, {3, 6, 8},
                          {3, 8, 9},  {4, 9, 5},  {2, 4, 11}, {6, 2, 10}, {8, 6, 7},   {9, 8, 1}};
    for (const auto& q : f) c.faces.push_back({q[0], q[1], q[2]});
    tileCageNormals(c);
    // Faces anticlockwise seen from outside.
    for (auto& face : c.faces) {
        ON_3dPoint m(0, 0, 0);
        for (int i : face) m += c.pts[size_t(i)];
        const ON_3dVector n = ON_CrossProduct(c.pts[size_t(face[1])] - c.pts[size_t(face[0])], c.pts[size_t(face[2])] - c.pts[size_t(face[0])]);
        if (n * ON_3dVector(m) < 0) std::reverse(face.begin(), face.end());
    }
    for (int s = 0; s <= splits; ++s) {
        c = tileSplitQuads(c);
        for (auto& p : c.pts) {
            ON_3dVector d(p);
            d.Unitize();
            p = ON_3dPoint(d * r);
        }
    }
    c.normals.resize(c.pts.size());
    for (size_t i = 0; i < c.pts.size(); ++i) {
        ON_3dVector d(c.pts[i]);
        d.Unitize();
        c.normals[i] = d;
    }
    return c;
}

TileOptions tilePreviewOptions(const std::string& unitName, int level, double thickness)
{
    TileOptions o;
    o.thickness = thickness;
    o.level = level;
    if (const TileUnitInfo* i = tileBuiltInInfoOf(unitName)) {
        o.rotateAlternate = i->alternate;
        o.randomRotate = i->random;
        o.seed = 7;
    }
    return o;
}

QImage tilePatchPicture(const std::string& name, int size)
{
    const auto unit = tileUnit(name);
    if (!unit) return QImage();
    // Units turned at random (Truchet) on a larger patch, so their winding paths show.
    const TileUnitInfo* info = tileBuiltInInfoOf(name);
    const int n = info && info->random ? 5 : 3;
    const TileResult r = tileFaces(tileFlatCage(n), *unit, tilePreviewOptions(name, unit->m_F.Count() > 1500 ? 1 : 2, 0.5));
    return tilePaintMesh(r.mesh, size, size);
}

}  // namespace dn
