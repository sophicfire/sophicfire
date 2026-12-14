// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71E: asset thumbnails drawn with no renderer, their PNG files and cache, and the ray test that finds the face
// below the pointer (Assets.h).
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>

#include "core/Assets.h"
#include "core/Blocks.h"
#include "core/SceneExport.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeGraph.h"
#include "core/nodes/Subnet.h"

namespace dn::assets {

namespace fs = std::filesystem;

namespace {

std::atomic<size_t> g_drawn{0};

// ---------------------------------------------------------------- PNG

std::uint32_t crc(const std::string& d, std::uint32_t c = 0xffffffffu)
{
    static const auto table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t n = 0; n < 256; ++n) {
            std::uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
            t[n] = c;
        }
        return t;
    }();
    for (unsigned char b : d) c = table[(c ^ b) & 0xff] ^ (c >> 8);
    return c;
}

void be32(std::string& s, std::uint32_t v)
{
    for (int i = 3; i >= 0; --i) s += char((v >> (8 * i)) & 0xff);
}

void chunk(std::string& out, const char* type, const std::string& data)
{
    be32(out, std::uint32_t(data.size()));
    const std::string body = std::string(type, 4) + data;
    out += body;
    be32(out, crc(body) ^ 0xffffffffu);
}

// ---------------------------------------------------------------- the ray test

bool rayTriangle(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double& t)
{
    const ON_3dVector e1 = b - a, e2 = c - a;
    const ON_3dVector p = ON_CrossProduct(d, e2);
    const double det = e1 * p;
    if (std::abs(det) < 1e-14) return false;
    const double inv = 1 / det;
    const ON_3dVector s = o - a;
    const double u = (s * p) * inv;
    if (u < -1e-9 || u > 1 + 1e-9) return false;
    const ON_3dVector q = ON_CrossProduct(s, e1);
    const double v = (d * q) * inv;
    if (v < -1e-9 || u + v > 1 + 1e-9) return false;
    t = (e2 * q) * inv;
    return t > 0;
}

bool rayBox(const ON_3dPoint& o, const ON_3dVector& d, ON_BoundingBox b, double tMax)
{
    if (!b.IsValid()) return false;
    const double pad = 1e-6 * std::max(1.0, b.Diagonal().Length());
    b.m_min -= ON_3dVector(pad, pad, pad);
    b.m_max += ON_3dVector(pad, pad, pad);
    double t0 = 0, t1 = tMax;
    for (int i = 0; i < 3; ++i) {
        if (std::abs(d[i]) < 1e-15) {
            if (o[i] < b.m_min[i] || o[i] > b.m_max[i]) return false;
            continue;
        }
        double a = (b.m_min[i] - o[i]) / d[i], c = (b.m_max[i] - o[i]) / d[i];
        if (a > c) std::swap(a, c);
        t0 = std::max(t0, a);
        t1 = std::min(t1, c);
        if (t0 > t1) return false;
    }
    return true;
}

struct Meshed {
    ObjectId id = 0;
    std::shared_ptr<const ON_Mesh> mesh;
    ON_Xform xf = ON_Xform::IdentityTransformation;
};

std::vector<Meshed> shownMeshes(const Document& doc, const std::vector<ObjectId>& skip, ObjectId only = 0)
{
    std::vector<Meshed> out;
    for (const Object& o : doc.objects()) {
        if (only && o.id != only) continue;
        if (!only && (o.hidden || !doc.layerShown(o.layer))) continue;
        if (std::find(skip.begin(), skip.end(), o.id) != skip.end()) continue;
        if (instanceRef(o)) {
            for (const BlockPiece& p : blockPieces(doc, o))
                if (auto m = exportMeshCached(p.geometry, 0)) out.push_back({o.id, m, p.xf});
            continue;
        }
        if (auto m = exportMeshCached(o.geometry, 0)) out.push_back({o.id, m, ON_Xform::IdentityTransformation});
    }
    return out;
}

ON_3dPoint vertexAt(const ON_Mesh& m, int i, const ON_Xform& xf)
{
    ON_3dPoint p = m.Vertex(i);
    p.Transform(xf);
    return p;
}

}  // namespace

