// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66S-1: the scale-free tools (PlaceAlong, Pack, Hold, CutFor, ScaleKeep, Balance, ScaleTo). See ScaleTools.h.
#include "core/ScaleTools.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>

#include "core/Boolean.h"
#include "core/CountLimit.h"
#include "core/CurveMath.h"
#include "core/Fields.h"
#include "core/Measure.h"
#include "core/MoreIntersect.h"
#include "core/SubD.h"
#include "core/SurfaceTools.h"

namespace dn::scaletools {

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool startsWord(const std::string& text, const char* name)
{
    const std::string t = lower(text);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}

double segmentDistance(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector ab = b - a;
    const double L = ab * ab;
    double t = L > 0 ? ((p - a) * ab) / L : 0;
    t = std::clamp(t, 0.0, 1.0);
    return p.DistanceTo(a + t * ab);
}

// A mesh standing for a surface-like geometry (null for others).
std::unique_ptr<ON_Mesh> meshFor(const ON_Geometry& g, double tol)
{
    if (const auto* m = ON_Mesh::Cast(&g)) return std::make_unique<ON_Mesh>(*m);
    if (const auto* sd = ON_SubD::Cast(&g)) return std::make_unique<ON_Mesh>(subdSurfaceMesh(*sd));
    if (const auto* b = ON_Brep::Cast(&g)) return meshOfBrep(*b, tol);
    if (const auto* e = ON_Extrusion::Cast(&g)) {
        std::unique_ptr<ON_Brep> b(e->BrepForm());
        return b ? meshOfBrep(*b, tol) : nullptr;
    }
    return nullptr;
}

// Mitred outward offsets of a convex counterclockwise outline: moving each side out by 1 moves corner i by mit[i].
std::vector<ON_2dVector> mitres(const std::vector<ON_2dPoint>& o)
{
    const size_t n = o.size();
    std::vector<ON_2dVector> mit(n);
    for (size_t i = 0; i < n; ++i) {
        ON_2dVector e1 = o[i] - o[(i + n - 1) % n], e2 = o[(i + 1) % n] - o[i];
        const bool g1 = e1.Unitize(), g2 = e2.Unitize();
        if (!g1) e1 = e2;
        if (!g2) e2 = e1;
        const ON_2dVector n1(e1.y, -e1.x), n2(e2.y, -e2.x);
        const double kk = 1 + n1 * n2;
        mit[i] = kk > 0.25 ? (n1 + n2) / kk : n1;  // a corner sharper than 120 degrees is not mitred out to a spike
    }
    return mit;
}

// A closed polyhedron from rings of the outline (each ring: offset d, height z), the first and last rings capped flat.
std::unique_ptr<ON_Brep> ringSolid(const std::vector<ON_2dPoint>& o, const std::vector<std::pair<double, double>>& prof, const ON_Plane& f,
                                   bool capped)
{
    const size_t n = o.size();
    if (n < 3 || prof.size() < 2) return nullptr;
    const auto mit = mitres(o);
    std::vector<ON_3dPoint> pts;
    for (const auto& [d, z] : prof)
        for (size_t i = 0; i < n; ++i) {
            const ON_2dPoint q = o[i] + d * mit[i];
            pts.push_back(f.PointAt(q.x, q.y) + f.zaxis * z);
        }
    const int m = int(prof.size()), N = int(n);
    std::vector<std::vector<int>> faces;
    const int rings = capped ? m - 1 : m;
    for (int a = 0; a < rings; ++a)
        for (int i = 0; i < N; ++i) {
            const int b = (a + 1) % m, j = (i + 1) % N;
            faces.push_back({a * N + i, b * N + i, b * N + j, a * N + j});
        }
    if (capped) {
        // Wound as the sides are (a counterclockwise outline gives sides facing in; the caps the same way), all turned
        // out together below.
        std::vector<int> first, last;
        for (int i = 0; i < N; ++i) first.push_back(i);
        for (int i = N - 1; i >= 0; --i) last.push_back((m - 1) * N + i);
        faces.push_back(first);
        faces.push_back(last);
    }
    double vol = 0;
    for (const auto& fc : faces)
        for (size_t i = 1; i + 1 < fc.size(); ++i)
            vol += ON_3dVector(pts[size_t(fc[0])]) * ON_CrossProduct(ON_3dVector(pts[size_t(fc[i])]), ON_3dVector(pts[size_t(fc[i + 1])]));
    if (vol < 0)
        for (auto& fc : faces) std::reverse(fc.begin(), fc.end());
    double size = 0;
    for (const auto& p : o) size = std::max(size, std::hypot(p.x, p.y));
    return polyhedronBrep(pts, faces, 1e-7 * (1 + f.origin.DistanceTo(ON_3dPoint::Origin)) + 1e-9 * (1 + size));
}

// How far a convex outline reaches from its middle in direction a (radians).
double reach(const std::vector<ON_2dPoint>& o, double a)
{
    const ON_2dVector d(std::cos(a), std::sin(a));
    double best = 0;
    for (size_t i = 0; i < o.size(); ++i) {
        const ON_2dPoint& p = o[i];
        const ON_2dPoint& q = o[(i + 1) % o.size()];
        const ON_2dVector e = q - p;
        const double den = d.x * e.y - d.y * e.x;
        if (std::abs(den) < 1e-15) continue;
        const double t = (p.x * e.y - p.y * e.x) / den;
        const double s = (p.x * d.y - p.y * d.x) / den;
        if (t > 0 && s >= -1e-12 && s <= 1 + 1e-12) best = std::max(best, t);
    }
    return best;
}

// A convex outline with the corners that turn by less than a degree left out (a faceted circle's many tiny sides make
// many thin faces a Boolean struggles to join).
std::vector<ON_2dPoint> simplified(const std::vector<ON_2dPoint>& o)
{
    if (o.size() <= 8) return o;
    std::vector<ON_2dPoint> out;
    const size_t n = o.size();
    for (size_t i = 0; i < n; ++i) {
        ON_2dVector a = o[i] - (out.empty() ? o[(i + n - 1) % n] : out.back()), b = o[(i + 1) % n] - o[i];
        if (!a.Unitize() || !b.Unitize()) continue;
        if (a.x * b.y - a.y * b.x > std::sin(ON_PI / 180)) out.push_back(o[i]);
    }
    return out.size() >= 3 ? out : o;
}

double polygonArea(const std::vector<ON_2dPoint>& o)
{
    double a = 0;
    for (size_t i = 0; i < o.size(); ++i) a += o[i].x * o[(i + 1) % o.size()].y - o[(i + 1) % o.size()].x * o[i].y;
    return 0.5 * a;
}

}  // namespace

// ---------------------------------------------------------------- pieces

double PieceShape::across() const
{
    double lo[2] = {ON_DBL_MAX, ON_DBL_MAX}, hi[2] = {-ON_DBL_MAX, -ON_DBL_MAX};
    for (const auto& p : outline) lo[0] = std::min(lo[0], p.x), hi[0] = std::max(hi[0], p.x), lo[1] = std::min(lo[1], p.y), hi[1] = std::max(hi[1], p.y);
    return outline.empty() ? 0 : std::max(hi[0] - lo[0], hi[1] - lo[1]);
}

