// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62D (docs/commands/batch62_live_modeling.md, "62D 场"): fields (core/Fields.h).
#include "core/Fields.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/Modifiers.h"
#include "core/nodes/MeasureFields.h"

namespace dn {

namespace {

namespace ms = dn::nodes::measure;

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool fail(std::string* why, const std::string& msg)
{
    if (why) *why = msg;
    return false;
}

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}

std::string pointText(const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); }

std::optional<double> parseNumber(const std::string& t)
{
    try {
        size_t used = 0;
        const double v = std::stod(trim(t), &used);
        if (used != trim(t).size() || !std::isfinite(v)) return std::nullopt;
        return v;
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<ON_3dPoint> parseTriple(const std::string& t)
{
    std::string s = trim(t);
    if (!s.empty() && s.front() == '[') s.erase(s.begin());
    if (!s.empty() && s.back() == ']') s.pop_back();
    std::vector<double> v;
    std::stringstream ss(s);
    std::string part;
    while (std::getline(ss, part, ',')) {
        const auto n = parseNumber(part);
        if (!n) return std::nullopt;
        v.push_back(*n);
    }
    if (v.size() == 2) v.push_back(0);
    if (v.size() != 3) return std::nullopt;
    return ON_3dPoint(v[0], v[1], v[2]);
}

std::optional<bool> parseBool(const std::string& t)
{
    const std::string l = lower(trim(t));
    if (l == "yes" || l == "true" || l == "on" || l == "1") return true;
    if (l == "no" || l == "false" || l == "off" || l == "0") return false;
    return std::nullopt;
}

double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// Straight from 1 within r - w to 0 at r (w: the falloff, at least a hair).
double ramp(double d, double r, double w)
{
    w = std::clamp(w, 0.0, std::max(r, 0.0));
    if (d <= r - w) return 1;
    if (d >= r) return 0;
    return w > 0 ? (r - d) / w : 0;
}

// ---- noise: our own gradient noise (a lattice of directions picked by a hash, a quintic fade between them)

double fade(double t) { return t * t * t * (t * (t * 6 - 15) + 10); }

std::uint32_t hash4(int x, int y, int z, int seed)
{
    std::uint32_t h = std::uint32_t(x) * 0x8da6b343u ^ std::uint32_t(y) * 0xd8163841u ^ std::uint32_t(z) * 0xcb1ab31fu ^ std::uint32_t(seed) * 0x9e3779b9u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h;
}

double corner(int x, int y, int z, int seed, double fx, double fy, double fz)
{
    static const double g[12][3] = {{1, 1, 0}, {-1, 1, 0}, {1, -1, 0}, {-1, -1, 0}, {1, 0, 1}, {-1, 0, 1},
                                    {1, 0, -1}, {-1, 0, -1}, {0, 1, 1}, {0, -1, 1}, {0, 1, -1}, {0, -1, -1}};
    const double* v = g[hash4(x, y, z, seed) % 12];
    return v[0] * fx + v[1] * fy + v[2] * fz;
}

// About -1 .. 1; exactly 0 on the lattice's points.
double gradientNoise(double x, double y, double z, int seed)
{
    const double fx0 = std::floor(x), fy0 = std::floor(y), fz0 = std::floor(z);
    const int x0 = int(fx0), y0 = int(fy0), z0 = int(fz0);
    const double fx = x - fx0, fy = y - fy0, fz = z - fz0;
    const double u = fade(fx), v = fade(fy), w = fade(fz);
    auto lerp = [](double a, double b, double t) { return a + (b - a) * t; };
    const double c000 = corner(x0, y0, z0, seed, fx, fy, fz), c100 = corner(x0 + 1, y0, z0, seed, fx - 1, fy, fz);
    const double c010 = corner(x0, y0 + 1, z0, seed, fx, fy - 1, fz), c110 = corner(x0 + 1, y0 + 1, z0, seed, fx - 1, fy - 1, fz);
    const double c001 = corner(x0, y0, z0 + 1, seed, fx, fy, fz - 1), c101 = corner(x0 + 1, y0, z0 + 1, seed, fx - 1, fy, fz - 1);
    const double c011 = corner(x0, y0 + 1, z0 + 1, seed, fx, fy - 1, fz - 1), c111 = corner(x0 + 1, y0 + 1, z0 + 1, seed, fx - 1, fy - 1, fz - 1);
    return lerp(lerp(lerp(c000, c100, u), lerp(c010, c110, u), v), lerp(lerp(c001, c101, u), lerp(c011, c111, u), v), w);
}

ON_3dVector unitOr(ON_3dVector v, const ON_3dVector& fallback)
{
    return v.Unitize() ? v : fallback;
}

// The frame with z along `axis` (x kept as near the old x as it can).
ON_Plane frameWithAxis(const ON_Plane& f, ON_3dVector axis)
{
    if (!axis.Unitize()) return f;
    ON_3dVector x = f.xaxis - (f.xaxis * axis) * axis;
    if (!x.Unitize()) x.PerpendicularTo(axis), x.Unitize();
    ON_Plane p(f.origin, x, ON_CrossProduct(axis, x));
    return p.IsValid() ? p : f;
}

bool solidLike(const ON_Geometry* g)
{
    return ON_Mesh::Cast(g) || ON_Brep::Cast(g) || ON_SubD::Cast(g) || ON_Extrusion::Cast(g) || ON_Surface::Cast(g);
}

// Object: the distance to the target as card 44C's distanceTo measures it (the triangles' closest point, a curve's closest
// point, the nearest of points), negative inside a closed target.
double objectDistance(const FieldLayer& l, const ON_3dPoint& p)
{
    const ON_Geometry* g = l.target.get();
    if (!g) return ON_DBL_MAX;
    if (solidLike(g)) {
        if (!l.tree) l.tree = std::make_shared<const ms::RayTree>(ms::trianglesOf(nodes::attr::GeomPtr(l.target)));
        const ms::RayTree& t = *l.tree;
        if (t.empty()) return ON_DBL_MAX;
        double d = t.closest(p);
        if (t.closed() && t.inside(p)) d = -d;
        return d;
    }
    if (const auto* c = ON_Curve::Cast(g)) return c->PointAt(closestParameter(*c, p)).DistanceTo(p);
    double best = ON_DBL_MAX;
    if (const auto* pc = ON_PointCloud::Cast(g))
        for (int i = 0; i < pc->m_P.Count(); ++i) best = std::min(best, pc->m_P[i].DistanceTo(p));
    if (const auto* pt = ON_Point::Cast(g)) best = pt->point.DistanceTo(p);
    return best;
}

}  // namespace

// ---- names ----------------------------------------------------------------------------------------------------------------

const char* fieldKindName(FieldKind k)
{
    switch (k) {
    case FieldKind::Sphere: return "Sphere";
    case FieldKind::Box: return "Box";
    case FieldKind::Linear: return "Linear";
    case FieldKind::Radial: return "Radial";
    case FieldKind::Curve: return "Curve";
    case FieldKind::Object: return "Object";
    case FieldKind::Noise: return "Noise";
    case FieldKind::Image: return "Image";
    }
    return "Sphere";
}

const char* fieldBlendName(FieldBlend b)
{
    switch (b) {
    case FieldBlend::Add: return "Add";
    case FieldBlend::Multiply: return "Multiply";
    case FieldBlend::Max: return "Max";
    case FieldBlend::Min: return "Min";
    case FieldBlend::Subtract: return "Subtract";
    case FieldBlend::Invert: return "Invert";
    }
    return "Max";
}

std::optional<FieldKind> fieldKindNamed(const std::string& name)
{
    const std::string n = lower(trim(name));
    for (int i = 0; i <= int(FieldKind::Image); ++i)
        if (n == lower(fieldKindName(FieldKind(i)))) return FieldKind(i);
    if (n == "ramp" || n == "gradient") return FieldKind::Linear;
    if (n == "distance" || n == "distancetoobject") return FieldKind::Object;
    if (n == "distancetocurve") return FieldKind::Curve;
    if (n == "picture" || n == "texture") return FieldKind::Image;
    return std::nullopt;
}

std::optional<FieldBlend> fieldBlendNamed(const std::string& name)
{
    const std::string n = lower(trim(name));
    for (int i = 0; i <= int(FieldBlend::Invert); ++i)
        if (n == lower(fieldBlendName(FieldBlend(i)))) return FieldBlend(i);
    if (n == "maximum") return FieldBlend::Max;
    if (n == "minimum") return FieldBlend::Min;
    if (n == "mul" || n == "times") return FieldBlend::Multiply;
    return std::nullopt;
}

bool FieldLayer::operator==(const FieldLayer& o) const
{
    return id == o.id && kind == o.kind && blend == o.blend && enabled == o.enabled && strength == o.strength && smooth == o.smooth && remap == o.remap &&
           clampMin == o.clampMin && clampMax == o.clampMax && frame.origin == o.frame.origin && frame.xaxis == o.frame.xaxis &&
           frame.yaxis == o.frame.yaxis && frame.zaxis == o.frame.zaxis && radius == o.radius && falloff == o.falloff && size == o.size &&
           start == o.start && end == o.end && angleMode == o.angleMode && angle == o.angle && curve == o.curve && target == o.target &&
           targetUuid == o.targetUuid && scale == o.scale && seed == o.seed && octaves == o.octaves && image == o.image &&
           imageName == o.imageName && width == o.width && height == o.height;
}

// ---- values -----------------------------------------------------------------------------------------------------------------

double layerRaw(const FieldLayer& l, const ON_3dPoint& p)
{
    const ON_Plane& f = l.frame;
    switch (l.kind) {
    case FieldKind::Sphere: return ramp(p.DistanceTo(f.origin), l.radius, l.falloff);
    case FieldKind::Box: {
        const ON_3dVector d = p - f.origin;
        const double lx = std::abs(d * f.xaxis), ly = std::abs(d * f.yaxis), lz = std::abs(d * f.zaxis);
        const double hx = std::abs(l.size.x) / 2, hy = std::abs(l.size.y) / 2, hz = std::abs(l.size.z) / 2;
        const double w = std::clamp(l.falloff, 0.0, std::min({hx, hy, hz}));
        if (w <= 0) return lx <= hx && ly <= hy && lz <= hz ? 1 : 0;
        const double e = std::max({lx - (hx - w), ly - (hy - w), lz - (hz - w), 0.0});
        return clamp01(1 - e / w);
    }
    case FieldKind::Linear: {
        const ON_3dVector ab = l.end - l.start;
        const double len2 = ab * ab;
        if (!(len2 > 0)) return 0;
        return clamp01(((p - l.start) * ab) / len2);
    }
    case FieldKind::Radial: {
        const ON_3dVector d = p - f.origin;
        if (!l.angleMode) {
            const ON_3dVector across = d - (d * f.zaxis) * f.zaxis;
            return ramp(across.Length(), l.radius, l.falloff);
        }
        const double x = d * f.xaxis, y = d * f.yaxis;
        if (std::abs(x) < 1e-300 && std::abs(y) < 1e-300) return 0;
        double a = std::atan2(y, x) * 180.0 / ON_PI;
        if (a < 0) a += 360;
        if (!(std::abs(l.angle) > 1e-9)) return 0;
        return clamp01(a / std::abs(l.angle));
    }
    case FieldKind::Curve: {
        if (!l.curve) return 0;
        const double d = l.curve->PointAt(closestParameter(*l.curve, p)).DistanceTo(p);
        return ramp(d, l.radius, l.falloff);
    }
    case FieldKind::Object: {
        const double d = objectDistance(l, p);
        if (d == ON_DBL_MAX) return 0;
        return ramp(d, l.radius, l.falloff);
    }
    case FieldKind::Noise: {
        const double s = l.scale > 1e-12 ? l.scale : 1;
        const ON_3dVector d = p - f.origin;
        double x = (d * f.xaxis) / s, y = (d * f.yaxis) / s, z = (d * f.zaxis) / s;
        double sum = 0, amp = 1, total = 0;
        const int oct = std::clamp(l.octaves, 1, 8);
        for (int k = 0; k < oct; ++k) {
            sum += amp * gradientNoise(x, y, z, l.seed + 1013 * k);
            total += amp;
            amp *= 0.5;
            x *= 2, y *= 2, z *= 2;
        }
        return clamp01(0.5 + 0.5 * sum / total);
    }
    case FieldKind::Image: {
        if (!l.image || !(l.width > 0) || !(l.height > 0)) return 0;
        const ON_3dVector d = p - f.origin;
        const double u = (d * f.xaxis) / l.width, v = (d * f.yaxis) / l.height;
        if (u < 0 || u > 1 || v < 0 || v > 1) return 0;
        return clamp01(l.image->sample(u, v));
    }
    }
    return 0;
}

double layerValue(const FieldLayer& l, const ON_3dPoint& p)
{
    double v = layerRaw(l, p);
    if (l.smooth) v = v * v * (3 - 2 * v);
    if (l.remap.size() == 1) v = l.remap.front().y;
    else if (l.remap.size() > 1) {
        const auto& r = l.remap;  // sorted by x when set
        if (v <= r.front().x) v = r.front().y;
        else if (v >= r.back().x) v = r.back().y;
        else
            for (size_t i = 1; i < r.size(); ++i)
                if (v <= r[i].x) {
                    const double span = r[i].x - r[i - 1].x;
                    v = span > 0 ? r[i - 1].y + (r[i].y - r[i - 1].y) * (v - r[i - 1].x) / span : r[i].y;
                    break;
                }
    }
    const double lo = std::min(l.clampMin, l.clampMax), hi = std::max(l.clampMin, l.clampMax);
    return std::clamp(v, lo, hi);
}

double blendValues(FieldBlend b, double acc, double v)
{
    switch (b) {
    case FieldBlend::Add: return clamp01(acc + v);
    case FieldBlend::Multiply: return clamp01(acc * v);
    case FieldBlend::Max: return clamp01(std::max(acc, v));
    case FieldBlend::Min: return clamp01(std::min(acc, v));
    case FieldBlend::Subtract: return clamp01(acc - v);
    case FieldBlend::Invert: return clamp01(acc + v - 2 * acc * v);
    }
    return clamp01(v);
}

double fieldValue(const FieldDef& f, const ON_3dPoint& p)
{
    double acc = 0;
    for (const FieldLayer& l : f.layers) {
        if (!l.enabled) continue;
        const double v = layerValue(l, p);
        const double s = clamp01(l.strength);
        acc = clamp01(acc + (blendValues(l.blend, acc, v) - acc) * s);
    }
    return clamp01(acc);
}

std::vector<double> fieldValues(const FieldDef& f, const std::vector<ON_3dPoint>& pts)
{
    std::vector<double> out(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) out[i] = fieldValue(f, pts[i]);
    return out;
}

FieldLayer defaultFieldLayer(FieldKind k, const ON_BoundingBox& box0)
{
    ON_BoundingBox box = box0;
    if (!box.IsValid()) box = ON_BoundingBox(ON_3dPoint(-5, -5, -5), ON_3dPoint(5, 5, 5));
    const ON_3dVector d = box.Diagonal();
    const double big = std::max({d.x, d.y, d.z, 1e-6});
    const ON_3dPoint c = box.Center();
    FieldLayer l;
    l.kind = k;
    l.frame = ON_Plane(c, ON_3dVector::XAxis, ON_3dVector::YAxis);
    l.radius = 0.5 * big;
    l.falloff = l.radius;
    l.smooth = k == FieldKind::Sphere || k == FieldKind::Box || k == FieldKind::Radial || k == FieldKind::Curve || k == FieldKind::Object;
    switch (k) {
    case FieldKind::Sphere: break;
    case FieldKind::Box:
        l.size = ON_3dVector(std::max(d.x, 1e-3), std::max(d.y, 1e-3), std::max(d.z, 1e-3));
        l.falloff = 0.25 * std::min({l.size.x, l.size.y, l.size.z});
        break;
    case FieldKind::Linear: {
        // Along the longest side, from its low end (0) to its high end (1): "gets bigger from left to right".
        const int axis = d.x >= d.y && d.x >= d.z ? 0 : d.y >= d.z ? 1 : 2;
        l.start = c, l.end = c;
        l.start[axis] = box.m_min[axis];
        l.end[axis] = box.m_max[axis];
        if (l.start.DistanceTo(l.end) < 1e-9) l.end[axis] += 10;
        break;
    }
    case FieldKind::Radial: l.frame = ON_Plane(ON_3dPoint(c.x, c.y, box.m_min.z), ON_3dVector::XAxis, ON_3dVector::YAxis); break;
    case FieldKind::Curve:
    case FieldKind::Object: l.radius = 0.25 * big, l.falloff = l.radius; break;
    case FieldKind::Noise: l.scale = 0.25 * big; break;
    case FieldKind::Image:
        l.frame = ON_Plane(box.m_min, ON_3dVector::XAxis, ON_3dVector::YAxis);
        l.width = std::max(d.x, 1e-3), l.height = std::max(d.y, 1e-3);
        break;
    }
    return l;
}

ON_BoundingBox fieldExtent(const FieldDef& f)
{
    ON_BoundingBox all;
    for (const FieldLayer& l : f.layers) {
        ON_BoundingBox b;
        const ON_Plane& fr = l.frame;
        auto add = [&](const ON_3dPoint& p) { b.Set(p, b.IsValid() ? true : false); };
        const double r = l.radius;
        switch (l.kind) {
        case FieldKind::Sphere: b = ON_BoundingBox(fr.origin - ON_3dVector(r, r, r), fr.origin + ON_3dVector(r, r, r)); break;
        case FieldKind::Box:
            for (int i = 0; i < 8; ++i)
                add(fr.origin + fr.xaxis * (l.size.x / 2 * ((i & 1) ? 1 : -1)) + fr.yaxis * (l.size.y / 2 * ((i & 2) ? 1 : -1)) +
                    fr.zaxis * (l.size.z / 2 * ((i & 4) ? 1 : -1)));
            break;
        case FieldKind::Linear: {
            const double pad = 0.3 * l.start.DistanceTo(l.end);
            b = ON_BoundingBox(l.start, l.start);
            b.Set(l.end, true);
            b.m_min -= ON_3dVector(pad, pad, pad), b.m_max += ON_3dVector(pad, pad, pad);
            break;
        }
        case FieldKind::Radial: {
            const double rr = std::max(r, 1e-6);
            for (int i = 0; i < 8; ++i)
                add(fr.origin + fr.xaxis * (rr * ((i & 1) ? 1 : -1)) + fr.yaxis * (rr * ((i & 2) ? 1 : -1)) + fr.zaxis * (0.5 * rr * ((i & 4) ? 1 : 0)));
            break;
        }
        case FieldKind::Curve:
            if (l.curve) {
                b = l.curve->BoundingBox();
                b.m_min -= ON_3dVector(r, r, r), b.m_max += ON_3dVector(r, r, r);
            }
            break;
        case FieldKind::Object:
            if (l.target) {
                b = l.target->BoundingBox();
                b.m_min -= ON_3dVector(r, r, r), b.m_max += ON_3dVector(r, r, r);
            }
            break;
        case FieldKind::Noise: {
            const double s = 2 * l.scale;
            b = ON_BoundingBox(fr.origin - ON_3dVector(s, s, s), fr.origin + ON_3dVector(s, s, s));
            break;
        }
        case FieldKind::Image:
            add(fr.origin);
            add(fr.origin + fr.xaxis * l.width);
            add(fr.origin + fr.yaxis * l.height);
            add(fr.origin + fr.xaxis * l.width + fr.yaxis * l.height);
            break;
        }
        if (b.IsValid()) all.Union(b);
    }
    return all;
}

namespace {

double uniformScale(const ON_Xform& xf) { return xf.IsSimilarity() ? std::cbrt(std::abs(xf.Determinant())) : 1.0; }

ON_Plane planeBy(const ON_Plane& p, const ON_Xform& xf)
{
    ON_Plane q = p;
    if (!q.Transform(xf)) return p;
    // Kept square (a non-uniform scale bends the axes).
    ON_3dVector x = unitOr(q.xaxis, p.xaxis), y0 = unitOr(q.yaxis, p.yaxis);
    ON_3dVector z = ON_CrossProduct(x, y0);
    if (!z.Unitize()) return q;
    ON_3dVector y = ON_CrossProduct(z, x);
    y.Unitize();
    ON_Plane out(q.origin, x, y);
    return out.IsValid() ? out : q;
}

}  // namespace

FieldDef transformedField(const FieldDef& f0, const ON_Xform& xf)
{
    FieldDef f = f0;
    const double s = uniformScale(xf);
    for (FieldLayer& l : f.layers) {
        l.frame = planeBy(l.frame, xf);
        l.start = xf * l.start, l.end = xf * l.end;
        l.radius *= s, l.falloff *= s, l.scale *= s, l.width *= s, l.height *= s;
        l.size = l.size * s;
        if (l.curve) {
            std::unique_ptr<ON_Curve> c(l.curve->DuplicateCurve());
            if (c && c->Transform(xf)) l.curve = std::shared_ptr<const ON_Curve>(std::move(c));
        }
        if (l.target) {
            std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(l.target->Duplicate()));
            if (g && g->Transform(xf)) l.target = std::shared_ptr<const ON_Geometry>(std::move(g));
            l.tree.reset();
        }
    }
    return f;
}

