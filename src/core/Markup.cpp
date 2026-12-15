// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Markup.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>

#include "core/CurveMath.h"
#include "core/File3dm.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

const double kNear = 6.0;  // pixels: a mark this close to a curve or edge is on it

bool shown(const Document& doc, const Object& o)
{
    if (o.hidden || !o.geometry || !canShow(*o.geometry)) return false;
    return o.layer < 0 || o.layer >= int(doc.layers().size()) || doc.layers()[size_t(o.layer)].visible;
}

// The face of `b` nearest `p`, with its (u, v).
int nearestFace(const ON_Brep& b, const ON_3dPoint& p, double& u, double& v)
{
    int best = -1;
    double bestD = 1e300;
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const ON_Surface* s = b.m_F[f].SurfaceOf();
        if (!s) continue;
        double fu = 0, fv = 0;
        const double d = nearestOnSurface(*s, p, fu, fv);
        if (d < bestD) bestD = d, best = f, u = fu, v = fv;
    }
    return best;
}

// Where on object `id` a world point lies: a curve's parameter, a face and its (u, v).
void placeOn(const Document& doc, ObjectId id, MarkupPoint& mp, int knownFace = -1)
{
    const Object* o = doc.find(id);
    if (!o || !mp.world.IsValid()) return;
    mp.object = id;
    if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
        mp.u = closestParameter(*c, mp.world);
    } else if (const auto* b = ON_Brep::Cast(o->geometry.get())) {
        if (knownFace >= 0 && knownFace < b->m_F.Count() && b->m_F[knownFace].SurfaceOf()) {
            // The hit is on the face's display mesh: moved onto the surface itself.
            mp.face = knownFace;
            const ON_Surface& srf = *b->m_F[knownFace].SurfaceOf();
            nearestOnSurface(srf, mp.world, mp.u, mp.v);
            mp.world = srf.PointAt(mp.u, mp.v);
        } else {
            mp.face = nearestFace(*b, mp.world, mp.u, mp.v);
        }
    }
}

std::string typeOf(const ON_Geometry& g)
{
    if (ON_Point::Cast(&g)) return "point";
    if (ON_PointCloud::Cast(&g)) return "point cloud";
    if (ON_Curve::Cast(&g)) return "curve";
    if (ON_Mesh::Cast(&g)) return "mesh";
    if (const auto* b = ON_Brep::Cast(&g)) return b->IsSolid() ? "solid" : b->m_F.Count() == 1 ? "surface" : "polysurface";
    return "other";
}

// The points an object is drawn with, to see which lie inside a closed mark.
std::vector<ON_3dPoint> drawnPoints(const ON_Geometry& g)
{
    if (const auto* m = ON_Mesh::Cast(&g)) {
        std::vector<ON_3dPoint> pts;
        const int step = std::max(1, m->VertexCount() / 2000);
        for (int i = 0; i < m->VertexCount(); i += step) pts.push_back(ON_3dPoint(m->Vertex(i)));
        return pts;
    }
    std::vector<ON_3dPoint> pts;
    for (const auto& line : wireframe(g)) pts.insert(pts.end(), line.begin(), line.end());
    return pts;
}

bool segmentsCross(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d)
{
    const auto side = [](const ON_2dPoint& p, const ON_2dPoint& q, const ON_2dPoint& r) {
        return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x);
    };
    const double d1 = side(a, b, c), d2 = side(a, b, d), d3 = side(c, d, a), d4 = side(c, d, b);
    return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0));
}

bool insidePolygon(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p);

// Whether points go (nearly) all the way round their middle: no gap of more than 60 degrees seen from it. A ring drawn
// in a few strokes, or one whose ends do not meet, still counts.
bool goesRound(const std::vector<ON_2dPoint>& pts)
{
    if (pts.size() < 8) return false;
    ON_2dPoint c(0, 0);
    for (const auto& p : pts) c += p;
    c = c / double(pts.size());
    std::vector<double> a;
    double radius = 0;
    for (const auto& p : pts) {
        radius += p.DistanceTo(c);
        a.push_back(std::atan2(p.y - c.y, p.x - c.x));
    }
    if (radius / pts.size() < 6) return false;
    std::sort(a.begin(), a.end());
    double gap = a.front() + 2 * ON_PI - a.back();
    for (size_t i = 1; i < a.size(); ++i) gap = std::max(gap, a[i] - a[i - 1]);
    return gap < ON_PI / 3;
}

// The points in order round their middle (to make one outline of a ring drawn in pieces).
std::vector<ON_2dPoint> roundOrder(std::vector<ON_2dPoint> pts)
{
    ON_2dPoint c(0, 0);
    for (const auto& p : pts) c += p;
    c = c / double(std::max<size_t>(1, pts.size()));
    std::stable_sort(pts.begin(), pts.end(), [&](const ON_2dPoint& a, const ON_2dPoint& b) {
        return std::atan2(a.y - c.y, a.x - c.x) < std::atan2(b.y - c.y, b.x - c.x);
    });
    if (!pts.empty()) pts.push_back(pts.front());
    return pts;
}

double toSegment(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const ON_2dVector ab = b - a;
    const double len2 = ab * ab;
    const double t = len2 > 0 ? std::clamp(((p - a) * ab) / len2, 0.0, 1.0) : 0.0;
    return p.DistanceTo(a + t * ab);
}