std::optional<Spot> rayHit(const Document& doc, const ON_Line& ray, const std::vector<ObjectId>& skip)
{
    ON_3dVector d = ray.Direction();
    const double len = d.Length();
    if (len <= 0) return std::nullopt;
    d /= len;
    const ON_3dPoint o = ray.from;
    double best = std::numeric_limits<double>::max();
    Spot hit;
    bool any = false;
    for (const Meshed& mm : shownMeshes(doc, skip)) {
        ON_BoundingBox b = mm.mesh->BoundingBox();
        b.Transform(mm.xf);
        if (!rayBox(o, d, b, best)) continue;
        const ON_Mesh& m = *mm.mesh;
        for (int f = 0; f < m.FaceCount(); ++f) {
            const ON_MeshFace& face = m.m_F[f];
            const int tris = face.IsQuad() ? 2 : 1;
            for (int k = 0; k < tris; ++k) {
                const int i0 = face.vi[0], i1 = k == 0 ? face.vi[1] : face.vi[2], i2 = k == 0 ? face.vi[2] : face.vi[3];
                const ON_3dPoint A = vertexAt(m, i0, mm.xf), B = vertexAt(m, i1, mm.xf), C = vertexAt(m, i2, mm.xf);
                double t = 0;
                if (!rayTriangle(o, d, A, B, C, t) || t >= best) continue;
                best = t;
                ON_3dVector n = ON_CrossProduct(B - A, C - A);
                n.Unitize();
                // Facing the ray's start; a face seen from behind means the ray left a solid there (as written, a
                // closed mesh's faces point out).
                hit.inside = n * d > 0 && m.IsClosed();
                if (n * d > 0) n = -n;
                hit.point = o + d * t;
                hit.normal = n;
                hit.host = mm.id;
                any = true;
            }
        }
    }
    if (!any) return std::nullopt;
    return hit;
}

Spot spotBelow(const Document& doc, const ON_3dPoint& p)
{
    const double lift = std::max(doc.absoluteTolerance() * 10, 1e-6);
    const ON_Line down(p + ON_3dVector(0, 0, lift), p - ON_3dVector(0, 0, 1e9));
    if (auto h = rayHit(doc, down)) {
        if (!h->inside) return *h;
        // Inside a solid: onto its top above the point (from just over the solid, straight down).
        if (const Object* o = doc.find(h->host); o && o->geometry) {
            const double top = o->geometry->BoundingBox().m_max.z + lift;
            const ON_Line fromTop(ON_3dPoint(p.x, p.y, std::max(top, p.z + lift)), p - ON_3dVector(0, 0, 1e9));
            if (auto t = rayHit(doc, fromTop); t && t->host == h->host && !t->inside) return *t;
        }
        return *h;
    }
    Spot s;
    s.point = p;
    return s;
}

std::optional<Spot> spotOn(const Document& doc, ObjectId id, const ON_3dPoint& p)
{
    double best = std::numeric_limits<double>::max();
    Spot s;
    bool any = false;
    for (const Meshed& mm : shownMeshes(doc, {}, id)) {
        const ON_Mesh& m = *mm.mesh;
        for (int f = 0; f < m.FaceCount(); ++f) {
            const ON_MeshFace& face = m.m_F[f];
            const int tris = face.IsQuad() ? 2 : 1;
            for (int k = 0; k < tris; ++k) {
                const ON_3dPoint A = vertexAt(m, face.vi[0], mm.xf), B = vertexAt(m, k == 0 ? face.vi[1] : face.vi[2], mm.xf),
                                 C = vertexAt(m, k == 0 ? face.vi[2] : face.vi[3], mm.xf);
                ON_Triangle tri(A, B, C);
                const ON_3dPoint q = tri.ClosestPointTo(p);
                const double dd = q.DistanceTo(p);
                if (dd >= best) continue;
                best = dd;
                ON_3dVector n = ON_CrossProduct(B - A, C - A);
                n.Unitize();
                // Outward for a closed mesh as written; else facing `p`.
                if (!m.IsClosed() && n * (p - q) < 0) n = -n;
                s.point = q;
                s.normal = n;
                s.host = id;
                any = true;
            }
        }
    }
    if (!any) return std::nullopt;
    return s;
}