// ---- values set by name -------------------------------------------------------------------------------------------------------

std::vector<std::string> fieldParamNames(FieldKind k)
{
    std::vector<std::string> n = {"Blend", "Strength", "On", "Smooth", "Remap", "ClampMin", "ClampMax"};
    auto add = [&](std::initializer_list<const char*> l) { n.insert(n.end(), l.begin(), l.end()); };
    switch (k) {
    case FieldKind::Sphere: add({"Center", "Radius", "Falloff"}); break;
    case FieldKind::Box: add({"Center", "Size", "Falloff"}); break;
    case FieldKind::Linear: add({"Start", "End"}); break;
    case FieldKind::Radial: add({"Center", "Axis", "Mode", "Angle", "Radius", "Falloff"}); break;
    case FieldKind::Curve: add({"Curve", "Radius", "Falloff"}); break;
    case FieldKind::Object: add({"Target", "Radius", "Falloff"}); break;
    case FieldKind::Noise: add({"Center", "Scale", "Seed", "Octaves"}); break;
    case FieldKind::Image: add({"Origin", "Width", "Height", "Image"}); break;
    }
    return n;
}

bool setFieldParam(FieldLayer& l, const std::string& rawName, const std::string& value, const Document* doc, std::string& why,
                   const std::function<std::optional<GrayImage>(const std::string&)>& readImage)
{
    const std::string name = lower(trim(rawName));
    auto number = [&](double& out) {
        auto v = parseNumber(value);
        if (!v) return fail(&why, rawName + " takes a number, not \"" + value + "\"");
        out = *v;
        return true;
    };
    auto positive = [&](double& out) {
        double v = 0;
        if (!number(v)) return false;
        if (!(v > 0)) return fail(&why, rawName + " must be above zero");
        out = v;
        return true;
    };
    auto point = [&](ON_3dPoint& out) {
        auto v = parseTriple(value);
        if (!v) return fail(&why, rawName + " takes a point x,y,z, not \"" + value + "\"");
        out = *v;
        return true;
    };
    auto objectGeometry = [&](std::shared_ptr<const ON_Geometry>& g, ON_UUID& uuid) {
        std::string t = trim(value);
        if (!t.empty() && t.front() == '#') t.erase(t.begin());
        const auto id = parseNumber(t);
        if (!doc || !id) return fail(&why, rawName + " takes an object as #id");
        const Object* o = doc->find(ObjectId(*id));
        if (!o || !o->geometry) return fail(&why, "no object " + t);
        if (isField(*o->geometry)) return fail(&why, "object " + t + " is a field itself");
        g = o->geometry;
        uuid = o->uuid;
        return true;
    };
    if (name == "blend") {
        auto b = fieldBlendNamed(value);
        if (!b) return fail(&why, "Blend is Add, Multiply, Max, Min, Subtract or Invert, not \"" + value + "\"");
        l.blend = *b;
        return true;
    }
    if (name == "strength" || name == "opacity") {
        double v = 0;
        if (!number(v)) return false;
        l.strength = clamp01(v);
        return true;
    }
    if (name == "on" || name == "enabled") {
        auto b = parseBool(value.empty() ? "Yes" : value);
        if (!b) return fail(&why, "On takes Yes or No");
        l.enabled = *b;
        return true;
    }
    if (name == "smooth") {
        auto b = parseBool(value.empty() ? "Yes" : value);
        if (!b) return fail(&why, "Smooth takes Yes or No");
        l.smooth = *b;
        return true;
    }
    if (name == "remap") {
        const std::string t = lower(trim(value));
        if (t.empty() || t == "none" || t == "no") {
            l.remap.clear();
            return true;
        }
        std::vector<ON_2dPoint> pts;
        std::stringstream ss(value);
        std::string part;
        while (std::getline(ss, part, ';')) {
            if (trim(part).empty()) continue;
            auto p = parseTriple(part);
            if (!p) return fail(&why, "Remap takes points x,y;x,y;... (x the value in, y the value out, both 0..1), or None");
            pts.emplace_back(clamp01(p->x), clamp01(p->y));
        }
        std::stable_sort(pts.begin(), pts.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x; });
        l.remap = pts;
        return true;
    }
    if (name == "clampmin" || name == "clampmax") {
        double v = 0;
        if (!number(v)) return false;
        (name == "clampmin" ? l.clampMin : l.clampMax) = clamp01(v);
        return true;
    }
    if (name == "clamp") {  // "lo,hi"
        auto p = parseTriple(value);
        if (!p) return fail(&why, "Clamp takes lo,hi");
        l.clampMin = clamp01(p->x), l.clampMax = clamp01(p->y);
        return true;
    }
    if (name == "center" || name == "centre" || name == "origin") {
        ON_3dPoint p;
        if (!point(p)) return false;
        l.frame.origin = p;
        l.frame.UpdateEquation();
        return true;
    }
    if (name == "radius") return positive(l.radius);
    if (name == "falloff") {
        double v = 0;
        if (!number(v)) return false;
        if (v < 0) return fail(&why, "Falloff must not be below zero");
        l.falloff = v;
        return true;
    }
    if (name == "size") {
        ON_3dPoint p;
        if (auto one = parseNumber(value)) p = ON_3dPoint(*one, *one, *one);
        else if (!point(p)) return false;
        if (!(p.x > 0 && p.y > 0 && p.z > 0)) return fail(&why, "Size takes three lengths above zero (x,y,z) or one");
        l.size = ON_3dVector(p);
        return true;
    }
    if (name == "start") return point(l.start);
    if (name == "end") return point(l.end);
    if (name == "axis" || name == "direction") {
        ON_3dPoint p;
        if (!point(p)) return false;
        ON_3dVector a(p);
        if (!a.Unitize()) return fail(&why, "Axis must not be zero");
        l.frame = frameWithAxis(l.frame, a);
        return true;
    }
    if (name == "mode") {
        const std::string t = lower(trim(value));
        if (t == "angle") l.angleMode = true;
        else if (t == "distance") l.angleMode = false;
        else return fail(&why, "Mode is Angle or Distance");
        return true;
    }
    if (name == "angle") {
        double v = 0;
        if (!number(v)) return false;
        if (!(std::abs(v) > 1e-9)) return fail(&why, "Angle must not be zero");
        l.angle = v;
        return true;
    }
    if (name == "curve") {
        std::shared_ptr<const ON_Geometry> g;
        ON_UUID u = ON_nil_uuid;
        if (!objectGeometry(g, u)) return false;
        const auto* c = ON_Curve::Cast(g.get());
        if (!c) return fail(&why, "Curve takes a curve object");
        l.curve = std::shared_ptr<const ON_Curve>(c->DuplicateCurve());
        l.targetUuid = u;
        return true;
    }
    if (name == "target" || name == "object") {
        std::shared_ptr<const ON_Geometry> g;
        ON_UUID u = ON_nil_uuid;
        if (!objectGeometry(g, u)) return false;
        l.target = std::shared_ptr<const ON_Geometry>(ON_Geometry::Cast(g->Duplicate()));
        l.targetUuid = u;
        l.tree.reset();
        return true;
    }
    if (name == "scale") return positive(l.scale);
    if (name == "seed") {
        double v = 0;
        if (!number(v)) return false;
        l.seed = int(std::lround(v));
        return true;
    }
    if (name == "octaves") {
        double v = 0;
        if (!number(v)) return false;
        l.octaves = std::clamp(int(std::lround(v)), 1, 8);
        return true;
    }
    if (name == "width") return positive(l.width);
    if (name == "height") return positive(l.height);
    if (name == "image" || name == "picture") {
        if (!readImage) return fail(&why, "pictures cannot be read here");
        std::string path = trim(value);
        if (path.size() >= 2 && (path.front() == '"' || path.front() == '\'')) path = path.substr(1, path.size() - 2);
        auto img = readImage(path);
        if (!img || img->width <= 0 || img->height <= 0 || img->values.size() < size_t(img->width) * size_t(img->height))
            return fail(&why, "the picture \"" + path + "\" could not be read");
        // Kept at most 256 pixels across (the nearest pixel of the picture for each).
        const int w = std::min(img->width, 256), h = std::min(img->height, 256);
        auto small = std::make_shared<GrayImage>();
        small->width = w, small->height = h;
        small->values.resize(size_t(w) * size_t(h));
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                small->values[size_t(y) * size_t(w) + size_t(x)] = img->at(std::min(img->width - 1, x * img->width / w), std::min(img->height - 1, y * img->height / h));
        l.image = small;
        const size_t slash = path.find_last_of("/\\");
        l.imageName = slash == std::string::npos ? path : path.substr(slash + 1);
        return true;
    }
    std::string names;
    for (const std::string& n : fieldParamNames(l.kind)) names += (names.empty() ? "" : ", ") + n;
    return fail(&why, "a " + std::string(fieldKindName(l.kind)) + " field layer has no value \"" + rawName + "\" (it has " + names + ")");
}