std::vector<ON_3dPoint> pointsOf(const ON_Geometry& g, double tol, size_t most)
{
    std::vector<ON_3dPoint> pts;
    if (const auto* c = ON_Curve::Cast(&g)) {
        const ON_Interval d = c->Domain();
        for (int i = 0; i <= 200; ++i) pts.push_back(c->PointAt(d.ParameterAt(i / 200.0)));
    } else if (const auto* pc = ON_PointCloud::Cast(&g)) {
        for (int i = 0; i < pc->m_P.Count(); ++i) pts.push_back(pc->m_P[i]);
    } else if (const auto* pt = ON_Point::Cast(&g)) {
        pts.push_back(pt->point);
    } else if (auto m = meshFor(g, tol)) {
        for (int i = 0; i < m->VertexCount(); ++i) pts.push_back(ON_3dPoint(m->m_V[i]));
        if (const auto* b = ON_Brep::Cast(&g))
            for (int i = 0; i < b->m_V.Count(); ++i) pts.push_back(b->m_V[i].point);
    }
    if (pts.size() > most) {
        std::vector<ON_3dPoint> fewer;
        const double stride = double(pts.size()) / double(most);
        for (double s = 0; size_t(s) < pts.size(); s += stride) fewer.push_back(pts[size_t(s)]);
        pts = std::move(fewer);
    }
    return pts;
}

std::optional<PieceShape> shapeOf(const std::vector<ON_3dPoint>& points, const ON_Plane* frame, const ON_Plane& axes)
{
    if (points.size() < 2) return std::nullopt;
    PieceShape s;
    ON_Plane f = frame ? *frame : axes;
    if (!frame) {
        // Its box in the axes; clearly flat: z along the thinnest side.
        double lo[3] = {ON_DBL_MAX, ON_DBL_MAX, ON_DBL_MAX}, hi[3] = {-ON_DBL_MAX, -ON_DBL_MAX, -ON_DBL_MAX};
        const ON_3dVector ax[3] = {axes.xaxis, axes.yaxis, axes.zaxis};
        for (const auto& p : points)
            for (int k = 0; k < 3; ++k) {
                const double v = (p - axes.origin) * ax[k];
                lo[k] = std::min(lo[k], v), hi[k] = std::max(hi[k], v);
            }
        double ext[3];
        int order[3] = {0, 1, 2};
        for (int k = 0; k < 3; ++k) ext[k] = hi[k] - lo[k];
        std::sort(order, order + 3, [&](int a, int b) { return ext[a] < ext[b]; });
        const int thin = order[0];
        if (thin != 2 && ext[thin] < 0.6 * ext[order[1]]) {
            const ON_3dVector z = ax[thin], x = ax[order[2]];
            f = ON_Plane(axes.origin, x, ON_CrossProduct(z, x));
        }
    }
    // In the frame: the outline's middle and where it is widest.
    std::vector<ON_3dPoint> local;
    local.reserve(points.size());
    double x0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y0 = ON_DBL_MAX, y1 = -ON_DBL_MAX;
    for (const auto& p : points) {
        const ON_3dVector v = p - f.origin;
        local.emplace_back(v * f.xaxis, v * f.yaxis, v * f.zaxis);
        x0 = std::min(x0, local.back().x), x1 = std::max(x1, local.back().x), y0 = std::min(y0, local.back().y), y1 = std::max(y1, local.back().y);
    }
    const double cx = 0.5 * (x0 + x1), cy = 0.5 * (y0 + y1);
    double rmax = 0;
    for (auto& p : local) p.x -= cx, p.y -= cy, rmax = std::max(rmax, std::hypot(p.x, p.y));
    double zw = 0;
    int nw = 0;
    for (const auto& p : local)
        if (std::hypot(p.x, p.y) >= 0.98 * rmax) zw += p.z, ++nw;
    zw = nw ? zw / nw : 0;
    double z0 = ON_DBL_MAX, z1 = -ON_DBL_MAX;
    std::vector<ON_2dPoint> flat;
    for (const auto& p : local) z0 = std::min(z0, p.z - zw), z1 = std::max(z1, p.z - zw), flat.emplace_back(p.x, p.y);
    s.outline = hull2d(flat);
    if (s.outline.size() < 3) return std::nullopt;
    s.frame = ON_Plane(f.origin + cx * f.xaxis + cy * f.yaxis + zw * f.zaxis, f.xaxis, f.yaxis);
    s.top = z1, s.bottom = z0, s.waistTop = 0;
    return s;
}

PieceShape shapeOfGem(const GemInfo& g)
{
    PieceShape s;
    s.frame = g.frame;
    for (const auto& p : gemOutline(g.spec)) s.outline.emplace_back(p.x * g.scale, p.y * g.scale);
    s.top = gemTableTop(g.spec) * g.scale, s.bottom = gemCuletBottom(g.spec) * g.scale, s.waistTop = gemGirdleTop(g.spec) * g.scale;
    s.gem = g;
    return s;
}

const char* pieceKindName(PieceSource::Kind k)
{
    switch (k) {
    case PieceSource::Kind::Gem: return "Gem";
    case PieceSource::Kind::Disc: return "Disc";
    case PieceSource::Kind::Dome: return "Dome";
    case PieceSource::Kind::Ball: return "Ball";
    case PieceSource::Kind::Object: return "Object";
    }
    return "Gem";
}
std::optional<PieceSource::Kind> pieceKindNamed(const std::string& text)
{
    for (auto k : {PieceSource::Kind::Gem, PieceSource::Kind::Disc, PieceSource::Kind::Dome, PieceSource::Kind::Ball})
        if (startsWord(text, pieceKindName(k))) return k;
    return std::nullopt;
}

namespace {

// The placement's own axes: z out, x along.
ON_Plane placementAxes(const Placement& p)
{
    return gemFrameAt(p.at, p.normal, p.along, 0);
}

// A piece's height (model units) at a size.
double pieceHeight(const PieceSource& src, double size)
{
    switch (src.kind) {
    case PieceSource::Kind::Gem: {
        const double w = src.gem.width > 0 ? src.gem.width : 1;
        return (gemTableTop(src.gem) - gemCuletBottom(src.gem)) * size / w;
    }
    case PieceSource::Kind::Disc:
    case PieceSource::Kind::Dome: return size * src.heightRatio;
    case PieceSource::Kind::Ball: return size;
    case PieceSource::Kind::Object: {
        const double a = src.shape.across();
        return a > 0 ? (src.shape.top - src.shape.bottom) * size / a : 0;
    }
    }
    return 0;
}

}  // namespace

ON_Xform placementXform(const PieceSource& src, const Placement& p)
{
    const PieceShape& sh = src.shape;
    const double a = sh.across();
    const double f = a > 0 ? p.size / a : 1;
    const ON_Plane from(sh.frame.origin + sh.frame.zaxis * sh.bottom, sh.frame.xaxis, sh.frame.yaxis);
    ON_Plane to = placementAxes(p);
    to.origin = p.at - to.zaxis * (src.sink * pieceHeight(src, p.size));
    to.UpdateEquation();
    ON_Xform rot;
    rot.Rotation(from, to);
    return ON_Xform::ScaleTransformation(to.origin, f) * rot;
}