// ---------------------------------------------------------------- drawing

std::size_t Image::opaquePixels() const
{
    std::size_t n = 0;
    for (size_t i = 3; i < rgba.size(); i += 4)
        if (rgba[i] > 0) ++n;
    return n;
}

namespace {

struct Canvas {
    int w = 0, h = 0;
    std::vector<float> r, g, b, a, z;
    std::vector<int> id;  // which shape covers the pixel (-1 none)
    Canvas(int W, int H) : w(W), h(H), r(size_t(W * H), 0), g(size_t(W * H), 0), b(size_t(W * H), 0), a(size_t(W * H), 0),
                           z(size_t(W * H), std::numeric_limits<float>::max()), id(size_t(W * H), -1) {}
    void put(int x, int y, float R, float G, float B, float A = 1)
    {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        const size_t i = size_t(y * w + x);
        r[i] = R * A + r[i] * (1 - A);
        g[i] = G * A + g[i] * (1 - A);
        b[i] = B * A + b[i] * (1 - A);
        a[i] = A + a[i] * (1 - A);
    }
    Image down(int f) const
    {
        Image im;
        im.width = w / f;
        im.height = h / f;
        im.rgba.assign(size_t(im.width * im.height * 4), 0);
        for (int y = 0; y < im.height; ++y)
            for (int x = 0; x < im.width; ++x) {
                double R = 0, G = 0, B = 0, A = 0;
                for (int j = 0; j < f; ++j)
                    for (int i = 0; i < f; ++i) {
                        const size_t k = size_t((y * f + j) * w + x * f + i);
                        R += r[k] * a[k];
                        G += g[k] * a[k];
                        B += b[k] * a[k];
                        A += a[k];
                    }
                const size_t o = size_t((y * im.width + x) * 4);
                if (A > 0) {
                    im.rgba[o] = std::uint8_t(std::clamp(R / A, 0.0, 1.0) * 255 + 0.5);
                    im.rgba[o + 1] = std::uint8_t(std::clamp(G / A, 0.0, 1.0) * 255 + 0.5);
                    im.rgba[o + 2] = std::uint8_t(std::clamp(B / A, 0.0, 1.0) * 255 + 0.5);
                }
                im.rgba[o + 3] = std::uint8_t(std::clamp(A / (f * f), 0.0, 1.0) * 255 + 0.5);
            }
        return im;
    }
};

// The meshes seen from the south-west, above (the fixed view), flat shaded, with dark outlines.
Image drawShapesFixedView(const std::vector<detail::Shape>& shapes, int size, double fixedSpan = 0)
{
    const int S = 2;  // samples a side
    Canvas cv(size * S, size * S);
    ON_3dVector d(1, 1, -0.75);
    d.Unitize();
    ON_3dVector right = ON_CrossProduct(d, ON_3dVector::ZAxis);
    right.Unitize();
    ON_3dVector up = ON_CrossProduct(right, d);
    up.Unitize();
    ON_3dVector light(-0.35, -0.75, 0.9);
    light.Unitize();
    struct Tri {
        ON_3dPoint s[3];  // screen x, y, depth
        float R, G, B;
        int shape;
    };
    std::vector<Tri> tris;
    double minx = 1e300, miny = 1e300, maxx = -1e300, maxy = -1e300, mind = 1e300, maxd = -1e300;
    // Card 77J: lines and points (curves, point sets) in screen space too, drawn after the faces.
    struct Seg {
        ON_3dPoint a, b;
        float R, G, B;
    };
    std::vector<Seg> segs;
    struct Dot {
        ON_3dPoint p;
        float R, G, B;
    };
    std::vector<Dot> dots;
    auto toScreen = [&](const ON_3dPoint& w) {
        const ON_3dVector v(w);
        return ON_3dPoint(v * right, v * up, v * d);
    };
    for (size_t si = 0; si < shapes.size(); ++si) {
        const detail::Shape& sh = shapes[si];
        const float lr = float(sh.colour.FractionRed() * 0.4), lg = float(sh.colour.FractionGreen() * 0.4), lb = float(sh.colour.FractionBlue() * 0.4);
        auto grow = [&](const ON_3dPoint& q) {
            minx = std::min(minx, q.x), maxx = std::max(maxx, q.x);
            miny = std::min(miny, q.y), maxy = std::max(maxy, q.y);
            mind = std::min(mind, q.z), maxd = std::max(maxd, q.z);
        };
        for (const auto& pl : sh.lines)
            for (size_t i = 1; i < pl.size(); ++i) {
                ON_3dPoint a = pl[i - 1], b = pl[i];
                a.Transform(sh.xf), b.Transform(sh.xf);
                Seg sg{toScreen(a), toScreen(b), lr, lg, lb};
                grow(sg.a), grow(sg.b);
                segs.push_back(sg);
            }
        for (ON_3dPoint q : sh.points) {
            q.Transform(sh.xf);
            Dot dt{toScreen(q), lr, lg, lb};
            grow(dt.p);
            dots.push_back(dt);
        }
    }
    for (size_t si = 0; si < shapes.size(); ++si) {
        const detail::Shape& sh = shapes[si];
        if (!sh.mesh) continue;
        const ON_Mesh& m = *sh.mesh;
        for (int f = 0; f < m.FaceCount(); ++f) {
            const ON_MeshFace& face = m.m_F[f];
            for (int k = 0; k < (face.IsQuad() ? 2 : 1); ++k) {
                const int vi[3] = {face.vi[0], k == 0 ? face.vi[1] : face.vi[2], k == 0 ? face.vi[2] : face.vi[3]};
                ON_3dPoint w[3];
                for (int i = 0; i < 3; ++i) w[i] = vertexAt(m, vi[i], sh.xf);
                ON_3dVector n = ON_CrossProduct(w[1] - w[0], w[2] - w[0]);
                if (!n.Unitize()) continue;
                if (n * d > 0) n = -n;  // the side facing the eye
                const double lit = 0.42 + 0.58 * std::max(0.0, n * light) + 0.08 * std::max(0.0, n.z);
                Tri t;
                t.R = float(std::min(1.0, sh.colour.FractionRed() * lit));
                t.G = float(std::min(1.0, sh.colour.FractionGreen() * lit));
                t.B = float(std::min(1.0, sh.colour.FractionBlue() * lit));
                t.shape = int(si);
                for (int i = 0; i < 3; ++i) {
                    const ON_3dVector v(w[i]);
                    t.s[i] = ON_3dPoint(v * right, v * up, v * d);
                    minx = std::min(minx, t.s[i].x), maxx = std::max(maxx, t.s[i].x);
                    miny = std::min(miny, t.s[i].y), maxy = std::max(maxy, t.s[i].y);
                    mind = std::min(mind, t.s[i].z), maxd = std::max(maxd, t.s[i].z);
                }
                tris.push_back(t);
            }
        }
    }
    if (tris.empty() && segs.empty() && dots.empty()) return {};
    const double W = cv.w, margin = 0.08 * W;
    // Card 72C: a fixed span (world units) draws a set of thumbnails at one scale, so sizes compare.
    const double span = fixedSpan > 0 ? fixedSpan : std::max({maxx - minx, maxy - miny, 1e-9});
    const double scale = (W - 2 * margin) / span;
    const double ox = 0.5 * W - 0.5 * (minx + maxx) * scale, oy = 0.5 * W + 0.5 * (miny + maxy) * scale;
    for (Tri& t : tris)
        for (auto& p : t.s) {
            p.x = ox + p.x * scale;
            p.y = oy - p.y * scale;
        }
    auto place = [&](ON_3dPoint& p) {
        p.x = ox + p.x * scale;
        p.y = oy - p.y * scale;
    };
    for (Seg& sg : segs) place(sg.a), place(sg.b);
    for (Dot& dt : dots) place(dt.p);
    for (const Tri& t : tris) {
        const double x0 = std::floor(std::min({t.s[0].x, t.s[1].x, t.s[2].x})), x1 = std::ceil(std::max({t.s[0].x, t.s[1].x, t.s[2].x}));
        const double y0 = std::floor(std::min({t.s[0].y, t.s[1].y, t.s[2].y})), y1 = std::ceil(std::max({t.s[0].y, t.s[1].y, t.s[2].y}));
        const double area = (t.s[1].x - t.s[0].x) * (t.s[2].y - t.s[0].y) - (t.s[2].x - t.s[0].x) * (t.s[1].y - t.s[0].y);
        if (std::abs(area) < 1e-12) continue;
        for (int y = std::max(0, int(y0)); y <= std::min(cv.h - 1, int(y1)); ++y)
            for (int x = std::max(0, int(x0)); x <= std::min(cv.w - 1, int(x1)); ++x) {
                const double px = x + 0.5, py = y + 0.5;
                const double w0 = ((t.s[1].x - px) * (t.s[2].y - py) - (t.s[2].x - px) * (t.s[1].y - py)) / area;
                const double w1 = ((t.s[2].x - px) * (t.s[0].y - py) - (t.s[0].x - px) * (t.s[2].y - py)) / area;
                const double w2 = 1 - w0 - w1;
                if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) continue;
                const float depth = float(w0 * t.s[0].z + w1 * t.s[1].z + w2 * t.s[2].z);
                const size_t i = size_t(y * cv.w + x);
                if (depth >= cv.z[i]) continue;
                cv.z[i] = depth;
                cv.r[i] = t.R, cv.g[i] = t.G, cv.b[i] = t.B, cv.a[i] = 1;
                cv.id[i] = t.shape;
            }
    }
    // Outlines: where the shape changes, the depth jumps, or the background begins.
    // Card 72C: at a fixed span a small shape covers few pixels, so a sloping face steps more than 2% of its depth from pixel
    // to pixel; the jump is then at least four pixels' worth of depth.
    const float jump = float(std::max(0.02 * std::max(maxd - mind, 1e-9), fixedSpan > 0 ? 4.0 / scale : 0.0));
    std::vector<char> edge(size_t(cv.w * cv.h), 0);
    for (int y = 0; y < cv.h; ++y)
        for (int x = 0; x < cv.w; ++x) {
            const size_t i = size_t(y * cv.w + x);
            if (cv.id[i] < 0) continue;
            for (const auto& [dx, dy] : {std::pair<int, int>{1, 0}, {0, 1}, {-1, 0}, {0, -1}}) {
                const int X = x + dx, Y = y + dy;
                if (X < 0 || Y < 0 || X >= cv.w || Y >= cv.h) {
                    edge[i] = 1;
                    continue;
                }
                const size_t j = size_t(Y * cv.w + X);
                if (cv.id[j] < 0 || (cv.id[j] != cv.id[i] && cv.z[j] > cv.z[i]) || cv.z[j] - cv.z[i] > jump) edge[i] = 1;
            }
        }
    for (size_t i = 0; i < edge.size(); ++i)
        if (edge[i]) cv.r[i] *= 0.45f, cv.g[i] *= 0.45f, cv.b[i] *= 0.45f;
    // Card 77J: curves as lines about 1.5 pixels wide and points as dots of 3, hidden only where a face is clearly in
    // front (a bias of a hundredth of the depth range: a curve lying on a face shows).
    const float bias = float(0.01 * std::max(maxd - mind, 1e-9));
    auto disc = [&](double cx, double cy, float depth, double radius, float R, float G, float B) {
        const int x0 = int(std::floor(cx - radius)), x1 = int(std::ceil(cx + radius));
        const int y0 = int(std::floor(cy - radius)), y1 = int(std::ceil(cy + radius));
        for (int y = std::max(0, y0); y <= std::min(cv.h - 1, y1); ++y)
            for (int x = std::max(0, x0); x <= std::min(cv.w - 1, x1); ++x) {
                const double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
                if (dx * dx + dy * dy > radius * radius) continue;
                const size_t i = size_t(y * cv.w + x);
                if (cv.id[i] >= 0 && depth > cv.z[i] + bias) continue;
                cv.r[i] = R, cv.g[i] = G, cv.b[i] = B, cv.a[i] = 1;
            }
    };
    for (const Seg& sg : segs) {
        const double len = std::hypot(sg.b.x - sg.a.x, sg.b.y - sg.a.y);
        const int n = std::max(1, int(std::ceil(len / 0.5)));
        for (int k = 0; k <= n; ++k) {
            const double t = double(k) / n;
            disc(sg.a.x + (sg.b.x - sg.a.x) * t, sg.a.y + (sg.b.y - sg.a.y) * t, float(sg.a.z + (sg.b.z - sg.a.z) * t), 0.75 * S, sg.R, sg.G, sg.B);
        }
    }
    for (const Dot& dt : dots) disc(dt.p.x, dt.p.y, float(dt.p.z), 1.5 * S, dt.R, dt.G, dt.B);
    return cv.down(S);
}

}  // namespace