int fieldLayerIndex(const FieldDef& f, const std::string& t0)
{
    const std::string t = lower(trim(t0));
    if (t.empty()) return f.layers.size() == 1 ? 0 : -1;
    for (size_t i = 0; i < f.layers.size(); ++i)
        if (lower(f.layers[i].id) == t) return int(i);
    if (auto n = parseNumber(t); n && std::floor(*n) == *n && *n >= 0 && *n < double(f.layers.size())) return int(*n);
    int found = -1;
    for (size_t i = 0; i < f.layers.size(); ++i)
        if (lower(fieldKindName(f.layers[i].kind)) == t) {
            if (found >= 0) return -1;
            found = int(i);
        }
    return found;
}

// ---- handles -------------------------------------------------------------------------------------------------------------------

std::vector<FieldHandle> fieldHandles(const FieldDef& f)
{
    std::vector<FieldHandle> out;
    for (const FieldLayer& l : f.layers) {
        const ON_Plane& fr = l.frame;
        auto h = [&](const char* name, const ON_3dPoint& at, const ON_3dPoint& anchor = ON_3dPoint::UnsetPoint) {
            out.push_back({l.id, name, at, anchor});
        };
        switch (l.kind) {
        case FieldKind::Sphere:
            h("center", fr.origin);
            h("radius", fr.origin + fr.xaxis * l.radius, fr.origin);
            h("falloff", fr.origin + fr.xaxis * std::max(0.0, l.radius - l.falloff), fr.origin);
            break;
        case FieldKind::Box:
            h("center", fr.origin);
            h("corner", fr.origin + fr.xaxis * (l.size.x / 2) + fr.yaxis * (l.size.y / 2) + fr.zaxis * (l.size.z / 2), fr.origin);
            break;
        case FieldKind::Linear:
            h("start", l.start);
            h("end", l.end, l.start);
            break;
        case FieldKind::Radial:
            h("center", fr.origin);
            h("radius", fr.origin + fr.xaxis * l.radius, fr.origin);
            break;
        case FieldKind::Curve:
            if (l.curve) {
                const ON_3dPoint s = l.curve->PointAtStart();
                ON_3dVector n = ON_CrossProduct(l.curve->TangentAt(l.curve->Domain().Min()), ON_3dVector::ZAxis);
                if (!n.Unitize()) n = ON_3dVector::XAxis;
                h("radius", s + n * l.radius, s);
            }
            break;
        case FieldKind::Object:
            if (l.target) {
                const ON_BoundingBox b = l.target->BoundingBox();
                const ON_3dPoint s(b.m_max.x, b.Center().y, b.Center().z);
                h("radius", s + ON_3dVector::XAxis * l.radius, s);
            }
            break;
        case FieldKind::Noise:
            h("center", fr.origin);
            h("scale", fr.origin + fr.xaxis * l.scale, fr.origin);
            break;
        case FieldKind::Image:
            h("origin", fr.origin);
            h("corner", fr.origin + fr.xaxis * l.width + fr.yaxis * l.height, fr.origin);
            break;
        }
    }
    return out;
}

