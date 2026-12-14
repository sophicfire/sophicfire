// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67F: the shaded drawing of a vehicle package (shaded.h).
#include "shaded.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "core/MoreIntersect.h"

namespace vh = dn::vehicle;

namespace {

bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }

// A part's colour (r, g, b in 0..1) and how glossy it reads.
struct Paint {
    double r = 0.9, g = 0.9, b = 0.88;
    double gloss = 0.25;
};

Paint paintOf(const vh::Part& p)
{
    const std::string& n = p.name;
    auto rgb = [](int r, int g, int b, double gl = 0.25) {
        Paint q;
        q.r = r / 255.0, q.g = g / 255.0, q.b = b / 255.0, q.gloss = gl;
        return q;
    };
    if (p.role == "window" || p.role == "pane" || p.role == "glass") return rgb(52, 66, 80, 0.6);
    if (p.role == "wheel") return rgb(40, 41, 44, 0.1);
    if (p.role == "trim") {
        if (has(n, "pillar") || has(n, "black") || has(n, "surround")) return rgb(30, 31, 34, 0.3);
        return rgb(170, 174, 180, 0.6);
    }
    if (p.role == "fitting") {
        if (has(n, "tail lamp")) return rgb(170, 30, 34, 0.5);
        if (has(n, "daytime")) return rgb(250, 250, 246, 0.6);
        if (has(n, "lamp")) return rgb(120, 132, 146, 0.7);
        if (has(n, "bars")) return rgb(128, 131, 136, 0.5);
        if (has(n, "grille") || has(n, "intake")) return rgb(34, 35, 38, 0.15);
        if (has(n, "wiper")) return rgb(22, 22, 24, 0.1);
        if (has(n, "mirror")) return rgb(225, 225, 222, 0.3);
        if (has(n, "handle")) return rgb(120, 122, 126, 0.4);
        if (has(n, "plate")) return rgb(245, 245, 245, 0.1);
        return rgb(150, 152, 156, 0.3);
    }
    if (p.role == "person") return rgb(200, 60, 60, 0.1);
    if (p.role == "power" || p.role == "luggage") return rgb(150, 150, 150, 0.1);
    if (p.role == "mast" || p.role == "keel" || p.role == "gear") return rgb(60, 60, 64, 0.2);
    if (p.role == "sail") return rgb(240, 240, 236, 0.1);
    return rgb(226, 226, 222, 0.3);  // body colour
}

struct Tri {
    ON_3dPoint a, b, c;
    ON_3dVector na, nb, nc;
    int part = 0;
    double ra = 0, rb = 0, rc = 0;  // a wheel's radial share at the corners (tyre dark, rim light)
};

}  // namespace