// Card 72C: the same drawing for shapes made elsewhere (explored solutions).
Image detail::drawShapes(const std::vector<detail::Shape>& shapes, int size, double span) { return dn::assets::drawShapesFixedView(shapes, size, span); }

std::optional<detail::Shape> detail::shapeOfGeometry(const std::shared_ptr<const ON_Geometry>& g, ON_Color colour, int meshQuality)
{
    if (!g) return std::nullopt;
    detail::Shape s;
    s.colour = colour;
    if (const auto* c = ON_Curve::Cast(g.get())) {
        ON_Polyline pl;
        if (c->IsPolyline(&pl) >= 2) s.lines.push_back(std::vector<ON_3dPoint>(pl.Array(), pl.Array() + pl.Count()));
        else {
            const ON_Interval dom = c->Domain();
            const int n = c->IsLinear() ? 1 : 96;
            std::vector<ON_3dPoint> pts;
            for (int i = 0; i <= n; ++i) pts.push_back(c->PointAt(dom.ParameterAt(double(i) / n)));
            s.lines.push_back(std::move(pts));
        }
        return s;
    }
    if (const auto* p = ON_Point::Cast(g.get())) {
        s.points.push_back(p->point);
        return s;
    }
    if (const auto* pc = ON_PointCloud::Cast(g.get())) {
        for (int i = 0; i < pc->PointCount(); ++i) s.points.push_back(pc->m_P[i]);
        return s.points.empty() ? std::nullopt : std::optional<detail::Shape>(s);
    }
    auto mesh = exportMeshCached(g, meshQuality);
    if (!mesh || mesh->FaceCount() == 0) return std::nullopt;
    s.mesh = mesh;
    return s;
}