bool moveFieldHandle(FieldDef& f, const std::string& layer, const std::string& handle, const ON_3dPoint& to)
{
    const int i = fieldLayerIndex(f, layer);
    if (i < 0) return false;
    FieldLayer& l = f.layers[size_t(i)];
    ON_Plane& fr = l.frame;
    const std::string h = lower(handle);
    const ON_3dVector d = to - fr.origin;
    if ((h == "center" && l.kind != FieldKind::Image) || (h == "origin" && l.kind == FieldKind::Image)) {
        fr.origin = to;
        fr.UpdateEquation();
        return true;
    }
    switch (l.kind) {
    case FieldKind::Sphere:
        if (h == "radius") {
            const double was = l.radius;
            l.radius = std::max(d.Length(), 1e-6);
            l.falloff = std::min(l.radius, l.falloff * (was > 0 ? l.radius / was : 1));  // the falloff keeps its share
            return true;
        }
        if (h == "falloff") return l.falloff = std::clamp(l.radius - d.Length(), 0.0, l.radius), true;
        return false;
    case FieldKind::Box:
        if (h != "corner") return false;
        l.size = ON_3dVector(std::max(2 * std::abs(d * fr.xaxis), 1e-6), std::max(2 * std::abs(d * fr.yaxis), 1e-6), std::max(2 * std::abs(d * fr.zaxis), 1e-6));
        l.falloff = std::min(l.falloff, 0.5 * std::min({l.size.x, l.size.y, l.size.z}));
        return true;
    case FieldKind::Linear:
        if (h == "start") return l.start = to, true;
        if (h == "end") return l.end = to, true;
        return false;
    case FieldKind::Radial: {
        if (h != "radius") return false;
        const ON_3dVector across = d - (d * fr.zaxis) * fr.zaxis;
        const double was = l.radius;
        l.radius = std::max(across.Length(), 1e-6);
        l.falloff = std::min(l.radius, l.falloff * (was > 0 ? l.radius / was : 1));
        ON_3dVector x = across;
        if (x.Unitize()) fr = ON_Plane(fr.origin, x, ON_CrossProduct(fr.zaxis, x));  // the start direction turns with it
        return true;
    }
    case FieldKind::Curve:
        if (h != "radius" || !l.curve) return false;
        l.radius = std::max(l.curve->PointAt(closestParameter(*l.curve, to)).DistanceTo(to), 1e-6);
        l.falloff = std::min(l.falloff, l.radius);
        return true;
    case FieldKind::Object:
        if (h != "radius" || !l.target) return false;
        l.radius = std::max(std::abs(objectDistance(l, to)), 1e-6);
        l.falloff = std::min(l.falloff, l.radius);
        return true;
    case FieldKind::Noise:
        if (h != "scale") return false;
        l.scale = std::max(d.Length(), 1e-6);
        return true;
    case FieldKind::Image:
        if (h != "corner") return false;
        l.width = std::max(d * fr.xaxis, 1e-6), l.height = std::max(d * fr.yaxis, 1e-6);
        return true;
    }
    return false;
}