ON_Plane placedFrame(const PieceSource& src, const Placement& p)
{
    ON_Plane f = placementAxes(p);
    const double h = pieceHeight(src, p.size);
    if (src.kind == PieceSource::Kind::Gem) {
        const double w = src.gem.width > 0 ? src.gem.width : 1;
        // The girdle's middle, sunk by the share of the gem's height (0: on the surface, as GemsOnCurve and Pave do).
        (void)w;
        return gemFrameAt(p.at, p.normal, p.along, src.sink * h);
    }
    double mid = 0.5 * h;  // the middle of a default piece above its bottom
    if (src.kind == PieceSource::Kind::Object) {
        const double a = src.shape.across();
        mid = a > 0 ? -src.shape.bottom * p.size / a : 0;
    }
    f.origin = p.at + f.zaxis * (mid - src.sink * h);
    f.UpdateEquation();
    return f;
}

std::vector<std::unique_ptr<ON_Geometry>> makePiece(const PieceSource& src, const Placement& p)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    if (p.size <= 0) return out;
    const ON_Plane ax = placementAxes(p);
    const double h = pieceHeight(src, p.size);
    const ON_3dPoint base = p.at - ax.zaxis * (src.sink * h);
    const double r = 0.5 * p.size;
    switch (src.kind) {
    case PieceSource::Kind::Gem: {
        GemSpec g = src.gem;
        const double k = src.mmScale > 0 ? src.mmScale : 1;
        const double ratio = g.width > 0 ? g.length / g.width : 1;
        g.width = p.size / k, g.length = g.width * ratio;
        const ON_Plane f = gemFrameAt(p.at, p.normal, p.along, src.sink * h);
        if (auto b = gemBrep(g, f, k)) out.push_back(std::move(b));
        break;
    }
    case PieceSource::Kind::Disc: {
        ON_Plane pl = ax;
        pl.origin = base;
        pl.UpdateEquation();
        const ON_Cylinder cyl(ON_Circle(pl, r), h);
        if (ON_Brep* b = ON_BrepCylinder(cyl, true, true)) out.emplace_back(b);
        break;
    }
    case PieceSource::Kind::Dome: {
        // A half ball on its flat side, squashed to its height.
        // The profile: out along the bottom, then a quarter ellipse up to the top (an arc squashed to the height).
        const ON_Plane prof(base, ax.xaxis, ax.zaxis);
        ON_PolyCurve c;
        c.Append(new ON_LineCurve(prof.PointAt(0, 0), prof.PointAt(r, 0)));
        ON_NurbsCurve* quarter = new ON_NurbsCurve;
        ON_Arc(prof, r, 0.5 * ON_PI).GetNurbForm(*quarter);
        ON_Plane sq = ax;
        sq.origin = base;
        sq.UpdateEquation();
        quarter->Transform(axesScale(sq, 1, 1, h / r));
        c.Append(quarter);
        std::string why;
        auto b = revolveCurve(c, ON_Line(base, base + ax.zaxis), 2 * ON_PI, 1e-7 * (1 + r), why);
        if (!b) break;
        if (b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
        out.push_back(std::move(b));
        break;
    }
    case PieceSource::Kind::Ball: {
        if (ON_Brep* b = ON_BrepSphere(ON_Sphere(base + ax.zaxis * r, r))) out.emplace_back(b);
        break;
    }
    case PieceSource::Kind::Object: {
        const ON_Xform xf = placementXform(src, p);
        for (const auto& part : src.parts) {
            if (!part) continue;
            std::unique_ptr<ON_Geometry> g(part->Duplicate());
            if (g && g->Transform(xf)) out.push_back(std::move(g));
        }
        break;
    }
    }
    return out;
}

// ---------------------------------------------------------------- PlaceAlong

const char* alongAtName(AlongAt a)
{
    switch (a) {
    case AlongAt::Along: return "Along";
    case AlongAt::Crossings: return "Crossings";
    case AlongAt::Both: return "Both";
    }
    return "Along";
}
std::optional<AlongAt> alongAtNamed(const std::string& text)
{
    for (auto a : {AlongAt::Along, AlongAt::Crossings, AlongAt::Both})
        if (startsWord(text, alongAtName(a))) return a;
    return std::nullopt;
}

std::vector<ON_3dPoint> crossings(const std::vector<const ON_Curve*>& curves, double tol)
{
    std::vector<ON_3dPoint> out;
    const double same = std::max(tol * 10, 1e-9);
    for (size_t i = 0; i < curves.size(); ++i)
        for (size_t j = i + 1; j < curves.size(); ++j) {
            if (!curves[i] || !curves[j]) continue;
            for (const CurveHit& hit : intersectCurves(*curves[i], *curves[j], tol)) {
                const ON_3dPoint p = hit.point;
                bool seen = false;
                for (const auto& q : out) seen = seen || q.DistanceTo(p) < same;
                if (!seen) out.push_back(p);
            }
        }
    return out;
}

namespace {

// How far p is from a geometry (0 inside a closed solid).
double distanceTo(const ON_Geometry& g, const ON_3dPoint& p)
{
    if (const auto* c = ON_Curve::Cast(&g)) return p.DistanceTo(c->PointAt(closestParameter(*c, p)));
    if (const auto* pt = ON_Point::Cast(&g)) return p.DistanceTo(pt->point);
    if (const auto* b = ON_Brep::Cast(&g); b && b->IsSolid() && insideSolid(*b, p)) return 0;
    ON_3dPoint q;
    ON_3dVector n;
    if (surfaceFrameAt(g, p, q, n)) return p.DistanceTo(q);
    ON_BoundingBox box = g.BoundingBox();
    return box.IsValid() ? box.ClosestPoint(p).DistanceTo(p) : ON_DBL_MAX;
}

}  // namespace

std::vector<Placement> placeAlong(const std::vector<const ON_Curve*>& curves, const ON_Geometry* surface, const AlongSettings& s,
                                  const ON_3dVector& up, const std::vector<const ON_Geometry*>& avoid, int* left)
{
    std::vector<Placement> out;
    auto standing = [&](const ON_3dPoint& p, const ON_3dVector& tan, double size) {
        Placement pl;
        pl.at = p, pl.normal = up, pl.along = tan, pl.size = size;
        if (surface) {
            ON_3dPoint q;
            ON_3dVector m;
            if (surfaceFrameAt(*surface, p, q, m)) pl.at = q, pl.normal = m;
        }
        return pl;
    };
    std::vector<Placement> atCross;
    if (s.at != AlongAt::Along) {
        for (const ON_3dPoint& p : crossings(curves, s.tol)) {
            // Along the first curve through the crossing.
            ON_3dVector tan = ON_3dVector::XAxis;
            for (const ON_Curve* c : curves) {
                const double t = c ? closestParameter(*c, p) : 0;
                if (c && c->PointAt(t).DistanceTo(p) < 10 * s.tol) {
                    tan = c->TangentAt(t);
                    break;
                }
            }
            atCross.push_back(standing(p, tan, s.size));
        }
    }
    std::vector<Placement> along;
    if (s.at != AlongAt::Crossings)
        for (const ON_Curve* c : curves) {
            if (!c) continue;
            const double length = arcLength(*c, c->Domain().Min(), c->Domain().Max());
            if (!(length > 0)) continue;
            const CurveLayout lay = layoutOnCurve(length, c->IsClosed(), s.size, s.sizeTo > 0 ? s.sizeTo : s.size, s.gap, s.count, 1);
            const std::vector<double> ts = parametersAtLengths(*c, lay.at);
            for (size_t i = 0; i < lay.at.size() && i < ts.size(); ++i)
                along.push_back(standing(c->PointAt(ts[i]), c->TangentAt(ts[i]), lay.sizes[i]));
        }
    // Crossings first; then each curve's pieces, those too near a piece already kept (on a crossing, or on a curve
    // met before) left out. One curve's own are spaced already.
    out = atCross;
    const size_t fixed = out.size();
    for (const Placement& a : along) {
        bool clear = true;
        for (size_t i = 0; i < out.size() && clear; ++i)
            clear = a.at.DistanceTo(out[i].at) >= 0.5 * (a.size + out[i].size) + s.gap - 1e-9 * (1 + a.size) || (i >= fixed && curves.size() < 2);
        if (clear) out.push_back(a);
    }
    int dropped = 0;
    if (!avoid.empty()) {
        std::vector<Placement> kept;
        for (const Placement& p : out) {
            bool clear = true;
            for (const ON_Geometry* g : avoid)
                if (g && distanceTo(*g, p.at) < 0.5 * p.size + s.gap) clear = false;
            if (clear) kept.push_back(p);
            else ++dropped;
        }
        out = std::move(kept);
    }
    if (left) *left = dropped;
    return out;
}