namespace {

// A node group: its nodes as boxes, its wires as lines, as laid out on the canvas.
Image drawGraph(const std::string& graphText, int size);

Image drawNodeGroup(const Asset& a, int size)
{
    namespace dnn = dn::nodes;
    dnn::SubnetAsset s;
    const std::string text = nodeGroupText(a);
    if (text.empty() || !dnn::readAssetFile(text, s, nullptr)) return {};
    return drawGraph(s.graph, size);
}

// Card 71F: a node tool is drawn as its graph too.
Image drawNodeTool(const Asset& a, int size)
{
    const json::Value* t = a.payload.get("tool");
    const json::Value* g = t ? t->get("graph") : nullptr;
    if (!g) return {};
    return drawGraph(g->isString() ? g->s : json::write(*g), size);
}

Image drawGraph(const std::string& graphText, int size)
{
    namespace dnn = dn::nodes;
    const auto g = json::parse(graphText);
    if (!g) return {};
    struct Box {
        double x, y;
        long long id;
        std::string kind;
    };
    std::vector<Box> boxes;
    if (const json::Value* ns = g->get("nodes"))
        for (const json::Value& n : ns->items) boxes.push_back({n.num("x"), n.num("y"), (long long)n.num("id"), n.str("kind")});
    if (boxes.empty()) return {};
    const double bw = 190, bh = 70;
    double minx = 1e300, miny = 1e300, maxx = -1e300, maxy = -1e300;
    for (const Box& b : boxes) minx = std::min(minx, b.x), miny = std::min(miny, b.y), maxx = std::max(maxx, b.x + bw), maxy = std::max(maxy, b.y + bh);
    const int S = 2;
    Canvas cv(size * S, size * S);
    const double W = cv.w, margin = 0.1 * W;
    const double scale = (W - 2 * margin) / std::max(maxx - minx, maxy - miny);
    const double ox = 0.5 * W - 0.5 * (minx + maxx) * scale, oy = 0.5 * W - 0.5 * (miny + maxy) * scale;
    auto X = [&](double x) { return ox + x * scale; };
    auto Y = [&](double y) { return oy + y * scale; };
    // Background card.
    for (int y = 0; y < cv.h; ++y)
        for (int x = 0; x < cv.w; ++x) {
            const double r = 0.08 * W;
            const double cx = std::clamp(double(x), r, W - r), cy = std::clamp(double(y), r, W - r);
            if (std::hypot(x - cx, y - cy) <= r) cv.put(x, y, 0.20f, 0.22f, 0.26f);
        }
    auto findBox = [&](long long id) -> const Box* {
        for (const Box& b : boxes)
            if (b.id == id) return &b;
        return nullptr;
    };
    if (const json::Value* ls = g->get("links"))
        for (const json::Value& l : ls->items) {
            const Box* f = findBox((long long)l.num("from"));
            const Box* t = findBox((long long)l.num("to"));
            if (!f || !t) continue;
            const double x0 = X(f->x + bw), y0 = Y(f->y + bh * 0.5), x1 = X(t->x), y1 = Y(t->y + bh * 0.5);
            const int steps = int(std::hypot(x1 - x0, y1 - y0)) * 2 + 2;
            for (int i = 0; i <= steps; ++i) {
                const double u = double(i) / steps;
                const double e = u * u * (3 - 2 * u);  // an S-curve, as the canvas draws wires
                const double x = x0 + (x1 - x0) * u, y = y0 + (y1 - y0) * e;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) cv.put(int(x) + dx, int(y) + dy, 0.95f, 0.75f, 0.35f);
            }
        }
    for (const Box& b : boxes) {
        const bool io = b.kind == dnn::kSubnetInput || b.kind == dnn::kSubnetOutput;
        const float R = io ? 0.55f : 0.88f, G = io ? 0.78f : 0.89f, B = io ? 0.62f : 0.91f;
        for (int y = int(Y(b.y)); y <= int(Y(b.y + bh)); ++y)
            for (int x = int(X(b.x)); x <= int(X(b.x + bw)); ++x) {
                const bool title = y <= int(Y(b.y + bh * 0.3));
                const bool rim = y == int(Y(b.y)) || y == int(Y(b.y + bh)) || x == int(X(b.x)) || x == int(X(b.x + bw));
                if (rim) cv.put(x, y, 0.1f, 0.1f, 0.12f);
                else if (title) cv.put(x, y, R * 0.7f, G * 0.7f, B * 0.7f);
                else cv.put(x, y, R, G, B);
            }
    }
    return cv.down(S);
}