// ---- the object: user data on a point cloud ------------------------------------------------------------------------------------

class FieldData : public ON_UserData {
    ON_OBJECT_DECLARE(FieldData);

public:
    FieldData()
    {
        m_userdata_uuid = ON_CLASS_ID(FieldData);
        m_application_uuid = ON_UuidFromString("6b0a3f6e-6a5d-4d43-9c2e-2f3f5e0d6b71");  // DNURBS
        m_userdata_copycount = 1;
    }
    FieldData(const FieldData& o) : ON_UserData(o), def(o.def) {}
    FieldData& operator=(const FieldData& o)
    {
        if (this != &o) {
            ON_UserData::operator=(o);
            def = o.def;
        }
        return *this;
    }
    std::shared_ptr<const FieldDef> def;

    bool GetDescription(ON_wString& description) override
    {
        description = L"Sophicfire field";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override { return writeField(a, def ? *def : FieldDef()); }
    bool Read(ON_BinaryArchive& a) override
    {
        auto f = readField(a);
        if (!f) return false;
        def = std::move(f);
        return true;
    }
    // The field goes with its object (a move, turn, mirror, scale).
    bool Transform(const ON_Xform& xf) override
    {
        if (def) def = std::make_shared<const FieldDef>(transformedField(*def, xf));
        return true;
    }
};

ON_OBJECT_IMPLEMENT(FieldData, ON_UserData, "5c2d7e81-3f4a-4b96-a1e8-62d0f1e1d0a7");

std::shared_ptr<const FieldDef> fieldOf(const ON_Geometry& g)
{
    const auto* d = FieldData::Cast(g.GetUserData(ON_CLASS_ID(FieldData)));
    return d ? d->def : nullptr;
}

bool isField(const ON_Geometry& g) { return fieldOf(g) != nullptr; }

ON_Color fieldColour(double v)
{
    v = clamp01(v);
    // blue (0) - cyan - green - yellow - red (1)
    static const double stops[5][3] = {{40, 70, 200}, {30, 180, 220}, {60, 190, 80}, {240, 210, 40}, {220, 40, 30}};
    const double x = v * 4;
    const int i = std::min(3, int(std::floor(x)));
    const double t = x - i;
    auto c = [&](int k) { return int(std::lround(stops[i][k] + (stops[i + 1][k] - stops[i][k]) * t)); };
    return ON_Color(c(0), c(1), c(2));
}

std::shared_ptr<ON_PointCloud> fieldGeometry(const FieldDef& f, int points)
{
    auto pc = std::make_shared<ON_PointCloud>();
    ON_BoundingBox box = fieldExtent(f);
    if (!box.IsValid()) box = ON_BoundingBox(ON_3dPoint(-1, -1, -1), ON_3dPoint(1, 1, 1));
    const ON_3dVector d = box.Diagonal();
    const double big = std::max({d.x, d.y, d.z, 1e-6});
    // An even grid of about `points` samples (a thin side gets one row).
    const double dims[3] = {d.x, d.y, d.z};
    int thick = 0;
    double vol = 1;
    for (double x : dims)
        if (x > 1e-3 * big) ++thick, vol *= x;
    const double step = thick ? std::pow(vol / std::max(points, 8), 1.0 / thick) : big;
    int n[3];
    for (int k = 0; k < 3; ++k) n[k] = dims[k] > 1e-3 * big ? std::max(2, int(std::lround(dims[k] / step)) + 1) : 1;
    for (int z = 0; z < n[2]; ++z)
        for (int y = 0; y < n[1]; ++y)
            for (int x = 0; x < n[0]; ++x) {
                const ON_3dPoint p(n[0] > 1 ? box.m_min.x + d.x * x / (n[0] - 1) : box.Center().x, n[1] > 1 ? box.m_min.y + d.y * y / (n[1] - 1) : box.Center().y,
                                   n[2] > 1 ? box.m_min.z + d.z * z / (n[2] - 1) : box.Center().z);
                const double v = fieldValue(f, p);
                if (v < 0.02) continue;
                pc->m_P.Append(p);
                pc->m_C.Append(fieldColour(v));
            }
    if (pc->m_P.Count() == 0) {  // a field that is 0 everywhere shown still: one point at its middle
        pc->m_P.Append(box.Center());
        pc->m_C.Append(fieldColour(0));
    }
    auto* ud = new FieldData;
    ud->def = std::make_shared<const FieldDef>(f);
    if (!pc->AttachUserData(ud)) delete ud;
    return pc;
}

ObjectId addField(Document& doc, const FieldDef& f, const std::string& name)
{
    const auto g = fieldGeometry(f);
    const ObjectId id = doc.add(*g);
    if (id && !name.empty()) doc.setObjectName(id, name);
    return id;
}

bool setField(Document& doc, ObjectId id, const FieldDef& f, std::string* why)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry || !isField(*o->geometry)) return fail(why, "object " + std::to_string(id) + " is no field");
    const auto g = fieldGeometry(f);
    if (!doc.replace(id, *g)) return fail(why, "the field could not be put in");
    return true;
}

