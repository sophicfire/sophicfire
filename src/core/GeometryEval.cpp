// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39D: reading curves and surfaces for both script languages (GeometryEval.h). Moved here from CodeEngine.cpp's
// host (card 38A), unchanged, so that the Python script node computes with the same code.
#include "core/GeometryEval.h"

#include <algorithm>
#include <cstdio>

#include "core/CurveMath.h"
#include "core/PointsFromObjects.h"
#include "core/SurfaceTools.h"

namespace dn::geval {

namespace {
std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}
}  // namespace

json::Value xyz(const ON_3dPoint& p) { return json::Value::array({json::Value::number(p.x), json::Value::number(p.y), json::Value::number(p.z)}); }
json::Value xyz(const ON_3dVector& v) { return json::Value::array({json::Value::number(v.x), json::Value::number(v.y), json::Value::number(v.z)}); }

const ON_Brep* polysurfaceOf(const ON_Geometry& g, std::unique_ptr<ON_Brep>& holder)
{
    if (const auto* b = ON_Brep::Cast(&g)) return b;
    if (const auto* x = ON_Extrusion::Cast(&g)) {
        holder.reset(x->BrepForm());
        return holder.get();
    }
    return nullptr;
}

const ON_Surface* surfaceOf(const ON_Geometry& g, int face, std::unique_ptr<ON_Brep>& holder, std::string& why)
{
    if (const ON_Surface* s = ON_Surface::Cast(&g)) return s;
    if (const ON_Brep* b = polysurfaceOf(g, holder)) {
        if (face < 0 || face >= b->m_F.Count()) return why = "has no face " + std::to_string(face), nullptr;
        return &b->m_F[face];
    }
    return why = "is not a surface", nullptr;
}

bool curveAt(const ON_Curve& c, double t, bool normalized, json::Value& out, std::string& why)
{
    const ON_Interval d = c.Domain();
    const double s = normalized ? d.ParameterAt(t) : t;
    ON_3dPoint p;
    ON_3dVector tan;
    if (!c.EvTangent(s, p, tan)) return why = "the curve cannot be evaluated at " + num(s), false;
    out = json::Value::object();
    out.set("point", xyz(p));
    out.set("tangent", xyz(tan));
    out.set("t", json::Value::number(s));
    return true;
}

json::Value curveDomain(const ON_Curve& c) { return json::Value::array({json::Value::number(c.Domain().Min()), json::Value::number(c.Domain().Max())}); }

double lengthAt(const ON_Curve& c, double t)
{
    const ON_Interval d = c.Domain();
    return arcLength(c, d.Min(), std::clamp(t, d.Min(), d.Max()));
}

std::vector<double> parametersAtLengths(const ON_Curve& c, const std::vector<double>& lengths) { return dn::parametersAtLengths(c, lengths); }

double curveLength(const ON_Curve& c) { return arcLength(c, c.Domain()[0], c.Domain()[1]); }

bool surfaceAt(const ON_Surface& s, double u, double v, bool normalized, json::Value& out, std::string& why)
{
    const double su = normalized ? s.Domain(0).ParameterAt(u) : u, sv = normalized ? s.Domain(1).ParameterAt(v) : v;
    ON_3dPoint p;
    ON_3dVector du, dv, n;
    if (!s.EvNormal(su, sv, p, du, dv, n)) return why = "the surface cannot be evaluated at (" + num(su) + ", " + num(sv) + ")", false;
    out = json::Value::object();
    out.set("point", xyz(p));
    out.set("normal", xyz(n));
    out.set("du", xyz(du));
    out.set("dv", xyz(dv));
    out.set("u", json::Value::number(su));
    out.set("v", json::Value::number(sv));
    return true;
}

json::Value surfaceDomain(const ON_Surface& s)
{
    json::Value o = json::Value::object();
    o.set("u", json::Value::array({json::Value::number(s.Domain(0).Min()), json::Value::number(s.Domain(0).Max())}));
    o.set("v", json::Value::array({json::Value::number(s.Domain(1).Min()), json::Value::number(s.Domain(1).Max())}));
    return o;
}

ClosestPoint::ClosestPoint(const ON_Geometry& g) : m_g(g)
{
    if (ON_Curve::Cast(&g) || ON_Mesh::Cast(&g)) return;
    if (const ON_Surface* s = ON_Surface::Cast(&g)) m_faces.push_back({0, s});
    else if (const ON_Brep* b = polysurfaceOf(g, m_holder))
        for (int i = 0; i < b->m_F.Count(); ++i) m_faces.push_back({i, &b->m_F[i]});
    // A polysurface: the nearest point on what is left of its faces, then the face it lies on.
    m_trimmed = m_faces.size() > 1 || !ON_Surface::Cast(&g);
}

bool ClosestPoint::at(const ON_3dPoint& q, json::Value& out, std::string& why) const
{
    out = json::Value::object();
    if (const ON_Curve* c = ON_Curve::Cast(&m_g)) {
        const double t = closestParameter(*c, q);
        const ON_3dPoint p = c->PointAt(t);
        out.set("point", xyz(p));
        out.set("t", json::Value::number(t));
        out.set("distance", json::Value::number(p.DistanceTo(q)));
        return true;
    }
    if (ON_Mesh::Cast(&m_g)) {
        ON_3dPoint p;
        if (!closestPointOn(m_g, q, p)) return why = "no closest point on the mesh", false;
        out.set("point", xyz(p));
        out.set("distance", json::Value::number(p.DistanceTo(q)));
        return true;
    }
    if (m_faces.empty()) return why = "takes a curve, a surface, a polysurface or a mesh", false;
    ON_3dPoint onTrimmed = q;
    if (m_trimmed && !closestPointOn(m_g, q, onTrimmed)) return why = "no closest point on the polysurface", false;
    double bestD = 1e300;
    bool found = false;
    for (const auto& [i, s] : m_faces) {
        double u = 0, v = 0;
        nearestOnSurface(*s, m_trimmed ? onTrimmed : q, u, v);
        ON_3dPoint p;
        ON_3dVector du, dv, n;
        if (!s->EvNormal(u, v, p, du, dv, n)) continue;
        const double d = p.DistanceTo(q);
        if (d < bestD) {
            bestD = d;
            found = true;
            out = json::Value::object();
            out.set("point", xyz(p));
            out.set("u", json::Value::number(u));
            out.set("v", json::Value::number(v));
            out.set("normal", xyz(n));
            out.set("face", json::Value::number(i));
            out.set("distance", json::Value::number(d));
        }
    }
    if (!found) return why = "no closest point on the surface", false;
    return true;
}

std::unique_ptr<ON_Curve> isocurve(const ON_Surface& s, bool alongV, double t, bool normalized, std::string& why)
{
    // ON_Surface::IsoCurve(dir, c): dir 0 gives the curve along u at v = c, 1 along v at u = c.
    const int d = alongV ? 1 : 0;
    const double c = normalized ? s.Domain(1 - d).ParameterAt(t) : t;
    std::unique_ptr<ON_Curve> curve(s.IsoCurve(d, c));
    if (!curve) why = "none at " + num(c);
    return curve;
}

}  // namespace dn::geval