std::string hex16(std::uint64_t v)
{
    char b[20];
    std::snprintf(b, sizeof b, "%016llx", (unsigned long long)v);
    return b;
}

std::uint64_t fnv64(const std::string& s, std::uint64_t h = 1469598103934665603ull)
{
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

}  // namespace

Image drawMeshes(const std::vector<detail::Shape>& shapes, int size) { return drawShapes(shapes, size); }  // card 72A

Image drawThumbnail(const Asset& a, const Document* doc, int size, const Library*)
{
    size = std::clamp(size, 16, 1024);
    Image im;
    if (a.kind == "node_group") im = drawNodeGroup(a, size);
    else if (a.kind == "node_tool") im = drawNodeTool(a, size);
    else im = drawShapesFixedView(detail::shapesOf(doc, a), size);
    if (!im.empty()) ++g_drawn;
    return im;
}

std::string encodePng(const Image& im)
{
    if (im.empty()) return {};
    std::string out("\x89PNG\r\n\x1a\n", 8);
    std::string ihdr;
    be32(ihdr, std::uint32_t(im.width));
    be32(ihdr, std::uint32_t(im.height));
    ihdr += char(8);  // bit depth
    ihdr += char(6);  // RGBA
    ihdr += char(0), ihdr += char(0), ihdr += char(0);
    chunk(out, "IHDR", ihdr);
    // The scanlines (filter 0) in a zlib stream of stored deflate blocks.
    std::string raw;
    raw.reserve(size_t(im.height) * (size_t(im.width) * 4 + 1));
    for (int y = 0; y < im.height; ++y) {
        raw += char(0);
        raw.append(reinterpret_cast<const char*>(im.rgba.data()) + size_t(y) * size_t(im.width) * 4, size_t(im.width) * 4);
    }
    std::string z;
    z += char(0x78), z += char(0x01);
    for (size_t at = 0; at < raw.size() || at == 0;) {
        const size_t n = std::min<size_t>(65535, raw.size() - at);
        const bool last = at + n >= raw.size();
        z += char(last ? 1 : 0);
        z += char(n & 0xff), z += char((n >> 8) & 0xff);
        z += char(~n & 0xff), z += char((~n >> 8) & 0xff);
        z.append(raw, at, n);
        at += n;
        if (last) break;
    }
    std::uint32_t s1 = 1, s2 = 0;
    for (unsigned char c : raw) {
        s1 = (s1 + c) % 65521;
        s2 = (s2 + s1) % 65521;
    }
    be32(z, (s2 << 16) | s1);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", {});
    return out;
}