// How far a pixel is from a mark as drawn (0 inside a closed one).
double toMark(const ON_2dPoint& p, const MarkupMark& m)
{
    const auto& pts = m.stroke.points;
    if (m.stroke.kind == MarkupStroke::Kind::Text) {
        if (pts.size() < 3) return pts.empty() ? 1e300 : p.DistanceTo(pts[0]);
        const double dx = std::max({pts[1].x - p.x, 0.0, p.x - pts[2].x}), dy = std::max({pts[1].y - p.y, 0.0, p.y - pts[2].y});
        return std::hypot(dx, dy);
    }
    if (m.resolved.closed && pts.size() >= 3 && insidePolygon(pts, p)) return 0;
    double best = pts.size() == 1 ? p.DistanceTo(pts[0]) : 1e300;
    for (size_t i = 1; i < pts.size(); ++i) best = std::min(best, toSegment(p, pts[i - 1], pts[i]));
    return best;
}

double polyLength(const std::vector<ON_2dPoint>& pts)
{
    double len = 0;
    for (size_t i = 1; i < pts.size(); ++i) len += pts[i].DistanceTo(pts[i - 1]);
    return len;
}

// The points every `step` pixels along a stroke.
std::vector<ON_2dPoint> evenly(const std::vector<ON_2dPoint>& pts, double step)
{
    std::vector<ON_2dPoint> out;
    if (pts.empty()) return out;
    out.push_back(pts[0]);
    double carry = 0;
    for (size_t i = 1; i < pts.size(); ++i) {
        const double seg = pts[i].DistanceTo(pts[i - 1]);
        double at = step - carry;
        while (at <= seg) {
            out.push_back(pts[i - 1] + (at / seg) * (pts[i] - pts[i - 1]));
            at += step;
        }
        carry = seg - (at - step);
    }
    if (out.back().DistanceTo(pts.back()) > 1e-9) out.push_back(pts.back());
    return out;
}

// A mark drawn as an arrow with the pen: a short extra stroke by one end of the main one (the head), or a sharp hook back
// near the end of a single stroke. Gives the path from tail to tip.
bool asDrawnArrow(const std::vector<std::vector<ON_2dPoint>>& parts, std::vector<ON_2dPoint>& path)
{
    if (parts.empty()) return false;
    size_t main = 0;
    for (size_t i = 1; i < parts.size(); ++i)
        if (polyLength(parts[i]) > polyLength(parts[main])) main = i;
    const double mainLen = polyLength(parts[main]);
    if (mainLen < 30) return false;
    if (parts.size() >= 2) {
        // The head: another, short stroke whose points come close to one end.
        for (size_t i = 0; i < parts.size(); ++i) {
            if (i == main || polyLength(parts[i]) > 0.45 * mainLen) continue;
            double toStart = 1e300, toEnd = 1e300;
            for (const auto& q : parts[i]) {
                toStart = std::min(toStart, q.DistanceTo(parts[main].front()));
                toEnd = std::min(toEnd, q.DistanceTo(parts[main].back()));
            }
            if (std::min(toStart, toEnd) > 30) continue;
            path = parts[main];
            if (toStart < toEnd) std::reverse(path.begin(), path.end());
            return true;
        }
        return false;
    }
    // One stroke: going on to the tip, then turning sharply back along one side of the head.
    const auto e = evenly(parts[0], 4.0);
    if (e.size() < 12) return false;
    const size_t from = e.size() * 3 / 4;
    for (size_t i = std::max<size_t>(from, 2); i + 2 < e.size(); ++i) {
        const ON_2dVector a = e[i] - e[i - 2], b = e[i + 2] - e[i];
        if (a.Length() < 1e-9 || b.Length() < 1e-9) continue;
        if ((a * b) / (a.Length() * b.Length()) < std::cos(120.0 * ON_PI / 180)) {
            path.assign(e.begin(), e.begin() + std::ptrdiff_t(i + 1));
            return true;
        }
    }
    return false;
}

struct ObjectAxis {
    ON_Line line;
    char name = 0;
};

// An object's own three axes: through the middle of its extent in its frame, as long as it is that way.
std::vector<ObjectAxis> objectAxes(const Object& o)
{
    std::vector<ObjectAxis> out;
    const ON_Plane& f = o.frame;
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    for (const ON_3dPoint& p : drawnPoints(*o.geometry)) {
        const ON_3dVector d = p - f.origin;
        const double c[3] = {d * f.xaxis, d * f.yaxis, d * f.zaxis};
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], c[k]), hi[k] = std::max(hi[k], c[k]);
    }
    if (lo[0] > hi[0]) return out;
    const ON_3dVector ax[3] = {f.xaxis, f.yaxis, f.zaxis};
    ON_3dPoint centre = f.origin;
    for (int k = 0; k < 3; ++k) centre += 0.5 * (lo[k] + hi[k]) * ax[k];
    for (int k = 0; k < 3; ++k) {
        if (hi[k] - lo[k] <= 1e-9) continue;
        const double half = 0.5 * (hi[k] - lo[k]);
        out.push_back({ON_Line(centre - half * ax[k], centre + half * ax[k]), char('x' + k)});
    }
    return out;
}