// ---- masks -----------------------------------------------------------------------------------------------------------------------

const char* modifierMaskMeaning(ModKind k)
{
    switch (k) {
    case ModKind::Bend:
    case ModKind::Twist:
    case ModKind::Taper:
    case ModKind::Cage:
    case ModKind::Flow:
        return "each point moves by the field's value at its place before this layer times the full movement (1 the full deformation, "
               "0 none, between: part of the way)";
    case ModKind::Shell: return "the thickness is scaled by the field's value at the middle of the object (0: not thickened)";
    case ModKind::Mirror:
        return "the mirrored copy is made only where the field's value at its middle is at least 0.5 (Keep=No: otherwise the input stays)";
    case ModKind::Repeat:
    case ModKind::RadialRepeat:
    case ModKind::RepeatAlongCurve:
        return "a copy is made only where the field's value at its middle is at least 0.5 (one left in place always; none made: the input stays)";
    case ModKind::Smooth:
    case ModKind::MorphBlend:
        return "each control point goes the field's value of the way from where it was to where the layer puts it (the value at its "
               "place before)";
    case ModKind::Fillet:
    case ModKind::Chamfer: return "only the edges whose middle has a field value of at least 0.5 are rounded";
    case ModKind::Boolean: return "a mask does not change a cut (the whole cutter is used)";
    case ModKind::Conform:
        return "each control point goes the field's value of the way from where it was to where the guide puts it (the value at its "
               "place before)";
    case ModKind::SdfRegion:
        return "the region: the SDF part works fully where the field is 1, not at all where it is 0 (the surface stays exactly "
               "as it was), part of the way between";
    }
    return "the layer's strength is scaled by the field's value";
}

bool maskBlendsResult(ModKind k) { return k == ModKind::Smooth || k == ModKind::MorphBlend || k == ModKind::Conform; }

bool setMaskParam(Modifier& m, const std::string& value, const Document* doc, std::string& why)
{
    std::string t = lower(trim(value));
    if (t.empty() || t == "none" || t == "no" || t == "off" || t == "0") {
        m.mask = ON_nil_uuid;
        m.maskField.reset();
        return true;
    }
    if (t.front() == '#') t.erase(t.begin());
    const auto id = parseNumber(t);
    if (!doc || !id) return fail(&why, "Mask takes a field object as #id (fields op=list lists them), or None");
    const Object* o = doc->find(ObjectId(*id));
    if (!o || !o->geometry) return fail(&why, "no object " + t);
    auto f = fieldOf(*o->geometry);
    if (!f) return fail(&why, "object " + t + " is no field (fields op=add makes one)");
    m.mask = o->uuid;
    m.maskField = f;
    return true;
}

Morph maskedMorph(const FieldDef& f, const Morph& m)
{
    const FieldDef* fp = &f;
    return [fp, m](const ON_3dPoint& p) {
        const double w = fieldValue(*fp, p);
        if (w <= 0) return p;
        const ON_3dPoint q = m(p);
        if (w >= 1) return q;
        return p + (q - p) * w;
    };
}

std::vector<ON_Xform> maskedCopies(const FieldDef& f, const ON_Geometry& input, const std::vector<ON_Xform>& xfs)
{
    const ON_3dPoint c = input.BoundingBox().Center();
    std::vector<ON_Xform> out;
    for (const ON_Xform& xf : xfs)
        if (xf.IsIdentity() || fieldValue(f, xf * c) >= 0.5) out.push_back(xf);
    return out;
}

std::unique_ptr<ON_Geometry> maskBlended(const FieldDef& f, const ON_Geometry& input, const ON_Geometry& output, double tol)
{
    const std::vector<ON_3dPoint> a = controlPoints(input), b = controlPoints(output);
    if (a.empty() || a.size() != b.size()) return nullptr;
    std::vector<ON_3dPoint> c(a.size());
    for (size_t i = 0; i < a.size(); ++i) c[i] = a[i] + (b[i] - a[i]) * fieldValue(f, a[i]);
    return withControlPoints(output, c, tol);
}

double maskAtCentre(const FieldDef& f, const ON_Geometry& g) { return fieldValue(f, g.BoundingBox().Center()); }

std::vector<int> maskedEdges(const FieldDef& f, const ON_Brep& b, const std::vector<int>& edges)
{
    std::vector<int> out;
    for (int e : edges) {
        if (e < 0 || e >= b.m_E.Count()) continue;
        const ON_BrepEdge& edge = b.m_E[e];
        if (fieldValue(f, edge.PointAt(edge.Domain().Mid())) >= 0.5) out.push_back(e);
    }
    return out;
}

std::vector<ObjectId> maskedBy(const Document& doc, ObjectId field)
{
    std::vector<ObjectId> out;
    const Object* fo = doc.find(field);
    if (!fo || ON_UuidIsNil(fo->uuid)) return out;
    for (const Object& o : doc.objects()) {
        if (!o.modifiers) continue;
        for (const Modifier& m : o.modifiers->layers)
            if (m.mask == fo->uuid) {
                out.push_back(o.id);
                break;
            }
    }
    return out;
}

namespace {

bool sameField(const std::shared_ptr<const FieldDef>& a, const std::shared_ptr<const FieldDef>& b)
{
    return a == b || (a && b && *a == *b);
}

// The stack with every layer masked by `uuid` given `f` (null: nothing to change).
std::shared_ptr<ModifierStack> refreshedStack(const ModifierStack& s, const ON_UUID& uuid, const std::shared_ptr<const FieldDef>& f)
{
    size_t first = s.layers.size();
    for (size_t i = 0; i < s.layers.size(); ++i)
        if (s.layers[i].mask == uuid && !sameField(s.layers[i].maskField, f)) {
            first = i;
            break;
        }
    if (first == s.layers.size()) return nullptr;
    auto n = editedCopy(s, first);
    for (Modifier& m : n->layers)
        if (m.mask == uuid) m.maskField = f;
    return n;
}

}  // namespace

