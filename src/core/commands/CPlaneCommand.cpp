// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CPlaneCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "core/CurveMath.h"
#include "core/NamedViews.h"
#include "core/PointInput.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

std::string key(std::string s)
{
    // Lower case, no spaces: "3 Points", "3Point" and "3point" alike.
    std::string out;
    for (unsigned char c : s)
        if (!std::isspace(c)) out.push_back(char(std::tolower(c)));
    return out;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::optional<double> number(const std::string& t)
{
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (end == t.c_str() || *end != 0 || !std::isfinite(v)) return std::nullopt;
    return v;
}

}  // namespace

ON_Plane planeFacing(const ON_3dPoint& origin, ON_3dVector z, const ON_3dVector& towardsX)
{
    if (!z.Unitize()) return ON_Plane::UnsetPlane;
    ON_3dVector x = towardsX - (towardsX * z) * z;
    if (!x.Unitize() || x.Length() < 0.5) {
        // Along z: any direction across it, the world x if it serves, else the world y.
        for (const ON_3dVector& t : {ON_3dVector::XAxis, ON_3dVector::YAxis}) {
            x = t - (t * z) * z;
            if (x.Unitize() && x.Length() > 0.5) break;
        }
    }
    ON_3dVector y = ON_CrossProduct(z, x);
    y.Unitize();
    return ON_Plane(origin, x, y);
}

ON_Plane cplaneThreePoints(const ON_3dPoint& o, const ON_3dPoint& x, const ON_3dPoint& onPlane)
{
    ON_3dVector a = x - o, b = onPlane - o;
    ON_3dVector z = ON_CrossProduct(a, b);
    if (!a.Unitize() || !z.Unitize()) return ON_Plane::UnsetPlane;
    ON_3dVector y = ON_CrossProduct(z, a);
    y.Unitize();
    return ON_Plane(o, a, y);
}

ON_Plane cplaneXAxis(const ON_Plane& now, const ON_3dPoint& o, const ON_3dPoint& xp)
{
    ON_3dVector x = xp - o;
    if (!x.Unitize()) return ON_Plane::UnsetPlane;
    // z kept as near the present one as can be: square to the new x.
    ON_3dVector z = now.zaxis - (now.zaxis * x) * x;
    if (!z.Unitize() || z.Length() < 0.5) {
        z = now.yaxis - (now.yaxis * x) * x;
        if (!z.Unitize()) return ON_Plane::UnsetPlane;
    }
    ON_3dVector y = ON_CrossProduct(z, x);
    y.Unitize();
    return ON_Plane(o, x, y);
}

ON_Plane cplaneZAxis(const ON_Plane& now, const ON_3dPoint& o, const ON_3dPoint& zp)
{
    return planeFacing(o, zp - o, now.xaxis);
}

ON_Plane cplaneVertical(const ON_Plane& now, const ON_3dPoint& o, const ON_3dPoint& xp)
{
    // Its x the direction picked, laid in the present plane; its y the present plane's z (standing up).
    ON_3dVector x = xp - o;
    x = x - (x * now.zaxis) * now.zaxis;
    if (!x.Unitize()) return ON_Plane::UnsetPlane;
    return ON_Plane(o, x, now.zaxis);
}

ON_Plane cplaneRotated(const ON_Plane& now, int axis, double degrees)
{
    ON_Plane p = now;
    const ON_3dVector a = axis == 0 ? now.xaxis : axis == 1 ? now.yaxis : now.zaxis;
    p.Rotate(degrees * ON_PI / 180, a, now.origin);
    return p;
}

ON_Plane cplaneOnObject(const ON_Plane& now, const ON_Geometry& g, const ON_3dPoint& at, double tol)
{
    if (const auto* c = ON_Curve::Cast(&g)) {
        ON_Plane pl;
        if (!c->IsPlanar(&pl, tol)) return ON_Plane::UnsetPlane;
        // Through the curve's middle, its normal on the side of the present one.
        ON_3dVector z = pl.zaxis;
        if (z * now.zaxis < 0) z = -z;
        return planeFacing(pl.ClosestPointTo(c->BoundingBox().Center()), z, now.xaxis);
    }
    if (const auto* b = ON_Brep::Cast(&g)) {
        // The planar face nearest the place picked.
        double best = ON_DBL_MAX;
        ON_Plane out = ON_Plane::UnsetPlane;
        for (int i = 0; i < b->m_F.Count(); ++i) {
            ON_Plane pl;
            const ON_Surface* s = b->m_F[i].SurfaceOf();
            if (!s || !s->IsPlanar(&pl, tol)) continue;
            double u = 0, v = 0;
            nearestOnSurface(*s, at, u, v);
            const double d = s->PointAt(u, v).DistanceTo(at);
            if (d < best) {
                best = d;
                ON_3dVector z = pl.zaxis;
                if (b->m_F[i].m_bRev) z = -z;
                out = planeFacing(pl.ClosestPointTo(at), z, now.xaxis);
            }
        }
        return out;
    }
    return ON_Plane::UnsetPlane;
}