QImage shadedVehicle(const vh::Package& pk, const ON_3dVector& fromIn, int w, int h, double xMin)
{
    const int S = 2;  // supersampling
    const int W = w * S, H = h * S;
    ON_3dVector f = -fromIn;
    f.Unitize();
    ON_3dVector r = ON_CrossProduct(f, ON_3dVector::ZAxis);
    if (r.Length() < 1e-9) r = ON_3dVector::XAxis;
    r.Unitize();
    const ON_3dVector u = ON_CrossProduct(r, f);
    // The light: from over the viewer's left shoulder.
    ON_3dVector L = -f * 0.55 + u * 0.75 - r * 0.35;
    L.Unitize();

    std::vector<Tri> tris;
    std::vector<Paint> paints;
    struct Line {
        std::vector<ON_3dPoint> pts;
    };
    std::vector<Line> lines;
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    auto frame = [&](const ON_3dPoint& q) {
        if (q.x < xMin) return;
        const double px = q * r, py = q * u;
        x0 = std::min(x0, px), x1 = std::max(x1, px), y0 = std::min(y0, py), y1 = std::max(y1, py);
    };
    for (const vh::Part& part : pk.parts) {
        if (!part.geometry || part.hidden || part.role == "ground" || part.role == "well" || part.role == "cage" || part.role == "waterline") continue;
        if (pk.family == "car" && (part.role == "person" || part.role == "power" || part.role == "luggage")) continue;
        if (const ON_Curve* c = ON_Curve::Cast(part.geometry.get())) {
            Line ln;
            const ON_Interval d = c->Domain();
            for (int k = 0; k <= 60; ++k) ln.pts.push_back(c->PointAt(d.ParameterAt(k / 60.0)));
            lines.push_back(std::move(ln));
            continue;
        }
        const ON_Brep* b = ON_Brep::Cast(part.geometry.get());
        if (!b) continue;
        std::unique_ptr<ON_Mesh> m = dn::meshOfBrep(*b, 0.003);
        if (!m) continue;
        m->ConvertQuadsToTriangles();
        if (!m->HasVertexNormals()) m->ComputeVertexNormals();
        const int pi = int(paints.size());
        paints.push_back(paintOf(part));
        // A wheel: its axle along y through its box's middle.
        const bool wheel = part.role == "wheel";
        const ON_BoundingBox wb = b->BoundingBox();
        const double R = (wb.m_max.z - wb.m_min.z) / 2;
        auto radial = [&](const ON_3dPoint& q) {
            if (!wheel || R <= 0) return 1.0;
            return std::hypot(q.x - wb.Center().x, q.z - wb.Center().z) / R;
        };
        for (int fi = 0; fi < m->FaceCount(); ++fi) {
            const ON_MeshFace& fc = m->m_F[fi];
            Tri t;
            t.a = ON_3dPoint(m->m_V[fc.vi[0]]), t.b = ON_3dPoint(m->m_V[fc.vi[1]]), t.c = ON_3dPoint(m->m_V[fc.vi[2]]);
            t.na = ON_3dVector(m->m_N[fc.vi[0]]), t.nb = ON_3dVector(m->m_N[fc.vi[1]]), t.nc = ON_3dVector(m->m_N[fc.vi[2]]);
            t.part = pi;
            t.ra = radial(t.a), t.rb = radial(t.b), t.rc = radial(t.c);
            frame(t.a), frame(t.b), frame(t.c);
            tris.push_back(t);
        }
    }
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(236, 236, 232));
    if (tris.empty() || x1 <= x0) return img;
    const double sc = 0.92 * std::min(W / (x1 - x0), H / (y1 - y0));
    const double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
    auto toScreen = [&](const ON_3dPoint& q, double& sx, double& sy, double& sz) {
        sx = W / 2.0 + (q * r - cx) * sc;
        sy = H / 2.0 - (q * u - cy) * sc;
        sz = q * f;
    };
    const double inf = std::numeric_limits<double>::infinity();
    std::vector<double> depth(size_t(W) * H, inf);
    std::vector<int> id(size_t(W) * H, -1);
    std::vector<float> col(size_t(W) * H * 3, 0.f);
    for (const Tri& t : tris) {
        double ax, ay, az, bx, by, bz, cx2, cy2, cz;
        toScreen(t.a, ax, ay, az), toScreen(t.b, bx, by, bz), toScreen(t.c, cx2, cy2, cz);
        const double area = (bx - ax) * (cy2 - ay) - (cx2 - ax) * (by - ay);
        if (std::fabs(area) < 1e-12) continue;
        const int minx = std::max(0, int(std::floor(std::min({ax, bx, cx2})))), maxx = std::min(W - 1, int(std::ceil(std::max({ax, bx, cx2}))));
        const int miny = std::max(0, int(std::floor(std::min({ay, by, cy2})))), maxy = std::min(H - 1, int(std::ceil(std::max({ay, by, cy2}))));
        const Paint& pt = paints[size_t(t.part)];
        for (int y = miny; y <= maxy; ++y)
            for (int x = minx; x <= maxx; ++x) {
                const double px = x + 0.5, py = y + 0.5;
                const double w0 = ((bx - px) * (cy2 - py) - (cx2 - px) * (by - py)) / area;
                const double w1 = ((cx2 - px) * (ay - py) - (ax - px) * (cy2 - py)) / area;
                const double w2 = 1 - w0 - w1;
                if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) continue;
                const double z = w0 * az + w1 * bz + w2 * cz;
                const size_t k = size_t(y) * W + x;
                if (z >= depth[k]) continue;
                depth[k] = z;
                id[k] = t.part;
                ON_3dVector n = t.na * w0 + t.nb * w1 + t.nc * w2;
                n.Unitize();
                if (n * f > 0) n = -n;  // two-sided: facing the eye
                const double dif = std::max(0.0, n * L);
                ON_3dVector hv = L - f;
                hv.Unitize();
                const double spec = pt.gloss * std::pow(std::max(0.0, n * hv), 24.0);
                double rr = pt.r, gg = pt.g, bb = pt.b;
                const double rad = w0 * t.ra + w1 * t.rb + w2 * t.rc;
                if (pt.gloss == 0.1 && rr < 0.2 && rad < 0.74) rr = gg = bb = 0.62;  // a wheel's rim inside its tyre
                // Glass reflects the sky a little more the more it faces up.
                double sky = 0;
                if (pt.gloss >= 0.6 && rr < 0.3) sky = 0.25 * std::max(0.0, n.z);
                const double shade = 0.42 + 0.58 * dif;
                col[3 * k] = float(std::min(1.0, rr * shade + spec + sky * 0.8));
                col[3 * k + 1] = float(std::min(1.0, gg * shade + spec + sky * 0.9));
                col[3 * k + 2] = float(std::min(1.0, bb * shade + spec + sky));
            }
    }
    // Outlines: where the part changes, or the depth jumps.
    const double jump = 0.04 * sc;  // 4 cm in depth, in screen units of depth (depth is in metres)
    (void)jump;
    std::vector<unsigned char> edge(size_t(W) * H, 0);
    for (int y = 1; y < H - 1; ++y)
        for (int x = 1; x < W - 1; ++x) {
            const size_t k = size_t(y) * W + x;
            const int a = id[k];
            for (const size_t o : {k + 1, k + size_t(W)}) {
                const int b = id[o];
                if (a == b && (a < 0 || std::fabs(depth[k] - depth[o]) < 0.03)) continue;
                edge[k] = 1;
            }
        }
    // Panel lines: drawn where they are not behind a surface.
    std::vector<unsigned char> seam(size_t(W) * H, 0);
    for (const Line& ln : lines)
        for (size_t i = 1; i < ln.pts.size(); ++i) {
            double ax, ay, az, bx, by, bz;
            toScreen(ln.pts[i - 1], ax, ay, az), toScreen(ln.pts[i], bx, by, bz);
            const int n = std::max(1, int(std::hypot(bx - ax, by - ay)));
            for (int s = 0; s <= n; ++s) {
                const double t = double(s) / n;
                const double x = ax + (bx - ax) * t, y = ay + (by - ay) * t, z = az + (bz - az) * t;
                const int ix = int(x), iy = int(y);
                if (ix < 1 || iy < 1 || ix >= W - 1 || iy >= H - 1) continue;
                const size_t k = size_t(iy) * W + ix;
                if (z > depth[k] + 0.02) continue;
                seam[k] = 1;
                seam[k + 1] = 1;
            }
        }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            double R = 0, G = 0, B = 0;
            for (int dy = 0; dy < S; ++dy)
                for (int dx = 0; dx < S; ++dx) {
                    const size_t k = size_t(y * S + dy) * W + (x * S + dx);
                    double cr, cg, cb;
                    if (id[k] < 0) cr = 236 / 255.0, cg = 236 / 255.0, cb = 232 / 255.0;
                    else cr = col[3 * k], cg = col[3 * k + 1], cb = col[3 * k + 2];
                    if (edge[k]) cr = cg = cb = 0.13;
                    else if (seam[k]) cr *= 0.35, cg *= 0.35, cb *= 0.37;
                    R += cr, G += cg, B += cb;
                }
            const double n = S * S;
            img.setPixel(x, y, qRgb(int(255 * R / n), int(255 * G / n), int(255 * B / n)));
        }
    return img;
}