// The model point under a pixel: on the object if it is there, otherwise at the depth of `centre` (seen from the view).
ON_3dPoint atDepth(const Document& doc, const MarkupView& view, const ON_2dPoint& px, const ON_3dPoint& centre)
{
    const MarkupPoint mp = markupPointAt(doc, view, px);
    if (mp.object) return mp.world;
    if (!view.ray) return mp.world;
    const ON_Line ray = view.ray(px);
    ON_3dVector d = ray.Direction();
    d.Unitize();
    const double t = ((centre - ray.from) * d);
    return ray.from + t * d;
}

// How far points turn about an axis (degrees, right-hand rule about its direction).
double turnAbout(const std::vector<ON_3dPoint>& pts, const ON_Line& axis)
{
    ON_3dVector d = axis.Direction();
    if (!d.Unitize() || pts.size() < 2) return 0;
    double total = 0;
    ON_3dVector prev = ON_3dVector::UnsetVector;
    for (const auto& p : pts) {
        ON_3dVector v = p - axis.from;
        v -= (v * d) * d;
        if (v.Length() < 1e-9) continue;
        if (prev.IsValid()) total += std::atan2(ON_CrossProduct(prev, v) * d, prev * v);
        prev = v;
    }
    return total * 180 / ON_PI;
}

bool insidePolygon(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const ON_2dPoint &a = poly[i], &b = poly[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

MarkupTarget targetFor(const Document& doc, const MarkupView& view, ObjectId id, const ON_2dPoint& middle)
{
    MarkupTarget t;
    t.id = id;
    const Object* o = doc.find(id);
    if (!o) return t;
    t.type = typeOf(*o->geometry);
    if (o->layer >= 0 && o->layer < int(doc.layers().size())) t.layer = doc.layers()[size_t(o->layer)].name;
    // Its point nearest the middle of the mark: under it if the mark's middle is on it, otherwise its drawn point
    // nearest there on screen.
    MarkupPoint at = markupPointAt(doc, view, middle);
    if (at.object != id) {
        at = MarkupPoint{};
        at.screen = middle;
        at.world = nearestDisplayPoint(*o->geometry, view.project, middle);
        placeOn(doc, id, at);
    }
    t.nearest = at;
    t.face = at.face;
    return t;
}

std::string num(double v)
{
    if (v == ON_UNSET_VALUE || !std::isfinite(v)) return "null";
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.9g", v);
    return buf;
}

std::string quoted(const std::string& s)
{
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') out += '\\', out += char(c);
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\u%04x", c);
            out += buf;
        } else {
            out += char(c);
        }
    }
    return out + "\"";
}

std::string point3(const ON_3dPoint& p)
{
    if (!p.IsValid()) return "null";
    return "[" + num(p.x) + ", " + num(p.y) + ", " + num(p.z) + "]";
}

std::string pointJson(const MarkupPoint& p)
{
    std::string s = "{\"screen\": [" + num(p.screen.x) + ", " + num(p.screen.y) + "], \"world\": " + point3(p.world);
    s += ", \"object\": " + std::to_string(p.object);
    if (p.face >= 0) s += ", \"face\": " + std::to_string(p.face) + ", \"uv\": [" + num(p.u) + ", " + num(p.v) + "]";
    else if (p.object && p.u != ON_UNSET_VALUE) s += ", \"t\": " + num(p.u);
    return s + "}";
}

const char* kindName(MarkupStroke::Kind k)
{
    return k == MarkupStroke::Kind::Pen ? "pen" : k == MarkupStroke::Kind::Arrow ? "arrow" : "text";
}

std::string worldText(const ON_3dPoint& p)
{
    if (!p.IsValid()) return "?";
    char buf[96];
    std::snprintf(buf, sizeof buf, "(%.4g, %.4g, %.4g)", p.x, p.y, p.z);
    return buf;
}

// A face hit (found on the display mesh) moved to where the view's line through the pixel meets the surface.
void exactOnFace(const ON_Brep& b, MarkupPoint& mp, const MarkupView& view, const ON_2dPoint& at)
{
    if (!view.ray || mp.face < 0 || mp.face >= b.m_F.Count() || mp.u == ON_UNSET_VALUE) return;
    const ON_Surface& srf = *b.m_F[mp.face].SurfaceOf();
    double u = mp.u, v = mp.v;
    if (!surfaceOnLine(srf, view.ray(at), u, v)) return;
    const ON_3dPoint p = srf.PointAt(u, v);
    if (p.DistanceTo(mp.world) < 0.05 * (1 + b.BoundingBox().Diagonal().Length())) mp.u = u, mp.v = v, mp.world = p;
}

}  // namespace

MarkupPoint markupPointAt(const Document& doc, const MarkupView& view, const ON_2dPoint& at)
{
    MarkupPoint mp;
    mp.screen = at;
    // A curve or edge right under the mark (in a shaded view, not one hidden behind a face).
    const ObjectId id = view.shaded && view.distance ? pickShaded(doc, view.project, view.distance, at, kNear)
                                                     : pickNearest(doc, view.project, at, kNear);
    if (id) {
        const Object* o = doc.find(id);
        if (const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr) {
            if (view.distance) {
                const SubRef f = pickBrepFace(doc, view.project, view.distance, at, kNear);
                if (f.id == id && f.at.IsValid()) {
                    mp.world = f.at;
                    placeOn(doc, id, mp, f.index);
                    exactOnFace(*b, mp, view, at);
                    return mp;
                }
            }
            mp.world = nearestDisplayPoint(*b, view.project, at);
        } else if (o) {
            mp.world = nearestDisplayPoint(*o->geometry, view.project, at);
        }
        placeOn(doc, id, mp);
        return mp;
    }
    // A face under it.
    if (view.distance) {
        const SubRef f = pickBrepFace(doc, view.project, view.distance, at, kNear);
        if (f && f.at.IsValid()) {
            mp.world = f.at;
            placeOn(doc, f.id, mp, f.index);
            if (const auto* b = ON_Brep::Cast(doc.find(f.id)->geometry.get())) exactOnFace(*b, mp, view, at);
            return mp;
        }
    }
    // Nothing: the construction plane.
    if (view.ray) {
        const ON_Line ray = view.ray(at);
        double t = 0;
        if (ON_Intersect(ray, view.cplane, &t)) mp.world = ray.PointAt(t);
    }
    return mp;
}

