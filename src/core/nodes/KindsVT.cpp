// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// What batch 24 card K's node kinds share (KindsVT.h).
#include "core/nodes/KindsVT.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/Interrupt.h"
#include "core/Tr.h"
#include "core/nodes/Limits.h"

namespace dn::nodes::kindlib {

ON_OBJECT_IMPLEMENT(FieldObject, ON_Geometry, "3c8f1d62-5a4e-4b91-9e07-b2d64a1f7c35");
ON_OBJECT_IMPLEMENT(XformObject, ON_Geometry, "8a51e3c4-2f7d-4c06-a9b8-6d03e7f2b419");
ON_OBJECT_IMPLEMENT(GroupObject, ON_Geometry, "e94b7a20-1c6d-4f38-b5e2-07a9c3d81f6e");

// ---------------------------------------------------------------- fields

ON_3dVector FieldPart::at(const ON_3dPoint& p) const
{
    if (bounded && bounds.IsValid() && !bounds.IsPointIn(p)) return ON_3dVector::ZeroVector;
    switch (kind) {
    case PointCharge: {
        const ON_3dVector d = p - a;
        const double r = d.Length();
        if (r < 1e-9) return ON_3dVector::ZeroVector;
        return d * (charge / (r * std::pow(r, decay)));
    }
    case LineCharge: {
        const ON_Line l(a, b);
        double t = 0;
        l.ClosestPointTo(p, &t);
        const ON_3dVector d = p - l.PointAt(std::clamp(t, 0.0, 1.0));
        const double r = d.Length();
        if (r < 1e-9) return ON_3dVector::ZeroVector;
        return d * (charge / (r * std::pow(r, decay)));
    }
    case Force:
        return b - a;
    case Spin: {
        const ON_3dVector rel = p - plane.origin;
        const ON_3dVector radial = rel - plane.zaxis * (rel * plane.zaxis);
        const double r = radial.Length();
        if (r < 1e-9) return ON_3dVector::ZeroVector;
        ON_3dVector t = ON_CrossProduct(plane.zaxis, radial / r);
        const double rad = radius > 0 ? radius : 1;
        // Rising evenly to full strength at the radius, then falling off with the decay.
        const double share = r <= rad ? r / rad : std::pow(rad / r, decay);
        return t * (charge * share);
    }
    }
    return ON_3dVector::ZeroVector;
}

ON_3dVector FieldObject::at(const ON_3dPoint& p) const
{
    ON_3dVector s = ON_3dVector::ZeroVector;
    for (const FieldPart& f : parts) s += f.at(p);
    return s;
}

bool FieldObject::GetBBox(double* boxmin, double* boxmax, bool grow) const
{
    ON_BoundingBox b;
    if (grow) b.Set(ON_3dPoint(boxmin), false), b.Set(ON_3dPoint(boxmax), true);
    for (const FieldPart& f : parts) {
        b.Set(f.a, b.IsValid());
        if (f.kind != FieldPart::PointCharge) b.Set(f.b, true);
    }
    if (!b.IsValid()) return false;
    for (int i = 0; i < 3; ++i) boxmin[i] = b.m_min[i], boxmax[i] = b.m_max[i];
    return true;
}

const FieldObject* fieldOf(const Data& d) { return dynamic_cast<const FieldObject*>(geometryOf(d)); }

// ---------------------------------------------------------------- transformations

ON_Xform XformObject::total() const
{
    ON_Xform t = ON_Xform::IdentityTransformation;
    for (const ON_Xform& x : parts) t = x * t;
    return t;
}

Value xformValue(const ON_Xform& x) { return xformValue(std::vector<ON_Xform>{x}); }
Value xformValue(std::vector<ON_Xform> parts) { return geometry(std::make_unique<XformObject>(std::move(parts))); }
const XformObject* xformOf(const Value& v) { return dynamic_cast<const XformObject*>(geometryOf(v)); }
const XformObject* xformOf(const Data& d) { return d.empty() ? nullptr : xformOf(d[0]); }

// ---------------------------------------------------------------- groups

bool GroupObject::GetBBox(double* boxmin, double* boxmax, bool grow) const
{
    ON_BoundingBox b;
    if (grow) b.Set(ON_3dPoint(boxmin), false), b.Set(ON_3dPoint(boxmax), true);
    for (const Value& v : items) {
        if (const ON_3dPoint* p = v.asPoint()) b.Set(*p, b.IsValid());
        else if (const ON_Geometry* g = geometryOf(v)) {
            ON_BoundingBox gb;
            if (g->GetBoundingBox(gb, false)) b.Union(gb);
        }
    }
    if (!b.IsValid()) return false;
    for (int i = 0; i < 3; ++i) boxmin[i] = b.m_min[i], boxmax[i] = b.m_max[i];
    return true;
}

bool GroupObject::Transform(const ON_Xform& x)
{
    Data moved;
    for (const Value& v : items) {
        Value r;
        std::string why;
        if (!transformValue(v, x, r, why)) return false;
        moved.push_back(r);
    }
    items = std::move(moved);
    return true;
}

const GroupObject* groupOf(const Value& v) { return dynamic_cast<const GroupObject*>(geometryOf(v)); }
const GroupObject* groupOf(const Data& d) { return d.empty() ? nullptr : groupOf(d[0]); }

// ---------------------------------------------------------------- colours

bool readColour(const std::string& raw, ON_Color& c)
{
    std::string s;
    for (char ch : raw)
        if (!std::isspace(static_cast<unsigned char>(ch))) s += char(std::tolower(static_cast<unsigned char>(ch)));
    if (s.size() == 7 && s[0] == '#') {
        unsigned v = 0;
        for (size_t i = 1; i < 7; ++i) {
            const char ch = s[i];
            unsigned d;
            if (ch >= '0' && ch <= '9') d = unsigned(ch - '0');
            else if (ch >= 'a' && ch <= 'f') d = unsigned(ch - 'a' + 10);
            else return false;
            v = v * 16 + d;
        }
        c = ON_Color(int(v >> 16) & 255, int(v >> 8) & 255, int(v) & 255);
        return true;
    }
    static const std::pair<const char*, ON_Color> names[] = {
        {"black", ON_Color(0, 0, 0)},    {"white", ON_Color(255, 255, 255)}, {"red", ON_Color(255, 0, 0)},
        {"green", ON_Color(0, 160, 0)},  {"blue", ON_Color(0, 0, 255)},      {"yellow", ON_Color(255, 220, 0)},
        {"orange", ON_Color(255, 140, 0)}, {"grey", ON_Color(128, 128, 128)}, {"gray", ON_Color(128, 128, 128)},
        {"cyan", ON_Color(0, 200, 220)}, {"magenta", ON_Color(220, 0, 200)}, {"purple", ON_Color(128, 0, 160)},
    };
    for (const auto& [n, col] : names)
        if (s == n) return c = col, true;
    int r = 0, g = 0, b = 0;
    char tail = 0;
    if (std::sscanf(s.c_str(), "%d,%d,%d%c", &r, &g, &b, &tail) == 3 && r >= 0 && r <= 255 && g >= 0 && g <= 255 && b >= 0 && b <= 255)
        return c = ON_Color(r, g, b), true;
    return false;
}

std::string colourText(const ON_Color& c)
{
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return buf;
}

ON_Color blendColour(const ON_Color& a, const ON_Color& b, double t)
{
    t = std::clamp(t, 0.0, 1.0);
    auto mix = [t](int x, int y) { return int(std::lround(x + (y - x) * t)); };
    return ON_Color(mix(a.Red(), b.Red()), mix(a.Green(), b.Green()), mix(a.Blue(), b.Blue()));
}

// ---------------------------------------------------------------- branching kinds

NodeKind branching(NodeKind k, BranchRun f)
{
    k.wholeTree = true;
    const std::vector<Port> ports = k.inputs;
    const size_t outs = k.outputs.size();
    k.run = [f, ports, outs](RunArgs& a, std::string& error) {
        const std::vector<Tree>& trees = *a.inTrees;
        // An item input with nothing at all: nothing to do (as the evaluator says for other kinds).
        for (size_t i = 0; i < ports.size(); ++i)
            if (!ports[i].wholeList && !ports[i].optional && trees[i].empty()) {
                a.warnings.push_back(tr("%1 is empty: nothing to do.", ports[i].name));
                return true;
            }
        size_t most = 0, master = 0;
        for (size_t i = 0; i < trees.size(); ++i)
            if (trees[i].branches.size() > most) most = trees[i].branches.size(), master = i;
        std::vector<Path> paths;
        if (most == 0) paths.push_back({0}), most = 1;
        else
            for (size_t b = 0; b < most; ++b) paths.push_back(trees[master].branches[b].path);
        static const Data none;
        auto branchOf = [&](size_t i, size_t b) -> const Data& {
            const Tree& t = trees[i];
            if (t.branches.empty()) return none;
            return t.branches[std::min(b, t.branches.size() - 1)].items;
        };
        int runs = 0, failed = 0;
        std::string first;
        // Card 40G: all the runs happen inside this one node run, so the evaluator's limits (values, objects, time)
        // only looked after the last; 100000 grids of up to 20000 cells each ate 2 GB first. Counted here as they come.
        const RunLimits lim = runLimits();
        long long values = 0, objects = 0;
        for (size_t b = 0; b < most; ++b) {
            int longest = 1;
            bool empty = false;
            for (size_t i = 0; i < ports.size(); ++i) {
                if (ports[i].wholeList) continue;
                const Data& d = branchOf(i, b);
                if (d.empty() && !ports[i].optional) empty = true;
                longest = std::max(longest, int(d.size()));
            }
            if (empty) {
                a.warnings.push_back(tr("Branch %1 is missing an input: it is left empty.", pathText(paths[b])));
                continue;
            }
            for (int it = 0; it < longest; ++it) {
                if (a.ctx.progress && !a.ctx.progress(std::string(), double(b * size_t(longest) + size_t(it)) / double(most * size_t(longest))))
                    return error = tr("Stopped."), false;
                std::vector<Data> in;
                for (size_t i = 0; i < ports.size(); ++i) {
                    const Data& d = branchOf(i, b);
                    if (ports[i].wholeList) in.push_back(d);
                    else if (d.empty()) in.push_back({});
                    else in.push_back({d[std::min(size_t(it), d.size() - 1)]});
                }
                std::vector<Data> out(outs);
                std::vector<Tree> sub(outs);
                RunArgs r{a.node, in, out, a.warnings, a.ctx, it, longest};
                std::string why;
                ++runs;
                if (!f(r, sub, why)) {
                    if (failed++ == 0) first = why;
                    a.warnings.push_back(tr("Branch %1, item %2: %3", pathText(paths[b]), it + 1, why));
                    continue;
                }
                Path base = paths[b];
                if (longest > 1) base.push_back(it);
                for (size_t o = 0; o < outs; ++o) {
                    auto count = [&](const Data& d) {
                        values += (long long)d.size();
                        for (const Value& v : d)
                            if (v.asGeometry()) ++objects;
                    };
                    count(out[o]);
                    for (const Branch& br : sub[o].branches) count(br.items);
                    if (!out[o].empty() || sub[o].branches.empty()) {
                        Data& d = (*a.outTrees)[o].at(base);
                        d.insert(d.end(), out[o].begin(), out[o].end());
                    }
                    for (Branch& br : sub[o].branches) {
                        Path p = base;
                        p.insert(p.end(), br.path.begin(), br.path.end());
                        Data& d = (*a.outTrees)[o].at(p);
                        d.insert(d.end(), br.items.begin(), br.items.end());
                    }
                }
                if (values > 10 * lim.runs || objects > lim.objects) {
                    error = tr("Stopped after %1 runs: they made %2 values and %3 objects, more than the limits of %4 values for one node and %5 objects for one recompute. %6",
                               std::to_string(runs), std::to_string(values), std::to_string(objects), std::to_string(10 * lim.runs),
                               std::to_string(lim.objects), limitFixes());
                    return false;
                }
                if (dn::interrupted()) return error = tr("Stopped."), false;
            }
        }
        if (runs > 0 && failed == runs) {
            if (runs == 1) a.warnings.pop_back();
            error = first;
            return false;
        }
        return true;
    };
    return k;
}

// ---------------------------------------------------------------- boxes

namespace {
const wchar_t* const kBoxKey = L"dnurbs.twisted_box";
}

Value twistedBox(const Corners& c)
{
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c.data()));
    if (!b) return {};
    ON_wString s;
    for (const ON_3dPoint& p : c) {
        ON_wString one;
        one.Format(L"%.17g,%.17g,%.17g;", p.x, p.y, p.z);
        s += one;
    }
    b->SetUserString(kBoxKey, s);
    return geometry(std::move(b));
}