void fieldAfterReplace(Document& doc, ObjectId field)
{
    const Object* fo = doc.find(field);
    if (!fo || !fo->geometry) return;
    const std::shared_ptr<const FieldDef> f = fieldOf(*fo->geometry);
    if (!f) return;
    const ON_UUID uuid = fo->uuid;
    for (ObjectId id : maskedBy(doc, field)) {
        const Object* o = doc.find(id);
        if (!o || !o->modifiers) continue;
        if (auto n = refreshedStack(*o->modifiers, uuid, f)) applyStack(doc, id, n);  // 62B: shared layers go to every sharer
    }
}

int showMaskedLive(Document& doc, ObjectId field, const FieldDef& f, std::vector<std::pair<ObjectId, std::shared_ptr<const ON_Geometry>>>* before)
{
    const Object* fo = doc.find(field);
    if (!fo) return 0;
    const ON_UUID uuid = fo->uuid;
    const auto shared = std::make_shared<const FieldDef>(f);
    int shown = 0;
    for (ObjectId id : maskedBy(doc, field)) {
        const Object* o = doc.find(id);
        if (!o || !o->modifiers) continue;
        auto n = refreshedStack(*o->modifiers, uuid, shared);
        if (!n) continue;
        if (before && std::none_of(before->begin(), before->end(), [id](const auto& b) { return b.first == id; }))
            before->emplace_back(id, o->geometry);
        if (showLive(doc, id, *n)) ++shown;
    }
    return shown;
}

// ---- the file ------------------------------------------------------------------------------------------------------------------

namespace {

bool writeText(ON_BinaryArchive& a, const std::string& s) { return a.WriteString(ON_String(s.c_str())); }
bool readText(ON_BinaryArchive& a, std::string& out)
{
    ON_String s;
    if (!a.ReadString(s)) return false;
    out = s.Array() ? s.Array() : "";
    return true;
}
bool writeGeometry(ON_BinaryArchive& a, const ON_Geometry* g)
{
    if (!a.WriteBool(g != nullptr)) return false;
    return !g || a.WriteObject(g);
}
template <class T>
bool readGeometry(ON_BinaryArchive& a, std::shared_ptr<const T>& out)
{
    bool has = false;
    if (!a.ReadBool(&has)) return false;
    if (!has) return true;
    ON_Object* obj = nullptr;
    if (!a.ReadObject(&obj) || !obj) return false;
    T* g = T::Cast(obj);
    if (!g) {
        delete obj;
        return false;
    }
    out.reset(g);
    return true;
}

}  // namespace

bool writeField(ON_BinaryArchive& a, const FieldDef& f)
{
    if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
    bool ok = a.WriteInt(f.nextId) && a.WriteInt(int(f.layers.size()));
    for (const FieldLayer& l : f.layers) {
        ok = ok && writeText(a, l.id) && writeText(a, fieldKindName(l.kind)) && writeText(a, fieldBlendName(l.blend)) && a.WriteBool(l.enabled) &&
             a.WriteDouble(l.strength) && a.WriteBool(l.smooth) && a.WriteInt(int(l.remap.size()));
        for (const ON_2dPoint& p : l.remap) ok = ok && a.WriteDouble(p.x) && a.WriteDouble(p.y);
        ok = ok && a.WriteDouble(l.clampMin) && a.WriteDouble(l.clampMax) && a.WritePlane(l.frame) && a.WriteDouble(l.radius) &&
             a.WriteDouble(l.falloff) && a.WriteVector(l.size) && a.WritePoint(l.start) && a.WritePoint(l.end) && a.WriteBool(l.angleMode) &&
             a.WriteDouble(l.angle) && writeGeometry(a, l.curve.get()) && writeGeometry(a, l.target.get()) && a.WriteUuid(l.targetUuid) &&
             a.WriteDouble(l.scale) && a.WriteInt(l.seed) && a.WriteInt(l.octaves) && a.WriteDouble(l.width) && a.WriteDouble(l.height) &&
             writeText(a, l.imageName);
        const bool img = l.image && l.image->width > 0 && l.image->height > 0;
        ok = ok && a.WriteBool(img);
        if (img) {
            ok = ok && a.WriteInt(l.image->width) && a.WriteInt(l.image->height);
            for (float v : l.image->values) ok = ok && a.WriteChar((unsigned char)std::lround(std::clamp(double(v), 0.0, 1.0) * 255));
        }
    }
    return a.EndWrite3dmChunk() && ok;
}

std::shared_ptr<FieldDef> readField(ON_BinaryArchive& a)
{
    int major = 0, minor = 0;
    if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return nullptr;
    auto f = std::make_shared<FieldDef>();
    int count = 0;
    bool ok = major == 1 && a.ReadInt(&f->nextId) && a.ReadInt(&count) && count >= 0 && count < 10000;
    for (int i = 0; ok && i < count; ++i) {
        FieldLayer l;
        std::string kind, blend;
        int nr = 0;
        ok = readText(a, l.id) && readText(a, kind) && readText(a, blend) && a.ReadBool(&l.enabled) && a.ReadDouble(&l.strength) && a.ReadBool(&l.smooth) && a.ReadInt(&nr) &&
             nr >= 0 && nr < 10000;
        for (int k = 0; ok && k < nr; ++k) {
            ON_2dPoint p;
            ok = a.ReadDouble(&p.x) && a.ReadDouble(&p.y);
            l.remap.push_back(p);
        }
        ok = ok && a.ReadDouble(&l.clampMin) && a.ReadDouble(&l.clampMax) && a.ReadPlane(l.frame) && a.ReadDouble(&l.radius) &&
             a.ReadDouble(&l.falloff) && a.ReadVector(l.size) && a.ReadPoint(l.start) && a.ReadPoint(l.end) && a.ReadBool(&l.angleMode) &&
             a.ReadDouble(&l.angle) && readGeometry(a, l.curve) && readGeometry(a, l.target) && a.ReadUuid(l.targetUuid) && a.ReadDouble(&l.scale) &&
             a.ReadInt(&l.seed) && a.ReadInt(&l.octaves) && a.ReadDouble(&l.width) && a.ReadDouble(&l.height) && readText(a, l.imageName);
        bool img = false;
        ok = ok && a.ReadBool(&img);
        if (ok && img) {
            auto im = std::make_shared<GrayImage>();
            ok = a.ReadInt(&im->width) && a.ReadInt(&im->height) && im->width > 0 && im->height > 0 && im->width <= 4096 && im->height <= 4096;
            if (ok) im->values.resize(size_t(im->width) * size_t(im->height));
            for (size_t k = 0; ok && k < im->values.size(); ++k) {
                unsigned char c = 0;
                ok = a.ReadChar(&c);
                im->values[k] = float(c) / 255.0f;
            }
            if (ok) l.image = im;
        }
        const auto k = fieldKindNamed(kind);
        const auto b = fieldBlendNamed(blend);
        if (ok && k && b) {
            l.kind = *k, l.blend = *b;
            f->layers.push_back(std::move(l));
        }
    }
    if (!a.EndRead3dmChunk()) ok = false;
    return ok ? f : nullptr;
}

// ---- words ----------------------------------------------------------------------------------------------------------------------