MarkupResolved resolveMarkup(const Document& doc, const MarkupView& view, const MarkupStroke& stroke)
{
    MarkupResolved r;
    const auto& pts = stroke.points;
    if (pts.empty()) return r;
    if (stroke.kind == MarkupStroke::Kind::Arrow) {
        const ON_2dPoint tip = pts.back();
        r.path.push_back(markupPointAt(doc, view, pts.front()));
        r.path.push_back(markupPointAt(doc, view, tip));
        if (r.path.back().object) r.targets.push_back(targetFor(doc, view, r.path.back().object, tip));
        return r;
    }
    if (stroke.kind == MarkupStroke::Kind::Text) {
        // Under the middle of the words if their box is known, otherwise their start.
        const ON_2dPoint at = pts.size() >= 3 ? 0.5 * (pts[1] + pts[2]) : pts.front();
        r.path.push_back(markupPointAt(doc, view, at));
        ObjectId id = r.path.back().object;
        if (!id) id = pickNearest(doc, view.project, at, 30.0);  // a note written just beside something
        if (id) r.targets.push_back(targetFor(doc, view, id, at));
        return r;
    }
    // A pen mark.
    const size_t n = std::min<size_t>(40, pts.size());
    for (size_t i = 0; i < n; ++i) {
        const size_t k = n == 1 ? 0 : i * (pts.size() - 1) / (n - 1);
        r.path.push_back(markupPointAt(doc, view, pts[k]));
    }
    double length = 0;
    ON_BoundingBox box;
    for (size_t i = 0; i < pts.size(); ++i) {
        if (i) length += pts[i].DistanceTo(pts[i - 1]);
        box.Set(ON_3dPoint(pts[i].x, pts[i].y, 0), true);
    }
    const double gap = pts.front().DistanceTo(pts.back());
    r.closed = !stroke.shape.empty() || (pts.size() >= 6 && gap <= std::max(20.0, 0.25 * box.Diagonal().Length()) && length > 3 * gap) ||
               goesRound(pts);
    ON_2dPoint middle(0, 0);
    if (r.closed) {
        for (const auto& p : pts) middle += p;
        middle = middle / double(pts.size());
        // What it goes round: the share of each object's drawn points inside it, and what lies under its middle.
        std::vector<MarkupTarget> found;
        const MarkupPoint centre = markupPointAt(doc, view, middle);
        double px0 = ON_DBL_MAX, py0 = ON_DBL_MAX, px1 = -ON_DBL_MAX, py1 = -ON_DBL_MAX;
        for (const auto& p : pts) px0 = std::min(px0, p.x), py0 = std::min(py0, p.y), px1 = std::max(px1, p.x), py1 = std::max(py1, p.y);
        for (const Object& o : doc.objects()) {
            if (!shown(doc, o)) continue;
            if (o.id != centre.object) {
                // 2026-12-15: an object whose box, seen from here, lies wholly off the mark's has no point inside it.
                const ON_BoundingBox bb = o.geometry->BoundingBox();
                double x0 = ON_DBL_MAX, y0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y1 = -ON_DBL_MAX;
                bool known = bb.IsValid();
                for (int i = 0; i < 8 && known; ++i) {
                    const ON_2dPoint q = view.project(bb.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1));
                    known = std::isfinite(q.x) && std::isfinite(q.y);
                    x0 = std::min(x0, q.x), y0 = std::min(y0, q.y), x1 = std::max(x1, q.x), y1 = std::max(y1, q.y);
                }
                if (known && (x1 < px0 || x0 > px1 || y1 < py0 || y0 > py1)) continue;
            }
            int in = 0, all = 0;
            for (const ON_3dPoint& p : drawnPoints(*o.geometry)) {
                const ON_2dPoint s = view.project(p);
                if (!std::isfinite(s.x) || !std::isfinite(s.y)) continue;
                ++all;
                if (insidePolygon(pts, s)) ++in;
            }
            if (in == 0 && o.id != centre.object) continue;
            MarkupTarget t = targetFor(doc, view, o.id, middle);
            t.inside = all ? double(in) / all : 0;
            if (o.id == centre.object) t.inside = std::max(t.inside, 1e-9);  // under its middle: counts even with no line inside
            found.push_back(std::move(t));
        }
        // First what lies under the middle, then by how much of it is inside.
        std::stable_sort(found.begin(), found.end(), [&](const MarkupTarget& a, const MarkupTarget& b) {
            if ((a.id == centre.object) != (b.id == centre.object)) return a.id == centre.object;
            return a.inside > b.inside;
        });
        r.targets = std::move(found);
        return r;
    }
    // An open mark (a line along something, a sketch): what it runs on, most first, then what it crosses.
    std::map<ObjectId, int> count;
    for (const auto& p : r.path)
        if (p.object) ++count[p.object];
    for (const Object& o : doc.objects()) {
        if (!shown(doc, o) || count.count(o.id)) continue;
        bool crosses = false;
        for (const auto& line : wireframe(*o.geometry)) {
            for (size_t i = 1; i < line.size() && !crosses; ++i) {
                const ON_2dPoint a = view.project(line[i - 1]), b = view.project(line[i]);
                if (!std::isfinite(a.x) || !std::isfinite(b.x)) continue;
                for (size_t k = 1; k < pts.size() && !crosses; ++k) crosses = segmentsCross(a, b, pts[k - 1], pts[k]);
            }
            if (crosses) break;
        }
        if (crosses) count[o.id] = 0;
    }
    std::vector<std::pair<int, ObjectId>> order;
    for (const auto& [id, c] : count) order.push_back({c, id});
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    middle = pts[pts.size() / 2];
    for (const auto& [c, id] : order) r.targets.push_back(targetFor(doc, view, id, middle));
    return r;
}