bool boxCorners(const Value& v, Corners& c)
{
    const ON_Geometry* g = geometryOf(v);
    if (!g) {
        if (const ON_3dPoint* p = v.asPoint()) {
            for (auto& q : c) q = *p;
            return false;
        }
        return false;
    }
    ON_wString s;
    if (g->GetUserString(kBoxKey, s)) {
        const ON_String t(s);
        double x[24];
        const int n = std::sscanf(t.Array(), "%lf,%lf,%lf;%lf,%lf,%lf;%lf,%lf,%lf;%lf,%lf,%lf;%lf,%lf,%lf;%lf,%lf,%lf;%lf,%lf,%lf;%lf,%lf,%lf;",
                                  &x[0], &x[1], &x[2], &x[3], &x[4], &x[5], &x[6], &x[7], &x[8], &x[9], &x[10], &x[11], &x[12], &x[13], &x[14],
                                  &x[15], &x[16], &x[17], &x[18], &x[19], &x[20], &x[21], &x[22], &x[23]);
        if (n == 24) {
            for (int i = 0; i < 8; ++i) c[size_t(i)] = ON_3dPoint(x[3 * i], x[3 * i + 1], x[3 * i + 2]);
            return true;
        }
    }
    ON_BoundingBox b;
    if (!g->GetBoundingBox(b, false) || !b.IsValid()) return false;
    // A flat box gets a little thickness, so it still has an inside.
    const double pad = std::max(1e-3, b.Diagonal().Length() * 1e-3);
    for (int i = 0; i < 3; ++i)
        if (b.m_max[i] - b.m_min[i] < pad) b.m_min[i] -= pad / 2, b.m_max[i] += pad / 2;
    c = {ON_3dPoint(b.m_min.x, b.m_min.y, b.m_min.z), ON_3dPoint(b.m_max.x, b.m_min.y, b.m_min.z), ON_3dPoint(b.m_max.x, b.m_max.y, b.m_min.z),
         ON_3dPoint(b.m_min.x, b.m_max.y, b.m_min.z), ON_3dPoint(b.m_min.x, b.m_min.y, b.m_max.z), ON_3dPoint(b.m_max.x, b.m_min.y, b.m_max.z),
         ON_3dPoint(b.m_max.x, b.m_max.y, b.m_max.z), ON_3dPoint(b.m_min.x, b.m_max.y, b.m_max.z)};
    return true;
}