ON_Plane cplaneOnSurface(const ON_Brep& b, int face, const ON_3dPoint& at)
{
    if (face < 0 || face >= b.m_F.Count()) return ON_Plane::UnsetPlane;
    const ON_BrepFace& f = b.m_F[face];
    const ON_Surface* s = f.SurfaceOf();
    double u = 0, v = 0;
    if (!s) return ON_Plane::UnsetPlane;
    nearestOnSurface(*s, at, u, v);
    ON_3dPoint p;
    ON_3dVector du, dv;
    if (!s->Ev1Der(u, v, p, du, dv)) return ON_Plane::UnsetPlane;
    ON_3dVector n = s->NormalAt(u, v);
    if (f.m_bRev) n = -n;
    return planeFacing(p, n, du);
}

ON_Plane cplaneAcrossCurve(const ON_Plane& now, const ON_Curve& c, const ON_3dPoint& at)
{
    const double t = closestParameter(c, at);
    ON_3dPoint p;
    ON_3dVector d1, d2;
    if (!c.Ev2Der(t, p, d1, d2)) return ON_Plane::UnsetPlane;
    ON_3dVector tangent, k;
    ON_EvCurvature(d1, d2, tangent, k);
    return planeFacing(p, tangent, k.Length() > 1e-9 ? k : now.xaxis);
}

ON_Plane worldCPlane(const std::string& name)
{
    const std::string k = key(name);
    const ON_3dVector X = ON_3dVector::XAxis, Y = ON_3dVector::YAxis, Z = ON_3dVector::ZAxis;
    if (k == "top") return ON_Plane(ON_3dPoint::Origin, X, Y);
    if (k == "bottom") return ON_Plane(ON_3dPoint::Origin, X, -Y);
    if (k == "front") return ON_Plane(ON_3dPoint::Origin, X, Z);
    if (k == "back") return ON_Plane(ON_3dPoint::Origin, -X, Z);
    if (k == "right") return ON_Plane(ON_3dPoint::Origin, Y, Z);
    if (k == "left") return ON_Plane(ON_3dPoint::Origin, -Y, Z);
    return ON_Plane::UnsetPlane;
}

// ---------------------------------------------------------------- CPlane

Prompt CPlaneCommand::prompt(const CommandContext& ctx) const
{
    Prompt p;
    switch (m_mode) {
    case Mode::Origin:
        p.text = "CPlane origin";
        for (const char* o : {"World", "3Point", "XAxis", "ZAxis", "Elevation", "Rotate", "Object", "Surface", "Curve", "Vertical", "View", "Undo", "Redo"})
            p.options.push_back({o, {}});
        break;
    case Mode::World:
        p.text = "World plane";
        for (const char* o : {"Top", "Bottom", "Front", "Back", "Right", "Left"}) p.options.push_back({o, {}});
        break;
    case Mode::ThreePoint:
        p.text = m_points.empty() ? "CPlane origin" : m_points.size() == 1 ? "X axis direction" : "Orientation (a point on the plane)";
        if (!m_points.empty()) p.orthoFrom = m_points[0];
        break;
    case Mode::XAxis:
    case Mode::ZAxis:
    case Mode::Vertical:
        p.text = m_points.empty() ? "CPlane origin" : m_mode == Mode::ZAxis ? "Z axis direction" : "X axis direction";
        if (!m_points.empty()) p.orthoFrom = m_points[0];
        break;
    case Mode::Elevation:
        p.text = "Elevation (a number, or a point at that height)";
        p.constrainTo = ON_Line(ctx.cplane.origin, ctx.cplane.origin + ctx.cplane.zaxis);
        break;
    case Mode::Rotate:
        p.text = std::string("Angle about the CPlane's ") + (m_axis == 0 ? "x" : m_axis == 1 ? "y" : "z") + " axis (degrees)";
        p.options = {{"Axis", m_axis == 0 ? "X" : m_axis == 1 ? "Y" : "Z"}};
        break;
    case Mode::Object:
        p.text = "Select a planar curve or a planar face";
        p.pickCurve = true;
        p.noSnap = true;
        break;
    case Mode::Surface:
        p.text = "Point on a surface";
        p.pickFaces = true;
        break;
    case Mode::Curve:
        p.text = "Point on a curve";
        p.pickCurve = true;
        break;
    }
    return p;
}