std::vector<MarkupMark> resolveMarks(const Document& doc, const MarkupRecord& r)
{
    const WireframeMemo memo;  // each object's wireframe worked out once for all the picks below
    // Strokes that share a number are one mark; a stroke without one is a mark of its own.
    std::vector<MarkupMark> marks;
    int next = 1;
    for (const auto& st : r.strokes) next = std::max(next, st.number + 1);
    for (const auto& st : r.strokes) {
        MarkupMark* m = nullptr;
        if (st.number > 0)
            for (auto& o : marks)
                if (o.number == st.number) m = &o;
        if (!m) {
            marks.push_back({});
            m = &marks.back();
            m->number = st.number > 0 ? st.number : next++;
            m->stroke = st;
            m->stroke.points.clear();
        }
        m->stroke.points.insert(m->stroke.points.end(), st.points.begin(), st.points.end());
        m->parts.push_back(st.points);
        ++m->strokes;
    }
    std::sort(marks.begin(), marks.end(), [](const MarkupMark& a, const MarkupMark& b) { return a.number < b.number; });
    auto onView = [&](const MarkupMark& m) { return m.stroke.view >= 0 && m.stroke.view < int(r.views.size()); };
    for (auto& m : marks) {
        // A ring drawn in pieces: one outline round its middle.
        if (m.strokes > 1 && m.stroke.kind == MarkupStroke::Kind::Pen && goesRound(m.stroke.points)) {
            m.stroke.points = roundOrder(m.stroke.points);
            if (m.stroke.shape.empty()) m.stroke.shape = "ring";
        }
        if (onView(m)) m.resolved = resolveMarkup(doc, r.views[size_t(m.stroke.view)], m.stroke);
        m.meant = m.resolved.targets;
    }
    // Pen marks drawn as arrows; straight lines along an object's own axis.
    for (auto& m : marks) {
        if (m.stroke.kind != MarkupStroke::Kind::Pen || m.resolved.closed || !onView(m)) continue;
        const MarkupView& view = r.views[size_t(m.stroke.view)];
        if (asDrawnArrow(m.parts, m.arrowPath)) {
            m.drawnArrow = true;
            continue;
        }
        if (m.parts.size() != 1 || m.meant.empty()) continue;
        const auto& pts = m.parts[0];
        const ON_2dPoint a = pts.front(), b = pts.back();
        const double chord = a.DistanceTo(b);
        if (chord < 30) continue;
        double off = 0;
        for (const auto& p : pts) off = std::max(off, toSegment(p, a, b));
        if (off > 0.12 * chord) continue;  // not straight
        // The axis of what it lies on whose picture runs the same way and lies under it.
        double best = std::max(25.0, 0.15 * chord);
        for (const auto& t : m.meant) {
            const Object* o = doc.find(t.id);
            if (!o) continue;
            for (const auto& ax : objectAxes(*o)) {
                const ON_2dPoint pa = view.project(ax.line.from), pb = view.project(ax.line.to);
                if (!std::isfinite(pa.x) || !std::isfinite(pb.x) || pa.DistanceTo(pb) < 10) continue;
                const ON_2dVector u = pb - pa, w = b - a;
                const double cosA = std::abs(u * w) / (u.Length() * w.Length());
                if (cosA < std::cos(12.0 * ON_PI / 180)) continue;
                // How far the stroke is from the axis's picture (the infinite line).
                ON_2dVector n(-u.y, u.x);
                n.Unitize();
                double mean = 0;
                for (const auto& p : pts) mean += std::abs((p - pa) * n);
                mean /= double(pts.size());
                if (mean <= best) best = mean, m.axisOf = t.id, m.axisName = ax.name, m.axis = ax.line;
            }
        }
    }
    // Arrows that bend round: what they turn about and which way.
    for (auto& m : marks) {
        const bool tool = m.stroke.kind == MarkupStroke::Kind::Arrow;
        if ((!tool && !m.drawnArrow) || !onView(m)) continue;
        const MarkupView& view = r.views[size_t(m.stroke.view)];
        const std::vector<ON_2dPoint> path = tool ? m.stroke.points : m.arrowPath;
        if (path.size() < 3) continue;
        // The thing it is about: its own, else the nearest marked axis's, else what lies nearest its middle.
        std::vector<std::pair<ON_Line, std::pair<ObjectId, std::pair<char, int>>>> axes;  // axis, (object, (name, mark))
        for (const auto& o : marks)
            if (o.axisOf && o.stroke.view == m.stroke.view) axes.push_back({o.axis, {o.axisOf, {o.axisName, o.number}}});
        ObjectId around = !m.meant.empty() ? m.meant.front().id : 0;
        if (!around) around = pickNearest(doc, view.project, path[path.size() / 2], 80.0);
        if (axes.empty() && around)
            if (const Object* o = doc.find(around))
                for (const auto& ax : objectAxes(*o)) axes.push_back({ax.line, {around, {ax.name, 0}}});
        if (axes.empty()) continue;
        const ON_3dPoint centre = axes.front().first.PointAt(0.5);
        std::vector<ON_3dPoint> pts3;
        for (const auto& p : evenly(path, std::max(4.0, polyLength(path) / 40))) pts3.push_back(atDepth(doc, view, p, centre));
        double bestTurn = 0;
        for (const auto& [line, who] : axes) {
            const double turn = turnAbout(pts3, line);
            if (std::abs(turn) > std::abs(bestTurn)) {
                bestTurn = turn;
                m.turnAxis = line, m.turnOf = who.first, m.turnAxisName = who.second.first, m.turnAxisMark = who.second.second;
            }
        }
        if (std::abs(bestTurn) < 20) m.turnOf = 0;  // hardly turns: a plain arrow
        else m.turnDegrees = bestTurn;
        if (m.meant.empty() && m.turnOf)
            if (const Object* o = doc.find(m.turnOf)) {
                MarkupTarget t;
                t.id = m.turnOf;
                t.type = typeOf(*o->geometry);
                if (o->layer >= 0 && o->layer < int(doc.layers().size())) t.layer = doc.layers()[size_t(o->layer)].name;
                m.meant.push_back(t);
            }
    }
    // Arrows: what their tips touch (a closed mark they point into or at, first).
    auto nearestMark = [&](const MarkupMark& from, const ON_2dPoint& p, double within, bool (*wanted)(const MarkupMark&)) {
        int best = 0;
        double bestD = within;
        for (const auto& o : marks) {
            if (&o == &from || o.stroke.view != from.stroke.view || !wanted(o)) continue;
            double d = toMark(p, o);
            if (o.resolved.closed) d *= 0.5;  // pointing at a ring is meant more often than at a line beside it
            if (d <= bestD) bestD = d, best = o.number;
        }
        return best;
    };
    auto byNumber = [&](int n) -> MarkupMark* {
        for (auto& o : marks)
            if (o.number == n) return &o;
        return nullptr;
    };
    for (auto& m : marks) {
        const auto& path = m.drawnArrow ? m.arrowPath : m.stroke.points;
        if ((m.stroke.kind != MarkupStroke::Kind::Arrow && !m.drawnArrow) || path.size() < 2) continue;
        m.pointsAt = nearestMark(m, path.back(), 30, [](const MarkupMark& o) { return o.stroke.kind == MarkupStroke::Kind::Pen && !o.drawnArrow; });
        if (m.meant.empty() && m.pointsAt) m.meant = byNumber(m.pointsAt)->meant;
    }
    // Texts: the arrow whose tail they are beside, otherwise the mark they are beside.
    for (auto& m : marks) {
        if (m.stroke.kind != MarkupStroke::Kind::Text || m.stroke.points.empty()) continue;
        double bestD = 70;
        for (const auto& o : marks) {
            const auto& path = o.drawnArrow ? o.arrowPath : o.stroke.points;
            if ((o.stroke.kind == MarkupStroke::Kind::Arrow || o.drawnArrow) && o.stroke.view == m.stroke.view && !path.empty())
                if (const double d = toMark(path.front(), m); d <= bestD) bestD = d, m.about = o.number;
        }
        if (!m.about) {
            const ON_2dPoint at = m.stroke.points.size() >= 3 ? 0.5 * (m.stroke.points[1] + m.stroke.points[2]) : m.stroke.points[0];
            m.about = nearestMark(m, at, 60, [](const MarkupMark& o) { return o.stroke.kind != MarkupStroke::Kind::Text; });
        }
        // Words written over the thing itself stay with it; words off to the side go with what they are beside.
        const bool onSomething = !m.resolved.path.empty() && m.resolved.path[0].object != 0;
        if (m.about && !onSomething && !byNumber(m.about)->meant.empty()) m.meant = byNumber(m.about)->meant;
    }
    return marks;
}