ON_3dPoint trilinear(const Corners& c, double u, double v, double w)
{
    auto face = [&](size_t o) {
        return ON_3dVector(c[o]) * ((1 - u) * (1 - v)) + ON_3dVector(c[o + 1]) * (u * (1 - v)) + ON_3dVector(c[o + 2]) * (u * v) +
               ON_3dVector(c[o + 3]) * ((1 - u) * v);
    };
    return ON_3dPoint(face(0) * (1 - w) + face(4) * w);
}

ON_3dPoint boxParameters(const Corners& c, const ON_3dPoint& p)
{
    double u = 0.5, v = 0.5, w = 0.5;
    for (int it = 0; it < 30; ++it) {
        const ON_3dPoint q = trilinear(c, u, v, w);
        const ON_3dVector r = p - q;
        if (r.Length() < 1e-12) break;
        const double h = 1e-6;
        const ON_3dVector du = (trilinear(c, u + h, v, w) - q) / h, dv = (trilinear(c, u, v + h, w) - q) / h, dw = (trilinear(c, u, v, w + h) - q) / h;
        // Solve [du dv dw] x = r by Cramer's rule.
        const double det = du * ON_CrossProduct(dv, dw);
        if (std::abs(det) < 1e-300) break;
        const double x = r * ON_CrossProduct(dv, dw) / det, y = du * ON_CrossProduct(r, dw) / det, z = du * ON_CrossProduct(dv, r) / det;
        u += x, v += y, w += z;
        if (std::abs(x) + std::abs(y) + std::abs(z) < 1e-13) break;
    }
    return ON_3dPoint(u, v, w);
}