Step CPlaneCommand::start(CommandContext& ctx, const std::string& args)
{
    // The CPlanes buttons start straight in their option ("Elevation", "3 Points", "World Top", ...).
    const std::string k = key(args);
    if (k.rfind("world", 0) == 0 && k.size() > 5) return set(ctx, worldCPlane(k.substr(5)), "World " + args.substr(args.find_last_of(' ') + 1));
    if (!k.empty() && k != "origin") return choose(ctx, k);
    return cont(prompt(ctx));
}

Step CPlaneCommand::set(CommandContext& ctx, const ON_Plane& plane, const std::string& what)
{
    if (!plane.IsValid()) return cont(prompt(ctx), "That gives no plane.");
    if (ctx.setCPlane) ctx.setCPlane(plane);
    ctx.cplane = plane;
    return {Step::State::Done, {}, "CPlane set: " + what + "."};
}

Step CPlaneCommand::choose(CommandContext& ctx, const std::string& option)
{
    const std::string k = key(option);
    m_points.clear();
    if (k == "world") m_mode = Mode::World;
    else if (k == "3point" || k == "3points") m_mode = Mode::ThreePoint;
    else if (k == "xaxis") m_mode = Mode::XAxis;
    else if (k == "zaxis") m_mode = Mode::ZAxis;
    else if (k == "elevation") m_mode = Mode::Elevation;
    else if (k == "rotate") m_mode = Mode::Rotate;
    else if (k == "object" || k == "toobject") m_mode = Mode::Object;
    else if (k == "surface") m_mode = Mode::Surface;
    else if (k == "curve" || k == "perpendiculartocurve") m_mode = Mode::Curve;
    else if (k == "vertical") m_mode = Mode::Vertical;
    else if (k == "view" || k == "toview") {
        const auto v = ctx.viewNamed ? ctx.viewNamed("") : std::nullopt;
        if (!v) return {Step::State::Cancelled, {}, "No view to face."};
        return set(ctx, ON_Plane(ctx.cplane.origin, v->right, v->up), "facing the view");
    } else if (k == "undo" || k == "redo") {
        if (!ctx.stepCPlane || !ctx.stepCPlane(k == "undo" ? -1 : 1))
            return {Step::State::Done, {}, k == "undo" ? "No CPlane before this one." : "No CPlane to go forward to."};
        return {Step::State::Done, {}, k == "undo" ? "CPlane: the one before." : "CPlane: forward again."};
    } else {
        return cont(prompt(ctx), "Choose an option, or pick the new origin.");
    }
    return cont(prompt(ctx));
}