// ---------------------------------------------------------------- Pack

const char* packMethodName(PackMethod m) { return m == PackMethod::Hex ? "Hex" : "Front"; }

namespace {

struct Cand {
    ON_3dPoint p;
    ON_3dVector n;
    double room = ON_DBL_MAX;  // to the surface's edge
    double rt = 0;             // the radius wanted here
    double side = 0;           // across the mirror
    double slack = ON_DBL_MAX; // to the nearest piece's edge less the gap
};

std::vector<Placement> packFront(const ON_Mesh& meshIn, const PackSettings& s, const ON_3dVector& along, std::string* why)
{
    std::vector<Placement> out;
    ON_Mesh mesh(meshIn);
    mesh.ConvertQuadsToTriangles();
    if (mesh.FaceCount() == 0) {
        if (why) *why = "That surface has nothing to pack on.";
        return out;
    }
    // A closed mesh turned inside out: its triangles face out again.
    if (mesh.IsClosed() && meshVolume(mesh) < 0) mesh.Flip();
    double area = 0;
    for (int fi = 0; fi < mesh.FaceCount(); ++fi) {
        const ON_MeshFace& f = mesh.m_F[fi];
        area += 0.5 * ON_CrossProduct(ON_3dPoint(mesh.m_V[f.vi[1]]) - ON_3dPoint(mesh.m_V[f.vi[0]]),
                                      ON_3dPoint(mesh.m_V[f.vi[2]]) - ON_3dPoint(mesh.m_V[f.vi[0]])).Length();
    }
    const double rMax = 0.5 * s.maxSize, rMin = 0.5 * std::min(s.minSize, s.maxSize), g = s.gap;
    // Card 58G: the smallest pieces over the whole area, refused past the limit (millimetre pieces on metres).
    if (const std::string many = tooMany(area / std::max(1e-24, (2 * rMin + g) * (2 * rMin + g) * std::sqrt(3.0) / 2), "pieces"); !many.empty()) {
        if (why) *why = many;
        return out;
    }
    double h = std::min(s.minSize / 3, std::max(g, s.minSize / 8));
    const double most = 40000;
    if (area / (h * h) > most) h = std::sqrt(area / most);
    // Candidates over every triangle.
    std::vector<Cand> cand;
    for (int fi = 0; fi < mesh.FaceCount(); ++fi) {
        const ON_MeshFace& f = mesh.m_F[fi];
        const ON_3dPoint a(mesh.m_V[f.vi[0]]), b(mesh.m_V[f.vi[1]]), c(mesh.m_V[f.vi[2]]);
        ON_3dVector n = ON_CrossProduct(b - a, c - a);
        if (!n.Unitize()) continue;
        const double e = std::max({a.DistanceTo(b), b.DistanceTo(c), c.DistanceTo(a)});
        const int k = std::max(1, int(std::ceil(e / h)));
        for (int i = 0; i < k; ++i)
            for (int j = 0; i + j < k; ++j) {
                for (int up = 0; up < 2; ++up) {
                    if (up && i + j >= k - 1) continue;
                    const double u = (i + (up ? 2.0 : 1.0) / 3) / k, v = (j + (up ? 2.0 : 1.0) / 3) / k;
                    Cand cd;
                    cd.p = a + u * (b - a) + v * (c - a);
                    cd.n = s.flip ? -n : n;
                    cand.push_back(cd);
                }
            }
    }
    if (cand.empty()) {
        if (why) *why = "That surface has nothing to pack on.";
        return out;
    }
    // The surface's edge: its naked edges.
    const ON_MeshTopology& top = mesh.Topology();
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> edges;
    for (int ei = 0; ei < top.m_tope.Count(); ++ei)
        if (top.m_tope[ei].m_topf_count == 1)
            edges.emplace_back(ON_3dPoint(top.m_topv[top.m_tope[ei].m_topvi[0]].m_v_count ? mesh.m_V[top.m_topv[top.m_tope[ei].m_topvi[0]].m_vi[0]] : ON_3fPoint()),
                               ON_3dPoint(top.m_topv[top.m_tope[ei].m_topvi[1]].m_v_count ? mesh.m_V[top.m_topv[top.m_tope[ei].m_topvi[1]].m_vi[0]] : ON_3fPoint()));
    const ON_3dVector mirrorN = s.mirror.zaxis;
    for (Cand& c : cand) {
        for (const auto& [a, b] : edges) c.room = std::min(c.room, segmentDistance(c.p, a, b));
        double r = rMax;
        if (s.field) {
            const double v = std::clamp(fieldValue(*s.field, c.p), 0.0, 1.0);
            r = s.fieldGrows ? rMin + (rMax - rMin) * v : rMax - (rMax - rMin) * v;
        }
        c.rt = r;
        c.side = s.symmetry ? (c.p - s.mirror.origin) * mirrorN : 1;
    }
    auto rounded = [&](double r) {
        if (s.step <= 0) return std::min(r, rMax);
        return 0.5 * std::floor(2 * std::min(r, rMax) / s.step + 1e-9) * s.step;
    };
    const double onPlane = 0.5 * h;
    auto mirrorOk = [&](const Cand& c, double r) {
        if (!s.symmetry) return true;
        if (std::abs(c.side) <= onPlane) return true;
        return c.side >= r + 0.5 * g;
    };
    struct Disc {
        ON_3dPoint p;
        ON_3dVector n;
        double r;
    };
    std::vector<Disc> discs;
    auto clearOf = [&](const ON_3dPoint& p, double r) {
        for (const Disc& d : discs)
            if (p.DistanceTo(d.p) < d.r + r + g - 1e-9) return false;
        return true;
    };
    auto place = [&](const ON_3dPoint& p, const ON_3dVector& n, double r) {
        discs.push_back({p, n, r});
        for (Cand& c : cand) c.slack = std::min(c.slack, c.p.DistanceTo(p) - r - g);
    };
    // The candidate nearest a point (a mirrored piece lands there).
    auto nearest = [&](const ON_3dPoint& q) {
        size_t best = 0;
        double bd = ON_DBL_MAX;
        for (size_t k = 0; k < cand.size(); ++k)
            if (const double d = cand[k].p.DistanceTo(q); d < bd) bd = d, best = k;
        return best;
    };
    const size_t limit = 20000;
    while (discs.size() < limit) {
        size_t pick = size_t(-1);
        double pickR = 0, bestScore = ON_DBL_MAX;
        bool tight = false;
        if (discs.empty()) {
            // The roomiest place (on the mirror when there is one).
            double bestRoom = -1;
            for (size_t k = 0; k < cand.size(); ++k) {
                const Cand& c = cand[k];
                if (c.side < -onPlane || (s.symmetry && std::abs(c.side) > onPlane)) continue;
                const double r = rounded(std::min(c.rt, c.room - s.margin));
                if (r < rMin - 1e-12) continue;
                if (c.room > bestRoom) bestRoom = c.room, pick = k, pickR = r;
            }
        } else {
            // Tight against those placed, at the size wanted there; of the tightest (within half a sample step) the one
            // nearest the first piece, so the field grows outward ring by ring (hexagonal on a flat surface).
            for (size_t k = 0; k < cand.size(); ++k) {
                const Cand& c = cand[k];
                if (c.side < -onPlane) continue;
                const double r = rounded(c.rt);
                if (r < rMin - 1e-12 || c.room - s.margin < r || c.slack < r - 1e-12 || !mirrorOk(c, r)) continue;
                bestScore = std::min(bestScore, c.slack - r);
            }
            if (bestScore < ON_DBL_MAX) {
                double nearestSeed = ON_DBL_MAX;
                for (size_t k = 0; k < cand.size(); ++k) {
                    const Cand& c = cand[k];
                    if (c.side < -onPlane) continue;
                    const double r = rounded(c.rt);
                    if (r < rMin - 1e-12 || c.room - s.margin < r || c.slack < r - 1e-12 || !mirrorOk(c, r)) continue;
                    if (c.slack - r > bestScore + 0.5 * h) continue;
                    if (const double d = c.p.DistanceTo(discs.front().p); d < nearestSeed) nearestSeed = d, pick = k, pickR = r;
                }
            }
            tight = pick != size_t(-1);
            if (!tight) {
                // The room left: the largest that fits, down to the smallest size.
                double bestR = rMin - 1e-12;
                for (size_t k = 0; k < cand.size(); ++k) {
                    const Cand& c = cand[k];
                    if (c.side < -onPlane) continue;
                    const double r = rounded(std::min({c.rt, c.room - s.margin, c.slack}));
                    if (r < bestR || !mirrorOk(c, r)) continue;
                    if (r > bestR) bestR = r, pick = k, pickR = r;
                }
            }
        }
        if (pick == size_t(-1)) break;
        Cand c = cand[pick];
        ON_3dPoint p = c.p;
        if (tight) {
            // Set it exactly the gap from its two nearest neighbours, in its tangent plane, when that still fits.
            std::vector<std::pair<double, size_t>> near;
            for (size_t j = 0; j < discs.size(); ++j) near.push_back({p.DistanceTo(discs[j].p) - discs[j].r, j});
            std::sort(near.begin(), near.end());
            const ON_Plane tp(p, c.n);
            auto inPlane = [&](const ON_3dPoint& q) {
                double u = 0, v = 0;
                tp.ClosestPointTo(q, &u, &v);
                return ON_2dPoint(u, v);
            };
            std::vector<ON_3dPoint> tries;
            if (near.size() >= 2) {
                const Disc& d1 = discs[near[0].second];
                const Disc& d2 = discs[near[1].second];
                const ON_2dPoint a = inPlane(d1.p), b = inPlane(d2.p);
                const double ra = d1.r + pickR + g, rb = d2.r + pickR + g, dd = a.DistanceTo(b);
                if (dd > 1e-12 && dd < ra + rb && dd > std::abs(ra - rb)) {
                    const double x = (ra * ra - rb * rb + dd * dd) / (2 * dd), y = std::sqrt(std::max(0.0, ra * ra - x * x));
                    const ON_2dVector ex = (b - a) / dd, ey(-ex.y, ex.x);
                    for (double sgn : {1.0, -1.0}) {
                        const ON_2dPoint q = a + x * ex + sgn * y * ey;
                        tries.push_back(tp.PointAt(q.x, q.y));
                    }
                    std::sort(tries.begin(), tries.end(), [&](const ON_3dPoint& u, const ON_3dPoint& v) { return u.DistanceTo(p) < v.DistanceTo(p); });
                }
            }
            if (!near.empty()) {
                const Disc& d1 = discs[near[0].second];
                ON_3dVector dir = p - d1.p;
                if (dir.Unitize()) tries.push_back(d1.p + dir * (d1.r + pickR + g));
            }
            for (const ON_3dPoint& q : tries) {
                if (q.DistanceTo(p) > 2 * h) continue;
                const double side = s.symmetry ? (q - s.mirror.origin) * mirrorN : 1;
                Cand moved = c;
                moved.p = q, moved.side = side;
                const bool roomOk = edges.empty() || [&] {
                    double rm = ON_DBL_MAX;
                    for (const auto& [ea, eb] : edges) rm = std::min(rm, segmentDistance(q, ea, eb));
                    return rm - s.margin >= pickR - 1e-12;
                }();
                if (roomOk && clearOf(q, pickR) && side >= -onPlane && mirrorOk(moved, pickR)) {
                    p = q;
                    break;
                }
            }
        }
        if (!clearOf(p, pickR)) {
            cand[pick].slack = -1;  // cannot go here after all
            continue;
        }
        place(p, c.n, pickR);
        if (s.symmetry && c.side > onPlane) {
            ON_Xform m;
            m.Mirror(s.mirror.origin, mirrorN);
            const ON_3dPoint q = m * p;
            const size_t k = nearest(q);
            const ON_3dPoint at = q - ((q - cand[k].p) * cand[k].n) * cand[k].n;  // onto the surface's tangent plane there
            if (clearOf(at, pickR)) place(at, cand[k].n, pickR);
        }
    }
    for (const Disc& d : discs) {
        Placement pl;
        pl.at = d.p, pl.normal = d.n, pl.along = along, pl.size = 2 * d.r;
        out.push_back(pl);
    }
    if (out.empty() && why) *why = "Not even one piece of the smallest size fits on that surface.";
    return out;
}

}  // namespace