// ---------------------------------------------------------------- deforming

bool morphValue(const Value& v, const Morph& m, double tol, bool rigid, Value& out, std::string& why)
{
    if (const ON_3dPoint* p = v.asPoint()) {
        out = Value::point(m(*p));
        return true;
    }
    if (v.asVector()) {
        why = tr("A vector has no place to deform.");
        return false;
    }
    if (const ON_Plane* pl = v.asPlane()) {
        const double h = 1e-4;
        const ON_3dPoint o = m(pl->origin);
        ON_3dVector x = m(pl->origin + pl->xaxis * h) - o, y = m(pl->origin + pl->yaxis * h) - o;
        ON_Plane r(o, x, y);
        if (!r.IsValid()) {
            why = tr("The plane cannot be deformed this way.");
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
    if (const GroupObject* grp = groupOf(v)) {
        Data moved;
        for (const Value& item : grp->items) {
            Value r;
            if (!morphValue(item, m, tol, rigid, r, why)) return false;
            moved.push_back(r);
        }
        out = geometry(std::make_unique<GroupObject>(std::move(moved), grp->name));
        return true;
    }
    if (rigid) {
        ON_BoundingBox b;
        if (!g->GetBoundingBox(b, false)) {
            why = tr("This geometry cannot be transformed this way.");
            return false;
        }
        const ON_3dPoint c = b.Center();
        return transformValue(v, ON_Xform::TranslationTransformation(m(c) - c), out, why);
    }
    if (const auto* pc = ON_PointCloud::Cast(g)) {
        auto made = std::make_unique<ON_PointCloud>(*pc);
        for (int i = 0; i < made->m_P.Count(); ++i) made->m_P[i] = m(made->m_P[i]);
        made->InvalidateBoundingBox();
        out = geometry(std::move(made));
        return true;
    }
    std::unique_ptr<ON_Brep> owned;
    if (!ON_Brep::Cast(g) && !ON_Curve::Cast(g) && !ON_Mesh::Cast(g) && !ON_Point::Cast(g) && !ON_SubD::Cast(g)) {
        if (const auto* s = ON_Surface::Cast(g)) owned.reset(s->BrepForm());
        if (!owned) {
            why = tr("This geometry cannot be deformed.");
            return false;
        }
        g = owned.get();
    }
    Deformed d = deform(*g, m, tol);
    if (!d.geometry) {
        why = d.why.empty() ? tr("This geometry cannot be deformed.") : d.why;
        return false;
    }
    out = geometry(std::move(d.geometry));
    return true;
}

bool transformInto(RunArgs& a, const Value& v, const ON_Xform& x, std::string& error)
{
    Value r;
    if (!transformValue(v, x, r, error)) return false;
    a.out[0].push_back(r);
    if (a.out.size() > 1) a.out[1].push_back(xformValue(x));
    return true;
}

bool frameMap(const ON_3dPoint& o, const ON_3dVector& x, const ON_3dVector& y, const ON_3dVector& z, const ON_3dPoint& o2,
              const ON_3dVector& x2, const ON_3dVector& y2, const ON_3dVector& z2, ON_Xform& out)
{
    auto frame = [](const ON_3dPoint& p, const ON_3dVector& a, const ON_3dVector& b, const ON_3dVector& c) {
        ON_Xform f = ON_Xform::IdentityTransformation;
        for (int i = 0; i < 3; ++i) f.m_xform[i][0] = a[i], f.m_xform[i][1] = b[i], f.m_xform[i][2] = c[i], f.m_xform[i][3] = p[i];
        return f;
    };
    ON_Xform from = frame(o, x, y, z);
    if (std::abs(x * ON_CrossProduct(y, z)) < 1e-14) return false;
    if (!from.Invert()) return false;
    out = frame(o2, x2, y2, z2) * from;
    return true;
}

std::vector<ON_3dPoint> polylineCorners(const ON_Curve& c)
{
    ON_SimpleArray<ON_3dPoint> pts;
    if (!c.IsPolyline(&pts) || pts.Count() < 2) return {};
    std::vector<ON_3dPoint> r(pts.Array(), pts.Array() + pts.Count());
    if (r.size() > 2 && r.front().DistanceTo(r.back()) < 1e-9) r.pop_back();
    return r;
}

const ON_Surface* surfaceOf(const Data& d, std::shared_ptr<const ON_Geometry>& keep)
{
    const ON_Geometry* g = geometryOf(d);
    if (!g) return nullptr;
    if (const auto* b = ON_Brep::Cast(g)) return b->m_F.Count() == 1 ? b->m_F[0].SurfaceOf() : nullptr;
    if (const auto* s = ON_Surface::Cast(g)) return s;
    (void)keep;
    return nullptr;
}

void surfaceAt(const ON_Surface& s, double u, double v, double& su, double& sv)
{
    su = s.Domain(0).ParameterAt(u);
    sv = s.Domain(1).ParameterAt(v);
}

bool surfaceFrame(const ON_Surface& s, double u, double v, ON_3dPoint& p, ON_3dVector& n)
{
    double su, sv;
    surfaceAt(s, u, v, su, sv);
    return s.EvNormal(su, sv, p, n);
}

}  // namespace dn::nodes::kindlib