Step CPlaneCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    const double tol = ctx.doc.absoluteTolerance();
    switch (m_mode) {
    case Mode::World:
        if (in.kind == Input::Kind::Text) {
            const ON_Plane p = worldCPlane(in.text);
            if (p.IsValid()) return set(ctx, p, "World " + in.text);
        }
        return cont(prompt(ctx), "Choose a world plane.");
    case Mode::Rotate:
        if (in.kind == Input::Kind::Text) {
            const std::string k = key(in.text);
            if (k == "axis") {
                m_axis = (m_axis + 1) % 3;
                return cont(prompt(ctx));
            }
            if (k == "x" || k == "y" || k == "z") {
                m_axis = k == "x" ? 0 : k == "y" ? 1 : 2;
                return cont(prompt(ctx));
            }
            if (const auto a = number(in.text)) return set(ctx, cplaneRotated(ctx.cplane, m_axis, *a), "turned " + in.text + " degrees");
        }
        return cont(prompt(ctx), "Type the angle in degrees.");
    case Mode::Elevation: {
        double h = 0;
        if (in.kind == Input::Kind::Text) {
            const auto v = number(in.text);
            if (!v) return cont(prompt(ctx), "Type a height, or pick a point.");
            h = *v;
        } else if (in.kind == Input::Kind::Point) {
            h = (in.point - ctx.cplane.origin) * ctx.cplane.zaxis;
        } else {
            return cont(prompt(ctx));
        }
        ON_Plane p = ctx.cplane;
        p.SetOrigin(ctx.cplane.origin + ctx.cplane.zaxis * h);
        return set(ctx, p, "raised by " + std::to_string(h));
    }
    case Mode::Object: {
        const Object* o = in.kind == Input::Kind::Curve ? ctx.doc.find(in.object) : nullptr;
        if (!o) return cont(prompt(ctx), "Pick a planar curve or a planar face.");
        const ON_Plane p = cplaneOnObject(ctx.cplane, *o->geometry, in.point, tol);
        if (!p.IsValid()) return cont(prompt(ctx), "That is not planar.");
        return set(ctx, p, "on the object");
    }
    case Mode::Surface: {
        const Object* o = in.kind == Input::Kind::Face ? ctx.doc.find(in.object) : nullptr;
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b) return cont(prompt(ctx), "Pick a point on a surface.");
        return set(ctx, cplaneOnSurface(*b, in.part, in.point), "on the surface");
    }
    case Mode::Curve: {
        const Object* o = in.kind == Input::Kind::Curve ? ctx.doc.find(in.object) : nullptr;
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return cont(prompt(ctx), "Pick a point on a curve.");
        return set(ctx, cplaneAcrossCurve(ctx.cplane, *c, in.point), "across the curve");
    }
    default:
        break;
    }
    // Points: Origin, 3Point, XAxis, ZAxis, Vertical (or an option typed at the first prompt).
    std::optional<ON_3dPoint> pt;
    if (in.kind == Input::Kind::Point) pt = in.point;
    else if (in.kind == Input::Kind::Text) {
        pt = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!pt && m_mode == Mode::Origin) return choose(ctx, in.text);
    }
    if (!pt) return cont(prompt(ctx), "Pick a point, or type one.");
    ctx.lastPoint = pt;
    if (m_mode == Mode::Origin) {
        ON_Plane p = ctx.cplane;
        p.SetOrigin(*pt);
        return set(ctx, p, "origin moved");
    }
    if (!m_points.empty() && pt->DistanceTo(m_points.back()) <= tol) return cont(prompt(ctx), "The point must differ from the last one.");
    m_points.push_back(*pt);
    const size_t need = m_mode == Mode::ThreePoint ? 3 : 2;
    if (m_points.size() < need) return cont(prompt(ctx));
    switch (m_mode) {
    case Mode::ThreePoint: return set(ctx, cplaneThreePoints(m_points[0], m_points[1], m_points[2]), "by three points");
    case Mode::XAxis: return set(ctx, cplaneXAxis(ctx.cplane, m_points[0], m_points[1]), "by its x axis");
    case Mode::ZAxis: return set(ctx, cplaneZAxis(ctx.cplane, m_points[0], m_points[1]), "by its z axis");
    case Mode::Vertical: return set(ctx, cplaneVertical(ctx.cplane, m_points[0], m_points[1]), "vertical");
    default: break;
    }
    return cont(prompt(ctx));
}

Preview CPlaneCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    pv.markers = m_points;
    if (!m_points.empty() && cursor.IsValid()) pv.guides.push_back({m_points.back(), cursor});
    return pv;
}

// ---------------------------------------------------------------- NamedCPlane

namespace {
// A saved name as an option (no spaces), and back.
std::string asOption(const std::string& n)
{
    std::string o = n;
    std::replace(o.begin(), o.end(), ' ', '_');
    return o;
}
}  // namespace

std::string NamedCPlaneCommand::defaultName(const CommandContext& ctx) const
{
    for (int i = 1;; ++i) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "CPlane %02d", i);
        bool used = false;
        for (const auto& [n, p] : ctx.doc.namedCPlanes()) used = used || n == buf;
        if (!used) return buf;
    }
}

Prompt NamedCPlaneCommand::prompt(const CommandContext& ctx) const
{
    Prompt p;
    switch (m_mode) {
    case Mode::Choose:
        p.text = "Named CPlane";
        p.options = {{"Save", {}}, {"Restore", {}}, {"Delete", {}}, {"Import", {}}};
        break;
    case Mode::Save: p.text = "Name for this CPlane <" + defaultName(ctx) + ">"; break;
    case Mode::Import: p.text = "3dm file to import CPlanes from"; break;
    case Mode::Restore:
    case Mode::Delete:
        p.text = m_mode == Mode::Restore ? "CPlane to restore" : "CPlane to delete";
        // Restore always offers the view's own standard plane first (Top's world xy ...).
        if (m_mode == Mode::Restore) p.options.push_back({"Default", {}});
        for (const auto& [n, pl] : ctx.doc.namedCPlanes()) p.options.push_back({asOption(n), {}});
        break;
    }
    return p;
}

Step NamedCPlaneCommand::start(CommandContext& ctx, const std::string& args)
{
    if (!args.empty()) return choose(ctx, args);
    return cont(prompt(ctx));
}