std::optional<Image> decodePngSize(const std::string& png)
{
    if (png.size() < 33 || png.compare(0, 8, std::string("\x89PNG\r\n\x1a\n", 8)) != 0 || png.compare(12, 4, "IHDR") != 0) return std::nullopt;
    auto rd = [&](size_t at) {
        return (std::uint32_t(std::uint8_t(png[at])) << 24) | (std::uint32_t(std::uint8_t(png[at + 1])) << 16) |
               (std::uint32_t(std::uint8_t(png[at + 2])) << 8) | std::uint32_t(std::uint8_t(png[at + 3]));
    };
    Image im;
    im.width = int(rd(16));
    im.height = int(rd(20));
    return im;
}

size_t thumbnailsDrawn() { return g_drawn.load(); }

std::string thumbnailFile(const Asset& a, const Document* doc, const std::string& cacheFolder, bool* made, const Library* lib)
{
    if (made) *made = false;
    // A record's own picture beside it (the user's folder).
    if (!a.thumbnail.empty() && a.origin == Source::User) {
        const fs::path p = fs::u8path(a.folder) / fs::u8path(a.thumbnail);
        std::error_code ec;
        if (fs::exists(p, ec)) return p.string();
    }
    if (cacheFolder.empty()) return {};
    // What the picture depends on: the record, and for the document's assets the objects' geometry as it is now.
    // Card 77K (71E's leftover): the drawing's version is in the key, so a new way of drawing draws again by itself:
    // kDrawing (raise it when drawThumbnail changes) and the program's version (a release draws its own).
    static constexpr int kDrawing = 2;
    std::string key = writeAsset(a) + "|" + sourceName(a.origin) + "|v" + std::to_string(kDrawing) + "|" + DNURBS_APP_VERSION;
    if (doc && a.origin == Source::Document)
        for (const detail::Shape& s : detail::shapesOf(doc, a)) {
            ON_BoundingBox b = s.mesh->BoundingBox();
            b.Transform(s.xf);
            char t[160];
            std::snprintf(t, sizeof t, "%d:%.6g,%.6g,%.6g,%.6g,%.6g,%.6g:%x;", s.mesh->VertexCount(), b.m_min.x, b.m_min.y, b.m_min.z, b.m_max.x,
                          b.m_max.y, b.m_max.z, unsigned(s.colour));
            key += t;
        }
    const fs::path file = fs::u8path(cacheFolder) / fs::u8path(a.id + "-" + hex16(fnv64(key)) + ".png");
    std::error_code ec;
    if (fs::exists(file, ec) && fs::file_size(file, ec) > 0) return file.string();
    const Image im = drawThumbnail(a, doc, 128, lib);
    if (im.empty()) return {};
    fs::create_directories(fs::u8path(cacheFolder), ec);
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        if (!out) return {};
        out << encodePng(im);
    }
    if (made) *made = true;
    return file.string();
}

}  // namespace dn::assets