std::vector<Placement> pack(const ON_Geometry& target, int face, const ON_Curve* boundary, const PackSettings& s, const ON_3dVector& along,
                            std::string* why, PackMethod* used)
{
    std::vector<Placement> out;
    std::unique_ptr<ON_Brep> fromExtrusion;
    const ON_Brep* brep = ON_Brep::Cast(&target);
    if (const auto* e = ON_Extrusion::Cast(&target)) fromExtrusion.reset(e->BrepForm()), brep = fromExtrusion.get();
    const bool hex = brep && !s.field && !s.symmetry;
    if (used) *used = hex ? PackMethod::Hex : PackMethod::Front;
    if (hex) {
        PaveSettings ps;
        ps.minSize = std::min(s.minSize, s.maxSize), ps.maxSize = std::max(s.minSize, s.maxSize), ps.gap = s.gap, ps.margin = s.margin;
        ps.step = s.step, ps.depth = 0, ps.flip = s.flip;
        std::vector<Placement> all;
        std::string w;
        for (int fi = 0; fi < brep->m_F.Count(); ++fi) {
            if (face >= 0 && fi != face) continue;
            for (const PaveGem& g : paveFace(brep->m_F[fi], face >= 0 ? boundary : nullptr, ps, 1, &w)) {
                Placement p;
                p.at = g.at, p.normal = g.normal, p.along = along, p.size = g.size;
                all.push_back(p);
            }
        }
        if (all.empty() && !w.empty() && why) {  // card 58G: a face refused (far too many pieces) says why
            *why = w;
            return out;
        }
        if (const std::string many = tooMany(double(all.size()), "pieces"); !many.empty()) {
            if (why) *why = many;
            return out;
        }
        // Faces side by side: a piece too near one on the next face loses the smaller.
        std::vector<bool> keep(all.size(), true);
        if (face < 0)
            for (size_t i = 0; i < all.size(); ++i)
                for (size_t j = i + 1; j < all.size(); ++j)
                    if (keep[i] && keep[j] && all[i].at.DistanceTo(all[j].at) < 0.5 * (all[i].size + all[j].size) + s.gap - 1e-7)
                        keep[all[i].size < all[j].size ? i : j] = false;
        for (size_t i = 0; i < all.size(); ++i)
            if (keep[i]) out.push_back(all[i]);
        if (out.empty() && why) *why = w.empty() ? "Not even one piece of the smallest size fits." : w;
        return out;
    }
    std::unique_ptr<ON_Mesh> mesh;
    if (brep) {
        if (face >= 0 && face < brep->m_F.Count()) {
            std::unique_ptr<ON_Brep> one(brep->DuplicateFace(face, false));
            if (one) mesh = meshOfBrep(*one, s.tol);
        } else {
            mesh = meshOfBrep(*brep, s.tol);
        }
    } else {
        mesh = meshFor(target, s.tol);
    }
    if (!mesh || mesh->FaceCount() == 0) {
        if (why) *why = "Pack works on surfaces, polysurfaces, SubDs and meshes.";
        return out;
    }
    return packFront(*mesh, s, along, why);
}