namespace {

std::string remapText(const FieldLayer& l)
{
    if (l.remap.empty()) return "None";
    std::string s;
    for (const ON_2dPoint& p : l.remap) s += (s.empty() ? "" : ";") + num(p.x) + "," + num(p.y);
    return s;
}

std::vector<std::pair<std::string, Info>> layerValues(const FieldLayer& l, const Document* doc)
{
    std::vector<std::pair<std::string, Info>> v;
    auto objectWord = [&](const char* what) {
        std::string s = what;
        if (doc && !ON_UuidIsNil(l.targetUuid))
            if (const Object* o = doc->findUuid(l.targetUuid)) s += " (a copy of object " + std::to_string(o->id) + ")";
        return Info::of(s);
    };
    switch (l.kind) {
    case FieldKind::Sphere: v = {{"Center", Info::of(l.frame.origin)}, {"Radius", Info::of(l.radius)}, {"Falloff", Info::of(l.falloff)}}; break;
    case FieldKind::Box: v = {{"Center", Info::of(l.frame.origin)}, {"Size", Info::of(l.size)}, {"Falloff", Info::of(l.falloff)}}; break;
    case FieldKind::Linear: v = {{"Start", Info::of(l.start)}, {"End", Info::of(l.end)}}; break;
    case FieldKind::Radial:
        v = {{"Center", Info::of(l.frame.origin)}, {"Axis", Info::of(l.frame.zaxis)}, {"Mode", Info::of(l.angleMode ? "Angle" : "Distance")}};
        if (l.angleMode) v.push_back({"Angle", Info::of(l.angle)}), v.push_back({"StartDirection", Info::of(l.frame.xaxis)});
        else v.push_back({"Radius", Info::of(l.radius)}), v.push_back({"Falloff", Info::of(l.falloff)});
        break;
    case FieldKind::Curve: v = {{"Curve", objectWord(l.curve ? "a curve" : "(none)")}, {"Radius", Info::of(l.radius)}, {"Falloff", Info::of(l.falloff)}}; break;
    case FieldKind::Object:
        v = {{"Target", objectWord(l.target ? "an object" : "(none)")}, {"Radius", Info::of(l.radius)}, {"Falloff", Info::of(l.falloff)}};
        break;
    case FieldKind::Noise:
        v = {{"Center", Info::of(l.frame.origin)}, {"Scale", Info::of(l.scale)}, {"Seed", Info::of(l.seed)}, {"Octaves", Info::of(l.octaves)}};
        break;
    case FieldKind::Image:
        v = {{"Origin", Info::of(l.frame.origin)},
             {"Width", Info::of(l.width)},
             {"Height", Info::of(l.height)},
             {"Image", Info::of(l.image ? l.imageName + " (" + std::to_string(l.image->width) + " x " + std::to_string(l.image->height) + ")" : std::string("(none)"))}};
        break;
    }
    v.push_back({"Smooth", Info::of(l.smooth)});
    if (!l.remap.empty()) v.push_back({"Remap", Info::of(remapText(l))});
    if (l.clampMin != 0 || l.clampMax != 1) {
        v.push_back({"ClampMin", Info::of(l.clampMin)});
        v.push_back({"ClampMax", Info::of(l.clampMax)});
    }
    return v;
}

std::string infoText(const Info& i)
{
    std::string j = i.json();
    if (j.size() >= 2 && j.front() == '"' && j.back() == '"') j = j.substr(1, j.size() - 2);
    if (j.size() >= 2 && j.front() == '[' && j.back() == ']') j = j.substr(1, j.size() - 2);
    return j;
}

}  // namespace

std::string fieldLayerText(const FieldLayer& l)
{
    std::string s = l.id + " " + fieldKindName(l.kind) + " " + fieldBlendName(l.blend) + (l.enabled ? "" : " (off)");
    if (l.strength != 1) s += " strength " + num(l.strength);
    s += ":";
    for (const auto& [k, v] : layerValues(l, nullptr)) s += " " + k + "=" + infoText(v);
    return s;
}

Info fieldInfo(const FieldDef& f, const Document* doc)
{
    Info r = Info::mapOf();
    std::vector<Info> layers;
    for (size_t i = 0; i < f.layers.size(); ++i) {
        const FieldLayer& l = f.layers[i];
        Info e = Info::mapOf();
        e.set("id", Info::of(l.id));
        e.set("index", Info::of(int(i)));
        e.set("kind", Info::of(fieldKindName(l.kind)));
        e.set("blend", Info::of(fieldBlendName(l.blend)));
        e.set("on", Info::of(l.enabled));
        e.set("strength", Info::of(l.strength));
        Info vals = Info::mapOf();
        for (auto& [k, v] : layerValues(l, doc)) vals.set(k, v);
        e.set("values", vals);
        layers.push_back(std::move(e));
    }
    r.set("layers", Info::listOf(std::move(layers)));
    std::vector<Info> hs;
    for (const FieldHandle& h : fieldHandles(f)) {
        Info e = Info::mapOf();
        e.set("layer", Info::of(h.layer));
        e.set("handle", Info::of(h.name));
        e.set("at", Info::of(h.at));
        hs.push_back(std::move(e));
    }
    r.set("handles", Info::listOf(std::move(hs)));
    r.set("how", Info::of("A field: every point gets a value 0..1, the layers worked out in order (each blended on what the ones before "
                          "made: Add, Multiply, Max, Min, Subtract, Invert; mixed in by Strength). fields op=sample id= points=[[x,y,z],...] "
                          "gives the values; op=set id= layer= params={...} changes a layer; modifiers op=set id=<object> layer=m1 "
                          "params={\"Mask\": \"#<this field>\"} lets it scale a modifier layer."));
    return r;
}

Info fieldKindsInfo()
{
    struct K {
        FieldKind k;
        const char* about;
        const char* say;
    };
    static const K ks[] = {
        {FieldKind::Sphere, "1 near Center, falling to 0 at Radius (eased over the last Falloff; Smooth=No: straight)", "\"open near the entrance\", \"thicker around the corner\", \"only here\""},
        {FieldKind::Box, "1 inside a box (Center, Size), falling to 0 at its sides over Falloff", "\"within this block\", \"the ground floor only\""},
        {FieldKind::Linear, "a ramp from Start (0) to End (1), flat across", "\"gets bigger from left to right\", \"denser toward the top\", \"fades from front to back\""},
        {FieldKind::Radial, "round an axis: Mode=Angle a ramp over Angle degrees from its start direction; Mode=Distance by the distance from the axis",
         "\"turning more as it goes round\", \"stronger near the core\""},
        {FieldKind::Curve, "by the distance to a curve (Curve=#id), 1 on it, 0 at Radius", "\"along the path\", \"near the river\""},
        {FieldKind::Object, "by the distance to an object (Target=#id; card 44C's distance), 1 on and inside it, 0 at Radius",
         "\"near the existing building\", \"away from the tree\" (with Blend=Invert)"},
        {FieldKind::Noise, "smooth noise about 0.5 (Scale: the size of its features; Seed, Octaves)", "\"irregular\", \"organic variation\", \"some random\""},
        {FieldKind::Image, "a picture's brightness projected along the plane's normal (Origin, Width, Height, Image=<file>)", "\"follow this pattern\", \"as in the drawing\""},
    };
    std::vector<Info> out;
    for (const K& k : ks) {
        Info e = Info::mapOf();
        e.set("kind", Info::of(fieldKindName(k.k)));
        e.set("about", Info::of(k.about));
        e.set("say", Info::of(k.say));
        std::vector<Info> names;
        for (const std::string& n : fieldParamNames(k.k)) names.push_back(Info::of(n));
        e.set("values", Info::listOf(std::move(names)));
        out.push_back(std::move(e));
    }
    return Info::listOf(std::move(out));
}

std::string maskText(const Modifier& m, const Document* doc)
{
    if (!m.maskField) return {};
    std::string kinds;
    for (const FieldLayer& l : m.maskField->layers) kinds += (kinds.empty() ? "" : " + ") + std::string(fieldKindName(l.kind));
    if (doc)
        if (const Object* o = doc->findUuid(m.mask)) return "field object " + std::to_string(o->id) + " (" + kinds + ")";
    return "field (" + kinds + "; its object is gone: its last shape kept)";
}

}  // namespace dn