std::string markupJson(const Document& doc, const MarkupRecord& r, const std::vector<MarkupMark>* resolved)
{
    std::string s = "{\n";
    s += "  \"note\": " + quoted(r.note) + ",\n";
    s += "  \"created\": " + quoted(r.created) + ",\n";
    s += "  \"version\": " + quoted(r.version) + ",\n";
    s += "  \"model\": " + quoted(r.modelPath) + ",\n";
    s += "  \"tolerance\": " + num(doc.absoluteTolerance()) + ",\n";
    s += "  \"units\": " + std::to_string(int(doc.units())) + ",\n";
    s += "  \"running\": " + quoted(r.running) + ",\n";
    s += "  \"views\": [\n";
    for (size_t i = 0; i < r.views.size(); ++i) {
        const auto& v = r.views[i];
        s += "    {\"name\": " + quoted(v.name) + ", \"rect\": [" + std::to_string(v.x) + ", " + std::to_string(v.y) + ", " +
             std::to_string(v.width) + ", " + std::to_string(v.height) + "], \"shaded\": " + (v.shaded ? "true" : "false");
        s += ", \"cplane\": {\"origin\": " + point3(v.cplane.origin) + ", \"x\": " + point3(ON_3dPoint(v.cplane.xaxis)) +
             ", \"y\": " + point3(ON_3dPoint(v.cplane.yaxis)) + "}";
        s += ", \"camera\": {";
        for (size_t k = 0; k < v.camera.size(); ++k) s += (k ? ", " : "") + quoted(v.camera[k].first) + ": " + v.camera[k].second;
        s += "}}" + std::string(i + 1 < r.views.size() ? "," : "") + "\n";
    }
    s += "  ],\n";
    s += "  \"selected\": [";
    const auto sel = doc.selected();
    for (size_t i = 0; i < sel.size(); ++i) s += (i ? ", " : "") + std::to_string(sel[i]);
    s += "],\n  \"selectedPoints\": {";
    bool first = true;
    for (const auto& [id, idx] : doc.selectedPoints()) {
        s += std::string(first ? "" : ", ") + quoted(std::to_string(id)) + ": [";
        for (size_t i = 0; i < idx.size(); ++i) s += (i ? ", " : "") + std::to_string(idx[i]);
        s += "]";
        first = false;
    }
    s += "},\n  \"marks\": [\n";
    const std::vector<MarkupMark> marks = resolved ? *resolved : resolveMarks(doc, r);
    auto targetsJson = [](const std::vector<MarkupTarget>& ts) {
        std::string out = "[";
        for (size_t k = 0; k < ts.size(); ++k) {
            const auto& t = ts[k];
            out += std::string(k ? ",\n                 " : "") + "{\"id\": " + std::to_string(t.id) + ", \"type\": " + quoted(t.type) +
                   ", \"layer\": " + quoted(t.layer) + ", \"face\": " + std::to_string(t.face) + ", \"inside\": " + num(t.inside) +
                   ", \"nearest\": " + pointJson(t.nearest) + "}";
        }
        return out + "]";
    };
    for (size_t i = 0; i < marks.size(); ++i) {
        const auto& m = marks[i];
        const auto& st = m.stroke;
        const bool onView = st.view >= 0 && st.view < int(r.views.size());
        const auto& res = m.resolved;
        s += "    {\"number\": " + std::to_string(m.number) + ", \"kind\": \"" + std::string(kindName(st.kind)) + "\", \"shape\": " +
             quoted(st.shape) + ", \"strokes\": " + std::to_string(m.strokes) + ", \"color\": " + quoted(st.color) +
             ", \"view\": " + quoted(onView ? r.views[size_t(st.view)].name : "") + ", \"closed\": " + (res.closed ? "true" : "false");
        if (!st.text.empty()) s += ", \"text\": " + quoted(st.text);
        if (m.drawnArrow) s += ", \"drawnArrow\": true";
        if (m.axisOf)
            s += ", \"axis\": {\"object\": " + std::to_string(m.axisOf) + ", \"name\": \"" + std::string(1, m.axisName) + "\", \"from\": " +
                 point3(m.axis.from) + ", \"to\": " + point3(m.axis.to) + "}";
        if (m.turnOf)
            s += ", \"turn\": {\"object\": " + std::to_string(m.turnOf) + ", \"axisMark\": " + std::to_string(m.turnAxisMark) +
                 ", \"name\": \"" + std::string(1, m.turnAxisName) + "\", \"from\": " + point3(m.turnAxis.from) + ", \"to\": " +
                 point3(m.turnAxis.to) + ", \"degrees\": " + num(m.turnDegrees) + "}";
        if (m.pointsAt) s += ", \"pointsAt\": " + std::to_string(m.pointsAt);
        if (m.about) s += ", \"about\": " + std::to_string(m.about);
        s += ",\n     \"meant\": " + targetsJson(m.meant);
        s += ",\n     \"targets\": " + targetsJson(res.targets);
        s += ",\n     \"path\": [";
        for (size_t k = 0; k < res.path.size(); ++k) s += std::string(k ? ",\n              " : "") + pointJson(res.path[k]);
        s += "]}" + std::string(i + 1 < marks.size() ? "," : "") + "\n";
    }
    s += "  ],\n  \"log\": [\n";
    for (size_t i = 0; i < r.log.size(); ++i) s += "    " + quoted(r.log[i]) + (i + 1 < r.log.size() ? ",\n" : "\n");
    s += "  ]\n}\n";
    return s;
}