// ---------------------------------------------------------------- Hold

const char* holdStyleName(HoldStyle h)
{
    switch (h) {
    case HoldStyle::Prongs: return "Prongs";
    case HoldStyle::Bezel: return "Bezel";
    case HoldStyle::Basket: return "Basket";
    case HoldStyle::Seat: return "Seat";
    }
    return "Prongs";
}
std::optional<HoldStyle> holdStyleNamed(const std::string& text)
{
    for (auto h : {HoldStyle::Prongs, HoldStyle::Bezel, HoldStyle::Basket, HoldStyle::Seat})
        if (startsWord(text, holdStyleName(h))) return h;
    return std::nullopt;
}

namespace {

ProngSettings gemProngs(const HoldSettings& s, double k)
{
    ProngSettings p;
    p.count = s.count, p.height = s.height / k, p.diameter = s.diameter / k, p.below = s.below < 0 ? 0 : s.below / k;
    p.shape = s.shape, p.shared = s.shared, p.angle = s.angle;
    return p;
}

// Whether the outline is near enough a rectangle for four prongs to go on its corners.
bool rectangular(const std::vector<ON_2dPoint>& o, double& halfX, double& halfY)
{
    double x0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y0 = ON_DBL_MAX, y1 = -ON_DBL_MAX;
    for (const auto& p : o) x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
    halfX = 0.5 * (x1 - x0), halfY = 0.5 * (y1 - y0);
    const double box = (x1 - x0) * (y1 - y0);
    return box > 0 && std::abs(polygonArea(o)) > 0.93 * box;
}

// Prongs round any piece (a gem's go through batch 18's prongLayout instead).
std::vector<std::unique_ptr<ON_Brep>> pieceProngs(const PieceShape& p, const HoldSettings& s)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    const double D = s.diameter;
    const int n = std::max(1, s.count);
    const double turn = s.angle * ON_PI / 180;
    std::vector<double> angles;
    double hx = 0, hy = 0;
    if (n == 4 && rectangular(p.outline, hx, hy)) {
        const double c = std::atan2(hy, hx);
        for (double v : {c, ON_PI - c, ON_PI + c, 2 * ON_PI - c}) angles.push_back(v + turn);
    } else {
        for (int i = 0; i < n; ++i) angles.push_back(ON_PI / n + 2 * ON_PI * i / n + turn);
    }
    const double below = s.below < 0 ? D : s.below;
    const double zb = p.bottom - below;
    const double zt = p.waistTop + (s.height > 0 ? s.height : (p.top - p.waistTop) + 0.5 * D);
    ProngSettings ps;
    ps.diameter = D, ps.shape = s.shape;
    for (double a : angles) {
        const double r = reach(p.outline, a);
        const double at = s.shape == ProngShape::V ? r : r + 0.25 * D;
        const ON_3dVector radial = std::cos(a) * p.frame.xaxis + std::sin(a) * p.frame.yaxis;
        Prong pr;
        pr.axis = p.frame.zaxis;
        pr.base = p.frame.origin + radial * at + pr.axis * zb;
        pr.length = zt - zb;
        pr.outward = radial;
        if (auto b = prongSolid(pr, ps, 1)) out.push_back(std::move(b));
    }
    return out;
}

}  // namespace

std::vector<std::unique_ptr<ON_Brep>> hold(const std::vector<PieceShape>& pieces, const HoldSettings& s, std::string* why)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    if (s.diameter <= 0 || s.wall <= 0) {
        if (why) *why = "The holder's diameter and wall must be above nothing.";
        return out;
    }
    std::vector<GemInfo> gems;
    for (const PieceShape& p : pieces)
        if (p.gem) gems.push_back(*p.gem);
    // Prongs (and a basket's prongs) on gems: batch 18's, shared between neighbours when asked.
    if (!gems.empty() && (s.style == HoldStyle::Prongs || s.style == HoldStyle::Basket)) {
        const double k = gems.front().scale > 0 ? gems.front().scale : 1;
        const ProngSettings ps = gemProngs(s, k);
        for (const Prong& p : prongLayout(gems, ps))
            if (auto b = prongSolid(p, ps, gems[size_t(p.gems.front())].scale)) out.push_back(std::move(b));
    }
    for (const PieceShape& p : pieces) {
        const double D = s.diameter;
        switch (s.style) {
        case HoldStyle::Prongs:
            if (!p.gem)
                for (auto& b : pieceProngs(p, s)) out.push_back(std::move(b));
            break;
        case HoldStyle::Basket: {
            if (!p.gem)
                for (auto& b : pieceProngs(p, s)) out.push_back(std::move(b));
            // The rail: a ring through the prongs, halfway down below the widest section.
            const double zr = 0.5 * (p.waistTop > 0 ? -p.waistTop : 0) + 0.5 * p.bottom;
            if (auto b = ringSolid(p.outline, {{0, zr - 0.5 * D}, {0.75 * D, zr - 0.5 * D}, {0.75 * D, zr + 0.5 * D}, {0, zr + 0.5 * D}}, p.frame, false))
                out.push_back(std::move(b));
            break;
        }
        case HoldStyle::Bezel: {
            if (p.gem) {
                const double k = p.gem->scale > 0 ? p.gem->scale : 1;
                BezelSettings bs;
                bs.height = s.height / k, bs.thickness = s.wall / k, bs.lip = s.lip / k;
                if (auto b = bezelSolid(*p.gem, bs)) out.push_back(std::move(b));
                break;
            }
            // A surround: up the piece's side from its bottom to its top, a ledge leaning in over the top by the lip.
            const double t = s.wall, ledge = std::max(0.5 * t, std::min(t, 2 * s.lip));
            const double zb = s.height > 0 ? p.top - s.height : p.bottom, zt = p.top;
            std::vector<std::pair<double, double>> prof{{0, zb}, {t, zb}, {t, zt + ledge}};
            if (s.lip > 0) prof.insert(prof.end(), {{-s.lip, zt + ledge}, {-s.lip, zt}});
            prof.push_back({0, zt});
            if (auto b = ringSolid(p.outline, prof, p.frame, false)) out.push_back(std::move(b));
            break;
        }
        case HoldStyle::Seat: {
            // A floor under the piece and a low rim round its foot.
            const double t = s.wall, fl = std::max(s.floor, 1e-9);
            if (auto b = outlinePrism(p.outline, t, p.frame, p.bottom - fl, p.bottom)) out.push_back(std::move(b));
            const double rim = p.bottom + 0.3 * (p.top - p.bottom);
            if (auto b = ringSolid(p.outline, {{0, p.bottom}, {t, p.bottom}, {t, rim}, {0, rim}}, p.frame, false)) out.push_back(std::move(b));
            break;
        }
        }
    }
    if (out.empty() && why) *why = "No holder could be made for those pieces.";
    return out;
}