Step NamedCPlaneCommand::choose(CommandContext& ctx, const std::string& option)
{
    const std::string k = key(option);
    if (k == "save") m_mode = Mode::Save;
    else if (k == "restore" || k == "select") m_mode = Mode::Restore;
    else if (k == "delete") m_mode = Mode::Delete;
    else if (k == "import") {
        m_mode = Mode::Import;
        if (ctx.askModelFile && ctx.windows()) {
            const auto path = ctx.askModelFile();
            if (!path) return {Step::State::Cancelled, {}, {}};
            return import(ctx, *path);
        }
        return cont(prompt(ctx));
    } else return cont(prompt(ctx), "Save, Restore, Delete or Import.");
    if (ctx.doc.namedCPlanes().empty()) {
        // Nothing saved: Restore goes straight back to the view's own standard plane; Delete has nothing to do.
        if (m_mode == Mode::Restore) {
            if (ctx.viewAction && ctx.viewAction("resetcplane", 0))
                return {Step::State::Done, {}, "No CPlanes saved: back to this view's own CPlane."};
            return {Step::State::Done, {}, "No CPlanes saved yet (NamedCPlane Save keeps one)."};
        }
        if (m_mode == Mode::Delete) return {Step::State::Done, {}, "No CPlanes saved yet (NamedCPlane Save keeps one)."};
    }
    return cont(prompt(ctx));
}

Step NamedCPlaneCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_mode == Mode::Choose) {
        if (in.kind != Input::Kind::Text) return {Step::State::Cancelled, {}, {}};
        return choose(ctx, in.text);
    }
    if (m_mode == Mode::Import) {
        if (in.kind != Input::Kind::Text || in.text.empty()) return {Step::State::Cancelled, {}, {}};
        return import(ctx, in.text);
    }
    if (m_mode == Mode::Save) {
        const std::string name = in.kind == Input::Kind::Text && !in.text.empty() ? in.text : defaultName(ctx);
        ctx.doc.saveCPlane(name, ctx.cplane);
        return {Step::State::Done, {}, "CPlane saved as \"" + name + "\"."};
    }
    if (in.kind != Input::Kind::Text) return {Step::State::Cancelled, {}, {}};
    if (m_mode == Mode::Restore && key(in.text) == "default") {
        if (ctx.viewAction && ctx.viewAction("resetcplane", 0)) return {Step::State::Done, {}, "Back to this view's own CPlane."};
        return {Step::State::Cancelled, {}, "No viewport."};
    }
    auto list = ctx.doc.namedCPlanes();
    for (size_t i = 0; i < list.size(); ++i)
        if (key(asOption(list[i].first)) == key(asOption(in.text))) {
            if (m_mode == Mode::Restore) {
                if (ctx.setCPlane) ctx.setCPlane(list[i].second);
                ctx.cplane = list[i].second;
                return {Step::State::Done, {}, "CPlane \"" + list[i].first + "\" restored."};
            }
            const std::string gone = list[i].first;
            list.erase(list.begin() + long(i));
            ctx.doc.setNamedCPlanes(std::move(list));
            return {Step::State::Done, {}, "CPlane \"" + gone + "\" deleted."};
        }
    return cont(prompt(ctx), "No CPlane saved by that name.");
}

Step NamedCPlaneCommand::import(CommandContext& ctx, const std::string& path)
{
    std::vector<std::pair<std::string, ON_Plane>> found;
    std::string why;
    if (!namedCPlanesInFile(path, found, &why)) return {Step::State::Done, {}, "Could not read " + path + "."};
    if (found.empty()) return {Step::State::Done, {}, "That file has no named CPlanes."};
    for (const auto& [n, plane] : found) ctx.doc.saveCPlane(n, plane);
    return {Step::State::Done, {}, std::to_string(found.size()) + (found.size() == 1 ? " CPlane imported." : " CPlanes imported.")};
}

Step WorldCPlaneCommand::start(CommandContext& ctx, const std::string&)
{
    const ON_Plane p = worldCPlane(m_which);
    if (ctx.setCPlane) ctx.setCPlane(p);
    ctx.cplane = p;
    return {Step::State::Done, {}, "CPlane set: World " + m_which + "."};
}

Step StepCPlaneCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.stepCPlane || !ctx.stepCPlane(m_step))
        return {Step::State::Done, {}, m_step < 0 ? "No CPlane before this one." : "No CPlane to go forward to."};
    return {Step::State::Done, {}, m_step < 0 ? "CPlane: the one before." : "CPlane: forward again."};
}

}  // namespace dn