std::string markupText(const Document& doc, const MarkupRecord& r, const std::vector<MarkupMark>* resolved)
{
    std::string s = "# 问题标注 " + r.created + "\n\n";
    s += "**说明：** " + (r.note.empty() ? std::string("（没写）") : r.note) + "\n\n";
    s += "- 版本：" + r.version + "\n";
    if (!r.modelPath.empty()) s += "- 打开的文件：" + r.modelPath + "\n";
    if (!r.running.empty()) s += "- 正在运行：" + r.running + "\n";
    s += "- 物体 " + std::to_string(doc.objects().size()) + " 个，选中 " + std::to_string(doc.selected().size()) + " 个\n\n";
    s += "## 标注\n\n";
    const std::vector<MarkupMark> marks = resolved ? *resolved : resolveMarks(doc, r);
    if (marks.empty()) s += "（没有画）\n";
    auto targetText = [](const MarkupTarget& t) {
        std::string out = "#" + std::to_string(t.id) + " " + t.type;
        if (!t.layer.empty()) out += "（图层 " + t.layer + "）";
        if (t.face >= 0) out += " 面 " + std::to_string(t.face);
        return out + " 在 " + worldText(t.nearest.world);
    };
    auto kindText = [](const MarkupMark& m) -> std::string {
        if (m.drawnArrow) return m.turnOf ? "弯箭头（手画）" : "箭头（手画）";
        if (m.stroke.kind == MarkupStroke::Kind::Arrow) return m.turnOf ? "弯箭头" : "箭头";
        if (m.stroke.kind == MarkupStroke::Kind::Text) return "文字";
        if (m.stroke.shape == "rect") return "框";
        return m.resolved.closed ? "圈" : "线";
    };
    for (const auto& m : marks) {
        const auto& st = m.stroke;
        const bool onView = st.view >= 0 && st.view < int(r.views.size());
        s += std::to_string(m.number) + ". " + kindText(m);
        s += onView ? "（" + r.views[size_t(st.view)].name : "（不在视口里";
        if (m.strokes > 1) s += "，" + std::to_string(m.strokes) + " 笔";
        s += "）";
        if (!st.text.empty()) s += "“" + st.text + "”";
        if (m.axisOf)
            s += " → 沿 #" + std::to_string(m.axisOf) + " 的中轴（它自己的 " + std::string(1, m.axisName) + " 方向）" +
                 worldText(m.axis.from) + " 到 " + worldText(m.axis.to);
        if (m.turnOf) {
            char deg[32];
            std::snprintf(deg, sizeof deg, "%.0f°", std::abs(m.turnDegrees));
            s += " → 绕 " + (m.turnAxisMark ? std::to_string(m.turnAxisMark) + " 那根轴" : "#" + std::to_string(m.turnOf) + " 的中轴") + "（" +
                 std::string(1, m.turnAxisName) + " 方向，" + worldText(m.turnAxis.from) + " 到 " + worldText(m.turnAxis.to) + "）转，从 " +
                 std::string(1, m.turnAxisName) + " 正向那头看" + (m.turnDegrees > 0 ? "逆时针" : "顺时针") + "，画了约 " + deg;
        }
        if (m.pointsAt) s += " → 指着 " + std::to_string(m.pointsAt);
        if (m.about) s += " → 说的是 " + std::to_string(m.about);
        if (m.meant.empty()) {
            s += "：没有对着物体";
            if (!m.resolved.path.empty() && !m.pointsAt && !m.about) s += "，构造平面上 " + worldText(m.resolved.path.back().world);
        } else {
            s += "：";
            for (size_t k = 0; k < m.meant.size() && k < 5; ++k) s += std::string(k ? "；" : "") + targetText(m.meant[k]);
            if (m.meant.size() > 5) s += " 等 " + std::to_string(m.meant.size()) + " 个";
        }
        s += "\n";
    }
    // Put together: each thing marked, with every mark about it.
    std::vector<std::pair<std::string, std::string>> together;  // (thing, marks)
    for (const auto& m : marks) {
        if (m.meant.empty()) continue;
        const auto& t = m.meant.front();
        // A line along an axis, or an arrow turning about one, is about the whole object, not the face it was drawn on.
        const bool whole = m.axisOf || m.turnOf;
        std::string thing = "#" + std::to_string(t.id) + " " + t.type + (t.face >= 0 && !whole ? " 面 " + std::to_string(t.face) : "");
        std::string what = std::to_string(m.number) + " " + kindText(m) + (m.stroke.text.empty() ? "" : "“" + m.stroke.text + "”");
        auto it = std::find_if(together.begin(), together.end(), [&](const auto& e) { return e.first == thing; });
        if (it == together.end()) together.push_back({thing, what});
        else it->second += "，" + what;
    }
    if (!together.empty()) {
        s += "\n## 合起来\n\n";
        for (const auto& [thing, what] : together) s += "- " + thing + "：" + what + "\n";
    }
    s += "\n## 最近的命令\n\n```text\n";
    for (const auto& line : r.log) s += line + "\n";
    s += "```\n";
    return s;
}

std::string writeMarkup(const Document& doc, const MarkupRecord& r, const std::string& dirUtf8, bool withModel)
{
    namespace fs = std::filesystem;
    const auto u8 = [](const std::string& t) { return fs::path(std::u8string(t.begin(), t.end())); };
    const fs::path dir = u8(dirUtf8);
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) return "Cannot make the folder " + dirUtf8 + ": " + ec.message();
    std::string error;
    const std::u8string model = (dir / u8("模型.3dm")).u8string();
    if (withModel && !write3dm(doc, std::string(model.begin(), model.end()), &error)) return "The model could not be saved: " + error;
    // Worked out once for both (each took half of a large model's half-minute save).
    const std::vector<MarkupMark> marks = resolveMarks(doc, r);
    for (const auto& [name, text] : {std::pair{"说明.json", markupJson(doc, r, &marks)}, std::pair{"说明.md", markupText(doc, r, &marks)}}) {
        std::ofstream f(dir / u8(name), std::ios::binary);
        f << text;
        if (!f) return std::string("Could not write ") + name;
    }
    return {};
}

}  // namespace dn