// ---------------------------------------------------------------- CutFor

std::unique_ptr<ON_Brep> outlinePrism(const std::vector<ON_2dPoint>& outline, double grow, const ON_Plane& frame, double z0, double z1)
{
    if (z1 <= z0 || outline.size() < 3) return nullptr;
    // A round outline (a disc's, a rod's: its corners all as far out) is a true cylinder: a Boolean joins it cleanly.
    double lo = ON_DBL_MAX, hi = 0;
    double bx0 = ON_DBL_MAX, bx1 = -ON_DBL_MAX, by0 = ON_DBL_MAX, by1 = -ON_DBL_MAX;
    for (const auto& p : outline) bx0 = std::min(bx0, p.x), bx1 = std::max(bx1, p.x), by0 = std::min(by0, p.y), by1 = std::max(by1, p.y);
    const ON_2dVector mid(0.5 * (bx0 + bx1), 0.5 * (by0 + by1));
    for (const auto& p : outline) {
        const double r = (ON_2dVector(p) - mid).Length();
        lo = std::min(lo, r), hi = std::max(hi, r);
    }
    if (outline.size() >= 12 && hi > 0 && lo > 0.985 * hi) {
        ON_Plane base(frame.PointAt(mid.x, mid.y) + frame.zaxis * z0, frame.xaxis, frame.yaxis);
        const ON_Cylinder cyl(ON_Circle(base, hi + grow), z1 - z0);
        if (ON_Brep* b = ON_BrepCylinder(cyl, true, true)) {
            std::unique_ptr<ON_Brep> out(b);
            if (out->IsSolid() && out->SolidOrientation() < 0) out->Flip();
            return out;
        }
    }
    return ringSolid(simplified(outline), {{grow, z0}, {grow, z1}}, frame, true);
}

std::vector<std::unique_ptr<ON_Brep>> cutterFor(const PieceShape& p, const CutSettings& s)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    if (p.gem) {
        const double k = p.gem->scale > 0 ? p.gem->scale : 1;
        CutterSpec cs;
        cs.clearance = s.clearance / k, cs.above = s.above / k, cs.holeRatio = std::clamp(s.holeRatio, 0.05, 0.95), cs.throughDepth = s.through / k;
        if (auto b = gemCutter(*p.gem, cs)) out.push_back(std::move(b));
        return out;
    }
    const double c = s.clearance, top = p.top + s.above;
    if (s.holeRatio >= 0.999 && s.through > 0) {
        if (auto b = outlinePrism(p.outline, c, p.frame, p.bottom - s.through, top)) out.push_back(std::move(b));
        return out;
    }
    if (auto b = outlinePrism(p.outline, c, p.frame, p.bottom - c, top)) out.push_back(std::move(b));
    if (s.through > 0 && s.holeRatio > 0) {
        std::vector<ON_2dPoint> small;
        for (const auto& q : p.outline) small.emplace_back(q.x * s.holeRatio, q.y * s.holeRatio);
        // Overlapping the seat a little, so a Boolean takes the two as one.
        const double lap = 0.25 * (p.top - p.bottom);
        if (auto b = outlinePrism(small, c, p.frame, p.bottom - s.through, p.bottom + lap)) out.push_back(std::move(b));
    }
    return out;
}

// ---------------------------------------------------------------- ScaleKeep

ON_Xform axesScale(const ON_Plane& base, double fx, double fy, double fz)
{
    // p' = o + sum of f_k ((p - o) . a_k) a_k over the plane's axes.
    const ON_3dVector a[3] = {base.xaxis, base.yaxis, base.zaxis};
    const double f[3] = {fx, fy, fz};
    ON_Xform x(1);
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            double m = 0;
            for (int k = 0; k < 3; ++k) m += f[k] * a[k][r] * a[k][c];
            x.m_xform[r][c] = m;
        }
    const ON_3dPoint o = base.origin;
    for (int r = 0; r < 3; ++r) x.m_xform[r][3] = o[r] - (x.m_xform[r][0] * o.x + x.m_xform[r][1] * o.y + x.m_xform[r][2] * o.z);
    return x;
}

ON_3dPoint contactAnchor(const std::vector<ON_3dPoint>& kept, const std::vector<const ON_Geometry*>& others)
{
    if (kept.empty()) return ON_3dPoint::Origin;
    ON_BoundingBox box;
    for (const auto& p : kept) box.Set(p, box.IsValid());
    if (others.empty()) return box.Center();
    // Only the geometry near this part is measured to.
    const double size = box.Diagonal().Length();
    std::vector<const ON_Geometry*> near;
    for (const ON_Geometry* g : others) {
        if (!g) continue;
        ON_BoundingBox b = g->BoundingBox();
        if (!b.IsValid()) continue;
        if (b.MinimumDistanceTo(box) <= 0.5 * size + 1e-12) near.push_back(g);
    }
    if (near.empty()) near = others;
    std::vector<double> d(kept.size(), ON_DBL_MAX);
    double dmin = ON_DBL_MAX;
    for (size_t i = 0; i < kept.size(); ++i) {
        for (const ON_Geometry* g : near) d[i] = std::min(d[i], distanceTo(*g, kept[i]));
        dmin = std::min(dmin, d[i]);
    }
    const double band = dmin + 0.02 * size;
    ON_3dVector sum(0, 0, 0);
    int n = 0;
    for (size_t i = 0; i < kept.size(); ++i)
        if (d[i] <= band) sum += ON_3dVector(kept[i]), ++n;
    return n ? ON_3dPoint(sum / n) : box.Center();
}

