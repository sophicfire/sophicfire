// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// What the node kind files share (KindsCommon.h).
#include "core/nodes/KindsCommon.h"

#include <cmath>

#include "core/Document.h"
#include "core/Tr.h"

namespace dn::nodes::kindlib {

Port in(const char* name, Type t, Data d)
{
    Port p;
    p.name = name;
    p.type = t;
    p.defaults = std::move(d);
    return p;
}
Port whole(const char* name, Type t, Data d)
{
    Port p = in(name, t, std::move(d));
    p.wholeList = true;
    return p;
}
Port maybe(Port p)
{
    p.optional = true;
    return p;
}
Port out(const char* name, Type t)
{
    Port p;
    p.name = name;
    p.type = t;
    return p;
}
NodeKind kind(const char* key, const char* name, const char* category)
{
    NodeKind k;
    k.key = key;
    k.name = name;
    k.category = category;
    return k;
}

Data num(double d) { return {Value::number(d)}; }
Data integer(long long i) { return {Value::integer(i)}; }
Data boolean(bool b) { return {Value::boolean(b)}; }
Data text(const char* s) { return {Value::text(s)}; }
Data point(double x, double y, double z) { return {Value::point(ON_3dPoint(x, y, z))}; }
Data vector(double x, double y, double z) { return {Value::vector(ON_3dVector(x, y, z))}; }
Data plane(const ON_Plane& p) { return {Value::plane(p)}; }

double number(const Data& d)
{
    if (d.empty()) return 0;
    if (const double* v = d[0].asNumber()) return *v;
    const auto c = convert(d[0], Type::Number);
    return c && c->asNumber() ? *c->asNumber() : 0;
}
long long integerOf(const Data& d)
{
    if (d.empty()) return 0;
    if (const long long* v = d[0].asInteger()) return *v;
    const auto c = convert(d[0], Type::Integer);
    return c && c->asInteger() ? *c->asInteger() : 0;
}
bool yes(const Data& d)
{
    if (d.empty()) return false;
    if (const bool* v = d[0].asBoolean()) return *v;
    const auto c = convert(d[0], Type::Boolean);
    return c && c->asBoolean() && *c->asBoolean();
}
std::string words(const Data& d) { return d.empty() ? std::string() : toText(d[0]); }
ON_3dPoint pointOf(const Data& d)
{
    if (d.empty()) return ON_3dPoint::Origin;
    if (const ON_3dPoint* p = d[0].asPoint()) return *p;
    const auto c = convert(d[0], Type::Point);
    return c && c->asPoint() ? *c->asPoint() : ON_3dPoint::Origin;
}
ON_3dVector vectorOf(const Data& d)
{
    if (d.empty()) return ON_3dVector::ZeroVector;
    if (const ON_3dVector* p = d[0].asVector()) return *p;
    const auto c = convert(d[0], Type::Vector);
    return c && c->asVector() ? *c->asVector() : ON_3dVector::ZeroVector;
}
ON_Plane planeOf(const Data& d)
{
    if (d.empty()) return ON_Plane::World_xy;
    if (const ON_Plane* p = d[0].asPlane()) return *p;
    const auto c = convert(d[0], Type::Plane);
    return c && c->asPlane() ? *c->asPlane() : ON_Plane::World_xy;
}
const ON_Geometry* geometryOf(const Value& v)
{
    const auto* g = v.asGeometry();
    return g && *g ? g->get() : nullptr;
}
const ON_Geometry* geometryOf(const Data& d) { return d.empty() ? nullptr : geometryOf(d[0]); }

const ON_Curve* curveOf(const Data& d) { return ON_Curve::Cast(geometryOf(d)); }

const ON_Brep* brepOf(const Data& d, std::shared_ptr<const ON_Brep>& keep)
{
    const ON_Geometry* g = geometryOf(d);
    if (!g) return nullptr;
    if (const auto* b = ON_Brep::Cast(g)) return b;
    if (const auto* e = ON_Extrusion::Cast(g)) {
        keep.reset(e->BrepForm());
        return keep.get();
    }
    if (const auto* s = ON_Surface::Cast(g)) {
        keep.reset(s->BrepForm());
        return keep.get();
    }
    return nullptr;
}

double tolerance(const EvalContext& ctx)
{
    const double t = ctx.model ? ctx.model->absoluteTolerance() : 0;
    return t > 0 ? t : 0.001;
}

// Card 77H: a mesh copied from an input and moved point by point (Tween Meshes, Point Deform ...) kept the input's cached
// box when the input's had been asked for (the window's preview asks), so the app read the old box where the tests,
// which had not asked, read the new: every mesh a node gives finds its box again.
static ON_Geometry* freshBoxes(ON_Geometry* g)
{
    if (auto* m = ON_Mesh::Cast(g)) m->InvalidateBoundingBoxes();
    return g;
}
Value geometry(std::unique_ptr<ON_Geometry> g) { return Value::geometry(Value::Geometry(freshBoxes(g.release()))); }
Value geometry(ON_Geometry* g) { return Value::geometry(Value::Geometry(freshBoxes(g))); }

bool transformValue(const Value& v, const ON_Xform& x, Value& out, std::string& why)
{
    if (const ON_3dPoint* p = v.asPoint()) {
        out = Value::point(x * *p);
        return true;
    }
    if (const ON_3dVector* d = v.asVector()) {
        ON_3dVector r = *d;
        r.Transform(x);
        out = Value::vector(r);
        return true;
    }
    if (const ON_Plane* p = v.asPlane()) {
        ON_Plane r = *p;
        if (!r.Transform(x)) {
            why = tr("The plane cannot be transformed this way.");
            return false;
        }
        out = Value::plane(r);
        return true;
    }
    const ON_Geometry* g = geometryOf(v);
    if (!g) {
        why = tr("There is no geometry to transform.");
        return false;
    }
    std::unique_ptr<ON_Geometry> copy;
    // An extrusion stays one only under moves, turns and even scales; anything else works on its polysurface.
    if (const auto* e = ON_Extrusion::Cast(g); e && !x.IsSimilarity()) copy.reset(e->BrepForm());
    else copy.reset(g->Duplicate());
    if (!copy) {
        why = tr("The geometry cannot be copied.");
        return false;
    }
    if (!x.IsSimilarity() && !copy->IsDeformable() && !copy->MakeDeformable()) {
        // Arcs and circles cannot become NURBS in place: their NURBS form instead.
        if (const auto* c = ON_Curve::Cast(copy.get())) copy.reset(c->NurbsCurve());
        else if (const auto* s = ON_Surface::Cast(copy.get()); s && !ON_Brep::Cast(copy.get())) copy.reset(s->NurbsSurface());
        if (!copy) {
            why = tr("This geometry cannot be transformed this way.");
            return false;
        }
    }
    if (!copy->Transform(x)) {
        why = tr("This geometry cannot be transformed this way.");
        return false;
    }
    out = geometry(std::move(copy));
    return true;
}

bool finite(double d, std::string& error)
{
    if (std::isfinite(d)) return true;
    error = tr("The result is not a finite number.");
    return false;
}

Data withoutEmpty(RunArgs& a, size_t input, const char* name)
{
    Data out;
    const Data& d = a.in[input];
    out.reserve(d.size());
    for (const Value& v : d)
        if (!v.empty()) out.push_back(v);
    if (out.size() < d.size())
        a.warnings.push_back(tr("%1 has %2 empty item(s); they are left out.", tr(name), std::to_string(d.size() - out.size())));
    return out;
}

long long countProduct(std::initializer_list<long long> counts, long long most, long long least)
{
    long long p = 1;
    for (long long c : counts) {
        if (c < least) return -1;
        if (c > 0 && p > most / c) return -1;
        p *= c;
    }
    return p > most ? -1 : p;
}

bool farOut(double d) { return !std::isfinite(d) || std::abs(d) > 1e12; }
bool farOut(const ON_3dPoint& p) { return farOut(p.x) || farOut(p.y) || farOut(p.z); }

}  // namespace dn::nodes::kindlib