std::vector<ON_Xform> scaleKeeping(const std::vector<std::vector<ON_3dPoint>>& points, const std::vector<std::vector<const ON_Geometry*>>& geometry,
                                   const std::vector<bool>& keep, const ON_Xform& scale)
{
    std::vector<ON_Xform> out(points.size(), scale);
    std::vector<const ON_Geometry*> others;
    for (size_t i = 0; i < geometry.size(); ++i)
        if (i >= keep.size() || !keep[i])
            for (const ON_Geometry* g : geometry[i]) others.push_back(g);
    for (size_t i = 0; i < points.size() && i < keep.size(); ++i) {
        if (!keep[i]) continue;
        std::vector<ON_3dPoint> mine;
        const size_t stride = std::max<size_t>(1, points[i].size() / 400);
        for (size_t k = 0; k < points[i].size(); k += stride) mine.push_back(points[i][k]);
        const ON_3dPoint a = contactAnchor(mine, others);
        out[i] = ON_Xform::TranslationTransformation(scale * a - a);
    }
    return out;
}

// ---------------------------------------------------------------- Balance

std::vector<ON_2dPoint> hull2d(std::vector<ON_2dPoint> pts)
{
    if (pts.empty()) return pts;
    // Points closer than a millionth of the spread are one (a mesh's seam repeats its points a hair apart).
    double x0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y0 = ON_DBL_MAX, y1 = -ON_DBL_MAX;
    for (const auto& p : pts) x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
    const double same = 1e-6 * std::max({x1 - x0, y1 - y0, 1e-12});
    std::sort(pts.begin(), pts.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    pts.erase(std::unique(pts.begin(), pts.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.DistanceTo(b) < 1e-12; }), pts.end());
    if (pts.size() < 3) return pts;
    std::vector<ON_2dPoint> h(2 * pts.size());
    size_t k = 0;
    auto cross = [](const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
    for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    for (size_t i = pts.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross(h[k - 2], h[k - 1], pts[i - 1]) <= 0) --k;
        h[k++] = pts[i - 1];
    }
    h.resize(k - 1);
    // Corners a hair from the one before them dropped.
    std::vector<ON_2dPoint> out;
    for (const auto& p : h)
        if (out.empty() || out.back().DistanceTo(p) >= same) out.push_back(p);
    while (out.size() > 3 && out.front().DistanceTo(out.back()) < same) out.pop_back();
    return out;
}

ON_3dPoint centreOfMass(const std::vector<MassPart>& parts, double* mass, double* volume, double modelToCm)
{
    ON_3dVector sum(0, 0, 0);
    double m = 0, v = 0;
    const double cm3 = modelToCm * modelToCm * modelToCm;
    for (const MassPart& p : parts) {
        const double w = p.volume * cm3 * p.density;
        sum += w * ON_3dVector(p.centroid), m += w, v += p.volume;
    }
    if (mass) *mass = m;
    if (volume) *volume = v;
    return m > 0 ? ON_3dPoint(sum / m) : ON_3dPoint::UnsetPoint;
}

BalanceResult standing(const std::vector<MassPart>& parts, const std::vector<ON_3dPoint>& points, const ON_Plane& ground, double contact,
                       double modelToCm)
{
    BalanceResult r;
    r.com = centreOfMass(parts, &r.mass, &r.volume, modelToCm);
    if (!r.com.IsValid() || points.empty()) return r;
    double zmin = ON_DBL_MAX;
    for (const auto& p : points) zmin = std::min(zmin, (p - ground.origin) * ground.zaxis);
    std::vector<ON_2dPoint> foot;
    for (const auto& p : points) {
        const ON_3dVector v = p - ground.origin;
        if (v * ground.zaxis - zmin <= contact) foot.emplace_back(v * ground.xaxis, v * ground.yaxis);
    }
    r.support = hull2d(foot);
    const ON_3dVector cv = r.com - ground.origin;
    const ON_2dPoint c(cv * ground.xaxis, cv * ground.yaxis);
    r.height = cv * ground.zaxis - zmin;
    const auto& h = r.support;
    if (h.size() >= 3) {
        bool inside = true;
        double d = ON_DBL_MAX;
        size_t nearest = 0;
        for (size_t i = 0; i < h.size(); ++i) {
            const ON_2dPoint a = h[i], b = h[(i + 1) % h.size()];
            const double cr = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
            if (cr < 0) inside = false;
            const ON_2dVector ab = b - a;
            const double L = ab * ab;
            const double t = L > 0 ? std::clamp(((c - a) * ab) / L, 0.0, 1.0) : 0;
            if (const double di = c.DistanceTo(a + t * ab); di < d) d = di, nearest = i;
        }
        r.margin = inside ? d : -d;
        // The support's width across the side the centre is nearest (the way it would tip): the farthest corner from it.
        const ON_2dPoint a = h[nearest], b = h[(nearest + 1) % h.size()];
        ON_2dVector e = b - a;
        double w = 0;
        if (e.Unitize())
            for (const auto& q : h) w = std::max(w, std::abs(e.x * (q.y - a.y) - e.y * (q.x - a.x)));
        r.width = w;
    } else {
        // A point or a line of support: it balances only exactly over it.
        double d = ON_DBL_MAX;
        for (size_t i = 0; i < h.size(); ++i) {
            const ON_2dPoint a = h[i], b = h[(i + 1) % h.size()];
            const ON_2dVector ab = b - a;
            const double L = ab * ab;
            const double t = L > 0 ? std::clamp(((c - a) * ab) / L, 0.0, 1.0) : 0;
            d = std::min(d, c.DistanceTo(a + t * ab));
        }
        r.margin = -d, r.width = 0;
    }
    r.stands = r.margin > 0;
    r.ratio = r.width > 0 ? r.margin / r.width : 0;
    r.tipAngle = std::atan2(r.margin, std::max(r.height, 1e-12)) * 180 / ON_PI;
    return r;
}

BalanceResult hanging(const std::vector<MassPart>& parts, const ON_3dPoint& hang, const ON_3dVector& down, double modelToCm)
{
    BalanceResult r;
    r.hanging = true, r.hang = hang;
    r.com = centreOfMass(parts, &r.mass, &r.volume, modelToCm);
    if (!r.com.IsValid()) return r;
    ON_3dVector v = r.com - hang, d = down;
    if (!d.Unitize()) d = -ON_3dVector::ZAxis;
    if (!v.Unitize()) {
        r.tilt = 0;
        return r;
    }
    r.tilt = std::acos(std::clamp(v * d, -1.0, 1.0)) * 180 / ON_PI;
    r.pose.Rotation(v, d, hang);
    r.height = (r.com - hang).Length();
    return r;
}

// ---------------------------------------------------------------- ScaleTo

const char* targetName(Target t)
{
    switch (t) {
    case Target::Weight: return "Weight";
    case Target::Volume: return "Volume";
    case Target::Area: return "Area";
    case Target::Footprint: return "Footprint";
    case Target::Length: return "Length";
    }
    return "Weight";
}
std::optional<Target> targetNamed(const std::string& text)
{
    for (auto t : {Target::Weight, Target::Volume, Target::Area, Target::Footprint, Target::Length})
        if (startsWord(text, targetName(t))) return t;
    if (startsWord(text, "Material")) return Target::Volume;
    return std::nullopt;
}

double factorFor(double now, double target, double power)
{
    if (!(now > 0) || !(target > 0) || !(power > 0)) return 0;
    return std::pow(target / now, 1 / power);
}

}  // namespace dn::scaletools
